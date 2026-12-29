// Haven, the planetary base: [graphics] haven_zoom, which extends the camera's zoom-out and keeps the roads drawn
// above the ground at that distance, hiding the trees, stones and crystals that something is built over, [ui]
// reverse_haven_history, which lists help history newest first, and [ui] show_haven_building_name, which names the
// selected building above its arc of actions. The arc is found through its ShowActionMenu and HideActionMenu calls.

#include "config.h"
#include "features/features.h"
#include "haven/footprint.h"
#include "text.h"

#include "game/app.h"
#include "game/camera.h"
#include "game/haven.h"
#include "game/starbase.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/core.h>
#include <unity/tracker.h>
#include <unity/ui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace
{
// --- Haven zoom ---

// From further out the roads sink into the ground mesh. A depth bias on the road materials keeps them drawn on top.
// Walking the visuals for them (GetComponentsInChildren and every material's name) is costly, so it runs every 5 s,
// which also picks up the materials of a base that was rebuilt, and once before the loading screen closes.
bool IsHavenRoad(unity::Material* material)
{
  static constexpr std::string_view kRoadMaterials[] = {
      "mat_PB_3101101_asphalt_", "mat_PB_3101201_asphalt_", "mat_PB_3101301_asphalt_", "mat_PB_3101401_asphalt_",
      "mat_PB_3101501_asphalt_", "mat_PB_3101601_asphalt_", "mat_PB_3101701_asphalt_"};
  const auto name = material->Name();
  if (!std::ranges::any_of(kRoadMaterials, [&](std::string_view prefix) { return name.starts_with(prefix); }))
    return false;
  // The shader defines both offset properties.
  auto* shader = material->shader();
  return shader && shader->Name() == "Custom/LitMSAE";
}

void ApplyHavenRoadDepthBias(unity::GameObject* root)
{
  const std::array properties{il2cpp::NewString("_OffsetFactor"), il2cpp::NewString("_OffsetUnits")};
  // Negative offsets pull the roads toward the camera. Keep an already stronger native bias.
  for (auto* renderer : il2cpp::Items(root ? root->GetComponentsInChildren<unity::Renderer>(true) : nullptr))
    for (auto* material : il2cpp::Items(renderer ? renderer->sharedMaterials() : nullptr))
      if (material && IsHavenRoad(material))
        for (auto* property : properties)
          if (material->GetFloat(property) > -1.0f)
            material->SetFloat(property, -1.0f);
}

// Haven's zoom blends between two planetary orbits, each pinned to one radius (min == max) and sitting on it. Reads
// that radius, or nothing for any other kind of endpoint.
std::optional<float> HavenOrbitRadius(FrameProvider* provider)
{
  if (!provider || !provider->Is<PlanetaryOrbitFrameProvider>())
    return std::nullopt;
  auto* orbit      = provider->As<AbstractOrbitFrameProvider>();
  auto* constraint = orbit->constraint();
  auto* data       = constraint ? constraint->radius() : nullptr;
  if (!data || !data->enabled())
    return std::nullopt;
  const auto minimum = data->min(), maximum = data->max();
  const auto radius = orbit->radius();
  if (maximum > 0.0f && minimum == maximum && std::abs(radius - maximum) < 0.01f)
    return radius;
  return std::nullopt;
}

void BlendFrameProvider_UpdateCameraFrame_Hook(auto original, BlendFrameProvider* _this, unity::Camera* camera)
{
  // Native input, constraints and endpoint updates run first. Only this blend's newly generated output is extended;
  // endpoint assets and normalized LOD stay native.
  original(_this, camera);
  const auto max_zoom = Config::Get().graphics.haven_zoom;
  if (max_zoom <= 0.0f)
    return;

  auto*      source        = _this->sourceFrameProvider();
  auto*      target        = _this->targetFrameProvider();
  const auto source_pinned = HavenOrbitRadius(source);
  const auto target_pinned = source_pinned ? HavenOrbitRadius(target) : std::nullopt;
  if (!target_pinned)
    return;
  const float source_radius = *source_pinned, target_radius = *target_pinned;
  if (source_radius == target_radius || max_zoom <= std::max(source_radius, target_radius))
    return;

  auto* source_orbit = source->As<AbstractOrbitFrameProvider>();
  auto* target_orbit = target->As<AbstractOrbitFrameProvider>();
  auto* pivot        = source_orbit->orbitPivot();
  if (!pivot || target_orbit->orbitPivot() != pivot || source_orbit->lookTarget() != pivot
      || target_orbit->lookTarget() != pivot)
    return;
  auto*        source_frame = _this->sourceFrame();
  auto*        target_frame = _this->targetFrame();
  CameraFrame* result       = _this->blendedCameraFrame();
  auto*        curve        = _this->blendCurve();
  const auto   minimum = _this->softLimitMin(), maximum = _this->softLimitMax(), ratio = _this->blendRatio();
  if (!source_frame || !target_frame || !result || !curve)
    return;

  auto       position = result->position();
  const auto ar = source_frame->rotation(), br = target_frame->rotation();
  const auto af = source_frame->fov(), bf = target_frame->fov();
  const auto rotation_dot = ar.x * br.x + ar.y * br.y + ar.z * br.z + ar.w * br.w;
  const auto gap          = std::abs(source_radius - target_radius);
  // Qualify the common-pivot, same-facing perspective orbit measured in Haven: rotations that agree up to sign
  // (|dot| = 1) and one field of view. Only then is moving along the camera's back axis the same as a wider orbit.
  // Preserve native output when a client changes that geometry or camera mode.
  if (std::abs(std::abs(rotation_dot) - 1.0f) > 0.0001f || af <= 0.0f || std::abs(af - bf) > 0.001f
      || source_frame->orthographic() || target_frame->orthographic() || result->orthographic())
    return;

  const auto at_ratio   = curve->Evaluate(ratio);
  const auto at_minimum = curve->Evaluate(minimum);
  const auto at_maximum = curve->Evaluate(maximum);
  // Weights run from 0 at the inner orbit to 1 at the outer one, whichever way the blend goes. outer_weight and
  // inner_weight are the curve at the soft limits, where the native zoom stops; progress is how far the current
  // ratio is between them. The extra distance grows with progress up to max_zoom - native_outer at the outer stop,
  // and never takes the camera past max_zoom. Soft limits out of order give outer_weight <= inner_weight.
  const bool source_is_far = source_radius > target_radius;
  const auto outer_weight =
      source_is_far ? 1.0f - std::clamp(at_minimum, 0.0f, 1.0f) : std::clamp(at_maximum, 0.0f, 1.0f);
  const auto inner_weight =
      source_is_far ? 1.0f - std::clamp(at_maximum, 0.0f, 1.0f) : std::clamp(at_minimum, 0.0f, 1.0f);
  if (outer_weight <= inner_weight)
    return;
  const auto weight       = source_is_far ? 1.0 - std::clamp(at_ratio, 0.0f, 1.0f) : std::clamp(at_ratio, 0.0f, 1.0f);
  const auto inner_radius = std::min(source_radius, target_radius);
  const auto native_outer = inner_radius + gap * outer_weight;
  const auto native_distance = inner_radius + gap * weight;
  const auto progress        = std::clamp((weight - inner_weight) / (outer_weight - inner_weight), 0.0, 1.0);
  const auto extra           = std::min(max_zoom - native_distance, (max_zoom - native_outer) * progress);

  static Throttle throttle(std::chrono::seconds(5));
  if (throttle.Due())
    ApplyHavenRoadDepthBias(PlanetaryStarbaseManager::Visuals());
  if (extra <= 0.0)
    return;

  // Sequential endpoint updates can cache different positions of their shared pivot during pan. Use the camera back
  // axis so expansion remains steady: the rotation's forward vector is (2(xz + wy), 2(yz - wx), 1 - 2(x^2 + y^2)), and
  // the camera moves `extra` against it. The far plane moves out by the same amount.
  position.x += static_cast<float>(-2.0 * (ar.x * ar.z + ar.w * ar.y) * extra);
  position.y += static_cast<float>(-2.0 * (ar.y * ar.z - ar.w * ar.x) * extra);
  position.z += static_cast<float>((2.0 * (ar.x * ar.x + ar.y * ar.y) - 1.0) * extra);
  result->SetPosition(position);
  result->SetFarPlane(result->farPlane() + static_cast<float>(extra));
  static bool reported = false;
  if (!std::exchange(reported, true))
    spdlog::info("[HavenZoom] expanded native outer distance {} to maximum {}", native_outer, max_zoom);
}

// --- Scenery under roads and buildings ---

// The renderers that are hidden because something is built over them. Leaked on purpose: its GC handles must not be
// released by static destructors after the runtime is gone.
std::vector<il2cpp::GcHandle>& haven_covered_scenery = *new std::vector<il2cpp::GcHandle>;

// Trees, mushrooms, stones, crystals and the pits they grow in. The names stay the same under every theme. Some
// buildings are made of parts named "model_pb_env_stabilizer", so "env" alone does not make something scenery.
bool IsHavenScenery(unity::GameObject* object)
{
  static constexpr std::string_view kScenery[] = {"_pb_env_tree_", "_pb_env_mushroom_", "_pb_env_stone_",
                                                  "_pb_crystals_", "_pb_groundrock_",   "_pb_ground_crystal_"};
  static constexpr std::string_view kKinds[]   = {"prefab", "model"};
  const auto                        name       = object->Name();
  const std::string_view            view       = name;
  return std::ranges::any_of(kKinds, [&](std::string_view kind) {
    return view.starts_with(kind) && std::ranges::any_of(kScenery, [&](std::string_view scenery) {
             return view.substr(kind.size()).starts_with(scenery);
           });
  });
}

// Whether a material is part of a building or a road. Their numbers tell them apart from the scenery.
bool IsHavenBuilt(unity::Material* material)
{
  constexpr std::string_view kBuilt = "mat_pb_";
  const auto                 name   = AsciiStrToLower(material->Name());
  // The masks cut the building's site out of the ground, and may reach further than the building.
  return name.starts_with(kBuilt) && name.size() > kBuilt.size() && name[kBuilt.size()] >= '0'
         && name[kBuilt.size()] <= '9' && !name.contains("_mask");
}

HavenFootprint HavenFootprintOf(unity::Renderer* renderer)
{
  const auto [center, extents] = renderer->bounds();
  return {center.x, center.z, extents.x, extents.z};
}

// Hides the scenery that a road or a building stands on, and shows it again once that is gone.
void HideBuiltOverHavenScenery(unity::GameObject* root)
{
  struct Piece {
    unity::Renderer*  renderer;
    unity::Transform* transform;
  };
  std::vector<Piece>                         pieces;
  std::vector<HavenFootprint>                built;
  std::unordered_map<unity::Material*, bool> known; // many renderers share a material
  // What belongs to a piece, such as the glow of its crystals, comes right after it.
  std::vector<std::pair<unity::Renderer*, size_t>> parts;
  for (auto* renderer : il2cpp::Items(root->GetComponentsInChildren<unity::Renderer>(true))) {
    auto* object    = renderer ? renderer->gameObject() : nullptr;
    auto* transform = object ? object->transform() : nullptr;
    if (!transform)
      continue;
    if (IsHavenScenery(object)) {
      pieces.push_back({renderer, transform});
      parts.emplace_back(renderer, pieces.size() - 1);
      continue;
    }
    if (!pieces.empty() && transform->IsChildOf(pieces.back().transform)) {
      parts.emplace_back(renderer, pieces.size() - 1);
      continue;
    }
    for (auto* material : il2cpp::Items(renderer->sharedMaterials())) {
      if (!material)
        continue;
      const auto [seen, first] = known.try_emplace(material, false);
      if (first)
        seen->second = IsHavenRoad(material) || IsHavenBuilt(material);
      if (seen->second && renderer->enabled() && object->activeInHierarchy()) {
        built.push_back(HavenFootprintOf(renderer));
        break;
      }
    }
  }

  std::vector<bool> covered;
  for (const auto& piece : pieces)
    covered.push_back(!built.empty() && HavenBuiltOver(built, HavenFootprintOf(piece.renderer)));

  std::unordered_set<Il2CppObject*> hidden;
  for (const auto& handle : haven_covered_scenery)
    if (auto* renderer = handle.Get(); unity::Alive(renderer))
      hidden.insert(renderer);
  haven_covered_scenery.clear();
  size_t newly_hidden = 0;
  for (const auto& [renderer, piece] : parts) {
    // One that the game itself has turned off stays its business.
    const bool ours = hidden.contains(renderer);
    if (covered[piece]) {
      if (renderer->enabled()) {
        renderer->SetEnabled(false);
        newly_hidden += ours ? 0 : 1;
      } else if (!ours) {
        continue;
      }
      haven_covered_scenery.push_back(il2cpp::GcHandle::Weak(renderer));
    } else if (ours) {
      renderer->SetEnabled(true);
    }
  }
  static bool reported = false;
  if (newly_hidden && !std::exchange(reported, true))
    spdlog::info("[HavenRoads] hid {} objects under {} parts of roads and buildings", newly_hidden, built.size());
}

void HavenRoadsFrame()
{
  static bool inside = false;
  if (Hub::CurrentSection() != SectionID::Starbase_Planetary) {
    inside = false;
    return;
  }
  // Often enough to follow the player who is building. The scenery is many objects, too many for every frame.
  static Throttle throttle(std::chrono::seconds(1));
  if (!throttle.Due() && inside)
    return;
  if (auto* root = PlanetaryStarbaseManager::Visuals()) {
    HideBuiltOverHavenScenery(root);
    inside = true;
  }
}

// --- Help history ---

void PlanetaryHelpHistoryContext_ApplyRecords_Hook(auto original, PlanetaryHelpHistoryContext* _this,
                                                   il2cpp::List<Il2CppObject*>* records)
{
  if (records && Config::Get().ui.reverse_haven_history) {
    // Swap through the managed setter so reference writes keep their GC barriers.
    for (int32_t i = 0, j = records->Count() - 1; i < j; ++i, --j) {
      auto* first = (*records)[i];
      auto* last  = (*records)[j];
      records->Set(i, last);
      records->Set(j, first);
    }
  }
  original(_this, records);
}

// --- Building name ---

// The action arc while it shows a selected building's actions, not Confirm and Cancel for one being placed. Weak:
// Unity owns the widget.
auto& haven_actions_widget = *new il2cpp::GcHandle;
// The selected building's level badge, and the building it was found for. Weak: Unity pools the badges.
auto&   haven_level_badge          = *new il2cpp::GcHandle;
int64_t haven_level_badge_building = 0;
// The label added to the action arc. Unity destroys it with the arc; it is then built again. Never destroyed here:
// freeing a GC handle in a static destructor can run after the runtime has shut down.
auto& haven_name_label = *new il2cpp::GcHandle;
// The building the label names, or 0 while it is hidden.
int64_t haven_named_building = 0;
// The localized name's identifier, such as "x_name_{0}", and category, read once from Haven's locale settings.
std::string haven_name_identifier, haven_name_category;
// Which text of the arc the label's font was taken from, and where its backing came from, for the log.
std::string_view haven_name_font_source;
std::string      haven_name_backing_source;

// The building's name as Haven's screens show it, in the player's language, or its spec's English name when that
// cannot be built.
std::string HavenBuildingName(PlanetaryBaseBuildingData* building)
{
  if (haven_name_identifier.empty())
    for (auto* settings : il2cpp::Items(unity::FindObjectsOfTypeAll<PlanetaryBaseLocaleSettings>()))
      if (auto* name = settings ? settings->PlanetaryBaseModuleNameContext() : nullptr) {
        haven_name_identifier = name->Identifier();
        haven_name_category   = name->Category();
        break;
      }
  auto*      spec     = building->Spec();
  const auto fallback = spec ? spec->BuildingName() : std::string();
  if (const auto slot = haven_name_identifier.find("{0}"); slot != std::string::npos) {
    // The template is filled with the building's spec id, or with its internal name.
    const auto                                  spec_id      = building->SpecId();
    const std::pair<Il2CppObject*, std::string> candidates[] = {
        {il2cpp::Box(spec_id), std::to_string(spec_id)},
        {fallback.empty() ? nullptr : reinterpret_cast<Il2CppObject*>(il2cpp::NewString(fallback)), fallback}};
    for (const auto& [parameter, text] : candidates) {
      if (!parameter)
        continue;
      auto name = LocaleUtilities::Localize(haven_name_identifier, haven_name_category, parameter);
      // An unknown identifier localizes to itself.
      auto key = haven_name_identifier;
      key.replace(slot, 3, text);
      if (!name.empty() && name != key) {
        static bool shown = false;
        if (!std::exchange(shown, true))
          spdlog::info("[HavenBuildingName] showing \"{}\" from \"{}\" in \"{}\" with {}, font from {}, {}", name,
                       haven_name_identifier, haven_name_category, text, haven_name_font_source,
                       haven_name_backing_source);
        return name;
      }
    }
  }
  static bool reported = false;
  if (!std::exchange(reported, true))
    spdlog::info("[HavenBuildingName] could not localize names from \"{}\" in \"{}\"; showing internal names",
                 haven_name_identifier, haven_name_category);
  return fallback;
}

unity::Transform* HavenTransformOf(il2cpp::Object* component)
{
  auto* as_component = component ? component->As<unity::Component>() : nullptr;
  return as_component ? as_component->transform() : nullptr;
}

unity::TMP_Text* HavenNameLabel()
{
  auto* label = haven_name_label.Get<unity::TMP_Text>();
  return unity::Alive(label) ? label : nullptr;
}

void HideHavenBuildingName()
{
  auto* label  = HavenNameLabel();
  auto* object = label ? label->ParentObject() : nullptr;
  if (object && object->activeSelf())
    object->SetActive(false);
  haven_named_building = 0;
}

// The first text with a font under a part of the arc, inactive ones included.
unity::TMP_Text* HavenTextWithFont(unity::GameObject* object)
{
  for (auto* text : il2cpp::Items(object ? object->GetComponentsInChildren<unity::TMP_Text>(true) : nullptr))
    if (text && text->font())
      return text;
  return nullptr;
}

// The text whose look the name copies: the Details button's own text, else any text under the arc's buttons or the
// arc itself. Sets the source for the log, and `owner` to the button or arc the text was found under.
unity::TMP_Text* HavenNameStyle(PlanetaryActionsWidget* widget, unity::RectTransform* menu, unity::Transform*& owner)
{
  auto* detail = widget->buttonDetail();
  auto* source = detail ? detail->mainText() : nullptr;
  auto* target = unity::Alive(source) ? source->Target() : nullptr;
  auto* style  = target ? target->As<unity::TMP_Text>() : nullptr;
  if (style && style->font()) {
    haven_name_font_source = "Details text";
    owner                  = HavenTransformOf(detail);
    return style;
  }
  const std::pair<GenericButtonWidget*, std::string_view> buttons[] = {
      {detail, "Details children"},
      {widget->buttonUpgrade(), "Upgrade children"},
      {widget->buttonRetrieve(), "Retrieve children"},
      {widget->buttonDismantle(), "Dismantle children"},
      {widget->buttonHelpHistory(), "History children"}};
  for (const auto& [button, name] : buttons) {
    auto* transform = HavenTransformOf(button);
    if (auto* text = HavenTextWithFont(transform ? transform->gameObject() : nullptr)) {
      haven_name_font_source = name;
      owner                  = transform;
      return text;
    }
  }
  if (auto* text = HavenTextWithFont(menu->gameObject())) {
    haven_name_font_source = "menu children";
    owner                  = menu;
    return text;
  }
  return nullptr;
}

// The sliced image with a sprite on `object`, such as the rounded pill behind a button's text.
unity::Image* HavenPill(unity::Transform* object)
{
  auto* image  = object ? object->gameObject()->GetComponent<unity::Image>() : nullptr;
  auto* sprite = image ? image->overrideSprite() : nullptr;
  if (image && !sprite)
    sprite = image->sprite();
  return sprite && image->type() == unity::Image::Type::Sliced ? image : nullptr;
}

// The pill behind the text: on the text's parents up to `owner`, or on their siblings. Only sliced images count, so
// a button's icon is never taken for it.
unity::Image* HavenPillBehind(unity::TMP_Text* text, unity::Transform* owner)
{
  for (auto* at = text->transform(); at; at = at == owner ? nullptr : at->parent()) {
    if (auto* pill = HavenPill(at))
      return pill;
    if (at == owner)
      break;
    if (auto* parent = at->parent())
      for (auto* sibling : parent->Children())
        if (auto* pill = sibling != at ? HavenPill(sibling) : nullptr)
          return pill;
  }
  return nullptr;
}

// The backing behind the name: a copy of the pill behind the arc's button text, or a plain dark panel.
void AddHavenNameBacking(unity::GameObject* object, unity::Image* pill)
{
  auto* image = object->AddComponent<unity::Image>();
  if (!image)
    return;
  image->SetRaycastTarget(false);
  auto* sprite = pill ? pill->overrideSprite() : nullptr;
  if (pill && !sprite)
    sprite = pill->sprite();
  if (!sprite || sprite->pixelsPerUnit() <= 0) {
    image->SetColor({0.02f, 0.05f, 0.08f, 0.75f});
    haven_name_backing_source = "plain backing";
    return;
  }
  image->SetColor(pill->color());
  image->SetSprite(sprite);
  image->SetType(unity::Image::Type::Sliced);
  // Sliced borders are drawn at the sprite's pixel density; normalizing it to 100 keeps the corners the same size
  // whatever the artwork's density is.
  image->SetPixelsPerUnitMultiplier(100 / sprite->pixelsPerUnit());
  haven_name_backing_source = fmt::format("pill from {}", haven_name_font_source);
}

// The name, under the arc so it follows the building and the arc's own fading: a backing like the buttons' pills,
// holding text drawn like the arc's button text a size larger. Returns the text. Null while that text is not up yet;
// the next frame tries again.
unity::TMP_Text* CreateHavenNameLabel(PlanetaryActionsWidget* widget, unity::RectTransform* menu)
{
  unity::Transform* owner = nullptr;
  auto*             style = HavenNameStyle(widget, menu, owner);
  auto*             font  = style ? style->font() : nullptr;
  if (!font) {
    static bool reported = false;
    if (!std::exchange(reported, true))
      spdlog::info("[HavenBuildingName] no text with a font under the Details, Upgrade, Retrieve, Dismantle or "
                   "History buttons, or the arc itself; no name shown");
    return nullptr;
  }

  il2cpp::GcHandle panel, part;
  auto*            panel_rect = unity::CreateUiObject("CommunityMod_HavenBuildingName", menu, panel);
  if (!panel_rect)
    return nullptr;
  AddHavenNameBacking(panel.Get<unity::GameObject>(), HavenPillBehind(style, owner));
  auto* rect  = unity::CreateUiObject("Name", panel_rect, part);
  auto* label = rect ? part.Get<unity::GameObject>()->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!label)
    return nullptr;
  // The text fills the backing.
  rect->Place({0, 0}, {1, 1}, {0.5f, 0.5f}, {0, 0}, {0, 0});
  part.Get<unity::GameObject>()->SetActive(true);
  label->SetFont(font);
  // The material carries the outline that keeps the text readable over the map.
  if (auto* material = style->fontSharedMaterial())
    label->SetFontSharedMaterial(material);
  label->SetFontSize(style->fontSize() * 1.25f);
  label->SetColor(style->color());
  label->SetAlignment(unity::TMP_Text::Alignment::Center);
  // One line, running past its box sideways rather than wrapping onto the buttons or being cut.
  label->SetEnableWordWrapping(false);
  label->SetOverflowMode(unity::TMP_Text::Overflow::Overflow);
  label->SetRaycastTarget(false);
  haven_name_label     = il2cpp::GcHandle::Strong(label);
  haven_named_building = 0;
  return label;
}

