// Settings parsing and shortcut matching, run against production code with Unity input replaced by a fake.
#include "config.h"
#include "features/chat_startup.h"
#include "features/instant_warp_choice.h"
#include "features/mouse_navigation.h"
#include "features/notification_audio.h"
#include "features/private_message_audio.h"
#include "features/repair_stage.h"
#include "features/ship_shortcut_hint.h"
#include "features/station_attack.h"
#include "features/streamer_text.h"
#include "features/toast_text.h"
#include "reload.h"
#include "settings/catalog.h"
#include "settings/shortcut_editing.h"
#include "shortcuts.h"
#include "text.h"
#include "translations.h"

#include <spdlog/sinks/callback_sink.h>
#include <spdlog/spdlog.h>
#include <toml++/toml.h>
#include <unity/input.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <limits>
#include <set>
#include <source_location>
#include <utility>

namespace
{
std::array<bool, std::to_underlying(unity::KeyCode::Max)> held{};
int                                                       failures = 0;

void Check(bool condition, const char* what, std::source_location where = std::source_location::current())
{
  if (!condition) {
    std::cerr << where.file_name() << ":" << where.line() << ": " << what << '\n';
    ++failures;
  }
}

void Hold(std::initializer_list<unity::KeyCode> keys)
{
  held.fill(false);
  for (auto key : keys)
    held[std::to_underlying(key)] = true;
}

toml::table Load(std::string_view settings, bool extended = true, bool experimental = false)
{
  toml::table parsed;
  Shortcut::Set(Shortcut::Parse(toml::parse(settings), parsed, extended, experimental));
  return parsed;
}

std::string Value(const toml::table& parsed, std::string_view section, std::string_view key)
{ return parsed[section][key].value_or(std::string("<missing>")); }

void ShipHints()
{
  // A locked dock F leaves native G at the sixth selectable position (the reported 1,2,3,4,5,7 layout).
  const std::array gapped_fleets{0, 1, 2, 3, 4, 6};
  auto             ship_hint = [&](Action action) {
    return ShipShortcutHintAction(action, gapped_fleets.size(), [&](std::size_t i) { return gapped_fleets[i]; });
  };
  Check(ship_hint(Action::kSelectShip7) == Action::kSelectShip6,
        "Native ship G must advertise the sixth mod shortcut when dock F is locked");
  Check(ship_hint(Action::kSelectShip5) == Action::kSelectShip5, "Earlier ship hints must stay unchanged");
  Check(ship_hint(Action::kSelectShip6) == Action::kCount, "Missing dock must not advertise a shortcut");
  const std::array reordered_fleets{7, 0, 2, -1, 6, 4, 1, 3, 5};
  auto             reordered_hint = [&](Action action) {
    return ShipShortcutHintAction(action, reordered_fleets.size(), [&](std::size_t i) { return reordered_fleets[i]; });
  };
  Check(reordered_hint(Action::kSelectShip8) == Action::kSelectShip1, "Ship hints must follow bar order");
  Check(reordered_hint(Action::kSelectShip7) == Action::kSelectShip5,
        "Null fleet entries must preserve the positions passed to RequestSelect");
  Check(reordered_hint(Action::kSelectShip6) == Action::kCount,
        "Fleet beyond the eight supported mod shortcuts must not advertise a shortcut");
  Shortcut::Bindings custom{};
  custom[std::to_underlying(Action::kSelectShip6)].push_back(KeyChord::Parse("CTRL-F8"));
  Shortcut::Set(std::move(custom));
  Check(Shortcut::Hint(ship_hint(Action::kSelectShip7)) == "^F8",
        "Gapped ship hint must use the actual custom binding, not a hardcoded number");

  // System labels know the fleet ID. Two fleet IDs can share the same low 32 bits.
  const std::array<int64_t, 9> ids{42, 0, 7, 8, 9, 0x10000002a, 10, 11, 12};
  auto                         system_hint = [&](int64_t id) { return SystemFleetShortcut(id, ids); };
  Check(system_hint(0x10000002a) == "^F8", "System labels match the full fleet ID across empty slots");
  Check(system_hint(42).empty() && system_hint(0).empty(), "Unbound and missing fleets keep their dock letters");
  Check(system_hint(12).empty() && system_hint(13).empty(),
        "Fleets outside the selectable bar keep their native label");
}

void StringHelpers()
{
  Check(StrSplit(" a, ,b ,", ',') == std::vector<std::string>{"a", "b"}, "StrSplit trims and drops empty tokens");
  Check(StrSplit("", ',').empty(), "StrSplit of nothing");
  // A view into a longer string must not pick up the text after it.
  constexpr std::string_view padded = " warp  ";
  Check(AsciiStrToUpper(StripAsciiWhitespace(padded)) == "WARP", "upper-casing a trimmed view");
  Check(AsciiStrToLower("FeDeRaTiOn") == "federation", "lower-casing");
}

void Timestamps()
{
  Check(ParseUtcTimestamp("1970-01-01T00:00:00") == 0, "epoch");
  Check(ParseUtcTimestamp("2024-05-01T12:34:56Z") == 1714566896, "UTC with zone suffix");
  Check(ParseUtcTimestamp("2024-05-01T12:34:56.789Z") == 1714566896, "fraction ignored");
  Check(ParseUtcTimestamp("2024-02-30T00:00:00") == std::nullopt, "invalid date");
  Check(ParseUtcTimestamp("2024-05-01 12:34:56") == std::nullopt, "wrong separator");
  Check(ParseUtcTimestamp("") == std::nullopt, "empty");
}

void ToastText()
{
  using namespace toast_text;
  const std::vector<std::string> values{"Kirk", "7", ""};
  Check(FormatPlaceholders("{0} scored {1}", values) == "Kirk scored 7", "plain placeholders");
  Check(FormatPlaceholders("Lv.{1:000}", values) == "Lv.007", "zero-padded placeholder");
  Check(FormatPlaceholders("{0}{0}", values) == "KirkKirk", "repeated placeholder");
  Check(FormatPlaceholders("{10} and {1}", values) == "{10} and 7", "{1} does not match {10}");
  Check(FormatPlaceholders("{2} stays", values) == "{2} stays", "empty values are left alone");
  Check(FormatPlaceholders("{1:x2}", values) == "7", "other formats are filled unpadded");
  const std::vector<std::string> literal_values{"{1}", "Enterprise"};
  Check(FormatPlaceholders("{0} vs {1}", literal_values) == "{1} vs Enterprise",
        "replacement text stays literal instead of being interpreted as another placeholder");
  Check(FormatPlaceholders("{00} {+1} {99999999999999999999999999} {0", values)
            == "{00} {+1} {99999999999999999999999999} {0",
        "malformed, overflowing and unclosed placeholders remain unchanged");
  Check(StripRichText("<color=#FF0000>Red</color> <b>bold</b>") == "Red bold", "rich text tags removed");
  Check(StripRichText("a < b") == "a < b", "an unclosed '<' is text");
  Check(TitleCase("USS ENTERPRISE-D") == "Uss Enterprise-D", "title case");
  Check(HullKeyName("Hull_L30_Destroyer_Klingon_LIVE") == "Lv.30 Destroyer Klingon", "hull key with level");
  Check(HullKeyName("Hull_BORG_CUBE") == "BORG CUBE", "hull key without level");
}

void ShipNames()
{
  Check(NormalizeShipName("  U.S.S. Enterprise-D ") == "ENTERPRISE D", "ship names drop USS and punctuation");
  Check(NormalizeShipName("d'deridex__b") == "DDERIDEX B", "ship names collapse separators");
  const auto academy = ShipNameWords("Academy Athena");
  Check(ShipNameMatches(academy, ShipNameWords("athena")), "a ship name matches its last word");
  Check(ShipNameMatches(academy, ShipNameWords("ACADEMY ATHENA")), "a ship name matches all its words");
  Check(!ShipNameMatches(academy, ShipNameWords("academy")), "a ship name does not match its first word");
  Check(!ShipNameMatches(academy, ShipNameWords("")), "an empty pattern matches nothing");
  Check(!ShipNameMatches(ShipNameWords("Thena"), ShipNameWords("Athena")), "words match whole");
}

void SearchText()
{
  Check(SearchMatches("Temporal Shard", "temporal"), "search ignores case");
  Check(SearchMatches("Temporal Shard", "shard temp"), "search words match anywhere, in any order");
  Check(SearchMatches("Temporal Shard", "  "), "an empty search matches everything");
  Check(!SearchMatches("Temporal Shard", "temporal mastery"), "every search word must match");
  Check(SearchMatches("K'T'INGA SCALE REPLICA", "ktinga"), "search ignores symbols in the name");
  Check(SearchMatches("Ktinga Scale", "k't'inga"), "search ignores symbols in the search");
  Check(SearchMatches("U.S.S. Discovery Scale Replica", "uss disc"), "dotted names match without dots");
  Check(SearchMatches("Temporal Shard", "'"), "a search of only symbols matches everything");
}

void Chords()
{
  const auto chord = KeyChord::Parse("ctrl-shift-f1");
  Check(chord.key == unity::KeyCode::F1, "chord key");
  Check(chord.modifiers.size() == 2, "chord modifiers");
  Check(chord.Text() == "CTRL-SHIFT-F1", "chord text");
  Check(chord.Hint() == "^+F1", "chord badge");
  Check(KeyChord::Parse("SHIFT-+").Hint() == "+PLS", "plus key as the primary key");
  Check(KeyChord::Parse("CTRL").key == unity::KeyCode::None, "modifier alone has no key");
  Check(KeyChord::Parse("NONSENSE").key == unity::KeyCode::None, "unknown key");
  Check(KeyChord::Parse("CTRL-A-B").key == unity::KeyCode::B && KeyChord::Parse("CTRL-A-B").Text() == "CTRL-B",
        "with two keys the last counts, and the text shows it");
  Check(KeyChord::Parse("pgup-lshift").Hint() == "<+PU", "modifiers come first in the badge");
}

void KeyRanges()
{
  for (const auto [name, key] : {std::pair{"A", unity::KeyCode::A},
                                 {"Z", unity::KeyCode::Z},
                                 {"0", unity::KeyCode::Alpha0},
                                 {"9", unity::KeyCode::Alpha9},
                                 {"F1", unity::KeyCode::F1},
                                 {"F9", unity::KeyCode::F9},
                                 {"F10", unity::KeyCode::F10},
                                 {"F15", unity::KeyCode::F15},
                                 {"KEY0", unity::KeyCode::Keypad0},
                                 {"KEY9", unity::KeyCode::Keypad9}}) {
    const auto chord = KeyChord::Parse(name);
    Check(chord.key == key && chord.Text() == name && chord.Hint() == name, "key range and display compatibility");
  }
  for (const auto name : {"F0", "F16", "F01", "F1X", "KEY00", "KEY10", "KEY", "KEY1X", "F999999999999"})
    Check(KeyChord::Parse(name).key == unity::KeyCode::None, "out-of-range and noncanonical names stay invalid");
}

void DefaultBindings()
{
  const auto fixture = toml::parse_file(STFC_SHORTCUT_DEFAULTS);
  for (const auto [extended, experimental] : {std::pair{false, false}, {false, true}, {true, false}, {true, true}}) {
    const auto parsed = Load("", extended, experimental);
    for (const auto& [tier, entries] : fixture) {
      const bool enabled = tier == "always" || (tier == "extended" ? extended : experimental);
      for (const auto& [key, expected] : *entries.as_table()) {
        if (enabled) {
          Check(Value(parsed, "shortcuts", key.str()) == expected.value_or(std::string{}),
                "default chord compatibility");
          Check(Value(parsed, "shortcuts_source", key.str()) == "default", "default binding source compatibility");
        } else
          Check(!parsed["shortcuts"][key.str()], "optional shortcut gates stay unchanged");
      }
    }
    // Every shortcut's default is pinned here, so the parser never meets a default without a valid chord.
    for (const auto& [key, value] : *parsed["shortcuts"].as_table())
      Check(fixture["always"][key] || fixture["extended"][key] || fixture["experimental"][key],
            "every shortcut has a default in shortcut_defaults.toml");
  }
}

void Loading()
{
  auto parsed = Load(R"(
    [shortcuts]
    show_galaxy = "CTRL-G | F8"
    show_system = ""
    show_events = "BOGUS"
    quit = 42
    set_hotkeys_disble = "F3"
  )");
  Check(Shortcut::Describe(Action::kShowGalaxy) == "CTRL-G | F8", "both alternatives bound");
  Check(Shortcut::Hint(Action::kShowGalaxy) == "^G", "badge shows the first alternative");
  Check(Value(parsed, "shortcuts", "show_galaxy") == "CTRL-G | F8", "vars records the bindings");
  Check(Value(parsed, "shortcuts_source", "show_galaxy") == "config", "source is the settings file");

  Check(Shortcut::Describe(Action::kShowSystem).empty(), "an empty string disables the binding");
  Check(Value(parsed, "shortcuts", "show_system") == "NONE", "disabled binding recorded as NONE");

  Check(Shortcut::Describe(Action::kShowEvents) == std::string("SHIFT-E"),
        "a binding with no valid key falls back to the default");
  Check(Value(parsed, "shortcuts_source", "show_events") == "default", "fallback recorded as default");
  Check(Shortcut::Describe(Action::kQuit) == std::string("F10"), "a non-string falls back too");

  Check(Shortcut::Describe(Action::kDisableHotKeys) == "F3", "deprecated alias still binds");
  Check(Value(parsed, "shortcuts_source", "set_hotkeys_disabled") == "alias:set_hotkeys_disble", "alias source");

  Check(!Shortcut::Describe(Action::kShowBookmarks).empty(), "extended shortcuts load when extended");
  parsed = Load("");
  Check(Shortcut::Describe(Action::kQuit) == "F10", "loading again replaces earlier bindings");
  Check(Shortcut::Describe(Action::kShowLookup) == "L", "Lookup is an extended shortcut");
  parsed = Load("", false);
  Check(Shortcut::Describe(Action::kShowBookmarks).empty(), "extended shortcuts are skipped otherwise");
  Check(Value(parsed, "shortcuts", "show_bookmarks") == "<missing>", "skipped shortcuts are not recorded");
}

void MiningPreviewSettings()
{
  Load("[shortcuts]\naction_view = 'V'\ncycle_mining_preview = 'F8'\n");
  Check(Shortcut::Describe(Action::kCycleMiningPreview).empty() && Shortcut::Describe(Action::kActionView) == "V",
        "the mining shortcut needs experimental and leaves View bound");
  auto parsed = Load("[shortcuts]\naction_view = 'CTRL-F8|MOUSE4'\n", true, true);
  Check(Shortcut::Describe(Action::kCycleMiningPreview) == "CTRL-F8 | MOUSE4", "mining inherits the custom View keys");
  Check(Value(parsed, "shortcuts_source", "cycle_mining_preview") == "inherited:action_view",
        "the effective mining shortcut records inheritance");
  Load("[shortcuts]\naction_view = 'NONE'\n", true, true);
  Check(Shortcut::Describe(Action::kCycleMiningPreview).empty(), "mining inherits an unbound View shortcut");
  Load("[shortcuts]\naction_view = 'V'\ncycle_mining_preview = ''\n", true, true);
  Check(Shortcut::Describe(Action::kCycleMiningPreview).empty() && Shortcut::Describe(Action::kActionView) == "V",
        "an explicit empty mining shortcut leaves View bound");
  Load("[shortcuts]\naction_view = 'V'\ncycle_mining_preview = 'F8'\n", true, true);
  Check(Shortcut::Describe(Action::kCycleMiningPreview) == "F8" && Shortcut::Describe(Action::kActionView) == "V",
        "mining can use a dedicated shortcut");

  toml::table defaults;
  const auto  default_config = Config::Parse({}, defaults, false);
  Check(default_config->ui.mining_preview_auto_open && default_config->ui.mining_preview_cargo_first,
        "occupied mining previews retain the upstream automatic cargo-first default");
  toml::table effective;
  const auto  config = Config::Parse(
      toml::parse("[ui]\nmining_preview_auto_open = false\nmining_preview_cargo_first = false\n"), effective, false);
  Check(!config->ui.mining_preview_auto_open && !config->ui.mining_preview_cargo_first,
        "shortcut-only and ship-first can be selected");
}

// The English example documents every setting. Each key it sets must be one the mod reads, and none may be
// rejected: otherwise the example and the reader have drifted apart.
void ExampleSettings()
{
  // TODO(alex): auto_confirm_discovery is documented but has never been read by any release; drop it from the
  // examples, or implement it.
  static const std::set<std::string> kDocumentedButUnread{"ui.auto_confirm_discovery"};

  std::vector<std::string> rejected;
  auto                     logger = std::make_shared<spdlog::logger>(
      "settings", std::make_shared<spdlog::sinks::callback_sink_mt>([&](const spdlog::details::log_msg& message) {
        if (message.level >= spdlog::level::warn)
          rejected.emplace_back(message.payload.data(), message.payload.size());
      }));
  const auto previous = spdlog::default_logger();
  spdlog::set_default_logger(logger);

  auto example = toml::parse_file(STFC_EXAMPLE_SETTINGS);
  // Experimental settings and shortcuts are only read with this on.
  example["control"].as_table()->insert_or_assign("enable_experimental", true);
  toml::table effective;
  const auto  config = Config::Parse(example, effective, false);
  spdlog::set_default_logger(previous);

  for (const auto& message : rejected)
    std::cerr << "rejected: " << message << '\n';
  Check(rejected.empty(), "the example parses without warnings");

  // Every value the example sets appears among the values the mod used.
  const std::function<void(const toml::table&, const toml::table*, const std::string&)> compare =
      [&](const toml::table& documented, const toml::table* used, const std::string& path) {
        for (const auto& [key, node] : documented) {
          const auto  name = path.empty() ? std::string(key.str()) : path + "." + std::string(key.str());
          const auto* next = used ? used->get(key) : nullptr;
          if (const auto* table = node.as_table()) {
            compare(*table, next ? next->as_table() : nullptr, name);
          } else if (!next && !kDocumentedButUnread.contains(name)) {
            std::cerr << "unread setting: " << name << '\n';
            Check(false, "every example setting is read");
          }
        }
      };
  compare(example, &effective, "");

  Check(config->graphics.ui_scale > 0.0f, "example values are applied");
  Check(config->ui.hud_q_trials == MissionHudVisibility::kAuto
            && config->ui.hud_field_training == MissionHudVisibility::kAuto
            && config->ui.hud_outposts == MissionHudVisibility::kAuto
            && config->ui.hud_missions == MissionHudVisibility::kAuto,
        "example HUD settings use native visibility");
  Check(effective["sync"]["fleets"].value<bool>() == false, "the example documents fleet sync, off by default");
}

void NotificationAudio()
{
  struct Fixture {
    NotificationSound sound;
    std::string_view  name;
    size_t            bytes;
  };
  constexpr Fixture fixtures[] = {
      {NotificationSound::kNone, "none", 0},           {NotificationSound::kDefault, "default", 17240},
      {NotificationSound::kInfo, "info", 18918},       {NotificationSound::kSuccess, "success", 26148},
      {NotificationSound::kWarning, "warning", 31264}, {NotificationSound::kAlarm, "alarm", 37440},
      {NotificationSound::kArrival, "arrival", 26146}, {NotificationSound::kSoft, "soft", 19976},
      {NotificationSound::kPing, "ping", 8422},        {NotificationSound::kRepair, "repair", 27912},
  };
  for (const auto& fixture : fixtures) {
    toml::table effective;
    const auto  config =
        Config::Parse(toml::parse(std::string("[audio]\nalert_victory = \"") + AsciiStrToUpper(fixture.name) + "\""),
                      effective, false);
    Check(NotificationSoundName(fixture.sound) == fixture.name && config->audio.alert_victory == fixture.sound,
          "cue names round-trip");
    const auto data = NotificationSoundBytes(fixture.sound);
    Check(data.size() == fixture.bytes, "cue length matches the independent pre-refactor fixture");
    Check(NotificationSoundBytes(fixture.sound).data() == data.data(), "cue data stays cached");
    if (data.empty())
      continue;
    const auto word = [&](size_t at) {
      return uint32_t(data[at]) | uint32_t(data[at + 1]) << 8 | uint32_t(data[at + 2]) << 16
             | uint32_t(data[at + 3]) << 24;
    };
    Check(std::string_view(reinterpret_cast<const char*>(data.data()), 4) == "RIFF"
              && std::string_view(reinterpret_cast<const char*>(data.data() + 8), 8) == "WAVEfmt ",
          "WAV signature");
    Check(word(4) == data.size() - 8 && word(40) == data.size() - 44, "WAV chunk lengths");
    Check(word(24) == 44100 && word(28) == 88200 && data[20] == 1 && data[22] == 1 && data[34] == 16,
          "cue data is 44.1kHz mono 16-bit PCM");
  }
  // Settings parsing trims and lower-cases, so " none " is a valid name there.
  for (const auto& [name, expected] :
       std::initializer_list<std::pair<std::string_view, NotificationSound>>{{"off", NotificationSound::kNone},
                                                                             {"silent", NotificationSound::kNone},
                                                                             {"victory", NotificationSound::kSuccess},
                                                                             {"warn", NotificationSound::kWarning},
                                                                             {"attack", NotificationSound::kAlarm},
                                                                             {"arrive", NotificationSound::kArrival},
                                                                             {"quiet", NotificationSound::kSoft},
                                                                             {"repaired", NotificationSound::kRepair},
                                                                             {"unknown", NotificationSound::kNone}}) {
    toml::table effective;
    const auto config = Config::Parse(toml::parse(std::string("[audio]\nalert_defeat = \"") + std::string(name) + "\""),
                                      effective, false);
    Check(config->audio.alert_defeat == expected, "legacy cue aliases remain valid, unknown names fall back to none");
  }
}

void PrivateMessageAudio()
{
  toml::table effective;
  const auto  defaults = Config::Parse(toml::table{}, effective, false);
  Check(defaults->audio.alert_private_message == NotificationSound::kNone, "private message sound is opt-in");
  Check(!defaults->ui.notify_private_message && defaults->ui.private_message_hide_sender
            && defaults->ui.private_message_hide_message && !defaults->ui.streamer_allow_private_message_previews,
        "desktop alerts are opt-in and private by default");
  const auto desktop = Config::Parse(toml::parse("[ui]\nnotify_private_message = true"), effective, false);
  Check(desktop->ui.notify_private_message && desktop->audio.alert_private_message == NotificationSound::kNone,
        "private message desktop notifications work without a sound");
  const auto configured = Config::Parse(toml::parse("[audio]\nalert_private_message = 'PiNg'"), effective, false);
  Check(configured->audio.alert_private_message == NotificationSound::kPing
            && Value(effective, "audio", "alert_private_message") == "ping",
        "private message sound uses the same cue choices as existing alerts");
  Check(!configured->ui.notify_private_message, "choosing a private message sound leaves desktop notifications off");
  const auto both = Config::Parse(
      toml::parse("[ui]\nnotify_private_message = true\n[audio]\nalert_private_message = 'ping'"), effective, false);
  Check(both->ui.notify_private_message && both->audio.alert_private_message == NotificationSound::kPing,
        "private message sound and desktop notifications can both be enabled");

  const auto preview = Config::Parse(
      toml::parse("[ui]\nprivate_message_hide_sender=false\nprivate_message_hide_message=true"), effective, false);
  Check(!preview->ui.private_message_hide_sender && preview->ui.private_message_hide_message
            && !preview->ui.notify_private_message,
        "changing sender visibility leaves message privacy and alert preferences unchanged");
  const auto text_only = Config::Parse(toml::parse("[ui]\nprivate_message_hide_message=false"), effective, false);
  Check(text_only->ui.private_message_hide_sender && !text_only->ui.private_message_hide_message,
        "showing the message leaves its sender hidden");

  private_message_audio::Gate gate;
  Check(gate.Observe({"incoming", "friend", "local"}, "local", true), "a new incoming private message can play");
  Check(!gate.Observe({"incoming", "friend", "local"}, "local", true), "a repeated message stays silent");
  Check(!gate.Observe({"self", "local", "local"}, "local", true), "our own message stays silent");
  Check(!gate.Observe({"muted", "friend", "local", true}, "local", true), "a muted sender stays silent");
  Check(!gate.Observe({"muted", "friend", "local"}, "local", true), "unmuting does not replay an old message");
  Check(!gate.Observe({"disabled", "friend", "local"}, "local", false), "disabled audio stays silent");
  Check(!gate.Observe({"disabled", "friend", "local"}, "local", true), "enabling audio does not replay an old message");
  Check(!gate.Observe({"", "friend", "local"}, "local", true)
            && !gate.Observe({"unknown-sender", "", "local"}, "local", true)
            && !gate.Observe({"unknown-local", "friend", "local"}, "", true)
            && !gate.Observe({"unknown-receiver", "friend", ""}, "local", true),
        "unobserved message or account identities stay silent");

  private_message_audio::Inbox inbox;
  const auto                   before_reload = inbox.Capture().epoch;
  inbox.Push(before_reload, {"queued", "friend", "local"});
  inbox.Reset();
  inbox.Push(before_reload, {"in-flight", "friend", "local"});
  Check(inbox.Take().empty(), "reload drops pending messages and old callbacks");
  inbox.Push(inbox.Capture().epoch, {"incoming", "friend", "local"});
  const auto resumed = inbox.Take();
  Check(resumed.size() == 1 && !gate.Observe(resumed.front(), "local", true), "a duplicate stays silent after reload");
  Check(inbox.Take().empty(), "the frame consumes each handoff once");
  inbox.Push(inbox.Capture().epoch, {"new-after-reload", "local", "local"});
  const auto previous_account = inbox.Take();
  Check(previous_account.size() == 1 && !gate.Observe(previous_account.front(), "other-account", true),
        "a callback from the old account cannot sound for the new account after reload");
  Check(gate.Observe({"incoming", "friend", "other-account"}, "other-account", true),
        "a different account uses a fresh ID cache");
}

void PrivateMessagePreviews()
{
  using namespace private_message_audio;
  Check(PlainText("Hit <b>ships</b> < 20,<br>avoid ships > 30") == "Hit ships < 20, avoid ships > 30"
            && PlainText("<Alex> 1<2 and 3>2") == "<Alex> 1<2 and 3>2",
        "remove chat markup without swallowing comparisons or bracketed names");
  const Message message{"msg", "sender-id", "local-id"};
  Config::Ui    ui;
  for (bool desktop : {false, true})
    for (bool streaming : {false, true})
      for (bool allow : {false, true})
        for (bool hide_sender : {false, true})
          for (bool hide_text : {false, true}) {
            ui.notify_private_message                  = desktop;
            ui.streamer_mode                           = streaming;
            ui.streamer_allow_private_message_previews = allow;
            ui.private_message_hide_sender             = hide_sender;
            ui.private_message_hide_message            = hide_text;
            const auto fields                          = VisibleFields(ui, false);
            const bool name                            = desktop && (!streaming || allow) && !hide_sender;
            const bool body                            = desktop && (!streaming || allow) && !hide_text;
            Check(fields.sender == name && fields.text == body, "streaming opt-in respects both preview choices");
            ui.streamer_mode  = false;
            const auto forced = VisibleFields(ui, streaming);
            Check(forced.sender == name && forced.text == body, "-streamer uses the same preview choices");
            for (const auto captured : {Preview{}, Preview{true, false}, Preview{false, true}, Preview{true, true}}) {
              int names = 0, texts = 0, emitted = 0;
              Notify(
                  message, captured, fields,
                  [&] {
                    ++names;
                    return " <b>Alex</b> ";
                  },
                  [&] {
                    ++texts;
                    return "<color=red>Hello</color>\r\nthere!";
                  },
                  [&](std::string_view title, std::string_view text) {
                    ++emitted;
                    Check(
                        title == (captured.sender && name ? "Private message from Alex" : "Private message")
                            && text == (captured.text && body ? "Hello there!" : "You received a new private message."),
                        "only allowed details reach the desktop as plain text");
                  });
              Check(emitted == 1 && names == (captured.sender && name) && texts == (captured.text && body),
                    "a hidden detail must never be read, including after a privacy change");
            }
          }
  Notify(
      message, {true, true}, {true, true}, [&] { return message.sender; }, [] { return "<b></b>"; },
      [](std::string_view title, std::string_view body) {
        Check(title == "Private message" && body == "You received a new private message.",
              "empty previews and account IDs fall back to generic text");
      });
  Inbox inbox;
  current_preview.store({true, false});
  const auto ticket = inbox.Capture();
  inbox.Reset();
  Check(ticket.preview.sender && !ticket.preview.text && !inbox.Capture().preview.sender,
        "the inbox forgets preview permissions on session reset");
  inbox.Take();
  Check(inbox.Capture().preview.sender, "the first frame resumes previews for the new session");
  current_preview.store({});
}

void DailyFactionSettings()
{
  const std::vector<std::string> all{"federation", "klingon", "romulan"};
  toml::table                    effective;
  for (const auto text : {"", "[ui]\ndaily_bulk_claim_factions = \"\"", "[ui]\ndaily_bulk_claim_factions = \"   \""}) {
    const auto config = Config::Parse(toml::parse(text), effective, false);
    Check(config->ui.daily_bulk_claim_factions == all, "missing and blank faction filters select all main factions");
    Check(effective["ui"]["daily_bulk_claim_factions"].value<std::string>() == "federation,klingon,romulan",
          "effective settings materialize the explicit daily faction default");
    Check(!config->ui.auto_confirm_alliance_contribution, "alliance contribution confirmation is opt-in");
  }
  for (const auto filter : {"none", "NONE,federation"}) {
    const auto config = Config::Parse(toml::parse(std::string("[ui]\ndaily_bulk_claim_factions = \"") + filter + "\""),
                                      effective, false);
    Check(config->ui.daily_bulk_claim_factions == std::vector<std::string>{"none"}, "none overrides named factions");
  }
  const auto config = Config::Parse(
      toml::parse(
          "[ui]\ndaily_bulk_claim_factions = \"Federation,romulan\"\nauto_confirm_alliance_contribution = true"),
      effective, false);
  Check(config->ui.daily_bulk_claim_factions == std::vector<std::string>{"federation", "romulan"},
        "named faction filters remain case-insensitive");
  Check(config->ui.auto_confirm_alliance_contribution, "alliance contribution setting survives parsing");
}

void UpstreamSettings()
{
  toml::table effective;
  const auto  defaults = Config::Parse(toml::table{}, effective, false);
  Check(defaults->graphics.haven_zoom == 4000.0f && defaults->ui.reverse_haven_history,
        "Haven defaults match upstream");
  Check(!defaults->ui.only_show_first_popup && defaults->audio.alert_victory == NotificationSound::kNone,
        "popup suppression and audio cues stay opt-in");
  for (const auto value : {"0.5", "inf", "nan"}) {
    const auto invalid_zoom =
        Config::Parse(toml::parse(std::string("[graphics]\ninterior_zoom_scale = ") + value), effective, false);
    Check(invalid_zoom->graphics.interior_zoom_scale == 2.0f,
          "invalid interior zoom scales fall back to the upstream default");
    Check(effective["graphics"]["interior_zoom_scale"].value<float>() == 2.0f,
          "effective settings report the interior zoom fallback");
  }
  const auto configured = Config::Parse(toml::parse(R"(
    [audio]
    disabled_events = " engine, aLl, music "
    alert_victory = "Victory"
    alert_defeat = "alarm"
    alert_armada_created = "ping"
    alert_armada_battle_won = "success"
    alert_armada_battle_lost = "not-a-sound"
    [graphics]
    haven_zoom = -1.0
    [ui]
    reverse_haven_history = false
    only_show_first_popup = true
    hud_q_trials = "always"
    hud_field_training = "never"
    hud_outposts = "ALWAYS"
    hud_missions = " auto "
  )"),
                                        effective, false);
  Check(configured->audio.disable_all_events
            && configured->audio.disabled_events == std::vector<std::string>{"engine", "music"},
        "All is a case-insensitive wildcard, other event names retain their spelling");
  Check(configured->audio.alert_victory == NotificationSound::kSuccess
            && configured->audio.alert_defeat == NotificationSound::kAlarm
            && configured->audio.alert_armada_created == NotificationSound::kPing
            && configured->audio.alert_armada_battle_won == NotificationSound::kSuccess
            && configured->audio.alert_armada_battle_lost == NotificationSound::kNone,
        "notification sound names, aliases and invalid fallback");
  Check(configured->ui.hud_q_trials == MissionHudVisibility::kAlways
            && configured->ui.hud_field_training == MissionHudVisibility::kNever
            && configured->ui.hud_outposts == MissionHudVisibility::kAlways
            && configured->ui.hud_missions == MissionHudVisibility::kAuto,
        "each HUD setting binds its own visibility");
  Check(Value(effective, "audio", "alert_victory") == "success"
            && Value(effective, "audio", "alert_armada_battle_lost") == "none",
        "effective sound settings use canonical names");
  Check(configured->graphics.haven_zoom == 4000.0f && !configured->ui.reverse_haven_history
            && configured->ui.only_show_first_popup,
        "Haven validation and new UI settings");
}

// Settings that were renamed still read their old names, and the new name wins when both are set.
void RenamedSettings()
{
  toml::table effective;
  const auto  old_names = Config::Parse(toml::parse(R"(
    [graphics]
    ui_scale_adjust = 0.1
    [ui]
    cargo_format = false
    hide_artifact_exchange_all = true
    [sync]
    officer = true
  )"),
                                        effective, false);
  Check(old_names->graphics.ui_scale_step == 0.1f, "ui_scale_adjust still sets the UI scale step");
  Check(!old_names->ui.format_cargo_values, "cargo_format still sets format_cargo_values");
  Check(old_names->ui.disable_exchange_all, "hide_artifact_exchange_all still sets disable_exchange_all");
  Check(effective["ui"]["disable_exchange_all"].value_or(false), "the vars file records the new name");
  Check(!effective["ui"]["hide_artifact_exchange_all"], "the vars file drops the old name");

  const auto both = Config::Parse(toml::parse(R"(
    [graphics]
    ui_scale_step = 0.2
    ui_scale_adjust = 0.1
  )"),
                                  effective, false);
  Check(both->graphics.ui_scale_step == 0.2f, "the new name wins over the old one");
}

void PanControls()
{
  {
    toml::table effective;
    const auto  parsed = Config::Parse(toml::parse(R"(
      [control]
      enable_experimental = false
      [graphics]
      system_pan_momentum = 0.25
    )"),
                                       effective, false);
    Check(!parsed->control.enable_experimental && parsed->graphics.system_pan_momentum == 0.25f,
          "legacy pan momentum remains readable without experimental mode");
    Check(effective["graphics"]["system_pan_momentum"].value<double>() == 0.25,
          "runtime vars retain the legacy pan momentum value");
  }
  for (const auto* text : {"", "[graphics]\nsystem_pan_speed=0.5", "[graphics]\ngalaxy_pan_speed=2.5",
                           "[graphics]\nsystem_pan_speed=0.5\ngalaxy_pan_speed=2.5"}) {
    toml::table effective;
    const auto  input  = toml::parse(text);
    const auto  parsed = Config::Parse(input, effective, false);
    Check(parsed->graphics.system_pan_speed == (input["graphics"]["system_pan_speed"] ? 0.5f : 1.0f),
          "System pan speed keeps its own default and saved value");
    Check(parsed->graphics.galaxy_pan_speed == (input["graphics"]["galaxy_pan_speed"] ? 2.5f : 1.0f),
          "Galaxy pan speed keeps its own default and saved value");
  }
  struct Case {
    const char* text;
    float       expected;
  };
  for (const auto& item : std::array{Case{"0", 0}, Case{"0.8", 0.8f}, Case{"0.99", 0.99f}, Case{"1", 0.99f},
                                     Case{"1.5", 0.99f}, Case{"-0.1", 0}, Case{"nan", 0.8f}, Case{"inf", 0.8f},
                                     Case{"-inf", 0.8f}, Case{"\"bad\"", 0.8f}, Case{"[]", 0.8f}}) {
    toml::table effective;
    const auto  parsed = Config::Parse(
        toml::parse(std::string("[graphics]\nsystem_pan_momentum_falloff = ") + item.text), effective, false);
    Check(parsed->graphics.system_pan_momentum_falloff == item.expected,
          "pan glide saturates finite values below one and defaults unreadable or nonfinite values");
    Check(effective["graphics"]["system_pan_momentum_falloff"].value<double>() == double(item.expected),
          "runtime vars record the bounded pan glide actually used");
  }
  for (const auto* key : {"system_pan_speed", "galaxy_pan_speed"})
    for (const auto& item : std::array{Case{"0.1", 0.1f}, Case{"0.5", 0.5f}, Case{"1", 1}, Case{"10", 10}, Case{"0", 1},
                                       Case{"0.05", 1}, Case{"1e-40", 1}, Case{"-1", 1}, Case{"10.1", 1},
                                       Case{"nan", 1}, Case{"inf", 1}, Case{"\"bad\"", 1}}) {
      toml::table effective;
      const auto  parsed =
          Config::Parse(toml::parse(std::string("[graphics]\n") + key + " = " + item.text), effective, false);
      const float value = std::string_view(key) == "system_pan_speed" ? parsed->graphics.system_pan_speed
                                                                      : parsed->graphics.galaxy_pan_speed;
      Check(value == item.expected, "pan speed accepts only finite values in [0.1, 10]");
    }
}

void ParseDoesNotActivateSettings()
{
  Load("[shortcuts]\nquit = \"F1\"");
  toml::table effective;
  const auto  candidate = Config::Parse(toml::parse("[shortcuts]\nquit = \"F2\""), effective, false);
  Check(Shortcut::Describe(Action::kQuit) == "F1", "parsing settings leaves the live bindings alone");
  Check(Value(effective, "shortcuts", "quit") == "F2", "the candidate records its own bindings");
}

void Matching()
{
  Load(""); // defaults: move_down = "S|DOWN", toggle_shortcut_hints = "HOME"

  Hold({unity::KeyCode::DownArrow});
  Check(Shortcut::IsPressed(Action::kMoveDown), "default movement key");
  for (auto modifier : {unity::KeyCode::LeftControl, unity::KeyCode::RightShift, unity::KeyCode::LeftAlt,
                        unity::KeyCode::LeftCommand}) {
    Hold({unity::KeyCode::DownArrow, modifier});
    Check(!Shortcut::IsPressed(Action::kMoveDown), "a modified chord must not trigger the plain binding");
  }
  Hold({});
  Check(!Shortcut::IsPressed(Action::kMoveDown), "released key");

  // Releasing the modifier first must not turn a held CTRL-PGUP into PGUP.
  Load(""); // ui_scaleup = "PGUP", ui_scaleshipup = "CTRL-PGUP"
  Hold({unity::KeyCode::LeftControl, unity::KeyCode::PageUp});
  Check(Shortcut::IsPressed(Action::kUiShipScaleUp), "modified chord");
  Check(!Shortcut::IsPressed(Action::kUiScaleUp), "plain chord blocked while modified");
  Hold({unity::KeyCode::PageUp});
  Check(!Shortcut::IsPressed(Action::kUiScaleUp), "plain chord waits for the key's release");
  Hold({});
  Check(!Shortcut::IsPressed(Action::kUiScaleUp), "released key");
  Hold({unity::KeyCode::PageUp});
  Check(Shortcut::IsPressed(Action::kUiScaleUp), "plain chord after a release");

  // Keyboard panning reads only the move bindings. A modified move binding pans while held, even after the screen
  // shortcuts matched it earlier in the frame.
  Load("[shortcuts]\nmove_left = \"CTRL-LEFT\"");
  Hold({unity::KeyCode::LeftControl, unity::KeyCode::LeftArrow});
  Check(Shortcut::IsDown(Action::kMoveLeft), "modified movement chord");
  Check(Shortcut::IsPressed(Action::kMoveLeft), "a modified movement chord keeps panning once matched");

  // An arrow held for another CTRL-arrow chord does not pan, even after CTRL is released; W/A/S/D still do.
  Load("[shortcuts]\nui_scaleup = \"CTRL-LEFT\""); // move_left = "A|LEFT"
  Hold({unity::KeyCode::LeftControl, unity::KeyCode::LeftArrow});
  Check(Shortcut::IsPressed(Action::kUiScaleUp) && !Shortcut::IsPressed(Action::kMoveLeft),
        "a CTRL-arrow chord does not pan");
  Hold({unity::KeyCode::LeftArrow});
  Check(!Shortcut::IsPressed(Action::kMoveLeft), "its arrow pans only after a release");
  Hold({unity::KeyCode::LeftArrow, unity::KeyCode::A});
  Check(Shortcut::IsPressed(Action::kMoveLeft), "other movement keys still pan");
  held.fill(false);
}
} // namespace

