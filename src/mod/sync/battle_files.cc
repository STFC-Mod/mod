// Owns the files of the battle log folder: listing them, writing one, deleting the oldest, and the summary shown in
// Mod Settings.

#include "sync/battle_files.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <fstream>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

namespace data_sync
{
namespace
{
  // A battle id is its time in milliseconds, shifted left by 23 bits.
  constexpr double kIdsPerDay = 86'400'000.0 * (1 << 23);
  // The average of several thousand battles of all kinds.
  constexpr uint64_t kTypicalBytes = 190'000;

  // The battle a file is of, or nullopt for any other file.
  std::optional<uint64_t> BattleOf(const std::filesystem::path& file)
  {
    // path::string() throws on Windows for names outside the ANSI code page.
    const auto       name = file.filename().u8string();
    std::string_view text(reinterpret_cast<const char*>(name.data()), name.size());
    if (!text.ends_with(".json"))
      return std::nullopt;
    text.remove_suffix(5);
    uint64_t   id   = 0;
    const auto read = std::from_chars(text.data(), text.data() + text.size(), id);
    return read.ec == std::errc{} && read.ptr == text.data() + text.size() ? std::optional(id) : std::nullopt;
  }

  std::unordered_set<uint64_t> ReadSavedList(const std::filesystem::path& file)
  {
    std::unordered_set<uint64_t> ids;
    std::ifstream                in(file);
    for (std::string line; std::getline(in, line);) {
      uint64_t id = 0;
      if (std::from_chars(line.data(), line.data() + line.size(), id).ec == std::errc{})
        ids.insert(id);
    }
    return ids;
  }

  struct Published {
    std::mutex         mutex;
    BattleFilesSummary summary;
  };
  Published& Latest()
  {
    static auto& latest = *new Published; // Leaked, like the sync threads that use it.
    return latest;
  }
} // namespace

BattleFolder::BattleFolder(std::filesystem::path path)
    : path_(std::move(path))
{
  const auto      saved = ReadSavedList(path_ / kSavedList);
  std::error_code error;
  for (std::filesystem::directory_iterator entry(path_, error), end; !error && entry != end; entry.increment(error)) {
    std::error_code ignored;
    const auto      id = BattleOf(entry->path());
    if (!id || !entry->is_regular_file(ignored))
      continue;
    const auto size = entry->file_size(ignored);
    if (ignored)
      continue;
    if (!saved.contains(*id)) {
      others_.insert(*id);
      continue;
    }
    files_.emplace(*id, size);
    bytes_ += size;
  }
}

std::filesystem::path BattleFolder::FileOf(uint64_t id) const
{ return path_ / std::format("{}.json", id); }

std::vector<uint64_t> BattleFolder::Missing(const std::vector<uint64_t>& ids, uint64_t limit) const
{
  std::vector<uint64_t> missing;
  for (const auto id : ids)
    if (!Contains(id) && !given_up_.contains(id))
      missing.push_back(id);
  if (limit == 0 || missing.empty())
    return missing;

  // The newest battles of both, as far as the limit reaches.
  auto newest = missing;
  for (auto file = files_.rbegin(); file != files_.rend() && newest.size() < missing.size() + limit; ++file)
    newest.push_back(file->first);
  std::ranges::sort(newest, std::greater{});
  const auto repeated = std::ranges::unique(newest);
  newest.erase(repeated.begin(), repeated.end());
  if (newest.size() > limit) {
    const auto oldest_kept = newest[limit - 1];
    std::erase_if(missing, [oldest_kept](uint64_t id) { return id < oldest_kept; });
  }
  return missing;
}

bool BattleFolder::Save(uint64_t id, std::string_view text, uint64_t limit)
{
  const auto      file      = FileOf(id);
  auto            temporary = file;
  std::error_code error;
  temporary += ".tmp";
  std::filesystem::create_directories(path_, error);
  {
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
    failing_ = !out;
  }
  if (!failing_) {
    std::filesystem::rename(temporary, file, error);
    failing_ = static_cast<bool>(error);
  }
  if (failing_) {
    std::filesystem::remove(temporary, error);
    GiveUp(id);
    return false;
  }
  // Should this fail, the file is never deleted after a restart, which is the safe way round.
  if (!files_.contains(id))
    std::ofstream(path_ / kSavedList, std::ios::app) << id << '\n';
  auto& size = files_[id];
  bytes_ += text.size() - size;
  size = text.size();
  DeleteOldest(limit);
  return true;
}

void BattleFolder::DeleteOldest(uint64_t limit)
{
  if (limit == 0 || files_.size() <= limit)
    return;
  auto excess = std::min<uint64_t>(files_.size() - limit, kDeletedPerBattle);
  for (auto file = files_.begin(); excess > 0; --excess) {
    std::error_code error;
    std::filesystem::remove(FileOf(file->first), error);
    // One that another program holds open stays listed, and is tried again after the next battle.
    if (error) {
      ++file;
      continue;
    }
    bytes_ -= file->second;
    file = files_.erase(file);
  }
}

BattleFilesSummary BattleFolder::Summary() const
{
  BattleFilesSummary summary{.folder = path_, .count = files_.size(), .bytes = bytes_, .failing = failing_};
  if (!files_.empty()) {
    summary.oldest = files_.begin()->first;
    summary.newest = files_.rbegin()->first;
  }
  return summary;
}

void PublishBattleFiles(BattleFilesSummary summary)
{
  auto&            latest = Latest();
  std::scoped_lock lock(latest.mutex);
  latest.summary = std::move(summary);
}

BattleFilesSummary SavedBattleFiles()
{
  auto&            latest = Latest();
  std::scoped_lock lock(latest.mutex);
  return latest.summary;
}

uint64_t EstimatedBytes(const BattleFilesSummary& saved, uint64_t count)
{
  // A handful of battles can all be of one unusual kind.
  constexpr uint64_t kEnough = 20;
  return count * (saved.count >= kEnough ? saved.bytes / saved.count : kTypicalBytes);
}

double EstimatedDays(const BattleFilesSummary& saved, uint64_t count)
{
  const double days = static_cast<double>(saved.newest - saved.oldest) / kIdsPerDay;
  return days >= 1.0 ? static_cast<double>(count) * days / static_cast<double>(saved.count) : 0.0;
}
} // namespace data_sync
