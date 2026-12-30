// Aseprite 2.0
// Copyright (C) 2026 Aseprite 2.0 contributors
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#define TEST_APP
#include "tests/app_test.h"

#include "app/context.h"
#include "app/doc.h"
#include "app/doc_undo.h"
#include "app/easymetric/model.h"
#include "app/easymetric/model_animation.h"
#include "app/easymetric/model_project.h"
#include "app/file/file.h"
#include "app/tx.h"
#include "base/convert_to.h"
#include "base/fs.h"
#include "doc/cel.h"
#include "doc/image.h"
#include "doc/layer.h"
#include "doc/primitives.h"
#include "doc/sprite.h"
#include "doc/tag.h"
#include "doc/tags.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <limits>
#include <png.h>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace app::easymetric;

void word(std::vector<uint8_t>& bytes, uint32_t value)
{
  for (int i = 0; i < 4; ++i)
    bytes.push_back(uint8_t(value >> (i * 8)));
}

void floats(std::vector<uint8_t>& data, std::initializer_list<float> values)
{
  for (float value : values) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    word(data, bits);
  }
}

std::vector<uint8_t> glb(std::string json, std::vector<uint8_t> binary)
{
  while (json.size() % 4)
    json += ' ';
  while (binary.size() % 4)
    binary.push_back(0);
  std::vector<uint8_t> result;
  word(result, 0x46546c67);
  word(result, 2);
  word(result, uint32_t(28 + json.size() + binary.size()));
  word(result, uint32_t(json.size()));
  word(result, 0x4e4f534a);
  result.insert(result.end(), json.begin(), json.end());
  word(result, uint32_t(binary.size()));
  word(result, 0x004e4942);
  result.insert(result.end(), binary.begin(), binary.end());
  return result;
}

std::vector<uint8_t> riggedTriangle(bool external = false,
                                    std::size_t size = 40960,
                                    Vec3 travel = { 0.6f, 0, 0 })
{
  std::vector<uint8_t> data;
  floats(data, { -1, -1, 0, 1, -1, 0, -0.6f, 1, 0 });
  data.resize(48);
  floats(data, { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 });
  floats(data, { 0, 1 });
  floats(data, { 0, 0, 0, travel.x, travel.y, travel.z });
  data.resize(size);
  const std::string uri = external ? R"("uri":"missing.bin",)" : "";
  return glb(
    R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,1]}],
        "nodes":[{"mesh":0,"skin":0},{}],"skins":[{"joints":[1]}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2}}]}],
        "animations":[{"name":"Slide","samplers":[{"input":3,"output":4}],
                        "channels":[{"sampler":0,"target":{"node":1,"path":"translation"}}]}],
        "buffers":[{)" +
      uri + R"("byteLength":)" + std::to_string(size) + R"(}],
        "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},
                       {"buffer":0,"byteOffset":36,"byteLength":12},
                       {"buffer":0,"byteOffset":48,"byteLength":48},
                       {"buffer":0,"byteOffset":96,"byteLength":8},
                       {"buffer":0,"byteOffset":104,"byteLength":24}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",
                      "min":[-1,-1,0],"max":[1,1,0]},
                     {"bufferView":1,"componentType":5121,"count":3,"type":"VEC4"},
                     {"bufferView":2,"componentType":5126,"count":3,"type":"VEC4"},
                     {"bufferView":3,"componentType":5126,"count":2,"type":"SCALAR",
                      "min":[0],"max":[1]},
                     {"bufferView":4,"componentType":5126,"count":2,"type":"VEC3"}]})",
    std::move(data));
}

// A triangle bound to one joint, with four morph targets that slide it by
// 0.25, 0.5, 0.75 and 1. The "Cloth" clip shows them one per key (sparse,
// one-hot weights, as the Blender importer writes them) while the joint
// travels `joint` times as far.
std::vector<uint8_t> morphedTriangle(float joint, float seconds = 1)
{
  std::vector<uint8_t> data;
  floats(data, { -1, -1, 0, 1, -1, 0, -0.6f, 1, 0 });                     // 0
  data.resize(48);                                                       // 36: joints
  floats(data, { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 });                   // 48: weights
  for (int i = 0; i < 5; ++i)                                            // 96: times
    floats(data, { 0.25f * i * seconds });
  for (int i = 0; i < 5; ++i)                                            // 116: joint
    floats(data, { joint * 0.25f * i, 0, 0 });
  for (int i = 1; i < 5; ++i)                                            // 176: targets
    for (int v = 0; v < 3; ++v)
      floats(data, { 0.25f * i, 0, 0 });
  for (uint32_t index : { 4, 9, 14, 19 })                                // 320: sparse weights
    word(data, index);
  floats(data, { 1, 1, 1, 1 });                                          // 336
  std::string targets, accessors;
  for (int i = 0; i < 4; ++i) {
    targets += (i ? "," : "") + std::string(R"({"POSITION":)") + std::to_string(5 + i) + "}";
    accessors += R"({"bufferView":5,"byteOffset":)" + std::to_string(36 * i) +
                 R"(,"componentType":5126,"count":3,"type":"VEC3"},)";
  }
  return glb(
    R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,1]}],
        "nodes":[{"mesh":0,"skin":0},{}],"skins":[{"joints":[1]}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2},
                                  "targets":[)" +
      targets + R"(]}]}],
        "animations":[{"name":"Cloth","samplers":[{"input":3,"output":4},{"input":3,"output":9}],
                        "channels":[{"sampler":0,"target":{"node":1,"path":"translation"}},
                                    {"sampler":1,"target":{"node":0,"path":"weights"}}]}],
        "buffers":[{"byteLength":352}],
        "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},
                       {"buffer":0,"byteOffset":36,"byteLength":12},
                       {"buffer":0,"byteOffset":48,"byteLength":48},
                       {"buffer":0,"byteOffset":96,"byteLength":20},
                       {"buffer":0,"byteOffset":116,"byteLength":60},
                       {"buffer":0,"byteOffset":176,"byteLength":144},
                       {"buffer":0,"byteOffset":320,"byteLength":16},
                       {"buffer":0,"byteOffset":336,"byteLength":16}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",
                      "min":[-1,-1,0],"max":[1,1,0]},
                     {"bufferView":1,"componentType":5121,"count":3,"type":"VEC4"},
                     {"bufferView":2,"componentType":5126,"count":3,"type":"VEC4"},
                     {"bufferView":3,"componentType":5126,"count":5,"type":"SCALAR",
                      "min":[0],"max":[)" +
      std::to_string(seconds) + R"(]},
                     {"bufferView":4,"componentType":5126,"count":5,"type":"VEC3"},)" +
      accessors + R"({"componentType":5126,"count":20,"type":"SCALAR",
                      "sparse":{"count":4,"indices":{"bufferView":6,"componentType":5125},
                                "values":{"bufferView":7}}}]})",
    std::move(data));
}

int firstOpaqueX(const Image& image)
{
  int result = image.width;
  for (int y = 0; y < image.height; ++y)
    for (int x = 0; x < image.width; ++x)
      if (image.rgba[(y * image.width + x) * 4 + 3])
        result = std::min(result, x);
  return result;
}

uint8_t pixelRed(const Image& image, int x, int y)
{
  return image.rgba[(std::size_t(y) * image.width + x) * 4];
}

uint8_t pixelAlpha(const Image& image, int x, int y)
{
  return image.rgba[(std::size_t(y) * image.width + x) * 4 + 3];
}

std::vector<uint8_t> shadowTestScene()
{
  // Two quads facing +Z:
  // 0..3: Receiver quad at z = 0, x in [-1, 1], y in [-1, 1]
  // 4..7: Occluder quad at z = 0.5, x in [0.1, 0.5], y in [-0.4, 0.4]
  std::vector<uint8_t> data;
  floats(data,
         { -1.0f, -1.0f, 0.0f, 1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 0.0f, -1.0f, 1.0f, 0.0f,
           0.1f,  -0.4f, 0.5f, 0.5f, -0.4f, 0.5f, 0.5f, 0.4f, 0.5f, 0.1f,  0.4f, 0.5f });
  floats(data,
         { 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1,
           0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1 });
  const std::vector<uint32_t> indices = { 0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7 };
  for (uint32_t idx : indices)
    word(data, idx);
  return glb(
    R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1},"indices":2}]}],
        "buffers":[{"byteLength":240}],
        "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":96},
                       {"buffer":0,"byteOffset":96,"byteLength":96},
                       {"buffer":0,"byteOffset":192,"byteLength":48}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":8,"type":"VEC3",
                      "min":[-1,-1,0],"max":[1,1,0.5]},
                     {"bufferView":1,"componentType":5126,"count":8,"type":"VEC3"},
                     {"bufferView":2,"componentType":5125,"count":12,"type":"SCALAR"}]})",
    std::move(data));
}

int lastOpaqueX(const Image& image)
{
  int result = -1;
  for (int y = 0; y < image.height; ++y)
    for (int x = 0; x < image.width; ++x)
      if (image.rgba[(y * image.width + x) * 4 + 3])
        result = std::max(result, x);
  return result;
}

int firstOpaqueY(const Image& image)
{
  for (int y = 0; y < image.height; ++y)
    for (int x = 0; x < image.width; ++x)
      if (image.rgba[(y * image.width + x) * 4 + 3])
        return y;
  return image.height;
}

// A T-pose humanoid with Mixamo joint names (no prefix), facing +Z, one
// small triangle bound to each joint. Rest rotations are identity.
struct HumanoidJoint {
  const char* name;
  int parent; // Index into kHumanoid, -1 = Armature.
  Vec3 world;
};
const HumanoidJoint kHumanoid[] = {
  { "Hips",         -1, { 0, 1, 0 }          },
  { "Spine",        0,  { 0, 1.2f, 0 }       },
  { "Head",         1,  { 0, 1.6f, 0 }       },
  { "LeftUpLeg",    0,  { 0.1f, 1, 0 }       },
  { "LeftLeg",      3,  { 0.1f, 0.5f, 0 }    },
  { "LeftFoot",     4,  { 0.1f, 0.05f, 0 }   },
  { "RightUpLeg",   0,  { -0.1f, 1, 0 }      },
  { "RightLeg",     6,  { -0.1f, 0.5f, 0 }   },
  { "RightFoot",    7,  { -0.1f, 0.05f, 0 }  },
  { "LeftArm",      1,  { 0.15f, 1.45f, 0 }  },
  { "LeftForeArm",  9,  { 0.4f, 1.45f, 0 }   },
  { "LeftHand",     10, { 0.65f, 1.45f, 0 }  },
  { "RightArm",     1,  { -0.15f, 1.45f, 0 } },
  { "RightForeArm", 12, { -0.4f, 1.45f, 0 }  },
  { "RightHand",    13, { -0.65f, 1.45f, 0 } },
};
constexpr int kHumanoidJoints = int(std::size(kHumanoid));

