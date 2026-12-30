// Aseprite 2.0
// Copyright (C) 2026 Aseprite 2.0 contributors
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#include "app/easymetric/model_studio.h"

#include "app/cmd/add_tag.h"
#include "app/doc.h"
#include "app/doc_api.h"
#include "app/easymetric/blender_import.h"
#include "app/easymetric/model.h"
#include "app/easymetric/model_animation.h"
#include "app/easymetric/model_project.h"
#include "app/easymetric/panel_widgets.h"
#include "app/pref/preferences.h"
#include "app/file_selector.h"
#include "app/i18n/strings.h"
#include "app/job.h"
#include "app/resource_finder.h"
#include "app/tx.h"
#include "app/ui/button_set.h"
#include "app/ui/color_button.h"
#include "app/ui/color_button_options.h"
#include "app/ui/doc_view.h"
#include "app/ui/editor/editor.h"
#include "app/ui_context.h"
#include "app/util/clipboard.h"
#include "app/util/conversion_to_surface.h"
#include "base/file_handle.h"
#include "base/fs.h"
#include "base/scoped_value.h"
#include "doc/image.h"
#include "doc/image_spec.h"
#include "doc/layer.h"
#include "doc/primitives.h"
#include "doc/sprite.h"
#include "doc/tag.h"
#include "doc/tags.h"
#include "fmt/format.h"
#include "os/sampling.h"
#include "os/surface.h"
#include "os/system.h"
#include "ui/alert.h"
#include "ui/box.h"
#include "ui/button.h"
#include "ui/combobox.h"
#include "ui/entry.h"
#include "ui/graphics.h"
#include "ui/keys.h"
#include "ui/label.h"
#include "ui/message.h"
#include "ui/paint_event.h"
#include "ui/scale.h"
#include "ui/size_hint_event.h"
#include "ui/slider.h"
#include "ui/system.h"
#include "ui/timer.h"
#include "ui/view.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <future>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

namespace app::easymetric {
namespace {

#define MODEL_TEXT(name) Strings::easymetric_model_##name()

using Clock = std::chrono::steady_clock;

std::string localizedError(const std::exception& error)
{
  if (const auto* issue = dynamic_cast<const ModelIssue*>(&error)) {
    if (!issue->detail.empty())
      return Strings::Format(issue->what(), issue->detail);
    return Strings::Translate(issue->what());
  }
  return error.what();
}

class WorkJob : public Job {
public:
  using Work = std::function<void(const Canceled&, const std::function<void(double)>&)>;
  WorkJob(const std::string& title, Work work) : Job(title, true), m_work(std::move(work)) {}

  bool run()
  {
    startJob();
    waitJob();
    if (m_error && !isCanceled())
      std::rethrow_exception(m_error);
    return !isCanceled();
  }

private:
  void onJob() override
  {
    try {
      m_work([this] { return isCanceled(); }, [this](double value) { jobProgress(value); });
    }
    catch (...) {
      m_error = std::current_exception();
    }
  }

  Work m_work;
  std::exception_ptr m_error;
};

class Preview : public ui::Widget {
public:
  explicit Preview(const Settings& settings, const int& light)
    : ui::Widget(ui::kGenericWidget)
    , m_settings(settings)
    , m_light(light)
  {
    setExpansive(true);
  }

  std::function<void(float yaw, float pitch)> orbit;
  std::function<void(Vec3)> moveLight;
  std::function<void()> finish;

  void setImage(const Image& image)
  {
    auto doc = toDocumentImage(image);
    m_surface = os::System::instance()->makeRgbaSurface(image.width, image.height);
    convert_image_to_surface(doc.get(),
                             nullptr,
                             m_surface.get(),
                             0,
                             0,
                             0,
                             0,
                             image.width,
                             image.height);
    invalidate();
  }

  void clear()
  {
    m_surface.reset();
    invalidate();
  }

  void zoom(float factor)
  {
    m_zoom = std::clamp(m_zoom * factor, 0.125f, 16.0f);
    invalidate();
  }

  void resetZoom()
  {
    m_pan = gfx::Point();
    m_zoom = 1;
    invalidate();
  }

protected:
  void onPaint(ui::PaintEvent& ev) override
  {
    auto* graphics = ev.graphics();
    const auto bounds = clientBounds();
    const int tile = 8 * ui::guiscale();
    for (int y = bounds.y; y < bounds.y2(); y += tile) {
      for (int x = bounds.x; x < bounds.x2(); x += tile) {
        const bool even = ((x - bounds.x) / tile + (y - bounds.y) / tile) % 2 == 0;
        const int gray = even ? 67 : 84;
        graphics->fillRect(
          gfx::rgba(gray, gray, gray),
          gfx::Rect(x, y, std::min(tile, bounds.x2() - x), std::min(tile, bounds.y2() - y)));
      }
    }
    if (!m_surface)
      return;
    const auto image = imageRect();
    const ui::Paint composite;
    graphics->drawSurface(m_surface.get(),
                          gfx::Rect(0, 0, m_surface->width(), m_surface->height()),
                          image,
                          os::Sampling(os::Sampling::Filter::Nearest),
                          &composite);
    if (const auto* light = selectedLight()) {
      const auto point = marker(*light);
      const auto color = gfx::rgba(255, 219, 112);
      if (light->point) {
        const int r = 5 * ui::guiscale();
        graphics->drawRect(color, gfx::Rect(point.x - r, point.y - r, 2 * r + 1, 2 * r + 1));
        graphics->drawLine(color, point + gfx::Point(-r, 0), point + gfx::Point(r, 0));
        graphics->drawLine(color, point + gfx::Point(0, -r), point + gfx::Point(0, r));
      }
      else {
        const auto center = markerAt(m_settings.target);
        const auto delta = point - center;
        graphics->drawLine(color, point, center);
        graphics->drawLine(
          color,
          center,
          center + gfx::Point(delta.x / 6 - delta.y / 12, delta.y / 6 + delta.x / 12));
        graphics->drawLine(
          color,
          center,
          center + gfx::Point(delta.x / 6 + delta.y / 12, delta.y / 6 - delta.x / 12));
      }
    }
  }

  bool onProcessMessage(ui::Message* msg) override
  {
    switch (msg->type()) {
      case ui::kMouseDownMessage: {
        auto* mouse = static_cast<ui::MouseMessage*>(msg);
        if (!m_surface)
          break;
        if (mouse->right() || mouse->middle())
          m_drag = Drag::Pan;
        else if (mouse->left()) {
          const auto* light = selectedLight();
          if (light && light->point) {
            const auto p = marker(*light) + bounds().origin();
            const int r = 10 * ui::guiscale();
            if (gfx::Rect(p.x - r, p.y - r, 2 * r + 1, 2 * r + 1).contains(mouse->position())) {
              m_drag = Drag::Light;
              m_lightStart = light->position;
            }
          }
          if (m_drag == Drag::None)
            m_drag = Drag::Orbit;
        }
        if (m_drag != Drag::None) {
          m_start = mouse->position();
          m_panStart = m_pan;
          m_yaw = m_settings.yaw;
          m_pitch = m_settings.pitch;
          captureMouse();
          return true;
        }
        break;
      }
      case ui::kMouseMoveMessage: {
        if (m_drag == Drag::None)
          break;
        const auto pos = static_cast<ui::MouseMessage*>(msg)->position() - m_start;
        if (m_drag == Drag::Pan) {
          m_pan = m_panStart + pos;
          invalidate();
        }
        else if (m_drag == Drag::Orbit) {
          orbit(m_yaw - float(pos.x) / ui::guiscale(), m_pitch + float(pos.y) / ui::guiscale());
        }
        else {
          const auto image = imageRect();
          moveLight(moveInView(m_settings,
                               m_lightStart,
                               float(pos.x) * m_settings.width / image.w,
                               float(pos.y) * m_settings.height / image.h));
        }
        return true;
      }
      case ui::kMouseUpMessage:
        if (m_drag != Drag::None) {
          const auto previous = m_drag;
          m_drag = Drag::None;
          releaseMouse();
          if (previous != Drag::Pan)
            finish();
          return true;
        }
        break;
      case ui::kMouseWheelMessage: {
        const auto delta = static_cast<ui::MouseMessage*>(msg)->wheelDelta();
        zoom(std::pow(1.25f, float(-std::clamp(delta.y, -4, 4))));
        return true;
      }
      case ui::kDoubleClickMessage: resetZoom(); return true;
      default:                      break;
    }
    return Widget::onProcessMessage(msg);
  }

private:
  enum class Drag { None, Orbit, Pan, Light };

  gfx::Rect imageRect() const
  {
    const auto bounds = clientBounds();
    const float fit = std::max(0.05f,
                               std::min(float(bounds.w - 12) / m_surface->width(),
                                        float(bounds.h - 12) / m_surface->height()));
    const int w = std::max(1, int(std::round(m_surface->width() * fit * m_zoom)));
    const int h = std::max(1, int(std::round(m_surface->height() * fit * m_zoom)));
    return gfx::Rect(bounds.x + (bounds.w - w) / 2 + m_pan.x,
                     bounds.y + (bounds.h - h) / 2 + m_pan.y,
                     w,
                     h);
  }

  const Light* selectedLight() const
  {
    return m_light >= 0 && std::size_t(m_light) < m_settings.lights.size() ?
             &m_settings.lights[m_light] :
             nullptr;
  }

  gfx::Point markerAt(Vec3 point) const
  {
    const auto p = project(m_settings, point);
    const auto rect = imageRect();
    const auto clip = [](float value) { return int(std::clamp(value, -20000.0f, 20000.0f)); };
    return { rect.x + clip(p.x * rect.w / m_settings.width),
             rect.y + clip(p.y * rect.h / m_settings.height) };
  }

  gfx::Point marker(const Light& light) const
  {
    if (light.point)
      return markerAt(light.position);
    const auto d = lightDirection(light);
    const auto p = m_settings.target;
    const float scale = 0.35f * m_settings.framing;
    return markerAt({ p.x + d.x * scale, p.y + d.y * scale, p.z + d.z * scale });
  }

