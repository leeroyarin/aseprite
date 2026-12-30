// Aseprite 2.0
// Copyright (C) 2026 Aseprite 2.0 contributors
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "app/commands/command.h"
#include "app/commands/new_params.h"
#include "app/console.h"
#include "app/context.h"
#include "app/file_selector.h"
#include "app/i18n/strings.h"
#include "app/pref/preferences.h"
#include "app/ui/filename_field.h"
#include "base/file_content.h"
#include "base/fs.h"
#include "base/fstream_path.h"
#include "base/split_string.h"
#include "ui/label.h"
#include "ui/listbox.h"
#include "ui/listitem.h"
#include "ui/view.h"

#include "json11.hpp"
#include "merge_effects.xml.h"

#include <algorithm>
#include <cmath>
#include <fstream>

// File > Export > Merge Effects (Aseprite 2.0).
//
// Reads JSONs of one effect written by Export Special Effect for different
// characters (or by an earlier merge) and writes one JSON with the shape of an
// export, whose "character" list has every character:
//   { "effect": { "name", "animation_center",
//                 "character": [ { "name", "animation_pivot", "offset" } ],
//                 "states": [ { "state_name", "animations" } ] },
//     "meta": { ... "image", "size" ... } }
// The first file gives the center, states and meta; each file adds its
// characters. offset = animation_pivot - animation_center. Files of another
// effect are refused. See docs/aseprite2/PLAN.md.

