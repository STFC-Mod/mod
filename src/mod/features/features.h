#pragma once

// The mod's features: the descriptors mod.cc installs, and the few calls one feature makes into another, mostly
// from the shortcut dispatch in hotkeys.cc. Grouped by the file that defines them.

#include "config.h"
#include "features/pinned_ship_order.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

struct ButtonAndTextOptionWidget;
struct NavigationZoom;
enum class NodeDepth : int32_t;

// What mod.cc installs. Only the [patches] groups decide what is installed, so a clash with another mod or a game
// update can be switched off; feature settings are read inside the hooks, so features switch on and off at runtime.
struct Feature {
  // Names the feature in the install log, and tags its own log lines: "[Name] ...".
  const char* name;
  // The [patches] group that installs it; null for the few that always install.
  bool Config::Patches::* group;
  // Installs its hooks; false when they did not go in, after the library or the feature has said why. Null for frame
  // work that needs no hooks.
  bool (*install)();
  // Runs every frame from the frame tick once installed, in every hotkey mode, before the shortcuts. Never runs for a
  // feature that failed to install. Returns at once when its feature is off.
  void (*frame)() = nullptr;
  // Drops session-owned state before the game tears down its managers. Must not call into game objects.
  void (*reset)() = nullptr;
};

// Frame work that only needs to run every so often, such as a scan of the UI. Game thread only.
class Throttle
{
public:
  explicit Throttle(std::chrono::steady_clock::duration interval)
      : interval_(interval)
  {
  }
  // True on the first call, then at most once per interval.
  bool Due()
  {
    const auto now = std::chrono::steady_clock::now();
    if (now < next_)
      return false;
    next_ = now + interval_;
    return true;
  }

private:
  std::chrono::steady_clock::duration   interval_;
  std::chrono::steady_clock::time_point next_{};
};

// action_queue.cc
extern const Feature kActionQueueRecovery;
extern const Feature kThinQueueProtection;
extern const Feature kQueueAddressGuard;

// alliance_store.cc
extern const Feature kAllianceGamesStore;
// Installs the hook on a store's regeneration that the store search shares, which then calls StoreSearchRegenerated.
bool InstallStoreSearchRegenerate();

// anomaly_timer.cc
extern const Feature kAnomalyTimer;

// audio.cc
extern const Feature kAudio;

// buffs.cc
extern const Feature kOutOfDockPower;
extern const Feature kBuffCrashGuard;

// camera.cc
extern const Feature kZoom;
extern const Feature kPan;
extern const Feature kInteriorZoom;

// cargo.cc. The instant counter is Windows only.
extern const Feature kCargoFormat;
#if _WIN32
extern const Feature kInstantCargo;
#endif

// chat.cc
extern const Feature kChat;
extern const Feature kChatTitles;
extern const Feature kPrivateMessageAudio;
// Opens chat, or focuses side chat's input. Never swallows the key.
void OpenChatShortcut();
// In chat, the channel shortcuts. True when the key was used.
bool ChatChannelShortcuts();

// confirmations.cc
extern const Feature kForbiddenTechConfirm;
extern const Feature kRevealConfirm;

// cosmetics.cc
extern const Feature kNewCosmeticsFirst;