  const Settings& m_settings;
  const int& m_light;
  os::SurfaceRef m_surface;
  float m_zoom = 1, m_yaw = 0, m_pitch = 0;
  gfx::Point m_start, m_pan, m_panStart;
  Vec3 m_lightStart;
  Drag m_drag = Drag::None;
};

class ModelEntry : public ui::Entry {
public:
  ModelEntry() : ui::Entry(16, "%s", "0") {}
  obs::signal<void()> Enter;

protected:
  bool onProcessMessage(ui::Message* msg) override
  {
    switch (msg->type()) {
      case ui::kKeyDownMessage:
        if (hasFocus()) {
          const ui::KeyScancode sc = static_cast<ui::KeyMessage*>(msg)->scancode();
          if (sc == ui::kKeyEnter || sc == ui::kKeyEnterPad) {
            selectAllText();
            Enter();
            return true;
          }
        }
        break;
      case ui::kFocusEnterMessage: m_selectOnRelease = true; break;
      case ui::kMouseDownMessage:
        m_downPos = static_cast<ui::MouseMessage*>(msg)->position();
        break;
      case ui::kMouseUpMessage: {
        const bool result = ui::Entry::onProcessMessage(msg);
        const gfx::Point d = static_cast<ui::MouseMessage*>(msg)->position() - m_downPos;
        const int slop = 6 * ui::guiscale();
        if (m_selectOnRelease && std::abs(d.x) <= slop && std::abs(d.y) <= slop)
          selectAllText();
        m_selectOnRelease = false;
        return result;
      }
      default: break;
    }
    return ui::Entry::onProcessMessage(msg);
  }

private:
  bool m_selectOnRelease = false;
  gfx::Point m_downPos;
};

struct Number {
  ModelEntry* entry;
  float min, max;

  float value() const
  {
    const auto text = entry->text();
    char* end = nullptr;
    const float result = std::strtof(text.c_str(), &end);
    if (end == text.c_str() || *end || !std::isfinite(result) || result < min || result > max)
      throw std::runtime_error(Strings::easymetric_model_number_range(min, max));
    return result;
  }

  int integer() const
  {
    const auto v = value();
    if (std::floor(v) != v)
      throw std::runtime_error(MODEL_TEXT(whole_number));
    return int(v);
  }

  void set(float value) const { entry->setText(fmt::format("{:.6g}", value)); }
};

// Drag handle between the preview and the sidebar (2026-12-05): the sidebar
// used to be fixed at 270 px, too narrow for its rows. Dragging resizes it;
// the width is kept in the easymetric preferences.
class SidebarGrip : public ui::Widget {
public:
  explicit SidebarGrip(ui::Widget* sidebar) : m_sidebar(sidebar) {}

  static int minWidth() { return 240 * ui::guiscale(); }
  static int maxWidth() { return 640 * ui::guiscale(); }

  static void applyWidth(ui::Widget* sidebar, int width)
  {
    width = std::clamp(width, minWidth(), maxWidth());
    sidebar->setMinSize(gfx::Size(width, 0));
    sidebar->setMaxSize(gfx::Size(width, std::numeric_limits<int>::max()));
  }

protected:
  void onSizeHint(ui::SizeHintEvent& ev) override
  {
    ev.setSizeHint(gfx::Size(6 * ui::guiscale(), 1));
  }

  bool onProcessMessage(ui::Message* msg) override
  {
    switch (msg->type()) {
      case ui::kSetCursorMessage: ui::set_mouse_cursor(ui::kSizeWECursor); return true;
      case ui::kMouseEnterMessage:
      case ui::kMouseLeaveMessage: invalidate(); break;
      case ui::kMouseDownMessage:
        m_startX = static_cast<ui::MouseMessage*>(msg)->position().x;
        m_startW = m_sidebar->bounds().w;
        captureMouse();
        invalidate();
        return true;
      case ui::kMouseMoveMessage:
        if (hasCapture()) {
          const int dx = static_cast<ui::MouseMessage*>(msg)->position().x - m_startX;
          applyWidth(m_sidebar, m_startW - dx);
          if (parent())
            parent()->layout();
          return true;
        }
        break;
      case ui::kMouseUpMessage:
        if (hasCapture()) {
          releaseMouse();
          invalidate();
          Preferences::instance().easymetric.modelSidebarWidth(m_sidebar->bounds().w /
                                                               ui::guiscale());
          return true;
        }
        break;
      default: break;
    }
    return ui::Widget::onProcessMessage(msg);
  }

  void onPaint(ui::PaintEvent& ev) override
  {
    ui::Graphics* g = ev.graphics();
    const gfx::Rect rc = clientBounds();
    const int s = ui::guiscale();
    const bool hot = hasMouse() || hasCapture();
    g->fillRect(hot ? gfx::rgba(120, 170, 220) : gfx::rgba(45, 55, 66),
                gfx::Rect(rc.x + rc.w / 2 - s, rc.y, 2 * s, rc.h));
    const int midY = rc.y + rc.h / 2;
    g->fillRect(hot ? gfx::rgba(160, 200, 240) : gfx::rgba(80, 95, 110),
                gfx::Rect(rc.x + rc.w / 2 - s, midY - 12 * s, 2 * s, 24 * s));
  }

private:
  ui::Widget* m_sidebar;
  int m_startX = 0;
  int m_startW = 0;
};

class ModelStudio : public ui::Box {
public:
  ModelStudio(DocView& view, std::function<void()> surfaces, std::function<void()> close)
    : ui::Box(ui::HORIZONTAL)
    , m_view(view)
    , m_timer(30, this)
  {
    setChildSpacing(6 * ui::guiscale());
    m_preview = new Preview(m_settings, m_marker);
    m_preview->orbit = [this](float yaw, float pitch) {
      m_settings.yaw = std::remainder(yaw, 360.0f);
      m_settings.pitch = std::clamp(pitch, -75.0f, 75.0f);
      m_yaw->setValue(int(std::round(std::remainder(m_settings.yaw - m_settings.heading, 360.0f))));
      m_pitch->setValue(int(std::round(m_settings.pitch)));
      requestPreview();
    };
    m_preview->moveLight = [this](Vec3 point) {
      if (m_marker < 0 || std::size_t(m_marker) >= m_settings.lights.size())
        return;
      auto& light = m_settings.lights[m_marker];
      light.position = { std::clamp(point.x, -100.0f, 100.0f),
                         std::clamp(point.y, -100.0f, 100.0f),
                         std::clamp(point.z, -100.0f, 100.0f) };
      setVector(m_lightPosition, light.position);
      requestPreview();
    };
    m_preview->finish = [this] { action([this] { commit(); }); };
    addChild(m_preview);

    // Sidebar (2026-12-05, Arin's UI report): resizable via the grip, the
    // controls scroll with the wheel anywhere (sliders and number boxes pass
    // a plain wheel up), options are grouped into collapsible sections, and
    // Render Pose / Bake Sequence plus the status line stay pinned under the
    // scrolling area.
    m_sidebar = new ui::VBox;
    m_sidebar->setChildSpacing(4 * ui::guiscale());
    SidebarGrip::applyWidth(
      m_sidebar,
      Preferences::instance().easymetric.modelSidebarWidth() * ui::guiscale());
    addChild(new SidebarGrip(m_sidebar));
    addChild(m_sidebar);

    auto* controls = new ui::VBox;
    controls->setChildSpacing(4 * ui::guiscale());
    controls->setBorder(gfx::Border(0, 0, 4 * ui::guiscale(), 0));
    auto* scroll = new easymetric::ScrollPanel(controls);
    m_sidebar->addChild(scroll);

    auto& source = row(*controls);
    auto* sourceChoice = combo(source, { MODEL_TEXT(six_surfaces), MODEL_TEXT(imported_model) });
    sourceChoice->setSelectedItemIndex(1);
    sourceChoice->Change.connect([this, sourceChoice, surfaces = std::move(surfaces)] {
      if (sourceChoice->getSelectedItemIndex() == 0)
        action([&] {
          commit();
          surfaces();
        });
    });
    button(source, MODEL_TEXT(exit), [this, close = std::move(close)] {
      commit();
      close();
    });

    button(*controls, MODEL_TEXT(import), [this] { importModel(); });
    m_assetLabel = new ui::Label(MODEL_TEXT(no_model));
    controls->addChild(m_assetLabel);
    m_reload = button(*controls, MODEL_TEXT(blend_reload), [this] { reloadBlend(); });
    auto& reports = row(*controls);
    button(reports, MODEL_TEXT(import_report), [this] {
      ui::Alert dialog;
      dialog.setTitle(MODEL_TEXT(import_report));
      if (!m_blend.clips.empty()) {
        dialog.addLabel(Strings::easymetric_model_blend_report(m_blend.clips.size(), m_blend.blender),
                        ui::LEFT);
        std::string line;
        for (const auto& clip : m_blend.clips) {
          if (line.size() + clip.size() > 70) {
            dialog.addLabel("  " + line, ui::LEFT);
            line.clear();
          }
          line += (line.empty() ? "" : ", ") + clip;
        }
        dialog.addLabel("  " + line, ui::LEFT);
      }
      for (const auto& note : m_blend.notes)
        dialog.addLabel(Strings::Format(note.id.c_str(), note.detail), ui::LEFT);
      if (!m_model || (m_model->warnings().empty() && m_blend.clips.empty()))
        dialog.addLabel(MODEL_TEXT(no_warnings), ui::LEFT);
      else {
        for (const auto& warning : m_model->warnings())
          dialog.addLabel(Strings::Translate(warning.c_str()), ui::LEFT);
      }
      dialog.addButton(Strings::general_ok());
      dialog.show();
    })->setExpansive(true);
    button(reports, MODEL_TEXT(blend_location), [this] { chooseBlender(); })->setExpansive(true);

    m_tools = new ui::VBox;
    m_tools->setChildSpacing(4 * ui::guiscale());
    controls->addChild(m_tools);
    auto& configBox = section(*m_tools, MODEL_TEXT(config_section), "config");
    auto& cfgFiles = row(configBox);
    button(cfgFiles, MODEL_TEXT(save_config), [this] { saveConfig(); })->setExpansive(true);
    button(cfgFiles, MODEL_TEXT(load_config), [this] { loadConfig(); })->setExpansive(true);
    auto& cfgClip = row(configBox);
    button(cfgClip, MODEL_TEXT(copy_config), [this] { copyConfig(); })->setExpansive(true);
    button(cfgClip, MODEL_TEXT(paste_config), [this] { pasteConfig(); })->setExpansive(true);
    auto* tabs = new ButtonSet(3, true);
    tabs->addItem(MODEL_TEXT(model))->initTheme();
    tabs->addItem(MODEL_TEXT(lighting))->initTheme();
    tabs->addItem(MODEL_TEXT(animation))->initTheme();
    m_tools->addChild(tabs);
    tabs->ItemChange.connect([this, tabs, scroll](ButtonSet::Item* item) {
      const int selected = tabs->getItemIndex(item);
      for (int i = 0; i < 3; ++i)
        m_panels[i]->setVisible(i == selected);
      m_marker = selected == 1 ? m_lightIndex : -1;
      m_preview->invalidate();
      m_tools->layout();
      scroll->updateView();
    });

    for (auto*& panel : m_panels) {
      panel = new ui::VBox;
      panel->setChildSpacing(3 * ui::guiscale());
      m_tools->addChild(panel);
    }
    buildModel(*m_panels[0]);
    buildLighting(*m_panels[1]);
    buildAnimation(*m_panels[2]);
    tabs->setSelectedItem(0, false);
    m_panels[1]->setVisible(false);
    m_panels[2]->setVisible(false);

    m_output = new ui::VBox;
    m_output->setChildSpacing(3 * ui::guiscale());
    controls->addChild(m_output);
    auto& outputBox = section(*m_output, MODEL_TEXT(output_section), "output");
    buildOutput(outputBox);
    // Pinned footer: the two render buttons are the end goal of the whole
    // sidebar, so they never scroll away.
    m_footer = new ui::VBox;
    m_footer->setChildSpacing(3 * ui::guiscale());
    m_sidebar->addChild(m_footer);
    auto& bake = row(*m_footer);
    button(bake, MODEL_TEXT(render_pose), [this] { renderOutput(false); })->setExpansive(true);
    button(bake, MODEL_TEXT(bake_sequence), [this] { renderOutput(true); })->setExpansive(true);
    m_status = new ui::Label("");
    m_sidebar->addChild(m_status);
    m_scroll = scroll;

    syncProject(true);
    m_timer.Tick.connect([this] { tick(); });
    m_timer.start();
  }

