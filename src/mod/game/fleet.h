#pragma once

// Player fleets and ships: fleet data and managers, forbidden tech, ship abilities, the fleet bar, the ship
// management screens and dock, and the way into the player's own Haven.

#include "app.h"
#include "battle.h"
#include "server.h"
#include "ui.h"

#include <il2cpp/il2cpp.h>
#include <unity/tracker.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

// In navigation.h.
enum class NodeDepth : int32_t;

enum class DeployedFleetType : int32_t {
  Nonexistent     = 0,
  Player          = 1,
  Marauder        = 2,
  NpcInstantiated = 3,
  Sentinel        = 4,
  Alliance        = 5,
  Challenge       = 6,
};

enum class DeployedFleetState : int32_t {
  Idle      = 0,
  Moving    = 1,
  Warping   = 2,
  Battling  = 3,
  Recall    = 4,
  Docked    = 5,
  PreBattle = 6,
};

enum class FleetRemovalReason : int32_t {
  None               = 0,
  Destroyed          = 1,
  ExitedActiveSystem = 2,
  Recalled           = 3,
  Hazard             = 4,
  Summoned           = 5,
};

// A location in the galaxy, a protobuf message.
struct NodeAddress : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "NodeAddress">;

  int64_t Galaxy()
  { return Get<"Galaxy", int64_t>(); }
  int64_t System()
  { return Get<"System", int64_t>(); }
  int64_t Planet()
  { return Get<"Planet", int64_t>(); }
  int32_t Instance()
  { return Get<"Instance", int32_t>(); }
  // A copy that ends at `depth`, such as the system of a planet.
  NodeAddress* FilterByDepth(NodeDepth depth)
  { return Call<"FilterByDepth", NodeAddress*>(depth); }
};

struct FleetDeployedData : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "FleetDeployedData">;

  HullSpec* Hull()
  { return Get<"Hull", HullSpec*>(); }
  // Nonexistent when the property is missing.
  DeployedFleetType FleetType()
  { return Get<"FleetType", DeployedFleetType>(); }
  int64_t Id()
  { return Get<"ID", int64_t>(); }
  bool IsLocalPlayer()
  { return Get<"IsLocalPlayer", bool>(); }
  int32_t Level()
  { return Get<"Level", int32_t>(); }
  DeployedFleetState CurrentState()
  { return Get<"CurrentState", DeployedFleetState>(); }
  FleetRemovalReason RemovalReason()
  { return Get<"RemovalReason", FleetRemovalReason>(); }
  bool IsDestroyed()
  { return Get<"IsDestroyed", bool>(); }
  bool CurrentlyBattling()
  { return Get<"CurrentlyBattling", bool>(); }
  bool IsPlanningRecallCourse()
  { return Get<"IsPlanningRecallCourse", bool>(); }
  NodeAddress* address()
  { return Field<"_address", NodeAddress*>(); }
  // The fleet's ship ids.
  il2cpp::List<int64_t>* ShipLayout()
  { return Get<"ShipLayout", il2cpp::List<int64_t>*>(); }
  // An IList<IBuffData>: the fleet's standing buffs, including those of its fitted tech. Items may be other
  // IBuffData classes than BuffData.
  il2cpp::List<il2cpp::Object*>* activeBuffs()
  { return Field<"_activeBuffs", il2cpp::List<il2cpp::Object*>*>(); }
};

struct BattleTargetData : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "BattleTargetData">;

  int64_t TargetID()
  { return Get<"TargetID", int64_t>(); }
  bool IsStarbase()
  { return Get<"IsStarbase", bool>(); }
  auto TryIsOwnStation()
  { return TryCall<"get_IsOwnStation", bool>(); }
  bool IsValid()
  { return Get<"IsValid", bool>(); }
  std::string TargetUserID()
  { return il2cpp::ToUtf8(Get<"TargetUserID", Il2CppString*>()); }
  FleetDeployedData* TargetFleetDeployedData()
  { return Field<"TargetFleetDeployedData", FleetDeployedData*>(); }
  // The battle this is the report of; null for a target that has not been fought.
  BattleResultData* battleResultData()
  { return Field<"BattleResultData", BattleResultData*>(); }
};

