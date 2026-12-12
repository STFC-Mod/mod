// The popups of the Mod Settings pages, opened by features/settings.cc, features/settings_text_entry.cc and
// features/settings_shortcut_editor.cc. The game's message box gives them its frame, title, X and buttons; this file
// fills it in, sizes it to its content, and puts it back for the game's next message.
#include "features/settings_dialog.h"

#include "settings/native_boolean_callback.h"

#include "game/settings.h"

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
// --- Keyboard ---

// What the open popup switched off, put back once it has closed.
struct ModDialogHold {
  bool             open = false, opening = false, held = false;
  il2cpp::GcHandle back, events;
  bool             back_enabled = false, navigation = false;
};
ModDialogHold mod_dialog_hold;

void HoldModDialogKeys(GameSettingsViewController* settings)
{
  mod_dialog_hold.held = true;
  unity::Key::HoldInput(true);
  if (auto* back = settings->backButton(); unity::Alive(back)) {
    mod_dialog_hold.back         = il2cpp::GcHandle::Weak(back);
    mod_dialog_hold.back_enabled = back->enabled();
    back->SetEnabled(false);
  }
  // Enter would otherwise also press whichever button was clicked last.
  if (auto* events = unity::EventSystem::current()) {
    mod_dialog_hold.events     = il2cpp::GcHandle::Weak(events);
    mod_dialog_hold.navigation = events->sendNavigationEvents();
    events->SetSendNavigationEvents(false);
  }
}

void ReleaseModDialogKeys()
{
  if (auto* back = mod_dialog_hold.back.Get<unity::Behaviour>(); unity::Alive(back))
    back->SetEnabled(mod_dialog_hold.back_enabled);
  if (auto* events = mod_dialog_hold.events.Get<unity::EventSystem>(); unity::Alive(events))
    events->SetSendNavigationEvents(mod_dialog_hold.navigation);
  mod_dialog_hold = {};
  unity::Key::HoldInput(false);
}

bool TakeModDialogKeys(GameSettingsViewController* settings)
{
  if (mod_dialog_hold.open || mod_dialog_hold.held)
    return false;
  HoldModDialogKeys(settings);
  mod_dialog_hold.open    = true;
  mod_dialog_hold.opening = true;
  return true;
}

bool ModDialogKeysReady()
{
  if (mod_dialog_hold.opening && !unity::Key::AnyPressed())
    mod_dialog_hold.opening = false;
  return !mod_dialog_hold.opening;
}

void DropModDialogKeys()
{ mod_dialog_hold.open = false; }

// --- State ---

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
  // The content of the mod's own, the box's grid of buttons with the cells it had, and the buttons below the content.
  il2cpp::GcHandle                                      body, grid;
  unity::Vector2                                        cell;
  int32_t                                               columns = 0;
  std::vector<std::pair<std::string, il2cpp::GcHandle>> buttons;
};
ShownModDialog                     shown_mod_dialog;
mod_settings::NativeCallback<void> mod_dialog_click;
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

GenericButtonContext* NewModDialogButton(std::string_view label, GenericButtonContext::Appearance appearance)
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

// The help's text and the buttons the game made for it.
void FillModDialogText(MessageBoxViewController* view)
{
  const auto& dialog = *shown_mod_dialog.dialog;
  ShowModDialogText(view->text(), dialog.text);
  if (auto* button = view->leftButton(); unity::Alive(button))
    ShowModDialogText(button->mainText(), kCloseModDialog);
  if (auto* button = view->rightButton(); unity::Alive(button) && !dialog.action_label.empty()) {
    ShowModDialogText(button->mainText(), dialog.action_label);
    // The box makes new buttons for every message, so this one stays disabled only for this.
    if (!dialog.action_enabled)
      button->OverrideInteractable(false);
  }
}

// The content's own buttons, in place of the two the game made. They share the width of the box.
bool AddModDialogButtons(MessageBoxViewController* view)
{
  constexpr float kRoom = 770.0f, kGap = 13.0f, kWidest = 370.0f;
  auto*           grid = view->buttonContainer();
  if (!grid)
    return false;
  for (auto* button : {view->leftButton(), view->rightButton()})
    if (unity::Alive(button))
      button->As<unity::Component>()->gameObject()->SetActive(false);
  const auto& buttons      = shown_mod_dialog.dialog->buttons;
  const auto  count        = static_cast<float>(buttons.size());
  shown_mod_dialog.grid    = il2cpp::GcHandle::Weak(grid);
  shown_mod_dialog.cell    = grid->cellSize();
  shown_mod_dialog.columns = grid->constraintCount();
  const unity::Vector2 cell{std::min(kWidest, (kRoom - kGap * (count - 1.0f)) / count), shown_mod_dialog.cell.y};
  grid->SetConstraintCount(static_cast<int32_t>(buttons.size()));
  grid->SetCellSize(cell);
  for (const auto& button : buttons) {
    auto* widget = AddDialogButton(grid->transform(), button, {cell.x, 60.0f}, {0.0f, 0.0f});
    if (!widget)
      return false;
    shown_mod_dialog.buttons.emplace_back(button.id, il2cpp::GcHandle::Weak(widget));
  }
  return true;
}

