// The shortcut editor of the Mod Settings pages, opened by features/settings.cc. It changes a draft of the shortcut's
// keys; only Save makes them live and writes them to the settings file.
#include "features/settings_shortcut_editor.h"

#include "features/settings_panel.h"
#include "settings/shortcut_editing.h"
#include "shortcuts.h"

#include <spdlog/spdlog.h>
#include <unity/input.h>
#include <unity/ui.h>

#include <array>
#include <charconv>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace
{
// The panel's buttons. "Remove" is followed by the number of its chord.
constexpr std::string_view kEditorAdd = "Add", kEditorDefault = "Default", kEditorUndo = "Undo",
                           kEditorCancel = "Cancel", kEditorSave = "Save", kEditorRemove = "Remove";

struct EditorChord {
  il2cpp::GcHandle box, text, remove;
};

struct ShortcutEditor {
  // Null while the panel is closed.
  const mod_settings::Row*    row = nullptr;
  ModPanel                    panel;
  mod_settings::ShortcutDraft draft;
  mod_settings::ChordCapture  capture;
  // Why the last change could not be made.
  std::string                                                      problem;
  std::array<EditorChord, mod_settings::ShortcutDraft::kMaxChords> chords;
  il2cpp::GcHandle                                                 message, conflicts;
  il2cpp::GcHandle                                                 add, use_default, undo, save;
};
ShortcutEditor shortcut_editor;

Action EditedShortcut()
{ return std::get<mod_settings::Keys>(shortcut_editor.row->control).action; }

std::vector<KeyChord> DefaultShortcutKeys()
{ return Shortcut::ParseChords(Shortcut::SettingOf(EditedShortcut()).fallback); }

void CloseShortcutEditor()
{
  shortcut_editor.panel.Close();
  shortcut_editor = {};
}

// --- What the panel shows ---

// The line above the buttons, and whether it is about something the player has to mind.
std::pair<std::string, bool> ShortcutEditorMessage()
{
  const auto& editor = shortcut_editor;
  if (editor.capture.active())
    return {editor.capture.ambiguous() ? "Several keys went down at once. Press one key, with Ctrl, Alt, Shift or Cmd "
                                         "held if you want them."
                                       : "Press the new keys now. Escape stops.",
            editor.capture.ambiguous()};
  if (!editor.problem.empty())
    return {editor.problem, true};
  if (const auto off = mod_settings::KeysOff(*editor.row); !off.empty())
    return {std::string(off), true};
  if (const auto off = mod_settings::ShortcutsOff(); !off.empty())
    return {std::format("{}\n{}", editor.row->help, off), false};
  // The settings file can hold more than fit. They are kept, and show as others are removed.
  if (const auto count = editor.draft.chords().size(); count > editor.chords.size())
    return {std::format("{}\nMore keys that are not shown: {}.", editor.row->help, count - editor.chords.size()),
            false};
  return {std::string(editor.row->help), false};
}

void EnableEditorButton(const il2cpp::GcHandle& handle, bool enabled)
{ handle.Get<unity::Button>()->SetInteractable(enabled); }

void RefreshShortcutEditor()
{
  auto&       editor    = shortcut_editor;
  const auto& chords    = editor.draft.chords();
  const bool  recording = editor.capture.active();
  const bool  editable  = !recording && mod_settings::KeysOff(*editor.row).empty();

  // An action without keys says so in the first box.
  for (size_t i = 0; i < editor.chords.size(); ++i) {
    const bool used = i < chords.size();
    editor.chords[i].box.Get<unity::GameObject>()->SetActive(used || i == 0);
    editor.chords[i].text.Get<unity::TMP_Text>()->SetText(used ? chords[i].Text() : "No keys");
    auto* remove = editor.chords[i].remove.Get<unity::Button>();
    remove->gameObject()->SetActive(used);
    remove->SetInteractable(editable);
  }

  const auto [text, warning] = ShortcutEditorMessage();
  auto* message              = editor.message.Get<unity::TMP_Text>();
  message->SetText(text);
  message->SetColor(warning ? kPanelWarningColor : kPanelTextColor);
  editor.conflicts.Get<unity::TMP_Text>()->SetText(mod_settings::ShortcutConflictText(EditedShortcut(), chords));

  auto* add = editor.add.Get<unity::Button>();
  add->SetInteractable(recording || (editable && editor.draft.HasRoom()));
  if (auto* label = add->gameObject()->GetComponentInChildren<unity::TextMeshProUGUI>())
    label->SetText(recording ? "Stop" : "Add keys");
  EnableEditorButton(editor.use_default,
                     editable && Shortcut::ChordsText(chords) != Shortcut::ChordsText(DefaultShortcutKeys()));
  EnableEditorButton(editor.undo, editable && editor.draft.CanUndo());
  EnableEditorButton(editor.save, editable && editor.draft.Changed());
}

// --- Buttons ---

void SaveShortcut()
{
  if (mod_settings::SetKeys(*shortcut_editor.row, shortcut_editor.draft.chords()))
    return CloseShortcutEditor();
  shortcut_editor.problem = "The settings file could not be changed. Check that it can be written, then try again.";
  RefreshShortcutEditor();
}

void RemoveShortcutKeys(std::string_view number)
{
  size_t index = 0;
  if (std::from_chars(number.data(), number.data() + number.size(), index).ec == std::errc{}
      && index < shortcut_editor.draft.chords().size())
    shortcut_editor.draft.Remove(index);
}

void ShortcutEditorClick(std::string_view pressed)
{
  auto& editor = shortcut_editor;
  if (!editor.row)
    return;
  if (pressed == kEditorCancel || !editor.panel.Alive())
    return CloseShortcutEditor();
  editor.problem.clear();
  if (pressed == kEditorSave)
    return SaveShortcut();
  if (pressed == kEditorAdd && editor.capture.active())
    editor.capture.Stop();
  else if (pressed == kEditorAdd)
    editor.capture.Start();
  else if (pressed == kEditorDefault)
    editor.draft.Replace(DefaultShortcutKeys());
  else if (pressed == kEditorUndo)
    editor.draft.Undo();
  else if (pressed.starts_with(kEditorRemove))
    RemoveShortcutKeys(pressed.substr(kEditorRemove.size()));
  RefreshShortcutEditor();
}

// --- Building the panel ---

// A chord's box, with its keys and its Remove button. Two to a line.
bool AddEditorChord(unity::Transform* body, il2cpp::Object* font, size_t index)
{
  constexpr unity::Vector2 kBox{350.0f, 50.0f};
  const float              x   = index % 2 == 0 ? -182.0f : 182.0f;
  const float              y   = 166.0f - 60.0f * static_cast<float>(index / 2);
  auto*                    box = AddPanelPart(body, "Keys", kBox, {x, y});
  if (!AddPanelImage(box, {0.04f, 0.08f, 0.11f, 1.0f}))
    return false;
  auto* text   = AddPanelText(box->transform(), "Text", font, 21.0f, {218.0f, 44.0f}, {-56.0f, 0.0f},
                              unity::TMP_Text::Alignment::Left);
  auto* remove = AddPanelButton(box->transform(), std::format("{}{}", kEditorRemove, index), "Remove", font,
                                {104.0f, 38.0f}, {116.0f, 0.0f});
  if (!text || !remove)
    return false;
  text->SetEnableWordWrapping(false);
  text->SetOverflowMode(unity::TMP_Text::Overflow::Ellipsis);
  shortcut_editor.chords[index] = {il2cpp::GcHandle::Weak(box), il2cpp::GcHandle::Weak(text),
                                   il2cpp::GcHandle::Weak(remove)};
  return true;
}

// Text over the whole width, for the help and the conflicts.
il2cpp::GcHandle AddEditorText(unity::Transform* body, std::string_view name, il2cpp::Object* font, float y)
{
  auto* text = AddPanelText(body, name, font, 20.0f, {714.0f, 84.0f}, {0.0f, y}, unity::TMP_Text::Alignment::Top);
  if (text)
    text->SetOverflowMode(unity::TMP_Text::Overflow::Ellipsis);
  return il2cpp::GcHandle::Weak(text);
}

// Builds the panel, not shown yet. False when a part is missing.
bool BuildShortcutEditor(unity::Component* row, il2cpp::Object* font)
{
  auto& editor = shortcut_editor;
  auto* body   = editor.panel.Build(row, "CommunityMod_ShortcutEditor", {760.0f, 580.0f}, ShortcutEditorClick);
  if (!body)
    return false;
  auto* title =
      AddPanelText(body, "Title", font, 28.0f, {714.0f, 50.0f}, {0.0f, 242.0f}, unity::TMP_Text::Alignment::Center);
  if (!title)
    return false;
  title->SetText(editor.row->DisplayLabel());
  for (size_t i = 0; i < editor.chords.size(); ++i)
    if (!AddEditorChord(body, font, i))
      return false;
  editor.message   = AddEditorText(body, "Message", font, -34.0f);
  editor.conflicts = AddEditorText(body, "Conflicts", font, -122.0f);

  const auto button = [&](std::string_view identifier, std::string_view label, float x, float y) {
    return il2cpp::GcHandle::Weak(AddPanelButton(body, identifier, label, font, {212.0f, 48.0f}, {x, y}));
  };
  editor.add         = button(kEditorAdd, "Add keys", -230.0f, -192.0f);
  editor.use_default = button(kEditorDefault, "Use default", 0.0f, -192.0f);
  editor.undo        = button(kEditorUndo, "Undo", 230.0f, -192.0f);
  const auto cancel  = button(kEditorCancel, "Cancel", -115.0f, -250.0f);
  editor.save        = button(kEditorSave, "Save", 115.0f, -250.0f);
  if (!editor.message || !editor.conflicts || !editor.add || !editor.use_default || !editor.undo || !cancel
      || !editor.save)
    return false;
  editor.conflicts.Get<unity::TMP_Text>()->SetColor(kPanelWarningColor);
  return true;
}
} // namespace

