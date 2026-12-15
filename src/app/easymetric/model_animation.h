// Aseprite 2.0
// Copyright (C) 2026 Aseprite 2.0 contributors
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifndef APP_EASYMETRIC_MODEL_ANIMATION_H_INCLUDED
#define APP_EASYMETRIC_MODEL_ANIMATION_H_INCLUDED
#pragma once

#include "app/easymetric/model.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace app::easymetric {

// Adding skeletal animations to an imported GLB (2026-12-08). A motion file
// (Mixamo FBX) is read into world-space joint samples, retargeted onto the
// GLB's skin joints by name, and baked into the GLB as one more glTF
// animation. The project keeps storing a single GLB, so the new clip is saved,
// undone and exported like the model's own clips.

constexpr std::size_t kMaxFbxBytes = 64 * 1024 * 1024;

using Rotation = std::array<float, 4>; // x, y, z, w

// A skeleton animation sampled at a fixed rate. Positions and rotations are
// world space, right-handed and Y up; units are free (retargeting rescales the
// root motion by leg length).
struct SourceMotion {
  struct Joint {
    std::string name; // As written in the file, e.g. "mixamorig:LeftArm".
    Vec3 restPosition;
    Rotation restRotation{ 0, 0, 0, 1 };
    std::vector<Vec3> positions;     // One per frame.
    std::vector<Rotation> rotations; // One per frame.
  };
  std::vector<Joint> joints;
  double fps = 30;
  int frames = 0;
};

struct RetargetReport {
  int matched = 0;      // Target joints driven by the source motion.
  int targetJoints = 0; // Joints of the GLB skin.
  std::vector<std::string> unmatched;
};

// Normalized joint name used for matching: drops a namespace ("rig:"), a
// "mixamorig"/"mixamorig1_" prefix, separators and case.
// "mixamorig:LeftArm", "mixamorig1_LeftArm" and "LeftArm" all become "leftarm".
std::string humanoidKey(std::string_view name);

SourceMotion readFbxMotion(const std::vector<uint8_t>& bytes, const Canceled& canceled = {});

// Returns a copy of `glb` with one more animation, `name`, that drives the
// skin joints matching `motion`'s joints by humanoidKey(). Each joint follows
// the source joint's world-space rotation relative to its rest pose, after
// aligning facing and bone directions, so T-pose/A-pose and differently
// oriented rigs retarget too. Only the root joint (Hips) gets translation,
// scaled by the ratio of hip heights.
std::vector<uint8_t> addRetargetedClip(const std::vector<uint8_t>& glb,
                                       const SourceMotion& motion,
                                       const std::string& name,
                                       RetargetReport* report = nullptr,
                                       const Canceled& canceled = {});

// Returns a copy of `glb` without glTF animation `animation` (Clip::animation).
// Its key data stays in the binary chunk, unreferenced.
std::vector<uint8_t> removeAnimation(const std::vector<uint8_t>& glb, int animation);

// `wanted`, or "wanted (2)", "wanted (3)"... if a clip already has that name.
std::string uniqueClipName(const Model& model, const std::string& wanted);

} // namespace app::easymetric

#endif
