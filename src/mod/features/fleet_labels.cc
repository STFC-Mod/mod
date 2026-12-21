// [graphics] zoom_label_player_* and zoom_label_non_player_*: how much detail fleet labels in system view show. The
// game picks each label's level of detail from the camera's zoom; these settings override that per fleet kind. The
// camera's own hooks in camera.cc report the zoom here.
// [graphics] ship_hotkey_badges replaces the player's dock letters with the current ship shortcuts.

#include "config.h"
#include "features/features.h"
#include "features/ship_shortcut_hint.h"

#include "game/navigation.h"

#include <il2cpp/hook.h>
#include <spdlog/spdlog.h>
#include <unity/core.h>
#include <unity/tracker.h>

#include <array>
#include <chrono>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
// The tracked fleet labels and the zoom state they follow. Each fleet kind is always expanded, always compact, or
// expanded below a zoom threshold.
class FleetLabels
{
public:
  static bool Enabled()
  {
    const auto& config = Config::Get();
    return config.graphics.zoom_label_player.detail != FleetLabelDetail::kNative
           || config.graphics.zoom_label_non_player.detail != FleetLabelDetail::kNative;
  }

  // The level `lod` should show instead of `native`, or nothing when its fleet is not tracked or labels are native.
  std::optional<ZoomLevels> LevelFor(NavigationLOD* lod, ZoomLevels native) const
  {
    const auto* profile = Enabled() ? Profile(lod) : nullptr;
    if (!profile)
      return std::nullopt;
    // Expanded keeps Near where the game would show it, and lifts everything else to Middle.
    const auto expanded = native == ZoomLevels::Near ? ZoomLevels::Near : ZoomLevels::Middle;
    switch (profile->detail) {
      case FleetLabelDetail::kExpanded:
        return expanded;
      case FleetLabelDetail::kCompact:
        return ZoomLevels::Far;
      case FleetLabelDetail::kThreshold:
        if (!camera_.zoom_known)
          return native;
        return ExpandedAt(profile->zoom_threshold) ? expanded : ZoomLevels::Far;
      default:
        return native;
    }
  }

  void Track(NavigationFleetWidget* widget)
  {
    // Fresh pooled widgets are enabled before BindDataContext assigns their context; forcing an LOD before then
    // fires OnLODChanged callbacks that dereference the unbound fleet data.
    auto* lod = widget->Context() ? widget->lod() : nullptr;
    if (!lod)
      return;
    widgets_.insert_or_assign(lod, widget);
    if (camera_.zoom_known && Enabled())
      lod->UpdateLOD(camera_.zoom_level);
  }

  void Untrack(NavigationFleetWidget* widget)
  {
    auto* lod = widget->lod();
    if (!lod)
      return;
    widgets_.erase(lod);
    // Give a reused widget back to the game at the game's own level.
    if (widget->Context() && camera_.zoom_known && Enabled()) {
      lod->SetTargetLevel(camera_.zoom_level);
      lod->UpdateLOD(camera_.zoom_level);
      lod->SetTargetLevel(camera_.zoom_level);
    }
  }

  // The camera `zoom` is about to show `depth`. Labels only apply in a solar system, and a new camera starts over.
  // Reported whether or not the hooks went in; without them nothing is tracked, so there is nothing to apply.
  void OnDepth(NavigationZoom* zoom, NodeDepth depth)
  {
    if (depth == NodeDepth::SolarSystem)
      Follow(zoom);
    else if (camera_.zoom == zoom)
      camera_ = {};
  }

  // After the camera's own update: picks up the zoom level and re-applies labels when they change.
  void OnZoomed(NavigationZoom* zoom)
  {
    if (zoom->depth() != NodeDepth::SolarSystem)
      return;
    Follow(zoom);
    const bool was_known = camera_.zoom_known;
    camera_.zoom_level   = zoom->zoomLevel();
    camera_.zoom_known   = true;
    if (UsesThreshold()) {
      camera_.normalized_zoom = zoom->NormalizedZoom();
      UpdateThreshold();
    } else if (!was_known) {
      ApplyAll();
    }
  }

private:
  const FleetLabelProfile* Profile(NavigationLOD* lod) const
  {
    const auto it    = widgets_.find(lod);
    auto*      fleet = it == widgets_.end() ? nullptr : it->second->Context();
    if (!fleet)
      return nullptr;
    // A missing FleetType property reads as Nonexistent, which counts as non-player.
    const auto& config = Config::Get();
    return fleet->FleetType() == DeployedFleetType::Player ? &config.graphics.zoom_label_player
                                                           : &config.graphics.zoom_label_non_player;
  }