// The fake Unity input that the shortcut code reads.
namespace unity::Key
{
bool Pressed(unity::KeyCode key)
{ return held[std::to_underlying(key)]; }
bool Down(unity::KeyCode key)
{ return Pressed(key); }
bool AnyPressed()
{ return std::ranges::contains(held, true); }
bool IsModified()
{
  return std::ranges::any_of(std::array{unity::KeyCode::LeftControl, unity::KeyCode::RightControl,
                                        unity::KeyCode::LeftShift, unity::KeyCode::RightShift, unity::KeyCode::LeftAlt,
                                        unity::KeyCode::RightAlt, unity::KeyCode::LeftCommand,
                                        unity::KeyCode::RightCommand},
                             Pressed);
}
} // namespace unity::Key

void StationAttacks()
{
  Load("");
  const StationCard station{.valid         = true,
                            .foreign       = true,
                            .without_add   = true,
                            .selected      = true,
                            .owner         = "player",
                            .selected_user = "player"};
  for (auto key : {unity::KeyCode::Space, unity::KeyCode::Mouse1}) {
    Hold({key});
    const auto retry = ChooseFleetRetry(Shortcut::IsDown(Action::kActionPrimary),
                                        Shortcut::IsDown(Action::kActionQueue), 123, 0, station);
    Check(retry && retry->primary && !retry->queue && retry->station_user == "player",
          "Space and right-click can engage a selected station without a queueable ID");
    Hold({});
  }

  const auto shared = [](const StationCard& card) { return ChooseFleetRetry(true, true, 123, 42, card); };
  const auto saved  = shared(station);
  Check(saved && saved->primary && !saved->queue && saved == shared(station), "same station can retry Engage");
  Check(saved != ChooseFleetRetry(true, true, 124, 42, station), "changed battle target cancels Engage");
  Check(saved != ChooseFleetRetry(true, true, 123, 43, station), "changed map target cancels Engage");
  Check(saved != ChooseFleetRetry(true, true, 123, 42, std::nullopt), "a ship cannot inherit a station press");
  auto changed  = station;
  changed.owner = changed.selected_user = "other";
  Check(saved != shared(changed), "reusing the same card for another player cancels Engage");
  changed             = station;
  changed.without_add = false;
  const auto add      = shared(changed);
  Check(add && add->queue && !add->primary && saved != add, "Add takes priority on a fresh press and cancels a retry");
  for (auto field : {&StationCard::valid, &StationCard::foreign, &StationCard::selected}) {
    changed             = station;
    changed.*field      = false;
    const auto rejected = shared(changed);
    Check(rejected && !rejected->primary && saved != rejected, "invalid, own and stale station cards cannot engage");
  }
  changed               = station;
  changed.selected_user = "other";
  Check(!ChooseFleetRetry(true, true, 123, 0, changed), "buttons and map must identify the same player");
  changed.owner = changed.selected_user = "";
  Check(!ChooseFleetRetry(true, true, 123, 0, changed), "missing player IDs cannot confirm a station");
  const auto queue = ChooseFleetRetry(false, true, 123, 42, station);
  Check(queue && queue->queue && !queue->primary, "Queue alone or queue protection cannot attack a station");
  Check(!ChooseFleetRetry(false, true, 123, 0, station), "Queue alone still needs a queueable ID");
  Check(!ChooseFleetRetry(true, true, 123, 0, std::nullopt), "a loading ship needs its original queue target");
  const auto ship = ChooseFleetRetry(true, true, 123, 42, std::nullopt);
  Check(ship && ship->queue && ship->station_user.empty(), "an unresolved ship keeps its queue press");
  Check(!ChooseFleetRetry(true, true, -1, 0, station), "an unbound battle target cannot engage");
  const auto primary = ChooseFleetRetry(true, false, 123, 0, std::nullopt);
  Check(primary && primary->primary && !primary->queue, "Primary alone still uses the battle target");
}

