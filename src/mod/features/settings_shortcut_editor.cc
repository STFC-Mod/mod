// The shortcut editor of the Mod Settings pages, opened by features/settings.cc. It changes a draft of the shortcut's
// keys; only Save makes them live and writes them to the settings file.
#include "features/settings_shortcut_editor.h"

#include "features/game_language.h"
#include "features/settings_dialog.h"
#include "settings/shortcut_editing.h"
#include "shortcuts.h"

#include <unity/input.h>
#include <unity/ui.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace
{
// The popup's buttons. "Remove" is followed by the number of its chord.
constexpr std::string_view kEditorAdd = "Add", kEditorDefault = "Default", kEditorUndo = "Undo",
                           kEditorCancel = "Cancel", kEditorSave = "Save", kEditorRemove = "Remove";

struct EditorChord {
  il2cpp::GcHandle box, text, remove;
};

struct ShortcutEditor {
  // Null while the popup is closed.
  const mod_settings::Row*    row = nullptr;
  mod_settings::ShortcutDraft draft;
  mod_settings::ChordCapture  capture;
  bool                        refresh_after_focus_loss = false;
  // Why the last change could not be made.
  std::string                                                      problem;
  std::array<EditorChord, mod_settings::ShortcutDraft::kMaxChords> chords;
  il2cpp::GcHandle                                                 message, conflicts;
  il2cpp::GcHandle                                                 add, use_default, undo;
};
ShortcutEditor shortcut_editor;

Action EditedShortcut()
{ return std::get<mod_settings::Keys>(shortcut_editor.row->control).action; }

std::vector<KeyChord> DefaultShortcutKeys()
{ return Shortcut::ParseChords(Shortcut::SettingOf(EditedShortcut()).fallback); }

// The popup's parts are there.
bool ShortcutEditorAlive()
{ return shortcut_editor.row && unity::Alive(shortcut_editor.undo.Get()); }

// --- What the popup shows ---

// The line above the buttons, and whether it is about something the player has to mind.
std::pair<std::string, bool> ShortcutEditorMessage()
{
  const auto& editor = shortcut_editor;
  if (editor.capture.active())
    return {std::string(Translate(editor.capture.ambiguous()
                                      ? "Several keys went down at once. Press one key, with Ctrl, Alt, Shift or Cmd "
                                        "held if you want them."
                                      : "Press the new keys now. Escape stops.")),
            editor.capture.ambiguous()};
  if (!editor.problem.empty())
    return {editor.problem, true};
  if (const auto off = mod_settings::KeysOff(*editor.row); !off.empty())
    return {std::string(off), true};
  if (const auto off = mod_settings::ShortcutsOff(); !off.empty())
    return {std::format("{}\n{}", Translate(editor.row->help), off), false};
  // The settings file can hold more than fit. They are kept, and show as others are removed.
  if (const auto count = editor.draft.chords().size(); count > editor.chords.size())
    return {std::format("{}\n{}", Translate(editor.row->help),
                        Translate("More keys that are not shown: {{count}}.",
                                  {{"count", std::to_string(count - editor.chords.size())}})),
            false};
  return {std::string(Translate(editor.row->help)), false};
}

void EnableEditorButton(GenericButtonWidget* button, bool enabled)
{
  if (unity::Alive(button))
    button->OverrideInteractable(enabled);
}

// The chords, two to a line, then the texts, then the buttons that change the chords. The box fits what there is.
void LayOutShortcutEditor(size_t shown, bool conflicts)
{
  constexpr float kLine = 60.0f, kButtons = 64.0f;
  auto&           editor = shortcut_editor;
  float           end    = kLine * static_cast<float>((shown + 1) / 2) + 12.0f;
  end                    = FitDialogText(editor.message.Get<unity::TMP_Text>(), end, 56.0f) + 8.0f;
  if (conflicts)
    end = FitDialogText(editor.conflicts.Get<unity::TMP_Text>(), end, 28.0f) + 8.0f;
  float x = -250.0f;
  for (const auto* button : {&editor.add, &editor.use_default, &editor.undo}) {
    button->Get<unity::Component>()->gameObject()->GetComponent<unity::RectTransform>()->SetAnchoredPosition(
        {x, -(end + kButtons * 0.5f)});
    x += 250.0f;
  }
  SetModDialogHeight(end + kButtons);
}

void RefreshShortcutEditor()
{
  auto&       editor    = shortcut_editor;
  const auto& chords    = editor.draft.chords();
  const bool  recording = editor.capture.active();
  const bool  editable  = !recording && mod_settings::KeysOff(*editor.row).empty();

  // An action without keys says so in the first box.
  const auto shown = std::clamp<size_t>(chords.size(), 1, editor.chords.size());
  for (size_t i = 0; i < editor.chords.size(); ++i) {
    const bool used = i < chords.size();
    editor.chords[i].box.Get<unity::GameObject>()->SetActive(i < shown);
    editor.chords[i].text.Get<unity::TMP_Text>()->SetText(used ? chords[i].Text() : std::string(Translate("No keys")));
    auto* remove = editor.chords[i].remove.Get<GenericButtonWidget>();
    remove->As<unity::Component>()->gameObject()->SetActive(used);
    if (used)
      EnableEditorButton(remove, editable);
  }

  const auto [text, warning] = ShortcutEditorMessage();
  auto* message              = editor.message.Get<unity::TMP_Text>();
  message->SetText(text);
  message->SetColor(warning ? kDialogWarningColor : kDialogTextColor);
  const auto conflicts = mod_settings::ShortcutConflictText(EditedShortcut(), chords);
  editor.conflicts.Get<unity::TMP_Text>()->SetText(conflicts);

  auto* add = editor.add.Get<GenericButtonWidget>();
  EnableEditorButton(add, recording || (editable && editor.draft.HasRoom()));
  SetDialogButtonText(add, Translate(recording ? "STOP" : "ADD KEYS"));
  EnableEditorButton(editor.use_default.Get<GenericButtonWidget>(),
                     editable && Shortcut::ChordsText(chords) != Shortcut::ChordsText(DefaultShortcutKeys()));
  EnableEditorButton(editor.undo.Get<GenericButtonWidget>(), editable && editor.draft.CanUndo());
  EnableEditorButton(ModDialogButtonOf(kEditorSave), editable && editor.draft.Changed());
  LayOutShortcutEditor(shown, !conflicts.empty());
}

// --- Buttons ---

void SaveShortcut()
{
  if (mod_settings::SetKeys(*shortcut_editor.row, shortcut_editor.draft.chords()))
    return CloseModDialog();
  shortcut_editor.problem =
      Translate("The settings file could not be changed. Check that it can be written, then try again.");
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
  if (pressed == kEditorCancel || !ShortcutEditorAlive())
    return CloseModDialog();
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

// --- Content ---

// A chord's box, with its keys and its Remove button.
bool AddEditorChord(unity::Transform* body, il2cpp::Object* font, size_t index)
{
  constexpr unity::Vector2 kBox{364.0f, 52.0f};
  const float              x   = index % 2 == 0 ? -188.0f : 188.0f;
  const float              y   = -(kBox.y * 0.5f + 60.0f * static_cast<float>(index / 2));
  auto*                    box = AddDialogPart(body, "Keys", kBox, {x, y});
  if (!AddDialogImage(box, {0.04f, 0.08f, 0.11f, 1.0f}))
    return false;
  const auto id   = std::format("{}{}", kEditorRemove, index);
  auto*      text = AddDialogText(box->transform(), "Text", font, 22.0f, {214.0f, 44.0f}, {-63.0f, 0.0f},
                                  unity::TMP_Text::Alignment::Left);
  auto*      remove =
      AddDialogButton(box->transform(), {id, std::string(Translate("REMOVE"))}, {122.0f, 40.0f}, {116.0f, 0.0f});
  if (!text || !remove)
    return false;
  text->SetEnableWordWrapping(false);
  text->SetOverflowMode(unity::TMP_Text::Overflow::Ellipsis);
  shortcut_editor.chords[index] = {il2cpp::GcHandle::Weak(box), il2cpp::GcHandle::Weak(text),
                                   il2cpp::GcHandle::Weak(remove)};
  return true;
}

bool BuildShortcutEditor(unity::Transform* body, il2cpp::Object* font)
{
  auto& editor = shortcut_editor;
  for (size_t i = 0; i < editor.chords.size(); ++i)
    if (!AddEditorChord(body, font, i))
      return false;
  const auto text = [&](std::string_view name) {
    return il2cpp::GcHandle::Weak(AddDialogText(body, name, font, 22.0f, {kModDialogWidth, 56.0f}, {0.0f, 0.0f},
                                                unity::TMP_Text::Alignment::Top));
  };
  const auto button = [&](std::string_view id, std::string_view label) {
    return il2cpp::GcHandle::Weak(
        AddDialogButton(body, {std::string(id), std::string(label)}, {236.0f, 52.0f}, {0.0f, 0.0f}));
  };
  editor.message     = text("Message");
  editor.conflicts   = text("Conflicts");
  editor.add         = button(kEditorAdd, Translate("ADD KEYS"));
  editor.use_default = button(kEditorDefault, Translate("USE DEFAULT"));
  editor.undo        = button(kEditorUndo, Translate("UNDO"));
  if (!editor.message || !editor.conflicts || !editor.add || !editor.use_default || !editor.undo)
    return false;
  editor.conflicts.Get<unity::TMP_Text>()->SetColor(kDialogWarningColor);
  RefreshShortcutEditor();
  return true;
}
} // namespace

bool OpenShortcutEditor(unity::Component* row, const mod_settings::Row& setting)
{
  if (shortcut_editor.row || !std::holds_alternative<mod_settings::Keys>(setting.control))
    return false;
  shortcut_editor.row   = &setting;
  shortcut_editor.draft = mod_settings::ShortcutDraft(Shortcut::ChordsOf(EditedShortcut()));
  ModDialog dialog{.title = setting.DisplayLabel()};
  dialog.build   = BuildShortcutEditor;
  dialog.click   = ShortcutEditorClick;
  dialog.closed  = [] { shortcut_editor = {}; };
  dialog.buttons = {{std::string(kEditorCancel), GameText("shared_cancel_caps", "shared_common", "CANCEL")},
                    {std::string(kEditorSave), GameText("fleet_presets_save_preset", "ship_management", "SAVE"), true}};
  if (OpenModDialog(row, std::move(dialog)))
    return true;
  shortcut_editor = {};
  return false;
}

void ShortcutEditorFrame()
{
  auto& editor = shortcut_editor;
  if (!ShortcutEditorAlive())
    return;
  const bool focused = unity::Application::isFocused();
  // Cancel even if another popup covers the editor. Update the editor when it can take input again.
  if (!focused && editor.capture.active()) {
    editor.capture.Stop();
    editor.refresh_after_focus_loss = true;
  }
  if (!ModDialogReady())
    return;
  if (std::exchange(editor.refresh_after_focus_loss, false))
    RefreshShortcutEditor();
  if (!focused)
    return;
  if (!editor.capture.active()) {
    if (unity::Key::Down(unity::KeyCode::Escape))
      CloseModDialog();
    return;
  }
  const bool ambiguous = editor.capture.ambiguous();
  if (auto chord = editor.capture.Frame()) {
    const auto text = chord->Text();
    if (!editor.draft.Add(std::move(*chord)))
      editor.problem = Translate("{{keys}} is already one of the keys.", {{"keys", text}});
  }
  if (!editor.capture.active() || editor.capture.ambiguous() != ambiguous)
    RefreshShortcutEditor();
}
