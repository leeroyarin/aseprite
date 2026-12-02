// Aseprite
// Copyright (C) 2019-2023  Igara Studio S.A.
// Copyright (C) 2018  David Capello
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "app/app.h"
#include "app/cmd/clear_mask.h"
#include "app/cmd/trim_cel.h"
#include "app/color_utils.h"
#include "app/commands/command.h"
#include "app/context_access.h"
#include "app/i18n/strings.h"
#include "app/pref/preferences.h"
#include "app/tx.h"
#include "app/ui/editor/editor.h"
#include "app/util/expand_cel_canvas.h"
#include "app/util/layer_utils.h"
#include "doc/algorithm/fill_selection.h"
#include "doc/algorithm/stroke_selection.h"
#include "doc/cel.h"
#include "doc/layer.h"
#include "doc/mask.h"
#include "doc/object.h"
#include "doc/sprite.h"

namespace app {

class FillCommand : public Command {
public:
  enum Type { Fill, Stroke };
  FillCommand(Type type);

protected:
  bool onEnabled(Context* ctx) override;
  void onExecute(Context* ctx) override;

private:
  Type m_type;
};

FillCommand::FillCommand(Type type)
  : Command(type == Stroke ? CommandId::Stroke() : CommandId::Fill())
  , m_type(type)
{
}

bool FillCommand::onEnabled(Context* ctx)
{
  if (ctx->checkFlags(ContextFlags::ActiveDocumentIsWritable | ContextFlags::ActiveLayerIsVisible |
                      ContextFlags::ActiveLayerIsEditable | ContextFlags::ActiveLayerIsImage) &&
      !ctx->checkFlags(ContextFlags::ActiveLayerIsReference) &&
      !ctx->checkFlags(ContextFlags::ActiveLayerIsSmartObject)) {
    return true;
  }
  auto* editor = Editor::activeEditor();
  if (editor && editor->isMovingPixels()) {
    return true;
  }
  if (ctx->checkFlags(ContextFlags::ActiveDocumentIsWritable)) {
    const Site site = ctx->activeSite();
    if (site.sprite() && site.range().enabled()) {
      view::RealRange range = site.range();
      expand_range_groups(site.sprite(), range);
      for (doc::Layer* lay : range.selectedLayers()) {
        if (lay && lay->isImage() && lay->canEditPixels())
          return true;
      }
    }
  }
  return false;
}

void FillCommand::onExecute(Context* ctx)
{
  ContextWriter writer(ctx);
  const Site& site = writer.site();
  Doc* doc = site.document();
  Sprite* sprite = site.sprite();
  Mask* mask = doc ? doc->mask() : nullptr;
  if (!doc || !sprite || !mask || !doc->isMaskVisible())
    return;

  Preferences& pref = Preferences::instance();
  auto runOnLayer = [&](Tx& tx, const Site& targetSite, doc::Layer* targetLayer) {
    doc::color_t color;
    if (targetSite.tilemapMode() == TilemapMode::Tiles)
      color = pref.colorBar.fgTile();
    else
      color = color_utils::color_for_layer(pref.colorBar.fgColor(), targetLayer);

    doc::ObjectId celId = doc::NullId;
    {
      ExpandCelCanvas expand(targetSite, targetLayer, TiledMode::NONE, tx, ExpandCelCanvas::None);

      gfx::Region rgn(sprite->bounds() | mask->bounds());
      expand.validateDestCanvas(rgn);

      if (const doc::Cel* cel = expand.getCel())
        celId = cel->id();

      gfx::Rect imageBounds(expand.getCel()->position(), expand.getDestCanvas()->size());
      doc::Grid grid = targetSite.grid();

      if (targetSite.tilemapMode() == TilemapMode::Tiles)
        imageBounds = grid.tileToCanvas(imageBounds);

      if (m_type == Stroke) {
        doc::algorithm::stroke_selection(
          expand.getDestCanvas(),
          imageBounds,
          mask,
          color,
          (targetSite.tilemapMode() == TilemapMode::Tiles ? &grid : nullptr));
      }
      else {
        doc::algorithm::fill_selection(
          expand.getDestCanvas(),
          imageBounds,
          mask,
          color,
          (targetSite.tilemapMode() == TilemapMode::Tiles ? &grid : nullptr));
      }

      expand.commit();
    }

    doc::Cel* afterCel = (celId != doc::NullId ? doc::get<doc::Cel>(celId) : targetSite.cel());
    if (afterCel && targetSite.shouldTrimCel(afterCel))
      tx(new cmd::TrimCel(afterCel));
  };

  const std::string cmdTitle = (m_type == Stroke ? Strings::commands_Stroke() :
                                                   Strings::commands_Fill());

  if (site.range().enabled()) {
    doc::CelList cels = get_unique_cels_to_edit_pixels_expanded(sprite, site.range());
    if (cels.empty())
      return;

    Tx tx(writer, cmdTitle);
    for (doc::Cel* cel : cels) {
      Site celSite = site;
      celSite.layer(cel->layer());
      celSite.frame(cel->frame());
      if (!cel->layer()->isTilemap())
        celSite.tilemapMode(TilemapMode::Pixels);
      runOnLayer(tx, celSite, cel->layer());
    }
    tx.commit();
  }
  else {
    Layer* layer = site.layer();
    if (!layer || !layer->isImage() || layer->isSmartObject() || !layer->canEditPixels())
      return;

    Tx tx(writer, cmdTitle);
    runOnLayer(tx, site, layer);
    tx.commit();
  }

  doc->notifyGeneralUpdate();
}

Command* CommandFactory::createFillCommand()
{
  return new FillCommand(FillCommand::Fill);
}

Command* CommandFactory::createStrokeCommand()
{
  return new FillCommand(FillCommand::Stroke);
}

} // namespace app
