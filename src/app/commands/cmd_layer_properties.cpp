// Aseprite
// Copyright (C) 2020-2025  Igara Studio S.A.
// Copyright (C) 2001-2018  David Capello
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "app/app.h"
#include "app/cmd/set_layer_blend_mode.h"
#include "app/cmd/set_layer_name.h"
#include "app/cmd/set_layer_opacity.h"
#include "app/cmd/set_layer_tileset.h"
#include "app/cmd/set_tileset_base_index.h"
#include "app/cmd/set_tileset_match_flags.h"
#include "app/cmd/set_tileset_name.h"
#include "app/cmd/set_user_data.h"
#include "app/commands/command.h"
#include "app/console.h"
#include "app/context_access.h"
#include "app/doc.h"
#include "app/doc_event.h"
#include "app/i18n/strings.h"
#include "app/modules/gui.h"
#include "app/tx.h"
#include "app/ui/main_window.h"
#include "app/ui/separator_in_view.h"
#include "app/ui/tileset_selector.h"
#include "app/ui/timeline/timeline.h"
#include "app/ui/user_data_view.h"
#include "app/ui_context.h"
#include "app/util/layer_utils.h"
#include "base/convert_to.h"
#include "base/scoped_value.h"
#include "doc/document.h"
#include "doc/layer.h"
#include "doc/layer_smart_object.h"
#include "doc/layer_tilemap.h"
#include "doc/sprite.h"
#include "doc/tag.h"
#include "doc/tags.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <vector>
#include "ui/int_entry.h"
#include <sstream>
#include "doc/tileset.h"
#include "doc/tilesets.h"
#include "doc/user_data.h"
#include "ui/ui.h"

#include "layer_properties.xml.h"
#include "tileset_selector_window.xml.h"