void ChatStartupGate()
{
  ChatStartup::Gate gate;
  // A slow initial load never opens, whatever the elapsed wall time.
  Check(!gate.Tick(false, false, 0) && !gate.Tick(false, false, 100), "chat gate waits while not ready");
  Check(!gate.Tick(true, false, 101) && !gate.Tick(true, false, 103.99), "chat gate waits three seconds");
  // A transition or lost readiness restarts the full settling period.
  Check(!gate.Tick(false, false, 104) && !gate.Tick(true, false, 110) && !gate.Tick(true, false, 112.99),
        "lost readiness restarts the chat gate");
  Check(gate.Tick(true, false, 113), "chat gate opens after three ready seconds");
  Check(!gate.Tick(true, false, 200), "chat gate opens once; a closed chat is not reopened");
  gate = {}; // Login or reload permits one new open.
  Check(!gate.Tick(true, false, 201) && gate.Tick(true, false, 204), "a reset chat gate opens again");
  gate = {};
  Check(!gate.Tick(false, true, 205) && !gate.Tick(true, false, 300) && !gate.Tick(true, false, 303),
        "chat already open consumes the gate, even before readiness");
}

void ReloadGate()
{
  reload::Gate gate;
  Check(!gate.suspended && !gate.Tick(false, 0), "normal startup is not suspended");
  gate.Begin();
  Check(gate.suspended && !gate.Tick(false, 10), "reload stays suspended without managers");
  Check(!gate.Tick(true, 20) && !gate.Tick(true, 22.9), "readiness must settle before mod work resumes");
  Check(!gate.Tick(false, 23) && !gate.Tick(true, 24), "a transition restarts the settling period");
  Check(!gate.Tick(true, 26.9) && gate.Tick(true, 27) && !gate.suspended, "stable readiness resumes work");
  Check(!gate.Tick(true, 30), "completion is emitted only once");
  gate.Begin();
  Check(!gate.Tick(true, 40), "a later reload suspends again");
  gate.Begin();
  Check(!gate.Tick(true, 43) && !gate.Tick(true, 45.9) && gate.Tick(true, 46),
        "nested teardown notifications restart the settling period");
}
void MouseNavigationGestures()
{
  {
    using namespace MouseNavigation;
    Check(Button(1, 0) == 3 && Button(-1, 0) == 4, "macOS Back and Forward map to Mouse3 and Mouse4");
    Check(Button(0, 1) == -1 && Button(0.1, 1) == -1 && Button(0, 0) == -1,
          "vertical gestures are not mouse navigation");
    Swipe swipe;
    Check(swipe.Observe(3, Phase::kDiscrete) == 3, "discrete Back gesture");
    Check(swipe.Observe(4, Phase::kBegan) == -1 && swipe.Observe(4, Phase::kChanged) == -1,
          "phased gesture waits for completion");
    Check(swipe.Observe(-1, Phase::kEnded) == 4 && swipe.Observe(-1, Phase::kEnded) == -1,
          "completed gesture emits once even when its final delta is zero");
    swipe.Observe(3, Phase::kBegan);
    Check(swipe.Observe(-1, Phase::kCancelled) == -1 && swipe.Observe(-1, Phase::kEnded) == -1,
          "cancelled gesture does not become a command");
  }
}
void ShortcutEditing()
{
  using namespace mod_settings;
  const auto same     = [](const char* a, const char* b) { return KeyChord::Parse(a).SameAs(KeyChord::Parse(b)); };
  const auto overlaps = [](const char* a, const char* b) {
    const auto one = KeyChord::Parse(a), two = KeyChord::Parse(b);
    Check(one.Overlaps(two) == two.Overlaps(one), "overlapping goes both ways");
    return one.Overlaps(two);
  };
  Check(same("CTRL-SHIFT-F1", "SHIFT-CTRL-F1") && same("CMD-F1", "APPLE-F1") && !same("CTRL-F1", "LCTRL-F1")
            && !same("F1", "CTRL-F1") && !same("F1", "F2"),
        "the same keys are the same chord");
  Check(overlaps("F1", "F1") && overlaps("CTRL-F1", "CTRL-SHIFT-F1") && overlaps("CTRL-F1", "LCTRL-F1"),
        "a chord overlaps one that holds its modifiers");
  Check(!overlaps("F1", "CTRL-F1") && !overlaps("CTRL-F1", "ALT-F1") && !overlaps("LCTRL-F1", "RCTRL-F1")
            && !overlaps("F1", "F2"),
        "a plain key and other modifiers do not overlap");

  // Every key that can be bound has a name that reads back as that key.
  for (int code = 1; code < std::to_underlying(unity::KeyCode::Max); ++code) {
    const auto key  = static_cast<unity::KeyCode>(code);
    const auto name = KeyChord::NameOf(key);
    Check(name.empty() || KeyChord::Parse(name).key == key, "a key's name reads back as the key");
  }
  Check(KeyChord::NameOf(unity::KeyCode::A) == "A" && KeyChord::NameOf(unity::KeyCode::Alpha0) == "0"
            && KeyChord::NameOf(unity::KeyCode::F12) == "F12" && KeyChord::NameOf(unity::KeyCode::Keypad3) == "KEY3"
            && KeyChord::NameOf(unity::KeyCode::Minus) == "MINUS",
        "keys are named as in the settings file");
  Check(KeyChord::NameOf(unity::KeyCode::LeftControl).empty() && KeyChord::NameOf(unity::KeyCode::None).empty(),
        "a modifier is not a key of its own");
  Check(Shortcut::ParseChords("none").empty() && Shortcut::ParseChords(" ctrl-g |F8|BOGUS").size() == 2
            && Shortcut::ChordsText(Shortcut::ParseChords("ctrl-g|F8")) == "CTRL-G | F8",
        "chord lists read and write as in the settings file");
  for (const auto& label : ShortcutLabels())
    Check(Shortcut::SettingOf(label.action).action == label.action && !label.label.empty() && !label.help.empty(),
          "every shortcut has its setting, a name and help");

  // Conflicts.
  Load("", true, true);
  const auto conflicts = [](Action action, const char* chord) {
    return ShortcutConflicts(action, KeyChord::Parse(chord));
  };
  for (const auto& label : ShortcutLabels())
    Check(ShortcutConflictText(label.action, Shortcut::ChordsOf(label.action)).empty(),
          "the defaults do not conflict with each other");
  Check(conflicts(Action::kQuit, "G") == std::vector{Action::kShowGalaxy}, "another action's key is a conflict");
  Check(conflicts(Action::kShowGalaxy, "G").empty(), "an action does not conflict with itself");
  Check(conflicts(Action::kActionRepair, "R").empty() && conflicts(Action::kQuit, "R").size() == 2,
        "actions that share a default key are not conflicts of each other");
  Check(ShortcutConflictText(Action::kQuit, Shortcut::ParseChords("G | F10 | H"))
            == "G is also used by View galaxy.\nH is also used by View system.",
        "conflicts are named for each chord");
  Load("[shortcuts]\nshow_galaxy = 'NONE'\n");
  Check(conflicts(Action::kQuit, "G").empty(), "a shortcut without keys conflicts with none");

  // The draft.
  ShortcutDraft draft(Shortcut::ParseChords("G | F8"));
  const auto    text = [&draft] { return Shortcut::ChordsText(draft.chords()); };
  Check(!draft.Changed() && !draft.CanUndo(), "a draft starts unchanged");
  Check(!draft.Add(KeyChord::Parse("F8")) && !draft.CanUndo(), "a chord is added once");
  Check(draft.Add(KeyChord::Parse("CTRL-H")) && text() == "G | F8 | CTRL-H" && draft.Changed(),
        "a chord is added last");
  draft.Remove(0);
  draft.Remove(9);
  Check(text() == "F8 | CTRL-H", "a chord is removed");
  draft.Replace(Shortcut::ParseChords("W"));
  draft.Replace(Shortcut::ParseChords("W"));
  Check(text() == "W", "a list is replaced");
  draft.Undo();
  Check(text() == "F8 | CTRL-H", "undo takes back one change, and no-ops are not changes");
  draft.Undo();
  draft.Undo();
  Check(text() == "G | F8" && !draft.Changed() && !draft.CanUndo(), "undo goes back to the start");
  draft.Undo();
  for (const auto* chord : {"1", "2", "3", "4"})
    Check(draft.Add(KeyChord::Parse(chord)), "a draft has room for six chords");
  Check(!draft.HasRoom() && !draft.Add(KeyChord::Parse("5")), "and no more");

  // Recording.
  using unity::KeyCode;
  ChordCapture capture;
  Hold({KeyCode::G});
  Check(!capture.Frame() && !capture.active(), "nothing is recorded until it starts");
  const auto start = [&capture] {
    capture.Start();
    Hold({});
    capture.Frame();
  };
  capture.Start();
  Check(!capture.Frame() && capture.active(), "a key held from before is not recorded");
  Hold({});
  Check(!capture.Frame(), "recording waits for a key");
  Hold({KeyCode::LeftControl, KeyCode::RightShift});
  Check(!capture.Frame() && capture.active(), "modifiers alone are not a chord");
  Hold({KeyCode::LeftControl, KeyCode::RightShift, KeyCode::G});
  auto chord = capture.Frame();
  Check(chord && chord->Text() == "CTRL-SHIFT-G" && !capture.active(), "the first key ends the recording");
  start();
  Hold({KeyCode::Escape});
  Check(!capture.Frame() && !capture.active(), "Escape stops recording");
  start();
  Hold({KeyCode::Mouse0});
  Check(!capture.Frame() && capture.active(), "the left mouse button still works the panel");
  Hold({KeyCode::Mouse3});
  chord = capture.Frame();
  Check(chord && chord->Text() == "MOUSE3", "other mouse buttons are recorded");
  start();
  Hold({KeyCode::A, KeyCode::B});
  Check(!capture.Frame() && capture.active() && capture.ambiguous(), "two keys at once are not taken");
  Hold({KeyCode::B});
  Check(!capture.Frame(), "nor the one released last");
  Hold({});
  capture.Frame();
  Hold({KeyCode::LeftCommand, KeyCode::LeftWindows, KeyCode::PageUp});
  chord = capture.Frame();
  Check(chord && chord->Text() == "CMD-PGUP", "Command is not also recorded as Windows");
  Hold({});
}

