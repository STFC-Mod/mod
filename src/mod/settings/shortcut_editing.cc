// Owns how the shortcuts are shown on the in-game Mod Settings pages, and the editing of one action's chords. Labels
// and grouping follow Guffawaffle's shortcut editor.

#include "settings/shortcut_editing.h"

#include "translations.h"

#include <unity/input.h>

#include <algorithm>
#include <array>
#include <format>
#include <iterator>
#include <utility>

namespace mod_settings
{
namespace
{
  // Page titles are unique among all the Mod Settings pages, some of which cover the same part of the game.
  constexpr std::string_view kCamera      = "Camera Shortcuts";
  constexpr std::string_view kChat        = "Chat Shortcuts";
  constexpr std::string_view kClient      = "Client Shortcuts";
  constexpr std::string_view kFleet       = "Fleet Shortcuts";
  constexpr std::string_view kScreens     = "Game Screen Shortcuts";
  constexpr std::string_view kInterface   = "Interface Shortcuts";
  constexpr std::string_view kTravel      = "Map & Travel Shortcuts";
  constexpr std::string_view kPreviews    = "Preview & Cargo Shortcuts";
  constexpr std::string_view kDiagnostics = "Diagnostic Shortcuts";

  constexpr std::string_view kSelectHelp =
      "Select this ship in the fleet bar. Press it again quickly to fly the camera to the ship.";
  constexpr std::string_view kUsePresetHelp  = "Zoom the system view to this preset, set on the Camera page.";
  constexpr std::string_view kSavePresetHelp = "Make the current system zoom this preset.";
  constexpr std::string_view kLogHelp        = "Change how much the mod writes to its log until the next restart.";