  ~ModelStudio() override
  {
    prepareForExit();
    if (m_previewFuture.valid())
      m_previewFuture.wait();
  }

  void prepareForExit()
  {
    m_timer.stop();
    ++m_generation;
  }

private:
  using Callback = std::function<void()>;
  using Text = std::string;

  doc::Sprite& sprite() const { return *m_view.document()->sprite(); }

  void action(const Callback& work)
  {
    try {
      work();
    }
    catch (const std::exception& ex) {
      setStatus(localizedError(ex));
    }
  }

  ui::HBox& row(ui::Box& parent)
  {
    auto* box = new ui::HBox;
    box->setChildSpacing(4 * ui::guiscale());
    parent.addChild(box);
    return *box;
  }

  ui::Button* button(ui::Box& parent, const Text& title, Callback work)
  {
    auto* widget = new ui::Button(title);
    parent.addChild(widget);
    widget->Click.connect([this, work = std::move(work)] { action(work); });
    return widget;
  }

  ui::ComboBox* combo(ui::Box& parent, std::initializer_list<Text> items)
  {
    auto* widget = new ui::ComboBox;
    widget->setExpansive(true);
    for (const auto& item : items)
      widget->addItem(item);
    if (!widget->empty())
      widget->setSelectedItemIndex(0);
    parent.addChild(widget);
    return widget;
  }

  ui::CheckBox* check(ui::Box& parent, const Text& name)
  {
    auto* widget = new ui::CheckBox(name);
    parent.addChild(widget);
    return widget;
  }

  void label(ui::Box& parent, const Text& name) { parent.addChild(new ui::Label(name)); }

  // A collapsible group; returns its body. `key` names the remembered
  // collapsed state.
  ui::VBox& section(ui::Box& parent, const Text& title, const std::string& key)
  {
    auto* sec = new easymetric::Section(title, "model." + key);
    parent.addChild(sec);
    return *sec->body();
  }

  Number number(ui::Box& parent, const Text& name, float min, float max)
  {
    if (!name.empty())
      label(parent, name);
    auto* entry = new ModelEntry;
    entry->setExpansive(true);
    parent.addChild(entry);
    return { entry, min, max };
  }

  void bindEnter(const Number& field, Callback work)
  {
    field.entry->Enter.connect([this, work = std::move(work)] { action(work); });
  }

  std::array<Number, 3> vectorFields(ui::Box& parent, const Text& title, float min, float max)
  {
    label(parent, title);
    auto& box = row(parent);
    return { number(box, MODEL_TEXT(x), min, max),
             number(box, MODEL_TEXT(y), min, max),
             number(box, MODEL_TEXT(z), min, max) };
  }

  static void setVector(const std::array<Number, 3>& fields, Vec3 value)
  {
    fields[0].set(value.x);
    fields[1].set(value.y);
    fields[2].set(value.z);
  }

  static Vec3 vector(const std::array<Number, 3>& fields)
  {
    return { fields[0].value(), fields[1].value(), fields[2].value() };
  }

  void buildModel(ui::Box& tab)
  {
    auto& panel = section(tab, MODEL_TEXT(model_setup_section), "setup");
    m_orientation = vectorFields(panel, MODEL_TEXT(orientation), -360, 360);
    auto& setup = row(panel);
    m_modelScale = number(setup, MODEL_TEXT(scale), 0.01f, 100);
    m_basePivot = check(setup, MODEL_TEXT(base_pivot));
    button(panel, MODEL_TEXT(apply_model), [this] {
      Settings next = m_settings;
      next.orientation = vector(m_orientation);
      next.modelScale = m_modelScale.value();
      next.basePivot = m_basePivot->isSelected();
      apply(std::move(next));
    });

    auto& camera = section(tab, MODEL_TEXT(camera_section), "camera");
    auto& sides = row(camera);
    int quarter = 0;
    for (const auto& side :
         { MODEL_TEXT(front), MODEL_TEXT(right), MODEL_TEXT(back), MODEL_TEXT(left) }) {
      button(sides, side, [this, quarter] {
        m_settings.yaw = std::remainder(m_settings.heading + quarter * 90, 360.0f);
        m_settings.pitch = 0;
        commit();
        refreshCamera();
        requestPreview();
      });
      ++quarter;
    }
    button(camera, MODEL_TEXT(set_front), [this] {
      m_settings.heading = m_settings.yaw;
      commit();
      refreshCamera();
      setStatus(MODEL_TEXT(front_saved));
    });
    m_heading = new ui::Label("");
    camera.addChild(m_heading);

    // Each slider has a typed value next to it (2026-12-05). A drag only
    // previews; the project is written once, on release or a typed value.
    m_yaw = new easymetric::ValueSlider(MODEL_TEXT(yaw), -180, 180, 45, 0);
    m_pitch = new easymetric::ValueSlider(MODEL_TEXT(pitch), -75, 75, 30, 30);
    camera.addChild(m_yaw);
    camera.addChild(m_pitch);
    const auto change = [this] {
      m_settings.yaw = std::remainder(m_settings.heading + m_yaw->getValue(), 360.0f);
      m_settings.pitch = float(m_pitch->getValue());
      requestPreview();
    };
    m_yaw->Change.connect(change);
    m_pitch->Change.connect(change);
    m_yaw->Commit.connect([this] { action([this] { commit(); }); });
    m_pitch->Commit.connect([this] { action([this] { commit(); }); });

    auto& panelView = section(tab, MODEL_TEXT(view_section), "view");
    auto& framing = row(panelView);
    m_framing = number(framing, MODEL_TEXT(framing), 1e-12f, 1e15f);
    const auto applyFraming = [this] {
      Settings next = m_settings;
      next.framing = m_framing.value();
      apply(std::move(next));
    };
    button(framing, MODEL_TEXT(apply), applyFraming);
    bindEnter(m_framing, applyFraming);
    auto& fit = row(panelView);
    button(fit, MODEL_TEXT(fit_model), [this] { fitScene(false); });
    button(fit, MODEL_TEXT(fit_sequence), [this] { fitScene(true); });
    auto& zoom = row(panelView);
    label(zoom, MODEL_TEXT(preview_zoom));
    button(zoom, MODEL_TEXT(zoom_out), [this] { m_preview->zoom(0.8f); });
    button(zoom, MODEL_TEXT(zoom_in), [this] { m_preview->zoom(1.25f); });
    button(zoom, MODEL_TEXT(reset), [this] { m_preview->resetZoom(); });
  }

