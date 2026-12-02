// Aseprite
// Copyright (C) 2026  Igara Studio S.A.
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifndef APP_UI_EDITOR_MOVING_SMART_OBJECT_STATE_H_INCLUDED
#define APP_UI_EDITOR_MOVING_SMART_OBJECT_STATE_H_INCLUDED
#pragma once

#include "app/context_access.h"
#include "app/ui/editor/delayed_mouse_move.h"
#include "app/ui/editor/standby_state.h"
#include "doc/blend_mode.h"
#include "doc/frame.h"
#include "doc/image_ref.h"
#include "doc/layer_smart_object.h"
#include "doc/object_id.h"
#include "gfx/point.h"
#include "gfx/rect.h"
#include "gfx/size.h"
#include "obs/connection.h"
#include "ui/timer.h"

#include <cstddef>
#include <vector>

namespace app {
class CommandExecutionEvent;
class Editor;

class MovingSmartObjectState : public StandbyState,
                               DelayedMouseMoveDelegate {
public:
  MovingSmartObjectState(Editor* editor,
                         const ui::MouseMessage* msg,
                         SmartHandle handle,
                         doc::LayerSmartObject* smart);
  ~MovingSmartObjectState() override;

  gfx::Rect previewBounds() const { return m_previewBounds; }
  doc::ObjectId smartLayerId() const { return m_layerId; }
  doc::frame_t smartFrame() const { return m_frame; }

  LeaveAction onLeaveState(Editor* editor, EditorState* newState) override;
  void onBeforePopState(Editor* editor) override;
  bool onMouseMove(Editor* editor, ui::MouseMessage* msg) override;
  bool onMouseUp(Editor* editor, ui::MouseMessage* msg) override;
  bool onMouseWheel(Editor* editor, ui::MouseMessage* msg) override;
  bool onSetCursor(Editor* editor, const gfx::Point& mouseScreenPos) override;
  bool onKeyDown(Editor* editor, ui::KeyMessage* msg) override;
  bool onUpdateStatusBar(Editor* editor) override;

  bool requireBrushPreview() override { return false; }
  bool allowLayerEdges() override { return false; }

private:
  struct FrameTarget {
    doc::ObjectId layerId = doc::NullId;
    doc::frame_t frame = 0;
    doc::LayerSmartObject::FrameTransform baseTransform;
    doc::LayerSmartObject::FrameTransform currentTransform;
  };

  struct LayerPreview {
    doc::ObjectId layerId = doc::NullId;
    size_t activeTargetIdx = 0;
    doc::ImageRef sourceImg;
    doc::ImageRef origCelImage;
    gfx::Point origCelPos;
    gfx::Rect origCelBounds;
    doc::ImageRef previewImg;
    gfx::Point previewPos;
    gfx::Rect previewBounds;
    doc::BlendMode blendMode = doc::BlendMode::NORMAL;
    bool hasSourceImg = false;
  };

  void updateTransform(Editor* editor, const gfx::PointF& spritePos);
  void onCommitMouseMove(Editor* editor, const gfx::PointF& spritePos) override;
  void onRenderTimer();
  void onBeforeCommandExecution(CommandExecutionEvent& ev);
  void cleanupPreview();
  void cancelDrag();

  ContextReader m_reader;
  Editor* m_editor;
  SmartHandle m_handle;
  doc::ObjectId m_layerId;
  doc::frame_t m_frame;
  DelayedMouseMove m_delayedMouseMove;
  ui::Timer m_renderTimer;
  gfx::PointF m_startPos;
  doc::LayerSmartObject::FrameTransform m_baseTransform;
  doc::LayerSmartObject::FrameTransform m_currentTransform;
  std::vector<FrameTarget> m_targets;
  std::vector<LayerPreview> m_layerPreviews;
  size_t m_anchorPreviewIdx = 0;
  gfx::Rect m_previewBounds;
  gfx::Size m_sourceSize;
  gfx::PointF m_pivot;
  bool m_moved = false;
  bool m_finished = false;
  bool m_previewCleaned = false;
  obs::scoped_connection m_ctxConn;
};

} // namespace app

#endif // APP_UI_EDITOR_MOVING_SMART_OBJECT_STATE_H_INCLUDED