std::vector<uint8_t> humanoidGlb()
{
  // Nodes: 0 Armature, 1..15 joints, 16 skinned mesh.
  std::vector<uint8_t> data;
  Vec3 lo{ 1e9f, 1e9f, 1e9f }, hi{ -1e9f, -1e9f, -1e9f };
  const float s = 0.04f;
  for (const auto& joint : kHumanoid) {
    const Vec3 p = joint.world;
    for (const Vec3 v : { Vec3{ p.x - s, p.y - s, p.z },
                          Vec3{ p.x + s, p.y - s, p.z },
                          Vec3{ p.x, p.y + s, p.z } }) {
      floats(data, { v.x, v.y, v.z });
      lo = { std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z) };
      hi = { std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z) };
    }
  }
  const std::size_t positions = data.size();
  for (int j = 0; j < kHumanoidJoints; ++j)
    for (int k = 0; k < 3; ++k) {
      data.push_back(uint8_t(j));
      data.push_back(0);
      data.push_back(0);
      data.push_back(0);
    }
  const std::size_t joints = data.size() - positions;
  for (int i = 0; i < kHumanoidJoints * 3; ++i)
    floats(data, { 1, 0, 0, 0 });
  const std::size_t weights = data.size() - positions - joints;
  for (const auto& joint : kHumanoid) {
    const Vec3 p = joint.world;
    floats(data, { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -p.x, -p.y, -p.z, 1 });
  }
  const std::size_t binds = data.size() - positions - joints - weights;
  const std::size_t total = data.size(); // Read before glb() takes `data`.

  const auto num = [](float v) { return std::to_string(v); };
  std::string nodes = R"({"name":"Armature","children":[)";
  for (int j = 0; j < kHumanoidJoints; ++j)
    if (kHumanoid[j].parent < 0)
      nodes += std::to_string(j + 1) + ",";
  nodes.back() = ']';
  nodes += "}";
  std::string jointList;
  for (int j = 0; j < kHumanoidJoints; ++j) {
    const auto& joint = kHumanoid[j];
    const Vec3 parent = joint.parent >= 0 ? kHumanoid[joint.parent].world : Vec3{};
    std::string children;
    for (int c = 0; c < kHumanoidJoints; ++c)
      if (kHumanoid[c].parent == j)
        children += (children.empty() ? "" : ",") + std::to_string(c + 1);
    nodes += std::string(R"(,{"name":")") + joint.name + R"(","translation":[)" +
             num(joint.world.x - parent.x) + "," + num(joint.world.y - parent.y) + "," +
             num(joint.world.z - parent.z) + "]" +
             (children.empty() ? "" : R"(,"children":[)" + children + "]") + "}";
    jointList += (j ? "," : "") + std::to_string(j + 1);
  }
  nodes += R"(,{"name":"Body","mesh":0,"skin":0})";
  const auto view = [](std::size_t offset, std::size_t length) {
    return R"({"buffer":0,"byteOffset":)" + std::to_string(offset) + R"(,"byteLength":)" +
           std::to_string(length) + "}";
  };
  const int count = kHumanoidJoints * 3;
  return glb(
    R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,16]}],"nodes":[)" + nodes +
      R"(],"skins":[{"joints":[)" + jointList +
      R"(],"inverseBindMatrices":3}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2}}]}],
        "buffers":[{"byteLength":)" +
      std::to_string(total) + R"(}],"bufferViews":[)" + view(0, positions) + "," +
      view(positions, joints) + "," + view(positions + joints, weights) + "," +
      view(positions + joints + weights, binds) + R"(],
        "accessors":[{"bufferView":0,"componentType":5126,"count":)" +
      std::to_string(count) + R"(,"type":"VEC3","min":[)" + num(lo.x) + "," + num(lo.y) + "," +
      num(lo.z) + R"(],"max":[)" + num(hi.x) + "," + num(hi.y) + "," + num(hi.z) + R"(]},
                     {"bufferView":1,"componentType":5121,"count":)" +
      std::to_string(count) + R"(,"type":"VEC4"},
                     {"bufferView":2,"componentType":5126,"count":)" +
      std::to_string(count) + R"(,"type":"VEC4"},
                     {"bufferView":3,"componentType":5126,"count":)" +
      std::to_string(kHumanoidJoints) + R"(,"type":"MAT4"}]})",
    std::move(data));
}

// Mixamo-style source in centimetres: the left arm swings down 80 degrees and
// the hips rise 10 cm over one second at 30 fps.
SourceMotion waveMotion()
{
  SourceMotion motion;
  motion.fps = 30;
  motion.frames = 31;
  for (int j = 0; j < kHumanoidJoints; ++j) {
    auto& out = motion.joints.emplace_back();
    out.name = std::string("mixamorig:") + kHumanoid[j].name;
    const Vec3 p = kHumanoid[j].world;
    out.restPosition = { p.x * 100, p.y * 100, p.z * 100 };
    for (int f = 0; f < motion.frames; ++f) {
      const float t = f / 30.0f;
      Vec3 pos = out.restPosition;
      Rotation rot{ 0, 0, 0, 1 };
      bool leftArm = false;
      for (int k = j; k >= 0; k = kHumanoid[k].parent)
        leftArm |= std::strcmp(kHumanoid[k].name, "LeftArm") == 0;
      if (leftArm) {
        const float angle = -80 * t * 3.14159265f / 180;
        rot = { 0, 0, std::sin(angle / 2), std::cos(angle / 2) };
        const float dx = pos.x - 15, dy = pos.y - 145; // Around the shoulder.
        pos = { 15 + dx * std::cos(angle) - dy * std::sin(angle),
                145 + dx * std::sin(angle) + dy * std::cos(angle),
                pos.z };
      }
      pos.y += 10 * t;
      out.positions.push_back(pos);
      out.rotations.push_back(rot);
    }
  }
  return motion;
}

} // namespace

TEST(EasymetricModel, PixelsRespondToDensityLightingAndSkinning)
{
  const Model model(riggedTriangle());
  ASSERT_EQ(model.clips().size(), 1u);
  EXPECT_EQ(model.clips()[0].duration, 1000);
  Settings settings;
  settings.yaw = settings.pitch = 0;
  model.fit(settings, false);
  const auto rest = model.render(settings, 0);
  ASSERT_LT(firstOpaqueX(rest), rest.width);
  settings.width = settings.height = 32;
  EXPECT_EQ(model.render(settings, 0).rgba.size(), 32u * 32u * 4u);
  settings.width = settings.height = 64;

  settings.ambient = 0;
  settings.lights[0].point = true;
  settings.lights[0].position = { 0, 0, 0.5f };
  const auto near = model.render(settings, 0);
  settings.lights[0].position.z = -0.5f;
  const auto behind = model.render(settings, 0);
  EXPECT_EQ(firstOpaqueX(near), firstOpaqueX(behind));
  EXPECT_NE(near.rgba, behind.rgba);

  settings.clip = 0;
  const auto pose = model.render(settings, 500);
  EXPECT_GT(firstOpaqueX(pose), firstOpaqueX(rest));
  settings.position = {
    { 0,    {}             },
    { 1000, { 0.4f, 0, 0 } }
  };
  EXPECT_GT(firstOpaqueX(model.render(settings, 500)), firstOpaqueX(pose));
}

TEST(EasymetricModel, HoldPositionLocksSelectedAxesWithoutChangingTheClip)
{
  const Vec3 travel{ 0.6f, 0.45f, 0.55f };
  const Model model(riggedTriangle(false, 40960, travel));
  Settings settings;
  settings.clip = 0;
  settings.yaw = 35;
  settings.pitch = 20;
  model.fit(settings, false);
  const auto moving = model.render(settings, 500);
  settings.holdPositionX = settings.holdPositionY = settings.holdPositionZ = true;
  const auto held = model.render(settings, 500);
  EXPECT_EQ(held.rgba, model.render(settings, 0).rgba);
  EXPECT_NE(held.rgba, moving.rgba);

  for (int axis = 0; axis < 3; ++axis) {
    Settings oneAxis = settings;
    oneAxis.holdPositionX = axis == 0;
    oneAxis.holdPositionY = axis == 1;
    oneAxis.holdPositionZ = axis == 2;
    Vec3 referenceTravel = travel;
    (&referenceTravel.x)[axis] = 0;
    const Model reference(riggedTriangle(false, 40960, referenceTravel));
    EXPECT_EQ(model.render(oneAxis, 500).rgba, reference.render(oneAxis, 500).rgba);
  }

  settings.start = 250;
  settings.end = 1000;
  EXPECT_EQ(model.render(settings, 0).rgba, model.render(settings, 500).rgba);
}

TEST(EasymetricModel, SamplesExcludeTheEndAndRetainDuration)
{
  Settings settings;
  settings.start = 100;
  settings.end = 1050;
  settings.speed = 1.25f;
  const auto sequence = samples(settings);
  ASSERT_EQ(sequence.size(), 10u);
  EXPECT_EQ(sequence.front().time, 0);
  EXPECT_LT(sequence.back().time, duration(settings));
  int total = 0;
  for (const auto& frame : sequence) {
    EXPECT_GT(frame.duration, 0);
    total += frame.duration;
  }
  EXPECT_EQ(total, 760);
  settings.end = 600000;
  EXPECT_THROW(samples(settings), std::runtime_error);
}

TEST(EasymetricModel, SparseOverridesUseTheirOwnStride)
{
  std::vector<uint8_t> bytes;
  floats(bytes, { -1, -1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 });
  bytes.insert(bytes.end(), { 1, 2, 0, 0 });
  floats(bytes, { 1, -1, 0, -0.6f, 1, 0 });
  const Model sparse(glb(
    R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
        "buffers":[{"byteLength":76}],
        "bufferViews":[{"buffer":0,"byteLength":48,"byteStride":16},
                       {"buffer":0,"byteOffset":48,"byteLength":2},
                       {"buffer":0,"byteOffset":52,"byteLength":24}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",
                      "min":[-1,-1,0],"max":[1,1,0],
                      "sparse":{"count":2,"indices":{"bufferView":1,"componentType":5121},
                                "values":{"bufferView":2}}}]})",
    std::move(bytes)));
  Settings settings;
  settings.yaw = settings.pitch = 0;
  sparse.fit(settings, false);
  const Model reference(riggedTriangle());
  EXPECT_EQ(sparse.render(settings, 0).rgba, reference.render(settings, 0).rgba);
}

TEST(EasymetricModel, RejectsExternalAndTruncatedAssets)
{
  EXPECT_THROW(Model{ riggedTriangle(true) }, std::runtime_error);
  auto truncated = riggedTriangle();
  truncated.pop_back();
  EXPECT_THROW(Model{ std::move(truncated) }, std::runtime_error);
}

