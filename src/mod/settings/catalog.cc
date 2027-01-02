// Owns the in-game Mod Settings catalog: the pages, every row's label, help and range, and how a row's change is
// written to the settings. Labels and grouping follow Guffawaffle's Mod Settings page.

#include "settings/catalog.h"

#include "file.h"
#include "settings/shortcut_editing.h"
#include "sync/battle_files.h"
#include "text.h"
#include "translations.h"

#include <toml++/toml.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <limits>
#include <memory>
#include <type_traits>

namespace mod_settings
{
namespace
{
  // --- Field access ---

  template <auto Section, auto Member> bool& BoolField(Config& config)
  { return (config.*Section).*Member; }

  template <auto Section, auto Member> double ReadNumber(const Config& config)
  { return static_cast<double>((config.*Section).*Member); }

  template <auto Section, auto Member> void WriteNumber(Config& config, double value)
  {
    auto& field = (config.*Section).*Member;
    if constexpr (std::is_integral_v<std::remove_reference_t<decltype(field)>>)
      field = static_cast<std::remove_reference_t<decltype(field)>>(std::lround(value));
    else
      field = static_cast<std::remove_reference_t<decltype(field)>>(value);
  }

  template <auto Section, auto Member> constexpr bool IsWhole()
  { return std::is_integral_v<std::remove_reference_t<decltype(std::declval<Config&>().*Section.*Member)>>; }

  template <auto Section, auto Member> int ReadEnum(const Config& config)
  { return static_cast<int>((config.*Section).*Member); }

  template <auto Section, auto Member> void WriteEnum(Config& config, int value)
  {
    auto& field = (config.*Section).*Member;
    field       = static_cast<std::remove_reference_t<decltype(field)>>(value);
  }

  // Typed values have no upper limit unless the row sets one; the lowest is zero where the slider reaches it.
  constexpr double kAnyNumber = std::numeric_limits<double>::infinity();
  constexpr double LowestNumber(double slider_min)
  { return slider_min > 0.0 ? std::numeric_limits<double>::min() : slider_min; }

  // The row with its slider reading `name` at zero.
  Row NamedZero(Row row, std::string_view name)
  {
    std::get<Number>(row.control).zero = name;
    return row;
  }
  Row OffAtZero(Row row)
  { return NamedZero(std::move(row), "Off"); }

  // The row of a setting that needs [control] enable_experimental.
  Row Experimental(Row row)
  {
    row.experimental = true;
    return row;
  }

  // The row with its typed values kept between `minimum` and `maximum`.
  Row Limited(Row row, double minimum, double maximum = kAnyNumber)
  {
    auto& number   = std::get<Number>(row.control);
    number.minimum = minimum;
    number.maximum = maximum;
    return row;
  }

#define MOD_FIELD(section, key) &Config::section, &decltype(Config::section)::key

#define TOGGLE(page, section, key, label, timing, help)                                                                \
  Row                                                                                                                  \
  {                                                                                                                    \
    page, #section, #key, label, help, Timing::timing, Toggle                                                          \
    { BoolField<MOD_FIELD(section, key)> }                                                                             \
  }

#define NUMBER(page, section, key, label, timing, unit, low, high, step, help)                                         \
  Row                                                                                                                  \
  {                                                                                                                    \
    page, #section, #key, label, help, Timing::timing, Number                                                          \
    {                                                                                                                  \
      ReadNumber<MOD_FIELD(section, key)>, WriteNumber<MOD_FIELD(section, key)>, low, high, step,                      \
          IsWhole<MOD_FIELD(section, key)>(), unit, LowestNumber(low), kAnyNumber                                      \
    }                                                                                                                  \
  }

#define CHOICE(page, section, key, label, timing, labels, values, help)                                                \
  Row                                                                                                                  \
  {                                                                                                                    \
    page, #section, #key, label, help, Timing::timing, Choice                                                          \
    { labels, values, ReadEnum<MOD_FIELD(section, key)>, WriteEnum<MOD_FIELD(section, key)> }                          \
  }

  // --- Lists and text ---

  template <auto Member> void CopyUi(Config& to, const Config& from)
  { to.ui.*Member = from.ui.*Member; }

  std::string RefuseShips(std::string_view text, bool all_allowed)
  {
    if (std::ranges::any_of(text, [](char c) { return static_cast<unsigned char>(c) < 0x20; }))
      return std::string(Translate("Use a single line of text."));
    constexpr std::string_view kNameEach = "Name each ship. Only the warp lists take * for every ship.";
    if (StripAsciiWhitespace(text) == "*")
      return std::string(all_allowed ? "" : Translate(kNameEach));
    for (const auto& name : StrSplit(text, ',')) {
      if (name.contains('*'))
        return std::string(Translate(all_allowed ? "Use * on its own, for every ship." : kNameEach));
      if (SearchText(name).empty())
        return Translate("\"{{name}}\" is not a ship name.", {{"name", name}});
    }
    return {};
  }

  template <auto Member>
  Row Ships(std::string_view page, std::string_view key, std::string_view label, std::string_view help,
            bool all_allowed)
  {
    return {page,
            "ui",
            key,
            label,
            help,
            Timing::kLive,
            Text{all_allowed ? +[](std::string_view text) { return RefuseShips(text, true); }
                             : +[](std::string_view text) { return RefuseShips(text, false); },
                 CopyUi<Member>, "None"}};
  }

