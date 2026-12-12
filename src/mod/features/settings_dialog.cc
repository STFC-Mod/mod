// The help popups of the Mod Settings pages, opened by features/settings.cc. The game's message box shows the text and
// the buttons; this file fills it in, makes it taller for a long text, and puts it back for the game's next message.
#include "features/settings_dialog.h"

#include "features/settings_panel.h"

#include "game/settings.h"
#include "game/ui.h"

#include <spdlog/spdlog.h>
#include <unity/input.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kCloseModDialog = "CLOSE";

// A part of the message box, and where the game had it.
struct ModDialogPart {
  il2cpp::GcHandle rect;
  unity::Vector2   size, position;
};

struct ShownModDialog {
  std::optional<ModDialog>              dialog;
  il2cpp::GcHandle                      settings, view;
  std::chrono::steady_clock::time_point opened;
  bool                                  seen = false, answered = false;
  // The box, the area its text scrolls in and its title, while the dialog shows.
  ModDialogPart panel, viewport, title;
  float         extra = 0.0f;
  // The texts shown as they are.
  std::vector<il2cpp::GcHandle> texts;
};
ShownModDialog shown_mod_dialog;
// A problem to show once the keys that closed the last dialog are released, and the Settings screen to show it over.
std::optional<ModDialog> next_mod_dialog;
il2cpp::GcHandle         next_mod_dialog_settings;
// Made once and filled in again for every dialog.
il2cpp::GcHandle mod_dialog_context;

MessageBoxContext* ModDialogContext()
{
  auto* context = mod_dialog_context.Get<MessageBoxContext>();
  if (!unity::Alive(context)) {
    context            = MessageBoxContext::New();
    mod_dialog_context = il2cpp::GcHandle::Strong(context);
  }
  return context;
}

// --- Filling in the box ---

GenericButtonContext* ModDialogButton(std::string_view label, GenericButtonContext::Appearance appearance)
{
  auto* button = il2cpp::New<GenericButtonContext>();
  if (button) {
    button->SetMainText(LocaleTextContext::New(label));
    button->SetAppearance(appearance);
    button->SetInteractable(true);
  }
  return button;
}

// The game's locale has no entry for the mod's texts, so they are set on the labels themselves.
void ShowModDialogText(TextLocalizer* label, std::string_view text)
{
  if (!unity::Alive(label))
    return;
  label->OverrideLocalizedText(il2cpp::NewString(text));
  shown_mod_dialog.texts.push_back(il2cpp::GcHandle::Weak(label));
}

ModDialogPart ModDialogPartOf(unity::RectTransform* rect)
{
  return rect ? ModDialogPart{il2cpp::GcHandle::Weak(rect), rect->sizeDelta(), rect->anchoredPosition()}
              : ModDialogPart{};
}

unity::RectTransform* RectOf(il2cpp::Object* component)
{ return static_cast<unity::RectTransform*>(component->As<unity::Component>()->transform()); }

void FillModDialog(MessageBoxViewController* view)
{
  shown_mod_dialog.view = il2cpp::GcHandle::Weak(view);
  ShowModDialogText(view->title(), shown_mod_dialog.dialog->title);
  ShowModDialogText(view->text(), shown_mod_dialog.dialog->text);
  if (auto* button = view->leftButton(); unity::Alive(button))
    ShowModDialogText(button->mainText(), kCloseModDialog);
  if (auto* button = view->rightButton(); unity::Alive(button) && !shown_mod_dialog.dialog->action_label.empty()) {
    ShowModDialogText(button->mainText(), shown_mod_dialog.dialog->action_label);
    // The box makes new buttons for every message, so this one stays disabled only for this.
    if (!shown_mod_dialog.dialog->action_enabled)
      button->OverrideInteractable(false);
  }

  // The box is the part directly on the dialog's canvas that the text is in.
  auto* viewport = view->viewport();
  auto* root     = view->transform();
  auto* panel    = static_cast<unity::Transform*>(viewport);
  while (panel && panel->parent() != root)
    panel = panel->parent();
  if (!panel || !unity::Alive(view->title()) || !unity::Alive(view->text()))
    return;
  shown_mod_dialog.panel    = ModDialogPartOf(static_cast<unity::RectTransform*>(panel));
  shown_mod_dialog.viewport = ModDialogPartOf(viewport);
  shown_mod_dialog.title    = ModDialogPartOf(RectOf(view->title()));
}

// --- Size ---

// Keeps `part` as far below the top of the box as it was, when the box is `extra` taller around its centre and the
// part itself is `taller`. The game anchors the title and the text to the middle of the box.
void PlaceModDialogPart(const ModDialogPart& part, float extra, float taller)
{
  auto* rect = part.rect.Get<unity::RectTransform>();
  rect->SetSizeDelta({part.size.x, part.size.y + taller});
  rect->SetAnchoredPosition(
      {part.position.x, part.position.y + extra * (1.0f - rect->anchorMax().y) - taller * (1.0f - rect->pivot().y)});
}

