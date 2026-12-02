// Aseprite
// Copyright (C) 2020-2025  Igara Studio S.A.
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifndef APP_LAYER_UTILS_H_INCLUDED
#define APP_LAYER_UTILS_H_INCLUDED
#pragma once

#include "doc/cel_list.h"
#include "view/range.h"

#include <string>

namespace doc {
class Layer;
class Sprite;
} // namespace doc

namespace app {

class Editor;

// True if the active layer is locked (itself or its hierarchy),
// also, it sends a tip to the user 'Layer ... is locked'
bool layer_is_locked(Editor* editor);

std::string get_layer_path(const doc::Layer* layer);

// Expands LayerGroups in |range| only when none of the group's
// descendants are already present in range.selectedLayers().
void expand_range_groups(const doc::Sprite* sprite, view::RealRange& range);

// Returns unique editable pixel cels after expanding LayerGroups.
doc::CelList get_unique_cels_to_edit_pixels_expanded(const doc::Sprite* sprite,
                                                     const view::RealRange& range);

} // namespace app

#endif
