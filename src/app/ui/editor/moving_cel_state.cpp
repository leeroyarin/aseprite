// Aseprite
// Copyright (C) 2020-2023  Igara Studio S.A.
// Copyright (C) 2001-2018  David Capello
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "app/ui/editor/moving_cel_state.h"

#include "app/app.h"
#include "app/cmd/set_cel_bounds.h"
#include "app/cmd/set_user_data.h"
#include "app/commands/command.h"
#include "app/context_access.h"
#include "app/doc.h"
#include "app/doc_api.h"
#include "app/doc_range.h"
#include "app/i18n/strings.h"
#include "app/snap_to_grid.h"
#include "app/tx.h"
#include "app/ui/editor/editor.h"
#include "app/ui/editor/editor_customization_delegate.h"
#include "app/ui/editor/editor_render.h"
#include "app/ui/main_window.h"
#include "app/ui/status_bar.h"
#include "app/ui/timeline/timeline.h"
#include "app/ui_context.h"
#include "doc/cel.h"
#include "doc/layer.h"
#include "doc/mask.h"
#include "doc/object.h"
#include "doc/sprite.h"
#include "fmt/format.h"
#include "gfx/region.h"
#include "ui/keys.h"
#include "ui/message.h"
#include "view/cels.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace app {

using namespace ui;

MovingCelCollect::MovingCelCollect(Editor* editor, Layer* layer) : m_mainCel(nullptr)
{
  ASSERT(editor);

  const Sprite* sprite = editor->sprite();
  if (!sprite)
    return;

  Timeline* timeline = App::instance()->timeline();
  view::RealRange range;
  if (timeline && timeline->isVisible() && timeline->realRange().enabled()) {
    range = timeline->realRange();
  }
  else {
    range.startRange(editor->layer(), editor->frame(), DocRange::kCels);
    range.endRange(editor->layer(), editor->frame());
  }

  DocRange range2 = range;
  range2.convertToCels(sprite);
  const SelectedLayers baseLayers = range2.selectedLayers();
  for (Layer* l : baseLayers) {
    if (l && l->isGroup()) {
      LayerList childrenList;
      static_cast<LayerGroup*>(l)->allLayers(childrenList);

      SelectedLayers selChildren;
      for (auto child : childrenList)
        selChildren.insert(child);

      range2.selectLayers(selChildren);
    }
  }

  // Record start positions of normal/tilemap/reference cels in selected range.
  // Smart Object cels are collected separately below so linked SO subsets are
  // never collapsed by CelData::id() deduplication.
  for (Cel* cel : view::get_unique_cels_to_move_cel(sprite, range2)) {
    Layer* l = cel->layer();
    ASSERT(l);

    if (l && !l->isSmartObject() && l->isMovable() && !l->isBackground())
      m_celList.push_back(cel);
  }

  // Collect Smart Object targets across all selected valid frames
  const frame_t totalFrames = sprite->totalFrames();
  std::vector<ObjectId> visitedSmartLayers;
  for (Layer* l : range2.selectedLayers()) {
    if (!l || !l->isSmartObject() || l->sprite() != sprite || !l->isVisibleHierarchy() ||
        !l->isEditableHierarchy() || !l->isMovable() || l->isBackground()) {
      continue;
    }
    if (std::find(visitedSmartLayers.begin(), visitedSmartLayers.end(), l->id()) !=
        visitedSmartLayers.end()) {
      continue;
    }
    visitedSmartLayers.push_back(l->id());

    auto* smart = static_cast<LayerSmartObject*>(l);
    MovingSmartTarget target;
    target.layer = smart;
    target.layerId = smart->id();

    for (frame_t f : range2.selectedFrames()) {
      if (f < 0 || f >= totalFrames)
        continue;
      if (Cel* cel = smart->cel(f)) {
        MovingSmartTarget::FrameEntry fe;
        fe.frame = f;
        fe.cel = cel;
        fe.origImage = cel->imageRef();
        fe.startTransform = smart->transformForFrame(f);
        fe.startBounds = cel->bounds();
        fe.previewBounds = fe.startBounds;
        target.frames.push_back(std::move(fe));
      }
    }

    if (!target.frames.empty()) {
      target.allFramesSelected = (totalFrames > 0 && int(target.frames.size()) == int(totalFrames));
      m_smartTargets.push_back(std::move(target));
    }
  }

  auto isLayerMovable = [](const Layer* l) {
    return l && l->isImage() && l->isVisibleHierarchy() && l->isEditableHierarchy() &&
           l->isMovable() && !l->isBackground();
  };
  if (isLayerMovable(layer))
    m_mainCel = layer->cel(editor->frame());

  if (!m_mainCel && !m_celList.empty()) {
    for (Cel* c : m_celList) {
      if (c->frame() == editor->frame()) {
        m_mainCel = c;
        break;
      }
    }
    if (!m_mainCel)
      m_mainCel = m_celList.front();
  }

  if (!m_mainCel && !m_smartTargets.empty()) {
    for (const auto& t : m_smartTargets) {
      for (const auto& fe : t.frames) {
        if (fe.frame == editor->frame()) {
          m_mainCel = fe.cel;
          break;
        }
      }
      if (m_mainCel)
        break;
    }
    if (!m_mainCel)
      m_mainCel = m_smartTargets.front().frames.front().cel;
  }
}