// --- Level badge ---

// The level badge shown for `building`, or null. Remembered between frames; looked up again when the building changes
// or the pooled badge is bound to another one.
StationFloatyDetailsWidget* HavenLevelBadge(int64_t building)
{
  auto* badge = haven_level_badge_building == building ? haven_level_badge.Get<StationFloatyDetailsWidget>() : nullptr;
  auto* context = unity::Alive(badge) ? badge->Context() : nullptr;
  auto* details = context ? context->As<PlanetaryFloatyDetailsContext>() : nullptr;
  if (details && details->BuildingId() == building && badge->isActiveAndEnabled())
    return badge;

  haven_level_badge.Reset();
  haven_level_badge_building = building;
  for (auto* widget : unity::Instances<StationFloatyDetailsWidget>()) {
    auto* bound     = widget->Context();
    auto* planetary = bound ? bound->As<PlanetaryFloatyDetailsContext>() : nullptr;
    if (planetary && planetary->BuildingId() == building && widget->isActiveAndEnabled()) {
      haven_level_badge = il2cpp::GcHandle::Weak(widget);
      return widget;
    }
  }
  return nullptr;
}

// The badge's rectangle in `menu`'s local space, from its pivot, as {left, bottom, right, top}. The badge and the arc
// can be on different canvases, so those points go through the screen.
std::optional<std::array<float, 4>> HavenBadgeBox(StationFloatyDetailsWidget* badge, unity::RectTransform* menu)
{
  auto* own  = HavenTransformOf(badge);
  auto* rect = own ? own->As<unity::RectTransform>() : nullptr;
  if (!rect)
    return std::nullopt;
  auto bounds = rect->rect();
  // A badge laid out by its children has no size of its own; its level text has.
  if (bounds.width < 1 || bounds.height < 1) {
    auto* label  = badge->levelLabel();
    auto* target = unity::Alive(label) ? label->Target() : nullptr;
    auto* text   = HavenTransformOf(target);
    if (auto* text_rect = text ? text->As<unity::RectTransform>() : nullptr) {
      rect   = text_rect;
      bounds = rect->rect();
    }
  }
  auto*       badge_canvas = unity::RootCanvasOf(rect);
  auto*       menu_canvas  = unity::RootCanvasOf(menu);
  const bool  same_canvas  = badge_canvas == menu_canvas;
  static bool reported     = false;
  if (!std::exchange(reported, true))
    spdlog::info("[HavenBuildingName] found the level badge ({}x{}) {}", bounds.width, bounds.height,
                 same_canvas ? "on the arc's canvas"
                             : fmt::format("on another canvas (mode {}, arc's mode {}); converting through the screen",
                                           badge_canvas ? static_cast<int32_t>(badge_canvas->renderMode()) : -1,
                                           menu_canvas ? static_cast<int32_t>(menu_canvas->renderMode()) : -1));
  auto* badge_camera = unity::CanvasCamera(badge_canvas);
  auto* menu_camera  = unity::CanvasCamera(menu_canvas);

  std::array<float, 4> box{};
  bool                 first = true;
  for (const auto [x, y] :
       {std::pair{bounds.x, bounds.y}, std::pair{bounds.x + bounds.width, bounds.y},
        std::pair{bounds.x, bounds.y + bounds.height}, std::pair{bounds.x + bounds.width, bounds.y + bounds.height}}) {
    const auto     world = rect->TransformPoint({x, y, 0});
    unity::Vector2 at;
    if (same_canvas) {
      const auto local = menu->InverseTransformPoint(world);
      at               = {local.x, local.y};
    } else if (const auto local = unity::RectTransformUtility::ScreenPointToLocalPointInRectangle(
                   menu, unity::RectTransformUtility::WorldToScreenPoint(badge_camera, world), menu_camera)) {
      at = *local;
    } else {
      return std::nullopt;
    }
    box   = first ? std::array{at.x, at.y, at.x, at.y}
                  : std::array{std::min(box[0], at.x), std::min(box[1], at.y), std::max(box[2], at.x),
                               std::max(box[3], at.y)};
    first = false;
  }
  return box;
}

