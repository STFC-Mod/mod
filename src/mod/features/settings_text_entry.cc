// The text box of the Mod Settings pages, opened by features/settings.cc.
#include "features/settings_text_entry.h"

#include "features/game_language.h"
#include "features/settings_dialog.h"

#include <unity/input.h>

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>

namespace
{
constexpr std::string_view kTextEntryCancel = "Cancel", kTextEntryFill = "Fill", kTextEntryApply = "Apply";

struct OpenedTextEntry {
  std::optional<TextEntry> entry;
  il2cpp::GcHandle         input, status;
  // The typed text last checked.
  std::string checked;
  // Where the text under the box ends. The popup only grows while it is open.
  float end     = 0.0f;
  bool  focused = false;
};
OpenedTextEntry text_entry;

void ShowTextEntryStatus(const std::string& error)
{
  auto* status = text_entry.status.Get<unity::TMP_Text>();
  status->SetText(error.empty() ? text_entry.entry->help : error);
  status->SetColor(error.empty() ? kDialogTextColor : kDialogWarningColor);
  text_entry.end = std::max(text_entry.end, FitDialogText(status, 94.0f, 60.0f));
  SetModDialogHeight(text_entry.end + 12.0f);
}

// Checks the typed text and says what is wrong with it. True when it can be saved.
bool CheckTextEntry()
{
  text_entry.checked      = text_entry.input.Get<unity::TMP_InputField>()->text();
  const std::string error = text_entry.entry->refuse(text_entry.checked);
  ShowTextEntryStatus(error);
  if (auto* apply = ModDialogButtonOf(kTextEntryApply); unity::Alive(apply))
    apply->OverrideInteractable(error.empty());
  return error.empty();
}

void ApplyTextEntry()
{
  if (!CheckTextEntry())
    return;
  if (text_entry.entry->save(text_entry.checked))
    CloseModDialog();
  else
    ShowTextEntryStatus(std::string(
        Translate("The settings file could not be changed. Check that it can be written, then try again.")));
}

bool TextEntryAlive()
{ return text_entry.entry && unity::Alive(text_entry.input.Get()) && unity::Alive(text_entry.status.Get()); }

// Puts what the third button has found into the box.
void FillTextEntry(bool press)
{
  if (!text_entry.entry->fill)
    return;
  if (const auto text = text_entry.entry->fill(press))
    text_entry.input.Get<unity::TMP_InputField>()->SetText(*text);
}

void TextEntryClick(std::string_view pressed)
{
  if (!TextEntryAlive() || pressed == kTextEntryCancel)
    CloseModDialog();
  else if (pressed == kTextEntryApply)
    ApplyTextEntry();
  else if (pressed == kTextEntryFill)
    FillTextEntry(true);
}

// --- Content ---

bool BuildTextEntry(unity::Transform* body, il2cpp::Object* font)
{
  auto* input  = AddTextEntryInput(body, font, -42.0f);
  auto* status = AddDialogText(body, "Status", font, 22.0f, {kModDialogWidth, 60.0f}, {0.0f, -124.0f},
                               unity::TMP_Text::Alignment::Top);
  if (!input || !status)
    return false;
  input->SetText(text_entry.entry->value);
  text_entry.input  = il2cpp::GcHandle::Weak(input);
  text_entry.status = il2cpp::GcHandle::Weak(status);
  CheckTextEntry();
  return true;
}
} // namespace

unity::TMP_InputField* AddTextEntryInput(unity::Transform* parent, il2cpp::Object* font, float y,
                                         std::string_view placeholder)
{
  constexpr unity::Vector2 kText{kModDialogWidth - 30.0f, 48.0f};
  auto*                    object = AddDialogPart(parent, "Input", {kModDialogWidth, 64.0f}, {0.0f, y});
  if (!object)
    return nullptr;
  // The box looks for its parts when it is enabled.
  object->SetActive(false);
  auto* image = AddDialogImage(object, {0.04f, 0.08f, 0.11f, 1.0f});
  auto* area  = image ? AddDialogPart(object->transform(), "Text Area", kText, {0.0f, 0.0f}) : nullptr;
  if (!area || !area->AddComponent<unity::RectMask2D>())
    return nullptr;
  auto* text =
      AddDialogText(area->transform(), "Text", font, 25.0f, kText, {0.0f, 0.0f}, unity::TMP_Text::Alignment::Left);
  auto* input = text ? object->AddComponent<unity::TMP_InputField>() : nullptr;
  if (!input)
    return nullptr;
  text->SetEnableWordWrapping(false);
  input->SetTargetGraphic(image);
  input->SetTextViewport(area->GetComponent<unity::RectTransform>());
  input->SetTextComponent(text);
  if (!placeholder.empty()) {
    auto* hint = AddDialogText(area->transform(), "Placeholder", font, 25.0f, kText, {0.0f, 0.0f},
                               unity::TMP_Text::Alignment::Left);
    if (!hint)
      return nullptr;
    hint->SetText(placeholder);
    hint->SetColor({0.45f, 0.53f, 0.58f, 1.0f});
    hint->SetEnableWordWrapping(false);
    input->SetPlaceholder(hint);
  }
  input->SetFontAsset(font);
  input->SetPointSize(25.0f);
  input->SetRichText(false);
  input->SetCaretColor({0.92f, 0.94f, 0.96f, 1.0f});
  object->SetActive(true);
  return input;
}

bool OpenTextEntry(unity::Component* row, TextEntry entry)
{
  if (text_entry.entry)
    return false;
  ModDialog dialog{.title = entry.title};
  dialog.build   = BuildTextEntry;
  dialog.height  = 170.0f;
  dialog.click   = TextEntryClick;
  dialog.closed  = [] { text_entry = {}; };
  dialog.buttons = {{std::string(kTextEntryCancel), GameText("shared_cancel_caps", "shared_common", "CANCEL")}};
  if (!entry.fill_label.empty())
    dialog.buttons.push_back({std::string(kTextEntryFill), entry.fill_label});
  dialog.buttons.push_back({std::string(kTextEntryApply), GameText("shared_apply", "shared_common", "APPLY"), true});
  text_entry.entry = std::move(entry);
  if (OpenModDialog(row, std::move(dialog)))
    return true;
  text_entry = {};
  return false;
}

void TextEntryFrame()
{
  if (!TextEntryAlive() || !unity::Application::isFocused() || !ModDialogReady())
    return;
  auto* input = text_entry.input.Get<unity::TMP_InputField>();
  if (!std::exchange(text_entry.focused, true)) {
    if (auto* events = unity::EventSystem::current())
      events->SetSelectedGameObject(input->gameObject());
    input->ActivateInputField();
  }
  if (unity::Key::Down(unity::KeyCode::Escape))
    return CloseModDialog();
  FillTextEntry(false);
  if (input->text() != text_entry.checked)
    CheckTextEntry();
  if (unity::Key::Down(unity::KeyCode::Return) || unity::Key::Down(unity::KeyCode::KeypadEnter))
    ApplyTextEntry();
}
