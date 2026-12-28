// The camera in system view and at the station: the extended zoom range, keyboard zoom and its presets, planet
// sprite scaling, keyboard panning, pan momentum and the target camera lock, keyboard rotation around the station,
// held touches that keep panning, and [graphics] interior_zoom_scale inside the station. Fleet label detail, which
// follows the zoom, is in fleet_labels.cc; Haven's camera is in haven.cc.

#include "config.h"
#include "features/features.h"
#include "features/zoom_entry.h"
#include "shortcuts.h"

#include "game/app.h"
#include "game/camera.h"
#include "game/navigation.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/input.h>
#include <unity/ui.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace
{
// --- Zoom ---

struct SystemEntryPlacement {
  il2cpp::GcHandle camera;
  uint64_t         revision = 0;
  float            minimum  = 0.0f;
  float            maximum  = 0.0f;
};

struct ZoomEntryState {
  il2cpp::GcHandle     controller;
  ZoomEntry::Gate      gate;
  SystemEntryPlacement placement;
};
std::unordered_map<NavigationZoom*, ZoomEntryState> zoom_entries;

bool SystemZoomViewReady()
{
  auto* sections = Hub::Sections();
  return sections && sections->CurrentSection() == SectionID::Navigation_System
         && !sections->IsSectionChangeInProgress();
}

bool SystemZoomSetupAllowed()
{
  auto* sections = Hub::Sections();
  if (!sections)
    return false;
  if (!sections->IsSectionChangeInProgress())
    return sections->CurrentSection() == SectionID::Navigation_System;
  auto* activation = sections->Activation();
  return activation && activation->NextSection() == SectionID::Navigation_System;
}

void ZoomFrame()
{
  // Hidden controllers need not receive Update or change depth. Remember leaving from the shared frame tick,
  // so returning to their cached system view schedules the default even when their depth stays SolarSystem.
  if (!SystemZoomViewReady())
    for (auto& [controller, entry] : zoom_entries)
      entry.gate.Observe(false);
}

ZoomEntryState& ObserveZoomDepth(NavigationZoom* zoom)
{
  const bool visible = SystemZoomViewReady();
  std::erase_if(zoom_entries, [](const auto& item) { return !item.second.controller.Get(); });
  auto [entry, inserted] = zoom_entries.try_emplace(zoom);
  if (inserted)
    entry->second.controller = il2cpp::GcHandle::Weak(zoom);
  entry->second.gate.Observe(zoom->depth() == NodeDepth::SolarSystem, visible);
  return entry->second;
}

// Presets and default_system_zoom are in zoom units: the camera distance's place in [minimum, maximum] mapped onto
// [0, graphics.zoom], so they keep their meaning when the game moves the range.
float CurrentZoom(NavigationZoom* zoom)
{ return (zoom->Distance() - zoom->minimum()) / (zoom->maximum() - zoom->minimum()) * Config::Get().graphics.zoom; }

float ZoomDistance(float value, float minimum, float maximum, float configured_maximum)
{ return minimum + (maximum - minimum) * (value / configured_maximum); }

void StorePreset(const char* label, float& preset, NavigationZoom* zoom)
{
  const auto old = preset;
  preset         = CurrentZoom(zoom);
  spdlog::info("[Zoom] {} set from {} to {}", label, old, preset);
}

struct ZoomPreset {
  Action store;
  Action go;
  float Config::Graphics::* value;
  const char*               label;
};

constexpr ZoomPreset kZoomPresets[] = {
    {Action::kSetZoomPreset1, Action::kZoomPreset1, &Config::Graphics::system_zoom_preset_1, "System Preset 1"},
    {Action::kSetZoomPreset2, Action::kZoomPreset2, &Config::Graphics::system_zoom_preset_2, "System Preset 2"},
    {Action::kSetZoomPreset3, Action::kZoomPreset3, &Config::Graphics::system_zoom_preset_3, "System Preset 3"},
    {Action::kSetZoomPreset4, Action::kZoomPreset4, &Config::Graphics::system_zoom_preset_4, "System Preset 4"},
    {Action::kSetZoomPreset5, Action::kZoomPreset5, &Config::Graphics::system_zoom_preset_5, "System Preset 5"},
};

// Widens the system view's zoom range to the configured maximum and pushes the far clip plane out with it. A radius of
// 0 leaves the far ratios alone and only reapplies the camera settings.
void ApplyZoomRange(NavigationZoom* zoom, float radius)
{
  const auto max_zoom = Config::Get().graphics.zoom;
  // The far ratios are multiples of the system's view radius, so max_zoom / radius puts the extended stop at max_zoom.
  // The normal stop at 0.55 of that is carried over from the original mod.
  if (radius > 0.0f) {
    zoom->SetFarRatioSystemNormal(0.55f * max_zoom / radius);
    zoom->SetFarRatioSystemExtended(max_zoom / radius);
  }
  // At max_zoom the camera still has to reach the far side of the system and its backdrop, hence the 3.75x clip.
  // Clearing to black instead of the skybox hides the void past the backdrop's edge.
  if (auto* camera = zoom->sceneCamera()) {
    camera->SetFarClipPlane(max_zoom * 3.75f);
    camera->SetClearFlags(unity::Camera::ClearFlags::SolidColor);
    camera->SetBackgroundColor({0, 0, 0, 0});
  }
}

// The game resets the range now and then; reapply it around every update. _zoomtotal caches maximum - minimum and
// must follow the widened maximum.
void KeepZoomRange(NavigationZoom* zoom)
{
  const auto max_zoom = Config::Get().graphics.zoom;
  if (zoom->depth() != NodeDepth::SolarSystem || max_zoom <= 0.0f)
    return;
  ApplyZoomRange(zoom, zoom->viewRadius());
  if (zoom->maximum() < max_zoom)
    zoom->SetMaximum(max_zoom);
  if (const auto total = zoom->maximum() - zoom->minimum(); total > 0.0f)
    zoom->SetZoomtotal(total);
}

// Zooms around the mouse pointer, either by a step of `value` or, with `absolute`, to `value` in zoom units.
void ZoomAtMouse(NavigationZoom* zoom, float value, bool absolute)
{
  const auto mouse = unity::Input::mousePosition();
  zoom->SetZoomLocation({mouse.x, mouse.y});
  if (absolute) {
    zoom->SetDistance(ZoomDistance(value, zoom->minimum(), zoom->maximum(), Config::Get().graphics.zoom));
  } else {
    zoom->SetZoomDelta(value);
    zoom->SetLastZoomDelta(value);
  }
  auto* camera = zoom->sceneCamera();
  zoom->SetWorldPoint(camera ? MathUtils::GetMouseWorldPos(camera, mouse) : unity::Vector3{});
  zoom->ZoomCameraAtWorldPoint();
}

bool HasSystemEntryZoom(float target, float configured_maximum)
{ return std::isfinite(target) && target > 0.0f && std::isfinite(configured_maximum) && configured_maximum > 0.0f; }

bool ValidZoomInterval(float minimum, float maximum)
{ return std::isfinite(minimum) && std::isfinite(maximum) && maximum > minimum; }

bool SetSystemEntryDistance(NavigationZoom* zoom, float target, float configured_maximum)
{
  auto*      camera  = zoom->sceneCamera();
  const auto minimum = zoom->minimum();
  const auto maximum = zoom->maximum();
  if (!camera || zoom->depth() != NodeDepth::SolarSystem || !ValidZoomInterval(minimum, maximum))
    return false;

  const auto distance = ZoomDistance(target, minimum, maximum, configured_maximum);
  if (!std::isfinite(distance) || !(distance > 0.0f))
    return false;

  // Distance measures the zoom transform's length, which can round differently from the setter input.
  const auto has_distance = [distance](float observed) {
    return std::abs(observed - distance) <= 8.0f * std::numeric_limits<float>::epsilon() * distance;
  };
  const auto same_camera = [&] {
    const auto& graphics = Config::Get().graphics;
    return zoom->depth() == NodeDepth::SolarSystem && zoom->sceneCamera() == camera && zoom->minimum() == minimum
           && zoom->maximum() == maximum && graphics.default_system_zoom == target
           && graphics.zoom == configured_maximum;
  };
  const auto& entry = ObserveZoomDepth(zoom);
  if (!entry.gate.pending || !same_camera())
    return false;
  const auto  revision = entry.gate.revision;
  const auto& previous = entry.placement;
  // A new scene camera needs its own write even when the zoom transform is at the intended distance.
  if (previous.revision == revision && previous.camera.Get() == camera && previous.minimum == minimum
      && previous.maximum == maximum && has_distance(zoom->Distance()))
    return same_camera();

  // The native setter positions the camera immediately while keeping the game's entry focus.
  if (!zoom->TrySetDistance(distance) || !has_distance(zoom->Distance()) || !same_camera())
    return false;
  auto& confirmed = ObserveZoomDepth(zoom);
  if (confirmed.gate.revision != revision || !confirmed.gate.pending || !same_camera())
    return false;
  confirmed.placement = {il2cpp::GcHandle::Weak(camera), revision, minimum, maximum};
  return true;
}

void ApplySystemEntryZoom(NavigationZoom* zoom)
{
  const auto& request = ObserveZoomDepth(zoom).gate;
  if (!request.in_system || !request.pending)
    return;
  const auto revision = request.revision;
  const auto target   = Config::Get().graphics.default_system_zoom;
  const auto range    = Config::Get().graphics.zoom;
  const bool enabled  = HasSystemEntryZoom(target, range);
  if (enabled && !SetSystemEntryDistance(zoom, target, range))
    return;

  auto& entry = ObserveZoomDepth(zoom).gate;
  if (entry.revision != revision || !entry.Consume(true) || !enabled)
    return;
  spdlog::info("[Zoom] system entry default applied: requested={}", target);
}

// Keyboard zoom: Q/E zoom by keyboard_zoom_speed per second, presets jump, SHIFT-F1.. store the current zoom.
// ZoomMin goes all the way out (graphics.zoom) and ZoomMax close in. Returns false when a preset was stored, which
// skips the game's update for that frame.
bool KeyboardZoom(NavigationZoom* zoom)
{
  auto& config = Config::Get();
  if (!config.control.hotkeys_enabled || config.control.use_scopely_hotkeys)
    return true;

  for (const auto& preset : kZoomPresets)
    if (Shortcut::IsDown(preset.store)) {
      StorePreset(preset.label, config.graphics.*preset.value, zoom);
      return false;
    }
  if (Shortcut::IsDown(Action::kSetZoomDefault)) {
    StorePreset("System Default", config.graphics.default_system_zoom, zoom);
    return false;
  }

  // An extended shortcut held with a preset wins the jump, but the preset still counts for use_presets_as_default.
  const auto* preset = std::ranges::find_if(kZoomPresets, [](const ZoomPreset& p) { return Shortcut::IsDown(p.go); });
  const bool  from_preset = preset != std::ranges::end(kZoomPresets);
  float       target      = from_preset ? config.graphics.*preset->value : 0.0f;
  if (config.control.hotkeys_extended) {
    if (Shortcut::IsDown(Action::kZoomReset))
      target = config.graphics.default_system_zoom;
    else if (Shortcut::IsDown(Action::kZoomMin))
      target = config.graphics.zoom;
    else if (Shortcut::IsDown(Action::kZoomMax))
      target = 100.0f;
  }

  const float step          = config.graphics.keyboard_zoom_speed * unity::Time::deltaTime();
  const auto  zoom_at_mouse = [&](float value, bool absolute) {
    // A manual zoom takes precedence over a pending automatic retry for this view.
    ObserveZoomDepth(zoom).gate.Consume(true);
    ZoomAtMouse(zoom, value, absolute);
  };
  if (target != 0.0f)
    zoom_at_mouse(target, true);
  else if (Shortcut::IsPressed(Action::kZoomIn))
    zoom_at_mouse(step, false);
  else if (Shortcut::IsPressed(Action::kZoomOut))
    zoom_at_mouse(-step, false);

  // With use_presets_as_default, jumping to a preset also makes it the zoom used on entering a system.
  if (from_preset && target > 0.0f && config.graphics.use_presets_as_default)
    StorePreset("System Preset Default from Preset", config.graphics.default_system_zoom, zoom);
  return true;
}

void NavigationZoom_Update_Hook(auto original, NavigationZoom* _this)
{
  unity::Key::Poll();
  FleetLabelsFollowDepth(_this, _this->depth());
  KeepZoomRange(_this);

  // Observe before native Update so a cached view's request already exists if the player zooms manually.
  const auto& entry = ObserveZoomDepth(_this).gate;
  const bool  keyboard_ready =
      !entry.pending || (_this->sceneCamera() && ValidZoomInterval(_this->minimum(), _this->maximum()));
  if (keyboard_ready && !unity::Key::IsInputFocused() && !KeyboardZoom(_this))
    return;

  original(_this);
  KeepZoomRange(_this);
  // The first settled update also covers cached views and native setup that resets the early distance.
  ApplySystemEntryZoom(_this);
  FleetLabelsAfterZoom(_this);
}

// Apply the default before the first render when native setup has supplied the camera and range.
template <typename Original, typename... Args>
void EnterDepth(Original original, NavigationZoom* zoom, NodeDepth depth, float radius, Args... args)
{
  FleetLabelsFollowDepth(zoom, depth);
  if (depth != NodeDepth::SolarSystem) {
    ObserveZoomDepth(zoom).gate.Request(false);
    return original(zoom, args...);
  }
  ApplyZoomRange(zoom, radius);
  original(zoom, args...);
  ApplyZoomRange(zoom, 0.0f);
  if (zoom->depth() != NodeDepth::SolarSystem)
    return;
  ObserveZoomDepth(zoom).gate.Request();
  const auto target = Config::Get().graphics.default_system_zoom;
  const auto range  = Config::Get().graphics.zoom;
  if (HasSystemEntryZoom(target, range) && SystemZoomSetupAllowed()) {
    KeepZoomRange(zoom);
    SetSystemEntryDistance(zoom, target, range);
  }
}

void NavigationZoom_SetViewParameters_Hook(auto original, NavigationZoom* _this, float radius, NodeDepth depth)
{ EnterDepth(original, _this, depth, radius, radius, depth); }

void NavigationZoom_SetDepth_Hook(auto original, NavigationZoom* _this, NodeDepth depth)
{ EnterDepth(original, _this, depth, _this->viewRadius(), depth); }

// Planet flat renderables (the 2D planet sprites) are scaled by fr_scale. The game reuses them and asks for them on
// every zoom, so each transform remembers the size it was scaled to and is left alone while it has exactly that size.
// Planets differ in base size, so this is per transform: one shared value made two planets rescale each other. A
// backdrop that was just created or reloaded has its authored scale again, which never equals the remembered one
// while fr_scale is not 1, so it is scaled again.
void ScaleFlatRenderable(unity::Component* renderable)
{
  // A system has a handful of planets; past this, entries from earlier systems are dropped.
  constexpr size_t                                    kRemembered = 256;
  static std::unordered_map<unity::Transform*, float> scaled;
  const float                                         factor = Config::Get().graphics.fr_scale;
  // Written so a NaN fr_scale, which the reader accepts, skips scaling too.
  if (!renderable || !(factor > 0.0f) || factor == 1.0f)
    return;
  auto* transform = renderable->transform();
  if (!transform)
    return;
  const auto scale = transform->localScale();
  if (const auto it = scaled.find(transform); it != scaled.end() && scale.x == it->second)
    return;
  if (scaled.size() >= kRemembered)
    scaled.clear();
  const auto new_scale = scale * factor;
  transform->SetLocalScale(new_scale);
  scaled.insert_or_assign(transform, new_scale.x);
}

unity::Component* PlanetViewUtils_get_FlatRenderable_Hook(auto original, PlanetViewUtils* _this)
{
  auto* renderable = original(_this);
  ScaleFlatRenderable(renderable);
  return renderable;
}

// The game mostly reads the renderable field directly; asking through the getter routes it via the hook above.
void PlanetViewUtils_CameraZoomedEventHandler_Hook(auto original, PlanetViewUtils* _this, float distance,
                                                   float normalized)
{
  original(_this, distance, normalized);
  _this->FlatRenderable();
}

void PlanetViewUtils_CreateBackdrop_Hook(auto original, PlanetViewUtils* _this, Il2CppObject* backdrop,
                                         Il2CppObject* resource, bool using_default)
{
  original(_this, backdrop, resource, using_default);
  if (resource)
    _this->FlatRenderable();
}

// A cached variation backdrop reloads its authored scale without calling CreateBackdrop.
void PlanetViewUtils_Populate_Hook(auto original, PlanetViewUtils* _this, Il2CppObject* system, int64_t node_id,
                                   NodeDepth depth)
{
  original(_this, system, node_id, depth);
  if (depth == NodeDepth::SolarSystem)
    _this->FlatRenderable();
}

// --- Panning and rotation ---

bool PointerHeld()
{ return unity::Input::GetMouseButton(0) || unity::Input::touchCount() > 0; }

// Native LateUpdate uses deltaScaler for keyboard movement and coasting. Supply
// the configured fade once while preserving native keyboard amplitude.
struct NativePanScalers {
  NavigationPan* pan;
  float          delta, keyboard;

  NativePanScalers(NavigationPan* value, float speed)
      : pan(value)
      , delta(value->deltaScaler())
      , keyboard(value->keyboardDeltaScaler())
  {
    pan->SetDeltaScaler(1.0f);
    pan->SetKeyboardDeltaScaler(keyboard * delta * speed);
  }

  ~NativePanScalers()
  {
    pan->SetDeltaScaler(delta);
    pan->SetKeyboardDeltaScaler(keyboard);
  }
};

float CameraPanSpeed(NodeDepth depth, float system_speed, float galaxy_speed)
{
  switch (depth) {
    case NodeDepth::SolarSystem:
      return system_speed;
    case NodeDepth::Galaxy:
      return galaxy_speed;
    default:
      return 1.0f;
  }
}

void NavigationPan_MoveCamera_Hook(auto original, NavigationPan* _this, unity::Vector2 delta, bool momentum)
{
  if (!momentum && _this->panningStarted()) {
    const auto& graphics = Config::Get().graphics;
    delta = delta * CameraPanSpeed(_this->nodeDepth(), graphics.system_pan_speed, graphics.galaxy_pan_speed);
  }
  original(_this, delta, momentum);
}

// Replaces the game's LateUpdate: the keyboard source is the mod's shortcuts, and the pan keeps gliding after the
// drag or key is released. Each frame moves the camera once: by the keys while one is held, otherwise by the
// glide.
bool NavigationPan_LateUpdate_Hook(auto original, NavigationPan* _this)
{
  unity::Key::Poll();
  const auto& config = Config::Get();
  const bool  disable_target_camera_lock =
      config.control.enable_experimental && config.graphics.disable_target_camera_lock;
  // Dropping the tracked target before either pan path runs lets the player pan away from it.
  if (disable_target_camera_lock && _this->trackingPOI())
    _this->SetTrackingPOI(nullptr);
  // An arrow held for a CTRL-arrow shortcut does not pan: Shortcut::Matches keeps the plain move binding waiting
  // until the arrow is released. A modified move binding such as CTRL-LEFT still pans.
  const bool keyboard = config.control.hotkeys_enabled && !config.ui.disable_move_keys;

  const bool  native = keyboard && (config.control.use_scopely_hotkeys || !config.patches.hotkeyhooks);
  const float pan_speed =
      CameraPanSpeed(_this->nodeDepth(), config.graphics.system_pan_speed, config.graphics.galaxy_pan_speed);

  auto       d       = _this->lastDelta();
  const bool blocked = _this->BlockPan() || (_this->trackingPOI() && !disable_target_camera_lock);
  // The native recognizer owns held-drag movement, including when the legacy Input API does not report the pointer.
  // Never replay its delta as momentum.
  const bool pointer = PointerHeld() || _this->panningStarted();
  if (native) {
    if (!pointer) {
      _this->SetLastDelta(blocked ? unity::Vector2{} : d * config.graphics.system_pan_momentum_falloff);
      NativePanScalers scalers(_this, pan_speed);
      original(_this);
    }
    _this->SetFarMagRadiusRatioSystemExtended(_this->farMagRadiusRatioSystemNormal());
    return true;
  }
  bool by_keys = false;
  // The game's own gate for its shortcuts also covers the tutorial's input lock, modals and a focused text field.
  if (keyboard && !blocked && !pointer && ShortcutsManager::CanUseShortcuts()) {
    // Opposite bindings cancel; normalize diagonals like the native 2D composite. MoveCamera takes a drag, and
    // dragging left moves the view right, hence the negation.
    const float x = float(Shortcut::IsPressed(Action::kMoveRight)) - float(Shortcut::IsPressed(Action::kMoveLeft));
    const float y = float(Shortcut::IsPressed(Action::kMoveUp)) - float(Shortcut::IsPressed(Action::kMoveDown));
    if (const float length = std::sqrt(x * x + y * y); length > 0.0f) {
      const float speed = _this->keyboardDeltaScaler();
      d                 = {-x / length * speed, -y / length * speed};
      by_keys           = true;
      const float scale = _this->deltaScaler();
      _this->MoveCamera(d * (scale * pan_speed), true);
      d = _this->lastDelta();
    }
  }

  if (blocked) {
    d = {};
  } else if (!by_keys && !pointer) {
    // Glide: the last drag or key delta shrinks by the falloff every frame.
    const auto falloff = config.graphics.system_pan_momentum_falloff;
    d                  = d * falloff;
    _this->MoveCamera(d, true);
    d = _this->lastDelta();
  }
  if (!pointer || blocked)
    _this->SetLastDelta(d);
  _this->SetFarMagRadiusRatioSystemExtended(_this->farMagRadiusRatioSystemNormal());
  return true;
}

// Move left and right rotate the camera around the station.
void OrbitFrameProvider_UpdateInputData_Hook(auto original, OrbitFrameProvider* _this, unity::Camera* primary_camera)
{
  original(_this, primary_camera);
  unity::Key::Poll();

  const auto& config   = Config::Get();
  auto*       sections = Hub::Sections();
  if (!config.control.hotkeys_enabled || config.control.use_scopely_hotkeys || config.ui.disable_move_keys || !sections
      || sections->CurrentSection() != SectionID::Starbase_Exterior || unity::Key::IsInputFocused())
    return;

  constexpr float kDegreesPerSecond = 45.0f;
  const float     step              = kDegreesPerSecond * unity::Time::deltaTime();
  if (Shortcut::IsPressed(Action::kMoveLeft))
    _this->SetRotationAngleDelta(_this->rotationAngleDelta() - step);
  if (Shortcut::IsPressed(Action::kMoveRight))
    _this->SetRotationAngleDelta(_this->rotationAngleDelta() + step);
}

// A held touch reports Stationary, which the game's pan ignores; report it as moving so drags keep panning.
TKTouch* TKTouch_populateWithPosition_Hook(auto original, TKTouch* _this, uintptr_t pos, unity::TouchPhase phase)
{
  auto* touch = original(_this, pos, phase);
  if (touch && touch->phase() == unity::TouchPhase::Stationary)
    touch->SetPhase(unity::TouchPhase::Moved);
  return touch;
}

// --- Station interior zoom ---
//
// The interior view blends from a fixed close frame out to an orbit pinned at one radius, so its far stop is that
// orbit's radius. Widening the orbit's [min, max] lets the zoom go further. The same radius bounds the exterior station
// camera, so it is widened only inside the interior and put back everywhere else.

// Each radius's own range, as found before widening. Keyed by the radius constraint, not the orbit: the orbit is
// recreated across transitions while its radius persists, so an orbit key left the exterior at a widened radius it
// never restored. The interior has one radius, so this stays tiny; keys are compared only, never dereferenced.
std::unordered_map<FloatConstraint*, std::pair<float, float>> native_interior_radius;

void OrbitFrameProvider_UpdateConstrains_Hook(auto original, OrbitFrameProvider* _this, unity::Camera* primary_camera)
{
  auto* constraint = _this->constraint();
  if (auto* radius = constraint ? constraint->radius() : nullptr) {
    auto*       sections = Hub::Sections();
    const bool  interior = sections && sections->CurrentSection() == SectionID::Starbase_Interior;
    const float scale    = Config::Get().graphics.interior_zoom_scale;
    if (interior && std::isfinite(scale) && scale > 1.0f) {
      // Recorded on first sight and always scaled from there, so doing this every frame cannot compound.
      const auto [low, high] = native_interior_radius.try_emplace(radius, radius->min(), radius->max()).first->second;
      radius->SetMin(low * scale);
      radius->SetMax(high * scale);
    } else if (const auto native = native_interior_radius.find(radius); native != native_interior_radius.end()) {
      // Left wider, the exterior view stays zoomed out and its station labels drop out of range.
      const auto [low, high] = native->second;
      radius->SetMin(low);
      radius->SetMax(high);
    }
  }
  // The game clamps the camera against the widened or restored range.
  original(_this, primary_camera);
}

bool InstallZoom()
{
  il2cpp::HookSet hooks("Zoom");
  IL2CPP_STAGE(hooks, PlanetViewUtils::Class::Method("Populate", 3), PlanetViewUtils_Populate_Hook);
  IL2CPP_STAGE(hooks,
               PlanetViewUtils::Class::Method(
                   "CreateBackdrop", {"Digit.PrimeServer.Models.ITreeNode", "UnityEngine.Object", "System.Boolean"}),
               PlanetViewUtils_CreateBackdrop_Hook);
  IL2CPP_STAGE(hooks,
               PlanetViewUtils::Class::Method("CreateBackdrop", {"Digit.PrimeServer.Models.ITreeNode",
                                                                 "SystemVariationConfigCollection", "System.Boolean"}),
               PlanetViewUtils_CreateBackdrop_Hook);
  IL2CPP_STAGE(hooks, PlanetViewUtils::Class::Method("CameraZoomedEventHandler"),
               PlanetViewUtils_CameraZoomedEventHandler_Hook);
  IL2CPP_STAGE(hooks, PlanetViewUtils::Class::Method("get_FlatRenderable"), PlanetViewUtils_get_FlatRenderable_Hook);
  IL2CPP_STAGE(hooks, NavigationZoom::Class::Method("Update"), NavigationZoom_Update_Hook);
  // TODO: SetDepth has only ever been detoured on Windows and the reason was not recorded; check its prologue
  // against SPUD's overwrite size before enabling it on macOS.
#if _WIN32
  IL2CPP_STAGE(hooks, NavigationZoom::Class::Method("SetDepth"), NavigationZoom_SetDepth_Hook);
#endif
  IL2CPP_STAGE(hooks, NavigationZoom::Class::Method("SetViewParameters"), NavigationZoom_SetViewParameters_Hook);
  return hooks.Commit();
}

bool InstallPan()
{
  il2cpp::HookSet hooks("Pan");
  IL2CPP_STAGE(hooks, NavigationPan::Class::Method<void(unity::Vector2, bool)>("MoveCamera"),
               NavigationPan_MoveCamera_Hook);
  IL2CPP_STAGE(hooks, OrbitFrameProvider::Class::Method("UpdateInputData"), OrbitFrameProvider_UpdateInputData_Hook);
  IL2CPP_STAGE(hooks, TKTouch::Class::Method("populateWithPosition"), TKTouch_populateWithPosition_Hook);
  IL2CPP_STAGE(hooks, NavigationPan::Class::Method("LateUpdate"), NavigationPan_LateUpdate_Hook);
  return hooks.Commit();
}

bool InstallInteriorZoom()
{
  il2cpp::HookSet hooks("InteriorZoom");
  IL2CPP_STAGE(hooks, OrbitFrameProvider::Class::Method<void(unity::Camera*)>("UpdateConstrains"),
               OrbitFrameProvider_UpdateConstrains_Hook);
  return hooks.Commit();
}
} // namespace

const Feature kZoom{"Zoom", &Config::Patches::zoomhooks, InstallZoom, ZoomFrame};
const Feature kPan{"Pan", &Config::Patches::panhooks, InstallPan};
const Feature kInteriorZoom{"InteriorZoom", &Config::Patches::interiorzoomhooks, InstallInteriorZoom};