enum class FleetState : int32_t {
  Unknown                = 0,
  IdleInSpace            = 1,
  Docked                 = 2,
  Mining                 = 4,
  Destroyed              = 8,
  TieringUp              = 16,
  CanReplaceOfficers     = 18,
  Repairing              = 32,
  CannotLaunch           = 56,
  Battling               = 64,
  WarpCharging           = 128,
  Warping                = 256,
  CanRemove              = 384,
  Impulsing              = 512,
  CanActivateAbility     = 513,
  CanDisco               = 515,
  Capturing              = 1024,
  AutoHunting            = 2048,
  CannotMove             = 2552,
  CanManage              = 2947,
  CanBeTargetedByAbility = 3589,
  CanEngage              = 3591,
  Outposting             = 4096,
  CanRecall              = 5637,
  Deployed               = 8133,
  CanLocate              = 8135,
};

// Cargo, mining slot and timers off FleetPlayerData, read for fleet sync. The interfaces are bound as such: their
// getters dispatch to the runtime class, which also covers FleetMiningSlot's explicit IMiningSlot implementation.

// Concrete: ProgressData, CargoProgressData.
struct IProgressData : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "IProgressData">;

  double CurrentValue()
  { return Get<"CurrentValue", double>(); }
  double MaxValue()
  { return Get<"MaxValue", double>(); }
};

struct CargoHoldData : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "CargoHoldData">;

  IProgressData* CurrentCargo()
  { return Get<"CurrentCargo", IProgressData*>(); }
  IProgressData* ProtectedCargoProgress()
  { return Get<"ProtectedCargoProgress", IProgressData*>(); }
};

struct IMiningNodeParams : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "IMiningNodeParams">;

  int64_t Amount()
  { return Get<"Amount", int64_t>(); }
};

// Concrete: FleetMiningSlot, MiningSlot.
struct IMiningSlot : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "IMiningSlot">;

  int64_t ParentId()
  { return Get<"ParentId", int64_t>(); }
  int64_t ResourceId()
  { return Get<"ResourceId", int64_t>(); }
  double AmountMined()
  { return Get<"AmountMined", double>(); }
  unity::DateTime OccupyTimeUtc()
  { return Get<"OccupyTimeUtc", unity::DateTime>(); }
  IMiningNodeParams* PointData()
  { return Get<"PointData", IMiningNodeParams*>(); }
};

// Concrete: MiningSlotTimer and others.
struct ITimerData : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "ITimerData">;

  unity::DateTime DueTime()
  { return Get<"DueTime", unity::DateTime>(); }
};

// A ship name as the game shows it, in the player's language, for a hull's localisation id; empty for none.
inline std::string LocalizedShipName(int64_t loca_id)
{
  if (loca_id <= 0)
    return {};
  auto* context = il2cpp::New<LocaleTextContext>(il2cpp::NewString("ship_name_" + std::to_string(loca_id)),
                                                 il2cpp::NewString("ships"));
  return context ? il2cpp::ToUtf8(Localizer::Localise(context)) : std::string();
}

// The hull a fleet flies.
struct BaseShip : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "BaseShip">;

  int64_t Id()
  { return Get<"Id", int64_t>(); }
};

// An item slot, such as a ship's forbidden tech slot or a saved officer preset.
struct EntitySlot : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "EntitySlot">;

  // The slot specs in display order on Swap Ship and the battle report.
  static constexpr int64_t    kForbiddenTechSlot = 3502081615;
  static constexpr int64_t    kChaosTechSlot     = 953301906;
  static constexpr std::array kShipTechSlots{kForbiddenTechSlot, kChaosTechSlot};

  int64_t Id()
  { return Get<"Id", int64_t>(); }
  int64_t SlotSpecId()
  { return Get<"SlotSpecId", int64_t>(); }
  // Empty when nothing is fitted.
  il2cpp::Nullable<int64_t> SlotItemId()
  { return Get<"SlotItemId", il2cpp::Nullable<int64_t>>(); }
  // Named after the property, so the type needs `::` here.
  ::ForbiddenTechSlotParams* ForbiddenTechSlotParams()
  { return Get<"ForbiddenTechSlotParams", ::ForbiddenTechSlotParams*>(); }
  // Null for slots of other kinds.
  ::OfficerPresetSlotParams* OfficerPresetSlotParams()
  { return Get<"OfficerPresetSlotParams", ::OfficerPresetSlotParams*>(); }
};

