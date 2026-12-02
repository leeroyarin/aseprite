// Aseprite
// Copyright (C) 2021-2022 Igara Studio S.A.
// Copyright (C) 2001-2017  David Capello
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifndef APP_UI_EDITOR_MOVING_CEL_STATE_H_INCLUDED
#define APP_UI_EDITOR_MOVING_CEL_STATE_H_INCLUDED
#pragma once

#include "app/ui/editor/standby_state.h"

#include "app/context_access.h"
#include "app/ui/editor/delayed_mouse_move.h"
#include "app/ui/editor/handle_type.h"
#include "doc/cel_list.h"
#include "doc/frame.h"
#include "doc/image_ref.h"
#include "doc/layer_smart_object.h"
#include "doc/object_id.h"

#include <vector>

namespace doc {
class Cel;
}

namespace app {
class Editor;

struct MovingSmartTarget {
  struct FrameEntry {
    doc::frame_t frame;
    doc::Cel* cel;
    doc::ImageRef origImage;
    doc::LayerSmartObject::FrameTransform startTransform;
    gfx::Rect startBounds;
    gfx::Rect previewBounds;
  };
  doc::LayerSmartObject* layer = nullptr;
  doc::ObjectId layerId = doc::NullId;
  bool allFramesSelected = false;
  std::vector<FrameEntry> frames;
};

class MovingCelCollect {
public:
  MovingCelCollect(Editor* editor, Layer* layer);

  bool empty() const { return m_celList.empty() && m_smartTargets.empty(); }

  Cel* mainCel() const { return m_mainCel; }
  const CelList& celList() const { return m_celList; }
  const std::vector<MovingSmartTarget>& smartTargets() const { return m_smartTargets; }

private:
  Cel* m_mainCel;
  CelList m_celList;
  std::vector<MovingSmartTarget> m_smartTargets;
};

class MovingCelState : public StandbyState,
                       DelayedMouseMoveDelegate {
public:
  MovingCelState(Editor* editor,
                 const ui::MouseMessage* msg,
                 const HandleType handle,
                 const MovingCelCollect& collect);
  ~MovingCelState() override;

  LeaveAction onLeaveState(Editor* editor, EditorState* newState) override;
  void onBeforePopState(Editor* editor) override;
  bool onMouseUp(Editor* editor, ui::MouseMessage* msg) override;
  bool onMouseMove(Editor* editor, ui::MouseMessage* msg) override;
  bool onMouseWheel(Editor* editor, ui::MouseMessage* msg) override;
  bool onKeyDown(Editor* editor, ui::KeyMessage* msg) override;
  bool onUpdateStatusBar(Editor* editor) override;

  bool requireBrushPreview() override { return false; }
  bool allowLayerEdges() override { return m_smartTargets.empty(); }

  bool smartPreviewBounds(doc::ObjectId layerId, doc::frame_t frame, gfx::Rect& outBounds) const;

private:
  gfx::Point intCelOffset() const;
  gfx::RectF calcFullBounds() const;
  void calcPivot();
  bool restoreCelStartPosition() const;
  void snapOffsetToGrid(gfx::Point& offset) const;
  void snapBoundsToGrid(gfx::RectF& celBounds) const;
  void cleanupPreview();
  void cancelDrag();
  // ContextObserver
  void onBeforeCommandExecution(CommandExecutionEvent& ev);

  // DelayedMouseMoveDelegate impl
  void onCommitMouseMove(Editor* editor, const gfx::PointF& spritePos) override;

  ContextReader m_reader;
  DelayedMouseMove m_delayedMouseMove;
  Cel* m_cel;
  CelList m_celList;
  std::vector<gfx::RectF> m_celStarts;
  std::vector<MovingSmartTarget> m_smartTargets;
  gfx::RectF m_fullBounds;
  gfx::PointF m_cursorStart;
  gfx::PointF m_pivot;
  gfx::PointF m_pivotOffset;
  gfx::PointF m_celOffset;
  gfx::SizeF m_celMainSize;
  gfx::SizeF m_celScale;
  bool m_maskVisible;
  bool m_hasReference = false;
  bool m_moved = false;
  bool m_scaled = false;
  bool m_finished = false;
  bool m_previewCleaned = false;
  HandleType m_handle;
  Editor* m_editor;

  obs::scoped_connection m_ctxConn;
};

} // namespace app

#endif // APP_UI_EDITOR_MOVING_CEL_STATE_H_INCLUDED
