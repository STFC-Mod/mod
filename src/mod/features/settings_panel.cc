// The panels of the Mod Settings pages, filled by features/settings_text_entry.cc and
// features/settings_shortcut_editor.cc; features/settings_dialog.cc shares their hold on the keyboard. While one is
// open, and until the keys that closed it are released, no shortcut runs and Escape does not leave Settings.
#include "features/settings_panel.h"

#include "settings/native_boolean_callback.h"

#include "game/settings.h"

#include <unity/input.h>

#include <algorithm>

namespace
{
// The panel or popup shown, and what it switched off, put back once it has closed.
struct ModPanelHold {
  bool             open = false, opening = false, held = false;
  ModPanelClick    click = nullptr;
  il2cpp::GcHandle back, events;
  bool             back_enabled = false, navigation = false;
};
ModPanelHold mod_panel_hold;

mod_settings::NativeCallback<void> mod_panel_click;

void HoldModPanelKeys(GameSettingsViewController* settings)
{
  mod_panel_hold.held = true;
  unity::Key::HoldInput(true);
  if (auto* back = settings->backButton(); unity::Alive(back)) {
    mod_panel_hold.back         = il2cpp::GcHandle::Weak(back);
    mod_panel_hold.back_enabled = back->enabled();
    back->SetEnabled(false);
  }
  // Enter would otherwise also press whichever button was clicked last.
  if (auto* events = unity::EventSystem::current()) {
    mod_panel_hold.events     = il2cpp::GcHandle::Weak(events);
    mod_panel_hold.navigation = events->sendNavigationEvents();
    events->SetSendNavigationEvents(false);
  }
}

void ReleaseModPanelKeys()
{
  if (auto* back = mod_panel_hold.back.Get<unity::Behaviour>(); unity::Alive(back))
    back->SetEnabled(mod_panel_hold.back_enabled);
  if (auto* events = mod_panel_hold.events.Get<unity::EventSystem>(); unity::Alive(events))
    events->SetSendNavigationEvents(mod_panel_hold.navigation);
  mod_panel_hold = {};
  unity::Key::HoldInput(false);
}

void ModPanelButtonClick(Il2CppObject* button, const MethodInfo*)
{
  if (!mod_panel_hold.open || mod_panel_hold.opening)
    return;
  mod_panel_hold.click(static_cast<LocaleTextContext*>(button)->Identifier());
}
} // namespace

bool PrepareModPanels()
{
  return mod_panel_click.Initialize(InstanceMethodLike<LocaleTextContext>(IL2CPP_TYPE_VOID, {}).Info(),
                                    ModPanelButtonClick);
}

void ModPanelsFrame()
{
  if (!mod_panel_hold.open && mod_panel_hold.held && !unity::Key::AnyPressed())
    ReleaseModPanelKeys();
}

bool TakeModPanelKeys(GameSettingsViewController* settings)
{
  if (mod_panel_hold.open || mod_panel_hold.held)
    return false;
  HoldModPanelKeys(settings);
  mod_panel_hold.open    = true;
  mod_panel_hold.opening = true;
  return true;
}

bool ModPanelKeysReady()
{
  if (mod_panel_hold.opening && !unity::Key::AnyPressed())
    mod_panel_hold.opening = false;
  return !mod_panel_hold.opening;
}

void DropModPanelKeys()
{ mod_panel_hold.open = false; }

unity::Transform* ModPanel::Build(unity::Component* row, std::string_view name, unity::Vector2 size,
                                  ModPanelClick click)
{
  if (mod_panel_hold.open || mod_panel_hold.held)
    return nullptr;
  auto* transform = row->transform();
  auto* settings  = transform ? transform->FindInParents<GameSettingsViewController>() : nullptr;
  auto* canvas = settings ? unity::CanvasRoot(transform)->gameObject()->GetComponent<unity::RectTransform>() : nullptr;
  if (!canvas)
    return nullptr;
  settings_   = il2cpp::GcHandle::Weak(settings);
  auto* shade = unity::CreateUiObject(name, canvas, root_);
  if (!shade || !AddPanelImage(root_.Get<unity::GameObject>(), {0.0f, 0.0f, 0.0f, 0.6f}))
    return nullptr;
  shade->Place({0.0f, 0.0f}, {1.0f, 1.0f}, {0.5f, 0.5f}, {0.0f, 0.0f}, {0.0f, 0.0f});
  auto* panel = AddPanelPart(shade, "Panel", size, {0.0f, 0.0f});
  if (!AddPanelImage(panel, {0.1f, 0.18f, 0.24f, 1.0f}))
    return nullptr;
  auto*       body   = panel->transform();
  const auto  screen = canvas->rect();
  const float scale  = std::min({1.0f, screen.width / (size.x + 30.0f), screen.height / (size.y + 30.0f)});
  if (scale <= 0.0f)
    return nullptr;
  body->SetLocalScale({scale, scale, 1.0f});
  mod_panel_hold.click = click;
  return body;
}

void ModPanel::Show()
{
  TakeModPanelKeys(settings_.Get<GameSettingsViewController>());
  auto* root = root_.Get<unity::GameObject>();
  root->SetActive(true);
  // The hierarchy owns the panel from here; the Settings screen can go away with it.
  root_ = il2cpp::GcHandle::Weak(root);
}

void ModPanel::Close()
{
  if (auto* root = root_.Get<unity::GameObject>(); unity::Alive(root)) {
    root->SetActive(false);
    unity::Destroy(root);
  }
  root_.Reset();
  settings_.Reset();
  DropModPanelKeys();
}

bool ModPanel::Alive() const
{
  auto* settings = settings_.Get<GameSettingsViewController>();
  return unity::Alive(settings) && settings->gameObject()->activeInHierarchy() && unity::Alive(root_.Get());
}

bool ModPanel::Ready()
{ return ModPanelKeysReady(); }

// --- Parts ---

unity::GameObject* AddPanelPart(unity::Transform* parent, std::string_view name, unity::Vector2 size,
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

unity::Image* AddPanelImage(unity::GameObject* object, unity::Color color)
{
  auto* image = object ? object->AddComponent<unity::Image>() : nullptr;
  if (image)
    image->SetColor(color);
  return image;
}

unity::TMP_Text* AddPanelText(unity::Transform* parent, std::string_view name, il2cpp::Object* font, float font_size,
                              unity::Vector2 size, unity::Vector2 position, unity::TMP_Text::Alignment alignment)
{
  auto* object = AddPanelPart(parent, name, size, position);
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

unity::Button* AddPanelButton(unity::Transform* parent, std::string_view identifier, std::string_view title,
                              il2cpp::Object* font, unity::Vector2 size, unity::Vector2 position)
{
  auto* object = AddPanelPart(parent, title, size, position);
  auto* image  = AddPanelImage(object, {0.18f, 0.34f, 0.43f, 1.0f});
  auto* button = image ? object->AddComponent<unity::Button>() : nullptr;
  auto* label  = button ? AddPanelText(object->transform(), "Label", font, size.y * 0.46f,
                                       {size.x - 8.0f, size.y - 6.0f}, {0.0f, 0.0f}, unity::TMP_Text::Alignment::Center)
                        : nullptr;
  const auto name   = il2cpp::GcHandle::Strong(LocaleTextContext::New(identifier));
  const auto action = il2cpp::GcHandle::Strong(
      unity::UnityAction::New(name.Get<il2cpp::Object>(), il2cpp::Method(mod_panel_click.method())));
  if (!label || !action)
    return nullptr;
  label->SetText(title);
  button->SetTargetGraphic(image);
  button->AddListener(action.Get<unity::UnityAction>());
  return button;
}
