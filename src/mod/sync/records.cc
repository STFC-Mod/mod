// Game responses become canonical wire records, on the processing thread. Each processor parses one response kind
// and publishes its records; Delivery (state.cc) owns comparison, removal and initial-sync state.

#include "sync/sync.h"
#include "text.h"

#include <Digit.PrimePlatform.Content.pb.h>
#include <Digit.PrimePlatform.Models.pb.h>
#include <Digit.PrimeServer.Models.pb.h>
#include <google/protobuf/repeated_field.h>
#include <stfc.sync.pb.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <map>
#include <ranges>
#include <set>
#include <unordered_map>

NLOHMANN_JSON_NAMESPACE_BEGIN
template <typename T> struct adl_serializer<google::protobuf::RepeatedField<T>> {
  static void to_json(json& j, const google::protobuf::RepeatedField<T>& values)
  {
    j = json::array();
    for (const auto& value : values)
      j.push_back(value);
  }
};
NLOHMANN_JSON_NAMESPACE_END

namespace data_sync
{
namespace
{
  namespace pb      = Digit::PrimeServer::Models;
  namespace content = Digit::PrimePlatform::Content;

  // Build the complete response before publishing: a malformed payload never partially changes current state.
  template <typename Message, typename Build>
  void Read(const Input& input, Stream stream, Build build, Update mode = Update::kMerge)
  {
    const auto message = Parse<Message>(input, Message::default_instance().GetTypeName());
    if (!message)
      return;
    RecordSet records;
    build(*message, records);
    Publish(stream, std::move(records), input.generation, mode);
  }

  json Seconds(bool has, int64_t seconds)
  { return has ? json(seconds) : json(nullptr); }

  // 1234 not 1234.0, and 14.364 not 14.36400032043457.
  json ShortNumber(float value)
  {
    if (std::trunc(value) == value && std::abs(value) < 9.0e15f)
      return static_cast<int64_t>(value);
    char   buffer[32];
    double widened = value;
    if (const auto [end, ec] = std::to_chars(std::begin(buffer), std::end(buffer), value); ec == std::errc{}) {
      // Float from_chars needs macOS 26 in Apple's libc++; the JSON parser reads the shortest form back instead.
      if (auto parsed = json::parse(std::begin(buffer), end, nullptr, false); parsed.is_number())
        return parsed;
    }
    return widened;
  }

  json AwayAssignment(const pb::AwayAssignmentInstance& instance)
  {
    // Protobuf maps are unordered; both lists go out in key order.
    const auto& slots    = instance.officerids();
    auto        officers = json::array();
    for (const auto id : std::map(slots.begin(), slots.end()) | std::views::values)
      if (id)
        officers.push_back(id);
    auto traits = json::array();
    for (const auto& trait : instance.officertraits())
      traits.push_back({{"tid", trait.traitid()}, {"max_level", trait.maxlevel()}});
    const auto& scores   = instance.parameters().criticaltraitscores();
    auto        critical = json::array();
    for (const auto& [id, score] : std::map(scores.begin(), scores.end()))
      critical.push_back({{"tid", id}, {"score", score}});
    return {{"aid", instance.id()},
            {"template_id", instance.awayassignmenttemplateid()},
            {"state", instance.state()},
            {"officer_ids", officers},
            {"job_uuid", instance.jobuuid()},
            {"duration", instance.parameters().duration()},
            {"rarity", instance.rarity()},
            {"officer_traits", traits},
            {"critical_trait_scores", critical},
            {"success_chance", instance.parameters().successchance()},
            {"critical_success_chance", instance.parameters().criticalsuccesschance()},
            {"max_critical_success_chance", instance.maxcriticalsuccesschance()},
            {"key_stat", instance.keystat()},
            {"max_assignable_officers", instance.maxassignableofficerscount()},
            {"attack_weight", instance.attackweight()},
            {"defense_weight", instance.defenseweight()},
            {"health_weight", instance.healthweight()}};
  }
  void ProcessAwayAssignments(const Input& input)
  {
    Read<pb::AwayAssignmentUserListResponse>(
        input, Stream::kAway,
        [](const auto& response, auto& records) {
          for (const auto& instance : response.instances())
            records[instance.id()] = AwayAssignment(instance);
        },
        Update::kReplace);
  }
  void ProcessAwayAssignment(const Input& input)
  {
    Read<pb::AwayAssignmentInstance>(input, Stream::kAway, [](const auto& instance, auto& records) {
      records[instance.id()] = AwayAssignment(instance);
    });
  }
  void ProcessBattleHeaders(const Input& input)
  {
    const auto response = Parse<pb::BattleResultHeadersResponse>(input, "battle headers");
    if (!response)
      return;
    std::vector<uint64_t> ids;
    for (const auto& header : response->headers())
      ids.push_back(static_cast<uint64_t>(header.id()));
    QueueNewBattles(ids, input.generation);
  }
  void ProcessBuffs(const Input& input)
  {
    Read<pb::GlobalActiveBuffsResponse>(
        input, Stream::kBuffs,
        [](const auto& response, auto& records) {
          for (const auto& buff : response.globalactivebuffs()) {
            const auto& active     = buff.activebuff();
            records[buff.buffid()] = {{"bid", buff.buffid()},
                                      {"level", buff.level()},
                                      {"expiry_time", Seconds(active.has_expirytime(), active.expirytime().seconds())}};
          }
        },
        Update::kReplace);
  }
  void ProcessAllianceGameProperties(const Input& input)
  {
    Read<pb::AllianceGamePropertiesResponse>(input, Stream::kEmerald, [](const auto& response, auto& records) {
      const auto claimed = std::ranges::find_if(response.properties(), [](const pb::AllianceGameProperty& property) {
        return property.propertyname() == "claimed_loyalty_tiers";
      });
      if (claimed == response.properties().end())
        return;
      // The highest claimed tier. from_chars reads a tier's leading digits, so "5x" counts as 5 and "x" as none.
      int32_t level = -1;
      for (const auto& tier : claimed->valuelist()) {
        int32_t value = -1;
        std::from_chars(tier.data(), tier.data() + tier.size(), value);
        level = std::max(level, value);
      }
      records[nullptr] = {{"level", level}};
    });
  }
  void ProcessStarbaseModules(const Input& input)
  {
    Read<pb::StarbaseModulesResponse>(input, Stream::kBuildings, [](const auto& response, auto& records) {
      for (const auto& module : response.modulestates())
        records[module.id()] = {{"bid", module.id()}, {"level", module.level()}};
    });
  }
  // An empty list is not a complete Haven; upstream never sends one, and the first-sync flag waits for a real list.
  void PublishHaven(Stream stream, RecordSet records, uint64_t generation)
  {
    if (!records.empty())
      Publish(stream, std::move(records), generation, Update::kFull);
  }
  void ProcessHavenBase(const Input& input)
  {
    const auto response = Parse<pb::PlanetaryBase>(input, pb::PlanetaryBase::default_instance().GetTypeName());
    if (!response)
      return;
    RecordSet records;
    for (const auto& [piece, count] : response->pieces())
      records[piece] = {{"sid", piece}, {"count", count}};
    PublishHaven(Stream::kHavenPieces, std::move(records), input.generation);
  }
  void HavenBuildings(const pb::PlanetaryMapData& response, RecordSet& records)
  {
    for (const auto& [id, building] : response.buildings())
      records[id] = {{"sid", building.specid()},
                     {"id", id},
                     {"level", building.level()},
                     {"status", building.status()},
                     {"position", building.position()}};
  }
  void ProcessHavenMap(const Input& input)
  {
    const auto response = Parse<pb::PlanetaryMapData>(input, pb::PlanetaryMapData::default_instance().GetTypeName());
    if (!response)
      return;
    RecordSet records;
    HavenBuildings(*response, records);
    PublishHaven(Stream::kHaven, std::move(records), input.generation);
  }
  void ProcessHavenResponse(const Input& input)
  {
    const auto response = Parse<pb::PlanetaryMapResponse>(input, "Haven map");
    if (!response || (!response->owneruserid().empty() && response->owneruserid() != input.user_id))
      return;
    RecordSet records;
    HavenBuildings(response->mapdata(), records);
    PublishHaven(Stream::kHaven, std::move(records), input.generation);
  }
  void ProcessHavenProsperity(const Input& input)
  {
    Read<pb::PlanetaryMapProsperityResponse>(input, Stream::kHavenProsperity, [](const auto& response, auto& records) {
      records[nullptr] = {{"prosperity", response.prosperity()}};
    });
  }
  void ProcessInventory(const Input& input)
  {
    Read<pb::InventoryResponse>(
        input, Stream::kInventory,
        [](const auto& response, auto& records) {
          for (const auto& inventory : response.inventories() | std::views::values)
            for (const auto& item : inventory.items())
              if (item.has_commonparams()) {
                const auto id                           = item.commonparams().refid();
                records[json::array({item.type(), id})] = {
                    {"item_type", item.type()}, {"refid", id}, {"count", item.count()}};
              }
        },
        Update::kFull);
  }
  std::optional<json> Job(const pb::Job& job)
  {
    json record{{"job_type", job.type()},
                {"uuid", job.uuid()},
                {"start_time", job.starttime().seconds()},
                {"duration", job.duration()},
                {"reduction", job.reductioninseconds()}};
    switch (job.type()) {
      case pb::JOBTYPE_RESEARCH:
        record.update({{"rid", job.researchparams().projectid()}, {"level", job.researchparams().level()}});
        break;
      case pb::JOBTYPE_STARBASECONSTRUCTION:
        record.update({{"bid", job.starbaseconstructionparams().moduleid()},
                       {"level", job.starbaseconstructionparams().level()}});
        break;
      case pb::JOBTYPE_SHIPTIERUP:
        record.update({{"psid", job.tierupshipparams().shipid()}, {"tier", job.tierupshipparams().newtier()}});
        break;
      case pb::JOBTYPE_SHIPSCRAP:
        record.update({{"psid", job.scrapyardparams().shipid()},
                       {"hull_id", job.scrapyardparams().hullid()},
                       {"level", job.scrapyardparams().level()}});
        break;
      case pb::JOBTYPE_AWAYASSIGNMENT:
        record["aid"] = job.awayassignmentparams().awayassignmentinstanceid();
        break;
      // Part of fleet sync: jobs-only targets see nothing new. The repair changes the fleet's state later, so the
      // fleet is re-read then.
      case pb::JOBTYPE_REPAIRFLEET:
        if (!Config::Sync::Get()->options.fleets)
          return std::nullopt;
        RereadFleet(job.repairfleetparams().fleetid());
        record["fid"] = job.repairfleetparams().fleetid();
        break;
      default:
        return std::nullopt;
    }
    return record;
  }
  void ProcessJobs(const Input& input)
  {
    Read<pb::JobResponse>(
        input, Stream::kJobs,
        [](const auto& response, auto& records) {
          for (const auto& job : response.jobs())
            if (auto record = Job(job))
              records[job.uuid()] = std::move(*record);
        },
        Update::kReplace);
  }
  void ProcessActiveMissions(const Input& input)
  {
    // The whole list is one record, so each response replaces the last; an empty list still sends one entry with a
    // null mid so targets can clear theirs.
    Read<pb::ActiveMissionsResponse>(input, Stream::kActiveMissions, [](const auto& response, auto& records) {
      std::set<int64_t> ids;
      for (const auto& mission : response.activemissions())
        ids.insert(mission.id());
      auto missions = json::array();
      for (const auto id : ids)
        missions.push_back({{"mid", id}});
      if (missions.empty())
        missions.push_back({{"mid", nullptr}});
      records[nullptr] = std::move(missions);
    });
  }
  void ProcessCompletedMissions(const Input& input)
  {
    Read<pb::CompletedMissionsResponse>(input, Stream::kCompletedMissions, [](const auto& response, auto& records) {
      for (const auto id : response.completedmissions())
        records[id] = {{"mid", id}};
    });
  }
  // Requirement types: 3 {v: mission id}; 2 {m: module type, v: level}; 7 {min, max}; 8 {f: faction id, v: amount};
  // 0 and 1 {s: core stat, v}; 4 {h: hull type, v}; 5 {g: grade, v}; 6 {c: component, v}. An unset oneof is {t} only.
  json Requirement(const pb::MissionRequirement& requirement)
  {
    json out{{"t", static_cast<int>(requirement.type())}};
    switch (requirement.Params_case()) {
      case pb::MissionRequirement::kAllOfficersCoreStatTotalParams: {
        const auto& p = requirement.allofficerscorestattotalparams();
        out.update({{"s", static_cast<int>(p.type())}, {"v", p.value()}});
        break;
      }
      case pb::MissionRequirement::kAtLeastOneOfficerWithCoreStatParams: {
        const auto& p = requirement.atleastoneofficerwithcorestatparams();
        out.update({{"s", static_cast<int>(p.type())}, {"v", p.value()}});
        break;
      }
      case pb::MissionRequirement::kStarbaseModuleLevelParams: {
        const auto& p = requirement.starbasemodulelevelparams();
        out.update({{"m", p.type()}, {"v", p.value()}});
        break;
      }
      case pb::MissionRequirement::kPreviouslyCompletedMissionParams:
        out["v"] = requirement.previouslycompletedmissionparams().value();
        break;
      case pb::MissionRequirement::kHullTypeParams: {
        const auto& p = requirement.hulltypeparams();
        out.update({{"h", static_cast<int>(p.type())}, {"v", p.value()}});
        break;
      }
      case pb::MissionRequirement::kHullGradeParams: {
        const auto& p = requirement.hullgradeparams();
        out.update({{"g", p.grade()}, {"v", p.value()}});
        break;
      }
      case pb::MissionRequirement::kComponentValueParams: {
        const auto& p = requirement.componentvalueparams();
        out.update({{"c", p.type()}, {"v", ShortNumber(p.value())}});
        break;
      }
      case pb::MissionRequirement::kPlayerLevelRangeParams: {
        const auto& p = requirement.playerlevelrangeparams();
        out.update({{"min", p.minvalue()}, {"max", p.maxvalue()}});
        break;
      }
      case pb::MissionRequirement::kFactionStandingParams: {
        const auto& p = requirement.factionstandingparams();
        out.update({{"f", p.id()}, {"v", p.amount()}});
        break;
      }
      case pb::MissionRequirement::PARAMS_NOT_SET:
        break;
    }
    return out;
  }
  // One record per spec, empty lists too, so a target can tell "needs nothing" from "unseen". Specs are static game
  // data: the store sends a spec once, and again only when its list changes.
  void AddRequirements(const google::protobuf::RepeatedPtrField<pb::Mission>& specs, RecordSet& records)
  {
    for (const auto& spec : specs) {
      auto req = json::array();
      for (const auto& requirement : spec.acceptancerequirements())
        req.push_back(Requirement(requirement));
      records[spec.id()] = {{"mid", spec.id()}, {"req", std::move(req)}};
    }
  }
  void ProcessMissionSpecs(const Input& input)
  {
    Read<pb::MissionSpecsResponse>(input, Stream::kMissionRequirements, [](const auto& response, auto& records) {
      AddRequirements(response.missionspecs(), records);
    });
  }
  void ProcessNodeMissions(const Input& input)
  {
    Read<pb::NodeMissionsResponse>(input, Stream::kMissionRequirements, [](const auto& response, auto& records) {
      AddRequirements(response.missionspecs(), records);
    });
  }
  void ProcessOfficers(const Input& input)
  {
    Read<pb::OfficersResponse>(input, Stream::kOfficers, [](const auto& response, auto& records) {
      for (const auto& officer : response.officers())
        records[officer.id()] = {{"oid", officer.id()},
                                 {"rank", officer.rankindex()},
                                 {"level", officer.level()},
                                 {"shard_count", officer.shardcount()}};
    });
  }
  void ProcessResearch(const Input& input)
  {
    Read<pb::ResearchTreesState>(input, Stream::kResearch, [](const auto& response, auto& records) {
      for (const auto& [id, level] : response.researchprojectlevels())
        records[id] = {{"rid", id}, {"level", level}};
    });
  }
  void ProcessResources(const Input& input)
  {
    Read<pb::ResourcesResponse>(
        input, Stream::kResources,
        [](const auto& response, auto& records) {
          for (const auto& resource : response.resources())
            records[resource.id()] = {{"rid", resource.id()}, {"amount", resource.currentamount()}};
        },
        Update::kFull);
  }
  void ProcessResourcesDelta(const Input& input)
  {
    Read<pb::ResourcesDeltaResponse>(input, Stream::kResources, [](const auto& response, auto& records) {
      for (const auto& resource : response.resources())
        records[resource.id()] = {{"rid", resource.id()}, {"amount", resource.amount()}};
    });
  }
  void ProcessAllianceResources(const Input& input)
  {
    Read<pb::AllianceGetBankResourcesResponse>(
        input, Stream::kAllianceResources,
        [](const auto& response, auto& records) {
          for (const auto& item : response.items())
            if (item.has_commonparams()) {
              const auto id = item.commonparams().refid();
              records[id]   = {{"rid", id}, {"amount", item.count()}};
            }
        },
        Update::kFull);
  }
  void ProcessAllianceResourcesDelta(const Input& input)
  {
    Read<pb::AllianceResourcesDeltaResponse>(
        input, Stream::kAllianceResources, [](const auto& response, auto& records) {
          for (const auto& resource : response.resources())
            records[resource.id()] = {{"rid", resource.id()}, {"amount", resource.amount()}};
        });
  }