namespace app {

using namespace ui;

class LayerPropertiesCommand : public Command {
public:
  LayerPropertiesCommand();

protected:
  bool onEnabled(Context* context) override;
  void onExecute(Context* context) override;
};

class LayerPropertiesWindow;
static LayerPropertiesWindow* g_window = nullptr;

class LayerPropertiesWindow : public app::gen::LayerProperties,
                              public ContextObserver,
                              public DocObserver {
public:
  class BlendModeItem : public ListItem {
  public:
    BlendModeItem(const std::string& name, const doc::BlendMode mode) : ListItem(name), m_mode(mode)
    {
    }
    doc::BlendMode mode() const { return m_mode; }

  private:
    doc::BlendMode m_mode;
  };

  LayerPropertiesWindow()
    : m_timer(250, this)
    , m_userDataView(Preferences::instance().layers.userDataVisibility)
  {
    name()->setMinSize(gfx::Size(128, 0));
    name()->setExpansive(true);

    mode()->addItem(new BlendModeItem(Strings::layer_properties_normal(), doc::BlendMode::NORMAL));
    mode()->addItem(new SeparatorInView);
    mode()->addItem(new BlendModeItem(Strings::layer_properties_darken(), doc::BlendMode::DARKEN));
    mode()->addItem(
      new BlendModeItem(Strings::layer_properties_multiply(), doc::BlendMode::MULTIPLY));
    mode()->addItem(
      new BlendModeItem(Strings::layer_properties_color_burn(), doc::BlendMode::COLOR_BURN));
    mode()->addItem(new SeparatorInView);
    mode()->addItem(
      new BlendModeItem(Strings::layer_properties_lighten(), doc::BlendMode::LIGHTEN));
    mode()->addItem(new BlendModeItem(Strings::layer_properties_screen(), doc::BlendMode::SCREEN));
    mode()->addItem(
      new BlendModeItem(Strings::layer_properties_color_dodge(), doc::BlendMode::COLOR_DODGE));
    mode()->addItem(
      new BlendModeItem(Strings::layer_properties_addition(), doc::BlendMode::ADDITION));
    mode()->addItem(new SeparatorInView);
    mode()->addItem(
      new BlendModeItem(Strings::layer_properties_overlay(), doc::BlendMode::OVERLAY));
    mode()->addItem(
      new BlendModeItem(Strings::layer_properties_soft_light(), doc::BlendMode::SOFT_LIGHT));
    mode()->addItem(
      new BlendModeItem(Strings::layer_properties_hard_light(), doc::BlendMode::HARD_LIGHT));
    mode()->addItem(new SeparatorInView);
    mode()->addItem(
      new BlendModeItem(Strings::layer_properties_difference(), doc::BlendMode::DIFFERENCE));
    mode()->addItem(
      new BlendModeItem(Strings::layer_properties_exclusion(), doc::BlendMode::EXCLUSION));
    mode()->addItem(
      new BlendModeItem(Strings::layer_properties_subtract(), doc::BlendMode::SUBTRACT));
    mode()->addItem(new BlendModeItem(Strings::layer_properties_divide(), doc::BlendMode::DIVIDE));
    mode()->addItem(new SeparatorInView);
    mode()->addItem(new BlendModeItem(Strings::layer_properties_hue(), doc::BlendMode::HSL_HUE));
    mode()->addItem(
      new BlendModeItem(Strings::layer_properties_saturation(), doc::BlendMode::HSL_SATURATION));
    mode()->addItem(
      new BlendModeItem(Strings::layer_properties_color(), doc::BlendMode::HSL_COLOR));
    mode()->addItem(
      new BlendModeItem(Strings::layer_properties_luminosity(), doc::BlendMode::HSL_LUMINOSITY));

    name()->Change.connect([this] { onStartTimer(); });
    mode()->Change.connect([this] { onStartTimer(); });
    opacity()->Change.connect([this] { onStartTimer(); });
    smFrame()->Change.connect([this] {
      if (m_selfUpdate || !m_document || !m_document->sprite())
        return;
      const auto smartLayers = collectSmartLayers(/*editableOnly=*/false);
      const auto* primarySm = primarySmartObject(smartLayers);
      if (!primarySm)
        return;
      const int frame = smFrame()->textInt();
      if (frame < 1 || frame > m_document->sprite()->totalFrames())
        return;
      onCommitChange();
      base::ScopedValue switchSelf(m_selfUpdate, true);
      clearSmartDirtyFlags();
      m_transformFrame = doc::frame_t(frame - 1);
      smFrame()->setText(std::to_string(frame));
      const auto transform = primarySm->transformForFrame(m_transformFrame);
      smAngle()->setText(formatNumber(transform.angle));
      smScaleX()->setText(formatNumber(transform.scale.x));
      smScaleY()->setText(formatNumber(transform.scale.y));
      smFlipH()->setSelected(transform.flipH);
      smFlipV()->setSelected(transform.flipV);
    });
    smAngle()->Change.connect([this] {
      if (!m_selfUpdate) {
        m_smAngleDirty = true;
        onStartTimer();
      }
    });
    smScaleX()->Change.connect([this] {
      if (!m_selfUpdate) {
        m_smScaleXDirty = true;
        onStartTimer();
      }
    });
    smScaleY()->Change.connect([this] {
      if (!m_selfUpdate) {
        m_smScaleYDirty = true;
        onStartTimer();
      }
    });
    smFlipH()->Click.connect([this] {
      if (!m_selfUpdate) {
        m_smFlipHDirty = true;
        onStartTimer();
      }
    });
    smFlipV()->Click.connect([this] {
      if (!m_selfUpdate) {
        m_smFlipVDirty = true;
        onStartTimer();
      }
    });
    smStatesApply()->Click.connect([this] { applyAnimationStates(smStates()->text()); });
    smStatesNew()->Click.connect([this] { onNewAnimationState(); });
    smReset()->Click.connect([this] { onResetSmartTransform(); });
    smOverrideDurations()->Click.connect([this] {
      if (!m_selfUpdate)
        applyOverrideDurations(smOverrideDurations()->isSelected());
    });
    m_timer.Tick.connect([this] { onCommitChange(); });
    userData()->Click.connect([this] { onToggleUserData(); });
    tileset()->Click.connect([this] { onTileset(); });
    tileset()->setVisible(false);

    m_userDataView.UserDataChange.connect([this] { onStartTimer(); });

    remapWindow();
    centerWindow();

    gfx::Rect originalBounds = bounds();

    load_window_pos(this, "LayerProperties");

    // Queue a remap for after the user data view is configured
    // if the window size has been reset and user data is visible
    if (originalBounds == bounds() && Preferences::instance().layers.userDataVisibility())
      m_remapAfterConfigure = true;

    UIContext::instance()->add_observer(this);
  }

  ~LayerPropertiesWindow() { UIContext::instance()->remove_observer(this); }

  void setLayer(Doc* doc, Layer* layer)
  {
    if (m_document) {
      m_document->remove_observer(this);
    }
    m_layer = nullptr;

    m_timer.stop();
    m_pendingChanges = false;
    clearSmartDirtyFlags();
    m_document = doc;
    m_layer = layer;
    m_range = currentRange();

    if (m_document && m_document->sprite()) {
      const doc::frame_t maxFrame = std::max(doc::frame_t(0),
                                             m_document->sprite()->totalFrames() - 1);
      m_transformFrame = std::clamp(UIContext::instance()->activeSite().frame(),
                                    doc::frame_t(0),
                                    maxFrame);
    }

    if (m_document)
      m_document->add_observer(this);

    const view::RealRange range = currentRange();
    if (m_layer && (countLayers() > 0 || (range.enabled() &&
                                          range.type() == view::Range::kFrames))) {
      m_userDataView.configureAndSet(m_layer->userData(), propertiesGrid());
      if (m_remapAfterConfigure) {
        remapWindow();
        centerWindow();
        m_remapAfterConfigure = false;
      }
    }

    updateFromLayer();
  }

private:
  std::string nameValue() const { return name()->text(); }

  doc::BlendMode blendModeValue() const
  {
    BlendModeItem* item = dynamic_cast<BlendModeItem*>(mode()->getSelectedItem());
    if (item)
      return item->mode();
    else
      return doc::BlendMode::NORMAL;
  }

  int opacityValue() const { return opacity()->getValue(); }

  view::RealRange currentRange() const
  {
    if (!m_document)
      return view::RealRange();
    view::RealRange range = m_range;
    if (auto* ctx = UIContext::instance(); ctx && ctx->activeDocument() == m_document)
      range = ctx->range();
    if (m_removingLayer && range.enabled()) {
      doc::SelectedLayers kept;
      for (doc::Layer* l : range.selectedLayers()) {
        if (l && l != m_removingLayer && !l->hasAncestor(m_removingLayer))
          kept.insert(l);
      }
      if (kept.size() != range.selectedLayers().size()) {
        range.setSelectedLayers(kept);
        if (kept.empty() && range.type() != view::Range::kFrames)
          range.clearRange();
      }
    }
    return range;
  }

  int countLayers() const
  {
    const view::RealRange range = currentRange();
    if (!m_document)
      return 0;
    else if (m_layer && !range.enabled())
      return 1;
    else if (range.enabled())
      return range.layers();
    else
      return 0;
  }

  void clearSmartDirtyFlags()
  {
    m_smAngleDirty = false;
    m_smScaleXDirty = false;
    m_smScaleYDirty = false;
    m_smFlipHDirty = false;
    m_smFlipVDirty = false;
  }

  std::vector<doc::LayerSmartObject*> collectSmartLayers(const bool editableOnly) const
  {
    std::vector<doc::LayerSmartObject*> out;
    if (!m_document || !m_document->sprite())
      return out;

    const view::RealRange activeRange = currentRange();
    const doc::Sprite* sprite = m_document->sprite();
    auto canEditSmart = [&](const doc::Layer* l) -> bool {
      if (!l || !l->isSmartObject() || l->sprite() != sprite)
        return false;
      if (l == m_removingLayer || (m_removingLayer && l->hasAncestor(m_removingLayer)))
        return false;
      if (editableOnly) {
        if (!l->isEditableHierarchy())
          return false;
        if (activeRange.enabled() && !(activeRange.layers() == 1 && l == m_layer) &&
            !l->isVisibleHierarchy()) {
          return false;
        }
      }
      return true;
    };

    if (!activeRange.enabled()) {
      if (canEditSmart(m_layer))
        out.push_back(static_cast<doc::LayerSmartObject*>(m_layer));
      return out;
    }

    view::RealRange range = activeRange;
    expand_range_groups(sprite, range);
    for (doc::Layer* l : range.selectedLayers()) {
      if (canEditSmart(l)) {
        auto* sm = static_cast<doc::LayerSmartObject*>(l);
        if (std::find(out.begin(), out.end(), sm) == out.end())
          out.push_back(sm);
      }
    }
    return out;
  }

  std::vector<doc::frame_t> collectSmartFrames() const
  {
    std::vector<doc::frame_t> frames;
    if (!m_document || !m_document->sprite())
      return frames;

    const doc::Sprite* sprite = m_document->sprite();
    const doc::frame_t totalFrames = sprite->totalFrames();
    if (totalFrames <= 0)
      return frames;

    const doc::frame_t clampedActive =
      std::clamp(m_transformFrame, doc::frame_t(0), totalFrames - 1);

    const view::RealRange activeRange = currentRange();
    if (!activeRange.enabled()) {
      frames.push_back(clampedActive);
      return frames;
    }

    view::RealRange range = activeRange;
    expand_range_groups(sprite, range);
    for (doc::frame_t f : range.selectedFrames()) {
      if (f >= 0 && f < totalFrames &&
          std::find(frames.begin(), frames.end(), f) == frames.end()) {
        frames.push_back(f);
      }
    }
    if (frames.empty())
      frames.push_back(clampedActive);
    return frames;
  }

  doc::LayerSmartObject* primarySmartObject(
    const std::vector<doc::LayerSmartObject*>& candidates) const
  {
    const view::RealRange activeRange = currentRange();
    if (m_layer && m_layer->isSmartObject()) {
      auto* sm = static_cast<doc::LayerSmartObject*>(m_layer);
      if (!activeRange.enabled() ||
          std::find(candidates.begin(), candidates.end(), sm) != candidates.end()) {
        return sm;
      }
    }
    if (!candidates.empty())
      return candidates.front();
    return nullptr;
  }

  bool onProcessMessage(ui::Message* msg) override
  {
    switch (msg->type()) {
      case kKeyDownMessage: {
        KeyScancode scancode = static_cast<KeyMessage*>(msg)->scancode();
        if ((scancode == kKeyEsc && !m_layer) ||
            ((scancode == kKeyEnter || scancode == kKeyEsc) &&
             (name()->hasFocus() || opacity()->hasFocus() || mode()->hasFocus() ||
              smAngle()->hasFocus() || smScaleX()->hasFocus() || smScaleY()->hasFocus() ||
              smFlipH()->hasFocus() || smFlipV()->hasFocus()))) {
          onCommitChange();
          closeWindow(this);
          return true;
        }
        break;
      }

      case kCloseMessage:
        // Save changes before we close the window
        onCommitChange();
        setLayer(nullptr, nullptr);
        save_window_pos(this, "LayerProperties");

        deferDelete();
        g_window = nullptr;
        break;
    }
    return Window::onProcessMessage(msg);
  }

  void onStartTimer()
  {
    if (m_selfUpdate)
      return;

    m_timer.start();
    m_pendingChanges = true;
  }

  void onCommitChange()
  {
    // Nothing to change
    if (!m_pendingChanges)
      return;

    // Nothing to do here, as there is no layer or document selected.
    if (!m_layer || !m_document)
      return;

    base::ScopedValue switchSelf(m_selfUpdate, true);

    m_timer.stop();

    const int count = countLayers();

    std::string newName = nameValue();
    int newOpacity = opacityValue();
    const doc::UserData newUserData = m_userDataView.userData();
    doc::BlendMode newBlendMode = blendModeValue();

    const auto smartTargets = collectSmartLayers(/*editableOnly=*/true);
    const auto smartFrames = collectSmartFrames();

    double parsedAngle = 0.0;
    const bool applyAngle = m_smAngleDirty && tryParseDouble(smAngle()->text(), parsedAngle);
    double parsedSx = 1.0;
    const bool applySx = m_smScaleXDirty && tryParseDouble(smScaleX()->text(), parsedSx) &&
                         std::abs(parsedSx) >= 0.01;
    double parsedSy = 1.0;
    const bool applySy = m_smScaleYDirty && tryParseDouble(smScaleY()->text(), parsedSy) &&
                         std::abs(parsedSy) >= 0.01;
    const bool applyFlipH = m_smFlipHDirty;
    const bool newFlipH = smFlipH()->isSelected();
    const bool applyFlipV = m_smFlipVDirty;
    const bool newFlipV = smFlipV()->isSelected();

    bool smartChanged = false;
    if (!smartTargets.empty() && !smartFrames.empty() &&
        (applyAngle || applySx || applySy || applyFlipH || applyFlipV)) {
      for (const auto* sm : smartTargets) {
        for (const doc::frame_t f : smartFrames) {
          if (!sm->cel(f))
            continue;
          const auto tr = sm->transformForFrame(f);
          const double nextAngle = applyAngle ? parsedAngle : tr.angle;
          const double nextSx = applySx ? parsedSx : tr.scale.x;
          const double nextSy = applySy ? parsedSy : tr.scale.y;
          const bool nextFlipH = applyFlipH ? newFlipH : tr.flipH;
          const bool nextFlipV = applyFlipV ? newFlipV : tr.flipV;
          if (std::abs(nextAngle - tr.angle) > 1e-6 ||
              std::abs(nextSx - tr.scale.x) > 1e-6 ||
              std::abs(nextSy - tr.scale.y) > 1e-6 ||
              nextFlipH != tr.flipH ||
              nextFlipV != tr.flipV) {
            smartChanged = true;
            break;
          }
        }
        if (smartChanged)
          break;
      }
    }

    const bool shouldChangeProperties =
      m_layer->isImage() ||
      (m_layer->isGroup() && Preferences::instance().experimental.composeGroups());
    const bool nameChanged = (newName != m_layer->name());
    const bool userDataColorChanged = (newUserData.color() != m_layer->userData().color());
    const bool userDataTextChanged = (newUserData.text() != m_layer->userData().text());
    const bool opacityChanged = (shouldChangeProperties && newOpacity != m_layer->opacity());
    const bool blendModeChanged = (shouldChangeProperties && newBlendMode != m_layer->blendMode());
    const bool nonSmartChanged =
      (nameChanged || userDataColorChanged || userDataTextChanged || opacityChanged ||
       blendModeChanged);

    // Clear pending flags before executing commands to prevent re-entrant commits
    // if observers fire synchronously during tx.commit().
    m_pendingChanges = false;
    clearSmartDirtyFlags();

    const view::RealRange activeRange = currentRange();
    if (smartChanged || (count > 1) ||
        ((count == 1 || (count == 0 && activeRange.enabled())) && nonSmartChanged)) {
      try {
        ContextWriter writer(UIContext::instance());
        Tx tx(writer, "Set Layer Properties");

        view::RealRange range;
        if (activeRange.enabled())
          range = activeRange;
        else {
          range.startRange(m_layer, -1, view::Range::kLayers);
          range.endRange(m_layer, -1);
        }

        struct PendingUD {
          doc::UserData data;
          bool modified = false;
        };
        std::map<doc::Layer*, PendingUD> pendingUD;
        std::vector<doc::Layer*> pendingUDOrder;
        auto ensurePendingUD = [&](doc::Layer* l) -> PendingUD& {
          auto it = pendingUD.find(l);
          if (it == pendingUD.end()) {
            it = pendingUD.emplace(l, PendingUD{ l->userData(), false }).first;
            pendingUDOrder.push_back(l);
          }
          return it->second;
        };

        auto applyLayerProps = [&](doc::Layer* layer) {
          if (!layer)
            return;
          if (nameChanged && newName != layer->name())
            tx(new cmd::SetLayerName(layer, newName));

          if (userDataColorChanged || userDataTextChanged) {
            PendingUD& entry = ensurePendingUD(layer);
            if (userDataColorChanged && entry.data.color() != newUserData.color()) {
              entry.data.setColor(newUserData.color());
              entry.modified = true;
            }
            if (userDataTextChanged && entry.data.text() != newUserData.text()) {
              entry.data.setText(newUserData.text());
              entry.modified = true;
            }
          }

          if (layer->isImage() ||
              (layer->isGroup() && Preferences::instance().experimental.composeGroups())) {
            if (opacityChanged && newOpacity != static_cast<LayerImage*>(layer)->opacity())
              tx(new cmd::SetLayerOpacity(static_cast<LayerImage*>(layer), newOpacity));

            if (blendModeChanged && newBlendMode != static_cast<LayerImage*>(layer)->blendMode())
              tx(new cmd::SetLayerBlendMode(static_cast<LayerImage*>(layer), newBlendMode));
          }
        };

        if (range.selectedLayers().empty()) {
          if (nonSmartChanged)
            applyLayerProps(m_layer);
        }
        else {
          for (Layer* layer : range.selectedLayers())
            applyLayerProps(layer);
        }

        if (smartChanged) {
          for (doc::LayerSmartObject* sm : smartTargets) {
            PendingUD& entry = ensurePendingUD(sm);
            for (const doc::frame_t f : smartFrames) {
              if (!sm->cel(f))
                continue;
              auto transform = sm->transformForFrame(f);
              const auto orig = transform;
              if (applyAngle)
                transform.angle = parsedAngle;
              if (applySx)
                transform.scale.x = parsedSx;
              if (applySy)
                transform.scale.y = parsedSy;
              if (applyFlipH)
                transform.flipH = newFlipH;
              if (applyFlipV)
                transform.flipV = newFlipV;
              if (std::abs(transform.angle - orig.angle) > 1e-6 ||
                  std::abs(transform.scale.x - orig.scale.x) > 1e-6 ||
                  std::abs(transform.scale.y - orig.scale.y) > 1e-6 ||
                  transform.flipH != orig.flipH ||
                  transform.flipV != orig.flipV) {
                sm->writeFrameTransform(entry.data, f, transform);
                entry.modified = true;
              }
            }
          }
        }

        for (doc::Layer* l : pendingUDOrder) {
          const PendingUD& entry = pendingUD[l];
          if (entry.modified)
            tx(new cmd::SetUserData(l, entry.data, m_document));
        }

        // Redraw timeline because the layer's name/user data/color
        // might have changed.
        App::instance()->timeline()->invalidate();

        tx.commit();
        if (m_layer)
          m_userDataView.configureAndSet(m_layer->userData(), propertiesGrid());
      }
      catch (const std::exception& e) {
        Console::showException(e);
      }

      update_screen_for_document(m_document);
    }
  }

  // ContextObserver impl
  void onActiveSiteChange(const Site& site) override
  {
    onCommitChange();
    m_transformFrame = site.frame();
    if (isVisible())
      setLayer(const_cast<Doc*>(site.document()), const_cast<Layer*>(site.layer()));
    else if (m_layer)
      setLayer(nullptr, nullptr);
  }

  // DocObserver impl
  void onLayerNameChange(DocEvent& ev) override
  {
    if (m_layer == ev.layer())
      updateFromLayer();
  }

  void onLayerOpacityChange(DocEvent& ev) override
  {
    if (m_layer == ev.layer())
      updateFromLayer();
  }

  void onLayerBlendModeChange(DocEvent& ev) override
  {
    if (m_layer == ev.layer())
      updateFromLayer();
  }

  void onUserDataChange(DocEvent& ev) override
  {
    if (m_selfUpdate)
      return;
    if (m_layer == ev.withUserData()) {
      updateFromLayer();
      return;
    }
    for (const auto* sm : collectSmartLayers(/*editableOnly=*/false)) {
      if (sm == ev.withUserData()) {
        updateFromLayer();
        return;
      }
    }
  }

  void onBeforeRemoveLayer(DocEvent& ev) override
  {
    doc::Layer* removed = ev.layer();
    if (!removed)
      return;

    base::ScopedValue removingGuard(m_removingLayer, removed);
    if (m_range.enabled()) {
      m_range.eraseAndAdjust(removed);
      doc::SelectedLayers kept;
      for (doc::Layer* l : m_range.selectedLayers()) {
        if (l && l != removed && !l->hasAncestor(removed))
          kept.insert(l);
      }
      if (kept.size() != m_range.selectedLayers().size()) {
        m_range.setSelectedLayers(kept);
        if (kept.empty() && m_range.type() != view::Range::kFrames)
          m_range.clearRange();
      }
    }
    if (m_layer && (m_layer == removed || m_layer->hasAncestor(removed))) {
      m_timer.stop();
      m_pendingChanges = false;
      clearSmartDirtyFlags();
      m_layer = nullptr;
      updateFromLayer();
    }
  }

  void onToggleUserData()
  {
    if (m_layer) {
      m_userDataView.toggleVisibility();
      expandWindow(gfx::Size(std::max(bounds().w, sizeHint().w), sizeHint().h));
    }
  }

  void onTileset()
  {
    if (!m_layer || !m_layer->isTilemap())
      return;

    auto tilemap = static_cast<LayerTilemap*>(m_layer);
    expandWindow(gfx::Size(std::max(bounds().w, sizeHint().w), sizeHint().h));

    auto tileset = tilemap->tileset();

    // Information about the tileset to be used for new tilemaps
    TilesetSelector::Info tilesetInfo;
    tilesetInfo.allowNewTileset = false;
    tilesetInfo.newTileset = false;
    tilesetInfo.grid = tileset->grid();
    tilesetInfo.name = tileset->name();
    tilesetInfo.baseIndex = tileset->baseIndex();
    tilesetInfo.matchFlags = tileset->matchFlags();
    tilesetInfo.tsi = tilemap->tilesetIndex();

    try {
      gen::TilesetSelectorWindow window;
      TilesetSelector tilesetSel(tilemap->sprite(), tilesetInfo);
      window.tilesetOptions()->addChild(&tilesetSel);
      window.openWindowInForeground();
      if (window.closer() != window.ok())
        return;

      // Save "advanced" options
      tilesetSel.saveAdvancedPreferences();

      tilesetInfo = tilesetSel.getInfo();

      if (tileset->name() != tilesetInfo.name || tileset->baseIndex() != tilesetInfo.baseIndex ||
          tileset->matchFlags() != tilesetInfo.matchFlags ||
          tilesetInfo.tsi != tilemap->tilesetIndex()) {
        ContextWriter writer(UIContext::instance());
        Tx tx(writer, "Set Tileset Properties");
        // User changed tilemap's tileset
        if (tilesetInfo.tsi != tilemap->tilesetIndex()) {
          tileset = tilemap->sprite()->tilesets()->get(tilesetInfo.tsi);
          tx(new cmd::SetLayerTileset(tilemap, tilesetInfo.tsi));
        }
        if (tileset->name() != tilesetInfo.name)
          tx(new cmd::SetTilesetName(tileset, tilesetInfo.name));
        if (tileset->baseIndex() != tilesetInfo.baseIndex)
          tx(new cmd::SetTilesetBaseIndex(tileset, tilesetInfo.baseIndex));
        if (tileset->matchFlags() != tilesetInfo.matchFlags)
          tx(new cmd::SetTilesetMatchFlags(tileset, tilesetInfo.matchFlags));
        // TODO catch the tileset base index modification from the editor
        App::instance()->mainWindow()->invalidate();
        tx.commit();
      }
    }
    catch (const std::exception& e) {
      Console::showException(e);
    }
  }

  static bool tryParseDouble(const std::string& s, double& out)
  {
    if (s.empty())
      return false;
    char* end = nullptr;
    const double val = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || !std::isfinite(val))
      return false;
    while (*end == ' ' || *end == '\t')
      ++end;
    if (*end != '\0')
      return false;
    out = val;
    return true;
  }