// --- Frame ---

void HavenBuildingNameFrame()
{
  auto* widget =
      Config::Get().ui.show_haven_building_name ? haven_actions_widget.Get<PlanetaryActionsWidget>() : nullptr;
  if (!unity::Alive(widget))
    widget = nullptr;
  auto* building = widget && widget->isShowing() ? widget->cachedBuildingData() : nullptr;
  auto* menu     = building ? widget->transformActionMenu() : nullptr;
  if (!building || !unity::Alive(menu)) {
    HideHavenBuildingName();
    return;
  }

  // The arc opens upward: the name is centred over its buttons, just above the highest one.
  float left = 0, right = 0, top = 0, button_height = 0;
  bool  found = false;
  for (auto* button : {widget->buttonUpgrade(), widget->buttonRetrieve(), widget->buttonDismantle(),
                       widget->buttonDetail(), widget->buttonHelpHistory()}) {
    auto* transform = HavenTransformOf(button);
    auto* object    = transform ? transform->gameObject() : nullptr;
    if (!object || !object->activeInHierarchy())
      continue;
    const auto at = menu->InverseTransformPoint(transform->TransformPoint({0, 0, 0}));
    if (auto* rect = transform->As<unity::RectTransform>())
      button_height = std::max(button_height, rect->rect().height);
    left  = found ? std::min(left, at.x) : at.x;
    right = found ? std::max(right, at.x) : at.x;
    top   = found ? std::max(top, at.y) : at.y;
    found = true;
  }
  if (!found) {
    static bool reported = false;
    if (!std::exchange(reported, true))
      spdlog::info("[HavenBuildingName] no button of the action arc is active; no name shown");
  }
  auto* label = found ? HavenNameLabel() : nullptr;
  if (found && !label)
    label = CreateHavenNameLabel(widget, menu);
  auto* object = label ? label->ParentObject() : nullptr;
  auto* own    = object ? object->transform() : nullptr;
  auto* rect   = own ? own->As<unity::RectTransform>() : nullptr;
  if (!object || !rect) {
    HideHavenBuildingName();
    return;
  }

  if (const auto id = building->BuildingId(); id != haven_named_building) {
    haven_named_building = id;
    const auto name      = HavenBuildingName(building);
    label->SetText(name);
    object->SetActive(!name.empty());
  }

  // The backing is anchored to the middle of the arc's rectangle; the points above are from its pivot. Its pivot is
  // its bottom centre, a small gap above the highest button's top edge, so it grows upward. It fits the name with
  // some padding, on one line.
  const auto font_size = label->fontSize();
  const auto gap       = 0.25f * font_size;
  // A font size of padding each side keeps the text clear of the pill's rounded ends.
  const auto width  = label->preferredWidth() + 2.0f * font_size;
  const auto height = 1.9f * font_size;
  const auto centre = (left + right) / 2;
  auto       bottom = top + button_height / 2 + gap;
  // Above the building's level badge too, where the two would overlap.
  auto* badge = HavenLevelBadge(building->BuildingId());
  if (const auto box = badge ? HavenBadgeBox(badge, menu) : std::nullopt) {
    const auto [badge_left, badge_bottom, badge_right, badge_top] = *box;
    if (badge_left < centre + width / 2 && badge_right > centre - width / 2 && badge_bottom < bottom + height
        && badge_top > bottom)
      bottom = badge_top + gap;
  } else {
    static bool reported = false;
    if (!std::exchange(reported, true))
      spdlog::info("[HavenBuildingName] {}; the name may cover it",
                   badge ? "could not place the level badge on the arc's canvas"
                         : "found no active level badge for the selected building");
  }
  const auto bounds = menu->rect();
  rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.0f}, {width, height},
              {centre - (bounds.x + bounds.width / 2), bottom - (bounds.y + bounds.height / 2)});
}

