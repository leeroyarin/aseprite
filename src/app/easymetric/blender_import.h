// Aseprite 2.0
// Copyright (C) 2026 Aseprite 2.0 contributors
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifndef APP_EASYMETRIC_BLENDER_IMPORT_H_INCLUDED
#define APP_EASYMETRIC_BLENDER_IMPORT_H_INCLUDED
#pragma once

#include "app/easymetric/model.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace app::easymetric {

// Importing .blend files (2026-12-30). The user's own Blender runs in the
// background with data/easymetric/blender_import.py, which plays every
// animation of the file (cloth included) and writes one GLB. The .blend stays
// the editable source and is never written.

struct BlendNote {
  std::string id;     // "easymetric_model.blend_note_...", takes one argument.
  std::string detail;
};

struct BlendReport {
  std::vector<BlendNote> notes;
  std::vector<std::string> clips;
  std::string blender; // Version that read the file.
};

// Path of a Blender executable: `preferred` if it exists, then the newest one
// installed in the usual places. Empty if there is none.
std::string findBlender(const std::string& preferred);

// The console program for a file picked by the user (blender-launcher.exe and
// Blender.app only start it). Empty if it isn't Blender.
std::string blenderProgram(const std::string& picked);

// Returns the GLB, or an empty vector if canceled. Throws ModelIssue.
std::vector<uint8_t> importBlend(const std::string& blender,
                                 const std::string& script,
                                 const std::string& blend,
                                 BlendReport& report,
                                 const std::function<void(double)>& progress,
                                 const Canceled& canceled);

} // namespace app::easymetric

#endif
