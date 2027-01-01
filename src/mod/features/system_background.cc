// [graphics] plain_system_background: replaces the background of the system view, its stars, nebulas and clouds, with
// black and a large, faint mod logo, for players who find ships and labels hard to make out against it. The logo
// stays still on screen while the system moves. The map's grid and orbits, the star and the planets stay.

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
#include <utility>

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
  // A Transform under `camera`.
  il2cpp::GcHandle logo;
  float            far_plane     = 0.0f;
  float            field_of_view = 0.0f;
  bool             active        = false;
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
      plain.layers = il2cpp::GcHandle::Weak(loader);
    }
  }
  // Loaded after the system opens, and turned on again by the game each time the view changes.
  auto* planets   = system->PlanetViewUtil();
  auto* populated = planets ? planets->populatedSystem() : nullptr;
  auto* backdrop  = unity::Alive(populated) ? populated->Backdrop() : nullptr;
  auto* hidden    = unity::Alive(backdrop) ? backdrop->gameObject() : nullptr;
  if (hidden && hidden->activeSelf()) {
    hidden->SetActive(false);
    plain.backdrop = il2cpp::GcHandle::Weak(hidden);
  }
}

// --- Logo ---

constexpr unity::Vector2 kSystemLogoSize{600.0f, 828.0f};
// Of the screen's height.
constexpr float kSystemLogoHeight = 0.85f;
constexpr float kSystemLogoAlpha  = 0.14f;

// A canvas in the world in front of `camera`, drawn before everything else that is see-through. A screen-space canvas
// would cover the whole game if its camera went away.
unity::Transform* CreateSystemLogo(unity::Transform* camera, int32_t layer)
{
  auto*            sprite = ModLogoSprite();
  il2cpp::GcHandle root;
  auto*            transform = sprite ? unity::CreateUiObject("STFCModSystemLogo", camera, root) : nullptr;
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
  transform->SetLocalEulerAngles({0.0f, 0.0f, 0.0f});
  object->SetActive(true);
  // The game's lowest sorting layer.
  canvas->SetSortingLayerName("Background");
  canvas->SetSortingOrder(-32768);
  return transform;
}

// Keeps the logo just inside the far plane, behind the whole system, at the same size on screen.
void PlaceSystemLogo(unity::Camera* camera, unity::Transform* logo)
{
  auto&       plain         = plain_background;
  const float far_plane     = camera->farClipPlane();
  const float field_of_view = camera->fieldOfView();
  if (far_plane == plain.far_plane && field_of_view == plain.field_of_view)
    return;
  plain.far_plane      = far_plane;
  plain.field_of_view  = field_of_view;
  const float distance = far_plane * 0.9f;
  const float height   = 2.0f * distance * std::tan(field_of_view * std::numbers::pi_v<float> / 360.0f);
  const float scale    = height * kSystemLogoHeight / kSystemLogoSize.y;
  logo->SetLocalPosition({0.0f, 0.0f, distance});
  logo->SetLocalScale({scale, scale, scale});
}

void ShowSystemLogo(unity::Camera* camera, int32_t layer)
{
  auto& plain = plain_background;
  if (plain.camera.Get() != camera) {
    plain.camera      = il2cpp::GcHandle::Weak(camera);
    plain.clear_flags = camera->clearFlags();
    plain.clear_color = camera->backgroundColor();
    camera->SetClearFlags(unity::Camera::ClearFlags::SolidColor);
    camera->SetBackgroundColor({0.0f, 0.0f, 0.0f, 0.0f});

    auto* component = camera->As<unity::Component>();
    auto* transform = component ? component->transform() : nullptr;
    auto* logo      = transform ? CreateSystemLogo(transform, layer) : nullptr;
    plain.logo      = il2cpp::GcHandle::Weak(logo);
    plain.far_plane = 0.0f;
    if (static bool warned = false; !logo && !std::exchange(warned, true))
      spdlog::warn("[PlainSystemBackground] could not create the logo; the background is plain black");
  }
  if (auto* logo = plain.logo.Get<unity::Transform>(); unity::Alive(logo))
    PlaceSystemLogo(camera, logo);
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
    ShowSystemLogo(camera, object->layer());
}
} // namespace

const Feature kPlainSystemBackground{"PlainSystemBackground", nullptr, nullptr, PlainSystemBackgroundFrame};