  constexpr ShortcutLabel kLabels[] = {
      {Action::kMoveUp, kCamera, "Pan up", "Pan the system or galaxy map while held."},
      {Action::kMoveDown, kCamera, "Pan down", "Pan the system or galaxy map while held."},
      {Action::kMoveLeft, kCamera, "Pan left",
       "Pan the map or turn the station while held. On some screens it selects the previous item."},
      {Action::kMoveRight, kCamera, "Pan right",
       "Pan the map or turn the station while held. On some screens it selects the next item."},
      {Action::kZoomIn, kCamera, "Zoom in", "Zoom in while held."},
      {Action::kZoomOut, kCamera, "Zoom out", "Zoom out while held."},
      {Action::kZoomMax, kCamera, "Zoom in fully", "Zoom the system view all the way in."},
      {Action::kZoomMin, kCamera, "Zoom out fully", "Zoom the system view all the way out."},
      {Action::kZoomReset, kCamera, "Reset zoom", "Go back to the default system zoom."},
      {Action::kZoomPreset1, kCamera, "Use zoom preset 1", kUsePresetHelp},
      {Action::kZoomPreset2, kCamera, "Use zoom preset 2", kUsePresetHelp},
      {Action::kZoomPreset3, kCamera, "Use zoom preset 3", kUsePresetHelp},
      {Action::kZoomPreset4, kCamera, "Use zoom preset 4", kUsePresetHelp},
      {Action::kZoomPreset5, kCamera, "Use zoom preset 5", kUsePresetHelp},
      {Action::kSetZoomPreset1, kCamera, "Save zoom preset 1", kSavePresetHelp},
      {Action::kSetZoomPreset2, kCamera, "Save zoom preset 2", kSavePresetHelp},
      {Action::kSetZoomPreset3, kCamera, "Save zoom preset 3", kSavePresetHelp},
      {Action::kSetZoomPreset4, kCamera, "Save zoom preset 4", kSavePresetHelp},
      {Action::kSetZoomPreset5, kCamera, "Save zoom preset 5", kSavePresetHelp},
      {Action::kSetZoomDefault, kCamera, "Save default zoom", "Make the current system zoom the default system zoom."},

      {Action::kShowChat, kChat, "Open chat", "Open chat over the full screen."},
      {Action::kShowChatSide1, kChat, "Open side chat", "Open chat at the side of the screen."},
      {Action::kShowChatSide2, kChat, "Open side chat (second shortcut)", "Open chat at the side of the screen."},
      {Action::kSelectChatGlobal, kChat, "Switch to global chat", "Show the global channel while chat is open."},
      {Action::kSelectChatAlliance, kChat, "Switch to alliance chat", "Show the alliance channel while chat is open."},
      {Action::kSelectChatPrivate, kChat, "Switch to private chat", "Show private messages while chat is open."},

      {Action::kDisableHotKeys, kClient, "Turn mod shortcuts off", "Turn the mod's shortcuts off for this session."},
      {Action::kEnableHotKeys, kClient, "Turn mod shortcuts on", "Turn the mod's shortcuts back on."},
      {Action::kReloadSettings, kClient, "Reload settings", "Read the mod's settings file again."},
      {Action::kRestart, kClient, "Clear text cache and reload", "Clear the game's cached text and reload the game."},
      {Action::kQuit, kClient, "Close the game", "Close the game at once, without asking."},

      {Action::kActionPrimary, kFleet, "Primary action",
       "Attack, mine, warp or otherwise do the main action for the selected target."},
      {Action::kActionSecondary, kFleet, "Secondary action", "Do the second action for the selected target, as Scan."},
      {Action::kActionView, kFleet, "View target details", "Show more about the selected target."},
      {Action::kActionQueue, kFleet, "Queue action", "Add the selected target to the Kir'Shara action queue."},
      {Action::kActionQueueClear, kFleet, "Clear action queue",
       "Empty the Kir'Shara action queue. The attack under way goes on."},
      {Action::kToggleQueue, kFleet, "Turn action queue on or off", "Turn the Kir'Shara action queue on or off."},
      {Action::kActionRecall, kFleet, "Recall ship", "Recall the selected ship."},
      {Action::kActionRecallCancel, kFleet, "Cancel recall", "Stop the selected ship's recall."},
      {Action::kActionRepair, kFleet, "Repair ship", "Repair the selected ship, one stage for each press."},
      {Action::kSelectShip1, kFleet, "Select ship 1", kSelectHelp},
      {Action::kSelectShip2, kFleet, "Select ship 2", kSelectHelp},
      {Action::kSelectShip3, kFleet, "Select ship 3", kSelectHelp},
      {Action::kSelectShip4, kFleet, "Select ship 4", kSelectHelp},
      {Action::kSelectShip5, kFleet, "Select ship 5", kSelectHelp},
      {Action::kSelectShip6, kFleet, "Select ship 6", kSelectHelp},
      {Action::kSelectShip7, kFleet, "Select ship 7", kSelectHelp},
      {Action::kSelectShip8, kFleet, "Select ship 8", kSelectHelp},
      {Action::kSelectCurrent, kFleet, "Locate selected ship", "Fly the camera to the selected ship."},
      {Action::kShowShipSwap, kFleet, "Swap ship", "Open ship selection for the selected dock."},
      {Action::kShowOfficerSwap, kFleet, "Swap officers", "Open officer assignment for the selected ship."},

      {Action::kShowAlliance, kScreens, "Open alliance", "Open the alliance screen."},
      {Action::kShowAllianceArmada, kScreens, "Open alliance armadas", "Open the alliance's armadas."},
      {Action::kShowAllianceHelp, kScreens, "Open alliance help", "Open the alliance's help requests."},
      {Action::kShowArtifacts, kScreens, "Open artifacts", "Open the Artifact Gallery."},
      {Action::kShowAwayTeam, kScreens, "Open Away Teams", "Open Away Teams."},
      {Action::kShowBattlelogs, kScreens, "Open battle logs", "Open the battle reports in the inbox."},
      {Action::kShowDaily, kScreens, "Open daily goals", "Open the daily goals."},
      {Action::kShowEvents, kScreens, "Open events", "Open the events."},
      {Action::kNativeShortcutEvents, kScreens, "Open events (game's way)",
       "Open the events as the game's own shortcut does."},
      {Action::kShowExoComp, kScreens, "Open Exocomps", "Open the Exocomps."},
      {Action::kShowFactions, kScreens, "Open factions", "Open the factions."},
      {Action::kShowCommander, kScreens, "Open Fleet Commanders", "Open the Fleet Commanders."},
      {Action::kShowGifts, kScreens, "Open gifts", "Open the gifts in the store."},
      {Action::kShowHaven, kScreens, "Open Haven", "Open your alliance's Haven."},
      {Action::kShowInventory, kScreens, "Open inventory", "Open the inventory."},
      {Action::kShowMissions, kScreens, "Open missions", "Open the missions."},
      {Action::kShowOfficers, kScreens, "Open officers", "Open the officers."},
      {Action::kShowOfficerPresets, kScreens, "Open officer presets", "Open the officer presets."},
      {Action::kShowQTrials, kScreens, "Open Q's Trials", "Open Q's Trials."},
      {Action::kShowRefinery, kScreens, "Open refinery", "Open the refinery."},
      {Action::kShowResearch, kScreens, "Open research", "Open the research."},
      {Action::kShowScrapYard, kScreens, "Open scrapyard", "Open the scrapyard."},
      {Action::kShowSettings, kScreens, "Open settings", "Open the game's Settings."},
      {Action::kShowShields, kScreens, "Open shields", "Open the peace shields."},
      {Action::kShowShipConstruction, kScreens, "Open ship construction", "Open the shipyard's Build Ship screen."},
      {Action::kShowShips, kScreens, "Manage selected ship", "Open Manage Ships for the selected ship."},
      {Action::kTierUpShip, kScreens, "Tier up ship",
       "Tier the ship up one step per press: open the tier-up, start it, then finish it with speedups. It never spends "
       "Latinum."},

      {Action::kFocusSearch, kInterface, "Focus search", "Start typing in the search box on the screen."},
      {Action::kToggleShortcutHints, kInterface, "Show or hide shortcut hints",
       "Show or hide the keys drawn next to the game's buttons."},
      {Action::kUiScaleUp, kInterface, "Larger interface", "Make the interface larger while held."},
      {Action::kUiScaleDown, kInterface, "Smaller interface", "Make the interface smaller while held."},
      {Action::kUiShipScaleUp, kInterface, "Larger ships", "Make ships larger in System View while held."},
      {Action::kUiShipScaleDown, kInterface, "Smaller ships", "Make ships smaller in System View while held."},
      {Action::kUiViewerScaleUp, kInterface, "Larger viewer", "Make the ship and officer viewers larger while held."},
      {Action::kUiViewerScaleDown, kInterface, "Smaller viewer",
       "Make the ship and officer viewers smaller while held."},

      {Action::kShowGalaxy, kTravel, "View galaxy", "Go to the galaxy map."},
      {Action::kNativeShortcutGalaxy, kTravel, "View galaxy (game's way)",
       "Go to the galaxy map as the game's own shortcut does."},
      {Action::kShowSystem, kTravel, "View system", "Go to the system view."},
      {Action::kShowStationExterior, kTravel, "View station exterior", "Go to the outside of your station."},
      {Action::kShowStationInterior, kTravel, "View station interior", "Go inside your station."},
      {Action::kShowBookmarks, kTravel, "Open bookmarks", "Open the bookmarks."},
      {Action::kShowLookup, kTravel, "Find coordinates", "Open the coordinate search of the bookmarks."},
      {Action::kToggleAutoConfirmInstantWarp, kTravel, "Cycle instant warp auto-confirm",
       "Step the instant-warp answer between Ask, Warp and Jump."},

      {Action::kCycleMiningPreview, kPreviews, "Cycle occupied node preview",
       "Step through an occupied mining node, its ship and its cargo. Follows View target details until it has a "
       "setting of its own."},
      {Action::kTogglePreviewLocate, kPreviews, "Allow or block Locate on previews",
       "Change whether Locate works while a preview is open."},
      {Action::kTogglePreviewRecall, kPreviews, "Allow or block Recall on previews",
       "Change whether Recall works while a preview is open."},
      {Action::kToggleCargoDefault, kPreviews, "Automatic cargo on or off",
       "Change whether cargo shows when a preview opens."},
      {Action::kToggleCargoPlayer, kPreviews, "Player cargo on or off", "Change whether player cargo shows."},
      {Action::kToggleCargoStation, kPreviews, "Station cargo on or off", "Change whether station cargo shows."},
      {Action::kToggleCargoHostile, kPreviews, "Hostile cargo on or off", "Change whether hostile cargo shows."},
      {Action::kToggleCargoArmada, kPreviews, "Armada cargo on or off", "Change whether Armada cargo shows."},

      {Action::kLogLevelTrace, kDiagnostics, "Log everything", kLogHelp},
      {Action::kLogLevelDebug, kDiagnostics, "Log debug detail", kLogHelp},
      {Action::kLogLevelInfo, kDiagnostics, "Log information", kLogHelp},
      {Action::kLogLevelWarn, kDiagnostics, "Log warnings", kLogHelp},
      {Action::kLogLevelError, kDiagnostics, "Log errors only", kLogHelp},
      {Action::kLogLevelOff, kDiagnostics, "Turn logging off", kLogHelp},
  };