// Every in-game Mod Settings row names a setting the reader knows, and a value the row writes reads back as that value.
void ModSettingsCatalog()
{
  using namespace mod_settings;
  toml::table defaults;
  Config::Parse({}, defaults, false);
  const auto accepts = [](const Number& number, std::string_view text, double value) {
    const auto parsed = ParseNumber(number, text);
    return parsed.error.empty() && parsed.value == value;
  };
  std::set<std::string> ids;
  for (const auto& row : Rows()) {
    Check(ids.insert(row.Id()).second, "Mod Settings rows are unique");
    Check(std::ranges::any_of(Pages(), [&](const Page& page) { return page.title == row.page; }),
          "every Mod Settings row is on a page");
    if (std::holds_alternative<Info>(row.control)) {
      Check(row.section.empty(), "Info rows name no setting");
      continue;
    }
    if (const auto* button = std::get_if<Button>(&row.control)) {
      Check(row.section.empty() && !button->label.empty() && !button->ready(),
            "a button names no setting and has nothing to do without changes");
      continue;
    }
    if (const auto* keys = std::get_if<Keys>(&row.control)) {
      Check(row.key == Shortcut::SettingOf(keys->action).key, "a shortcut row names its own setting");
      continue;
    }
    Check(defaults[row.section][row.key].node() != nullptr, "every Mod Settings row is a setting the reader knows");
    const auto read_back = [&](const toml::node& value) {
      toml::table file, effective;
      file.insert(row.section, toml::table{});
      file[row.section].as_table()->insert(row.key, value);
      return Config::Parse(file, effective, false);
    };
    if (const auto* toggle = std::get_if<Toggle>(&row.control)) {
      for (const bool value : {true, false})
        Check(toggle->field(*read_back(toml::value<bool>(value))) == value, "a toggle changes its own setting");
    } else if (const auto* number = std::get_if<Number>(&row.control)) {
      Check(number->slider_min < number->slider_max && number->step > 0, "a slider has a range and a step");
      for (const double value : {double(number->slider_min), double(number->slider_max)}) {
        const auto snapped = Snap(*number, value);
        const auto config  = number->whole ? read_back(toml::value<int64_t>(std::llround(snapped)))
                                           : read_back(toml::value<double>(snapped));
        Check(std::abs(number->read(*config) - snapped) < 1e-4, "a number reads back as written");
        const auto text = NumberText(*number, snapped);
        Check(accepts(*number, text, snapped), "the text box accepts the value it starts with");
      }
      for (const auto text : {"0", "0.0001", "0.1", "1", "9.5", "10", "100", "160", "1000000"}) {
        const auto parsed = ParseNumber(*number, text);
        if (!parsed.error.empty())
          continue;
        const auto config = number->whole ? read_back(toml::value<int64_t>(std::llround(parsed.value)))
                                          : read_back(toml::value<double>(parsed.value));
        Check(std::abs(number->read(*config) - parsed.value) < 1e-4, "the reader keeps every typed value");
      }
    } else if (const auto* choice = std::get_if<Choice>(&row.control)) {
      Check(choice->labels.size() == choice->values.size(), "each choice has a label");
      for (int i = 0; i < static_cast<int>(choice->values.size()); ++i)
        Check(choice->read(*read_back(toml::value<std::string>(choice->values[i]))) == i,
              "a choice reads back as written");
    } else if (const auto* text = std::get_if<Text>(&row.control)) {
      Check(text->refuse("").empty(), "a text setting can be cleared");
      if (text->image) {
        auto copied = Config::Parse({}, defaults, false);
        text->copy(*copied, *read_back(toml::value<std::string>("image.png")));
        Check(copied->graphics.loader_image == "image.png", "the loading image copies its own setting");
        Check(!text->refuse("/no/such/image.png").empty() && !text->refuse(STFC_EXAMPLE_SETTINGS).empty(),
              "the loading image must be an image file");
        continue;
      }
      const auto config = read_back(toml::value<std::string>("U.S.S. Enterprise, Botany Bay"));
      auto       copied = Config::Parse({}, defaults, false);
      text->copy(*copied, *config);
      const auto& ui = copied->ui;
      Check(ui.instant_warp_auto_jump.names.size() + ui.instant_warp_auto_warp.names.size()
                    + ui.instant_warp_always_ask.names.size() + ui.pinned_ships.size()
                == 2,
            "a text setting copies its own list");
      Check(text->refuse("U.S.S. Enterprise, Botany Bay").empty(), "a text setting takes ship names");
      Check(!text->refuse("Botany Bay, *").empty(), "every ship is not one ship of a list");
      Check(!text->refuse("Botany Bay, --").empty() && !text->refuse("Botany\nBay").empty(),
            "unusable names are refused");
    } else if (const auto* item = std::get_if<ListItem>(&row.control)) {
      for (const bool on : {true, false, true}) {
        const bool factions = row.key == "daily_bulk_claim_factions";
        const auto before   = read_back(toml::value<std::string>(factions ? "klingon" : "Victory, Defeat"));
        const auto after    = read_back(toml::value<std::string>(item->with(*before, item->name, on)));
        Check(item->has(*after, item->name) == on, "a list row changes its own name");
        for (const auto& other : Rows())
          if (const auto* name = std::get_if<ListItem>(&other.control);
              name && other.key == row.key && name->name != item->name)
            Check(name->has(*after, name->name) == name->has(*before, name->name),
                  "a list row leaves the other names alone");
      }
    }
  }
  const auto finds = [](std::string_view query, std::string_view key) {
    return std::ranges::any_of(SearchRows(query), [key](const Row* row) { return row->key == key; });
  };
  Load("", true, true);
  for (const auto& row : Rows())
    Check(row.section.empty() || (finds(row.label, row.key) && finds(row.key, row.key)),
          "a setting is found by its name and its TOML name");
#if _WIN32 || __APPLE__
  Check(std::ranges::count(Rows(), "notify_banner_types", &Row::key) == std::ssize(BannerTypes()),
        "every banner has a desktop notification switch");
#endif
  Check(finds("ZOOM preset", "system_zoom_preset_1") && finds("graphics.ui_scale", "ui_scale"),
        "search takes any case and the full TOML name");
  Check(std::ranges::any_of(SearchRows("save now"),
                            [](const Row* row) { return std::holds_alternative<Button>(row->control); }),
        "a button is found by its name");
  Check(SearchRows("  ").empty() && SearchRows("-").empty() && SearchRows("zoom zzz").empty(),
        "a search needs words, and all of them");
  Check(std::ranges::is_sorted(SearchRows("zoom")), "found settings stay in display order");

  // Every row starts at its default and its help names the setting.
  for (const auto& row : Rows()) {
    Check(IsDefault(row), "a row without a setting in the file has its default");
    const auto details = RowDetails(row);
    Check(details.starts_with(row.help) && (row.section.empty() || details.contains("Default: ")),
          "help says what a setting does and its default");
    Check(details.contains("is experimental") == row.experimental, "help says when a setting is experimental");
  }
  for (const auto& page : Pages())
    Check(page.title == kRootTitle
              || std::ranges::any_of(Rows(), [&](const Row& row) { return row.page == page.title; })
              || std::ranges::any_of(Pages(), [&](const Page& below) { return below.parent == page.title; }),
          "every Mod Settings page has rows or pages");
  Check(finds("recall ship", "action_recall") && finds("pgup", "ui_scaleup"),
        "a shortcut is found by its name and its keys");
  const Number scale{nullptr, nullptr, 0.2f, 2.0f, 0.05f, false, "x", 1e-300, HUGE_VAL};
  Check(Snap(scale, 0.61) == 0.6 && FormatNumber(scale, 0.6) == "0.6x", "sliders snap to their step");
  const Number timer{nullptr, nullptr, 100.0f, 1500.0f, 50.0f, true, "ms", 0, 2000};
  Check(Snap(timer, 512) == 500 && FormatNumber(timer, 500) == "500 ms", "whole numbers format without decimals");
  const auto& jump = std::get<Number>(FindRow("mod.ui.instant_warp_jump_after")->control);
  Check(FormatNumber(jump, 0) == "Off" && FormatNumber(jump, 90) == "90 s" && NumberText(jump, 0) == "0",
        "a slider can name its zero");

  // A typed value keeps its exact digits and can lie outside the slider.
  Check(accepts(scale, " 0.613 ", 0.613) && accepts(scale, "0.613x", 0.613) && accepts(scale, "12", 12),
        "typed numbers are not snapped or held to the slider");
  Check(accepts(timer, "512", 512) && accepts(timer, "512 ms", 512) && accepts(timer, "0", 0),
        "typed whole numbers take their unit");
  for (const auto text : {"", "x", "abc", "1.2.3", "0x10", "inf", "nan", "1e99", "-1", "0", "1e-60", "1,5"})
    Check(!ParseNumber(scale, text).error.empty(), "unusable text is refused");
  for (const auto text : {"1.5", "-1", "2001", "99999999999"})
    Check(!ParseNumber(timer, text).error.empty(), "whole numbers refuse fractions and values out of range");
  Check(NumberText(scale, 0.613f) == "0.613" && NumberText(scale, 1000000) == "1000000" && NumberText(timer, 5) == "5",
        "the text box starts with the exact value");
  Check(NumberLimits(scale) == "Any number above 0." && NumberLimits(timer) == "From 0 to 2000.",
        "limits read as a sentence");
}

