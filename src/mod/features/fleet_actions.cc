// The selected fleet and the target viewers in space: selecting ships with the number keys, engaging, scanning,
// mining, queueing, warping, recalling and repairing from the keyboard, dismissing viewers with Escape, opening a
// target's cargo when it is scanned, inspecting occupied mining nodes, the action queue switch, re-enabling
// ability buttons whose cooldown ended, and the repair key's stages with [control] repair_speedups.

#include "config.h"
#include "features/features.h"
#include "features/occupied_node_cycle.h"
#include "features/repair_stage.h"
#include "features/station_attack.h"
#include "shortcuts.h"
#include "translations.h"

#include "game/app.h"
#include "game/fleet.h"
#include "game/mining.h"
#include "game/navigation.h"
#include "game/queues.h"
#include "game/ui.h"
#include "game/viewers.h"

#include <il2cpp/hook.h>
#include <spdlog/spdlog.h>
#include <toml++/toml.h>
#include <unity/input.h>
#include <unity/tracker.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>

namespace
{
// --- Fleet actions ---

struct FleetPress {
  bool primary       = false;
  bool secondary     = false;
  bool queue         = false;
  bool queue_clear   = false;
  bool recall        = false;
  bool recall_cancel = false;
  bool repair        = false;
  // A replay of last frame's press, see pending_replay.
  bool retry = false;

  bool Any() const
  { return primary || secondary || queue || queue_clear || recall || recall_cancel || repair; }
};

// Orbit has dismissed the map selection. A hidden course widget can still accept a press.
bool awaiting_orbit_target = false;

// Retry after hull data arrives, only for the fleet and target that received the press.
struct DeferredFleetPress {
  FleetRetry       retry;
  int32_t          frame;
  int64_t          fleet_id;
  il2cpp::GcHandle fleet;
  il2cpp::GcHandle viewer;
  il2cpp::GcHandle target;
  il2cpp::GcHandle poi;
};

// Frame and reload paths release the handles on the game thread.
auto&                                 pending_replay = *new std::optional<DeferredFleetPress>;
std::chrono::steady_clock::time_point fleet_last_press{};
int32_t                               fleet_last_index = -1;

POI* ViewerPoi(ObjectViewerBaseWidget* viewer)
{
  auto* context = viewer->Context();
  return context ? context->Poi() : nullptr;
}

// The previous card can still be visible while the map has already selected another player.
bool StationSelected(PreScanTargetWidget* viewer, BattleTargetData* target, NavigationInteractionUIContext* context,
                     POI* poi)
{
  if (!context || !unity::Alive(viewer) || !unity::Alive(poi))
    return false;
  for (auto* navigation : unity::Instances<NavigationInteractionUIViewController>()) {
    if (navigation->CanvasContext() != context)
      continue;
    auto* loader = navigation->objectViewerLoadAndShow();
    return loader && loader->activeViewer() == viewer && loader->activePOI() == poi && viewer->Context() == context
           && context->Poi() == poi && viewer->battleTargetData() == target;
  }
  return false;
}

std::optional<FleetRetry> FleetRetryForCard(bool primary, bool queue, PreScanTargetWidget* viewer,
                                            BattleTargetData* target, POI* poi)
{
  const auto target_id = primary && target ? target->TargetID() : 0;
  const auto poi_id    = poi ? poi->TryID() : il2cpp::CallResult<int64_t>{};
  if (queue && !poi_id)
    return {};
  std::optional<StationCard> station;
  if (primary && queue && target && target->IsStarbase()) {
    auto*      context = viewer->Context();
    const auto own     = target->TryIsOwnStation();
    station            = StationCard{.valid         = target->IsValid(),
                                     .foreign       = own && !own.value,
                                     .without_add   = viewer->HasInactiveOrMissingAddButton(),
                                     .selected      = StationSelected(viewer, target, context, poi),
                                     .owner         = target->TargetUserID(),
                                     .selected_user = context ? context->UserId() : std::string{}};
  }
  return ChooseFleetRetry(primary, queue, target_id, poi_id.value, station);
}

void DeferFleetPress(const FleetPress& press, FleetPlayerData* fleet, PreScanTargetWidget* viewer,
                     BattleTargetData* target)
{
  const auto frame    = unity::Time::frameCount();
  const auto fleet_id = fleet->Id();
  if (frame < 0 || fleet_id <= 0)
    return;

  auto* poi   = press.queue ? ViewerPoi(viewer) : nullptr;
  auto  retry = FleetRetryForCard(press.primary, press.queue, viewer, target, poi);
  if (!retry)
    return;
  DeferredFleetPress request{std::move(*retry),
                             frame,
                             fleet_id,
                             il2cpp::GcHandle::Strong(fleet),
                             il2cpp::GcHandle::Strong(viewer),
                             il2cpp::GcHandle::Strong(target),
                             il2cpp::GcHandle::Strong(poi)};
  request.retry.primary = request.retry.primary && request.target;
  if (request.fleet && request.viewer && (!press.queue || request.poi)
      && (request.retry.primary || request.retry.queue))
    pending_replay = std::move(request);
}

bool ControllerShown(VisibilityController* controller)
{ return controller && controller->IsShown(); }

template <typename T> bool TargetShown(T* widget, const FleetPress& pressed)
{
  if (!widget || !ControllerShown(widget->visibilityController()))
    return false;
  if (!pressed.primary || !Config::Get().control.primary_requires_visible_target)
    return true;
  auto* parent = widget->Parent();
  return parent && parent->IsShowing();
}

// The cards that show a target or a place in space.
template <typename... Viewers> struct ViewerList {
  static bool AnyShown()
  { return (std::ranges::any_of(unity::Instances<Viewers>(), Shown<Viewers>) || ...); }

  // Hides the shown viewers of the first type that has any.
  static bool HideFirst()
  { return (Hide<Viewers>() || ...); }

private:
  template <typename T> static bool Shown(T* widget)
  { return ControllerShown(widget->visibilityController()); }

  template <typename T> static bool Hide()
  {
    bool hid = false;
    for (auto* widget : unity::Instances<T>())
      if (Shown(widget)) {
        widget->HideAllViewers();
        hid = true;
      }
    return hid;
  }
};

using TargetViewers = ViewerList<AllianceStarbaseObjectViewerWidget, ArmadaObjectViewerWidget,
                                 CelestialObjectViewerWidget, EmbassyObjectViewer, HousingObjectViewerWidget,
                                 MiningObjectViewerWidget, MissionsObjectViewerWidget, PreScanTargetWidget>;

HullType TargetHullType(BattleTargetData* context)
{
  auto* deployed = context ? context->TargetFleetDeployedData() : nullptr;
  auto* hull     = deployed ? deployed->Hull() : nullptr;
  return hull ? hull->Type() : HullType::Any;
}

// A viewer without a visibility controller counts as visible.
bool ArmadaViewerShown(ArmadaObjectViewerWidget* armada)
{
  if (!armada)
    return false;
  if (auto* controller = armada->visibilityController()) {
    const auto state = controller->State();
    return state == VisibilityState::Visible || state == VisibilityState::Show;
  }
  static bool reported = false;
  if (!std::exchange(reported, true))
    spdlog::warn("[Hotkeys] the armada viewer has no visibility controller; treating it as shown");
  return true;
}

// The primary action joins a wave defense first: through the set-course widget's join button when it listens, else
// through the primary button of a shown wave defense viewer. Both press the game's own button, so its checks run.
bool JoinWaveDefense()
{
  if (auto* navigation = unity::Newest<NavigationInteractionUIViewController>();
      navigation && navigation->TryPressJoinWaveDefense())
    return true;
  // A scene query rather than a tracked type, which would add constructor detours for this popup and its subclasses.
  for (auto* viewer : il2cpp::Items(unity::FindObjectsOfType<WaveDefenseObjectViewerWidget>())) {
    auto* parent = viewer && ControllerShown(viewer->visibilityController()) ? viewer->Parent() : nullptr;
    if (parent && parent->IsShowing()) {
      viewer->PressPrimaryButton();
      return true;
    }
  }
  return false;
}

// Requests `type` on the fleet when it is in one of `states`.
bool RequestFleetAction(FleetLocalViewController* panel, FleetPlayerData* fleet, ActionType type,
                        std::span<const FleetState> states)
{
  bool requested = false;
  if (std::ranges::contains(states, fleet->CurrentState())) {
    NavigationSectionManager::HideInteraction();
    requested = panel->RequestAction(fleet, type, 0, ActionBehaviour::Default);
  }
  spdlog::trace("[Hotkeys] action {} on fleet {} in state {}: {}", type.flagValue, fleet->Id(),
                std::to_underlying(fleet->CurrentState()), requested);
  return requested;
}

// --- Repair ---

// Each repair press does one stage: start the repair, ask the alliance for help, open the speedup popup, press its
// one-click button, whose speedups stop at the free time, and take the free repair. It never spends latinum: the
// speedup asks for the popup rather than the instant price, and the popup's instant button is never pressed.
struct RepairPress {
  using Clock = std::chrono::steady_clock;