bool OpenShortcutEditor(unity::Component* row, il2cpp::Object* font, const mod_settings::Row& setting)
{
  if (shortcut_editor.row || !font || !std::holds_alternative<mod_settings::Keys>(setting.control))
    return false;
  shortcut_editor.row   = &setting;
  shortcut_editor.draft = mod_settings::ShortcutDraft(Shortcut::ChordsOf(EditedShortcut()));
  if (!BuildShortcutEditor(row, font)) {
    CloseShortcutEditor();
    static bool reported = false;
    if (!std::exchange(reported, true))
      spdlog::warn("[ModSettings] the shortcut editor could not be built");
    return false;
  }
  shortcut_editor.panel.Show();
  RefreshShortcutEditor();
  return true;
}

void ShortcutEditorFrame()
{
  auto& editor = shortcut_editor;
  if (!editor.row)
    return;
  if (!editor.panel.Alive())
    return CloseShortcutEditor();
  if (!editor.panel.Ready())
    return;
  if (!editor.capture.active()) {
    if (unity::Key::Down(unity::KeyCode::Escape))
      CloseShortcutEditor();
    return;
  }
  // Keys pressed in another app are not for the shortcut.
  const bool ambiguous = editor.capture.ambiguous();
  if (!unity::Application::isFocused())
    editor.capture.Stop();
  if (auto chord = editor.capture.Frame()) {
    const auto text = chord->Text();
    if (!editor.draft.Add(std::move(*chord)))
      editor.problem = std::format("{} is already one of the keys.", text);
  }
  if (!editor.capture.active() || editor.capture.ambiguous() != ambiguous)
    RefreshShortcutEditor();
}