TEST(EasymetricModel, EmbeddedModelSurvivesAsepriteSaveAndUndo)
{
  const Model model(riggedTriangle());
  Settings settings;
  settings.lights.push_back(Light{});
  settings.lights.back().point = true;
  settings.rotation = {
    { 0,   {}           },
    { 700, { 0, 30, 0 } }
  };
  settings.clip = 0;
  model.fit(settings, false);

  app::Context context;
  struct File {
    std::string path = base::join_path(
      base::get_temp_path(),
      "easymetric-model-" + base::convert_to<std::string>(base::Uuid::Generate()) + ".aseprite");
    ~File() { std::remove(path.c_str()); }
  } file;
  {
    std::unique_ptr<app::Doc> doc(context.documents().add(64, 64, doc::ColorMode::RGB, 256));
    doc->setFilename(file.path);
    {
      app::Tx tx(doc.get(), "Import GLB");
      setProjectAsset(tx, *doc->sprite(), encodeAsset("triangle.glb", model));
      setProjectSettings(tx, *doc->sprite(), encodeSettings(settings));
      tx.commit();
    }
    doc->undoHistory()->undo();
    EXPECT_FALSE(hasEmbeddedModel(*doc->sprite()));
    doc->undoHistory()->redo();
    EXPECT_TRUE(hasEmbeddedModel(*doc->sprite()));
    app::save_document(&context, doc.get());
    doc->close();
  }

  std::unique_ptr<app::Doc> reopened(app::load_document(&context, file.path));
  ASSERT_TRUE(reopened);
  const auto* asset = embeddedModel(*reopened->sprite());
  ASSERT_TRUE(asset);
  EXPECT_EQ(assetName(*asset), "triangle.glb");
  EXPECT_EQ(decodeAsset(*asset), model.bytes());
  const Model restored(decodeAsset(*asset));
  const auto restoredSettings = decodeSettings(savedSettings(*reopened->sprite()));
  EXPECT_EQ(restored.render(restoredSettings, 500).rgba, model.render(settings, 500).rgba);
  reopened->close();
}

TEST(EasymetricModel, SelfShadowingRespondsToLightingAndShadowStrength)
{
  const Model model(shadowTestScene());
  Settings settings;
  settings.yaw = 0;
  settings.pitch = 0;
  settings.ambient = 0.1f;
  settings.groundShadow = false;
  settings.lights[0].point = false;
  settings.lights[0].azimuth = 45;
  settings.lights[0].elevation = 0;
  settings.lights[0].intensity = 0.8f;
  model.fit(settings, false);

  // In posed space: origin=(0,0,0.25), extent=sqrt(8.25)≈2.8723.
  // Receiver z=-0.0870, x in [-0.348, 0.348]; occluder z=+0.0870, x in [0.0348, 0.1741].
  // With azimuth 45, shadow falls at x in [-0.1393, 0.0]; with azimuth -45, at [0.2089, 0.348].
  const auto shadowPoint = project(settings, { -0.07f, 0.0f, -0.087f });
  const auto litPoint = project(settings, { 0.26f, 0.0f, -0.087f });
  const int sx = int(shadowPoint.x), sy = int(shadowPoint.y);
  const int lx = int(litPoint.x), ly = int(litPoint.y);

  settings.shadowStrength = 1.0f;
  const auto fullShadow = model.render(settings, 0);
  EXPECT_LT(pixelRed(fullShadow, sx, sy), pixelRed(fullShadow, lx, ly));

  settings.shadowStrength = 0.5f;
  const auto halfShadow = model.render(settings, 0);
  EXPECT_GT(pixelRed(halfShadow, sx, sy), pixelRed(fullShadow, sx, sy));

  settings.shadowStrength = 0.0f;
  const auto noShadow = model.render(settings, 0);
  EXPECT_GT(pixelRed(noShadow, sx, sy), pixelRed(halfShadow, sx, sy));
  EXPECT_EQ(pixelRed(noShadow, sx, sy), pixelRed(noShadow, lx, ly));

  // Flip directional light to -X,+Z (azimuth -45): shadow moves to the right side (+X).
  settings.shadowStrength = 1.0f;
  settings.lights[0].azimuth = -45;
  const auto flipped = model.render(settings, 0);
  EXPECT_GT(pixelRed(flipped, sx, sy), pixelRed(flipped, lx, ly));

  // Point light from +X,+Z also casts a directional shadow onto the left side.
  settings.lights[0].point = true;
  settings.lights[0].position = { 0.3f, 0.0f, 0.25f };
  settings.lights[0].range = 5.0f;
  const auto pointShadow = model.render(settings, 0);
  EXPECT_LT(pixelRed(pointShadow, sx, sy), pixelRed(pointShadow, lx, ly));
}

TEST(EasymetricModel, GroundShadowCastsBelowModelAndRespondsToStrengthAndLight)
{
  const Model model(shadowTestScene());
  Settings settings;
  settings.yaw = 0;
  settings.pitch = 30;
  settings.ambient = 0.2f;
  settings.groundShadow = true;
  settings.shadowStrength = 1.0f;
  settings.lights[0].point = false;
  settings.lights[0].azimuth = 30;
  settings.lights[0].elevation = 55;
  model.fit(settings, false);
  settings.framing *= 1.5f;

  // Count semi-transparent ground shadow pixels (0 < alpha < 255).
  const auto shadowStats = [](const Image& img) {
    int count = 0;
    int maxAlpha = 0;
    for (int y = 0; y < img.height; ++y) {
      for (int x = 0; x < img.width; ++x) {
        const uint8_t a = pixelAlpha(img, x, y);
        if (a > 0 && a < 255) {
          ++count;
          maxAlpha = std::max(maxAlpha, int(a));
        }
      }
    }
    return std::pair<int, int>{ count, maxAlpha };
  };

  const auto fullGround = model.render(settings, 0);
  const auto [fullCount, fullMaxAlpha] = shadowStats(fullGround);
  EXPECT_GT(fullCount, 0);
  EXPECT_GT(fullMaxAlpha, 0);

  settings.shadowStrength = 0.4f;
  const auto softGround = model.render(settings, 0);
  const auto [softCount, softMaxAlpha] = shadowStats(softGround);
  EXPECT_GT(softCount, 0);
  EXPECT_LT(softMaxAlpha, fullMaxAlpha);

  settings.shadowStrength = 0.0f;
  EXPECT_EQ(shadowStats(model.render(settings, 0)).first, 0);

  settings.shadowStrength = 1.0f;
  settings.groundShadow = false;
  EXPECT_EQ(shadowStats(model.render(settings, 0)).first, 0);

  // Light below the ground plane must not darken the floor.
  settings.groundShadow = true;
  settings.lights[0].elevation = -25;
  EXPECT_EQ(shadowStats(model.render(settings, 0)).first, 0);
}

TEST(EasymetricModel, ShadowSettingsValidateAndDecodeLegacyProjects)
{
  const Model model(riggedTriangle());
  Settings settings;
  settings.shadowStrength = -0.1f;
  EXPECT_THROW(model.validate(settings), ModelIssue);
  settings.shadowStrength = 1.1f;
  EXPECT_THROW(model.validate(settings), ModelIssue);
  settings.shadowStrength = std::numeric_limits<float>::quiet_NaN();
  EXPECT_THROW(model.validate(settings), ModelIssue);

  settings.shadowStrength = 0.42f;
  settings.groundShadow = false;
  const auto encoded = encodeSettings(settings);
  const auto decoded = decodeSettings(encoded);
  EXPECT_NEAR(decoded.shadowStrength, 0.42f, 1e-5f);
  EXPECT_FALSE(decoded.groundShadow);

  // Older saved projects omit shadowStrength and groundShadow.
  const std::string legacyJson =
    R"({"version":1,"orientation":[0,0,0],"heading":0,"modelScale":1,"basePivot":false,
        "yaw":45,"pitch":30,"target":[0,0,0],"framing":1,"width":64,"height":64,
        "ambient":0.35,"lights":[],"clip":-1,"start":0,"end":1000,"fps":12,
        "speed":1,"loop":true,"turntable":false,"position":[],"rotation":[],"scale":[]})";
  const auto legacyDecoded = decodeSettings(legacyJson);
  EXPECT_FLOAT_EQ(legacyDecoded.shadowStrength, 1.0f);
  EXPECT_TRUE(legacyDecoded.groundShadow);
}