MovingCelState::MovingCelState(Editor* editor,
                               const MouseMessage* msg,
                               const HandleType handle,
                               const MovingCelCollect& collect)
  : m_reader(UIContext::instance(), 500)
  , m_delayedMouseMove(this, editor, 5)
  , m_cel(nullptr)
  , m_celList(collect.celList())
  , m_smartTargets(collect.smartTargets())
  , m_celOffset(0.0, 0.0)
  , m_celScale(1.0, 1.0)
  , m_handle(handle)
  , m_editor(editor)
{
  ContextWriter writer(m_reader);
  Doc* document = editor->document();
  ASSERT(!m_celList.empty() || !m_smartTargets.empty());

  m_cel = collect.mainCel();
  if (m_cel) {
    if (m_cel->data()->hasBoundsF())
      m_celMainSize = m_cel->boundsF().size();
    else
      m_celMainSize = gfx::SizeF(m_cel->bounds().size());
  }

  // Record start positions of all cels in selected range
  for (Cel* cel : m_celList) {
    Layer* layer = cel->layer();
    ASSERT(layer);

    if (layer && layer->isMovable() && !layer->isBackground()) {
      if (layer->isReference()) {
        m_celStarts.push_back(cel->boundsF());
        m_hasReference = true;
      }
      else
        m_celStarts.push_back(cel->bounds());
    }
  }

  // Hook BeforeCommandExecution signal so we know if the user wants
  // to execute other command, so we can drop pixels.
  m_ctxConn = UIContext::instance()->BeforeCommandExecution.connect(
    &MovingCelState::onBeforeCommandExecution,
    this);

  m_cursorStart = editor->screenToEditorF(msg->position());
  calcPivot();
  editor->captureMouse();

  // Hide the mask (temporarily, until mouse-up event)
  m_maskVisible = document->isMaskVisible();
  if (m_maskVisible) {
    document->setMaskVisible(false);
    document->generateMaskBoundaries();
  }

  m_delayedMouseMove.onMouseDown(msg);
}

MovingCelState::~MovingCelState()
{
  cleanupPreview();
}