// Makes the box as tall as its text needs, up to the height of the screen; a longer text still scrolls.
void SizeModDialog(MessageBoxViewController* view)
{
  // Above and below the text in the area it scrolls in, and above and below the box.
  constexpr float kTextMargin = 60.0f, kScreenMargin = 70.0f;
  auto*           panel = shown_mod_dialog.panel.rect.Get<unity::RectTransform>();
  if (!unity::Alive(panel) || !unity::Alive(shown_mod_dialog.viewport.rect.Get())
      || !unity::Alive(shown_mod_dialog.title.rect.Get()) || !unity::Alive(view->text()))
    return;
  const float room   = RectOf(view)->rect().height - shown_mod_dialog.panel.size.y - kScreenMargin;
  const float needed = RectOf(view->text())->rect().height + kTextMargin - shown_mod_dialog.viewport.size.y;
  const float extra  = std::clamp(needed, 0.0f, std::max(room, 0.0f));
  if (std::abs(extra - shown_mod_dialog.extra) < 0.5f)
    return;
  shown_mod_dialog.extra = extra;
  panel->SetSizeDelta({shown_mod_dialog.panel.size.x, shown_mod_dialog.panel.size.y + extra});
  PlaceModDialogPart(shown_mod_dialog.viewport, extra, extra);
  PlaceModDialogPart(shown_mod_dialog.title, extra, 0.0f);
}

// --- Closing ---

void CloseModDialog()
{
  for (const auto* part : {&shown_mod_dialog.panel, &shown_mod_dialog.viewport, &shown_mod_dialog.title})
    if (auto* rect = part->rect.Get<unity::RectTransform>(); unity::Alive(rect)) {
      rect->SetSizeDelta(part->size);
      rect->SetAnchoredPosition(part->position);
    }
  for (const auto& text : shown_mod_dialog.texts)
    if (auto* label = text.Get<TextLocalizer>(); unity::Alive(label))
      label->ClearTextOverride();
  shown_mod_dialog = {};
  DropModPanelKeys();
}

void AnswerModDialog(MessageBoxResult result)
{
  if (result == MessageBoxResult::None || std::exchange(shown_mod_dialog.answered, true))
    return;
  if (result != MessageBoxResult::Right || !shown_mod_dialog.dialog->action_enabled || !shown_mod_dialog.dialog->action)
    return;
  if (auto problem = shown_mod_dialog.dialog->action(); !problem.empty()) {
    next_mod_dialog          = ModDialog{.title = shown_mod_dialog.dialog->title, .text = std::move(problem)};
    next_mod_dialog_settings = il2cpp::GcHandle::Weak(shown_mod_dialog.settings.Get());
  }
}

void OpenNextModDialog()
{
  auto* settings = next_mod_dialog_settings.Get<unity::Component>();
  if (!unity::Alive(settings) || OpenModDialog(settings, *next_mod_dialog))
    next_mod_dialog.reset();
}
} // namespace

bool OpenModDialog(unity::Component* row, ModDialog dialog)
{
  auto* transform = row->transform();
  auto* settings  = transform ? transform->FindInParents<GameSettingsViewController>() : nullptr;
  auto* context   = ModDialogContext();
  if (!settings || !context || shown_mod_dialog.dialog || !TakeModPanelKeys(settings))
    return false;
  const bool has_action = !dialog.action_label.empty();
  context->SetTitle(LocaleTextContext::New(dialog.title));
  context->SetDescription(LocaleTextContext::New(dialog.text));
  context->SetShowExitButton(true);
  context->SetCustomButtons(ModDialogButton(kCloseModDialog, GenericButtonContext::Appearance::Secondary),
                            has_action ? ModDialogButton(dialog.action_label, GenericButtonContext::Appearance::Primary)
                                       : nullptr);
  shown_mod_dialog.dialog   = std::move(dialog);
  shown_mod_dialog.settings = il2cpp::GcHandle::Weak(settings);
  shown_mod_dialog.opened   = std::chrono::steady_clock::now();
  GameMessageBox::Show(context);
  return true;
}

void ModDialogFrame()
{
  if (!shown_mod_dialog.dialog) {
    if (next_mod_dialog)
      OpenNextModDialog();
    return;
  }
  const bool late    = std::chrono::steady_clock::now() - shown_mod_dialog.opened > std::chrono::seconds(5);
  auto*      context = mod_dialog_context.Get<MessageBoxContext>();
  auto*      view    = shown_mod_dialog.view.Get<MessageBoxViewController>();
  if (!view) {
    view = GameMessageBox::Showing(context);
    if (!view) {
      if (late) {
        spdlog::warn("[ModSettings] the game did not show a help popup");
        CloseModDialog();
      }
      return;
    }
    FillModDialog(view);
  }
  if (!unity::Alive(view))
    return CloseModDialog();
  const bool bound      = view->Context() == context;
  const bool visible    = bound && CanvasController::Shows(view);
  shown_mod_dialog.seen = shown_mod_dialog.seen || visible;
  // Until the box is on screen, it still has the answer to its last message.
  if (shown_mod_dialog.seen)
    AnswerModDialog(view->result());
  if (!bound || (!visible && (shown_mod_dialog.seen || late)))
    return CloseModDialog();
  SizeModDialog(view);
  if (!ModPanelKeysReady() || shown_mod_dialog.answered || !unity::Key::Down(unity::KeyCode::Escape))
    return;
  if (auto* exit = view->exitButton(); unity::Alive(exit))
    if (auto* button = exit->UnityButton(); unity::Alive(button))
      button->Press();
}