  void buildLighting(ui::Box& tab)
  {
    auto& panel = section(tab, MODEL_TEXT(lights_section), "lights");
    auto& select = row(panel);
    m_lights = combo(select, {});
    m_lights->Change.connect([this] {
      if (m_refreshing)
        return;
      m_lightIndex = m_lights->getSelectedItemIndex();
      m_marker = m_lightIndex;
      refreshLight();
    });
    auto& actions = row(panel);
    button(actions, MODEL_TEXT(add_point), [this] { addLight(true); });
    button(actions, MODEL_TEXT(add_directional), [this] { addLight(false); });
    button(panel, MODEL_TEXT(remove_light), [this] {
      if (m_lightIndex >= 0) {
        Settings next = m_settings;
        next.lights.erase(next.lights.begin() + m_lightIndex);
        --m_lightIndex;
        apply(std::move(next));
      }
    });
    auto& scene = section(tab, MODEL_TEXT(scene_light_section), "scene");
    auto& ambient = row(scene);
    m_ambient = number(ambient, MODEL_TEXT(ambient), 0, 2);
    const auto applyAmbient = [this] {
      Settings next = m_settings;
      next.ambient = m_ambient.value();
      apply(std::move(next));
    };
    button(ambient, MODEL_TEXT(apply), applyAmbient);
    bindEnter(m_ambient, applyAmbient);
    auto& shadow = row(scene);
    m_shadowStrength = number(shadow, MODEL_TEXT(shadow_strength), 0, 1);
    const auto applyShadow = [this] {
      Settings next = m_settings;
      next.shadowStrength = m_shadowStrength.value();
      apply(std::move(next));
    };
    button(shadow, MODEL_TEXT(apply), applyShadow);
    bindEnter(m_shadowStrength, applyShadow);
    m_groundShadow = check(scene, MODEL_TEXT(ground_shadow));
    m_groundShadow->Click.connect([this] {
      action([this] {
        Settings next = m_settings;
        next.groundShadow = m_groundShadow->isSelected();
        apply(std::move(next));
      });
    });
    auto& shades = row(scene);
    m_shadesEnabled = check(shades, MODEL_TEXT(shades));
    m_shades = number(shades, "", float(kMinShades), float(kMaxShades));
    const auto applyShades = [this] {
      Settings next = m_settings;
      next.shades = m_shades.integer();
      next.shadesEnabled = true;
      apply(std::move(next));
    };
    button(shades, MODEL_TEXT(apply), applyShades);
    bindEnter(m_shades, applyShades);
    m_shadesEnabled->Click.connect([this] {
      action([this] {
        Settings next = m_settings;
        next.shadesEnabled = m_shadesEnabled->isSelected();
        if (next.shadesEnabled)
          next.shades = m_shades.integer();
        apply(std::move(next));
      });
    });

    m_lightControls = new ui::VBox;
    panel.addChild(m_lightControls);
    auto& main = row(*m_lightControls);
    m_lightEnabled = check(main, MODEL_TEXT(enabled));
    m_lightIntensity = number(main, MODEL_TEXT(intensity), 0, 8);
    auto& color = row(*m_lightControls);
    label(color, MODEL_TEXT(color));
    m_lightColor = { number(color, MODEL_TEXT(red), 0, 255),
                     number(color, MODEL_TEXT(green), 0, 255),
                     number(color, MODEL_TEXT(blue), 0, 255) };

    m_pointControls = new ui::VBox;
    m_lightControls->addChild(m_pointControls);
    m_lightPosition = vectorFields(*m_pointControls, MODEL_TEXT(light_position), -100, 100);
    m_lightRange = number(row(*m_pointControls), MODEL_TEXT(range), 0.01f, 1000);

    m_directionControls = new ui::VBox;
    m_lightControls->addChild(m_directionControls);
    m_lightAzimuth = number(row(*m_directionControls), MODEL_TEXT(azimuth), -360, 360);
    m_lightElevation = number(row(*m_directionControls), MODEL_TEXT(elevation), -90, 90);
    button(*m_lightControls, MODEL_TEXT(apply_light), [this] {
      if (m_lightIndex < 0)
        return;
      Settings next = m_settings;
      auto& light = next.lights[m_lightIndex];
      light.enabled = m_lightEnabled->isSelected();
      light.intensity = m_lightIntensity.value();
      const auto color = vector(m_lightColor);
      const auto channel = [](float x) {
        x /= 255;
        return x <= 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f);
      };
      light.color = { channel(color.x), channel(color.y), channel(color.z) };
      if (light.point) {
        light.position = vector(m_lightPosition);
        light.range = m_lightRange.value();
      }
      else {
        light.azimuth = m_lightAzimuth.value();
        light.elevation = m_lightElevation.value();
      }
      apply(std::move(next));
    });
  }

  void buildAnimation(ui::Box& tab)
  {
    auto& panel = section(tab, MODEL_TEXT(clip_section), "clip");
    m_clips = combo(panel, {});
    m_clips->Change.connect([this] {
      if (m_refreshing || !m_model)
        return;
      action([this] {
        Settings next = m_settings;
        next.clip = m_clips->getSelectedItemIndex() - 1;
        next.start = 0;
        next.end = next.clip < 0 ? 1000 : m_model->clips()[next.clip].duration;
        next.turntable = false;
        m_time = 0;
        apply(std::move(next));
      });
    });
    // Mixamo FBX motions are retargeted onto this model's skeleton and baked
    // into its GLB as a new clip (2026-12-08).
    button(panel, MODEL_TEXT(import_animation), [this] { importAnimation(); });
    m_removeClip = button(panel, MODEL_TEXT(remove_clip), [this] { removeClip(); });
    auto& trim = row(panel);
    m_start = number(trim, MODEL_TEXT(from_ms), 0, 599999);
    m_end = number(trim, MODEL_TEXT(to_ms), 1, 600000);
    auto& speed = row(panel);
    m_speed = number(speed, MODEL_TEXT(speed), 0.25f, 4);
    m_fps = number(speed, MODEL_TEXT(fps), 1, 60);
    m_loop = check(panel, MODEL_TEXT(loop));
    m_loop->Click.connect([this] {
      action([this] {
        m_settings.loop = m_loop->isSelected();
        commit();
      });
    });
    auto& hold = row(panel);
    m_holdPositionX = check(hold, MODEL_TEXT(hold_position_x));
    m_holdPositionY = check(hold, MODEL_TEXT(hold_position_y));
    m_holdPositionZ = check(hold, MODEL_TEXT(hold_position_z));
    m_holdPositionX->Click.connect([this] {
      action([this] {
        Settings next = m_settings;
        next.holdPositionX = m_holdPositionX->isSelected();
        apply(std::move(next));
      });
    });
    m_holdPositionY->Click.connect([this] {
      action([this] {
        Settings next = m_settings;
        next.holdPositionY = m_holdPositionY->isSelected();
        apply(std::move(next));
      });
    });
    m_holdPositionZ->Click.connect([this] {
      action([this] {
        Settings next = m_settings;
        next.holdPositionZ = m_holdPositionZ->isSelected();
        apply(std::move(next));
      });
    });
    const auto applyTiming = [this] {
      Settings next = m_settings;
      next.start = m_start.integer();
      next.end = m_end.integer();
      next.speed = m_speed.value();
      next.fps = m_fps.integer();
      apply(std::move(next));
    };
    button(panel, MODEL_TEXT(apply_timing), applyTiming);
    for (const auto* f : { &m_start, &m_end, &m_speed, &m_fps })
      bindEnter(*f, applyTiming);
    button(panel, MODEL_TEXT(turntable), [this] {
      Settings next = m_settings;
      next.turntable = !next.turntable;
      if (next.turntable) {
        next.clip = -1;
        next.start = 0;
        next.end = 1000;
        next.speed = 1;
      }
      m_time = 0;
      apply(std::move(next));
      setStatus(m_settings.turntable ? MODEL_TEXT(turntable_on) : MODEL_TEXT(turntable_off));
    });

    buildTweaks(section(tab, MODEL_TEXT(tweaks_section), "tweaks"));

    auto& playback = section(tab, MODEL_TEXT(playback_section), "playback");
    auto& play = row(playback);
    m_play = button(play, MODEL_TEXT(play), [this] {
      m_playing = !m_playing;
      if (m_playing && m_time >= duration(m_settings))
        m_time = 0;
      m_lastPlay = Clock::now();
      refreshTime();
      requestPreview();
    });
    m_play->setExpansive(true);
    // Time scrubber on its own row, in ms, with a typed value.
    m_scrub = new easymetric::ValueSlider(MODEL_TEXT(time_ms), 0, 1000, 0, 0);
    playback.addChild(m_scrub);
    m_scrub->Change.connect([this] {
      m_playing = false;
      m_time = m_scrub->getValue();
      refreshTime();
      requestPreview();
    });

    m_sequence = new ui::Label("");
    playback.addChild(m_sequence);
    auto& keysBox = section(tab, MODEL_TEXT(keys_section), "keys");
    m_tracks = combo(
      keysBox,
      { MODEL_TEXT(position_keys), MODEL_TEXT(rotation_keys), MODEL_TEXT(scale_keys) });
    m_tracks->Change.connect([this] { refreshKeys(); });
    m_keys = combo(keysBox, {});
    m_keys->Change.connect([this] {
      if (m_refreshing)
        return;
      const int index = m_keys->getSelectedItemIndex();
      if (index < 0 || index >= int(track().size()))
        return;
      const auto& key = track()[index];
      m_playing = false;
      m_time = std::min(key.time, duration(m_settings));
      setVector(m_keyValues, key.value);
      refreshTime();
      requestPreview();
    });
    m_keyValues = vectorFields(keysBox, MODEL_TEXT(key_value), -10000, 10000);
    button(keysBox, MODEL_TEXT(set_key), [this] { changeKey(KeyAction::Set); });
    auto& keys = row(keysBox);
    button(keys, MODEL_TEXT(move_key), [this] { changeKey(KeyAction::Move); });
    button(keys, MODEL_TEXT(delete_key), [this] { changeKey(KeyAction::Remove); });
  }