EditorState::LeaveAction MovingCelState::onLeaveState(Editor* editor, EditorState* newState)
{
  if (newState && newState->isTemporalState())
    return KeepState;

  if (!m_finished) {
    std::map<doc::frame_t, gfx::Region> smartDirtyByFrame;
    for (const auto& target : m_smartTargets) {
      for (const auto& fe : target.frames) {
        if (fe.previewBounds != fe.startBounds) {
          auto& rgn = smartDirtyByFrame[fe.frame];
          rgn |= gfx::Region(fe.previewBounds);
          rgn |= gfx::Region(fe.startBounds);
        }
      }
    }

    m_finished = true;
    cleanupPreview();
    restoreCelStartPosition();

    Doc* document = editor->document();
    if (m_maskVisible && document) {
      document->setMaskVisible(m_maskVisible);
      document->generateMaskBoundaries();
    }
    if (document && editor->sprite()) {
      for (const auto& [frame, rgn] : smartDirtyByFrame) {
        if (!rgn.isEmpty())
          document->notifySpritePixelsModified(editor->sprite(), rgn, frame);
      }
    }
    if (editor->hasCapture())
      editor->releaseMouse();
    editor->invalidate();
  }
  return DiscardState;
}

void MovingCelState::onBeforePopState(Editor* editor)
{
  if (!m_finished) {
    m_finished = true;
    cleanupPreview();
    restoreCelStartPosition();
  }
  StandbyState::onBeforePopState(editor);
}

bool MovingCelState::onMouseUp(Editor* editor, MouseMessage* msg)
{
  if (!msg->left())
    return true;
  if (m_finished)
    return true;

  m_delayedMouseMove.stopTimer();
  onCommitMouseMove(editor, editor->screenToEditorF(msg->position()));

  gfx::Point intOffset = intCelOffset();
  const bool snapToGrid = (Preferences::instance().selection.snapToGrid() &&
                           m_editor->docPref().grid.snap());
  if (snapToGrid)
    snapOffsetToGrid(intOffset);

  std::map<doc::frame_t, gfx::Region> smartDirtyByFrame;
  for (const auto& target : m_smartTargets) {
    for (const auto& fe : target.frames) {
      if (fe.previewBounds != fe.startBounds) {
        auto& rgn = smartDirtyByFrame[fe.frame];
        rgn |= gfx::Region(fe.previewBounds);
        rgn |= gfx::Region(fe.startBounds);
      }
    }
  }

  cleanupPreview();
  m_finished = true;

  Doc* document = editor->document();
  const bool normalModified = restoreCelStartPosition();
  const bool smartModified = (!m_smartTargets.empty() && intOffset != gfx::Point(0, 0));
  const bool modified = (normalModified || smartModified);

  if (modified) {
    {
      ContextWriter writer(m_reader, 1000);
      Tx tx(writer, Strings::tx_cel_movement(), ModifyDocument);
      DocApi api = document->getApi(tx);

      // Move normal/tilemap/reference cels
      for (Cel* cel : m_celList) {
        // Change reference layer with subpixel precision
        if (cel->layer()->isReference()) {
          gfx::RectF celBounds = cel->boundsF();
          celBounds.x += m_celOffset.x;
          celBounds.y += m_celOffset.y;
          if (m_scaled) {
            celBounds.w *= m_celScale.w;
            celBounds.h *= m_celScale.h;
          }
          if (snapToGrid)
            snapBoundsToGrid(celBounds);

          tx(new cmd::SetCelBoundsF(cel, celBounds));
        }
        else {
          api.setCelPosition(writer.sprite(), cel, cel->x() + intOffset.x, cel->y() + intOffset.y);
        }
      }

      // Move Smart Object cels persistently via UserData
      if (smartModified) {
        for (const auto& target : m_smartTargets) {
          auto* smartLayer = doc::get<doc::Layer>(target.layerId);
          if (!smartLayer || !smartLayer->isSmartObject() ||
              smartLayer->sprite() != writer.sprite() || !smartLayer->isVisibleHierarchy() ||
              !smartLayer->isEditableHierarchy() || !smartLayer->isMovable()) {
            continue;
          }
          auto* smart = static_cast<doc::LayerSmartObject*>(smartLayer);
          auto data = smart->userData();

          if (target.allFramesSelected) {
            auto& props = data.properties("smart_object");
            props["pos_x"] = LayerSmartObject::snap_affine(smart->position().x + intOffset.x);
            props["pos_y"] = LayerSmartObject::snap_affine(smart->position().y + intOffset.y);

            auto existingTransforms = LayerSmartObject::frameTransforms(data);
            for (auto& [f, tr] : existingTransforms) {
              tr.position.x = LayerSmartObject::snap_affine(tr.position.x + intOffset.x);
              tr.position.y = LayerSmartObject::snap_affine(tr.position.y + intOffset.y);
              smart->writeFrameTransform(data, f, tr);
            }
          }
          else {
            for (const auto& fe : target.frames) {
              auto tr = fe.startTransform;
              tr.position.x = LayerSmartObject::snap_affine(tr.position.x + intOffset.x);
              tr.position.y = LayerSmartObject::snap_affine(tr.position.y + intOffset.y);
              smart->writeFrameTransform(data, fe.frame, tr);
            }
          }
          tx(new cmd::SetUserData(smart, data, document));
        }
      }

      // Move selection if it was visible
      if (m_maskVisible) {
        // TODO Moving the mask when we move a ref layer (e.g. by
        //      m_celOffset=(0.5,0.5)) will not move the final
        //      position of the mask (so the ref layer is moved and
        //      the mask isn't).

        api.setMaskPosition(document->mask()->bounds().x + intOffset.x,
                            document->mask()->bounds().y + intOffset.y);
      }

      tx.commit();
    }

    // Redraw all editors. We've to notify all views about this
    // general update because MovingCelState::onMouseMove() redraws
    // only the cels in the current editor. And at this point we'd
    // like to update all the editors.
    document->notifyGeneralUpdate();
  }
  else {
    if (document && editor->sprite()) {
      for (const auto& [frame, rgn] : smartDirtyByFrame) {
        if (!rgn.isEmpty())
          document->notifySpritePixelsModified(editor->sprite(), rgn, frame);
      }
    }
    // Just a click in the current layer
    if (!m_moved && !m_scaled) {
      // Deselect the whole range if we are in "Auto Select Layer"
      if (editor->isAutoSelectLayer()) {
        App::instance()->timeline()->clearAndInvalidateRange();
      }
    }
  }

  // Restore the mask visibility.
  if (m_maskVisible) {
    document->setMaskVisible(m_maskVisible);
    document->generateMaskBoundaries();
  }

  editor->backToPreviousState();
  if (editor->hasCapture())
    editor->releaseMouse();
  editor->invalidate();
  return true;
}

