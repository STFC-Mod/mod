// Real reloads against an isolated filesystem boundary, including readers that outlive a settings replacement.
#include "config.h"
#include "config_save.h"
#include "features/desktop_notifications_mac.h"
#include "features/private_message_audio.h"
#include "file.h"
#include "settings/catalog.h"
#include "settings/shortcut_editing.h"

#include <spdlog/spdlog.h>
#include <toml++/toml.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <latch>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace
{
const auto directory = std::filesystem::temp_directory_path()
                       / ("stfc-config-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
const std::string config_name = "settings.toml", vars_name = "runtime.vars";
bool              fail_vars      = false;
bool              force_streamer = false;

void Check(bool ok, const char* message)
{
  if (!ok)
    throw std::runtime_error(message);
}
void Write(std::string_view settings)
{
  std::ofstream file(directory / config_name);
  file.exceptions(std::ios::failbit | std::ios::badbit);
  file << settings;
}
} // namespace

namespace File
{
const std::string& Config()
{ return config_name; }
const std::string& DefaultConfig()
{ return config_name; }
const std::string& Vars()
{ return vars_name; }
std::filesystem::path Path(std::string_view name, bool)
{
  if (fail_vars && name == vars_name)
    throw std::runtime_error("runtime vars directory is unavailable");
  return directory / name;
}
void                  MigrateLegacyFiles() {}
std::filesystem::path FromUtf8(std::string_view text)
{ return std::filesystem::path(text); }
bool Streamer()
{ return force_streamer; }
} // namespace File

namespace unity::Key
{
bool Pressed(KeyCode)
{ return false; }
bool Down(KeyCode)
{ return false; }
bool IsModified()
{ return false; }
bool AnyPressed()
{ return false; }
} // namespace unity::Key

int main()
{
  spdlog::set_level(spdlog::level::off);
  std::filesystem::create_directories(directory);
  int result = 0;
  try {
    Check(Config::Get().patches.uiscalehooks, "generated settings activate default hooks");
    auto       generated = toml::parse_file((directory / config_name).string());
    const auto vars      = toml::parse_file((directory / vars_name).string());
    Check(generated["ui"]["streamer_allow_private_message_previews"].value<bool>() == false,
          "generated settings keep streamer previews off");
    Check(!generated["shortcuts"]["cycle_mining_preview"] && !vars["shortcuts"]["cycle_mining_preview"],
          "first-run settings leave the experimental mining shortcut out");
    generated["control"].as_table()->insert_or_assign("enable_experimental", true);
    generated["shortcuts"].as_table()->insert_or_assign("action_view", "F9");
    {
      std::ofstream file(directory / config_name);
      file << generated;
    }
    Check(Config::Reload() && Shortcut::Describe(Action::kCycleMiningPreview) == "F9",
          "a newly generated mining shortcut still follows Action View");

    Write(R"(
      [patches]
      uiscalehooks = false
      [shortcuts]
      quit = "F1"
      [sync]
      resolver_cache_ttl = 123
      [sync.targets.test]
      url = "https://example.invalid"
      token = "original"
      resources = true
    )");
    Check(Config::Reload() && Config::Get().patches.uiscalehooks && Shortcut::Describe(Action::kQuit) == "F1",
          "configured settings activation");
    auto                              first   = Config::Sync::Get();
    std::weak_ptr<const Config::Sync> retired = first;
    std::latch                        captured(1);
    bool                              reader_ok = false;
    // This reader spans every reload below and must keep its original settings throughout.
    std::jthread reader([snapshot = std::move(first), &captured, &reader_ok](std::stop_token stop) {
      std::mutex                  mutex;
      std::condition_variable_any ready;
      std::unique_lock            lock(mutex);
      captured.count_down();
      ready.wait(lock, stop, [] { return false; });
      reader_ok = snapshot->resolver_cache_ttl == 123 && snapshot->options.resources
                  && snapshot->targets.at("test").token == "original";
    });
    captured.wait();
    bool reloads_ok = true;
    for (int i = 0; i < 20; ++i) {
      std::weak_ptr<const Config::Sync> previous = Config::Sync::Get();
      Write(std::format("[patches]\nuiscalehooks = false\n[shortcuts]\nquit = \"F2\"\n[sync]\nresolver_cache_ttl = {}",
                        200 + i));
      reloads_ok &= Config::Reload();
      reloads_ok &= Config::Sync::Get()->resolver_cache_ttl == 200 + i;
      if (i != 0)
        reloads_ok &= previous.expired();
    }
    const bool reader_retained = !retired.expired();
    reader.request_stop();
    reader.join();
    Check(reloads_ok, "reloads replace snapshots and reclaim unreferenced settings");
    Check(reader_retained && reader_ok && retired.expired(), "an old snapshot lives exactly as long as its reader");
    Check(Config::Get().patches.uiscalehooks && Shortcut::Describe(Action::kQuit) == "F2",
          "reload activates bindings but preserves startup hook groups");
    const auto current  = Config::Sync::Get();
    const auto ui_scale = Config::Get().graphics.ui_scale;
    Write("[shortcuts]\nquit = \"F3\"\n[sync]\nresolver_cache_ttl = 999\n[graphics]\nui_scale = 2.0");
    fail_vars = true;
    Check(!Config::Reload(), "a filesystem preparation failure rejects the reload");
    fail_vars = false;
    Check(Config::Sync::Get() == current && Shortcut::Describe(Action::kQuit) == "F2"
              && Config::Get().graphics.ui_scale == ui_scale,
          "a rejected reload changes neither settings, snapshots nor bindings");
    const auto path     = directory / config_name;
    const auto SetTimer = [](bool enabled) {
      return Config::SetBoolean("graphics", "mirror_space_timer", Config::Get().graphics.mirror_space_timer, enabled);
    };
    const auto write_bytes = [&](std::string_view value) {
      std::ofstream out(path, std::ios::binary);
      out.exceptions(std::ios::badbit | std::ios::failbit);
      out << value;
    };
    const std::string initial = "# profile\n[graphics]\n";
    write_bytes(initial);
    Check(Config::Reload() && !Config::Get().control.save_settings, "in-game saving defaults off");
    Check(SetTimer(true) && Config::Get().graphics.mirror_space_timer && ReadConfigText(path) == initial,
          "temporary timer leaves the primary file byte-for-byte intact");
    const std::string unrelated = initial + "ui_scale = 1.5\n";
    write_bytes(unrelated);
    Check(Config::Reload() && Config::Get().graphics.ui_scale == 1.5 && Config::Get().graphics.mirror_space_timer,
          "an unrelated manual edit reloads without losing the temporary timer");
    Check(Config::SetSaveSettings(true) && ReadConfigText(path) == unrelated + "[control]\nsave_settings = true\n",
          "enabling saves only the preference");
    Check(Config::Reload() && Config::Get().control.save_settings && Config::Get().graphics.mirror_space_timer,
          "reloading the preference keeps a prior temporary change");
    Check(SetTimer(false) && SetTimer(true), "future timer edits can be saved");
    const auto persisted = ReadConfigText(path);
    Check(persisted.contains("mirror_space_timer = true") && Config::SetSaveSettings(false),
          "future timer edits persist and the switch can be turned off");
    const auto disabled = ReadConfigText(path);
    Check(disabled.contains("save_settings = false") && SetTimer(false) && ReadConfigText(path) == disabled
              && Config::Reload() && !Config::Get().graphics.mirror_space_timer,
          "turning saving off persists itself and subsequent timer edits stay in memory");
    write_bytes(initial + "mirror_space_timer = false\n");
    Check(Config::Reload() && !Config::Get().graphics.mirror_space_timer,
          "manual timer edit replaces temporary intent");
    Check(SetTimer(true), "new temporary edit after a manual change");
    write_bytes(initial);
    Check(Config::Reload() && !Config::Get().graphics.mirror_space_timer,
          "removing the timer key restores its default");
    write_bytes("[broken");
    Check(!Config::SetSaveSettings(true) && !Config::Get().control.save_settings && SetTimer(true)
              && ReadConfigText(path) == "[broken",
          "a failed opt-in leaves temporary mode usable even with an invalid primary file");
    write_bytes(initial + "mirror_space_timer = false\n");
    Check(Config::Reload() && !Config::Get().graphics.mirror_space_timer,
          "a newly added explicit false takes precedence over a temporary true");

    const auto* galaxy    = mod_settings::FindRow("mod.ui.orbit_galaxy_button");
    const auto  galaxy_is = [](OrbitGalaxyButton choice) { return Config::Get().ui.orbit_galaxy_button == choice; };
    write_bytes("[ui]\n");
    Check(Config::Reload() && galaxy_is(OrbitGalaxyButton::kGame), "orbit Galaxy defaults to the game's button");
    Check(galaxy && mod_settings::SetChoice(*galaxy, 1) && galaxy_is(OrbitGalaxyButton::kMod),
          "orbit Galaxy can switch to the mod's shortcut live");
    write_bytes("[ui]\norbit_galaxy_button = \"Mod\"\n");
    Check(Config::Reload() && galaxy_is(OrbitGalaxyButton::kMod), "file can select the mod's Galaxy shortcut");
    write_bytes("[ui]\norbit_galaxy_button = \"other\"\n");
    Check(Config::Reload() && galaxy_is(OrbitGalaxyButton::kGame), "an unknown Galaxy choice uses the default");
    write_bytes("[ui]\norbit_galaxy_shortcut = false\n");
    Check(Config::Reload() && galaxy_is(OrbitGalaxyButton::kGame), "the old Galaxy switch still selects the game");
    write_bytes("[ui]\norbit_galaxy_shortcut = true\n");
    Check(Config::Reload() && galaxy_is(OrbitGalaxyButton::kMod), "the old Galaxy switch still selects the mod");
    write_bytes("[ui]\norbit_galaxy_shortcut = true\norbit_galaxy_button = \"game\"\n");
    Check(Config::Reload() && galaxy_is(OrbitGalaxyButton::kGame), "the new Galaxy choice overrides the old switch");

    const auto* protection = mod_settings::FindRow("mod.control.primary_protects_queue");
    Check(protection != nullptr, "queue protection is available in Mod Settings");
    const std::string queue_original = "# keep queue comment\n[control]\nsave_settings = false\n";
    write_bytes(queue_original);
    Check(Config::Reload() && !Config::Get().control.primary_protects_queue, "queue protection defaults off");
    Check(mod_settings::SetToggle(*protection, true) && Config::Get().control.primary_protects_queue
              && ReadConfigText(path) == queue_original,
          "queue protection applies live without writing the inactive saving option");
    write_bytes(queue_original + "select_timer = 250\n");
    Check(Config::Reload() && Config::Get().control.select_timer == 250 && Config::Get().control.primary_protects_queue,
          "an unrelated file reload keeps the queue protection edit");
    write_bytes(queue_original + "primary_protects_queue = false\n");
    Check(Config::Reload() && !Config::Get().control.primary_protects_queue,
          "an explicit file queue setting takes precedence over the session edit");
    Check(Config::SetSaveSettings(true) && mod_settings::SetToggle(*protection, true) && Config::Reload()
              && Config::Get().control.primary_protects_queue
              && ReadConfigText(path).contains("primary_protects_queue = true")
              && ReadConfigText(path).starts_with("# keep queue comment\n"),
          "saving persists the queue setting without disturbing comments");

    const std::string comments = "# keep me\r\n[control]\r\nsave_settings = true\r\n[graphics] # map\r\n  "
                                 "'mirror_space_timer' = false  # timer\r\n";
    write_bytes(comments);
    Check(Config::Reload() && Config::Get().control.save_settings, "manual opt-in activates persistence");
    Check(SetTimer(true) && Config::Get().graphics.mirror_space_timer, "timer applies immediately");
    auto saved = comments;
    saved.replace(saved.find("false"), 5, "true");
    Check(ReadConfigText(path) == saved, "timer save preserves comments, quoted keys and CRLF");
    Check(Config::Reload() && Config::Get().graphics.mirror_space_timer, "saved timer is read on reload");
    Check(SetTimer(false) && ReadConfigText(path) == comments, "timer switches off again");

    for (const auto* document :
         {"", "[ui]\n", "[graphics] # no newline", "graphics.zoom = 10\n", "graphics = { zoom = 12 }\n",
          "[graphics.other]\ncustom = nan\n", "[graphics.other]\nmirror_space_timer = false\n",
          "\xEF\xBB\xBFgraphics = { 'cafÃ©' = 1, mirror_space_timer = false }\r\n"}) {
      write_bytes(document);
      Check(Config::SetSaveSettings(true) && SetTimer(true) && Config::Reload()
                && Config::Get().graphics.mirror_space_timer,
            "set timer with missing key or nonstandard TOML layout");
    }
    write_bytes("graphics = 42\n");
    Check(!SetTimer(false) && ReadConfigText(path) == "graphics = 42\n" && Config::Get().graphics.mirror_space_timer,
          "invalid section leaves file and runtime alone");
    write_bytes("[graphics]\nmirror_space_timer = 'manual'\n");
    Check(!SetTimer(false) && ReadConfigText(path).contains("'manual'"), "declines a non-boolean");
    write_bytes("[graphics]\n# external edit\n");
    Check(!ReplaceConfigText(path, "[graphics]\nmirror_space_timer = true\n", "[graphics]\n")
              && ReadConfigText(path).contains("# external edit"),
          "a concurrent external edit survives");
#if _WIN32
    const auto        recovery = directory / "recovery.toml";
    const auto        backup   = directory / "recovery.toml.bak";
    const std::string original = "[graphics]\nmirror_space_timer = true\n# keep this comment\n";
    {
      std::ofstream file(backup, std::ios::binary);
      file << original;
    }
    Check(!RestoreConfigBackupIfMissing(recovery, backup, "wrong version") && !std::filesystem::exists(recovery),
          "recovery rejects an unexpected backup without creating a file");
    {
      std::ofstream file(recovery, std::ios::binary);
      file << "# another writer\n";
    }
    Check(!RestoreConfigBackupIfMissing(recovery, backup, original) && ReadConfigText(recovery) == "# another writer\n"
              && ReadConfigText(backup) == original,
          "recovery preserves a replacement from another writer and retains the original backup");
    std::filesystem::remove(recovery);
    Check(RestoreConfigBackupIfMissing(recovery, backup, original) && ReadConfigText(recovery) == original
              && !std::filesystem::exists(backup),
          "the original TOML is restored byte for byte after a partial Windows replacement");
#endif

#if __APPLE__
    write_bytes("[control]\nsave_settings = false\n");
    Check(Config::Reload(), "start with desktop notifications off");
    const auto rows   = mod_settings::Rows();
    const auto banner = std::ranges::find(rows, "notify_banner_types", &mod_settings::Row::key);
    Check(banner != rows.end() && mod_settings::SetToggle(*banner, true), "enable one Mac banner");
    const auto pending = mac_banners::generation.load();
    Check(Config::Reload() && mac_banners::generation.load() == pending, "unrelated reload keeps pending banners");
    Check(mod_settings::SetToggle(*banner, false) && pending != mac_banners::generation.load(),
          "a disabled banner is stale before the next game frame");
    Check(mod_settings::SetToggle(*banner, true), "enable one Mac banner again");
    const auto fallback = mac_banners::generation.load();
    fail_vars           = true;
    Check(mod_settings::SetToggle(*banner, false) && fallback != mac_banners::generation.load(),
          "a session edit still retires old banners when a reload fails");
    fail_vars = false;

#endif
#if _WIN32 || __APPLE__
    private_message_audio::Inbox inbox;
    const auto*                  allow_pm    = mod_settings::FindRow("mod.ui.streamer_allow_private_message_previews");
    const auto*                  hide_sender = mod_settings::FindRow("mod.ui.private_message_hide_sender");
    const auto*                  pm          = mod_settings::FindRow("mod.ui.notify_private_message");
    Check(allow_pm && hide_sender && pm, "desktop privacy controls are available");
    force_streamer = true;
    Write(
        "[control]\nsave_settings = true\n[ui]\nnotify_private_message = true\nprivate_message_hide_sender = false\n");
    Check(Config::Reload() && Config::Get().ui.streamer_mode && !inbox.Capture().preview.sender,
          "-streamer keeps old configurations private by default");
    Check(mod_settings::SetToggle(*allow_pm, true) && inbox.Capture().preview.sender && !inbox.Capture().preview.text,
          "opting in under -streamer immediately allows only the configured sender");
    const auto saved_pm = toml::parse_file(path.string());
    Check(saved_pm["ui"]["streamer_allow_private_message_previews"].value<bool>() == true
              && saved_pm["ui"]["private_message_hide_sender"].value<bool>() == false
              && !saved_pm["ui"]["private_message_hide_message"] && !saved_pm["ui"]["streamer_mode"],
          "the exception saves without rewriting preview or streamer settings");
#if __APPLE__
    const auto banners = mac_banners::generation.load();
    const auto preview = mac_banners::private_messages.load();
    Check(SetTimer(false) && mac_banners::private_messages.load() == preview, "unrelated edits keep pending previews");
#endif
    Check(mod_settings::SetToggle(*hide_sender, true) && !inbox.Capture().preview.sender,
          "hiding a field under -streamer takes effect before the next frame");
#if __APPLE__
    Check(mac_banners::private_messages.load() != preview, "hiding a field retires pending detailed previews");
    const auto generic = mac_banners::private_messages.load();
#endif
    Check(mod_settings::SetToggle(*pm, false) && !Config::Get().ui.notify_private_message,
          "the streamer exception cannot force notifications on");
#if __APPLE__
    Check(mac_banners::private_messages.load() != generic, "disabling notifications retires pending generic alerts");
#endif
    Check(mod_settings::SetToggle(*hide_sender, false) && mod_settings::SetToggle(*pm, true)
              && inbox.Capture().preview.sender,
          "restore sender previews");
#if __APPLE__
    const auto pending_pm = mac_banners::private_messages.load();
#endif
    fail_vars = true;
    Check(mod_settings::SetToggle(*allow_pm, false) && !inbox.Capture().preview.sender
              && Config::Get().ui.streamer_mode,
          "the live fallback tightens privacy even when reloading the file fails");
    fail_vars = false;
#if __APPLE__
    Check(mac_banners::private_messages.load() != pending_pm && mac_banners::generation.load() == banners,
          "a failed reload retires unsafe private previews without cancelling other banners");
#endif
    force_streamer = false;
    Check(Config::Reload() && !Config::Get().ui.streamer_mode && inbox.Capture().preview.sender,
          "leaving streamer mode restores the original preview preferences");
#endif

    // Numbers and named choices save as TOML literals and apply through the reader, like the switches.
    const auto set_scale = [](double value) {
      return Config::SetValue("graphics", "ui_scale", toml::value<double>(value),
                              [value](Config& config) { config.graphics.ui_scale = static_cast<float>(value); });
    };
    const auto set_hud = [](std::string_view value) {
      return Config::SetValue("ui", "hud_missions", toml::value<std::string>(value), [](Config&) {});
    };
    write_bytes("[graphics]\nui_scale = 1 # scale\n");
    Check(Config::Reload() && Config::SetSaveSettings(false) && set_scale(0.75)
              && Config::Get().graphics.ui_scale == 0.75f && ReadConfigText(path).contains("ui_scale = 1 #"),
          "an unsaved number applies without touching the file");
    Check(Config::Reload() && Config::Get().graphics.ui_scale == 0.75f, "an unsaved number survives a reload");
    Check(Config::SetSaveSettings(true) && set_scale(0.6) && ReadConfigText(path).contains("ui_scale = 0.6 # scale")
              && Config::Get().graphics.ui_scale == 0.6f,
          "a saved number replaces only its literal");
    // A scale stepped with a shortcut survives saving another setting, and gives way to an edit of its own key.
    Config::Get().graphics.ui_scale = 1.25f;
    Config::KeepForSession("graphics", "ui_scale", toml::value<double>(1.25));
    Check(set_hud("always") && Config::Get().graphics.ui_scale == 1.25f
              && ReadConfigText(path).contains("ui_scale = 0.6 # scale"),
          "a value set by a shortcut survives a change to another setting, unsaved");
    Check(set_scale(0.6) && Config::Get().graphics.ui_scale == 0.6f, "saving the same setting replaces it");
    Check(set_hud("never") && ReadConfigText(path).contains("hud_missions = \"never\"")
              && Config::Get().ui.hud_missions == MissionHudVisibility::kNever,
          "a choice saves its name");
    const auto set_pins = [](std::string_view value) {
      return Config::SetValue("ui", "pinned_ships", toml::value<std::string>(value), [](Config&) {});
    };
    Check(set_pins("Botany Bay, \"Kos'Karii\"")
              && Config::SettingText("ui", "pinned_ships") == "Botany Bay, \"Kos'Karii\""
              && Config::Get().ui.pinned_ships.size() == 2,
          "a text setting is shown as it was saved");
    Check(Config::SetSaveSettings(false) && set_pins("Centurion")
              && Config::SettingText("ui", "pinned_ships") == "Centurion" && !ReadConfigText(path).contains("Centurion")
              && Config::SetSaveSettings(true),
          "an unsaved text is shown too");
    // Saving once writes every change of the session, and nothing after it.
    const auto*       save_now = mod_settings::FindRow("mod.info.Save now");
    const auto*       button   = save_now ? std::get_if<mod_settings::Button>(&save_now->control) : nullptr;
    const std::string once     = "# mine\n[control]\nsave_settings = false\n[graphics]\nui_scale = 1.0 # scale\n";
    write_bytes(once);
    Check(button && Config::Reload() && Config::SaveChanges(), "the session's earlier changes are out of the way");
    write_bytes(once);
    Check(Config::Reload() && Config::UnsavedChanges() == 0 && !button->ready()
              && button->text() == "All changes saved",
          "nothing to save without changes");
    Check(Config::SaveChanges() && ReadConfigText(path) == once, "saving without changes leaves the file alone");
    Config::Get().graphics.ui_scale = 1.1f;
    Config::KeepForSession("graphics", "ui_scale", toml::value<double>(FloatPrecision(1.1f)));
    Check(SetTimer(true) && Config::UnsavedChanges() == 2 && button->ready() && button->text() == "Unsaved changes: 2"
              && ReadConfigText(path) == once,
          "changes from rows and shortcuts wait to be saved");
    Check(set_scale(1.0) && Config::UnsavedChanges() == 1 && set_scale(1.1), "a value put back is not a change");
    Check(button->press() && Config::UnsavedChanges() == 0 && !Config::Get().control.save_settings
              && Config::Get().graphics.mirror_space_timer && Config::Get().graphics.ui_scale == 1.1f,
          "saving once keeps the values and leaves saving off");
    const auto saved_once = ReadConfigText(path);
    Check(saved_once.starts_with("# mine\n[control]\nsave_settings = false\n")
              && saved_once.contains("ui_scale = 1.1 # scale") && saved_once.contains("mirror_space_timer = true"),
          "saving once writes every change and keeps the rest of the file");
    Check(SetTimer(false) && ReadConfigText(path) == saved_once && Config::UnsavedChanges() == 1,
          "a change after saving once is unsaved again");
    write_bytes("ui = 42\n" + once);
    Check(Config::Reload() && SetTimer(true) && set_hud("always") && !Config::SaveChanges()
              && Config::UnsavedChanges() == 1 && ReadConfigText(path).contains("mirror_space_timer = true"),
          "a setting the file cannot take stays unsaved without holding back the others");
    write_bytes("[broken");
    Check(!Config::SaveChanges() && Config::UnsavedChanges() == 1 && ReadConfigText(path) == "[broken",
          "a broken file is left alone and the changes stay");
    write_bytes("[ui]\nhud_missions = \"never\"\n");
    Check(Config::Reload() && Config::UnsavedChanges() == 0, "the file's own new value replaces the change");
    // Every row of the in-game pages can be changed and put back.
    write_bytes("[control]\nsave_settings = true\nenable_experimental = true\n");
    Check(Config::Reload(), "the settings are read again");
    for (const auto& row : mod_settings::Rows()) {
      if (row.section.empty() || row.key == "save_settings")
        continue;
      Check(mod_settings::IsDefault(row), "a setting missing from the file has its default");
      bool changed = false;
      if (const auto* number = std::get_if<mod_settings::Number>(&row.control))
        changed = mod_settings::SetNumber(
            row, mod_settings::NumberValue(row) == number->slider_min ? number->slider_max : number->slider_min);
      else if (std::holds_alternative<mod_settings::Choice>(row.control))
        changed = mod_settings::SetChoice(row, mod_settings::ChoiceValue(row) == 0 ? 1 : 0);
      else if (const auto* text = std::get_if<mod_settings::Text>(&row.control))
        // An image must exist, so its row can only be cleared here.
        changed = text->image || mod_settings::SetText(row, "Botany Bay");
      else if (const auto* keys = std::get_if<mod_settings::Keys>(&row.control))
        changed = mod_settings::SetKeys(row, Shortcut::ParseChords("CTRL-SHIFT-KEY9 | \""))
                  && Shortcut::Describe(keys->action) == "CTRL-SHIFT-KEY9 | \"" && mod_settings::SetKeys(row, {})
                  && Shortcut::Describe(keys->action).empty() && mod_settings::KeysText(row) == "None";
      else
        changed = mod_settings::SetToggle(row, !mod_settings::ToggleValue(row));
      const auto* text = std::get_if<mod_settings::Text>(&row.control);
      Check(changed && (mod_settings::IsDefault(row) == (text && text->image)), "a changed row is not its default");
      Check(mod_settings::ResetRow(row) && mod_settings::IsDefault(row), "a row goes back to its default");
    }
    // A shortcut is saved like any other setting, whatever its setting was called before.
    const auto& hotkeys_off = *mod_settings::FindRow("mod.shortcuts.set_hotkeys_disabled");
    write_bytes("[control]\nsave_settings = true\n[shortcuts]\nset_hotkeys_disble = 'F3'\n");
    Check(Config::Reload() && mod_settings::KeysText(hotkeys_off) == "F3"
              && mod_settings::SetKeys(hotkeys_off, Shortcut::ParseChords("F4"))
              && mod_settings::KeysText(hotkeys_off) == "F4"
              && ReadConfigText(path).contains("set_hotkeys_disabled = \"F4\""),
          "a shortcut saves under its own name over a deprecated one");
    Check(Config::SetSaveSettings(false) && mod_settings::SetKeys(hotkeys_off, {}) && Config::Reload()
              && mod_settings::KeysText(hotkeys_off) == "None" && ReadConfigText(path).contains("\"F4\""),
          "an unsaved shortcut lasts for the session without touching the file");
    const auto& mining = *mod_settings::FindRow("mod.shortcuts.cycle_mining_preview");
    Check(mod_settings::KeysText(mining) == "Off" && !mod_settings::KeysOff(mining).empty()
              && mod_settings::IsDefault(mining) && !mod_settings::SetKeys(mining, Shortcut::ParseChords("F4"))
              && Config::SetSaveSettings(true),
          "a shortcut whose group is off cannot be changed");
    write_bytes("[graphics]\nui_scale = \"big\"\n");
    Check(!set_scale(1.0) && ReadConfigText(path).contains("\"big\""), "declines to overwrite another kind of value");
    const auto before_invalid = Config::Sync::Get();
    Write("[broken");
    Check(!SetTimer(false) && !Config::Reload() && Config::Sync::Get() == before_invalid,
          "invalid TOML preserves the current settings");
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    result = 1;
  }
  std::filesystem::remove_all(directory);
  if (!result)
    std::cout << "config reload tests passed\n";
  return result;
}