  static std::string formatNumber(double val)
  {
    char buf[32];
    if (std::abs(val) < 1e-6)
      val = 0.0;
    std::snprintf(buf, sizeof(buf), "%.4g", val);
    return std::string(buf);
  }

  bool applyAnimationStates(const std::string& states)
  {
    if (m_pendingChanges)
      onCommitChange();

    const auto smartTargets = collectSmartLayers(/*editableOnly=*/true);
    if (smartTargets.empty())
      return false;

    for (const auto* smart : smartTargets) {
      if (!smart->validateAnimationStates(states)) {
        smStatesHelp()->setText(Strings::layer_properties_sm_states_error());
        return false;
      }
    }

    try {
      base::ScopedValue switchSelf(m_selfUpdate, true);
      ContextWriter writer(UIContext::instance());
      Tx tx(writer, "Set Smart Object Animation States");
      for (auto* smart : smartTargets) {
        auto data = smart->userData();
        data.properties("smart_object")["animation_states"] = states;
        tx(new cmd::SetUserData(smart, data, m_document));
      }
      tx.commit();
      if (m_layer)
        m_userDataView.configureAndSet(m_layer->userData(), propertiesGrid());
      const auto* primarySm = primarySmartObject(smartTargets);
      smStates()->setText(primarySm ? primarySm->animationStates() : states);
      smStatesHelp()->setText(Strings::layer_properties_sm_states_help());
      update_screen_for_document(m_document);
      return true;
    }
    catch (const std::exception& e) {
      Console::showException(e);
      return false;
    }
  }