TEST(EasymetricModel, MaskedTexturesCastShadowsOnlyThroughOpaqueTexels)
{
  // Build a 2x1 RGBA PNG: left texel transparent (0), right texel opaque (255).
  uint8_t pixels[8] = { 255, 255, 255, 0, 255, 255, 255, 255 };
  std::vector<uint8_t> pngBytes;
  png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
  ASSERT_TRUE(png != nullptr);
  png_infop info = png_create_info_struct(png);
  ASSERT_TRUE(info != nullptr);
  png_set_write_fn(
    png,
    &pngBytes,
    [](png_structp p, png_bytep data, png_size_t len) {
      auto* out = static_cast<std::vector<uint8_t>*>(png_get_io_ptr(p));
      out->insert(out->end(), data, data + len);
    },
    nullptr);
  png_set_IHDR(png, info, 2, 1, 8, PNG_COLOR_TYPE_RGBA, PNG_INTERLACE_NONE,
               PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
  png_write_info(png, info);
  png_bytep rows[1] = { pixels };
  png_write_image(png, rows);
  png_write_end(png, nullptr);
  png_destroy_write_struct(&png, &info);

  // Two primitives:
  // 0: Opaque receiver quad at z=0, x in [-1, 1], y in [-1, 1]
  // 1: Masked occluder quad at z=0.5, x in [-0.2, 0.6], y in [-0.4, 0.4]
  //    Left half (u in [0, 0.5)) is transparent; right half (u in [0.5, 1]) is opaque.
  std::vector<uint8_t> data;
  floats(data,
         { -1.0f, -1.0f, 0.0f, 1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 0.0f, -1.0f, 1.0f, 0.0f,
           -0.2f, -0.4f, 0.5f, 0.6f, -0.4f, 0.5f, 0.6f, 0.4f, 0.5f, -0.2f, 0.4f, 0.5f }); // 96 bytes
  floats(data,
         { 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1,
           0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1 }); // 96 bytes (offset 96)
  floats(data,
         { 0, 0, 1, 0, 1, 1, 0, 1,
           0, 0, 1, 0, 1, 1, 0, 1 }); // 64 bytes (offset 192)
  for (uint32_t idx : { 0u, 1u, 2u, 0u, 2u, 3u, 4u, 5u, 6u, 4u, 6u, 7u })
    word(data, idx); // 48 bytes (offset 256)
  const std::size_t pngOffset = data.size(); // 304
  data.insert(data.end(), pngBytes.begin(), pngBytes.end());
  const std::size_t bufferBytes = data.size();

  const Model model(glb(
    R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
        "images":[{"bufferView":4,"mimeType":"image/png"}],
        "textures":[{"source":0,"sampler":0}],
        "samplers":[{"magFilter":9728,"minFilter":9728,"wrapS":33071,"wrapT":33071}],
        "materials":[
          {"pbrMetallicRoughness":{"baseColorFactor":[1,1,1,1]}},
          {"alphaMode":"MASK","alphaCutoff":0.5,"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}
        ],
        "meshes":[{"primitives":[
          {"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"indices":3,"material":0},
          {"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"indices":4,"material":1}
        ]}],
        "buffers":[{"byteLength":)" + std::to_string(bufferBytes) + R"(}],
        "bufferViews":[
          {"buffer":0,"byteOffset":0,"byteLength":96},
          {"buffer":0,"byteOffset":96,"byteLength":96},
          {"buffer":0,"byteOffset":192,"byteLength":64},
          {"buffer":0,"byteOffset":256,"byteLength":48},
          {"buffer":0,"byteOffset":)" + std::to_string(pngOffset) + R"(,"byteLength":)" + std::to_string(pngBytes.size()) + R"(}
        ],
        "accessors":[
          {"bufferView":0,"componentType":5126,"count":8,"type":"VEC3","min":[-1,-1,0],"max":[1,1,0.5]},
          {"bufferView":1,"componentType":5126,"count":8,"type":"VEC3"},
          {"bufferView":2,"componentType":5126,"count":8,"type":"VEC2"},
          {"bufferView":3,"componentType":5125,"count":6,"type":"SCALAR"},
          {"bufferView":3,"byteOffset":24,"componentType":5125,"count":6,"type":"SCALAR"}
        ]})",
    std::move(data)));

  // In posed space: origin=(0,0,0.25), extent=sqrt(8.25)≈2.8723.
  // Occluder x in [-0.0696, 0.2089], z=+0.0870:
  //   transparent half x in [-0.0696, 0.0696), opaque half x in [0.0696, 0.2089].
  // With azimuth 45 (dx = dz = 0.1741), shadow shifts -0.1741 in X:
  //   transparent region hits receiver x in [-0.2437, -0.1045) -> NO shadow!
  //   opaque region hits receiver x in [-0.1045, 0.0348] -> SHADOW!
  Settings settings;
  settings.yaw = 0;
  settings.pitch = 0;
  settings.ambient = 0.1f;
  settings.groundShadow = false;
  settings.shadowStrength = 1.0f;
  settings.lights[0].point = false;
  settings.lights[0].azimuth = 45;
  settings.lights[0].elevation = 0;
  model.fit(settings, false);

  const auto underTransparent = project(settings, { -0.17f, 0.0f, -0.087f });
  const auto underOpaque = project(settings, { -0.03f, 0.0f, -0.087f });
  const auto img = model.render(settings, 0);
  EXPECT_GT(pixelRed(img, int(underTransparent.x), int(underTransparent.y)),
            pixelRed(img, int(underOpaque.x), int(underOpaque.y)));
}

TEST(EasymetricModel, SmoothConvexMeshHasNoShadowTerminatorAcne)
{
  const auto makeSphere = [](bool doubleSided) {
    std::vector<float> pos, norm;
    std::vector<uint32_t> idx;
    const int stacks = 8, slices = 12;
    const float pi = 3.14159265358979323846f;
    for (int i = 0; i <= stacks; ++i) {
      const float phi = pi * i / stacks;
      for (int j = 0; j <= slices; ++j) {
        const float theta = 2.0f * pi * j / slices;
        const float x = std::sin(phi) * std::cos(theta);
        const float y = std::cos(phi);
        const float z = std::sin(phi) * std::sin(theta);
        pos.insert(pos.end(), { x, y, z });
        norm.insert(norm.end(), { x, y, z });
      }
    }
    for (int i = 0; i < stacks; ++i) {
      for (int j = 0; j < slices; ++j) {
        const uint32_t a = i * (slices + 1) + j;
        const uint32_t b = (i + 1) * (slices + 1) + j;
        const uint32_t c = b + 1;
        const uint32_t d = a + 1;
        if (i != stacks - 1)
          idx.insert(idx.end(), { a, c, b });
        if (i != 0)
          idx.insert(idx.end(), { a, d, c });
      }
    }
    std::vector<uint8_t> bin;
    for (float f : pos)
      floats(bin, { f });
    const std::size_t normOff = bin.size();
    for (float f : norm)
      floats(bin, { f });
    const std::size_t idxOff = bin.size();
    for (uint32_t id : idx)
      word(bin, id);
    const std::size_t vCount = pos.size() / 3;
    const std::string mat = doubleSided ? R"(,"materials":[{"doubleSided":true}])" : "";
    const std::string matRef = doubleSided ? R"(,"material":0)" : "";
    std::string json =
      R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}])" + mat +
      R"(,"meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1},"indices":2)" +
      matRef + R"(}]}],
        "buffers":[{"byteLength":)" +
      std::to_string(bin.size()) + R"(}],
        "bufferViews":[
          {"buffer":0,"byteOffset":0,"byteLength":)" +
      std::to_string(normOff) + R"(},
          {"buffer":0,"byteOffset":)" +
      std::to_string(normOff) + R"(,"byteLength":)" + std::to_string(idxOff - normOff) + R"(},
          {"buffer":0,"byteOffset":)" +
      std::to_string(idxOff) + R"(,"byteLength":)" + std::to_string(bin.size() - idxOff) + R"(}
        ],
        "accessors":[
          {"bufferView":0,"componentType":5126,"count":)" +
      std::to_string(vCount) + R"(,"type":"VEC3","min":[-1,-1,-1],"max":[1,1,1]},
          {"bufferView":1,"componentType":5126,"count":)" +
      std::to_string(vCount) + R"(,"type":"VEC3"},
          {"bufferView":2,"componentType":5125,"count":)" +
      std::to_string(idx.size()) + R"(,"type":"SCALAR"}
        ]})";
    return glb(std::move(json), std::move(bin));
  };

  for (bool doubleSided : { false, true }) {
    const Model model(makeSphere(doubleSided));
    Settings settings;
    settings.width = settings.height = 96;
    settings.yaw = 0;
    settings.pitch = 20;
    settings.ambient = 0.0f;
    settings.groundShadow = true;
    settings.lights[0].azimuth = 65;
    settings.lights[0].elevation = 25;
    settings.lights[0].intensity = 1.0f;
    model.fit(settings, false);
    settings.framing *= 1.5f;

    settings.shadowStrength = 0.0f;
    const auto noShadow = model.render(settings, 0);
    settings.shadowStrength = 1.0f;
    const auto withShadow = model.render(settings, 0);

    int groundPx = 0;
    for (int i = 0; i < settings.width * settings.height; ++i) {
      if (noShadow.rgba[i * 4 + 3] == 255) {
        EXPECT_EQ(withShadow.rgba[i * 4], noShadow.rgba[i * 4]);
      }
      else if (withShadow.rgba[i * 4 + 3] > 0) {
        ++groundPx;
      }
    }
    EXPECT_GT(groundPx, 0);
  }
}

TEST(EasymetricModel, SmallScaleAndFlippedMeshesCastShadows)
{
  // Small subdivided occluder at tiny combined scale (0.01 * 0.01 = 1e-4).
  std::vector<float> pos, norm;
  std::vector<uint32_t> idx;
  for (float p : { -1.f, -1.f, 0.f, 1.f, -1.f, 0.f, 1.f, 1.f, 0.f, -1.f, 1.f, 0.f })
    pos.push_back(p);
  for (int i = 0; i < 4; ++i)
    norm.insert(norm.end(), { 0.f, 0.f, 1.f });
  idx.insert(idx.end(), { 0u, 1u, 2u, 0u, 2u, 3u });

  const int n = 80;
  const uint32_t base = 4;
  for (int iy = 0; iy <= n; ++iy) {
    const float y = -0.4f + 0.8f * iy / n;
    for (int ix = 0; ix <= n; ++ix) {
      const float x = 0.1f + 0.4f * ix / n;
      pos.insert(pos.end(), { x, y, 0.5f });
      norm.insert(norm.end(), { 0.f, 0.f, 1.f });
    }
  }
  for (int iy = 0; iy < n; ++iy) {
    for (int ix = 0; ix < n; ++ix) {
      const uint32_t a = base + iy * (n + 1) + ix;
      const uint32_t b = a + 1;
      const uint32_t c = a + (n + 1) + 1;
      const uint32_t d = a + (n + 1);
      idx.insert(idx.end(), { a, b, c, a, c, d });
    }
  }
  std::vector<uint8_t> bin;
  for (float f : pos)
    floats(bin, { f });
  const std::size_t normOff = bin.size();
  for (float f : norm)
    floats(bin, { f });
  const std::size_t idxOff = bin.size();
  for (uint32_t id : idx)
    word(bin, id);
  const std::size_t vCount = pos.size() / 3;
  std::string json =
    R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1},"indices":2}]}],
        "buffers":[{"byteLength":)" +
    std::to_string(bin.size()) + R"(}],
        "bufferViews":[
          {"buffer":0,"byteOffset":0,"byteLength":)" +
    std::to_string(normOff) + R"(},
          {"buffer":0,"byteOffset":)" +
    std::to_string(normOff) + R"(,"byteLength":)" + std::to_string(idxOff - normOff) + R"(},
          {"buffer":0,"byteOffset":)" +
    std::to_string(idxOff) + R"(,"byteLength":)" + std::to_string(bin.size() - idxOff) + R"(}
        ],
        "accessors":[
          {"bufferView":0,"componentType":5126,"count":)" +
    std::to_string(vCount) + R"(,"type":"VEC3","min":[-1,-1,0],"max":[1,1,0.5]},
          {"bufferView":1,"componentType":5126,"count":)" +
    std::to_string(vCount) + R"(,"type":"VEC3"},
          {"bufferView":2,"componentType":5125,"count":)" +
    std::to_string(idx.size()) + R"(,"type":"SCALAR"}
        ]})";
  const Model tiny(glb(std::move(json), std::move(bin)));

  Settings settings;
  settings.yaw = 0;
  settings.pitch = 0;
  settings.ambient = 0.1f;
  settings.groundShadow = false;
  settings.modelScale = 0.01f;
  settings.lights[0].azimuth = 45;
  settings.lights[0].elevation = 0;
  tiny.fit(settings, false);
  settings.scale = {
    { 0, { 0.01f, 0, 0 } }
  };
  settings.framing *= 0.01f;

  const auto sh = project(settings, { -0.000007f, 0.0f, -0.0000087f });
  const auto lit = project(settings, { 0.000026f, 0.0f, -0.0000087f });
  const auto img = tiny.render(settings, 0);
  EXPECT_LT(pixelRed(img, int(sh.x), int(sh.y)), pixelRed(img, int(lit.x), int(lit.y)));

  // Negative-scale node (flipped = true) still self-shadows correctly.
  std::vector<uint8_t> fdata;
  floats(fdata,
         { -1.0f, -1.0f, 0.0f, 1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 0.0f, -1.0f, 1.0f, 0.0f,
           0.1f,  -0.4f, 0.5f, 0.5f, -0.4f, 0.5f, 0.5f, 0.4f, 0.5f, 0.1f,  0.4f, 0.5f });
  floats(fdata,
         { 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1,
           0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1 });
  for (uint32_t id : { 0u, 1u, 2u, 0u, 2u, 3u, 4u, 5u, 6u, 4u, 6u, 7u })
    word(fdata, id);
  const Model flipped(glb(
    R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0,"scale":[-1,1,1]}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1},"indices":2}]}],
        "buffers":[{"byteLength":240}],
        "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":96},
                       {"buffer":0,"byteOffset":96,"byteLength":96},
                       {"buffer":0,"byteOffset":192,"byteLength":48}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":8,"type":"VEC3",
                      "min":[-1,-1,0],"max":[1,1,0.5]},
                     {"bufferView":1,"componentType":5126,"count":8,"type":"VEC3"},
                     {"bufferView":2,"componentType":5125,"count":12,"type":"SCALAR"}]})",
    std::move(fdata)));

  Settings fset;
  fset.yaw = 0;
  fset.pitch = 0;
  fset.ambient = 0.1f;
  fset.groundShadow = false;
  fset.lights[0].azimuth = -45;
  fset.lights[0].elevation = 0;
  flipped.fit(fset, false);
  const auto fsh = project(fset, { 0.07f, 0.0f, -0.087f });
  const auto flit = project(fset, { -0.26f, 0.0f, -0.087f });
  const auto fimg = flipped.render(fset, 0);
  EXPECT_LT(pixelRed(fimg, int(fsh.x), int(fsh.y)), pixelRed(fimg, int(flit.x), int(flit.y)));
}