  static bool UsesThreshold()
  {
    const auto& config = Config::Get();
    return config.graphics.zoom_label_player.detail == FleetLabelDetail::kThreshold
           || config.graphics.zoom_label_non_player.detail == FleetLabelDetail::kThreshold;
  }

  // Labels expand when zoomed in at least as far as the threshold. 0 never expands, 1 always does.
  bool ExpandedAt(float threshold) const
  { return threshold > 0.0f && (threshold >= 1.0f || camera_.normalized_zoom <= threshold); }

  void Follow(NavigationZoom* zoom)
  {
    if (camera_.zoom != zoom)
      camera_ = {.zoom = zoom};
  }

  // UpdateLOD goes through the hook, which picks each label's level.
  void ApplyAll()
  {
    if (!Enabled())
      return;
    for (const auto& [lod, widget] : widgets_)
      if (widget->Context())
        lod->UpdateLOD(camera_.zoom_level);
  }

  // Re-applies labels only when a threshold profile crosses its threshold, not on every zoom step.
  void UpdateThreshold()
  {
    const auto& graphics = Config::Get().graphics;
    const auto  expanded = [this](const FleetLabelProfile& profile) {
      return profile.detail == FleetLabelDetail::kThreshold && ExpandedAt(profile.zoom_threshold);
    };
    const bool player     = expanded(graphics.zoom_label_player);
    const bool non_player = expanded(graphics.zoom_label_non_player);
    if (camera_.threshold_known && player == camera_.player_expanded && non_player == camera_.non_player_expanded)
      return;
    camera_.threshold_known     = true;
    camera_.player_expanded     = player;
    camera_.non_player_expanded = non_player;
    ApplyAll();
    spdlog::debug("[FleetLabels] threshold crossed at normalized zoom {:.4f}", camera_.normalized_zoom);
  }

  // What is known of the system camera's zoom. A new camera starts over.
  struct Camera {
    NavigationZoom* zoom            = nullptr;
    bool            zoom_known      = false;
    ZoomLevels      zoom_level      = ZoomLevels::None;
    float           normalized_zoom = 0.0f;
    // Whether player and non-player threshold labels were last expanded, once threshold_known.
    bool threshold_known     = false;
    bool player_expanded     = false;
    bool non_player_expanded = false;
  };

  std::unordered_map<NavigationLOD*, NavigationFleetWidget*> widgets_;
  Camera                                                     camera_;
} fleet_labels;

// --- Ship shortcut badges ---

using FleetShortcutIds = std::array<int64_t, kShipShortcutCount>;

bool FleetShortcutsEnabled()
{
  const auto& config = Config::Get();
  return config.graphics.ship_hotkey_badges && config.control.hotkeys_enabled && !config.control.use_scopely_hotkeys;
}

// Read the bar once per refresh, regardless of the number of visible labels.
FleetShortcutIds FleetBarIds()
{
  FleetShortcutIds ids{};
  auto*            bar     = unity::Newest<FleetBarViewController>();
  auto*            context = bar ? bar->CanvasContext() : nullptr;
  const auto       fleets  = il2cpp::Items(context ? context->FleetData() : nullptr);
  for (size_t i = 0; i < ids.size() && i < fleets.size(); ++i)
    if (auto* fleet = fleets[i])
      ids[i] = fleet->Id();
  return ids;
}

// Keep the actual localizer we changed. A pooled widget can replace it when the context changes.
struct FleetShortcutBadge {
  il2cpp::GcHandle widget, label;
  uint64_t         generation;
  // A write can fail or release the widget before it returns. Keep both values until we read the result.
  std::string text, pending;

