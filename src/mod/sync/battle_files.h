#pragma once

// The folder [local_export] battlelogs saves battle logs in: one <battle id>.json for each battle, and no more of them
// than the limit. Battle ids rise with time, so the smallest id is the oldest battle and no file has to be opened to
// find it.
//
// Players keep battle logs for years, so only files the mod itself saved are ever deleted or counted: kSavedList names
// them, and a battle log it does not name was put there by someone else. A missing list means that none can be deleted.
// It uses only the standard library, so the tests and the Mod Settings page link it without the game.

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace data_sync
{
// The folder beside the settings file that everything is saved in unless [local_export] folder names another.
inline constexpr std::string_view kExportFolder = "exports";

// The file in the folder that lists the battles the mod saved there, one id a line.
inline constexpr std::string_view kSavedList = "saved_by_mod.txt";

// What the mod saved in the folder.
struct BattleFilesSummary {
  // Empty until the mod knows where it saves.
  std::filesystem::path folder;
  uint64_t              count = 0, bytes = 0;
  uint64_t              oldest = 0, newest = 0;
  // Whether the last battle log could not be written.
  bool failing = false;
};

// Not thread-safe; battle_export.cc locks it.
class BattleFolder
{
public:
  // The most battle logs one new battle deletes. Two bring the folder down to a lowered limit little by little, so
  // that a limit set by mistake costs a few battles and not all of them.
  static constexpr int kDeletedPerBattle = 2;

  // Lists the folder, which does not have to exist yet.
  explicit BattleFolder(std::filesystem::path path);

  const std::filesystem::path& Path() const
  { return path_; }
  std::filesystem::path FileOf(uint64_t id) const;
  bool                  Contains(uint64_t id) const
  { return files_.contains(id) || others_.contains(id); }

  // Those of `ids` to save. Leaves out saved ones, ones given up on, and ones that `limit` would delete again because
  // that many newer battles are saved or in `ids`. A limit of zero is no limit.
  std::vector<uint64_t> Missing(const std::vector<uint64_t>& ids, uint64_t limit) const;
  // Leaves a battle out of Missing from now on, so one that cannot be saved is not downloaded again and again.
  void GiveUp(uint64_t id)
  { given_up_.insert(id); }
  // Writes a battle log, replacing an earlier one, then deletes the oldest the mod saved if there are more than
  // `limit`. The file appears under its name only once it is complete. False when it could not be written; the battle
  // is then given up on.
  bool               Save(uint64_t id, std::string_view text, uint64_t limit);
  BattleFilesSummary Summary() const;

private:
  void DeleteOldest(uint64_t limit);

  std::filesystem::path        path_;
  std::map<uint64_t, uint64_t> files_; // Saved by the mod: battle id to size.
  std::unordered_set<uint64_t> others_;
  uint64_t                     bytes_   = 0;
  bool                         failing_ = false;
  std::unordered_set<uint64_t> given_up_;
};

// The summary the Mod Settings page shows. The sync threads publish it whenever it changes. Any thread.
void               PublishBattleFiles(BattleFilesSummary summary);
BattleFilesSummary SavedBattleFiles();

// Estimates for the Mod Settings page, from the battle logs saved so far.
// The bytes `count` battle logs take, by a typical size until some are saved.
uint64_t EstimatedBytes(const BattleFilesSummary& saved, uint64_t count);
// The days of battles `count` battle logs hold at the player's pace; zero while less than a day of them is saved.
double EstimatedDays(const BattleFilesSummary& saved, uint64_t count);
} // namespace data_sync