  // Mixamo-style sliders over the active clip (2026-12-08). A drag previews;
  // the project is written once, on release or a typed value.
  void buildTweaks(ui::Box& panel)
  {
    struct Spec {
      easymetric::ValueSlider** widget;
      Text name;
      int min, max, value;
      float Settings::* field;
      float scale;
    };
    m_tweakNote = new ui::Label(MODEL_TEXT(tweaks_need_rig));
    panel.addChild(m_tweakNote);
    const Spec specs[] = {
      { &m_posture,   MODEL_TEXT(posture),   -100, 100, 0,   &Settings::posture,  1     },
      { &m_guard,     MODEL_TEXT(guard),     -100, 100, 0,   &Settings::guard,    1     },
      { &m_activity,  MODEL_TEXT(activity),  0,    200, 100, &Settings::activity, 1     },
      { &m_overdrive, MODEL_TEXT(overdrive), 25,   400, 100, &Settings::speed,    0.01f },
      { &m_armSpace,  MODEL_TEXT(arm_space), -100, 100, 0,   &Settings::armSpace, 1     },
      { &m_stance,    MODEL_TEXT(stance),    -100, 100, 0,   &Settings::stance,   1     },
    };
    for (const auto& spec : specs) {
      auto* slider =
        new easymetric::ValueSlider(spec.name, spec.min, spec.max, spec.value, spec.value);
      *spec.widget = slider;
      panel.addChild(slider);
      slider->Change.connect([this, slider, field = spec.field, scale = spec.scale] {
        m_settings.*field = float(slider->getValue()) * scale;
        requestPreview();
      });
      // apply() rather than commit(): Overdrive changes the clip duration,
      // which the timing fields and the scrubber show.
      slider->Commit.connect([this] { action([this] { apply(Settings(m_settings)); }); });
    }
    button(panel, MODEL_TEXT(reset_tweaks), [this] {
      Settings next = m_settings;
      next.posture = next.guard = next.armSpace = next.stance = 0;
      next.activity = 100;
      next.speed = 1;
      apply(std::move(next));
      setStatus(MODEL_TEXT(tweaks_reset));
    });
  }

  void buildOutput(ui::Box& panel)
  {
    auto& resolution = row(panel);
    label(resolution, MODEL_TEXT(output_size));
    m_preset = combo(resolution,
                     { MODEL_TEXT(size16),
                       MODEL_TEXT(size32),
                       MODEL_TEXT(size64),
                       MODEL_TEXT(size128),
                       MODEL_TEXT(size256),
                       MODEL_TEXT(custom) });
    m_preset->Change.connect([this] {
      action([this] {
        if (m_refreshing)
          return;
        const int selected = m_preset->getSelectedItemIndex();
        if (selected >= 0 && selected < 5) {
          Settings next = m_settings;
          next.width = next.height = 16 << selected;
          apply(std::move(next));
        }
      });
    });
    auto& custom = row(panel);
    m_width = number(custom, MODEL_TEXT(width), kMinSize, kMaxSize);
    m_height = number(custom, MODEL_TEXT(height), kMinSize, kMaxSize);
    const auto applySize = [this] {
      Settings next = m_settings;
      next.width = m_width.integer();
      next.height = m_height.integer();
      apply(std::move(next));
    };
    button(custom, MODEL_TEXT(apply), applySize);
    bindEnter(m_width, applySize);
    bindEnter(m_height, applySize);
    auto& seqRow = row(panel);
    m_exportFrames = number(seqRow, MODEL_TEXT(export_frames), 0, 256);
    const auto applyFrames = [this] {
      Settings next = m_settings;
      next.exportFrames = m_exportFrames.integer();
      apply(std::move(next));
    };
    button(seqRow, MODEL_TEXT(apply), applyFrames);
    bindEnter(m_exportFrames, applyFrames);
    m_fitSequenceOnBake = check(panel, MODEL_TEXT(fit_sequence_on_bake));
    m_fitSequenceOnBake->Click.connect([this] {
      action([this] {
        Settings next = m_settings;
        next.fitSequenceOnBake = m_fitSequenceOnBake->isSelected();
        apply(std::move(next));
      });
    });
    auto& outlineMain = row(panel);
    m_outlineEnabled = check(outlineMain, MODEL_TEXT(outline));
    ColorButtonOptions outlineColorOpts;
    outlineColorOpts.canPinSelector = false;
    m_outlineColor =
      new ColorButton(app::Color::fromRgb(0, 0, 0, 255), IMAGE_RGB, outlineColorOpts);
    outlineMain.addChild(m_outlineColor);
    auto& outlineWidthRow = row(panel);
    m_outlineWidth = number(outlineWidthRow,
                            MODEL_TEXT(outline_width),
                            float(kMinOutlineWidth),
                            float(kMaxOutlineWidth));
    const auto applyOutlineWidth = [this] {
      Settings next = m_settings;
      next.outlineWidth = m_outlineWidth.integer();
      next.outlineEnabled = true;
      apply(std::move(next));
    };
    button(outlineWidthRow, MODEL_TEXT(apply), applyOutlineWidth);
    bindEnter(m_outlineWidth, applyOutlineWidth);
    m_outlineEnabled->Click.connect([this] {
      action([this] {
        Settings next = m_settings;
        next.outlineEnabled = m_outlineEnabled->isSelected();
        if (next.outlineEnabled)
          next.outlineWidth = m_outlineWidth.integer();
        apply(std::move(next));
      });
    });
    m_outlineColor->Change.connect([this](const app::Color& color) {
      if (m_refreshing || !m_model)
        return;
      m_settings.outlineColor = { uint8_t(color.getRed()),
                                  uint8_t(color.getGreen()),
                                  uint8_t(color.getBlue()),
                                  uint8_t(color.getAlpha()) };
      requestPreview();
      if (!m_outlineColor->isPopupVisible() && !m_outlineColor->hasCapture())
        action([this] { commit(); });
    });
    m_outlineMode = combo(panel, { MODEL_TEXT(outline_combine), MODEL_TEXT(outline_new_layer) });
    m_outlineMode->Change.connect([this] {
      if (m_refreshing)
        return;
      action([this] {
        Settings next = m_settings;
        next.outlineSeparateLayer = m_outlineMode->getSelectedItemIndex() == 1;
        apply(std::move(next));
      });
    });
    m_destination = combo(panel, { MODEL_TEXT(new_sprite), MODEL_TEXT(active_sprite) });
  }

  void setStatus(const Text& status)
  {
    m_status->setText(status);
    m_sidebar->layout();
  }

  void syncProject(bool force = false)
  {
    auto& docSprite = sprite();
    if (!force && m_seenVersion == docSprite.version())
      return;
    m_seenVersion = docSprite.version();
    try {
      const auto* asset = embeddedModel(docSprite);
      const auto id = asset ? std::optional(assetId(*asset)) : std::nullopt;
      const auto serialized = savedSettings(docSprite);
      if (!force && id == m_assetId && serialized == m_serialized)
        return;
      if (id != m_assetId || (asset && !m_model)) {
        m_model = asset ? std::make_shared<Model>(decodeAsset(*asset)) : nullptr;
        m_name = asset ? assetName(*asset) : "";
        m_source = asset ? assetSource(*asset) : "";
        m_blend = {};
        m_assetId = id;
        m_time = 0;
        m_playing = false;
        m_preview->clear();
      }
      m_settings = asset ? decodeSettings(serialized) : Settings{};
      if (m_model)
        m_model->validate(m_settings);
      m_serialized = serialized;
      refresh();
      requestPreview();
    }
    catch (const std::exception& ex) {
      m_model.reset();
      m_assetId.reset();
      m_settings = Settings{};
      m_preview->clear();
      refresh();
      requestPreview();
      setStatus(localizedError(ex));
    }
  }

  void commit()
  {
    if (!m_model)
      return;
    m_model->validate(m_settings);
    const auto serialized = encodeSettings(m_settings);
    if (serialized == m_serialized)
      return;
    auto* document = m_view.document();
    Tx tx(Tx::LockDoc, document->context(), document, MODEL_TEXT(edit_setup));
    setProjectSettings(tx, sprite(), serialized);
    tx.commit();
    m_serialized = serialized;
    m_seenVersion = sprite().version();
    document->notifyGeneralUpdate();
  }

  void apply(Settings next)
  {
    if (!m_model)
      return;
    m_model->validate(next);
    const auto previous = m_settings;
    m_settings = std::move(next);
    try {
      commit();
    }
    catch (...) {
      m_settings = previous;
      refresh();
      requestPreview();
      throw;
    }
    refresh();
    requestPreview();
  }

  void importModel()
  {
    base::paths selection;
    if (!show_file_selector(MODEL_TEXT(import),
                            "",
                            { "glb", "blend" },
                            FileSelectorType::Open,
                            selection) ||
        selection.empty())
      return;

    const auto path = selection.front();
    if (base::has_file_extension(path, { "blend" })) {
      importBlendFile(path, false);
      return;
    }
    const auto name = base::get_file_name(path);
    if (!base::has_file_extension(path, { "glb" }))
      throw std::runtime_error(MODEL_TEXT(glb_only));
    std::shared_ptr<Model> next;
    Settings settings;
    doc::UserData::Properties encoded;
    const auto tooLarge = MODEL_TEXT(model_too_large);
    const auto readFailed = MODEL_TEXT(read_failed);
    WorkJob import(MODEL_TEXT(import_job), [&](const Canceled& canceled, const auto& progress) {
      auto bytes = readFile(path, kMaxGlbBytes, tooLarge, readFailed, canceled);
      if (canceled())
        return;
      progress(0.25);
      next = std::make_shared<Model>(std::move(bytes), canceled);
      next->fit(settings, false, canceled);
      progress(0.75);
      if (!canceled())
        encoded = encodeAsset(name, *next);
      progress(1);
    });
    try {
      if (!import.run())
        return;
    }
    catch (const std::exception& ex) {
      throw std::runtime_error(Strings::easymetric_model_import_failed(name, localizedError(ex)));
    }
    m_blend = {};
    m_source.clear();
    showImported(std::move(next), std::move(encoded), std::move(settings), name);
  }

  void showImported(std::shared_ptr<Model> next,
                    doc::UserData::Properties encoded,
                    Settings settings,
                    const std::string& name)
  {
    m_name = name;
    m_preview->clear();
    replaceModel(std::move(next), std::move(encoded), std::move(settings), MODEL_TEXT(import_job));
    setStatus(m_model->warnings().empty() ? MODEL_TEXT(imported) : MODEL_TEXT(imported_warnings));
  }

  // Asks where Blender is. Returns the program, or empty if canceled.
  std::string chooseBlender()
  {
    auto& pref = Preferences::instance().easymetric.blenderPath;
    base::paths selection;
#ifdef _WIN32
    const base::paths extensions{ "exe" };
#elif defined(__APPLE__)
    const base::paths extensions{ "app" };
#else
    const base::paths extensions;
#endif
    if (!show_file_selector(MODEL_TEXT(blend_locate),
                            findBlender(pref()),
                            extensions,
                            FileSelectorType::Open,
                            selection) ||
        selection.empty())
      return {};
    const auto program = blenderProgram(selection.front());
    if (program.empty())
      throw std::runtime_error(MODEL_TEXT(blend_not_blender));
    pref(program);
    setStatus(Strings::easymetric_model_blend_using(program));
    return program;
  }