  // Keep ownership through a transient read or clear failure so the next refresh can try again.
  bool Restore() const
  {
    auto*      previous  = label.Get<TextLocalizer>();
    const auto confirmed = text, requested = pending;
    if (!unity::Alive(previous) || !previous->textOverride())
      return true;
    auto* rendered = previous->CurrentText();
    if (!rendered)
      return false;
    const auto current = il2cpp::ToUtf8(rendered);
    return current.empty() || (current != confirmed && current != requested)
           || previous->TryCall<"ClearTextOverride">().succeeded;
  }

  void Forget()
  {
    label.Reset();
    text.clear();
    pending.clear();
  }
};

std::unordered_map<NavigationFleetWidget*, FleetShortcutBadge> fleet_shortcuts;

void ReleaseFleetShortcut(NavigationFleetWidget* widget)
{
  auto entry = fleet_shortcuts.extract(widget);
  if (!entry.empty())
    entry.mapped().Restore();
}

void RestoreFleetShortcut(NavigationFleetWidget* key)
{
  auto found = fleet_shortcuts.find(key);
  if (found == fleet_shortcuts.end() || !found->second.label)
    return;
  const auto generation = found->second.generation;
  if (!found->second.Restore())
    return;
  found = fleet_shortcuts.find(key);
  if (found != fleet_shortcuts.end() && found->second.generation == generation)
    found->second.Forget();
}

void UpdateFleetShortcut(NavigationFleetWidget* key, const FleetShortcutIds& ids)
{
  auto found = fleet_shortcuts.find(key);
  if (found == fleet_shortcuts.end())
    return;

  const auto generation = found->second.generation;
  auto*      widget     = found->second.widget.Get<NavigationFleetWidget>();
  if (!unity::Alive(widget))
    return ReleaseFleetShortcut(key);
  auto*      fleet      = widget->Context();
  const auto hint       = fleet && fleet->IsLocalPlayer() ? SystemFleetShortcut(fleet->Id(), ids) : std::string{};
  auto*      label      = hint.empty() ? nullptr : widget->fleetLevel();
  const bool available  = unity::Alive(label);
  const bool overridden = available && label->textOverride();
  auto*      rendered   = overridden ? label->CurrentText() : nullptr;
  if (overridden && !rendered)
    return;
  const auto current = il2cpp::ToUtf8(rendered);

  // Managed calls can release or rebind a widget. Only publish to the binding we read.
  found = fleet_shortcuts.find(key);
  if (found == fleet_shortcuts.end() || found->second.generation != generation)
    return;
  auto& badge = found->second;
  if (!available || (badge.label && badge.label.Get() != label))
    return RestoreFleetShortcut(key);
  if (overridden) {
    if (current.empty() || (current != badge.text && current != badge.pending)) {
      // Another owner has written this label.
      return badge.Forget();
    }
    badge.text = current;
    badge.pending.clear();
    if (current == hint)
      return;
  } else {
    badge.text.clear();
  }
  if (!badge.label) {
    badge.label = il2cpp::GcHandle::Weak(label);
    if (!badge.label)
      return;
  }
  badge.pending = hint;
  label->OverrideLocalizedText(il2cpp::NewString(hint));
}

void BindFleetShortcut(NavigationFleetWidget* widget)
{
  static uint64_t generation = 0;
  if (!Config::Get().patches.hotkeyhooks)
    return;
  auto* fleet = widget->Context();
  if (!fleet || !fleet->IsLocalPlayer())
    return;
  // A missing override flag would read as false and let us overwrite somebody else's text.
  static const bool can_restore = TextLocalizer::Class::HasField<"_textOverride", bool>()
                                  && TextLocalizer::Class::Method<Il2CppString*()>("CurrentText")
                                  && TextLocalizer::Class::Method<void()>("ClearTextOverride");
  if (!can_restore)
    return;
  if (!fleet_shortcuts.contains(widget)) {
    auto weak = il2cpp::GcHandle::Weak(widget);
    if (!weak)
      return;
    fleet_shortcuts.emplace(widget, FleetShortcutBadge{std::move(weak), {}, ++generation, {}, {}});
  }
  if (FleetShortcutsEnabled())
    UpdateFleetShortcut(widget, FleetBarIds());
}

