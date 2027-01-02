// Production encoders against independent wire fixtures, and delivery against controlled HTTP outcomes and time.
// Check throws instead of asserting, so one run reports every failing case.

#include "file.h"
#include "sync/battle_files.h"
#include "sync/journal.h"
#include "sync/proto_json.h"
#include "sync/sync.h"

#include <Digit.PrimePlatform.Content.pb.h>
#include <Digit.PrimePlatform.Models.pb.h>
#include <Digit.PrimeServer.Models.pb.h>
#include <stfc.sync.pb.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>

struct CountedLogValue {
  int* formats;
};
template <> struct fmt::formatter<CountedLogValue> : fmt::formatter<std::string_view> {
  auto format(const CountedLogValue& value, fmt::format_context& context) const
  {
    ++*value.formats;
    return fmt::formatter<std::string_view>::format("record", context);
  }
};

using nlohmann::json;
namespace game    = Digit::PrimeServer::Models;
namespace content = Digit::PrimePlatform::Content;
namespace
{
using namespace data_sync;
RecordStore          store;
auto                 settings = std::make_shared<Config::Sync>();
std::vector<int64_t> rereads;
int                  requeued = 0;
Clock::time_point    now{};
SyncTargetConfig     Options()
{
  SyncTargetConfig config;
  config.url = "http://example.invalid";
  for (const auto& option : SyncOptions)
    config.*option.option = true;
  return config;
}
void Check(bool ok, const char* message)
{
  if (!ok)
    throw std::runtime_error(message);
}
Delivery Target()
{
  Delivery target;
  target.Configure(Options());
  return target;
}
Upload Take(Delivery& target)
{
  auto upload = target.Next(store, now);
  Check(upload.has_value(), "expected a pending upload");
  return std::move(*upload);
}
json Send(Delivery& target)
{
  auto upload  = Take(target);
  auto records = upload.Records();
  target.Complete(std::move(upload), true, store.Generation(), now);
  return records;
}
template <typename Message> void Process(EntityGroup::Kind kind, const Message& message)
{
  const auto process = ProcessorFor(kind);
  Check(process != nullptr, "processor available");
  process({store.Generation(), message.SerializeAsString()});
}
void Slots()
{
  auto              target = Target();
  game::EntitySlots slots;
  auto*             slot = slots.add_entityslots_();
  slot->set_id(17);
  slot->set_slotspecid(9);
  slot->mutable_slotitemid()->set_value(42);
  slot->set_slottype(game::SLOTTYPE_CONSUMABLE);
  slot->mutable_consumableslotparams()->mutable_expirytime()->set_seconds(100);
  Process(EntityGroup::Kind::EntitySlots, slots);
  Check(Send(target)
            == json::parse(
                R"([{"type":"slot","sid":17,"slot_type":0,"spec_id":9,"item_id":42,"params":{"expiry_time":100}}])"),
        "consumable wire fixture");
  Process(EntityGroup::Kind::EntitySlots, slots);
  Check(!target.Next(store, now), "unchanged slot is not uploaded again");
  slot->mutable_consumableslotparams()->mutable_expirytime()->set_seconds(200);
  Process(EntityGroup::Kind::EntitySlots, slots);
  Check(Send(target)[0]["params"]["expiry_time"] == 200, "expiry changes with the same item id are uploaded");
  ProcessRealtimeSlot(
      {store.Generation(),
       R"({"slot_id":17,"slot_type":0,"slot_spec_id":9,"slot_item_id":42,"consumable_slot_params":{"expiry_time":"1970-01-01T00:03:20Z"}})"});
  Check(!target.Next(store, now), "protobuf and realtime expiry encode identical records");
  ProcessRealtimeSlot(
      {store.Generation(),
       R"({"slot_id":17,"slot_type":0,"slot_spec_id":9,"slot_item_id":42,"consumable_slot_params":{"expiry_time":"1970-01-01T00:05:00Z"}})"});
  Check(Send(target)[0]["params"]["expiry_time"] == 300, "realtime expiry change is uploaded");
  ProcessRealtimeSlot({store.Generation(), "not JSON"});
  Check(!target.Next(store, now), "malformed JSON cannot change state");
}
void Presets()
{
  auto              target = Target();
  game::EntitySlots slots;
  auto*             slot = slots.add_entityslots_();
  slot->set_id(7);
  slot->set_slotspecid(3);
  slot->set_slottype(game::SLOTTYPE_FLEETPRESET);
  auto* preset = slot->mutable_fleetpresetslotparams();
  preset->set_name("Raid");
  preset->set_order(2);
  auto* setup = preset->add_setups();
  setup->set_drydockid(1);
  setup->add_shipids(99);
  setup->add_officerids(4);
  setup->add_officerids(5);
  Process(EntityGroup::Kind::EntitySlots, slots);
  Check(
      Send(target)
          == json::parse(
              R"([{"type":"slot","sid":7,"slot_type":7,"spec_id":3,"item_id":null,"params":{"name":"Raid","order":2,"setup":[{"drydock_id":1,"ship_id":99,"officer_ids":[4,5]}]}}])"),
      "fleet preset wire fixture");
  ProcessRealtimeSlot(
      {store.Generation(),
       R"({"slot_id":7,"slot_type":7,"slot_spec_id":3,"slot_item_id":null,"fleet_preset_slot_params":{"name":"Raid","order":2,"setups":[{"d":1,"s":[99],"o":[4,5]}]}})"});
  Check(!target.Next(store, now), "fleet preset transports agree");
}
void SlotTransports()
{
  auto              target = Target();
  game::EntitySlots slots;
  auto*             preset = slots.add_entityslots_();
  preset->set_id(1);
  preset->set_slotspecid(10);
  preset->set_slottype(game::SLOTTYPE_OFFICERPRESET);
  preset->mutable_officerpresetslotparams()->set_name("Mining");
  preset->mutable_officerpresetslotparams()->set_order(1);
  preset->mutable_officerpresetslotparams()->add_officerids(4);
  preset->mutable_officerpresetslotparams()->add_officerids(5);
  auto* commander = slots.add_entityslots_();
  commander->set_id(2);
  commander->set_slotspecid(11);
  commander->set_slottype(game::SLOTTYPE_FLEETCOMMANDER);
  commander->mutable_fleetcommanderslotparams()->set_order(3);
  auto* skill = slots.add_entityslots_();
  skill->set_id(3);
  skill->set_slotspecid(12);
  skill->set_slottype(game::SLOTTYPE_SELECTABLESKILL);
  skill->mutable_selectableskillslotparams()->mutable_cooldownexpiration()->set_seconds(300);
  auto* tech = slots.add_entityslots_();
  tech->set_id(4);
  tech->set_slotspecid(13);
  tech->set_slottype(game::SLOTTYPE_FORBIDDENTECH);
  tech->mutable_forbiddentechslotparams()->set_ownerid(6);
  tech->mutable_forbiddentechslotparams()->set_tier(2);
  tech->mutable_forbiddentechslotparams()->set_level(7);
  auto* worker = slots.add_entityslots_();
  worker->set_id(5);
  worker->set_slottype(game::SLOTTYPE_WORKER);
  Process(EntityGroup::Kind::EntitySlots, slots);
  Check(
      Send(target)
          == json::parse(
              R"([{"type":"slot","sid":1,"slot_type":2,"spec_id":10,"item_id":null,"params":{"name":"Mining","order":1,"officer_ids":[4,5]}},
                  {"type":"slot","sid":2,"slot_type":3,"spec_id":11,"item_id":null,"params":{"order":3}},
                  {"type":"slot","sid":3,"slot_type":4,"spec_id":12,"item_id":null,"params":{"cooldown_expiration":300}},
                  {"type":"slot","sid":4,"slot_type":6,"spec_id":13,"item_id":null,"params":{"owner_id":6,"tier":2,"level":7}}])"),
      "slot parameter wire fixtures, without unsupported slot types");
  const char* realtime[] = {
      R"({"slot_id":1,"slot_type":2,"slot_spec_id":10,"slot_item_id":null,"officer_preset_slot_params":{"name":"Mining","order":1,"officer_ids":[4,5]}})",
      R"({"slot_id":2,"slot_type":3,"slot_spec_id":11,"fleet_commander_slot_params":{"order":3}})",
      R"({"slot_id":3,"slot_type":4,"slot_spec_id":12,"selectable_skill_slot_params":{"cooldown_expiration":"1970-01-01T00:05:00Z"}})",
      R"({"slot_id":4,"slot_type":6,"slot_spec_id":13,"forbidden_tech_slot_params":{"owner_id":6,"tier":2,"level":7}})",
      R"({"slot_id":5,"slot_type":1,"slot_spec_id":0})",
  };
  for (const auto* payload : realtime)
    ProcessRealtimeSlot({store.Generation(), payload});
  Check(!target.Next(store, now), "every realtime slot type encodes the protobuf record");
  ProcessRealtimeSlot({store.Generation(), R"({"slot_id":2,"slot_type":3,"slot_spec_id":11,"slot_item_id":8})"});
  Check(Send(target)
            == json::parse(R"([{"type":"slot","sid":2,"slot_type":3,"spec_id":11,"item_id":8,"params":null}])"),
        "a realtime slot without parameters has null params");
  ProcessRealtimeSlot(
      {store.Generation(),
       R"({"slot_id":3,"slot_type":4,"slot_spec_id":12,"selectable_skill_slot_params":{"cooldown_expiration":"soon"}})"});
  Check(Send(target)[0]["params"] == json::parse(R"({"cooldown_expiration":null})"),
        "an unreadable realtime timestamp is null");
}
void AwayAndEmerald()
{
  auto                         target = Target();
  game::AwayAssignmentInstance away;
  away.set_id(4);
  (*away.mutable_officerids())[3]                                = 30;
  (*away.mutable_officerids())[1]                                = 10;
  (*away.mutable_officerids())[2]                                = 0;
  (*away.mutable_parameters()->mutable_criticaltraitscores())[9] = 5;
  (*away.mutable_parameters()->mutable_criticaltraitscores())[7] = 6;
  Process(EntityGroup::Kind::AwayAssignmentsInstance, away);
  const auto records = Send(target);
  Check(records.size() == 1 && records[0]["aid"] == 4 && records[0]["officer_ids"] == json::parse("[10,30]")
            && records[0]["critical_trait_scores"] == json::parse(R"([{"tid":7,"score":6},{"tid":9,"score":5}])"),
        "away assignment lists go out in key order without empty slots");
  game::AllianceGamePropertiesResponse properties;
  auto*                                other = properties.add_properties();
  other->set_propertyname("other");
  other->add_valuelist("99");
  auto* tiers = properties.add_properties();
  tiers->set_propertyname("claimed_loyalty_tiers");
  tiers->add_valuelist("2");
  tiers->add_valuelist("x");
  tiers->add_valuelist("5");
  Process(EntityGroup::Kind::AllianceGetGameProperties, properties);
  Check(Send(target) == json::parse(R"([{"type":"emerald_chain","level":5}])"), "emerald chain wire fixture");
  game::AllianceGamePropertiesResponse unclaimed;
  unclaimed.add_properties()->set_propertyname("claimed_loyalty_tiers");
  Process(EntityGroup::Kind::AllianceGetGameProperties, unclaimed);
  Check(Send(target) == json::parse(R"([{"type":"emerald_chain","level":-1}])"), "no claimed tier is level -1");
}
void MissionRequirements()
{
  auto                       target = Target();
  game::MissionSpecsResponse specs;
  auto*                      gated = specs.add_missionspecs();
  gated->set_id(20);
  auto* requirement = gated->add_acceptancerequirements();
  requirement->set_type(game::MISSIONREQUIREMENTTYPE_SPREVIOUSLYCOMPLETEDMISSION);
  requirement->mutable_previouslycompletedmissionparams()->set_value(10);
  auto* ungated = specs.add_missionspecs();
  ungated->set_id(21);
  Process(EntityGroup::Kind::MissionSpecs, specs);
  Delivery missions_only;
  auto     options             = Options();
  options.mission_requirements = false;
  missions_only.Configure(options);
  Check(!missions_only.Next(store, now), "mission requirements are opt-in, not part of missions");
  Check(
      Send(target)
          == json::parse(
              R"([{"type":"mission_requirement","mid":20,"req":[{"t":3,"v":10}]},{"type":"mission_requirement","mid":21,"req":[]}])"),
      "mission requirement wire fixture, empty list kept");
  Process(EntityGroup::Kind::MissionSpecs, specs);
  Check(!target.Next(store, now), "unchanged mission specs are not uploaded again");
  auto* range = ungated->add_acceptancerequirements();
  range->set_type(game::MISSIONREQUIREMENTTYPE_SPLAYERLEVELRANGE);
  range->mutable_playerlevelrangeparams()->set_minvalue(5);
  range->mutable_playerlevelrangeparams()->set_maxvalue(60);
  Process(EntityGroup::Kind::MissionSpecs, specs);
  Check(Send(target) == json::parse(R"([{"type":"mission_requirement","mid":21,"req":[{"t":7,"min":5,"max":60}]}])"),
        "a changed requirement list is sent again, alone");
  game::NodeMissionsResponse node;
  auto*                      entered = node.add_missionspecs();
  entered->set_id(22);
  auto* component = entered->add_acceptancerequirements();
  component->set_type(game::MISSIONREQUIREMENTTYPE_SCOMPONENTVALUE);
  component->mutable_componentvalueparams()->set_type("warp");
  component->mutable_componentvalueparams()->set_value(14.364f);
  Process(EntityGroup::Kind::NodeMissions, node);
  Check(Send(target)
            == json::parse(R"([{"type":"mission_requirement","mid":22,"req":[{"t":6,"c":"warp","v":14.364}]}])"),
        "a system's mission specs are sent, floats in shortest form");
  Check(store.Contains(Stream::kMissionRequirements, 20) && store.Contains(Stream::kMissionRequirements, 21),
        "and merge with the login specs instead of replacing them");
}
void Snapshots()
{
  auto                   target = Target();
  game::OfficersResponse officers;
  auto*                  officer = officers.add_officers();
  officer->set_id(8);
  officer->set_rankindex(2);
  officer->set_level(10);
  officer->set_shardcount(15);
  Process(EntityGroup::Kind::Officers, officers);
  Check(Send(target) == json::parse(R"([{"type":"officer","oid":8,"rank":2,"level":10,"shard_count":15}])"),
        "officer wire fixture");
  game::ResourcesResponse resources;
  auto*                   resource = resources.add_resources();
  resource->set_id(3);
  resource->set_currentamount(100);
  Process(EntityGroup::Kind::Resources, resources);
  auto upload = Take(target);
  Check(upload.first_sync, "initial resources use the full-sync header");
  Check(upload.Records() == json::parse(R"([{"type":"resource","rid":3,"amount":100}])"), "resource wire fixture");
  target.Complete(std::move(upload), true, store.Generation(), now);
  ProcessorFor(EntityGroup::Kind::Json)(
      {store.Generation(),
       R"({"resources":{"3":{"current_amount":100}},"starbase_modules":{"x":{"id":4,"level":9}}})"});
  Check(Send(target) == json::parse(R"([{"type":"module","bid":4,"level":9}])"),
        "JSON modules share the canonical encoder");
  Check(!target.Next(store, now), "JSON and protobuf resources share one cursor");
  auto second = Target();
  Check(Take(second).Records().size() > 0, "new target receives unchanged cached state");
}
void EmptyAndRemoved()
{
  auto                            target = Target();
  game::GlobalActiveBuffsResponse buffs;
  auto*                           buff = buffs.add_globalactivebuffs();
  buff->set_buffid(5);
  buff->set_level(2);
  Process(EntityGroup::Kind::GlobalActiveBuffs, buffs);
  Check(Send(target) == json::parse(R"([{"type":"buff","bid":5,"level":2,"expiry_time":null}])"), "buff wire fixture");
  buffs.clear_globalactivebuffs();
  Process(EntityGroup::Kind::GlobalActiveBuffs, buffs);
  Check(Send(target) == json::parse(R"([{"type":"expired_buff","bid":5}])"),
        "empty full response expires missing buffs");
  game::ActiveMissionsResponse active;
  Process(EntityGroup::Kind::ActiveMissions, active);
  Check(Send(target) == json::parse(R"([{"type":"active_mission","mid":null}])"), "empty active mission sentinel");
  game::AwayAssignmentUserListResponse away;
  Process(EntityGroup::Kind::AwayAssignmentsList, away);
  auto upload = Take(target);
  Check(upload.first_sync && upload.Records().empty(), "empty initial snapshot is delivered");
}
void Jobs()
{
  auto              target = Target();
  game::JobResponse jobs;
  auto*             job = jobs.add_jobs();
  job->set_uuid("job-1");
  job->set_type(game::JOBTYPE_RESEARCH);
  job->mutable_researchparams()->set_projectid(7);
  job->mutable_researchparams()->set_level(2);
  job->mutable_starttime()->set_seconds(100);
  job->set_duration(50);
  job->set_reductioninseconds(5);
  Process(EntityGroup::Kind::Jobs, jobs);
  auto records = Send(target);
  Check(
      records
          == json::parse(
              R"([{"type":"job","job_type":3,"uuid":"job-1","start_time":100,"duration":50,"reduction":5,"rid":7,"level":2}])"),
      "research job wire fixture");
  job->set_reductioninseconds(20);
  Process(EntityGroup::Kind::Jobs, jobs);
  Check(Send(target)[0]["reduction"] == 20, "job speedups update the existing record");
  job->mutable_starttime()->set_seconds(120);
  job->set_duration(80);
  Process(EntityGroup::Kind::Jobs, jobs);
  const auto timing = Send(target);
  Check(timing[0]["start_time"] == 120 && timing[0]["duration"] == 80,
        "existing jobs re-emit changed start time and duration");
  jobs.clear_jobs();
  Process(EntityGroup::Kind::Jobs, jobs);
  Check(Send(target) == json::parse(R"([{"type":"completed_job","uuid":"job-1"}])"), "job completion wire fixture");
}
void HavenRecovery()
{
  auto       target  = Target();
  const auto process = ProcessorFor(EntityGroup::Kind::PlanetaryBaseData);
  process({store.Generation(), "\xff"});
  Check(!target.Next(store, now), "invalid protobuf publishes nothing");
  game::PlanetaryBase haven;
  Process(EntityGroup::Kind::PlanetaryBaseData, haven);
  Check(!target.Next(store, now), "an empty Haven list publishes nothing");
  (*haven.mutable_pieces())[8] = 2;
  Process(EntityGroup::Kind::PlanetaryBaseData, haven);
  Check(Send(target) == json::parse(R"([{"type":"haven_pieces","sid":8,"count":2}])"),
        "valid Haven pieces after parse failure are delivered");
  (*haven.mutable_pieces())[8] = 3;
  Process(EntityGroup::Kind::PlanetaryBaseData, haven);
  Check(Send(target)[0]["count"] == 3, "Haven piece updates are delivered");

  game::PlanetaryMapData map;
  auto&                  building = (*map.mutable_buildings())[5];
  building.set_specid(8);
  building.set_level(2);
  building.set_status(1);
  building.set_position(42);
  Process(EntityGroup::Kind::PlanetaryMapData, map);
  Check(Send(target) == json::parse(R"([{"type":"haven","id":5,"sid":8,"level":2,"status":1,"position":42}])"),
        "Haven buildings include their map identity, status and position");
  building.set_position(99);
  Process(EntityGroup::Kind::PlanetaryMapData, map);
  Check(Send(target)[0]["position"] == 99, "moving a Haven building updates its record");
  Process(EntityGroup::Kind::PlanetaryMapData, map);
  Check(!target.Next(store, now), "unchanged Haven buildings are suppressed");

  game::PlanetaryMapResponse response;
  *response.mutable_mapdata() = map;
  (*response.mutable_mapdata()->mutable_buildings())[5].set_level(3);
  response.set_owneruserid("other");
  const auto process_map = ProcessorFor(EntityGroup::Kind::PlanetaryMapResponse);
  Check(process_map != nullptr, "Haven map response processor exists");
  process_map({store.Generation(), response.SerializeAsString(), "local"});
  Check(!target.Next(store, now), "another player's Haven map is ignored");
  response.set_owneruserid("local");
  process_map({store.Generation(), response.SerializeAsString()});
  Check(!target.Next(store, now), "owned maps require a captured local identity");
  process_map({store.Generation(), response.SerializeAsString(), "local"});
  Check(Send(target)[0]["level"] == 3, "local player's Haven response is delivered");
}
void ShipTolerance()
{
  auto       target = Target();
  const auto apply  = [](int hull, double progress) {
    store.Apply(Stream::kShips, {{1,
                                  {{"psid", 1},
                                   {"hull_id", hull},
                                   {"tier", 2},
                                   {"level", 5},
                                   {"level_percentage", progress},
                                   {"components", json::array({3})}}}});
  };
  apply(9, 10.0);
  Send(target);
  apply(9, 10.005);
  Check(!target.Next(store, now), "ship progress tolerance is retained");
  apply(10, 10.005);
  Check(Send(target)[0]["hull_id"] == 10, "hull change is not hidden by progress tolerance");
  apply(10, 10.03);
  Check(Send(target)[0]["level_percentage"] == 10.03, "meaningful progress change is uploaded");
}
void RetryAndCoalescing()
{
  auto target = Target();
  store.Apply(Stream::kResources, {{3, {{"rid", 3}, {"amount", 100}}}}, Update::kFull);
  auto       upload = Take(target);
  const auto old    = upload.Records();
  target.Complete(std::move(upload), false, store.Generation(), now);
  Check(!target.Next(store, now), "failed upload backs off");
  now += std::chrono::seconds(1);
  upload = Take(target);
  Check(upload.first_sync && upload.Records() == old, "retry retains the initial-sync marker and record");
  target.Complete(std::move(upload), false, store.Generation(), now);
  for (int i = 0; i < 1000; ++i)
    store.Apply(Stream::kResources, {{3, {{"rid", 3}, {"amount", i}}}}, Update::kFull);
  now += std::chrono::seconds(2);
  upload = Take(target);
  Check(upload.Records().size() == 1 && upload.Records()[0]["amount"] == 999,
        "updates coalesce without a dropping upload queue");
  target.Complete(std::move(upload), true, store.Generation(), now);
  Check(!target.Next(store, now), "successful upload advances only that target");
  auto second = Target();
  Check(Take(second).Records()[0]["amount"] == 999, "targets acknowledge independently");
}
void AmbiguousRemoval()
{
  auto target = Target();
  store.Apply(Stream::kJobs, {}, Update::kReplace);
  Send(target);
  store.Apply(Stream::kJobs, {{"j", {{"uuid", "j"}}}}, Update::kReplace);
  auto upload = Take(target);
  target.Complete(std::move(upload), false, store.Generation(), now);
  store.Apply(Stream::kJobs, {}, Update::kReplace);
  now += std::chrono::seconds(1);
  Check(Send(target) == json::parse(R"([{"type":"completed_job","uuid":"j"}])"),
        "timeout after a possible server write still emits removal");
  Check(!target.Next(store, now), "removal is acknowledged once");
}
void EmptyBaselines()
{
  for (const auto stream : {Stream::kJobs, Stream::kBuffs, Stream::kInventory}) {
    store.Reset();
    auto target = Target();
    store.Apply(stream, {}, Update::kReplace);
    auto upload = Take(target);
    Check(upload.first_sync && upload.Records().empty(), "empty initial lists still establish a baseline");
    target.Complete(std::move(upload), true, store.Generation(), now);
    Check(!target.Next(store, now), "acknowledged empty baselines stop uploading");
    store.Reset();
    store.Apply(stream, {}, Update::kReplace);
    Check(Take(target).first_sync, "a new session resends an empty baseline");
  }
}
void AcknowledgedAndUncertainRemovals()
{
  auto target = Target();
  store.Apply(Stream::kJobs, {{20, {{"uuid", 20}}}}, Update::kReplace);
  Send(target);
  store.Apply(Stream::kJobs, {{10, {{"uuid", 10}}}, {20, {{"uuid", 20}}}}, Update::kReplace);
  auto upload = Take(target);
  target.Complete(std::move(upload), false, store.Generation(), now);
  store.Apply(Stream::kJobs, {}, Update::kReplace);
  now += std::chrono::seconds(1);
  const auto removals = Send(target);
  Check(removals.size() == 2, "acknowledged and uncertain records are each removed once");
  for (const auto& record : removals)
    Check(record["type"] == "completed_job" && (record["uuid"] == 10 || record["uuid"] == 20),
          "both removal sources preserve their wire identity");
  Check(removals[0]["uuid"] != removals[1]["uuid"], "removal sources are disjoint");
  Check(!target.Next(store, now), "successful removal clears both cursor maps");
}
void InFlightUpdates()
{
  auto target = Target();
  store.Apply(Stream::kResources, {{3, {{"rid", 3}, {"amount", 100}}}}, Update::kFull);
  auto upload = Take(target);
  store.Apply(Stream::kResources, {{3, {{"rid", 3}, {"amount", 200}}}}, Update::kFull);
  target.Complete(std::move(upload), true, store.Generation(), now);
  Check(Send(target)[0]["amount"] == 200, "an in-flight acknowledgement cannot swallow a newer update");
  store.Apply(Stream::kResources, {{3, {{"rid", 3}, {"amount", 300}}}}, Update::kFull);
  upload = Take(target);
  target.Complete(std::move(upload), false, store.Generation(), now);
  store.Apply(Stream::kResources, {{3, {{"rid", 3}, {"amount", 200}}}}, Update::kFull);
  now += std::chrono::seconds(1);
  Check(Send(target)[0]["amount"] == 200, "after a timeout a reverted value must repair the possibly committed write");
  Check(!target.Next(store, now), "successful repair stops retries");
}
void RemovalBacklog()
{
  auto target = Target();
  store.Apply(Stream::kJobs, {}, Update::kReplace);
  Send(target);
  for (int id = 0; id <= 1024; ++id) {
    store.Apply(Stream::kJobs, {{id, {{"uuid", id}}}}, Update::kReplace);
    auto upload = Take(target);
    target.Complete(std::move(upload), false, store.Generation(), now);
    now += std::chrono::seconds(60);
  }
  store.Apply(Stream::kJobs, {{1025, {{"uuid", 1025}}}}, Update::kReplace);
  auto upload = Take(target);
  Check(!upload.first_sync && upload.Records().size() == 1024,
        "removal backlog remains bounded without discarding removals");
  for (const auto& record : upload.Records())
    Check(record["type"] == "completed_job" && record["uuid"] != 1024,
          "entities never introduced to the target need no removal");
  target.Complete(std::move(upload), true, store.Generation(), now);
  Check(Send(target)[0]["uuid"] == 1025, "delivery resumes the latest state once removals are acknowledged");
  Check(!target.Next(store, now), "no blocked update was falsely acknowledged");
}
void LargeBaseline()
{
  auto      target = Target();
  RecordSet jobs;
  for (int id = 0; id < 2500; ++id)
    jobs[id] = {{"uuid", id}};
  store.Apply(Stream::kJobs, std::move(jobs), Update::kReplace);
  auto upload = Take(target);
  Check(!upload.first_sync && upload.Records().size() == 1024, "a bounded partial upload cannot claim a full baseline");
  target.Complete(std::move(upload), true, store.Generation(), now);
  upload = Take(target);
  Check(!upload.first_sync && upload.snapshot.size() == 2048,
        "acknowledged entities do not consume the uncertain-write budget");
  target.Complete(std::move(upload), true, store.Generation(), now);
  upload = Take(target);
  Check(upload.first_sync && upload.Records().size() == 2500, "the complete baseline eventually includes every entity");
  target.Complete(std::move(upload), true, store.Generation(), now);
  Check(!target.Next(store, now), "the complete baseline is acknowledged only after delivery");
}
void DeltaBeforeBaseline()
{
  auto                         target = Target();
  game::ResourcesDeltaResponse delta;
  auto*                        resource = delta.add_resources();
  resource->set_id(7);
  resource->set_amount(50);
  Process(EntityGroup::Kind::ResourcesDelta, delta);
  auto upload = Take(target);
  Check(!upload.first_sync, "a resource delta cannot claim to be a complete baseline");
  target.Complete(std::move(upload), true, store.Generation(), now);
  game::ResourcesResponse baseline;
  auto*                   full = baseline.add_resources();
  full->set_id(7);
  full->set_currentamount(50);
  full = baseline.add_resources();
  full->set_id(8);
  full->set_currentamount(60);
  Process(EntityGroup::Kind::Resources, baseline);
  upload = Take(target);
  Check(upload.first_sync && upload.Records().size() == 2,
        "the first full list includes previously acknowledged deltas");
}
void ConfigurationAndSession()
{
  auto target = Target();
  store.Apply(Stream::kResources, {{3, {{"rid", 3}, {"amount", 100}}}}, Update::kFull);
  auto upload   = Take(target);
  auto options  = Options();
  options.token = "new-account";
  target.Configure(options);
  target.Complete(std::move(upload), true, store.Generation(), now);
  upload = Take(target);
  Check(upload.first_sync, "old configuration acknowledgement is rejected");
  target.Complete(std::move(upload), true, store.Generation(), now);
  options.resources = false;
  target.Configure(options);
  Check(!target.Next(store, now), "disabled category produces no upload");
  options.resources = true;
  target.Configure(options);
  upload = Take(target);
  Check(upload.first_sync, "re-enabled category receives a baseline");
  const auto old_generation = store.Generation();
  store.Reset();
  target.Complete(std::move(upload), true, store.Generation(), now);
  Publish(Stream::kResources, {{3, {{"rid", 3}, {"amount", 999}}}}, old_generation, Update::kFull);
  Check(!target.Next(store, now), "old queued work cannot populate a new session");
  Publish(Stream::kResources, {{3, {{"rid", 3}, {"amount", 200}}}}, store.Generation(), Update::kFull);
  upload = Take(target);
  Check(upload.first_sync && upload.Records()[0]["amount"] == 200, "new session starts with its own baseline");
}
void SyncLogging()
{
  const auto previous_level   = spdlog::get_level();
  const auto previous_logging = settings->logging, previous_debug = settings->debug;
  int        formats = 0;
  settings->logging = settings->debug = true;
  spdlog::set_level(spdlog::level::off);
  logging::Error("TEST", "target", "{}", CountedLogValue{&formats});
  logging::Debug("TEST", "target", "{}", CountedLogValue{&formats});
  logging::Trace("TEST", "target", "{}", CountedLogValue{&formats});
  const bool skipped = formats == 0;
  formats            = 0;
  spdlog::set_level(spdlog::level::trace);
  settings->logging = false;
  logging::Error("TEST", "target", "{}", CountedLogValue{&formats});
  settings->logging = true;
  settings->debug   = false;
  logging::Debug("TEST", "target", "{}", CountedLogValue{&formats});
  logging::Trace("TEST", "target", "{}", CountedLogValue{&formats});
  const bool gated = formats == 0;
  formats          = 0;
  logging::Error("TEST", "target", "{}", CountedLogValue{&formats});
  settings->debug = true;
  logging::Debug("TEST", "target", "{}", CountedLogValue{&formats});
  logging::Trace("TEST", "target", "{}", CountedLogValue{&formats});
  spdlog::set_level(previous_level);
  settings->logging = previous_logging;
  settings->debug   = previous_debug;
  Check(skipped, "globally disabled sync logs do not format their arguments");
  Check(gated, "sync logging and debug flags still suppress formatting");
  Check(formats == 3, "enabled sync messages format once");
}
void BattlesAndFairness()
{
  auto target = Target();
  for (int i = 1; i <= 305; ++i)
    store.Apply(Stream::kBattles, {{i, {{"journal", {{"id", i}}}, {"names", json::object()}}}});
  Check(!store.Contains(Stream::kBattles, 1) && store.Contains(Stream::kBattles, 305),
        "recent journals have a 300-record bound");
  store.Apply(Stream::kResources, {{1, {{"rid", 1}, {"amount", 7}}}}, Update::kFull);
  auto upload = Take(target);
  Check(upload.Records().size() == 1, "journals retain one-record request batches");
  target.Complete(std::move(upload), false, store.Generation(), now);
  upload = Take(target);
  Check(upload.stream == Stream::kResources, "unavailable journal category cannot starve resource uploads");
  target.Complete(std::move(upload), true, store.Generation(), now);
  now += std::chrono::seconds(1);
  for (int id = 6; id <= 305; ++id)
    Check(Send(target)[0]["journal"]["id"] == id, "each cached journal is acknowledged independently");
  Check(!target.Next(store, now), "journal delivery stops after acknowledgement");
  store.Apply(Stream::kBattles, {{306, {{"journal", {{"id", 306}}}, {"names", json::object()}}}});
  Check(Send(target)[0]["journal"]["id"] == 306, "pruning old journal cursors cannot suppress new journals");
  auto second = Target();
  Check(Send(second)[0]["journal"]["id"] == 7, "a new target receives the retained journals");
}
void FleetTransitions()
{
  auto       target = Target();
  const auto change = [](int sequence, const char* state, bool snapshot = false) {
    store.Apply(Stream::kFleets,
                {{json::array({sequence, snapshot}),
                  json::array({{{"fid", 5}, {"slot", 0}, {"state_name", state}, {"src", "client"}}})}});
  };
  change(1, "Mining");
  change(2, "Docked");
  change(3, "Repairing");
  auto upload = Take(target);
  Check(!upload.first_sync
            && upload.Records()
                   == json::parse(R"([{"type":"fleet","fid":5,"slot":0,"state_name":"Mining","src":"client"}])"),
        "client fleet wire fixture");
  target.Complete(std::move(upload), false, store.Generation(), now);
  Check(!target.Next(store, now), "a failed fleet change backs off");
  now += std::chrono::seconds(1);
  Check(Send(target)[0]["state_name"] == "Mining", "a failed fleet change is retried before later ones");
  Check(Send(target)[0]["state_name"] == "Docked", "changes to one fleet are not merged");
  Check(Send(target)[0]["state_name"] == "Repairing", "every fleet change is delivered in order");
  Check(!target.Next(store, now), "fleet delivery stops after acknowledgement");
  change(4, "Repairing", true);
  upload = Take(target);
  Check(upload.first_sync && upload.Records().size() == 1, "a fleet snapshot uses the full-sync header");
  target.Complete(std::move(upload), true, store.Generation(), now);
  auto second = Target();
  Check(Send(second)[0]["state_name"] == "Mining", "a new target receives the retained fleet changes");
  for (int sequence = 5; sequence <= 305; ++sequence)
    change(sequence, "Docked");
  Check(!store.Contains(Stream::kFleets, json::array({5, false}))
            && store.Contains(Stream::kFleets, json::array({6, false})),
        "fleet changes have a 300-entry bound");
}
void DeployedFleets()
{
  auto target = Target();
  rereads.clear();
  game::MyDeployedFleetsResponse response;
  auto&                          fleet = (*response.mutable_fleets())[5];
  fleet.set_state(game::DEPLOYEDFLEETSTATE_DOCKED);
  fleet.set_nodeid(77);
  fleet.add_hullids(3005922948);
  fleet.mutable_nodeaddress()->set_system(1234);
  (*fleet.mutable_stats())[game::CLIENTMODIFIERTYPE_MODCARGOCAPACITY]                                 = 1500;
  (*fleet.mutable_attributes())[game::CLIENTMODIFIERTYPE_FLEETSTRENGTH]                               = 14.364f;
  (*(*fleet.mutable_shipstats())[9].mutable_shipattributes_())[game::CLIENTMODIFIERTYPE_MODHULLHPMAX] = 1000;
  auto& damage =
      (*(*fleet.mutable_shipattributes())[9].mutable_shipattributes_())[game::CLIENTMODIFIERTYPE_SHIPHULLDAMAGE];
  damage = 250;
  fleet.set_pursuedbynum(2);
  Process(EntityGroup::Kind::MyDeployedFleets, response);
  auto records = Send(target);
  Check(records.size() == 1 && records[0]["t"].is_number_integer(), "server fleet records carry their read time");
  records[0].erase("t");
  Check(
      records
          == json::parse(
              R"([{"type":"fleet","fid":5,"src":"server","server_state":5,"server_state_name":"OnNode","node_id":77,"hull_id":3005922948,"system_id":1234,"hull_hp":750,"hull_max":1000,"cargo_cap":1500,"strength":14.364,"pursued_by":2}])"),
      "server fleet wire fixture");
  Check(rereads == std::vector<int64_t>{5}, "a changed deployed fleet is re-read");
  Process(EntityGroup::Kind::MyDeployedFleets, response);
  Check(!target.Next(store, now) && rereads.size() == 1, "an unchanged deployed fleet is neither sent nor re-read");
  damage = 400;
  Process(EntityGroup::Kind::MyDeployedFleets, response);
  Check(Send(target)[0]["hull_hp"] == 600 && rereads.size() == 2, "a changed deployed fleet is sent and re-read");
  const auto departed = fleet;
  response.clear_fleets();
  Process(EntityGroup::Kind::MyDeployedFleets, response);
  Check(!target.Next(store, now) && rereads.size() == 3, "a departed fleet sends nothing and is re-read");
  (*response.mutable_fleets())[5] = departed;
  Process(EntityGroup::Kind::MyDeployedFleets, response);
  Check(Send(target)[0]["fid"] == 5, "a returning fleet is sent again");
}
void RepairJobs()
{
  auto target = Target();
  rereads.clear();
  game::JobResponse jobs;
  auto*             job = jobs.add_jobs();
  job->set_uuid("repair-1");
  job->set_type(game::JOBTYPE_REPAIRFLEET);
  job->mutable_repairfleetparams()->set_fleetid(5);
  job->mutable_starttime()->set_seconds(100);
  job->set_duration(30);
  settings->options.fleets = false;
  Process(EntityGroup::Kind::Jobs, jobs);
  settings->options.fleets = true;
  Check(Send(target).empty() && rereads.empty(), "repair jobs are left out without fleet sync");
  Process(EntityGroup::Kind::Jobs, jobs);
  Check(
      Send(target)
          == json::parse(
              R"([{"type":"job","job_type":5,"uuid":"repair-1","start_time":100,"duration":30,"reduction":0,"fid":5}])"),
      "repair job wire fixture");
  Check(rereads == std::vector<int64_t>{5}, "a repair job re-reads its fleet");
}
void RetiredTarget()
{
  auto target = Target();
  store.Apply(Stream::kResources, {{3, {{"rid", 3}, {"amount", 100}}}}, Update::kFull);
  auto upload = Take(target);
  target.Retire();
  target.Complete(std::move(upload), true, store.Generation(), now);
  target.Configure(Options());
  Check(Take(target).first_sync, "an upload in flight when its target was retired acknowledges nothing");
}
void OnlyBattlesArePruned()
{
  for (int i = 1; i <= 305; ++i)
    store.Apply(Stream::kBattles, {{i, {{"journal", {{"id", i}}}}}});
  for (int i = 1; i <= 400; ++i)
    store.Apply(Stream::kResources, {{i, {{"rid", i}, {"amount", i}}}});
  Check(store.Contains(Stream::kResources, 1) && store.Contains(Stream::kResources, 400),
        "the journal bound does not prune other streams");
  Check(!store.Contains(Stream::kBattles, 5) && store.Contains(Stream::kBattles, 6),
        "the journal bound keeps the newest journals");
}
void UnwantedCategories()
{
  settings->options.officers   = false;
  settings->options.battlelogs = false;
  Check(ProcessorFor(EntityGroup::Kind::Officers) != nullptr,
        "a category no target wants is still stored, for a target that enables it later");
  Check(!ProcessorFor(EntityGroup::Kind::BattleResultHeaders), "battle logs are skipped while no target wants them");
  settings->options.officers   = true;
  settings->options.battlelogs = true;
  Check(ProcessorFor(EntityGroup::Kind::BattleResultHeaders) != nullptr, "and run once one does");
}
void Queues()
{
  BoundedQueue<int> queue{"test", 2};
  Check(!queue.Push(1) && !queue.Push(2), "a queue with room drops nothing");
  const auto dropped = queue.Push(3);
  Check(dropped == 1, "a full queue drops and returns its oldest entry");
  Check(queue.Pop() == 2 && queue.Pop() == 3, "the rest keep their order");
}
void NameCaches()
{
  const auto previous_ttl      = settings->resolver_cache_ttl;
  settings->resolver_cache_ttl = 300;
  NameCache<std::string, int> names;
  names.Store("a", 1, 2);
  Check(names.Find("a", 2) == 1, "a stored name is found in its session");
  Check(!names.Find("a", 1), "an older session's lookup finds nothing");
  names.Store("b", 2, 1);
  Check(!names.Find("b", 2), "an older session's late result is not stored");
  Check(!names.Find("a", 3) && names.Size() == 0, "a new session forgets the old names");
  for (size_t i = 0; i <= NameCache<std::string, int>::kCapacity; ++i)
    names.Store(std::to_string(i), static_cast<int>(i), 3);
  Check(names.Size() <= NameCache<std::string, int>::kCapacity, "the cache stays within its bound");
  settings->resolver_cache_ttl = 0;
  names.Store("c", 3, 3);
  Check(!names.Find("c", 3), "a zero TTL expires names at once");
  settings->resolver_cache_ttl = previous_ttl;
}
// Protobuf journals: a synthetic player-vs-NPC battle against the exact JSON journal shape, then bodies that
// must be refused. Values are invented; only their kinds matter.
std::string BattleReportBody(const game::JournalResponse& journal, int32_t type = game::EntityGroup::TYPE_BATTLEREPORT)
{
  game::ServiceResponse response;
  auto*                 group = response.add_entitygroups();
  group->set_type(static_cast<game::EntityGroup::Type>(type));
  group->set_group(journal.SerializeAsString());
  return response.SerializeAsString();
}
void StoreBattle(uint64_t id)
{ store.Apply(Stream::kBattles, {{id, {{"journal", {{"id", id}}}, {"names", json::object()}}}}); }
// Delivers whatever battle journals are pending, one per request, and returns the ids sent.
std::vector<uint64_t> SendBattles(Delivery& target)
{
  std::vector<uint64_t> sent;
  while (auto upload = target.Next(store, now)) {
    for (const auto& record : upload->Records())
      sent.push_back(record.at("journal").at("id").get<uint64_t>());
    target.Complete(std::move(*upload), true, store.Generation(), now);
  }
  return sent;
}
using Ids = std::vector<uint64_t>;
void AckedAcrossSessions()
{
  auto target = Target();
  StoreBattle(1);
  StoreBattle(2);
  Check(SendBattles(target) == Ids{1, 2}, "journals are sent in the session that fetched them");
  store.Reset();
  StoreBattle(1);
  StoreBattle(2);
  StoreBattle(3);
  Check(SendBattles(target) == Ids{3}, "an acknowledged journal is not sent again in a new session");

  // A failed upload is not recorded.
  auto second = Target();
  store.Reset();
  StoreBattle(5);
  auto upload = Take(second);
  second.Complete(std::move(upload), false, store.Generation(), now);
  Check(!second.Acked().Contains(5), "a failed upload is not recorded");
  store.Reset();
  StoreBattle(5);
  now += std::chrono::seconds(120);
  Check(SendBattles(second) == Ids{5}, "a journal that failed is sent in the next session");

  // A target without a record still gets everything.
  auto fresh = Target();
  store.Reset();
  StoreBattle(1);
  StoreBattle(2);
  StoreBattle(3);
  Check(SendBattles(fresh) == Ids{1, 2, 3}, "a second target without a record gets the journals");
  Check(SendBattles(target).empty(), "and the first still sends nothing");
}
void AckedEndpointChange()
{
  auto target = Target();
  StoreBattle(1);
  SendBattles(target);
  Check(target.Acked().Contains(1) && target.TakeAckedDirty() && !target.TakeAckedDirty(),
        "the record is marked dirty once");
  auto config  = target.Config();
  config.token = "another token";
  target.Configure(config);
  Check(target.Acked().Contains(1), "a new token keeps the record");
  config.url = "http://other.invalid";
  target.Configure(config);
  Check(!target.Acked().Contains(1) && target.Acked().Fingerprint() == UrlFingerprint("http://other.invalid"),
        "a new url drops the record");
  Check(target.TakeAckedDirty(), "and the loss is saved");
  store.Reset();
  StoreBattle(1);
  Check(SendBattles(target) == Ids{1}, "the new endpoint gets the journal");
  Check(UrlFingerprint("http://a.invalid") != UrlFingerprint("http://b.invalid") && UrlFingerprint("x").size() == 16,
        "fingerprints are 16 hex digits");
}
void AckedAdoption()
{
  AckedBattles stored;
  stored.Restore(UrlFingerprint("http://example.invalid"), {1, 2});
  AckedBattles other;
  other.Restore(UrlFingerprint("http://elsewhere.invalid"), {1, 2});
  auto target = Target();
  target.AdoptAcked(other);
  Check(!target.Acked().Contains(1), "a record for another endpoint is not adopted");
  target.AdoptAcked(stored);
  Check(!target.Acked().Contains(1), "adoption happens once");
  auto fresh = Target();
  fresh.AdoptAcked(stored);
  Check(fresh.Acked().Contains(2) && !fresh.TakeAckedDirty(), "a stored record is adopted");
  StoreBattle(1);
  StoreBattle(2);
  StoreBattle(3);
  Check(SendBattles(fresh) == Ids{3}, "adopted journals are not sent");
}
void AckedBound()
{
  AckedBattles acked;
  for (uint64_t id = 1; id <= AckedBattles::kMax + 5; ++id)
    Check(acked.Add(id), "a new id is added");
  Check(acked.Ids().size() == AckedBattles::kMax && !acked.Contains(5) && acked.Contains(6)
            && acked.Ids().back() == AckedBattles::kMax + 5,
        "the oldest ids are pruned first");
  Check(!acked.Add(6) && acked.Ids().front() == 6, "an id already held keeps its place");
  Check(AckedBattles::kMax >= 2 * kRecentBattles, "the bound covers a full header list twice");
}
void AckedFile()
{
  const auto dir = std::filesystem::temp_directory_path() / "stfc_acked_battles_test";
  std::filesystem::create_directories(dir);
  const auto file = dir / "acks.json";
  std::filesystem::remove(file);
  std::string problem;
  bool        newer = false;
  Check(LoadAcked(file, problem, newer).empty() && problem.empty(), "a missing file is empty without a problem");

  AckedByTarget saved;
  saved["site"].Restore("00000000000000ff", {7, 8, 18446744073709551615ull});
  saved["other"].Restore("0123456789abcdef", {1});
  Check(SaveAcked(file, saved, problem) && !std::filesystem::exists(dir / "acks.json.tmp"), "the file is saved");
  const auto loaded = LoadAcked(file, problem, newer);
  Check(problem.empty() && loaded.size() == 2 && loaded.at("site").Fingerprint() == "00000000000000ff"
            && loaded.at("site").Ids() == std::deque<uint64_t>{7, 8, 18446744073709551615ull}
            && loaded.at("other").Contains(1),
        "the file round-trips");
  Check(AckedToJson(saved).dump().find("http") == std::string::npos, "no url is written");

  const auto write = [&](const std::string& text) { std::ofstream(file, std::ios::binary | std::ios::trunc) << text; };
  for (const std::string text :
       {"", "{", "not json", "[]", "[1]", "3", "null", R"({"targets":{}})", R"({"version":"1"})", R"({"version":null})",
        R"({"version":[1]})", R"({"version":{"a":1}})", R"({"version":-1})", R"({"version":1.5})",
        R"({"version":true})"}) {
    write(text);
    Check(LoadAcked(file, problem, newer).empty() && !problem.empty() && !newer, "a malformed file is empty");
  }
  write(R"({"version":2,"targets":{}})");
  Check(LoadAcked(file, problem, newer).empty() && !problem.empty() && newer, "a newer file is empty and marked");
  write(R"({"version":1,"targets":{"a":{"fingerprint":"f","ids":[1,-2,"x",3.5,4]},"b":3,"c":{"ids":[1]}}})");
  const auto partial = LoadAcked(file, problem, newer);
  Check(partial.size() == 1 && partial.at("a").Ids() == std::deque<uint64_t>{1, 4}, "malformed entries are skipped");
  std::filesystem::remove_all(dir);
}
void AckedSaveSnapshot()
{
  std::map<std::string, std::shared_ptr<Delivery>> targets;
  for (const char* name : {"kept", "removed", "late"}) {
    targets[name] = std::make_shared<Delivery>();
    targets[name]->Configure(Options());
  }
  StoreBattle(1);
  SendBattles(*targets["kept"]);
  AckedBattles before;
  before.Restore(UrlFingerprint("http://example.invalid"), {40});
  AckedByTarget stored{{"removed", before}, {"late", before}, {"gone", before}};
  targets["kept"]->AdoptAcked({});
  targets["removed"]->AdoptAcked(before);
  targets.erase("removed");
  bool       dirty    = false;
  const auto snapshot = CollectAcked(targets, stored, dirty);
  Check(dirty && snapshot.size() == 2 && snapshot.at("kept").Contains(1), "a target in the settings is saved");
  Check(!snapshot.contains("removed") && !snapshot.contains("gone"),
        "only the targets in the registry are saved (the erase itself is FollowSettings)");
  Check(snapshot.at("late").Contains(40), "a target that has not adopted its record keeps what the file held");
}
void AckedReplayTrigger()
{
  // Each Check below asks whether the battle queue must decide again for the last header list.
  Delivery target;
  target.Configure(Options());
  Check(target.TakeBattleReplay() && !target.TakeBattleReplay(), "a new target with battle logs on asks once");
  auto config  = target.Config();
  config.token = "another token";
  target.Configure(config);
  Check(!target.TakeBattleReplay(), "a new token does not ask");
  config.battlelogs = false;
  target.Configure(config);
  Check(!target.TakeBattleReplay(), "switching battle logs off does not ask");
  config.battlelogs = true;
  target.Configure(config);
  Check(target.TakeBattleReplay(), "switching battle logs on asks");
  config.url = "http://other.invalid";
  target.Configure(config);
  Check(target.TakeBattleReplay(), "a new url with battle logs on asks");
  config.url        = "http://third.invalid";
  config.battlelogs = false;
  target.Configure(config);
  Check(!target.TakeBattleReplay(), "a new url with battle logs off does not ask");

  Delivery quiet;
  auto     off   = Options();
  off.battlelogs = false;
  quiet.Configure(off);
  quiet.AdoptAcked({});
  Check(!quiet.TakeBattleReplay(), "adopting a record without battle logs does not ask");
  Delivery adopting;
  adopting.Configure(Options());
  adopting.TakeBattleReplay();
  adopting.AdoptAcked({});
  Check(adopting.TakeBattleReplay(), "adopting a record with battle logs on asks");
}
void HeaderListMerge()
{
  HeaderList list;
  MergeHeaderList(list, 1, {});
  Check(list.generation == 1 && list.ids.empty(), "an empty report to an empty list is nothing");
  MergeHeaderList(list, 1, {9, 8, 7});
  Check(list.ids == Ids{9, 8, 7}, "a report is kept newest first");
  MergeHeaderList(list, 1, {});
  Check(list.ids == Ids{9, 8, 7}, "an empty report changes nothing");
  MergeHeaderList(list, 1, {9, 8});
  Check(list.ids == Ids{9, 8, 7}, "a short report does not shrink the list");
  MergeHeaderList(list, 1, {11, 10, 9, 10});
  Check(list.ids == Ids{11, 10, 9, 8, 7}, "new ids come first and duplicates collapse");
  const auto before = list.ids;
  MergeHeaderList(list, 1, before);
  Check(list.ids == before, "merging the list into itself changes nothing");
  Ids many;
  for (uint64_t id = 1000; id > 1000 - 2 * kRecentBattles; --id)
    many.push_back(id);
  MergeHeaderList(list, 1, many);
  Check(list.ids.size() == kRecentBattles && list.ids.front() == 1000 && list.ids.back() == 1000 - kRecentBattles + 1,
        "the list is cut to the newest kRecentBattles");
  MergeHeaderList(list, 2, {5});
  Check(list.generation == 2 && list.ids == Ids{5}, "a new generation starts over");
  MergeHeaderList(list, 3, {});
  Check(list.generation == 3 && list.ids.empty(), "even with an empty report");
}
void AckedFetchDecision()
{
  std::map<std::string, std::shared_ptr<Delivery>> targets;
  const auto                                       add = [&](const char* name, bool battlelogs) {
    auto config       = Options();
    config.battlelogs = battlelogs;
    targets[name]     = std::make_shared<Delivery>();
    targets[name]->Configure(config);
  };
  Check(!EveryBattleTargetAcked(targets, 7), "without targets nothing is skipped");
  add("a", true);
  add("b", true);
  add("off", false);
  Check(!EveryBattleTargetAcked(targets, 7), "an id no target has is fetched");
  StoreBattle(7);
  SendBattles(*targets["a"]);
  Check(!EveryBattleTargetAcked(targets, 7), "an id one target lacks is fetched");
  SendBattles(*targets["b"]);
  Check(EveryBattleTargetAcked(targets, 7),
        "an id every battle target has is skipped; a target without battlelogs is ignored");
  add("c", true);
  Check(!EveryBattleTargetAcked(targets, 7), "a new target brings it back");
  targets.erase("c");
  targets.erase("a");
  targets.erase("b");
  Check(!EveryBattleTargetAcked(targets, 7), "no target syncing battle logs fetches as before");
}
game::JournalResponse SyntheticJournal()
{
  game::JournalResponse journal;
  journal.set_id(2'860'000'000'000'000'001);
  journal.set_battleduration(5);
  journal.mutable_battletime()->set_seconds(1'763'600'000);
  journal.set_battletype(5);
  journal.set_initiatorwins(true);
  journal.set_initiatorid("player1");
  journal.set_targetid("mar_30");
  journal.set_systemid(1'234'567'890'123);
  journal.mutable_coords()->set_x(1.1f);
  journal.mutable_coords()->set_y(-2.5f);
  for (const char* entry : {"-96", "1234567890123456789", "5.0", "1.2000000000000002", "-97"})
    journal.add_battlelog(entry);
  (*journal.mutable_resourcesdropped())[2] = 100;
  journal.mutable_battlecontextdata();
  auto* chest = journal.mutable_chestdrop()->add_chestsgained();
  chest->set_type(game::INVENTORYITEMTYPE_INVENTORYCHEST);
  chest->set_count(1);
  chest->mutable_commonparams()->set_refid(77);
  journal.mutable_chestdrop()->add_chestidrefs()->set_locaid(9);

  auto* player = journal.mutable_initiatorfleetdata();
  player->set_cargomax(1000);
  player->set_officerrating(5);
  player->add_hullids(11);
  player->add_shipids(21);
  player->add_initialshiplevels(30);
  player->add_initialshiplevelpercentages(0.3f);
  player->add_initialshiphps(5000);
  player->mutable_initialcargo();
  auto* crew = player->add_fleetsofficers();
  crew->set_fleetid(31);
  crew->set_crewsize(10);
  auto* captain = crew->add_officers();
  captain->set_id(41);
  captain->set_level(50);
  captain->set_rank(3);
  auto* officer = crew->add_officers();
  officer->set_id(42);
  officer->set_level(40);
  officer->set_rank(2);
  officer->set_slotindex(3);
  auto* fleet = player->mutable_deployedfleet();
  fleet->set_uid("player1");
  fleet->set_fleetid(31);
  fleet->set_fleettype(game::DEPLOYEDFLEETTYPE_PLAYER);
  fleet->set_causeofdestruction(game::DAMAGESOURCES_NOTSET);
  fleet->add_shipids(21);
  fleet->add_hullids(11);
  (*fleet->mutable_attributes())[-9] = 1234.6f;
  (*fleet->mutable_stats())[64]      = 16.7f;
  (*fleet->mutable_stats())[63]      = 2.0f;
  auto& ship                         = *(*fleet->mutable_shipstats())[21].mutable_shipattributes_();
  ship[61]                           = 5000.0f;
  ship[60]                           = 2500.4f;
  (*fleet->mutable_shiplevels())[21] = 30;
  (*fleet->mutable_shiptiers())[21]  = 4;
  auto& components                   = (*fleet->mutable_deployedships())[21];
  components.add_componentids(101);
  components.add_componentids(-1);
  (*player->mutable_deployedfleets())[31] = *fleet;

  auto* npc = journal.mutable_targetfleetdata();
  npc->mutable_refids()->set_locaid(555);
  npc->add_shipids(0);
  auto* npc_fleet = npc->mutable_deployedfleet();
  npc_fleet->set_uid("mar_30");
  npc_fleet->set_fleetid(61);
  npc_fleet->set_fleettype(game::DEPLOYEDFLEETTYPE_MARAUDER);
  (*npc->mutable_deployedfleets())[61] = *npc_fleet;
  return journal;
}
// Hand-encoded wire bytes, so the declared protobuf types are checked against what the game sends and not against
// the same schema twice.
template <typename Message> Message ParseWire(const std::string& bytes)
{
  Message message;
  Check(message.ParseFromString(bytes), "wire fixture parses");
  return message;
}
std::string Field(char tag, const std::string& bytes)
{ return std::string{tag, static_cast<char>(bytes.size())} + bytes; }
void WireTypes()
{
  // OfferDetails: validCount (3) and sameRemainingCount (6) are zigzag varints: 1 is -1 and 10 is 5.
  const auto details = ParseWire<content::OfferDetails>(std::string("\x18\x01\x30\x0a", 4));
  Check(details.validcount() == -1 && details.sameremainingcount() == 5, "offer counts are zigzag encoded");
  // Bundle: priority (3) and sortOrder (4) are fixed32.
  const auto bundle = ParseWire<content::Bundle>(std::string("\x1d\x07\x00\x00\x00\x25\x2a\x00\x00\x00", 10));
  Check(bundle.priority() == 7 && bundle.sortorder() == 42, "bundle priority and sort order are fixed32");
  // Cost.quantity (2) is fixed32.
  const auto cost = ParseWire<content::Cost>(std::string("\x15\x09\x00\x00\x00", 5));
  Check(cost.quantity() == 9, "cost quantity is fixed32");
  // Resource.amountUlong (6) is fixed64.
  const auto resource = ParseWire<content::Resource>(std::string("\x31\x00\x94\x35\x77\x00\x00\x00\x00", 9));
  Check(resource.amountulong() == 2000000000u, "resource amountUlong is fixed64");
  // OrderItem: bundleId (1) and bundleVersion (2) are fixed32.
  // Orders: field 1 repeated, length-delimited.
  const auto orders = ParseWire<content::Orders>(std::string("\x0a\x03\x0a\x01x\x0a\x05\x0a\x01y\x12\x00", 12));
  Check(orders.orders__size() == 2 && orders.orders_(0).orderid() == "x" && orders.orders_(1).orderid() == "y",
        "an order list holds repeated orders at field 1");
  const auto item = ParseWire<content::OrderItem>(std::string("\x0d\x1e\x00\x00\x00\x15\x02\x00\x00\x00", 10));
  Check(item.bundleid() == 30 && item.bundleversion() == 2, "order item bundle id and version are fixed32");
  const auto profile = ParseWire<game::UserProfile>(std::string("\x1d\x28\x00\x00\x00\x25\x27\x00\x00\x00", 10));
  Check(profile.level() == 40 && profile.levellastawarded() == 39, "profile levels are fixed32");
}
void StoreOfferCounts()
{
  auto target = Target();
  // Two faction bundles whose offer details come from wire bytes: 1 is -1 (unlimited), 10 is 5.
  const auto bundle = [](int64_t id, const std::string& details) {
    content::Bundle message;
    message.set_bundleid(id);
    message.set_category("factions");
    auto* consumable = message.mutable_content()->mutable_static_()->add_items();
    consumable->set_id("500");
    consumable->set_type("consumable");
    return Field('\x0a', message.SerializeAsString() + Field('\x72', details));
  };
  const std::string response =
      bundle(20, std::string("\x18\x01\x30\x01", 4)) + bundle(10, std::string("\x18\x0a\x30\x0a", 4));
  ProcessStoreOffers({store.Generation(), response});
  const auto records = Send(target);
  Check(records.size() == 1 && records[0]["type"] == "store_offer" && records[0]["offers"].size() == 2,
        "one store offer record");
  const auto& offers = records[0]["offers"];
  Check(offers[0]["bid"] == 10 && offers[0]["valid_count"] == 5 && offers[0]["same_remaining_count"] == 5,
        "store offer counts are the decoded values");
  Check(offers[1]["bid"] == 20 && offers[1]["valid_count"] == -1 && offers[1]["same_remaining_count"] == -1,
        "an unlimited store offer is -1");
}
// Every pending upload, keyed by event type.
std::map<std::string, json> Drain(Delivery& target)
{
  std::map<std::string, json> uploads;
  while (auto upload = target.Next(store, now)) {
    for (auto& record : upload->Records())
      uploads[upload->Type()].push_back(std::move(record));
    target.Complete(std::move(*upload), true, store.Generation(), now);
  }
  return uploads;
}
void AddItem(content::ContentItemList* list, const char* id, const char* kind, int64_t quantity)
{
  auto* item = list->add_items();
  item->set_id(id);
  item->set_type(kind);
  item->set_quantity(quantity);
}
content::Bundle* AddBundle(content::Bundles& response, int64_t id, const char* category)
{
  auto* bundle = response.add_bundles_();
  bundle->set_bundleid(id);
  bundle->set_category(category);
  return bundle;
}
content::Bundles StoreResponse()
{
  content::Bundles response;
  // Out of bundle id order on purpose.
  auto* refine = AddBundle(response, 30, "refining_materials");
  refine->set_sortorder(7);
  for (uint32_t quantity = 1; quantity <= 3; ++quantity) {
    auto* cost = refine->add_cost();
    cost->set_quantity(quantity);
    auto* resource = cost->add_cost_();
    resource->set_id("4000000000");
    resource->set_amount(quantity * 1000);
  }
  for (const char* id : {"21", "22"}) {
    auto* list = refine->mutable_content()->add_dynamic();
    AddItem(list, id, "resource", 3);
    AddItem(list, "23", "resource", 9);
  }
  refine->mutable_offerdetails()->set_validcount(-1);
  refine->mutable_offerdetails()->set_sameremainingcount(-1);
  AddBundle(response, 10, "refining_materials");
  auto* parts = AddBundle(response, 5, "refining_ship_parts");
  parts->mutable_offerdetails()->set_validcount(5);
  parts->mutable_offerdetails()->mutable_validfromtimestamp()->set_seconds(1700000000);
  parts->mutable_offerdetails()->mutable_validuntiltimestamp()->set_seconds(0);
  parts->mutable_offerdetails()->set_cooldownconfigured(true);
  auto* games       = AddBundle(response, 8, "alliance_games");
  auto* requirement = games->add_requirements();
  requirement->set_type("alliance_league");
  requirement->set_id("3");
  AddItem(games->mutable_content()->mutable_static_(), "blueprint-1", "blueprint", 2);
  AddBundle(response, 9, "event_store");
  auto* faction = AddBundle(response, 40, "factions");
  AddItem(faction->mutable_content()->mutable_static_(), "500", "consumable", 1);
  faction->mutable_offerdetails()->set_validcount(2);
  return response;
}
void StoreBundles()
{
  auto target   = Target();
  auto response = StoreResponse();
  ProcessStoreBundles({store.Generation(), response.SerializeAsString()});
  ProcessStoreOffers({store.Generation(), response.SerializeAsString()});
  const auto uploads = Drain(target);
  Check(uploads.size() == 2 && uploads.contains("store_bundle") && uploads.contains("store_offer"),
        "store bundles and offers are separate events");
  const auto& events = uploads.at("store_bundle");
  Check(events.size() == 3, "one event per listed category; others are ignored");
  json by_category;
  for (const auto& event : events)
    by_category[event.at("category").get<std::string>()] = event;
  const auto& materials = by_category.at("refining_materials").at("bundles");
  Check(materials.size() == 2 && materials[0].at("bid") == 10 && materials[1].at("bid") == 30,
        "bundles are sorted by id");
  const json expected = json::parse(R"({"bid":30,"sort":7,
    "cost":[{"qty":1,"res":[{"rid":4000000000,"amount":1000}]},{"qty":2,"res":[{"rid":4000000000,"amount":2000}]},
            {"qty":3,"res":[{"rid":4000000000,"amount":3000}]}],
    "req":[],"dynamic":[[{"id":21,"kind":"resource","qty":3},{"id":23,"kind":"resource","qty":9}],
                         [{"id":22,"kind":"resource","qty":3},{"id":23,"kind":"resource","qty":9}]],
    "static":[],"uses_left":-1,"same_left":-1,"valid_from":null,"valid_until":null,"cooldown":false})");
  Check(materials[1] == expected, "a refining bundle keeps cost and dynamic order with -1 counts and null times");
  Check(materials[0].at("cost").empty() && materials[0].at("dynamic").empty() && materials[0].at("uses_left") == 0,
        "empty arrays are present");
  const auto& parts = by_category.at("refining_ship_parts").at("bundles");
  Check(parts.size() == 1 && parts[0].at("uses_left") == 5 && parts[0].at("valid_from") == 1700000000
            && parts[0].at("valid_until").is_null() && parts[0].at("cooldown") == true,
        "seconds stay seconds and a zero time is null");
  const auto& games = by_category.at("alliance_games").at("bundles");
  Check(games.size() == 1 && games[0].at("req") == json::parse(R"([{"type":"alliance_league","id":3,"amount":0}])")
            && games[0].at("static") == json::parse(R"([{"id":"blueprint-1","kind":"blueprint","qty":2}])"),
        "requirements and static contents");
  const auto& offers = uploads.at("store_offer");
  Check(offers.size() == 1
            && offers[0] == json::parse(R"({"type":"store_offer","category":"factions","offers":[{"bid":40,"cid":500,
        "cost":[],"req":[],"valid_count":2,"same_remaining_count":0}]})"),
        "store offers are unchanged");

  ProcessStoreBundles({store.Generation(), response.SerializeAsString()});
  Check(Drain(target).empty(), "an unchanged snapshot sends nothing");

  // A response with only one category changes only that category and deletes no other.
  content::Bundles partial;
  AddItem(AddBundle(partial, 8, "alliance_games")->mutable_content()->mutable_static_(), "blueprint-1", "blueprint", 3);
  ProcessStoreBundles({store.Generation(), partial.SerializeAsString()});
  const auto changed = Drain(target);
  Check(changed.size() == 1 && changed.at("store_bundle").size() == 1
            && changed.at("store_bundle")[0].at("category") == "alliance_games",
        "only the changed category is sent");
  Check(store.Contains(Stream::kStoreBundles, "refining_materials")
            && store.Contains(Stream::kStoreBundles, "refining_ship_parts"),
        "a response without a category keeps its last record");
  ProcessStoreBundles({store.Generation(), content::Bundles{}.SerializeAsString()});
  Check(Drain(target).empty() && store.Contains(Stream::kStoreBundles, "alliance_games"),
        "an empty response removes nothing");

  // A target that does not enable the stream receives nothing from it.
  auto only_offers          = SyncTargetConfig{Options()};
  only_offers.store_bundles = false;
  Delivery other;
  other.Configure(only_offers);
  const auto got = Drain(other);
  Check(got.size() == 1 && got.contains("store_offer"), "store_bundles is honoured per target");
}
std::string OrderBytes(const std::string& id, const std::vector<uint32_t>& bundles, int64_t created = 1700000100)
{
  content::Order order;
  order.set_orderid(id);
  order.mutable_created()->set_seconds(created);
  int64_t chest = 0;
  for (const auto bundle : bundles) {
    auto* item = order.add_orderitems();
    item->set_bundleid(bundle);
    auto* contents = item->mutable_content()->add_customized()->mutable_contents();
    AddItem(contents, "21", "resource", 100 + chest);
    AddItem(contents, "22", "resource", 5);
    ++chest;
  }
  return order.SerializeAsString();
}
content::Bundles OrderSnapshot()
{
  content::Bundles response = StoreResponse();
  // Bundle 31 has two prices of the same quantity.
  auto* same = AddBundle(response, 31, "refining_ship_parts");
  for (uint32_t quantity : {2u, 2u, 3u}) {
    auto* cost = same->add_cost();
    cost->set_quantity(quantity);
    cost->add_cost_()->set_id("7");
  }
  // Bundles 32 and 33 have their own prices.
  for (const auto& [id, category, rid] :
       {std::tuple{32u, "refining_ship_parts", "4000000001"}, std::tuple{33u, "refining_materials", "4000000002"}}) {
    auto* other = AddBundle(response, id, category);
    for (uint32_t quantity : {1u, 2u, 5u}) {
      auto* cost = other->add_cost();
      cost->set_quantity(quantity);
      auto* resource = cost->add_cost_();
      resource->set_id(rid);
      resource->set_amount(quantity * 100);
    }
  }
  return response;
}
void StoreOrders()
{
  auto       target = Target();
  const auto order  = [](const std::string& bytes) { ProcessStoreOrder({store.Generation(), bytes}); };
  // Before any snapshot: nothing can be resolved.
  order(OrderBytes("order-a", {30, 30}));
  Check(Drain(target).empty(), "an order without a snapshot sends nothing");

  ProcessStoreBundles({store.Generation(), OrderSnapshot().SerializeAsString()});
  Drain(target);
  order(OrderBytes("order-a", {30, 30}));
  const auto sent = Drain(target);
  Check(sent.size() == 1 && sent.at("store_order").size() == 1, "a refine order is sent");
  const json expected = json::parse(R"({"type":"store_order","bid":30,"at":1700000100,"category":"refining_materials",
    "tier":1,"paid":[{"rid":4000000000,"amount":2000}],
    "chests":[[{"id":21,"kind":"resource","qty":100},{"id":22,"kind":"resource","qty":5}],
              [{"id":21,"kind":"resource","qty":101},{"id":22,"kind":"resource","qty":5}]]})");
  Check(sent.at("store_order")[0] == expected, "tier and paid come from the quantity match");
  Check(sent.at("store_order")[0].dump().find("order-a") == std::string::npos, "the order id is not in the event");

  // The same order again, even after the snapshot it resolves from changed, is not sent a second time: with the
  // quantities swapped it would resolve to another tier and price.
  order(OrderBytes("order-a", {30, 30}));
  auto changed = OrderSnapshot();
  changed.mutable_bundles_(0)->mutable_cost(0)->set_quantity(2);
  changed.mutable_bundles_(0)->mutable_cost(1)->set_quantity(1);
  ProcessStoreBundles({store.Generation(), changed.SerializeAsString()});
  order(OrderBytes("order-a", {30, 30}));
  Check(Drain(target).count("store_order") == 0, "a repeated order is not sent again");
  ProcessStoreBundles({store.Generation(), OrderSnapshot().SerializeAsString()});
  Drain(target);

  order(OrderBytes("order-b", {30, 30, 30, 30}));
  Check(!Drain(target).contains("store_order"), "an item count matching no price sends nothing");
  order(OrderBytes("order-c", {31, 31}));
  Check(!Drain(target).contains("store_order"), "two prices with the same quantity send nothing");
  order(OrderBytes("order-d", {8}));
  Check(!Drain(target).contains("store_order"), "an alliance games bundle sends nothing");
  order(OrderBytes("order-e", {77, 77}));
  Check(!Drain(target).contains("store_order"), "an unknown bundle sends nothing");
  order(OrderBytes("order-f", {30, 10}));
  order(OrderBytes("order-g", {0, 0}));
  order(OrderBytes("order-h", {}));
  order(OrderBytes("order-i", {30}, 0));
  order(OrderBytes("", {30}));
  Check(!Drain(target).contains("store_order"), "mixed, zero, empty or incomplete orders send nothing");

  // One item and no customized content: an empty chest list.
  content::Order bare;
  bare.set_orderid("order-j");
  bare.mutable_created()->set_seconds(1700000200);
  bare.add_orderitems()->set_bundleid(30);
  order(bare.SerializeAsString());
  const auto single = Drain(target);
  Check(single.contains("store_order") && single.at("store_order")[0].at("tier") == 0
            && single.at("store_order")[0].at("chests") == json::parse("[[]]"),
        "an item without customized content is an empty chest");

  // An order list handed to the single-order processor does not parse as an Order: the list's field 1 is read as the
  // string orderId, and the wrapped order holds a creation time whose varint bytes are not valid UTF-8. Nothing is
  // sent.
  const auto     wrapped = Field('\x0a', OrderBytes("order-k", {30}));
  content::Order misread;
  Check(!misread.ParseFromString(wrapped), "a wrapped order does not parse as an order");
  order(wrapped);
  Check(!Drain(target).contains("store_order"), "an order list read as a single order sends nothing");

  // Only the most recent orders are remembered: an order pruned from the journal is delivered again if repeated.
  for (size_t i = 0; i <= kRecentStoreOrders; ++i) {
    order(OrderBytes("prune-" + std::to_string(i), {30, 30}));
    Check(Drain(target).contains("store_order"), "every new order is sent");
  }
  order(OrderBytes("prune-" + std::to_string(kRecentStoreOrders), {30, 30}));
  Check(!Drain(target).contains("store_order"), "a remembered order is not sent again");
  order(OrderBytes("prune-0", {30, 30}));
  Check(Drain(target).contains("store_order"), "an order pruned from the journal can be sent again");

  // A target with only store_orders gets orders but not the snapshot; the bundles stay available to the processor.
  store.Reset();
  auto only_orders          = SyncTargetConfig{Options()};
  only_orders.store_bundles = false;
  only_orders.store_offers  = false;
  Delivery other;
  other.Configure(only_orders);
  ProcessStoreBundles({store.Generation(), OrderSnapshot().SerializeAsString()});
  order(OrderBytes("order-l", {30, 30, 30}));
  const auto got = Drain(other);
  Check(got.size() == 1 && got.contains("store_order") && got.at("store_order")[0].at("tier") == 2,
        "a target with only store_orders receives no store bundles");
}
std::string OrderListBytes(const std::vector<std::string>& orders)
{
  content::Orders list;
  for (const auto& order : orders)
    list.add_orders_()->ParseFromString(order);
  return list.SerializeAsString();
}
void StoreOrderLists()
{
  auto       target = Target();
  const auto list   = [](const std::vector<std::string>& orders) {
    ProcessStoreOrders({store.Generation(), OrderListBytes(orders)});
  };
  const auto single = [](const std::string& bytes) { ProcessStoreOrder({store.Generation(), bytes}); };
  ProcessStoreBundles({store.Generation(), OrderSnapshot().SerializeAsString()});
  Drain(target);

  // A bulk purchase: three orders of three bundles in one response.
  const std::vector<std::string> bulk{OrderBytes("list-a", {30, 30}), OrderBytes("list-b", {32}),
                                      OrderBytes("list-c", {33, 33, 33, 33, 33})};
  list(bulk);
  const auto sent = Drain(target);
  Check(sent.size() == 1 && sent.at("store_order").size() == 3, "every order of a list is sent");
  std::map<int64_t, json> by_bundle;
  for (const auto& record : sent.at("store_order")) {
    by_bundle[record.at("bid").get<int64_t>()] = record;
    Check(record.at("at") == 1700000100, "an order keeps its own time");
    Check(record.dump().find("list-") == std::string::npos, "no order id is in a record");
  }
  Check(by_bundle.size() == 3 && by_bundle.at(30).at("tier") == 1 && by_bundle.at(32).at("tier") == 0
            && by_bundle.at(33).at("tier") == 2,
        "each order resolves its own tier");
  Check(by_bundle.at(30).at("paid") == json::parse(R"([{"rid":4000000000,"amount":2000}])")
            && by_bundle.at(32).at("paid") == json::parse(R"([{"rid":4000000001,"amount":100}])")
            && by_bundle.at(33).at("paid") == json::parse(R"([{"rid":4000000002,"amount":500}])"),
        "each order has its own price");
  Check(by_bundle.at(30).at("chests").size() == 2 && by_bundle.at(32).at("chests").size() == 1
            && by_bundle.at(33).at("chests").size() == 5,
        "each order has a chest per item");
  Check(by_bundle.at(30).at("category") == "refining_materials"
            && by_bundle.at(32).at("category") == "refining_ship_parts",
        "each order has its own category");
  list(bulk);
  Check(!Drain(target).contains("store_order"), "the same list again sends nothing");

  // The same order as a single result and then inside a list is sent once; the list sends only the new one.
  single(OrderBytes("list-d", {30}));
  Check(Drain(target).at("store_order").size() == 1, "a single order is sent");
  list({OrderBytes("list-d", {30}), OrderBytes("list-e", {30})});
  Check(Drain(target).at("store_order").size() == 1, "an order already sent is not sent again from a list");
  list({OrderBytes("list-e", {30})});
  single(OrderBytes("list-e", {30}));
  Check(!Drain(target).contains("store_order"), "and not the other way round either");

  // One order that fails a rule does not stop the others.
  list({OrderBytes("list-f", {77, 77}), OrderBytes("list-g", {8}), OrderBytes("list-h", {30, 10}),
        OrderBytes("list-i", {32}), OrderBytes("list-j", {30}, 0), OrderBytes("list-k", {0}),
        OrderBytes("list-l", {33, 33, 33, 33})});
  const auto mixed = Drain(target);
  Check(mixed.size() == 1 && mixed.at("store_order").size() == 1 && mixed.at("store_order")[0].at("bid") == 32,
        "only the refining order of a mixed list is sent");

  // Nothing to read.
  list({});
  ProcessStoreOrders({store.Generation(), std::string("\xff\xff\x01garbage")});
  ProcessStoreOrders({store.Generation(), std::string()});
  Check(!Drain(target).contains("store_order"), "an empty or unparseable list sends nothing");

  // An order that repeats inside one list is sent once.
  list({OrderBytes("list-m", {32}), OrderBytes("list-m", {32})});
  Check(Drain(target).at("store_order").size() == 1, "an order repeated inside a list is sent once");

  // A large bulk purchase: every order is kept, and the same list again sends nothing.
  std::vector<std::string> large;
  const uint32_t           bundles[] = {30, 32, 33};
  for (size_t i = 0; i < 60; ++i)
    large.push_back(OrderBytes("large-" + std::to_string(i), std::vector<uint32_t>(1 + i % 2, bundles[i % 3])));
  list(large);
  const auto many = Drain(target);
  Check(many.size() == 1 && many.at("store_order").size() == 60, "all 60 orders of a large list are sent");
  list(large);
  Check(!Drain(target).contains("store_order"), "a large list again sends nothing");

  // The target without store_orders gets nothing from the lists it is handed.
  auto off         = SyncTargetConfig{Options()};
  off.store_orders = false;
  Delivery other;
  other.Configure(off);
  list({OrderBytes("list-n", {30})});
  Check(!Drain(other).contains("store_order"), "a target without store_orders receives no orders");
}
std::string AllianceBytes(int64_t id, int32_t league, int32_t level)
{
  game::AllianceProfile profile;
  profile.set_id(id);
  profile.set_name("name");
  profile.set_tag("tag");
  profile.set_slogan("slogan");
  profile.set_league(league);
  profile.set_level(level);
  return profile.SerializeAsString();
}
void AllianceLeague()
{
  auto       target = Target();
  const auto league = [](const std::string& bytes) { ProcessAllianceLeague({store.Generation(), bytes}); };
  league(AllianceBytes(55, 4, 45));
  Check(!Drain(target).contains("alliance_league"), "nothing is sent before the own alliance is known");

  game::UserProfilesResponse profiles;
  auto*                      own = profiles.add_userprofiles();
  own->set_userid("me");
  own->set_allianceid(55);
  ProcessOwnProfile({store.Generation(), profiles.SerializeAsString(), "me", 10});
  Drain(target);

  league(AllianceBytes(66, 3, 9));
  Check(!Drain(target).contains("alliance_league"), "another alliance sends nothing");
  league(AllianceBytes(55, 4, 45));
  const auto first = Drain(target);
  Check(first.contains("alliance_league") && first.at("alliance_league").size() == 1
            && first.at("alliance_league")[0] == json::parse(R"({"type":"alliance_league","league":4,"level":45})"),
        "only the league and level are sent");
  league(AllianceBytes(55, 4, 45));
  Check(!Drain(target).contains("alliance_league"), "unchanged values are sent once");
  league(AllianceBytes(55, 5, 45));
  const auto second = Drain(target);
  Check(second.contains("alliance_league") && second.at("alliance_league")[0].at("league") == 5,
        "a changed league is sent again");
  league(AllianceBytes(66, 1, 1));
  Check(!Drain(target).contains("alliance_league"), "another alliance does not overwrite the own one");

  // A new session forgets the alliance the previous one learned.
  store.Reset();
  league(AllianceBytes(55, 4, 45));
  Check(!Drain(target).contains("alliance_league"), "the own alliance of an earlier session is ignored");

  // An own profile that lists no alliance matches no alliance.
  game::UserProfilesResponse alone;
  alone.add_userprofiles()->set_userid("me");
  ProcessOwnProfile({store.Generation(), alone.SerializeAsString(), "me", 10});
  league(AllianceBytes(0, 4, 45));
  league(AllianceBytes(55, 4, 45));
  Check(!Drain(target).contains("alliance_league"), "an own profile without an alliance sends nothing");
}
game::TerritoriesStaticDataResponse TerritoryStatic(const std::vector<int64_t>& ids)
{
  game::TerritoriesStaticDataResponse response;
  for (const auto id : ids) {
    auto& territory = (*response.mutable_territories())[id];
    territory.set_territoryid(id);
    territory.add_nodeids(id * 10);
    territory.add_nodeids(id * 10 + 1);
    territory.set_tier(static_cast<int32_t>(id % 3) + 1);
    territory.add_neighbors(999);
    auto* period = territory.add_takeoverperiods();
    period->set_weekday(3);
    period->set_starthour(18);
    period->set_duration(120);
    period->set_region(5);
    (*period->mutable_joincosts())[1] = 77;
  }
  return response;
}
game::AllianceTerritorySlotsResponse
TerritorySlots(int64_t alliance, const std::map<int64_t, game::AllianceAssignedTerritorySlot::TerritorySlotState>& held)
{
  game::AllianceTerritorySlotsResponse response;
  auto*                                slots = response.mutable_allianceterritoryslots();
  slots->set_allianceid(alliance);
  slots->set_slotsize(static_cast<int64_t>(held.size()));
  int64_t slot = 0;
  for (const auto& [id, state] : held) {
    auto& assigned = (*slots->mutable_assignedslots())[slot++];
    assigned.set_territoryid(id);
    assigned.set_state(state);
  }
  return response;
}
game::TerritoryTakeover TerritoryWindow(int64_t id, int64_t start, int64_t end)
{
  game::TerritoryTakeover takeover;
  takeover.set_territoryid(id);
  takeover.mutable_starttime()->set_seconds(start);
  takeover.mutable_endtime()->set_seconds(end);
  (*takeover.mutable_scores())[55] = 9001;
  (*takeover.mutable_scores())[66] = 4242;
  return takeover;
}
void OwnProfile(int64_t alliance)
{
  game::UserProfilesResponse profiles;
  auto*                      own = profiles.add_userprofiles();
  own->set_userid("me");
  own->set_allianceid(alliance);
  ProcessOwnProfile({store.Generation(), profiles.SerializeAsString(), "me", 10});
}
void Territories()
{
  using Slot         = game::AllianceAssignedTerritorySlot;
  auto       target  = Target();
  const auto statics = [] { Process(EntityGroup::Kind::TerritoryStaticData, TerritoryStatic({7, 8, 9})); };
  const auto slots   = [](int64_t alliance, const std::map<int64_t, Slot::TerritorySlotState>& held) {
    Process(EntityGroup::Kind::TerritoryAllianceSlots, TerritorySlots(alliance, held));
  };
  const auto territories = [](const std::map<std::string, json>& sent) {
    return sent.contains("territory") ? sent.at("territory") : json::array();
  };

  // The responses arrive before the own alliance is known: nothing is sent until it is.
  statics();
  slots(55, {{7, Slot::TERRITORYSLOTSTATE_OWNED}, {8, Slot::TERRITORYSLOTSTATE_TAKEOVER}});
  Check(!Drain(target).contains("territory"), "nothing is sent before the own alliance is known");
  OwnProfile(55);
  const auto first = territories(Drain(target));
  Check(first.size() == 2, "the own alliance's territories are sent once it is known");
  std::map<int64_t, json> by_id;
  for (const auto& record : first)
    by_id[record.at("territory_id").get<int64_t>()] = record;
  Check(by_id.at(7)
            == json::parse(R"({"type":"territory","territory_id":7,"state":"owned","node_ids":[70,71],"tier":2,)"
                           R"("takeover_periods":[{"weekday":3,"start_hour_utc":18,"duration_min":120,"type":0}],)"
                           R"("last_takeover":null})"),
        "a territory is its id, state, systems, tier and periods");
  Check(by_id.at(8).at("state") == "takeover" && by_id.at(8).at("tier") == 3, "a takeover slot has its own state");
  const auto text = first.dump();
  Check(text.find("999") == std::string::npos && text.find("77") == std::string::npos
            && text.find("region") == std::string::npos,
        "neighbours, join costs and regions are not sent");

  // Takeover windows: one territory's screen, then the map. Scores and other territories are never sent.
  Process(EntityGroup::Kind::TerritoryTakeover, [] {
    game::TerritoryTakeoverResponse response;
    *response.mutable_territorytakeover() = TerritoryWindow(7, 1700000000, 1700007200);
    return response;
  }());
  const auto window = territories(Drain(target));
  Check(window.size() == 1 && window[0].at("territory_id") == 7
            && window[0].at("last_takeover") == json::parse(R"({"start":1700000000,"end":1700007200})"),
        "a wrapped takeover response sets the last window of an own territory");
  Check(window.dump().find("score") == std::string::npos && window.dump().find("9001") == std::string::npos
            && window.dump().find("4242") == std::string::npos,
        "no score is sent");
  Process(EntityGroup::Kind::TerritoryTakeover, [] {
    game::TerritoryTakeoverResponse response;
    *response.mutable_territorytakeover() = TerritoryWindow(7, 1700000000, 1700007200);
    return response;
  }());
  Check(!Drain(target).contains("territory"), "the same window again sends nothing");
  game::AllTerritoryTakeoversResponse all;
  (*all.mutable_territorytakeovers())[7] = TerritoryWindow(7, 1700600000, 1700607200);
  (*all.mutable_territorytakeovers())[8] = TerritoryWindow(8, 1700500000, 1700507200);
  (*all.mutable_territorytakeovers())[9] = TerritoryWindow(9, 1700400000, 1700407200);
  (*all.mutable_territorytakeovers())[3] = game::TerritoryTakeover{}; // no window
  Process(EntityGroup::Kind::TerritoryAllTakeovers, all);
  const auto map = territories(Drain(target));
  Check(map.size() == 2, "the map's windows reach only the own alliance's territories");
  Check(map.dump().find("\"territory_id\":9") == std::string::npos, "another alliance's territory is not sent");
  Process(EntityGroup::Kind::TerritoryAllTakeovers, all);
  Check(!Drain(target).contains("territory"), "the same map again sends nothing");
  statics();
  slots(55, {{7, Slot::TERRITORYSLOTSTATE_OWNED}, {8, Slot::TERRITORYSLOTSTATE_TAKEOVER}});
  OwnProfile(55);
  Check(!Drain(target).contains("territory"), "unchanged data sends nothing");

  // Another alliance's slots are not used, and do not change what is held.
  slots(66, {{9, Slot::TERRITORYSLOTSTATE_OWNED}});
  Check(!Drain(target).contains("territory"), "another alliance's slots send nothing");
  // They leave the own set alone, so a new own window is still sent.
  Process(EntityGroup::Kind::TerritoryTakeover, [] {
    game::TerritoryTakeoverResponse response;
    *response.mutable_territorytakeover() = TerritoryWindow(7, 1700700000, 1700707200);
    return response;
  }());
  const auto after_other = territories(Drain(target));
  Check(after_other.size() == 1 && after_other[0].at("territory_id") == 7
            && after_other[0].at("last_takeover").at("start") == 1700700000,
        "a new window is sent after another alliance's slots");

  // A territory the alliance no longer holds is reported as lost, and a new one is sent.
  slots(55, {{7, Slot::TERRITORYSLOTSTATE_OWNED}, {9, Slot::TERRITORYSLOTSTATE_OWNED}});
  const auto changed = territories(Drain(target));
  Check(changed.size() == 2, "a lost and a gained territory are both reported");
  bool lost = false, gained = false;
  for (const auto& record : changed) {
    lost |= record == json::parse(R"({"type":"lost_territory","territory_id":8})");
    gained |= record.at("type") == "territory" && record.at("territory_id") == 9
              && record.at("last_takeover") == json::parse(R"({"start":1700400000,"end":1700407200})");
  }
  Check(lost && gained, "the lost territory is named and the new one carries its known window");

  // A response that is not the wrapped message, or that does not parse, sends nothing.
  Process(EntityGroup::Kind::TerritoryTakeover, TerritoryWindow(7, 1700900000, 1700907200));
  ProcessorFor(EntityGroup::Kind::TerritoryAllianceSlots)({store.Generation(), "\xff\xff garbage"});
  ProcessorFor(EntityGroup::Kind::TerritoryStaticData)({store.Generation(), "\xff\xff garbage"});
  Check(!Drain(target).contains("territory"), "a bare or unparseable response sends nothing");

  // A target without the option receives nothing.
  auto off        = SyncTargetConfig{Options()};
  off.territories = false;
  Delivery other;
  other.Configure(off);
  Check(!Drain(other).contains("territory"), "a target without territories receives none");

  // A new session forgets the alliance: its responses alone send nothing. An own profile without an alliance
  // matches no alliance.
  store.Reset();
  statics();
  slots(55, {{7, Slot::TERRITORYSLOTSTATE_OWNED}});
  Check(!Drain(target).contains("territory"), "the own alliance of an earlier session is forgotten");
  OwnProfile(0);
  Check(!Drain(target).contains("territory"), "an own profile without an alliance sends nothing");
  OwnProfile(55);
  Check(territories(Drain(target)).size() == 1, "the own alliance makes the same responses count");

  // The static data may arrive last, and a later partial one does not make held territories unknown.
  store.Reset();
  slots(55, {{7, Slot::TERRITORYSLOTSTATE_OWNED}, {8, Slot::TERRITORYSLOTSTATE_TAKEOVER}});
  OwnProfile(55);
  Check(!Drain(target).contains("territory"), "nothing is sent before the static data");
  statics();
  Check(territories(Drain(target)).size() == 2, "the static data completes the territories");
  Process(EntityGroup::Kind::TerritoryStaticData, TerritoryStatic({7}));
  Check(!Drain(target).contains("territory"), "a partial static resend reports nothing lost");

  // A static entry without its own territory id is keyed by the map key; an unknown slot state goes out as a number.
  game::TerritoriesStaticDataResponse keyed;
  (*keyed.mutable_territories())[12].add_nodeids(120);
  Process(EntityGroup::Kind::TerritoryStaticData, keyed);
  slots(
      55,
      {{7, Slot::TERRITORYSLOTSTATE_OWNED}, {8, Slot::TERRITORYSLOTSTATE_TAKEOVER}, {12, Slot::TerritorySlotState(5)}});
  const auto keyed_sent = territories(Drain(target));
  Check(keyed_sent.size() == 1 && keyed_sent[0].at("territory_id") == 12 && keyed_sent[0].at("state") == 5
            && keyed_sent[0].at("node_ids") == json::parse("[120]"),
        "a keyed static entry and an unknown state are sent");

  // Joining another alliance ends the old set; leaving one does too. A profile that lists none first does not.
  OwnProfile(77);
  const auto left = territories(Drain(target));
  Check(left.size() == 3 && std::ranges::all_of(left, [](const json& r) { return r.at("type") == "lost_territory"; }),
        "an alliance change reports the old territories as lost");
  slots(77, {{9, Slot::TERRITORYSLOTSTATE_OWNED}});
  const auto joined = territories(Drain(target));
  Check(joined.size() == 1 && joined[0].at("type") == "territory" && joined[0].at("territory_id") == 9,
        "the new alliance's territories are sent");
  OwnProfile(0);
  const auto gone = territories(Drain(target));
  Check(gone.size() == 1 && gone[0] == json::parse(R"({"type":"lost_territory","territory_id":9})"),
        "leaving the alliance reports its territories as lost");
}
namespace models                      = Digit::PrimePlatform::Models;
constexpr const char* kMilestoneEvent = "1584fa0000000000000000000000000000000001";
constexpr const char* kRankedEvent    = "9a68b50000000000000000000000000000000002";
// An event with the own row, the other players' rows and a group name, none of which may leave the mod but the own
// score, position and rank.
models::EventModel* AddEvent(models::Events& events, const char* cid, models::PlacementType placement)
{
  auto* event = events.add_tournaments();
  event->set_configid(cid);
  event->set_source("generic::player");
  event->set_eventtype("tournament");
  event->set_category(models::EVENTCATEGORIES_STANDARD);
  event->set_placementtype(placement);
  event->set_groupname("group-name");
  event->set_categorygroupid("None");
  auto* schedule = event->mutable_schedule();
  schedule->set_term("None");
  schedule->set_roundnumber(3);
  schedule->mutable_announce()->set_seconds(900);
  schedule->mutable_start()->set_seconds(1000);
  schedule->mutable_display()->set_seconds(2000);
  schedule->mutable_delay()->set_seconds(3000);
  schedule->mutable_end()->set_seconds(4000);
  event->mutable_metadata()->set_priority(5);
  event->mutable_metadata()->set_visualassetfilename("None");
  event->mutable_metadata()->add_groupinstances()->add_values(77);
  auto* segment = event->add_segments();
  segment->set_type(models::SEGMENTTYPE_RANGEMULTI);
  for (const auto& [from, to, chest] : {std::tuple{240, 240, "chest_1"}, std::tuple{600, 600, "chest_2"}}) {
    auto* reward = segment->add_rewards();
    reward->add_position(from);
    reward->add_position(to);
    reward->set_amount(1);
    reward->set_type(chest);
  }
  auto* own = event->mutable_ranking();
  own->set_id("own-account-id");
  own->set_instanceid(41);
  own->set_scoredouble(545);
  own->set_score(545);
  own->set_position(12);
  own->set_rank(2);
  auto* other = event->add_ranks();
  other->set_id("other-player-id");
  other->set_scoredouble(99999);
  auto* entry = event->mutable_entrydata();
  entry->set_isregistered(true);
  entry->set_lastclaimedrewardindex(-1);
  return event;
}
void ListEvents(const models::Events& events)
{ ProcessEvents({store.Generation(), events.SerializeAsString()}); }
// A score notification for one event: no score when `score` is negative.
void Notify(const char* cid, int64_t modified, double score, int32_t claimed, bool can_claim = false,
            int32_t position = 12)
{
  models::EventNotificationResponse response;
  auto*                             notification = response.add_tournamentnotifications();
  notification->set_configid(cid);
  notification->mutable_modified()->set_seconds(modified);
  auto* rank = notification->mutable_playerrank();
  rank->set_id("own-account-id");
  rank->set_instanceid(41);
  rank->set_position(position);
  if (score >= 0)
    rank->set_scoredouble(score);
  auto* entry = notification->mutable_entrydata();
  entry->set_isregistered(true);
  entry->set_canclaim(can_claim);
  entry->set_lastclaimedrewardindex(claimed);
  ProcessEventNotifications({store.Generation(), response.SerializeAsString()});
}
json Only(const std::map<std::string, json>& uploads, const char* type)
{
  const auto found = uploads.find(type);
  return found == uploads.end() ? json::array() : found->second;
}
void EventShapes()
{
  auto           target = Target();
  models::Events events;
  AddEvent(events, kMilestoneEvent, models::PLACEMENTTYPE_MILESTONE);
  auto* ranked = AddEvent(events, kRankedEvent, models::PLACEMENTTYPE_POSITION);
  ranked->set_source("generic::alliance");
  ranked->set_categorygroupid(kMilestoneEvent);
  ranked->set_category(models::EVENTCATEGORIES_BATTLEPASSSEASON);
  ranked->mutable_schedule()->set_term("weekly");
  ranked->mutable_schedule()->mutable_nextstart()->set_seconds(5000);
  ranked->mutable_metadata()->set_priority(-2);
  ranked->mutable_metadata()->set_visualassetfilename("event_banner.png");
  auto* range = ranked->mutable_segments(0)->mutable_rewards(1);
  range->set_position(0, 2);
  range->set_position(1, 10);
  ranked->mutable_segments(0)->mutable_rewards(0)->set_position(1, 1);
  ranked->mutable_segments(0)->mutable_rewards(0)->set_position(0, 1);
  ranked->mutable_ranking()->set_scoredouble(1.5e16 + 0.5);
  ListEvents(events);
  const auto uploads = Drain(target);
  Check(Only(uploads, "event")
            == json::parse(std::string(R"([{"type":"event","cid":")") + kMilestoneEvent
                           + R"(","parent":"","source":"player",
              "category":0,"placement":1,"term":"none","round":3,"announce":900,"start":1000,"display":2000,"delay":3000,
              "end":4000,"next_start":0,"priority":5,"asset":"","milestones":[{"at":240,"reward":"chest_1","amount":1},
              {"at":600,"reward":"chest_2","amount":1}]},{"type":"event","cid":")"
                           + kRankedEvent + R"(","parent":")" + kMilestoneEvent
                           + R"(","source":"alliance","category":5,"placement":0,"term":"weekly",
              "round":3,"announce":900,"start":1000,"display":2000,"delay":3000,"end":4000,"next_start":5000,
              "priority":-2,"asset":"event_banner.png","ranks":[{"from":1,"to":1,"reward":"chest_1","amount":1},
              {"from":2,"to":10,"reward":"chest_2","amount":1}]}])"),
        "event wire fixture: milestones, ranks, negative priority");
  const auto progress = Only(uploads, "event_progress");
  Check(progress.size() == 2
            && progress[0]
                   == json::parse(std::string(R"({"type":"event_progress","cid":")") + kMilestoneEvent
                                  + R"(","start":1000,"score":545,"registered":true,"can_claim":false,"claimed":-1})"),
        "milestone progress has no position or rank");
  Check(progress[1].at("position") == 12 && progress[1].at("rank") == 2 && progress[1].at("score").is_number_float()
            && progress[1].at("score").get<double>() == 1.5e16,
        "ranked progress has the own position and rank, and a large score stays a number");
  for (const auto& [type, records] : uploads) {
    const auto text = records.dump();
    Check(text.find("own-account-id") == std::string::npos && text.find("other-player-id") == std::string::npos
              && text.find("99999") == std::string::npos && text.find("group-name") == std::string::npos
              && text.find("41") == std::string::npos && text.find("77") == std::string::npos,
          "no id, other player's row, group or instance is sent");
  }

  // A milestone event without rewards, or without a segment, has an empty list.
  models::Events empty;
  AddEvent(empty, kMilestoneEvent, models::PLACEMENTTYPE_MILESTONE)->mutable_segments(0)->clear_rewards();
  ListEvents(empty);
  Check(Only(Drain(target), "event")[0].at("milestones") == json::array(), "an empty milestone list is kept");
  empty.mutable_tournaments(0)->clear_segments();
  empty.mutable_tournaments(0)->mutable_metadata()->set_priority(6);
  ListEvents(empty);
  Check(Only(Drain(target), "event")[0].at("milestones") == json::array(), "an event without a segment has none");

  // A source outside the known three is not sent, and nor is its progress.
  models::Events unknown;
  AddEvent(unknown, "0000000000000000000000000000000000000003", models::PLACEMENTTYPE_MILESTONE)
      ->set_source("generic::someone");
  ListEvents(unknown);
  Check(Drain(target).empty(), "an unknown source is not sent");
}
void EventDedupe()
{
  auto           target = Target();
  models::Events events;
  auto*          milestone = AddEvent(events, kMilestoneEvent, models::PLACEMENTTYPE_MILESTONE);
  auto*          ranked    = AddEvent(events, kRankedEvent, models::PLACEMENTTYPE_POSITION);
  ListEvents(events);
  Drain(target);
  ListEvents(events);
  Check(Drain(target).empty(), "an identical events group sends nothing");

  // Other players move the own position in a milestone event: nothing changes.
  milestone->mutable_ranking()->set_position(13);
  milestone->mutable_ranking()->set_relativeposition(4);
  ListEvents(events);
  Check(Drain(target).empty(), "position drift in a milestone event sends nothing");

  // A score or a ranked position changes progress only.
  milestone->mutable_ranking()->set_scoredouble(600);
  ranked->mutable_ranking()->set_position(11);
  now += std::chrono::seconds(60);
  ListEvents(events);
  const auto ranking = Drain(target);
  Check(!ranking.contains("event") && Only(ranking, "event_progress").size() == 2,
        "a ranking change sends progress, not the event");

  // The same progress from the next events group is unchanged.
  now += std::chrono::seconds(60);
  Notify(kMilestoneEvent, 1500, 700, -1);
  const auto notified = Only(Drain(target), "event_progress");
  Check(notified.size() == 1 && notified[0].at("score") == 700, "a notification sends its score");
  milestone->mutable_ranking()->set_scoredouble(700);
  now += std::chrono::seconds(60);
  ListEvents(events);
  Check(Drain(target).empty(), "the events group repeating the notified progress sends nothing");
  Notify(kMilestoneEvent, 1600, 700, -1);
  Check(Drain(target).empty(), "a later notification with the same progress sends nothing");

  // A schedule change is a new event record.
  milestone->mutable_schedule()->mutable_display()->set_seconds(2100);
  ListEvents(events);
  Check(Only(Drain(target), "event").size() == 1, "a changed schedule sends the event again");
}
void EventProgressRules()
{
  auto target = Target();
  Notify(kMilestoneEvent, 1100, 10, -1);
  Check(Drain(target).empty(), "progress for an event never listed is dropped");

  models::Events events;
  auto*          event = AddEvent(events, kMilestoneEvent, models::PLACEMENTTYPE_MILESTONE);
  event->mutable_entrydata()->set_lastclaimedrewardindex(1);
  ListEvents(events);
  Drain(target);
  now += std::chrono::seconds(60);
  // A stale claimed index from a notification does not undo a claim of the same round.
  Notify(kMilestoneEvent, 1200, 650, -1, true);
  auto progress = Only(Drain(target), "event_progress");
  Check(progress.size() == 1 && progress[0].at("claimed") == 1 && progress[0].at("can_claim") == true
            && progress[0].at("score") == 650,
        "claimed is the highest index seen in the round");
  // A notification without a score keeps the last one.
  now += std::chrono::seconds(60);
  Notify(kMilestoneEvent, 1300, -1, 2);
  progress = Only(Drain(target), "event_progress");
  Check(progress.size() == 1 && progress[0].at("score") == 650 && progress[0].at("claimed") == 2,
        "a notification without a score keeps the last score");
  // A fractional score stays fractional.
  now += std::chrono::seconds(60);
  Notify(kMilestoneEvent, 1400, 650.25, 2);
  progress = Only(Drain(target), "event_progress");
  Check(progress.size() == 1 && progress[0].at("score") == 650.25, "a fractional score is sent as it is");

  // A new round starts over.
  now += std::chrono::seconds(60);
  event->mutable_schedule()->mutable_start()->set_seconds(5000);
  event->mutable_schedule()->mutable_display()->set_seconds(6000);
  event->mutable_schedule()->set_roundnumber(4);
  event->mutable_ranking()->set_scoredouble(0);
  event->mutable_ranking()->set_score(0);
  event->mutable_entrydata()->set_lastclaimedrewardindex(-1);
  ListEvents(events);
  const auto round = Drain(target);
  progress         = Only(round, "event_progress");
  Check(Only(round, "event").size() == 1 && progress.size() == 1 && progress[0].at("start") == 5000
            && progress[0].at("claimed") == -1 && progress[0].at("score") == 0,
        "a new round resets claimed and score");
  now += std::chrono::seconds(60);
  Notify(kMilestoneEvent, 5100, -1, -1);
  Check(Drain(target).empty(), "a notification without a score in a new round does not bring back the old score");

  // A notification names no round: one after the listed round's scoring window (a reset not yet listed), or one from
  // an earlier round, is dropped.
  now += std::chrono::seconds(60);
  Notify(kMilestoneEvent, 6100, 10, -1);
  Check(Drain(target).empty(), "a notification after the listed round's display time is dropped");
  Notify(kMilestoneEvent, 1500, 900, 5, true);
  Check(Drain(target).empty(), "a late notification from an earlier round is dropped");

  // Within a round the score only grows.
  Notify(kMilestoneEvent, 5200, 300, -1);
  progress = Only(Drain(target), "event_progress");
  Check(progress.size() == 1 && progress[0].at("score") == 300 && !progress[0].contains("modified"),
        "a notification in the listed round is sent");
  now += std::chrono::seconds(60);
  event->clear_ranking();
  ListEvents(events);
  Check(Drain(target).empty(), "a group without a ranking keeps the score");
  event->mutable_ranking()->set_scoredouble(100);
  ListEvents(events);
  Check(Drain(target).empty(), "a group with a lower score keeps the higher one");
  event->mutable_ranking()->set_scoredouble(400);
  ListEvents(events);
  progress = Only(Drain(target), "event_progress");
  Check(progress.size() == 1 && progress[0].at("score") == 400, "a higher score from a group is sent");

  // A target without events receives nothing.
  auto off   = SyncTargetConfig{Options()};
  off.events = false;
  Delivery other;
  other.Configure(off);
  ListEvents(events);
  Notify(kMilestoneEvent, 5300, 500, -1);
  Check(Drain(other).empty(), "a target without events receives neither stream");
}
// Without a ranking in the events list, a ranked event keeps its last position and rank within the round, as the
// score is kept.
void EventRankedCarry()
{
  auto           target = Target();
  models::Events events;
  auto*          ranked = AddEvent(events, kRankedEvent, models::PLACEMENTTYPE_POSITION);
  ListEvents(events);
  auto progress = Only(Drain(target), "event_progress");
  Check(progress.size() == 1 && progress[0].at("position") == 12 && progress[0].at("rank") == 2, "ranked progress");
  now += std::chrono::seconds(60);
  ranked->clear_ranking();
  ListEvents(events);
  Check(Drain(target).empty(), "a list without a ranking keeps the last score, position and rank");
  ranked->mutable_schedule()->mutable_start()->set_seconds(5000);
  ranked->mutable_schedule()->mutable_display()->set_seconds(6000);
  ListEvents(events);
  progress = Only(Drain(target), "event_progress");
  Check(progress.size() == 1 && progress[0].at("position") == 0 && progress[0].at("rank") == 0,
        "a new round does not carry them");
}
// An own score only grows within a round, but a group's score is the game's own total: it can drop when the player
// changes alliance.
void EventGroupScore()
{
  auto           target = Target();
  models::Events events;
  auto*          alliance = AddEvent(events, kMilestoneEvent, models::PLACEMENTTYPE_MILESTONE);
  alliance->set_source("generic::alliance");
  alliance->mutable_ranking()->set_scoredouble(500);
  ListEvents(events);
  Drain(target);
  now += std::chrono::seconds(60);
  alliance->mutable_ranking()->set_scoredouble(200);
  ListEvents(events);
  auto progress = Only(Drain(target), "event_progress");
  Check(progress.size() == 1 && progress[0].at("score") == 200, "a lower group score is taken as it is");
  now += std::chrono::seconds(60);
  alliance->clear_ranking();
  ListEvents(events);
  Check(Drain(target).empty(), "a group list without a ranking keeps the last score");
}
// An event with a folder (bucket) on the Events screen; the id and art id are set to show they never leave the mod.
models::EventModel* AddFolderEvent(models::Events& events, const char* cid, const std::string& trans_id,
                                   int64_t sort_order = 0)
{
  auto* event  = AddEvent(events, cid, models::PLACEMENTTYPE_MILESTONE);
  auto* bucket = event->mutable_metadata()->mutable_bucket();
  bucket->set_id(7777);
  bucket->set_transid(trans_id);
  bucket->set_artid("folder-art");
  bucket->set_sortorder(sort_order);
  event->mutable_metadata()->add_scoringinfo()->set_id(1);
  return event;
}
void EventFolders()
{
  auto           target = Target();
  const char*    plain  = "5eed0000000000000000000000000000000000a1";
  const char*    zero   = "5eed0000000000000000000000000000000000a2";
  const char*    sorted = "5eed0000000000000000000000000000000000a3";
  const char*    badid  = "5eed0000000000000000000000000000000000a4";
  const char*    empty  = "5eed0000000000000000000000000000000000a5";
  const char*    longid = "5eed0000000000000000000000000000000000a6";
  models::Events events;
  AddEvent(events, plain, models::PLACEMENTTYPE_MILESTONE);
  AddFolderEvent(events, zero, "fold_zero_bucket", 0);
  AddFolderEvent(events, sorted, "m9.fold:two-bucket", 12);
  AddFolderEvent(events, badid, "has space");
  AddFolderEvent(events, empty, "");
  AddFolderEvent(events, longid, std::string(65, 'a'));
  ListEvents(events);
  std::map<std::string, json> records;
  for (const auto& record : Only(Drain(target), "event"))
    records[record.at("cid")] = record;
  Check(records.size() == 6, "every event is sent");
  Check(!records.at(plain).contains("bucket") && !records.at(plain).contains("bucket_sort"),
        "an event without a bucket has no folder fields");
  Check(records.at(zero).at("bucket") == "fold_zero_bucket" && records.at(zero).at("bucket_sort") == 0
            && records.at(zero).at("bucket_sort").is_number_integer(),
        "bucket_sort is sent when it is 0");
  Check(records.at(sorted).at("bucket") == "m9.fold:two-bucket" && records.at(sorted).at("bucket_sort") == 12,
        "bucket and sort order");
  for (const auto* cid : {badid, empty, longid})
    Check(!records.at(cid).contains("bucket") && !records.at(cid).contains("bucket_sort"),
          "an invalid translation id drops both folder fields");
  for (const auto& [cid, record] : records)
    Check(record.dump().find("7777") == std::string::npos && record.dump().find("folder-art") == std::string::npos,
          "the bucket id and art id are never sent");
}
void EventUnlockCost()
{
  auto target = Target();
  // The same event, sent with a cost and without: the cost adds one key and nothing else changes.
  const auto sent = [&](const std::function<void(content::Resource*)>& set_cost) {
    store.Reset();
    models::Events events;
    auto*          event = AddFolderEvent(events, "5eed0000000000000000000000000000000000e1", "unlock_bucket", 3);
    if (set_cost)
      set_cost(event->mutable_metadata()->mutable_rewardunlockcost());
    ListEvents(events);
    return Only(Drain(target), "event")[0];
  };
  const auto none = sent(nullptr);
  Check(!none.contains("unlock_cost"), "an event without a cost has no unlock_cost");
  const auto narrow = sent([](content::Resource* cost) {
    cost->set_id("2640856342");
    cost->set_amount(500);
  });
  Check(narrow.at("unlock_cost") == json::parse(R"({"rid":"2640856342","amount":500})"), "the cost");
  auto without = narrow;
  without.erase("unlock_cost");
  Check(without.dump() == none.dump(), "everything else is as without a cost");
  const auto wide = sent([](content::Resource* cost) {
    cost->set_id("1");
    cost->set_amountulong(9000000000ULL);
  });
  Check(wide.at("unlock_cost") == json::parse(R"({"rid":"1","amount":9000000000})"), "amount from amountUlong");
  const auto both = sent([](content::Resource* cost) {
    cost->set_id("7");
    cost->set_amount(5);
    cost->set_amountulong(99);
  });
  Check(both.at("unlock_cost").at("amount") == 5, "amount wins when it is set");
  Check(!sent([](content::Resource* cost) { cost->set_id("7"); }).contains("unlock_cost"), "no amount: left out");
  Check(!sent([](content::Resource* cost) { cost->set_amount(5); }).contains("unlock_cost"), "no id: left out");
  Check(!sent([](content::Resource* cost) {
           cost->set_id("12a");
           cost->set_amount(5);
         }).contains("unlock_cost"),
        "a non-digit id: left out");
  Check(!sent([](content::Resource* cost) {
           cost->set_id(std::string(21, '1'));
           cost->set_amount(5);
         }).contains("unlock_cost"),
        "an id of 21 digits: left out");
  Check(sent([](content::Resource* cost) {
          cost->set_id(std::string(20, '1'));
          cost->set_amount(5);
        }).contains("unlock_cost"),
        "an id of 20 digits is sent");
  const auto exact = sent([](content::Resource* cost) {
    cost->set_id("7");
    cost->set_amountulong((uint64_t{1} << 53) - 1);
  });
  Check(exact.at("unlock_cost").at("amount") == (uint64_t{1} << 53) - 1, "the largest exact amount is sent");
  Check(!sent([](content::Resource* cost) {
           cost->set_id("7");
           cost->set_amountulong(uint64_t{1} << 53);
         }).contains("unlock_cost"),
        "an amount a JSON reader cannot hold exactly: left out");
}
// A notification counts within the scoring window: start to display, or to end when the event has no display time,
// or without an upper bound when it has neither.
void EventNotificationWindow()
{
  auto           target = Target();
  models::Events events;
  auto*          no_display = AddEvent(events, kMilestoneEvent, models::PLACEMENTTYPE_MILESTONE);
  no_display->mutable_schedule()->clear_display();
  auto* open_ended = AddEvent(events, kRankedEvent, models::PLACEMENTTYPE_POSITION);
  open_ended->mutable_schedule()->clear_display();
  open_ended->mutable_schedule()->clear_end();
  ListEvents(events);
  Drain(target);
  const auto score = [&](const char* cid, int64_t time, double value) {
    now += std::chrono::seconds(60);
    Notify(cid, time, value, -1);
    const auto sent = Only(Drain(target), "event_progress");
    return sent.size() == 1 ? sent[0].at("score").get<double>() : -1.0;
  };
  Check(score(kMilestoneEvent, 3500, 700) == 700, "without a display time, a notification up to the end counts");
  Check(score(kMilestoneEvent, 4500, 800) == -1.0, "without a display time, a notification after the end is dropped");
  Check(score(kMilestoneEvent, 900, 800) == -1.0, "a notification before the start is dropped");
  Check(score(kRankedEvent, 9000000, 700) == 700, "without display and end times there is no upper bound");
}
// The record holds only the game's own state: the same progress gives the same record in a new session, whatever
// times the notifications carry.
void EventProgressSessions()
{
  models::Events events;
  AddEvent(events, kMilestoneEvent, models::PLACEMENTTYPE_MILESTONE);
  AddEvent(events, kRankedEvent, models::PLACEMENTTYPE_POSITION);
  const auto session = [&](int64_t time) {
    store.Reset();
    now         = {};
    auto target = Target();
    ListEvents(events);
    Notify(kMilestoneEvent, time, 700, 1, true);
    Notify(kRankedEvent, time + 5, 800, -1);
    return Only(Drain(target), "event_progress");
  };
  const auto first  = session(1500);
  const auto second = session(1700);
  Check(first.size() == 2 && first == second, "event progress is identical in a new session");
  Check(!first[0].contains("modified") && !first[1].contains("modified"), "progress has no time of its own");
}
void EventEngagement()
{
  auto           target = Target();
  models::Events events;
  auto*          idle = AddEvent(events, kMilestoneEvent, models::PLACEMENTTYPE_MILESTONE);
  idle->clear_ranking();
  idle->mutable_entrydata()->set_isregistered(false);
  auto* claimed = AddEvent(events, kRankedEvent, models::PLACEMENTTYPE_MILESTONE);
  claimed->clear_ranking();
  claimed->mutable_entrydata()->set_isregistered(false);
  claimed->mutable_entrydata()->set_lastclaimedrewardindex(0);
  ListEvents(events);
  auto uploads  = Drain(target);
  auto progress = Only(uploads, "event_progress");
  Check(Only(uploads, "event").size() == 2 && progress.size() == 1 && progress[0].at("cid") == kRankedEvent
            && progress[0].at("claimed") == 0 && progress[0].at("score") == 0,
        "progress only for an event with a ranking, registration or claim");
  now += std::chrono::seconds(60);
  idle->mutable_entrydata()->set_isregistered(true);
  ListEvents(events);
  progress = Only(Drain(target), "event_progress");
  Check(progress.size() == 1 && progress[0].at("cid") == kMilestoneEvent && progress[0].at("registered") == true,
        "registering sends progress");
  // A new round resets a record already sent, even without a ranking or registration.
  now += std::chrono::seconds(60);
  idle->mutable_entrydata()->set_isregistered(false);
  idle->mutable_schedule()->mutable_start()->set_seconds(5000);
  idle->mutable_schedule()->mutable_display()->set_seconds(6000);
  ListEvents(events);
  progress = Only(Drain(target), "event_progress");
  Check(progress.size() == 1 && progress[0].at("start") == 5000 && progress[0].at("registered") == false
            && progress[0].at("claimed") == -1,
        "a new round resets an earlier record");
}
void EventThrottle()
{
  auto           target = Target();
  models::Events events;
  auto*          milestone = AddEvent(events, kMilestoneEvent, models::PLACEMENTTYPE_MILESTONE);
  ListEvents(events);
  // Progress waits for the event record it belongs to.
  auto first = Take(target);
  Check(first.stream == Stream::kEvents, "the event record goes first");
  target.Complete(std::move(first), false, store.Generation(), now);
  Check(!target.Next(store, now), "progress waits while the event record is retried");
  now += std::chrono::seconds(1);
  Check(Send(target)[0].at("type") == "event", "the event record is retried");
  const auto sent = now;
  Check(Send(target)[0].at("type") == "event_progress", "then progress follows");

  // Within a minute, changes wait and coalesce; event records do not wait.
  Notify(kMilestoneEvent, 1100, 600, -1);
  Notify(kMilestoneEvent, 1110, 700, 0);
  Check(!target.Next(store, now), "progress waits a minute after the last upload");
  milestone->mutable_ranking()->set_scoredouble(700);
  milestone->mutable_entrydata()->set_lastclaimedrewardindex(0);
  AddEvent(events, kRankedEvent, models::PLACEMENTTYPE_POSITION);
  ListEvents(events);
  now         = sent + std::chrono::seconds(30);
  auto listed = Take(target);
  Check(listed.stream == Stream::kEvents && listed.Records().size() == 1, "a new event is not held back");
  target.Complete(std::move(listed), true, store.Generation(), now);
  now = sent + std::chrono::seconds(59);
  Check(!target.Next(store, now), "still within the minute");
  now                 = sent + std::chrono::seconds(60);
  const auto progress = Send(target);
  Check(progress.size() == 2 && progress[0].at("score") == 700 && progress[0].at("claimed") == 0,
        "after the minute, the latest progress of each event is sent once");
  Check(!target.Next(store, now), "nothing more to send");
}
void TranslationHashes()
{
  // Category ids of the game's translations are the hash of the category name; the event row came off the wire with
  // its config id. The rest pin the tail lengths and UTF-8 bytes.
  for (const auto& [key, hash] : std::initializer_list<std::pair<const char*, int32_t>>{
           {"event", 562790140},
           {"ships", -911645305},
           {"bundle", 1436203574},
           {"chests", 224311499},
           {"materials", 65760363},
           {"desc_5eed000000000000000000000000000000000007", -805544723},
           {"", -522541262},
           {"a", 1261369207},
           {"ab", 1630410231},
           {"abc", 94404417},
           {"abcd", 1129599440},
           {"title_1584fa0000000000000000000000000000000001", -537400642},
           {"scoring_info_table_2_1584fa0000000000000000000000000000000001", -199490572},
           {"Pr\xc3\xa9"
            "fixe \xe2\x9c\x93",
            -1317298971}})
    Check(TranslationKeyHash(key) == hash, "MurmurHash3 x86 32-bit, seed 1701");
}
std::string Key(const char* prefix, const char* cid)
{ return std::string(prefix) + cid; }
// The game's localization as the tests have it. A text it has is found by (category, key); one it does not have
// answers with the placeholder in category `event` and with nothing in `buckets`, like the game.
struct FakeGame {
  std::map<std::pair<std::string, std::string>, std::string> texts;
  std::string                                                placeholder = "Retrieving...";
  std::vector<std::pair<std::string, std::string>>           asked;        // every question, in order
  bool                                                       deaf = false; // it cannot be asked
  bool                                                       echo = false; // an unknown key answers with itself
  void Event(const char* prefix, const char* cid, const char* text)
  { texts[{"event", Key(prefix, cid)}] = text; }
  void Bucket(const char* id, const char* text)
  { texts[{"buckets", id}] = text; }
  TextLookup Lookup()
  {
    return [this](const std::string& category, const std::string& key) -> std::optional<std::string> {
      asked.emplace_back(category, key);
      if (deaf)
        return std::nullopt;
      const auto found = texts.find({category, key});
      if (found != texts.end())
        return found->second;
      if (echo)
        return key;
      return category == "event" ? placeholder : std::string();
    };
  }
  // How often a key was asked for; the question that finds the placeholder is not a key of any event.
  size_t Asked(const char* category, const std::string& key) const
  { return static_cast<size_t>(std::ranges::count(asked, std::pair<std::string, std::string>{category, key})); }
  size_t Probes() const
  {
    return static_cast<size_t>(std::ranges::count_if(
        asked, [](const auto& question) { return question.second.find("placeholder_probe") != std::string::npos; }));
  }
  std::set<std::string> EventKeys() const
  {
    std::set<std::string> keys;
    for (const auto& [category, key] : asked)
      if (category == "event" && key.find("placeholder_probe") == std::string::npos)
        keys.insert(key);
    return keys;
  }
};
// One frame tick of the game thread, then the job it posts. Returns how many questions it asked the game.
size_t Frame(FakeGame& game, size_t limit = kTextLookupsPerFrame)
{
  const auto before = game.asked.size();
  if (const auto generation = PollEventTexts(game.Lookup(), now, limit))
    ProcessEventTextResults({*generation, {}});
  return game.asked.size() - before;
}
// Frames at one moment until nothing is left to ask.
void Settle(FakeGame& game)
{
  for (int i = 0; i < 50 && Frame(game); ++i) {}
}
// The game says that translations changed. Looked up again once the game has had a moment to apply them.
void Changed(FakeGame& game, const char* section, bool by_hash = false)
{
  now += std::chrono::seconds(60); // refreshes follow each other by a minute at least
  content::DynamicTranslationsContainer container;
  auto*                                 added = container.add_sections();
  if (by_hash)
    added->set_sectionhash(TranslationKeyHash(section));
  else
    added->set_section(section);
  ProcessTranslationNews({store.Generation(), container.SerializeAsString()});
  Frame(game);
  now += std::chrono::seconds(2);
  Settle(game);
}
void EventTexts()
{
  auto           target = Target();
  FakeGame       game;
  const auto     cid = kMilestoneEvent;
  models::Events events;
  auto*          milestone = AddEvent(events, cid, models::PLACEMENTTYPE_MILESTONE);
  for (const int id : {2, 1, 2})
    milestone->mutable_metadata()->add_scoringinfo()->set_id(id);
  game.Event("title_", cid, "Polaron <b>Mastery</b>");
  game.Event("desc_long_", cid, "Line one\r\n \r\nScore by <color=#2B9FD9>spending</color>.");
  game.Event("scoring_info_title_1_", cid, "Hostiles");
  game.Event("scoring_info_table_1_", cid, "Defeat 1 | 10 pts\r\nDefeat 2 | 25 pts");
  game.Event("scoring_info_title_2_", cid, "Spend");
  game.Event("scoring_info_table_2_", cid, "Spend 1 | 100 pts");
  game.Event("scoring_info_title_3_", cid, "Not a block of this event");
  game.Event("subtitle_", cid, "[PH] Subtitle");
  ListEvents(events);
  auto uploads = Drain(target);
  Check(Only(uploads, "event").size() == 1, "the event record goes at once");
  Check(Only(uploads, "event_text").empty(), "texts wait for the game thread's lookup");
  Check(Frame(game) > 0, "the game thread asks the game");
  uploads = Drain(target);
  Check(Only(uploads, "event_text") == json::parse(std::string(R"([{"type":"event_text","cid":")") + cid + R"(",
              "name":"Polaron <b>Mastery</b>","description":"Line one\n \nScore by <color=#2B9FD9>spending</color>.",
              "scoring_blocks":[{"title":"Spend","lines":["Spend 1 | 100 pts"]},
              {"title":"Hostiles","lines":["Defeat 1 | 10 pts","Defeat 2 | 25 pts"]}]}])"),
        "text wire fixture: raw markup, \\r\\n as \\n, blocks in the event's order, the label missing");
  Check(game.EventKeys()
            == std::set<std::string>{Key("title_", cid), Key("desc_", cid), Key("desc_long_", cid),
                                     Key("scoring_info_title_1_", cid), Key("scoring_info_table_1_", cid),
                                     Key("scoring_info_title_2_", cid), Key("scoring_info_table_2_", cid)},
        "only the keys of the event, and the scoring ids its metadata lists, are asked");

  // The label is there at the next retry: the whole record goes again.
  game.Event("desc_", cid, "Solo Milestone");
  now += std::chrono::seconds(5);
  Settle(game);
  uploads = Drain(target);
  Check(Only(uploads, "event_text").size() == 1 && Only(uploads, "event_text")[0].at("label") == "Solo Milestone"
            && Only(uploads, "event_text")[0].at("scoring_blocks").size() == 2,
        "a new text sends the full record");

  // Listing the event again asks nothing new, and sends nothing when nothing changed.
  const auto asked = game.asked.size();
  ListEvents(events);
  Settle(game);
  Check(game.asked.size() == asked, "a key that was asked for is not asked again by a new list");
  Check(Drain(target).empty(), "unchanged texts are not sent again");

  // An event the game has no text for has no text record; a name makes one with the name alone.
  models::Events later;
  AddEvent(later, kRankedEvent, models::PLACEMENTTYPE_POSITION);
  ListEvents(later);
  Settle(game);
  Drain(target);
  game.Event("subtitle_", kRankedEvent, "Subtitle");
  now += std::chrono::seconds(60);
  Settle(game);
  Check(Only(Drain(target), "event_text").empty(), "an event with no text of its own has no text record");
  Check(game.Asked("event", Key("subtitle_", kRankedEvent)) == 0,
        "a subtitle is not part of the record, and not asked");
  game.Event("title_", kRankedEvent, "Ranked");
  now += std::chrono::seconds(300);
  Settle(game);
  Check(Only(Drain(target), "event_text")
            == json::parse(std::string(R"([{"type":"event_text","cid":")") + kRankedEvent + R"(","name":"Ranked"}])"),
        "a name that turns up later is sent");

  // A scoring block the event gains later is sent with the texts already known.
  milestone->mutable_metadata()->clear_scoringinfo();
  milestone->mutable_metadata()->add_scoringinfo()->set_id(1);
  ListEvents(events);
  Settle(game);
  uploads = Drain(target);
  Check(Only(uploads, "event_text").size() == 1 && Only(uploads, "event_text")[0].at("scoring_blocks").size() == 1,
        "the blocks follow the event's scoring ids");
}
void AddChest(content::TournamentBundlesResponse& response, int64_t id)
{ response.add_bundles()->set_bundleid(id); }
void ProcessChests(const content::TournamentBundlesResponse& response)
{ ProcessEventChests({store.Generation(), response.SerializeAsString()}); }
void EventChests()
{
  auto                               target = Target();
  content::TournamentBundlesResponse bundles;
  AddChest(bundles, 1);
  auto* full = bundles.mutable_bundles(0);
  full->mutable_metadata()->set_bundlemultiplier("3");
  full->add_cost()->set_quantity(5);
  full->add_requirements()->set_type("faction_standing");
  auto* contents = full->mutable_content();
  AddItem(contents->mutable_static_(), "2640856342", "Resource", -7500);
  AddItem(contents->mutable_multiplied(), "2640856342", "resource", 22500);
  AddItem(contents->add_dynamic(), "182221633", "officer_shard", 3);
  AddItem(contents->mutable_dynamic(0), "182221633", "officer_shard", 5);
  AddItem(contents->add_dynamic(), "815140070", "Some_New_Type", 40);
  AddItem(contents->mutable_showcase(), "2640856342", "resource", -7500);
  AddChest(bundles, 2);
  AddChest(bundles, 3);
  // Chests before the list are held; then only the ones a listed event names go.
  ProcessChests(bundles);
  Check(Drain(target).empty(), "chests wait for an event that names them");
  models::Events events;
  AddEvent(events, kMilestoneEvent, models::PLACEMENTTYPE_MILESTONE);
  ListEvents(events);
  auto uploads = Drain(target);
  Check(Only(uploads, "event_chest") == json::parse(R"([{"type":"event_chest","chest":"chest_1","multiplier":"3",
            "items":[{"id":"2640856342","type":"resource","qty":-7500,"kind":"static"},
            {"id":"2640856342","type":"resource","qty":22500,"kind":"multiplied"},
            {"id":"182221633","type":"officer_shard","qty":3,"kind":"dynamic","pool":0},
            {"id":"182221633","type":"officer_shard","qty":5,"kind":"dynamic","pool":0},
            {"id":"815140070","type":"some_new_type","qty":40,"kind":"dynamic","pool":1},
            {"id":"2640856342","type":"resource","qty":-7500,"kind":"showcase"}]},
            {"type":"event_chest","chest":"chest_2","items":[]}])"),
        "chest wire fixture: each kind, pools, multiplier, negative quantities, an empty chest, no cost");

  // Unchanged chests send nothing; a changed one goes again; one an event names later goes then.
  ProcessChests(bundles);
  Check(Drain(target).empty(), "unchanged chests are not sent again");
  contents->mutable_static_()->mutable_items(0)->set_quantity(1);
  ProcessChests(bundles);
  uploads = Drain(target);
  Check(Only(uploads, "event_chest").size() == 1 && Only(uploads, "event_chest")[0].at("chest") == "chest_1",
        "a changed chest is sent");
  events.mutable_tournaments(0)->mutable_segments(0)->mutable_rewards(1)->set_type("chest_3");
  ListEvents(events);
  uploads = Drain(target);
  Check(Only(uploads, "event_chest") == json::parse(R"([{"type":"event_chest","chest":"chest_3","items":[]}])"),
        "a chest an event names later is sent then");

  // Chests after the list are sent at once.
  content::TournamentBundlesResponse later;
  AddChest(later, 1);
  AddChest(later, 4);
  later.mutable_bundles(0)->mutable_metadata()->set_bundlemultiplier("15");
  ProcessChests(later);
  uploads = Drain(target);
  Check(Only(uploads, "event_chest") == json::parse(R"([{"type":"event_chest","chest":"chest_1","multiplier":"15",
            "items":[]}])"),
        "a chest named by a listed event is sent when it arrives; one no event names is not");
}
void EventTextSessions()
{
  // Chests outlive a session, so this event and its chests have ids of their own.
  const char*    cid    = "5e55100000000000000000000000000000000005";
  auto           target = Target();
  FakeGame       game;
  models::Events events;
  auto*          event = AddEvent(events, cid, models::PLACEMENTTYPE_MILESTONE);
  event->mutable_metadata()->add_scoringinfo()->set_id(1);
  event->mutable_segments(0)->mutable_rewards(0)->set_type("chest_51");
  event->mutable_segments(0)->mutable_rewards(1)->set_type("chest_52");
  game.Event("title_", cid, "Name");
  game.Event("desc_", cid, "Label");
  game.Event("scoring_info_table_1_", cid, "A | 1 pts\n\nB | 2 pts\n\n");
  content::TournamentBundlesResponse bundles;
  AddChest(bundles, 51);
  ProcessChests(bundles);
  ListEvents(events);
  Settle(game);
  auto       uploads  = Drain(target);
  const auto expected = json::parse(std::string(R"([{"type":"event_text","cid":")") + cid + R"(",
              "name":"Name","label":"Label","scoring_blocks":[{"lines":["A | 1 pts","","B | 2 pts"]}]}])");
  Check(Only(uploads, "event_text") == expected, "trailing empty lines go, inner ones stay");
  Check(Only(uploads, "event_chest").size() == 1, "the chest goes in the first session");
  Check(game.Probes() == 1, "the placeholder is learned once");

  // The next session lists the events again: the game is asked again, and the chests, which the client does not
  // send again, still go. Nothing is published for the session that ended.
  store.Reset();
  Frame(game);
  now += std::chrono::seconds(10);
  Frame(game);
  Check(Drain(target).empty(), "nothing of the old session is published");
  const auto asked = game.Asked("event", Key("title_", cid));
  ListEvents(events);
  Settle(game);
  uploads = Drain(target);
  Check(Only(uploads, "event_text") == expected && Only(uploads, "event_chest").size() == 1,
        "texts are looked up again, and chests sent again, in a new session once their events are listed");
  Check(game.Asked("event", Key("title_", cid)) > asked && game.Probes() == 2,
        "the new session learns the placeholder again");

  // A result of the old session that reaches the processing thread late is dropped.
  const auto old_generation = store.Generation();
  store.Reset();
  ListEvents(events);
  ProcessEventTextResults({old_generation, {}});
  Settle(game);
  Check(Only(Drain(target), "event_text") == expected, "a late result of an old session changes nothing");
}
void Delta(const char* section);
void EventTextOrder()
{
  auto           target = Target();
  FakeGame       game;
  models::Events events;
  AddEvent(events, kMilestoneEvent, models::PLACEMENTTYPE_MILESTONE);
  game.Event("title_", kMilestoneEvent, "Name");
  content::TournamentBundlesResponse bundles;
  AddChest(bundles, 1);
  ProcessChests(bundles);
  ListEvents(events);
  Settle(game);
  auto first = Take(target);
  Check(first.stream == Stream::kEvents, "the event record goes first");
  target.Complete(std::move(first), false, store.Generation(), now);
  Check(!target.Next(store, now), "texts and chests wait while the event record is retried");
  now += std::chrono::seconds(1);
  Check(Send(target)[0].at("type") == "event", "the event record is retried");
  std::set<std::string> types;
  while (auto upload = target.Next(store, now)) {
    types.insert(upload->Type());
    target.Complete(std::move(*upload), true, store.Generation(), now);
  }
  Check(types == std::set<std::string>{"event_progress", "event_text", "event_chest"}, "then the rest follows");
  // Texts are not throttled like progress.
  Notify(kMilestoneEvent, 1100, 600, -1);
  game.Event("title_", kMilestoneEvent, "New name");
  Delta("event");
  Frame(game);
  now += std::chrono::seconds(2);
  Settle(game);
  Check(Send(target)[0].at("name") == "New name", "a text change goes within the progress minute");
  Check(!target.Next(store, now), "progress still waits");
  // A target without events receives none of it.
  auto off_config   = Options();
  off_config.events = false;
  Delivery off;
  off.Configure(off_config);
  game.Event("desc_", kMilestoneEvent, "Label");
  Changed(game, "event");
  while (auto upload = off.Next(store, now)) {
    const std::string type = upload->Type();
    Check(!type.starts_with("event"), "nothing about events goes to a target without the option");
    off.Complete(std::move(*upload), true, store.Generation(), now);
  }
}
// The news that a translation section changed, without waiting for anything.
void Delta(const char* section)
{
  content::DynamicTranslationsContainer container;
  container.add_sections()->set_section(section);
  ProcessTranslationNews({store.Generation(), container.SerializeAsString()});
}
void EventTextRetries()
{
  auto           target = Target();
  FakeGame       game;
  models::Events events;
  AddEvent(events, kMilestoneEvent, models::PLACEMENTTYPE_MILESTONE);
  const auto cid = kMilestoneEvent;
  game.Event("title_", cid, "Name");
  ListEvents(events);
  // The game never has the label or the description. Ask every second for 100 minutes, and list the events again
  // every 40 s: the label is asked for at 0, 5, 20, 80 s, then every 5 minutes up to the 8th answer, then not again.
  std::vector<int> times;
  for (int second = 0; second <= 6000; ++second) {
    now = Clock::time_point{} + std::chrono::seconds(second);
    if (second % 40 == 0 && second)
      ListEvents(events);
    const auto before = game.Asked("event", Key("desc_", cid));
    Settle(game);
    if (second == 1)
      Drain(target);
    if (game.Asked("event", Key("desc_", cid)) > before)
      times.push_back(second);
  }
  Check(times == std::vector<int>{0, 5, 20, 80, 380, 680, 980, 1280},
        "a text the game does not have yet is asked for with backoff, then given up");
  Check(game.Asked("event", Key("desc_long_", cid)) == 8, "so is the description");
  Check(Drain(target).empty(), "nothing is sent again");
  Check(game.Probes() == 1, "the placeholder is asked for once");

  // A change in the game's translations asks the keys that are not waiting for a retry again, given-up ones too.
  game.Event("desc_long_", cid, "Long");
  Changed(game, "event");
  const auto after = Only(Drain(target), "event_text");
  Check(after.size() == 1 && after[0].at("description") == "Long" && after[0].at("name") == "Name",
        "the text turns up when the refresh asks the given-up key again");
}
void EventTextPlaceholder()
{
  const char*    cid    = "5eed0000000000000000000000000000000000c1";
  auto           target = Target();
  FakeGame       game;
  models::Events events;
  AddEvent(events, cid, models::PLACEMENTTYPE_MILESTONE);
  game.placeholder = "Lade...";
  game.Event("title_", cid, "Name");
  // The game cannot be asked: nothing is looked up, nor taken for a text, until it can.
  game.deaf = true;
  ListEvents(events);
  Check(Frame(game) == 1 && game.Probes() == 1, "only the placeholder is asked for");
  now += std::chrono::seconds(1);
  Check(Frame(game) == 0, "and not again at once");
  Check(Only(Drain(target), "event_text").empty(), "no text without answers");
  now += std::chrono::seconds(5);
  game.deaf = false;
  Settle(game);
  auto texts = Only(Drain(target), "event_text");
  Check(texts.size() == 1 && texts[0].at("name") == "Name" && !texts[0].contains("label"),
        "whatever equals the placeholder is not a text");
  Check(game.Probes() == 2, "the placeholder is asked for again when the first question got no answer");

  // An empty answer to the placeholder question is "not known yet" too, early in the session; a real one later.
  store.Reset();
  FakeGame early;
  early.placeholder = "";
  early.Event("title_", cid, "Name");
  ListEvents(events);
  Check(Frame(early) == 1 && early.Probes() == 1, "the placeholder question comes first");
  Check(Only(Drain(target), "event_text").empty(), "nothing is taken while the placeholder is unknown");
  early.placeholder = "Retrieving...";
  now += std::chrono::seconds(5);
  Settle(early);
  texts = Only(Drain(target), "event_text");
  Check(early.Probes() == 2 && texts.size() == 1 && texts[0].at("name") == "Name" && !texts[0].contains("label"),
        "a placeholder that is learned later is used from then on");

  // After 5 questions without a usable answer the session looks nothing up.
  store.Reset();
  FakeGame silent;
  silent.placeholder = "";
  silent.Event("title_", cid, "Name");
  ListEvents(events);
  for (int second = 0; second < 3000; ++second) {
    now = Clock::time_point{} + std::chrono::seconds(second);
    Settle(silent);
  }
  Check(silent.Probes() == 5 && silent.asked.size() == 5, "the placeholder is asked for 5 times, then given up");
  silent.placeholder = "Retrieving...";
  now += std::chrono::seconds(3000);
  ListEvents(events);
  Settle(silent);
  Check(silent.asked.size() == 5 && Only(Drain(target), "event_text").empty(),
        "nothing is looked up or sent for the rest of the session");

  // A text that becomes empty drops its field from the next record.
  store.Reset();
  FakeGame plain;
  plain.Event("title_", cid, "Name");
  plain.Event("desc_", cid, "Label");
  ListEvents(events);
  Settle(plain);
  Drain(target);
  plain.Event("title_", cid, "");
  Changed(plain, "event");
  texts = Only(Drain(target), "event_text");
  Check(texts.size() == 1 && !texts[0].contains("name") && texts[0].at("label") == "Label",
        "a text that became empty leaves the record");
  const auto label_asks = plain.Asked("event", Key("desc_", cid));
  ListEvents(events);
  Settle(plain);
  Check(plain.Asked("event", Key("desc_", cid)) == label_asks && label_asks == 2,
        "a new list does not ask again; a change of translations does");

  // The key itself as the answer is the game's way to say it has no such identifier: not a text, for the placeholder
  // question as well.
  store.Reset();
  FakeGame echo;
  echo.echo = true;
  echo.Event("title_", cid, "Name");
  ListEvents(events);
  for (int second = 0; second < 3000; ++second) {
    now = Clock::time_point{} + std::chrono::seconds(second);
    Settle(echo);
  }
  Check(echo.Probes() == 5 && echo.asked.size() == 5 && Only(Drain(target), "event_text").empty(),
        "an answer equal to the placeholder key is no placeholder: the probe is given up, nothing is looked up");
  store.Reset();
  FakeGame partial;
  partial.Event("title_", cid, "Name");
  partial.Event("desc_", cid, Key("desc_", cid).c_str());
  ListEvents(events);
  Settle(partial);
  texts = Only(Drain(target), "event_text");
  Check(texts.size() == 1 && texts[0].at("name") == "Name" && !texts[0].contains("label"),
        "an answer equal to its own key is not a text");
}
void EventTextBuckets()
{
  const char*    cid    = "5eed0000000000000000000000000000000000c2";
  auto           target = Target();
  FakeGame       game;
  models::Events events;
  AddFolderEvent(events, cid, "bph_bucket");
  game.Event("title_", cid, "Name");
  // The placeholder can stand for a folder name too.
  game.Bucket("bph_bucket", "Retrieving...");
  ListEvents(events);
  Settle(game);
  auto texts = Only(Drain(target), "event_text");
  Check(texts.size() == 1 && !texts[0].contains("bucket_name"), "a folder name that is the placeholder is not a name");
  game.Bucket("bph_bucket", "Real folder");
  now += std::chrono::seconds(5);
  Settle(game);
  texts = Only(Drain(target), "event_text");
  Check(texts.size() == 1 && texts[0].at("bucket_name") == "Real folder", "the folder name follows at the retry");
}
void EventTextDeltas()
{
  const char*    cid    = "5eed0000000000000000000000000000000000c3";
  auto           target = Target();
  FakeGame       game;
  models::Events events;
  AddEvent(events, cid, models::PLACEMENTTYPE_MILESTONE);
  game.Event("title_", cid, "Name");
  ListEvents(events);
  Settle(game);
  // A delta every 5 s for 150 s: the keys with an answer are asked again at most once a minute, a key that is still
  // pending keeps its own schedule (0, 5, 20 and 80 s).
  for (int i = 1; i <= 30; ++i) {
    now = Clock::time_point{} + std::chrono::seconds(5 * i);
    Delta("event");
    Settle(game);
  }
  const auto title = game.Asked("event", Key("title_", cid));
  Check(title >= 2 && title <= 4, "repeated deltas are coalesced into at most one refresh a minute");
  Check(game.Asked("event", Key("desc_", cid)) == 4, "a refresh leaves a pending key to its schedule");

  // A delta while the game is being asked: what was found may be older than the news, so it is not used; the keys
  // are asked again.
  FakeGame       racing;
  models::Events one;
  const char*    other = "5eed0000000000000000000000000000000000c4";
  AddEvent(one, other, models::PLACEMENTTYPE_MILESTONE);
  racing.Event("title_", other, "Early name");
  store.Reset();
  ListEvents(one);
  auto             inner  = racing.Lookup();
  bool             fired  = false;
  const TextLookup lookup = [&](const std::string& category, const std::string& key) {
    if (!fired && key == Key("title_", other)) {
      fired = true;
      Delta("event");
      racing.Event("title_", other, "Late name");
    }
    return inner(category, key);
  };
  if (const auto generation = PollEventTexts(lookup, now))
    ProcessEventTextResults({*generation, {}});
  Check(Only(Drain(target), "event_text").empty(), "answers that were under way across a delta are not used");
  Settle(racing);
  const auto texts = Only(Drain(target), "event_text");
  Check(texts.size() == 1 && texts[0].at("name") == "Late name", "they are asked again");
}
void EventTextLanguage()
{
  const char*    cid    = "5eed0000000000000000000000000000000000c5";
  auto           target = Target();
  FakeGame       game;
  models::Events events;
  AddEvent(events, cid, models::PLACEMENTTYPE_MILESTONE);
  game.Event("title_", cid, "Name");
  ListEvents(events);
  Settle(game);
  auto texts = Only(Drain(target), "event_text");
  Check(texts.size() == 1 && texts[0].at("name") == "Name" && !texts[0].contains("label"), "the first language");
  // The game switches language: its placeholder differs, and every key starts over.
  game.placeholder = "Abrufen...";
  game.Event("title_", cid, "Name auf Deutsch");
  game.Event("desc_", cid, "Abrufen...");
  Changed(game, "event");
  texts = Only(Drain(target), "event_text");
  Check(texts.size() == 1 && texts[0].at("name") == "Name auf Deutsch" && !texts[0].contains("label"),
        "a new placeholder is a language change: the texts are looked up again and sent again");
  Check(game.Probes() == 2, "the placeholder question is asked again by the refresh");

  // A language in which the event has no texts at all: the record stays, with the cid alone, so a target does not
  // keep the old language.
  game.placeholder = "Chargement...";
  game.Event("title_", cid, "");
  game.Event("desc_", cid, "");
  Changed(game, "event");
  texts = Only(Drain(target), "event_text");
  Check(texts == json::parse(std::string(R"([{"type":"event_text","cid":")") + cid + R"("}])"),
        "a language without texts sends the record without them");
}
void EventTextFrameCap()
{
  auto           target = Target();
  FakeGame       game;
  models::Events events;
  for (int i = 0; i < 30; ++i) {
    const auto cid = fmt::format("{:040x}", 0x5ca0000 + i);
    AddEvent(events, cid.c_str(), models::PLACEMENTTYPE_MILESTONE)->mutable_metadata()->add_scoringinfo()->set_id(1);
    game.texts[{"event", "title_" + cid}] = "Name " + std::to_string(i);
  }
  ListEvents(events);
  Drain(target);
  // 30 events of 5 keys each, and the question about the placeholder.
  Check(kTextLookupsPerFrame == 20 && Frame(game) == 21, "a frame asks for at most 20 keys");
  Check(Frame(game) == 20, "the rest follows in the next frames");
  Settle(game);
  Check(Frame(game) == 0, "then nothing is asked");
  const auto texts = Only(Drain(target), "event_text");
  Check(texts.size() == 30, "every event has its name");
  models::Events more;
  for (int i = 0; i < 3; ++i)
    AddEvent(more, fmt::format("{:040x}", 0x5cb0000 + i).c_str(), models::PLACEMENTTYPE_MILESTONE);
  ListEvents(more);
  Check(Frame(game, 4) == 4 && Frame(game, 4) == 4, "a smaller limit is kept");
  DropEventTextQueue();
  Check(Frame(game) == 0, "a dropped queue asks nothing more");
}
void EventFolderNames()
{
  auto           target = Target();
  FakeGame       game;
  const char*    named    = "5eed0000000000000000000000000000000000b1";
  const char*    other    = "5eed0000000000000000000000000000000000b2";
  const char*    nameless = "5eed0000000000000000000000000000000000b3";
  const char*    nofold   = "5eed0000000000000000000000000000000000b4";
  models::Events events;
  AddFolderEvent(events, named, "fname_one_bucket");
  AddFolderEvent(events, other, "fname_one_bucket");
  AddFolderEvent(events, nameless, "fname_unknown_bucket");
  AddEvent(events, nofold, models::PLACEMENTTYPE_MILESTONE)->mutable_metadata()->add_scoringinfo()->set_id(1);
  for (const auto* cid : {named, other, nameless, nofold})
    game.Event("title_", cid, "Title");
  game.Bucket("fname_one_bucket", "Voyage <b>Across</b>\r\nthe Void");
  game.Bucket("fname_unrelated", "Other");
  ListEvents(events);
  Settle(game);
  std::map<std::string, json> texts;
  for (const auto& record : Only(Drain(target), "event_text"))
    texts[record.at("cid")] = record;
  Check(texts.size() == 4, "a text per event");
  Check(texts.at(named).at("bucket_name") == "Voyage <b>Across</b>\nthe Void"
            && texts.at(other).at("bucket_name") == texts.at(named).at("bucket_name"),
        "bucket_name is the raw text of the folder, line ends as for names");
  Check(!texts.at(nameless).contains("bucket_name") && !texts.at(nofold).contains("bucket_name"),
        "no bucket_name when the folder name is unknown or the event has no folder");
  Check(game.Asked("buckets", "fname_one_bucket") == 1 && game.Asked("buckets", "fname_unrelated") == 0,
        "a folder is asked for once, and only the folders of listed events");
  Check(game.Asked("buckets", "fname_unknown_bucket") == 1, "an empty folder name is final: it is not asked again");
  now += std::chrono::seconds(1000);
  Settle(game);
  Check(game.Asked("buckets", "fname_unknown_bucket") == 1, "and not later either");

  // A changed name sends the text records of the events in that folder again, and only those.
  game.Bucket("fname_one_bucket", "Renamed");
  Changed(game, "buckets");
  texts.clear();
  for (const auto& record : Only(Drain(target), "event_text"))
    texts[record.at("cid")] = record;
  Check(texts.size() == 2 && texts.at(named).at("bucket_name") == "Renamed" && texts.contains(other),
        "a changed folder name re-sends the texts of its events");
  Changed(game, "buckets");
  Check(Drain(target).empty(), "an unchanged folder name sends nothing");

  // Another section's news looks nothing up.
  const auto asked = game.asked.size();
  Changed(game, "alliance");
  Check(game.asked.size() == asked, "a section the events do not use is no reason to look anything up");

  // A name that appears later, announced by section hash alone.
  game.Bucket("fname_unknown_bucket", "Late name");
  Changed(game, "buckets", true);
  const auto late = Only(Drain(target), "event_text");
  Check(late.size() == 1 && late[0].at("cid") == nameless && late[0].at("bucket_name") == "Late name",
        "a folder name found after the section changed, announced by hash");
}
void EventFolderChanges()
{
  auto           target = Target();
  FakeGame       game;
  const char*    loses = "5eed0000000000000000000000000000000000d1";
  const char*    moves = "5eed0000000000000000000000000000000000d2";
  const char*    old   = "5eed0000000000000000000000000000000000d3";
  const char*    bare  = "5eed0000000000000000000000000000000000d4";
  models::Events events;
  AddFolderEvent(events, loses, "chg_a_bucket", 1);
  AddFolderEvent(events, moves, "chg_a_bucket", 1);
  AddFolderEvent(events, old, "chg_s_bucket", 2);
  AddFolderEvent(events, bare, "chg_a_bucket", 1);
  for (const auto* cid : {loses, moves, old})
    game.Event("title_", cid, "Title");
  // Only a row the record does not use: the event has no text of its own.
  game.Event("subtitle_", bare, "Subtitle");
  game.Bucket("chg_a_bucket", "Folder A");
  game.Bucket("chg_b_bucket", "Folder B");
  game.Bucket("chg_s_bucket", "S");
  ListEvents(events);
  Settle(game);
  auto                  uploads = Drain(target);
  std::set<std::string> text_cids;
  for (const auto& record : Only(uploads, "event_text"))
    text_cids.insert(record.at("cid"));
  Check(text_cids == std::set<std::string>{loses, moves, old},
        "an event with no text of its own sends no event_text, even when its folder is named");

  // One event leaves its folder, another moves to a second one.
  models::Events changed;
  AddEvent(changed, loses, models::PLACEMENTTYPE_MILESTONE)->mutable_metadata()->add_scoringinfo()->set_id(1);
  AddFolderEvent(changed, moves, "chg_b_bucket", 4);
  ListEvents(changed);
  Settle(game);
  uploads = Drain(target);
  std::map<std::string, json> records, texts;
  for (const auto& record : Only(uploads, "event"))
    records[record.at("cid")] = record;
  for (const auto& record : Only(uploads, "event_text"))
    texts[record.at("cid")] = record;
  Check(records.at(loses).size() > 0 && !records.at(loses).contains("bucket")
            && !records.at(loses).contains("bucket_sort"),
        "an event that loses its bucket is sent again without the folder fields");
  Check(texts.at(loses).contains("name") && !texts.at(loses).contains("bucket_name"),
        "and its text without bucket_name");
  Check(records.at(moves).at("bucket") == "chg_b_bucket" && records.at(moves).at("bucket_sort") == 4
            && texts.at(moves).at("bucket_name") == "Folder B",
        "an event that moves to another bucket is sent again with the new one");

  // A rename of the old folder re-sends nobody who left it.
  game.Bucket("chg_a_bucket", "Folder A2");
  Changed(game, "buckets");
  Check(Only(Drain(target), "event_text").empty(), "no event is left in the old folder");

  // A new session forgets which events are listed: a rename then re-sends nothing from the old session.
  store.Reset();
  game.Bucket("chg_s_bucket", "S2");
  Changed(game, "buckets");
  Check(Only(Drain(target), "event_text").empty(), "a rename after a new session does not re-send old events");
}
void ProtobufJournals()
{
  const auto body      = BattleReportBody(SyntheticJournal());
  const auto converted = JournalFromProtobuf(body);
  Check(!IsJsonBody(body) && converted.has_value(), "a protobuf battle report converts");
  // dump() compares the JSON number kinds too: 5.0 must stay a float and the ids integers.
  const auto expected = json::parse(R"(
    {"battle_context_data":{"context_data":{}},"battle_duration":5,"battle_log":[-96,1234567890123456789,5.0,
    1.2000000000000002,-97],"battle_time":"2025-11-20T00:53:20","battle_type":5,
    "chest_drop":{"chest_id_refs":[{"art_file_reference":null,"loca_id":9}],"chests_gained":[{"count":1,
    "expiry_time":null,"params":{"id_refs":{"art_file_reference":null,"loca_id":9},"ref_id":77},"type":2}],
    "user_id_refs":[]},"coords":{"x":1.1,"y":-2.5},"id":2860000000000000001,"initiator_fired_first":false,
    "initiator_fleet_data":{"armada_owner_id":null,"battle_data_type":0,"bridge_officers":[{"id":41,"level":50,
    "rank":3},null,null,{"id":42,"level":40,"rank":2},null,null,null,null,null,null],"cargo_max":1000,
    "cargo_max_list":[],"defense_rating":null,"deployed_fleet":{"active_buffs":[],"attributes":{"-9":1234.6},
    "battle_opponent_fleet_id":61,"battle_won":true,"cause_of_destruction":-1,"defense_rating":1235,"fleet_id":31,
    "hull_ids":[11],"pursued_by_num":0,"pursuit_target_id":null,"ship_attributes":{},"ship_components":{"21":[101,
    -1]},"ship_cosmetics":{},"ship_dmg":{},"ship_hps":{"21":5000},"ship_ids":[21],"ship_level_percentages":{},
    "ship_levels":{"21":30},"ship_shield_dmg":{},"ship_shield_hps":{"21":2500},
    "ship_shield_total_regeneration_durations":{},"ship_stats":{"21":{"60":2500.4,"61":5000.0}},
    "ship_tiers":{"21":4},"stats":{"63":2.0,"64":16.7},"status_counters":[],"status_effects":{},"type":1,
    "uid":"player1","warp_data":null,"warp_distance":16.7,"warp_speed":2.0,"warp_time":null},
    "deployed_fleets":{"31":{"active_buffs":[],"attributes":{"-9":1234.6},"battle_opponent_fleet_id":61,
    "battle_won":true,"cause_of_destruction":-1,"defense_rating":1235,"fleet_id":31,"hull_ids":[11],
    "pursued_by_num":0,"pursuit_target_id":null,"ship_attributes":{},"ship_components":{"21":[101,-1]},
    "ship_cosmetics":{},"ship_dmg":{},"ship_hps":{"21":5000},"ship_ids":[21],"ship_level_percentages":{},
    "ship_levels":{"21":30},"ship_shield_dmg":{},"ship_shield_hps":{"21":2500},
    "ship_shield_total_regeneration_durations":{},"ship_stats":{"21":{"60":2500.4,"61":5000.0}},
    "ship_tiers":{"21":4},"stats":{"63":2.0,"64":16.7},"status_counters":[],"status_effects":{},"type":1,
    "uid":"player1","warp_data":null,"warp_distance":16.7,"warp_speed":2.0,"warp_time":null}},"final_cargo_list":[],
    "final_ship_hps":[],"final_ship_level_percentages":[],"final_ship_levels":[],"final_ship_shps":[],"fleet_id":31,
    "fleets_officers":{"31":[{"id":41,"level":50,"rank":3},null,null,{"id":42,"level":40,"rank":2},null,null,null,
    null,null,null]},"health_rating":null,"hull_ids":[11],"initial_cargo":{"resources":{}},"initial_cargo_list":[],
    "initial_ship_hps":[5000],"initial_ship_level_percentages":[0.3],"initial_ship_levels":[30],
    "initial_ship_shps":[],"max_ship_hps":[],"max_ship_shps":[],"num_drydocks":0,"offense_rating":null,
    "officer_rating":5,"ref_ids":null,"ship_ids":[21],"xp_gained":null},"initiator_id":"player1",
    "initiator_wins":true,"journal_src":"pb1","resources_dropped":{"2":100},"resources_transferred":{},
    "system_id":1234567890123,"target_fleet_data":{"armada_owner_id":null,"battle_data_type":0,"bridge_officers":{},
    "cargo_max":null,"cargo_max_list":[],"defense_rating":null,"deployed_fleet":{"active_buffs":[],"attributes":{},
    "battle_opponent_fleet_id":31,"battle_won":false,"cause_of_destruction":0,"fleet_id":61,"hull_ids":[],
    "pursued_by_num":0,"pursuit_target_id":null,"ship_attributes":{},"ship_components":{},"ship_cosmetics":{},
    "ship_dmg":{},"ship_hps":{},"ship_ids":[],"ship_level_percentages":{},"ship_levels":{},"ship_shield_dmg":{},
    "ship_shield_hps":{},"ship_shield_total_regeneration_durations":{},"ship_stats":{},"ship_tiers":{},"stats":{},
    "status_counters":[],"status_effects":{},"type":2,"uid":"mar_30","warp_data":null,"warp_time":null},
    "deployed_fleets":{"61":{"active_buffs":[],"attributes":{},"battle_opponent_fleet_id":31,"battle_won":false,
    "cause_of_destruction":0,"fleet_id":61,"hull_ids":[],"pursued_by_num":0,"pursuit_target_id":null,
    "ship_attributes":{},"ship_components":{},"ship_cosmetics":{},"ship_dmg":{},"ship_hps":{},"ship_ids":[],
    "ship_level_percentages":{},"ship_levels":{},"ship_shield_dmg":{},"ship_shield_hps":{},
    "ship_shield_total_regeneration_durations":{},"ship_stats":{},"ship_tiers":{},"stats":{},"status_counters":[],
    "status_effects":{},"type":2,"uid":"mar_30","warp_data":null,"warp_time":null}},"final_cargo_list":[],
    "final_ship_hps":[],"final_ship_level_percentages":[],"final_ship_levels":[],"final_ship_shps":[],"fleet_id":61,
    "fleets_officers":{},"health_rating":null,"hull_ids":[],"initial_cargo_list":[],"initial_ship_hps":[],
    "initial_ship_level_percentages":[],"initial_ship_levels":[],"initial_ship_shps":[],"max_ship_hps":[],
    "max_ship_shps":[],"num_drydocks":0,"offense_rating":null,"officer_rating":0,
    "ref_ids":{"art_file_reference":null,"loca_id":555},"ship_ids":[0],"xp_gained":null},"target_id":"mar_30"}
  )");
  Check(converted && converted->dump() == expected.dump(), "a protobuf journal keeps the JSON journal shape");

  Check(IsJsonBody(" \n{\"journal\":{}}"), "a JSON body keeps the JSON path");
  Check(!JournalFromProtobuf(R"({"journal":{}})"), "a JSON body is not read as protobuf");
  Check(!JournalFromProtobuf(""), "an empty body is refused");
  Check(!JournalFromProtobuf("\xff\xff\xff\xff garbage"), "garbage is refused");
  Check(!JournalFromProtobuf(body.substr(0, body.size() / 2)), "a truncated body is refused");
  Check(!JournalFromProtobuf(BattleReportBody(SyntheticJournal(), game::EntityGroup::TYPE_BATTLERESULTHEADERS)),
        "a body without a battle report group is refused");
  Check(!JournalFromProtobuf(BattleReportBody(game::JournalResponse{})), "a journal without an id is refused");
}
// The protobuf JSON mapping, from the generated field table.
void ProtoJsonMapping()
{
  constexpr std::string_view kJournal = "Digit.PrimeServer.Models.JournalResponse";
  game::JournalResponse      journal;
  journal.set_id(2872239108398048434);
  journal.set_battletype(3);
  journal.set_initiatorid("abc");
  journal.mutable_battletime()->set_seconds(1778478870);
  journal.mutable_battletime()->set_nanos(5000000);
  journal.mutable_coords()->set_x(1.1f);
  journal.mutable_coords()->set_y(std::numeric_limits<float>::quiet_NaN());
  journal.add_battlelog("-96");
  journal.add_battlelog("1.2000000000000002");
  (*journal.mutable_resourcesdropped())[-5] = 9007199254740993;
  auto* chest                               = journal.mutable_chestdrop()->add_chestsgained();
  chest->set_type(game::INVENTORYITEMTYPE_INVENTORYCHEST);
  chest->mutable_commonparams()->set_refid(77);
  chest->mutable_chestparams()->set_buyerid("x");

  ProtoJsonNotes notes;
  const auto     converted = ProtoJson(kJournal, journal.SerializeAsString(), nullptr, &notes);
  Check(converted.has_value(), "a journal converts");
  if (!converted)
    return;
  const auto& j = *converted;
  Check(j["id"] == "2872239108398048434" && j["systemId"] == "0" && j["battleType"] == 3 && j["initiatorWins"] == false,
        "64-bit integers are strings, 32-bit ones numbers, and zeros are written");
  Check(j["battleTime"] == "2026-05-11T05:54:30.005Z", "a timestamp is RFC 3339 in UTC");
  Check(j["coords"]["x"].dump() == "1.1" && j["coords"]["y"] == "NaN", "floats are shortest, NaN is text");
  Check(j["battleLog"] == json::array({"-96", "1.2000000000000002"}), "repeated strings stay strings");
  Check(j["resourcesDropped"] == json{{"-5", "9007199254740993"}}, "map keys are text and 64-bit values strings");
  Check(!j.contains("initiatorFleetData") && j["resourcesTransferred"] == json::object(),
        "an unsent message is left out, an empty map is written");
  const auto& item = j["chestDrop"]["chestsGained"][0];
  Check(item["commonParams"]["refId"] == "77" && item["chestParams"]["buyerId"] == "x"
            && !item.contains("resourceParams") && item["chestParams"]["chestItems"] == json::array(),
        "a oneof writes only the member that is set");
  Check(notes.skipped.empty() && notes.unknown.empty(), "a well-formed journal has nothing to note");

  // A newer client's field, a field sent with another wire type, and a message whose own bytes are bad.
  auto bytes = journal.SerializeAsString();
  bytes += std::string("\x98\x06\x01", 3);     // field 99, varint
  bytes += std::string("\x22\x01\x00", 3);     // field 4 (battleType), length-delimited
  bytes += std::string("\x62\x02\xff\xff", 4); // field 12 (initiatorFleetData), a bad varint inside
  const auto drifted = ProtoJson(kJournal, bytes, nullptr, &notes);
  Check(drifted && (*drifted)["battleType"] == 3 && !drifted->contains("initiatorFleetData")
            && (*drifted)["id"] == "2872239108398048434",
        "fields the schema cannot read are left out and the rest converts");
  Check(notes.unknown == "Digit.PrimeServer.Models.JournalResponse#99", "an unknown field is named");
  Check(notes.skipped.contains("JournalResponse.battleType")
            && notes.skipped.contains("JournalResponse.initiatorFleetData"),
        "a field left out is named");

  std::string error;
  Check(!ProtoJson(kJournal, bytes.substr(0, bytes.size() - 1), &error) && !error.empty(),
        "bytes that end mid-field are refused");
  Check(!ProtoJson("No.Such.Message", "", &error), "an unknown type is refused");
  Check(ProtoJson(kJournal, "") == ProtoJson(kJournal, game::JournalResponse{}.SerializeAsString()),
        "an empty message has every field at its zero");
}

// --- Saved battle logs ---

// A folder of its own for each test, removed afterwards.
struct TemporaryFolder {
  std::filesystem::path path = std::filesystem::temp_directory_path() / "stfc_battle_files_test";
  TemporaryFolder()
  { std::filesystem::remove_all(path); }
  ~TemporaryFolder()
  {
    std::error_code ignored;
    std::filesystem::remove_all(path, ignored);
  }
};
std::set<std::string> FilesIn(const std::filesystem::path& folder)
{
  std::set<std::string> names;
  for (const auto& entry : std::filesystem::directory_iterator(folder))
    if (entry.path().filename() != kSavedList)
      names.insert(entry.path().filename().string());
  return names;
}

void BattleFolderLimit()
{
  using Ids = std::vector<uint64_t>;
  const TemporaryFolder temporary;
  const auto            path = temporary.path / "battles";
  BattleFolder          folder(path);
  Check(folder.Missing({5, 3, 4}, 0) == Ids{5, 3, 4}, "an empty folder lacks every battle");
  Check(folder.Missing({5, 3, 4}, 2) == Ids{5, 4}, "battles the limit would delete again are not downloaded");

  for (const uint64_t id : {3, 5, 4})
    Check(folder.Save(id, "{}", 3), "a battle log is saved");
  Check(FilesIn(path) == std::set<std::string>{"3.json", "4.json", "5.json"}, "no temporary file is left");
  Check(folder.Save(10, "{\"a\":1}", 3), "a battle log is saved at the limit");
  // As text 10 sorts before 4.
  Check(FilesIn(path) == std::set<std::string>{"10.json", "4.json", "5.json"}, "the oldest battle is deleted");
  Check(folder.Save(10, "{}", 3) && folder.Summary().count == 3 && folder.Summary().bytes == 6,
        "saving a battle again replaces it");
  Check(folder.Missing({3, 6, 10, 11}, 3) == Ids{6, 11}, "only battles newer than the oldest kept are missing");
  Check(folder.Missing({3, 6, 10, 11}, 0) == Ids{3, 6, 11}, "without a limit every battle is");

  // Files the mod did not save are never touched, old battle logs among them. They are not downloaded again either.
  const std::set<std::string> mine{"1.json", "1.txt", "2.json", "2.json.bak", "99.json", "notes.json"};
  for (const auto& name : mine)
    std::ofstream(path / name) << "mine";
  BattleFolder reopened(path);
  const auto   summary = reopened.Summary();
  Check(summary.count == 3 && summary.bytes == 6 && summary.oldest == 4 && summary.newest == 10 && !summary.failing,
        "what the mod saved is listed again after a restart, and nothing else");
  Check(reopened.Missing({2, 12, 99}, 3) == Ids{12}, "a battle log that is already there is not downloaded");
  const auto with_mine = [&mine](std::set<std::string> names) {
    names.insert(mine.begin(), mine.end());
    return names;
  };
  // A limit lowered by mistake only costs two battle logs for each new battle.
  Check(reopened.Save(12, "{}", 1), "a battle log is saved after a restart");
  Check(FilesIn(path) == with_mine({"10.json", "12.json"}), "a lowered limit deletes the two oldest the mod saved");
  Check(reopened.Save(13, "{}", 1) && FilesIn(path) == with_mine({"13.json"}), "and the next ones with later battles");

  // Without the list, every battle log there could be the player's.
  std::filesystem::remove(path / kSavedList);
  BattleFolder unlisted(path);
  Check(unlisted.Summary().count == 0 && unlisted.Save(14, "{}", 1) && unlisted.Save(15, "{}", 1)
            && FilesIn(path) == with_mine({"13.json", "15.json"}),
        "without its list the mod only deletes what it saves from then on");

  // A folder that cannot be made: its parent is a file.
  BattleFolder blocked(path / "notes.json" / "battles");
  Check(!blocked.Save(20, "{}", 0) && blocked.Summary().failing && blocked.Summary().count == 0,
        "a log that cannot be written is reported");
  Check(blocked.Missing({20, 21}, 0) == Ids{21}, "its battle is not downloaded again");
}

// An own profile, a battle and its chests, as the sync threads see them.
void BattleExport()
{
  const TemporaryFolder temporary;
  const auto            generation = store.Generation();
  const uint64_t        id         = SyntheticJournal().id();
  const auto            reply      = BattleReportBody(SyntheticJournal());
  settings->local_export           = {.battlelogs = true, .battle_limit = 10, .folder = temporary.path.string()};
  const auto restore               = std::shared_ptr<void>(nullptr, [](void*) { settings->local_export = {}; });

  requeued = 0;
  Check(BattlesToSave({id}, generation).empty(), "nothing is saved before the player is known");
  SetExportAccount({.generation = generation, .user_id = "player1"});
  Check(requeued == 1, "the battles listed before the player was known are decided again");
  SetExportAccount({.generation = generation, .user_id = "player1"});
  Check(requeued == 1, "a repeated profile changes nothing");
  Check(BattlesToSave({id}, generation) == std::vector<uint64_t>{id}, "a new battle is to be saved");
  Check(BattlesToSave({id}, generation + 1).empty(), "another session's battle is not");

  SaveBattle(id, generation, reply);
  const auto file = temporary.path / UrlFingerprint("player1") / "battles" / (std::to_string(id) + ".json");
  const auto read = [&file] {
    std::ifstream in(file, std::ios::binary);
    return json::parse(in, nullptr, false);
  };
  auto document = read();
  Check(document["schema_version"] == 4 && document["journal_format"] == "pb-json-1"
            && document["journal_id"] == std::to_string(id) && document["journal"]["id"] == std::to_string(id)
            && document["inventory_chests"].empty(),
        "a battle is saved as protobuf JSON");
  Check(BattlesToSave({id}, generation).empty(), "a saved battle is not downloaded again");
  Check(SavedBattleFiles().count == 1 && SavedBattleFiles().folder == file.parent_path(), "Mod Settings is told");

  // The inventory shows the battle's chest afterwards, among other things.
  game::InventoryResponse inventories;
  auto&                   inventory = (*inventories.mutable_inventories())[2];
  auto*                   chest     = inventory.add_items();
  chest->set_type(game::INVENTORYITEMTYPE_INVENTORYCHEST);
  chest->mutable_commonparams()->set_refid(77);
  auto* held = chest->mutable_chestparams()->add_chestitems();
  held->set_type(game::INVENTORYITEMTYPE_INVENTORYRESOURCE);
  held->set_count(500);
  auto* resource = inventory.add_items();
  resource->set_type(game::INVENTORYITEMTYPE_INVENTORYRESOURCE);
  resource->mutable_commonparams()->set_refid(5);
  ProcessorFor(EntityGroup::Kind::PlayerInventories)(
      {.generation = generation, .bytes = inventories.SerializeAsString()});
  document = read();
  Check(document["inventory_chests"].size() == 1
            && document["inventory_chests"]["77"]["chestParams"]["chestItems"][0]["count"] == "500",
        "a chest the inventory shows later is added to its battle");

  // A chest known beforehand is there from the start.
  const auto first = read();
  std::filesystem::remove(file);
  SaveBattle(id, generation, reply);
  Check(read() == first, "a chest the inventory showed first is saved with the battle");

  SaveBattle(id + 1, generation, reply);
  Check(FilesIn(file.parent_path()).size() == 1 && BattlesToSave({id + 1}, generation).empty(),
        "another battle's journal is refused and not asked for again");
  settings->local_export.battlelogs = false;
  Check(BattlesToSave({id + 2}, generation).empty(), "nothing is saved while the setting is off");
}
} // namespace

