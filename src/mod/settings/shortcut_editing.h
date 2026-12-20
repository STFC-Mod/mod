#pragma once

// What the in-game shortcut pages need beyond the shortcuts themselves: each action's page, name and help, the chords
// being edited, recording a chord from the keyboard, and which other actions use it. Game-free, so tests cover it;
// features/settings_shortcut_editor.cc is the popup.

#include "shortcuts.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mod_settings
{
// How an action is shown. Its TOML name, default and tier come from shortcuts.def.
struct ShortcutLabel {
  Action           action;
  std::string_view page, label, help;
};
// Every action once, in display order, page by page.
std::span<const ShortcutLabel> ShortcutLabels();
const ShortcutLabel&           ShortcutLabelOf(Action action);

// The other actions that a chord of `action` would also trigger. Actions that share a default chord are left out: the
// mod already tells those apart by what is on screen, such as Recall and Repair.
std::vector<Action> ShortcutConflicts(Action action, const KeyChord& chord);
// The conflicts of all of `chords`, a line for each chord that has any: "CTRL-G is also used by View galaxy."
std::string ShortcutConflictText(Action action, const std::vector<KeyChord>& chords);

// An action's chords while they are edited. Nothing is live until the draft is saved.
class ShortcutDraft
{
public:
  // As many as the popup has room for. A longer list from the settings file can still be shortened.
  static constexpr size_t kMaxChords = 6;

  ShortcutDraft() = default;
  explicit ShortcutDraft(std::vector<KeyChord> chords);

  const std::vector<KeyChord>& chords() const
  { return chords_; }
  bool HasRoom() const
  { return chords_.size() < kMaxChords; }
  bool CanUndo() const
  { return !history_.empty(); }
  // Whether saving would change anything.
  bool Changed() const;

  // False, changing nothing, when the action has the chord already or the list is full.
  bool Add(KeyChord chord);
  void Remove(size_t index);
  void Replace(std::vector<KeyChord> chords);
  // Takes back the last change.
  void Undo();

private:
  std::vector<KeyChord>              saved_, chords_;
  std::vector<std::vector<KeyChord>> history_;
};

// Records one chord. It waits for the keys that started it to be released, then takes the first key pressed with the
// modifiers held at that moment. Escape stops it and the left mouse button keeps working the popup, so neither can be
// recorded.
class ChordCapture
{
public:
  void Start();
  void Stop()
  { state_ = State::kIdle; }
  bool active() const
  { return state_ != State::kIdle; }
  // Several keys went down at once, so none was taken and recording goes on.
  bool ambiguous() const
  { return ambiguous_; }

  // Reads this frame's keys. Returns the chord once it is pressed, which also stops recording.
  std::optional<KeyChord> Frame();

private:
  enum class State { kIdle, kReleasing, kListening };
  State state_     = State::kIdle;
  bool  ambiguous_ = false;
};
} // namespace mod_settings