  std::string RefuseImage(std::string_view text)
  {
    text = StripAsciiWhitespace(text);
    if (text.empty())
      return {};
    const auto      path = File::FromUtf8(std::string(text));
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error))
      return std::string(Translate("There is no file at that path."));
    // path::string() throws on Windows for names outside the ANSI code page.
    const auto extension = path.extension().u8string();
    const auto type      = AsciiStrToLower(std::string(extension.begin(), extension.end()));
    if (type == ".png" || type == ".jpg" || type == ".jpeg")
      return {};
    return std::string(Translate("Choose a PNG or JPEG image."));
  }

  // --- Saved battle logs ---

  std::string RefuseFolder(std::string_view text)
  {
    text = StripAsciiWhitespace(text);
    if (text.empty())
      return {};
    const auto      path = File::FromUtf8(text);
    std::error_code error;
    if (!path.is_absolute())
      return std::string(Translate("Enter the full path of a folder."));
    if (!std::filesystem::exists(path.root_path(), error))
      return std::string(Translate("There is no such drive."));
    if (std::filesystem::exists(path, error) && !std::filesystem::is_directory(path, error))
      return std::string(Translate("That path is a file, not a folder."));
    return {};
  }

  std::string DefaultExportFolder()
  {
    std::error_code error;
    const auto      path = std::filesystem::absolute(File::Path(data_sync::kExportFolder), error).u8string();
    return {reinterpret_cast<const char*>(path.data()), path.size()};
  }

  // "0.9 GB", "35 MB".
  std::string SizeText(uint64_t bytes)
  {
    const auto megabytes = static_cast<double>(bytes) / 1e6;
    return megabytes >= 1000.0 ? std::format("{:.1f} GB", megabytes / 1000.0) : std::format("{:.0f} MB", megabytes);
  }

  // How many are saved and what the limit amounts to, which follows the slider as it moves.
  std::string SavedBattlesText()
  {
    const auto saved = data_sync::SavedBattleFiles();
    const auto limit = static_cast<uint64_t>(Config::Get().local_export.battle_limit);
    if (saved.failing)
      return std::string(Translate("Could not save. Check the folder."));
    if (limit == 0)
      return Translate("{{count}} saved, {{size}}",
                       {{"count", std::to_string(saved.count)}, {"size", SizeText(saved.bytes)}});
    const auto days = std::floor(data_sync::EstimatedDays(saved, limit));
    const auto room = SizeText(data_sync::EstimatedBytes(saved, limit));
    if (days < 2.0)
      return Translate("{{count}} of {{limit}} (about {{size}})",
                       {{"count", std::to_string(saved.count)}, {"limit", std::to_string(limit)}, {"size", room}});
    return Translate("{{count}} of {{limit}} (about {{size}}, {{days}} days)", {{"count", std::to_string(saved.count)},
                                                                                {"limit", std::to_string(limit)},
                                                                                {"size", room},
                                                                                {"days", std::format("{:.0f}", days)}});
  }

  // The folder can be missing until the first battle is saved.
  bool HasSavedBattles()
  {
    std::error_code error;
    const auto      folder = data_sync::SavedBattleFiles().folder;
    return open_folder && !folder.empty() && std::filesystem::is_directory(folder, error);
  }

  bool OpenSavedBattles()
  {
    std::error_code error;
    open_folder(std::filesystem::absolute(data_sync::SavedBattleFiles().folder, error));
    return true;
  }

  int BannerState(std::string_view name)
  {
    for (const auto& type : BannerTypes())
      if (type.name == name)
        return type.state;
    return -1;
  }

  template <auto Member> bool HasBanner(const Config& config, std::string_view name)
  { return std::ranges::contains(config.ui.*Member, BannerState(name)); }

  template <auto Member> std::string WithBanner(const Config& config, std::string_view name, bool on)
  {
    std::string text;
    for (const auto& type : BannerTypes())
      if (type.name == name ? on : std::ranges::contains(config.ui.*Member, type.state))
        text += (text.empty() ? "" : ", ") + std::string(type.name);
    return text;
  }

  bool HasFaction(const Config& config, std::string_view name)
  { return std::ranges::contains(config.ui.daily_bulk_claim_factions, name); }

  // "none" when every faction is off, because a blank setting means all of them.
  std::string WithFaction(const Config& config, std::string_view name, bool on)
  {
    std::string text;
    for (const std::string_view faction : {"federation", "klingon", "romulan"})
      if (faction == name ? on : HasFaction(config, faction))
        text += (text.empty() ? "" : ",") + std::string(faction);
    return text.empty() ? "none" : text;
  }

  Row Faction(std::string_view page, std::string_view name, std::string_view label)
  {
    return {page,
            "ui",
            "daily_bulk_claim_factions",
            label,
            "Include this faction's dailies in the Daily Goals Claim All. With all three off, only dailies that belong "
            "to no faction are claimed.",
            Timing::kReopen,
            ListItem{name, HasFaction, WithFaction, CopyUi<&Config::Ui::daily_bulk_claim_factions>}};
  }

  // "ArmadaBattleWon" as "Armada battle won".
  std::string BannerLabel(std::string_view name)
  {
    std::string label;
    for (const char c : name) {
      const bool upper = c >= 'A' && c <= 'Z';
      if (upper && !label.empty())
        label += ' ';
      label += upper && !label.empty() ? static_cast<char>(c - 'A' + 'a') : c;
    }
    return label;
  }

  // A row for each banner type, on when the list names it.
  template <auto Member>
  void AddBanners(std::vector<Row>& rows, std::string_view page, std::string_view key, std::string_view help)
  {
    static const auto labels = [] {
      std::vector<std::string> made;
      for (const auto& type : BannerTypes())
        made.push_back(BannerLabel(type.name));
      return made;
    }();
    const auto types = BannerTypes();
    for (size_t i = 0; i < types.size(); ++i)
      rows.push_back({page, "ui", key, labels[i], help, Timing::kLive,
                      ListItem{types[i].name, HasBanner<Member>, WithBanner<Member>, CopyUi<Member>}});
  }

  // --- Pages ---

  constexpr std::string_view kControls      = "Controls";
  constexpr std::string_view kShortcuts     = "Shortcuts";
  constexpr std::string_view kCamera        = "Camera";
  constexpr std::string_view kInterface     = "Interface & Scale";
  constexpr std::string_view kTravel        = "Map & Travel";
  constexpr std::string_view kPreviews      = "Previews & Cargo";
  constexpr std::string_view kClaims        = "Claims & Confirmations";
  constexpr std::string_view kOfficers      = "Officers & Ships";
  constexpr std::string_view kSearch        = "Search & Filters";
  constexpr std::string_view kChat          = "Chat";
  constexpr std::string_view kNotifications = "Notifications";
  constexpr std::string_view kHidden        = "Hidden Banners";
#if _WIN32
  constexpr std::string_view kNotify = "Windows Notifications";
#elif __APPLE__
  constexpr std::string_view kNotify = "Mac Notifications";
