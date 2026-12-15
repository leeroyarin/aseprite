// Aseprite 2.0
// Copyright (C) 2026 Aseprite 2.0 contributors
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#include "app/easymetric/model_animation.h"

#include "app/easymetric/vendor/ufbx.h"
#include "json11.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <utility>

namespace app::easymetric {
namespace {

using json11::Json;

constexpr int kMaxFrames = 20000;
constexpr double kMaxSeconds = 600;

void require(bool ok, const char* message)
{
  if (!ok)
    throw ModelIssue(message);
}

void checkpoint(const Canceled& canceled)
{
  if (canceled && canceled())
    throw ModelIssue("easymetric_model.issue_canceled");
}

// Double-precision math, local to retargeting.
struct V {
  double x = 0, y = 0, z = 0;
};
V operator+(V a, V b)
{
  return { a.x + b.x, a.y + b.y, a.z + b.z };
}
V operator-(V a, V b)
{
  return { a.x - b.x, a.y - b.y, a.z - b.z };
}
V operator*(V a, double s)
{
  return { a.x * s, a.y * s, a.z * s };
}
double dot(V a, V b)
{
  return a.x * b.x + a.y * b.y + a.z * b.z;
}
V cross(V a, V b)
{
  return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
double length(V v)
{
  return std::sqrt(dot(v, v));
}
V unit(V v)
{
  const double n = length(v);
  return n > 1e-12 ? v * (1 / n) : V{};
}

struct Q {
  double x = 0, y = 0, z = 0, w = 1;
};
Q mul(Q a, Q b)
{
  return { a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
           a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
           a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
           a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z };
}
Q conj(Q q)
{
  return { -q.x, -q.y, -q.z, q.w };
}
Q norm(Q q)
{
  const double n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
  if (!(n > 1e-12) || !std::isfinite(n))
    return {};
  return { q.x / n, q.y / n, q.z / n, q.w / n };
}
V rotate(Q q, V v)
{
  const V axis{ q.x, q.y, q.z };
  const V t = cross(axis, v) * 2;
  return v + t * q.w + cross(axis, t);
}
// Shortest rotation taking unit vector `from` onto unit vector `to`.
Q arc(V from, V to)
{
  const double d = dot(from, to);
  if (d < -0.999999) {
    V axis = cross({ 1, 0, 0 }, from);
    if (length(axis) < 1e-6)
      axis = cross({ 0, 1, 0 }, from);
    axis = unit(axis);
    return { axis.x, axis.y, axis.z, 0 };
  }
  const V c = cross(from, to);
  return norm({ c.x, c.y, c.z, 1 + d });
}
// Rotation whose matrix has the given orthonormal columns.
Q fromBasis(V x, V y, V z)
{
  const double m00 = x.x, m10 = x.y, m20 = x.z;
  const double m01 = y.x, m11 = y.y, m21 = y.z;
  const double m02 = z.x, m12 = z.y, m22 = z.z;
  const double trace = m00 + m11 + m22;
  Q q;
  if (trace > 0) {
    const double s = std::sqrt(trace + 1) * 2;
    q = { (m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, 0.25 * s };
  }
  else if (m00 > m11 && m00 > m22) {
    const double s = std::sqrt(1 + m00 - m11 - m22) * 2;
    q = { 0.25 * s, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s };
  }
  else if (m11 > m22) {
    const double s = std::sqrt(1 + m11 - m00 - m22) * 2;
    q = { (m01 + m10) / s, 0.25 * s, (m12 + m21) / s, (m02 - m20) / s };
  }
  else {
    const double s = std::sqrt(1 + m22 - m00 - m11) * 2;
    q = { (m02 + m20) / s, (m12 + m21) / s, 0.25 * s, (m10 - m01) / s };
  }
  return norm(q);
}
// Rotation part of a (possibly scaled) 3x3 basis. The third column only
// matters for its sign; a mirrored basis still yields a proper rotation.
Q rotationOf(V c0, V c1, V /*c2*/)
{
  const V x = unit(c0);
  const V y = unit(c1 - x * dot(x, c1));
  return fromBasis(x, y, cross(x, y));
}
// A character frame: columns lateral (towards its left), up, forward.
bool bodyFrame(V lateral, V up, Q& out)
{
  up = unit(up);
  lateral = unit(lateral - up * dot(lateral, up));
  if (length(up) < 0.5 || length(lateral) < 0.5)
    return false;
  out = fromBasis(lateral, up, cross(lateral, up));
  return true;
}

using M = std::array<double, 16>; // Column-major, like glTF.

M identity()
{
  return { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
}
M compose(V t, Q r, V s)
{
  const V x = rotate(r, { 1, 0, 0 }) * s.x;
  const V y = rotate(r, { 0, 1, 0 }) * s.y;
  const V z = rotate(r, { 0, 0, 1 }) * s.z;
  return { x.x, x.y, x.z, 0, y.x, y.y, y.z, 0, z.x, z.y, z.z, 0, t.x, t.y, t.z, 1 };
}
M mul(const M& a, const M& b)
{
  M r{};
  for (int c = 0; c < 4; ++c)
    for (int row = 0; row < 4; ++row)
      for (int k = 0; k < 4; ++k)
        r[4 * c + row] += a[4 * k + row] * b[4 * c + k];
  return r;
}
V column(const M& m, int c)
{
  return { m[4 * c], m[4 * c + 1], m[4 * c + 2] };
}
V transformPoint(const M& m, V p)
{
  return column(m, 0) * p.x + column(m, 1) * p.y + column(m, 2) * p.z + column(m, 3);
}
M inverseAffine(const M& m)
{
  const V a = column(m, 0), b = column(m, 1), c = column(m, 2), t = column(m, 3);
  const V r0 = cross(b, c), r1 = cross(c, a), r2 = cross(a, b);
  const double det = dot(a, r0);
  if (std::abs(det) < 1e-30)
    return identity();
  const double s = 1 / det;
  // Rows of the inverse 3x3 are r0, r1, r2 (scaled).
  M inv = { r0.x * s, r1.x * s, r2.x * s, 0, r0.y * s, r1.y * s, r2.y * s, 0,
            r0.z * s, r1.z * s, r2.z * s, 0, 0,        0,        0,        1 };
  const V it = transformPoint(inv, t);
  inv[12] = -it.x;
  inv[13] = -it.y;
  inv[14] = -it.z;
  return inv;
}

V toV(Vec3 v)
{
  return { v.x, v.y, v.z };
}
Q toQ(const Rotation& r)
{
  return norm({ r[0], r[1], r[2], r[3] });
}

// ---- GLB container ----

uint32_t u32(const std::vector<uint8_t>& b, std::size_t at)
{
  return uint32_t(b[at]) | uint32_t(b[at + 1]) << 8 | uint32_t(b[at + 2]) << 16 |
         uint32_t(b[at + 3]) << 24;
}
void put32(std::vector<uint8_t>& b, uint32_t v)
{
  for (int i = 0; i < 4; ++i)
    b.push_back(uint8_t(v >> (8 * i)));
}

const char* const kGlbIssue = "easymetric_model.issue_the_glb_could_not_be_updated";

struct Glb {
  Json::object json;
  std::vector<uint8_t> bin;
};

Glb readGlb(const std::vector<uint8_t>& bytes)
{
  require(bytes.size() >= 20 && u32(bytes, 0) == 0x46546C67 && u32(bytes, 4) == 2, kGlbIssue);
  const std::size_t total = u32(bytes, 8);
  require(total >= 20 && total <= bytes.size(), kGlbIssue);
  const std::size_t jsonLength = u32(bytes, 12);
  require(u32(bytes, 16) == 0x4E4F534A && 20 + jsonLength <= total, kGlbIssue);
  std::string error;
  const auto json = Json::parse(std::string(bytes.begin() + 20, bytes.begin() + 20 + jsonLength),
                                error);
  require(error.empty() && json.is_object(), kGlbIssue);
  Glb glb{ json.object_items(), {} };
  const std::size_t at = 20 + jsonLength;
  if (at + 8 <= total && u32(bytes, at + 4) == 0x004E4942) {
    const std::size_t binLength = u32(bytes, at);
    require(at + 8 + binLength <= total, kGlbIssue);
    glb.bin.assign(bytes.begin() + at + 8, bytes.begin() + at + 8 + binLength);
  }
  return glb;
}

std::vector<uint8_t> writeGlb(const Glb& glb)
{
  std::string text = Json(glb.json).dump();
  while (text.size() % 4)
    text += ' ';
  std::vector<uint8_t> bin = glb.bin;
  while (bin.size() % 4)
    bin.push_back(0);
  const std::size_t total = 20 + text.size() + (bin.empty() ? 0 : 8 + bin.size());
  require(total <= kMaxGlbBytes,
          "easymetric_model.issue_the_glb_would_exceed_32_mib_with_this_animation");
  std::vector<uint8_t> out;
  out.reserve(total);
  put32(out, 0x46546C67);
  put32(out, 2);
  put32(out, uint32_t(total));
  put32(out, uint32_t(text.size()));
  put32(out, 0x4E4F534A);
  out.insert(out.end(), text.begin(), text.end());
  if (!bin.empty()) {
    put32(out, uint32_t(bin.size()));
    put32(out, 0x004E4942);
    out.insert(out.end(), bin.begin(), bin.end());
  }
  return out;
}

Json::array arrayOf(const Json::object& json, const char* key)
{
  const auto it = json.find(key);
  return it != json.end() && it->second.is_array() ? it->second.array_items() : Json::array{};
}

V readV(const Json& v, V fallback)
{
  if (!v.is_array() || v.array_items().size() != 3)
    return fallback;
  return { v[0].number_value(), v[1].number_value(), v[2].number_value() };
}

// ---- Target skeleton ----

struct Node {
  std::string name;
  int parent = -1;
  std::vector<int> children;
  Q localRotation;
  bool matrix = false;
  M local = identity(), world = identity();
  Q worldRotation;
  V worldPosition;
};

std::vector<Node> readNodes(const Json::object& json, std::vector<int>& order)
{
  const auto items = arrayOf(json, "nodes");
  require(!items.empty() && items.size() <= 8192, kGlbIssue);
  std::vector<Node> nodes(items.size());
  for (std::size_t i = 0; i < items.size(); ++i) {
    const auto& item = items[i];
    auto& node = nodes[i];
    node.name = item["name"].string_value();
    for (const auto& child : item["children"].array_items()) {
      const int c = child.int_value();
      require(c >= 0 && std::size_t(c) < items.size(), kGlbIssue);
      node.children.push_back(c);
    }
    const auto& m = item["matrix"].array_items();
    if (m.size() == 16) {
      node.matrix = true;
      for (int k = 0; k < 16; ++k)
        node.local[k] = m[k].number_value();
      node.localRotation =
        rotationOf(column(node.local, 0), column(node.local, 1), column(node.local, 2));
    }
    else {
      const V t = readV(item["translation"], {});
      const V s = readV(item["scale"], { 1, 1, 1 });
      const auto& r = item["rotation"].array_items();
      if (r.size() == 4)
        node.localRotation = norm(
          { r[0].number_value(), r[1].number_value(), r[2].number_value(), r[3].number_value() });
      node.local = compose(t, node.localRotation, s);
    }
  }
  for (std::size_t i = 0; i < nodes.size(); ++i)
    for (int c : nodes[i].children) {
      require(nodes[c].parent < 0, kGlbIssue);
      nodes[c].parent = int(i);
    }
  order.clear();
  for (std::size_t i = 0; i < nodes.size(); ++i)
    if (nodes[i].parent < 0)
      order.push_back(int(i));
  for (std::size_t i = 0; i < order.size(); ++i)
    for (int c : nodes[order[i]].children)
      order.push_back(c);
  require(order.size() == nodes.size(), kGlbIssue);
  for (int id : order) {
    auto& node = nodes[id];
    node.world = node.parent >= 0 ? mul(nodes[node.parent].world, node.local) : node.local;
    node.worldPosition = column(node.world, 3);
    node.worldRotation =
      rotationOf(column(node.world, 0), column(node.world, 1), column(node.world, 2));
  }
  return nodes;
}

} // namespace

std::string humanoidKey(std::string_view name)
{
  const auto colon = name.find_last_of(":|");
  if (colon != std::string_view::npos)
    name.remove_prefix(colon + 1);
  std::string key;
  for (char c : name)
    key += char(std::tolower(static_cast<unsigned char>(c)));
  if (key.rfind("mixamorig", 0) == 0) {
    key.erase(0, 9);
    while (!key.empty() && std::isdigit(static_cast<unsigned char>(key.front())))
      key.erase(0, 1);
  }
  key.erase(std::remove_if(key.begin(),
                           key.end(),
                           [](char c) { return c == '_' || c == ' ' || c == '-' || c == '.'; }),
            key.end());
  return key;
}

SourceMotion readFbxMotion(const std::vector<uint8_t>& bytes, const Canceled& canceled)
{
  require(!bytes.empty() && bytes.size() <= kMaxFbxBytes,
          "easymetric_model.issue_the_fbx_file_exceeds_64_mib");
  ufbx_load_opts opts = {};
  opts.target_axes = ufbx_axes_right_handed_y_up;
  opts.target_unit_meters = 1;
  opts.space_conversion = UFBX_SPACE_CONVERSION_TRANSFORM_ROOT;
  opts.ignore_geometry = true;
  opts.ignore_embedded = true;
  opts.load_external_files = false;
  opts.file_format = UFBX_FILE_FORMAT_FBX;
  ufbx_error error = {};
  std::unique_ptr<ufbx_scene, decltype(&ufbx_free_scene)> scene(
    ufbx_load_memory(bytes.data(), bytes.size(), &opts, &error),
    ufbx_free_scene);
  if (!scene)
    throw ModelIssue("easymetric_model.issue_the_fbx_file_could_not_be_read",
                     std::string(error.description.data, error.description.length));
  checkpoint(canceled);

  // Mixamo writes one take; other tools may add an empty default one.
  const ufbx_anim_stack* stack = nullptr;
  for (std::size_t i = 0; i < scene->anim_stacks.count; ++i) {
    const auto* candidate = scene->anim_stacks.data[i];
    if (!stack || candidate->time_end - candidate->time_begin > stack->time_end - stack->time_begin)
      stack = candidate;
  }
  require(stack && stack->time_end > stack->time_begin,
          "easymetric_model.issue_the_fbx_file_has_no_animation");
  double fps = scene->settings.frames_per_second;
  if (!(fps >= 1 && fps <= 240))
    fps = 30;
  const double seconds = stack->time_end - stack->time_begin;
  require(seconds <= kMaxSeconds, "easymetric_model.issue_the_fbx_animation_is_too_long");
  const int frames = int(std::floor(seconds * fps + 1e-6)) + 1;
  require(frames >= 2 && frames <= kMaxFrames,
          "easymetric_model.issue_the_fbx_animation_is_too_long");

  SourceMotion motion;
  motion.fps = fps;
  motion.frames = frames;
  const auto store = [](const ufbx_matrix& m, Vec3& position, Rotation& rotation) {
    position = { float(m.m03), float(m.m13), float(m.m23) };
    const Q q =
      rotationOf({ m.m00, m.m10, m.m20 }, { m.m01, m.m11, m.m21 }, { m.m02, m.m12, m.m22 });
    rotation = { float(q.x), float(q.y), float(q.z), float(q.w) };
  };
  std::vector<int> joint(scene->nodes.count, -1);
  for (std::size_t i = 0; i < scene->nodes.count; ++i) {
    const auto* node = scene->nodes.data[i];
    if (node->is_root || !node->name.length)
      continue;
    joint[i] = int(motion.joints.size());
    auto& out = motion.joints.emplace_back();
    out.name.assign(node->name.data, node->name.length);
    store(node->node_to_world, out.restPosition, out.restRotation);
    out.positions.resize(frames);
    out.rotations.resize(frames);
  }
  require(!motion.joints.empty(), "easymetric_model.issue_the_fbx_file_has_no_animation");

  for (int f = 0; f < frames; ++f) {
    checkpoint(canceled);
    const double time = stack->time_begin + f / fps;
    std::unique_ptr<ufbx_scene, decltype(&ufbx_free_scene)> pose(
      ufbx_evaluate_scene(scene.get(), stack->anim, time, nullptr, &error),
      ufbx_free_scene);
    if (!pose)
      throw ModelIssue("easymetric_model.issue_the_fbx_file_could_not_be_read",
                       std::string(error.description.data, error.description.length));
    for (std::size_t i = 0; i < pose->nodes.count && i < joint.size(); ++i) {
      if (joint[i] < 0)
        continue;
      auto& out = motion.joints[joint[i]];
      store(pose->nodes.data[i]->node_to_world, out.positions[f], out.rotations[f]);
    }
  }
  return motion;
}

std::vector<uint8_t> addRetargetedClip(const std::vector<uint8_t>& bytes,
                                       const SourceMotion& motion,
                                       const std::string& name,
                                       RetargetReport* report,
                                       const Canceled& canceled)
{
  const int frames = motion.frames;
  require(frames >= 2 && frames <= kMaxFrames && motion.fps >= 1 && motion.fps <= 240 &&
            (frames - 1) / motion.fps <= kMaxSeconds,
          "easymetric_model.issue_the_fbx_animation_is_too_long");
  for (const auto& joint : motion.joints)
    require(int(joint.positions.size()) == frames && int(joint.rotations.size()) == frames,
            kGlbIssue);

  Glb glb = readGlb(bytes);
  std::vector<int> order;
  const auto nodes = readNodes(glb.json, order);

  // Joints to drive: the skins' joints, or every node of an unskinned model.
  std::vector<bool> isJoint(nodes.size(), false);
  bool anySkin = false;
  for (const auto& skin : arrayOf(glb.json, "skins"))
    for (const auto& j : skin["joints"].array_items()) {
      const int id = j.int_value();
      if (id >= 0 && std::size_t(id) < nodes.size())
        isJoint[id] = anySkin = true;
    }
  if (!anySkin)
    std::fill(isJoint.begin(), isJoint.end(), true);

  std::map<std::string, int> sourceByKey;
  for (std::size_t i = 0; i < motion.joints.size(); ++i) {
    const auto key = humanoidKey(motion.joints[i].name);
    if (!key.empty())
      sourceByKey.emplace(key, int(i));
  }
  std::vector<int> source(nodes.size(), -1);
  std::map<std::string, int> targetByKey;
  RetargetReport local;
  for (int id : order) {
    if (!isJoint[id])
      continue;
    ++local.targetJoints;
    const auto key = humanoidKey(nodes[id].name);
    const auto it = sourceByKey.find(key);
    // Animation channels can't target matrix nodes (glTF 2.0 spec).
    if (key.empty() || it == sourceByKey.end() || nodes[id].matrix) {
      local.unmatched.push_back(nodes[id].name);
      continue;
    }
    source[id] = it->second;
    targetByKey.emplace(key, id);
    ++local.matched;
  }
  require(local.matched > 0, "easymetric_model.issue_no_joints_of_the_animation_match_the_model");

  // Root: Hips, else the shallowest matched joint. Only it gets translation.
  int root = -1;
  if (auto it = targetByKey.find("hips"); it != targetByKey.end())
    root = it->second;
  else
    for (int id : order)
      if (source[id] >= 0) {
        root = id;
        break;
      }

  const auto& S = motion.joints;
  const auto find = [&](std::initializer_list<const char*> keys) {
    for (const char* key : keys)
      if (auto it = targetByKey.find(key); it != targetByKey.end())
        return it->second;
    return -1;
  };
  const auto sourcePos = [&](int id) { return toV(S[source[id]].restPosition); };

  // Facing: rotation A takes the source body frame onto the target's.
  Q A, targetFrame, sourceFrame;
  bool facing = false;
  const int up = find({ "head", "neck", "spine2", "spine1", "spine" });
  for (const auto& [l, r] : std::initializer_list<std::pair<const char*, const char*>>{
         { "leftupleg",    "rightupleg"    },
         { "leftarm",      "rightarm"      },
         { "leftshoulder", "rightshoulder" }
  }) {
    const int left = find({ l }), right = find({ r });
    if (left < 0 || right < 0 || up < 0 || up == root)
      continue;
    if (bodyFrame(nodes[left].worldPosition - nodes[right].worldPosition,
                  nodes[up].worldPosition - nodes[root].worldPosition,
                  targetFrame) &&
        bodyFrame(sourcePos(left) - sourcePos(right),
                  sourcePos(up) - sourcePos(root),
                  sourceFrame)) {
      A = norm(mul(targetFrame, conj(sourceFrame)));
      facing = true;
      break;
    }
  }
  if (!facing)
    targetFrame = sourceFrame = Q{};

  // Root motion scale: target hip height over source hip height.
  double scale = 0;
  {
    const V upT = rotate(targetFrame, { 0, 1, 0 }), upS = rotate(sourceFrame, { 0, 1, 0 });
    const int lf = find({ "leftfoot", "lefttoebase" }), rf = find({ "rightfoot", "righttoebase" });
    if (lf >= 0 && rf >= 0) {
      const V footT = (nodes[lf].worldPosition + nodes[rf].worldPosition) * 0.5;
      const V footS = (sourcePos(lf) + sourcePos(rf)) * 0.5;
      const double hT = dot(nodes[root].worldPosition - footT, upT);
      const double hS = dot(sourcePos(root) - footS, upS);
      if (hT > 1e-9 && hS > 1e-9)
        scale = hT / hS;
    }
    if (scale <= 0 && up >= 0 && up != root) {
      const double lT = length(nodes[up].worldPosition - nodes[root].worldPosition);
      const double lS = length(sourcePos(up) - sourcePos(root));
      if (lT > 1e-9 && lS > 1e-9)
        scale = lT / lS;
    }
    if (!(scale > 0) || !std::isfinite(scale))
      scale = 1;
  }

  // Bone alignment: turn each target bone's rest direction (towards its first
  // matched child) onto the source bone's, so A-pose and T-pose rigs match.
  std::vector<Q> align(nodes.size());
  for (int id : order) {
    if (source[id] < 0 || id == root)
      continue;
    for (int child : nodes[id].children) {
      if (source[child] < 0)
        continue;
      const V dT = nodes[child].worldPosition - nodes[id].worldPosition;
      const V dS = rotate(A, sourcePos(child) - sourcePos(id));
      if (length(dT) > 1e-9 && length(dS) > 1e-9)
        align[id] = arc(unit(dT), unit(dS));
      break;
    }
  }

  std::vector<int> driven;
  for (int id : order)
    if (source[id] >= 0)
      driven.push_back(id);
  std::vector<std::vector<Q>> rotations(driven.size(), std::vector<Q>(frames));
  std::vector<V> rootTranslation(frames);
  const M rootParentInverse = nodes[root].parent >= 0 ?
                                inverseAffine(nodes[nodes[root].parent].world) :
                                identity();
  const Q Ainv = conj(A);
  std::vector<Q> world(nodes.size());
  std::vector<int> slot(nodes.size(), -1);
  for (std::size_t i = 0; i < driven.size(); ++i)
    slot[driven[i]] = int(i);

  for (int f = 0; f < frames; ++f) {
    if ((f & 31) == 0)
      checkpoint(canceled);
    for (int id : order) {
      const auto& node = nodes[id];
      const Q parent = node.parent >= 0 ? world[node.parent] : Q{};
      if (source[id] < 0) {
        world[id] = norm(mul(parent, node.localRotation));
        continue;
      }
      const auto& joint = S[source[id]];
      const Q delta = mul(toQ(joint.rotations[f]), conj(toQ(joint.restRotation)));
      const Q w = norm(mul(mul(mul(mul(A, delta), Ainv), align[id]), node.worldRotation));
      world[id] = w;
      Q local = norm(mul(conj(parent), w));
      auto& track = rotations[slot[id]];
      if (f > 0) {
        const Q& prev = track[f - 1];
        if (prev.x * local.x + prev.y * local.y + prev.z * local.z + prev.w * local.w < 0)
          local = { -local.x, -local.y, -local.z, -local.w };
      }
      track[f] = local;
    }
    const auto& joint = S[source[root]];
    const V offset = rotate(A, toV(joint.positions[f]) - toV(joint.restPosition)) * scale;
    rootTranslation[f] = transformPoint(rootParentInverse, nodes[root].worldPosition + offset);
  }

  // Bake: one buffer view holding times, rotations and the root translation.
  std::vector<uint8_t> data;
  data.reserve(std::size_t(frames) * (1 + 4 * driven.size() + 3) * 4);
  const auto putFloat = [&](double value) {
    const float v = float(value);
    uint8_t raw[4];
    std::memcpy(raw, &v, 4);
    data.insert(data.end(), raw, raw + 4);
  };
  for (int f = 0; f < frames; ++f)
    putFloat(f / motion.fps);
  std::vector<std::size_t> rotationOffsets;
  for (const auto& track : rotations) {
    rotationOffsets.push_back(data.size());
    for (const Q& q : track) {
      putFloat(q.x);
      putFloat(q.y);
      putFloat(q.z);
      putFloat(q.w);
    }
  }
  const std::size_t translationOffset = data.size();
  for (const V& t : rootTranslation) {
    putFloat(t.x);
    putFloat(t.y);
    putFloat(t.z);
  }

  for (const auto& buffer : arrayOf(glb.json, "buffers"))
    require(buffer["uri"].is_null(), kGlbIssue);
  while (glb.bin.size() % 4)
    glb.bin.push_back(0);
  const std::size_t base = glb.bin.size();
  glb.bin.insert(glb.bin.end(), data.begin(), data.end());

  auto buffers = arrayOf(glb.json, "buffers");
  if (buffers.empty())
    buffers.push_back(Json::object{});
  auto first = buffers[0].object_items();
  first["byteLength"] = int(glb.bin.size());
  buffers[0] = first;
  glb.json["buffers"] = buffers;

  auto views = arrayOf(glb.json, "bufferViews");
  const int view = int(views.size());
  views.push_back(Json::object{
    { "buffer",     0                },
    { "byteOffset", int(base)        },
    { "byteLength", int(data.size()) }
  });
  glb.json["bufferViews"] = views;

  auto accessors = arrayOf(glb.json, "accessors");
  const auto accessor = [&](std::size_t offset, const char* type, Json extra = Json()) {
    Json::object item{
      { "bufferView",    view        },
      { "byteOffset",    int(offset) },
      { "componentType", 5126        },
      { "count",         frames      },
      { "type",          type        }
    };
    if (extra.is_object())
      for (const auto& [k, v] : extra.object_items())
        item[k] = v;
    accessors.push_back(item);
    return int(accessors.size() - 1);
  };
  const int times = accessor(
    0,
    "SCALAR",
    Json::object{
      { "min", Json::array{ 0.0 }                                      },
      { "max", Json::array{ double(float((frames - 1) / motion.fps)) } }
  });
  Json::array samplers, channels;
  const auto channel = [&](int node, const char* path, int output) {
    samplers.push_back(Json::object{
      { "input",         times    },
      { "output",        output   },
      { "interpolation", "LINEAR" }
    });
    channels.push_back(Json::object{
      { "sampler", int(samplers.size() - 1)                           },
      { "target",  Json::object{ { "node", node }, { "path", path } } }
    });
  };
  for (std::size_t i = 0; i < driven.size(); ++i)
    channel(driven[i], "rotation", accessor(rotationOffsets[i], "VEC4"));
  channel(root, "translation", accessor(translationOffset, "VEC3"));
  glb.json["accessors"] = accessors;

  auto animations = arrayOf(glb.json, "animations");
  animations.push_back(Json::object{
    { "name",     name     },
    { "samplers", samplers },
    { "channels", channels }
  });
  glb.json["animations"] = animations;

  if (report)
    *report = std::move(local);
  return writeGlb(glb);
}

std::vector<uint8_t> removeAnimation(const std::vector<uint8_t>& bytes, int animation)
{
  Glb glb = readGlb(bytes);
  auto animations = arrayOf(glb.json, "animations");
  require(animation >= 0 && std::size_t(animation) < animations.size(), kGlbIssue);
  animations.erase(animations.begin() + animation);
  if (animations.empty())
    glb.json.erase("animations"); // glTF requires a non-empty array when present.
  else
    glb.json["animations"] = animations;
  return writeGlb(glb);
}

std::string uniqueClipName(const Model& model, const std::string& wanted)
{
  const std::string base = wanted.empty() ? "Animation" : wanted;
  const auto taken = [&](const std::string& name) {
    for (const auto& clip : model.clips())
      if (clip.name == name)
        return true;
    return false;
  };
  std::string name = base;
  for (int i = 2; taken(name); ++i)
    name = base + " (" + std::to_string(i) + ")";
  return name;
}

} // namespace app::easymetric
