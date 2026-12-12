// The text box of the Mod Settings pages, opened by features/settings.cc. While it is open, and until the keys that
// closed it are released, the keyboard belongs to it: no shortcut runs and Escape does not leave Settings.
#include "features/settings_text_entry.h"

#include "settings/native_boolean_callback.h"

#include "game/settings.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>
#include <utility>

namespace
{
struct TextEntryPanel {
  std::optional<TextEntry> entry;
  il2cpp::GcHandle         root, settings, input, status, apply;
  // The typed text last checked.
  std::string checked;
  // Ignores keys until those that opened the panel are released.
  bool opening = false;
};
TextEntryPanel text_entry;

// What the panel switched off, put back once it has closed.
struct TextEntryHold {
  bool             held = false;
  il2cpp::GcHandle back, events;
  bool             back_enabled = false, navigation = false;
};
TextEntryHold text_entry_hold;

mod_settings::NativeCallback<void> text_entry_click;

void HoldTextEntryKeys(GameSettingsViewController* settings)
{
  text_entry_hold = {.held = true};
  unity::Key::HoldInput(true);
  if (auto* back = settings->backButton(); unity::Alive(back)) {
    text_entry_hold.back         = il2cpp::GcHandle::Weak(back);
    text_entry_hold.back_enabled = back->enabled();
    back->SetEnabled(false);
  }
  // Enter would otherwise also press whichever button was clicked last.
  if (auto* events = unity::EventSystem::current()) {
    text_entry_hold.events     = il2cpp::GcHandle::Weak(events);
    text_entry_hold.navigation = events->sendNavigationEvents();
    events->SetSendNavigationEvents(false);
  }
}

void ReleaseTextEntryKeys()
{
  if (auto* back = text_entry_hold.back.Get<unity::Behaviour>(); unity::Alive(back))
    back->SetEnabled(text_entry_hold.back_enabled);
  if (auto* events = text_entry_hold.events.Get<unity::EventSystem>(); unity::Alive(events))
    events->SetSendNavigationEvents(text_entry_hold.navigation);
  text_entry_hold = {};
  unity::Key::HoldInput(false);
}

void CloseTextEntry()
{
  if (auto* root = text_entry.root.Get<unity::GameObject>(); unity::Alive(root)) {
    root->SetActive(false);
    unity::Destroy(root);
  }
  text_entry = {};
}

void ShowTextEntryStatus(const std::string& error)
{
  if (auto* status = text_entry.status.Get<unity::TMP_Text>(); unity::Alive(status)) {
    status->SetText(error.empty() ? text_entry.entry->help : error);
    status->SetColor(error.empty() ? unity::Color{0.78f, 0.86f, 0.9f, 1.0f} : unity::Color{1.0f, 0.66f, 0.5f, 1.0f});
  }
}

// Checks the typed text and says what is wrong with it. True when it can be saved.
bool CheckTextEntry()
{
  std::string error;
  if (text_entry.entry->has_box) {
    text_entry.checked = text_entry.input.Get<unity::TMP_InputField>()->text();
    error              = text_entry.entry->refuse(text_entry.checked);
  }
  const bool usable = error.empty() && text_entry.entry->can_apply;
  ShowTextEntryStatus(error);
  if (auto* apply = text_entry.apply.Get<unity::Button>(); unity::Alive(apply))
    apply->SetInteractable(usable);
  return usable;
}

void ApplyTextEntry()
{
  if (!CheckTextEntry())
    return;
  // Saving can redraw the page, so the entry must outlive the panel.
  const auto save = text_entry.entry->save;
  if (save(text_entry.checked))
    CloseTextEntry();
  else
    ShowTextEntryStatus("The settings file could not be changed. Check that it can be written, then try again.");
}

bool TextEntryAlive()
{
  auto* settings = text_entry.settings.Get<unity::GameObject>();
  return unity::Alive(settings) && settings->activeInHierarchy() && unity::Alive(text_entry.root.Get())
         && (!text_entry.entry->has_box || unity::Alive(text_entry.input.Get()));
}

// Puts what the third button has found into the box.
void FillTextEntry(bool press)
{
  if (!text_entry.entry->fill)
    return;
  auto* input = text_entry.input.Get<unity::TMP_InputField>();
  if (const auto text = text_entry.entry->fill(press))
    input->SetText(*text);
}

// `button` is the text the pressed button was given.
void TextEntryClick(Il2CppObject* button, const MethodInfo*)
{
  if (!text_entry.entry || text_entry.opening)
    return;
  const auto pressed = static_cast<LocaleTextContext*>(button)->Identifier();
  if (TextEntryAlive() && pressed == text_entry.entry->apply_label)
    ApplyTextEntry();
  else if (TextEntryAlive() && pressed == text_entry.entry->fill_label)
    FillTextEntry(true);
  else
    CloseTextEntry();
}

// --- Building the panel ---

// A part of the panel, `size` large with its centre `position` from the centre of `parent`.
unity::GameObject* AddTextEntryPart(unity::Transform* parent, std::string_view name, unity::Vector2 size,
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

unity::Image* AddTextEntryImage(unity::GameObject* object, unity::Color color)
{
  auto* image = object ? object->AddComponent<unity::Image>() : nullptr;
  if (image)
    image->SetColor(color);
  return image;
}

unity::TMP_Text* AddTextEntryText(unity::Transform* parent, std::string_view name, il2cpp::Object* font, float size,
                                  unity::Vector2 area, unity::Vector2 position, unity::TMP_Text::Alignment alignment)
{
  auto* object = AddTextEntryPart(parent, name, area, position);
  auto* text   = object ? object->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!text)
    return nullptr;
  text->SetFont(font);
  text->SetFontSize(size);
  text->SetAlignment(alignment);
  text->SetColor({0.9f, 0.95f, 0.97f, 1.0f});
  text->SetRichText(false);
  text->SetRaycastTarget(false);
  return text;
}

unity::Button* AddTextEntryButton(unity::Transform* parent, std::string_view title, il2cpp::Object* font, float x)
{
  auto*      object = AddTextEntryPart(parent, title, {200.0f, 52.0f}, {x, -166.0f});
  auto*      image  = AddTextEntryImage(object, {0.18f, 0.34f, 0.43f, 1.0f});
  auto*      button = image ? object->AddComponent<unity::Button>() : nullptr;
  auto*      label = button ? AddTextEntryText(object->transform(), "Label", font, 24.0f, {192.0f, 46.0f}, {0.0f, 0.0f},
                                               unity::TMP_Text::Alignment::Center)
                            : nullptr;
  const auto name  = il2cpp::GcHandle::Strong(LocaleTextContext::New(title));
  const auto action = il2cpp::GcHandle::Strong(
      unity::UnityAction::New(name.Get<il2cpp::Object>(), il2cpp::Method(text_entry_click.method())));
  if (!label || !action)
    return nullptr;
  label->SetText(title);
  button->SetTargetGraphic(image);
  button->AddListener(action.Get<unity::UnityAction>());
  return button;
}

unity::TMP_InputField* AddTextEntryInput(unity::Transform* parent, il2cpp::Object* font)
{
  auto* object = AddTextEntryPart(parent, "Input", {610.0f, 64.0f}, {0.0f, 72.0f});
  auto* image  = AddTextEntryImage(object, {0.04f, 0.08f, 0.11f, 1.0f});
  auto* area   = image ? AddTextEntryPart(object->transform(), "Text Area", {580.0f, 48.0f}, {0.0f, 0.0f}) : nullptr;
  if (!area || !area->AddComponent<unity::RectMask2D>())
    return nullptr;
  auto* text  = AddTextEntryText(area->transform(), "Text", font, 25.0f, {580.0f, 48.0f}, {0.0f, 0.0f},
                                 unity::TMP_Text::Alignment::Left);
  auto* input = text ? object->AddComponent<unity::TMP_InputField>() : nullptr;
  if (!input)
    return nullptr;
  text->SetEnableWordWrapping(false);
  input->SetTargetGraphic(image);
  input->SetTextViewport(area->GetComponent<unity::RectTransform>());
  input->SetTextComponent(text);
  input->SetFontAsset(font);
  input->SetPointSize(25.0f);
  input->SetRichText(false);
  input->SetCaretColor({0.92f, 0.94f, 0.96f, 1.0f});
  return input;
}

// Builds the panel, hidden, over everything on `canvas`. False when a part is missing.
bool BuildTextEntry(unity::RectTransform* canvas, il2cpp::Object* font)
{
  auto* shade = unity::CreateUiObject("CommunityMod_TextEntry", canvas, text_entry.root);
  if (!shade || !AddTextEntryImage(text_entry.root.Get<unity::GameObject>(), {0.0f, 0.0f, 0.0f, 0.6f}))
    return false;
  shade->Place({0.0f, 0.0f}, {1.0f, 1.0f}, {0.5f, 0.5f}, {0.0f, 0.0f}, {0.0f, 0.0f});

  constexpr unity::Vector2 kPanel{680.0f, 430.0f};
  auto*                    panel = AddTextEntryPart(shade, "Panel", kPanel, {0.0f, 0.0f});
  if (!AddTextEntryImage(panel, {0.1f, 0.18f, 0.24f, 1.0f}))
    return false;
  auto*       body   = panel->transform();
  const auto  screen = canvas->rect();
  const float scale  = std::min({1.0f, screen.width / (kPanel.x + 30.0f), screen.height / (kPanel.y + 30.0f)});
  if (scale <= 0.0f)
    return false;
  body->SetLocalScale({scale, scale, 1.0f});

  auto* title =
      AddTextEntryText(body, "Title", font, 28.0f, {620.0f, 60.0f}, {0.0f, 162.0f}, unity::TMP_Text::Alignment::Center);
  const bool  has_box = text_entry.entry->has_box;
  auto*       input   = has_box ? AddTextEntryInput(body, font) : nullptr;
  auto*       status  = AddTextEntryText(body, "Status", font, 21.0f, {610.0f, has_box ? 150.0f : 250.0f},
                                         {0.0f, has_box ? -48.0f : 2.0f}, unity::TMP_Text::Alignment::Top);
  const auto& fill    = text_entry.entry->fill_label;
  const float spread  = fill.empty() ? 124.0f : 210.0f;
  auto*       cancel  = AddTextEntryButton(body, text_entry.entry->cancel_label, font, -spread);
  auto*       apply   = AddTextEntryButton(body, text_entry.entry->apply_label, font, spread);
  if (!fill.empty() && !AddTextEntryButton(body, fill, font, 0.0f))
    return false;
  if (!title || (has_box && !input) || !status || !cancel || !apply)
    return false;
  title->SetText(text_entry.entry->title);
  status->SetOverflowMode(unity::TMP_Text::Overflow::Ellipsis);
  if (input) {
    input->SetText(text_entry.entry->value);
    text_entry.input = il2cpp::GcHandle::Weak(input);
  }
  text_entry.status = il2cpp::GcHandle::Weak(status);
  text_entry.apply  = il2cpp::GcHandle::Weak(apply);
  return true;
}
} // namespace