  // Both transports use these same parameter shapes. Realtime timestamps and fleet setup abbreviations are
  // converted at the JSON boundary below; the wire format never depends on which transport supplied a slot.
  json Slot(int64_t id, int32_t type, int64_t spec, json item, json params)
  {
    return {{"sid", id},
            {"slot_type", type},
            {"spec_id", spec},
            {"item_id", std::move(item)},
            {"params", std::move(params)}};
  }
  std::optional<json> Slot(const pb::EntitySlot& slot)
  {
    json params;
    switch (slot.slottype()) {
      case pb::SLOTTYPE_CONSUMABLE:
        if (slot.has_consumableslotparams()) {
          const auto& p         = slot.consumableslotparams();
          params["expiry_time"] = Seconds(p.has_expirytime(), p.expirytime().seconds());
        }
        break;
      case pb::SLOTTYPE_OFFICERPRESET:
        if (slot.has_officerpresetslotparams()) {
          const auto& p = slot.officerpresetslotparams();
          params        = {{"name", p.name()}, {"order", p.order()}, {"officer_ids", p.officerids()}};
        }
        break;
      case pb::SLOTTYPE_FLEETCOMMANDER:
        if (slot.has_fleetcommanderslotparams())
          params["order"] = slot.fleetcommanderslotparams().order();
        break;
      case pb::SLOTTYPE_SELECTABLESKILL:
        if (slot.has_selectableskillslotparams()) {
          const auto& p                 = slot.selectableskillslotparams();
          params["cooldown_expiration"] = Seconds(p.has_cooldownexpiration(), p.cooldownexpiration().seconds());
        }
        break;
      case pb::SLOTTYPE_FORBIDDENTECH:
        if (slot.has_forbiddentechslotparams()) {
          const auto& p = slot.forbiddentechslotparams();
          params        = {{"owner_id", p.ownerid()}, {"tier", p.tier()}, {"level", p.level()}};
        }
        break;
      case pb::SLOTTYPE_FLEETPRESET:
        if (slot.has_fleetpresetslotparams()) {
          const auto& p      = slot.fleetpresetslotparams();
          auto        setups = json::array();
          for (const auto& setup : p.setups())
            setups.push_back({{"drydock_id", setup.drydockid()},
                              {"ship_id", setup.shipids_size() ? json(setup.shipids(0)) : json(nullptr)},
                              {"officer_ids", setup.officerids()}});
          params = {{"name", p.name()}, {"order", p.order()}, {"setup", setups}};
        }
        break;
      default:
        return std::nullopt;
    }
    return Slot(slot.id(), slot.slottype(), slot.slotspecid(),
                slot.has_slotitemid() ? json(slot.slotitemid().value()) : json(nullptr), std::move(params));
  }
  void ProcessEntitySlots(const Input& input)
  {
    Read<pb::EntitySlots>(input, Stream::kSlots, [](const auto& response, auto& records) {
      for (const auto& slot : response.entityslots_())
        if (auto record = Slot(slot))
          records[slot.id()] = std::move(*record);
    });
  }
  void ProcessEntitySlotsData(const Input& input)
  {
    Read<pb::EntitySlotsData>(input, Stream::kSlots, [](const auto& response, auto& records) {
      for (const auto& entity : response.entityslots())
        for (const auto& slot : entity.slots())
          if (auto record = Slot(slot))
            records[slot.id()] = std::move(*record);
    });
  }
  void ProcessForbiddenTech(const Input& input)
  {
    Read<pb::ForbiddenTechsResponse>(input, Stream::kTech, [](const auto& response, auto& records) {
      for (const auto& tech : response.forbiddentechs())
        records[tech.id()] = {
            {"fid", tech.id()}, {"tier", tech.tier()}, {"level", tech.level()}, {"shard_count", tech.shardcount()}};
    });
  }
  void ProcessOfficerTraits(const Input& input)
  {
    Read<pb::OfficerTraitsResponse>(input, Stream::kTraits, [](const auto& response, auto& records) {
      for (const auto& [officer, traits] : response.activeofficertraits())
        for (const auto& trait : traits.activetraits() | std::views::values)
          records[json::array({officer, trait.traitid()})] = {
              {"oid", officer}, {"tid", trait.traitid()}, {"level", trait.level()}};
    });
  }
  json Ship(int64_t id, int64_t hull, int32_t tier, int32_t level, double progress, json components)
  {
    return {{"psid", id},
            {"hull_id", hull},
            {"tier", tier},
            {"level", level},
            {"level_percentage", progress},
            {"components", std::move(components)}};
  }
  void ProcessShips(const Input& input)
  {
    Read<pb::PlayerShipsResponse>(
        input, Stream::kShips,
        [](const auto& response, auto& records) {
          for (const auto& ship : response.ships() | std::views::values)
            records[ship.id()] =
                Ship(ship.id(), ship.hullid(), ship.tier(), ship.level(), ship.levelpercentage(), ship.components());
        },
        Update::kFull);
  }

  // The game's JSON response mixes categories, one section each.
  void ProcessJson(const Input& input)
  {
    const bool battle_logs = Config::Sync::Get()->options.battlelogs;
    const auto result      = json::parse(input.bytes, nullptr, false);
    if (!result.is_object()) {
      logging::Error("process", "JSON response", "the response does not parse");
      return;
    }
    // The sections this response can carry, besides battle headers.
    constexpr std::pair<std::string_view, Stream> kSections[] = {
        {"resources", Stream::kResources}, {"starbase_modules", Stream::kBuildings}, {"ships", Stream::kShips}};
    for (const auto& [name, section] : result.items()) {
      if (name == "battle_result_headers" && battle_logs) {
        std::vector<uint64_t> ids;
        for (const auto& header : section)
          if (header.is_object()) {
            const auto id = header.find("id");
            if (id != header.end() && id->is_number_unsigned())
              ids.push_back(id->get<uint64_t>());
          }
        QueueNewBattles(ids, input.generation);
        continue;
      }
      const auto known = std::ranges::find(kSections, name, &std::pair<std::string_view, Stream>::first);
      if (known == std::end(kSections))
        continue;
      const auto stream = known->second;
      RecordSet  records;
      for (const auto& [key, record] : section.items()) {
        try {
          if (stream == Stream::kResources) {
            const auto id = std::stoll(key);
            records[id]   = {{"rid", id}, {"amount", record.at("current_amount").get<int64_t>()}};
          } else if (stream == Stream::kBuildings) {
            const auto id = record.at("id").get<int64_t>();
            records[id]   = {{"bid", id}, {"level", record.at("level").get<int32_t>()}};
          } else {
            const auto id = record.at("id").get<int64_t>();
            records[id]   = Ship(id, record.at("hull_id").get<int64_t>(), record.at("tier").get<int32_t>(),
                                 record.at("level").get<int32_t>(), record.at("level_percentage").get<double>(),
                                 record.at("components").get<std::vector<int64_t>>());
          }
        } catch (const std::exception& e) {
          logging::Error("process", name, "skipping malformed record {}: {}", key, e.what());
        }
      }
      // Skipped records are logged above; the rest still count as the full list.
      Publish(stream, std::move(records), input.generation, Update::kFull);
    }
  }