// dock.cc
extern const Feature kPinnedShips;
extern const Feature kPinnedShipClick;
extern const Feature kDoubleClickAssign;
extern const Feature kAssignOnEnter;
extern const Feature kDockSelection;
// Select a fleet bar slot in ship management. True when the management screen consumes the shortcut.
bool SelectManagedDock(int32_t index);
// For the Pinned ships editor of Mod Settings. Each change re-sorts any ship management screen, and is saved with
// [control] save_settings, or else lasts for this session; false when it could not be saved.
// One pin in pin order: a ship pinned by ID, with its name, level and tier while the player owns it, or an entry of
// [ui] pinned_ships, with id 0.
using PinnedShipEntry = pinned_ship_order::ShipChoice;
// Every ship the player owns; empty until the game has loaded them.
std::vector<pinned_ship_order::ShipChoice> OwnedShipsForPinning();
std::vector<PinnedShipEntry>               PinnedShipEntries(const std::vector<pinned_ship_order::ShipChoice>& owned);
// The ships that are pinned, by ID or by a name that claimed them in the last sort.
std::vector<int64_t> ShipsTakenByPins();
// Pins the ship last.
bool PinShipById(int64_t id);
bool UnpinShipEntry(const PinnedShipEntry& entry);
// Moves a ship pinned by ID `delta` places.
bool MovePinnedShip(int64_t id, int delta);
// Whether any ship is pinned, by ID or by name, and unpinning them all, for the default of the pinned_ships setting.
bool HasPinnedShips();
bool ClearPinnedShips();

// fleet_actions.cc
extern const Feature kQueueSwitch;
extern const Feature kAbilityButtons;
extern const Feature kOccupiedNodeInspection;
// The pre-scan cargo hooks; installed with the hotkeys.
void InstallFleetActions();
// A target or object viewer card is open in space.
bool TargetViewerShown();
// The number keys. True when the key was used.
bool SelectShipShortcuts();
// Drop expired retry state even when another shortcut consumes this frame.
void RetireFleetReplay();
// Discards deferred fleet actions and selection double taps at the reload boundary.
void ResetFleetShortcuts();
// Turns the action queue on or off, for this session.
void ToggleActionQueue();
// Select current and the queue switch. True when the key was used.
bool FleetShortcuts();
// The actions on the selected fleet and the open viewer. True when the key must not reach the game.
bool FleetActionShortcuts();

// fleet_labels.cc
extern const Feature kFleetLabels;
// Fed by camera.cc's zoom hooks: the camera's depth on each update and system entry, then its zoom after the
// game's own update.
void FleetLabelsFollowDepth(NavigationZoom* zoom, NodeDepth depth);
void FleetLabelsAfterZoom(NavigationZoom* zoom);

// opc_indicators.cc
extern const Feature kOpcIndicators;

// forbidden_tech_ship_name.cc
extern const Feature kForbiddenTechShipName;

// game_config.cc
extern const Feature kGameConfigOverrides;

// haven.cc
extern const Feature kHavenZoom;
extern const Feature kHavenHistory;
extern const Feature kHavenBuildingName;
namespace unity
{
struct GameObject;
} // namespace unity
// Keeps the roads under `root`, which holds the Haven's visuals, drawn above the ground from the first frame on. The
// zoom's own check comes too late for that.
void PrepareHavenRoads(unity::GameObject* root);

// haven_theme.cc
extern const Feature kHavenTheme;
extern const Feature kHavenThemeLoading;

// hotkeys.cc
extern const Feature kHotkeys;
extern const Feature kKeyboardConfirm;
// Arms the tutorial-input override before the Settings section transition begins.
void PrepareSettingsInput();
// The shortcut dispatch for one frame, run by the frame tick. True when the game's own ScreenManager.Update must
// not run, so it does not handle the key as well. False until kHotkeys is installed.
bool HandleShortcuts();

// instant_warp.cc
extern const Feature kInstantWarp;
// Steps auto_confirm_instant_warp through none, warp and jump, for this session.
void CycleInstantWarpConfirmation();

// keybind_badges.cc, installed with the hotkeys.
void InstallKeybindBadges();
// Toggles the game's keybind badges. False when the badges are not the mod's, so the key is not used.
bool ToggleKeybindBadges();
void HideKeybindBadges();

// loading_screens.cc
extern const Feature kLoginScreen;
extern const Feature kTransitionScreen;
extern const Feature kLoadingTips;

// missions.cc
extern const Feature kMissionHud;
extern const Feature kDailyClaimFilter;

// officers.cc
extern const Feature kOfficerSort;
extern const Feature kLowerDecks;
extern const Feature kOfficerReset;
extern const Feature kOfficerUnavailable;