struct ForbiddenTechManager : MonoSingleton<ForbiddenTechManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ForbiddenTechs", "ForbiddenTechManager">;

  // CachedService<FleetService>: a struct around the service, empty until something asks for it.
  struct CachedService {
    ::FleetService* cached_service;
  };

  // A missing list means the ship's equipment is unavailable. An empty list is a successful lookup.
  il2cpp::List<EntitySlot*>* ActiveShipTechSlots(int64_t ship_id)
  {
    il2cpp::List<EntitySlot*>* slots = nullptr;
    return Call<"TryGetActiveForbiddenTechSlot", bool>(ship_id, std::ref(slots)) ? slots : nullptr;
  }
  bool TryGetEntitySlotFromForbiddenTech(int64_t tech_id, EntitySlot*& slot)
  { return Call<"TryGetEntitySlotFromForbiddenTech", bool>(tech_id, std::ref(slot)); }
  // A tech the player owns, by its item id (EntitySlot.SlotItemId).
  ForbiddenTech* GetForbiddenTechById(int64_t tech_id)
  { return Call<"GetForbiddenTechById", ForbiddenTech*>(tech_id); }
  ForbiddenTech* EquippedTech(EntitySlot* slot)
  {
    if (!slot)
      return nullptr;
    const auto item = slot->SlotItemId();
    return item.has_value && item.value ? GetForbiddenTechById(item.value) : nullptr;
  }
  ForbiddenTechSpec* GetForbiddenTechSpecById(int64_t spec_id)
  { return Call<"GetForbiddenTechSpecById", ForbiddenTechSpec*>(spec_id); }
  // A tech that no player owns, for showing a spec at a level and tier.
  ForbiddenTech* CreateSyntheticForbiddenTech(ForbiddenTechSpec* spec, int32_t level, int32_t tier)
  { return Call<"CreateSyntheticForbiddenTech", ForbiddenTech*>(spec, level, tier); }

  // Until the cache holds the service, the cache's Service getter looks it up and keeps it. Named after the service,
  // so the type needs `::` here.
  ::FleetService* FleetService()
  {
    auto* service = Field<"_fleetServiceCache", CachedService>().cached_service;
    return service ? service : CallOnField<"_fleetServiceCache", CachedService, "get_Service", ::FleetService*>();
  }
};

// Client status effects, including the per-fleet Mirror space countdown.
enum class StatusEffectType : int32_t {
  Invalid                      = 0,
  Cloaked                      = 1,
  Supported                    = 2,
  Debuffed                     = 3,
  WarShieldActivated           = 4,
  ArmadaSupported              = 5,
  WeaponDamageActivated        = 6,
  WeaponPenetrationActivated   = 7,
  WeaponShotsActivated         = 8,
  CriticalDamageActivated      = 9,
  Detected                     = 10,
  SystemWideBuffed             = 11,
  SystemWideSupremeBuffed      = 12,
  IsoDamageBoosted             = 14,
  DamageToExplorersBoosted     = 15,
  DamageToBattleshipsBoosted   = 16,
  DamageToInterceptorsBoosted  = 17,
  CuttingBeamHit               = 18,
  SystemPeek                   = 19,
  WormholeInstaRecallAvailable = 20,
  MirrorUniverseTimer          = 21,
  Indestructible               = 22,
  PostWormholeBuff             = 70001,
  TauntAsaActivated            = 71001,
  Static                       = 75001,
  Charged                      = 75002,
  Weakened                     = 77001,
  ChainShotImmunityActivated   = 78001,
  AutoHuntingActivated         = 83001,
  Enhanced                     = 86001,
  BorgProtocolActivated        = 89001,
  Amplified                    = 91001,
  TempAutoHuntingActivated     = 96001,
  NoEffect                     = -1,
};

struct StatusEffect : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "StatusEffect">;

  bool IsStatusActive()
  { return Get<"IsStatusActive", bool>(); }
  unity::TimeSpan GetRemainingTimespan()
  { return Call<"GetRemainingTimespan", unity::TimeSpan>(); }
};

struct Officer;

// Digit.PrimeServer.Models.ActionType is a struct around a flag value, not an enum, so it crosses the
// managed boundary as a 4-byte struct.
struct ActionType {
  int32_t flagValue;