  int64_t           fleet_id = 0;
  int32_t           job_id   = 0;
  RepairStage       stage    = RepairStage::kNone;
  Clock::time_point at{};
  // Kept for the job: the game may refuse the help, and later presses must get past it.
  bool asked_help = false;
};

RepairPress last_repair_press;

// Whether the stage was done. RequestAction's answer does not say: it is false for repair requests it did send, and
// asking again sends them again. Only the speedup button can be too early to press.
bool DoRepairStage(FleetLocalViewController* panel, FleetPlayerData* fleet, RepairStage stage)
{
  // As the game's speedup button does: with RequestConfirmation the repair job opens the speedup popup, or finishes
  // a repair within the free time. A bare Speedup asks to pay the instant price in latinum instead.
  constexpr auto kSpeedup = static_cast<ActionBehaviour>(std::to_underlying(ActionBehaviour::Speedup)
                                                         | std::to_underlying(ActionBehaviour::RequestConfirmation));
  switch (stage) {
    case RepairStage::kStart:
      NavigationSectionManager::HideInteraction();
      panel->RequestAction(fleet, ActionType::Repair, 0, ActionBehaviour::Default);
      return true;
    case RepairStage::kAskHelp:
      panel->RequestAction(fleet, ActionType::Repair, 0, ActionBehaviour::AskHelp);
      return true;
    case RepairStage::kSpendSpeedups:
      if (!PressOneClickSpeedup())
        return false;
      spdlog::info("[Hotkeys] spending speedups on the repair of fleet {}", fleet->Id());
      return true;
    case RepairStage::kOpenSpeedups:
    case RepairStage::kFinish: {
      auto* fleets = FleetsManager::Instance();
      if (!fleets)
        return false;
      fleets->RequestAction(fleet, ActionType::Repair, 0, kSpeedup);
      return true;
    }
    case RepairStage::kNone:
      break;
  }
  return false;
}

// The server answers a repair of an undamaged ship with an error window.
bool CanStartRepair(FleetPlayerData* fleet, FleetState state)
{ return state == FleetState::Destroyed || (state == FleetState::Docked && fleet->IsDamaged()); }

void RepairFleet(FleetLocalViewController* panel, FleetPlayerData* fleet)
{
  const auto state     = fleet->CurrentState();
  const bool repairing = state == FleetState::Repairing;
  auto*      job       = repairing ? fleet->Job() : nullptr;
  const auto job_id    = job ? job->Id() : 0;
  const auto status    = repairing ? fleet->GetActionStatus(ActionType::Repair) : ActionStatus::Unknown;
  const bool same_job  = last_repair_press.fleet_id == fleet->Id() && last_repair_press.job_id == job_id;
  const bool asked     = same_job && last_repair_press.asked_help;

  // A repair whose job has yet to arrive can be neither helped nor sped up.
  if (repairing && !job)
    return;

  const auto stage = NextRepairStage({
      .can_start = CanStartRepair(fleet, state),
      .repairing = repairing,
      .free      = status == ActionStatus::InProgress_Free || status == ActionStatus::Complete,
      .help_open = status == ActionStatus::InProgress_AskForHelp && !asked,
      .popup     = job && SpeedupPopupJob() == job_id,
      .speedups  = Config::Get().control.repair_speedups,
  });
  const auto now   = RepairPress::Clock::now();
  // A start has no job to compare yet, or no longer has one.
  const bool same_repair = stage == RepairStage::kStart ? last_repair_press.fleet_id == fleet->Id() : same_job;
  const bool waiting     = same_repair && now - last_repair_press.at < RepairWait(last_repair_press.stage, stage);
  if (stage == RepairStage::kNone || waiting)
    return;

  const bool done = DoRepairStage(panel, fleet, stage);
  spdlog::trace("[Hotkeys] repair stage {} on fleet {} with status {}: {}", std::to_underlying(stage), fleet->Id(),
                std::to_underlying(status), done);
  if (done)
    last_repair_press = {.fleet_id   = fleet->Id(),
                         .job_id     = job_id,
                         .stage      = stage,
                         .at         = now,
                         .asked_help = asked || stage == RepairStage::kAskHelp};
}

// Acts on a shown pre-scan card. Returns true when the press was used, including when it was deferred to the next
// frame.
bool ActOnPreScan(PreScanTargetWidget* pre_scan, const FleetPress& pressed, FleetPlayerData* fleet,
                  ActionQueueManager* queue, const DeferredFleetPress* replay = nullptr)
{
  auto* buttons = pre_scan->scanEngageButtonsWidget();

  // A mining node's card sits on top of the pre-scan: scan it or start mining.
  if (auto* mine = unity::Newest<MiningObjectViewerWidget>(); TargetShown(mine, pressed)) {
    if (pressed.retry)
      return true;
    if (pressed.secondary && buttons) {
      buttons->OnScanButtonClicked();
      return true;
    }
    if (pressed.primary) {
      mine->MineClicked();
      return true;
    }
  }

  // The Add widget can arrive a frame after its card. Remember the queue press even while Add is missing.
  const bool wants_queue = pressed.queue && queue->IsQueueUnlocked();
  if (wants_queue && buttons) {
    const auto type = TargetHullType(buttons->Context());
    if (type == HullType::Any && !pressed.retry && !pressed.primary && !pressed.secondary) {
      DeferFleetPress(pressed, fleet, pre_scan, nullptr);
      return true;
    }
    auto* add_to_queue = pre_scan->addToQueueButtonWidget();
    if (type != HullType::ArmadaTarget && (type != HullType::Any || pressed.retry) && add_to_queue
        && add_to_queue->isActiveAndEnabled()) {
      if (auto* listener = add_to_queue->semaphoreButtonListener(); listener && !queue->IsQueueFull(fleet)) {
        if (auto* button = listener->button()) {
          button->Press();
          TargetViewers::HideFirst();
        }
      }
      return true;
    }
  }

  if (pressed.secondary && buttons) {
    buttons->OnScanButtonClicked();
    return true;
  }

  if (pressed.primary && buttons && buttons->enabled()) {
    auto*      context = buttons->Context();
    const auto type    = TargetHullType(context);
    // Re-evaluate the original shared press. A newly available Add must cancel this retry, not receive it.
    if (replay && !replay->retry.station_user.empty()
        && (type != HullType::Any || context != replay->target.Get()
            || FleetRetryForCard(true, true, pre_scan, context, replay->poi.Get<POI>()) != replay->retry
            || pre_scan->scanEngageButtonsWidget() != buttons || buttons->Context() != context))
      return true;
    // Let an unresolved queue press expire if Add was unavailable on the replay.
    if (pressed.retry && pressed.queue && type == HullType::Any)
      return true;
    // An armada target whose armada card is already open is joined from that card instead.
    const bool joins_from_card =
        type == HullType::ArmadaTarget && ArmadaViewerShown(unity::Newest<ArmadaObjectViewerWidget>());
    if (!joins_from_card && (type != HullType::Any || pressed.retry)) {
      if (type != HullType::ArmadaTarget) {
        buttons->OnEngageButtonClicked();
      } else if (auto* attack = pre_scan->armadaAttackButton(); attack && attack->isActiveAndEnabled()) {
        if (auto* button = attack->UnityButton())
          button->Press();
      } else {
        buttons->OnArmadaButtonClicked();
      }
      return true;
    }
    if (!pressed.retry && type == HullType::Any) {
      auto deferred  = pressed;
      deferred.queue = wants_queue;
      DeferFleetPress(deferred, fleet, pre_scan, context);
      return true;
    }
  }
  return false;
}

// Acts on whatever other viewer is open: a mining node, a system node, or an empty spot in space. Returns true
// when the press was used.
bool ActOnViewer(const FleetPress& pressed)
{
  if (auto* mine = unity::Newest<MiningObjectViewerWidget>(); TargetShown(mine, pressed)) {
    if (auto* buttons = mine->scanEngageButtonsWidget(); pressed.secondary && buttons) {
      if (!buttons->Context())
        return false;
      buttons->OnScanButtonClicked();
      return true;
    }
    if (pressed.primary) {
      mine->MineClicked();
      return true;
    }
    return false;
  }

  // A hidden system card can keep its context object after the selection in it has been cleared.
  auto* node    = unity::Newest<StarNodeObjectViewerWidget>();
  auto* context = node ? node->Context() : nullptr;
  if (context && (TargetShown(node, pressed)
                  || ((!pressed.primary || !Config::Get().control.primary_requires_visible_target)
                      && (context->Poi() || context->TreeNode())))) {
    if (pressed.secondary) {
      node->OnViewButtonActivation();
      return true;
    }
    if (pressed.primary) {
      node->InitiateWarp();
      return true;
    }
    return false;
  }

  auto* navigation = unity::Newest<NavigationInteractionUIViewController>();
  if (!navigation || !pressed.primary)
    return false;

  auto* armada = unity::Newest<ArmadaObjectViewerWidget>();
  if (!ArmadaViewerShown(armada)) {
    if (Config::Get().control.primary_requires_visible_target && !navigation->IsSetCourseVisible())
      return false;
    navigation->OnSetCourseButtonClick();
    return true;
  }
  if (auto* join = armada->joinContext(); join && join->Interactable()) {
    armada->ValidateThenJoinArmada();
    return true;
  }
  return false;
}

bool FleetHasQueuedActions(ActionQueueManager* manager, FleetPlayerData* fleet)
{
  if (!manager || !fleet)
    return false;
  // Zero is a valid dock. A missing index binding must not be treated as dock zero.
  static const bool has_index = FleetPlayerData::Class::HasProperty<"Index", int32_t>();
  if (!has_index)
    return false;
  const auto id = fleet->Id();
  if (id <= 0)
    return false;

  // The dock can be rebound while its native queue is stale. Require the selected fleet's ownership.
  auto* queue   = il2cpp::At(manager->battleQueue(), fleet->Index());
  auto* actions = queue && queue->PlayerFleetId() == id ? queue->actionQueue() : nullptr;
  return actions && actions->Count() > 0;
}

void ActOnSelectedFleet(FleetPress pressed, const DeferredFleetPress* replay = nullptr)
{
  auto* panel = FleetBarViewController::NewestPanel();
  auto* fleet = panel ? panel->fleet() : nullptr;
  auto* queue = fleet ? ActionQueueManager::Instance() : nullptr;
  // Only block Primary. The same press can still add a target or cancel warp.
  if (pressed.primary && Config::Get().control.primary_protects_queue && FleetHasQueuedActions(queue, fleet))
    pressed.primary = false;
  if (awaiting_orbit_target && (pressed.primary || pressed.secondary || pressed.queue)) {
    auto* sections = Hub::Sections();
    auto* ui       = unity::Newest<NavigationInteractionUIViewController>();
    auto* loader   = ui ? ui->objectViewerLoadAndShow() : nullptr;
    if (sections && !sections->IsSectionChangeInProgress()
        && ((loader && loader->activeViewer()) || (ui && ui->IsSetCourseVisible()))) {
      awaiting_orbit_target = false;
    } else {
      pressed.primary = pressed.secondary = pressed.queue = false;
    }
  }
  if (!pressed.retry && pressed.primary && JoinWaveDefense())
    return;
  if (!fleet || !queue || !pressed.Any())
    return;

  if (replay) {
    const auto frame = unity::Time::frameCount();
    if (frame != static_cast<int64_t>(replay->frame) + 1 || replay->fleet.Get() != fleet
        || fleet->Id() != replay->fleet_id)
      return;
    PreScanTargetWidget* pre_scan = nullptr;
    for (auto* candidate : unity::Instances<PreScanTargetWidget>()) {
      if (TargetShown(candidate, pressed)) {
        // An overlap leaves no unambiguous card to retry on.
        if (candidate != replay->viewer.Get() || pre_scan)
          return;
        pre_scan = candidate;
      }
    }
    if (!pre_scan)
      return;
    if (pressed.primary) {
      auto* buttons   = pre_scan->scanEngageButtonsWidget();
      auto* target    = buttons ? buttons->Context() : nullptr;
      pressed.primary = target && replay->target.Get() == target && target->TargetID() == replay->retry.target_id;
    }
    if (pressed.queue) {
      auto* poi = ViewerPoi(pre_scan);
      // Losing the queue target must not turn a shared press into Engage.
      if (!poi || replay->poi.Get() != poi || poi->ID() != replay->retry.poi_id)
        return;
    }
    if (pressed.Any())
      ActOnPreScan(pre_scan, pressed, fleet, queue, replay);
    return;
  }

  if (pressed.queue_clear) {
    queue->ClearQueue(fleet);
    return;
  }
  const auto state = fleet->CurrentState();
  if (pressed.recall_cancel && (state == FleetState::WarpCharging || state == FleetState::Warping)) {
    panel->CancelButtonClicked();
    return;
  }

  for (auto* pre_scan : unity::Instances<PreScanTargetWidget>())
    if (TargetShown(pre_scan, pressed) && ActOnPreScan(pre_scan, pressed, fleet, queue))
      return;

  if (ActOnViewer(pressed))
    return;

  static constexpr std::array kRecallable{FleetState::IdleInSpace, FleetState::Impulsing, FleetState::Mining,
                                          FleetState::Capturing};
  if (pressed.recall && RequestFleetAction(panel, fleet, ActionType::Recall, kRecallable))
    return;
  if (pressed.repair)
    RepairFleet(panel, fleet);
}

void ViewSelectedFleet(FleetPlayerData* fleet)
{
  NavigationSectionManager::HideInteraction();
  if (auto* fleets = FleetsManager::Instance())
    fleets->RequestViewFleet(fleet, true);
}

// --- Target cargo ---

// Frames left in which to show the cargo of a pre-scanned target. The rewards widget can appear a few frames
// after the pre-scan itself, so a request keeps trying for a while.
int show_cargo_frames = 0;

// The cargo panel of a pre-scan card that is showing, or null.
VisibilityController* ShownTargetCargo(PreScanTargetWidget* pre_scan, int64_t expected_fleet = 0)
{
  auto* rewards = pre_scan->rewardsButtonWidget();
  if (expected_fleet > 0) {
    auto* context = rewards ? rewards->Context() : nullptr;
    auto* target  = context ? context->TargetFleetDeployedData() : nullptr;
    if (!target || target->Id() != expected_fleet)
      return nullptr;
  }
  auto* cargo = rewards ? rewards->rewardsController() : nullptr;
  return cargo && ControllerShown(pre_scan->visibilityController()) ? cargo : nullptr;
}

// --- Occupied mining-node inspection ---

occupied_node::Cycle occupied_cycle;
using InspectionPhase = occupied_node::Cycle::Phase;
occupied_node::AutoOpen occupied_auto_open;
bool                    InspectOccupiedNode();

std::optional<occupied_node::Address> InspectionAddress(NodeAddress* address)
{
  // Zero is a valid galaxy/instance. A missing property must not impersonate either.
  if (!address || !NodeAddress::Class::HasProperty<"Galaxy", int64_t>()
      || !NodeAddress::Class::HasProperty<"Instance", int32_t>())
    return std::nullopt;
  occupied_node::Address value{address->Galaxy(), address->System(), address->Instance()};
  return value.system > 0 ? std::optional(value) : std::nullopt;
}

NavigationManager* InspectionNavigation()
{
  if (Hub::CurrentSection() != SectionID::Navigation_System)
    return nullptr;
  auto* section = NavigationSectionManager::Instance();
  return section ? section->NavigationManager() : nullptr;
}

FleetDeployedData* InspectionFleet(ScanEngageButtonsWidget* buttons)
{
  auto* context = buttons ? buttons->Context() : nullptr;
  return context ? context->TargetFleetDeployedData() : nullptr;
}

struct InspectionSelection {
  MiningObjectViewerWidget* mine = nullptr;
  PreScanTargetWidget*      ship = nullptr;
  int64_t                   poi = 0, fleet = 0;
};

InspectionSelection SelectedInspectionTarget()
{
  for (auto* mine : unity::Instances<MiningObjectViewerWidget>())
    if (ControllerShown(mine->visibilityController())) {
      auto* poi = ViewerPoi(mine);
      return {mine, nullptr, poi ? poi->ID() : 0, 0};
    }
  for (auto* ship : unity::Instances<PreScanTargetWidget>())
    if (ControllerShown(ship->visibilityController())) {
      auto* poi   = ViewerPoi(ship);
      auto* fleet = InspectionFleet(ship->scanEngageButtonsWidget());
      return {nullptr, ship, poi ? poi->ID() : 0, fleet ? fleet->Id() : 0};
    }
  return {};
}

// --- Occupied node mining data on the occupant's card ---

// The node's slot, as its mining card showed it when the inspection began. Identities only, never the pooled card.
int64_t occupied_mining_node = 0, occupied_mining_slot = 0;
// The resource name last localized, so a refresh does not localize it again.
int64_t     occupied_resource_id = 0;
std::string occupied_resource_name;
// When the line is next rebuilt; the game updates the slot about once a second.
occupied_node::Cycle::Clock::time_point occupied_mining_refresh{};

// The rewards label this file set, so it is only cleared while it still reads that.
struct MiningInfoLabel {
  il2cpp::GcHandle handle;
  std::string      text;