void FleetShortcutFrame()
{
  static Throttle throttle(std::chrono::milliseconds(250));
  if (fleet_shortcuts.empty() || !throttle.Due())
    return;
  // Settings, bindings and bar order can change while the same labels stay visible.
  const bool                          enabled = FleetShortcutsEnabled();
  std::vector<NavigationFleetWidget*> keys;
  for (const auto& [key, badge] : fleet_shortcuts)
    if (enabled || badge.label)
      keys.push_back(key);
  if (enabled) {
    const auto ids = FleetBarIds();
    for (auto* key : keys)
      UpdateFleetShortcut(key, ids);
  } else {
    for (auto* key : keys)
      RestoreFleetShortcut(key);
  }
}

void ResetFleetLabels()
{
  fleet_shortcuts.clear();
  fleet_labels = {};
}

// --- Hooks ---

void NavigationLOD_UpdateLOD_Hook(auto original, NavigationLOD* _this, ZoomLevels level)
{
  const auto effective = fleet_labels.LevelFor(_this, level);
  if (!effective)
    return original(_this, level);
  // The target level is set on both sides of the update so the game's own bookkeeping agrees with ours.
  _this->SetTargetLevel(*effective);
  original(_this, *effective);
  _this->SetTargetLevel(*effective);
}

void NavigationFleetWidget_OnEnable_Hook(auto original, NavigationFleetWidget* _this)
{
  original(_this);
  fleet_labels.Track(_this);
  BindFleetShortcut(_this);
}

void NavigationFleetWidget_OnDidBindContext_Hook(auto original, NavigationFleetWidget* _this)
{
  ReleaseFleetShortcut(_this);
  original(_this);
  fleet_labels.Track(_this);
  BindFleetShortcut(_this);
}

void NavigationFleetWidget_OnDisable_Hook(auto original, NavigationFleetWidget* _this)
{
  ReleaseFleetShortcut(_this);
  fleet_labels.Untrack(_this);
  original(_this);
}

void NavigationFleetWidget_OnAboutToReleaseContext_Hook(auto original, NavigationFleetWidget* _this)
{
  ReleaseFleetShortcut(_this);
  fleet_labels.Untrack(_this);
  original(_this);
}

bool InstallFleetLabels()
{
  // Installed whether or not zoom_label_* is set, so labels can be switched at runtime. Missing fields and
  // properties (_lod, Context, FleetType) read as null or zero, which the hooks treat as native labels. The zoom
  // reports come from camera.cc's Zoom hooks; without them threshold labels stay native and the others still apply.
  il2cpp::HookSet hooks("FleetLabels");
  IL2CPP_STAGE(hooks, NavigationLOD::Class::Method("UpdateLOD"), NavigationLOD_UpdateLOD_Hook);
  IL2CPP_STAGE(hooks, NavigationFleetWidget::Class::Method("OnEnable"), NavigationFleetWidget_OnEnable_Hook);
  IL2CPP_STAGE(hooks, NavigationFleetWidget::Class::Method("OnDisable"), NavigationFleetWidget_OnDisable_Hook);
  IL2CPP_STAGE(hooks, NavigationFleetWidget::Class::Method("OnDidBindContext"),
               NavigationFleetWidget_OnDidBindContext_Hook);
  IL2CPP_STAGE(hooks, NavigationFleetWidget::Class::Method("OnAboutToReleaseContext"),
               NavigationFleetWidget_OnAboutToReleaseContext_Hook);
  return hooks.Commit();
}
} // namespace

void FleetLabelsFollowDepth(NavigationZoom* zoom, NodeDepth depth)
{ fleet_labels.OnDepth(zoom, depth); }

void FleetLabelsAfterZoom(NavigationZoom* zoom)
{ fleet_labels.OnZoomed(zoom); }

const Feature kFleetLabels{"FleetLabels", &Config::Patches::zoomhooks, InstallFleetLabels, FleetShortcutFrame,
                           ResetFleetLabels};