  friend bool operator==(ActionType, ActionType) = default;

  static const ActionType Manage;
  static const ActionType Repair;
  static const ActionType Recall;
};

inline constexpr ActionType ActionType::Manage{-1997567611};
inline constexpr ActionType ActionType::Repair{-1850668115};
inline constexpr ActionType ActionType::Recall{-1851055311};

// ActionType's static members, for the values the mod reads at runtime rather than fixes, such as Promote.
using ActionTypes = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "ActionType">;

// What a fleet or job can do next for an action; its in-progress values are the ones the game's button shows.
enum class ActionStatus : int32_t {
  Unsupported                 = -999,
  Unknown                     = -1,
  Disabled                    = 0,
  Disabled_Locked             = 1,
  Disabled_Cost               = 2,
  Disabled_Requirement        = 3,
  Disabled_InvalidState       = 4,
  Disabled_Maximum            = 5,
  Disabled_Battle             = 6,
  Disabled_BulkJob_InProgress = 7,
  Ready                       = 100,
  Ready_Locked                = 101,
  Ready_Cost                  = 102,
  Ready_Requirement           = 103,
  Ready_InvalidState          = 104,
  Ready_Maximum               = 105,
  Ready_Minimum               = 106,
  InProgress                  = 200,
  InProgress_Free             = 201,
  InProgress_AskForHelp       = 202,
  Complete                    = 300,
};

struct FleetPlayerData : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "FleetPlayerData">;

  bool IsInMirrorUniverse()
  { return Get<"IsInMirrorUniverse", bool>(); }
  NodeAddress* Address()
  { return Get<"Address", NodeAddress*>(); }
  bool TryGetStatusEffectData(StatusEffectType type, StatusEffect*& effect)
  { return Call<"TryGetStatusEffectData", bool(StatusEffectType, StatusEffect*&)>(type, effect); }

  // No property for the mining timer, so read the private field.
  ITimerData* miningSlotTimer()
  { return Field<"_miningSlotTimer", ITimerData*>(); }
  int32_t Index()
  { return Get<"Index", int32_t>(); }
  HullSpec* Hull()
  { return Get<"Hull", HullSpec*>(); }
  FleetState CurrentState()
  { return Get<"CurrentState", FleetState>(); }
  FleetState PreviousState()
  { return Get<"PreviousState", FleetState>(); }
  int64_t Id()
  { return Get<"Id", int64_t>(); }
  int64_t Level()
  { return Get<"Level", int64_t>(); }
  bool HasShip()
  { return Get<"HasShip", bool>(); }
  int64_t HullId()
  { return Get<"HullId", int64_t>(); }
  // The whole crew by seat, below decks seats the ship's level has yet to unlock included (FleetOfficers leaves
  // their officers out). Empty seats are null.
  il2cpp::List<Officer*>* FleetOfficersWithLockedCrew()
  { return Get<"FleetOfficersWithLockedCrew", il2cpp::List<Officer*>*>(); }
  // Live state, read for fleet sync.
  bool IsHome()
  { return Get<"IsHome", bool>(); }
  bool IsDeployed()
  { return Get<"IsDeployed", bool>(); }
  bool IsMining()
  { return Get<"IsMining", bool>(); }
  bool IsRepairing()
  { return Get<"IsRepairing", bool>(); }
  bool IsDamaged()
  { return Get<"IsDamaged", bool>(); }
  bool IsDestroyed()
  { return Get<"IsDestroyed", bool>(); }
  int32_t DrydockID()
  { return Get<"DrydockID", int32_t>(); }
  float CargoResourceFillLevel()
  { return Get<"CargoResourceFillLevel", float>(); }
  // Named after the property, so the type needs `::` here.
  ::CargoHoldData* CargoHoldData()
  { return Get<"CargoHoldData", ::CargoHoldData*>(); }
  IMiningSlot* MiningData()
  { return Get<"MiningData", IMiningSlot*>(); }
  ITimerData* Timer()
  { return Get<"Timer", ITimerData*>(); }
  // The job running on the fleet, such as its repair; null without one. Named after the property.
  ::Job* Job()
  { return Get<"Job", ::Job*>(); }
  ActionStatus GetActionStatus(ActionType type)
  { return Call<"GetActionStatus", ActionStatus>(type); }
  int64_t GetLocaId()
  { return Call<"GetLocaId", int64_t>(); }
  float GetMiningRate()
  { return Call<"GetMiningRate", float>(); }

  ShipModel* Ship()
  { return Get<"Ship", ShipModel*>(); }

  // A forbidden tech or chaos tech item is fitted to the ship.
  bool HasAppliedTech()
  {
    auto* ship    = Get<"Ship", BaseShip*>();
    auto* manager = ForbiddenTechManager::Instance();
    if (!ship || !manager)
      return false;
    return std::ranges::any_of(il2cpp::Items(manager->ActiveShipTechSlots(ship->Id())), [](EntitySlot* slot) {
      return slot && std::ranges::contains(EntitySlot::kShipTechSlots, slot->SlotSpecId())
             && slot->SlotItemId().has_value;
    });
  }

  // Damage on the fleet's ship, so a docked ship's hull is known without the server. Empty without a ship.
  std::optional<float> HullDamage()
  {
    auto* ship = Ship();
    return ship ? std::optional(ship->HullDamage()) : std::nullopt;
  }

  // The ship's name as the game shows it, in the player's language; empty without a hull.
  std::string DisplayName()
  { return LocalizedShipName(Hull() ? GetLocaId() : 0); }
};

