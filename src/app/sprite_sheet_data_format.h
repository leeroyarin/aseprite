// Aseprite
// Copyright (C) 2019  Igara Studio S.A.
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifndef APP_SPRITE_SHEET_DATA_FORMAT_H_INCLUDED
#define APP_SPRITE_SHEET_DATA_FORMAT_H_INCLUDED
#pragma once

namespace app {

// CharacterJson and EffectJson (Aseprite 2.0) group frames by tag nesting
// (base > persona > variant) under a "character" / "effect" object; see
// docs/aseprite2/PLAN.md. Values are stored as ints in preferences: append.
enum class SpriteSheetDataFormat {
  JsonHash,
  JsonArray,
  CharacterJson,
  EffectJson,
  Default = JsonHash
};

} // namespace app

#endif