#endif
  constexpr std::string_view kHud      = "HUD Buttons";
  constexpr std::string_view kLabels   = "Fleet Labels";
  constexpr std::string_view kLoading  = "Loading Screens";
  constexpr std::string_view kExports  = "Exports";
  constexpr std::string_view kAdvanced = "Advanced & Configuration";

  // Followed by a page below Shortcuts for each group of them.
  constexpr Page kPages[] = {
      {kRootTitle, {}},          {kControls, kRootTitle}, {kShortcuts, kRootTitle}, {kCamera, kRootTitle},
      {kInterface, kRootTitle},  {kTravel, kRootTitle},   {kPreviews, kRootTitle},  {kClaims, kRootTitle},
      {kOfficers, kRootTitle},   {kSearch, kRootTitle},   {kChat, kRootTitle},      {kNotifications, kRootTitle},
      {kHidden, kNotifications},
#if _WIN32 || __APPLE__
      {kNotify, kNotifications},
#endif
      {kHud, kRootTitle},        {kLabels, kRootTitle},   {kLoading, kRootTitle},   {kExports, kRootTitle},
      {kAdvanced, kRootTitle},
  };

  // --- Choices ---

  const std::vector<std::string_view> kHudLabels{"Auto", "Always", "Never"};
  const std::vector<std::string_view> kHudValues{"auto", "always", "never"};
  const std::vector<std::string_view> kOrbitGalaxyLabels{"Game", "Mod"};
  const std::vector<std::string_view> kOrbitGalaxyValues{"game", "mod"};
  const std::vector<std::string_view> kLabelDetailLabels{"Native", "Expanded", "Compact", "Threshold"};
  const std::vector<std::string_view> kLabelDetailValues{"native", "expanded", "compact", "threshold"};
  const std::vector<std::string_view> kSoundLabels{"Off",   "Default", "Info", "Success", "Warning",
                                                   "Alarm", "Arrival", "Soft", "Ping",    "Repair"};
  const std::vector<std::string_view> kSoundValues{"none",  "default", "info", "success", "warning",
                                                   "alarm", "arrival", "soft", "ping",    "repair"};

  std::string ConfigPath()
  {
    const auto path = File::Path(File::Config()).u8string();
    return {reinterpret_cast<const char*>(path.data()), path.size()};
  }

  std::vector<Row> BuildRows()
  {
    std::vector<Row> rows{
        TOGGLE(kRootTitle, control, save_settings, "Save changes to TOML", kLive,
               "Write the changes made here to the settings file. When off, changes last for this session."),
        Row{kRootTitle,
            {},
            {},
            "Save now",
            "Write this session's changes to the settings file once, including those made with shortcuts. "
            "Later changes are only saved if Save changes to TOML is on.",
            Timing::kLive,
            Button{"SAVE", UnsavedText, [] { return Config::UnsavedChanges() != 0; }, Config::SaveChanges}},

        // Controls
        TOGGLE(kControls, control, hotkeys_enabled, "Enable mod shortcuts", kLive,
               "Use the mod's keyboard and mouse shortcuts. Off also turns off the game's own shortcuts."),
        TOGGLE(kControls, control, hotkeys_extended, "Extended shortcut actions", kLive,
               "Enable the extended set of mod shortcut actions."),
        TOGGLE(kControls, control, use_scopely_hotkeys, "Use the game's own shortcuts", kLive,
               "The game uses its own shortcuts instead of the mod's shortcut bindings."),
        TOGGLE(kControls, control, show_modify_shortcuts, "Show Modify Shortcuts in Settings", kReopen,
               "Show the game's own Modify Shortcuts entry in Settings even while the mod's shortcuts are in use."),
        TOGGLE(kControls, control, queue_enabled, "Enable action queue", kLive,
               "Turn on the Kir'Shara action queue by default."),
        TOGGLE(kControls, control, kirshara_fixes, "Kir'Shara queue protections", kLive,
               "Protect and recover Kir'Shara queues after target or address changes."),
        TOGGLE(kControls, control, primary_requires_visible_target, "Require a visible primary target", kLive,
               "Only allow the primary action when the selected target is visible in the current view."),
        TOGGLE(kControls, control, primary_protects_queue, "Protect queue from primary action", kLive,
               "Block Primary Action while the selected ship has queued targets. "
               "You can still add targets, clear the queue and cancel warp."),
        TOGGLE(kControls, control, repair_speedups, "Repair shortcut uses speedups", kLive,
               "After starting a repair and asking for help, further presses of the repair shortcut open the speedups, "
               "spend them down to the free time, and take the free repair."),
        NUMBER(kControls, control, select_timer, "Ship selection double-tap", kLive, "ms", 100.0f, 1500.0f, 50.0f,
               "Pressing a ship's number again within this time flies the camera to it."),
#if __APPLE__
        TOGGLE(kControls, control, macos_navigation_mouse, "Mouse back and forward buttons", kLive,
               "Use the mouse's navigation buttons on macOS."),
#endif
        TOGGLE(kControls, ui, arrow_keys_to_select_ship, "Arrow keys select ships", kLive,
               "Use Left and Right to select the previous or next ship in the fleet management dock."),
        TOGGLE(kControls, ui, disable_move_keys, "Disable keyboard movement", kLive,
               "Turn off map movement with the movement keys."),
        TOGGLE(kControls, ui, disable_escape_exit, "Block Escape exit prompt", kLive,
               "Stop Escape from opening the game's exit prompt, except for an enabled double-tap."),
        NUMBER(kControls, ui, disable_escape_exit_timer, "Escape double-tap to exit", kLive, "ms", 0.0f, 1500.0f, 50.0f,
               "Two Escape presses within this time open the exit prompt. Zero never opens it."),

        // Camera
        NUMBER(kCamera, graphics, zoom, "System zoom-out distance", kLive, "", 1000.0f, 10000.0f, 250.0f,
               "The farthest system zoom. Higher values also show labels from farther away."),
        NUMBER(kCamera, graphics, default_system_zoom, "Default system zoom", kLive, "", 0.0f, 6000.0f, 50.0f,
               "The zoom used on entering a system. Zero keeps the game's."),
        TOGGLE(kCamera, graphics, use_presets_as_default, "Use last preset as default zoom", kLive,
               "A zoom preset you use becomes the default zoom."),
        NUMBER(kCamera, graphics, system_zoom_preset_1, "Zoom preset 1", kLive, "", 0.0f, 6000.0f, 50.0f,
               "Distance for zoom preset 1."),
        NUMBER(kCamera, graphics, system_zoom_preset_2, "Zoom preset 2", kLive, "", 0.0f, 6000.0f, 50.0f,
               "Distance for zoom preset 2."),
        NUMBER(kCamera, graphics, system_zoom_preset_3, "Zoom preset 3", kLive, "", 0.0f, 6000.0f, 50.0f,
               "Distance for zoom preset 3."),
        NUMBER(kCamera, graphics, system_zoom_preset_4, "Zoom preset 4", kLive, "", 0.0f, 6000.0f, 50.0f,
               "Distance for zoom preset 4."),
        NUMBER(kCamera, graphics, system_zoom_preset_5, "Zoom preset 5", kLive, "", 0.0f, 10000.0f, 50.0f,
               "Distance for zoom preset 5."),
        NUMBER(kCamera, graphics, keyboard_zoom_speed, "Keyboard zoom speed", kLive, "", 25.0f, 1000.0f, 25.0f,
               "How fast the zoom keys zoom in System View."),
        Limited(NUMBER(kCamera, graphics, system_pan_speed, "System pan speed", kLive, "x", 0.1f, 5.0f, 0.1f,
                       "System View panning speed multiplier."),
                0.1, 10.0),
        Limited(NUMBER(kCamera, graphics, galaxy_pan_speed, "Galaxy pan speed", kLive, "x", 0.1f, 5.0f, 0.1f,
                       "Galaxy View panning speed multiplier."),
                0.1, 10.0),
        Limited(NUMBER(kCamera, graphics, system_pan_momentum_falloff, "Pan glide", kLive, "", 0.0f, 0.99f, 0.01f,
                       "How much panning speed is kept after letting go. Higher values glide longer."),
                0.0, 0.99),
        Experimental(TOGGLE(kCamera, graphics, disable_target_camera_lock, "Keep the camera free on select", kLive,
                            "Keep the system camera free when selecting a target.")),
        NUMBER(kCamera, graphics, haven_zoom, "Haven zoom-out distance", kLive, "", 0.0f, 6000.0f, 250.0f,
               "The farthest Haven zoom. Zero keeps the game's."),
        Limited(NUMBER(kCamera, graphics, interior_zoom_scale, "Station interior zoom-out", kLive, "x", 1.0f, 4.0f,
                       0.1f, "Multiplies the station interior's zoom-out limit. One keeps the game's."),
                1.0),

        // Interface & Scale
        // A typed scale far off this range would leave Settings itself unusable.
        Limited(NUMBER(kInterface, graphics, ui_scale, "Interface scale", kLive, "x", 0.2f, 2.0f, 0.05f,
                       "Scale of the game interface."),
                0.1, 5.0),
        NUMBER(kInterface, graphics, ui_scale_step, "Scale shortcut step", kLive, "x", 0.01f, 0.5f, 0.01f,
               "How much the interface scale shortcuts change the scale."),
        NUMBER(kInterface, graphics, ui_scale_ship, "Ship scale", kLive, "x", 0.25f, 3.0f, 0.05f,
               "Scale of ship models in System View."),
        NUMBER(kInterface, graphics, ui_scale_viewer, "Viewer scale", kReopen, "x", 0.25f, 3.0f, 0.05f,
               "Scale of the ship and officer viewers."),
        NUMBER(kInterface, graphics, fr_scale, "Planet backdrop scale", kRestart, "x", 0.5f, 4.0f, 0.1f,
               "Scale of the system planet backdrop."),
        TOGGLE(kInterface, graphics, plain_system_background, "Plain system background", kLive,
               "Replace the stars and nebulas behind a system with black and a large, faint mod logo."),
        TOGGLE(kInterface, graphics, use_haven_winter_theme, "Haven winter theme", kLive,
               "Cover the Haven in snow, with frozen water, Christmas trees and falling snowflakes."),
#if _WIN32
        TOGGLE(kInterface, graphics, allow_cursor, "Allow cursor changes", kLive,
               "Let the game replace the mouse cursor."),
        TOGGLE(kInterface, graphics, free_resize, "Free window resizing", kRestart, "Allow any window size."),
#endif
        TOGGLE(kInterface, ui, orbit_menu_left, "Left orbit menu", kLive,
               "Replace the Alliance and Inbox buttons with one button that opens a ring of shortcuts."),
        TOGGLE(kInterface, ui, orbit_menu_right, "Right orbit menu", kLive,
               "Replace the system, galaxy and station buttons with one button that opens a ring of views."),
        CHOICE(kInterface, ui, orbit_galaxy_button, "Orbit menu Galaxy button", kLive, kOrbitGalaxyLabels,
               kOrbitGalaxyValues,
               "Game works like the game's own Galaxy button. Mod works like the Galaxy shortcut (G)."),
        TOGGLE(kInterface, ui, only_show_first_popup, "Show only the first popup", kLive,
               "Show the first popup advert and suppress the rest."),
        TOGGLE(kInterface, ui, focus_search, "Search-focus shortcut", kLive,
               "Allow the shortcut that focuses the search box on supported screens."),
        TOGGLE(kInterface, ui, new_cosmetics_first, "New cosmetics first", kReopen,
               "List new avatars, frames and player titles first on the avatar selection screen."),
        TOGGLE(kInterface, ui, sort_faction_reputation, "Sort faction reputation", kReopen,
               "List Federation, Klingon and Romulan first in the faction store's reputation popup, then factions "
               "still in progress, then completed ones by name."),

        // Map & Travel
        TOGGLE(kTravel, graphics, galactic_anomaly_timer, "Galactic Anomaly timer", kLive,
               "Show the remaining Galactic Anomaly time below Help All, Engage and Claim."),
        TOGGLE(kTravel, graphics, mirror_space_timer, "Mirror Space timer", kLive,
               "Show the remaining Mirror Space time."),
        Row{kTravel, "ui", "auto_confirm_instant_warp", "Instant warp auto-confirm",
            "Answer the instant-warp prompt automatically with regular warp or instant jump.", Timing::kLive,
            Choice{{"Ask", "Warp", "Jump"},
                   {"none", "warp", "jump"},
                   ReadEnum<MOD_FIELD(ui, auto_confirm_instant_warp)>,
                   WriteEnum<MOD_FIELD(ui, auto_confirm_instant_warp)>}},
        OffAtZero(NUMBER(kTravel, ui, instant_warp_jump_after, "Jump when a warp takes", kLive, "s", 0.0f, 600.0f, 5.0f,
                         "Jump without asking when the warp would take at least this long. Ships in the lists below "
                         "follow their list instead. Shorter warps, and jumps you cannot make or pay for, use Instant "
                         "warp auto-confirm.")),
        Ships<&Config::Ui::instant_warp_auto_jump>(
            kTravel, "instant_warp_auto_jump", "Always jump with these ships",
            "Ship names, separated by commas, that always take the instant jump. * is every ship.", true),
        Ships<&Config::Ui::instant_warp_auto_warp>(
            kTravel, "instant_warp_auto_warp", "Always warp with these ships",
            "Ship names, separated by commas, that always take the regular warp. * is every ship.", true),
        Ships<&Config::Ui::instant_warp_always_ask>(
            kTravel, "instant_warp_always_ask", "Always ask for these ships",
            "Ship names, separated by commas, that always show the instant-warp prompt, whatever the other lists say. "
            "* is every ship.",
            true),

        // Previews & Cargo
        TOGGLE(kPreviews, ui, disable_preview_locate, "Block Locate with an open preview", kLive,
               "Stop the Locate shortcut while a ship or node preview is open."),
        TOGGLE(kPreviews, ui, disable_preview_recall, "Block Recall with an open preview", kLive,
               "Stop the Recall shortcut while a ship or node preview is open."),
        TOGGLE(kPreviews, ui, show_cargo_default, "Automatically open cargo", kLive,
               "Show the cargo of a selected target when its preview opens."),
        TOGGLE(kPreviews, ui, show_player_cargo, "Player cargo", kLive, "Show cargo for player fleets."),
        TOGGLE(kPreviews, ui, show_station_cargo, "Station cargo", kLive, "Show cargo for stations."),
        TOGGLE(kPreviews, ui, show_hostile_cargo, "Hostile cargo", kLive, "Show cargo for hostiles."),
        TOGGLE(kPreviews, ui, show_armada_cargo, "Armada cargo", kLive, "Show cargo for Armada targets."),
        Experimental(TOGGLE(kPreviews, ui, mining_preview_auto_open, "Inspect occupied mining nodes", kLive,
                            "Start inspecting another player's occupied mining node when player cargo opens.")),
        Experimental(TOGGLE(kPreviews, ui, mining_preview_cargo_first, "Mining preview starts with cargo", kLive,
                            "Start with cargo, then ship strength, then the mining card. Off swaps the first two.")),
        TOGGLE(kPreviews, ui, highlight_opc_fleets, "Highlight over-capacity fleets", kLive,
               "Highlight your deployed ships when their cargo exceeds the protected capacity."),
        TOGGLE(kPreviews, ui, fleet_hud_opc_eta, "Protected cargo time", kLive,
               "Show when a mining ship will exceed protected capacity or finish the node safely."),
#if _WIN32
        TOGGLE(kPreviews, ui, instant_cargo_counter, "Instant cargo counter", kRestart,
               "Show cargo used and capacity at once instead of counting up."),
#endif
        TOGGLE(kPreviews, ui, format_cargo_values, "Format cargo values", kRestart,
               "Use Cargo decimal places for abbreviated cargo values."),
        Limited(NUMBER(kPreviews, ui, cargo_significant_decimals, "Cargo decimal places", kReopen, "", 0.0f, 6.0f, 1.0f,
                       "Decimal places in abbreviated cargo values such as 1.25M."),
                0.0, 6.0),

        // Claims & Confirmations
        TOGGLE(kClaims, ui, auto_open_bulk_claim_flyout, "Automatically open bulk claims", kLive,
               "Open the bulk gift claim drawer automatically."),
        TOGGLE(kClaims, ui, daily_bulk_claim_toggle_default_on, "Daily bulk claims on by default", kLive,
               "Turn the Daily Goals Claim All toggle on the first time the screen opens each session."),
        Faction(kClaims, "federation", "Claim Federation dailies"),
        Faction(kClaims, "klingon", "Claim Klingon dailies"),
        Faction(kClaims, "romulan", "Claim Romulan dailies"),
        TOGGLE(kClaims, ui, always_skip_reveal_sequence, "Skip reward reveal sequences", kLive,
               "Skip the reveal animation and open the boxes."),
        TOGGLE(kClaims, ui, auto_confirm_ft_upgrade, "Confirm Forbidden Tech upgrades", kLive,
               "Confirm Forbidden Tech level and tier upgrades automatically."),
        TOGGLE(kClaims, ui, auto_confirm_alliance_contribution, "Confirm max-level alliance contributions", kLive,
               "Skip the max-level warning when contributing to an alliance."),
        TOGGLE(kClaims, ui, auto_confirm_reveal_ability, "Confirm Excelsior reveal", kLive,
               "Skip the Excelsior Decloaking Deflector confirmation."),
        TOGGLE(kClaims, ui, disable_exchange_all, "Hide artifact Exchange All", kReopen,
               "Hide Exchange All in the artifact shards popup. Single exchanges stay."),
        Limited(NUMBER(kClaims, ui, extend_chest_purchase_max, "Maximum chest quantity", kRestart, "", 0.0f, 160.0f,
                       1.0f, "Maximum for tagged chest-purchase sliders. Zero turns this off."),
                0.0, 160.0),
        TOGGLE(kClaims, ui, extend_donation_slider, "Extend donation slider", kReopen,
               "Extend the donation slider up to Maximum donation quantity."),
        NUMBER(kClaims, ui, extend_donation_max, "Maximum donation quantity", kReopen, "", 1.0f, 500.0f, 1.0f,
               "The extended donation slider's maximum."),

        // Officers & Ships
        TOGGLE(kOfficers, ui, double_click_to_assign_ship, "Double-click to assign ship", kLive,
               "Double-click a ship in the fleet management dock to assign it."),
        TOGGLE(kOfficers, ui, dock_syncmanagement, "Keep dock selection in sync", kLive,
               "Keep the dock selection in sync with Manage Ships."),
        Ships<&Config::Ui::pinned_ships>(kOfficers, "pinned_ships", "Pinned ships",
                                         "Ship names, separated by commas, always listed first in the fleet "
                                         "management dock.",
                                         false),
        TOGGLE(kOfficers, ui, show_dock_letters, "Dock letters on the station", kLive,
               "Show the dock letter after the level on each drydock platform in the station's exterior view."),
        TOGGLE(kOfficers, ui, officer_sort, "Below Deck Ability sorting", kRestart,
               "Restore the Below Deck Ability officer sort option."),
        TOGGLE(kOfficers, ui, officer_reset_buttons, "Assign Officers reset buttons", kReopen,
               "Add buttons to Assign Officers that clear the crew and, beside the name filter, the whole filter."),
        TOGGLE(kOfficers, ui, officer_grey_unavailable, "Fade unavailable officers", kReopen,
               "Fade officers on Assign Officers' list who sit on a ship in space or on an away team."),
        TOGGLE(kOfficers, ui, lower_decks, "Below decks officers", kReopen,
               "Show below-decks officers on scans, battle reports and the ship screen."),
        TOGGLE(kOfficers, ui, forbidden_tech_ship_name, "Forbidden Tech ship name", kReopen,
               "Show the equipped ship's name in Forbidden Tech details."),
        TOGGLE(kOfficers, ui, show_ship_tech_indicators, "Ship technology indicators", kLive,
               "On Swap Ship tiles, show equipped Forbidden Tech on the left and Chaos Tech on the right."),
        TOGGLE(kOfficers, ui, show_ship_tech_indicator_backgrounds, "Technology indicator backgrounds", kLive,
               "Add a dark background behind the technology icons on Swap Ship tiles."),
        TOGGLE(kOfficers, buffs, use_out_of_dock_power, "Use out-of-dock power", kRestart,
               "Show out-of-dock power for docked ships."),
        TOGGLE(kOfficers, ui, reverse_haven_history, "Newest Haven help first", kReopen,
               "Show the newest Haven help-history entries first."),
        TOGGLE(kOfficers, ui, show_haven_building_name, "Haven building names", kLive,
               "Show the selected Haven building's name above its arc of actions."),

        // Search & Filters
        TOGGLE(kSearch, ui, artifact_search, "Artifact Gallery search", kReopen,
               "Add a search box and a Hide max filter to the Artifact Gallery."),
        TOGGLE(kSearch, ui, artifact_hide_max_default_on, "Artifact Hide max on by default", kReopen,
               "Start each session with the Artifact Gallery's Hide max checkbox ticked."),
        TOGGLE(kSearch, ui, battlelog_search, "Battle log search", kReopen,
               "Add a search box to the Inbox's battle reports."),
        TOGGLE(kSearch, ui, officer_preset_search, "Officer Presets search", kReopen,
               "Add a search box to Officer Presets that matches preset, synergy and officer names."),
        TOGGLE(kSearch, ui, exocomp_search, "Exocomp search", kReopen, "Add a search box for owned exocomps."),
        TOGGLE(kSearch, ui, store_search, "Store search", kReopen, "Add a search box to the stores."),
        TOGGLE(kSearch, ui, ship_can_build, "Can build filter", kReopen,
               "Add a Can build checkbox that hides hulls without all their blueprints."),
        TOGGLE(kSearch, ui, ship_can_build_default_on, "Can build on by default", kReopen,
               "Start each session with ship construction's Can build checkbox ticked."),
        TOGGLE(kSearch, ui, officer_hide_max, "Officers Hide max filter", kReopen,
               "Add a Hide max checkbox that hides fully upgraded officers on the Officers screen."),
        TOGGLE(kSearch, ui, officer_hide_max_default_on, "Officers Hide max on by default", kReopen,
               "Start each session with the Officers screen's Hide max checkbox ticked."),
        TOGGLE(kSearch, ui, tech_search, "Forbidden and Chaos Tech search", kReopen,
               "Add a search box to Forbidden Tech and Chaos Tech."),

        // Chat
        TOGGLE(kChat, ui, show_player_title, "Show player titles", kReopen, "Show player title rows in chat messages."),
        TOGGLE(kChat, ui, hide_broadcast_button, "Hide broadcast button", kReopen,
               "Hide the alliance broadcast button in side chat. Full-screen chat keeps it."),
        TOGGLE(kChat, ui, streamer_mode, "Streamer mode", kReopen,
               "Hide what tells viewers who and where you are. The Streamer settings choose what."),
        TOGGLE(kChat, ui, streamer_hide_system, "Streamer: hide system name", kReopen,
               "In streamer mode, show Hidden in place of the system name and level in the HUD."),
        TOGGLE(kChat, ui, streamer_hide_player_id, "Streamer: hide player ID", kReopen,
               "In streamer mode, show only the first and last characters of your player ID. Copy still copies all "
               "of it."),
        TOGGLE(kChat, ui, streamer_hide_bookmarks, "Streamer: hide bookmark names", kReopen,
               "In streamer mode, shorten the names of bookmarks shared in chat to their first letter."),
        TOGGLE(kChat, ui, streamer_keep_chat_closed, "Streamer: keep side chat closed", kLive,
               "In streamer mode, keep alliance side chat from opening on login."),
        TOGGLE(kChat, ui, auto_open_chat, "Open alliance chat on login", kLive,
               "Open the alliance side chat once per login."),
        NUMBER(kChat, ui, default_chat_width, "Side chat width", kReopen, "", 0.0f, 1500.0f, 25.0f,
               "The side chat's initial width. Zero keeps the game's."),
        TOGGLE(kChat, ui, disable_galaxy_chat, "Disable galaxy chat", kRestart, "Remove Galaxy chat."),
        TOGGLE(kChat, ui, disable_veil_chat, "Disable Veil chat", kRestart, "Remove Veil chat."),

        // Notifications
        CHOICE(kNotifications, audio, alert_victory, "Victory sound", kLive, kSoundLabels, kSoundValues,
               "The sound played for a victory banner."),
        CHOICE(kNotifications, audio, alert_defeat, "Defeat sound", kLive, kSoundLabels, kSoundValues,
               "The sound played for a defeat banner."),
        CHOICE(kNotifications, audio, alert_armada_created, "Armada created sound", kLive, kSoundLabels, kSoundValues,
               "The sound played when an Armada is created."),
        CHOICE(kNotifications, audio, alert_armada_battle_won, "Armada victory sound", kLive, kSoundLabels,
               kSoundValues, "The sound played for an Armada victory."),
        CHOICE(kNotifications, audio, alert_armada_battle_lost, "Armada defeat sound", kLive, kSoundLabels,
               kSoundValues, "The sound played for an Armada defeat."),
        CHOICE(kNotifications, audio, alert_private_message, "Private message sound", kLive, kSoundLabels, kSoundValues,
               "The sound played for a new private message from a player you have not muted."),

        // HUD Buttons
        CHOICE(kHud, ui, hud_q_trials, "Q's Trials", kLive, kHudLabels, kHudValues,
               "When the Q's Trials HUD button shows."),
        CHOICE(kHud, ui, hud_field_training, "Field Training", kLive, kHudLabels, kHudValues,
               "When the Field Training HUD button shows."),
        CHOICE(kHud, ui, hud_outposts, "Outposts", kLive, kHudLabels, kHudValues,
               "When the Outposts HUD button shows."),
        CHOICE(kHud, ui, hud_missions, "Missions", kLive, kHudLabels, kHudValues,
               "When the Missions HUD button shows."),

        // Fleet Labels
        TOGGLE(kLabels, graphics, ship_hotkey_badges, "Ship shortcut badges", kLive,
               "Show the shortcut for selecting each of your ships in place of its dock letter in System View."),
        Row{kLabels, "graphics", "zoom_label_player_detail", "Player label detail",
            "The detail shown on player fleet labels in System View.", Timing::kLive,
            Choice{kLabelDetailLabels, kLabelDetailValues,
                   [](const Config& c) { return static_cast<int>(c.graphics.zoom_label_player.detail); },
                   [](Config& c, int v) { c.graphics.zoom_label_player.detail = static_cast<FleetLabelDetail>(v); }}},
        Row{kLabels, "graphics", "zoom_label_player_threshold", "Player label threshold",
            "With Threshold detail, the zoom where player labels turn compact: 0 is always compact, 1 always "
            "expanded.",
            Timing::kLive,
            Number{[](const Config& c) { return static_cast<double>(c.graphics.zoom_label_player.zoom_threshold); },
                   [](Config& c, double v) { c.graphics.zoom_label_player.zoom_threshold = static_cast<float>(v); },
                   0.0f, 1.0f, 0.01f, false, "", 0.0, 1.0}},
        Row{kLabels, "graphics", "zoom_label_non_player_detail", "Other label detail",
            "The detail shown on other fleets' labels in System View.", Timing::kLive,
            Choice{
                kLabelDetailLabels, kLabelDetailValues,
                [](const Config& c) { return static_cast<int>(c.graphics.zoom_label_non_player.detail); },
                [](Config& c, int v) { c.graphics.zoom_label_non_player.detail = static_cast<FleetLabelDetail>(v); }}},
        Row{kLabels, "graphics", "zoom_label_non_player_threshold", "Other label threshold",
            "With Threshold detail, the zoom where other fleets' labels turn compact.", Timing::kLive,
            Number{[](const Config& c) { return static_cast<double>(c.graphics.zoom_label_non_player.zoom_threshold); },
                   [](Config& c, double v) { c.graphics.zoom_label_non_player.zoom_threshold = static_cast<float>(v); },
                   0.0f, 1.0f, 0.01f, false, "", 0.0, 1.0}},

        // Loading Screens
        TOGGLE(kLoading, graphics, loader_enabled, "Custom loading background", kRestart,
               "Use the mod's loading image on the login screen."),
        Row{kLoading, "graphics", "loader_image", "Loading image",
            "The path of a PNG or JPEG image for the loading screens. Leave it blank for the mod's own image.",
            Timing::kRestart,
            Text{RefuseImage,
                 [](Config& to, const Config& from) { to.graphics.loader_image = from.graphics.loader_image; },
                 "The mod's image", true}},
        TOGGLE(kLoading, graphics, loader_transition, "Custom transition background", kRestart,
               "Use the loading image on transition screens."),
        TOGGLE(kLoading, graphics, loader_transition_black, "Black transition background", kRestart,
               "Keep a black background on transition screens."),
        TOGGLE(kLoading, graphics, loader_tip_enabled, "Loading tips", kRestart, "Show the custom loading-screen tip."),
        NUMBER(kLoading, graphics, loader_logo_scale, "Loading logo scale", kRestart, "x", 0.25f, 3.0f, 0.05f,
               "Size of the logo on the loading screen."),

        // Exports
        TOGGLE(kExports, local_export, battlelogs, "Save battle logs", kLive,
               "Save every new battle as a file on this computer, for battle log viewers and your own tools. Each "
               "battle is downloaded from the game server once. This does not need a sync target."),
        NamedZero(NUMBER(kExports, local_export, battle_limit, "Battle logs to keep", kLive, "", 0.0f, 20000.0f, 500.0f,
                         "How many battle logs to keep. Once there are more, each new battle deletes the oldest, two "
                         "at most. Only battle logs this export saved are counted or deleted, never others in the "
                         "folder. Zero keeps all of them."),
                  "No limit"),
        Row{kExports, "local_export", "folder", "Export folder",
            "The parent folder for everything the mod exports. The mod creates subfolders in it, such as one for the "
            "battle logs of each account. Clear the box to go back to the default. Files already saved are not moved.",
            Timing::kLive,
            Text{RefuseFolder,
                 [](Config& to, const Config& from) { to.local_export.folder = from.local_export.folder; },
                 {}, false, DefaultExportFolder}},
        Row{kExports,
            {},
            {},
            "Saved battle logs",
            "How many battle logs are saved, and the space and days of battles the limit amounts to. Both are "
            "estimates from the ones saved so far.",
            Timing::kLive,
            Button{"OPEN", SavedBattlesText, HasSavedBattles, OpenSavedBattles}},

        // Advanced & Configuration
        Row{kAdvanced, {}, {}, "Settings file", "Where the mod reads its settings.", Timing::kLive, Info{ConfigPath}},
        Row{kAdvanced,
            {},
            {},
            "Kept in the settings file",
            "Settings that stay in the settings file.",
            Timing::kLive,
            Info{[] {
              return std::string(Translate("Sync, [patches] and [config] are edited in the settings file."));
            }}},
    };
    AddBanners<&Config::Ui::disabled_banner_types>(rows, kHidden, "disabled_banner_types",
                                                   "On hides this type of banner.");
#if _WIN32 || __APPLE__
    AddBanners<&Config::Ui::notify_banner_types>(rows, kNotify, "notify_banner_types",
                                                 "Also send this type of banner as a desktop notification.");
#endif
    for (const auto& shortcut : ShortcutLabels())
      rows.push_back({shortcut.page, "shortcuts", Shortcut::SettingOf(shortcut.action).key, shortcut.label,
                      shortcut.help, Timing::kLive, Keys{shortcut.action}});
    return rows;
  }