enum class ActionBehaviour : int32_t {
  Default             = 1,
  Instant             = 2,
  Speedup             = 4,
  Collect             = 8,
  AskHelp             = 16,
  RequestConfirmation = 32,
};

// Digit.PrimeServer.Models.TimerDataContext, read on its runtime class: the mod only needs the remaining time, and
// the class has moved between client builds.
struct TimerDataContext : il2cpp::Object {
  unity::TimeSpan RemainingTime()
  { return Get<"RemainingTime", unity::TimeSpan>(); }
};

struct ShipActionPanelLocalViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "ShipActionPanelLocalViewController">;

  il2cpp::Array<int64_t>* abilityIDs()
  { return Field<"_abilityIDs", il2cpp::Array<int64_t>*>(); }
  il2cpp::Array<GenericButtonWidget*>* buttons()
  { return Field<"_buttons", il2cpp::Array<GenericButtonWidget*>*>(); }
  TimerDataContext* GetRemainingCooldown(int64_t abilityId)
  { return Call<"GetRemainingCooldown", TimerDataContext*>(abilityId); }
  bool HasShipAnActiveAbilityWithActiveEffect()
  { return Call<"HasShipAnActiveAbilityWithActiveEffect", bool>(); }
};

struct FleetLocalViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "FleetLocalViewController">;

  ShipActionPanelLocalViewController* shipActionPanelLocalViewController()
  { return Field<"_shipActionPanelLocalViewController", ShipActionPanelLocalViewController*>(); }
  FleetPlayerData* fleet()
  { return Get<"fleet", FleetPlayerData*>(); }
  void CancelButtonClicked()
  { Call<"CancelButtonClicked">(); }

  // `target` is the IActionData the action is on, such as a FleetPlayerData. `callback` is an
  // Action<bool, ActionBehaviour>, or null.
  bool RequestAction(il2cpp::Object* target, ActionType type, int64_t index, ActionBehaviour behaviourMask,
                     void* callback = nullptr)
  { return Call<"RequestAction", bool>(target, type, index, behaviourMask, callback); }
};

struct FleetBarContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.HUD", "FleetBarContext">;

  il2cpp::Array<FleetPlayerData*>* FleetData()
  { return Get<"FleetData", il2cpp::Array<FleetPlayerData*>*>(); }
};

struct FleetBarViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.HUD", "FleetBarViewController">;

  FleetLocalViewController* fleetPanelController()
  { return Field<"_fleetPanelController", FleetLocalViewController*>(); }
  FleetBarContext* CanvasContext()
  { return Get<"CanvasContext", FleetBarContext*>(); }

  // The int overload; the other takes the list element Component.
  void RequestSelect(int32_t index, bool simulated = false)
  { Call<"RequestSelect">(index, simulated); }
  bool IsIndexSelected(int32_t index)
  { return Call<"IsIndexSelected", bool>(index); }

  // The fleet whose panel is open in the bar, or null.
  FleetPlayerData* SelectedFleet()
  {
    auto* panel = fleetPanelController();
    return panel ? panel->fleet() : nullptr;
  }

  // The fleet panel of the newest fleet bar, or null. Its fleet() is the selected fleet, or null.
  static FleetLocalViewController* NewestPanel()
  {
    auto* bar = unity::Newest<FleetBarViewController>();
    return bar ? bar->fleetPanelController() : nullptr;
  }
};

