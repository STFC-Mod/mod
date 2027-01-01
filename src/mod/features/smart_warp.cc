// [ui] smart_warp compares total travel time on regular warps and recalls.
// The game plans every leg and retains its normal course if no better approach is available.

#include "config.h"
#include "features/features.h"
#include "features/smart_warp_routes.h"
#include "translations.h"

#include "game/hud.h"
#include "game/navigation.h"
#include "game/smart_warp.h"

#include <il2cpp/hook.h>
#include <toml++/toml.h>
#include <unity/ui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <vector>

namespace
{
using WarpHandle = il2cpp::GcHandle;
using WarpClock  = std::chrono::steady_clock;

struct WarpOffer {
  WarpHandle              result;
  std::vector<WarpHandle> routes;
  WarpClock::time_point   expires;
};

// Own the extra iterator stack independently of the course prompt. FindPath's
// Dispose does not release its global planner lock. Always resume it to the end,
// even if the player cancels, toggles off or starts another plan.
struct WarpJob {
  std::vector<WarpHandle> stack;
  bool                    started{}, failed{};

  bool Begin(il2cpp::Object* child)
  {
    auto handle = WarpHandle::Strong(child);
    if (!handle || !stack.empty())
      return false;
    started = failed = false;
    stack.push_back(std::move(handle));
    return true;
  }

  void Abandon()
  {
    // A leg which hasn't taken its first step doesn't own the native lock.
    if (!started)
      stack.clear();
    else if (!stack.empty())
      Step();
  }