  // Blender plays every animation of the file (cloth included) in the
  // background; the result is embedded like any other GLB. `reload` keeps the
  // camera, lights and output settings.
  void importBlendFile(const std::string& path, bool reload)
  {
    const auto name = base::get_file_name(path);
    if (!base::is_file(path))
      throw std::runtime_error(Strings::easymetric_model_blend_missing(path));
    auto program = findBlender(Preferences::instance().easymetric.blenderPath());
    if (program.empty()) {
      if (ui::Alert::show(MODEL_TEXT(blend_not_found)) != 1)
        return;
      program = chooseBlender();
      if (program.empty())
        return;
    }
    ResourceFinder rf;
    rf.includeDataDir("easymetric/blender_import.py");
    if (!rf.findFirst())
      throw std::runtime_error(MODEL_TEXT(blend_script_missing));
    const auto script = rf.filename();

    const std::string oldClip = reload && m_settings.clip >= 0 ?
                                  m_model->clips()[m_settings.clip].name :
                                  std::string();
    const int oldDuration = reload && m_settings.clip >= 0 ?
                              m_model->clips()[m_settings.clip].duration :
                              0;
    std::shared_ptr<Model> next;
    Settings settings = reload ? m_settings : Settings{};
    doc::UserData::Properties encoded;
    BlendReport report;
    WorkJob import(MODEL_TEXT(blend_job), [&](const Canceled& canceled, const auto& progress) {
      auto bytes = importBlend(
        program, script, path, report, [&](double v) { progress(v * 0.9); }, canceled);
      if (canceled())
        return;
      next = std::make_shared<Model>(std::move(bytes), canceled);
      progress(0.95);
      const auto& clips = next->clips();
      int clip = reload && oldClip.empty() ? -1 : (clips.empty() ? -1 : 0);
      bool sameClip = false;
      for (std::size_t i = 0; i < clips.size() && !oldClip.empty(); ++i)
        if (clips[i].name == oldClip) {
          clip = int(i);
          sameClip = true;
          break;
        }
      settings.clip = clip;
      if (clip >= 0) {
        // A trimmed range stays; one that covered the whole clip still does.
        if (!sameClip || settings.end >= oldDuration || settings.end > clips[clip].duration)
          settings.end = clips[clip].duration;
        if (!sameClip || settings.start >= settings.end)
          settings.start = 0;
      }
      if (!reload)
        next->fit(settings, clip >= 0, canceled);
      if (!canceled())
        encoded = encodeAsset(name, *next, path);
      progress(1);
    });
    try {
      if (!import.run())
        return;
    }
    catch (const std::exception& ex) {
      throw std::runtime_error(Strings::easymetric_model_import_failed(name, localizedError(ex)));
    }
    const auto count = next->clips().size();
    m_blend = std::move(report);
    m_source = path;
    showImported(std::move(next), std::move(encoded), std::move(settings), name);
    setStatus(Strings::easymetric_model_blend_imported(count));
  }

  void reloadBlend()
  {
    if (m_model && !m_source.empty()) {
      commit();
      importBlendFile(m_source, true);
    }
  }

  static std::vector<uint8_t> readFile(const std::string& path,
                                       std::size_t limit,
                                       const Text& tooLarge,
                                       const Text& readFailed,
                                       const Canceled& canceled)
  {
    auto file = base::open_file_with_exception(path, "rb");
    std::array<uint8_t, 64 * 1024> buffer;
    std::vector<uint8_t> bytes;
    for (;;) {
      if (canceled())
        return {};
      const auto count = std::fread(buffer.data(), 1, buffer.size(), file.get());
      if (count > limit - bytes.size())
        throw std::runtime_error(tooLarge);
      bytes.insert(bytes.end(), buffer.data(), buffer.data() + count);
      if (count < buffer.size()) {
        if (std::ferror(file.get()))
          throw std::runtime_error(readFailed);
        break;
      }
    }
    return bytes;
  }

  // Swaps in an edited GLB and the settings that go with it as one undo step.
  void replaceModel(std::shared_ptr<Model> next,
                    doc::UserData::Properties encoded,
                    Settings settings,
                    const Text& label)
  {
    next->validate(settings);
    const auto newId = assetId(encoded);
    const auto serialized = encodeSettings(settings);
    auto* document = m_view.document();
    Tx tx(Tx::LockDoc, document->context(), document, label);
    setProjectAsset(tx, sprite(), std::move(encoded));
    setProjectSettings(tx, sprite(), serialized);
    tx.commit();
    m_assetId = newId;
    m_model = std::move(next);
    m_settings = std::move(settings);
    m_serialized = serialized;
    m_time = 0;
    m_playing = false;
    m_seenVersion = sprite().version();
    refresh();
    requestPreview();
    document->notifyGeneralUpdate();
  }

  // Retargets a Mixamo (or other humanoid) FBX motion onto the model and
  // adds it as a clip, then selects it.
  void importAnimation()
  {
    if (!m_model)
      return;
    base::paths selection;
    if (!show_file_selector(MODEL_TEXT(import_animation),
                            "",
                            { "fbx" },
                            FileSelectorType::Open,
                            selection) ||
        selection.empty())
      return;
    const auto path = selection.front();
    const auto fileName = base::get_file_name(path);
    if (!base::has_file_extension(path, { "fbx" }))
      throw std::runtime_error(MODEL_TEXT(fbx_only));

    const auto current = m_model;
    const auto modelName = m_name;
    const auto source = m_source;
    const auto clipName = uniqueClipName(*current, base::get_file_title(path));
    const auto tooLarge = MODEL_TEXT(fbx_too_large);
    const auto readFailed = MODEL_TEXT(fbx_read_failed);
    std::shared_ptr<Model> next;
    doc::UserData::Properties encoded;
    RetargetReport report;
    WorkJob job(MODEL_TEXT(import_animation_job),
                [&](const Canceled& canceled, const auto& progress) {
                  const auto bytes = readFile(path, kMaxFbxBytes, tooLarge, readFailed, canceled);
                  if (canceled())
                    return;
                  progress(0.1);
                  const auto motion = readFbxMotion(bytes, canceled);
                  progress(0.5);
                  auto glb = addRetargetedClip(current->bytes(), motion, clipName, &report, canceled);
                  progress(0.7);
                  next = std::make_shared<Model>(std::move(glb), canceled);
                  progress(0.9);
                  if (!canceled())
                    encoded = encodeAsset(modelName, *next, source);
                  progress(1);
                });
    try {
      if (!job.run())
        return;
    }
    catch (const std::exception& ex) {
      throw std::runtime_error(
        Strings::easymetric_model_import_animation_failed(fileName, localizedError(ex)));
    }
    Settings settings = m_settings;
    const auto& clips = next->clips();
    settings.clip = -1;
    for (std::size_t i = 0; i < clips.size(); ++i)
      if (clips[i].name == clipName)
        settings.clip = int(i);
    if (settings.clip < 0)
      throw ModelIssue("easymetric_model.issue_the_glb_could_not_be_updated");
    settings.start = 0;
    settings.end = clips[settings.clip].duration;
    settings.turntable = false;
    replaceModel(std::move(next), std::move(encoded), std::move(settings),
                 MODEL_TEXT(import_animation_job));
    setStatus(
      Strings::easymetric_model_animation_added(clipName, report.matched, report.targetJoints));
  }

  void removeClip()
  {
    if (!m_model || m_settings.clip < 0 || m_settings.clip >= int(m_model->clips().size()))
      return;
    const auto clip = m_model->clips()[m_settings.clip];
    if (ui::Alert::show(Strings::easymetric_model_remove_clip_confirm(clip.name)) != 1)
      return;
    const auto current = m_model;
    const auto modelName = m_name;
    const auto source = m_source;
    std::shared_ptr<Model> next;
    doc::UserData::Properties encoded;
    WorkJob job(MODEL_TEXT(remove_clip_job), [&](const Canceled& canceled, const auto& progress) {
      next = std::make_shared<Model>(removeAnimation(current->bytes(), clip.animation), canceled);
      progress(0.8);
      if (!canceled())
        encoded = encodeAsset(modelName, *next, source);
      progress(1);
    });
    if (!job.run())
      return;
    Settings settings = m_settings;
    settings.clip = -1;
    settings.start = 0;
    settings.end = 1000;
    replaceModel(std::move(next), std::move(encoded), std::move(settings), MODEL_TEXT(remove_clip));
    setStatus(Strings::easymetric_model_clip_removed(clip.name));
  }

  std::string configDir() const
  {
    ResourceFinder rf(false);
    rf.includeUserDir("easymetric/configs");
    const std::string dir = rf.defaultFilename();
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(dir), ec);
    return dir;
  }

  void saveConfig()
  {
    if (!m_model)
      return;
    const std::string stem = m_name.empty() ? "model" : base::get_file_title(m_name);
    const std::string initial = base::join_path(configDir(), stem + ".json");
    base::paths selection;
    if (!show_file_selector(MODEL_TEXT(save_config),
                            initial,
                            { "json" },
                            FileSelectorType::Save,
                            selection) ||
        selection.empty())
      return;
    std::string path = selection.front();
    if (!base::has_file_extension(path, { "json" }))
      path += ".json";
    const std::string text = encodeConfig(m_settings);
    auto file = base::open_file_with_exception(path, "wb");
    if (std::fwrite(text.data(), 1, text.size(), file.get()) != text.size() ||
        std::fflush(file.get()) != 0)
      throw std::runtime_error(MODEL_TEXT(config_write_failed));
    setStatus(MODEL_TEXT(config_saved));
  }