#undef TOGGLE
#undef NUMBER
#undef CHOICE
#undef MOD_FIELD

} // namespace

std::span<const Page> Pages()
{
  static const auto pages = [] {
    std::vector<Page> all(std::begin(kPages), std::end(kPages));
    for (const auto& shortcut : ShortcutLabels())
      if (all.back().title != shortcut.page)
        all.push_back({shortcut.page, kShortcuts});
    return all;
  }();
  return pages;
}

std::span<const Row> Rows()
{
  static const std::vector<Row> rows = BuildRows();
  return rows;
}

std::string Row::Id() const
{
  if (section.empty())
    return std::format("mod.info.{}", label);
  if (const auto* item = std::get_if<ListItem>(&control))
    return std::format("mod.{}.{}.{}", section, key, item->name);
  return std::format("mod.{}.{}", section, key);
}

std::string Row::DisplayLabel() const
{
  const auto name = Translate(label);
  return timing == Timing::kRestart ? Translate("{{name}} (restart)", {{"name", name}}) : std::string(name);
}

const Row* FindRow(std::string_view id)
{
  for (const auto& row : Rows())
    if (row.Id() == id)
      return &row;
  return nullptr;
}

bool RowMatches(const Row& row, std::string_view query)
{
  return (!row.section.empty() || std::holds_alternative<Button>(row.control))
         && SearchMatches(std::format("{} {} {}.{} {} {} {} {} {}", row.label, row.page, row.section, row.key, row.help,
                                      KeysText(row), Translate(row.label), Translate(row.page), Translate(row.help)),
                          query);
}