bool MovingCelState::onMouseMove(Editor* editor, MouseMessage* msg)
{
  m_delayedMouseMove.onMouseMove(msg);

  // Use StandbyState implementation
  return StandbyState::onMouseMove(editor, msg);
}

bool MovingCelState::onMouseWheel(Editor* editor, MouseMessage* msg)
{
  gfx::Point delta;
  double dz = 0.0;
  const WheelAction action = resolveWheelAction(editor, msg, delta, dz);
  if (action == WheelAction::Frame || action == WheelAction::Layer ||
      action == WheelAction::ToolSameGroup || action == WheelAction::ToolOtherGroup) {
    return true;
  }
  return StandbyState::onMouseWheel(editor, msg);
}

void MovingCelState::calcPivot()
{
  // Get grid displacement from pivot point, for now hardcoded
  // to be relative to initial position
  m_fullBounds = calcFullBounds();
  m_pivot = gfx::PointF(0, 0);
  const gfx::RectF& gridBounds = m_editor->getSite().gridBounds();
  m_pivotOffset = gfx::PointF(gridBounds.size()) - (m_pivot - m_fullBounds.origin());
}

void MovingCelState::onCommitMouseMove(Editor* editor, const gfx::PointF& newCursorPos)
{
  if (m_finished)
    return;

  switch (m_handle) {
    case MovePixelsHandle:
      m_celOffset = newCursorPos - m_cursorStart;
      if (int(editor->getCustomizationDelegate()->getPressedKeyAction(
                KeyContext::TranslatingSelection) &
              KeyAction::LockAxis)) {
        if (ABS(m_celOffset.x) < ABS(m_celOffset.y)) {
          m_celOffset.x = 0;
        }
        else {
          m_celOffset.y = 0;
        }
      }
      if (!m_moved && intCelOffset() != gfx::Point(0, 0))
        m_moved = true;
      break;

    case ScaleSEHandle: {
      gfx::PointF delta(newCursorPos - m_cursorStart);
      m_celScale.w = 1.0 + (delta.x / m_celMainSize.w);
      m_celScale.h = 1.0 + (delta.y / m_celMainSize.h);
      if (m_celScale.w < 1.0 / m_celMainSize.w)
        m_celScale.w = 1.0 / m_celMainSize.w;
      if (m_celScale.h < 1.0 / m_celMainSize.h)
        m_celScale.h = 1.0 / m_celMainSize.h;

      if (int(
            editor->getCustomizationDelegate()->getPressedKeyAction(KeyContext::ScalingSelection) &
            KeyAction::MaintainAspectRatio)) {
        m_celScale.w = m_celScale.h = std::max(m_celScale.w, m_celScale.h);
      }

      m_scaled = true;
      break;
    }
  }

  gfx::Point intOffset = intCelOffset();
  bool snapToGrid = (Preferences::instance().selection.snapToGrid() &&
                     m_editor->docPref().grid.snap());
  if (snapToGrid)
    snapOffsetToGrid(intOffset);

  for (size_t i = 0; i < m_celList.size(); ++i) {
    Cel* cel = m_celList[i];
    gfx::RectF celBounds = m_celStarts[i];

    if (cel->layer()->isReference()) {
      celBounds.x += m_celOffset.x;
      celBounds.y += m_celOffset.y;
      m_moved = true;
      if (m_scaled) {
        celBounds.w *= m_celScale.w;
        celBounds.h *= m_celScale.h;
      }
      if (snapToGrid)
        snapBoundsToGrid(celBounds);

      cel->setBoundsF(celBounds);
    }
    else {
      celBounds.x += intOffset.x;
      celBounds.y += intOffset.y;
      cel->setBounds(gfx::Rect(celBounds));
    }
  }

  // Non-destructive live preview for Smart Object cels (keeps shared CelData
  // unmutated so unselected linked frames in onionskin/preview never shift).
  std::map<doc::frame_t, gfx::Region> smartDirtyByFrame;
  for (auto& target : m_smartTargets) {
    auto* layer = doc::get<doc::Layer>(target.layerId);
    if (!layer || !layer->isSmartObject() || layer->sprite() != editor->sprite())
      continue;
    auto* smart = static_cast<LayerSmartObject*>(layer);

    for (auto& fe : target.frames) {
      const gfx::Rect oldBounds = fe.previewBounds;
      const gfx::Point newPos = fe.startBounds.origin() + intOffset;
      fe.previewBounds = gfx::Rect(newPos, fe.startBounds.size());
      if (fe.origImage) {
        editor->renderEngine().addPreviewImage(
          smart, fe.frame, fe.origImage.get(), nullptr, newPos, smart->blendMode());
      }
      if (oldBounds != fe.previewBounds) {
        auto& rgn = smartDirtyByFrame[fe.frame];
        rgn |= gfx::Region(oldBounds);
        rgn |= gfx::Region(fe.previewBounds);
      }
    }
  }

  if (Doc* doc = editor->document()) {
    if (doc::Sprite* spr = editor->sprite()) {
      for (const auto& [frame, rgn] : smartDirtyByFrame) {
        if (!rgn.isEmpty())
          doc->notifySpritePixelsModified(spr, rgn, frame);
      }
    }
  }

  // Redraw the new cel position.
  editor->invalidate();

  // Redraw status bar with the new position of cels (without this the
  // previous position before this onCommitMouseMove() is still
  // displayed in the screen).
  editor->updateStatusBar();
}