namespace app {

using json11::Json;

namespace {

// "image" of a JSON in another folder, relative to the output folder.
std::string rebase_path(const std::string& rel,
                        const std::string& fromJson,
                        const std::string& toJson)
{
  if (rel.empty())
    return rel;
  std::string abs = rel;
  if (!base::is_absolute_path(abs))
    abs = base::join_path(base::get_file_path(base::get_absolute_path(fromJson)), rel);
  abs = base::normalize_path(abs);
  std::string out =
    base::get_relative_path(abs, base::get_file_path(base::get_absolute_path(toJson)));
  std::replace(out.begin(), out.end(), '\\', '/');
  return out;
}

Json point(int x, int y)
{
  return Json::object{ { "x", x }, { "y", y } };
}

// json11 objects are sorted maps: the writer puts the keys in the order the
// exports use, then any other key alphabetically.
int key_rank(const std::string& key)
{
  static const char* order[] = {
    "effect", "meta", "name", "animation_center", "character", "animation_pivot", "offset",
    "states", "state_name", "animations",
    "filename", "frame", "rotated", "trimmed", "spriteSourceSize", "sourceSize", "duration",
    "app", "version", "image", "format", "size", "scale", "frameTags", "layers", "slices",
    "from", "to", "direction", "repeat", "group", "opacity", "blendMode", "color", "data",
    "cels", "keys", "bounds", "center", "pivot",
    "x", "y", "w", "h"
  };

  for (int i = 0; i < int(sizeof(order) / sizeof(order[0])); ++i)
    if (key == order[i])
      return i;
  return 1000;
}

bool is_scalar(const Json& v)
{
  return !v.is_array() && !v.is_object();
}

void write_json(std::ostream& os, const Json& v, const std::string& indent)
{
  if (v.is_number()) {
    const double d = v.number_value();
    if (std::floor(d) == d && std::fabs(d) < 1e15)
      os << (long long)d;
    else
      os << v.dump();
    return;
  }
  if (v.is_array()) {
    const auto& items = v.array_items();
    if (items.empty()) {
      os << "[]";
      return;
    }
    if (std::all_of(items.begin(), items.end(), is_scalar)) {
      os << "[";
      for (std::size_t i = 0; i < items.size(); ++i) {
        os << (i ? ", " : "");
        write_json(os, items[i], indent);
      }
      os << "]";
      return;
    }
    os << "[\n";
    for (std::size_t i = 0; i < items.size(); ++i) {
      os << indent << " ";
      write_json(os, items[i], indent + " ");
      os << (i + 1 < items.size() ? ",\n" : "\n");
    }
    os << indent << "]";
    return;
  }
  if (v.is_object()) {
    const auto& items = v.object_items();
    if (items.empty()) {
      os << "{}";
      return;
    }
    std::vector<std::string> keys;
    for (const auto& kv : items)
      keys.push_back(kv.first);
    std::stable_sort(keys.begin(), keys.end(), [](const std::string& a, const std::string& b) {
      const int ra = key_rank(a), rb = key_rank(b);
      return (ra != rb ? ra < rb : a < b);
    });
    // Small objects of plain values on one line: { "x": 0, "y": 0 }
    const bool inlined = (items.size() <= 4 &&
                          std::all_of(items.begin(), items.end(), [](const auto& kv) {
                            return is_scalar(kv.second);
                          }));
    if (inlined) {
      os << "{ ";
      for (std::size_t i = 0; i < keys.size(); ++i) {
        os << (i ? ", " : "") << Json(keys[i]).dump() << ": ";
        write_json(os, items.at(keys[i]), indent);
      }
      os << " }";
      return;
    }
    os << "{\n";
    for (std::size_t i = 0; i < keys.size(); ++i) {
      os << indent << " " << Json(keys[i]).dump() << ": ";
      write_json(os, items.at(keys[i]), indent + " ");
      os << (i + 1 < keys.size() ? ",\n" : "\n");
    }
    os << indent << "}";
    return;
  }
  os << v.dump(); // string, bool, null
}

// One effect read from a file. "meta.image" is still relative to "filename".
struct EffectEntry {
  std::string filename;
  Json effect; // { name, animation_center, character[], states[] }
  Json meta;   // { app, version, image, format, size, ... }
};

// Reads an Export Special Effect JSON or a merged one (same shape:
// { "effect", "meta" }). The list written by the first Merge Effects version
// ({ "effects": [...] }) is read too.
bool load_effects(const std::string& fn, std::vector<EffectEntry>& out, std::string& error)
{
  std::string raw;
  try {
    base::buffer buf = base::read_file_content(fn);
    raw.assign(buf.begin(), buf.end());
  }
  catch (const std::exception& ex) {
    error = fn + ": " + ex.what();
    return false;
  }
  std::string parseError;
  const Json root = Json::parse(raw, parseError);
  if (!parseError.empty()) {
    error = base::get_file_name(fn) + ": " + parseError;
    return false;
  }

  if (root["effects"].is_array()) {
    for (const Json& e : root["effects"].array_items()) {
      if (!e.is_object())
        continue;
      Json::object effect = e.object_items();
      Json::object meta{ { "image", effect["image"] }, { "size", effect["size"] } };
      effect.erase("image");
      effect.erase("size");
      out.push_back(EffectEntry{ fn, effect, meta });
    }
    return true;
  }

  const Json& body = root["effect"];
  if (!body.is_object()) {
    error = base::get_file_name(fn) + ": " + Strings::merge_effects_not_effect();
    return false;
  }
  Json::object e = body.object_items();
  // Older exports wrote "character" as a plain name.
  if (e["character"].is_string())
    e["character"] = Json::array{ Json::object{ { "name", e["character"] } } };
  out.push_back(EffectEntry{ fn, e, root["meta"] });
  return true;
}

// State names and frame counts, to tell if two exports have the same frames.
std::string frames_key(const EffectEntry& entry)
{
  std::string key;
  for (const Json& state : entry.effect["states"].array_items()) {
    key += state["state_name"].string_value() + ":";
    key += std::to_string(state["animations"].array_items().size()) + ";";
  }
  return key;
}

struct MergeResult {
  Json root;
  std::string summary;            // "Effect: Character, Character"
  std::vector<std::string> notes; // Warnings
};

// Every file must be the same effect. The first one gives the center, the
// states and "meta"; each file adds its characters (a character already in the
// list is replaced by the later one). The result has the shape of one export.
bool merge_effects(const std::vector<EffectEntry>& entries,
                   const std::string& output,
                   MergeResult& result,
                   std::string& error)
{
  result = MergeResult();
  if (entries.empty()) {
    error = Strings::merge_effects_no_effects();
    return false;
  }

  const EffectEntry& first = entries.front();
  const std::string name = first.effect["name"].string_value();
  const std::string framesKey = frames_key(first);
  for (const EffectEntry& entry : entries) {
    const std::string other = entry.effect["name"].string_value();
    if (other != name) {
      error = Strings::merge_effects_other_effect(base::get_file_name(entry.filename), other, name);
      return false;
    }
  }

  Json::object effect = first.effect.object_items();
  const Json& center = effect["animation_center"];
  const int cx = center["x"].int_value();
  const int cy = center["y"].int_value();

  Json::array characters;
  for (const EffectEntry& entry : entries) {
    if (&entry != &first && frames_key(entry) != framesKey)
      result.notes.push_back(
        Strings::merge_effects_other_frames(base::get_file_name(entry.filename), name));

    for (const Json& c : entry.effect["character"].array_items()) {
      Json::object character = c.object_items();
      const Json& pivot = character["animation_pivot"];
      if (pivot.is_object())
        character["offset"] = point(pivot["x"].int_value() - cx, pivot["y"].int_value() - cy);
      const std::string charName = character["name"].string_value();
      auto same = std::find_if(characters.begin(), characters.end(), [&](const Json& o) {
        return o["name"].string_value() == charName;
      });
      if (same != characters.end())
        *same = character;
      else
        characters.push_back(character);
    }
  }
  effect["character"] = characters;

  Json::object meta = first.meta.object_items();
  if (meta.count("image"))
    meta["image"] = rebase_path(meta["image"].string_value(), first.filename, output);

  result.summary = (name.empty() ? std::string("?") : name) + ":";
  for (std::size_t i = 0; i < characters.size(); ++i)
    result.summary += (i ? ", " : " ") + characters[i]["name"].string_value();

  result.root = Json::object{ { "effect", effect }, { "meta", meta } };
  return true;
}

bool load_all(const std::vector<std::string>& files,
              std::vector<EffectEntry>& entries,
              std::string& error)
{
  entries.clear();
  for (const std::string& fn : files)
    if (!load_effects(fn, entries, error))
      return false;
  if (entries.empty()) {
    error = Strings::merge_effects_no_effects();
    return false;
  }
  return true;
}

bool write_output(const Json& root, const std::string& output, std::string& error)
{
  std::ofstream os(FSTREAM_PATH(output), std::ios::out | std::ios::trunc);
  if (!os) {
    error = Strings::merge_effects_cannot_write(output);
    return false;
  }
  write_json(os, root, "");
  os << "\n";
  return true;
}

std::string default_output(const std::vector<std::string>& files)
{
  if (files.empty())
    return std::string();
  return base::join_path(base::get_file_path(files.front()),
                         base::get_file_title(files.front()) + "-merged.json");
}

std::vector<std::string> split_list(const std::string& list)
{
  std::vector<std::string> out, parts;
  base::split_string(list, parts, ";");
  for (const std::string& part : parts)
    if (!part.empty())
      out.push_back(part);
  return out;
}

std::string join_list(const std::vector<std::string>& list)
{
  std::string out;
  for (const std::string& item : list)
    out += (out.empty() ? "" : ";") + item;
  return out;
}

class MergeEffectsWindow : public app::gen::MergeEffects {
public:
  MergeEffectsWindow(const std::vector<std::string>& effectFns, const std::string& outputFn)
  {
    for (const std::string& fn : effectFns)
      addEffectItem(fn);
    addEffects()->Click.connect([this] { onAddEffects(); });
    removeEffect()->Click.connect([this] { onRemoveEffect(); });

    outputFile()->setFilename(outputFn.empty() ? default_output(effectFns) : outputFn);
    outputFile()->SelectOutputFile.connect([this]() -> std::string {
      base::paths result;
      if (!show_file_selector(Strings::merge_effects_save_output(),
                              outputFile()->fullFilename(),
                              { "json" },
                              FileSelectorType::Save,
                              result) ||
          result.empty())
        return std::string();
      return result.front();
    });

    mergeButton()->Click.connect([this] { onMerge(); });
    reload();
  }