  void loadConfig()
  {
    if (!m_model)
      return;
    const std::string initial = base::join_path(configDir(), "");
    base::paths selection;
    if (!show_file_selector(MODEL_TEXT(load_config),
                            initial,
                            { "json" },
                            FileSelectorType::Open,
                            selection) ||
        selection.empty())
      return;
    const std::string path = selection.front();
    auto file = base::open_file_with_exception(path, "rb");
    std::array<char, 4096> buf;
    std::string contents;
    for (;;) {
      const std::size_t n = std::fread(buf.data(), 1, buf.size(), file.get());
      if (contents.size() + n > 64 * 1024)
        throw ModelIssue("easymetric_model.issue_the_saved_easymetric_model_or_settings_are_unr");
      contents.append(buf.data(), n);
      if (n < buf.size()) {
        if (std::ferror(file.get()))
          throw std::runtime_error(MODEL_TEXT(read_failed));
        break;
      }
    }
    apply(applyConfig(m_settings, contents));
    setStatus(MODEL_TEXT(config_loaded));
  }

  void copyConfig()
  {
    if (!m_model)
      return;
    if (auto* clipboard = Clipboard::instance())
      clipboard->setClipboardText(encodeConfig(m_settings));
    setStatus(MODEL_TEXT(config_copied));
  }

  void pasteConfig()
  {
    if (!m_model)
      return;
    std::string text;
    auto* clipboard = Clipboard::instance();
    if (!clipboard || !clipboard->getClipboardText(text) || text.empty())
      throw std::runtime_error(MODEL_TEXT(config_clipboard_empty));
    apply(applyConfig(m_settings, text));
    setStatus(MODEL_TEXT(config_pasted));
  }

  void refreshCamera()
  {
    m_yaw->setValue(int(std::round(std::remainder(m_settings.yaw - m_settings.heading, 360.0f))));
    m_pitch->setValue(int(std::round(m_settings.pitch)));
    m_heading->setText(
      Strings::Format("easymetric_model.heading", fmt::format("{:.1f}", m_settings.heading)));
    m_framing.set(m_settings.framing);
  }

  void refresh()
  {
    base::ScopedValue guard(m_refreshing, true);
    m_tools->setVisible(bool(m_model));
    m_output->setVisible(bool(m_model));
    m_footer->setVisible(bool(m_model));
    m_sidebar->layout();
    m_assetLabel->setText(m_model ? m_name : MODEL_TEXT(no_model));
    m_reload->setVisible(m_model && !m_source.empty());
    if (!m_model) {
      m_scroll->updateView();
      return;
    }
    setVector(m_orientation, m_settings.orientation);
    m_modelScale.set(m_settings.modelScale);
    m_basePivot->setSelected(m_settings.basePivot);
    refreshCamera();

    m_lights->deleteAllItems();
    for (std::size_t i = 0; i < m_settings.lights.size(); ++i) {
      const auto& light = m_settings.lights[i];
      const auto type = light.point ? MODEL_TEXT(point_light) : MODEL_TEXT(directional_light);
      m_lights->addItem(Strings::easymetric_model_light_number(i + 1, type));
    }
    m_lightIndex = m_settings.lights.empty() ?
                     -1 :
                     std::clamp(m_lightIndex, 0, int(m_settings.lights.size()) - 1);
    m_lights->setSelectedItemIndex(m_lightIndex);
    if (m_lightIndex < 0)
      m_lights->getEntryWidget()->setText("");
    if (m_panels[1]->isVisible())
      m_marker = m_lightIndex;
    refreshLight();
    m_ambient.set(m_settings.ambient);
    m_shadowStrength.set(m_settings.shadowStrength);
    m_groundShadow->setSelected(m_settings.groundShadow);
    m_shadesEnabled->setSelected(m_settings.shadesEnabled);
    m_shades.set(float(m_settings.shades));

    m_clips->deleteAllItems();
    m_clips->addItem(MODEL_TEXT(rest_pose));
    for (const auto& clip : m_model->clips())
      m_clips->addItem(clip.name);
    m_clips->setSelectedItemIndex(m_settings.clip + 1);
    m_start.set(float(m_settings.start));
    m_end.set(float(m_settings.end));
    m_speed.set(m_settings.speed);
    m_fps.set(float(m_settings.fps));
    m_loop->setSelected(m_settings.loop);
    m_holdPositionX->setSelected(m_settings.holdPositionX);
    m_holdPositionY->setSelected(m_settings.holdPositionY);
    m_holdPositionZ->setSelected(m_settings.holdPositionZ);
    m_removeClip->setEnabled(m_settings.clip >= 0);
    m_posture->setValue(int(std::round(m_settings.posture)));
    m_guard->setValue(int(std::round(m_settings.guard)));
    m_activity->setValue(int(std::round(m_settings.activity)));
    m_overdrive->setValue(int(std::round(m_settings.speed * 100)));
    m_armSpace->setValue(int(std::round(m_settings.armSpace)));
    m_stance->setValue(int(std::round(m_settings.stance)));
    const bool humanoid = m_model->humanoid();
    for (auto* slider : { m_posture, m_guard, m_armSpace, m_stance })
      slider->setEnabled(humanoid);
    m_tweakNote->setVisible(!humanoid);
    refreshTime();
    refreshKeys();
    m_width.set(float(m_settings.width));
    m_height.set(float(m_settings.height));
    m_exportFrames.set(float(m_settings.exportFrames));
    m_fitSequenceOnBake->setSelected(m_settings.fitSequenceOnBake);
    m_outlineEnabled->setSelected(m_settings.outlineEnabled);
    m_outlineColor->setColor(app::Color::fromRgb(m_settings.outlineColor[0],
                                                 m_settings.outlineColor[1],
                                                 m_settings.outlineColor[2],
                                                 m_settings.outlineColor[3]));
    m_outlineWidth.set(float(m_settings.outlineWidth));
    m_outlineMode->setSelectedItemIndex(m_settings.outlineSeparateLayer ? 1 : 0);
    int preset = 5;
    for (int i = 0; i < 5; ++i)
      if (m_settings.width == (16 << i) && m_settings.height == m_settings.width)
        preset = i;
    m_preset->setSelectedItemIndex(preset);
    m_tools->layout();
    m_scroll->updateView();
  }

  void refreshLight()
  {
    m_lightControls->setVisible(m_lightIndex >= 0);
    if (m_lightIndex >= 0) {
      const auto& light = m_settings.lights[m_lightIndex];
      m_lightEnabled->setSelected(light.enabled);
      m_lightIntensity.set(light.intensity);
      const auto channel = [](float x) {
        x = std::clamp(x, 0.0f, 1.0f);
        return std::round(255 *
                          (x <= 0.0031308f ? 12.92f * x : 1.055f * std::pow(x, 1 / 2.4f) - 0.055f));
      };
      setVector(m_lightColor,
                { channel(light.color.x), channel(light.color.y), channel(light.color.z) });
      m_pointControls->setVisible(light.point);
      m_directionControls->setVisible(!light.point);
      setVector(m_lightPosition, light.position);
      m_lightRange.set(light.range);
      m_lightAzimuth.set(light.azimuth);
      m_lightElevation.set(light.elevation);
    }
    m_preview->invalidate();
    m_tools->layout();
    m_scroll->updateView();
  }

  void refreshTime()
  {
    const int total = duration(m_settings);
    m_time = std::clamp(m_time, 0.0, double(total));
    m_scrub->setRange(0, total);
    m_scrub->setValue(int(m_time));
    m_play->setText(m_playing ? MODEL_TEXT(pause) : MODEL_TEXT(play));
    const int count =
      m_settings.exportFrames > 0 ?
        m_settings.exportFrames :
        int(std::max(1.0, std::ceil(total * double(m_settings.fps) / 1000)));
    m_sequence->setText(Strings::easymetric_model_sequence_info(int(m_time), total, count));
  }

  std::vector<MotionKey>& track(Settings& settings) const
  {
    switch (m_tracks->getSelectedItemIndex()) {
      case 1:  return settings.rotation;
      case 2:  return settings.scale;
      default: return settings.position;
    }
  }

  const std::vector<MotionKey>& track() { return track(m_settings); }

  void refreshKeys()
  {
    base::ScopedValue guard(m_refreshing, true);
    const auto& keys = track();
    const auto selected = m_keys->getSelectedItemIndex();
    m_keys->deleteAllItems();
    for (const auto& key : keys)
      m_keys->addItem(Strings::easymetric_model_key_time(key.time));
    if (keys.empty()) {
      m_keys->getEntryWidget()->setText("");
      setVector(m_keyValues, m_tracks->getSelectedItemIndex() == 2 ? Vec3{ 1, 0, 0 } : Vec3{});
    }
    else {
      const int index = std::clamp(selected, 0, int(keys.size()) - 1);
      m_keys->setSelectedItemIndex(index);
      setVector(m_keyValues, keys[index].value);
    }
  }

  enum class KeyAction { Set, Move, Remove };

  void changeKey(KeyAction operation)
  {
    Settings next = m_settings;
    auto& keys = track(next);
    const int time = int(std::round(m_time));
    const int selected = m_keys->getSelectedItemIndex();
    Vec3 value;
    if (operation == KeyAction::Set) {
      value = vector(m_keyValues);
      if (m_tracks->getSelectedItemIndex() == 2)
        value.y = value.z = 0;
    }
    else {
      if (selected < 0 || selected >= int(keys.size()))
        return;
      value = keys[selected].value;
      keys.erase(keys.begin() + selected);
    }
    int newIndex = -1;
    if (operation != KeyAction::Remove) {
      const auto at = std::lower_bound(keys.begin(),
                                       keys.end(),
                                       time,
                                       [](const MotionKey& key, int t) { return key.time < t; });
      newIndex = int(at - keys.begin());
      if (at != keys.end() && at->time == time) {
        if (operation == KeyAction::Move)
          throw std::runtime_error(MODEL_TEXT(key_exists));
        at->value = value;
      }
      else
        keys.insert(at, { time, value });
    }
    apply(std::move(next));
    if (newIndex >= 0) {
      base::ScopedValue guard(m_refreshing, true);
      m_keys->setSelectedItemIndex(newIndex);
      setVector(m_keyValues, value);
    }
  }