  TextLocalizer* Get() const
  { return handle.Get<TextLocalizer>(); }

  void Clear()
  {
    auto*      label    = Get();
    const auto previous = std::exchange(text, {});
    handle.Reset();
    if (unity::Alive(label) && label->textOverride() && il2cpp::ToUtf8(label->CurrentText()) == previous)
      label->ClearTextOverride();
  }

  void Apply(TextLocalizer* label, const std::string& desired)
  {
    if (Get() != label) {
      Clear();
      // Don't take ownership from an existing text override.
      if (label->textOverride())
        return;
      handle = il2cpp::GcHandle::Weak(label);
    }
    const auto current = il2cpp::ToUtf8(label->CurrentText());
    if (!text.empty() && label->textOverride() && current != text) {
      Clear();
      return;
    }
    if (text == desired && label->textOverride() && current == desired)
      return;
    label->OverrideLocalizedText(il2cpp::NewString(desired));
    text = desired;
  }
};
// Never destroyed: freeing a GC handle in a static destructor can run after the runtime has shut down.
auto& mining_info_label = *new MiningInfoLabel;

void RememberOccupiedSlot(MiningSlotData* slot)
{
  auto* data              = slot ? slot->SlotData() : nullptr;
  occupied_mining_slot    = slot ? slot->ID() : 0;
  occupied_mining_node    = data ? data->ParentID() : 0;
  occupied_mining_refresh = {};
}

// The occupied slot from the client's mining cache, found by the slot the card showed or by the occupying fleet.
MiningSlotData* OccupiedMiningSlot()
{
  auto* manager = MiningManager::Existing();
  if (!manager)
    return nullptr;
  for (const int64_t node_id : {occupied_mining_node, occupied_cycle.node}) {
    auto* node  = node_id > 0 ? manager->GetCachedNodeData(node_id) : nullptr;
    auto* slots = node ? node->MiningSlots() : nullptr;
    if (!slots)
      continue;
    for (auto* slot : il2cpp::Items(slots)) {
      if (!slot)
        continue;
      if (occupied_mining_slot > 0 && slot->ID() == occupied_mining_slot)
        return slot;
      auto* fleet = slot->DockedFleet();
      if (fleet && fleet->Id() == occupied_cycle.occupant)
        return slot;
    }
  }
  return nullptr;
}

// The resource's name in the player's language, or its internal name when no translation is found.
std::string MiningResourceName(ResourceData* resource)
{
  auto*         spec = resource->Spec();
  auto*         refs = spec ? spec->idRefs() : nullptr;
  const int64_t ids[]{refs ? refs->locaId() : 0, resource->ID()};
  for (const int64_t id : ids) {
    if (id <= 0)
      continue;
    const auto identifier = "resource_name_" + std::to_string(id);
    for (const char* category : {"materials", "resources", "resource"}) {
      auto* context = il2cpp::New<LocaleTextContext>(il2cpp::NewString(identifier), il2cpp::NewString(category));
      auto  name    = context ? il2cpp::ToUtf8(Localizer::Localise(context)) : std::string();
      // An unknown identifier localizes to itself.
      if (!name.empty() && name != identifier)
        return name;
    }
  }
  auto* name = spec ? spec->name() : nullptr;
  return name ? il2cpp::ToUtf8(name) : std::string();
}

// Writes the node's mining data into the rewards area of the occupant's card, or restores it when `ship` is null.
void ShowOccupiedMining(PreScanTargetWidget* ship)
{
  if (!ship) {
    mining_info_label.Clear();
    return;
  }
  const auto now = occupied_node::Cycle::Clock::now();
  if (now < occupied_mining_refresh)
    return;
  occupied_mining_refresh = now + std::chrono::seconds(1);

  auto* rewards  = ship->rewardsButtonWidget();
  auto* slot     = rewards ? OccupiedMiningSlot() : nullptr;
  auto* resource = slot ? slot->SlotResourceData() : nullptr;
  // The cargo line when the card shows one, otherwise the rewards title.
  auto* label = rewards ? rewards->cargoInfoLabel() : nullptr;
  if (!label || !unity::ActiveAndEnabled(label))
    label = rewards ? rewards->rewardTitleLabel() : nullptr;
  if (!resource || !label) {
    mining_info_label.Clear();
    return;
  }
  if (const auto id = resource->ID(); id != occupied_resource_id || occupied_resource_name.empty()) {
    occupied_resource_id   = id;
    occupied_resource_name = MiningResourceName(resource);
  }
  auto* data = slot->SlotData();
  mining_info_label.Apply(
      label, occupied_node::MiningLine(occupied_resource_name.empty() ? Translate("Mining") : occupied_resource_name,
                                       resource->Amount(), data ? data->PerHourRate() : 0, slot->TimeToDepletion(),
                                       Translate("{{amount}} left")));
}

void ClearOccupiedInspection()
{
  occupied_cycle.Clear();
  show_cargo_frames = 0;
  mining_info_label.Clear();
  occupied_mining_node = occupied_mining_slot = 0;
  occupied_mining_refresh                     = {};
}

void OccupiedInspectionFrame()
{
  auto*      navigation = InspectionNavigation();
  auto*      view       = navigation ? navigation->ViewData() : nullptr;
  const auto address    = InspectionAddress(view ? view->ViewingAddress() : nullptr);
  const auto selected   = SelectedInspectionTarget();
  if (!occupied_cycle.Active()) {
    const auto& ui         = Config::Get().ui;
    auto*       fleet      = selected.mine ? InspectionFleet(selected.mine->scanEngageButtonsWidget()) : nullptr;
    auto*       visibility = selected.mine ? selected.mine->visibilityController() : nullptr;
    auto*       parent     = selected.mine ? selected.mine->Parent() : nullptr;
    const bool  eligible   = address && selected.mine && visibility && visibility->state() == VisibilityState::Visible
                             && parent && parent->IsShowing() && fleet && fleet->Id() > 0
                             && selected.mine->occupiedState() == OccupiedState::OtherPlayerOccupied
                             && fleet->FleetType() == DeployedFleetType::Player;
    if (occupied_auto_open.Observe(eligible ? *address : occupied_node::Address{}, eligible ? selected.poi : 0,
                                   eligible ? fleet->Id() : 0,
                                   Config::Get().control.enable_experimental && ui.mining_preview_auto_open
                                       && ui.show_cargo_default && ui.show_player_cargo,
                                   occupied_node::Cycle::Clock::now())) {
      static int32_t trace_remaining = 12;
      if (trace_remaining > 0) {
        --trace_remaining;
        spdlog::info("[OccupiedNodeInspection] delayed fallback: node={} fleet={}", selected.poi, fleet->Id());
      }
      InspectOccupiedNode();
    }
    return;
  }
  if (selected.ship)
    occupied_auto_open = {};
  if (!address || !occupied_cycle.Matches(*address, selected.poi, occupied_node::Cycle::Clock::now())
      || (selected.ship && selected.fleet > 0 && selected.fleet != occupied_cycle.occupant)) {
    if (occupied_cycle.Pending())
      spdlog::debug("[OccupiedNodeInspection] selection changed or viewer timed out");
    ClearOccupiedInspection();
    return;
  }
  // The occupant's card carries the node's mining data until the cycle returns to the node's own card.
  const bool on_occupant =
      selected.ship && selected.poi == occupied_cycle.occupant && selected.fleet == occupied_cycle.occupant
      && occupied_cycle.phase != InspectionPhase::kAwaitMining && occupied_cycle.phase != InspectionPhase::kMining;
  ShowOccupiedMining(on_occupant ? selected.ship : nullptr);
  if (occupied_cycle.phase == InspectionPhase::kAwaitMining && selected.mine && selected.poi == occupied_cycle.node) {
    occupied_cycle.phase = InspectionPhase::kMining;
    return;
  }
  if (occupied_cycle.AwaitingOccupant() && selected.ship && selected.poi == occupied_cycle.occupant
      && selected.fleet == occupied_cycle.occupant) {
    if (auto* cargo = ShownTargetCargo(selected.ship, occupied_cycle.occupant)) {
      const bool want_cargo = occupied_cycle.phase == InspectionPhase::kAwaitLoot;
      if (cargo->IsShown() == want_cargo)
        occupied_cycle.phase = want_cargo ? InspectionPhase::kLoot : InspectionPhase::kStrength;
      else if (want_cargo)
        cargo->Show(true);
      else
        cargo->Hide();
    }
  }
}

bool InspectOccupiedNode()
{
  auto* navigation = InspectionNavigation();
  if (!navigation)
    return false;
  auto*      view    = navigation->ViewData();
  const auto address = InspectionAddress(view ? view->ViewingAddress() : nullptr);
  if (!address)
    return false;
  const auto selected = SelectedInspectionTarget();
  const auto now      = occupied_node::Cycle::Clock::now();
  if (occupied_cycle.Pending()) {
    if (occupied_cycle.Matches(*address, selected.poi, now)
        && (!selected.ship || selected.fleet == 0 || selected.fleet == occupied_cycle.occupant))
      return true;
    ClearOccupiedInspection();
  }
  if (selected.mine) {
    if (selected.mine->occupiedState() != OccupiedState::OtherPlayerOccupied)
      return false;
    auto*      fleet  = InspectionFleet(selected.mine->scanEngageButtonsWidget());
    auto*      poi    = ViewerPoi(selected.mine);
    const auto origin = InspectionAddress(poi ? poi->Address() : nullptr);
    if (!fleet || fleet->FleetType() != DeployedFleetType::Player || origin != address
        || !occupied_cycle.Begin(*address, selected.poi, fleet->Id(), now, Config::Get().ui.mining_preview_cargo_first))
      return true;
    show_cargo_frames = 0;
    RememberOccupiedSlot(selected.mine->nodeSlot());
    if (!navigation->CanSelectPoi(occupied_cycle.occupant)) {
      ClearOccupiedInspection();
      return true;
    }
    navigation->HideInteraction();
    if (!navigation->SelectPoi(occupied_cycle.occupant)) {
      spdlog::debug("[OccupiedNodeInspection] occupant selection failed");
      ClearOccupiedInspection();
    }
    return true;
  }
  if (!occupied_cycle.Active())
    return false;
  if (!selected.ship || !occupied_cycle.Matches(*address, selected.poi, now)
      || selected.fleet != occupied_cycle.occupant) {
    ClearOccupiedInspection();
    return false;
  }
  auto* cargo = ShownTargetCargo(selected.ship, occupied_cycle.occupant);
  if (!cargo) {
    ClearOccupiedInspection();
    return true;
  }
  show_cargo_frames = 0;
  // Use the visible state so clicking the rewards button and the shortcut stay in sync.
  const auto next = occupied_cycle.NextFromOccupant(cargo->IsShown());
  if (next == InspectionPhase::kStrength) {
    occupied_cycle.Wait(InspectionPhase::kAwaitStrength, now);
    cargo->Hide();
  } else if (next == InspectionPhase::kAwaitMining) {
    // Restore the original node after both occupant views.
    if (!navigation->CanSelectPoi(occupied_cycle.node)) {
      ClearOccupiedInspection();
      return true;
    }
    occupied_cycle.Wait(next, now);
    navigation->HideInteraction();
    if (!navigation->SelectPoi(occupied_cycle.node)) {
      spdlog::debug("[OccupiedNodeInspection] mining node selection failed");
      ClearOccupiedInspection();
    }
  } else {
    occupied_cycle.Wait(next, now);
  }
  return true;
}

void ToggleTargetCargo()
{
  for (auto* pre_scan : unity::Instances<PreScanTargetWidget>()) {
    if (auto* cargo = ShownTargetCargo(pre_scan)) {
      if (cargo->IsShown())
        cargo->Hide();
      else
        show_cargo_frames = 5;
    }
  }
}

void ShowPendingTargetCargo()
{
  for (auto* pre_scan : unity::Instances<PreScanTargetWidget>())
    if (auto* cargo = ShownTargetCargo(pre_scan); cargo && !cargo->IsShown())
      cargo->Show(true);
  --show_cargo_frames;
}

// Whether the target's cargo opens by itself, per the show_*_cargo settings for its kind.
bool ShowsCargoByDefault(RewardsButtonWidget* widget)
{
  const auto& config = Config::Get();
  auto*       target = widget && config.ui.show_cargo_default ? widget->Context() : nullptr;
  if (!target)
    return false;

  auto* deployed = target->TargetFleetDeployedData();
  if (!deployed)
    return config.ui.show_station_cargo;
  switch (deployed->FleetType()) {
    case DeployedFleetType::Player:
      return config.ui.show_player_cargo;
    case DeployedFleetType::Marauder: {
      auto* hull = deployed->Hull();
      return hull && hull->Type() == HullType::ArmadaTarget ? config.ui.show_armada_cargo
                                                            : config.ui.show_hostile_cargo;
    }
    default:
      return false;
  }
}

void ShowCargoByDefault(RewardsButtonWidget* widget)
{
  if (occupied_cycle.Active())
    return;
  if (auto* cargo = widget ? widget->rewardsController() : nullptr; cargo && ShowsCargoByDefault(widget)) {
    cargo->Show(true);
    show_cargo_frames = 1;
  }
}

void RewardsButtonWidget_OnDidBindContext_Hook(auto original, RewardsButtonWidget* _this)
{
  original(_this);
  ShowCargoByDefault(_this);
}

void PreScanTargetWidget_ShowWithFleet_Hook(auto original, PreScanTargetWidget* _this, void* fleet)
{
  original(_this, fleet);
  ShowCargoByDefault(_this->rewardsButtonWidget());
}

// --- Queue switch ---

// queue_enabled switches the game's action queue off by telling it the queue is locked.
bool ActionQueueManager_IsQueueUnlocked_Hook(auto original, ActionQueueManager* _this)
{ return Config::Get().control.queue_enabled && original(_this); }

// --- Ability buttons ---

// The game can leave an ability's button disabled after its cooldown ends; this enables it again once the ability is
// usable. Four checks a second are plenty for a button.
void AbilityButtonsFrame()
{
  static Throttle throttle(std::chrono::milliseconds(250));
  if (!throttle.Due())
    return;
  auto* controller = FleetBarViewController::NewestPanel();
  auto* fleet      = controller ? controller->fleet() : nullptr;
  if (!fleet || (std::to_underlying(fleet->CurrentState()) & std::to_underlying(FleetState::CanActivateAbility)) == 0)
    return;
  auto* manager = ActivatedAbilityManager::Existing();
  auto* panel   = controller->shipActionPanelLocalViewController();
  if (!manager || !panel || !CanvasController::Shows(panel) || panel->HasShipAnActiveAbilityWithActiveEffect())
    return;
  // The panel's ability ids and buttons are parallel arrays.
  auto* ids     = panel->abilityIDs();
  auto* buttons = panel->buttons();
  for (const auto [ability_id, button] : std::views::zip(il2cpp::Items(ids), il2cpp::Items(buttons))) {
    auto* context = button ? button->Context() : nullptr;
    if (!context || !button->isActiveAndEnabled() || context->Interactable())
      continue;
    auto* timer = panel->GetRemainingCooldown(ability_id);
    // TimeSpan is an eight-byte value in 100 ns ticks. Repair at -1 second or below.
    if (timer && timer->RemainingTime().ticks <= -10'000'000 && manager->CanUseAbility(fleet, ability_id))
      context->SetInteractable(true);
  }
}

bool InstallQueueSwitch()
{
  il2cpp::HookSet hooks("QueueSwitch");
  IL2CPP_STAGE(hooks, ActionQueueManager::Class::Method("IsQueueUnlocked"), ActionQueueManager_IsQueueUnlocked_Hook);
  return hooks.Commit();
}
} // namespace