TEST(EasymetricModel, ExportFramesResamplesFullAnimationAndPersistsSettings)
{
  Settings s;
  s.start = 0;
  s.end = 8000;
  s.fps = 12;
  s.exportFrames = 12;
  s.loop = true;
  const auto loopSeq = samples(s);
  ASSERT_EQ(loopSeq.size(), 12u);
  EXPECT_DOUBLE_EQ(loopSeq.front().time, 0.0);
  EXPECT_NEAR(loopSeq.back().time, 8000.0 * 11.0 / 12.0, 1e-6);
  int loopDuration = 0;
  for (const auto& f : loopSeq) {
    EXPECT_GT(f.duration, 0);
    loopDuration += f.duration;
  }
  EXPECT_EQ(loopDuration, 8000);

  s.end = 1000;
  s.exportFrames = 5;
  s.loop = false;
  const auto onceSeq = samples(s);
  ASSERT_EQ(onceSeq.size(), 5u);
  EXPECT_DOUBLE_EQ(onceSeq.front().time, 0.0);
  EXPECT_DOUBLE_EQ(onceSeq.back().time, 1000.0);

  const Model model(riggedTriangle());
  model.validate(s);
  s.fitSequenceOnBake = false;
  const auto decoded = decodeSettings(encodeSettings(s));
  EXPECT_EQ(decoded.exportFrames, 5);
  EXPECT_FALSE(decoded.fitSequenceOnBake);

  const auto legacy = decodeSettings(
    R"({"version":1,"orientation":[0,0,0],"heading":0,"modelScale":1,"basePivot":false,
        "yaw":45,"pitch":30,"target":[0,0,0],"framing":1,"width":64,"height":64,
        "ambient":0.35,"lights":[],"clip":-1,"start":0,"end":1000,"fps":12,
        "speed":1,"loop":true,"turntable":false,"position":[],"rotation":[],"scale":[]})");
  EXPECT_EQ(legacy.exportFrames, 0);
  EXPECT_TRUE(legacy.fitSequenceOnBake);

  s.exportFrames = -1;
  EXPECT_THROW(model.validate(s), std::runtime_error);
  s.exportFrames = 257;
  EXPECT_THROW(model.validate(s), std::runtime_error);
}

TEST(EasymetricModel, FitIfClippedPreventsSpatialAnimationClipping)
{
  const Model model(riggedTriangle());
  Settings s;
  s.yaw = s.pitch = 0;
  s.groundShadow = false;
  s.exportFrames = 4;
  s.loop = false;
  model.fit(s, false);

  // Move horizontally well outside the rest-pose camera frame during the animation.
  s.position = {
    { 0,    { 0, 0, 0 }    },
    { 1000, { 2.5f, 0, 0 } }
  };

  EXPECT_TRUE(model.fitIfClipped(s));
  const float fittedFraming = s.framing;
  // Already fits cleanly -> second call does not alter camera framing.
  EXPECT_FALSE(model.fitIfClipped(s));
  EXPECT_FLOAT_EQ(s.framing, fittedFraming);

  const auto lastOpaqueX = [](const Image& img) {
    int last = -1;
    for (int y = 0; y < img.height; ++y)
      for (int x = 0; x < img.width; ++x)
        if (img.rgba[(std::size_t(y) * img.width + x) * 4 + 3])
          last = std::max(last, x);
    return last;
  };
  for (const auto& f : samples(s)) {
    const auto img = model.render(s, f.time);
    EXPECT_GT(firstOpaqueX(img), 0);
    EXPECT_LT(lastOpaqueX(img), img.width - 1);
  }
}

TEST(EasymetricModel, ConfigFileEncodesAndAppliesScaleAndLightingAcrossModels)
{
  Settings source;
  source.modelScale = 0.65f;
  source.orientation = { 0, 90, 0 };
  source.heading = 45.0f;
  source.basePivot = true;
  source.yaw = 135.0f;
  source.pitch = 22.0f;
  source.framing = 1.75f;
  source.ambient = 0.55f;
  source.shadowStrength = 0.72f;
  source.groundShadow = false;
  source.lights.push_back(Light{});
  source.lights.back().point = true;
  source.lights.back().position = { 0.5f, 1.2f, -0.3f };
  source.lights.back().intensity = 1.4f;
  source.width = 48;
  source.height = 48;
  source.exportFrames = 16;
  source.fitSequenceOnBake = false;
  source.clip = 2;
  source.start = 250;
  source.end = 4500;

  const std::string cfg = encodeConfig(source);
  EXPECT_NE(cfg.find("\"modelScale\""), std::string::npos);
  EXPECT_NE(cfg.find("\"lighting\""), std::string::npos);
  EXPECT_EQ(cfg.find("\"clip\""), std::string::npos);

  Settings target;
  target.clip = 0;
  target.start = 0;
  target.end = 1000;
  target.rotation = { { 0, { 0, 0, 0 } }, { 500, { 0, 45, 0 } } };

  const Settings applied = applyConfig(target, cfg);
  EXPECT_FLOAT_EQ(applied.modelScale, 0.65f);
  EXPECT_FLOAT_EQ(applied.orientation.y, 90.0f);
  EXPECT_FLOAT_EQ(applied.heading, 45.0f);
  EXPECT_TRUE(applied.basePivot);
  EXPECT_FLOAT_EQ(applied.yaw, 135.0f);
  EXPECT_FLOAT_EQ(applied.framing, 1.75f);
  EXPECT_FLOAT_EQ(applied.ambient, 0.55f);
  EXPECT_FLOAT_EQ(applied.shadowStrength, 0.72f);
  EXPECT_FALSE(applied.groundShadow);
  ASSERT_EQ(applied.lights.size(), 2u);
  EXPECT_TRUE(applied.lights[1].point);
  EXPECT_FLOAT_EQ(applied.lights[1].intensity, 1.4f);
  EXPECT_EQ(applied.width, 48);
  EXPECT_EQ(applied.exportFrames, 16);
  EXPECT_FALSE(applied.fitSequenceOnBake);
  // Per-model clip/timeline state on target must stay intact.
  EXPECT_EQ(applied.clip, 0);
  EXPECT_EQ(applied.end, 1000);
  EXPECT_EQ(applied.rotation.size(), 2u);

  // Partial copied config containing only model scale + lighting preserves target camera/output.
  const std::string partialJson = R"({
    "version": 1,
    "model": { "modelScale": 1.25 },
    "lighting": { "ambient": 0.2, "shadowStrength": 0.9 }
  })";
  Settings partialTarget;
  partialTarget.yaw = 10.0f;
  partialTarget.width = 96;
  const Settings partialApplied = applyConfig(partialTarget, partialJson);
  EXPECT_FLOAT_EQ(partialApplied.modelScale, 1.25f);
  EXPECT_FLOAT_EQ(partialApplied.ambient, 0.2f);
  EXPECT_FLOAT_EQ(partialApplied.shadowStrength, 0.9f);
  EXPECT_FLOAT_EQ(partialApplied.yaw, 10.0f);
  EXPECT_EQ(partialApplied.width, 96);

  EXPECT_THROW(applyConfig(target, "{}"), std::runtime_error);
  EXPECT_THROW(applyConfig(target, R"({"version":99,"model":{"modelScale":1}})"),
               std::runtime_error);
}