std::vector<const Row*> SearchRows(std::string_view query)
{
  if (StripAsciiWhitespace(SearchText(query)).empty())
    return {};
  std::vector<const Row*> found;
  for (const auto& row : Rows())
    if (RowMatches(row, query))
      found.push_back(&row);
  return found;
}

bool ToggleValue(const Row& row)
{
  if (const auto* item = std::get_if<ListItem>(&row.control))
    return item->has(Config::Get(), item->name);
  const auto* toggle = std::get_if<Toggle>(&row.control);
  return toggle && toggle->field(Config::Get());
}

double NumberValue(const Row& row)
{
  const auto* number = std::get_if<Number>(&row.control);
  return number ? number->read(Config::Get()) : 0.0;
}

int ChoiceValue(const Row& row)
{
  const auto* choice = std::get_if<Choice>(&row.control);
  return choice ? choice->read(Config::Get()) : -1;
}

std::string TextValue(const Row& row)
{ return Config::SettingText(row.section, row.key); }

std::string TypedText(const Row& row)
{
  const auto* text  = std::get_if<Text>(&row.control);
  auto        value = TextValue(row);
  return value.empty() && text && text->fallback ? text->fallback() : value;
}

std::string ShownText(const Row& row)
{
  const auto* text  = std::get_if<Text>(&row.control);
  auto        value = TypedText(row);
  return value.empty() && text ? std::string(Translate(text->blank)) : value;
}

