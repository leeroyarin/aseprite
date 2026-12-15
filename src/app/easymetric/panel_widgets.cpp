// Aseprite 2.0
// Copyright (C) 2026 Aseprite 2.0 contributors
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "app/easymetric/panel_widgets.h"

#include "app/pref/preferences.h"
#include "base/time.h"
#include "gfx/rect.h"
#include "ui/graphics.h"
#include "ui/keys.h"
#include "ui/label.h"
#include "ui/manager.h"
#include "ui/message.h"
#include "ui/paint_event.h"
#include "ui/resize_event.h"
#include "ui/scale.h"
#include "ui/size_hint_event.h"
#include "ui/system.h"
#include "ui/viewport.h"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <string>

namespace app::easymetric {

bool wheelAdjustsValue(const ui::Message* msg)
{
  return msg && (msg->ctrlPressed() || msg->cmdPressed());
}

// ScrollPanel ---------------------------------------------------------

// Reports a minimal width so the viewport sizes it to exactly its own width
// (ui::Viewport uses max(size hint, viewport)); the height is the content's.
class ScrollPanel::FitWidth : public ui::VBox {
public:
  FitWidth(ui::Widget* content)
  {
    setChildSpacing(0);
    content->setExpansive(true);
    addChild(content);
  }

protected:
  void onSizeHint(ui::SizeHintEvent& ev) override
  {
    ui::VBox::onSizeHint(ev);
    ev.setSizeHint(gfx::Size(1, ev.sizeHint().h));
  }
};

ScrollPanel::ScrollPanel(ui::Widget* content)
  : m_fit(new FitWidth(content))
  , m_content(content)
{
  setExpansive(true);
  showScrollBars();
  attachToView(m_fit);
}

void ScrollPanel::scrollBy(ui::Message* wheelMsg)
{
  ui::View::scrollByMessage(m_fit, wheelMsg, m_content->textHeight() * 3);
}

void ScrollPanel::reveal(ui::Widget* widget)
{
  if (!widget || !widget->isVisible())
    return;
  const gfx::Rect vp = viewportBounds();
  const gfx::Rect wb = widget->bounds();
  if (vp.isEmpty() || wb.isEmpty())
    return;
  const int margin = 4 * ui::guiscale();
  gfx::Point scroll = viewScroll();
  if (wb.y < vp.y)
    scroll.y -= (vp.y - wb.y) + margin;
  else if (wb.y2() > vp.y2())
    // A widget taller than the viewport is aligned to its top edge.
    scroll.y += std::min(wb.y2() - vp.y2() + margin, wb.y - vp.y);
  else
    return;
  setViewScroll(scroll);
}

void ScrollPanel::followFocus()
{
  ui::Manager* mgr = ui::Manager::getDefault();
  ui::Widget* focus = mgr ? mgr->getFocus() : nullptr;
  if (focus == m_lastFocus)
    return;
  m_lastFocus = focus;
  if (!focus || !isVisible())
    return;
  for (ui::Widget* w = focus->parent(); w; w = w->parent()) {
    if (w == m_fit) {
      reveal(focus);
      return;
    }
  }
}

void ScrollPanel::relayout()
{
  m_fit->layout();
  updateView();
  invalidate();
}

bool ScrollPanel::onProcessMessage(ui::Message* msg)
{
  if (msg->type() == ui::kMouseWheelMessage) {
    // Reached here because no control under the mouse wanted the wheel
    // (see wheelAdjustsValue): scroll the whole panel.
    scrollBy(msg);
    return true;
  }
  return ui::View::onProcessMessage(msg);
}

// Section -------------------------------------------------------------

namespace {

std::string collapsedToken(const std::string& key)
{
  return "|" + key + "|";
}

bool isCollapsedInPrefs(const std::string& key)
{
  const std::string all = Preferences::instance().easymetric.collapsedSections();
  return all.find(collapsedToken(key)) != std::string::npos;
}

void storeCollapsedInPrefs(const std::string& key, bool collapsed)
{
  auto& option = Preferences::instance().easymetric.collapsedSections;
  std::string all = option();
  const std::string token = collapsedToken(key);
  const auto pos = all.find(token);
  if (collapsed && pos == std::string::npos) {
    if (all.empty())
      all = token;
    else
      all += key + "|"; // `all` already ends with the separator.
  }
  else if (!collapsed && pos != std::string::npos) {
    all.erase(pos, token.size() - 1); // Keep one separator.
    if (all == "|")
      all.clear();
  }
  else
    return;
  option(all);
}

} // namespace

class Section::Header : public ui::Widget {
public:
  Header(const std::string& title, Section* section)
    : ui::Widget(ui::kGenericWidget)
    , m_section(section)
  {
    setText(title);
    setFocusStop(true);
  }

protected:
  void onSizeHint(ui::SizeHintEvent& ev) override
  {
    const int s = ui::guiscale();
    ev.setSizeHint(gfx::Size(48 * s, textHeight() + 8 * s));
  }