TEST(EasymetricModel, ShadesQuantizeLightingAndPreserveTexturedMaterials)
{
  // 2x1 RGBA PNG texture: left texel = red (240,40,40), right texel = teal (40,220,220).
  uint8_t texPixels[8] = { 240, 40, 40, 255, 40, 220, 220, 255 };
  std::vector<uint8_t> pngBytes;
  png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
  ASSERT_TRUE(png != nullptr);
  png_infop info = png_create_info_struct(png);
  ASSERT_TRUE(info != nullptr);
  png_set_write_fn(
    png,
    &pngBytes,
    [](png_structp p, png_bytep data, png_size_t len) {
      auto* out = static_cast<std::vector<uint8_t>*>(png_get_io_ptr(p));
      out->insert(out->end(), data, data + len);
    },
    nullptr);
  png_set_IHDR(png, info, 2, 1, 8, PNG_COLOR_TYPE_RGBA, PNG_INTERLACE_NONE,
               PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
  png_write_info(png, info);
  png_bytep rows[1] = { texPixels };
  png_write_image(png, rows);
  png_write_end(png, nullptr);
  png_destroy_write_struct(&png, &info);

  // Build two curved hemisphere primitives (left u=0.25 red, right u=0.75 teal) + an unlit quad.
  std::vector<float> pos, norm, uv;
  std::vector<uint32_t> leftIdx, rightIdx, unlitIdx;
  const int stacks = 12, slices = 16;
  const float pi = 3.14159265358979323846f;
  const auto addHemisphere = [&](float uCoord, float thetaStart, float thetaEnd,
                                 std::vector<uint32_t>& outIdx) {
    const uint32_t base = uint32_t(pos.size() / 3);
    for (int i = 0; i <= stacks; ++i) {
      const float phi = pi * i / stacks;
      for (int j = 0; j <= slices / 2; ++j) {
        const float theta = thetaStart + (thetaEnd - thetaStart) * j / (slices / 2);
        const float x = std::sin(phi) * std::cos(theta);
        const float y = std::cos(phi);
        const float z = std::sin(phi) * std::sin(theta);
        pos.insert(pos.end(), { x, y, z });
        norm.insert(norm.end(), { x, y, z });
        uv.insert(uv.end(), { uCoord, 0.5f });
      }
    }
    const int rowStride = slices / 2 + 1;
    for (int i = 0; i < stacks; ++i) {
      for (int j = 0; j < slices / 2; ++j) {
        const uint32_t a = base + i * rowStride + j;
        const uint32_t b = base + (i + 1) * rowStride + j;
        const uint32_t c = b + 1;
        const uint32_t d = a + 1;
        if (i != stacks - 1)
          outIdx.insert(outIdx.end(), { a, c, b });
        if (i != 0)
          outIdx.insert(outIdx.end(), { a, d, c });
      }
    }
  };
  addHemisphere(0.25f, pi * 0.5f, pi * 1.5f, leftIdx);  // -X half
  addHemisphere(0.75f, -pi * 0.5f, pi * 0.5f, rightIdx); // +X half

  // Unlit green marker quad tucked in front bottom-right.
  const uint32_t unlitBase = uint32_t(pos.size() / 3);
  pos.insert(pos.end(), { 0.8f, -0.9f, 1.1f, 1.0f, -0.9f, 1.1f, 1.0f, -0.7f, 1.1f, 0.8f, -0.7f, 1.1f });
  for (int i = 0; i < 4; ++i) {
    norm.insert(norm.end(), { 0.0f, 0.0f, 1.0f });
    uv.insert(uv.end(), { 0.0f, 0.0f });
  }
  unlitIdx = { unlitBase, unlitBase + 1, unlitBase + 2, unlitBase, unlitBase + 2, unlitBase + 3 };

  std::vector<uint8_t> bin;
  for (float f : pos)
    floats(bin, { f });
  const std::size_t normOff = bin.size();
  for (float f : norm)
    floats(bin, { f });
  const std::size_t uvOff = bin.size();
  for (float f : uv)
    floats(bin, { f });
  const std::size_t leftOff = bin.size();
  for (uint32_t id : leftIdx)
    word(bin, id);
  const std::size_t rightOff = bin.size();
  for (uint32_t id : rightIdx)
    word(bin, id);
  const std::size_t unlitOff = bin.size();
  for (uint32_t id : unlitIdx)
    word(bin, id);
  const std::size_t pngOff = bin.size();
  bin.insert(bin.end(), pngBytes.begin(), pngBytes.end());

  const std::size_t vCount = pos.size() / 3;
  std::string json =
    R"({"asset":{"version":"2.0"},"extensionsUsed":["KHR_materials_unlit"],
        "scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
        "images":[{"bufferView":6,"mimeType":"image/png"}],
        "textures":[{"source":0,"sampler":0}],
        "samplers":[{"magFilter":9728,"minFilter":9728,"wrapS":33071,"wrapT":33071}],
        "materials":[
          {"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}},
          {"extensions":{"KHR_materials_unlit":{}},"pbrMetallicRoughness":{"baseColorFactor":[0.15,0.85,0.2,1]}}
        ],
        "meshes":[{"primitives":[
          {"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"indices":3,"material":0},
          {"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"indices":4,"material":0},
          {"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"indices":5,"material":1}
        ]}],
        "buffers":[{"byteLength":)" + std::to_string(bin.size()) + R"(}],
        "bufferViews":[
          {"buffer":0,"byteOffset":0,"byteLength":)" + std::to_string(normOff) + R"(},
          {"buffer":0,"byteOffset":)" + std::to_string(normOff) + R"(,"byteLength":)" + std::to_string(uvOff - normOff) + R"(},
          {"buffer":0,"byteOffset":)" + std::to_string(uvOff) + R"(,"byteLength":)" + std::to_string(leftOff - uvOff) + R"(},
          {"buffer":0,"byteOffset":)" + std::to_string(leftOff) + R"(,"byteLength":)" + std::to_string(rightOff - leftOff) + R"(},
          {"buffer":0,"byteOffset":)" + std::to_string(rightOff) + R"(,"byteLength":)" + std::to_string(unlitOff - rightOff) + R"(},
          {"buffer":0,"byteOffset":)" + std::to_string(unlitOff) + R"(,"byteLength":)" + std::to_string(pngOff - unlitOff) + R"(},
          {"buffer":0,"byteOffset":)" + std::to_string(pngOff) + R"(,"byteLength":)" + std::to_string(pngBytes.size()) + R"(}
        ],
        "accessors":[
          {"bufferView":0,"componentType":5126,"count":)" + std::to_string(vCount) + R"(,"type":"VEC3","min":[-1,-1,-1],"max":[1,1,1.1]},
          {"bufferView":1,"componentType":5126,"count":)" + std::to_string(vCount) + R"(,"type":"VEC3"},
          {"bufferView":2,"componentType":5126,"count":)" + std::to_string(vCount) + R"(,"type":"VEC2"},
          {"bufferView":3,"componentType":5125,"count":)" + std::to_string(leftIdx.size()) + R"(,"type":"SCALAR"},
          {"bufferView":4,"componentType":5125,"count":)" + std::to_string(rightIdx.size()) + R"(,"type":"SCALAR"},
          {"bufferView":5,"componentType":5125,"count":)" + std::to_string(unlitIdx.size()) + R"(,"type":"SCALAR"}
        ]})";
  const Model model(glb(std::move(json), std::move(bin)));

  Settings settings;
  settings.width = settings.height = 96;
  settings.yaw = 0;
  settings.pitch = 10;
  settings.ambient = 0.25f;
  settings.groundShadow = false;
  settings.lights[0].azimuth = 35;
  settings.lights[0].elevation = 35;
  settings.lights[0].intensity = 0.9f;
  model.fit(settings, false);

  const auto collectTones = [](const Image& img) {
    std::set<uint32_t> redTones, tealTones, greenUnlit;
    for (std::size_t i = 0; i < img.rgba.size(); i += 4) {
      if (img.rgba[i + 3] != 255)
        continue;
      const uint8_t r = img.rgba[i], g = img.rgba[i + 1], b = img.rgba[i + 2];
      const uint32_t key = (uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b);
      if (r > g + 30 && r > b + 30)
        redTones.insert(key);
      else if (g > r + 30 && b > r + 30)
        tealTones.insert(key);
      else if (g > r + 30 && g > b + 30)
        greenUnlit.insert(key);
    }
    return std::tuple{ redTones, tealTones, greenUnlit };
  };

  settings.shadesEnabled = false;
  const auto smooth = model.render(settings, 0);
  const auto [smoothRed, smoothTeal, smoothUnlit] = collectTones(smooth);
  EXPECT_GT(smoothRed.size(), 8u);
  EXPECT_GT(smoothTeal.size(), 8u);
  EXPECT_EQ(smoothUnlit.size(), 1u);

  for (int count : { 2, 3, 5, 8 }) {
    settings.shadesEnabled = true;
    settings.shades = count;
    const auto layers = model.renderLayers(settings, 0);
    EXPECT_EQ(model.render(settings, 0).rgba, layers.combined.rgba);
    const auto [redTones, tealTones, unlitTones] = collectTones(layers.combined);
    EXPECT_GE(redTones.size(), 2u);
    EXPECT_LE(redTones.size(), std::size_t(count));
    EXPECT_GE(tealTones.size(), 2u);
    EXPECT_LE(tealTones.size(), std::size_t(count));
    // Unlit material must remain untouched by shade quantization.
    EXPECT_EQ(unlitTones, smoothUnlit);
  }
}

TEST(EasymetricModel, OutlineFollowsModelSilhouetteNotGroundShadow)
{
  const Model model(shadowTestScene());
  Settings settings;
  settings.width = settings.height = 64;
  settings.yaw = 0;
  settings.pitch = 30;
  settings.ambient = 0.25f;
  settings.groundShadow = true;
  settings.shadowStrength = 1.0f;
  settings.lights[0].azimuth = 30;
  settings.lights[0].elevation = 55;
  model.fit(settings, false);
  settings.framing *= 1.5f;

  const auto baseline = model.renderLayers(settings, 0);
  int groundShadowOutsideCount = 0;
  for (std::size_t i = 0; i < baseline.model.rgba.size(); i += 4) {
    if (baseline.model.rgba[i + 3] > 0 && baseline.model.rgba[i + 3] < 255)
      ++groundShadowOutsideCount;
  }
  ASSERT_GT(groundShadowOutsideCount, 0);

  settings.outlineEnabled = true;
  settings.outlineWidth = 1;
  settings.outlineColor = { 255, 0, 128, 255 };
  const auto w1 = model.renderLayers(settings, 0);
  EXPECT_EQ(w1.model.rgba, baseline.model.rgba);
  EXPECT_EQ(model.render(settings, 0).rgba, w1.combined.rgba);

  int outlineCount1 = 0;
  for (int y = 0; y < settings.height; ++y) {
    for (int x = 0; x < settings.width; ++x) {
      const std::size_t off = (std::size_t(y) * settings.width + x) * 4;
      const uint8_t oa = w1.outline.rgba[off + 3];
      if (oa == 0) {
        EXPECT_EQ(w1.combined.rgba[off + 3], w1.model.rgba[off + 3]);
        continue;
      }
      ++outlineCount1;
      EXPECT_EQ(w1.outline.rgba[off], 255);
      EXPECT_EQ(w1.outline.rgba[off + 1], 0);
      EXPECT_EQ(w1.outline.rgba[off + 2], 128);
      EXPECT_EQ(oa, 255);
      // Outline must never overwrite opaque model silhouette pixels.
      EXPECT_LT(w1.model.rgba[off + 3], 255);
      // Combined output must carry the outline pixel over background or ground shadow.
      EXPECT_EQ(w1.combined.rgba[off], 255);
      EXPECT_EQ(w1.combined.rgba[off + 1], 0);
      EXPECT_EQ(w1.combined.rgba[off + 2], 128);
      EXPECT_EQ(w1.combined.rgba[off + 3], 255);
      // At width 1 (4-connected), at least one cardinal neighbor must be an opaque model pixel,
      // proving ground shadow pixels are NOT outlined.
      bool touchesModel = false;
      for (auto [dx, dy] : { std::pair{ 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } }) {
        const int nx = x + dx, ny = y + dy;
        if (nx >= 0 && nx < settings.width && ny >= 0 && ny < settings.height &&
            w1.model.rgba[(std::size_t(ny) * settings.width + nx) * 4 + 3] == 255) {
          touchesModel = true;
          break;
        }
      }
      EXPECT_TRUE(touchesModel);
    }
  }
  EXPECT_GT(outlineCount1, 0);

  settings.outlineWidth = 2;
  const auto w2 = model.renderLayers(settings, 0);
  int outlineCount2 = 0;
  for (std::size_t i = 0; i < w2.outline.rgba.size(); i += 4)
    if (w2.outline.rgba[i + 3] == 255)
      ++outlineCount2;
  EXPECT_GT(outlineCount2, outlineCount1);
}

TEST(EasymetricModel, OutlineAndShadingFollowAnimationFrames)
{
  const Model model(riggedTriangle());
  Settings settings;
  settings.width = settings.height = 64;
  settings.yaw = settings.pitch = 0;
  settings.groundShadow = false;
  settings.shadesEnabled = true;
  settings.shades = 3;
  settings.outlineEnabled = true;
  settings.outlineWidth = 1;
  settings.outlineColor = { 10, 20, 30, 255 };
  settings.clip = 0;
  settings.exportFrames = 4;
  settings.loop = false;
  model.fit(settings, true);

  const auto seq = samples(settings);
  ASSERT_EQ(seq.size(), 4u);
  int prevModelX = -1;
  int prevOutlineX = -1;
  for (const auto& f : seq) {
    const auto res = model.renderLayers(settings, f.time);
    const int mx = firstOpaqueX(res.model);
    const int ox = firstOpaqueX(res.outline);
    EXPECT_EQ(ox, mx - 1);
    EXPECT_GT(mx, prevModelX);
    EXPECT_GT(ox, prevOutlineX);
    prevModelX = mx;
    prevOutlineX = ox;
  }
}

TEST(EasymetricModel, SeparateOutlineLayerBakeAndSingleStepUndo)
{
  const Model model(riggedTriangle());
  Settings settings;
  settings.width = settings.height = 64;
  settings.yaw = settings.pitch = 0;
  settings.groundShadow = false;
  settings.shadesEnabled = true;
  settings.shades = 3;
  settings.outlineEnabled = true;
  settings.outlineWidth = 1;
  settings.outlineColor = { 200, 30, 40, 255 };
  settings.outlineSeparateLayer = true;
  settings.clip = 0;
  settings.exportFrames = 3;
  settings.loop = false;
  model.fit(settings, true);

  const auto seq = samples(settings);
  std::vector<BakedFrame> baked;
  for (const auto& f : seq) {
    auto res = model.renderLayers(settings, f.time);
    baked.push_back({ std::move(res.model), std::move(res.outline), f.duration });
  }

  app::Context context;
  std::unique_ptr<app::Doc> doc(context.documents().add(64, 64, doc::ColorMode::RGB, 256));
  auto* artLayer = static_cast<doc::LayerImage*>(doc->sprite()->root()->firstLayer());
  ASSERT_TRUE(artLayer);
  artLayer->setName("Existing Art");
  auto* artCel = artLayer->cel(0);
  ASSERT_TRUE(artCel);
  doc::put_pixel(artCel->image(), 2, 2, doc::rgba(12, 34, 56, 255));
  const doc::color_t beforeArtPixel = doc::get_pixel(artCel->image(), 2, 2);

  {
    app::Tx tx(doc.get(), "Bake Sequence");
    commitBakedOutput(tx,
                      *doc,
                      baked,
                      0,
                      true,
                      true,
                      "Model Render",
                      "Model Outline",
                      "Slide");
    tx.commit();
  }

  const auto& layers = doc->sprite()->root()->layers();
  ASSERT_EQ(layers.size(), 3u);
  EXPECT_EQ(layers[0]->name(), "Existing Art");
  EXPECT_EQ(layers[1]->name(), "Model Render");
  EXPECT_EQ(layers[2]->name(), "Model Outline");
  EXPECT_EQ(doc->sprite()->totalFrames(), 3);
  ASSERT_TRUE(doc->sprite()->tags().getByName("Slide") != nullptr);
  EXPECT_EQ(doc::get_pixel(artLayer->cel(0)->image(), 2, 2), beforeArtPixel);

  for (doc::frame_t f = 0; f < 3; ++f) {
    const auto* rCel = layers[1]->cel(f);
    const auto* oCel = layers[2]->cel(f);
    ASSERT_TRUE(rCel != nullptr);
    ASSERT_TRUE(oCel != nullptr);
    EXPECT_EQ(doc->sprite()->frameDuration(f), baked[f].duration);
    int outlinePx = 0;
    for (int y = 0; y < 64; ++y) {
      for (int x = 0; x < 64; ++x) {
        if (doc::rgba_geta(doc::get_pixel(oCel->image(), x, y)) == 255) {
          ++outlinePx;
          EXPECT_EQ(doc::rgba_geta(doc::get_pixel(rCel->image(), x, y)), 0);
        }
      }
    }
    EXPECT_GT(outlinePx, 0);
  }

  // Single undo removes both Model Outline and Model Render, plus frames & tag.
  doc->undoHistory()->undo();
  EXPECT_EQ(doc->sprite()->root()->layers().size(), 1u);
  EXPECT_EQ(doc->sprite()->root()->layers()[0]->name(), "Existing Art");
  EXPECT_EQ(doc->sprite()->totalFrames(), 1);
  EXPECT_EQ(doc->sprite()->tags().getByName("Slide"), nullptr);
  EXPECT_EQ(doc::get_pixel(artLayer->cel(0)->image(), 2, 2), beforeArtPixel);

  doc->undoHistory()->redo();
  EXPECT_EQ(doc->sprite()->root()->layers().size(), 3u);
  EXPECT_EQ(doc->sprite()->totalFrames(), 3);
  EXPECT_NE(doc->sprite()->tags().getByName("Slide"), nullptr);

  // Combined mode adds only Model Render.
  doc->undoHistory()->undo();
  std::vector<BakedFrame> combinedBaked;
  for (const auto& f : seq) {
    auto res = model.renderLayers(settings, f.time);
    combinedBaked.push_back({ std::move(res.combined), Image{}, f.duration });
  }
  {
    app::Tx tx(doc.get(), "Bake Combined");
    commitBakedOutput(tx,
                      *doc,
                      combinedBaked,
                      0,
                      false,
                      false,
                      "Model Render",
                      "Model Outline",
                      "");
    tx.commit();
  }
  ASSERT_EQ(doc->sprite()->root()->layers().size(), 2u);
  EXPECT_EQ(doc->sprite()->root()->layers()[1]->name(), "Model Render");
  doc->close();
}

TEST(EasymetricModel, ShadingAndOutlinePersistAcrossSaveReopenAndConfig)
{
  const Model model(riggedTriangle());
  Settings settings;
  settings.width = settings.height = 64;
  settings.yaw = settings.pitch = 0;
  settings.shadesEnabled = true;
  settings.shades = 5;
  settings.outlineEnabled = true;
  settings.outlineWidth = 3;
  settings.outlineColor = { 12, 34, 56, 255 };
  settings.outlineSeparateLayer = true;
  settings.holdPositionX = true;
  settings.holdPositionZ = true;
  model.fit(settings, false);

  app::Context context;
  struct File {
    std::string path = base::join_path(
      base::get_temp_path(),
      "easymetric-shade-outline-" + base::convert_to<std::string>(base::Uuid::Generate()) +
        ".aseprite");
    ~File() { std::remove(path.c_str()); }
  } file;
  {
    std::unique_ptr<app::Doc> doc(context.documents().add(64, 64, doc::ColorMode::RGB, 256));
    doc->setFilename(file.path);
    {
      app::Tx tx(doc.get(), "Import GLB");
      setProjectAsset(tx, *doc->sprite(), encodeAsset("triangle.glb", model));
      setProjectSettings(tx, *doc->sprite(), encodeSettings(settings));
      tx.commit();
    }
    app::save_document(&context, doc.get());
    doc->close();
  }

  std::unique_ptr<app::Doc> reopened(app::load_document(&context, file.path));
  ASSERT_TRUE(reopened);
  const auto restoredSettings = decodeSettings(savedSettings(*reopened->sprite()));
  EXPECT_TRUE(restoredSettings.shadesEnabled);
  EXPECT_EQ(restoredSettings.shades, 5);
  EXPECT_TRUE(restoredSettings.outlineEnabled);
  EXPECT_EQ(restoredSettings.outlineWidth, 3);
  EXPECT_EQ(restoredSettings.outlineColor, (std::array<uint8_t, 4>{ 12, 34, 56, 255 }));
  EXPECT_TRUE(restoredSettings.outlineSeparateLayer);
  EXPECT_TRUE(restoredSettings.holdPositionX);
  EXPECT_FALSE(restoredSettings.holdPositionY);
  EXPECT_TRUE(restoredSettings.holdPositionZ);

  const auto expected = model.renderLayers(settings, 0);
  const auto actual = model.renderLayers(restoredSettings, 0);
  EXPECT_EQ(actual.model.rgba, expected.model.rgba);
  EXPECT_EQ(actual.outline.rgba, expected.outline.rgba);
  EXPECT_EQ(actual.combined.rgba, expected.combined.rgba);
  reopened->close();

  // Legacy saved settings without shading/outline fields default to Off / smooth / 1px black.
  const auto legacy = decodeSettings(
    R"({"version":1,"orientation":[0,0,0],"heading":0,"modelScale":1,"basePivot":false,
        "yaw":45,"pitch":30,"target":[0,0,0],"framing":1,"width":64,"height":64,
        "ambient":0.35,"lights":[],"clip":-1,"start":0,"end":1000,"fps":12,
        "speed":1,"loop":true,"turntable":false,"position":[],"rotation":[],"scale":[]})");
  EXPECT_FALSE(legacy.shadesEnabled);
  EXPECT_EQ(legacy.shades, 3);
  EXPECT_FALSE(legacy.outlineEnabled);
  EXPECT_EQ(legacy.outlineWidth, 1);
  EXPECT_EQ(legacy.outlineColor, (std::array<uint8_t, 4>{ 0, 0, 0, 255 }));
  EXPECT_FALSE(legacy.outlineSeparateLayer);
  EXPECT_FALSE(legacy.holdPositionX);
  EXPECT_FALSE(legacy.holdPositionY);
  EXPECT_FALSE(legacy.holdPositionZ);

  // Config round-trip & validation boundaries.
  const std::string cfg = encodeConfig(settings);
  const Settings applied = applyConfig(Settings{}, cfg);
  EXPECT_TRUE(applied.shadesEnabled);
  EXPECT_EQ(applied.shades, 5);
  EXPECT_TRUE(applied.outlineEnabled);
  EXPECT_EQ(applied.outlineWidth, 3);
  EXPECT_EQ(applied.outlineColor, (std::array<uint8_t, 4>{ 12, 34, 56, 255 }));
  EXPECT_TRUE(applied.outlineSeparateLayer);
  EXPECT_TRUE(applied.holdPositionX);
  EXPECT_FALSE(applied.holdPositionY);
  EXPECT_TRUE(applied.holdPositionZ);

  Settings bad = settings;
  bad.shades = 1;
  EXPECT_THROW(model.validate(bad), ModelIssue);
  bad.shades = 9;
  EXPECT_THROW(model.validate(bad), ModelIssue);
  bad.shades = 3;
  bad.outlineWidth = 0;
  EXPECT_THROW(model.validate(bad), ModelIssue);
  bad.outlineWidth = 9;
  EXPECT_THROW(model.validate(bad), ModelIssue);
}

TEST(EasymetricModel, LargeEmbeddedTexturesFitDecodedMemoryBudget)
{
  // Three 4096² images need 192 MiB decoded. The GLB itself remains tiny.
  std::vector<uint8_t> pngBytes;
  png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
  ASSERT_TRUE(png != nullptr);
  png_infop info = png_create_info_struct(png);
  ASSERT_TRUE(info != nullptr);
  png_set_write_fn(
    png,
    &pngBytes,
    [](png_structp p, png_bytep data, png_size_t len) {
      auto* out = static_cast<std::vector<uint8_t>*>(png_get_io_ptr(p));
      out->insert(out->end(), data, data + len);
    },
    nullptr);
  png_set_IHDR(png, info, 4096, 4096, 8, PNG_COLOR_TYPE_RGBA, PNG_INTERLACE_NONE,
               PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
  png_write_info(png, info);
  std::vector<uint8_t> row(4096 * 4);
  for (int x = 0; x < 4096; ++x) {
    row[x * 4] = 200;
    row[x * 4 + 1] = 40;
    row[x * 4 + 2] = 20;
    row[x * 4 + 3] = 255;
  }
  for (int y = 0; y < 4096; ++y)
    png_write_row(png, row.data());
  png_write_end(png, nullptr);
  png_destroy_write_struct(&png, &info);

  std::vector<uint8_t> data;
  floats(data, { -1, -1, 0, 1, -1, 0, 0, 1, 0 });
  floats(data, { 0, 0, 1, 0, 0, 1 });
  const std::size_t pngOffset = data.size();
  data.insert(data.end(), pngBytes.begin(), pngBytes.end());
  const std::size_t bufferBytes = data.size();
  const auto bytes = glb(
    R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
        "images":[{"bufferView":2,"mimeType":"image/png"},
                  {"bufferView":2,"mimeType":"image/png"},
                  {"bufferView":2,"mimeType":"image/png"}],
        "textures":[{"source":0},{"source":1},{"source":2}],
        "materials":[
          {"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}},
          {"pbrMetallicRoughness":{"baseColorTexture":{"index":1}}},
          {"pbrMetallicRoughness":{"baseColorTexture":{"index":2}}}
        ],"meshes":[{"primitives":[
          {"attributes":{"POSITION":0,"TEXCOORD_0":1},"material":0},
          {"attributes":{"POSITION":0,"TEXCOORD_0":1},"material":1},
          {"attributes":{"POSITION":0,"TEXCOORD_0":1},"material":2}
        ]}],"buffers":[{"byteLength":)" + std::to_string(bufferBytes) + R"(}],
        "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},
                       {"buffer":0,"byteOffset":36,"byteLength":24},
                       {"buffer":0,"byteOffset":)" + std::to_string(pngOffset) +
      R"(,"byteLength":)" + std::to_string(pngBytes.size()) + R"(}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",
                      "min":[-1,-1,0],"max":[1,1,0]},
                     {"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"}]})",
    std::move(data));
  const Model model(bytes);
  EXPECT_EQ(model.bytes(), bytes);
  EXPECT_NE(std::find(model.warnings().begin(), model.warnings().end(),
                      "easymetric_model.issue_embedded_textures_reduced_to_fit_memory_budget"),
            model.warnings().end());
  Settings settings;
  model.fit(settings, false);
  const auto rendered = model.render(settings, 0);
  EXPECT_EQ(rendered.rgba.size(), std::size_t(settings.width * settings.height * 4));
}

