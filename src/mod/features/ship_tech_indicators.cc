// [ui] show_ship_tech_indicators and show_ship_tech_indicator_backgrounds on the Swap Ship list.

#include "config.h"
#include "features/features.h"
#include "mod.h"

#include "game/fleet.h"
#include "game/scan.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/core.h>
#include <unity/tracker.h>
#include <unity/ui.h>

#include <array>
#include <ranges>
#include <string_view>

namespace
{
constexpr std::array<std::string_view, 2> kShipTechNames{"CommunityMod_SwapShipFT", "CommunityMod_SwapShipCT"};
il2cpp::GcHandle                          ship_selection;

// --- Equipment ---

std::array<int64_t, 2> ShipTechArt(FleetPlayerData* fleet)
{
  std::array<int64_t, 2> art{};
  // Two ships of the same hull can have different items. Slots belong to the ship instance.
  auto*                      ship    = fleet->Ship();
  auto                       id      = ship ? ship->Id() : 0;
  auto*                      manager = id > 0 ? ForbiddenTechManager::Instance() : nullptr;
  il2cpp::List<EntitySlot*>* slots   = nullptr;
  if (!manager || !manager->TryGetActiveForbiddenTechSlot(id, slots))
    return art;
  for (auto* slot : il2cpp::Items(slots)) {
    if (!slot)
      continue;
    auto kind = slot->SlotSpecId();
    if (kind != EntitySlot::kForbiddenTechSlot && kind != EntitySlot::kChaosTechSlot)
      continue;
    auto item = slot->SlotItemId();
    if (!item.has_value || !item.value)
      continue;
    auto* tech = manager->GetForbiddenTechById(item.value);
    auto* spec = tech ? tech->ForbiddenTechSpec() : nullptr;
    auto* refs = spec ? spec->IdRefs() : nullptr;
    if (refs)
      art[kind == EntitySlot::kChaosTechSlot] = refs->ArtId();
  }
  return art;
}

// --- Tile artwork ---

// Prefer the tech slot's image selector. Swap Ship can also open without a management screen.
ImageSelector* ShipTechSource(ShipTileWidget* tile)
{
  for (auto* owner : unity::Instances<ShipManagementViewController>() | std::views::reverse) {
    for (auto* widget : {owner->forbiddenTechSlot(), owner->chaosTechSlot()}) {
      auto* slot  = widget ? widget->As<ForbiddenTechSlotWidget>() : nullptr;
      auto* token = unity::Alive(slot) ? slot->tokenImage() : nullptr;
      if (unity::Alive(token))
        return token;
    }
  }
  return tile->shipImage();
}

unity::GameObject* CreateShipTech(ShipTileWidget* tile, unity::Transform* parent, std::string_view name)
{
  auto* source   = ShipTechSource(tile);
  auto* original = unity::Alive(source) ? source->gameObject() : nullptr;
  if (!original || original == parent->gameObject())
    return nullptr;
  il2cpp::GcHandle root;
  // Destroy is deferred. A second bind this frame must never find a rejected copy by its final name.
  auto* rect      = unity::CreateUiObject("CommunityMod_PendingTech", parent, root);
  auto* object    = rect ? rect->gameObject() : nullptr;
  auto* layout    = object ? object->AddComponent<unity::LayoutElement>() : nullptr;
  auto* backing   = object ? object->AddComponent<unity::Image>() : nullptr;
  auto* copy      = rect ? unity::Instantiate(original, rect) : nullptr;
  auto* selector  = copy ? copy->GetComponent<ImageSelector>() : nullptr;
  auto* image     = selector ? selector->Target() : nullptr;
  auto* transform = copy ? copy->transform() : nullptr;
  auto* icon      = transform ? transform->As<unity::RectTransform>() : nullptr;
  // A serialized reference outside the cloned subtree would write to the game's own image.
  auto* target = image ? image->transform() : nullptr;
  if (!layout || !backing || !icon || rect->parent() != parent || icon->parent() != rect || !target
      || !target->Call<"IsChildOf", bool>(transform) || !layout->TrySet<"ignoreLayout">(true)
      || !backing->TrySet<"raycastTarget">(false) || !image->TrySet<"raycastTarget">(false)
      || !object->TrySet<"name">(il2cpp::NewString(name))) {
    if (icon && icon->parent() != rect)
      unity::Destroy(copy);
    unity::Destroy(root.Get());
    return nullptr;
  }
  image->SetPreserveAspect(true);
  icon->Place({0, 0}, {1, 1}, {0.5f, 0.5f}, {-8, -8}, {});
  copy->SetActive(true);
  return object;
}

void UpdateShipTech(ShipTileWidget* tile)
{
  auto* component = tile->As<unity::Component>();
  auto* parent    = component ? component->transform() : nullptr;
  if (!parent)
    return;

  auto*      selection = parent->FindInParents<ShipSelectionViewController>();
  auto*      context   = selection ? selection->Context() : nullptr;
  const bool swap_ship = context && context->Is<ShipManagementViewContext>();
  if (swap_ship && ship_selection.Get() != selection)
    ship_selection = il2cpp::GcHandle::Weak(selection);

  // A tile can be outside the list when indicators are switched off. Once we have shown any,
  // clean up on every bind, including tiles returning from the pool while disabled.
  static bool have_icons = false;
  const auto& ui         = Config::Get().ui;
  if (!ui.show_ship_tech_indicators && !have_icons)
    return;

  std::array<unity::GameObject*, 2> corners{};
  for (size_t i = 0; i < corners.size(); ++i) {
    if (auto* child = parent->Find(kShipTechNames[i])) {
      corners[i] = child->gameObject();
      if (corners[i])
        corners[i]->SetActive(false);
    }
  }
  if (!ui.show_ship_tech_indicators || !swap_ship)
    return;
  auto* fleet = tile->Context();
  if (!fleet)
    return;
  const auto art = ShipTechArt(fleet);
  if (art[0] <= 0 && art[1] <= 0)
    return;

  // Selection can change without rebinding the tile. Leave the check mark's footprint free either way.
  auto* tick = parent->Find("OverlayElements/TickItem");
  auto* mark = tick ? tick->As<unity::RectTransform>() : nullptr;
  auto  size = mark ? mark->sizeDelta() : unity::Vector2{};
  if (!(size.x >= 12 && size.x <= 128 && size.y >= 12 && size.y <= 128))
    size = {46, 46};
  for (size_t i = 0; i < art.size(); ++i) {
    if (art[i] <= 0)
      continue;
    auto* object    = corners[i] ? corners[i] : CreateShipTech(tile, parent, kShipTechNames[i]);
    auto* transform = object ? object->transform() : nullptr;
    auto* rect      = transform ? transform->As<unity::RectTransform>() : nullptr;
    auto* backing   = object ? object->GetComponent<unity::Image>() : nullptr;
    auto* icon      = rect && rect->childCount() ? rect->GetChild(0) : nullptr;
    auto* copy      = icon ? icon->gameObject() : nullptr;
    auto* selector  = copy ? copy->GetComponent<ImageSelector>() : nullptr;
    if (tile->Context() != fleet || selection->Context() != context)
      return;
    if (!rect || !backing || !selector || !selector->SetArt(art[i]))
      continue;
    unity::Vector2 anchor{float(i), 1};
    float          x = i == 0 ? 4.f : (tick ? -size.x - 6.f : -4.f);
    rect->Place(anchor, anchor, anchor, size, {x, 1});
    rect->Call<"SetAsLastSibling">();
    backing->SetColor({0.01f, 0.02f, 0.03f, ui.show_ship_tech_indicator_backgrounds ? 0.46f : 0.f});
    have_icons = true;
    object->SetActive(true);
  }
}

// --- Hooks and settings ---

void ShipTileWidget_SetWidgetData_Hook(auto original, ShipTileWidget* _this)
{
  original(_this);
  if (!ModReloading())
    UpdateShipTech(_this);
}

void ShipTechFrame()
{
  static bool shown = true, backgrounds = false;
  const auto& ui = Config::Get().ui;
  if (shown == ui.show_ship_tech_indicators && (!shown || backgrounds == ui.show_ship_tech_indicator_backgrounds))
    return;
  shown       = ui.show_ship_tech_indicators;
  backgrounds = ui.show_ship_tech_indicator_backgrounds;

  // Only a setting change needs to revisit the current selection's already bound tiles.
  auto* owner = ship_selection.Get<ShipSelectionViewController>();
  auto* root  = unity::Alive(owner) ? owner->gameObject() : nullptr;
  for (auto* tile : il2cpp::Items(root ? root->GetComponentsInChildren<ShipTileWidget>(true) : nullptr))
    if (unity::Alive(tile))
      UpdateShipTech(tile);
}

bool InstallShipTechIndicators()
{
  auto bind = ShipTileWidget::Class::Method<void()>("SetWidgetData");
  if (bind && bind.Info()->klass != ShipTileWidget::Class::Raw()) {
    spdlog::warn("[ShipTechIndicators] ShipTileWidget no longer overrides SetWidgetData");
    return false;
  }
  il2cpp::HookSet hooks("ShipTechIndicators");
  IL2CPP_STAGE(hooks, bind, ShipTileWidget_SetWidgetData_Hook);
  return hooks.Commit();
}
} // namespace

const Feature kShipTechIndicators{"ShipTechIndicators", &Config::Patches::shiptechindicatorhooks,
                                  InstallShipTechIndicators, ShipTechFrame, [] { ship_selection.Reset(); }};