  const char* DeployedStateName(pb::DeployedFleetState state)
  {
    switch (state) {
      case pb::DEPLOYEDFLEETSTATE_IDLE:
        return "Idle";
      case pb::DEPLOYEDFLEETSTATE_MOVING:
        return "Moving";
      case pb::DEPLOYEDFLEETSTATE_WARPING:
        return "Warping";
      case pb::DEPLOYEDFLEETSTATE_BATTLING:
        return "Battling";
      case pb::DEPLOYEDFLEETSTATE_RECALL:
        return "Recall";
      // Docked at a mining node, not the station.
      case pb::DEPLOYEDFLEETSTATE_DOCKED:
        return "OnNode";
      case pb::DEPLOYEDFLEETSTATE_PREBATTLE:
        return "PreBattle";
      default:
        return "Unknown";
    }
  }

  using StatMap = google::protobuf::Map<int32_t, float>;

  std::optional<float> Stat(const StatMap& stats, pb::ClientModifierType key)
  {
    if (const auto it = stats.find(key); it != stats.end())
      return it->second;
    return std::nullopt;
  }

  // Missing stats are left out instead of sent as 0.
  void PutStat(json& record, const char* name, const StatMap& stats, pb::ClientModifierType key)
  {
    if (const auto value = Stat(stats, key); value && std::isfinite(*value))
      record[name] = ShortNumber(*value);
  }

  // Summed over the fleet's ships: shipStats has the maximum, shipAttributes the damage taken.
  void PutPoints(json& record, const char* current_name, const char* max_name, const pb::DeployedFleet& fleet,
                 pb::ClientModifierType max_key, pb::ClientModifierType damage_key)
  {
    double total_max    = 0;
    double total_damage = 0;
    bool   found        = false;
    for (const auto& [ship_id, stats] : fleet.shipstats()) {
      const auto max = Stat(stats.shipattributes_(), max_key);
      if (!max)
        continue;
      found = true;
      total_max += *max;
      if (const auto it = fleet.shipattributes().find(ship_id); it != fleet.shipattributes().end())
        total_damage += Stat(it->second.shipattributes_(), damage_key).value_or(0.0f);
    }
    if (found) {
      record[current_name] = std::llround(std::max(0.0, total_max - total_damage));
      record[max_name]     = std::llround(total_max);
    }
  }

  // The server's view of the player's deployed fleets. It resends every fleet on each update; delivery sends only
  // fleets that changed, and a fleet that left (docked, destroyed) is dropped so it is sent again when it is back.
  void ProcessDeployedFleets(const Input& input)
  {
    // Each changed or departed fleet is re-read on the game thread, which fills in some values from this data. The
    // last record per fleet, for this session only, tells which ones those are. Leaked, like the processing thread
    // that uses it.
    static uint64_t seen_generation = 0;
    static auto&    seen            = *new std::unordered_map<int64_t, size_t>;
    if (seen_generation != input.generation) {
      seen_generation = input.generation;
      seen.clear();
    }
    const int64_t now =
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    Read<pb::MyDeployedFleetsResponse>(
        input, Stream::kDeployedFleets,
        [&](const auto& response, auto& records) {
          for (const auto& [fleet_id, fleet] : response.fleets()) {
            json record{{"fid", fleet_id},
                        {"src", "server"},
                        {"server_state", static_cast<int>(fleet.state())},
                        {"server_state_name", DeployedStateName(fleet.state())},
                        {"node_id", fleet.nodeid()}};
            // Widened through uint32 like the client records.
            if (fleet.hullids_size() > 0)
              record["hull_id"] = static_cast<int64_t>(static_cast<uint32_t>(fleet.hullids(0)));
            if (fleet.has_nodeaddress())
              record["system_id"] = fleet.nodeaddress().system();
            PutPoints(record, "hull_hp", "hull_max", fleet, pb::CLIENTMODIFIERTYPE_MODHULLHPMAX,
                      pb::CLIENTMODIFIERTYPE_SHIPHULLDAMAGE);
            PutPoints(record, "shield_hp", "shield_max", fleet, pb::CLIENTMODIFIERTYPE_MODSHIELDHPMAX,
                      pb::CLIENTMODIFIERTYPE_SHIPSHIELDDAMAGE);
            PutStat(record, "cargo_cap", fleet.stats(), pb::CLIENTMODIFIERTYPE_MODCARGOCAPACITY);
            PutStat(record, "warp_range", fleet.stats(), pb::CLIENTMODIFIERTYPE_MODWARPDISTANCE);
            PutStat(record, "strength", fleet.attributes(), pb::CLIENTMODIFIERTYPE_FLEETSTRENGTH);
            // A count only, no other players' ids.
            record["pursued_by"] = fleet.pursuedbynum();

            if (auto& last = seen[fleet_id]; last != std::hash<json>{}(record)) {
              last = std::hash<json>{}(record);
              RereadFleet(fleet_id);
            }
            record["t"]       = now;
            records[fleet_id] = std::move(record);
          }
          std::erase_if(seen, [&](const auto& entry) {
            if (response.fleets().contains(entry.first))
              return false;
            RereadFleet(entry.first);
            return true;
          });
        },
        Update::kReplace);
  }

  // The territory processors, defined below with the own alliance they filter by.
  void ProcessTerritoryStaticData(const Input& input);
  void ProcessTerritoryAllianceSlots(const Input& input);
  void ProcessAllTerritoryTakeovers(const Input& input);
  void ProcessTerritoryTakeover(const Input& input);

  // The alliance member processors, defined below for the same reason.
  void ProcessAllianceMembers(const Input& input);
  void ProcessAllianceRankChange(const Input& input);
  void ProcessAllianceRanks(const Input& input);
  void ProcessMemberActivity(const Input& input);
  void ProcessMemberContributions(const Input& input);

  // The processor for each response kind.
  struct Route {
    EntityGroup::Kind type;
    Processor         process;
    // Battle log routes only run while a target wants battle logs.
    bool battle_logs = false;
  };
  constexpr Route kRoutes[] = {
      {EntityGroup::Kind::AwayAssignmentsList, ProcessAwayAssignments},
      {EntityGroup::Kind::AwayAssignmentsInstance, ProcessAwayAssignment},
      {EntityGroup::Kind::BattleResultHeaders, ProcessBattleHeaders, true},
      {EntityGroup::Kind::UserProfiles, CachePlayerNames, true},
      {EntityGroup::Kind::AllianceProfiles, CacheAllianceNames, true},
      {EntityGroup::Kind::AllianceDetails, ProcessAllianceLeague},
      {EntityGroup::Kind::AllianceMembers, ProcessAllianceMembers},
      {EntityGroup::Kind::AllianceRankChange, ProcessAllianceRankChange},
      {EntityGroup::Kind::AllianceRankSpecs, ProcessAllianceRanks},
      {EntityGroup::Kind::AllianceMemberActivity, ProcessMemberActivity},
      {EntityGroup::Kind::AllianceContributions, ProcessMemberContributions},
      {EntityGroup::Kind::GlobalActiveBuffs, ProcessBuffs},
      {EntityGroup::Kind::TerritoryStaticData, ProcessTerritoryStaticData},
      {EntityGroup::Kind::TerritoryAllianceSlots, ProcessTerritoryAllianceSlots},
      {EntityGroup::Kind::TerritoryAllTakeovers, ProcessAllTerritoryTakeovers},
      {EntityGroup::Kind::TerritoryTakeover, ProcessTerritoryTakeover},
      {EntityGroup::Kind::AllianceGetGameProperties, ProcessAllianceGameProperties},
      {EntityGroup::Kind::StarbaseModules, ProcessStarbaseModules},
      {EntityGroup::Kind::MyDeployedFleets, ProcessDeployedFleets},
      {EntityGroup::Kind::PlanetaryBaseData, ProcessHavenBase},
      {EntityGroup::Kind::PlanetaryMapData, ProcessHavenMap},
      {EntityGroup::Kind::PlanetaryMapResponse, ProcessHavenResponse},
      {EntityGroup::Kind::PlanetaryMapProsperity, ProcessHavenProsperity},
      {EntityGroup::Kind::PlayerInventories, ProcessInventory},
      {EntityGroup::Kind::Jobs, ProcessJobs},
      {EntityGroup::Kind::ActiveMissions, ProcessActiveMissions},
      {EntityGroup::Kind::CompletedMissions, ProcessCompletedMissions},
      {EntityGroup::Kind::MissionSpecs, ProcessMissionSpecs},
      {EntityGroup::Kind::NodeMissions, ProcessNodeMissions},
      {EntityGroup::Kind::Officers, ProcessOfficers},
      {EntityGroup::Kind::ResearchTreesState, ProcessResearch},
      {EntityGroup::Kind::Resources, ProcessResources},
      {EntityGroup::Kind::ResourcesDelta, ProcessResourcesDelta},
      {EntityGroup::Kind::AllianceGetBankResources, ProcessAllianceResources},
      {EntityGroup::Kind::ResourcesDeltaAlliance, ProcessAllianceResourcesDelta},
      {EntityGroup::Kind::Ships, ProcessShips},
      {EntityGroup::Kind::EntitySlots, ProcessEntitySlots},
      {EntityGroup::Kind::EntitySlotsData, ProcessEntitySlotsData},
      {EntityGroup::Kind::ForbiddenTechs, ProcessForbiddenTech},
      {EntityGroup::Kind::ActiveOfficerTraits, ProcessOfficerTraits},
      {EntityGroup::Kind::Json, ProcessJson},
  };

  // Store offer prices are in Resource.amount; amountUlong is the fallback.
  int64_t OfferAmount(const content::Resource& resource)
  { return static_cast<int64_t>(resource.amount() != 0 ? resource.amount() : resource.amountulong()); }

  // Platform ids are strings; numeric ones go out as numbers, like the rest of the sync data.
  json OfferId(const std::string& id)
  {
    int64_t     value    = 0;
    const auto* end      = id.data() + id.size();
    const auto [ptr, ec] = std::from_chars(id.data(), end, value);
    return !id.empty() && ec == std::errc{} && ptr == end ? json(value) : json(id);
  }

  // The consumable a bundle sells. Faction store offers are favor levels, sold as consumables.
  const content::ContentItem* OfferConsumable(const content::BundleContent& bundle)
  {
    for (const auto* list : {&bundle.static_(), &bundle.showcase(), &bundle.gifts()})
      for (const auto& item : list->items())
        if (item.type() == "consumable")
          return &item;
    return nullptr;
  }

  // The categories the store bundle stream carries, as the game names them.
  constexpr std::array<std::string_view, 3> kBundleCategories{"refining_materials", "refining_ship_parts",
                                                              "alliance_games"};

  json BundleItems(const content::ContentItemList& list)
  {
    auto items = json::array();
    for (const auto& item : list.items())
      items.push_back({{"id", OfferId(item.id())}, {"kind", item.type()}, {"qty", item.quantity()}});
    return items;
  }

  // Epoch seconds, or null when the game sends no time or 0.
  json BundleTime(bool has, int64_t seconds)
  { return has && seconds > 0 ? json(seconds) : json(nullptr); }