void PlanetaryActionsWidget_ShowActionMenu_Hook(auto original, PlanetaryActionsWidget* _this,
                                                PlanetaryBaseBuildingData* buildingData, Il2CppObject* moduleVisual,
                                                PlanetaryActionMenuMode menuMode, Il2CppDelegate* OnConfirm,
                                                Il2CppDelegate* OnDenied)
{
  original(_this, buildingData, moduleVisual, menuMode, OnConfirm, OnDenied);
  // While a building is being placed, the arc holds Confirm and Cancel instead.
  haven_actions_widget =
      menuMode == PlanetaryActionMenuMode::Selection ? il2cpp::GcHandle::Weak(_this) : il2cpp::GcHandle();
}

void PlanetaryActionsWidget_HideActionMenu_Hook(auto original, PlanetaryActionsWidget* _this)
{
  original(_this);
  haven_actions_widget.Reset();
}

bool InstallHavenZoom()
{
  il2cpp::HookSet hooks("HavenZoom");
  IL2CPP_STAGE(hooks, BlendFrameProvider::Class::Method<void(unity::Camera*)>("UpdateCameraFrame"),
               BlendFrameProvider_UpdateCameraFrame_Hook);
  return hooks.Commit();
}

bool InstallHavenHistory()
{
  il2cpp::HookSet hooks("HavenHistory");
  IL2CPP_STAGE(hooks, PlanetaryHelpHistoryContext::Class::Method("ApplyRecords", 1),
               PlanetaryHelpHistoryContext_ApplyRecords_Hook);
  return hooks.Commit();
}

