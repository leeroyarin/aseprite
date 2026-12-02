// Aseprite
// Copyright (C) 2026  Igara Studio S.A.
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "app/ui/editor/moving_smart_object_state.h"

#include "app/app.h"
#include "app/cmd/set_user_data.h"
#include "app/commands/command.h"
#include "app/console.h"
#include "app/doc.h"
#include "app/tx.h"
#include "app/ui/editor/editor.h"
#include "app/ui/editor/editor_render.h"
#include "app/ui/status_bar.h"
#include "app/ui/timeline/timeline.h"
#include "app/ui_context.h"
#include "doc/cel.h"
#include "doc/image.h"
#include "doc/layer.h"
#include "doc/object.h"
#include "doc/sprite.h"
#include "fmt/format.h"
#include "gfx/region.h"
#include "ui/keys.h"
#include "ui/message.h"
#include "view/range.h"

#include <algorithm>
#include <cmath>

namespace app {

using namespace ui;

MovingSmartObjectState::MovingSmartObjectState(Editor* editor,
                                               const MouseMessage* msg,
                                               SmartHandle handle,
                                               doc::LayerSmartObject* smart)
  : m_reader(UIContext::instance(), 500)
  , m_editor(editor)
  , m_handle(handle)
  , m_layerId(smart->id())
  , m_frame(editor->frame())
  , m_delayedMouseMove(this, editor, 5)
  , m_renderTimer(50)
  , m_startPos(editor->screenToEditorF(msg->position()))
  , m_baseTransform(smart->transformForFrame(m_frame))
  , m_currentTransform(m_baseTransform)
  , m_sourceSize(smart->sourceSize())
  , m_pivot(smart->pivot())
{
  if (m_sourceSize.w <= 0 || m_sourceSize.h <= 0) {
    if (const doc::Cel* c = smart->cel(m_frame); c && c->image())
      m_sourceSize = c->image()->size();
  }
  const Timeline* timeline = App::instance()->timeline();
  const bool rangeEnabled = (m_handle != SmartHandle::Move && timeline &&
                             timeline->isVisible() && timeline->realRange().enabled());

  const doc::Sprite* sprite = editor->sprite();
  const doc::frame_t totalFrames = (sprite ? sprite->totalFrames() : 0);

  std::vector<doc::LayerSmartObject*> targetLayers;
  std::vector<doc::frame_t> targetFrames;

  auto addUniqueLayer = [&](doc::Layer* l) {
    if (!l || !l->isSmartObject() || l->sprite() != sprite || !l->isVisibleHierarchy() ||
        !l->isEditableHierarchy() || !l->isMovable()) {
      return;
    }
    auto* sm = static_cast<doc::LayerSmartObject*>(l);
    if (std::find(targetLayers.begin(), targetLayers.end(), sm) == targetLayers.end())
      targetLayers.push_back(sm);
  };

  auto addUniqueFrame = [&](doc::frame_t f) {
    if (f < 0 || f >= totalFrames)
      return;
    if (std::find(targetFrames.begin(), targetFrames.end(), f) == targetFrames.end())
      targetFrames.push_back(f);
  };

  if (rangeEnabled && sprite) {
    view::RealRange range = timeline->realRange();
    range.convertToCels(sprite);

    const doc::SelectedLayers baseLayers = range.selectedLayers();
    doc::SelectedLayers extraChildren;
    for (doc::Layer* l : baseLayers) {
      if (l && l->isGroup()) {
        doc::LayerList childrenList;
        static_cast<doc::LayerGroup*>(l)->allLayers(childrenList);
        for (doc::Layer* child : childrenList)
          extraChildren.insert(child);
      }
    }
    if (!extraChildren.empty())
      range.selectLayers(extraChildren);

    for (doc::Layer* l : range.selectedLayers())
      addUniqueLayer(l);
    for (doc::frame_t f : range.selectedFrames())
      addUniqueFrame(f);
  }

  // Always include the anchor (smart, m_frame)
  addUniqueLayer(smart);
  addUniqueFrame(m_frame);

  for (doc::LayerSmartObject* sm : targetLayers) {
    size_t activeIdx = std::string::npos;
    for (doc::frame_t f : targetFrames) {
      if (!sm->cel(f))
        continue;

      FrameTarget ft;
      ft.layerId = sm->id();
      ft.frame = f;
      ft.baseTransform = sm->transformForFrame(f);
      ft.currentTransform = ft.baseTransform;
      const size_t idx = m_targets.size();
      m_targets.push_back(ft);
      if (f == m_frame)
        activeIdx = idx;
    }

    if (activeIdx != std::string::npos) {
      LayerPreview lp;
      lp.layerId = sm->id();
      lp.activeTargetIdx = activeIdx;
      lp.blendMode = sm->blendMode();
      if (const doc::Cel* cel = sm->cel(m_frame)) {
        lp.origCelImage = cel->imageRef();
        lp.origCelPos = cel->position();
        lp.origCelBounds = cel->bounds();
      }
      lp.previewImg = lp.origCelImage;
      lp.previewPos = lp.origCelPos;
      lp.previewBounds = lp.origCelBounds;
      lp.sourceImg = sm->compositeSourceFrame(sm->mapTimelineFrame(m_frame));
      lp.hasSourceImg = (lp.sourceImg != nullptr);
      if (!lp.sourceImg)
        lp.sourceImg = lp.origCelImage;

      if (sm->id() == m_layerId) {
        m_anchorPreviewIdx = m_layerPreviews.size();
        m_previewBounds = lp.previewBounds;
      }
      m_layerPreviews.push_back(std::move(lp));
    }
  }

  m_renderTimer.Tick.connect([this] { onRenderTimer(); });
  m_ctxConn = UIContext::instance()->BeforeCommandExecution.connect(
    &MovingSmartObjectState::onBeforeCommandExecution,
    this);

  m_delayedMouseMove.onMouseDown(msg);
  editor->captureMouse();
}

MovingSmartObjectState::~MovingSmartObjectState()
{
  cleanupPreview();
}

EditorState::LeaveAction MovingSmartObjectState::onLeaveState(Editor* editor, EditorState* newState)
{
  if (newState && newState->isTemporalState())
    return KeepState;

  if (!m_finished) {
    gfx::Region dirtyRegion;
    for (auto& lp : m_layerPreviews) {
      dirtyRegion |= gfx::Region(lp.previewBounds);
      dirtyRegion |= gfx::Region(lp.origCelBounds);
      lp.previewBounds = lp.origCelBounds;
      lp.previewImg = lp.origCelImage;
      lp.previewPos = lp.origCelPos;
    }
    if (m_anchorPreviewIdx < m_layerPreviews.size())
      m_previewBounds = m_layerPreviews[m_anchorPreviewIdx].origCelBounds;

    m_finished = true;
    cleanupPreview();

    if (m_editor && m_editor->document() && m_editor->sprite()) {
      if (!dirtyRegion.isEmpty())
        m_editor->document()->notifySpritePixelsModified(m_editor->sprite(), dirtyRegion, m_frame);
      m_editor->invalidate();
    }
  }
  return DiscardState;
}

void MovingSmartObjectState::onBeforePopState(Editor* editor)
{
  m_finished = true;
  cleanupPreview();
  StandbyState::onBeforePopState(editor);
}

bool MovingSmartObjectState::onMouseMove(Editor* editor, MouseMessage* msg)
{
  if (m_delayedMouseMove.onMouseMove(msg) && m_handle != SmartHandle::Move)
    m_renderTimer.start();

  editor->updateStatusBar();
  return true;
}

bool MovingSmartObjectState::onMouseUp(Editor* editor, MouseMessage* msg)
{
  if (!msg->left())
    return true;
  if (m_finished)
    return true;

  m_delayedMouseMove.stopTimer();
  m_renderTimer.stop();

  const gfx::PointF finalSpritePos = editor->screenToEditorF(msg->position());
  updateTransform(editor, finalSpritePos);

  gfx::Region dirtyRegion;
  for (const auto& lp : m_layerPreviews) {
    if (lp.previewBounds != lp.origCelBounds) {
      dirtyRegion |= gfx::Region(lp.previewBounds);
      dirtyRegion |= gfx::Region(lp.origCelBounds);
    }
  }

  cleanupPreview();
  m_finished = true;

  const bool shouldCommit =
    (m_moved && std::any_of(m_targets.begin(), m_targets.end(), [](const FrameTarget& t) {
       return t.currentTransform != t.baseTransform;
     }));

  if (shouldCommit) {
    try {
      {
        ContextWriter writer(m_reader, 1000);
        Tx tx(writer, "Transform Smart Object Frame", ModifyDocument);
        std::vector<doc::ObjectId> processedLayers;

        for (size_t i = 0; i < m_targets.size(); ++i) {
          const doc::ObjectId lid = m_targets[i].layerId;
          if (std::find(processedLayers.begin(), processedLayers.end(), lid) !=
              processedLayers.end()) {
            continue;
          }
          processedLayers.push_back(lid);

          auto* layer = doc::get<doc::Layer>(lid);
          if (!layer || !layer->isSmartObject() || layer->sprite() != editor->sprite() ||
              !layer->isVisibleHierarchy() || !layer->isEditableHierarchy() ||
              !layer->isMovable()) {
            continue;
          }
          auto* smart = static_cast<doc::LayerSmartObject*>(layer);
          auto data = smart->userData();
          bool layerModified = false;

          for (size_t j = i; j < m_targets.size(); ++j) {
            const auto& t = m_targets[j];
            if (t.layerId == lid && t.currentTransform != t.baseTransform) {
              smart->writeFrameTransform(data, t.frame, t.currentTransform);
              layerModified = true;
            }
          }
          if (layerModified)
            tx(new cmd::SetUserData(smart, data, editor->document()));
        }
        tx.commit();
      }
      editor->document()->notifyGeneralUpdate();
    }
    catch (const std::exception& e) {
      Console::showException(e);
    }
  }
  else if (editor->document() && editor->sprite() && !dirtyRegion.isEmpty()) {
    editor->document()->notifySpritePixelsModified(editor->sprite(), dirtyRegion, m_frame);
  }

  editor->backToPreviousState();
  editor->invalidate();
  return true;
}

bool MovingSmartObjectState::onMouseWheel(Editor* editor, MouseMessage* msg)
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

bool MovingSmartObjectState::onSetCursor(Editor* editor, const gfx::Point& mouseScreenPos)
{
  editor->showMouseCursor(kMoveCursor);
  return true;
}

bool MovingSmartObjectState::onKeyDown(Editor* editor, KeyMessage* msg)
{
  if (msg->scancode() == ui::kKeyEsc) {
    cancelDrag();
    return true;
  }
  return false;
}

bool MovingSmartObjectState::onUpdateStatusBar(Editor* editor)
{
  const gfx::PointF delta = m_currentTransform.position - m_baseTransform.position;

  std::string buf;
  if (m_handle == SmartHandle::Move) {
    buf = fmt::format(":pos: {} {} :start: {} {} :size: {} {} :delta: {} {}",
                      int(std::floor(m_currentTransform.position.x)),
                      int(std::floor(m_currentTransform.position.y)),
                      m_previewBounds.x,
                      m_previewBounds.y,
                      m_previewBounds.w,
                      m_previewBounds.h,
                      int(std::round(delta.x)),
                      int(std::round(delta.y)));
  }
  else if (m_handle == SmartHandle::Rotate) {
    buf = fmt::format(":pos: {} {} :size: {} {} :angle: {:.1f}",
                      m_previewBounds.x,
                      m_previewBounds.y,
                      m_previewBounds.w,
                      m_previewBounds.h,
                      m_currentTransform.angle);
  }
  else {
    buf = fmt::format(":pos: {} {} :size: {} {} [{:.02f}% {:.02f}%]",
                      m_previewBounds.x,
                      m_previewBounds.y,
                      m_previewBounds.w,
                      m_previewBounds.h,
                      100.0 * m_currentTransform.scale.x,
                      100.0 * m_currentTransform.scale.y);
  }

  StatusBar::instance()->setStatusText(0, buf);
  return true;
}

void MovingSmartObjectState::updateTransform(Editor* editor, const gfx::PointF& spritePos)
{
  if (spritePos != m_startPos)
    m_moved = true;

  const gfx::PointF tileOffset(editor->mainTilePosition());
  const gfx::PointF startSprite = m_startPos - tileOffset;
  const gfx::PointF curSprite = spritePos - tileOffset;
  const gfx::PointF offset(m_sourceSize.w * m_pivot.x, m_sourceSize.h * m_pivot.y);
  const gfx::PointF pivot = m_baseTransform.position + offset;
  const gfx::PointF before = startSprite - pivot;
  const gfx::PointF after = curSprite - pivot;

  double deltaAngle = 0.0;
  double scaleRatio = 1.0;
  bool applyScale = false;

  if (m_handle == SmartHandle::Rotate) {
    deltaAngle = (std::atan2(after.y, after.x) - std::atan2(before.y, before.x)) *
                 (180.0 / 3.141592653589793);
  }
  else if (m_handle == SmartHandle::Scale) {
    const double initial = std::hypot(before.x, before.y);
    if (initial > 0.001) {
      scaleRatio = std::clamp(std::hypot(after.x, after.y) / initial, 0.05, 16.0);
      applyScale = true;
    }
  }

  auto layerHasSource = [&](doc::ObjectId lid) -> bool {
    for (const auto& lp : m_layerPreviews) {
      if (lp.layerId == lid)
        return lp.hasSourceImg;
    }
    return false;
  };

  for (auto& t : m_targets) {
    t.currentTransform = t.baseTransform;
    if (m_handle == SmartHandle::Move) {
      t.currentTransform.position += (spritePos - m_startPos);
    }
    else if (layerHasSource(t.layerId)) {
      if (m_handle == SmartHandle::Rotate) {
        t.currentTransform.angle = t.baseTransform.angle + deltaAngle;
      }
      else if (m_handle == SmartHandle::Scale && applyScale) {
        t.currentTransform.scale.x = std::copysign(
          std::clamp(std::abs(t.baseTransform.scale.x) * scaleRatio, 0.01, 64.0),
          t.baseTransform.scale.x);
        t.currentTransform.scale.y = std::copysign(
          std::clamp(std::abs(t.baseTransform.scale.y) * scaleRatio, 0.01, 64.0),
          t.baseTransform.scale.y);
      }
    }
  }

  if (m_anchorPreviewIdx < m_layerPreviews.size()) {
    const size_t idx = m_layerPreviews[m_anchorPreviewIdx].activeTargetIdx;
    if (idx < m_targets.size())
      m_currentTransform = m_targets[idx].currentTransform;
  }
}

void MovingSmartObjectState::onCommitMouseMove(Editor* editor, const gfx::PointF& spritePos)
{
  if (m_finished)
    return;

  updateTransform(editor, spritePos);

  gfx::Region dirtyRegion;
  for (auto& lp : m_layerPreviews) {
    auto* layer = doc::get<doc::Layer>(lp.layerId);
    if (!layer || !layer->isSmartObject() || layer->sprite() != editor->sprite())
      continue;
    auto* smart = static_cast<doc::LayerSmartObject*>(layer);

    const auto& tr = m_targets[lp.activeTargetIdx].currentTransform;
    if (m_handle == SmartHandle::Move) {
      lp.previewImg = lp.origCelImage;
      if (lp.hasSourceImg) {
        lp.previewPos = smart->calcTransformedCelPosition(
          lp.sourceImg->width(), lp.sourceImg->height(), tr);
      }
      else {
        const auto& baseTr = m_targets[lp.activeTargetIdx].baseTransform;
        const gfx::Point delta(
          static_cast<int>(std::floor(tr.position.x)) -
            static_cast<int>(std::floor(baseTr.position.x)),
          static_cast<int>(std::floor(tr.position.y)) -
            static_cast<int>(std::floor(baseTr.position.y)));
        lp.previewPos = lp.origCelPos + delta;
      }
    }
    else if (lp.hasSourceImg && lp.sourceImg) {
      doc::ImageRef dstImg;
      gfx::Point celPos;
      if (smart->renderTransformedImage(
            lp.sourceImg.get(), dstImg, celPos, tr, /*fastMode=*/true) &&
          dstImg) {
        lp.previewImg = dstImg;
        lp.previewPos = celPos;
      }
    }

    const gfx::Rect oldBounds = lp.previewBounds;
    lp.previewBounds =
      (lp.previewImg ? gfx::Rect(lp.previewPos, lp.previewImg->size()) : lp.origCelBounds);

    if (lp.previewImg) {
      editor->renderEngine().addPreviewImage(
        smart, m_frame, lp.previewImg.get(), nullptr, lp.previewPos, lp.blendMode);
    }

    dirtyRegion |= gfx::Region(oldBounds);
    dirtyRegion |= gfx::Region(lp.previewBounds);
  }

  if (m_handle != SmartHandle::Move)
    m_renderTimer.start();

  if (m_anchorPreviewIdx < m_layerPreviews.size())
    m_previewBounds = m_layerPreviews[m_anchorPreviewIdx].previewBounds;

  if (!dirtyRegion.isEmpty()) {
    if (Doc* doc = editor->document()) {
      if (doc::Sprite* spr = editor->sprite())
        doc->notifySpritePixelsModified(spr, dirtyRegion, m_frame);
    }
  }

  editor->invalidate();
  editor->updateStatusBar();
}

void MovingSmartObjectState::onRenderTimer()
{
  m_renderTimer.stop();
  if (m_finished || !m_editor || !m_editor->sprite() || m_handle == SmartHandle::Move)
    return;

  gfx::Region dirtyRegion;
  for (auto& lp : m_layerPreviews) {
    if (!lp.hasSourceImg || !lp.sourceImg)
      continue;

    auto* layer = doc::get<doc::Layer>(lp.layerId);
    if (!layer || !layer->isSmartObject() || layer->sprite() != m_editor->sprite())
      continue;
    auto* smart = static_cast<doc::LayerSmartObject*>(layer);

    const auto& tr = m_targets[lp.activeTargetIdx].currentTransform;
    doc::ImageRef refinedImg;
    gfx::Point refinedPos;
    if (!smart->renderTransformedImage(
          lp.sourceImg.get(), refinedImg, refinedPos, tr, /*fastMode=*/false) ||
        !refinedImg) {
      continue;
    }

    const gfx::Rect oldBounds = lp.previewBounds;
    lp.previewImg = refinedImg;
    lp.previewPos = refinedPos;
    lp.previewBounds = gfx::Rect(lp.previewPos, lp.previewImg->size());

    m_editor->renderEngine().addPreviewImage(
      smart, m_frame, lp.previewImg.get(), nullptr, lp.previewPos, lp.blendMode);

    dirtyRegion |= gfx::Region(oldBounds);
    dirtyRegion |= gfx::Region(lp.previewBounds);
  }

  if (m_anchorPreviewIdx < m_layerPreviews.size())
    m_previewBounds = m_layerPreviews[m_anchorPreviewIdx].previewBounds;

  if (!dirtyRegion.isEmpty()) {
    if (Doc* doc = m_editor->document()) {
      if (doc::Sprite* spr = m_editor->sprite())
        doc->notifySpritePixelsModified(spr, dirtyRegion, m_frame);
    }
  }
  m_editor->invalidate();
}

void MovingSmartObjectState::onBeforeCommandExecution(CommandExecutionEvent& ev)
{
  if (ev.command()->id() == CommandId::Undo() || ev.command()->id() == CommandId::Redo() ||
      ev.command()->id() == CommandId::Cancel()) {
    cancelDrag();
  }
  ev.cancel();
}

void MovingSmartObjectState::cleanupPreview()
{
  if (!m_previewCleaned) {
    m_previewCleaned = true;
    m_delayedMouseMove.stopTimer();
    m_renderTimer.stop();
    m_ctxConn.disconnect();
    if (m_editor) {
      m_editor->renderEngine().removePreviewImage();
      if (m_editor->hasCapture())
        m_editor->releaseMouse();
    }
  }
}

void MovingSmartObjectState::cancelDrag()
{
  if (m_finished)
    return;

  gfx::Region dirtyRegion;
  for (auto& lp : m_layerPreviews) {
    dirtyRegion |= gfx::Region(lp.previewBounds);
    dirtyRegion |= gfx::Region(lp.origCelBounds);
    lp.previewBounds = lp.origCelBounds;
    lp.previewImg = lp.origCelImage;
    lp.previewPos = lp.origCelPos;
  }
  if (m_anchorPreviewIdx < m_layerPreviews.size())
    m_previewBounds = m_layerPreviews[m_anchorPreviewIdx].origCelBounds;

  m_finished = true;
  m_moved = false;
  cleanupPreview();

  if (m_editor) {
    if (Doc* doc = m_editor->document()) {
      if (doc::Sprite* spr = m_editor->sprite(); spr && !dirtyRegion.isEmpty())
        doc->notifySpritePixelsModified(spr, dirtyRegion, m_frame);
    }
    m_editor->backToPreviousState();
    m_editor->invalidate();
  }
}

} // namespace app