  json StoreBundle(const content::Bundle& bundle)
  {
    auto cost = json::array();
    for (const auto& entry : bundle.cost()) {
      auto resources = json::array();
      for (const auto& resource : entry.cost_())
        resources.push_back({{"rid", OfferId(resource.id())}, {"amount", OfferAmount(resource)}});
      cost.push_back({{"qty", entry.quantity()}, {"res", std::move(resources)}});
    }
    auto requirements = json::array();
    for (const auto& resource : bundle.requirements())
      requirements.push_back(
          {{"type", resource.type()}, {"id", OfferId(resource.id())}, {"amount", OfferAmount(resource)}});
    auto dynamic = json::array();
    for (const auto& list : bundle.content().dynamic())
      dynamic.push_back(BundleItems(list));
    const auto& details = bundle.offerdetails();
    const auto  from    = BundleTime(details.has_validfromtimestamp(), details.validfromtimestamp().seconds());
    const auto  until   = BundleTime(details.has_validuntiltimestamp(), details.validuntiltimestamp().seconds());
    return {{"bid", bundle.bundleid()},
            {"sort", bundle.sortorder()},
            {"cost", std::move(cost)},
            {"req", std::move(requirements)},
            {"dynamic", std::move(dynamic)},
            {"static", BundleItems(bundle.content().static_())},
            {"uses_left", details.validcount()},
            {"same_left", details.sameremainingcount()},
            {"valid_from", from},
            {"valid_until", until},
            {"cooldown", details.cooldownconfigured()}};
  }
  // The alliance the own profile record listed in this session, kept for ProcessAllianceLeague. Both processors run
  // on the processing thread, in response order.
  struct OwnAlliance {
    uint64_t generation = 0;
    int64_t  id         = 0;
  } own_alliance;

  // The own alliance's members in this session: player id -> rank id. Empty until the game sent the list.
  struct AllianceRoster {
    uint64_t                       generation = 0;
    std::map<std::string, int64_t> ranks;
  } roster;

  // What the profiles of this session call the players. The member list has no names, and the game loads the profiles
  // for its own member screen before or after it. Only the names of the own alliance's members are ever sent.
  struct ProfileNames {
    uint64_t                           generation = 0;
    std::map<std::string, std::string> names;
  } profile_names;

  // What this session's responses said about players, by player id: the fields of a member in the activity record. The
  // responses can be about others too, so only what concerns the own alliance's members leaves here.
  struct MemberFacts {
    uint64_t                    generation = 0;
    std::map<std::string, json> players;
    // When each kind was last read, for a target to tell "nothing new" from "not asked".
    json read = json::object();
  } member_facts;

  int64_t UnixSeconds()
  {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
  }

  MemberFacts& FactsOf(uint64_t generation)
  {
    if (member_facts.generation != generation)
      member_facts = {.generation = generation};
    return member_facts;
  }

  // Waits, like the roster, until the own alliance and its members are known.
  void PublishMemberActivity(uint64_t generation)
  {
    const auto& facts = FactsOf(generation);
    if (roster.generation != generation || own_alliance.generation != generation || own_alliance.id <= 0
        || facts.read.empty())
      return;
    auto members = json::array();
    for (const auto& [player, rank] : roster.ranks)
      if (const auto known = facts.players.find(player); known != facts.players.end()) {
        auto member   = known->second;
        member["uid"] = player;
        members.push_back(std::move(member));
      }
    if (members.empty())
      return;
    RecordSet records;
    records["alliance_activity"] = {
        {"alliance_id", own_alliance.id}, {"read", facts.read}, {"members", std::move(members)}};
    Publish(Stream::kAllianceActivity, std::move(records), generation);
  }

  // One number for each player of the response, under `field`. The number is sent as it came.
  void ReadMemberNumbers(const google::protobuf::Map<std::string, int64_t>& numbers, const char* field,
                         const Input& input)
  {
    // As with the member list: only the own alliance's response contains the player.
    if (input.user_id.empty() || !numbers.contains(input.user_id))
      return;
    auto& facts = FactsOf(input.generation);
    for (const auto& [player, number] : numbers)
      facts.players[player][field] = number;
    facts.read[field] = UnixSeconds();
    PublishMemberActivity(input.generation);
  }

  void ProcessMemberActivity(const Input& input)
  {
    if (const auto parsed = Parse<pb::AllianceMembersActivityResponse>(input, "alliance member activity"))
      ReadMemberNumbers(parsed->membersactivity(), "activity", input);
  }

  void ProcessMemberContributions(const Input& input)
  {
    if (const auto parsed = Parse<pb::AllianceMembersContributionResponse>(input, "alliance contributions"))
      ReadMemberNumbers(parsed->memberscontribution(), "contribution", input);
  }

  // Sent as one record, so that a target can tell who left. Waits until the own alliance is known.
  void PublishRoster(uint64_t generation)
  {
    if (roster.generation != generation || roster.ranks.empty() || own_alliance.generation != generation
        || own_alliance.id <= 0)
      return;
    auto members = json::array();
    for (const auto& [player, rank] : roster.ranks) {
      const auto name = profile_names.names.find(player);
      const bool known = profile_names.generation == generation && name != profile_names.names.end();
      members.push_back({{"uid", player}, {"rank", rank}, {"name", known ? json(name->second) : json(nullptr)}});
    }
    RecordSet records;
    records["alliance_roster"] = {{"alliance_id", own_alliance.id}, {"members", std::move(members)}};
    Publish(Stream::kAllianceRoster, std::move(records), generation);
  }

  // The response names no alliance and the game also loads the members of alliances the player looks at. Only the own
  // alliance's list contains the player.
  void ProcessAllianceMembers(const Input& input)
  {
    const auto parsed = Parse<pb::AllianceMembersResponse>(input, "alliance members");
    if (!parsed || input.user_id.empty() || !parsed->members().contains(input.user_id))
      return;
    roster = {.generation = input.generation};
    for (const auto& [player, member] : parsed->members())
      roster.ranks[player] = member.rank();
    PublishRoster(input.generation);
    PublishMemberActivity(input.generation);
  }

  // One member's promotion or demotion. Without the list there is nothing to correct: it comes with the new rank.
  void ProcessAllianceRankChange(const Input& input)
  {
    const auto parsed = Parse<pb::AllianceRankChangeResponse>(input, "alliance rank change");
    if (!parsed || roster.generation != input.generation || own_alliance.generation != input.generation
        || parsed->allianceid() != own_alliance.id || parsed->newrankid() == 0)
      return;
    const auto member = roster.ranks.find(parsed->memberuserid());
    if (member == roster.ranks.end())
      return;
    member->second = parsed->newrankid();
    PublishRoster(input.generation);
  }

  // The ranks every alliance has: their order, permission bits and the localization id of their name.
  void ProcessAllianceRanks(const Input& input)
  {
    const auto parsed = Parse<pb::StaticSyncAllianceRankSpecsResponse>(input, "alliance ranks");
    if (!parsed)
      return;
    RecordSet records;
    for (const auto& [id, rank] : parsed->alliancerankspecs())
      records[id] = {{"id", id},
                     {"level", rank.ranklevel()},
                     {"sort", rank.sortingindex()},
                     {"permissions", rank.permissions()},
                     {"loca_id", rank.idrefs().locaid()}};
    Publish(Stream::kAllianceRanks, std::move(records), input.generation);
  }

  // What this session's territory responses said, kept because the own alliance's territories are assembled from
  // several of them and they arrive in any order. Static data and takeover windows cover every territory; only the
  // own alliance's are ever published, and nothing else about the other territories is kept: no owner, no score.
  struct TerritoryCache {
    uint64_t generation = 0;
    // Territory id -> {node_ids, tier, takeover_periods}, from the static data.
    std::map<int64_t, json> specs;
    bool                    has_specs = false;
    // The territory slots of one alliance: territory id -> slot state.
    int64_t                slots_alliance = 0;
    std::map<int64_t, int> slots;
    bool                   has_slots = false;
    // Territory id -> the last takeover window the game reported, as epoch seconds {start, end}.
    std::map<int64_t, std::pair<int64_t, int64_t>> windows;
    // The last own alliance the profile listed in this session, 0 until it listed one.
    int64_t alliance_seen = 0;
  } territory_cache;

  TerritoryCache& Territories(uint64_t generation)
  {
    if (territory_cache.generation != generation) {
      territory_cache            = {};
      territory_cache.generation = generation;
    }
    return territory_cache;
  }

  // One record per territory the own alliance holds or is taking over, replacing the previous set: a territory that
  // is no longer in it is reported as lost. Nothing is sent until the own alliance is known, its slots have arrived
  // for that alliance and the static data has been read.
  void PublishTerritories(uint64_t generation)
  {
    const auto& cache = Territories(generation);
    if (own_alliance.generation != generation || own_alliance.id <= 0 || !cache.has_specs || !cache.has_slots
        || cache.slots_alliance != own_alliance.id)
      return;
    RecordSet records;
    for (const auto& [id, state] : cache.slots) {
      const auto spec = cache.specs.find(id);
      if (spec == cache.specs.end()) {
        logging::Debug("process", "territory", "not sent: the static data does not list the territory");
        continue;
      }
      // A state this version does not know goes out as its number, so a new one is not lost.
      const json name   = state == pb::AllianceAssignedTerritorySlot::TERRITORYSLOTSTATE_OWNED      ? json("owned")
                          : state == pb::AllianceAssignedTerritorySlot::TERRITORYSLOTSTATE_TAKEOVER ? json("takeover")
                                                                                                    : json(state);
      auto       record = spec->second;
      record["territory_id"]  = id;
      record["state"]         = name;
      const auto window       = cache.windows.find(id);
      record["last_takeover"] = window == cache.windows.end()
                                    ? json(nullptr)
                                    : json{{"start", window->second.first}, {"end", window->second.second}};
      records[id]             = std::move(record);
    }
    Publish(Stream::kTerritories, std::move(records), generation, Update::kReplace);
  }

  // The territory the response is about, from the static data: the nodes (systems) it covers, its tier and its
  // weekly takeover windows (weekday 0 is Sunday, the start hour is UTC).
  void ProcessTerritoryStaticData(const Input& input)
  {
    const auto response = Parse<pb::TerritoriesStaticDataResponse>(input, "territory static data");
    if (!response)
      return;
    auto& cache = Territories(input.generation);
    for (const auto& [key, territory] : response->territories()) {
      auto periods = json::array();
      for (const auto& period : territory.takeoverperiods())
        periods.push_back({{"weekday", period.weekday()},
                           {"start_hour_utc", period.starthour()},
                           {"duration_min", period.duration()},
                           {"type", period.type()}});
      // Merged, not replaced: a response that lists fewer territories must not make held ones unknown.
      cache.specs[territory.territoryid() ? territory.territoryid() : key] = {
          {"node_ids", territory.nodeids()}, {"tier", territory.tier()}, {"takeover_periods", std::move(periods)}};
    }
    cache.has_specs = true;
    PublishTerritories(input.generation);
  }

  // The territories one alliance holds or is taking over. Only the own alliance's slots are used.
  void ProcessTerritoryAllianceSlots(const Input& input)
  {
    const auto response = Parse<pb::AllianceTerritorySlotsResponse>(input, "territory alliance slots");
    if (!response || !response->has_allianceterritoryslots())
      return;
    const auto& slots = response->allianceterritoryslots();
    // Once the own alliance is known another alliance's slots are not even cached.
    if (own_alliance.generation == input.generation && own_alliance.id > 0 && slots.allianceid() != own_alliance.id)
      return;
    auto& cache          = Territories(input.generation);
    cache.slots_alliance = slots.allianceid();
    cache.slots.clear();
    for (const auto& [key, slot] : slots.assignedslots())
      cache.slots[slot.territoryid()] = static_cast<int>(slot.state());
    cache.has_slots = true;
    PublishTerritories(input.generation);
  }

  // The own profile listed `id` as the own alliance. Leaving the alliance or joining another one ends the old set: the
  // cached slots go and an empty set replaces the records, so each held territory is reported as lost. Only a change
  // from an alliance this session has seen counts, so a profile that lists none (or one not yet filled in) at login
  // removes nothing; the new alliance's own slots, if already read, are kept.
  void OwnAllianceListed(uint64_t generation, int64_t id)
  {
    auto&         cache  = Territories(generation);
    const int64_t before = std::exchange(cache.alliance_seen, std::max<int64_t>(id, 0));
    if (before == 0 || before == cache.alliance_seen || cache.slots_alliance == cache.alliance_seen)
      return;
    cache.slots.clear();
    cache.has_slots = false;
    Publish(Stream::kTerritories, {}, generation, Update::kReplace);
  }