bool TargetViewerShown()
{ return TargetViewers::AnyShown(); }

void ClearOrbitTarget()
{
  awaiting_orbit_target = true;
  pending_replay.reset();
  ClearOccupiedInspection();
  occupied_auto_open = {};

  auto* section = NavigationSectionManager::Instance();
  if (auto* navigation = unity::Alive(section) ? section->NavigationManager() : nullptr) {
    navigation->ClearPoiToSelect();
    navigation->HideInteraction();
  }
  // Hiding a card alone can leave a pending viewer or the previous POI available in the next view.
  if (auto* ui = unity::Newest<NavigationInteractionUIViewController>()) {
    if (auto* loader = ui->objectViewerLoadAndShow(); loader && (loader->activeViewer() || loader->activePOI()))
      loader->HideAndReset();
    ui->ClearPreviousPOI();
    if (auto* context = ui->CanvasContext()) {
      context->ClearPOI();
      context->ClearTreeNode();
    }
  }
}

void RetireFleetReplay()
{
  if (pending_replay) {
    const auto frame = unity::Time::frameCount();
    if (frame < pending_replay->frame || frame > static_cast<int64_t>(pending_replay->frame) + 1)
      pending_replay.reset();
  }
}

void ResetFleetShortcuts()
{
  awaiting_orbit_target = false;
  ClearOccupiedInspection();
  occupied_auto_open = {};
  pending_replay.reset();
  last_repair_press = {};
  fleet_last_press  = {};
  fleet_last_index  = -1;
}