// Stand-ins for config.cc, file.cc, sync.cc, battlelogs.cc and fleets.cc, which this test does not link: no threads, no
// game, one store.
std::shared_ptr<const Config::Sync> Config::Sync::Get()
{ return settings; }

namespace data_sync
{
void Publish(Stream stream, RecordSet records, uint64_t generation, Update mode)
{
  if (generation == store.Generation())
    store.Apply(stream, std::move(records), mode);
}
std::shared_ptr<const json> LoadRecord(Stream stream, const json& key, uint64_t generation)
{ return generation == store.Generation() ? store.Find(stream, key) : nullptr; }
void QueueNewBattles(const std::vector<uint64_t>&, uint64_t) {}
void RequeueLastBattles(const Input&)
{ ++requeued; }
void CachePlayerNames(const Input&) {}
void CacheAllianceNames(const Input&) {}
void RereadFleet(int64_t fleet_id)
{ rereads.push_back(fleet_id); }
} // namespace data_sync
namespace File
{
std::filesystem::path Path(std::string_view name, bool)
{ return std::filesystem::temp_directory_path() / name; }
std::filesystem::path FromUtf8(std::string_view text)
{ return std::u8string(text.begin(), text.end()); }
} // namespace File
int main()
{
  for (const auto& option : SyncOptions)
    settings->options.*option.option = true;
  int        failures = 0;
  const auto run      = [&](const char* name, void (*test)()) {
    store.Reset();
    now = {};
    try {
      test();
    } catch (const std::exception& e) {
      std::cerr << name << ": " << e.what() << '\n';
      ++failures;
    }
  };
  run("slots", Slots);
  run("presets", Presets);
  run("slot transports", SlotTransports);
  run("away and emerald", AwayAndEmerald);
  run("mission requirements", MissionRequirements);
  run("snapshots", Snapshots);
  run("removals", EmptyAndRemoved);
  run("jobs", Jobs);
  run("haven", HavenRecovery);
  run("ships", ShipTolerance);
  run("retry", RetryAndCoalescing);
  run("ambiguous removal", AmbiguousRemoval);
  run("empty baselines", EmptyBaselines);
  run("removal sources", AcknowledgedAndUncertainRemovals);
  run("in-flight updates", InFlightUpdates);
  run("removal backlog", RemovalBacklog);
  run("large baseline", LargeBaseline);
  run("delta before baseline", DeltaBeforeBaseline);
  run("configuration/session", ConfigurationAndSession);
  run("battles", BattlesAndFairness);
  run("fleet transitions", FleetTransitions);
  run("deployed fleets", DeployedFleets);
  run("repair jobs", RepairJobs);
  run("retired target", RetiredTarget);
  run("battle bound", OnlyBattlesArePruned);
  run("category gating", UnwantedCategories);
  run("queues", Queues);
  run("acked battles", AckedAcrossSessions);
  run("acked endpoint", AckedEndpointChange);
  run("acked adoption", AckedAdoption);
  run("acked bound", AckedBound);
  run("acked file", AckedFile);
  run("acked save snapshot", AckedSaveSnapshot);
  run("acked replay trigger", AckedReplayTrigger);
  run("acked fetch decision", AckedFetchDecision);
  run("header list merge", HeaderListMerge);
  run("name caches", NameCaches);
  run("logging", SyncLogging);
  run("protobuf journals", ProtobufJournals);
  run("protobuf JSON", ProtoJsonMapping);
  run("battle folder", BattleFolderLimit);
  run("battle export", BattleExport);
  run("wire types", WireTypes);
  run("store offer counts", StoreOfferCounts);
  run("store bundles", StoreBundles);
  run("store orders", StoreOrders);
  run("store order lists", StoreOrderLists);
  run("alliance league", AllianceLeague);
  run("territories", Territories);
  run("event shapes", EventShapes);
  run("event dedupe", EventDedupe);
  run("event progress", EventProgressRules);
  run("event ranked carry", EventRankedCarry);
  run("event group score", EventGroupScore);
  run("event folders", EventFolders);
  run("event unlock cost", EventUnlockCost);
  run("event throttle", EventThrottle);
  run("event engagement", EventEngagement);
  run("event notification window", EventNotificationWindow);
  run("event progress sessions", EventProgressSessions);
  run("translation hashes", TranslationHashes);
  run("event texts", EventTexts);
  run("event chests", EventChests);
  run("event text order", EventTextOrder);
  run("event text sessions", EventTextSessions);
  run("event folder names", EventFolderNames);
  run("event folder changes", EventFolderChanges);
  run("event text retries", EventTextRetries);
  run("event text placeholder", EventTextPlaceholder);
  run("event text frame cap", EventTextFrameCap);
  run("event text buckets", EventTextBuckets);
  run("event text deltas", EventTextDeltas);
  run("event text language", EventTextLanguage);
  if (!failures)
    std::cout << "Sync wire and delivery tests passed\n";
  return failures ? 1 : 0;
}