// Puts the dialog's own content where the text was.
bool BuildModDialog(MessageBoxViewController* view)
{
  auto* viewport = view->viewport();
  auto* target   = view->text()->Target();
  auto* text     = target ? target->As<unity::TMP_Text>() : nullptr;
  auto* font     = text ? text->font() : nullptr;
  auto* body = font ? AddDialogPart(viewport->parent(), "CommunityMod_Dialog", {kModDialogWidth, 0.0f}, {}) : nullptr;
  if (!body)
    return false;
  shown_mod_dialog.body = il2cpp::GcHandle::Weak(body);
  // The text's area is anchored to the middle of the box; the content hangs from the same place below its top.
  body->GetComponent<unity::RectTransform>()->Place(
      {0.5f, 1.0f}, {0.5f, 1.0f}, {0.5f, 0.5f}, {kModDialogWidth, 0.0f},
      {shown_mod_dialog.viewport.position.x,
       shown_mod_dialog.viewport.position.y - shown_mod_dialog.panel.size.y * 0.5f});
  viewport->gameObject()->SetActive(false);
  return AddModDialogButtons(view) && shown_mod_dialog.dialog->build(body->transform(), font);
}

// False when the box is not as expected.
bool FillModDialog(MessageBoxViewController* view)
{
  shown_mod_dialog.view = il2cpp::GcHandle::Weak(view);
  ShowModDialogText(view->title(), shown_mod_dialog.dialog->title);
  const bool content = static_cast<bool>(shown_mod_dialog.dialog->build);
  if (!content)
    FillModDialogText(view);

  // The box is the part directly on the dialog's canvas that the text is in.
  auto* viewport = view->viewport();
  auto* root     = view->transform();
  auto* panel    = static_cast<unity::Transform*>(viewport);
  while (panel && panel->parent() != root)
    panel = panel->parent();
  // A help popup is still readable at the size the box has.
  if (!panel || !unity::Alive(view->title()) || !unity::Alive(view->text()))
    return !content;
  shown_mod_dialog.panel    = ModDialogPartOf(static_cast<unity::RectTransform*>(panel));
  shown_mod_dialog.viewport = ModDialogPartOf(viewport);
  shown_mod_dialog.title    = ModDialogPartOf(RectOf(view->title()));
  return !content || BuildModDialog(view);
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

// Makes the box as tall as its content or text needs, up to the height of the screen; a longer text still scrolls.
void SizeModDialog(MessageBoxViewController* view)
{
  // Above and below the text in the area it scrolls in, and above and below the box.
  constexpr float kTextMargin = 60.0f, kScreenMargin = 70.0f;
  auto*           panel = shown_mod_dialog.panel.rect.Get<unity::RectTransform>();
  if (!unity::Alive(panel) || !unity::Alive(shown_mod_dialog.viewport.rect.Get())
      || !unity::Alive(shown_mod_dialog.title.rect.Get()) || !unity::Alive(view->text()))
    return;
  const float room   = RectOf(view)->rect().height - shown_mod_dialog.panel.size.y - kScreenMargin;
  const bool  own    = static_cast<bool>(shown_mod_dialog.dialog->build);
  const float height = own ? shown_mod_dialog.dialog->height : RectOf(view->text())->rect().height + kTextMargin;
  const float needed = height - shown_mod_dialog.viewport.size.y;
  const float extra  = std::min(own ? needed : std::max(needed, 0.0f), std::max(room, 0.0f));
  if (std::abs(extra - shown_mod_dialog.extra) < 0.5f)
    return;
  shown_mod_dialog.extra = extra;
  panel->SetSizeDelta({shown_mod_dialog.panel.size.x, shown_mod_dialog.panel.size.y + extra});
  PlaceModDialogPart(shown_mod_dialog.viewport, extra, extra);
  PlaceModDialogPart(shown_mod_dialog.title, extra, 0.0f);
}

// --- Closing ---

// Puts the box back as the game had it.
void ForgetModDialog()
{
  if (auto* body = shown_mod_dialog.body.Get<unity::GameObject>(); unity::Alive(body)) {
    body->SetActive(false);
    unity::Destroy(body);
    if (auto* viewport = shown_mod_dialog.viewport.rect.Get<unity::RectTransform>(); unity::Alive(viewport))
      viewport->gameObject()->SetActive(true);
  }
  for (const auto& [id, button] : shown_mod_dialog.buttons)
    if (auto* widget = button.Get<unity::Component>(); unity::Alive(widget)) {
      widget->gameObject()->SetActive(false);
      unity::Destroy(widget->gameObject());
    }
  if (auto* grid = shown_mod_dialog.grid.Get<unity::GridLayoutGroup>(); unity::Alive(grid)) {
    grid->SetCellSize(shown_mod_dialog.cell);
    grid->SetConstraintCount(shown_mod_dialog.columns);
  }
  for (const auto* part : {&shown_mod_dialog.panel, &shown_mod_dialog.viewport, &shown_mod_dialog.title})
    if (auto* rect = part->rect.Get<unity::RectTransform>(); unity::Alive(rect)) {
      rect->SetSizeDelta(part->size);
      rect->SetAnchoredPosition(part->position);
    }
  for (const auto& text : shown_mod_dialog.texts)
    if (auto* label = text.Get<TextLocalizer>(); unity::Alive(label))
      label->ClearTextOverride();
  const auto closed = std::move(shown_mod_dialog.dialog->closed);
  shown_mod_dialog  = {};
  DropModDialogKeys();
  if (closed)
    closed();
}

void ModDialogClick(Il2CppObject* button, const MethodInfo*)
{
  if (shown_mod_dialog.dialog && shown_mod_dialog.dialog->click && ModDialogReady())
    shown_mod_dialog.dialog->click(static_cast<LocaleTextContext*>(button)->Identifier());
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
  if (!settings || !context || shown_mod_dialog.dialog || !TakeModDialogKeys(settings))
    return false;
  const bool two_buttons = dialog.build || !dialog.action_label.empty();
  context->SetTitle(LocaleTextContext::New(dialog.title));
  context->SetDescription(LocaleTextContext::New(dialog.text));
  context->SetShowExitButton(true);
  context->SetCustomButtons(
      NewModDialogButton(kCloseModDialog, GenericButtonContext::Appearance::Secondary),
      two_buttons ? NewModDialogButton(dialog.action_label, GenericButtonContext::Appearance::Primary) : nullptr);
  shown_mod_dialog.dialog   = std::move(dialog);
  shown_mod_dialog.settings = il2cpp::GcHandle::Weak(settings);
  shown_mod_dialog.opened   = std::chrono::steady_clock::now();
  GameMessageBox::Show(context);
  return true;
}

void CloseModDialog()
{
  auto* view = shown_mod_dialog.view.Get<MessageBoxViewController>();
  auto* exit = unity::Alive(view) ? view->exitButton() : nullptr;
  if (auto* button = unity::Alive(exit) ? exit->UnityButton() : nullptr; unity::Alive(button))
    button->Press();
}

bool ModDialogReady()
{ return shown_mod_dialog.seen && ModDialogKeysReady(); }

void SetModDialogHeight(float height)
{
  if (shown_mod_dialog.dialog)
    shown_mod_dialog.dialog->height = height;
}

bool PrepareModDialogs()
{
  return mod_dialog_click.Initialize(InstanceMethodLike<LocaleTextContext>(IL2CPP_TYPE_VOID, {}).Info(),
                                     ModDialogClick);
}

void ModDialogFrame()
{
  if (!mod_dialog_hold.open && mod_dialog_hold.held && !unity::Key::AnyPressed())
    ReleaseModDialogKeys();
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
    // The box is ready once it has made this message's buttons.
    if (!view || !unity::Alive(view->leftButton())) {
      if (late) {
        spdlog::warn("[ModSettings] the game did not show a popup");
        ForgetModDialog();
      }
      return;
    }
    if (!FillModDialog(view)) {
      spdlog::warn("[ModSettings] the content of a popup could not be built");
      CloseModDialog();
      return ForgetModDialog();
    }
  }
  if (!unity::Alive(view))
    return ForgetModDialog();
  const bool bound      = view->Context() == context;
  const bool visible    = bound && CanvasController::Shows(view);
  shown_mod_dialog.seen = shown_mod_dialog.seen || visible;
  // Until the box is on screen, it still has the answer to its last message.
  if (shown_mod_dialog.seen)
    AnswerModDialog(view->result());
  if (!bound || (!visible && (shown_mod_dialog.seen || late)))
    return ForgetModDialog();
  SizeModDialog(view);
  // Content of its own decides what Escape does.
  if (!shown_mod_dialog.dialog->build && ModDialogKeysReady() && !shown_mod_dialog.answered
      && unity::Key::Down(unity::KeyCode::Escape))
    CloseModDialog();
}