void InstantWarpChoices()
{
  using enum InstantWarpConfirmation;
  const auto choose = [](std::optional<InstantWarpConfirmation> rule, float seconds, int after, bool can_jump,
                         InstantWarpConfirmation fallback) {
    return ChooseInstantWarp(rule, WarpSeconds(seconds), after, can_jump, fallback);
  };
  for (const auto fallback : {kNone, kWarp, kJump}) {
    Check(choose({}, 500.0f, 0, true, fallback) == fallback, "zero never jumps for a long warp");
    Check(choose({}, 89.0f, 90, true, fallback) == fallback, "a shorter warp keeps the default");
    Check(choose({}, 90.0f, 90, true, fallback) == kJump, "a warp of the set length jumps");
    Check(choose({}, 500.0f, 90, false, fallback) == fallback, "a ship that cannot jump keeps the default");
    for (const float unusable : {0.0f, -1.0f, HUGE_VALF, std::numeric_limits<float>::quiet_NaN()})
      Check(choose({}, unusable, 90, true, fallback) == fallback, "an unusable warp time keeps the default");
    for (const auto rule : {kNone, kWarp, kJump})
      Check(choose(rule, 500.0f, 90, true, fallback) == rule, "the ship lists win over the length of the warp");
  }
}

void RepairStages()
{
  using enum RepairStage;
  Check(NextRepairStage({.speedups = true}) == kNone, "a ship in space has nothing to repair");
  RepairProgress repair{.can_start = true, .speedups = true};
  Check(NextRepairStage(repair) == kStart, "the first press only starts the repair");
  repair = {.repairing = true, .help_open = true, .speedups = true};
  Check(NextRepairStage(repair) == kAskHelp, "help comes before speedups");
  repair.help_open = false;
  Check(NextRepairStage(repair) == kOpenSpeedups, "a repair past the free time opens the speedups");
  repair.popup = true;
  Check(NextRepairStage(repair) == kSpendSpeedups, "an open popup spends its speedups");
  repair.free = true;
  Check(NextRepairStage(repair) == kFinish, "a repair in the free time never spends speedups");
  repair.popup = false;
  Check(NextRepairStage(repair) == kFinish, "help alone can reach the free time");
  repair = {.repairing = true, .help_open = true};
  Check(NextRepairStage(repair) == kAskHelp, "help does not need the speedup setting");
  repair = {.repairing = true, .free = true, .popup = true};
  Check(NextRepairStage(repair) == kNone, "without the setting, a press never speeds a repair up");

  using namespace std::chrono_literals;
  Check(RepairWait(kStart, kStart) >= 3s, "a second press waits for the server to start the repair");
  Check(RepairWait(kSpendSpeedups, kOpenSpeedups) >= 3s, "speedups on their way are not asked for again");
  Check(RepairWait(kFinish, kFinish) >= 3s && RepairWait(kFinish, kStart) >= 3s, "a finish is asked for once");
  Check(RepairWait(kOpenSpeedups, kOpenSpeedups) < 2s, "a closed popup can be opened again");
  Check(RepairWait(kStart, kAskHelp) == 0s && RepairWait(kOpenSpeedups, kSpendSpeedups) == 0s
            && RepairWait(kSpendSpeedups, kFinish) == 0s,
        "the next stage never waits");
}