  void addLight(bool point)
  {
    if (m_settings.lights.size() >= 4)
      throw std::runtime_error(MODEL_TEXT(light_limit));
    Settings next = m_settings;
    Light light;
    light.point = point;
    if (point) {
      light.position = next.target;
      light.position.x += 0.25f;
      light.position.y += 0.25f;
      light.position.z += 0.5f;
    }
    next.lights.push_back(light);
    m_lightIndex = int(next.lights.size()) - 1;
    apply(std::move(next));
  }

  void fitScene(bool sequence)
  {
    if (!m_model)
      return;
    const auto model = m_model;
    Settings next = m_settings;
    if (sequence) {
      WorkJob job(MODEL_TEXT(fit_sequence), [&](const Canceled& canceled, const auto& progress) {
        model->fit(next, true, canceled);
        progress(1);
      });
      if (!job.run())
        return;
    }
    else
      model->fit(next, false);
    apply(std::move(next));
  }

  void renderOutput(bool sequence)
  {
    if (!m_model)
      return;
    m_playing = false;
    {
      Settings edited = m_settings;
      edited.width = m_width.integer();
      edited.height = m_height.integer();
      edited.exportFrames = m_exportFrames.integer();
      edited.shades = m_shades.integer();
      edited.outlineWidth = m_outlineWidth.integer();
      if (edited.width != m_settings.width || edited.height != m_settings.height ||
          edited.exportFrames != m_settings.exportFrames || edited.shades != m_settings.shades ||
          edited.outlineWidth != m_settings.outlineWidth)
        apply(std::move(edited));
    }
    refreshTime();
    commit();
    const auto model = m_model;
    Settings setup = m_settings;
    const bool append = m_destination->getSelectedItemIndex() == 1;
    if (append && (sprite().pixelFormat() != IMAGE_RGB || sprite().width() != setup.width ||
                   sprite().height() != setup.height))
      throw std::runtime_error(MODEL_TEXT(destination_size));

    const auto frames = sequence ? samples(setup) :
                                   std::vector<Sample>{
                                     { m_time, 0 }
    };
    if (append && sequence && std::size_t(int(sprite().totalFrames())) + frames.size() > 65535)
      throw std::runtime_error(MODEL_TEXT(frame_limit));

    const bool separateOutline = setup.outlineEnabled && setup.outlineSeparateLayer;
    std::vector<BakedFrame> baked;
    WorkJob job(sequence ? MODEL_TEXT(bake_sequence) : MODEL_TEXT(render_pose),
                [&](const Canceled& canceled, const auto& progress) {
                  if (sequence && setup.fitSequenceOnBake)
                    model->fitIfClipped(setup, canceled);
                  for (const auto& frame : frames) {
                    if (canceled())
                      return;
                    auto rendered = model->renderLayers(setup, frame.time, canceled);
                    baked.push_back(
                      { separateOutline ? std::move(rendered.model) : std::move(rendered.combined),
                        separateOutline ? std::move(rendered.outline) : Image{},
                        frame.duration });
                    progress(double(baked.size()) / frames.size());
                  }
                });
    if (!job.run())
      return;

    std::unique_ptr<Doc> newDocument;
    Doc* destination = m_view.document();
    if (!append) {
      auto output = std::make_unique<doc::Sprite>(
        doc::ImageSpec(doc::ColorMode::RGB, setup.width, setup.height));
      copyProject(sprite(), *output);
      newDocument = std::make_unique<Doc>(output.release());
      newDocument->setFilename(base::replace_extension(m_name, "aseprite"));
      destination = newDocument.get();
    }
    auto* destSprite = destination->sprite();
    const auto start = !append  ? doc::frame_t(0) :
                       sequence ? destSprite->totalFrames() :
                                  m_view.primaryEditor()->frame();
    const auto tagName = setup.turntable ? MODEL_TEXT(turntable_name) :
                         setup.clip >= 0 ? model->clips()[setup.clip].name :
                                           MODEL_TEXT(motion_name);
    {
      Tx tx(Tx::LockDoc,
            m_view.document()->context(),
            destination,
            sequence ? MODEL_TEXT(bake_sequence) : MODEL_TEXT(render_pose));
      commitBakedOutput(tx,
                        *destination,
                        baked,
                        start,
                        sequence,
                        separateOutline,
                        MODEL_TEXT(rendered_layer),
                        MODEL_TEXT(outline_layer),
                        tagName);
      tx.commit();
    }
    if (newDocument) {
      newDocument->setContext(m_view.document()->context());
      newDocument.release();
    }
    else {
      destination->notifyGeneralUpdate();
      m_view.primaryEditor()->setFrame(start);
    }
    setStatus(Strings::easymetric_model_baked(baked.size()));
  }

  void requestPreview()
  {
    ++m_generation;
    m_previewPending = bool(m_model);
    m_preview->invalidate();
  }

  void tick()
  {
    if (!isVisible())
      return;
    if (m_scroll)
      m_scroll->followFocus();
    const bool colorPopupOpen =
      m_outlineColor && (m_outlineColor->isPopupVisible() || m_outlineColor->hasCapture());
    if (m_outlinePopupOpen && !colorPopupOpen)
      action([this] { commit(); });
    m_outlinePopupOpen = colorPopupOpen;

    syncProject();
    if (m_playing && m_model) {
      const auto now = Clock::now();
      m_time += std::chrono::duration<double, std::milli>(now - m_lastPlay).count();
      m_lastPlay = now;
      const auto total = duration(m_settings);
      if (m_time >= total) {
        if (m_settings.loop && total > 0)
          m_time = std::fmod(m_time, total);
        else {
          m_time = total;
          m_playing = false;
        }
      }
      refreshTime();
      // Let a frame that is already rendering finish during playback.
      m_previewPending = true;
    }

    if (m_previewFuture.valid()) {
      if (m_previewFuture.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
        return;
      const bool newest = m_previewGeneration == m_generation.load();
      try {
        auto image = m_previewFuture.get();
        if (newest && m_model)
          m_preview->setImage(image);
      }
      catch (const std::exception& ex) {
        if (newest) {
          m_playing = false;
          m_previewPending = false;
          refreshTime();
          setStatus(localizedError(ex));
        }
      }
    }
    if (m_previewPending && m_model) {
      m_previewPending = false;
      const auto generation = m_generation.load();
      m_previewGeneration = generation;
      const auto model = m_model;
      const auto settings = m_settings;
      const double time = m_time;
      m_previewFuture = std::async(std::launch::async, [this, model, settings, time, generation] {
        return model->render(settings, time, [this, generation] {
          return m_generation != generation;
        });
      });
    }
  }

  DocView& m_view;
  ui::Timer m_timer;
  Settings m_settings;
  std::shared_ptr<Model> m_model;
  std::optional<base::Uuid> m_assetId;
  std::string m_name, m_serialized;
  std::string m_source; // The .blend this model came from, if any.
  BlendReport m_blend;  // Of the last Blender import, for the Import Report.
  doc::ObjectVersion m_seenVersion{};
  Preview* m_preview = nullptr;
  easymetric::ScrollPanel* m_scroll = nullptr;
  ui::VBox *m_tools = nullptr, *m_sidebar = nullptr, *m_output = nullptr, *m_footer = nullptr;
  std::array<ui::VBox*, 3> m_panels{};
  ui::Label *m_assetLabel = nullptr, *m_status = nullptr, *m_heading = nullptr,
            *m_sequence = nullptr;
  easymetric::ValueSlider *m_yaw = nullptr, *m_pitch = nullptr, *m_scrub = nullptr;
  easymetric::ValueSlider *m_posture = nullptr, *m_guard = nullptr, *m_activity = nullptr,
                          *m_overdrive = nullptr, *m_armSpace = nullptr, *m_stance = nullptr;
  ui::Label* m_tweakNote = nullptr;
  ui::Button *m_removeClip = nullptr, *m_reload = nullptr;
  ui::CheckBox *m_basePivot = nullptr, *m_groundShadow = nullptr, *m_shadesEnabled = nullptr,
               *m_lightEnabled = nullptr, *m_loop = nullptr, *m_fitSequenceOnBake = nullptr,
               *m_outlineEnabled = nullptr, *m_holdPositionX = nullptr,
               *m_holdPositionY = nullptr, *m_holdPositionZ = nullptr;
  ui::ComboBox *m_lights = nullptr, *m_clips = nullptr, *m_tracks = nullptr, *m_keys = nullptr,
               *m_preset = nullptr, *m_outlineMode = nullptr, *m_destination = nullptr;
  ColorButton* m_outlineColor = nullptr;
  ui::VBox *m_lightControls = nullptr, *m_pointControls = nullptr, *m_directionControls = nullptr;
  ui::Button* m_play = nullptr;
  std::array<Number, 3> m_orientation{}, m_lightPosition{}, m_lightColor{}, m_keyValues{};
  Number m_modelScale{}, m_framing{}, m_ambient{}, m_shadowStrength{}, m_shades{},
    m_lightIntensity{}, m_lightRange{}, m_lightAzimuth{}, m_lightElevation{}, m_start{}, m_end{},
    m_speed{}, m_fps{}, m_width{}, m_height{}, m_exportFrames{}, m_outlineWidth{};
  int m_lightIndex = -1, m_marker = -1;
  bool m_playing = false, m_previewPending = false, m_refreshing = false,
       m_outlinePopupOpen = false;
  double m_time = 0;
  Clock::time_point m_lastPlay;
  std::atomic<unsigned> m_generation{ 0 };
  unsigned m_previewGeneration = 0;
  std::future<Image> m_previewFuture;
};

#undef MODEL_TEXT

} // namespace

ui::Widget* createModelStudio(DocView& view,
                              std::function<void()> surfaces,
                              std::function<void()> close)
{
  return new ModelStudio(view, std::move(surfaces), std::move(close));
}

void prepareModelStudioForExit(ui::Widget* studio)
{
  if (auto* model = dynamic_cast<ModelStudio*>(studio))
    model->prepareForExit();
}

} // namespace app::easymetric
