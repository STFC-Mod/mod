// [local_export] battlelogs: saves each battle's journal as a file, whether or not a sync target wants battle logs.
// The file holds the server's JournalResponse message as protobuf JSON, with the contents of the chests it names
// (docs/BATTLE_LOG_FORMAT.md). What sync uploads is made separately, in journal.cc, and is not changed by this.
//
// Files go to <folder>/<account>/battles/<battle id>.json (battle_files.h). The processing thread decides what to save
// and sees the chests; the battle-log thread downloads and writes.

#include "file.h"
#include "sync/battle_files.h"
#include "sync/journal.h"
#include "sync/proto_json.h"
#include "sync/sync.h"
#include "version.h"

#include <spdlog/spdlog.h>

#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>

namespace data_sync
{
namespace
{
  constexpr std::string_view kJournalResponse = "Digit.PrimeServer.Models.JournalResponse";
  constexpr std::string_view kInventoryItem   = "Digit.PrimeServer.Models.InventoryItem";
  // Chests remembered at most. A player has a few hundred unclaimed ones; past this, they are all forgotten.
  constexpr size_t kMaxChests = 20'000;

  struct Export {
    std::mutex mutex;
    // The player the session belongs to, known once the own profile has arrived.
    uint64_t    generation = 0;
    std::string account;
    // Listed when first needed and when the folder or the account changes.
    std::optional<BattleFolder> folder;
    // The unclaimed chests seen in the inventory this session, as InventoryItem messages, by the id a journal names
    // them with. The journal itself leaves their contents out.
    std::unordered_map<int64_t, std::string> chests;
    // The chests saved battles named before the inventory showed them, each with its battle.
    std::unordered_map<int64_t, uint64_t> awaited;
    bool                                  failure_reported = false, drift_reported = false;
  };
  // Leaked, like the threads that use it.
  auto& saved = *new Export;

  template <typename Value> void Remember(std::unordered_map<int64_t, Value>& known, int64_t id, Value value)
  {
    if (known.size() >= kMaxChests)
      known.clear();
    known.insert_or_assign(id, std::move(value));
  }

  // Forgets the last session's player and chests. Holds the lock.
  void Follow(uint64_t generation)
  {
    if (saved.generation == generation)
      return;
    saved.generation = generation;
    saved.account.clear();
    saved.chests.clear();
    saved.awaited.clear();
  }

  // The folder of this session's player, or null while battle logs are not saved or the player is not known. Holds the
  // lock.
  BattleFolder* FolderFor(uint64_t generation, const Config::LocalExport& options)
  {
    if (!options.battlelogs || saved.account.empty() || saved.generation != generation)
      return nullptr;
    // Without a folder of its own, or with a relative one, it is beside the settings file.
    const auto root = File::Path(kExportFolder).parent_path() / File::FromUtf8(options.folder);
    const auto path = (options.folder.empty() ? File::Path(kExportFolder) : root) / saved.account / "battles";
    if (!saved.folder || saved.folder->Path() != path) {
      saved.folder.emplace(path);
      saved.awaited.clear();
      PublishBattleFiles(saved.folder->Summary());
    }
    return &*saved.folder;
  }

  uint64_t LimitOf(const Config::LocalExport& options)
  { return static_cast<uint64_t>(options.battle_limit); }

  // Writes the document and tells Mod Settings. Holds the lock.
  void Write(BattleFolder& folder, uint64_t id, const json& document, const Config::LocalExport& options)
  {
    if (folder.Save(id, document.dump(-1, ' ', false, json::error_handler_t::replace), LimitOf(options)))
      saved.failure_reported = false;
    // A folder that cannot be written fails for every battle.
    else if (!std::exchange(saved.failure_reported, true))
      spdlog::warn("[Sync] could not save the log of battle {}; check the folder in [local_export]", id);
    PublishBattleFiles(folder.Summary());
  }