  bool merged() const { return m_merged; }
  std::string outputFilename() const { return outputFile()->fullFilename(); }
  std::vector<std::string> effectFilenames() const
  {
    std::vector<std::string> out;
    for (auto* child : effectsList()->children())
      out.push_back(static_cast<ui::ListItem*>(child)->getValue());
    return out;
  }

private:
  void addEffectItem(const std::string& fn)
  {
    for (const std::string& existing : effectFilenames())
      if (existing == fn)
        return;
    auto* item = new ui::ListItem(base::get_file_name(fn));
    item->setValue(fn);
    effectsList()->addChild(item);
  }

  void onAddEffects()
  {
    const std::vector<std::string> before = effectFilenames();
    base::paths result;
    if (!show_file_selector(Strings::merge_effects_open_effects(),
                            before.empty() ? outputFile()->fullFilename() : before.back(),
                            { "json" },
                            FileSelectorType::OpenMultiple,
                            result))
      return;
    for (const std::string& fn : result)
      addEffectItem(fn);
    if (before.empty() && outputFile()->fullFilename().empty())
      outputFile()->setFilename(default_output(effectFilenames()));
    effectsView()->updateView();
    reload();
  }

  void onRemoveEffect()
  {
    if (auto* item = effectsList()->getSelectedChild()) {
      effectsList()->removeChild(item);
      item->deferDelete();
      effectsView()->updateView();
      reload();
    }
  }