  bool applyOverrideDurations(const bool state)
  {
    if (m_pendingChanges)
      onCommitChange();

    const auto smartTargets = collectSmartLayers(/*editableOnly=*/true);
    if (smartTargets.empty())
      return false;

    try {
      base::ScopedValue switchSelf(m_selfUpdate, true);
      ContextWriter writer(UIContext::instance());
      Tx tx(writer, Strings::layer_properties_sm_override_durations());
      for (auto* smart : smartTargets) {
        if (smart->overrideFrameDurations() == state)
          continue;
        auto data = smart->userData();
        data.properties("smart_object")["override_durations"] = state;
        tx(new cmd::SetUserData(smart, data, m_document));
      }
      tx.commit();
      if (m_layer)
        m_userDataView.configureAndSet(m_layer->userData(), propertiesGrid());
      // The timeline shows frame durations; let it repaint.
      update_screen_for_document(m_document);
      return true;
    }
    catch (const std::exception& e) {
      Console::showException(e);
      return false;
    }
  }

  void onNewAnimationState()
  {
    const auto smartTargets = collectSmartLayers(/*editableOnly=*/true);
    auto* smart = primarySmartObject(smartTargets);
    if (!smart)
      return;
    const auto* source = smart->linkedDoc();
    if (!source || !source->sprite() ||
        source->sprite()->tags().begin() == source->sprite()->tags().end()) {
      smStatesHelp()->setText(Strings::layer_properties_sm_states_no_tags());
      return;
    }

    ui::Window window(ui::Window::WithTitleBar, Strings::layer_properties_sm_states_title());
    ui::VBox rows;
    ui::Label firstLabel(Strings::layer_properties_sm_states_first());
    ui::Label lastLabel(Strings::layer_properties_sm_states_last());
    ui::Label tagLabel(Strings::layer_properties_sm_states_tag());
    ui::Label error("");
    const int frames = smart->sprite()->totalFrames();
    ui::IntEntry first(1, frames);
    ui::IntEntry last(1, frames);
    first.useSlider(false);
    last.useSlider(false);
    first.setId("sm_state_first");
    last.setId("sm_state_last");
    first.setValue(1);
    last.setValue(frames);
    ui::ComboBox tags;
    tags.setId("sm_state_tag");
    std::vector<std::string> names;
    for (const auto* tag : source->sprite()->tags()) {
      names.push_back(tag->name());
      tags.addItem(tag->name());
    }
    tags.setSelectedItemIndex(0);
    ui::CheckBox loop(Strings::layer_properties_sm_states_loop());
    loop.setSelected(true);
    ui::Button save(Strings::layer_properties_sm_states_save());
    for (ui::Widget* widget : std::initializer_list<ui::Widget*>{
           &firstLabel, &first, &lastLabel, &last, &tagLabel, &tags, &loop, &error, &save })
      rows.addChild(widget);
    window.addChild(&rows);
    save.Click.connect([&] {
      const int start = first.getValue();
      const int end = last.getValue();
      const int selected = tags.getSelectedItemIndex();
      if (start > end || selected < 0 || selected >= int(names.size())) {
        error.setText(Strings::layer_properties_sm_states_invalid_range());
        window.layout();
        return;
      }

      std::map<int, std::string> states;
      std::istringstream existing(smart->animationStates());
      for (std::string cue; std::getline(existing, cue, ';');)
        states.emplace(std::stoi(cue), cue);
      states[start] = std::to_string(start) + "-" + std::to_string(end) +
                      (loop.isSelected() ? "L=" : "H=") + names[selected];
      std::string schedule;
      for (const auto& pair : states) {
        if (!schedule.empty())
          schedule += ';';
        schedule += pair.second;
      }
      if (applyAnimationStates(schedule))
        window.closeWindow(&save);
      else {
        error.setText(Strings::layer_properties_sm_states_invalid_range());
        window.layout();
      }
    });
    // Enter = Save state, Esc = close; typing starts in the first field.
    save.setFocusMagnet(true);
    window.Open.connect([&first] {
      first.requestFocus();
      first.selectAllText();
    });
    window.openWindowInForeground();
  }