  // Remembers a takeover window of any territory; its scores are never read. False when it changed nothing.
  bool RememberTakeover(TerritoryCache& cache, const pb::TerritoryTakeover& takeover)
  {
    if (takeover.territoryid() == 0 || !takeover.has_starttime() || !takeover.has_endtime()
        || takeover.starttime().seconds() <= 0 || takeover.endtime().seconds() <= 0)
      return false;
    const std::pair window{takeover.starttime().seconds(), takeover.endtime().seconds()};
    auto&           known = cache.windows[takeover.territoryid()];
    if (known == window)
      return false;
    known = window;
    return true;
  }

  // Every territory's takeover, on the map screen.
  void ProcessAllTerritoryTakeovers(const Input& input)
  {
    const auto response = Parse<pb::AllTerritoryTakeoversResponse>(input, "territory takeovers");
    if (!response)
      return;
    auto& cache   = Territories(input.generation);
    bool  changed = false;
    for (const auto& [key, takeover] : response->territorytakeovers())
      changed |= RememberTakeover(cache, takeover);
    if (changed)
      PublishTerritories(input.generation);
  }

  // One territory's takeover, for a territory screen.
  void ProcessTerritoryTakeover(const Input& input)
  {
    const auto response = Parse<pb::TerritoryTakeoverResponse>(input, "territory takeover");
    if (response && response->has_territorytakeover()
        && RememberTakeover(Territories(input.generation), response->territorytakeover()))
      PublishTerritories(input.generation);
  }
} // namespace

// A realtime slot update: the same record as the protobuf EntitySlot, from the realtime channel's JSON. The cases
// follow Slot above; this channel abbreviates fleet setups and sends times as UTC timestamps.
void ProcessRealtimeSlot(const Input& input)
{
  try {
    const auto                                data     = json::parse(input.bytes);
    const int32_t                             type     = data.at("slot_type").get<int32_t>();
    constexpr std::pair<int32_t, const char*> fields[] = {
        {pb::SLOTTYPE_CONSUMABLE, "consumable_slot_params"},
        {pb::SLOTTYPE_OFFICERPRESET, "officer_preset_slot_params"},
        {pb::SLOTTYPE_FLEETCOMMANDER, "fleet_commander_slot_params"},
        {pb::SLOTTYPE_SELECTABLESKILL, "selectable_skill_slot_params"},
        {pb::SLOTTYPE_FORBIDDENTECH, "forbidden_tech_slot_params"},
        {pb::SLOTTYPE_FLEETPRESET, "fleet_preset_slot_params"}};
    const auto field = std::ranges::find(fields, type, &std::pair<int32_t, const char*>::first);
    if (field == std::end(fields))
      return;
    json params = data.value(field->second, json());
    if (!params.is_null()) {
      if (type == pb::SLOTTYPE_CONSUMABLE || type == pb::SLOTTYPE_SELECTABLESKILL) {
        const char* key       = type == pb::SLOTTYPE_CONSUMABLE ? "expiry_time" : "cooldown_expiration";
        const auto  timestamp = params.value(key, json());
        const auto  seconds =
            timestamp.is_string() ? ParseUtcTimestamp(timestamp.get_ref<const std::string&>()) : std::nullopt;
        params = {{key, seconds ? json(*seconds) : json(nullptr)}};
      } else if (type == pb::SLOTTYPE_FLEETPRESET) {
        auto setups = json::array();
        for (const auto& setup : params.at("setups")) {
          const auto ships = setup.at("s").get<std::vector<int64_t>>();
          setups.push_back({{"drydock_id", setup.at("d").get<int64_t>()},
                            {"ship_id", ships.empty() ? json(nullptr) : json(ships.at(0))},
                            {"officer_ids", setup.at("o").get<std::vector<int64_t>>()}});
        }
        params = {{"name", params.at("name").get<std::string>()},
                  {"order", params.at("order").get<int32_t>()},
                  {"setup", setups}};
      } else if (type == pb::SLOTTYPE_FLEETCOMMANDER)
        params = {{"order", params.at("order").get<int32_t>()}};
      else if (type == pb::SLOTTYPE_OFFICERPRESET)
        params = {{"name", params.at("name").get<std::string>()},
                  {"order", params.at("order").get<int32_t>()},
                  {"officer_ids", params.at("officer_ids").get<std::vector<int64_t>>()}};
      else
        params = {{"owner_id", params.at("owner_id").get<int64_t>()},
                  {"tier", params.at("tier").get<int32_t>()},
                  {"level", params.at("level").get<int32_t>()}};
    }
    const auto id     = data.at("slot_id").get<int64_t>();
    const auto item   = data.value("slot_item_id", json());
    auto       record = Slot(id, type, data.at("slot_spec_id").get<int64_t>(),
                             item.is_null() ? json(nullptr) : json(item.get<int64_t>()), std::move(params));
    Publish(Stream::kSlots, {{id, std::move(record)}}, input.generation);
  } catch (const json::exception& e) {
    logging::Error("process", "realtime slot", "the payload does not parse: {}", e.what());
  }
}

// A store offers group carries whole store categories. The faction store's consumable offers are one record, which
// targets receive again whenever it changes.
void ProcessStoreOffers(const Input& input)
{
  const auto parsed = Parse<content::Bundles>(input, "store offers");
  if (!parsed)
    return;
  const auto& response = *parsed;

  constexpr std::string_view kCategory = "factions";
  struct Offer {
    const content::Bundle*      bundle;
    const content::ContentItem* consumable;
  };
  std::vector<Offer> found;
  bool               has_category = false;
  for (const auto& bundle : response.bundles_()) {
    if (bundle.category() != kCategory)
      continue;
    has_category = true;
    if (const auto* consumable = OfferConsumable(bundle.content()))
      found.push_back({&bundle, consumable});
  }
  // A group without the faction store says nothing about it.
  if (!has_category)
    return;
  // In a fixed order, so the record does not change with the server's.
  std::ranges::sort(found, {}, [](const Offer& offer) {
    return std::pair{offer.bundle->bundleid(), std::string_view{offer.consumable->id()}};
  });

  auto offers = json::array();
  for (const auto& [bundle, consumable] : found) {
    auto cost = json::array();
    for (const auto& entry : bundle->cost())
      for (const auto& resource : entry.cost_())
        cost.push_back({{"rid", OfferId(resource.id())}, {"amount", OfferAmount(resource)}});
    // For faction_standing requirements the amount is a zero-based tier index.
    auto requirements = json::array();
    for (const auto& resource : bundle->requirements())
      requirements.push_back(
          {{"type", resource.type()}, {"id", OfferId(resource.id())}, {"amount", OfferAmount(resource)}});
    const auto& details = bundle->offerdetails();
    offers.push_back({{"bid", bundle->bundleid()},
                      {"cid", OfferId(consumable->id())},
                      {"cost", std::move(cost)},
                      {"req", std::move(requirements)},
                      {"valid_count", details.validcount()},
                      {"same_remaining_count", details.sameremainingcount()}});
  }
  RecordSet records;
  records[std::string(kCategory)] = {{"category", kCategory}, {"offers", std::move(offers)}};
  Publish(Stream::kStoreOffers, std::move(records), input.generation);
}

// Store bundles: one record per category in kBundleCategories, the whole snapshot of its bundles in bundle id order.
// A response without a category says nothing about it, so its last record stays.
void ProcessStoreBundles(const Input& input)
{
  const auto parsed = Parse<content::Bundles>(input, "store bundles");
  if (!parsed)
    return;

  std::map<std::string_view, std::vector<const content::Bundle*>> found;
  for (const auto& bundle : parsed->bundles_())
    if (std::ranges::find(kBundleCategories, bundle.category()) != kBundleCategories.end())
      found[bundle.category()].push_back(&bundle);

  RecordSet records;
  for (auto& [category, bundles] : found) {
    std::ranges::stable_sort(bundles, {}, [](const content::Bundle* bundle) { return bundle->bundleid(); });
    auto snapshot = json::array();
    for (const auto* bundle : bundles)
      snapshot.push_back(StoreBundle(*bundle));
    records[std::string(category)] = {{"category", category}, {"bundles", std::move(snapshot)}};
  }
  if (!records.empty())
    Publish(Stream::kStoreBundles, std::move(records), input.generation);
}

// A refining store purchase: the platform's result of an order, resolved against the last store bundle snapshot.
// The order says which bundle it bought but not what it cost, so the paid price is the cost entry whose quantity is
// the number of items granted. Anything that cannot be resolved exactly is not sent. The order id only keys the
// record, so a repeated response is skipped for as long as the order is among the kRecentStoreOrders most recent kept;
// an older one has been pruned and would be sent again. It is never part of the event or of a log line.
// Adds the record to `records` when the order resolves; an order that does not is skipped on its own.
void AddStoreOrder(const content::Order& order, uint64_t generation, RecordSet& records)
{
  const auto skip = [](std::string_view reason) { logging::Debug("process", "store order", "not sent: {}", reason); };
  if (order.orderid().empty() || !order.has_created() || order.created().seconds() <= 0 || order.orderitems().empty())
    return skip("the order is incomplete");
  if (LoadRecord(Stream::kStoreOrders, order.orderid(), generation))
    return;
  const uint32_t bundle_id = order.orderitems(0).bundleid();
  if (bundle_id == 0 || !std::ranges::all_of(order.orderitems(), [bundle_id](const content::OrderItem& item) {
        return item.bundleid() == bundle_id;
      }))
    return skip("the items do not share one bundle");

  json        bundle;
  std::string category;
  for (const auto name : kBundleCategories) {
    const auto snapshot = LoadRecord(Stream::kStoreBundles, std::string(name), generation);
    if (!snapshot)
      continue;
    const auto found = std::ranges::find_if(snapshot->at("bundles"), [bundle_id](const json& candidate) {
      return candidate.at("bid").get<int64_t>() == bundle_id;
    });
    if (found != snapshot->at("bundles").end()) {
      bundle   = *found;
      category = std::string(name);
      break;
    }
  }
  if (category.empty())
    return skip("no store snapshot lists the bundle");
  if (category != "refining_materials" && category != "refining_ship_parts")
    return skip("the bundle is not in a refining category");

  const auto  count = static_cast<int64_t>(order.orderitems_size());
  const json* tier  = nullptr;
  size_t      index = 0;
  size_t      match = 0;
  size_t      at    = 0;
  for (const auto& cost : bundle.at("cost")) {
    if (cost.at("qty").get<int64_t>() == count) {
      tier  = &cost;
      index = at;
      ++match;
    }
    ++at;
  }
  if (match != 1)
    return skip(match ? "several prices match the item count" : "no price matches the item count");
  if (tier->at("res").empty())
    return skip("the matching price has no resources");

  auto chests = json::array();
  for (const auto& item : order.orderitems()) {
    const auto& customized = item.content().customized();
    chests.push_back(customized.empty() ? json::array() : BundleItems(customized.Get(0).contents()));
  }
  records[order.orderid()] = {{"bid", bundle_id}, {"at", order.created().seconds()}, {"category", category},
                              {"tier", index},    {"paid", tier->at("res")},         {"chests", std::move(chests)}};
}

// One order, delivered alone as the platform's order result.
void ProcessStoreOrder(const Input& input)
{
  const auto parsed = Parse<content::Order>(input, "store order");
  if (!parsed)
    return;
  RecordSet records;
  AddStoreOrder(*parsed, input.generation, records);
  if (!records.empty())
    Publish(Stream::kStoreOrders, std::move(records), input.generation);
}

// A list of orders, which the game delivers for a bulk purchase: every order goes through the same rules as a single
// one, an order that fails them is skipped on its own, and the records of one response are published together.
void ProcessStoreOrders(const Input& input)
{
  const auto parsed = Parse<content::Orders>(input, "store orders");
  if (!parsed)
    return;
  RecordSet records;
  for (const auto& order : parsed->orders_())
    AddStoreOrder(order, input.generation, records);
  if (!records.empty())
    Publish(Stream::kStoreOrders, std::move(records), input.generation);
}

// --- Events ---

namespace
{
  namespace models = Digit::PrimePlatform::Models;