  // Reads the files again and shows what the merge will write.
  void reload()
  {
    for (auto* child : resultList()->children()) {
      resultList()->removeChild(child);
      child->deferDelete();
    }

    std::string error;
    const std::vector<std::string> files = effectFilenames();
    m_ok = load_all(files, m_entries, error);
    std::string text = error;
    if (m_ok) {
      MergeResult preview;
      m_ok = merge_effects(m_entries, outputFile()->fullFilename(), preview, error);
      if (m_ok) {
        resultList()->addChild(new ui::Label(preview.summary));
        if (!preview.notes.empty())
          text = preview.notes.front();
      }
      else
        text = error;
    }
    status()->setText(text);
    mergeButton()->setEnabled(m_ok);
    resultView()->updateView();
    layout();
  }

  void onMerge()
  {
    std::string error;
    const std::vector<std::string> files = effectFilenames();
    const std::string output = outputFile()->fullFilename();
    if (output.empty())
      error = Strings::merge_effects_no_output();
    else if (load_all(files, m_entries, error)) {
      MergeResult result;
      if (merge_effects(m_entries, output, result, error) &&
          write_output(result.root, output, error)) {
        m_merged = true;
        closeWindow(mergeButton());
        return;
      }
    }
    status()->setText(error);
    layout();
  }

  std::vector<EffectEntry> m_entries;
  bool m_ok = false;
  bool m_merged = false;
};

} // anonymous namespace

struct MergeEffectsParams : public NewParams {
  Param<bool> ui{ this, true, "ui" };
  Param<std::string> effects{ this, std::string(), "effects" }; // ';'-separated
  Param<std::string> output{ this, std::string(), "output" };
};

class MergeEffectsCommand : public CommandWithNewParams<MergeEffectsParams> {
public:
  MergeEffectsCommand();

protected:
  void onExecute(Context* context) override;
};

MergeEffectsCommand::MergeEffectsCommand()
  : CommandWithNewParams<MergeEffectsParams>(CommandId::MergeEffects())
{
}

void MergeEffectsCommand::onExecute(Context* context)
{
  auto& params = this->params();
  auto& pref = Preferences::instance().mergeEffects;

  std::vector<std::string> effectFns = split_list(params.effects.isSet() ? params.effects() :
                                                                          pref.effects());
  std::string outputFn = (params.output.isSet() ? params.output() : pref.output());

  if (context->isUIAvailable() && params.ui()) {
    MergeEffectsWindow window(effectFns, outputFn);
    window.openWindowInForeground();
    pref.effects(join_list(window.effectFilenames()));
    pref.output(window.outputFilename());
    return;
  }

  std::string error;
  std::vector<EffectEntry> entries;
  if (!load_all(effectFns, entries, error)) {
    Console().printf("%s\n", error.c_str());
    return;
  }
  if (outputFn.empty())
    outputFn = default_output(effectFns);
  MergeResult result;
  if (!merge_effects(entries, outputFn, result, error)) {
    Console().printf("%s\n", error.c_str());
    return;
  }
  for (const std::string& note : result.notes)
    Console().printf("%s\n", note.c_str());
  if (!write_output(result.root, outputFn, error))
    Console().printf("%s\n", error.c_str());
}

Command* CommandFactory::createMergeEffectsCommand()
{
  return new MergeEffectsCommand;
}

} // namespace app