bool InstallHavenBuildingName()
{
  il2cpp::HookSet hooks("HavenBuildingName");
  IL2CPP_STAGE(
      hooks,
      PlanetaryActionsWidget::Class::Method<void(PlanetaryBaseBuildingData*, Il2CppObject*, PlanetaryActionMenuMode,
                                                 Il2CppDelegate*, Il2CppDelegate*)>("ShowActionMenu"),
      PlanetaryActionsWidget_ShowActionMenu_Hook);
  IL2CPP_STAGE(hooks, PlanetaryActionsWidget::Class::Method<void()>("HideActionMenu"),
               PlanetaryActionsWidget_HideActionMenu_Hook);
  return hooks.Commit();
}
} // namespace

void PrepareHavenRoads(unity::GameObject* root)
{
  const auto& config = Config::Get();
  if (config.patches.havenzoomhooks && config.graphics.haven_zoom > 0.0f)
    ApplyHavenRoadDepthBias(root);
  HideBuiltOverHavenScenery(root);
}

const Feature kHavenRoads{"HavenRoads", nullptr, nullptr, HavenRoadsFrame};
const Feature kHavenZoom{"HavenZoom", &Config::Patches::havenzoomhooks, InstallHavenZoom};
const Feature kHavenHistory{"HavenHistory", &Config::Patches::havenhistoryhooks, InstallHavenHistory};
const Feature kHavenBuildingName{"HavenBuildingName", &Config::Patches::havenbuildingnamehooks,
                                 InstallHavenBuildingName, HavenBuildingNameFrame};
