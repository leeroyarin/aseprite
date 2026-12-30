// Aseprite 2.0
// Copyright (C) 2026 Aseprite 2.0 contributors
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#include "app/easymetric/model.h"
#include "app/easymetric/model_animation.h"

// cgltf 1.15, vendored verbatim under its MIT license.
#define CGLTF_IMPLEMENTATION
#include "app/easymetric/vendor/cgltf.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <jpeglib.h>
#include <png.h>

namespace app::easymetric {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr std::size_t kMaxTextureBytes = 128 * 1024 * 1024;
constexpr std::size_t kMaxTriangles = 500000;
constexpr std::size_t kMaxAnimationScalars = 8000000;
constexpr std::size_t kMaxMorphVertices = 8000000; // Vertices of all the targets.
constexpr int kMaxDuration = 600000;
using Mat = std::array<float, 16>;
using Quat = std::array<float, 4>;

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

float radians(float degrees)
{
  return degrees * kPi / 180;
}
Vec3 operator+(Vec3 a, Vec3 b)
{
  return { a.x + b.x, a.y + b.y, a.z + b.z };
}
Vec3 operator-(Vec3 a, Vec3 b)
{
  return { a.x - b.x, a.y - b.y, a.z - b.z };
}
Vec3 operator*(Vec3 a, float s)
{
  return { a.x * s, a.y * s, a.z * s };
}
Vec3& operator+=(Vec3& a, Vec3 b)
{
  return a = a + b;
}
float dot(Vec3 a, Vec3 b)
{
  return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 cross(Vec3 a, Vec3 b)
{
  return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
float length(Vec3 v)
{
  return std::sqrt(dot(v, v));
}
Vec3 unit(Vec3 v)
{
  const float n = length(v);
  return n > 1e-10f ? v * (1 / n) : Vec3{};
}
bool finite(Vec3 v)
{
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
Vec3 vec(const float* v)
{
  return { v[0], v[1], v[2] };
}

Mat multiply(const Mat& a, const Mat& b)
{
  Mat result{};
  for (int c = 0; c < 4; ++c)
    for (int r = 0; r < 4; ++r)
      for (int k = 0; k < 4; ++k)
        result[4 * c + r] += a[4 * k + r] * b[4 * c + k];
  return result;
}
Vec3 transform(const Mat& m, Vec3 v)
{
  return vec(m.data()) * v.x + vec(m.data() + 4) * v.y + vec(m.data() + 8) * v.z +
         vec(m.data() + 12);
}
Mat normals(const Mat& m)
{
  const Vec3 a = vec(m.data()), b = vec(m.data() + 4), c = vec(m.data() + 8);
  const Vec3 x = cross(b, c), y = cross(c, a), z = cross(a, b);
  const float det = dot(a, x);
  const float s = std::abs(det) > 1e-20f ? 1 / det : 0;
  return { x.x * s, x.y * s, x.z * s, 0, y.x * s, y.y * s, y.z * s, 0,
           z.x * s, z.y * s, z.z * s, 0, 0,       0,       0,       1 };
}
Quat normalized(Quat q)
{
  float n = 0;
  for (float x : q)
    n += x * x;
  if (!(n > 1e-20f) || !std::isfinite(n))
    return { 0, 0, 0, 1 };
  const float inv = 1 / std::sqrt(n);
  for (float& x : q)
    x *= inv;
  return q;
}
Quat slerp(Quat a, Quat b, float t)
{
  a = normalized(a);
  b = normalized(b);
  float cosAngle = 0;
  for (int i = 0; i < 4; ++i)
    cosAngle += a[i] * b[i];
  if (cosAngle < 0) {
    cosAngle = -cosAngle;
    for (float& x : b)
      x = -x;
  }
  float x = 1 - t, y = t;
  if (cosAngle < 0.9995f) {
    const float angle = std::acos(std::clamp(cosAngle, 0.0f, 1.0f));
    x = std::sin(x * angle) / std::sin(angle);
    y = std::sin(y * angle) / std::sin(angle);
  }
  for (int i = 0; i < 4; ++i)
    a[i] = x * a[i] + y * b[i];
  return normalized(a);
}
Quat euler(Vec3 v)
{
  const float x = radians(v.x) / 2, y = radians(v.y) / 2, z = radians(v.z) / 2;
  const float sx = std::sin(x), sy = std::sin(y), sz = std::sin(z);
  const float cx = std::cos(x), cy = std::cos(y), cz = std::cos(z);
  return { sx * cy * cz - cx * sy * sz,
           cx * sy * cz + sx * cy * sz,
           cx * cy * sz - sx * sy * cz,
           cx * cy * cz + sx * sy * sz };
}
Quat multiply(Quat a, Quat b)
{
  const auto axis = vec(a.data()) * b[3] + vec(b.data()) * a[3] +
                    cross(vec(a.data()), vec(b.data()));
  return { axis.x, axis.y, axis.z, a[3] * b[3] - dot(vec(a.data()), vec(b.data())) };
}
Vec3 rotate(Quat q, Vec3 v)
{
  const Vec3 axis = vec(q.data());
  const Vec3 t = cross(axis, v) * 2;
  return v + t * q[3] + cross(axis, t);
}

struct Axes {
  Vec3 right, up, front;
};

Axes camera(const Settings& s)
{
  const float yaw = radians(s.yaw), pitch = radians(s.pitch);
  const Vec3 front{ std::sin(yaw) * std::cos(pitch),
                    std::sin(pitch),
                    std::cos(yaw) * std::cos(pitch) };
  const Vec3 right{ std::cos(yaw), 0, -std::sin(yaw) };
  return { right, cross(front, right), front };
}

struct Bounds {
  Vec3 min, max;
  bool empty = true;
  void add(Vec3 p)
  {
    require(finite(p) && std::max({ std::abs(p.x), std::abs(p.y), std::abs(p.z) }) < 1e15f,
            "easymetric_model.issue_model_coordinates_are_out_of_range");
    if (empty) {
      min = max = p;
      empty = false;
    }
    else {
      min = { std::min(min.x, p.x), std::min(min.y, p.y), std::min(min.z, p.z) };
      max = { std::max(max.x, p.x), std::max(max.y, p.y), std::max(max.z, p.z) };
    }
  }
  Vec3 center() const { return (min + max) * 0.5f; }
};

struct Texture {
  std::shared_ptr<Image> image;
  int wrapS = 10497, wrapT = 10497;
};

struct Material {
  int texture = -1;
  std::array<float, 4> base{ 1, 1, 1, 1 };
  float cutoff = 0.5f;
  bool masked = false, doubleSided = false, unlit = false;
  Vec3 offset, scale{ 1, 1, 1 };
  float rotation = 0;
};

struct Vertex {
  Vec3 p, n, uv;
  std::array<int, 4> joints{};
  std::array<float, 4> weights{};
};

// A shape the vertices are blended to, as offsets from their base values.
// Blender imports use one per frame for cloth and other secondary motion.
struct MorphTarget {
  std::vector<Vec3> p, n; // Empty = this attribute doesn't change.
};

struct Primitive {
  std::vector<Vertex> vertices;
  std::vector<MorphTarget> targets;
  std::vector<uint32_t> indices;
  Material material;
  bool skinned = false;
};

struct Instance {
  int node = -1;
  std::size_t primitive = 0;
};

struct Channel {
  int node;
  cgltf_animation_path_type path;
  cgltf_interpolation_type interpolation;
  std::vector<float> times, values;
  Quat mean{ 0, 0, 0, 1 }; // Average rotation of a rotation channel (Activity).
};

// Joints the pose tweaks bend, found by humanoidKey() at load. -1 = missing.
struct Rig {
  int hips = -1, head = -1;
  std::array<int, 3> spine{ -1, -1, -1 };
  int leftArm = -1, rightArm = -1, leftForeArm = -1, rightForeArm = -1;
  int leftUpLeg = -1, rightUpLeg = -1, leftFoot = -1, rightFoot = -1;
  // Child joint of each node above, for the bone direction; -1 = none.
  std::vector<int> child;
  // Rest body frame in model space and the hips' rest world rotation.
  Vec3 lateral, up, forward;
  Quat hipsRest{ 0, 0, 0, 1 };
  float legLength = 0;
  bool valid = false;
};

struct JpegError {
  jpeg_error_mgr manager;
  std::jmp_buf jump;
};

void jpegError(j_common_ptr jpeg)
{
  auto* error = reinterpret_cast<JpegError*>(jpeg->err);
  std::longjmp(error->jump, 1);
}

void validateTextureSize(unsigned w, unsigned h)
{
  require(w && h && w <= 4096 && h <= 4096,
          "easymetric_model.issue_an_embedded_texture_exceeds_4096_pixels_per_si");
}

// Keep decoded base-color maps inside the model's texture budget. The original
// GLB bytes are retained verbatim, so a later export still has full resolution.
bool fitTextureToBudget(Image& image, std::size_t budget)
{
  if (image.rgba.size() <= budget)
    return false;
  require(budget >= 4, "easymetric_model.issue_decoded_textures_exceed_128_mib");
  const double scale = std::sqrt(double(budget / 4) /
                                 (double(image.width) * image.height));
  const int width = std::max(1, int(std::floor(image.width * scale)));
  const int height = std::max(1, int(std::floor(image.height * scale)));
  require(std::size_t(width) * height * 4 <= budget,
          "easymetric_model.issue_decoded_textures_exceed_128_mib");
  std::vector<uint8_t> resized(std::size_t(width) * height * 4);
  for (int y = 0; y < height; ++y) {
    const float sy = std::clamp((y + 0.5f) * image.height / height - 0.5f,
                                0.0f, float(image.height - 1));
    const int y0 = std::clamp(int(std::floor(sy)), 0, image.height - 1);
    const int y1 = std::min(y0 + 1, image.height - 1);
    const float fy = sy - std::floor(sy);
    for (int x = 0; x < width; ++x) {
      const float sx = std::clamp((x + 0.5f) * image.width / width - 0.5f,
                                  0.0f, float(image.width - 1));
      const int x0 = std::clamp(int(std::floor(sx)), 0, image.width - 1);
      const int x1 = std::min(x0 + 1, image.width - 1);
      const float fx = sx - std::floor(sx);
      const uint8_t* corners[4] = {
        image.rgba.data() + (std::size_t(y0) * image.width + x0) * 4,
        image.rgba.data() + (std::size_t(y0) * image.width + x1) * 4,
        image.rgba.data() + (std::size_t(y1) * image.width + x0) * 4,
        image.rgba.data() + (std::size_t(y1) * image.width + x1) * 4,
      };
      const float weights[4] = { (1 - fx) * (1 - fy), fx * (1 - fy),
                                 (1 - fx) * fy, fx * fy };
      float alpha = 0, color[3]{};
      for (int i = 0; i < 4; ++i) {
        const float weight = weights[i] * (corners[i][3] / 255.0f);
        alpha += weight;
        for (int c = 0; c < 3; ++c)
          color[c] += weight * corners[i][c];
      }
      auto* dst = resized.data() + (std::size_t(y) * width + x) * 4;
      for (int c = 0; c < 3; ++c)
        dst[c] = alpha > 0 ? uint8_t(std::clamp(std::lround(color[c] / alpha), 0l, 255l)) : 0;
      dst[3] = uint8_t(std::clamp(std::lround(alpha * 255), 0l, 255l));
    }
  }
  image.width = width;
  image.height = height;
  image.rgba = std::move(resized);
  return true;
}

Image decodeTexture(const uint8_t* bytes, std::size_t size)
{
  Image result;
  if (size >= 8 && png_sig_cmp(bytes, 0, 8) == 0) {
    png_image png{};
    png.version = PNG_IMAGE_VERSION;
    const auto cleanup = [&png](png_image*) { png_image_free(&png); };
    std::unique_ptr<png_image, decltype(cleanup)> guard(&png, cleanup);
    require(png_image_begin_read_from_memory(&png, bytes, size),
            "easymetric_model.issue_invalid_embedded_png");
    validateTextureSize(png.width, png.height);
    png.format = PNG_FORMAT_RGBA;
    result.width = int(png.width);
    result.height = int(png.height);
    result.rgba.resize(PNG_IMAGE_SIZE(png));
    require(png_image_finish_read(&png, nullptr, result.rgba.data(), 0, nullptr),
            "easymetric_model.issue_invalid_embedded_png_pixels");
    return result;
  }

  require(size >= 3 && bytes[0] == 0xff && bytes[1] == 0xd8 && bytes[2] == 0xff,
          "easymetric_model.issue_embedded_textures_must_be_png_or_jpeg");
  // libjpeg reports failures with longjmp. Keep the decoder and buffers outside
  // the modified automatic variables of the setjmp scope.
  auto jpeg = std::make_unique<jpeg_decompress_struct>();
  auto error = std::make_unique<JpegError>();
  auto decoded = std::make_unique<Image>();
  auto row = std::make_unique<std::vector<uint8_t>>();
  jpeg->err = jpeg_std_error(&error->manager);
  error->manager.error_exit = jpegError;
  const auto cleanup = [](jpeg_decompress_struct* p) { jpeg_destroy_decompress(p); };
  std::unique_ptr<jpeg_decompress_struct, decltype(cleanup)> guard(jpeg.get(), cleanup);
  if (setjmp(error->jump))
    throw ModelIssue("easymetric_model.issue_invalid_embedded_jpeg");
  jpeg_create_decompress(jpeg.get());
  jpeg_mem_src(jpeg.get(), bytes, static_cast<unsigned long>(size));
  jpeg_read_header(jpeg.get(), TRUE);
  validateTextureSize(jpeg->image_width, jpeg->image_height);
  jpeg->out_color_space = JCS_RGB;
  jpeg_start_decompress(jpeg.get());
  decoded->width = int(jpeg->output_width);
  decoded->height = int(jpeg->output_height);
  decoded->rgba.resize(std::size_t(decoded->width) * decoded->height * 4);
  row->resize(std::size_t(decoded->width) * 3);
  for (int y = 0; y < decoded->height; ++y) {
    JSAMPROW src = row->data();
    require(jpeg_read_scanlines(jpeg.get(), &src, 1) == 1,
            "easymetric_model.issue_invalid_embedded_jpeg_pixels");
    for (int x = 0; x < decoded->width; ++x) {
      auto* dest = decoded->rgba.data() + (std::size_t(y) * decoded->width + x) * 4;
      std::copy_n(row->data() + 3 * x, 3, dest);
      dest[3] = 255;
    }
  }
  jpeg_finish_decompress(jpeg.get());
  return std::move(*decoded);
}

uint32_t readU32(const uint8_t* p)
{
  return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

void checkSpan(const cgltf_buffer_view* view,
               std::size_t offset,
               std::size_t count,
               std::size_t stride,
               std::size_t size,
               std::size_t alignment)
{
  require(view && size && alignment && stride >= size && offset <= view->size &&
            (view->offset + offset) % alignment == 0 && stride % alignment == 0,
          "easymetric_model.issue_invalid_glb_accessor");
  const auto available = view->size - offset;
  require(!count || (size <= available && count - 1 <= (available - size) / stride),
          "easymetric_model.issue_glb_accessor_exceeds_its_buffer_view");
}

std::vector<float> unpack(const cgltf_accessor* a,
                          std::size_t components,
                          std::size_t limit = kMaxTriangles * 3)
{
  require(a && cgltf_num_components(a->type) == components && a->count <= limit,
          "easymetric_model.issue_invalid_or_oversized_glb_accessor");
  std::vector<float> values(a->count * components);
  cgltf_accessor base = *a;
  base.is_sparse = false;
  require(cgltf_accessor_unpack_floats(&base, values.data(), values.size()) == values.size(),
          "easymetric_model.issue_could_not_read_glb_accessor");
  if (a->is_sparse) {
    const auto& sparse = a->sparse;
    cgltf_accessor indices{};
    indices.type = cgltf_type_scalar;
    indices.component_type = sparse.indices_component_type;
    indices.offset = sparse.indices_byte_offset;
    indices.buffer_view = sparse.indices_buffer_view;
    indices.count = sparse.count;
    indices.stride = cgltf_component_size(indices.component_type);

    // Sparse values are packed even when the base accessor is interleaved.
    // cgltf 1.15 uses the base stride when unpacking both in one call.
    cgltf_accessor overrides = base;
    overrides.offset = sparse.values_byte_offset;
    overrides.buffer_view = sparse.values_buffer_view;
    overrides.count = sparse.count;
    overrides.stride = cgltf_calc_size(a->type, a->component_type);
    std::size_t previous = 0;
    for (std::size_t i = 0; i < sparse.count; ++i) {
      const auto index = cgltf_accessor_read_index(&indices, i);
      require(
        index < a->count && (i == 0 || index > previous) &&
          cgltf_accessor_read_float(&overrides, i, values.data() + index * components, components),
        "easymetric_model.issue_invalid_sparse_glb_indices");
      previous = index;
    }
  }
  for (float v : values)
    require(std::isfinite(v), "easymetric_model.issue_glb_accessor_contains_a_non_finite_value");
  return values;
}

const cgltf_accessor* attribute(const cgltf_primitive& p, cgltf_attribute_type type, int index = 0)
{
  for (std::size_t i = 0; i < p.attributes_count; ++i)
    if (p.attributes[i].type == type && p.attributes[i].index == index)
      return p.attributes[i].data;
  return nullptr;
}

template<class T>
int indexOf(const T* base, const T* item)
{
  return item ? int(item - base) : -1;
}

void addWarning(std::vector<std::string>& list, const char* message)
{
  if (std::find(list.begin(), list.end(), message) == list.end())
    list.emplace_back(message);
}

} // namespace

struct Model::Data {
  std::vector<uint8_t> bytes;
  std::unique_ptr<cgltf_data, decltype(&cgltf_free)> gltf{ nullptr, cgltf_free };
  std::vector<Clip> clips;
  std::vector<std::vector<Channel>> channels;
  std::vector<std::string> warnings;
  std::vector<Primitive> primitives;
  std::vector<Instance> instances;
  std::vector<Texture> textures;
  std::vector<int> nodeOrder;
  std::vector<std::vector<Mat>> bind;
  Bounds bounds;
  Rig rig;
};

namespace {

void validateBuffers(const cgltf_data& data)
{
  require(data.buffers_count <= 1,
          "easymetric_model.issue_glb_must_contain_one_self_contained_binary_buf");
  for (std::size_t i = 0; i < data.buffers_count; ++i)
    require(!data.buffers[i].uri && data.buffers[i].size <= data.bin_size &&
              data.bin_size - data.buffers[i].size <= 3,
            "easymetric_model.issue_glb_contains_an_external_or_truncated_buffer");
  for (std::size_t i = 0; i < data.images_count; ++i)
    require(!data.images[i].uri && data.images[i].buffer_view,
            "easymetric_model.issue_glb_contains_an_external_image");
  for (std::size_t i = 0; i < data.buffer_views_count; ++i) {
    const auto& view = data.buffer_views[i];
    require(view.buffer && view.offset <= view.buffer->size &&
              view.size <= view.buffer->size - view.offset && !view.has_meshopt_compression,
            "easymetric_model.issue_glb_contains_an_invalid_or_compressed_buffer_v");
  }
  for (std::size_t i = 0; i < data.accessors_count; ++i) {
    const auto& a = data.accessors[i];
    const auto elem = cgltf_calc_size(a.type, a.component_type);
    const auto componentSize = cgltf_component_size(a.component_type);
    require(
      a.count <= kMaxAnimationScalars && a.count > 0 && componentSize &&
        cgltf_num_components(a.type),
      "easymetric_model.issue_invalid_or_oversized_glb_accessor");
    if (a.buffer_view)
      checkSpan(a.buffer_view, a.offset, a.count, a.stride, elem, componentSize);
    if (a.is_sparse) {
      const auto& sparse = a.sparse;
      require(sparse.count <= a.count, "easymetric_model.issue_invalid_sparse_glb_accessor");
      const auto indexSize = cgltf_component_size(sparse.indices_component_type);
      require(sparse.indices_component_type == cgltf_component_type_r_8u ||
                sparse.indices_component_type == cgltf_component_type_r_16u ||
                sparse.indices_component_type == cgltf_component_type_r_32u,
              "easymetric_model.issue_invalid_sparse_glb_indices");
      checkSpan(sparse.indices_buffer_view,
                sparse.indices_byte_offset,
                sparse.count,
                indexSize,
                indexSize,
                indexSize);
      checkSpan(sparse.values_buffer_view,
                sparse.values_byte_offset,
                sparse.count,
                elem,
                elem,
                componentSize);
    }
  }
}

Material readMaterial(Model::Data& out,
                      const cgltf_material* material,
                      int& uvSet,
                      std::vector<int>& textureIds,
                      std::vector<std::shared_ptr<Image>>& images,
                      std::size_t& textureBudget,
                      std::size_t& texturesRemaining)
{
  Material result;
  if (!material)
    return result;
  result.doubleSided = material->double_sided;
  result.unlit = material->unlit;
  result.masked = material->alpha_mode != cgltf_alpha_mode_opaque;
  result.cutoff = material->alpha_mode == cgltf_alpha_mode_mask ? material->alpha_cutoff : 0.5f;
  if (material->alpha_mode == cgltf_alpha_mode_blend)
    addWarning(out.warnings,
               "easymetric_model.issue_blended_materials_use_a_50_transparency_cutoff");
  if (!material->has_pbr_metallic_roughness)
    return result;
  const auto& pbr = material->pbr_metallic_roughness;
  for (int i = 0; i < 4; ++i) {
    require(std::isfinite(pbr.base_color_factor[i]),
            "easymetric_model.issue_invalid_glb_base_color");
    result.base[i] = std::clamp(pbr.base_color_factor[i], 0.0f, 1.0f);
  }
  const auto& view = pbr.base_color_texture;
  if (!view.texture)
    return result;
  uvSet = view.texcoord;
  if (view.has_transform) {
    const auto& t = view.transform;
    if (t.has_texcoord)
      uvSet = t.texcoord;
    result.offset = { t.offset[0], t.offset[1] };
    result.scale = { t.scale[0], t.scale[1], 1 };
    result.rotation = t.rotation;
  }
  require(finite(result.offset) && finite(result.scale) && std::isfinite(result.rotation) &&
            std::isfinite(result.cutoff),
          "easymetric_model.issue_invalid_glb_material");
  const auto& texture = *view.texture;
  require(texture.image && texture.image->buffer_view,
          "easymetric_model.issue_unsupported_embedded_glb_texture");
  int& id = textureIds[indexOf(out.gltf->textures, &texture)];
  if (id < 0) {
    Texture decoded;
    auto& image = images[indexOf(out.gltf->images, texture.image)];
    if (!image) {
      const auto& buffer = *texture.image->buffer_view;
      require(texturesRemaining > 0,
              "easymetric_model.issue_decoded_textures_exceed_128_mib");
      image = std::make_shared<Image>(decodeTexture(cgltf_buffer_view_data(&buffer), buffer.size));
      if (fitTextureToBudget(*image, textureBudget / texturesRemaining))
        addWarning(out.warnings,
                   "easymetric_model.issue_embedded_textures_reduced_to_fit_memory_budget");
      textureBudget -= image->rgba.size();
      --texturesRemaining;
    }
    decoded.image = image;
    if (texture.sampler) {
      decoded.wrapS = texture.sampler->wrap_s;
      decoded.wrapT = texture.sampler->wrap_t;
    }
    id = int(out.textures.size());
    out.textures.push_back(std::move(decoded));
  }
  result.texture = id;
  return result;
}

Primitive readPrimitive(Model::Data& out,
                        const cgltf_primitive& source,
                        std::vector<int>& textureIds,
                        std::vector<std::shared_ptr<Image>>& images,
                        std::size_t& textureBudget,
                        std::size_t& texturesRemaining,
                        std::size_t& morphVertices)
{
  require(source.type == cgltf_primitive_type_triangles && !source.has_draco_mesh_compression,
          "easymetric_model.issue_glb_contains_unsupported_or_compressed_geometr");
  const auto* pos = attribute(source, cgltf_attribute_type_position);
  const auto positions = unpack(pos, 3);
  const auto count = pos->count;
  Primitive result;
  int uvSet = 0;
  result.material = readMaterial(out, source.material, uvSet, textureIds, images,
                                 textureBudget, texturesRemaining);
  result.vertices.resize(count);
  const auto readAttribute = [&](cgltf_attribute_type type, std::size_t components, int index) {
    const auto* a = attribute(source, type, index);
    if (!a)
      return std::vector<float>{};
    require(a->count == count,
            "easymetric_model.issue_glb_vertex_attributes_have_different_lengths");
    return unpack(a, components);
  };
  const auto normal = readAttribute(cgltf_attribute_type_normal, 3, 0);
  const auto uv = readAttribute(cgltf_attribute_type_texcoord, 2, uvSet);
  const auto joints = readAttribute(cgltf_attribute_type_joints, 4, 0);
  const auto weights = readAttribute(cgltf_attribute_type_weights, 4, 0);
  if (attribute(source, cgltf_attribute_type_joints, 1))
    addWarning(out.warnings,
               "easymetric_model.issue_only_the_first_four_skin_weights_per_vertex_ar");
  require(result.material.texture < 0 || !uv.empty(),
          "easymetric_model.issue_textured_glb_is_missing_texture_coordinates");
  require(joints.empty() == weights.empty(),
          "easymetric_model.issue_glb_skin_is_missing_joint_indices_or_weights");
  result.skinned = !joints.empty();
  for (std::size_t i = 0; i < count; ++i) {
    auto& v = result.vertices[i];
    v.p = vec(positions.data() + 3 * i);
    if (!normal.empty())
      v.n = vec(normal.data() + 3 * i);
    if (!uv.empty())
      v.uv = { uv[2 * i], uv[2 * i + 1] };
    if (!joints.empty()) {
      float sum = 0;
      for (int j = 0; j < 4; ++j) {
        const float id = joints[4 * i + j], weight = weights[4 * i + j];
        require(id >= 0 && id < 65536 && std::floor(id) == id && weight >= 0 && weight <= 1,
                "easymetric_model.issue_invalid_glb_skin_weights");
        v.joints[j] = int(id);
        v.weights[j] = weight;
        sum += weight;
      }
      if (sum > 0)
        for (float& w : v.weights)
          w /= sum;
    }
  }
  require(source.targets_count <= kMaxMorphVertices / std::max<std::size_t>(1, count) &&
            source.targets_count * count <= kMaxMorphVertices - morphVertices,
          "easymetric_model.issue_glb_morph_targets_exceed_the_supported_size");
  morphVertices += source.targets_count * count;
  result.targets.resize(source.targets_count);
  for (std::size_t t = 0; t < source.targets_count; ++t) {
    const auto read = [&](cgltf_attribute_type type, std::vector<Vec3>& offsets) {
      for (std::size_t i = 0; i < source.targets[t].attributes_count; ++i) {
        const auto& a = source.targets[t].attributes[i];
        if (a.type != type)
          continue;
        require(a.data && a.data->count == count,
                "easymetric_model.issue_glb_vertex_attributes_have_different_lengths");
        const auto values = unpack(a.data, 3);
        offsets.resize(count);
        for (std::size_t v = 0; v < count; ++v)
          offsets[v] = vec(values.data() + 3 * v);
        return;
      }
    };
    read(cgltf_attribute_type_position, result.targets[t].p);
    if (!normal.empty())
      read(cgltf_attribute_type_normal, result.targets[t].n);
  }
  const auto n = source.indices ? source.indices->count : count;
  require(n > 0 && n % 3 == 0 && n / 3 <= kMaxTriangles,
          "easymetric_model.issue_invalid_glb_triangle_list");
  result.indices.resize(n);
  if (source.indices) {
    const auto indices = unpack(source.indices, 1);
    for (std::size_t i = 0; i < n; ++i) {
      const float id = indices[i];
      require(id >= 0 && id < float(count) && std::floor(id) == id,
              "easymetric_model.issue_glb_index_is_out_of_range");
      result.indices[i] = uint32_t(id);
    }
  }
  else {
    for (std::size_t i = 0; i < n; ++i)
      result.indices[i] = uint32_t(i);
  }
  return result;
}

std::size_t morphTargets(const cgltf_node& node)
{
  return node.mesh && node.mesh->primitives_count ? node.mesh->primitives[0].targets_count : 0;
}

void readAnimation(Model::Data& out, const Canceled& canceled)
{
  const auto& gltf = *out.gltf;
  std::size_t scalars = 0;
  for (std::size_t i = 0; i < gltf.animations_count; ++i) {
    checkpoint(canceled);
    const auto& animation = gltf.animations[i];
    auto& channels = out.channels.emplace_back();
    Clip clip{ animation.name ? animation.name : "Clip " + std::to_string(i + 1), 0, int(i) };
    for (std::size_t j = 0; j < animation.channels_count; ++j) {
      const auto& channel = animation.channels[j];
      const bool weights = channel.target_path == cgltf_animation_path_type_weights;
      if (!channel.target_node || channel.target_path == cgltf_animation_path_type_invalid ||
          (weights && morphTargets(*channel.target_node) == 0)) {
        addWarning(out.warnings,
                   "easymetric_model.issue_unsupported_animation_channels_are_ignored");
        continue;
      }
      require(channel.sampler && channel.sampler->input && channel.sampler->output &&
                (weights || !channel.target_node->has_matrix),
              "easymetric_model.issue_invalid_glb_animation_channel");
      const auto& sampler = *channel.sampler;
      // Weights are one scalar per target and key; the others, one vector per key.
      const std::size_t components =
        weights ? 1 : (channel.target_path == cgltf_animation_path_type_rotation ? 4 : 3);
      const std::size_t elements = weights ? morphTargets(*channel.target_node) : 1;
      const auto stride = sampler.interpolation == cgltf_interpolation_type_cubic_spline ? 3u : 1u;
      require(sampler.input->count * stride * elements == sampler.output->count,
              "easymetric_model.issue_glb_animation_key_counts_differ");
      scalars += sampler.input->count + sampler.output->count * components;
      require(scalars <= kMaxAnimationScalars,
              "easymetric_model.issue_glb_animation_data_exceeds_the_supported_size");
      Channel result{ indexOf(gltf.nodes, channel.target_node),
                      channel.target_path,
                      sampler.interpolation,
                      unpack(sampler.input, 1),
                      unpack(sampler.output, components, kMaxAnimationScalars) };
      require(result.times.front() >= 0 && result.times.back() <= kMaxDuration / 1000.0f &&
                std::adjacent_find(result.times.begin(),
                                   result.times.end(),
                                   std::greater_equal<float>{}) == result.times.end(),
              "easymetric_model.issue_glb_timestamps_must_increase_and_be_within_ten");
      clip.duration = std::max(clip.duration, int(std::ceil(double(result.times.back()) * 1000)));
      if (result.path == cgltf_animation_path_type_rotation) {
        // Sign-aligned average of the keys: the pose Activity scales around.
        const std::size_t keyStride = 4 * stride, first = stride == 3 ? 4 : 0;
        std::array<double, 4> sum{};
        Quat reference{};
        for (std::size_t k = 0; k + keyStride <= result.values.size(); k += keyStride) {
          const float* q = result.values.data() + k + first;
          if (k == 0)
            std::copy_n(q, 4, reference.begin());
          const float sign = q[0] * reference[0] + q[1] * reference[1] + q[2] * reference[2] +
                                 q[3] * reference[3] <
                               0 ?
                             -1.0f :
                             1.0f;
          for (int c = 0; c < 4; ++c)
            sum[c] += sign * q[c];
        }
        result.mean = normalized({ float(sum[0]), float(sum[1]), float(sum[2]), float(sum[3]) });
      }
      channels.push_back(std::move(result));
    }
    if (!channels.empty() && clip.duration > 0)
      out.clips.push_back(std::move(clip));
    else
      out.channels.pop_back();
  }
}

void interpolate(const Channel& channel, float time, float* value, std::size_t n)
{
  const auto& times = channel.times;
  const auto& data = channel.values;
  const bool cubic = channel.interpolation == cgltf_interpolation_type_cubic_spline;
  const bool rotation = channel.path == cgltf_animation_path_type_rotation;
  const auto stride = n * (cubic ? 3 : 1);
  const auto at = [&](std::size_t key) { return data.data() + key * stride + (cubic ? n : 0); };
  const auto next = std::upper_bound(times.begin(), times.end(), time);
  const std::size_t b = std::size_t(next - times.begin());
  if (b == 0 || b == times.size() || channel.interpolation == cgltf_interpolation_type_step) {
    std::copy_n(at(b ? b - 1 : 0), n, value);
  }
  else {
    const float dt = times[b] - times[b - 1];
    const float t = (time - times[b - 1]) / dt;
    const auto* left = at(b - 1);
    const auto* right = at(b);
    if (cubic) {
      const float t2 = t * t, t3 = t2 * t;
      const auto* outTangent = left + n;
      const auto* inTangent = right - n;
      for (std::size_t i = 0; i < n; ++i)
        value[i] = (2 * t3 - 3 * t2 + 1) * left[i] + (t3 - 2 * t2 + t) * dt * outTangent[i] +
                   (-2 * t3 + 3 * t2) * right[i] + (t3 - t2) * dt * inTangent[i];
    }
    else if (rotation) {
      Quat x, y;
      std::copy_n(left, 4, x.begin());
      std::copy_n(right, 4, y.begin());
      const auto q = slerp(x, y, t);
      std::copy(q.begin(), q.end(), value);
    }
    else {
      for (std::size_t i = 0; i < n; ++i)
        value[i] = left[i] * (1 - t) + right[i] * t;
    }
  }
  if (rotation) {
    const auto q = normalized({ value[0], value[1], value[2], value[3] });
    std::copy(q.begin(), q.end(), value);
  }
}

// Pose tweak strength at 100%, in degrees.
constexpr float kPostureDegrees = 12;    // Per spine joint (up to three).
constexpr float kGuardArmDegrees = 40;   // Upper arms forward.
constexpr float kGuardElbowDegrees = 60; // Forearms forward (positive Guard only).
constexpr float kArmSpaceDegrees = 30;   // Upper arms away from the body.
constexpr float kStanceDegrees = 14;     // Thighs away from the body.

bool hasPoseTweaks(const Settings& s)
{
  return s.posture != 0 || s.guard != 0 || s.armSpace != 0 || s.stance != 0;
}

Quat inverse(Quat q)
{
  return { -q[0], -q[1], -q[2], q[3] };
}

Quat axisAngle(Vec3 axis, float angle)
{
  const float s = std::sin(angle / 2);
  return { axis.x * s, axis.y * s, axis.z * s, std::cos(angle / 2) };
}

// `q` relative to `mean`, with the difference scaled by `amount`.
Quat amplify(Quat mean, Quat q, float amount)
{
  Quat d = multiply(inverse(mean), q);
  if (d[3] < 0)
    for (float& x : d)
      x = -x;
  const Vec3 axis = vec(d.data());
  const float s = length(axis);
  if (s < 1e-7f)
    return q;
  const float angle = 2 * std::atan2(s, d[3]);
  return normalized(multiply(mean, axisAngle(axis * (1 / s), angle * amount)));
}

// Rotation part of a world matrix that may carry scale.
Quat rotationOf(const Mat& m)
{
  const Vec3 x = unit(vec(m.data()));
  const Vec3 y = unit(vec(m.data() + 4) - x * dot(x, vec(m.data() + 4)));
  const Vec3 z = cross(x, y);
  const float trace = x.x + y.y + z.z;
  Quat q;
  if (trace > 0) {
    const float s = std::sqrt(trace + 1) * 2;
    q = { (y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, 0.25f * s };
  }
  else if (x.x > y.y && x.x > z.z) {
    const float s = std::sqrt(1 + x.x - y.y - z.z) * 2;
    q = { 0.25f * s, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s };
  }
  else if (y.y > z.z) {
    const float s = std::sqrt(1 + y.y - x.x - z.z) * 2;
    q = { (y.x + x.y) / s, 0.25f * s, (z.y + y.z) / s, (z.x - x.z) / s };
  }
  else {
    const float s = std::sqrt(1 + z.z - x.x - y.y) * 2;
    q = { (z.x + x.z) / s, (z.y + y.z) / s, 0.25f * s, (x.y - y.x) / s };
  }
  return normalized(q);
}

// Rotates a world matrix about its own origin; descendants follow.
void turn(Mat& m, Quat q)
{
  for (int c = 0; c < 3; ++c) {
    const Vec3 v = rotate(q, vec(m.data() + 4 * c));
    m[4 * c] = v.x;
    m[4 * c + 1] = v.y;
    m[4 * c + 2] = v.z;
  }
}

// Swings the bone from `m` towards the child at `childOffset` (parent space)
// by `degrees` towards `toward`. Returns the applied world rotation.
Quat swing(Mat& m, Vec3 childOffset, Vec3 toward, float degrees)
{
  if (degrees == 0)
    return { 0, 0, 0, 1 };
  const Vec3 origin = vec(m.data() + 12);
  const Vec3 dir = unit(transform(m, childOffset) - origin);
  const Vec3 axis = cross(dir, toward);
  const float n = length(axis);
  if (n < 1e-4f)
    return { 0, 0, 0, 1 };
  const Quat q = axisAngle(axis * (1 / n), radians(degrees));
  turn(m, q);
  return q;
}

// `settings` adds Activity (needs a clip) and the humanoid pose tweaks.
std::vector<Mat> worldMatrices(const Model::Data& data,
                               int clip,
                               float time,
                               const Settings* settings = nullptr)
{
  const auto& gltf = *data.gltf;
  std::vector<cgltf_node> nodes(gltf.nodes, gltf.nodes + gltf.nodes_count);
  const float activity = settings && clip >= 0 ? settings->activity / 100 : 1;
  if (clip >= 0) {
    for (const auto& channel : data.channels[clip]) {
      auto& node = nodes[channel.node];
      switch (channel.path) {
        case cgltf_animation_path_type_translation:
          interpolate(channel, time, node.translation, 3);
          break;
        case cgltf_animation_path_type_rotation:
          interpolate(channel, time, node.rotation, 4);
          if (activity != 1) {
            Quat q;
            std::copy_n(node.rotation, 4, q.begin());
            q = amplify(channel.mean, q, activity);
            std::copy(q.begin(), q.end(), node.rotation);
          }
          break;
        case cgltf_animation_path_type_scale: interpolate(channel, time, node.scale, 3); break;
        default:                              break;
      }
    }
  }
  const Rig& rig = data.rig;
  const bool tweak = settings && rig.valid && hasPoseTweaks(*settings);
  Vec3 lateral = rig.lateral, up = rig.up, forward = rig.forward;
  Quat leftLeg{ 0, 0, 0, 1 }, rightLeg{ 0, 0, 0, 1 };
  std::vector<Mat> world(nodes.size());
  for (int id : data.nodeOrder) {
    cgltf_node_transform_local(&nodes[id], world[id].data());
    if (nodes[id].parent)
      world[id] = multiply(world[indexOf(gltf.nodes, nodes[id].parent)], world[id]);
    if (!tweak)
      continue;
    const Settings& s = *settings;
    Mat& m = world[id];
    const auto bend = [&](Vec3 toward, float percent, float degrees) -> Quat {
      const int c = rig.child[id];
      if (c < 0)
        return { 0, 0, 0, 1 };
      const auto& child = nodes[c];
      return swing(m,
                   child.has_matrix ? vec(child.matrix + 12) : vec(child.translation),
                   toward,
                   percent / kMaxTweak * degrees);
    };
    if (id == rig.hips) {
      // The body frame follows the hips, so turning clips lean the right way.
      const Quat body = multiply(rotationOf(m), inverse(rig.hipsRest));
      lateral = rotate(body, rig.lateral);
      up = rotate(body, rig.up);
      forward = rotate(body, rig.forward);
      if (s.stance != 0) {
        // Spread legs get shorter vertically; lower the hips to keep the feet down.
        const float a = radians(std::abs(s.stance) / kMaxTweak * kStanceDegrees);
        const Vec3 drop = up * (rig.legLength * (1 - std::cos(a)));
        m[12] -= drop.x;
        m[13] -= drop.y;
        m[14] -= drop.z;
      }
    }
    else if (id == rig.spine[0] || id == rig.spine[1] || id == rig.spine[2]) {
      bend(forward, s.posture, kPostureDegrees);
    }
    else if (id == rig.leftArm || id == rig.rightArm) {
      bend(id == rig.leftArm ? lateral : lateral * -1, s.armSpace, kArmSpaceDegrees);
      bend(forward, s.guard, kGuardArmDegrees);
    }
    else if (id == rig.leftForeArm || id == rig.rightForeArm) {
      bend(forward, std::max(0.0f, s.guard), kGuardElbowDegrees);
    }
    else if (id == rig.leftUpLeg) {
      leftLeg = bend(lateral, s.stance, kStanceDegrees);
    }
    else if (id == rig.rightUpLeg) {
      rightLeg = bend(lateral * -1, s.stance, kStanceDegrees);
    }
    else if (id == rig.leftFoot || id == rig.rightFoot) {
      // Keep the soles' orientation when the thighs swing out.
      turn(m, inverse(id == rig.leftFoot ? leftLeg : rightLeg));
    }
  }
  return world;
}

void findRig(Model::Data& out)
{
  const auto& gltf = *out.gltf;
  auto& rig = out.rig;
  rig.child.assign(gltf.nodes_count, -1);
  // Skin joints first, so a mesh node named like a bone never wins.
  std::vector<int> candidates;
  for (std::size_t s = 0; s < gltf.skins_count; ++s)
    for (std::size_t j = 0; j < gltf.skins[s].joints_count; ++j)
      candidates.push_back(indexOf(gltf.nodes, gltf.skins[s].joints[j]));
  for (std::size_t i = 0; i < gltf.nodes_count; ++i)
    candidates.push_back(int(i));
  std::vector<std::pair<std::string, int>> byKey;
  const auto get = [&](const char* key) {
    for (const auto& [k, id] : byKey)
      if (k == key)
        return id;
    return -1;
  };
  for (int id : candidates) {
    const char* name = gltf.nodes[id].name;
    if (!name)
      continue;
    auto key = humanoidKey(name);
    if (!key.empty() && get(key.c_str()) < 0)
      byKey.emplace_back(std::move(key), id);
  }
  rig.hips = get("hips");
  rig.head = get("head");
  rig.spine = { get("spine"), get("spine1"), get("spine2") };
  rig.leftArm = get("leftarm");
  rig.rightArm = get("rightarm");
  rig.leftForeArm = get("leftforearm");
  rig.rightForeArm = get("rightforearm");
  rig.leftUpLeg = get("leftupleg");
  rig.rightUpLeg = get("rightupleg");
  rig.leftFoot = get("leftfoot");
  rig.rightFoot = get("rightfoot");
  const auto link = [&](int from, std::initializer_list<const char*> keys) {
    if (from < 0)
      return;
    for (const char* key : keys) {
      const int c = get(key);
      if (c >= 0 && gltf.nodes[c].parent == &gltf.nodes[from]) {
        rig.child[from] = c;
        return;
      }
    }
  };
  link(rig.spine[0], { "spine1", "spine2", "neck", "head" });
  link(rig.spine[1], { "spine2", "neck", "head" });
  link(rig.spine[2], { "neck", "head" });
  link(rig.leftArm, { "leftforearm" });
  link(rig.rightArm, { "rightforearm" });
  link(rig.leftForeArm, { "lefthand" });
  link(rig.rightForeArm, { "righthand" });
  link(rig.leftUpLeg, { "leftleg" });
  link(rig.rightUpLeg, { "rightleg" });

  int top = rig.head;
  for (int i = 2; top < 0 && i >= 0; --i)
    top = rig.spine[i];
  if (rig.hips < 0 || top < 0 || rig.leftUpLeg < 0 || rig.rightUpLeg < 0 || rig.leftArm < 0 ||
      rig.rightArm < 0)
    return;
  const auto rest = worldMatrices(out, -1, 0);
  const auto pos = [&](int id) { return vec(rest[id].data() + 12); };
  const Vec3 up = unit(pos(top) - pos(rig.hips));
  Vec3 lateral = pos(rig.leftUpLeg) - pos(rig.rightUpLeg);
  lateral = unit(lateral - up * dot(lateral, up));
  if (length(up) < 0.5f || length(lateral) < 0.5f)
    return;
  rig.up = up;
  rig.lateral = lateral;
  rig.forward = cross(lateral, up);
  rig.hipsRest = rotationOf(rest[rig.hips]);
  if (rig.leftFoot >= 0)
    rig.legLength = length(pos(rig.leftFoot) - pos(rig.leftUpLeg));
  rig.valid = true;
}

// For a skinned character, anchor the highest animated translation on the
// skeleton root's ancestor chain (usually Hips). Other bone translations must
// keep animating. Unskinned models use their highest animated node.
int motionAnchor(const Model::Data& data, int clip)
{
  if (clip < 0)
    return -1;
  const auto& gltf = *data.gltf;
  const auto& channels = data.channels[clip];
  std::vector<const cgltf_node*> candidates;
  if (gltf.skins_count) {
    const auto& skin = gltf.skins[0];
    for (std::size_t i = 0; i < skin.joints_count; ++i) {
      const auto* joint = skin.joints[i];
      if (std::find(skin.joints, skin.joints + skin.joints_count, joint->parent) !=
          skin.joints + skin.joints_count)
        continue;
      for (auto* node = joint; node; node = node->parent)
        candidates.push_back(node);
      break;
    }
    std::reverse(candidates.begin(), candidates.end());
  }
  int anchor = -1, bestDepth = std::numeric_limits<int>::max();
  for (const auto& channel : channels) {
    if (channel.path != cgltf_animation_path_type_translation)
      continue;
    const auto* node = &gltf.nodes[channel.node];
    if (gltf.skins_count &&
        std::find(candidates.begin(), candidates.end(), node) == candidates.end())
      continue;
    int depth = 0;
    for (auto* parent = node->parent; parent; parent = parent->parent)
      ++depth;
    if (depth < bestDepth) {
      anchor = channel.node;
      bestDepth = depth;
    }
  }
  return anchor;
}

// Weight of each morph target of a node: the clip's, or the ones it rests at.
std::vector<float> morphWeights(const Model::Data& data, int nodeId, int clip, float time)
{
  const auto& node = data.gltf->nodes[nodeId];
  std::vector<float> weights(morphTargets(node));
  if (weights.empty())
    return weights;
  if (clip >= 0) {
    for (const auto& channel : data.channels[clip])
      if (channel.node == nodeId && channel.path == cgltf_animation_path_type_weights) {
        interpolate(channel, time, weights.data(), weights.size());
        return weights;
      }
  }
  const auto* rest = node.weights_count ? node.weights : node.mesh->weights;
  const auto count = node.weights_count ? node.weights_count : node.mesh->weights_count;
  std::copy_n(rest, std::min(count, weights.size()), weights.begin());
  return weights;
}

template<class F>
void posedPrimitives(const Model::Data& data,
                     int clip,
                     float time,
                     const Canceled& canceled,
                     F f,
                     const Settings* settings = nullptr)
{
  const auto world = worldMatrices(data, clip, time, settings);
  const auto& gltf = *data.gltf;
  Vec3 heldDelta;
  if (settings && clip >= 0 &&
      (settings->holdPositionX || settings->holdPositionY || settings->holdPositionZ)) {
    const int anchor = motionAnchor(data, clip);
    if (anchor >= 0) {
      const auto reference = worldMatrices(data, clip, settings->start / 1000.0f, settings);
      heldDelta = { settings->holdPositionX ? world[anchor][12] - reference[anchor][12] : 0,
                    settings->holdPositionY ? world[anchor][13] - reference[anchor][13] : 0,
                    settings->holdPositionZ ? world[anchor][14] - reference[anchor][14] : 0 };
    }
  }
  for (const auto& instance : data.instances) {
    checkpoint(canceled);
    const auto& primitive = data.primitives[instance.primitive];
    const auto& node = gltf.nodes[instance.node];
    const auto& matrix = world[instance.node];
    const auto normal = normals(matrix);
    std::vector<Mat> joints, jointNormals;
    if (node.skin && primitive.skinned) {
      const auto& bind = data.bind[indexOf(gltf.skins, node.skin)];
      for (std::size_t i = 0; i < node.skin->joints_count; ++i) {
        joints.push_back(multiply(world[indexOf(gltf.nodes, node.skin->joints[i])], bind[i]));
        jointNormals.push_back(normals(joints.back()));
      }
    }
    const bool flipped = dot(vec(matrix.data()),
                             cross(vec(matrix.data() + 4), vec(matrix.data() + 8))) < 0;
    std::vector<std::pair<const MorphTarget*, float>> morphs;
    if (!primitive.targets.empty()) {
      const auto weights = morphWeights(data, instance.node, clip, time);
      for (std::size_t i = 0; i < std::min(weights.size(), primitive.targets.size()); ++i)
        if (weights[i] != 0)
          morphs.emplace_back(&primitive.targets[i], weights[i]);
    }
    std::vector<Vertex> vertices;
    vertices.reserve(primitive.vertices.size());
    for (auto v : primitive.vertices) {
      if ((vertices.size() & 4095u) == 0)
        checkpoint(canceled);
      for (const auto& [target, weight] : morphs) {
        if (!target->p.empty())
          v.p += target->p[vertices.size()] * weight;
        if (!target->n.empty())
          v.n += target->n[vertices.size()] * weight;
      }
      if (!joints.empty() && v.weights[0] + v.weights[1] + v.weights[2] + v.weights[3] > 0) {
        Vec3 p, n;
        for (int i = 0; i < 4; ++i) {
          if (v.weights[i] == 0)
            continue;
          const int joint = v.joints[i];
          require(std::size_t(joint) < joints.size(),
                  "easymetric_model.issue_glb_vertex_refers_to_a_missing_joint");
          p += transform(joints[joint], v.p) * v.weights[i];
          n += transform(jointNormals[joint], v.n) * v.weights[i];
        }
        v.p = p;
        v.n = unit(n);
      }
      else {
        v.p = transform(matrix, v.p);
        v.n = unit(transform(normal, v.n));
      }
      v.p = v.p - heldDelta;
      vertices.push_back(v);
    }
    f(primitive, vertices, flipped && joints.empty());
  }
}

} // namespace

Model::Model(std::vector<uint8_t> bytes, const Canceled& canceled)
  : m_data(std::make_unique<Data>())
{
  auto& out = *m_data;
  require(bytes.size() >= 20 && bytes.size() <= kMaxGlbBytes,
          "easymetric_model.issue_glb_must_be_a_valid_file_no_larger_than_32_mib");
  require(readU32(bytes.data()) == 0x46546c67 && readU32(bytes.data() + 4) == 2 &&
            readU32(bytes.data() + 8) == bytes.size() && readU32(bytes.data() + 12) % 4 == 0,
          "easymetric_model.issue_expected_a_complete_glb_2_0_file");
  out.bytes = std::move(bytes);
  cgltf_options options{};
  cgltf_data* parsed = nullptr;
  require(
    cgltf_parse(&options, out.bytes.data(), out.bytes.size(), &parsed) == cgltf_result_success,
    "easymetric_model.issue_could_not_parse_glb_2_0");
  out.gltf.reset(parsed);
  auto& gltf = *parsed;
  for (std::size_t i = 0; i < gltf.extensions_required_count; ++i) {
    const std::string_view extension(gltf.extensions_required[i]);
    if (extension != "KHR_texture_transform" && extension != "KHR_materials_unlit")
      throw ModelIssue("easymetric_model.issue_unsupported_required_glb_extension",
                       std::string(extension));
  }
  require(gltf.nodes_count > 0 && gltf.nodes_count <= 8192,
          "easymetric_model.issue_glb_must_have_1_to_8192_nodes");
  validateBuffers(gltf);
  require(cgltf_load_buffers(&options, parsed, nullptr) == cgltf_result_success &&
            cgltf_validate(parsed) == cgltf_result_success,
          "easymetric_model.issue_glb_data_failed_validation");

  // Sort parents before their children so pose evaluation never recurses.
  for (std::size_t i = 0; i < gltf.nodes_count; ++i)
    if (!gltf.nodes[i].parent)
      out.nodeOrder.push_back(int(i));
  for (std::size_t i = 0; i < out.nodeOrder.size(); ++i) {
    const auto& node = gltf.nodes[out.nodeOrder[i]];
    for (std::size_t j = 0; j < node.children_count; ++j) {
      require(out.nodeOrder.size() < gltf.nodes_count,
              "easymetric_model.issue_invalid_glb_node_hierarchy");
      out.nodeOrder.push_back(indexOf(gltf.nodes, node.children[j]));
    }
  }
  require(out.nodeOrder.size() == gltf.nodes_count,
          "easymetric_model.issue_invalid_glb_node_hierarchy");

  std::vector<int> sceneNodes;
  const auto* scene = gltf.scene ? gltf.scene : (gltf.scenes_count ? gltf.scenes : nullptr);
  if (scene) {
    for (std::size_t i = 0; i < scene->nodes_count; ++i)
      sceneNodes.push_back(indexOf(gltf.nodes, scene->nodes[i]));
  }
  else {
    for (int i : out.nodeOrder)
      if (!gltf.nodes[i].parent)
        sceneNodes.push_back(i);
  }
  std::vector<bool> seen(gltf.nodes_count);
  std::vector<std::vector<std::size_t>> meshPrimitives(gltf.meshes_count);
  std::vector<int> textureIds(gltf.textures_count, -1);
  std::vector<std::shared_ptr<Image>> images(gltf.images_count);
  std::vector<bool> usedImages(gltf.images_count);
  for (std::size_t i = 0; i < gltf.meshes_count; ++i)
    for (std::size_t j = 0; j < gltf.meshes[i].primitives_count; ++j) {
      const auto* material = gltf.meshes[i].primitives[j].material;
      if (material && material->has_pbr_metallic_roughness) {
        const auto* texture = material->pbr_metallic_roughness.base_color_texture.texture;
        if (texture && texture->image)
          usedImages[indexOf(gltf.images, texture->image)] = true;
      }
    }
  std::size_t texturesRemaining = std::count(usedImages.begin(), usedImages.end(), true);
  std::size_t budget = kMaxTextureBytes, triangles = 0, vertices = 0, morphVertices = 0;
  for (std::size_t i = 0; i < sceneNodes.size(); ++i) {
    checkpoint(canceled);
    const int id = sceneNodes[i];
    require(id >= 0 && std::size_t(id) < seen.size() && !seen[id],
            "easymetric_model.issue_invalid_glb_scene_hierarchy");
    seen[id] = true;
    const auto& node = gltf.nodes[id];
    for (std::size_t j = 0; j < node.children_count; ++j)
      sceneNodes.push_back(indexOf(gltf.nodes, node.children[j]));
    if (!node.mesh)
      continue;
    const auto& mesh = *node.mesh;
    auto& ids = meshPrimitives[indexOf(gltf.meshes, &mesh)];
    if (ids.empty()) {
      for (std::size_t j = 0; j < mesh.primitives_count; ++j) {
        const auto& primitive = mesh.primitives[j];
        const auto* positions = attribute(primitive, cgltf_attribute_type_position);
        require(positions && positions->count <= 1500000 - vertices,
                "easymetric_model.issue_glb_vertex_limit_exceeded");
        vertices += positions->count;
        ids.push_back(out.primitives.size());
        out.primitives.push_back(
          readPrimitive(out, primitive, textureIds, images, budget, texturesRemaining,
                        morphVertices));
      }
    }
    for (auto primitive : ids) {
      triangles += out.primitives[primitive].indices.size() / 3;
      require(triangles <= kMaxTriangles,
              "easymetric_model.issue_glb_exceeds_the_500_000_triangle_limit");
      out.instances.push_back({ id, primitive });
    }
  }
  require(!out.instances.empty(),
          "easymetric_model.issue_the_glb_scene_contains_no_triangle_meshes");

  const Mat identity{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
  std::size_t jointCount = 0;
  for (std::size_t i = 0; i < gltf.skins_count; ++i) {
    const auto& skin = gltf.skins[i];
    jointCount += skin.joints_count;
    require(jointCount <= 16384, "easymetric_model.issue_glb_exceeds_the_supported_joint_count");
    auto& bind = out.bind.emplace_back(skin.joints_count, identity);
    if (!skin.inverse_bind_matrices)
      continue;
    require(skin.inverse_bind_matrices->count == bind.size(),
            "easymetric_model.issue_invalid_glb_inverse_bind_matrices");
    const auto values = unpack(skin.inverse_bind_matrices, 16, 16384);
    for (std::size_t j = 0; j < bind.size(); ++j)
      std::copy_n(values.data() + j * 16, 16, bind[j].begin());
  }

  readAnimation(out, canceled);
  findRig(out);
  posedPrimitives(out, -1, 0, canceled, [&](const Primitive&, const auto& posed, bool) {
    for (const auto& v : posed)
      out.bounds.add(v.p);
  });
}

Model::~Model() = default;
const std::vector<uint8_t>& Model::bytes() const
{
  return m_data->bytes;
}
const std::vector<Clip>& Model::clips() const
{
  return m_data->clips;
}
const std::vector<std::string>& Model::warnings() const
{
  return m_data->warnings;
}
bool Model::humanoid() const
{
  return m_data->rig.valid;
}

int duration(const Settings& settings)
{
  if (!(settings.speed > 0) || settings.end <= settings.start)
    return 0;
  return int(std::clamp(std::round((settings.end - double(settings.start)) / settings.speed),
                        1.0,
                        double(kMaxDuration * 4)));
}

std::vector<Sample> samples(const Settings& s)
{
  const int total = duration(s);
  require(total > 0 && s.fps >= 1 && s.fps <= 60 && s.exportFrames >= 0 &&
            s.exportFrames <= kMaxBakeFrames,
          "easymetric_model.issue_set_a_valid_animation_range_and_frame_rate");
  const int n = s.exportFrames > 0 ?
                  s.exportFrames :
                  int(std::max(1.0, std::ceil(total * double(s.fps) / 1000)));
  require(n <= kMaxBakeFrames && s.width >= kMinSize && s.width <= kMaxSize && s.height >= kMinSize &&
            s.height <= kMaxSize && std::size_t(n) * s.width * s.height * 4 <= 128 * 1024 * 1024,
          "easymetric_model.issue_a_bake_may_contain_at_most_256_frames_and_128");
  std::vector<Sample> result;
  result.reserve(n);
  for (int i = 0; i < n; ++i) {
    const double t = s.exportFrames > 0 && !s.loop && n > 1 ?
                       double(i) * total / (n - 1) :
                       double(i) * total / n;
    const double next = double(i + 1) * total / n;
    result.push_back({ t, std::max(1, int(std::round(next) - std::round(t))) });
  }
  return result;
}

void Model::validate(const Settings& s) const
{
  require(
    s.width >= kMinSize && s.width <= kMaxSize && s.height >= kMinSize && s.height <= kMaxSize,
    "easymetric_model.issue_output_size_must_be_8_to_512_pixels_per_side");
  require(s.clip >= -1 && s.clip < int(clips().size()) && s.start >= 0 && s.end > s.start &&
            s.end <= (s.clip < 0 ? kMaxDuration : clips()[s.clip].duration) && s.speed >= 0.25f &&
            s.speed <= 4 && s.fps >= 1 && s.fps <= 60 && s.exportFrames >= 0 &&
            s.exportFrames <= kMaxBakeFrames,
          "easymetric_model.issue_invalid_animation_settings");
  require(finite(s.orientation) && finite(s.target) && std::isfinite(s.heading) &&
            std::isfinite(s.yaw) && std::isfinite(s.pitch) && std::abs(s.pitch) <= 75 &&
            std::isfinite(s.framing) && s.framing >= 1e-12f && s.framing <= 1e15f &&
            s.modelScale >= 0.01f && s.modelScale <= 100 && s.ambient >= 0 && s.ambient <= 2,
          "easymetric_model.issue_invalid_model_or_camera_settings");
  require(std::isfinite(s.shadowStrength) && s.shadowStrength >= 0 && s.shadowStrength <= 1,
          "easymetric_model.issue_invalid_lighting_settings");
  for (const float tweak : { s.posture, s.guard, s.armSpace, s.stance })
    require(std::isfinite(tweak) && std::abs(tweak) <= kMaxTweak,
            "easymetric_model.issue_invalid_pose_tweaks");
  require(std::isfinite(s.activity) && s.activity >= 0 && s.activity <= kMaxActivity,
          "easymetric_model.issue_invalid_pose_tweaks");
  require(s.shades >= kMinShades && s.shades <= kMaxShades &&
            s.outlineWidth >= kMinOutlineWidth && s.outlineWidth <= kMaxOutlineWidth,
          "easymetric_model.issue_invalid_shading_or_outline_settings");
  require(s.lights.size() <= 4, "easymetric_model.issue_at_most_four_lights_are_supported");
  for (const auto& light : s.lights)
    require(finite(light.position) && finite(light.color) && light.intensity >= 0 &&
              light.intensity <= 8 && light.range > 0 && light.range <= 1000 &&
              std::isfinite(light.azimuth) && std::isfinite(light.elevation),
            "easymetric_model.issue_invalid_lighting_settings");
  for (const auto* keys : { &s.position, &s.rotation, &s.scale }) {
    require(keys->size() <= 256, "easymetric_model.issue_at_most_256_keys_are_supported_per_track");
    int last = -1;
    for (const auto& key : *keys) {
      require(key.time > last && key.time <= kMaxDuration * 4 && finite(key.value),
              "easymetric_model.issue_invalid_motion_key");
      if (keys == &s.scale)
        require(key.value.x >= 0.01f && key.value.x <= 100,
                "easymetric_model.issue_invalid_scale_key");
      last = key.time;
    }
  }
}

namespace {

struct KeyInterval {
  Vec3 a, b;
  float t = 0;
};

KeyInterval interval(const std::vector<MotionKey>& keys, double time, Vec3 normal = {})
{
  if (keys.empty())
    return { normal, normal };
  const auto b = std::upper_bound(keys.begin(), keys.end(), time, [](double t, const MotionKey& k) {
    return t < k.time;
  });
  if (b == keys.begin())
    return { b->value, b->value };
  if (b == keys.end())
    return { keys.back().value, keys.back().value };
  const auto& a = *(b - 1);
  return { a.value, b->value, float((time - a.time) / (b->time - a.time)) };
}

Vec3 lerp(const KeyInterval& key)
{
  return key.a * (1 - key.t) + key.b * key.t;
}

template<class F>
void scenePose(const Model::Data& data,
               const Settings& s,
               double t,
               const Canceled& canceled,
               F f,
               bool rest = false)
{
  const float sourceTime = float(std::clamp(s.start + t * s.speed, double(s.start), double(s.end)) /
                                 1000);
  const Vec3 origin = data.bounds.center();
  const float extent = std::max(length(data.bounds.max - data.bounds.min), 1e-9f);
  const auto orientation = euler(s.orientation);
  const Vec3 pivot = s.basePivot ? Vec3{ 0, (data.bounds.min.y - origin.y) / extent, 0 } : Vec3{};
  const Vec3 translation = rest ? Vec3{} : lerp(interval(s.position, t));
  const auto angle = rest ? KeyInterval{} : interval(s.rotation, t);
  auto motion = slerp(euler(angle.a), euler(angle.b), angle.t);
  if (s.turntable && !rest)
    motion = multiply(euler({ 0, float(360 * t / std::max(1, duration(s))), 0 }), motion);
  const float scale = (rest ? 1 : lerp(interval(s.scale, t, { 1, 1, 1 })).x) * s.modelScale;
  posedPrimitives(
    data,
    rest ? -1 : s.clip,
    sourceTime,
    canceled,
    [&](const Primitive& primitive, auto& vertices, bool flipped) {
      for (auto& v : vertices) {
        v.p = rotate(motion, rotate(orientation, (v.p - origin) * (1 / extent) - pivot) * scale) +
              pivot + translation;
        v.n = rotate(motion, rotate(orientation, v.n));
      }
      f(primitive, vertices, flipped);
    },
    &s);
}

int nearestCoord(float x, int size, int wrap)
{
  if (!std::isfinite(x))
    return 0;
  if (wrap == 10497)
    x -= std::floor(x);
  else if (wrap == 33648)
    x = 1 - std::abs(std::fmod(std::abs(x), 2.0f) - 1);
  return std::min(size - 1, int(std::clamp(x, 0.0f, 1.0f) * size));
}

float srgbToLinear(float x)
{
  return x <= 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f);
}

uint8_t linearToSrgb(float x)
{
  x = std::clamp(x, 0.0f, 1.0f);
  const float value = x <= 0.0031308f ? x * 12.92f : 1.055f * std::pow(x, 1 / 2.4f) - 0.055f;
  return uint8_t(std::round(value * 255));
}

std::array<float, 4> baseColor(const Model::Data& data, const Material& m, Vec3 uv)
{
  auto color = m.base;
  if (m.texture >= 0) {
    const auto& t = data.textures[m.texture];
    const float a = std::cos(m.rotation), b = std::sin(m.rotation);
    const float u = m.offset.x + a * uv.x * m.scale.x - b * uv.y * m.scale.y;
    const float v = m.offset.y + b * uv.x * m.scale.x + a * uv.y * m.scale.y;
    const int x = nearestCoord(u, t.image->width, t.wrapS);
    const int y = nearestCoord(v, t.image->height, t.wrapT);
    const auto* p = &t.image->rgba[(std::size_t(y) * t.image->width + x) * 4];
    for (int i = 0; i < 3; ++i)
      color[i] *= srgbToLinear(p[i] / 255.0f);
    color[3] *= p[3] / 255.0f;
  }
  return color;
}

struct PosedVertex {
  Vec3 p, n, uv;
};

struct PosedMesh {
  const Primitive* primitive = nullptr;
  std::vector<PosedVertex> vertices;
  bool flipped = false;
};

struct TriRef {
  uint32_t mesh = 0;
  uint32_t tri = 0;
};

struct BvhNode {
  Vec3 min, max;
  uint32_t leftFirst = 0;
  uint32_t count = 0;
};

struct ShadowBvh {
  std::vector<TriRef> refs;
  std::vector<BvhNode> nodes;
};

struct BuildItem {
  TriRef ref;
  Vec3 min, max, centroid;
};

float axisValue(Vec3 v, int axis)
{
  return axis == 0 ? v.x : (axis == 1 ? v.y : v.z);
}

void subdivideBvh(std::vector<BuildItem>& items,
                  ShadowBvh& bvh,
                  uint32_t nodeIdx,
                  uint32_t start,
                  uint32_t count,
                  int depth,
                  float diagEps,
                  const Canceled& canceled)
{
  if ((bvh.nodes.size() & 1023u) == 0)
    checkpoint(canceled);
  Vec3 bmin = items[start].min, bmax = items[start].max;
  Vec3 cmin = items[start].centroid, cmax = items[start].centroid;
  for (uint32_t i = start + 1; i < start + count; ++i) {
    const auto& item = items[i];
    bmin = { std::min(bmin.x, item.min.x),
             std::min(bmin.y, item.min.y),
             std::min(bmin.z, item.min.z) };
    bmax = { std::max(bmax.x, item.max.x),
             std::max(bmax.y, item.max.y),
             std::max(bmax.z, item.max.z) };
    cmin = { std::min(cmin.x, item.centroid.x),
             std::min(cmin.y, item.centroid.y),
             std::min(cmin.z, item.centroid.z) };
    cmax = { std::max(cmax.x, item.centroid.x),
             std::max(cmax.y, item.centroid.y),
             std::max(cmax.z, item.centroid.z) };
  }
  bvh.nodes[nodeIdx].min = bmin;
  bvh.nodes[nodeIdx].max = bmax;
  if (count <= 4) {
    bvh.nodes[nodeIdx].leftFirst = start;
    bvh.nodes[nodeIdx].count = count;
    return;
  }
  const Vec3 diag = cmax - cmin;
  const int axis = (diag.x >= diag.y && diag.x >= diag.z) ? 0 : (diag.y >= diag.z ? 1 : 2);
  if (axisValue(diag, axis) <= diagEps) {
    bvh.nodes[nodeIdx].leftFirst = start;
    bvh.nodes[nodeIdx].count = count;
    return;
  }
  uint32_t mid = start;
  if (depth < 24) {
    const float split = 0.5f * (axisValue(cmin, axis) + axisValue(cmax, axis));
    const auto it = std::partition(items.begin() + start,
                                   items.begin() + start + count,
                                   [axis, split](const BuildItem& item) {
                                     return axisValue(item.centroid, axis) < split;
                                   });
    mid = uint32_t(it - items.begin());
  }
  if (depth >= 24 || mid == start || mid == start + count) {
    mid = start + count / 2;
    std::nth_element(items.begin() + start,
                     items.begin() + mid,
                     items.begin() + start + count,
                     [axis](const BuildItem& a, const BuildItem& b) {
                       return axisValue(a.centroid, axis) < axisValue(b.centroid, axis);
                     });
  }
  const uint32_t leftIdx = uint32_t(bvh.nodes.size());
  bvh.nodes.emplace_back();
  bvh.nodes.emplace_back();
  bvh.nodes[nodeIdx].leftFirst = leftIdx;
  bvh.nodes[nodeIdx].count = 0;
  subdivideBvh(items, bvh, leftIdx, start, mid - start, depth + 1, diagEps, canceled);
  subdivideBvh(items, bvh, leftIdx + 1, mid, start + count - mid, depth + 1, diagEps, canceled);
}

ShadowBvh buildShadowBvh(const std::vector<PosedMesh>& meshes,
                         float sceneExtent,
                         const Canceled& canceled)
{
  ShadowBvh bvh;
  std::size_t totalTris = 0;
  for (const auto& mesh : meshes)
    totalTris += mesh.primitive->indices.size() / 3;
  if (!totalTris)
    return bvh;
  std::vector<BuildItem> items;
  items.reserve(totalTris);
  for (std::size_t m = 0; m < meshes.size(); ++m) {
    const auto& mesh = meshes[m];
    const auto& indices = mesh.primitive->indices;
    const uint32_t triCount = uint32_t(indices.size() / 3);
    for (uint32_t t = 0; t < triCount; ++t) {
      if ((items.size() & 4095u) == 0)
        checkpoint(canceled);
      const Vec3& a = mesh.vertices[indices[t * 3]].p;
      const Vec3& b = mesh.vertices[indices[t * 3 + 1]].p;
      const Vec3& c = mesh.vertices[indices[t * 3 + 2]].p;
      BuildItem item;
      item.ref = { uint32_t(m), t };
      item.min = { std::min({ a.x, b.x, c.x }),
                   std::min({ a.y, b.y, c.y }),
                   std::min({ a.z, b.z, c.z }) };
      item.max = { std::max({ a.x, b.x, c.x }),
                   std::max({ a.y, b.y, c.y }),
                   std::max({ a.z, b.z, c.z }) };
      item.centroid = (a + b + c) * (1.0f / 3.0f);
      items.push_back(item);
    }
  }
  bvh.nodes.reserve(items.size() * 2);
  bvh.nodes.emplace_back();
  const float diagEps = std::max(1e-12f * sceneExtent, 1e-24f);
  subdivideBvh(items, bvh, 0, 0, uint32_t(items.size()), 0, diagEps, canceled);
  bvh.refs.reserve(items.size());
  for (const auto& item : items)
    bvh.refs.push_back(item.ref);
  return bvh;
}

bool occluded(const Model::Data& data,
              const std::vector<PosedMesh>& meshes,
              const ShadowBvh& bvh,
              float detEps,
              Vec3 origin,
              Vec3 dir,
              float tMin,
              float tMax,
              int skipMesh,
              uint32_t skipTri)
{
  if (bvh.nodes.empty())
    return false;
  const float o[3] = { origin.x, origin.y, origin.z };
  const float d[3] = { dir.x, dir.y, dir.z };
  bool zero[3];
  float inv[3];
  for (int k = 0; k < 3; ++k) {
    zero[k] = std::abs(d[k]) < 1e-12f;
    inv[k] = zero[k] ? 0.0f : 1.0f / d[k];
  }
  const auto hitBox = [&](const BvhNode& node) {
    float lo = tMin;
    float hi = tMax;
    const float bmin[3] = { node.min.x, node.min.y, node.min.z };
    const float bmax[3] = { node.max.x, node.max.y, node.max.z };
    for (int k = 0; k < 3; ++k) {
      if (zero[k]) {
        if (o[k] < bmin[k] || o[k] > bmax[k])
          return false;
      }
      else {
        float t0 = (bmin[k] - o[k]) * inv[k];
        float t1 = (bmax[k] - o[k]) * inv[k];
        if (t0 > t1)
          std::swap(t0, t1);
        lo = std::max(lo, t0);
        hi = std::min(hi, t1);
        if (lo > hi)
          return false;
      }
    }
    return true;
  };
  if (!hitBox(bvh.nodes[0]))
    return false;
  uint32_t stack[128];
  int sp = 0;
  stack[sp++] = 0;
  while (sp > 0) {
    const auto& node = bvh.nodes[stack[--sp]];
    if (node.count > 0) {
      for (uint32_t i = 0; i < node.count; ++i) {
        const auto& ref = bvh.refs[node.leftFirst + i];
        if (int(ref.mesh) == skipMesh && ref.tri == skipTri)
          continue;
        const auto& mesh = meshes[ref.mesh];
        const auto& indices = mesh.primitive->indices;
        const auto& va = mesh.vertices[indices[ref.tri * 3]];
        const auto& vb = mesh.vertices[indices[ref.tri * 3 + 1]];
        const auto& vc = mesh.vertices[indices[ref.tri * 3 + 2]];
        const Vec3 e1 = vb.p - va.p;
        const Vec3 e2 = vc.p - va.p;
        const Vec3 pvec = cross(dir, e2);
        const float det = dot(e1, pvec);
        if (std::abs(det) < detEps)
          continue;
        // For single-sided meshes, only light-facing front triangles cast shadows;
        // this also prevents shadow-terminator rays from hitting the inside back wall.
        if (!mesh.primitive->material.doubleSided && (mesh.flipped ? det <= 0.0f : det >= 0.0f))
          continue;
        const float invDet = 1.0f / det;
        const Vec3 tvec = origin - va.p;
        const float u = dot(tvec, pvec) * invDet;
        if (u < -1e-5f || u > 1.0f + 1e-5f)
          continue;
        const Vec3 qvec = cross(tvec, e1);
        const float v = dot(dir, qvec) * invDet;
        if (v < -1e-5f || u + v > 1.0f + 1e-5f)
          continue;
        const float t = dot(e2, qvec) * invDet;
        if (t <= tMin || t >= tMax)
          continue;
        if (mesh.primitive->material.masked) {
          const float w = 1.0f - u - v;
          const Vec3 uv = va.uv * w + vb.uv * u + vc.uv * v;
          const auto color = baseColor(data, mesh.primitive->material, uv);
          if (color[3] < mesh.primitive->material.cutoff)
            continue;
        }
        return true;
      }
    }
    else {
      const uint32_t left = node.leftFirst;
      const uint32_t right = left + 1;
      if (sp < 126) {
        if (hitBox(bvh.nodes[left]))
          stack[sp++] = left;
        if (hitBox(bvh.nodes[right]))
          stack[sp++] = right;
      }
    }
  }
  return false;
}

Vec3 illuminate(const Model::Data& data,
                const Settings& settings,
                const std::vector<PosedMesh>& meshes,
                const ShadowBvh& bvh,
                float shadowBias,
                float detEps,
                int meshIdx,
                uint32_t triIdx,
                Vec3 point,
                Vec3 shadowPoint,
                Vec3 normal,
                Vec3 faceNormal)
{
  Vec3 result{ settings.ambient, settings.ambient, settings.ambient };
  for (const auto& light : settings.lights) {
    if (!light.enabled || light.intensity <= 0 ||
        (light.color.x <= 0 && light.color.y <= 0 && light.color.z <= 0))
      continue;
    Vec3 direction = lightDirection(light);
    float attenuation = 1;
    float maxDist = std::numeric_limits<float>::infinity();
    if (light.point) {
      const auto delta = light.position - point;
      const float distance = length(delta);
      if (distance >= light.range || distance < 1e-9f)
        continue;
      direction = delta * (1 / distance);
      attenuation = 1 - distance / light.range;
      attenuation *= attenuation;
      maxDist = std::max(0.0f, distance - shadowBias);
    }
    const float ndotl = std::max(0.0f, dot(normal, direction));
    if (ndotl <= 0)
      continue;
    float shadow = 1.0f;
    if (settings.shadowStrength > 0 && !bvh.nodes.empty() && maxDist > 0) {
      const Vec3 rayOrigin = shadowPoint + faceNormal * shadowBias;
      if (occluded(data, meshes, bvh, detEps, rayOrigin, direction, 0.0f, maxDist, meshIdx, triIdx))
        shadow = 1.0f - settings.shadowStrength;
    }
    result += light.color * (light.intensity * attenuation * ndotl * shadow);
  }
  return result;
}

float luminance(Vec3 c)
{
  return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z;
}

std::pair<float, float> sceneLightBounds(const Settings& s)
{
  const float minLum = std::max(0.0f, s.ambient);
  float pointDirect = 0.0f;
  struct DirLight {
    Vec3 dir;
    float weight;
  };
  std::vector<DirLight> dirLights;
  for (const auto& light : s.lights) {
    if (!light.enabled || light.intensity <= 0)
      continue;
    const float w = std::max(0.0f, luminance(light.color)) * light.intensity;
    if (w <= 0.0f)
      continue;
    if (light.point)
      pointDirect += w;
    else
      dirLights.push_back({ unit(lightDirection(light)), w });
  }
  float dirDirect = 0.0f;
  if (!dirLights.empty()) {
    std::vector<Vec3> candidates;
    candidates.reserve(dirLights.size() + 26);
    for (const auto& dl : dirLights)
      candidates.push_back(dl.dir);
    for (int iz = -1; iz <= 1; ++iz)
      for (int iy = -1; iy <= 1; ++iy)
        for (int ix = -1; ix <= 1; ++ix)
          if (ix || iy || iz)
            candidates.push_back(unit(Vec3{ float(ix), float(iy), float(iz) }));
    for (const Vec3& n : candidates) {
      float sum = 0.0f;
      for (const auto& dl : dirLights)
        sum += std::max(0.0f, dot(n, dl.dir)) * dl.weight;
      dirDirect = std::max(dirDirect, sum);
    }
  }
  return { minLum, minLum + pointDirect + dirDirect };
}

Vec3 quantizeLight(Vec3 light, float minLum, float maxLum, int shades)
{
  const float span = maxLum - minLum;
  if (span <= 1e-6f || shades < 2)
    return light;
  const float l = luminance(light);
  const float f = std::clamp((l - minLum) / span, 0.0f, 1.0f);
  const float p = std::pow(f, 1.0f / 2.2f);
  const float q = std::round(p * float(shades - 1)) / float(shades - 1);
  const float target = minLum + std::pow(q, 2.2f) * span;
  if (l > 1e-6f)
    return light * (target / l);
  return { target, target, target };
}

void blendPixelOver(uint8_t* dst, const std::array<uint8_t, 4>& src)
{
  const uint8_t sa8 = src[3];
  if (sa8 == 0)
    return;
  if (sa8 == 255 || dst[3] == 0) {
    dst[0] = src[0];
    dst[1] = src[1];
    dst[2] = src[2];
    dst[3] = src[3];
    return;
  }
  const float sa = sa8 / 255.0f;
  const float da = dst[3] / 255.0f;
  const float outA = sa + da * (1.0f - sa);
  if (outA <= 0.0f) {
    dst[0] = dst[1] = dst[2] = dst[3] = 0;
    return;
  }
  for (int c = 0; c < 3; ++c) {
    const float sc = src[c] / 255.0f;
    const float dc = dst[c] / 255.0f;
    const float outC = (sc * sa + dc * da * (1.0f - sa)) / outA;
    dst[c] = uint8_t(std::round(std::clamp(outC, 0.0f, 1.0f) * 255.0f));
  }
  dst[3] = uint8_t(std::round(std::clamp(outA, 0.0f, 1.0f) * 255.0f));
}

uint8_t groundShadowAlpha(const Model::Data& data,
                          const Settings& settings,
                          const std::vector<PosedMesh>& meshes,
                          const ShadowBvh& bvh,
                          float shadowBias,
                          float detEps,
                          float groundY,
                          Vec3 point)
{
  float totalDirect = 0.0f;
  float blockedDirect = 0.0f;
  for (const auto& light : settings.lights) {
    if (!light.enabled || light.intensity <= 0 ||
        (light.color.x <= 0 && light.color.y <= 0 && light.color.z <= 0))
      continue;
    Vec3 direction = lightDirection(light);
    float attenuation = 1.0f;
    float maxDist = std::numeric_limits<float>::infinity();
    if (light.point) {
      const auto delta = light.position - point;
      const float distance = length(delta);
      if (distance >= light.range || distance < 1e-9f)
        continue;
      direction = delta * (1.0f / distance);
      attenuation = 1.0f - distance / light.range;
      attenuation *= attenuation;
      maxDist = std::max(0.0f, distance - shadowBias);
    }
    if (direction.y <= 1e-4f)
      continue;
    const float lum = luminance(light.color) * light.intensity * attenuation * direction.y;
    if (lum <= 0.0f)
      continue;
    totalDirect += lum;
    if (maxDist > 0.0f) {
      const Vec3 rayOrigin{ point.x, groundY + shadowBias, point.z };
      if (occluded(data, meshes, bvh, detEps, rayOrigin, direction, 0.0f, maxDist, -1, 0))
        blockedDirect += lum;
    }
  }
  if (totalDirect <= 0.0f || blockedDirect <= 0.0f)
    return 0;
  const float denom = settings.ambient + totalDirect;
  const float alpha = std::clamp(settings.shadowStrength * (blockedDirect / denom), 0.0f, 1.0f);
  return uint8_t(std::round(alpha * 255.0f));
}

float edge(Vec3 a, Vec3 b, Vec3 p)
{
  return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}

Vec3 projectWithAxes(const Settings& s, const Axes& axes, Vec3 point)
{
  const Vec3 v = point - s.target;
  const float scale = std::min(s.width, s.height) / s.framing;
  return { s.width * 0.5f + dot(v, axes.right) * scale,
           s.height * 0.5f - dot(v, axes.up) * scale,
           dot(v, axes.front) };
}

} // namespace

Vec3 project(const Settings& s, Vec3 point)
{
  return projectWithAxes(s, camera(s), point);
}

Vec3 moveInView(const Settings& s, Vec3 point, float dx, float dy)
{
  const auto axes = camera(s);
  return point + (axes.right * dx - axes.up * dy) * (s.framing / std::min(s.width, s.height));
}

Vec3 lightDirection(const Light& light)
{
  const float yaw = radians(light.azimuth), pitch = radians(light.elevation);
  return { std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch) };
}

void Model::fit(Settings& s, bool sequence, const Canceled& canceled) const
{
  validate(s);
  Bounds bounds;
  const auto include = [&](double time, bool rest) {
    scenePose(
      *m_data,
      s,
      time,
      canceled,
      [&](const Primitive&, const auto& vertices, bool) {
        for (const Vertex& v : vertices)
          bounds.add(v.p);
      },
      rest);
  };
  if (sequence) {
    const int total = duration(s);
    // A clip too long to bake in one go can still be looked at and trimmed.
    Settings sampled = s;
    sampled.width = sampled.height = kMinSize;
    if (total * double(s.fps) / 1000 > kMaxBakeFrames)
      sampled.exportFrames = kMaxBakeFrames;
    const auto seq = samples(sampled);
    for (const auto& sample : seq)
      include(sample.time, false);
    const int dense = std::max(int(seq.size()), 32);
    for (int i = 0; i <= dense; ++i)
      include(total > 0 ? double(i) * total / dense : 0.0, false);
  }
  else {
    include(0, true);
  }
  s.target = bounds.center();
  // Use one bounding sphere so orbiting and switching direction keeps a fixed scale.
  s.framing = std::max(0.001f, length(bounds.max - bounds.min) * 1.12f);
}

bool Model::fitIfClipped(Settings& s, const Canceled& canceled) const
{
  validate(s);
  const int total = duration(s);
  const auto axes = camera(s);
  Bounds bounds;
  bool clipped = false;
  const auto inspect = [&](double t) {
    scenePose(
      *m_data,
      s,
      t,
      canceled,
      [&](const Primitive&, const auto& vertices, bool) {
        for (const Vertex& v : vertices) {
          bounds.add(v.p);
          const Vec3 p = projectWithAxes(s, axes, v.p);
          if (p.x < 0.0f || p.x > float(s.width) || p.y < 0.0f || p.y > float(s.height))
            clipped = true;
        }
      },
      false);
  };
  const auto seq = samples(s);
  for (const auto& sample : seq)
    inspect(sample.time);
  const int dense = std::max(int(seq.size()), 32);
  for (int i = 0; i <= dense; ++i)
    inspect(total > 0 ? double(i) * total / dense : 0.0);
  if (!clipped || bounds.empty)
    return false;
  s.target = bounds.center();
  s.framing = std::max(0.001f, length(bounds.max - bounds.min) * 1.12f);
  return true;
}

Image Model::render(const Settings& s, double time, const Canceled& canceled) const
{
  return renderLayers(s, time, canceled).combined;
}

RenderResult Model::renderLayers(const Settings& s, double time, const Canceled& canceled) const
{
  validate(s);
  struct HitPixel {
    int mesh = -1;
    uint32_t tri = 0;
    Vec3 point;
    Vec3 shadowPoint;
    Vec3 normal;
    Vec3 faceNormal;
    std::array<float, 4> color{};
    bool unlit = false;
  };
  const std::size_t pixelCount = std::size_t(s.width) * s.height;
  Image modelImg{ s.width, s.height, std::vector<uint8_t>(pixelCount * 4) };
  Image outlineImg{ s.width, s.height, std::vector<uint8_t>(pixelCount * 4) };
  std::vector<float> depth(pixelCount, -std::numeric_limits<float>::infinity());
  std::vector<HitPixel> hits(pixelCount);
  const auto axes = camera(s);
  std::vector<PosedMesh> meshes;
  Bounds posedBounds;
  scenePose(*m_data,
            s,
            time,
            canceled,
            [&](const Primitive& primitive, const auto& vertices, bool flipped) {
              const int meshIdx = int(meshes.size());
              auto& posed = meshes.emplace_back();
              posed.primitive = &primitive;
              posed.flipped = flipped;
              posed.vertices.reserve(vertices.size());
              std::vector<Vec3> screen;
              screen.reserve(vertices.size());
              for (const Vertex& v : vertices) {
                posedBounds.add(v.p);
                posed.vertices.push_back({ v.p, v.n, v.uv });
                screen.push_back(projectWithAxes(s, axes, v.p));
              }
              for (std::size_t i = 0; i < primitive.indices.size(); i += 3) {
                if (((i / 3) & 255u) == 0)
                  checkpoint(canceled);
                const auto ia = primitive.indices[i], ib = primitive.indices[i + 1],
                           ic = primitive.indices[i + 2];
                const Vec3 a = screen[ia], b = screen[ib], c = screen[ic];
                if (!finite(a) || !finite(b) || !finite(c))
                  throw ModelIssue("easymetric_model.issue_the_sampled_glb_pose_is_out_of_range");
                const float area = edge(a, b, c);
                const bool back = (area > 0) != flipped;
                if (!std::isfinite(area) || std::abs(area) < 1e-8f ||
                    (back && !primitive.material.doubleSided))
                  continue;
                const auto lower = [](float a, float b, float c, int size) {
                  return int(std::clamp(std::floor(std::min({ a, b, c })), 0.0f, float(size)));
                };
                const auto upper = [](float a, float b, float c, int size) {
                  return int(std::clamp(std::ceil(std::max({ a, b, c })), 0.0f, float(size)));
                };
                const int x0 = lower(a.x, b.x, c.x, s.width), x1 = upper(a.x, b.x, c.x, s.width);
                const int y0 = lower(a.y, b.y, c.y, s.height), y1 = upper(a.y, b.y, c.y, s.height);
                const Vertex& va = vertices[ia];
                const Vertex& vb = vertices[ib];
                const Vertex& vc = vertices[ic];
                const Vec3 face = unit(cross(vb.p - va.p, vc.p - va.p)) * (flipped ? -1.0f : 1.0f);
                const Vec3 faceNormal = back ? face * -1.0f : face;
                const uint32_t triIdx = uint32_t(i / 3);
                for (int y = y0; y < y1; ++y) {
                  if ((y & 31) == 0)
                    checkpoint(canceled);
                  for (int x = x0; x < x1; ++x) {
                    const Vec3 pixel{ x + 0.5f, y + 0.5f };
                    const float u = edge(b, c, pixel) / area;
                    const float v = edge(c, a, pixel) / area;
                    const float w = 1 - u - v;
                    if (std::min({ u, v, w }) < -1e-6f)
                      continue;
                    const float z = a.z * u + b.z * v + c.z * w;
                    const auto index = std::size_t(y) * s.width + x;
                    if (z <= depth[index])
                      continue;
                    const auto color =
                      baseColor(*m_data, primitive.material, va.uv * u + vb.uv * v + vc.uv * w);
                    if (primitive.material.masked && color[3] < primitive.material.cutoff)
                      continue;
                    Vec3 normal = unit(va.n * u + vb.n * v + vc.n * w);
                    if (dot(normal, normal) == 0)
                      normal = faceNormal;
                    else if (back)
                      normal = normal * -1;
                    const Vec3 hitPoint = va.p * u + vb.p * v + vc.p * w;
                    const float nSign = back ? -1.0f : 1.0f;
                    const Vec3 na = va.n * nSign, nb = vb.n * nSign, nc = vc.n * nSign;
                    const Vec3 shadowPoint =
                      hitPoint + na * (u * std::max(0.0f, dot(va.p - hitPoint, na))) +
                      nb * (v * std::max(0.0f, dot(vb.p - hitPoint, nb))) +
                      nc * (w * std::max(0.0f, dot(vc.p - hitPoint, nc)));
                    depth[index] = z;
                    hits[index] = { meshIdx,
                                    triIdx,
                                    hitPoint,
                                    shadowPoint,
                                    normal,
                                    faceNormal,
                                    color,
                                    primitive.material.unlit };
                  }
                }
              }
            });

  const bool anyActiveLight = std::any_of(s.lights.begin(), s.lights.end(), [](const Light& l) {
    return l.enabled && l.intensity > 0 &&
           (l.color.x > 0 || l.color.y > 0 || l.color.z > 0);
  });
  const bool needShadows = s.shadowStrength > 0 && anyActiveLight;
  const float sceneExtent = posedBounds.empty ? 1.0f :
                                                std::max(length(posedBounds.max - posedBounds.min),
                                                         1e-12f);
  const ShadowBvh bvh = needShadows ? buildShadowBvh(meshes, sceneExtent, canceled) : ShadowBvh{};
  const float shadowBias = std::max(1e-4f * sceneExtent, 1e-12f);
  const float detEps = std::max(1e-12f * sceneExtent * sceneExtent, 1e-24f);
  const bool drawGround = s.groundShadow && needShadows && axes.front.y > 1e-3f &&
                          !bvh.nodes.empty() && !posedBounds.empty;
  const float groundY = posedBounds.empty ? 0.0f : posedBounds.min.y;
  const float invScale = s.framing / std::min(s.width, s.height);
  const auto [minLightLum, maxLightLum] = sceneLightBounds(s);

  for (int y = 0; y < s.height; ++y) {
    if ((y & 7) == 0)
      checkpoint(canceled);
    const float v = (s.height * 0.5f - (y + 0.5f)) * invScale;
    for (int x = 0; x < s.width; ++x) {
      const auto index = std::size_t(y) * s.width + x;
      const auto& hit = hits[index];
      const auto p = index * 4;
      if (hit.mesh >= 0) {
        Vec3 light = hit.unlit ? Vec3{ 1, 1, 1 } :
                                 illuminate(*m_data,
                                            s,
                                            meshes,
                                            bvh,
                                            shadowBias,
                                            detEps,
                                            hit.mesh,
                                            hit.tri,
                                            hit.point,
                                            hit.shadowPoint,
                                            hit.normal,
                                            hit.faceNormal);
        if (!hit.unlit && s.shadesEnabled)
          light = quantizeLight(light, minLightLum, maxLightLum, s.shades);
        modelImg.rgba[p] = linearToSrgb(hit.color[0] * light.x);
        modelImg.rgba[p + 1] = linearToSrgb(hit.color[1] * light.y);
        modelImg.rgba[p + 2] = linearToSrgb(hit.color[2] * light.z);
        modelImg.rgba[p + 3] = 255;
      }
      else if (drawGround) {
        const float u = (x + 0.5f - s.width * 0.5f) * invScale;
        const float tCam = (groundY - s.target.y - axes.right.y * u - axes.up.y * v) /
                           axes.front.y;
        const Vec3 g = s.target + axes.right * u + axes.up * v + axes.front * tCam;
        if (finite(g)) {
          const uint8_t alpha =
            groundShadowAlpha(*m_data, s, meshes, bvh, shadowBias, detEps, groundY, g);
          if (alpha > 0)
            modelImg.rgba[p + 3] = alpha;
        }
      }
    }
  }

  Image combined = modelImg;
  if (s.outlineEnabled && s.outlineColor[3] > 0) {
    const int r = s.outlineWidth;
    std::vector<std::pair<int, int>> offsets;
    offsets.reserve(std::size_t((2 * r + 1) * (2 * r + 1)));
    for (int dy = -r; dy <= r; ++dy) {
      for (int dx = -r; dx <= r; ++dx) {
        if ((dx != 0 || dy != 0) && dx * dx + dy * dy <= r * r)
          offsets.emplace_back(dx, dy);
      }
    }
    for (int y = 0; y < s.height; ++y) {
      for (int x = 0; x < s.width; ++x) {
        const auto index = std::size_t(y) * s.width + x;
        if (hits[index].mesh >= 0)
          continue;
        bool adjacent = false;
        for (const auto& [dx, dy] : offsets) {
          const int nx = x + dx;
          const int ny = y + dy;
          if (nx >= 0 && nx < s.width && ny >= 0 && ny < s.height &&
              hits[std::size_t(ny) * s.width + nx].mesh >= 0) {
            adjacent = true;
            break;
          }
        }
        if (adjacent) {
          const auto p = index * 4;
          std::copy_n(s.outlineColor.data(), 4, outlineImg.rgba.data() + p);
          blendPixelOver(combined.rgba.data() + p, s.outlineColor);
        }
      }
    }
  }
  return { std::move(modelImg), std::move(outlineImg), std::move(combined) };
}

} // namespace app::easymetric
