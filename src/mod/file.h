#pragma once

// Where the mod's settings, runtime vars, log, acknowledged-battle record and pinned ships live, and the command-line
// flags that change them. `-ccm <path>` selects a profile: every file is named after it instead of the defaults.
// `-streamer` turns on [ui] streamer_mode whatever the settings say.

#include <filesystem>
#include <string>
#include <string_view>

namespace File
{
// Parses the command line. Call once, before anything else here.
void Init();

// File names as configured, relative to Path().
const std::string& Config();
const std::string& Vars();
const std::string& Log();
// The battle journals each sync target has acknowledged; deleting it makes the next login replay them all.
const std::string& BattleAcks();
// The ships the player pinned in game, by ID.
const std::string& PinnedShips();
// The settings file name used without -ccm, for messages that point users at it.
const std::string& DefaultConfig();

// The -ccm profile name ("alt" for -ccm alt.toml), or empty without -ccm.
const std::string& Profile();
// -debug and -trace set the starting log level; _MODDBG builds start at debug.
bool Debug();
bool Trace();
// -streamer starts in streamer mode.
bool Streamer();

// Full path of a mod file. On macOS this is ~/Library/Preferences/com.stfcmod.startrekpatch unless -ccm points
// elsewhere; on Windows it is the game's working directory.
std::filesystem::path Path(std::string_view name, bool create_dir = false);
// A path from UTF-8 text. std::filesystem::path(std::string) reads the ANSI code page on Windows instead.
std::filesystem::path FromUtf8(std::string_view text);

// Moves settings left behind by older releases. Logs, so call after the logger is up.
void MigrateLegacyFiles();
} // namespace File