struct FleetsManager : MonoSingleton<FleetsManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.FleetManagement", "FleetsManager">;

  // CachedService<FleetService>: a struct around the service, empty until something asks for it.
  struct CachedService {
    il2cpp::Object* cached_service;
  };

  // The fleet service is up. Until the cache holds it, the cache's HasService looks it up and keeps it.
  bool HasFleetService()
  {
    return Field<"_fleetServiceCache", CachedService>().cached_service
           || CallOnField<"_fleetServiceCache", CachedService, "get_HasService", bool>();
  }
  FleetPlayerData* GetFleetPlayerData(int32_t index)
  { return Call<"GetFleetPlayerData", FleetPlayerData*>(index); }
  FleetPlayerData* GetSelectedFleetData()
  { return Call<"GetSelectedFleetData", FleetPlayerData*>(); }
  // Hands the action to its manager with the target's own costs. Unlike the fleet panel's RequestAction, it checks
  // no costs first.
  bool RequestAction(il2cpp::Object* target, ActionType type, int64_t index, ActionBehaviour behaviourMask,
                     void* callback = nullptr)
  { return Call<"RequestAction", bool>(target, type, index, behaviourMask, callback); }
  void RequestViewFleet(FleetPlayerData* fleetData, bool showSystemInfo = false)
  { Call<"RequestViewFleet">(fleetData, showSystemInfo); }
  // The ship upgrade screen's component upgrade request. It takes a CallbackContainer<IShip>, built here from the
  // method's own parameter type: another instantiation crashes the client's response handler. The semaphore
  // locks the buttons that listen to it until the server answers; an instance of 0 stands for all of its category.
  // Nothing is sent when the callback type cannot be built.
  void RequestUpgrade(ShipModel* ship, int32_t slotIndex, ComponentSpec* originalSpec, int32_t semaphoreCategory,
                      int32_t semaphoreInstance)
  {
    static const auto method = Class::Method("RequestUpgrade", 6);
    if (auto* callbacks = il2cpp::NewForParameter(method, 5))
      Call<"RequestUpgrade", void(ShipModel*, int32_t, ComponentSpec*, int32_t, int32_t, il2cpp::Object*)>(
          ship, slotIndex, originalSpec, semaphoreCategory, semaphoreInstance, static_cast<il2cpp::Object*>(callbacks));
  }
};

struct DeploymentManager : MonoSingleton<DeploymentManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "", "DeploymentManager">;

  bool HasInstantWarpAbility(FleetPlayerData* selectedFleet)
  { return Call<"HasInstantWarpAbility", bool>(selectedFleet); }
};

struct FleetMeshSelector : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "FleetMeshSelector">;

  unity::GameObject* LoadedObject()
  { return Get<"LoadedObject", unity::GameObject*>(); }
};

struct CourseData : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "CourseData">;

  FleetPlayerData* PlayerFleet()
  { return Get<"PlayerFleet", FleetPlayerData*>(); }
  // Seconds, as the warp-or-jump prompt shows them.
  float TotalDuration()
  { return Get<"TotalDuration", float>(); }
};

// Places a ship model in system view; the hook scales it by ui_scale_ship.
using SystemViewShip = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "SystemViewShip">;

struct ShipManagementViewContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "ShipManagementViewContext">;

  il2cpp::List<FleetPlayerData*>* SortedIdleShips()
  { return Field<"SortedIdleShips", il2cpp::List<FleetPlayerData*>*>(); }
  FleetPlayerData* CurrentFleet()
  { return Get<"CurrentFleet", FleetPlayerData*>(); }
  il2cpp::List<FleetPlayerData*>* FleetList()
  { return Field<"FleetList", il2cpp::List<FleetPlayerData*>*>(); }
  int32_t CurrentIndex()
  { return Get<"CurrentIndex", int32_t>(); }
  void SetCurrentIndex(int32_t index)
  { Set<"CurrentIndex">(index); }
  void SetLastMovementWasToIncrement(bool increment)
  { Set<"LastMovementWasToIncrement">(increment); }
  int32_t ListCount()
  { return Get<"ListCount", int32_t>(); }
  void Sort()
  { Call<"Sort">(); }
};

