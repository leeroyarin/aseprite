// Aseprite 2.0
// Copyright (C) 2026 Aseprite 2.0 contributors
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "app/commands/cmd_export_sprite_sheet.h"
#include "app/commands/command_ids.h"
#include "app/context.h"
#include "app/doc.h"
#include "app/i18n/strings.h"
#include "app/pref/preferences.h"
#include "base/fs.h"

namespace app {

// File > Export > Export Special Effect: the Export Sprite Sheet dialog with
// the "Effect (Base-Variant)" JSON data format selected and both the image and
// the JSON data enabled. The effect's center is placed on the character's
// animation pivot by Merge Character Effects. See docs/aseprite2/PLAN.md.
class ExportSpecialEffectCommand : public ExportSpriteSheetCommand {
public:
  ExportSpecialEffectCommand();

protected:
  void onResetValues() override;
  void onExecute(Context* context) override;
  std::string dialogTitle() const override;
};

ExportSpecialEffectCommand::ExportSpecialEffectCommand()
  : ExportSpriteSheetCommand(CommandId::ExportSpecialEffect())
{
}

void ExportSpecialEffectCommand::onResetValues()
{
  ExportSpriteSheetCommand::onResetValues();
  params().dataFormat(SpriteSheetDataFormat::EffectJson);
}

void ExportSpecialEffectCommand::onExecute(Context* context)
{
  // Output files the sprite's last sprite-sheet export used, else
  // "<sprite>.png" / "<sprite>.json" next to the sprite.
  if (const Doc* doc = context->activeDocument()) {
    auto& docPref = Preferences::instance().document(doc);
    auto& defPref = (docPref.spriteSheet.defined() ? docPref :
                                                     Preferences::instance().document(nullptr));
    auto& params = this->params();
    if (!params.textureFilename.isSet() && defPref.spriteSheet.textureFilename().empty())
      params.textureFilename(base::replace_extension(doc->filename(), "png"));
    if (!params.dataFilename.isSet() && defPref.spriteSheet.dataFilename().empty())
      params.dataFilename(base::replace_extension(doc->filename(), "json"));
  }
  ExportSpriteSheetCommand::onExecute(context);
}

std::string ExportSpecialEffectCommand::dialogTitle() const
{
  return Strings::export_sprite_sheet_effect_title();
}

Command* CommandFactory::createExportSpecialEffectCommand()
{
  return new ExportSpecialEffectCommand;
}

} // namespace app