  bool Step()
  {
    started = true;
    // The game yields either another iterator or a frame. Never spin on a
    // frame yield, and bound the number of native calls per update.
    for (int i = 0; i < 8 && !stack.empty(); ++i) {
      auto*      it   = stack.back().Get<WarpIterator>();
      const auto more = it ? it->Advance() : il2cpp::CallResult<bool>{};
      if (!more || !more.value) {
        failed |= !more;
        stack.pop_back();
        continue;
      }
      auto* nested = it->Nested();
      if (!nested)
        break;
      // FindPath -> FindPathImpl -> FindShortestPath. Never follow a cycle.
      if (stack.size() >= 3 || std::ranges::any_of(stack, [nested](const auto& h) { return h.Get() == nested; })) {
        failed = true;
        break;
      }
      auto handle = WarpHandle::Strong(nested);
      if (handle)
        stack.push_back(std::move(handle));
      else
        failed = true;
    }
    return !stack.empty();
  }
};

struct WarpPlanInfo {
  WarpHandle result, owner;
};

struct WarpApproachSearch {
  WarpHandle              owner, via, first, last;
  std::vector<int64_t>    candidates;
  size_t                  next{};
  WarpClock::time_point   deadline{};
  std::vector<WarpHandle> routes;
};

struct SmartWarpState {
  WarpJob                   job;
  std::vector<WarpOffer>    offers;
  std::vector<WarpPlanInfo> plans;
  WarpApproachSearch        pending;
  WarpHandle                label;
  WarpClock::time_point     until{};
  bool                      installed{}, dirty{};
};

// Release course-specific handles on session reset.
auto& smart_warp_state = *new SmartWarpState;

void CancelWarpPlans()
{
  smart_warp_state.plans.clear();
  smart_warp_state.offers.clear();
  // Do not discard an active native iterator. The frame pump drains it.
  smart_warp_state.pending = {};
}

void ResetSmartWarp()
{
  CancelWarpPlans();
  smart_warp_state.label.Reset();
  smart_warp_state.until = {};
}

// Both player PlanCourse overloads yield a native path search. Identify it by its result
// object so unrelated searches, including our own child searches, are never rewritten.
bool WarpPlan_MoveNext_Hook(auto original, WarpPlanning* it)
{
  const bool more = original(it);
  if (!more || !Config::Get().ui.smart_warp)
    return more;
  auto* result = it->Result();
  if (result) {
    std::erase_if(smart_warp_state.plans, [it, result](const WarpPlanInfo& p) {
      return !p.owner.Get() || !p.result.Get() || p.owner.Get() == it || p.result.Get() == result;
    });
    smart_warp_state.plans.push_back({WarpHandle::Weak(result), WarpHandle::Weak(it)});
  }
  return more;
}

constexpr size_t kMaxRouteNodes = 64;

// Validate the whole leg once. A prefix cannot already pass through its destination.
WarpNodes* CheckedLeg(WarpResult* result, NodeAddress* start, NodeAddress* end, int64_t exclude = 0)
{
  if (!start || !end || !result || !result->FreeRoute())
    return nullptr;
  auto* nodes = result->Nodes();
  if (!nodes || nodes->size() < 2 || nodes->size() > kMaxRouteNodes)
    return nullptr;
  const auto                          galaxy   = start->Galaxy();
  const auto                          instance = start->Instance();
  std::array<int64_t, kMaxRouteNodes> ids;
  size_t                              count = 0;
  for (auto* node : *nodes) {
    if (!node || node->Galaxy() != galaxy || node->Instance() != instance)
      return nullptr;
    const auto id = node->System();
    if (!id || id == exclude || std::find(ids.begin(), ids.begin() + count, id) != ids.begin() + count)
      return nullptr;
    ids[count++] = id;
  }
  return ids[0] == start->System() && ids[count - 1] == end->System() ? nodes : nullptr;
}

// Try the highest ranked neighbor first. Each candidate must have a valid route
// to the neighbor and a direct connection from there to the actual destination.
bool NextApproach(WarpSearch* search)
{
  auto& route = smart_warp_state.pending;
  auto* start = search->Start();
  auto* end   = search->End();
  if (!start || !end)
    return false;
  while (route.next < route.candidates.size() && WarpClock::now() < route.deadline) {
    int64_t id  = route.candidates[route.next++];
    auto*   via = il2cpp::New<NodeAddress>(end->Instance(), end->Galaxy(), id, int64_t{0});
    if (!via || via->System() != id || id == start->System())
      continue;
    route.via   = WarpHandle::Strong(via);
    route.first = WarpHandle::Strong(il2cpp::New<WarpResult>());
    route.last.Reset();
    if (route.via && route.first
        && smart_warp_state.job.Begin(search->Leg(start, via, route.first.Get<WarpResult>()))) {
      return true;
    }
  }
  return false;
}

bool ContinueVia(WarpSearch* search)
{
  auto& route  = smart_warp_state.pending;
  auto* via    = route.via.Get<NodeAddress>();
  auto* prefix = route.first.Get<WarpResult>();
  auto* start  = search->Start();
  auto* end    = search->End();
  if (!start || !end)
    return false;
  auto* nodes = CheckedLeg(prefix, start, via, end->System());
  if (!nodes || nodes->size() >= kMaxRouteNodes)
    return NextApproach(search);
  if (!route.last) {
    route.last = WarpHandle::Strong(il2cpp::New<WarpResult>());
    if (route.last && smart_warp_state.job.Begin(search->Leg(via, end, route.last.Get<WarpResult>())))
      return true;
    return NextApproach(search);
  }
  auto* last = CheckedLeg(route.last.Get<WarpResult>(), via, end);
  if (!last || last->size() != 2)
    return NextApproach(search);
  auto* combined = WarpNodes::New(NodeAddress::Class::Raw(), nodes->size() + 1);
  if (!combined)
    return false;
  for (size_t i = 0; i < nodes->size(); ++i)
    combined->Set(i, (*nodes)[i]);
  combined->Set(nodes->size(), (*last)[1]);
  if (auto handle = WarpHandle::Strong(combined))
    route.routes.push_back(std::move(handle));
  return NextApproach(search);
}

bool StartSmartWarp(WarpSearch* search)
{
  auto& pending = smart_warp_state.pending;
  auto* normal  = search->Result();
  if (!normal)
    return false;
  auto& plans = smart_warp_state.plans;
  auto  plan  = std::ranges::find_if(plans, [normal](const WarpPlanInfo& p) { return p.result.Get() == normal; });
  if (plan == plans.end())
    return false;
  auto* planner = plan->owner.Get<WarpPlanning>();
  plans.erase(plan);
  auto* world = planner ? planner->World() : nullptr;
  auto* start = search->Start();
  auto* end   = search->End();
  auto* nodes = CheckedLeg(normal, start, end);
  if (!planner || !world || !nodes)
    return false;
  const auto point  = planner->Target();
  const auto speed  = planner->ImpulseSpeed();
  auto*      galaxy = world->Galaxy();
  if (!galaxy || galaxy->Id() != end->Galaxy())
    return false;

  auto                     current = (*nodes)[nodes->size() - 2]->System();
  const smart_warp::Galaxy map{galaxy->Values<"NodeIds", int64_t>(), galaxy->Values<"XCoords", int32_t>(),
                               galaxy->Values<"YCoords", int32_t>(), galaxy->Values<"SourceIds", int64_t>(),
                               galaxy->Values<"DestIds", int64_t>()};
  pending            = {};
  pending.deadline   = WarpClock::now() + smart_warp::kSearchBudget;
  pending.candidates = smart_warp::BetterApproaches(map, start->System(), end->System(), current, point.x, point.z,
                                                    world->Radius(end->System()), speed);
  if (pending.candidates.empty())
    return false;
  pending.owner = WarpHandle::Weak(search);
  if (pending.owner && NextApproach(search))
    return true;
  pending = {};
  return false;
}

bool ResumeWarpSearch(WarpSearch* search)
{
  auto& state   = smart_warp_state;
  auto& pending = state.pending;
  if (!Config::Get().ui.smart_warp || WarpClock::now() >= pending.deadline)
    return false;
  if (state.job.Step())
    return true;
  if (state.job.failed || WarpClock::now() >= pending.deadline)
    return false;
  if (ContinueVia(search))
    return true;
  if (!pending.routes.empty() && WarpClock::now() < pending.deadline)
    state.offers.push_back(
        {WarpHandle::Weak(search->Result()), std::move(pending.routes), WarpClock::now() + std::chrono::seconds(1)});
  return false;
}

bool WarpSearch_MoveNext_Hook(auto original, WarpSearch* search)
{
  auto& state   = smart_warp_state;
  auto& pending = state.pending;
  if (pending.owner.Get() == search) {
    if (ResumeWarpSearch(search))
      return true;
    pending = {};
    return false;
  }
  if (original(search))
    return true;
  // This includes our own nested FindPath invocation.
  if (!Config::Get().ui.smart_warp || !state.job.stack.empty() || pending.owner.Get())
    return false;
  if (!StartSmartWarp(search))
    return false;
  search->WaitOneFrame();
  return true;
}

// Each hop has one galaxy section, with optional departure impulse and
// mandatory arrival impulse. Missing legs would understate the travel time.
smart_warp::TravelTime SectionTime(WarpSections* sections, size_t nodes)
{
  if (!sections || nodes < 2 || nodes > kMaxRouteNodes || (sections->size() != nodes && sections->size() != nodes + 1))
    return {};
  smart_warp::TravelTime time;
  const auto             first_hop = sections->size() - nodes;
  for (size_t i = 0; i < sections->size(); ++i) {
    auto*      section = (*sections)[i];
    const bool hop     = i >= first_hop && i + 1 < sections->size();
    if (!section || static_cast<NodeDepth>(section->Depth()) != (hop ? NodeDepth::Galaxy : NodeDepth::SolarSystem))
      return {};
    const auto seconds = section->Seconds();
    if (!(seconds >= 0))
      return {};
    (hop ? time.warp : time.impulse) += seconds;
  }
  return time;
}

// The original argument is an IList, so only treat it as an array after
// matching it against the exact object returned by the native pathfinder.
WarpSections* WarpSections_Hook(auto original, WarpCourse* course, WarpWorld* world, WarpNodes* nodes,
                                unity::Vector3 start, unity::Vector3 target, float impulse, float warp)
{
  auto* normal = original(course, world, nodes, start, target, impulse, warp);
  auto& offers = smart_warp_state.offers;
  if (offers.empty() || !nodes || !course || !world || !Config::Get().ui.smart_warp)
    return normal;
  auto found = std::ranges::find_if(offers, [nodes](const WarpOffer& offer) {
    auto* result = offer.result.Get<WarpResult>();
    return result && result->Nodes() == nodes;
  });
  if (found == offers.end())
    return normal;

  // Consume before calling the builder again. Nested calls have no offer.
  auto offer = std::move(*found);
  offers.erase(found);
  const auto baseline = SectionTime(normal, nodes->size());
  auto*      result   = offer.result.Get<WarpResult>();
  if (!baseline.Valid() || WarpClock::now() >= offer.expires || !result || !result->FreeRoute())
    return normal;

  const auto build      = [&](WarpNodes* path) { return course->Preview(world, path, start, target, impulse, warp); };
  const auto jump_after = Config::Get().ui.instant_warp_jump_after;
  auto       best       = baseline.Total();
  auto*      chosen     = nodes;
  auto*      last       = nodes;
  auto*      sections   = normal;
  for (const auto& route : offer.routes) {
    auto* path = route.Get<WarpNodes>();
    if (!path)
      continue;
    last            = path;
    sections        = build(path);
    const auto time = SectionTime(sections, path->size());
    if (time.Total() < best && smart_warp::Faster(baseline, time, jump_after)) {
      best   = time.Total();
      chosen = path;
    }
  }
  // Leave the builder on the winning route, even when the last trial failed.
  if (chosen != last)
    sections = build(chosen);
  if (chosen == nodes)
    return sections ? sections : normal;
  if (result->Nodes() == nodes && smart_warp::Faster(baseline, SectionTime(sections, chosen->size()), jump_after)
      && result->SetNodes(chosen))
    return sections;

  // A managed setter can fail after changing its backing field.
  if (result->Nodes() == chosen)
    result->SetNodes(nodes);
  build(nodes);
  return normal;
}

void UpdateWarpSearch()
{
  auto& state = smart_warp_state;
  if (state.offers.empty() && !state.pending.owner && state.job.stack.empty())
    return;
  const auto now = WarpClock::now();
  std::erase_if(state.offers, [now](const WarpOffer& offer) { return !offer.result.Get() || now >= offer.expires; });
  if (!state.pending.owner.Get() || now >= state.pending.deadline || !Config::Get().ui.smart_warp) {
    state.pending = {};
    state.job.Abandon();
  }
}

// Only a hotkey press requests this brief, non-interactive HUD message.
void SmartWarpFrame()
{
  UpdateWarpSearch();
  if (smart_warp_state.until == WarpClock::time_point{})
    return;
  auto* label = smart_warp_state.label.Get<unity::TextMeshProUGUI>();
  if (WarpClock::now() >= smart_warp_state.until) {
    if (unity::Alive(label) && label->ParentObject())
      label->ParentObject()->SetActive(false);
    smart_warp_state.until = {};
    return;
  }
  if (!smart_warp_state.dirty)
    return;
  if (!unity::Alive(label)) {
    auto* nav    = ScreenManager::View<HudNavigationViewController>();
    auto* helper = nav ? nav->factionInformationHelper() : nullptr;
    auto* name   = il2cpp::At(helper ? helper->systemName() : nullptr, 0);
    auto* obj    = unity::Alive(name) ? name->gameObject() : nullptr;
    auto* source = obj ? obj->GetComponent<unity::TextMeshProUGUI>() : nullptr;
    auto* font   = source ? source->font() : nullptr;
    auto* parent = nav ? nav->transform() : nullptr;
    if (!font || !parent)
      return;
    WarpHandle panel, text;
    auto*      rect = unity::CreateUiObject("SmartWarpNotice", parent, panel);
    if (!rect)
      return;
    rect->Place({0.5f, 1}, {0.5f, 1}, {0.5f, 1}, {260, 32}, {0, -96});
    auto* bg = panel.Get<unity::GameObject>()->AddComponent<unity::Image>();
    if (bg) {
      bg->SetColor({0.035f, 0.07f, 0.12f, 0.9f});
      bg->SetRaycastTarget(false);
    }
    auto* r = unity::CreateUiObject("Status", rect, text);
    label   = r ? text.Get<unity::GameObject>()->AddComponent<unity::TextMeshProUGUI>() : nullptr;
    if (!label)
      return;
    r->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.5f}, {254, 30}, {0, 0});
    label->SetFont(font);
    label->SetFontSize(18);
    label->SetAlignment(unity::TMP_Text::Alignment::Center);
    label->SetColor({0.65f, 0.93f, 1, 1});
    label->SetRaycastTarget(false);
    text.Get<unity::GameObject>()->SetActive(true);
    smart_warp_state.label = WarpHandle::Strong(label);
  }
  label->SetText(Translate(Config::Get().ui.smart_warp ? "Smart Warp On" : "Smart Warp Off"));
  if (auto* panel = label->ParentObject())
    panel->SetActive(true);
  smart_warp_state.dirty = false;
}