  // Event times are epoch seconds, 0 when the game sends none.
  int64_t EventTime(bool has, const google::protobuf::Timestamp& time)
  { return has ? time.seconds() : 0; }

  // "generic::player" is "player". A source outside the known three is not sent: its value could name someone.
  std::optional<std::string> EventSource(std::string_view source)
  {
    constexpr std::string_view kPrefix = "generic::";
    if (!source.starts_with(kPrefix))
      return std::nullopt;
    source.remove_prefix(kPrefix.size());
    if (source != "player" && source != "alliance" && source != "instance")
      return std::nullopt;
    return std::string(source);
  }

  // Whole scores as integers; a score past 2^53 or with a fraction stays a double.
  json EventScore(double score)
  {
    if (std::trunc(score) == score && std::abs(score) < 9.0e15)
      return static_cast<int64_t>(score);
    return score;
  }

  // The folder of the Events screen an event is listed in: its bucket, when it has one whose translation id is a short
  // token. The id and the art id are never read; an event without a usable bucket has no folder.
  const content::Bucket* EventBucket(const models::EventModel& event)
  {
    if (!event.has_metadata() || !event.metadata().has_bucket())
      return nullptr;
    const auto& bucket = event.metadata().bucket();
    const auto& id     = bucket.transid();
    const bool  valid  = !id.empty() && id.size() <= 64 && std::ranges::all_of(id, [](unsigned char c) {
      return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.'
             || c == ':' || c == '-';
    });
    return valid ? &bucket : nullptr;
  }

  // What an event is: its schedule and rewards. It leaves out the player's own ranking and entry state, which change
  // all the time, so an events group the game re-sends unchanged changes nothing. Every event has one segment; its
  // rewards are score thresholds for a milestone event and rank ranges otherwise.
  std::optional<json> Event(const models::EventModel& event)
  {
    auto source = EventSource(event.source());
    if (event.configid().empty() || !source)
      return std::nullopt;
    const auto& schedule = event.schedule();
    const auto& meta     = event.metadata();
    auto        term     = schedule.term();
    if (term.empty() || term == "None")
      term = "none";
    const bool milestone = event.placementtype() == models::PLACEMENTTYPE_MILESTONE;
    auto       rewards   = json::array();
    if (event.segments_size() > 0)
      for (const auto& reward : event.segments(0).rewards()) {
        // Indexed like the game's claimed index, so a reward without a position keeps its place.
        const int64_t first = reward.position_size() > 0 ? reward.position(0) : 0;
        if (milestone)
          rewards.push_back({{"at", first}, {"reward", reward.type()}, {"amount", reward.amount()}});
        else
          rewards.push_back({{"from", first},
                             {"to", reward.position_size() > 1 ? reward.position(1) : first},
                             {"reward", reward.type()},
                             {"amount", reward.amount()}});
      }
    const auto& parent = event.categorygroupid();
    const auto& asset  = meta.visualassetfilename();
    json        record{{"cid", event.configid()},
                       {"parent", parent == "None" ? "" : parent},
                       {"source", std::move(*source)},
                       {"category", static_cast<int32_t>(event.category())},
                       {"placement", static_cast<int32_t>(event.placementtype())},
                       {"term", std::move(term)},
                       {"round", schedule.roundnumber()},
                       {"announce", EventTime(schedule.has_announce(), schedule.announce())},
                       {"start", EventTime(schedule.has_start(), schedule.start())},
                       {"display", EventTime(schedule.has_display(), schedule.display())},
                       {"delay", EventTime(schedule.has_delay(), schedule.delay())},
                       {"end", EventTime(schedule.has_end(), schedule.end())},
                       {"next_start", EventTime(schedule.has_nextstart(), schedule.nextstart())},
                       {"priority", meta.priority()},
                       {"asset", asset == "None" ? "" : asset}};
    record[milestone ? "milestones" : "ranks"] = std::move(rewards);
    if (const auto* folder = EventBucket(event)) {
      record["bucket"]      = folder->transid();
      record["bucket_sort"] = folder->sortorder();
    }
    // What it costs to unlock the rewards, when the game says so: the amount (the wide field when the narrow one is
    // 0) and the resource id, digits only. Anything else leaves the field out.
    if (event.has_metadata() && event.metadata().has_rewardunlockcost()) {
      const auto& cost   = event.metadata().rewardunlockcost();
      const auto  amount = cost.amount() > 0 ? static_cast<uint64_t>(cost.amount()) : cost.amountulong();
      const auto& rid    = cost.id();
      // A JSON number is exact up to 2^53 - 1; a larger amount leaves the field out.
      if (amount > 0 && amount <= (uint64_t{1} << 53) - 1 && !rid.empty() && rid.size() <= 20
          && std::ranges::all_of(rid, [](unsigned char c) { return c >= '0' && c <= '9'; }))
        record["unlock_cost"] = {{"rid", rid}, {"amount", amount}};
    }
    return record;
  }

  // The player's own progress in a listed event, from an events group or a score notification. Only the own row is
  // read: its id and instance never leave the mod. The record holds nothing but the game's own state, no time the mod
  // stamps, so the same progress gives the same record in every session. Within one round (same start) the claimed
  // index only grows, and so does the own score: a notification can report a stale claimed index or no score, and an
  // events group can lag a notification or list the event without a ranking, in which case the last score, position
  // and rank stay. A group (alliance or instance) score is the game's own total and is taken as it is, since it can
  // drop when the player changes group. Position and rank only mean something in ranked events; in milestone events
  // they drift with other players' play. Nothing is sent for an event without a ranking, registration or claim,
  // unless an earlier record has to be reset for a new round.
  std::optional<json> EventProgress(const json& event, const models::EventRank* rank,
                                    const models::EventEntryData* entry, const json* last)
  {
    const bool engaged =
        rank || (entry && (entry->isregistered() || entry->canclaim() || entry->lastclaimedrewardindex() >= 0));
    if (!engaged && !last)
      return std::nullopt;
    const auto start      = event.at("start").get<int64_t>();
    const bool same_round = last && last->at("start").get<int64_t>() == start;
    double     score      = rank ? (rank->scoredouble() != 0 ? rank->scoredouble() : rank->score()) : 0;
    const bool has_score  = rank && (rank->scoredouble() != 0 || rank->score() != 0);
    int32_t    claimed    = entry ? entry->lastclaimedrewardindex() : -1;
    if (same_round) {
      // A row without a score keeps the last one; a group total is otherwise taken as the game reports it.
      if (!has_score || event.at("source") == "player")
        score = std::max(score, last->at("score").get<double>());
      claimed = std::max(claimed, last->at("claimed").get<int32_t>());
    }
    const bool registered = entry ? entry->isregistered() : same_round && last->at("registered").get<bool>();
    const bool can_claim  = entry ? entry->canclaim() : same_round && last->at("can_claim").get<bool>();
    json       record{{"cid", event.at("cid")},   {"start", start},         {"score", EventScore(score)},
                      {"registered", registered}, {"can_claim", can_claim}, {"claimed", claimed}};
    if (event.at("placement").get<int32_t>() != models::PLACEMENTTYPE_MILESTONE) {
      record["position"] = rank ? rank->position() : same_round ? last->value("position", 0) : 0;
      record["rank"]     = rank ? rank->rank() : same_round ? last->value("rank", 0) : 0;
    }
    return record;
  }

  // The progress record a response builds on: one from earlier in the same response, else the stored one.
  const json* LastProgress(const RecordSet& progress, const std::string& cid, std::shared_ptr<const json>& stored,
                           uint64_t generation)
  {
    if (const auto found = progress.find(cid); found != progress.end())
      return &found->second;
    stored = LoadRecord(Stream::kEventProgress, cid, generation);
    return stored.get();
  }

  // Event texts are not read from the network or from a file: the game's own localization is asked for them, at
  // runtime, for the events the game has listed. The game thread can ask (IL2CPP is never called anywhere else), the
  // processing thread knows which keys are needed. This is the hand-over between them, guarded by one mutex: the
  // processing thread queues keys (WantEventTexts), the game thread takes a bounded number per frame, looks them up
  // and leaves what it found (PollEventTexts), and the processing thread picks that up through a job
  // (ProcessEventTextResults). A key is asked for once when it is first needed. One the game does not have yet answers
  // with its placeholder text: it is asked again after 5 s, 15 s, 60 s and then every 5 min, and given up after
  // kEventTextMaxPending such answers. News that translations changed asks every key that is not waiting for a retry
  // again. Everything here belongs to one session, and the keys stay for it, like the event records they belong to.
  struct EventTextKey {
    std::string category, key;
    auto        operator<=>(const EventTextKey&) const = default;
  };
  constexpr int kEventTextMaxPending = 8;
  // The placeholder question is retried with the same backoff; after this many tries without a usable answer the
  // session looks nothing up, rather than take answers it cannot check.
  constexpr int kEventTextMaxProbes = 5;
  // After a changed translation section the game may not have applied the change yet when the news arrives; and
  // sections change often, so a refresh follows the previous one by at least a minute.
  constexpr Clock::duration kEventTextSettleDelay     = std::chrono::seconds(2);
  constexpr Clock::duration kEventTextRefreshInterval = std::chrono::seconds(60);
  // A key that no event has in category `event`; the game's answer for it is its placeholder for a missing text.
  constexpr const char* kEventTextProbe = "title_placeholder_probe_not_an_event";
  // The hashes the game gives the `event` translation section and the `buckets` one (the Events screen's folders).
  constexpr int32_t kEventSectionHash        = TranslationKeyHash("event");
  constexpr int32_t kEventBucketsSectionHash = TranslationKeyHash("buckets");

  Clock::duration EventTextRetryDelay(int pending)
  {
    switch (pending) {
      case 1:
        return std::chrono::seconds(5);
      case 2:
        return std::chrono::seconds(15);
      case 3:
        return std::chrono::seconds(60);
      default:
        return std::chrono::minutes(5);
    }
  }

  struct EventTextEntry {
    std::string       cid; // the event a key belongs to; empty for a folder name
    bool              queued = true;
    Clock::time_point due{};           // default: at once
    int               pending = 0;     // answers of "not yet" since the last real answer
    bool              stale   = false; // asked again after a language change: an old text must not outlive it
  };
  struct EventTextResult {
    EventTextKey key;
    std::string  cid;
    std::string  text; // empty: the game has no such text
  };
  struct EventTextState {
    std::mutex                             mutex;
    uint64_t                               generation = 0;
    std::map<EventTextKey, EventTextEntry> entries;
    std::optional<std::string>             placeholder; // the game's text for a missing text, once learned
    bool                                   probed         = false;
    int                                    probe_failures = 0;
    int                                    given_up       = 0;
    Clock::time_point                      probe_retry{};
    // Bumped by news of changed sections and by a new session; a lookup that was under way across a bump is not
    // written back.
    uint64_t                     epoch             = 0;
    bool                         refresh_requested = false, refresh_scheduled = false, refreshed = false;
    Clock::time_point            refresh_at{}, last_refresh{};
    std::vector<EventTextResult> results;
  };
  EventTextState& EventTextQueue()
  {
    static auto& queue = *new EventTextState; // Leaked, like the threads that use it.
    return queue;
  }

  void ResetEventTexts(uint64_t generation)
  {
    auto&            queue = EventTextQueue();
    std::scoped_lock lock(queue.mutex);
    queue.generation = generation;
    queue.entries.clear();
    queue.placeholder.reset();
    queue.probed         = false;
    queue.probe_failures = queue.given_up = 0;
    queue.probe_retry                     = {};
    ++queue.epoch;
    queue.refresh_requested = queue.refresh_scheduled = queue.refreshed = false;
    queue.refresh_at = queue.last_refresh = {};
    queue.results.clear();
  }