bool MovingCelState::onKeyDown(Editor* editor, KeyMessage* msg)
{
  if (msg->scancode() == ui::kKeyEsc) {
    cancelDrag();
    return true;
  }
  // Do not call StandbyState::onKeyDown() so we don't start a
  // straight line when we are moving the cel with Ctrl and Shift key
  // is pressed.
  //
  // TODO maybe MovingCelState shouldn't be a StandbyState (the same
  // for several other states)
  return false;
}

bool MovingCelState::onUpdateStatusBar(Editor* editor)
{
  gfx::PointF pos = m_celOffset + m_cursorStart - gfx::PointF(editor->mainTilePosition());
  gfx::RectF fullBounds = calcFullBounds();
  std::string buf;

  if (m_hasReference) {
    buf = fmt::format(":pos: {:.2f} {:.2f}", pos.x, pos.y);
    if (m_scaled && m_cel) {
      buf += fmt::format(" :start: {:.2f} {:.2f}"
                         " :size: {:.2f} {:.2f} [{:.2f}% {:.2f}%]",
                         m_cel->boundsF().x,
                         m_cel->boundsF().y,
                         m_celScale.w * m_celMainSize.w,
                         m_celScale.h * m_celMainSize.h,
                         100.0 * m_celScale.w * m_celMainSize.w / m_cel->image()->width(),
                         100.0 * m_celScale.h * m_celMainSize.h / m_cel->image()->height());
    }
    else {
      buf += fmt::format(" :start: {:.2f} {:.2f} :size: {:.2f} {:.2f}"
                         " :delta: {:.2f} {:.2f}",
                         fullBounds.x,
                         fullBounds.y,
                         fullBounds.w,
                         fullBounds.h,
                         m_celOffset.x,
                         m_celOffset.y);
    }
  }
  else {
    gfx::Point intOffset = intCelOffset();
    fullBounds.floor();
    buf = fmt::format(":pos: {} {}"
                      " :start: {} {} :size: {} {}"
                      " :delta: {} {}",
                      int(pos.x),
                      int(pos.y),
                      int(fullBounds.x),
                      int(fullBounds.y),
                      int(fullBounds.w),
                      int(fullBounds.h),
                      intOffset.x,
                      intOffset.y);
  }

  StatusBar::instance()->setStatusText(0, buf);
  return true;
}