  void onResetSmartTransform()
  {
    const auto smartTargets = collectSmartLayers(/*editableOnly=*/true);
    const auto smartFrames = collectSmartFrames();
    if (smartTargets.empty() || smartFrames.empty())
      return;

    m_timer.stop();
    m_pendingChanges = false;
    clearSmartDirtyFlags();
    try {
      base::ScopedValue switchSelf(m_selfUpdate, true);
      ContextWriter writer(UIContext::instance());
      Tx tx(writer, "Reset Smart Object Transform");
      bool anyModified = false;
      for (auto* sm : smartTargets) {
        auto data = sm->userData();
        bool layerModified = false;
        for (const doc::frame_t f : smartFrames) {
          if (!sm->cel(f))
            continue;
          const auto transform = sm->transformForFrame(f);
          auto resetTr = transform;
          resetTr.scale = gfx::PointF(1, 1);
          resetTr.angle = 0;
          resetTr.flipH = false;
          resetTr.flipV = false;
          if (resetTr != transform) {
            sm->writeFrameTransform(data, f, resetTr);
            layerModified = true;
          }
        }
        if (layerModified) {
          tx(new cmd::SetUserData(sm, data, m_document));
          anyModified = true;
        }
      }
      if (anyModified) {
        tx.commit();
        if (m_layer)
          m_userDataView.configureAndSet(m_layer->userData(), propertiesGrid());
      }
    }
    catch (const std::exception& e) {
      Console::showException(e);
    }
    updateFromLayer();
    update_screen_for_document(m_document);
  }