  // A shortcut added to shortcuts.def needs a line above to be shown.
  constexpr bool EveryActionOnce()
  {
    std::array<int, std::to_underlying(Action::kCount)> seen{};
    for (const auto& label : kLabels)
      ++seen[std::to_underlying(label.action)];
    return std::ranges::all_of(seen, [](int count) { return count == 1; });
  }
  static_assert(EveryActionOnce(), "every shortcut needs one label");

  bool SharesByDefault(Action one, Action other)
  {
    const auto mine   = Shortcut::ParseChords(Shortcut::SettingOf(one).fallback);
    const auto theirs = Shortcut::ParseChords(Shortcut::SettingOf(other).fallback);
    return std::ranges::any_of(mine, [&theirs](const KeyChord& chord) {
      return std::ranges::any_of(theirs, [&chord](const KeyChord& match) { return chord.Overlaps(match); });
    });
  }

  // The modifiers held now as they are written in a chord: either side of the keyboard will do.
  std::string HeldModifiers()
  {
    using unity::KeyCode;
    const auto held = [](KeyCode left, KeyCode right) {
      return unity::Key::Pressed(left) || unity::Key::Pressed(right);
    };
    // Windows reports AltGr together with Ctrl and Alt.
    if (unity::Key::Pressed(KeyCode::AltGr))
      return "ALTGR-";
    std::string text;
    if (held(KeyCode::LeftControl, KeyCode::RightControl))
      text += "CTRL-";
    if (held(KeyCode::LeftAlt, KeyCode::RightAlt))
      text += "ALT-";
    if (held(KeyCode::LeftShift, KeyCode::RightShift))
      text += "SHIFT-";
    // A Command press can also be reported as Windows.
    if (held(KeyCode::LeftCommand, KeyCode::RightCommand))
      text += "CMD-";
    else if (held(KeyCode::LeftWindows, KeyCode::RightWindows))
      text += "WIN-";
    return text;
  }
} // namespace

std::span<const ShortcutLabel> ShortcutLabels()
{ return kLabels; }

const ShortcutLabel& ShortcutLabelOf(Action action)
{ return *std::ranges::find(kLabels, action, &ShortcutLabel::action); }

std::vector<Action> ShortcutConflicts(Action action, const KeyChord& chord)
{
  std::vector<Action> conflicts;
  for (const auto& label : kLabels)
    if (label.action != action && !SharesByDefault(action, label.action)
        && std::ranges::any_of(Shortcut::ChordsOf(label.action),
                               [&chord](const KeyChord& other) { return chord.Overlaps(other); }))
      conflicts.push_back(label.action);
  return conflicts;
}

std::string ShortcutConflictText(Action action, const std::vector<KeyChord>& chords)
{
  std::string text;
  for (const auto& chord : chords) {
    std::string names;
    for (const auto other : ShortcutConflicts(action, chord))
      names += (names.empty() ? "" : ", ") + std::string(Translate(ShortcutLabelOf(other).label));
    if (!names.empty())
      text += (text.empty() ? "" : "\n")
              + Translate("{{keys}} is also used by {{names}}.", {{"keys", chord.Text()}, {"names", names}});
  }
  return text;
}

ShortcutDraft::ShortcutDraft(std::vector<KeyChord> chords)
    : saved_(chords)
    , chords_(std::move(chords))
{
}

bool ShortcutDraft::Changed() const
{ return Shortcut::ChordsText(saved_) != Shortcut::ChordsText(chords_); }

bool ShortcutDraft::Add(KeyChord chord)
{
  if (!HasRoom() || std::ranges::any_of(chords_, [&chord](const KeyChord& own) { return own.SameAs(chord); }))
    return false;
  history_.push_back(chords_);
  chords_.push_back(std::move(chord));
  return true;
}

void ShortcutDraft::Remove(size_t index)
{
  if (index >= chords_.size())
    return;
  history_.push_back(chords_);
  chords_.erase(chords_.begin() + static_cast<std::ptrdiff_t>(index));
}

void ShortcutDraft::Replace(std::vector<KeyChord> chords)
{
  if (Shortcut::ChordsText(chords) == Shortcut::ChordsText(chords_))
    return;
  history_.push_back(std::exchange(chords_, std::move(chords)));
}

void ShortcutDraft::Undo()
{
  if (history_.empty())
    return;
  chords_ = std::move(history_.back());
  history_.pop_back();
}

void ChordCapture::Start()
{
  state_     = State::kReleasing;
  ambiguous_ = false;
}

std::optional<KeyChord> ChordCapture::Frame()
{
  if (!active())
    return std::nullopt;
  if (unity::Key::Down(unity::KeyCode::Escape)) {
    Stop();
    return std::nullopt;
  }
  if (state_ == State::kReleasing) {
    if (!unity::Key::AnyPressed())
      state_ = State::kListening;
    return std::nullopt;
  }
  std::string name;
  for (auto code = std::to_underlying(unity::KeyCode::None) + 1; code <= std::to_underlying(unity::KeyCode::Mouse6);
       ++code) {
    const auto key = static_cast<unity::KeyCode>(code);
    if (key == unity::KeyCode::Mouse0)
      continue;
    auto known = KeyChord::NameOf(key);
    if (known.empty() || !unity::Key::Down(key))
      continue;
    if (!name.empty()) {
      Start();
      ambiguous_ = true;
      return std::nullopt;
    }
    name = std::move(known);
  }
  if (name.empty())
    return std::nullopt;
  Stop();
  return KeyChord::Parse(HeldModifiers() + name);
}
} // namespace mod_settings
