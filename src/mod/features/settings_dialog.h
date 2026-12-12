#pragma once

// The Mod Settings pages' help popups, shown in the game's own message box so that they look like its other dialogs.

#include <unity/core.h>

#include <functional>
#include <string>

struct ModDialog {
  std::string title, text;
  // A second button beside Close, when it has a name. What `action` returns is a problem to tell the player about, in
  // a dialog of its own; empty when all went well.
  std::string                  action_label;
  bool                         action_enabled = true;
  std::function<std::string()> action;
};

// Opens the dialog over the Settings screen that `row`, a component of one of its rows, is on. False when a panel or
// another dialog is open, or the game has no message box.
bool OpenModDialog(unity::Component* row, ModDialog dialog);
// Follows the dialog until the game has hidden it.
void ModDialogFrame();