std::string KeysText(const Row& row)
{
  const auto* keys = std::get_if<Keys>(&row.control);
  if (!keys)
    return {};
  if (!KeysOff(row).empty())
    return std::string(Translate("Off"));
  auto text = Shortcut::Describe(keys->action);
  return text.empty() ? std::string(Translate("None")) : text;
}

std::string_view KeysOff(const Row& row)
{
  const auto& control = Config::Get().control;
  const auto* keys    = std::get_if<Keys>(&row.control);
  const auto  tier    = keys ? Shortcut::SettingOf(keys->action).tier : Shortcut::Tier::kAlways;
  if (tier == Shortcut::Tier::kExtended && !control.hotkeys_extended)
    return Translate("This shortcut is off. Turn on Extended shortcut actions on the Controls page to use it.");
  if (tier == Shortcut::Tier::kExperimental && !control.enable_experimental)
    return Translate("This shortcut is experimental and off. Set enable_experimental = true under [control] in the "
                     "settings file to use it.");
  return {};
}

std::string_view ShortcutsOff()
{
  const auto& config = Config::Get();
  if (!config.patches.hotkeyhooks)
    return Translate("The mod's shortcuts are not in use: hotkeyhooks is off under [patches] in the settings file.");
  if (config.control.use_scopely_hotkeys)
    return Translate("The mod's shortcuts are not in use: the game's own shortcuts are, as set on the Controls page.");
  if (!config.control.hotkeys_enabled)
    return Translate("The mod's shortcuts are turned off at the moment.");
  return {};
}