TEST(EasymetricModel, HumanoidKeyMatchesMixamoJointNames)
{
  EXPECT_EQ(humanoidKey("mixamorig:LeftArm"), "leftarm");
  EXPECT_EQ(humanoidKey("mixamorig1_LeftArm"), "leftarm");
  EXPECT_EQ(humanoidKey("Armature|mixamorig:Hips"), "hips");
  EXPECT_EQ(humanoidKey("LeftForeArm"), "leftforearm");
  EXPECT_EQ(humanoidKey("Left_Fore_Arm"), "leftforearm");
}

TEST(EasymetricModel, RetargetedFbxMotionBecomesAClipThatCanBeRemoved)
{
  const Model base(humanoidGlb());
  ASSERT_TRUE(base.clips().empty());
  EXPECT_TRUE(base.humanoid());
  RetargetReport report;
  const auto bytes =
    addRetargetedClip(base.bytes(), waveMotion(), uniqueClipName(base, "Wave"), &report);
  EXPECT_EQ(report.matched, kHumanoidJoints);
  EXPECT_EQ(report.targetJoints, kHumanoidJoints);
  EXPECT_TRUE(report.unmatched.empty());

  const Model model(bytes);
  ASSERT_EQ(model.clips().size(), 1u);
  EXPECT_EQ(model.clips()[0].name, "Wave");
  EXPECT_EQ(model.clips()[0].animation, 0);
  EXPECT_EQ(model.clips()[0].duration, 1000);
  EXPECT_EQ(uniqueClipName(model, "Wave"), "Wave (2)");

  Settings settings;
  settings.yaw = settings.pitch = 0;
  settings.groundShadow = false;
  settings.width = settings.height = 128;
  model.fit(settings, false);
  settings.framing *= 1.5f; // Room for the hips to rise.
  const auto rest = model.render(settings, 0);
  settings.clip = 0;
  settings.end = 1000;
  const auto start = model.render(settings, 0);
  const auto end = model.render(settings, 999);
  // Frame 0 is the shared T-pose. By the end the left arm (screen right) hangs
  // down and the body has risen with the hips (10 cm scaled to 0.1 m).
  EXPECT_EQ(lastOpaqueX(start), lastOpaqueX(rest));
  EXPECT_EQ(firstOpaqueY(start), firstOpaqueY(rest));
  EXPECT_LT(lastOpaqueX(end), lastOpaqueX(rest) - 3);
  EXPECT_LT(firstOpaqueY(end), firstOpaqueY(rest));

  const Model removed(removeAnimation(model.bytes(), 0));
  EXPECT_TRUE(removed.clips().empty());
  EXPECT_THROW(removeAnimation(model.bytes(), 1), ModelIssue);

  SourceMotion stranger = waveMotion();
  for (auto& joint : stranger.joints)
    joint.name = "bone_" + joint.name.substr(10);
  EXPECT_THROW(addRetargetedClip(base.bytes(), stranger, "X"), ModelIssue);
}