gfx::Point MovingCelState::intCelOffset() const
{
  return gfx::Point(int(std::round(m_celOffset.x)), int(std::round(m_celOffset.y)));
}

gfx::RectF MovingCelState::calcFullBounds() const
{
  gfx::RectF bounds;
  for (Cel* cel : m_celList) {
    if (cel->data()->hasBoundsF())
      bounds |= cel->boundsF();
    else
      bounds |= gfx::RectF(cel->bounds()).floor();
  }
  for (const auto& target : m_smartTargets) {
    for (const auto& fe : target.frames) {
      bounds |= gfx::RectF(fe.previewBounds);
    }
  }
  return bounds;
}

bool MovingCelState::smartPreviewBounds(const doc::ObjectId layerId,
                                        const doc::frame_t frame,
                                        gfx::Rect& outBounds) const
{
  for (const auto& target : m_smartTargets) {
    if (target.layerId == layerId) {
      for (const auto& fe : target.frames) {
        if (fe.frame == frame) {
          outBounds = fe.previewBounds;
          return true;
        }
      }
    }
  }
  return false;
}

void MovingCelState::snapOffsetToGrid(gfx::Point& offset) const
{
  const gfx::RectF& gridBounds = m_editor->getSite().gridBounds();
  const gfx::RectF displaceGrid(gridBounds.origin() + m_pivotOffset, gridBounds.size());
  offset = snap_to_grid(displaceGrid,
                        gfx::Point(m_fullBounds.origin() + offset),
                        PreferSnapTo::ClosestGridVertex) -
           m_fullBounds.origin();
}