void StreamerText()
{
  Check(MaskId("0123456789abcdef") == "0123********cdef", "an id keeps its first and last four characters");
  Check(MaskId("12345678") == "********" && MaskId("").empty(), "a short id is all stars");
  Check(FirstLetter("Dlith") == "D" && FirstLetter("") == "", "a name shortens to its first letter");
  Check(FirstLetter("\xC3\x89tat") == "\xC3\x89", "a first letter of two bytes stays whole");
  Check(ReplaceAll("Dlith [Dlith]", "Dlith", "D") == "D [D]", "every copy of the name is replaced");
  Check(ReplaceAll("text", "", "x") == "text", "an empty name changes nothing");
}

void Translations()
{
  using namespace mod_settings;
  using translations::Has;
  const auto listed = [](std::string_view english, std::string_view where) {
    if (!english.empty() && !Has(english))
      std::cerr << "not in assets/translations/en.json: " << english << '\n';
    Check(english.empty() || Has(english), where.data());
  };
  Check(translations::Fill("{{a}} and {{b}}, {{a}}", {{"a", "{{b}}"}, {"b", "2"}}) == "{{b}} and 2, {{b}}",
        "placeholders are filled once, and a value stays as it is");
  Check(translations::Fill("open {{a", {{"a", "1"}}) == "open {{a", "a placeholder left open is text");
  for (const auto& page : Pages())
    listed(page.title, "every page title can be translated");
#if _WIN32 || __APPLE__
  listed(kDesktopPrivacy, "the desktop notification shortcut can be translated");
  const auto* anchor   = FindRow("mod.ui.streamer_keep_chat_closed");
  const auto* previews = FindRow("mod.ui.streamer_allow_private_message_previews");
  Check(anchor && anchor->page == "Chat" && previews && previews->page == kNotify && previews->timing == Timing::kLive
            && !previews->experimental,
        "Chat links to the desktop notification page with a live preview exception");
#else
  Check(!FindRow("mod.ui.streamer_allow_private_message_previews"), "no desktop preview row on other platforms");
#endif
  for (const auto& row : Rows()) {
    listed(row.label, "every setting's name can be translated");
    listed(row.help, "every setting's help can be translated");
    if (const auto* choice = std::get_if<Choice>(&row.control))
      for (const auto label : choice->labels)
        listed(label, "every choice can be translated");
    if (const auto* number = std::get_if<Number>(&row.control))
      listed(number->zero, "every name for zero can be translated");
    if (const auto* text = std::get_if<Text>(&row.control))
      listed(text->blank, "every name for a blank setting can be translated");
    if (const auto* button = std::get_if<Button>(&row.control))
      listed(button->label, "every button can be translated");
  }
  for (size_t language = 0; language < translations::kLanguages.size(); ++language) {
    translations::Use(language);
    std::set<std::string_view> titles;
    for (const auto& page : Pages())
      Check(titles.insert(Translate(page.title)).second, "page titles are unique in every language");
    for (const auto& row : Rows()) {
      const auto details = RowDetails(row);
      Check(!row.DisplayLabel().empty() && !details.contains("{{"), "every row shows filled-in text");
      if (row.section.empty())
        continue;
      Check(RowMatches(row, Translate(row.label)), "a setting is found by its name in every language");
      Check(RowMatches(row, row.label), "a setting is found by its English name in every language");
    }
  }
  translations::Use(5);
  Check(Translate("Camera") == "Камера", "texts show in the language in use");
  Check(Translate("Version {{version}}", {{"version", "1.2"}}) == "Версия 1.2", "translated placeholders are filled");
  Check(Translate("Not a text of the mod") == "Not a text of the mod", "a text without a translation stays English");
  Check(SearchMatches("Камера ЁЛКА", "камера ёлка"), "search ignores case in Cyrillic");
  Check(SearchMatches("Élan Übersicht", "élan übersicht"), "search ignores case in accented letters");
  translations::Use(translations::kLanguages.size());
  Check(Translate("Camera") == "Camera", "an unknown language is English");
  translations::Use(0);
}

int main()
{
  ShipHints();
  StringHelpers();
  Timestamps();
  ToastText();
  ShipNames();
  SearchText();
  Chords();
  KeyRanges();
  DefaultBindings();
  Loading();
  MiningPreviewSettings();
  ExampleSettings();
  NotificationAudio();
  PrivateMessageAudio();
  PrivateMessagePreviews();
  DailyFactionSettings();
  UpstreamSettings();
  RenamedSettings();
  PanControls();
  ParseDoesNotActivateSettings();
  Matching();
  StationAttacks();
  ChatStartupGate();
  ReloadGate();
  MouseNavigationGestures();
  InstantWarpChoices();
  RepairStages();
  StreamerText();
  ShortcutEditing();
  ModSettingsCatalog();
  Translations();
  if (failures)
    return EXIT_FAILURE;
  std::cout << "mod logic tests passed\n";
  return EXIT_SUCCESS;
}
