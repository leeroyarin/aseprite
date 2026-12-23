// Aseprite 2.0
// Copyright (C) 2026 Aseprite 2.0 contributors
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
#include "app/ui/floating_panels.h"
#include "app/ui/main_window.h"
#include "ui/base.h"
#include "ui/widget.h"

#include <string>

namespace app {

// Puts a main window panel in its own window (or back in the main
// window). Usually done by dragging the panel out in Layout >
// Customize; this command is for Lua/MCP, keyboard shortcuts and tests:
//
//   app.command.SeparatePanel{ panel="colorbar" }               -- toggle
//   app.command.SeparatePanel{ panel="timeline", separate=true, x=2000, y=100 }
//   app.command.SeparatePanel{ panel="toolbar", separate=false, side="left" }
class SeparatePanelCommand : public Command {
public:
  SeparatePanelCommand() : Command(CommandId::SeparatePanel()) {}

protected:
  bool onNeedsParams() const override { return true; }

  void onLoadParams(const Params& params) override
  {
    m_panel = params.get("panel");
    m_separate = params.get("separate");
    m_side = params.get("side");
    m_hasPos = params.has_param("x") && params.has_param("y");
    m_x = params.get_as<int>("x");
    m_y = params.get_as<int>("y");
  }

  bool onEnabled(Context* context) override
  {
    return context->isUIAvailable() && App::instance()->mainWindow() &&
           App::instance()->mainWindow()->floatingPanels();
  }

  bool onChecked(Context* context) override
  {
    FloatingPanels* floating = panels();
    return floating && floating->isFloating(floating->panel(m_panel));
  }

  void onExecute(Context* context) override
  {
    FloatingPanels* floating = panels();
    if (!floating)
      return;
    ui::Widget* panel = floating->panel(m_panel);
    if (!panel)
      return;

    bool separate = !floating->isFloating(panel); // toggle
    if (m_separate == "true" || m_separate == "1")
      separate = true;
    else if (m_separate == "false" || m_separate == "0")
      separate = false;

    if (separate) {
      if (m_hasPos)
        floating->floatPanel(panel, gfx::Point(m_x, m_y));
      else
        floating->floatPanel(panel);
    }
    else {
      int side = 0;
      if (m_side == "left")
        side = ui::LEFT;
      else if (m_side == "right")
        side = ui::RIGHT;
      else if (m_side == "top")
        side = ui::TOP;
      else if (m_side == "bottom")
        side = ui::BOTTOM;
      floating->dockBack(panel, side);
    }
  }

private:
  static FloatingPanels* panels()
  {
    MainWindow* mainWindow = App::instance()->mainWindow();
    return (mainWindow ? mainWindow->floatingPanels() : nullptr);
  }

  std::string m_panel;
  std::string m_separate;
  std::string m_side;
  bool m_hasPos = false;
  int m_x = 0;
  int m_y = 0;
};

Command* CommandFactory::createSeparatePanelCommand()
{
  return new SeparatePanelCommand;
}

} // namespace app
