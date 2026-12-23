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

// File > Export > Export Character Animation: the Export Sprite Sheet dialog
// with the "Character (Base-Variant)" JSON data format selected and both the
// image and the JSON data enabled. See docs/aseprite2/PLAN.md ("Character
// JSON sprite-sheet format").
class ExportCharacterAnimationCommand : public ExportSpriteSheetCommand {
public:
  ExportCharacterAnimationCommand();

protected:
  void onResetValues() override;
  void onExecute(Context* context) override;
  std::string dialogTitle() const override;
};

ExportCharacterAnimationCommand::ExportCharacterAnimationCommand()
  : ExportSpriteSheetCommand(CommandId::ExportCharacterAnimation())
{
}

void ExportCharacterAnimationCommand::onResetValues()
{
  ExportSpriteSheetCommand::onResetValues();
  params().dataFormat(SpriteSheetDataFormat::CharacterJson);
}

void ExportCharacterAnimationCommand::onExecute(Context* context)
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

std::string ExportCharacterAnimationCommand::dialogTitle() const
{
  return Strings::export_sprite_sheet_character_title();
}

Command* CommandFactory::createExportCharacterAnimationCommand()
{
  return new ExportCharacterAnimationCommand;
}

} // namespace app
