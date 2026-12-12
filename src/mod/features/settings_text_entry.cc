// The text box of the Mod Settings pages, opened by features/settings.cc.
#include "features/settings_text_entry.h"

#include "features/settings_panel.h"

#include <spdlog/spdlog.h>
#include <unity/input.h>

#include <optional>
#include <string_view>
#include <utility>

namespace
{
struct TextEntryPanel {
  std::optional<TextEntry> entry;
  ModPanel                 panel;
  il2cpp::GcHandle         input, status, apply;
  // The typed text last checked.
  std::string checked;
};
TextEntryPanel text_entry;

void CloseTextEntry()
{
  text_entry.panel.Close();
  text_entry = {};
}

void ShowTextEntryStatus(const std::string& error)
{
  if (auto* status = text_entry.status.Get<unity::TMP_Text>(); unity::Alive(status)) {
    status->SetText(error.empty() ? text_entry.entry->help : error);
    status->SetColor(error.empty() ? kPanelTextColor : kPanelWarningColor);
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
{ return text_entry.panel.Alive() && (!text_entry.entry->has_box || unity::Alive(text_entry.input.Get())); }

// Puts what the third button has found into the box.
void FillTextEntry(bool press)
{
  if (!text_entry.entry->fill)
    return;
  auto* input = text_entry.input.Get<unity::TMP_InputField>();
  if (const auto text = text_entry.entry->fill(press))
    input->SetText(*text);
}

// The buttons are identified by their text.
void TextEntryClick(std::string_view pressed)
{
  if (!text_entry.entry)
    return;
  if (TextEntryAlive() && pressed == text_entry.entry->apply_label)
    ApplyTextEntry();
  else if (TextEntryAlive() && pressed == text_entry.entry->fill_label)
    FillTextEntry(true);
  else
    CloseTextEntry();
}

// --- Building the panel ---

unity::Button* AddTextEntryButton(unity::Transform* parent, std::string_view title, il2cpp::Object* font, float x)
{ return AddPanelButton(parent, title, title, font, {200.0f, 52.0f}, {x, -166.0f}); }

unity::TMP_InputField* AddTextEntryInput(unity::Transform* parent, il2cpp::Object* font)
{
  auto* object = AddPanelPart(parent, "Input", {610.0f, 64.0f}, {0.0f, 72.0f});
  auto* image  = AddPanelImage(object, {0.04f, 0.08f, 0.11f, 1.0f});
  auto* area   = image ? AddPanelPart(object->transform(), "Text Area", {580.0f, 48.0f}, {0.0f, 0.0f}) : nullptr;
  if (!area || !area->AddComponent<unity::RectMask2D>())
    return nullptr;
  auto* text  = AddPanelText(area->transform(), "Text", font, 25.0f, {580.0f, 48.0f}, {0.0f, 0.0f},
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

// Builds the panel, not shown yet. False when a part is missing.
bool BuildTextEntry(unity::Component* row, il2cpp::Object* font)
{
  auto* body = text_entry.panel.Build(row, "CommunityMod_TextEntry", {680.0f, 430.0f}, TextEntryClick);
  if (!body)
    return false;
  auto* title =
      AddPanelText(body, "Title", font, 28.0f, {620.0f, 60.0f}, {0.0f, 162.0f}, unity::TMP_Text::Alignment::Center);
  const bool  has_box = text_entry.entry->has_box;
  auto*       input   = has_box ? AddTextEntryInput(body, font) : nullptr;
  auto*       status  = AddPanelText(body, "Status", font, 21.0f, {610.0f, has_box ? 150.0f : 250.0f},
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

bool OpenTextEntry(unity::Component* row, il2cpp::Object* font, TextEntry entry)
{
  if (text_entry.entry || !font)
    return false;
  text_entry.entry = std::move(entry);
  if (!BuildTextEntry(row, font)) {
    CloseTextEntry();
    static bool reported = false;
    if (!std::exchange(reported, true))
      spdlog::warn("[ModSettings] the text box could not be built");
    return false;
  }
  text_entry.panel.Show();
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
  if (!text_entry.entry)
    return;
  if (!TextEntryAlive())
    return CloseTextEntry();
  if (!text_entry.panel.Ready())
    return;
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