  bool onProcessMessage(ui::Message* msg) override
  {
    switch (msg->type()) {
      case ui::kMouseEnterMessage:
      case ui::kMouseLeaveMessage:
      case ui::kFocusEnterMessage:
      case ui::kFocusLeaveMessage:   invalidate(); break;
      case ui::kMouseDownMessage:
        if (static_cast<ui::MouseMessage*>(msg)->left()) {
          m_section->setExpanded(!m_section->isExpanded());
          return true;
        }
        break;
      case ui::kKeyDownMessage:
        if (hasFocus()) {
          const auto sc = static_cast<ui::KeyMessage*>(msg)->scancode();
          if (sc == ui::kKeyEnter || sc == ui::kKeyEnterPad || sc == ui::kKeySpace) {
            m_section->setExpanded(!m_section->isExpanded());
            return true;
          }
        }
        break;
      case ui::kSetCursorMessage: ui::set_mouse_cursor(ui::kHandCursor); return true;
      default:                    break;
    }
    return ui::Widget::onProcessMessage(msg);
  }

  void onPaint(ui::PaintEvent& ev) override
  {
    ui::Graphics* g = ev.graphics();
    const gfx::Rect rc = clientBounds();
    const int s = ui::guiscale();
    const bool hot = hasMouse() || hasFocus();

    g->fillRect(hot ? gfx::rgba(78, 94, 112) : gfx::rgba(62, 75, 90), rc);
    // Accent strip on the left, bright when the section is open.
    g->fillRect(m_section->isExpanded() ? gfx::rgba(120, 170, 220) : gfx::rgba(96, 112, 128),
                gfx::Rect(rc.x, rc.y, 2 * s, rc.h));
    if (hasFocus())
      g->drawRect(gfx::rgba(150, 195, 240), rc);

    // Disclosure triangle: pointing down when open, right when closed.
    const gfx::Color arrow = gfx::rgba(220, 228, 236);
    const int size = 3 * s;
    const int cx = rc.x + 9 * s;
    const int cy = rc.y + rc.h / 2;
    if (m_section->isExpanded()) {
      for (int i = 0; i < size; ++i)
        g->drawHLine(arrow, cx - size + i + 1, cy - size / 2 + i, 2 * (size - i) - 1);
    }
    else {
      for (int i = 0; i < size; ++i)
        g->drawVLine(arrow, cx - size / 2 + i, cy - size + i + 1, 2 * (size - i) - 1);
    }

    const gfx::Size textSz = g->measureText(text());
    g->drawText(text(),
                gfx::rgba(255, 255, 255),
                gfx::ColorNone,
                gfx::Point(rc.x + 16 * s, rc.y + (rc.h - textSz.h) / 2));
  }

private:
  Section* m_section;
};

Section::Section(const std::string& title, const std::string& key)
  : m_header(new Header(title, this))
  , m_body(new ui::VBox)
  , m_key(key)
{
  const int s = ui::guiscale();
  setChildSpacing(0);
  m_body->setChildSpacing(3 * s);
  m_body->setBorder(gfx::Border(6 * s, 4 * s, 2 * s, 6 * s));
  addChild(m_header);
  addChild(m_body);
  m_expanded = !isCollapsedInPrefs(m_key);
  m_body->setVisible(m_expanded);
}

void Section::setExpanded(bool expanded)
{
  if (m_expanded == expanded)
    return;
  m_expanded = expanded;
  m_body->setVisible(expanded);
  storeCollapsedInPrefs(m_key, !expanded);
  m_header->invalidate();
  for (ui::Widget* w = parent(); w; w = w->parent()) {
    if (auto* panel = dynamic_cast<ScrollPanel*>(w)) {
      panel->relayout();
      if (expanded)
        panel->reveal(this);
      return;
    }
  }
  if (parent())
    parent()->layout();
}

// PanelSlider ---------------------------------------------------------

PanelSlider::PanelSlider(int min, int max, int value, int defaultValue)
  : ui::Slider(min, max, value)
  , m_default(std::clamp(defaultValue, min, max))
{
}

bool PanelSlider::onProcessMessage(ui::Message* msg)
{
  switch (msg->type()) {
    case ui::kMouseWheelMessage:
      if (!wheelAdjustsValue(msg))
        // Skip ui::Slider's wheel handling: the message bubbles up to the
        // ScrollPanel, which scrolls.
        return ui::Widget::onProcessMessage(msg);
      break;
    case ui::kDoubleClickMessage:
      if (isEnabled() && !isReadOnly()) {
        resetToDefault();
        return true;
      }
      break;
    case ui::kMouseDownMessage:
      if (isEnabled() && !isReadOnly()) {
        const double now = double(base::current_tick());
        const gfx::Point pos = static_cast<ui::MouseMessage*>(msg)->position();
        const int slop = 4 * ui::guiscale();
        const bool second = (now - m_lastPressTick < 400.0 &&
                             std::abs(pos.x - m_lastPressPos.x) <= slop &&
                             std::abs(pos.y - m_lastPressPos.y) <= slop);
        m_lastPressTick = second ? -1e9 : now;
        m_lastPressPos = pos;
        if (second) {
          resetToDefault();
          return true;
        }
      }
      break;
    case ui::kKeyUpMessage:
      // Arrow / Page / Home / End steps were applied on key down; treat the
      // key release as the end of the change (like releasing a drag).
      if (hasFocus() && !isReadOnly()) {
        switch (static_cast<ui::KeyMessage*>(msg)->scancode()) {
          case ui::kKeyLeft:
          case ui::kKeyRight:
          case ui::kKeyPageUp:
          case ui::kKeyPageDown:
          case ui::kKeyHome:
          case ui::kKeyEnd:      onSliderReleased(); return true;
          default:               break;
        }
      }
      break;
    default: break;
  }
  const bool result = ui::Slider::onProcessMessage(msg);
  // Ctrl+wheel: the step is final as soon as it lands.
  if (msg->type() == ui::kMouseWheelMessage && result)
    onSliderReleased();
  return result;
}

void PanelSlider::resetToDefault()
{
  if (getValue() != m_default) {
    setValue(m_default);
    onChange();
  }
  onSliderReleased();
}

// ValueEntry ----------------------------------------------------------

namespace {

// ui::IntEntry limits the text to the digits of `max`, which leaves no room
// for the minus sign of e.g. -180 in a -180..180 range.
int textLengthFor(int min, int max)
{
  return int(std::max(std::to_string(min).size(), std::to_string(max).size()));
}

} // namespace

ValueEntry::ValueEntry(int min, int max, int value) : ui::IntEntry(min, max)
{
  useSlider(false);
  setMaxTextLength(textLengthFor(min, max));
  setValue(value);
  m_committed = getValue();
}

void ValueEntry::setValueQuietly(int value)
{
  setValue(value);
  m_committed = getValue();
}

void ValueEntry::setRange(int min, int max)
{
  max = std::max(min, max);
  if (min == m_min && max == m_max)
    return; // Called on every playback tick by the Model Studio scrubber.
  m_min = min;
  m_max = max;
  setMaxTextLength(textLengthFor(min, max));
  setValueQuietly(std::clamp(m_committed, m_min, m_max));
}

void ValueEntry::commit()
{
  const int value = std::clamp(getValue(), m_min, m_max);
  setValue(value);
  if (value != m_committed) {
    m_committed = value;
    Committed();
  }
}

bool ValueEntry::onAcceptUnicodeChar(int unicodeChar)
{
  if (unicodeChar == '-' && m_min < 0)
    return true;
  return ui::IntEntry::onAcceptUnicodeChar(unicodeChar);
}

bool ValueEntry::onProcessMessage(ui::Message* msg)
{
  switch (msg->type()) {
    case ui::kKeyDownMessage:
      if (hasFocus()) {
        auto* key = static_cast<ui::KeyMessage*>(msg);
        switch (key->scancode()) {
          // Consumed, so Enter never reaches the Enter = Play Animation
          // shortcut while a value is being typed.
          case ui::kKeyEnter:
          case ui::kKeyEnterPad:
            commit();
            selectAllText();
            return true;
          case ui::kKeyUp:
          case ui::kKeyDown:     {
            const int step = (key->shiftPressed() ? 10 : 1) *
                             (key->scancode() == ui::kKeyUp ? 1 : -1);
            setValue(std::clamp(getValue() + step, m_min, m_max));
            commit();
            selectAllText();
            return true;
          }
          case ui::kKeyEsc:
            if (getValue() != m_committed || text() != std::to_string(m_committed)) {
              setValue(m_committed);
              selectAllText();
              return true;
            }
            break;
          default: break;
        }
      }
      break;
    case ui::kFocusEnterMessage: m_selectOnRelease = true; break;
    case ui::kFocusLeaveMessage:
      commit();
      deselectText();
      break;
    case ui::kMouseWheelMessage:
      if (!wheelAdjustsValue(msg))
        return ui::Widget::onProcessMessage(msg); // Bubble up: scroll.
      {
        const auto* mouse = static_cast<ui::MouseMessage*>(msg);
        const int step = mouse->wheelDelta().x - mouse->wheelDelta().y;
        if (step != 0 && isEnabled()) {
          setValue(std::clamp(getValue() + (step > 0 ? 1 : -1), m_min, m_max));
          commit();
        }
      }
      return true;
    case ui::kMouseDownMessage:
      m_downPos = static_cast<ui::MouseMessage*>(msg)->position();
      break;
    case ui::kMouseUpMessage:    {
      const bool result = ui::IntEntry::onProcessMessage(msg);
      const gfx::Point d = static_cast<ui::MouseMessage*>(msg)->position() - m_downPos;
      const int slop = 6 * ui::guiscale();
      if (m_selectOnRelease && std::abs(d.x) <= slop && std::abs(d.y) <= slop)
        selectAllText();
      m_selectOnRelease = false;
      return result;
    }
    default: break;
  }
  return ui::IntEntry::onProcessMessage(msg);
}

// ValueSlider ---------------------------------------------------------

int ValueSlider::labelWidth()
{
  return 64 * ui::guiscale();
}

ValueSlider::ValueSlider(const std::string& label,
                         int min,
                         int max,
                         int value,
                         int defaultValue)
  : m_label(new ui::Label(label))
  , m_slider(new PanelSlider(min, max, value, defaultValue))
  , m_entry(new ValueEntry(min, max, value))
{
  setChildSpacing(4 * ui::guiscale());
  m_label->setMinSize(gfx::Size(labelWidth(), 0));
  m_slider->setExpansive(true);
  addChild(m_label);
  addChild(m_slider);
  addChild(m_entry);

  m_slider->Change.connect([this] {
    m_entry->setValueQuietly(m_slider->getValue());
    Change();
  });
  m_slider->SliderReleased.connect([this] { Commit(); });
  m_entry->Committed.connect([this] {
    const int v = m_entry->getValue();
    if (v != m_slider->getValue())
      m_slider->setValue(v);
    Change();
    Commit();
  });
}

int ValueSlider::getValue() const
{
  return m_slider->getValue();
}

void ValueSlider::setValue(int value)
{
  m_slider->setValue(value);
  // Never overwrite a number the user is typing.
  if (!m_entry->hasFocus())
    m_entry->setValueQuietly(m_slider->getValue());
}

void ValueSlider::setRange(int min, int max)
{
  m_slider->setRange(min, max);
  m_entry->setRange(min, max);
}

bool ValueSlider::isDragging() const
{
  return m_slider->hasCapture();
}

} // namespace app::easymetric