void MovingCelState::snapBoundsToGrid(gfx::RectF& celBounds) const
{
  const gfx::RectF& gridBounds = m_editor->getSite().gridBounds();
  const gfx::RectF displaceGrid(gridBounds.origin() + m_pivotOffset, gridBounds.size());
  const gfx::PointF& origin = celBounds.origin();
  if (m_scaled) {
    gfx::PointF gridOffset(snap_to_grid(displaceGrid,
                                        gfx::Point(origin.x + celBounds.w, origin.y + celBounds.h),
                                        PreferSnapTo::ClosestGridVertex) -
                           origin);

    celBounds.w = std::max(gridBounds.w, gridOffset.x);
    celBounds.h = std::max(gridBounds.h, gridOffset.y);
  }
  else if (m_moved) {
    gfx::PointF gridOffset(
      snap_to_grid(displaceGrid, gfx::Point(origin), PreferSnapTo::ClosestGridVertex));

    celBounds.setOrigin(gridOffset);
  }
}

bool MovingCelState::restoreCelStartPosition() const
{
  bool modified = false;

  // Here we put back all cels into their original coordinates (so we
  // can add the undo information from the start position).
  for (size_t i = 0; i < m_celList.size(); ++i) {
    Cel* cel = m_celList[i];
    const gfx::RectF& celStart = m_celStarts[i];

    if (cel->layer()->isReference()) {
      if (cel->boundsF() != celStart) {
        cel->setBoundsF(celStart);
        modified = true;
      }
    }
    else {
      if (cel->bounds() != gfx::Rect(celStart)) {
        cel->setBounds(gfx::Rect(celStart));
        modified = true;
      }
    }
  }
  return modified;
}

void MovingCelState::cleanupPreview()
{
  if (!m_previewCleaned) {
    m_previewCleaned = true;
    m_delayedMouseMove.stopTimer();
    m_ctxConn.disconnect();
    if (m_editor && !m_smartTargets.empty())
      m_editor->renderEngine().removePreviewImage();
  }
}

void MovingCelState::cancelDrag()
{
  if (m_finished)
    return;

  std::map<doc::frame_t, gfx::Region> smartDirtyByFrame;
  for (const auto& target : m_smartTargets) {
    for (const auto& fe : target.frames) {
      if (fe.previewBounds != fe.startBounds) {
        auto& rgn = smartDirtyByFrame[fe.frame];
        rgn |= gfx::Region(fe.previewBounds);
        rgn |= gfx::Region(fe.startBounds);
      }
    }
  }

  m_finished = true;
  cleanupPreview();
  restoreCelStartPosition();

  if (m_editor) {
    Doc* document = m_editor->document();
    if (m_maskVisible && document) {
      document->setMaskVisible(m_maskVisible);
      document->generateMaskBoundaries();
    }
    if (document && m_editor->sprite()) {
      for (const auto& [frame, rgn] : smartDirtyByFrame) {
        if (!rgn.isEmpty())
          document->notifySpritePixelsModified(m_editor->sprite(), rgn, frame);
      }
    }
    m_editor->backToPreviousState();
    if (m_editor->hasCapture())
      m_editor->releaseMouse();
    m_editor->invalidate();
  }
}

void MovingCelState::onBeforeCommandExecution(CommandExecutionEvent& ev)
{
  if (ev.command()->id() == CommandId::Undo() || ev.command()->id() == CommandId::Redo() ||
      ev.command()->id() == CommandId::Cancel()) {
    cancelDrag();
  }
  ev.cancel();
}

} // namespace app