  // What event texts and chests are built from: the texts the game's localization gave for the listed events and
  // their folders (the key is the identifier looked up, an empty text means the game has none), the contents of each
  // tournament chest, and, for the current session, the scoring block ids of each listed event, its folder and the
  // reward strings listed events name. Texts, chests and event lists arrive in any order and in parts, so they are
  // joined here, and a record is published once both it and an event that uses it are known. Chests are game
  // content, the same for every player, and live as long as the process: a new session sends them again once its
  // events are listed. Texts are asked for again every session. Processing thread only; leaked, like that thread.
  struct EventCatalog {
    uint64_t                                              generation = 0;
    std::map<EventTextKey, std::string>                   texts;
    std::unordered_map<std::string, json>                 chests;
    std::unordered_map<std::string, std::vector<int32_t>> scoring;
    std::set<std::string>                                 rewards;
    // The folder (translation id) of each listed event that has one, for the current session.
    std::unordered_map<std::string, std::string> folders;
  };

  // The catalog for the response's session, or null for a response from an older one. A new session forgets which
  // events are listed and their texts, and keeps the chests.
  EventCatalog* EventCatalogFor(uint64_t generation)
  {
    static auto& catalog = *new EventCatalog;
    if (generation < catalog.generation)
      return nullptr;
    if (generation != catalog.generation) {
      catalog.texts.clear();
      catalog.scoring.clear();
      catalog.folders.clear();
      catalog.rewards.clear();
      catalog.generation = generation;
      ResetEventTexts(generation);
    }
    return &catalog;
  }

  // Texts keep the game's markup; only Windows line ends become "\n".
  std::string EventTextValue(std::string_view text)
  {
    std::string value;
    value.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i)
      if (text[i] != '\r' || i + 1 >= text.size() || text[i + 1] != '\n')
        value.push_back(text[i]);
    return value;
  }

  // The keys the texts of one event are looked up by, in category `event`: `title_<cid>` is the name, `desc_<cid>`
  // the short label, `desc_long_<cid>` the description, and each scoring block of the event has
  // `scoring_info_title_<id>_<cid>` and `scoring_info_table_<id>_<cid>`, the table one line per scoring action. Only
  // the scoring ids the event's metadata lists are asked for; the subtitle is not part of the record and not asked.
  std::vector<std::string> EventKeys(const std::string& cid, const std::vector<int32_t>& scoring_ids)
  {
    std::vector<std::string> keys{"title_" + cid, "desc_" + cid, "desc_long_" + cid};
    for (const auto id : scoring_ids) {
      const auto suffix = std::to_string(id) + "_" + cid;
      keys.push_back("scoring_info_title_" + suffix);
      keys.push_back("scoring_info_table_" + suffix);
    }
    return keys;
  }

  // Queues the keys for the game thread (processing thread). Only a key never asked for is queued, at once; asking
  // again belongs to the retries and to the refresh after news that translations changed.
  void WantEventTexts(const std::vector<std::pair<EventTextKey, std::string>>& wanted, uint64_t generation)
  {
    auto&            queue = EventTextQueue();
    std::scoped_lock lock(queue.mutex);
    if (queue.generation != generation)
      return;
    for (const auto& [key, cid] : wanted)
      queue.entries.try_emplace(key).first->second.cid = cid;
  }

  // The game changed translations of the `event` or `buckets` section. The keys that are not waiting for a retry are
  // asked again (PollEventTexts, once a minute at most, and after a short wait for the game to have applied the
  // change).
  void RefreshEventTexts(uint64_t generation)
  {
    auto&            queue = EventTextQueue();
    std::scoped_lock lock(queue.mutex);
    if (queue.generation != generation)
      return;
    queue.refresh_requested = true;
    ++queue.epoch;
  }

  // The texts of one listed event, as found by the game's localization. An empty text counts as absent: a text that
  // becomes empty leaves its field out of the next full record, which stays a record (`cid` alone) once one was sent
  // for the event, so a target does not keep old text. Nothing when the event has no text of its own yet.
  std::optional<json> EventText(const EventCatalog& catalog, const std::string& cid, bool sent_before)
  {
    const auto scoring = catalog.scoring.find(cid);
    if (scoring == catalog.scoring.end())
      return std::nullopt;
    const auto text = [&](const std::string& category, const std::string& key) -> const std::string* {
      const auto found = catalog.texts.find({category, key});
      return found == catalog.texts.end() || found->second.empty() ? nullptr : &found->second;
    };
    json record{{"cid", cid}};
    for (const auto& [prefix, field] :
         {std::pair{"title_", "name"}, std::pair{"desc_", "label"}, std::pair{"desc_long_", "description"}})
      if (const auto* value = text("event", prefix + cid))
        record[field] = *value;
    auto blocks = json::array();
    for (const auto id : scoring->second) {
      const auto  suffix = std::to_string(id) + "_" + cid;
      const auto* title  = text("event", "scoring_info_title_" + suffix);
      const auto* table  = text("event", "scoring_info_table_" + suffix);
      if (!title && !table)
        continue;
      auto block = json::object();
      if (title)
        block["title"] = *title;
      if (table) {
        auto lines = json::array();
        for (size_t start = 0;;) {
          const auto end = table->find('\n', start);
          lines.push_back(table->substr(start, end == std::string::npos ? std::string::npos : end - start));
          if (end == std::string::npos)
            break;
          start = end + 1;
        }
        // A table that ends in a line break has no empty last line; empty lines within it stay.
        while (!lines.empty() && lines.back().get_ref<const std::string&>().empty())
          lines.erase(lines.end() - 1);
        block["lines"] = std::move(lines);
      }
      blocks.push_back(std::move(block));
    }
    if (!blocks.empty())
      record["scoring_blocks"] = std::move(blocks);
    // An event with no text of its own sends no record unless it had one, whatever its folder is called.
    if (record.size() == 1 && !sent_before)
      return std::nullopt;
    // An event in a folder also has the folder's name, from the `buckets` category.
    if (const auto folder = catalog.folders.find(cid); folder != catalog.folders.end())
      if (const auto* name = text("buckets", folder->second))
        record["bucket_name"] = *name;
    return record;
  }

  void PublishEventTexts(const EventCatalog& catalog, const std::set<std::string>& cids, uint64_t generation)
  {
    RecordSet records;
    for (const auto& cid : cids)
      if (auto record = EventText(catalog, cid, LoadRecord(Stream::kEventTexts, cid, generation) != nullptr))
        records[cid] = std::move(*record);
    if (!records.empty())
      Publish(Stream::kEventTexts, std::move(records), generation);
  }

  // A tournament chest's contents as `chest_<bundle id>`, the name event rewards give it. Each item says which list
  // it comes from: the fixed contents, the multiplied ones, one of the pools the game picks from (numbered from 0),
  // or the showcase the event screen highlights. Quantities are sent as the game has them, negative ones too.
  // Requirements and cost are not sent, nor are the gifts, customized and inviter lists.
  json EventChest(const content::Bundle& bundle)
  {
    auto       items = json::array();
    const auto add   = [&](const content::ContentItemList& list, const char* kind, int pool) {
      for (const auto& item : list.items()) {
        json entry{{"id", item.id()}, {"type", AsciiStrToLower(item.type())}, {"qty", item.quantity()}, {"kind", kind}};
        if (pool >= 0)
          entry["pool"] = pool;
        items.push_back(std::move(entry));
      }
    };
    const auto& contents = bundle.content();
    add(contents.static_(), "static", -1);
    add(contents.multiplied(), "multiplied", -1);
    for (int pool = 0; pool < contents.dynamic_size(); ++pool)
      add(contents.dynamic(pool), "dynamic", pool);
    add(contents.showcase(), "showcase", -1);
    json record{{"chest", "chest_" + std::to_string(bundle.bundleid())}, {"items", std::move(items)}};
    if (const auto& multiplier = bundle.metadata().bundlemultiplier(); !multiplier.empty())
      record["multiplier"] = multiplier;
    return record;
  }
} // namespace

// An events group lists some categories of events; another group lists the others, so records merge and nothing is
// removed. An event the game stops listing has ended: its record stays for the session, nothing is sent to end it,
// and its `delay` says when the round is over. The texts and reward chests of the listed events follow when known.
void ProcessEvents(const Input& input)
{
  const auto parsed = Parse<models::Events>(input, "events");
  if (!parsed)
    return;
  auto*                                             catalog = EventCatalogFor(input.generation);
  RecordSet                                         events, progress, chests;
  std::vector<std::pair<EventTextKey, std::string>> wanted;
  std::set<std::string>                             listed;
  size_t                                            unknown = 0;
  for (const auto& event : parsed->tournaments()) {
    if (!EventSource(event.source())) {
      ++unknown;
      continue;
    }
    auto record = Event(event);
    if (!record)
      continue;
    std::shared_ptr<const json> stored;
    const auto*                 last = LastProgress(progress, event.configid(), stored, input.generation);
    if (auto own = EventProgress(*record, event.has_ranking() ? &event.ranking() : nullptr,
                                 event.has_entrydata() ? &event.entrydata() : nullptr, last))
      progress[event.configid()] = std::move(*own);
    if (catalog) {
      if (const auto* folder = EventBucket(event))
        catalog->folders[event.configid()] = folder->transid();
      else
        catalog->folders.erase(event.configid());
      auto& ids = catalog->scoring[event.configid()];
      ids.clear();
      for (const auto& info : event.metadata().scoringinfo())
        if (std::ranges::find(ids, info.id()) == ids.end())
          ids.push_back(info.id());
      for (const auto* list : {"milestones", "ranks"})
        if (record->contains(list))
          for (const auto& reward : record->at(list)) {
            const auto& name = reward.at("reward").get_ref<const std::string&>();
            if (!catalog->rewards.insert(name).second)
              continue;
            if (const auto chest = catalog->chests.find(name); chest != catalog->chests.end())
              chests[name] = chest->second;
          }
      listed.insert(event.configid());
      for (const auto& key : EventKeys(event.configid(), ids))
        wanted.push_back({{"event", key}, event.configid()});
      if (const auto folder = catalog->folders.find(event.configid()); folder != catalog->folders.end())
        wanted.push_back({{"buckets", folder->second}, ""});
    }
    events[event.configid()] = std::move(*record);
  }
  if (unknown)
    logging::Debug("process", "events", "{} events of an unknown source not sent", unknown);
  if (events.empty())
    return;
  Publish(Stream::kEvents, std::move(events), input.generation);
  if (!progress.empty())
    Publish(Stream::kEventProgress, std::move(progress), input.generation);
  if (catalog)
    PublishEventTexts(*catalog, listed, input.generation);
  if (catalog)
    WantEventTexts(wanted, input.generation);
  if (!chests.empty())
    Publish(Stream::kEventChests, std::move(chests), input.generation);
}

// Score notifications carry the own row of one event each. Many are about events no events group lists; nothing
// can describe those, so their progress is dropped. A notification names no round, so it counts only when its time
// falls within the scoring window (start to display, or to end when the event has no display time) of the listed
// round: one from just after a reset, before the new round is listed, or a late one from an earlier round, is
// dropped. The notification's time is used for that check only and is not part of the record.
void ProcessEventNotifications(const Input& input)
{
  const auto parsed = Parse<models::EventNotificationResponse>(input, "event notifications");
  if (!parsed)
    return;
  RecordSet progress;
  for (const auto& notification : parsed->tournamentnotifications()) {
    const auto event = LoadRecord(Stream::kEvents, notification.configid(), input.generation);
    if (!event)
      continue;
    const auto server_time = EventTime(notification.has_modified(), notification.modified());
    const auto display     = event->at("display").get<int64_t>();
    const auto window_end  = display > 0 ? display : event->at("end").get<int64_t>();
    if (server_time < event->at("start").get<int64_t>() || (window_end > 0 && server_time > window_end))
      continue;
    std::shared_ptr<const json> stored;
    const auto*                 last = LastProgress(progress, notification.configid(), stored, input.generation);
    if (auto own = EventProgress(*event, notification.has_playerrank() ? &notification.playerrank() : nullptr,
                                 notification.has_entrydata() ? &notification.entrydata() : nullptr, last))
      progress[notification.configid()] = std::move(*own);
  }
  if (!progress.empty())
    Publish(Stream::kEventProgress, std::move(progress), input.generation);
}

