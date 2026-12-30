// [ui] smart_warp prefers a shorter final impulse leg on regular warps and recalls.
// The game plans every leg and retains its normal course if no better approach is available.

#include "config.h"
#include "features/features.h"
#include "features/smart_warp_routes.h"
#include "translations.h"

#include "game/hud.h"
#include "game/smart_warp.h"

#include <il2cpp/hook.h>
#include <toml++/toml.h>
#include <unity/ui.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <vector>

namespace
{
using WarpHandle = il2cpp::GcHandle;

struct WarpPlanInfo {
  WarpHandle     result, world, owner;
  unity::Vector3 point{};
};

struct WarpApproachSearch {
  WarpHandle           owner, via, first, last;
  std::vector<int64_t> candidates;
  size_t               next{};
};

struct SmartWarpState {
  std::vector<WarpPlanInfo>             plans;
  WarpApproachSearch                    pending;
  WarpHandle                            label;
  std::chrono::steady_clock::time_point until{};
  bool                                  installed{}, dirty{};
};

// Release handles on session reset, never after the IL2CPP runtime has shut down.
auto& smart_warp_state = *new SmartWarpState;

void ResetSmartWarp()
{
  smart_warp_state.plans.clear();
  smart_warp_state.pending = {};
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
    smart_warp_state.plans.push_back(
        {WarpHandle::Weak(result), WarpHandle::Weak(it->World()), WarpHandle::Weak(it), it->Target()});
  }
  return more;
}

constexpr size_t kMaxRouteNodes = 64;

bool CheckLeg(WarpResult* result, NodeAddress* start, NodeAddress* end)
{
  if (!start || !end || !result || !result->FreeRoute())
    return false;
  auto* nodes = result->Nodes();
  if (!nodes || nodes->size() < 2 || nodes->size() > kMaxRouteNodes)
    return false;
  for (auto* node : *nodes) {
    if (!node || !node->System() || node->Galaxy() != start->Galaxy() || node->Instance() != start->Instance())
      return false;
  }
  return (*nodes)[0]->System() == start->System() && (*nodes)[nodes->size() - 1]->System() == end->System();
}

// Try the highest ranked neighbor first. Each candidate must have a valid route
// to the neighbor and a direct connection from there to the actual destination.
bool NextApproach(WarpSearch* search)
{
  auto& route = smart_warp_state.pending;
  auto* start = search->Start();
  auto* end   = search->End();
  while (route.next < route.candidates.size()) {
    int64_t id  = route.candidates[route.next++];
    auto*   via = il2cpp::New<NodeAddress>(end->Instance(), end->Galaxy(), id, int64_t{0});
    if (!via || via->System() != id || id == start->System())
      continue;
    route.via   = WarpHandle::Strong(via);
    route.first = WarpHandle::Strong(il2cpp::New<WarpResult>());
    route.last.Reset();
    if (route.via && route.first && search->YieldLeg(start, via, route.first.Get<WarpResult>())) {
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
  auto* normal = search->Result();
  if (!CheckLeg(normal, start, end))
    return false;
  if (!CheckLeg(prefix, start, via))
    return NextApproach(search);
  auto* nodes = prefix->Nodes();
  if (nodes->size() >= kMaxRouteNodes)
    return NextApproach(search);
  for (size_t i = 0; i < nodes->size(); ++i) {
    if ((*nodes)[i]->System() == end->System())
      return NextApproach(search);
    for (size_t j = 0; j < i; ++j)
      if ((*nodes)[i]->System() == (*nodes)[j]->System())
        return NextApproach(search);
  }
  if (!route.last) {
    route.last = WarpHandle::Strong(il2cpp::New<WarpResult>());
    if (route.last && search->YieldLeg(via, end, route.last.Get<WarpResult>()))
      return true;
    return NextApproach(search);
  }
  auto* last = route.last.Get<WarpResult>();
  if (!CheckLeg(last, via, end) || last->Nodes()->size() != 2)
    return NextApproach(search);
  auto* combined = WarpNodes::New(NodeAddress::Class::Raw(), nodes->size() + 1);
  if (!combined)
    return false;
  for (size_t i = 0; i < nodes->size(); ++i)
    combined->Set(i, (*nodes)[i]);
  combined->Set(nodes->size(), (*last->Nodes())[1]);
  normal->SetNodes(combined);
  return false;
}

bool StartSmartWarp(WarpSearch* search)
{
  auto& pending = smart_warp_state.pending;
  auto* normal  = search->Result();
  if (!normal)
    return false;
  auto& plans = smart_warp_state.plans;
  auto  plan  = std::find_if(plans.begin(), plans.end(),
                             [normal](const WarpPlanInfo& p) { return p.result.Get() == normal && p.owner.Get(); });
  if (plan == plans.end())
    return false;
  auto* world = plan->world.Get<WarpWorld>();
  auto  point = plan->point;
  plans.erase(plan);
  auto* start = search->Start();
  auto* end   = search->End();
  if (!world || !CheckLeg(normal, start, end) || start->System() == end->System())
    return false;
  auto* galaxy = world->Galaxy();
  if (!galaxy || galaxy->Id() != end->Galaxy())
    return false;

  auto*                    nodes   = normal->Nodes();
  auto                     current = (*nodes)[nodes->size() - 2]->System();
  const smart_warp::Galaxy map{galaxy->Values<"NodeIds", int64_t>(), galaxy->Values<"XCoords", int32_t>(),
                               galaxy->Values<"YCoords", int32_t>(), galaxy->Values<"SourceIds", int64_t>(),
                               galaxy->Values<"DestIds", int64_t>()};
  pending            = {};
  pending.candidates = smart_warp::BetterApproaches(map, start->System(), end->System(), current, point.x, point.z);
  if (pending.candidates.empty())
    return false;
  pending.owner = WarpHandle::Weak(search);
  if (pending.owner && NextApproach(search))
    return true;
  pending = {};
  return false;
}

bool WarpSearch_MoveNext_Hook(auto original, WarpSearch* search)
{
  // Once the native iterator has finished, resume it only to consume our child results.
  // A concurrent planner keeps its original course while this search is in progress.
  auto& pending = smart_warp_state.pending;
  if (pending.owner.Get() == search) {
    if (Config::Get().ui.smart_warp && ContinueVia(search))
      return true;
    pending = {};
    return false;
  }
  if (original(search))
    return true;
  if (!Config::Get().ui.smart_warp || pending.owner.Get())
    return false;

  return StartSmartWarp(search);
}

// Only a hotkey press requests this brief, non-interactive HUD message.
void SmartWarpFrame()
{
  if (smart_warp_state.until == std::chrono::steady_clock::time_point{})
    return;
  auto* label = smart_warp_state.label.Get<unity::TextMeshProUGUI>();
  if (std::chrono::steady_clock::now() >= smart_warp_state.until) {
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
  smart_warp_state.dirty = true;
  smart_warp_state.until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
}

const Feature kSmartWarp{"SmartWarp", &Config::Patches::smartwarphooks, InstallSmartWarp, SmartWarpFrame,
                         ResetSmartWarp};