// --- Content ---

unity::GameObject* AddDialogPart(unity::Transform* parent, std::string_view name, unity::Vector2 size,
                                 unity::Vector2 position)
{
  il2cpp::GcHandle part;
  auto*            rect = unity::CreateUiObject(name, parent, part);
  if (!rect)
    return nullptr;
  rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.5f}, size, position);
  auto* object = part.Get<unity::GameObject>();
  object->SetActive(true);
  return object;
}

unity::Image* AddDialogImage(unity::GameObject* object, unity::Color color)
{
  auto* image = object ? object->AddComponent<unity::Image>() : nullptr;
  if (image)
    image->SetColor(color);
  return image;
}

unity::TMP_Text* AddDialogText(unity::Transform* parent, std::string_view name, il2cpp::Object* font, float font_size,
                               unity::Vector2 size, unity::Vector2 position, unity::TMP_Text::Alignment alignment)
{
  auto* object = AddDialogPart(parent, name, size, position);
  auto* text   = object ? object->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!text)
    return nullptr;
  text->SetFont(font);
  text->SetFontSize(font_size);
  text->SetAlignment(alignment);
  text->SetColor({0.9f, 0.95f, 0.97f, 1.0f});
  text->SetRichText(false);
  text->SetRaycastTarget(false);
  return text;
}