  // The journal in a /journals/get reply as the document to save, or nullopt with a reason.
  std::optional<json> Document(uint64_t id, std::string_view reply, std::string& error)
  {
    const auto message = JournalMessage(reply, &error);
    if (!message)
      return std::nullopt;
    ProtoJsonNotes notes;
    auto           journal = ProtoJson(kJournalResponse, *message, &error, &notes);
    if (!journal)
      return std::nullopt;
    const auto text = std::to_string(id);
    if (journal->value("id", "") != text) {
      error = "it is another battle's journal";
      return std::nullopt;
    }
    if ((!notes.unknown.empty() || !notes.skipped.empty()) && !std::exchange(saved.drift_reported, true))
      spdlog::warn("[Sync] saved battle logs lack fields the mod does not know ({}) or cannot read ({})",
                   notes.unknown.empty() ? "none" : notes.unknown, notes.skipped.empty() ? "none" : notes.skipped);

    auto chests = json::object();
    if (const auto drop = journal->find("chestDrop"); drop != journal->end()) {
      for (const auto& chest : drop->value("chestsGained", json::array())) {
        const auto ref_id = chest.value("commonParams", json::object()).value("refId", "0");
        const auto key    = std::stoll(ref_id);
        const auto known  = saved.chests.find(key);
        auto       item   = known == saved.chests.end() ? std::nullopt : ProtoJson(kInventoryItem, known->second);
        if (item)
          chests[ref_id] = std::move(*item);
        else
          Remember(saved.awaited, key, id);
      }
    }
    return json{{"schema_version", 4},
                {"journal_format", "pb-json-1"},
                {"mod_version", VER_FILE_VERSION_STR},
                {"source", "server_journal"},
                {"journal_id", text},
                {"journal", std::move(*journal)},
                {"inventory_chests", std::move(chests)}};
  }
} // namespace

void SetExportAccount(const Input& input)
{
  {
    std::scoped_lock lock(saved.mutex);
    Follow(input.generation);
    if (!saved.account.empty())
      return;
    saved.account = UrlFingerprint(input.user_id);
  }
  // The battles listed before the account was known were passed over.
  RequeueLastBattles(input);
}

std::vector<uint64_t> BattlesToSave(const std::vector<uint64_t>& ids, uint64_t generation)
{
  const auto       config = Config::Sync::Get();
  std::scoped_lock lock(saved.mutex);
  const auto*      folder = FolderFor(generation, config->local_export);
  return folder ? folder->Missing(ids, LimitOf(config->local_export)) : std::vector<uint64_t>{};
}

void SaveBattle(uint64_t id, uint64_t generation, std::string_view reply)
{
  const auto       config = Config::Sync::Get();
  std::scoped_lock lock(saved.mutex);
  auto*            folder = FolderFor(generation, config->local_export);
  if (!folder)
    return;
  std::string error;
  if (const auto document = Document(id, reply, error)) {
    Write(*folder, id, *document, config->local_export);
    return;
  }
  // The same reply would fail again.
  logging::Error("save", "battle log", "the journal of battle {} ({} bytes) is not saved: {}", id, reply.size(), error);
  folder->GiveUp(id);
}

void GiveUpSaving(uint64_t id)
{
  std::scoped_lock lock(saved.mutex);
  if (saved.folder)
    saved.folder->GiveUp(id);
}

void RememberChests(std::vector<InventoryChest> chests, uint64_t generation)
{
  const auto       config = Config::Sync::Get();
  std::scoped_lock lock(saved.mutex);
  Follow(generation);
  std::map<uint64_t, json> late;
  for (auto& chest : chests) {
    if (const auto battle = saved.awaited.find(chest.ref_id); battle != saved.awaited.end()) {
      if (auto item = ProtoJson(kInventoryItem, chest.message))
        late[battle->second][std::to_string(chest.ref_id)] = std::move(*item);
      saved.awaited.erase(battle);
    }
    Remember(saved.chests, chest.ref_id, std::move(chest.message));
  }

  // The inventory can arrive after its battle was saved.
  auto* folder = late.empty() ? nullptr : FolderFor(generation, config->local_export);
  for (const auto& [id, items] : late) {
    if (!folder || !folder->Contains(id))
      continue;
    std::ifstream file(folder->FileOf(id), std::ios::binary);
    auto          document = json::parse(file, nullptr, false);
    file.close();
    if (!document.is_object() || !document.contains("inventory_chests"))
      continue;
    document["inventory_chests"].update(items);
    Write(*folder, id, document, config->local_export);
  }
}
} // namespace data_sync