  void updateFromLayer()
  {
    if (m_selfUpdate)
      return;

    m_timer.stop(); // Cancel current editions (just in case)
    m_pendingChanges = false;
    clearSmartDirtyFlags();

    base::ScopedValue switchSelf(m_selfUpdate, true);

    const bool tilemapVisibility = (m_layer && m_layer->isTilemap());
    const auto allSm = collectSmartLayers(/*editableOnly=*/false);
    const auto editableSm = collectSmartLayers(/*editableOnly=*/true);
    const auto* primarySm = primarySmartObject(!editableSm.empty() ? editableSm : allSm);
    const bool smartVisibility = (primarySm != nullptr);

    if (m_layer) {
      name()->setText(m_layer->name().c_str());
      name()->setEnabled(true);

      const bool imageProps =
        ((m_layer->isImage() ||
          (m_layer->isGroup() && Preferences::instance().experimental.composeGroups())));

      if (imageProps) {
        mode()->setSelectedItem(nullptr);
        for (auto item : *mode()) {
          if (auto blendModeItem = dynamic_cast<BlendModeItem*>(item)) {
            if (blendModeItem->mode() == m_layer->blendMode()) {
              mode()->setSelectedItem(item);
              break;
            }
          }
        }
        mode()->setEnabled(!m_layer->isBackground());
        opacity()->setValue(m_layer->opacity());
        opacity()->setEnabled(!m_layer->isBackground());
      }

      modeLabel()->setVisible(imageProps);
      mode()->setVisible(imageProps);
      opacityLabel()->setVisible(imageProps);
      opacity()->setVisible(imageProps);

      color_t c = m_layer->userData().color();
      m_userDataView.color()->setColor(
        Color::fromRgb(rgba_getr(c), rgba_getg(c), rgba_getb(c), rgba_geta(c)));
      m_userDataView.textEdit()->setText(m_layer->userData().text());
    }
    else {
      name()->setText(Strings::layer_properties_no_layer());
      name()->setEnabled(false);
      mode()->setEnabled(false);
      opacity()->setEnabled(false);
      m_userDataView.setVisible(false, false);
    }

    bool uuidVisible = m_document && m_document->sprite() && m_document->sprite()->useLayerUuids();
    uuidLabel()->setVisible(uuidVisible);
    uuid()->setVisible(uuidVisible);

    if (uuidVisible)
      uuid()->setText(m_layer ? base::convert_to<std::string>(m_layer->uuid()) : std::string());

    smStatesLabel()->setVisible(smartVisibility);
    smStatesBox()->setVisible(smartVisibility);
    smStatesHelp()->setVisible(smartVisibility);
    smFrameLabel()->setVisible(smartVisibility);
    smFrame()->setVisible(smartVisibility);
    smAngleLabel()->setVisible(smartVisibility);
    smAngle()->setVisible(smartVisibility);
    smScaleLabel()->setVisible(smartVisibility);
    smScaleBox()->setVisible(smartVisibility);
    smActionsLabel()->setVisible(smartVisibility);
    smActionsBox()->setVisible(smartVisibility);
    smTimingLabel()->setVisible(smartVisibility);
    smOverrideDurations()->setVisible(smartVisibility);

    if (smartVisibility) {
      const bool editable = !editableSm.empty();
      doc::frame_t displayFrame = m_transformFrame;
      if (m_document && m_document->sprite()) {
        const doc::frame_t maxFrame =
          std::max(doc::frame_t(0), m_document->sprite()->totalFrames() - 1);
        displayFrame = std::clamp(displayFrame, doc::frame_t(0), maxFrame);
        const view::RealRange activeRange = currentRange();
        if (activeRange.enabled()) {
          const auto smartFrames = collectSmartFrames();
          if (!smartFrames.empty() &&
              std::find(smartFrames.begin(), smartFrames.end(), displayFrame) ==
                smartFrames.end()) {
            displayFrame = smartFrames.front();
            m_transformFrame = displayFrame;
          }
        }
      }
      const auto transform = primarySm->transformForFrame(displayFrame);
      smFrame()->setText(std::to_string(int(displayFrame) + 1));
      smStates()->setText(primarySm->animationStates());
      smStates()->setEnabled(editable);
      smStatesApply()->setEnabled(editable);
      smStatesNew()->setEnabled(editable);
      smAngle()->setText(formatNumber(transform.angle));
      smAngle()->setEnabled(editable);
      smScaleX()->setText(formatNumber(transform.scale.x));
      smScaleX()->setEnabled(editable);
      smScaleY()->setText(formatNumber(transform.scale.y));
      smScaleY()->setEnabled(editable);
      smFlipH()->setSelected(transform.flipH);
      smFlipH()->setEnabled(editable);
      smFlipV()->setSelected(transform.flipV);
      smFlipV()->setEnabled(editable);
      smReset()->setEnabled(editable);
      smOverrideDurations()->setSelected(primarySm->overrideFrameDurations());
      smOverrideDurations()->setEnabled(editable);
    }

    if (tileset()->isVisible() != tilemapVisibility) {
      tileset()->setVisible(tilemapVisibility);
      tileset()->parent()->layout();
    }

    expandWindow(gfx::Size(std::max(bounds().w, sizeHint().w), sizeHint().h));
  }