// The game's translation sections the events stream follows: the event texts and the folder names. The game changes
// them over the network (only the changes are sent); the rows are not used, the mod asks the game's own localization
// again, so this is only the news that something changed. The generated message cannot skip the rows, so the payload
// is parsed whole.
void ProcessTranslationNews(const Input& input)
{
  const auto parsed = Parse<content::DynamicTranslationsContainer>(input, "dynamic translations");
  if (!parsed || !EventCatalogFor(input.generation))
    return;
  for (const auto& section : parsed->sections()) {
    const bool by_hash = section.section().empty();
    if (by_hash ? section.sectionhash() == kEventSectionHash || section.sectionhash() == kEventBucketsSectionHash
                : section.section() == "event" || section.section() == "buckets") {
      RefreshEventTexts(input.generation);
      return;
    }
  }
}

void DropEventTextQueue()
{
  auto&            queue = EventTextQueue();
  std::scoped_lock lock(queue.mutex);
  queue.entries.clear();
  queue.results.clear();
  queue.refresh_requested = queue.refresh_scheduled = false;
  ++queue.epoch;
}

std::optional<uint64_t> PollEventTexts(const TextLookup& lookup, Clock::time_point now, size_t limit)
{
  auto&    queue      = EventTextQueue();
  uint64_t generation = 0, epoch = 0;
  bool     refresh = false;
  {
    std::scoped_lock lock(queue.mutex);
    // Without a placeholder to check answers against, nothing is taken as a text.
    if (queue.probe_failures >= kEventTextMaxProbes)
      return std::nullopt;
    generation = queue.generation;
    epoch      = queue.epoch;
    if (queue.refresh_requested && !queue.refresh_scheduled) {
      queue.refresh_scheduled = true;
      queue.refresh_at        = now + kEventTextSettleDelay;
      if (queue.refreshed)
        queue.refresh_at = std::max(queue.refresh_at, queue.last_refresh + kEventTextRefreshInterval);
    }
    refresh = queue.probed && queue.refresh_scheduled && now >= queue.refresh_at;
  }
  if (refresh) {
    // Asking the placeholder again tells a change of the game's language: the answer then differs, and every key
    // starts over. Otherwise the keys that are not waiting for a retry are asked again.
    const auto       answer = lookup("event", kEventTextProbe);
    std::scoped_lock lock(queue.mutex);
    if (queue.generation != generation)
      return std::nullopt;
    queue.refresh_scheduled = false;
    if (queue.epoch == epoch)
      queue.refresh_requested = false;
    queue.refreshed     = true;
    queue.last_refresh  = now;
    const bool usable   = answer && !answer->empty() && *answer != kEventTextProbe;
    const bool language = usable && answer != queue.placeholder;
    if (usable)
      queue.placeholder = answer;
    for (auto& [key, entry] : queue.entries) {
      if (language)
        entry.stale = true;
      else if (entry.queued)
        continue;
      entry.queued  = true;
      entry.pending = 0;
      entry.due     = now;
    }
    return std::nullopt;
  }

  std::vector<EventTextKey> batch;
  bool                      probe = false;
  {
    std::scoped_lock lock(queue.mutex);
    if (queue.generation != generation)
      return std::nullopt;
    epoch = queue.epoch;
    for (const auto& [key, entry] : queue.entries)
      if (entry.queued && entry.due <= now && batch.size() < limit)
        batch.push_back(key);
    probe = !batch.empty() && !queue.probed;
    if (probe && now < queue.probe_retry)
      return std::nullopt;
  }
  if (batch.empty())
    return std::nullopt;
  // Once per session, what the game answers for an event text it does not have: its placeholder. An empty or missing
  // answer, or the key itself, is not that: it is tried again later, and given up after kEventTextMaxProbes tries.
  if (probe) {
    const auto       answer = lookup("event", kEventTextProbe);
    std::scoped_lock lock(queue.mutex);
    if (queue.generation != generation)
      return std::nullopt;
    if (!answer || answer->empty() || *answer == kEventTextProbe) {
      queue.probe_retry = now + EventTextRetryDelay(++queue.probe_failures);
      if (queue.probe_failures >= kEventTextMaxProbes)
        logging::Debug("sync", "events", "event texts not looked up: no usable placeholder after {} tries",
                       queue.probe_failures);
      return std::nullopt;
    }
    queue.placeholder = *answer;
    queue.probed      = true;
  }
  std::vector<std::optional<std::string>> answers;
  answers.reserve(batch.size());
  for (const auto& key : batch)
    answers.push_back(lookup(key.category, key.key));

  std::scoped_lock lock(queue.mutex);
  // News of changed sections, or a new session, arrived while the game was asked: these answers may be stale. The
  // keys stay queued and are asked again.
  if (queue.generation != generation || queue.epoch != epoch)
    return std::nullopt;
  bool found = false;
  for (size_t i = 0; i < batch.size(); ++i) {
    const auto item = queue.entries.find(batch[i]);
    if (item == queue.entries.end())
      continue;
    auto& entry = item->second;
    // Not there yet: no answer, the key itself (the game's answer for an unknown identifier) or the game's placeholder
    // for a missing text, in any category. An empty answer is a text the game does not have.
    if (!answers[i] || *answers[i] == batch[i].key || (queue.placeholder && *answers[i] == *queue.placeholder)) {
      if (++entry.pending >= kEventTextMaxPending) {
        entry.queued = false;
        logging::Debug("sync", "events", "an event text was not found after {} tries ({} given up)", entry.pending,
                       ++queue.given_up);
      } else {
        entry.due = now + EventTextRetryDelay(entry.pending);
      }
      if (std::exchange(entry.stale, false)) {
        queue.results.push_back({batch[i], entry.cid, std::string()});
        found = true;
      }
      continue;
    }
    entry.queued  = false;
    entry.pending = 0;
    entry.stale   = false;
    queue.results.push_back({batch[i], entry.cid, *answers[i]});
    found = true;
  }
  return found ? std::optional<uint64_t>(generation) : std::nullopt;
}

// The texts the game thread found, one job per frame that found any. A key whose text did not change is not
// published; neither is a record that comes out the same.
void ProcessEventTextResults(const Input& input)
{
  auto* catalog = EventCatalogFor(input.generation);
  if (!catalog)
    return;
  std::vector<EventTextResult> results;
  {
    auto&            queue = EventTextQueue();
    std::scoped_lock lock(queue.mutex);
    if (queue.generation != input.generation)
      return;
    results.swap(queue.results);
  }
  std::set<std::string> changed;
  for (auto& result : results) {
    auto value = EventTextValue(result.text);
    auto found = catalog->texts.find(result.key);
    if (found == catalog->texts.end() ? value.empty() : found->second == value)
      continue;
    catalog->texts.insert_or_assign(result.key, std::move(value));
    if (result.key.category == "event") {
      changed.insert(result.cid);
      continue;
    }
    // A folder name: every listed event in that folder is sent again.
    for (const auto& [cid, folder] : catalog->folders)
      if (folder == result.key.key)
        changed.insert(cid);
  }
  PublishEventTexts(*catalog, changed, input.generation);
}

// Tournament bundles hold the chests event rewards name. Only the chests some listed event names are sent; the
// others are kept in case an event that names them is listed later.
void ProcessEventChests(const Input& input)
{
  const auto parsed  = Parse<content::TournamentBundlesResponse>(input, "tournament bundles");
  auto*      catalog = parsed ? EventCatalogFor(input.generation) : nullptr;
  if (!catalog)
    return;
  RecordSet chests;
  for (const auto& bundle : parsed->bundles()) {
    auto       record = EventChest(bundle);
    const auto name   = record.at("chest").get<std::string>();
    if (catalog->rewards.contains(name))
      chests[name] = record;
    catalog->chests.insert_or_assign(name, std::move(record));
  }
  if (!chests.empty())
    Publish(Stream::kEventChests, std::move(chests), input.generation);
}

// Tasks taken and completed in the current alliance game. The map's key and the entry's account id may be different ids
// of the same player; whichever is a member of the own alliance counts.
void ProcessAllianceGame(const Input& input)
{
  const auto parsed = Parse<Digit::PrimePlatform::Models::AllianceGameStateResponse>(input, "alliance game");
  if (!parsed || parsed->memberinformation().empty())
    return;
  auto& facts = FactsOf(input.generation);
  for (const auto& [key, member] : parsed->memberinformation())
    for (const auto& player : {key, member.accountid()})
      if (!player.empty())
        facts.players[player].update(
            {{"tasks_taken", member.numagassignedtasks()}, {"tasks_done", member.numagcompletedtasks()}});
  facts.read["tasks"] = UnixSeconds();
  PublishMemberActivity(input.generation);
}

// AllianceDetails is an AllianceProfile. Only the league and level are kept: no id, name, tag, slogan or members.
// The group may describe an alliance the player is looking at, so it counts only when it is the alliance the own
// profile record lists; before that record has been read, nothing is sent. Nothing resets the record, so after
// leaving an alliance the last league and level stay for the session.
void ProcessAllianceLeague(const Input& input)
{
  const auto parsed = Parse<pb::AllianceProfile>(input, "alliance details");
  if (!parsed)
    return;
  if (own_alliance.generation != input.generation || own_alliance.id == 0 || parsed->id() != own_alliance.id)
    return;
  RecordSet records;
  records["alliance_league"] = {{"league", parsed->league()}, {"level", parsed->level()}};
  Publish(Stream::kAlliance, std::move(records), input.generation);
}

// UserProfiles responses also list other players; only the local player's record is read. The level is the in-memory
// Level captured with the response: it lags one own-record response after a level-up. (The record's own level is a
// fixed32 field; it read 0 while it was declared as a varint.)
void ProcessOwnProfile(const Input& input)
{
  const auto response = Parse<pb::UserProfilesResponse>(input, "own profile");
  if (!response)
    return;
  const auto& profiles = response->userprofiles();
  if (profile_names.generation != input.generation)
    profile_names = {.generation = input.generation};
  for (const auto& profile : profiles)
    if (!profile.name().empty())
      profile_names.names[profile.userid()] = profile.name();
  PublishRoster(input.generation);
  const auto  own      = std::ranges::find_if(
      profiles, [&input](const pb::UserProfile& profile) { return profile.userid() == input.user_id; });
  // A member list from before the player changed alliance is not the new alliance's.
  if (own != profiles.end() && own_alliance.generation == input.generation && own_alliance.id != 0
      && own_alliance.id != own->allianceid()) {
    roster       = {};
    member_facts = {};
  }
  auto& facts = FactsOf(input.generation);
  for (const auto& profile : profiles)
    facts.players[profile.userid()].update({{"level", profile.level()}, {"power", profile.militarymight()}});
  if (!profiles.empty())
    facts.read["profile"] = UnixSeconds();
  if (own == profiles.end()) {
    PublishMemberActivity(input.generation);
    return;
  }
  own_alliance = {input.generation, own->allianceid()};
  OwnAllianceListed(input.generation, own->allianceid());
  RecordSet records;
  records[input.user_id] = {{"uid", input.user_id},
                            {"level", input.level},
                            {"xp", own->xp()},
                            {"military_might", own->militarymight()},
                            {"planetary_base_unlocked", own->planetarybaseunlocked()}};
  Publish(Stream::kProfile, std::move(records), input.generation, Update::kFull);
  // Territories may have been read before the own alliance was known.
  PublishTerritories(input.generation);
  PublishRoster(input.generation);
  PublishMemberActivity(input.generation);
}

// Every category is parsed and stored, and each target filters what it receives at delivery: a target or category
// switched on by a settings reload then gets the current state at once, not after the next login. Battle logs are
// the exception, because processing their headers downloads every journal.
Processor ProcessorFor(EntityGroup::Kind kind)
{
  const auto route = std::ranges::find(kRoutes, kind, &Route::type);
  if (route == std::end(kRoutes))
    return nullptr;
  return !route->battle_logs || Config::Sync::Get()->options.battlelogs ? route->process : nullptr;
}
} // namespace data_sync
