// Aseprite
// Copyright (C) 2019-2024  Igara Studio S.A.
// Copyright (C) 2001-2018  David Capello
//
// This program is distributed under the terms of
// the End-User License Agreement for Aseprite.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "app/app.h"
#include "app/cmd/shift_masked_cel.h"
#include "app/commands/cmd_move_mask.h"
#include "app/commands/command.h"
#include "app/commands/params.h"
#include "app/context_access.h"
#include "app/doc_api.h"
#include "app/i18n/strings.h"
#include "app/modules/gui.h"
#include "app/tx.h"
#include "app/ui/doc_view.h"
#include "app/ui/editor/editor.h"
#include "app/ui_context.h"
#include "app/util/layer_utils.h"
#include "doc/cel.h"
#include "doc/layer.h"
#include "doc/mask.h"

namespace app {

MoveMaskCommand::MoveMaskCommand() : Command(CommandId::MoveMask())
{
}

void MoveMaskCommand::onLoadParams(const Params& params)
{
  std::string target = params.get("target");
  if (target == "boundaries")
    m_target = Boundaries;
  else if (target == "content")
    m_target = Content;

  if (params.has_param("wrap"))
    m_wrap = params.get_as<bool>("wrap");
  else
    m_wrap = false;

  m_moveThing.onLoadParams(params);
}

bool MoveMaskCommand::onEnabled(Context* context)
{
  switch (m_target) {
    case Boundaries:
      return context->checkFlags(ContextFlags::HasActiveDocument | ContextFlags::HasVisibleMask);

    case Content:
      if (m_wrap) {
        if (!context->checkFlags(ContextFlags::ActiveDocumentIsWritable |
                                 ContextFlags::HasVisibleMask)) {
          return false;
        }
        const Site site = context->activeSite();
        if (site.sprite() && site.range().enabled()) {
          for (doc::Cel* c : get_unique_cels_to_edit_pixels_expanded(site.sprite(), site.range())) {
            if (c && c->image() && c->layer() && !c->layer()->isTilemap())
              return true;
          }
          return false;
        }
        return context->checkFlags(ContextFlags::HasActiveImage |
                                   ContextFlags::ActiveLayerIsEditable) &&
               !context->checkFlags(ContextFlags::ActiveLayerIsTilemap) &&
               !context->checkFlags(ContextFlags::ActiveLayerIsSmartObject) &&
               !context->checkFlags(ContextFlags::ActiveLayerIsReference);
      }
      else {
        auto editor = Editor::activeEditor();
        if (editor == nullptr ||
            !context->checkFlags(ContextFlags::HasActiveDocument | ContextFlags::HasVisibleMask)) {
          return false;
        }
        const Site site = context->activeSite();
        if (site.sprite() && site.range().enabled()) {
          for (doc::Cel* c : get_unique_cels_to_edit_pixels_expanded(site.sprite(), site.range())) {
            if (c && c->image())
              return true;
          }
          return false;
        }
        return context->checkFlags(ContextFlags::HasActiveImage);
      }
  }

  return false;
}

void MoveMaskCommand::onExecute(Context* context)
{
  if (m_moveThing.quantity <= 0)
    return;

  gfx::Point delta = m_moveThing.getDelta(context);
  if (delta == gfx::Point(0, 0))
    return;

  const auto& moveString = m_moveThing.getFriendlyString();

  switch (m_target) {
    case Boundaries: {
      ContextWriter writer(context);
      Doc* document(writer.document());
      {
        Tx tx(writer,
              Strings::commands_MoveMask(Strings::commands_MoveMask_Boundaries(), moveString),
              DoesntModifyDocument);
        gfx::Point pt = document->mask()->bounds().origin();
        document->getApi(tx).setMaskPosition(pt.x + delta.x, pt.y + delta.y);
        tx.commit();
      }

      update_screen_for_document(document);
      break;
    }

    case Content:
      if (m_wrap) {
        ContextWriter writer(context);
        const Site& site = writer.site();
        doc::CelList cels;
        if (site.sprite() && site.range().enabled()) {
          for (doc::Cel* c : get_unique_cels_to_edit_pixels_expanded(site.sprite(), site.range())) {
            if (c && c->image() && c->layer() && !c->layer()->isTilemap())
              cels.push_back(c);
          }
        }
        else if (writer.cel() && writer.cel()->image() && writer.layer() &&
                 !writer.layer()->isTilemap() && writer.layer()->canEditPixels()) {
          cels.push_back(writer.cel());
        }

        if (!cels.empty()) {
          Tx tx(writer,
                Strings::commands_MoveMask(Strings::commands_MoveMask_Content(), moveString));
          for (doc::Cel* cel : cels)
            tx(new cmd::ShiftMaskedCel(cel, delta.x, delta.y));
          tx.commit();
        }
        update_screen_for_document(writer.document());
      }
      else {
        auto editor = Editor::activeEditor();
        editor->startSelectionTransformation(delta, 0.0);
      }
      break;
  }
}

std::string MoveMaskCommand::onGetFriendlyName() const
{
  std::string content;
  switch (m_target) {
    case Boundaries: content = Strings::commands_MoveMask_Boundaries(); break;
    case Content:    content = Strings::commands_MoveMask_Content(); break;
  }
  return Strings::commands_MoveMask(content, m_moveThing.getFriendlyString());
}

Command* CommandFactory::createMoveMaskCommand()
{
  return new MoveMaskCommand;
}

} // namespace app