namespace
{
  // Saves a text that the reader turns into something else, such as a list.
  bool SetParsedText(const Row& row, const std::string& text, void (*copy)(Config&, const Config&))
  {
    return Config::SetValue(row.section, row.key, toml::value<std::string>(text), [&row, &text, copy](Config& config) {
      toml::table file, effective;
      file.insert(row.section, toml::table{{row.key, text}});
      copy(config, *Config::Parse(file, effective, false));
    });
  }
} // namespace

bool SetText(const Row& row, std::string_view text)
{
  const auto* control = std::get_if<Text>(&row.control);
  text                = StripAsciiWhitespace(text);
  // The default stays blank in the settings file, so it follows the game to another folder.
  if (control && control->fallback && text == control->fallback())
    text = {};
  return control && control->refuse(text).empty() && SetParsedText(row, std::string(text), control->copy);
}

bool SetKeys(const Row& row, const std::vector<KeyChord>& chords)
{
  const auto* keys = std::get_if<Keys>(&row.control);
  if (!keys || !KeysOff(row).empty())
    return false;
  // A blank setting would also do, but NONE says that it is meant.
  return Config::SetValue(row.section, row.key,
                          toml::value<std::string>(chords.empty() ? "NONE" : Shortcut::ChordsText(chords)),
                          [keys, &chords](Config&) { Shortcut::Bind(keys->action, chords); });
}

bool SetToggle(const Row& row, bool value)
{
  if (const auto* item = std::get_if<ListItem>(&row.control))
    return SetParsedText(row, item->with(Config::Get(), item->name, value), item->copy);
  const auto* toggle = std::get_if<Toggle>(&row.control);
  if (!toggle)
    return false;
  if (row.section == "control" && row.key == "save_settings")
    return Config::SetSaveSettings(value);
  return Config::SetBoolean(row.section, row.key, toggle->field(Config::Get()), value);
}

bool SetNumber(const Row& row, double value)
{
  const auto* number = std::get_if<Number>(&row.control);
  return number && std::isfinite(value) && SetExactNumber(row, Snap(*number, value));
}

bool SetExactNumber(const Row& row, double value)
{
  const auto* number = std::get_if<Number>(&row.control);
  if (!number || !std::isfinite(value))
    return false;
  const auto write = number->write;
  const auto apply = [write, value](Config& config) { write(config, value); };
  if (number->whole)
    return Config::SetValue(row.section, row.key, toml::value<int64_t>(std::llround(value)), apply);
  return Config::SetValue(row.section, row.key, toml::value<double>(value), apply);
}

bool SetChoice(const Row& row, int index)
{
  const auto* choice = std::get_if<Choice>(&row.control);
  if (!choice || index < 0 || static_cast<size_t>(index) >= choice->values.size())
    return false;
  const auto write = choice->write;
  return Config::SetValue(row.section, row.key, toml::value<std::string>(choice->values[index]),
                          [write, index](Config& config) { write(config, index); });
}

namespace
{
  // The settings an empty file gives, and their TOML form.
  struct ModDefaults {
    toml::table             table;
    std::unique_ptr<Config> config = Config::Parse({}, table, false);
  };
  const ModDefaults& Defaults()
  {
    static const ModDefaults defaults;
    return defaults;
  }