bool SelectShipShortcuts()
{
  using Clock = std::chrono::steady_clock;
  // The number keys select a ship in the fleet bar; pressing the same one again within select_timer flies the
  // camera to it. With disable_preview_locate, the second press only selects while a target card is open.
  constexpr std::array kShips{Action::kSelectShip1, Action::kSelectShip2, Action::kSelectShip3, Action::kSelectShip4,
                              Action::kSelectShip5, Action::kSelectShip6, Action::kSelectShip7, Action::kSelectShip8};

  const auto ship = std::ranges::find_if(kShips, [](Action action) { return Shortcut::IsDown(action); });
  // TODO(tashcan): Shift+ship used to request a tow by the Discovery. Its bindings had drifted, so it never ran on
  // recent clients, and it was disabled until someone verifies it in game. Shift+ship does nothing meanwhile.
  if (ship == kShips.end() || unity::Key::IsInputFocused())
    return false;
  const auto index = static_cast<int32_t>(ship - kShips.begin());

  if (SelectManagedDock(index)) {
    fleet_last_index = -1;
    return true;
  }

  auto* fleet_bar = unity::Newest<FleetBarViewController>();
  if (!fleet_bar)
    return false;

  const auto now        = Clock::now();
  const bool can_locate = !Config::Get().ui.disable_preview_locate || !TargetViewerShown();
  if (can_locate && index == fleet_last_index && fleet_bar->IsIndexSelected(index)
      && now - fleet_last_press < std::chrono::milliseconds(Config::Get().control.select_timer)) {
    auto* fleet = fleet_bar->SelectedFleet();
    if (!fleet)
      return true;
    ViewSelectedFleet(fleet);
  } else {
    fleet_bar->RequestSelect(index);
  }
  fleet_last_index = index;
  fleet_last_press = now;
  return true;
}

