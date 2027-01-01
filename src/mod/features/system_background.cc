// [graphics] plain_system_background: replaces the background of the system view, its stars, nebulas and clouds, with
// black and a large, faint mod logo, for players who find ships and labels hard to make out against it. The logo
// lies flat under the map, centred on the map's own middle, and moves with it. The grid, the orbits, the star and the
// planets stay.

#include "config.h"
#include "features/features.h"
#include "features/settings_about.h"

#include "game/navigation.h"

#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/core.h>
#include <unity/ui.h>

#include <cmath>
#include <numbers>

namespace
{
// --- Background ---

// What is hidden or changed now, to put back when the setting is turned off.
struct PlainBackground {
  il2cpp::GcHandle          layers;
  il2cpp::GcHandle          backdrop;
  il2cpp::GcHandle          camera;
  unity::Camera::ClearFlags clear_flags{};
  unity::Color              clear_color{};
  // A Transform at the scene root, with the centre, radius and heading it was placed for.
  il2cpp::GcHandle logo;
  unity::Vector3   centre{};
  float            radius      = 0.0f;
  float            heading     = 0.0f;
  bool             logo_failed = false;
  bool             active      = false;
};
PlainBackground plain_background;

// The game only turns the pictures' GameObjects on and off, so their renderers stay as set here in every system.
void ShowBackgroundLayers(FlatRenderableLoader* loader, bool show)
{
  for (auto* picture : il2cpp::Items(loader->pool()))
    if (auto* renderer = picture ? picture->meshRenderer() : nullptr; unity::Alive(renderer))
      renderer->SetEnabled(show);
}

void HideSystemBackground(SolarSystemView* system, unity::GameObject* object)
{
  auto& plain = plain_background;
  if (!unity::Alive(plain.layers.Get())) {
    if (auto* loader = object->GetComponentInChildren<FlatRenderableLoader>()) {
      ShowBackgroundLayers(loader, false);
      plain.layers = il2cpp::GcHandle::Strong(loader);
    }
  }
  // Loaded after the system opens, and turned on again by the game each time the view changes.
  auto* planets   = system->PlanetViewUtil();
  auto* populated = planets ? planets->populatedSystem() : nullptr;
  auto* backdrop  = unity::Alive(populated) ? populated->Backdrop() : nullptr;
  auto* hidden    = unity::Alive(backdrop) ? backdrop->gameObject() : nullptr;
  if (hidden && hidden->activeSelf()) {
    hidden->SetActive(false);
    plain.backdrop = il2cpp::GcHandle::Strong(hidden);
  }
}

// --- Logo ---

constexpr unity::Vector2 kSystemLogoSize{600.0f, 828.0f};
constexpr float          kSystemLogoAlpha = 0.14f;
// Its height, and how far it lies under the map, as multiples of the system's radius.
constexpr float kSystemLogoHeight = 1.5f;
constexpr float kSystemLogoDepth  = 0.05f;

// A canvas in the world, drawn before everything else that is see-through. It has no parent: under the system view's
// own canvas it would take on that canvas's fading and order.
unity::Transform* CreateSystemLogo(int32_t layer)
{
  auto*            sprite = ModLogoSprite();
  il2cpp::GcHandle root;
  auto*            transform = sprite ? unity::CreateUiObject("STFCModSystemLogo", nullptr, root) : nullptr;
  auto*            object    = transform ? transform->gameObject() : nullptr;
  auto*            canvas    = object ? object->AddComponent<unity::Canvas>() : nullptr;
  auto*            image     = canvas ? object->AddComponent<unity::Image>() : nullptr;
  if (!image) {
    unity::Destroy(root.Get());
    return nullptr;
  }
  object->SetLayer(layer);
  canvas->SetRenderMode(unity::Canvas::RenderMode::WorldSpace);
  image->SetSprite(sprite);
  image->SetColor({1.0f, 1.0f, 1.0f, kSystemLogoAlpha});
  image->SetRaycastTarget(false);
  transform->SetSizeDelta(kSystemLogoSize);
  object->SetActive(true);
  // The game's lowest sorting layer.
  canvas->SetSortingLayerName("Background");
  canvas->SetSortingOrder(-32768);
  return transform;
}

// The direction on the map, in degrees, that is up on screen. The camera looks down at a slant that changes with the
// zoom; its forward and up directions both lean this way, and never both vanish.
float ScreenUpHeading(unity::Transform* camera)
{
  const auto origin = camera->TransformPoint({0.0f, 0.0f, 0.0f});
  const auto ahead  = camera->TransformPoint({0.0f, 1.0f, 1.0f});
  return std::atan2(ahead.x - origin.x, ahead.z - origin.z) * 180.0f / std::numbers::pi_v<float>;
}

// The map is the horizontal plane through the system view's position, which is the middle of its grid in every system.
// The star is no guide: it is not always in the middle.
void PlaceSystemLogo(unity::Transform* logo, unity::Vector3 centre, float radius, float heading)
{
  auto&      plain = plain_background;
  const bool moved = centre.x != plain.centre.x || centre.y != plain.centre.y || centre.z != plain.centre.z;
  // The heading is worked out again each frame, so it is never exactly the same.
  if (!moved && radius == plain.radius && std::abs(heading - plain.heading) < 0.5f)
    return;
  plain.centre      = centre;
  plain.radius      = radius;
  plain.heading     = heading;
  const float scale = radius * kSystemLogoHeight / kSystemLogoSize.y;
  logo->SetLocalPosition({centre.x, centre.y - radius * kSystemLogoDepth, centre.z});
  logo->SetLocalEulerAngles({90.0f, heading, 0.0f});
  logo->SetLocalScale({scale, scale, scale});
}

void ShowSystemLogo(NavigationZoom* zoom, unity::Camera* camera, unity::GameObject* system)
{
  auto& plain = plain_background;
  if (plain.camera.Get() != camera) {
    plain.camera      = il2cpp::GcHandle::Strong(camera);
    plain.clear_flags = camera->clearFlags();
    plain.clear_color = camera->backgroundColor();
    camera->SetClearFlags(unity::Camera::ClearFlags::SolidColor);
    camera->SetBackgroundColor({0.0f, 0.0f, 0.0f, 0.0f});
  }

  auto* logo = plain.logo.Get<unity::Transform>();
  if (!unity::Alive(logo)) {
    if (plain.logo_failed)
      return;
    logo         = CreateSystemLogo(system->layer());
    plain.logo   = il2cpp::GcHandle::Strong(logo);
    plain.radius = 0.0f;
    if (!logo) {
      plain.logo_failed = true;
      spdlog::warn("[PlainSystemBackground] could not create the logo; the background is plain black");
      return;
    }
  }
  auto* component = camera->As<unity::Component>();
  auto* view      = component ? component->transform() : nullptr;
  auto* map       = system->transform();
  if (view && map)
    PlaceSystemLogo(logo, map->TransformPoint({0.0f, 0.0f, 0.0f}), zoom->viewRadius(), ScreenUpHeading(view));
}

// The galaxy view shares the camera, so this runs on leaving the system as well.
void ClearSystemLogo()
{
  auto& plain = plain_background;
  if (auto* logo = plain.logo.Get<unity::Transform>(); unity::Alive(logo))
    unity::Destroy(logo->gameObject());
  if (auto* camera = plain.camera.Get<unity::Camera>(); unity::Alive(camera)) {
    camera->SetClearFlags(plain.clear_flags);
    camera->SetBackgroundColor(plain.clear_color);
  }
  plain.logo.Reset();
  plain.camera.Reset();
}

// --- Frame ---

void RestoreSystemBackground()
{
  auto& plain = plain_background;
  ClearSystemLogo();
  if (auto* loader = plain.layers.Get<FlatRenderableLoader>(); unity::Alive(loader))
    ShowBackgroundLayers(loader, true);
  if (auto* backdrop = plain.backdrop.Get<unity::GameObject>(); unity::Alive(backdrop))
    backdrop->SetActive(true);
  plain = {};
}

void PlainSystemBackgroundFrame()
{
  auto& plain = plain_background;
  if (!Config::Get().graphics.plain_system_background) {
    if (plain.active)
      RestoreSystemBackground();
    return;
  }
  plain.active = true;

  auto* section    = NavigationSectionManager::Instance();
  auto* navigation = unity::Alive(section) ? section->NavigationManager() : nullptr;
  auto* system     = unity::Alive(navigation) ? navigation->SolarSystem() : nullptr;
  auto* object     = unity::Alive(system) ? system->gameObject() : nullptr;
  if (!object || !object->activeInHierarchy()) {
    if (plain.camera)
      ClearSystemLogo();
    return;
  }
  HideSystemBackground(system, object);

  auto* navigation_camera = navigation->NavigationCamera();
  auto* zoom              = unity::Alive(navigation_camera) ? navigation_camera->NavZoomCamera() : nullptr;
  auto* camera            = unity::Alive(zoom) ? zoom->sceneCamera() : nullptr;
  if (unity::Alive(camera))
    ShowSystemLogo(zoom, camera, object);
}
} // namespace

const Feature kPlainSystemBackground{"PlainSystemBackground", nullptr, nullptr, PlainSystemBackgroundFrame};