// The ship screen's bar of fleet action buttons, such as Recall and Locate, or Assign Officers and Upgrade.
struct FleetActionHandlerWidget : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Actions", "FleetActionHandlerWidget">;
};

struct ShipManagementViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "ShipManagementViewController">;

  // m_context lives on the generic ViewController`1 base; field lookup walks the parents.
  ShipManagementViewContext* Context()
  { return Field<"m_context", ShipManagementViewContext*>(); }
  // The FleetOfficersWidget (game/scan.h) with the captain and bridge officer tiles.
  il2cpp::Object* fleetOfficersWidget()
  { return Field<"_fleetOfficersWidget", il2cpp::Object*>(); }
  // The forbidden and chaos tech slots beside the officers: ForbiddenTechSlotWidget (game/scan.h).
  il2cpp::Object* forbiddenTechSlot()
  { return Field<"_forbiddenTechSlot", il2cpp::Object*>(); }
  il2cpp::Object* chaosTechSlot()
  { return Field<"_chaosTechSlot", il2cpp::Object*>(); }
  FleetActionHandlerWidget* fleetActionHandler()
  { return Field<"_fleetActionHandler", FleetActionHandlerWidget*>(); }
};

struct ShipManagementScreenStateViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "ShipManagementScreenStateViewController">;

  unity::Button* officerIconButton()
  { return Field<"_officerIconButton", unity::Button*>(); }
  // What the screen's Upgrade button does: opens the ship upgrade screen for the ship shown.
  void DoUpgradeShip()
  { Call<"DoUpgradeShip">(); }
  unity::Button* swapShipButton()
  { return Field<"_swapShipButton", unity::Button*>(); }
};

struct AssignShipsWidget : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "AssignShipsWidget">;

  InputFieldWidget* inputField()
  { return Field<"_inputField", InputFieldWidget*>(); }
  ButtonAndContextWrapper* assignButton()
  { return Field<"_assignButton", ButtonAndContextWrapper*>(); }
  SelectableList* selectableList()
  { return Field<"_selectableList", SelectableList*>(); }
};

struct ShipSelectionViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "ShipSelectionViewController">;

  ShipManagementViewContext* Context()
  { return Field<"m_context", ShipManagementViewContext*>(); }
};

struct ShipTileWidget : Widget<FleetPlayerData> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "ShipTileWidget">;

  ImageSelector* shipImage()
  { return Field<"_shipImage", ImageSelector*>(); }
};

// Older clients lack this class; there the binding logs it once and ViewOwnHaven does nothing.
struct PlanetaryBaseManager : MonoSingleton<PlanetaryBaseManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.PlanetaryBase", "PlanetaryBaseManager">;

  static void ViewOwnHaven()
  {
    auto* manager  = Instance();
    auto* sections = Hub::Sections();
    // Preserve the game's Iconian Gateway prerequisite and its locked-building message.
    if (!manager || !sections || !manager->Call<"IsPlanetaryBaseCenterReady", bool>(true))
      return;
    // PlanetarySectionContext is reserved for visiting another player's Haven. Passing no context makes the
    // PlanetarySectionDirector initialize the complete local Haven state from the service cache.
    sections->TriggerSectionChange(SectionID::Starbase_Planetary, nullptr, false, false, true);
  }
};

struct ActivatedAbilityManager : MonoSingleton<ActivatedAbilityManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ActivatedAbilities", "ActivatedAbilityManager">;

  // ActivatedAbilityType.RevealHostileVger.
  static constexpr int32_t kRevealHostileVger = 86002;

  int32_t GetActivatedAbilityType(int64_t abilityId)
  { return Call<"GetActivatedAbilityType", int32_t>(abilityId); }
  bool CanUseAbility(FleetPlayerData* fleet, int64_t abilityId)
  { return Call<"CanUseAbility", bool>(fleet, abilityId); }
};