bool PrepareTextEntry()
{
  return text_entry_click.Initialize(InstanceMethodLike<LocaleTextContext>(IL2CPP_TYPE_VOID, {}).Info(),
                                     TextEntryClick);
}

bool OpenTextEntry(unity::Component* row, il2cpp::Object* font, TextEntry entry)
{
  if (text_entry.entry || text_entry_hold.held || !font)
    return false;
  auto* transform = row->transform();
  auto* settings  = transform ? transform->FindInParents<GameSettingsViewController>() : nullptr;
  auto* canvas = settings ? unity::CanvasRoot(transform)->gameObject()->GetComponent<unity::RectTransform>() : nullptr;
  if (!canvas)
    return false;
  text_entry.entry    = std::move(entry);
  text_entry.settings = il2cpp::GcHandle::Weak(settings->gameObject());
  if (!BuildTextEntry(canvas, font)) {
    CloseTextEntry();
    static bool reported = false;
    if (!std::exchange(reported, true))
      spdlog::warn("[ModSettings] the text box could not be built");
    return false;
  }
  HoldTextEntryKeys(settings);
  text_entry.opening = true;
  auto* root         = text_entry.root.Get<unity::GameObject>();
  root->SetActive(true);
  // The hierarchy owns the panel from here; the Settings screen can go away with it.
  text_entry.root = il2cpp::GcHandle::Weak(root);
  CheckTextEntry();
  if (!text_entry.entry->has_box)
    return true;
  auto* input = text_entry.input.Get<unity::TMP_InputField>();
  if (auto* events = unity::EventSystem::current())
    events->SetSelectedGameObject(input->gameObject());
  input->ActivateInputField();
  return true;
}

void TextEntryFrame()
{
  if (!text_entry.entry) {
    if (text_entry_hold.held && !unity::Key::AnyPressed())
      ReleaseTextEntryKeys();
    return;
  }
  if (!TextEntryAlive())
    return CloseTextEntry();
  if (text_entry.opening) {
    if (unity::Key::AnyPressed())
      return;
    text_entry.opening = false;
  }
  if (unity::Key::Down(unity::KeyCode::Escape))
    return CloseTextEntry();
  if (!text_entry.entry->has_box)
    return;
  FillTextEntry(false);
  if (text_entry.input.Get<unity::TMP_InputField>()->text() != text_entry.checked)
    CheckTextEntry();
  if (unity::Key::Down(unity::KeyCode::Return) || unity::Key::Down(unity::KeyCode::KeypadEnter))
    ApplyTextEntry();
}
