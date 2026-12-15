// Aseprite Document Library
// Copyright (c) 2026 Igara Studio S.A.
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "doc/layer_smart_object.h"

#include "doc/algorithm/flip_image.h"
#include "doc/algorithm/resize_image.h"
#include "doc/algorithm/rotate.h"
#include "doc/algorithm/rotsprite.h"
#include "doc/blend_image.h"
#include "doc/cel.h"
#include "doc/cel_data.h"
#include "doc/document.h"
#include "doc/image.h"
#include "doc/primitives.h"
#include "doc/render_plan.h"
#include "doc/sprite.h"
#include "doc/tag.h"
#include "doc/tags.h"
#include "base/fs.h"
#include "base/time.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <limits>
#include <map>
#include <memory>
#include <sstream>
#include <vector>

namespace doc {

static LayerSmartObject::SourceDocLoader s_sourceDocLoader = nullptr;
static LayerSmartObject::CompositeRenderer s_compositeRenderer = nullptr;
struct DetachedDocEntry {
  std::shared_ptr<Document> doc;
  uint64_t lastModified = 0;
};
static std::map<std::string, DetachedDocEntry> s_detachedDocsCache;

static void registerDetachedDocsCleanup()
{
  static const bool s_registered = (std::atexit(LayerSmartObject::clearDetachedDocsCache), true);
  (void)s_registered;
}

void LayerSmartObject::setSourceDocLoader(SourceDocLoader loader)
{
  s_sourceDocLoader = std::move(loader);
}

void LayerSmartObject::setCompositeRenderer(CompositeRenderer renderer)
{
  s_compositeRenderer = std::move(renderer);
}

uint64_t LayerSmartObject::fileModificationEpoch(const std::string& path)
{
  if (path.empty() || !base::is_file(path))
    return 0;

  base::Time diskTime = base::get_modification_time(path);
  if (!diskTime.valid())
    return 0;

  std::tm tm{};
  tm.tm_year = diskTime.year - 1900;
  tm.tm_mon  = diskTime.month - 1;
  tm.tm_mday = diskTime.day;
  tm.tm_hour = diskTime.hour;
  tm.tm_min  = diskTime.minute;
  tm.tm_sec  = diskTime.second;
  tm.tm_isdst = -1;
  std::time_t tt = std::mktime(&tm);
  return (tt != static_cast<std::time_t>(-1)) ? static_cast<uint64_t>(tt) : 0;
}

Document* LayerSmartObject::getDetachedDoc(const std::string& filepath)
{
  if (filepath.empty())
    return nullptr;
  auto it = s_detachedDocsCache.find(filepath);
  if (it != s_detachedDocsCache.end() && it->second.doc) {
    uint64_t diskEpoch = fileModificationEpoch(filepath);
    if (diskEpoch > 0 && it->second.lastModified > 0 && diskEpoch > it->second.lastModified) {
      // Stale entry: disk file was modified after it was cached
      return nullptr;
    }
    return it->second.doc.get();
  }
  return nullptr;
}

uint64_t LayerSmartObject::getDetachedDocTimestamp(const std::string& filepath)
{
  if (filepath.empty())
    return 0;
  auto it = s_detachedDocsCache.find(filepath);
  if (it != s_detachedDocsCache.end()) {
    return it->second.lastModified;
  }
  return 0;
}

void LayerSmartObject::setDetachedDoc(const std::string& filepath, Document* doc, uint64_t timestamp)
{
  if (filepath.empty())
    return;
  if (!doc) {
    s_detachedDocsCache.erase(filepath);
    return;
  }
  if (timestamp == 0)
    timestamp = fileModificationEpoch(filepath);

  auto it = s_detachedDocsCache.find(filepath);
  if (it != s_detachedDocsCache.end() && it->second.doc && it->second.doc.get() == doc) {
    it->second.lastModified = timestamp;
  }
  else {
    registerDetachedDocsCleanup();
    s_detachedDocsCache[filepath] = { std::shared_ptr<Document>(doc), timestamp };
  }
}

void LayerSmartObject::clearDetachedDocsCache()
{
  s_detachedDocsCache.clear();
}

double LayerSmartObject::snap_affine(double v, double eps)
{
  if (std::abs(v) < eps)
    return 0.0;
  double rounded = std::round(v);
  if (std::abs(v - rounded) < eps)
    return rounded;
  return v;
}

gfx::PointF LayerSmartObject::snap_affine(const gfx::PointF& pt, double eps)
{
  return gfx::PointF(snap_affine(pt.x, eps), snap_affine(pt.y, eps));
}

LayerSmartObject::LayerSmartObject(Sprite* sprite, const std::string& filepath)
  : LayerImage(ObjectType::LayerSmartObject, sprite)
  , m_filepath(filepath)
  , m_position(0.0, 0.0)
  , m_scale(1.0, 1.0)
  , m_angle(0.0)
  , m_flipH(false)
  , m_flipV(false)
  , m_pivot(0.5, 0.5)
  , m_timelineMapping(TimelineMapping::Loop)
  , m_sourceSize(0, 0)
  , m_lastModifiedTime(0)
  , m_linkedDoc(nullptr)
{
  switchFlags(LayerFlags::SmartObject, true);
  if (!m_filepath.empty()) {
    syncPropertiesToUserData();
  }
}

LayerSmartObject::~LayerSmartObject()
{
}

LayerSmartObject* LayerSmartObject::clone(Sprite* sprite) const
{
  auto cloned = new LayerSmartObject(sprite, m_filepath);
  cloned->m_position = m_position;
  cloned->m_scale = m_scale;
  cloned->m_angle = m_angle;
  cloned->m_flipH = m_flipH;
  cloned->m_flipV = m_flipV;
  cloned->m_pivot = m_pivot;
  cloned->m_timelineMapping = m_timelineMapping;
  cloned->m_animationStates = m_animationStates;
  cloned->m_overrideFrameDurations = m_overrideFrameDurations;
  cloned->m_sourceSize = m_sourceSize;
  cloned->m_lastModifiedTime = m_lastModifiedTime;
  cloned->m_linkedDoc = m_linkedDoc;
  cloned->m_hadCels = m_hadCels;
  cloned->syncPropertiesToUserData();
  return cloned;
}

void LayerSmartObject::setFilepath(const std::string& filepath)
{
  if (m_filepath != filepath) {
    m_filepath = filepath;
    m_linkedDoc = nullptr;
    userData().properties("smart_object")["filepath"] = filepath;
    if (sprite() && sprite()->document() && !sprite()->document()->filename().empty()) {
      std::string hostDir = base::get_file_path(sprite()->document()->filename());
      std::string rel = base::get_relative_path(filepath, hostDir);
      userData().properties("smart_object")["relative_path"] = rel;
    }
  }
}

void LayerSmartObject::setPosition(const gfx::PointF& pos)
{
  m_position = snap_affine(pos);
  auto& props = userData().properties("smart_object");
  props["pos_x"] = m_position.x;
  props["pos_y"] = m_position.y;
}

void LayerSmartObject::setScale(const gfx::PointF& scale)
{
  m_scale = snap_affine(scale);
  auto& props = userData().properties("smart_object");
  props["scale_x"] = m_scale.x;
  props["scale_y"] = m_scale.y;
}

void LayerSmartObject::setAngle(double angle)
{
  m_angle = snap_affine(angle);
  userData().properties("smart_object")["angle"] = m_angle;
}

void LayerSmartObject::setFlipH(bool flipH)
{
  m_flipH = flipH;
  userData().properties("smart_object")["flip_h"] = flipH;
}

void LayerSmartObject::setFlipV(bool flipV)
{
  m_flipV = flipV;
  userData().properties("smart_object")["flip_v"] = flipV;
}

void LayerSmartObject::setPivot(const gfx::PointF& p)
{
  m_pivot = snap_affine(p);
  auto& props = userData().properties("smart_object");
  props["pivot_x"] = m_pivot.x;
  props["pivot_y"] = m_pivot.y;
}

void LayerSmartObject::setTransform(const gfx::PointF& pos,
                                    const gfx::PointF& scale,
                                    double angle,
                                    bool flipH,
                                    bool flipV,
                                    const gfx::PointF& pivot)
{
  m_position = snap_affine(pos);
  m_scale = snap_affine(scale);
  m_angle = snap_affine(angle);
  m_flipH = flipH;
  m_flipV = flipV;
  m_pivot = snap_affine(pivot);
  syncPropertiesToUserData();
  if (!cels().empty())
    renderAllCels();
}

void LayerSmartObject::resetTransform()
{
  m_scale = gfx::PointF(1.0, 1.0);
  m_angle = 0.0;
  m_flipH = false;
  m_flipV = false;
  m_pivot = gfx::PointF(0.5, 0.5);
  syncPropertiesToUserData();
  if (!cels().empty())
    renderAllCels();
}

void LayerSmartObject::setSourceSize(const gfx::Size& size)
{
  m_sourceSize = size;
  auto& props = userData().properties("smart_object");
  props["src_w"] = int32_t(size.w);
  props["src_h"] = int32_t(size.h);
}

void LayerSmartObject::setLastModifiedTime(uint64_t t)
{
  m_lastModifiedTime = t;
  userData().properties("smart_object")["last_modified"] = int64_t(t);
  if (!m_filepath.empty()) {
    auto it = s_detachedDocsCache.find(m_filepath);
    if (it != s_detachedDocsCache.end() && it->second.doc.get() == m_linkedDoc) {
      it->second.lastModified = t;
    }
  }
}

std::string LayerSmartObject::resolveFilepath() const
{
  if (m_filepath.empty())
    return std::string();

  if (base::is_file(m_filepath))
    return m_filepath;

  // Fallback relative lookup if host document path is known
  if (sprite() && sprite()->document() && !sprite()->document()->filename().empty()) {
    std::string hostDir = base::get_file_path(sprite()->document()->filename());

    // Check UserData relative_path
    const auto& maps = userData().propertiesMaps();
    auto it = maps.find("smart_object");
    if (it != maps.end()) {
      auto pRel = it->second.find("relative_path");
      if (pRel != it->second.end()) {
        if (auto rel = std::get_if<std::string>(&pRel->second)) {
          std::string candidate = base::join_path(hostDir, *rel);
          if (base::is_file(candidate))
            return candidate;
        }
      }
    }

    // Check sibling file in same directory
    std::string sibling = base::join_path(hostDir, base::get_file_name(m_filepath));
    if (base::is_file(sibling))
      return sibling;
  }

  return m_filepath;
}

SmartObjectStatus LayerSmartObject::linkStatus() const
{
  if (m_filepath.empty())
    return SmartObjectStatus::Broken;

  std::string resolvedPath = resolveFilepath();
  if (resolvedPath.empty() || !base::is_file(resolvedPath))
    return SmartObjectStatus::Missing;

  const size_t sz = base::file_size(resolvedPath);
  if (sz == 0)
    return SmartObjectStatus::Broken;

  const uint64_t diskEpoch = fileModificationEpoch(resolvedPath);
  if (diskEpoch == 0)
    return SmartObjectStatus::Missing;

  if (m_lastModifiedTime == 0 || diskEpoch > m_lastModifiedTime)
    return SmartObjectStatus::Outdated;

  return SmartObjectStatus::Linked;
}

bool LayerSmartObject::isDiskFileNewer() const
{
  return (linkStatus() == SmartObjectStatus::Outdated);
}

bool LayerSmartObject::reloadSource(bool force)
{
  std::string path = resolveFilepath();
  if (path.empty() || !base::is_file(path))
    return false;

  // Guard against mid-write or 0-byte locked files
  if (base::file_size(path) == 0)
    return false;

  const uint64_t diskEpoch = fileModificationEpoch(path);
  if (diskEpoch == 0)
    return false;

  if (!force && m_lastModifiedTime != 0 && diskEpoch <= m_lastModifiedTime)
    return false; // Already up to date

  if (!s_sourceDocLoader)
    return false;

  // 1. Offscreen load into temporary pointer (non-destructive)
  Document* newDoc = nullptr;
  try {
    newDoc = s_sourceDocLoader(path);
  }
  catch (...) {
    newDoc = nullptr;
  }

  if (!newDoc || !newDoc->sprite()) {
    if (newDoc)
      delete newDoc;
    return false; // Corrupt or failed load; preserve existing cels
  }

  // 2. Atomic swap in detached cache and layer reference
  setDetachedDoc(m_filepath, newDoc, diskEpoch);
  if (path != m_filepath) {
    s_detachedDocsCache[path] = s_detachedDocsCache[m_filepath];
  }
  m_linkedDoc = newDoc;

  // 3. Update dimensions and timestamps
  Sprite* srcSpr = newDoc->sprite();
  m_sourceSize = srcSpr->size();
  m_lastModifiedTime = diskEpoch;
  syncPropertiesToUserData();

  // 4. Synchronize multi-frame cel topology on initial population; once cels have
  //    been populated, preserve cleared/cut frames and only prune out-of-range cels.
  if (sprite()) {
    if (!m_hadCels && cels().empty()) {
      syncFrames(sprite()->totalFrames());
    }
    else {
      const frame_t totalFrames = sprite()->totalFrames();
      std::vector<Cel*> stale;
      for (Cel* c : cels()) {
        if (c && (c->frame() < 0 || c->frame() >= totalFrames))
          stale.push_back(c);
      }
      const Document* document = sprite()->document();
      const bool undoing = (document && document->isUndoing());
      for (Cel* c : stale) {
        removeCel(c);
        if (!undoing)
          delete c;
      }
    }
  }

  // 5. Re-render existing cels
  renderAllCels();
  return true;
}

bool LayerSmartObject::reloadSource()
{
  return reloadSource(false);
}

Document* LayerSmartObject::linkedDoc() const
{
  if (m_filepath.empty())
    return m_linkedDoc;

  // File-backed sources are owned by the cache. Another layer can reload
  // the source and replace the entry, so never fall back to our raw pointer.
  const auto cached = s_detachedDocsCache.find(m_filepath);
  if (cached != s_detachedDocsCache.end() && cached->second.doc) {
    m_linkedDoc = cached->second.doc.get();
    return m_linkedDoc;
  }

  m_linkedDoc = nullptr;
  if (s_sourceDocLoader) {
    if (Document* loaded = s_sourceDocLoader(m_filepath)) {
      setDetachedDoc(m_filepath, loaded);
      m_linkedDoc = loaded;
    }
  }
  return m_linkedDoc;
}

void LayerSmartObject::setLinkedDoc(Document* doc)
{
  m_linkedDoc = doc;
  if (doc && !m_filepath.empty()) {
    uint64_t epoch = (m_lastModifiedTime != 0) ? m_lastModifiedTime : fileModificationEpoch(m_filepath);
    auto it = s_detachedDocsCache.find(m_filepath);
    if (it == s_detachedDocsCache.end() || it->second.doc.get() != doc) {
      registerDetachedDocsCleanup();
      s_detachedDocsCache[m_filepath] = { std::shared_ptr<Document>(doc), epoch };
    }
  }
}

void LayerSmartObject::setTimelineMapping(TimelineMapping mode)
{
  if (m_timelineMapping != mode) {
    m_timelineMapping = mode;
    syncPropertiesToUserData();
    if (sprite() && !cels().empty()) {
      renderAllCels();
    }
  }
}

void LayerSmartObject::setOverrideFrameDurations(bool state)
{
  m_overrideFrameDurations = state;
  userData().properties("smart_object")["override_durations"] = state;
}

// static
const LayerSmartObject* LayerSmartObject::frameDurationSource(const Sprite* sprite,
                                                              frame_t frame,
                                                              int* sourceDuration)
{
  if (!sprite)
    return nullptr;

  const LayerList layers = sprite->allLayers(); // Bottom to top
  for (auto it = layers.rbegin(); it != layers.rend(); ++it) {
    const Layer* layer = *it;
    if (!layer->isSmartObject() || !layer->isVisibleHierarchy() || !layer->cel(frame))
      continue;

    const auto* smart = static_cast<const LayerSmartObject*>(layer);
    if (!smart->overrideFrameDurations())
      continue;

    // A missing/broken source cannot give a duration: try the next one.
    const Document* source = smart->linkedDoc();
    if (!source || !source->sprite())
      continue;

    const frame_t linkedFrame = smart->mapTimelineFrame(frame);
    if (linkedFrame < 0 || linkedFrame >= source->sprite()->totalFrames())
      continue;

    if (sourceDuration)
      *sourceDuration = source->sprite()->frameDuration(linkedFrame);
    return smart;
  }
  return nullptr;
}

// static
int LayerSmartObject::frameDuration(const Sprite* sprite, frame_t frame)
{
  if (!sprite)
    return 0;
  int duration = sprite->frameDuration(frame);
  if (!keepsFrameDuration(sprite, frame))
    frameDurationSource(sprite, frame, &duration);
  return duration;
}

namespace {
const char* kKeepDurationsKey = "keep_durations";
}

// static
std::vector<frame_t> LayerSmartObject::keptDurationFrames(const UserData& spriteData)
{
  std::vector<frame_t> frames;
  const auto& maps = spriteData.propertiesMaps();
  const auto map = maps.find("smart_object");
  if (map == maps.end())
    return frames;
  const auto prop = map->second.find(kKeepDurationsKey);
  if (prop == map->second.end())
    return frames;
  const auto* values = std::get_if<UserData::Vector>(&prop->second);
  if (!values)
    return frames;
  for (const auto& value : *values) {
    if (const auto* v = std::get_if<int32_t>(&value))
      frames.push_back(frame_t(*v));
    else if (const auto* v = std::get_if<int64_t>(&value))
      frames.push_back(frame_t(*v));
    else if (const auto* v = std::get_if<double>(&value))
      frames.push_back(frame_t(*v));
  }
  return frames;
}

// static
void LayerSmartObject::setKeptDurationFrames(UserData& spriteData, std::vector<frame_t> frames)
{
  std::sort(frames.begin(), frames.end());
  frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
  frames.erase(std::remove_if(frames.begin(), frames.end(), [](frame_t f) { return f < 0; }),
               frames.end());

  auto& props = spriteData.properties("smart_object");
  if (frames.empty()) {
    props.erase(kKeepDurationsKey);
    if (props.empty())
      spriteData.propertiesMaps().erase("smart_object");
    return;
  }
  UserData::Vector values;
  for (const frame_t f : frames)
    values.push_back(int32_t(f));
  props[kKeepDurationsKey] = values;
}

// static
void LayerSmartObject::setKeepsFrameDuration(UserData& spriteData, frame_t frame, bool state)
{
  auto frames = keptDurationFrames(spriteData);
  const auto it = std::find(frames.begin(), frames.end(), frame);
  if (state == (it != frames.end()))
    return;
  if (state)
    frames.push_back(frame);
  else
    frames.erase(it);
  setKeptDurationFrames(spriteData, frames);
}

// static
bool LayerSmartObject::keepsFrameDuration(const Sprite* sprite, frame_t frame)
{
  if (!sprite)
    return false;
  const auto frames = keptDurationFrames(sprite->userData());
  return std::find(frames.begin(), frames.end(), frame) != frames.end();
}

// static
void LayerSmartObject::shiftKeptDurationFrames(Sprite* sprite, frame_t fromFrame, int delta)
{
  if (!sprite)
    return;
  auto frames = keptDurationFrames(sprite->userData());
  if (frames.empty())
    return;
  std::vector<frame_t> shifted;
  for (const frame_t f : frames) {
    if (delta < 0 && f >= fromFrame && f < fromFrame - delta)
      continue; // The removed frame takes its flag with it
    shifted.push_back(f >= fromFrame ? f + delta : f);
  }
  setKeptDurationFrames(sprite->userData(), shifted);
}

frame_t LayerSmartObject::linkedFrameCount() const
{
  Document* doc = linkedDoc();
  if (doc && doc->sprite()) {
    return std::max(frame_t(1), doc->sprite()->totalFrames());
  }
  return frame_t(1);
}

namespace {
struct AnimationCue {
  int first;
  int last;
  char playback; // Legacy cue: ' ', explicit range: 'L' or 'H'.
  std::string tag;
};
using AnimationCues = std::vector<AnimationCue>;

int parseHostFrame(const std::string& text)
{
  if (text.empty() || text.find_first_not_of("0123456789") != std::string::npos)
    return 0;
  try {
    return std::stoi(text);
  }
  catch (const std::out_of_range&) {
    return 0;
  }
}

bool parseAnimationCues(const std::string& text, AnimationCues& cues)
{
  if (text.empty())
    return true;
  std::istringstream stream(text);
  std::string item;
  int previous = 0;
  while (std::getline(stream, item, ';')) {
    const auto eq = item.find('=');
    if (eq == std::string::npos)
      return false;
    const auto head = item.substr(0, eq);
    const auto dash = head.find('-');
    const int first = parseHostFrame(head.substr(0, dash));
    int last = 0;
    char playback = ' ';
    if (dash != std::string::npos) {
      if (head.size() < dash + 3)
        return false;
      playback = head.back();
      last = parseHostFrame(head.substr(dash + 1, head.size() - dash - 2));
      if (last < first || (playback != 'L' && playback != 'H'))
        return false;
    }
    else if (cues.empty() && first != 1) {
      return false;
    }
    if (first <= previous || eq + 1 == item.size())
      return false;
    cues.push_back({ first, last, playback, item.substr(eq + 1) });
    previous = last ? last : first;
  }
  return !cues.empty() && text.back() != ';';
}
} // namespace

bool LayerSmartObject::validateAnimationStates(const std::string& text) const
{
  AnimationCues cues;
  if (!parseAnimationCues(text, cues))
    return false;
  Document* source = linkedDoc();
  for (const auto& cue : cues) {
    if (!source || !source->sprite() || !source->sprite()->tags().getByName(cue.tag))
      return false;
  }
  return true;
}

frame_t LayerSmartObject::mapTimelineFrame(frame_t hostFrame) const
{
  if (!m_animationStates.empty()) {
    AnimationCues cues;
    if (parseAnimationCues(m_animationStates, cues) && !cues.empty()) {
      const AnimationCue* active = nullptr;
      for (const auto& cue : cues) {
        if (cue.first - 1 > hostFrame)
          break;
        if (!cue.last || hostFrame < cue.last)
          active = &cue;
      }
      if (active) {
        Document* source = linkedDoc();
        const Tag* tag = source && source->sprite() ?
                           source->sprite()->tags().getByName(active->tag) : nullptr;
        // A renamed/deleted source tag retains the cue and shows frame 1.
        if (!tag)
          return frame_t(0);
        const int first = std::clamp(int(tag->fromFrame()), 0, int(linkedFrameCount()) - 1);
        const int last = std::clamp(int(tag->toFrame()), first, int(linkedFrameCount()) - 1);
        const int n = last - first + 1;
        const bool ping = tag->aniDir() == AniDir::PING_PONG ||
                          tag->aniDir() == AniDir::PING_PONG_REVERSE;
        const bool reverse = tag->aniDir() == AniDir::REVERSE ||
                             tag->aniDir() == AniDir::PING_PONG_REVERSE;
        const int period = ping && n > 1 ? 2 * (n - 1) : n;
        long long step = std::max(0, int(hostFrame) - (active->first - 1));
        if (active->playback == 'H')
          step = std::min(step, static_cast<long long>(period - 1));
        else if (active->playback == ' ') {
          if (m_timelineMapping == TimelineMapping::Fixed)
            step = 0;
          else if (m_timelineMapping == TimelineMapping::Hold)
            step = std::min(step, static_cast<long long>(period - 1));
          else if (tag->repeat() > 0)
            step = std::min(step, static_cast<long long>(period) * tag->repeat() - 1);
        }
        int phase = int(step % period);
        if (ping && phase >= n)
          phase = period - phase;
        return frame_t(first + (reverse ? n - 1 - phase : phase));
      }
    }
  }
  frame_t M = linkedFrameCount();
  if (M <= 1)
    return frame_t(0);

  switch (m_timelineMapping) {
    case TimelineMapping::Hold:
      return std::clamp(hostFrame, frame_t(0), frame_t(M - 1));
    case TimelineMapping::Fixed:
      return frame_t(0);
    case TimelineMapping::Loop:
    default: {
      frame_t lf = hostFrame % M;
      if (lf < 0)
        lf = (lf + M) % M;
      return lf;
    }
  }
}

namespace {
const doc::UserData::Properties& frameTransformProperties(const doc::UserData& data)
{
  static const doc::UserData::Properties empty;
  const auto& maps = data.propertiesMaps();
  auto it = maps.find("smart_object_frame_transforms");
  return it == maps.end() ? empty : it->second;
}

bool parseFrameKey(const std::string& key, frame_t& outFrame)
{
  if (key.empty())
    return false;
  int val = 0;
  for (const unsigned char c : key) {
    if (c < '0' || c > '9')
      return false;
    const int digit = c - '0';
    if (val > (std::numeric_limits<int>::max() - digit) / 10)
      return false;
    val = val * 10 + digit;
  }
  outFrame = frame_t(val);
  return true;
}

bool parseFrameTransformValue(const doc::UserData::Variant& variant,
                              LayerSmartObject::FrameTransform& out)
{
  const auto* values = std::get_if<UserData::Vector>(&variant);
  if (!values || values->size() != 7)
    return false;
  double parts[7];
  for (int i = 0; i < 7; ++i) {
    const auto* value = std::get_if<double>(&(*values)[i]);
    if (!value || !std::isfinite(*value))
      return false;
    parts[i] = *value;
  }
  out = { gfx::PointF(parts[0], parts[1]),
          gfx::PointF(parts[2], parts[3]),
          parts[4],
          parts[5] != 0.0,
          parts[6] != 0.0 };
  return true;
}
} // namespace

std::map<frame_t, LayerSmartObject::FrameTransform> LayerSmartObject::frameTransforms(
  const UserData& ud)
{
  std::map<frame_t, FrameTransform> result;
  const auto& props = frameTransformProperties(ud);
  for (const auto& [key, val] : props) {
    frame_t frame = 0;
    FrameTransform tr;
    if (parseFrameKey(key, frame) && parseFrameTransformValue(val, tr))
      result.emplace(frame, tr);
  }
  return result;
}

LayerSmartObject::FrameTransform LayerSmartObject::transformForFrame(frame_t frame) const
{
  FrameTransform transform{ m_position, m_scale, m_angle, m_flipH, m_flipV };
  const auto& props = frameTransformProperties(userData());
  auto it = props.find(std::to_string(int(frame)));
  if (it == props.end())
    return transform;
  FrameTransform parsed;
  if (parseFrameTransformValue(it->second, parsed))
    return parsed;
  return transform;
}

void LayerSmartObject::writeFrameTransform(UserData& data, frame_t frame,
                                           const FrameTransform& transform) const
{
  data.properties("smart_object_frame_transforms")[std::to_string(int(frame))] =
    UserData::Vector{ double(transform.position.x), double(transform.position.y),
                      double(transform.scale.x), double(transform.scale.y), transform.angle,
                      double(transform.flipH), double(transform.flipV) };
}

void LayerSmartObject::syncFrames(frame_t totalFrames)
{
  if (totalFrames <= 0)
    return;

  if (!m_animationStates.empty() || !frameTransformProperties(userData()).empty()) {
    // Tag cues and frame transforms can give repeated source frames different pixels.
    std::vector<Cel*> stale;
    for (Cel* c : cels()) {
      if (c->frame() < 0 || c->frame() >= totalFrames)
        stale.push_back(c);
    }
    const Document* document = sprite() ? sprite()->document() : nullptr;
    for (Cel* c : stale) {
      removeCel(c);
      if (!document || !document->isUndoing())
        delete c;
    }
    for (frame_t f = 0; f < totalFrames; ++f)
      renderCel(f, mapTimelineFrame(f));
    return;
  }
  const frame_t M = linkedFrameCount();
  const frame_t canonicalCount = (m_timelineMapping == TimelineMapping::Fixed ?
                                  frame_t(1) : std::min(M, totalFrames));

  // 1. Ensure canonical (unlinked) cels exist for linked frames 0 .. canonicalCount - 1
  std::vector<Cel*> canonicalCels(canonicalCount, nullptr);
  for (frame_t k = 0; k < canonicalCount; ++k) {
    Cel* c = cel(k);
    if (!c || c->link() != nullptr) {
      if (c) {
        removeCel(c);
        const Document* doc = (sprite() ? sprite()->document() : nullptr);
        if (!doc || !doc->isUndoing())
          delete c;
      }
      renderCel(k, k);
      c = cel(k);
    }
    canonicalCels[k] = c;
  }

  // 2. Populate / link remaining host frames f from 0 to totalFrames - 1
  for (frame_t f = 0; f < totalFrames; ++f) {
    frame_t k = mapTimelineFrame(f);
    if (k >= canonicalCount)
      k = canonicalCount > 0 ? (canonicalCount - 1) : 0;

    Cel* canonical = (k < canonicalCount) ? canonicalCels[k] : nullptr;
    if (!canonical)
      continue;
    if (f == canonical->frame())
      continue; // Canonical cel already in place

    Cel* existing = cel(f);
    if (existing) {
      if (existing->dataRef() != canonical->dataRef()) {
        existing->setDataRef(canonical->dataRef());
        existing->setPosition(canonical->position());
      }
    }
    else {
      Cel* linkedCel = Cel::MakeLink(f, canonical);
      addCel(linkedCel);
    }
  }

  // 3. Prune out-of-range cels and duplicate cels sharing the same frame index,
  // ensuring at most 1 cel per frame exists on LayerSmartObject.
  std::vector<bool> seen(totalFrames, false);
  std::vector<Cel*> stale;

  // Pre-mark canonical cels as seen so they are guaranteed retained
  for (frame_t k = 0; k < canonicalCount; ++k) {
    if (canonicalCels[k] && canonicalCels[k]->frame() >= 0 &&
        canonicalCels[k]->frame() < totalFrames) {
      seen[canonicalCels[k]->frame()] = true;
    }
  }

  for (Cel* c : cels()) {
    if (!c)
      continue;

    if (c->frame() < 0 || c->frame() >= totalFrames) {
      stale.push_back(c);
    }
    else if (c->frame() < canonicalCount && canonicalCels[c->frame()] == c) {
      // Retain the designated canonical cel for this frame
      continue;
    }
    else if (seen[c->frame()]) {
      // Duplicate cel on an already occupied frame index
      stale.push_back(c);
    }
    else {
      seen[c->frame()] = true;
    }
  }
  const Document* doc = (sprite() ? sprite()->document() : nullptr);
  const bool undoing = (doc && doc->isUndoing());
  for (Cel* c : stale) {
    removeCel(c);
    if (!undoing)
      delete c;
  }
}

void LayerSmartObject::syncFrames()
{
  if (sprite())
    syncFrames(sprite()->totalFrames());
}

void LayerSmartObject::displaceFrames(frame_t fromThis, frame_t delta)
{
  if (!sprite())
    return;

  const Document* doc = sprite()->document();
  const bool undoing = (doc && doc->isUndoing());

  if (delta < 0) {
    // 1. Detach cels in range [fromThis, fromThis - delta) being removed.
    // Never shift them left into [fromThis + delta].
    for (frame_t f = fromThis; f < fromThis - delta; ++f) {
      if (Cel* c = cel(f)) {
        removeCel(c);
        if (!undoing)
          delete c;
      }
    }

    // 2. Displace only frames strictly after the removed range.
    for (frame_t c = fromThis - delta; c <= sprite()->lastFrame(); ++c) {
      if (Cel* cel = this->cel(c))
        moveCel(cel, c + delta);
    }
  }
  else {
    LayerImage::displaceFrames(fromThis, delta);
  }

  // 3. Account for frame deletion asymmetry
  frame_t newTotal = sprite()->totalFrames() + (delta < 0 ? delta : 0);
  newTotal = std::max(frame_t(1), newTotal);

  // 4. Synchronize topology: link remaining frames and prune out-of-range cels
  syncFrames(newTotal);

  // 5. Re-render canonical cels in Loop/Hold mode to refresh pixels.
  if (m_timelineMapping != TimelineMapping::Fixed) {
    const frame_t M = linkedFrameCount();
    const frame_t canonicalCount = std::min(M, newTotal);
    for (frame_t k = 0; k < canonicalCount; ++k) {
      frame_t lf = mapTimelineFrame(k);
      renderCel(k, lf);
    }
  }
}

void LayerSmartObject::addCel(Cel* cel)
{
  if (cel) {
    m_hadCels = true;
    userData().properties("smart_object")["had_cels"] = true;
    if (Cel* existing = this->cel(cel->frame())) {
      if (existing == cel)
        return;

      removeCel(existing);

      const Document* doc = (sprite() ? sprite()->document() : nullptr);
      if (!doc || !doc->isUndoing()) {
        delete existing;
      }
    }
  }
  LayerImage::addCel(cel);
}

gfx::RectF LayerSmartObject::boundsF() const
{
  const Cel* c = cel(frame_t(0));
  if (c)
    return c->boundsF();

  double w = static_cast<double>(m_sourceSize.w) * std::abs(m_scale.x);
  double h = static_cast<double>(m_sourceSize.h) * std::abs(m_scale.y);
  return gfx::RectF(m_position.x, m_position.y, w, h);
}

gfx::Rect LayerSmartObject::bounds() const
{
  const Cel* c = cel(frame_t(0));
  if (c)
    return c->bounds();

  if (m_sourceSize.w > 0 && m_sourceSize.h > 0) {
    gfx::RectF r = boundsF();
    return gfx::Rect(
      static_cast<int>(std::floor(r.x)),
      static_cast<int>(std::floor(r.y)),
      static_cast<int>(std::ceil(r.w)),
      static_cast<int>(std::ceil(r.h)));
  }
  return gfx::Rect();
}

int LayerSmartObject::getMemSize() const
{
  int size = sizeof(LayerSmartObject);
  size += int(m_filepath.size());
  for (const Cel* c : cels()) {
    if (c->link())
      continue;
    size += c->getMemSize();
  }
  return size;
}

void LayerSmartObject::setUserData(const UserData& userData)
{
  const auto prevAnimationStates = m_animationStates;
  const auto prevTimelineMapping = m_timelineMapping;
  const auto prevPosition = m_position;
  const auto prevScale = m_scale;
  const auto prevAngle = m_angle;
  const auto prevFlipH = m_flipH;
  const auto prevFlipV = m_flipV;
  const auto prevPivot = m_pivot;
  const auto prevTransforms = frameTransforms(this->userData());

  Layer::setUserData(userData);
  readPropertiesFromUserData();
  if (m_hadCels)
    this->userData().properties("smart_object")["had_cels"] = true;

  if (!sprite())
    return;

  const auto newTransforms = frameTransforms(this->userData());
  const bool layerPropsChanged =
    (prevAnimationStates != m_animationStates || prevTimelineMapping != m_timelineMapping ||
     prevPosition != m_position || prevScale != m_scale || prevAngle != m_angle ||
     prevFlipH != m_flipH || prevFlipV != m_flipV || prevPivot != m_pivot);
  const bool transformsChanged = (prevTransforms != newTransforms);

  if (!layerPropsChanged && !transformsChanged)
    return;

  if (cels().empty())
    return;

  auto prevTransformForFrame = [&](frame_t f) -> FrameTransform {
    auto it = prevTransforms.find(f);
    if (it != prevTransforms.end())
      return it->second;
    return FrameTransform{ prevPosition, prevScale, prevAngle, prevFlipH, prevFlipV };
  };

  auto tryTranslateMissingSource = [&](frame_t f) {
    if (prevAnimationStates != m_animationStates || prevTimelineMapping != m_timelineMapping ||
        prevPivot != m_pivot) {
      return;
    }
    Cel* c = cel(f);
    if (!c)
      return;
    const FrameTransform prevTr = prevTransformForFrame(f);
    const FrameTransform newTr = transformForFrame(f);
    if (prevTr.scale != newTr.scale || prevTr.angle != newTr.angle ||
        prevTr.flipH != newTr.flipH || prevTr.flipV != newTr.flipV) {
      return;
    }
    const gfx::Point delta(
      static_cast<int>(std::floor(newTr.position.x)) -
        static_cast<int>(std::floor(prevTr.position.x)),
      static_cast<int>(std::floor(newTr.position.y)) -
        static_cast<int>(std::floor(prevTr.position.y)));
    if (delta == gfx::Point(0, 0))
      return;
    if (c->data()->refs() > 1) {
      auto data = std::make_shared<CelData>(*c->data());
      c->setDataRef(data);
    }
    c->setPosition(c->position() + delta);
  };

  const frame_t totalFrames = sprite()->totalFrames();
  if (!layerPropsChanged) {
    std::vector<frame_t> changedFrames;
    changedFrames.reserve(prevTransforms.size() + newTransforms.size());
    for (const auto& [f, tr] : prevTransforms) {
      if (f < 0 || f >= totalFrames)
        continue;
      auto it = newTransforms.find(f);
      if (it == newTransforms.end() || it->second != tr)
        changedFrames.push_back(f);
    }
    for (const auto& [f, tr] : newTransforms) {
      if (f < 0 || f >= totalFrames)
        continue;
      if (prevTransforms.find(f) == prevTransforms.end())
        changedFrames.push_back(f);
    }
    for (const frame_t f : changedFrames) {
      if (cel(f) != nullptr) {
        if (!renderCel(f, mapTimelineFrame(f)))
          tryTranslateMissingSource(f);
      }
    }
  }
  else {
    if (!renderAllCelsImpl()) {
      for (frame_t f = 0; f < totalFrames; ++f) {
        if (cel(f) != nullptr && !compositeSourceFrame(mapTimelineFrame(f)))
          tryTranslateMissingSource(f);
      }
    }
  }
}

void LayerSmartObject::syncPropertiesToUserData()
{
  auto& props = userData().properties("smart_object");
  props["filepath"] = m_filepath;
  props["pos_x"] = m_position.x;
  props["pos_y"] = m_position.y;
  props["scale_x"] = m_scale.x;
  props["scale_y"] = m_scale.y;
  props["angle"] = m_angle;
  props["flip_h"] = m_flipH;
  props["flip_v"] = m_flipV;
  props["pivot_x"] = m_pivot.x;
  props["pivot_y"] = m_pivot.y;
  const char* modeStr = "Loop";
  if (m_timelineMapping == TimelineMapping::Hold)
    modeStr = "Hold";
  else if (m_timelineMapping == TimelineMapping::Fixed)
    modeStr = "Fixed";
  props["timeline_mapping"] = std::string(modeStr);
  props["animation_states"] = m_animationStates;
  props["override_durations"] = m_overrideFrameDurations;
  props["src_w"] = int32_t(m_sourceSize.w);
  props["src_h"] = int32_t(m_sourceSize.h);
  props["last_modified"] = int64_t(m_lastModifiedTime);
  if (m_hadCels)
    props["had_cels"] = true;
}

void LayerSmartObject::readPropertiesFromUserData()
{
  const auto& maps = userData().propertiesMaps();
  auto it = maps.find("smart_object");
  if (it == maps.end())
    return;

  const auto& props = it->second;

  auto get_double = [&](const char* key, double def) -> double {
    auto p = props.find(key);
    if (p == props.end()) return def;
    if (auto v = std::get_if<double>(&p->second)) return *v;
    if (auto v = std::get_if<float>(&p->second)) return static_cast<double>(*v);
    if (auto v = std::get_if<int8_t>(&p->second)) return static_cast<double>(*v);
    if (auto v = std::get_if<uint8_t>(&p->second)) return static_cast<double>(*v);
    if (auto v = std::get_if<int16_t>(&p->second)) return static_cast<double>(*v);
    if (auto v = std::get_if<uint16_t>(&p->second)) return static_cast<double>(*v);
    if (auto v = std::get_if<int32_t>(&p->second)) return static_cast<double>(*v);
    if (auto v = std::get_if<uint32_t>(&p->second)) return static_cast<double>(*v);
    if (auto v = std::get_if<int64_t>(&p->second)) return static_cast<double>(*v);
    if (auto v = std::get_if<uint64_t>(&p->second)) return static_cast<double>(*v);
    return def;
  };

  auto get_bool = [&](const char* key, bool def) -> bool {
    auto p = props.find(key);
    if (p == props.end()) return def;
    if (auto v = std::get_if<bool>(&p->second)) return *v;
    if (auto v = std::get_if<int8_t>(&p->second)) return (*v != 0);
    if (auto v = std::get_if<uint8_t>(&p->second)) return (*v != 0);
    if (auto v = std::get_if<int16_t>(&p->second)) return (*v != 0);
    if (auto v = std::get_if<uint16_t>(&p->second)) return (*v != 0);
    if (auto v = std::get_if<int32_t>(&p->second)) return (*v != 0);
    if (auto v = std::get_if<uint32_t>(&p->second)) return (*v != 0);
    if (auto v = std::get_if<int64_t>(&p->second)) return (*v != 0);
    if (auto v = std::get_if<uint64_t>(&p->second)) return (*v != 0);
    return def;
  };

  auto get_int = [&](const char* key, int def) -> int {
    auto p = props.find(key);
    if (p == props.end()) return def;
    if (auto v = std::get_if<int8_t>(&p->second)) return *v;
    if (auto v = std::get_if<uint8_t>(&p->second)) return *v;
    if (auto v = std::get_if<int16_t>(&p->second)) return *v;
    if (auto v = std::get_if<uint16_t>(&p->second)) return static_cast<int>(*v);
    if (auto v = std::get_if<int32_t>(&p->second)) return *v;
    if (auto v = std::get_if<uint32_t>(&p->second)) return static_cast<int>(*v);
    if (auto v = std::get_if<int64_t>(&p->second)) return static_cast<int>(*v);
    if (auto v = std::get_if<uint64_t>(&p->second)) return static_cast<int>(*v);
    return def;
  };

  auto pFile = props.find("filepath");
  if (pFile != props.end()) {
    if (auto v = std::get_if<std::string>(&pFile->second); v && m_filepath != *v) {
      m_filepath = *v;
      m_linkedDoc = nullptr;
    }
  }

  m_position.x = get_double("pos_x", m_position.x);
  m_position.y = get_double("pos_y", m_position.y);
  m_scale.x = get_double("scale_x", m_scale.x);
  m_scale.y = get_double("scale_y", m_scale.y);
  m_angle = get_double("angle", m_angle);
  m_flipH = get_bool("flip_h", m_flipH);
  m_flipV = get_bool("flip_v", m_flipV);
  m_pivot.x = get_double("pivot_x", m_pivot.x);
  m_pivot.y = get_double("pivot_y", m_pivot.y);
  m_overrideFrameDurations = get_bool("override_durations", false);
  m_sourceSize.w = get_int("src_w", m_sourceSize.w);
  m_sourceSize.h = get_int("src_h", m_sourceSize.h);

  m_animationStates.clear();
  auto states = props.find("animation_states");
  if (states != props.end()) {
    if (auto value = std::get_if<std::string>(&states->second)) {
      AnimationCues cues;
      if (parseAnimationCues(*value, cues))
        m_animationStates = *value;
    }
  }
  auto pMap = props.find("timeline_mapping");
  if (pMap != props.end()) {
    if (auto s = std::get_if<std::string>(&pMap->second)) {
      if (*s == "Hold")
        m_timelineMapping = TimelineMapping::Hold;
      else if (*s == "Fixed")
        m_timelineMapping = TimelineMapping::Fixed;
      else
        m_timelineMapping = TimelineMapping::Loop;
    }
    else if (auto v = std::get_if<int32_t>(&pMap->second)) {
      m_timelineMapping = static_cast<TimelineMapping>(*v);
    }
  }

  auto pMod = props.find("last_modified");
  if (pMod != props.end()) {
    if (auto v = std::get_if<int64_t>(&pMod->second))
      m_lastModifiedTime = static_cast<uint64_t>(*v);
    else if (auto v = std::get_if<int32_t>(&pMod->second))
      m_lastModifiedTime = static_cast<uint64_t>(*v);
  }

  m_hadCels = m_hadCels || get_bool("had_cels", false);
}

ImageRef LayerSmartObject::compositeSourceFrame(frame_t linkedFrame) const
{
  Document* doc = linkedDoc();
  if (!doc || !doc->sprite())
    return nullptr;

  Sprite* spr = doc->sprite();
  if (spr->totalFrames() <= 0)
    return nullptr;

  frame_t f = linkedFrame;
  if (f < 0 || f >= spr->totalFrames()) {
    f = (spr->totalFrames() > 0 ? (f % spr->totalFrames()) : frame_t(0));
    if (f < 0)
      f = (f + spr->totalFrames()) % spr->totalFrames();
  }

  if (s_compositeRenderer) {
    return s_compositeRenderer(doc, f, sprite());
  }

  // Standalone doc-lib fallback compositor
  ImageRef comp(Image::create(spr->pixelFormat(), spr->width(), spr->height()));
  clear_image(comp.get(), spr->transparentColor());

  RenderPlan plan;
  for (const Layer* lay : spr->root()->layers()) {
    plan.addLayer(lay, f);
  }
  for (const auto& item : plan.items()) {
    if (item.cel && item.cel->image()) {
      blend_image(comp.get(),
                  item.cel->image(),
                  gfx::Clip(item.cel->x(), item.cel->y(), 0, 0,
                            item.cel->image()->width(), item.cel->image()->height()),
                  spr->palette(f),
                  item.cel->opacity(),
                  item.layer->blendMode());
    }
  }
  return comp;
}

struct CornerBounds {
  int localX;
  int localY;
  int dstW;
  int dstH;
  gfx::PointF transformed[4];
};

struct AngleSnapInfo {
  bool isRightAngle = false;
  bool isZeroAngle = false;
  int angleInt = 0;
};

static AngleSnapInfo analyzeAngle(double angle)
{
  AngleSnapInfo info;
  const double normAngle = std::fmod(std::abs(angle), 360.0);
  if (normAngle < 1e-9) {
    info.isRightAngle = true;
    info.isZeroAngle = true;
    info.angleInt = 0;
    return info;
  }
  const double rem90 = std::fmod(normAngle, 90.0);
  if (rem90 < 0.001 || std::abs(rem90 - 90.0) < 0.001) {
    info.isRightAngle = true;
    int angleInt = static_cast<int>(std::round(normAngle)) % 360;
    if (angle < 0.0 && angleInt != 0)
      angleInt = 360 - angleInt;
    info.angleInt = angleInt;
    info.isZeroAngle = (angleInt == 0);
  }
  return info;
}

static CornerBounds calcCornerBounds(int W, int H, const gfx::PointF& pivotNorm,
                                     double scaleX, double scaleY, double angle)
{
  const AngleSnapInfo angleInfo = analyzeAngle(angle);
  const gfx::PointF pivot(pivotNorm.x * W, pivotNorm.y * H);
  double cosA = 1.0;
  double sinA = 0.0;
  if (angleInfo.isRightAngle) {
    switch (angleInfo.angleInt) {
      case 90:
        cosA = 0.0;
        sinA = 1.0;
        break;
      case 180:
        cosA = -1.0;
        sinA = 0.0;
        break;
      case 270:
        cosA = 0.0;
        sinA = -1.0;
        break;
      default:
        cosA = 1.0;
        sinA = 0.0;
        break;
    }
  }
  else {
    const double rad = angle * (3.14159265358979323846 / 180.0);
    cosA = LayerSmartObject::snap_affine(std::cos(rad));
    sinA = LayerSmartObject::snap_affine(std::sin(rad));
  }

  const gfx::PointF corners[4] = {
    gfx::PointF(0.0, 0.0),
    gfx::PointF(static_cast<double>(W), 0.0),
    gfx::PointF(static_cast<double>(W), static_cast<double>(H)),
    gfx::PointF(0.0, static_cast<double>(H))
  };

  CornerBounds b;
  double minX = 1e18, maxX = -1e18;
  double minY = 1e18, maxY = -1e18;

  for (int i = 0; i < 4; ++i) {
    double dx = (corners[i].x - pivot.x) * scaleX;
    double dy = (corners[i].y - pivot.y) * scaleY;

    double rx = dx * cosA - dy * sinA;
    double ry = dx * sinA + dy * cosA;

    b.transformed[i].x = LayerSmartObject::snap_affine(pivot.x + rx);
    b.transformed[i].y = LayerSmartObject::snap_affine(pivot.y + ry);

    minX = std::min(minX, static_cast<double>(b.transformed[i].x));
    maxX = std::max(maxX, static_cast<double>(b.transformed[i].x));
    minY = std::min(minY, static_cast<double>(b.transformed[i].y));
    maxY = std::max(maxY, static_cast<double>(b.transformed[i].y));
  }

  minX = LayerSmartObject::snap_affine(minX);
  maxX = LayerSmartObject::snap_affine(maxX);
  minY = LayerSmartObject::snap_affine(minY);
  maxY = LayerSmartObject::snap_affine(maxY);

  if (angleInfo.isRightAngle) {
    int targetWs = std::max(1, static_cast<int>(std::round(W * std::abs(scaleX))));
    int targetHs = std::max(1, static_cast<int>(std::round(H * std::abs(scaleY))));

    if (angleInfo.angleInt == 90 || angleInfo.angleInt == 270) {
      b.dstW = targetHs;
      b.dstH = targetWs;
    }
    else {
      b.dstW = targetWs;
      b.dstH = targetHs;
    }
    b.localX = static_cast<int>(std::floor(LayerSmartObject::snap_affine(minX)));
    b.localY = static_cast<int>(std::floor(LayerSmartObject::snap_affine(minY)));
  }
  else {
    b.localX = static_cast<int>(std::floor(minX));
    b.localY = static_cast<int>(std::floor(minY));
    b.dstW = std::max(1, static_cast<int>(std::ceil(maxX)) - b.localX);
    b.dstH = std::max(1, static_cast<int>(std::ceil(maxY)) - b.localY);
  }
  return b;
}

gfx::Point LayerSmartObject::calcTransformedCelPosition(int srcW,
                                                      int srcH,
                                                      const FrameTransform& transform) const
{
  if (srcW <= 0 || srcH <= 0) {
    return gfx::Point(static_cast<int>(std::floor(transform.position.x)),
                      static_cast<int>(std::floor(transform.position.y)));
  }

  if (analyzeAngle(transform.angle).isZeroAngle) {
    return gfx::Point(static_cast<int>(std::floor(transform.position.x)),
                      static_cast<int>(std::floor(transform.position.y)));
  }

  const double absScaleX = std::abs(transform.scale.x);
  const double absScaleY = std::abs(transform.scale.y);
  const CornerBounds b =
    calcCornerBounds(srcW, srcH, m_pivot, absScaleX, absScaleY, transform.angle);
  return gfx::Point(static_cast<int>(std::floor(transform.position.x + b.localX)),
                    static_cast<int>(std::floor(transform.position.y + b.localY)));
}

gfx::Rect LayerSmartObject::calcTransformedCelBounds(int srcW,
                                                   int srcH,
                                                   const FrameTransform& transform) const
{
  const int posX = static_cast<int>(std::floor(transform.position.x));
  const int posY = static_cast<int>(std::floor(transform.position.y));
  if (srcW <= 0 || srcH <= 0)
    return gfx::Rect(posX, posY, 0, 0);

  const double absScaleX = std::abs(transform.scale.x);
  const double absScaleY = std::abs(transform.scale.y);
  if (analyzeAngle(transform.angle).isZeroAngle) {
    const int targetW = std::max(1, static_cast<int>(std::round(srcW * absScaleX)));
    const int targetH = std::max(1, static_cast<int>(std::round(srcH * absScaleY)));
    return gfx::Rect(posX, posY, targetW, targetH);
  }

  const CornerBounds b =
    calcCornerBounds(srcW, srcH, m_pivot, absScaleX, absScaleY, transform.angle);
  return gfx::Rect(static_cast<int>(std::floor(transform.position.x + b.localX)),
                   static_cast<int>(std::floor(transform.position.y + b.localY)),
                   b.dstW,
                   b.dstH);
}

bool LayerSmartObject::renderTransformedImage(const Image* srcImg,
                                              ImageRef& dstImg,
                                              gfx::Point& celPos,
                                              const FrameTransform& transform,
                                              bool fastMode) const
{
  if (!srcImg)
    return false;

  const int W = srcImg->width();
  const int H = srcImg->height();
  if (W <= 0 || H <= 0)
    return false;

  const AngleSnapInfo angleInfo = analyzeAngle(transform.angle);

  // 1. Identity transform: bit-identical copy
  const bool isIdentity = (std::abs(transform.scale.x - 1.0) < 1e-9 &&
                           std::abs(transform.scale.y - 1.0) < 1e-9 &&
                           angleInfo.isZeroAngle &&
                           !transform.flipH &&
                           !transform.flipV);
  if (isIdentity) {
    dstImg.reset(Image::createCopy(srcImg));
    celPos = gfx::Point(static_cast<int>(std::floor(transform.position.x)),
                        static_cast<int>(std::floor(transform.position.y)));
    return true;
  }

  // 2. Base image with flips applied (folding negative scale signs)
  const bool effFlipH = (transform.flipH != (transform.scale.x < 0.0));
  const bool effFlipV = (transform.flipV != (transform.scale.y < 0.0));
  const double absScaleX = std::abs(transform.scale.x);
  const double absScaleY = std::abs(transform.scale.y);

  ImageRef baseImg;
  if (effFlipH || effFlipV) {
    baseImg.reset(Image::createCopy(srcImg));
    if (effFlipH) {
      doc::algorithm::flip_image(baseImg.get(),
                                 baseImg->bounds(),
                                 doc::algorithm::FlipType::FlipHorizontal);
    }
    if (effFlipV) {
      doc::algorithm::flip_image(baseImg.get(),
                                 baseImg->bounds(),
                                 doc::algorithm::FlipType::FlipVertical);
    }
  }
  else {
    baseImg.reset(Image::createCopy(srcImg));
  }

  // 3. Flips only (no scale, no rotation)
  if (angleInfo.isZeroAngle &&
      std::abs(absScaleX - 1.0) < 1e-9 &&
      std::abs(absScaleY - 1.0) < 1e-9) {
    dstImg = baseImg;
    celPos = gfx::Point(static_cast<int>(std::floor(transform.position.x)),
                        static_cast<int>(std::floor(transform.position.y)));
    return true;
  }

  // 4. Scaling only (no rotation)
  if (angleInfo.isZeroAngle) {
    int targetW = std::max(1, static_cast<int>(std::round(W * absScaleX)));
    int targetH = std::max(1, static_cast<int>(std::round(H * absScaleY)));

    dstImg.reset(Image::create(baseImg->pixelFormat(), targetW, targetH));
    doc::algorithm::resize_image(baseImg.get(),
                                 dstImg.get(),
                                 doc::algorithm::RESIZE_METHOD_NEAREST_NEIGHBOR,
                                 nullptr,
                                 nullptr,
                                 baseImg->maskColor());

    celPos = gfx::Point(static_cast<int>(std::floor(transform.position.x)),
                        static_cast<int>(std::floor(transform.position.y)));
    return true;
  }

  // 5. Orthogonal right-angle rotation with arbitrary scale
  const bool isRightAngle = angleInfo.isRightAngle;
  if (isRightAngle) {
    const int angleInt = angleInfo.angleInt;

    int targetW = std::max(1, static_cast<int>(std::round(W * absScaleX)));
    int targetH = std::max(1, static_cast<int>(std::round(H * absScaleY)));

    ImageRef scaledImg;
    const bool isUnitScale = (std::abs(absScaleX - 1.0) < 1e-9 &&
                              std::abs(absScaleY - 1.0) < 1e-9);
    if (isUnitScale) {
      scaledImg = baseImg;
    }
    else {
      scaledImg.reset(Image::create(baseImg->pixelFormat(), targetW, targetH));
      doc::algorithm::resize_image(baseImg.get(),
                                   scaledImg.get(),
                                   doc::algorithm::RESIZE_METHOD_NEAREST_NEIGHBOR,
                                   nullptr,
                                   nullptr,
                                   baseImg->maskColor());
    }

    CornerBounds b = calcCornerBounds(W, H, m_pivot, absScaleX, absScaleY, transform.angle);
    celPos = gfx::Point(static_cast<int>(std::floor(transform.position.x + b.localX)),
                        static_cast<int>(std::floor(transform.position.y + b.localY)));

    if (angleInt == 0) {
      dstImg = scaledImg;
      return true;
    }
    else if (angleInt == 90) {
      dstImg.reset(Image::create(baseImg->pixelFormat(), targetH, targetW));
      doc::rotate_image(scaledImg.get(), dstImg.get(), 90);
      return true;
    }
    else if (angleInt == 180) {
      dstImg.reset(Image::create(baseImg->pixelFormat(), targetW, targetH));
      doc::rotate_image(scaledImg.get(), dstImg.get(), 180);
      return true;
    }
    else if (angleInt == 270) {
      dstImg.reset(Image::create(baseImg->pixelFormat(), targetH, targetW));
      doc::rotate_image(scaledImg.get(), dstImg.get(), -90);
      return true;
    }
  }

  // 6. Arbitrary angle
  CornerBounds b = calcCornerBounds(W, H, m_pivot, absScaleX, absScaleY, transform.angle);

  celPos = gfx::Point(static_cast<int>(std::floor(transform.position.x + b.localX)),
                      static_cast<int>(std::floor(transform.position.y + b.localY)));

  dstImg.reset(Image::create(baseImg->pixelFormat(), b.dstW, b.dstH));
  doc::clear_image(dstImg.get(), baseImg->maskColor());

  const double fx1 = b.transformed[0].x - b.localX;
  const double fy1 = b.transformed[0].y - b.localY;
  const double fx2 = b.transformed[1].x - b.localX;
  const double fy2 = b.transformed[1].y - b.localY;
  const double fx4 = b.transformed[3].x - b.localX;
  const double fy4 = b.transformed[3].y - b.localY;
  const double fx3 = fx2 + fx4 - fx1;
  const double fy3 = fy2 + fy4 - fy1;

  if (fastMode || isRightAngle) {
    doc::algorithm::parallelogram(dstImg.get(),
                                  baseImg.get(),
                                  nullptr,
                                  static_cast<int>(std::round(fx1)),
                                  static_cast<int>(std::round(fy1)),
                                  static_cast<int>(std::round(fx2)),
                                  static_cast<int>(std::round(fy2)),
                                  static_cast<int>(std::round(fx3)),
                                  static_cast<int>(std::round(fy3)),
                                  static_cast<int>(std::round(fx4)),
                                  static_cast<int>(std::round(fy4)));
  }
  else {
    try {
      doc::algorithm::rotsprite_image(dstImg.get(),
                                      baseImg.get(),
                                      nullptr,
                                      fx1, fy1, fx2, fy2, fx3, fy3, fx4, fy4);
    }
    catch (const std::bad_alloc&) {
      doc::algorithm::parallelogram(dstImg.get(),
                                    baseImg.get(),
                                    nullptr,
                                    static_cast<int>(std::round(fx1)),
                                    static_cast<int>(std::round(fy1)),
                                    static_cast<int>(std::round(fx2)),
                                    static_cast<int>(std::round(fy2)),
                                    static_cast<int>(std::round(fx3)),
                                    static_cast<int>(std::round(fy3)),
                                    static_cast<int>(std::round(fx4)),
                                    static_cast<int>(std::round(fy4)));
    }
  }
  return true;
}

bool LayerSmartObject::renderCel(frame_t hostFrame)
{
  return renderCel(hostFrame, mapTimelineFrame(hostFrame));
}

bool LayerSmartObject::renderCel(frame_t hostFrame, frame_t linkedFrame)
{
  ImageRef srcImg = compositeSourceFrame(linkedFrame);
  if (!srcImg)
    return false;

  ImageRef dstImg;
  gfx::Point celPos;
  if (!renderTransformedImage(
        srcImg.get(), dstImg, celPos, transformForFrame(hostFrame)) ||
      !dstImg)
    return false;

  Cel* c = cel(hostFrame);
  if (c) {
    if (c->data()->refs() > 1 &&
        (!m_animationStates.empty() || !frameTransformProperties(userData()).empty() ||
         c->link() != nullptr)) {
      auto data = std::make_shared<CelData>(*c->data());
      c->setDataRef(data);
    }
    c->data()->setImage(dstImg, this);
    c->setPosition(celPos);
  }
  else {
    c = new Cel(hostFrame, dstImg);
    c->setPosition(celPos);
    addCel(c);
  }
  return true;
}

void LayerSmartObject::renderAllCels()
{
  renderAllCelsImpl();
}

bool LayerSmartObject::renderAllCelsImpl()
{
  bool allOk = true;
  if (sprite()) {
    if (cels().empty()) {
      if (m_hadCels)
        return true;
      syncFrames(sprite()->totalFrames());
      if (!m_animationStates.empty() || !frameTransformProperties(userData()).empty())
        return !cels().empty();
    }
    else if (!m_animationStates.empty() || !frameTransformProperties(userData()).empty()) {
      const frame_t totalFrames = sprite()->totalFrames();
      for (frame_t f = 0; f < totalFrames; ++f) {
        if (cel(f) != nullptr) {
          if (!renderCel(f, mapTimelineFrame(f)))
            allOk = false;
        }
      }
      return allOk;
    }
  }
  else if (cels().empty()) {
    if (m_hadCels)
      return true;
    return renderCel(frame_t(0), frame_t(0));
  }

  std::vector<frame_t> framesToRender;
  framesToRender.reserve(cels().size());
  for (Cel* c : cels()) {
    if (!c)
      continue;
    Cel* link = c->link();
    if (!link || mapTimelineFrame(link->frame()) != mapTimelineFrame(c->frame()))
      framesToRender.push_back(c->frame());
  }
  for (const frame_t f : framesToRender) {
    frame_t lf = mapTimelineFrame(f);
    if (!renderCel(f, lf))
      allOk = false;
  }
  return allOk;
}

} // namespace doc