  std::string DefaultSettingText(const Row& row)
  { return Defaults().table[row.section][row.key].value_or(std::string()); }

  std::vector<KeyChord> DefaultKeys(const Keys& keys)
  { return Shortcut::ParseChords(Shortcut::SettingOf(keys.action).fallback); }

  std::string DefaultLabel(const Row& row)
  {
    auto& config = *Defaults().config;
    if (const auto* toggle = std::get_if<Toggle>(&row.control))
      return std::string(Translate(toggle->field(config) ? "On" : "Off"));
    if (const auto* item = std::get_if<ListItem>(&row.control))
      return std::string(Translate(item->has(config, item->name) ? "On" : "Off"));
    if (const auto* number = std::get_if<Number>(&row.control))
      return FormatNumber(*number, number->read(config));
    if (const auto* choice = std::get_if<Choice>(&row.control))
      return std::string(Translate(choice->labels.at(choice->read(config))));
    if (const auto* keys = std::get_if<Keys>(&row.control))
      return Shortcut::ChordsText(DefaultKeys(*keys));
    const auto& control = std::get<Text>(row.control);
    const auto  text    = DefaultSettingText(row);
    if (!text.empty())
      return text;
    return control.fallback ? control.fallback() : std::string(Translate(control.blank));
  }
} // namespace

bool IsDefault(const Row& row)
{
  auto& config = *Defaults().config;
  if (const auto* toggle = std::get_if<Toggle>(&row.control))
    return ToggleValue(row) == toggle->field(config);
  if (const auto* item = std::get_if<ListItem>(&row.control))
    return ToggleValue(row) == item->has(config, item->name);
  if (const auto* number = std::get_if<Number>(&row.control))
    return NumberValue(row) == number->read(config);
  if (const auto* choice = std::get_if<Choice>(&row.control))
    return ChoiceValue(row) == choice->read(config);
  // One that is off has no keys to put back.
  if (const auto* keys = std::get_if<Keys>(&row.control))
    return !KeysOff(row).empty() || Shortcut::Describe(keys->action) == Shortcut::ChordsText(DefaultKeys(*keys));
  return row.section.empty() || TextValue(row) == DefaultSettingText(row);
}

bool ResetRow(const Row& row)
{
  auto& config = *Defaults().config;
  if (const auto* toggle = std::get_if<Toggle>(&row.control))
    return SetToggle(row, toggle->field(config));
  if (const auto* item = std::get_if<ListItem>(&row.control))
    return SetToggle(row, item->has(config, item->name));
  if (const auto* number = std::get_if<Number>(&row.control))
    return SetExactNumber(row, number->whole ? number->read(config) : FloatPrecision(number->read(config)));
  if (const auto* choice = std::get_if<Choice>(&row.control))
    return SetChoice(row, choice->read(config));
  if (const auto* keys = std::get_if<Keys>(&row.control))
    return SetKeys(row, DefaultKeys(*keys));
  return SetText(row, DefaultSettingText(row));
}

std::string UnsavedText()
{
  const auto count = Config::UnsavedChanges();
  return count == 0 ? std::string(Translate("All changes saved"))
                    : Translate("Unsaved changes: {{count}}", {{"count", std::to_string(count)}});
}

std::string RowDetails(const Row& row)
{
  if (row.section.empty())
    return std::string(Translate(row.help));
  std::string_view timing = "Takes effect at once.";
  if (row.timing == Timing::kReopen)
    timing = "Takes effect when the screen it changes is next opened.";
  else if (row.timing == Timing::kRestart)
    timing = "Takes effect after a restart of the game.";
  std::string help(Translate(row.help));
  if (row.experimental && !Config::Get().control.enable_experimental)
    help += std::format("\n\n{}", Translate("This setting is experimental and has no effect yet. Set "
                                            "enable_experimental = true under [control] in the settings file to use "
                                            "it."));
  return std::format(
      "{}\n\n{}\n{}\n{} {}", help, Translate("Default: {{value}}", {{"value", DefaultLabel(row)}}), Translate(timing),
      Translate("On the {{page}} page.", {{"page", Translate(row.page)}}),
      Translate("In the settings file: {{setting}}", {{"setting", std::format("[{}] {}", row.section, row.key)}}));
}

double Snap(const Number& number, double value)
{
  if (number.step > 0.0f)
    value = number.slider_min + std::round((value - number.slider_min) / number.step) * number.step;
  return number.whole ? std::round(value) : FloatPrecision(value);
}

ParsedNumber ParseNumber(const Number& number, std::string_view text)
{
  text = StripAsciiWhitespace(text);
  if (!number.unit.empty() && text.ends_with(number.unit))
    text = StripAsciiWhitespace(text.substr(0, text.size() - number.unit.size()));
  // Plain decimal numbers only: strtod alone also takes hexadecimal, "inf" and "nan".
  const std::string plain(text);
  char*             end = nullptr;
  ParsedNumber      parsed;
  parsed.value = std::strtod(plain.c_str(), &end);
  if (plain.empty() || plain.find_first_not_of("0123456789.+-eE") != plain.npos || *end != '\0'
      || !std::isfinite(static_cast<float>(parsed.value)))
    parsed.error = Translate("Enter a number.");
  else if (number.whole && parsed.value != std::round(parsed.value))
    parsed.error = Translate("Enter a whole number.");
  else if (parsed.value < number.minimum || parsed.value > number.maximum
           || (number.whole && parsed.value > std::numeric_limits<int32_t>::max()))
    parsed.error = Translate("That number is out of range. {{limits}}", {{"limits", NumberLimits(number)}});
  else if (!number.whole)
    parsed.value = FloatPrecision(parsed.value);
  // A float setting can round a tiny number to zero, which the range then excludes.
  if (parsed.error.empty() && parsed.value < number.minimum)
    parsed.error = Translate("That number is out of range. {{limits}}", {{"limits", NumberLimits(number)}});
  return parsed;
}

std::string NumberText(const Number& number, double value)
{
  if (number.whole)
    return std::format("{}", std::llround(value));
  char       text[64];
  const auto result = std::to_chars(text, text + sizeof(text), static_cast<float>(value), std::chars_format::fixed);
  return {text, result.ptr};
}

std::string NumberLimits(const Number& number)
{
  const bool above_zero = number.minimum > 0.0 && number.minimum < 1e-30;
  const auto lowest     = NumberText(number, above_zero ? 0.0 : number.minimum);
  if (std::isfinite(number.maximum))
    return Translate(above_zero ? "Above {{lowest}} to {{highest}}." : "From {{lowest}} to {{highest}}.",
                     {{"lowest", lowest}, {"highest", NumberText(number, number.maximum)}});
  return Translate(above_zero ? "Any number above {{lowest}}." : "{{lowest}} or more.", {{"lowest", lowest}});
}

std::string FormatNumber(const Number& number, double value)
{
  if (value == 0.0 && !number.zero.empty())
    return std::string(Translate(number.zero));
  std::string text;
  if (number.whole) {
    text = std::format("{}", std::llround(value));
  } else {
    // Four decimals at most, without trailing zeros.
    text = std::format("{:.4f}", value);
    while (text.ends_with('0'))
      text.pop_back();
    if (text.ends_with('.'))
      text.pop_back();
  }
  if (number.unit.empty())
    return text;
  return number.unit == "x" ? text + "x" : std::format("{} {}", text, number.unit);
}
} // namespace mod_settings