bool InstallSmartWarp()
{
  il2cpp::HookSet hooks("SmartWarp");
  IL2CPP_STAGE(hooks, WarpSearch::Class::Method<bool()>("MoveNext"), WarpSearch_MoveNext_Hook);
  IL2CPP_STAGE(hooks, WarpPlanning::Player::Method<bool()>("MoveNext"), WarpPlan_MoveNext_Hook);
  IL2CPP_STAGE(hooks, WarpPlanning::Deployed::Method<bool()>("MoveNext"), WarpPlan_MoveNext_Hook);
  IL2CPP_STAGE(hooks, CourseData::Class::Method<BuildSections>("CreateSections"), WarpSections_Hook);
  smart_warp_state.installed = hooks.Commit();
  return smart_warp_state.installed;
}
} // namespace

void ToggleSmartWarp()
{
  if (!smart_warp_state.installed)
    return;
  auto& enabled = Config::Get().ui.smart_warp;
  enabled       = !enabled;
  Config::KeepForSession("ui", "smart_warp", toml::value<bool>(enabled));
  if (!enabled)
    CancelWarpPlans();
  smart_warp_state.dirty = true;
  smart_warp_state.until = WarpClock::now() + std::chrono::seconds(2);
}

const Feature kSmartWarp{"SmartWarp", &Config::Patches::smartwarphooks, InstallSmartWarp, SmartWarpFrame,
                         ResetSmartWarp};