// orbit_menus.cc
extern const Feature kOrbitMenus;

// proto_schemas.cc
extern const Feature kProtoSchemas;

// screens.cc: shortcut helpers only, so no descriptor.
// Presses a button a screen shortcut opened a screen for, once the screen is up. True when one was pressed.
bool PressAwaitedButton();
// The shortcuts that open, step through, or search game screens. True when the key must not reach the game.
bool ScreenShortcuts();
void ResetScreenShortcuts();
// Opens the screen that a show_* shortcut opens, whether or not hotkeys are on.
enum class Action : uint8_t;
void OpenScreen(Action shortcut);

// search_boxes.cc
extern const Feature kArtifactSearch;
extern const Feature kBattleLogSearch;
extern const Feature kOfficerPresetSearch;
extern const Feature kExocompSearch;
extern const Feature kStoreSearch;
extern const Feature kCanBuildFilter;
extern const Feature kOfficerHideMax;
extern const Feature kTechSearch;
// Filters a store's cards by the store search once it has regenerated them.
struct ShopListScrollerViewController;
void StoreSearchRegenerated(ShopListScrollerViewController* store);
// Focuses a search box the mod added, when its screen is on screen. True
// when it did.
bool FocusModSearchBox();

// settings.cc
// Focuses the Mod Settings page's filter box, when it is on screen. True when it did.
bool                 FocusModSettingsSearch();
extern const Feature kModSettings;
extern const Feature kShortcutsEntry;

// ship_tech_indicators.cc
extern const Feature kShipTechIndicators;
// The artwork ids of the Forbidden Tech and the Chaos Tech on a ship, 0 without one.
std::array<int64_t, 2> ShipTechArt(int64_t ship_id);

// shop.cc
extern const Feature kGiftsAutoOpen;
extern const Feature kShopLimits;
extern const Feature kSkipRevealSequence;
extern const Feature kArtifactExchange;
extern const Feature kFactionReputation;
// The primary action presses the speedup popup's one-click button. True when the key must not reach the game.
bool SpeedupShortcuts();
// The id of the job the shown speedup popup is for, when it has its one-click button.
std::optional<int32_t> SpeedupPopupJob();
// Presses the speedup popup's one-click button, which spends the speedups the game picks. True when pressed.
bool PressOneClickSpeedup();

// toasts.cc
extern const Feature kToasts;
// A battle's names as its toast shows them: an NPC or marauder's name from its localization id, and a hull's name.
// Empty for an id of 0.
struct BattleResultHeader;
std::string BattleEnemyName(int64_t loca_id);
std::string BattleHullName(BattleResultHeader* header, int64_t hull_id);

// station.cc
extern const Feature kDockLetters;

// streamer.cc
extern const Feature kStreamerMode;
// Called around settings.cc's drawing of a General page row: before, to give back a label it masked; after, to mask
// the player id.
void StreamerReleaseSettingsValue(ButtonAndTextOptionWidget* widget);
void StreamerMaskSettingsValue(ButtonAndTextOptionWidget* widget);

// tracked_objects.cc
extern const Feature kObjectTracker;

// ui_scale.cc
extern const Feature kUiScale;
// Steps the interface, ship or viewer scale by ui_scale_step (the viewer by a quarter of it), for this
// session.
void AdjustUiScale(bool up);
void AdjustUiShipScale(bool up);
void AdjustUiViewerScale(bool up);

// window.cc. Resizing and the cursor are Windows only.
#if _WIN32
extern const Feature kFreeResize;
extern const Feature kCursor;
#endif
// The monitor's physical-to-logical pixel ratio on Windows; 1 elsewhere. Cached until `refresh`.
float WindowDpiScale(bool refresh = false);

// sync/sync.cc
extern const Feature kSync;

#if __APPLE__
// mouse_navigation_mac.mm
extern const Feature kMacNavigationMouse;
#endif