GenericButtonWidget* AddDialogButton(unity::Transform* parent, const ModDialogButton& button, unity::Vector2 size,
                                     unity::Vector2 position)
{
  // The height the game's buttons are drawn for. Others are scaled, with their frame and text.
  constexpr float kHeight = 60.0f;
  auto*           view    = shown_mod_dialog.view.Get<MessageBoxViewController>();
  auto*           prefab  = button.primary ? view->primaryButtonPrefab() : view->secondaryButtonPrefab();
  auto*           object  = unity::Alive(prefab) ? unity::Instantiate(prefab, parent) : nullptr;
  auto*           widget  = object ? object->GetComponent<GenericButtonWidget>() : nullptr;
  // The widget itself finds its button only once it is shown.
  auto*      pressed = widget ? object->GetComponent<unity::Button>() : nullptr;
  auto*      rect    = object ? object->GetComponent<unity::RectTransform>() : nullptr;
  const auto name    = il2cpp::GcHandle::Strong(LocaleTextContext::New(button.id));
  const auto action  = il2cpp::GcHandle::Strong(
      unity::UnityAction::New(name.Get<il2cpp::Object>(), il2cpp::Method(mod_dialog_click.method())));
  if (!pressed || !rect || !action) {
    if (object)
      unity::Destroy(object);
    return nullptr;
  }
  const float scale = size.y / kHeight;
  rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.5f}, {size.x / scale, kHeight}, position);
  rect->SetLocalScale({scale, scale, 1.0f});
  object->SetActive(true);
  widget->OverrideTextContext(LocaleTextContext::New(button.label));
  widget->OverrideAppearance(button.primary ? GenericButtonContext::Appearance::Primary
                                            : GenericButtonContext::Appearance::Secondary);
  SetDialogButtonText(widget, button.label);
  pressed->AddListener(action.Get<unity::UnityAction>());
  return widget;
}

GenericButtonWidget* ModDialogButtonOf(std::string_view id)
{
  for (const auto& [name, button] : shown_mod_dialog.buttons)
    if (name == id)
      return button.Get<GenericButtonWidget>();
  return nullptr;
}

void SetDialogButtonText(GenericButtonWidget* button, std::string_view text)
{
  // The game's locale has no entry for the mod's texts.
  if (auto* label = button->mainText(); unity::Alive(label))
    label->OverrideLocalizedText(il2cpp::NewString(text));
}

float FitDialogText(unity::TMP_Text* text, float top, float least)
{
  auto*       rect   = RectOf(text);
  const float width  = rect->sizeDelta().x;
  const float height = std::max(least, text->GetPreferredValues(width, 10000.0f).y);
  rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 1.0f}, {width, height}, {0.0f, -top});
  return top + height;
}