TEST(EasymetricModel, PoseTweaksBendHumanoidRigsValidateAndPersist)
{
  EXPECT_FALSE(Model(riggedTriangle()).humanoid());
  const Model model(addRetargetedClip(Model(humanoidGlb()).bytes(), waveMotion(), "Wave"));
  ASSERT_TRUE(model.humanoid());
  Settings settings;
  settings.yaw = 30;
  settings.pitch = 10;
  settings.groundShadow = false;
  settings.width = settings.height = 96;
  model.fit(settings, false);
  settings.framing *= 1.5f;

  // Rest (T-pose): posture, guard and stance bend; arms are already fully out.
  const auto neutral = model.render(settings, 0);
  for (float Settings::* field : { &Settings::posture, &Settings::guard, &Settings::stance }) {
    Settings tweaked = settings;
    tweaked.*field = 100;
    model.validate(tweaked);
    EXPECT_NE(model.render(tweaked, 0).rgba, neutral.rgba);
  }

  // At the end of the clip the left arm hangs, so Arm Space moves it.
  settings.clip = 0;
  settings.end = 1000;
  const auto pose = model.render(settings, 999);
  Settings spread = settings;
  spread.armSpace = 100;
  EXPECT_NE(model.render(spread, 999).rgba, pose.rgba);

  // Activity scales the rotations around the clip's mean pose (the hips'
  // travel is kept): at 0 the arm stays at its average angle all clip long.
  Settings calm = settings;
  calm.activity = 0;
  EXPECT_NE(model.render(calm, 999).rgba, pose.rgba);
  EXPECT_EQ(lastOpaqueX(model.render(calm, 999)), lastOpaqueX(model.render(calm, 0)));
  calm.activity = 100;
  EXPECT_EQ(model.render(calm, 999).rgba, pose.rgba);

  Settings bad = settings;
  bad.posture = 101;
  EXPECT_THROW(model.validate(bad), ModelIssue);
  bad = settings;
  bad.activity = -1;
  EXPECT_THROW(model.validate(bad), ModelIssue);
  bad.activity = 201;
  EXPECT_THROW(model.validate(bad), ModelIssue);

  Settings saved = settings;
  saved.posture = 25;
  saved.guard = -40;
  saved.armSpace = 10;
  saved.stance = 5;
  saved.activity = 150;
  const Settings decoded = decodeSettings(encodeSettings(saved));
  EXPECT_FLOAT_EQ(decoded.posture, 25);
  EXPECT_FLOAT_EQ(decoded.guard, -40);
  EXPECT_FLOAT_EQ(decoded.armSpace, 10);
  EXPECT_FLOAT_EQ(decoded.stance, 5);
  EXPECT_FLOAT_EQ(decoded.activity, 150);
}

TEST(EasymetricModel, MorphTargetsPlayInStepWithTheSkeleton)
{
  Settings settings;
  settings.yaw = settings.pitch = 0;
  settings.groundShadow = false;
  settings.width = settings.height = 96;
  settings.clip = 0;
  settings.end = 1000;

  // Only the morph targets move: right, evenly, also between the keys.
  const Model cloth(morphedTriangle(0));
  EXPECT_TRUE(cloth.warnings().empty());
  ASSERT_EQ(cloth.clips().size(), 1u);
  EXPECT_EQ(cloth.clips()[0].duration, 1000);
  cloth.fit(settings, true);
  const int start = firstOpaqueX(cloth.render(settings, 0));
  const int travel = firstOpaqueX(cloth.render(settings, 1000)) - start;
  EXPECT_GT(travel, 10);
  for (int t = 125; t < 1000; t += 125)
    EXPECT_NEAR(firstOpaqueX(cloth.render(settings, t)) - start, travel * t / 1000.0, 1.01) << t;

  // The joint takes back exactly what the targets add. One key of drift
  // between body and cloth would move the picture.
  const Model still(morphedTriangle(-1));
  const auto first = still.render(settings, 0);
  for (int t = 0; t <= 1000; t += 125)
    EXPECT_EQ(still.render(settings, t).rgba, first.rgba) << t;

  // At rest no target is applied.
  Settings rest = settings;
  rest.clip = -1;
  EXPECT_EQ(cloth.render(rest, 500).rgba, cloth.render(settings, 0).rgba);

  // Every target needs its weight on every key.
  auto bytes = morphedTriangle(0);
  const std::string from = "\"count\":20", to = "\"count\":19";
  const auto at = std::search(bytes.begin(), bytes.end(), from.begin(), from.end());
  ASSERT_NE(at, bytes.end());
  std::copy(to.begin(), to.end(), at);
  EXPECT_THROW(Model{ bytes }, ModelIssue);
}

TEST(EasymetricModel, FitsTheCameraToClipsTooLongToBake)
{
  Settings settings;
  settings.clip = 0;
  settings.fps = 24;
  settings.width = settings.height = kMaxSize;
  settings.end = 1000;
  Settings shortClip = settings;
  Model(morphedTriangle(0)).fit(shortClip, true);

  settings.end = 60000;
  const Model model(morphedTriangle(0, 60));
  EXPECT_THROW(samples(settings), ModelIssue);
  model.fit(settings, true);
  EXPECT_NEAR(settings.framing, shortClip.framing, 1e-4f);
  EXPECT_NEAR(settings.target.x, shortClip.target.x, 1e-4f);
}

TEST(EasymetricModel, AssetRemembersItsBlenderFile)
{
  const Model model(morphedTriangle(0));
  const std::string path = "C:/Art/Straight G\xC3\xBCy.blend";
  const auto asset = encodeAsset("guy.blend", model, path);
  EXPECT_EQ(assetSource(asset), path);
  EXPECT_EQ(decodeAsset(asset), model.bytes());
  EXPECT_EQ(assetSource(encodeAsset("guy.glb", model)), "");
}