void ToggleActionQueue()
{
  auto& queue_enabled = Config::Get().control.queue_enabled;
  queue_enabled       = !queue_enabled;
  spdlog::info("[QueueSwitch] action queue {}", queue_enabled ? "on" : "off");
  // Kept through a change to another setting.
  Config::KeepForSession("control", "queue_enabled", toml::value<bool>(queue_enabled));
}

bool FleetShortcuts()
{
  if (Shortcut::IsDown(Action::kSelectCurrent)) {
    auto* panel = FleetBarViewController::NewestPanel();
    if (auto* fleet = panel ? panel->fleet() : nullptr) {
      ViewSelectedFleet(fleet);
      return true;
    }
  }
  if (Shortcut::IsDown(Action::kToggleQueue)) {
    ToggleActionQueue();
    return true;
  }
  return false;
}

bool FleetActionShortcuts()
{
  // A replay lives for exactly the next frame, whatever that frame does.
  const auto replayed = std::exchange(pending_replay, std::nullopt);
  if (unity::Key::IsInputFocused())
    return false;

  if (unity::Key::Pressed(unity::KeyCode::Escape) && TargetViewers::HideFirst())
    return true;

  // Escape or the primary action dismisses the golden rewards screen. Down, not Pressed: a held Escape would go
  // back a section every frame while the screen closes.
  if (Shortcut::IsDown(Action::kActionPrimary) || unity::Key::Down(unity::KeyCode::Escape)) {
    if (auto* rewards = unity::Newest<AnimatedRewardsScreenViewController>(); rewards && rewards->IsActive()) {
      rewards->GoBackToLastSection();
      return true;
    }
  }

  FleetPress pressed{
      .primary     = Shortcut::IsDown(Action::kActionPrimary),
      .secondary   = Shortcut::IsDown(Action::kActionSecondary),
      .queue       = Shortcut::IsDown(Action::kActionQueue),
      .queue_clear = Shortcut::IsDown(Action::kActionQueueClear),
      // With disable_preview_recall, recall only works while no target card is open.
      .recall =
          Shortcut::IsDown(Action::kActionRecall) && (!Config::Get().ui.disable_preview_recall || !TargetViewerShown()),
      .recall_cancel = Shortcut::IsDown(Action::kActionRecallCancel),
      .repair        = Shortcut::IsDown(Action::kActionRepair),
  };
  if ((pressed.Any() || replayed) && Hub::IsInSystemOrGalaxyOrStarbase() && !Hub::IsInChat()) {
    if (pressed.Any())
      ActOnSelectedFleet(pressed);
    else if (replayed)
      ActOnSelectedFleet({.primary = replayed->retry.primary, .queue = replayed->retry.queue, .retry = true},
                         &*replayed);
  }

  const bool mining_cycled = Shortcut::IsDown(Action::kCycleMiningPreview) && InspectOccupiedNode();
  if (!mining_cycled && Shortcut::IsDown(Action::kActionView))
    ToggleTargetCargo();
  if (show_cargo_frames > 0)
    ShowPendingTargetCargo();
  return false;
}

void InstallFleetActions()
{
  il2cpp::HookSet hooks("FleetActions");
  IL2CPP_STAGE(hooks, RewardsButtonWidget::Class::Method("OnDidBindContext"),
               RewardsButtonWidget_OnDidBindContext_Hook);
  IL2CPP_STAGE(hooks, PreScanTargetWidget::Class::Method("ShowWithFleet"), PreScanTargetWidget_ShowWithFleet_Hook);
  hooks.Commit();
}

const Feature kQueueSwitch{"QueueSwitch", &Config::Patches::testpatches, InstallQueueSwitch};
// Frame work only, installed with the hotkeys it was introduced with.
const Feature kAbilityButtons{"AbilityButtons", &Config::Patches::hotkeyhooks, nullptr, AbilityButtonsFrame};

const Feature kOccupiedNodeInspection{"OccupiedNodeInspection", &Config::Patches::hotkeyhooks, nullptr,
                                      OccupiedInspectionFrame};
