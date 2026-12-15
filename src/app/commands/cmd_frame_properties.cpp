// Aseprite
// Copyright (C) 2024  Igara Studio S.A.
// Copyright (C) 2001-2018  David Capello
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "app/app.h"
#include "app/commands/command.h"
#include "app/commands/params.h"
#include "app/context.h"
#include "app/context_access.h"
#include "app/doc_api.h"
#include "app/i18n/strings.h"
#include "app/pref/preferences.h"
#include "app/cmd/set_user_data.h"
#include "app/tx.h"
#include "base/convert_to.h"
#include "doc/layer_smart_object.h"
#include "doc/sprite.h"
#include "ui/ui.h"

#include <algorithm>
#include <climits>
#include <vector>

#include "frame_properties.xml.h"

namespace app {

using namespace ui;

class FramePropertiesCommand : public Command {
public:
  FramePropertiesCommand();

protected:
  bool onNeedsParams() const override { return true; }
  void onLoadParams(const Params& params) override;
  bool onEnabled(Context* context) override;
  void onExecute(Context* context) override;
  std::string onGetFriendlyName() const override;

private:
  enum Target { ALL_FRAMES = -1, CURRENT_RANGE = 0, SPECIFIC_FRAME = 1 };

  // Frame to be shown. It can be ALL_FRAMES, CURRENT_RANGE, or a
  // number indicating a specific frame (1 is the first frame).
  Target m_target = CURRENT_RANGE;
  frame_t m_frame = 1;
};

FramePropertiesCommand::FramePropertiesCommand() : Command(CommandId::FrameProperties())
{
}

void FramePropertiesCommand::onLoadParams(const Params& params)
{
  std::string frame = params.get("frame");
  if (frame == "all") {
    m_target = ALL_FRAMES;
  }
  else if (frame == "current" || !params.has_param("frame")) {
    m_target = CURRENT_RANGE;
  }
  else {
    m_target = SPECIFIC_FRAME;
    m_frame = frame_t(base::convert_to<int>(frame));
  }
}

bool FramePropertiesCommand::onEnabled(Context* context)
{
  return context->isUIAvailable() && context->checkFlags(ContextFlags::ActiveDocumentIsWritable);
}

void FramePropertiesCommand::onExecute(Context* context)
{
  const ContextReader reader(context);
  const Sprite* sprite = reader.sprite();
  auto& docPref = Preferences::instance().document(context->activeDocument());
  int base = docPref.timeline.firstFrame();
  app::gen::FrameProperties window;
  SelectedFrames selFrames;

  switch (m_target) {
    case ALL_FRAMES:    selFrames.insert(0, sprite->lastFrame()); break;

    case CURRENT_RANGE: {
      Site site = context->activeSite();
      if (site.inTimeline()) {
        selFrames = site.selectedFrames();
      }
      else {
        selFrames.insert(site.frame());
      }
      break;
    }

    case SPECIFIC_FRAME: selFrames.insert(m_frame - base); break;
  }

  ASSERT(!selFrames.empty());
  if (selFrames.empty())
    return;

  if (selFrames.size() == 1)
    window.frame()->setTextf("%d", selFrames.firstFrame() + base);
  else if (selFrames.ranges() == 1) {
    window.frame()->setTextf("[%d...%d]",
                             selFrames.firstFrame() + base,
                             selFrames.lastFrame() + base);
  }
  else
    window.frame()->setTextf("Multiple Frames");

  window.frlen()->setTextf("%d", sprite->frameDuration(selFrames.firstFrame()));

  // Smart Object timing: which Smart Object (if any) decides each
  // selected frame's duration, and whether the frame keeps its own.
  struct FrameTiming {
    frame_t frame;
    const doc::LayerSmartObject* source;
    int sourceMsecs;
    bool keep;
  };
  std::vector<FrameTiming> timings;
  bool allKeep = true, anyKeep = false;
  int minSrc = INT_MAX, maxSrc = 0, sourced = 0;
  const doc::LayerSmartObject* firstSource = nullptr;
  bool sameSource = true;
  for (frame_t frame : selFrames) {
    int msecs = 0;
    const auto* source = doc::LayerSmartObject::frameDurationSource(sprite, frame, &msecs);
    const bool keep = doc::LayerSmartObject::keepsFrameDuration(sprite, frame);
    timings.push_back({ frame, source, msecs, keep });
    allKeep &= keep;
    anyKeep |= keep;
    if (source) {
      ++sourced;
      minSrc = std::min(minSrc, msecs);
      maxSrc = std::max(maxSrc, msecs);
      if (!firstSource)
        firstSource = source;
      else if (firstSource != source)
        sameSource = false;
    }
  }

  const bool showSmart = (sourced > 0 || anyKeep);
  window.smTimingLabel()->setVisible(showSmart);
  window.smTiming()->setVisible(showSmart);
  window.smKeepSpace()->setVisible(showSmart);
  window.smKeep()->setVisible(showSmart);
  if (sourced == 0)
    window.smTiming()->setText(Strings::frame_properties_sm_timing_none());
  else if (minSrc == maxSrc && sameSource)
    window.smTiming()->setText(Strings::frame_properties_sm_timing_from(minSrc, firstSource->name()));
  else
    window.smTiming()->setText(Strings::frame_properties_sm_timing_varies(minSrc, maxSrc));
  window.smKeep()->setSelected(allKeep);

  // "Plays for": what the selected frames will play/export with, given
  // the duration field and the checkbox (updated while editing).
  auto updatePlaysFor = [&] {
    const int newMsecs = std::clamp(window.frlen()->textInt(), 1, 65535);
    const bool keepTouched = (window.smKeep()->isSelected() != allKeep);
    int lo = INT_MAX, hi = 0, total = 0;
    for (const auto& t : timings) {
      const bool keep = (keepTouched ? window.smKeep()->isSelected() : t.keep);
      const int msecs = (t.source && !keep ? t.sourceMsecs : newMsecs);
      lo = std::min(lo, msecs);
      hi = std::max(hi, msecs);
      total += msecs;
    }
    if (timings.size() == 1)
      window.playsFor()->setText(Strings::frame_properties_plays_for_one(lo));
    else if (lo == hi)
      window.playsFor()->setText(Strings::frame_properties_plays_for_each(lo));
    else
      window.playsFor()->setText(Strings::frame_properties_plays_for_range(lo, hi, total));
    window.layout();
  };
  window.frlen()->Change.connect(updatePlaysFor);
  window.smKeep()->Click.connect(updatePlaysFor);
  updatePlaysFor();
  window.remapWindow();
  window.centerWindow();

  window.openWindowInForeground();
  if (window.closer() == window.ok()) {
    int newMsecs = window.frlen()->textInt();
    const bool keep = window.smKeep()->isSelected();
    const bool keepTouched = (keep != allKeep);

    ContextWriter writer(reader);
    Tx tx(writer, "Frame Duration");
    DocApi api = writer.document()->getApi(tx);

    for (frame_t frame : selFrames)
      api.setFrameDuration(writer.sprite(), frame, newMsecs);

    // Set/clear "keep this duration" on every selected frame, only if
    // the checkbox was changed (a mixed selection is left as it is).
    if (keepTouched) {
      doc::UserData data = writer.sprite()->userData();
      for (frame_t frame : selFrames)
        doc::LayerSmartObject::setKeepsFrameDuration(data, frame, keep);
      // (UserData::operator== ignores properties, so compare the lists.)
      if (doc::LayerSmartObject::keptDurationFrames(data) !=
          doc::LayerSmartObject::keptDurationFrames(writer.sprite()->userData()))
        tx(new cmd::SetUserData(writer.sprite(), data, writer.document()));
    }

    tx.commit();
  }
}

std::string FramePropertiesCommand::onGetFriendlyName() const
{
  switch (m_target) {
    case CURRENT_RANGE: return Strings::commands_FrameProperties_Current();
    case ALL_FRAMES:    return Strings::commands_FrameProperties_All();
  }
  return Command::onGetFriendlyName();
}

Command* CommandFactory::createFramePropertiesCommand()
{
  return new FramePropertiesCommand;
}

} // namespace app