  doc::frame_t m_transformFrame = UIContext::instance()->activeSite().frame();
  Timer m_timer;
  bool m_pendingChanges = false;
  bool m_smAngleDirty = false;
  bool m_smScaleXDirty = false;
  bool m_smScaleYDirty = false;
  bool m_smFlipHDirty = false;
  bool m_smFlipVDirty = false;
  Doc* m_document = nullptr;
  Layer* m_layer = nullptr;
  doc::Layer* m_removingLayer = nullptr;
  view::RealRange m_range;
  bool m_selfUpdate = false;
  UserDataView m_userDataView;
  bool m_remapAfterConfigure = false;
};

LayerPropertiesCommand::LayerPropertiesCommand() : Command(CommandId::LayerProperties())
{
}

bool LayerPropertiesCommand::onEnabled(Context* context)
{
  return context->isUIAvailable() &&
         context->checkFlags(ContextFlags::ActiveDocumentIsWritable | ContextFlags::HasActiveLayer);
}

void LayerPropertiesCommand::onExecute(Context* context)
{
  ContextReader reader(context);
  Doc* doc = static_cast<Doc*>(reader.document());
  LayerImage* layer = static_cast<LayerImage*>(reader.layer());

  if (!g_window)
    g_window = new LayerPropertiesWindow;

  g_window->setLayer(doc, layer);
  g_window->openWindow();

  // Focus layer name
  g_window->name()->requestFocus();
}

Command* CommandFactory::createLayerPropertiesCommand()
{
  return new LayerPropertiesCommand;
}

} // namespace app
