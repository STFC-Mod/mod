// [ui] show_raid_preview: what one raid with the player's Amalgam or Reaver would take, in place of the chest on a
// station's pre-scan rewards panel. The station's cargo becomes a narrow list to make room.

#include "features/raid_preview.h"
#include "config.h"
#include "features/features.h"
#include "mod.h"
#include "translations.h"

#include "game/fleet.h"
#include "game/officers.h"
#include "game/viewers.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/core.h>
#include <unity/ui.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
// --- Game data ---

constexpr int64_t kAmalgamHull = 1492898704;
constexpr int64_t kReaverHull  = 1227320105;

// The abilities that take a share of a station's cargo, by ship level.
constexpr int64_t kAmalgamAbility = 1492898704;
constexpr int64_t kReaverAbility  = 390670439;

// What multiplies the abilities: tech equipped on the ship, and the player's own buffs.
constexpr int64_t                kCargoTransporterBuff = 3403048050;
constexpr int64_t                kTranslocatorBuff     = 276263335;
constexpr std::array<int64_t, 5> kAmalgamUserBuffs{
    3132957227,                         // the No Stone Unturned research
    788973117,                          // the Assimilated Amalgam skin
    2274033434, 1108098126, 3949412156, // consumables
};

// The officer that multiplies the Amalgam's ability, by rank.
constexpr int64_t kBetor     = 1577339063;
constexpr int64_t kBetorBuff = 2971941649;

// The officers that shift what the Reaver takes, by rank.
constexpr int64_t kToryn      = 1578897011;
constexpr int64_t kTorynBuff  = 753216972;
constexpr int64_t kHarper     = 1384069720;
constexpr int64_t kHarperBuff = 2661072867;

// Parsteel, tritanium and dilithium, then their sigma versions.
constexpr std::array<std::array<int64_t, 3>, 2> kRaidResources{{
    {2325683920, 743985951, 2614028847},
    {4275314946, 1734940706, 733419347},
}};

struct RaidPreviewServices {
  ForbiddenTechManager* tech     = nullptr;
  FleetService*         fleets   = nullptr;
  SpecService*          specs    = nullptr;
  BuffService*          buffs    = nullptr;
  OfficerService*       officers = nullptr;
};

std::optional<RaidPreviewServices> FindRaidPreviewServices()
{
  RaidPreviewServices found;
  found.tech     = ForbiddenTechManager::Instance();
  found.fleets   = found.tech ? found.tech->FleetService() : nullptr;
  found.specs    = found.fleets ? found.fleets->SpecService() : nullptr;
  found.buffs    = found.fleets ? found.fleets->BuffService() : nullptr;
  auto* officers = OfficerManager::Instance();
  found.officers = officers ? officers->OfficerService() : nullptr;
  if (!found.specs || !found.buffs || !found.officers)
    return std::nullopt;
  return found;
}

// Logs a missing value once; the ship or officer it belongs to is left out.
void RaidPreviewMissing(std::string_view what, int64_t id)
{
  static std::set<int64_t> logged;
  if (logged.insert(id).second)
    spdlog::warn("[RaidPreview] no value for {} {}; leaving it out", what, id);
}

// A buff's value at a rank, from 1. A rank past the last keeps the last value.
std::optional<double> RaidBuffValue(SpecService* specs, int64_t buff_id, int32_t rank)
{
  auto* spec = rank > 0 ? specs->GetBuffSpec(buff_id) : nullptr;
  if (!spec)
    return std::nullopt;
  if (auto* values = spec->RankedBuffValues(); values && values->Count() > 0)
    return il2cpp::At(values, std::min(rank, values->Count()) - 1);
  if (auto* values = spec->RankedValues(); values && values->Count() > 0)
    return il2cpp::At(values, std::min(rank, values->Count()) - 1);
  return std::nullopt;
}

// The value of a buff from the tech equipped on this ship; 0 without the tech. Each tier restates the buffs.
double RaidTechBonus(ForbiddenTechManager* manager, int64_t ship_id, int64_t buff_id)
{
  double bonus = 0;
  for (auto* slot : il2cpp::Items(manager->ActiveShipTechSlots(ship_id))) {
    auto* tech = manager->EquippedTech(slot);
    if (!tech)
      continue;
    auto tiers = il2cpp::Items(tech->BuffsByTier());
    for (auto* tier : tiers.first(std::min(tiers.size(), static_cast<size_t>(std::max(tech->Tier(), 0)))))
      for (auto* buff : il2cpp::Items(tier))
        if (buff && buff->Id() == buff_id)
          bonus = std::max(bonus, buff->Value());
  }
  return bonus;
}

// The Amalgam's cargo hold with research, buffs and its crew, which only its fleet knows. A ship without one counts the
// hold of its components. The Reaver's hold takes no cargo bonuses.
double RaidHold(const RaidPreviewServices& services, ShipModel* ship, int64_t hull)
{
  const double base = services.specs->GetCargoMax(ship);
  if (hull == kReaverHull)
    return base;
  auto* fleet = ship->Fleet();
  auto* hold  = fleet ? fleet->CargoHoldData() : nullptr;
  auto* cargo = hold ? hold->CurrentCargo() : nullptr;
  return cargo ? std::max(base, cargo->MaxValue()) : base;
}

// The player's ship of this hull that takes the largest share; empty when none is built.
std::optional<RaidShip> BestRaidShip(const RaidPreviewServices& services, int64_t hull, int64_t ability,
                                     int64_t tech_buff, std::span<const int64_t> user_buffs)
{
  double user_bonus = 0;
  for (const auto id : user_buffs)
    if (auto* buff = services.buffs->ActiveUserBuff(id); buff && !buff->HasExpired())
      user_bonus += buff->Value();
  std::optional<RaidShip> best;
  for (auto* ship : il2cpp::Items(services.fleets->GetPlayerShipsByHullId(hull))) {
    if (!ship || ship->Level() < 1)
      continue;
    const auto share = RaidBuffValue(services.specs, ability, ship->Level());
    if (!share || *share <= 0) {
      RaidPreviewMissing("ship ability", ability);
      continue;
    }
    const RaidShip candidate{.ability = *share,
                             .bonus   = user_bonus + RaidTechBonus(services.tech, ship->ID(), tech_buff),
                             .hold    = RaidHold(services, ship, hull)};
    if (!best || candidate.Share() > best->Share()
        || (candidate.Share() == best->Share() && candidate.hold > best->hold))
      best = candidate;
  }
  return best;
}

// What an officer adds at the player's rank; empty when the player does not have the officer.
std::optional<double> RaidOfficerValue(const RaidPreviewServices& services, int64_t officer_id, int64_t buff_id)
{
  auto* officer = services.officers->GetOfficerById(officer_id);
  // The game can also hand out officers the player has not unlocked; those have no level.
  if (!officer || officer->IsLocked() || officer->Level() < 1)
    return std::nullopt;
  // CurrentRank counts from 0.
  const auto value = RaidBuffValue(services.specs, buff_id, officer->CurrentRank() + 1);
  if (!value)
    RaidPreviewMissing("officer ability", buff_id);
  return value;
}

// What the panel lists as the station's cargo.
std::array<RaidAmounts, 2> StationRaidCargo(BattleTargetData* target)
{
  std::array<RaidAmounts, 2> cargo{};
  for (auto* resource : il2cpp::Items(target->Rewards())) {
    if (!resource)
      continue;
    const auto id = resource->ID();
    for (size_t kind = 0; kind < cargo.size(); ++kind)
      if (const auto found = std::ranges::find(kRaidResources[kind], id); found != kRaidResources[kind].end())
        cargo[kind][static_cast<size_t>(found - kRaidResources[kind].begin())] +=
            static_cast<double>(resource->Amount());
  }
  return cargo;
}

// --- Rows ---

struct RaidRow {
  std::string                label;
  std::optional<RaidAmounts> loot;     // empty for a heading, which shows the icons of `kind`
  size_t                     kind = 0; // the index in kRaidResources
};

// The rows for the ships and officers the player owns.
std::vector<RaidRow> RaidPreviewRows(const RaidPreviewServices& services, BattleTargetData* target)
{
  std::vector<RaidRow> rows;
  const auto           cargo = StationRaidCargo(target);
  if (auto ship = BestRaidShip(services, kAmalgamHull, kAmalgamAbility, kCargoTransporterBuff, kAmalgamUserBuffs)) {
    rows.push_back({.kind = 0});
    rows.push_back({.label = std::string(Translate("Amalgam")), .loot = RaidLoot(*ship, cargo[0], kAmalgamRatio)});
    if (const auto betor = RaidOfficerValue(services, kBetor, kBetorBuff)) {
      ship->bonus += *betor;
      rows.push_back({.label = std::string(Translate("+ B'Etor")), .loot = RaidLoot(*ship, cargo[0], kAmalgamRatio)});
    }
  }
  if (const auto ship = BestRaidShip(services, kReaverHull, kReaverAbility, kTranslocatorBuff, {})) {
    rows.push_back({.kind = 1});
    const auto add = [&](std::string_view label, double tritanium, double dilithium) {
      rows.push_back({.label = std::string(Translate(label)),
                      .loot  = ReaverLoot(*ship, cargo[1],
                                          {kReaverRatio[0], kReaverRatio[1] + tritanium, kReaverRatio[2] + dilithium}),
                      .kind  = 1});
    };
    const auto harper = RaidOfficerValue(services, kHarper, kHarperBuff);
    const auto toryn  = RaidOfficerValue(services, kToryn, kTorynBuff);
    add("Reaver", 0, 0);
    if (harper)
      add("+ Harper", 0, *harper);
    if (toryn)
      add("+ Toryn", *toryn, 0);
    if (harper && toryn)
      add("+ Both", *toryn, *harper);
  }
  return rows;
}

// --- Table ---

constexpr std::string_view kRaidTableName = "CommunityMod_RaidPreview";
constexpr size_t           kRaidTableRows = 8;
constexpr size_t           kRaidColumns   = 3;
// Each row has its label, an icon per resource, an amount per resource and the total, in this order. A heading shows
// its icons, the other rows their amounts.
constexpr size_t kRaidRowParts = 2 + 2 * kRaidColumns;

// The cargo grid narrows to a list, and the table takes the room it and the chest leave.
constexpr float kRaidCargoShrink  = 187;
constexpr float kRaidWarningShift = 43;
constexpr float kRaidTableWidth   = 431;
constexpr float kRaidTableHeight  = 288;
constexpr float kRaidLabelWidth   = 96;
constexpr float kRaidPadding      = 10;
constexpr float kRaidIconSize     = 26;

// The header, like the cargo section's: two pieces of its frame, then the title. They come before the rows.
constexpr int32_t kRaidHeaderParts  = 3;
constexpr float   kRaidHeaderHeight = 40;
constexpr float   kRaidTitleScale   = 0.8f;
constexpr float   kRaidTablePadding = 7;

constexpr float kRaidFontSize  = 17;
constexpr float kRaidRowHeight = 28;
constexpr float kRaidGroupGap  = 10; // above the Reaver's rows, when the Amalgam's come first

// The cargo list, below the section's title.
constexpr std::string_view kRaidCargoName     = "CommunityMod_RaidCargo";
constexpr size_t           kRaidCargoRows     = 12;
constexpr float            kRaidCargoHeight   = 247;
constexpr float            kRaidCargoWidth    = 180;
constexpr float            kRaidCargoIconSize = 26;

constexpr unity::Color kRaidTableColor  = {0.02f, 0.05f, 0.08f, 0.55f};
constexpr unity::Color kRaidLabelColor  = {0.65f, 0.80f, 0.90f, 1.0f};
constexpr unity::Color kRaidAmountColor = {1.0f, 1.0f, 1.0f, 1.0f};

// The icon of a resource in this panel, to copy. The faction rewards keep theirs when the station has no cargo.
unity::GameObject* RaidIconSource(PreScanRewardsViewController* panel)
{
  auto* transform = panel->transform();
  for (std::string_view path : {"RewardSection/CargoSection", "FactionRepContainer"}) {
    auto* section = transform ? transform->Find(path) : nullptr;
    auto* object  = section ? section->gameObject() : nullptr;
    for (auto* widget : il2cpp::Items(object ? object->GetComponentsInChildren<ResourceWidget>(true) : nullptr)) {
      auto* icon = unity::Alive(widget) ? widget->iconImageLocalizer() : nullptr;
      if (unity::Alive(icon))
        return icon->gameObject();
    }
  }
  return nullptr;
}

bool AddRaidText(unity::Transform* parent, unity::TMP_Text* like, bool label)
{
  il2cpp::GcHandle root;
  auto*            rect   = unity::CreateUiObject(label ? "Label" : "Amount", parent, root);
  auto*            object = rect ? rect->gameObject() : nullptr;
  auto*            text   = object ? object->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!text)
    return false;
  text->SetFont(like->font());
  text->SetFontSharedMaterial(like->fontSharedMaterial());
  text->SetRichText(false);
  text->SetRaycastTarget(false);
  text->SetEnableWordWrapping(false);
  // Without a size of its own, the text takes TextMeshPro's defaults for this and more when it first shows.
  text->SetFontSize(kRaidFontSize);
  text->SetEnableAutoSizing(false);
  text->SetOverflowMode(label ? unity::TMP_Text::Overflow::Ellipsis : unity::TMP_Text::Overflow::Overflow);
  text->SetAlignment(label ? unity::TMP_Text::Alignment::Left : unity::TMP_Text::Alignment::Right);
  text->SetColor(label ? kRaidLabelColor : kRaidAmountColor);
  return true;
}

bool AddRaidIcon(unity::Transform* parent, unity::GameObject* source)
{
  auto* copy     = unity::Instantiate(source, parent);
  auto* selector = copy ? copy->GetComponent<ImageSelector>() : nullptr;
  auto* image    = selector ? selector->Target() : nullptr;
  // A target outside the copy would change the game's own icon.
  if (!image || !copy->transform() || !image->transform() || !image->transform()->IsChildOf(copy->transform()))
    return false;
  image->SetRaycastTarget(false);
  image->SetPreserveAspect(true);
  return true;
}

// An inactive panel of rows, each with these parts in order: an icon where true, otherwise a text. The first text of a
// table row is its label. Null when a part could not be made.
unity::RectTransform* CreateRaidRows(PreScanRewardsViewController* panel, unity::Transform* parent,
                                     std::string_view name, size_t rows, std::span<const bool> icons, bool labelled)
{
  auto* own    = panel->gameObject();
  auto* like   = own ? own->GetComponentInChildren<unity::TMP_Text>() : nullptr;
  auto* source = RaidIconSource(panel);
  if (!like || !source)
    return nullptr;
  il2cpp::GcHandle root;
  // Destroy is deferred, so a rejected panel must never carry the final name.
  auto* rect    = unity::CreateUiObject("CommunityMod_PendingRaidPreview", parent, root);
  auto* object  = rect ? rect->gameObject() : nullptr;
  auto* backing = object ? object->AddComponent<unity::Image>() : nullptr;
  bool  whole   = backing != nullptr;
  for (size_t i = 0; whole && i < rows * icons.size(); ++i) {
    const auto part = i % icons.size();
    whole           = icons[part] ? AddRaidIcon(rect, source) : AddRaidText(rect, like, labelled && part == 0);
  }
  if (!whole || rect->childCount() != static_cast<int32_t>(rows * icons.size())) {
    unity::Destroy(root.Get());
    return nullptr;
  }
  // It takes clicks itself, so none reach what it covers.
  backing->SetColor(kRaidTableColor);
  object->Set<"name">(il2cpp::NewString(name));
  return rect;
}

// Puts copies of the cargo section's frame and a title in its style behind the table's rows.
bool AddRaidHeader(unity::RectTransform* table, unity::Transform* cargo)
{
  auto* title  = cargo->Find("CargoText");
  auto* object = title ? title->gameObject() : nullptr;
  auto* like   = object ? object->GetComponent<unity::TMP_Text>() : nullptr;
  if (!like || !AddRaidText(table, like, false))
    return false;
  auto* child = table->GetChild(table->childCount() - 1);
  auto* rect  = child ? child->As<unity::RectTransform>() : nullptr;
  auto* own   = rect ? rect->gameObject() : nullptr;
  auto* text  = own ? own->GetComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!text)
    return false;
  text->SetFontSize(like->fontSize());
  text->SetColor(like->color());
  text->SetAlignment(unity::TMP_Text::Alignment::Center);
  rect->Place({0.5f, 1}, {0.5f, 1}, {0.5f, 1}, {kRaidTableWidth, kRaidHeaderHeight}, {0, 0});
  rect->SetLocalScale({kRaidTitleScale, kRaidTitleScale, 1});
  rect->SetAsFirstSibling();
  own->SetActive(true);
  // They keep their anchors, which stretch them over the table's width.
  for (std::string_view name : {"Footer", "Headder"}) {
    auto* piece  = cargo->Find(name);
    auto* source = piece ? piece->gameObject() : nullptr;
    auto* copy   = source ? unity::Instantiate(source, table) : nullptr;
    if (!copy || !copy->transform())
      return false;
    copy->transform()->SetAsFirstSibling();
  }
  return true;
}

struct RaidPanelParts {
  unity::RectTransform* table = nullptr;
  unity::RectTransform* cargo = nullptr;
};

RaidPanelParts FindRaidParts(unity::Transform* panel)
{
  auto* table = panel->Find("RewardSection/CommunityMod_RaidPreview");
  auto* cargo = panel->Find("RewardSection/CargoSection/CommunityMod_RaidCargo");
  return {.table = table ? table->As<unity::RectTransform>() : nullptr,
          .cargo = cargo ? cargo->As<unity::RectTransform>() : nullptr};
}

void CreateRaidParts(PreScanRewardsViewController* panel, RaidPanelParts& parts)
{
  auto* transform = panel->transform();
  auto* section   = transform->Find("RewardSection");
  auto* grid      = transform->Find("RewardSection/CargoSection");
  if (!section || !grid)
    return;
  if (!parts.table) {
    constexpr std::array<bool, kRaidRowParts> kParts{false, true, true, true, false, false, false, false};
    parts.table = CreateRaidRows(panel, section, kRaidTableName, kRaidTableRows, kParts, true);
    if (parts.table && !AddRaidHeader(parts.table, grid)) {
      parts.table->gameObject()->Set<"name">(il2cpp::NewString("CommunityMod_PendingRaidPreview"));
      unity::Destroy(parts.table->gameObject());
      parts.table = nullptr;
    }
    // On the right, in line with the cargo on the left.
    if (parts.table)
      parts.table->Place({1, 0.5f}, {1, 0.5f}, {1, 0.5f}, {kRaidTableWidth, kRaidTableHeight}, {-6, 7});
  }
  if (!parts.cargo) {
    constexpr std::array kParts{true, false};
    parts.cargo = CreateRaidRows(panel, grid, kRaidCargoName, kRaidCargoRows, kParts, false);
    if (parts.cargo)
      parts.cargo->Place({0, 0}, {0, 0}, {0, 0}, {kRaidCargoWidth, kRaidCargoHeight}, {0, 0});
  }
}

void PlaceRaidPart(unity::RectTransform* part, float left, float top, unity::Vector2 size)
{ part->Place({0, 1}, {0, 1}, {0, 1}, size, {left, -top}); }

bool ShowRaidIcon(unity::RectTransform* rect, ResourceSpec* spec, float left, float top, float size)
{
  auto* object   = rect->gameObject();
  auto* refs     = spec ? spec->idRefs() : nullptr;
  auto* selector = object ? object->GetComponent<ImageSelector>() : nullptr;
  auto* image    = selector ? selector->Target() : nullptr;
  if (!refs || !image || !selector->SetArt(refs->ArtId()))
    return false;
  PlaceRaidPart(rect, left, top, {size, size});
  image->SetColor({1, 1, 1, 1});
  return true;
}

bool ShowRaidText(unity::Transform* part, std::string_view value, std::optional<unity::Color> color = {})
{
  auto* object = part->gameObject();
  auto* text   = object ? object->GetComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!text)
    return false;
  if (color)
    text->SetColor(*color);
  text->SetText(value);
  return true;
}

// Calls `fill(rect, row, part)` for each part after the first `skip` children, and shows it when that returns true.
template <typename Fill> void FillRaidRows(unity::RectTransform* rows, int32_t skip, size_t parts, Fill fill)
{
  size_t i = 0;
  for (auto* child : rows->Children() | std::views::drop(skip)) {
    auto* rect   = child ? child->As<unity::RectTransform>() : nullptr;
    auto* object = rect ? rect->gameObject() : nullptr;
    if (object)
      object->SetActive(fill(rect, i / parts, i % parts));
    ++i;
  }
}

void FillRaidTable(SpecService* specs, unity::RectTransform* table, const std::vector<RaidRow>& rows)
{
  if (auto* title = table->GetChild(kRaidHeaderParts - 1))
    ShowRaidText(title, Translate("Next Hit"));
  constexpr float height = kRaidRowHeight;
  const float     width  = (kRaidTableWidth - kRaidLabelWidth - 2 * kRaidPadding) / (kRaidColumns + 1);
  FillRaidRows(table, kRaidHeaderParts, kRaidRowParts, [&](unity::RectTransform* rect, size_t row, size_t part) {
    if (row >= rows.size())
      return false;
    const auto& data = rows[row];
    const float top  = kRaidHeaderHeight + kRaidTablePadding + height * static_cast<float>(row)
                       + (data.kind == 1 && rows.front().kind == 0 ? kRaidGroupGap : 0);
    if (part == 0) {
      PlaceRaidPart(rect, kRaidPadding, top, {kRaidLabelWidth, height});
      return ShowRaidText(rect, data.label, kRaidLabelColor);
    }
    if (part == kRaidRowParts - 1) {
      PlaceRaidPart(rect, kRaidPadding + kRaidLabelWidth + width * kRaidColumns, top, {width, height});
      if (data.loot)
        return ShowRaidText(rect, RaidAmountText(RaidSum(*data.loot)), kRaidAmountColor);
      // The headings name the column.
      return ShowRaidText(rect, Translate("Total"), kRaidLabelColor);
    }
    const bool icon = part <= kRaidColumns;
    if (icon == data.loot.has_value())
      return false;
    const auto  column = (part - 1) % kRaidColumns;
    const float left   = kRaidPadding + kRaidLabelWidth + width * static_cast<float>(column);
    if (icon) {
      const float size = std::min(kRaidIconSize, height);
      return ShowRaidIcon(rect, specs->GetResourceSpec(kRaidResources[data.kind][column]), left + width - size,
                          top + (height - size) / 2, size);
    }
    PlaceRaidPart(rect, left, top, {width, height});
    return ShowRaidText(rect, RaidAmountText((*data.loot)[column]), kRaidAmountColor);
  });
}

void FillRaidCargo(unity::RectTransform* list, BattleTargetData* target)
{
  std::vector<ResourceData*> cargo;
  for (auto* resource : il2cpp::Items(target->Rewards()))
    if (resource)
      cargo.push_back(resource);
  const auto  shown  = std::clamp<size_t>(cargo.size(), 1, kRaidCargoRows);
  const float height = std::min((kRaidCargoHeight - 2 * kRaidPadding) / static_cast<float>(shown), 36.0f);
  const float size   = std::min(kRaidCargoIconSize, height);
  FillRaidRows(list, 0, 2, [&](unity::RectTransform* rect, size_t row, size_t part) {
    if (row >= std::min(cargo.size(), kRaidCargoRows))
      return false;
    const float top = kRaidPadding + height * static_cast<float>(row);
    // The last row counts what does not fit.
    const bool more = row + 1 == kRaidCargoRows && cargo.size() > kRaidCargoRows;
    if (part == 0)
      return !more && ShowRaidIcon(rect, cargo[row]->Spec(), kRaidPadding, top + (height - size) / 2, size);
    const float left = 2 * kRaidPadding + kRaidCargoIconSize;
    PlaceRaidPart(rect, left, top, {kRaidCargoWidth - left - kRaidPadding, height});
    return ShowRaidText(rect,
                        more ? "+" + std::to_string(cargo.size() - row)
                             : RaidAmountText(static_cast<double>(cargo[row]->Amount())),
                        kRaidAmountColor);
  });
}

// --- Panel ---

void FadeRaidPart(unity::Transform* transform, float alpha)
{
  auto* object = transform ? transform->gameObject() : nullptr;
  auto* group  = object ? object->GetComponent<unity::CanvasGroup>() : nullptr;
  if (object && !unity::Alive(group))
    group = object->AddComponent<unity::CanvasGroup>();
  if (group)
    group->SetAlpha(alpha);
}

// Swaps the chest and the cargo grid for the mod's parts, or back. The table being active is the only record that the
// panel is changed, so nothing is kept for a panel the game destroys.
void ShowRaidParts(unity::Transform* panel, const RaidPanelParts& parts, bool show)
{
  auto* table = parts.table->gameObject();
  auto* cargo = parts.cargo->gameObject();
  if (!table || !cargo || table->activeSelf() == show)
    return;
  // Faded, not deactivated: the panel's animator switches the chests on and off.
  for (std::string_view path :
       {"RewardSection/ChestSection", "RewardSection/ChestSectionMta", "RewardSection/CargoSection/ScrollArea"})
    FadeRaidPart(panel->Find(path), show ? 0.0f : 1.0f);
  // The section, and those of its parts that have a width of their own.
  for (std::string_view path :
       {"RewardSection/CargoSection", "RewardSection/CargoSection/CargoText",
        "RewardSection/CargoSection/NoCargoAvailable", "RewardSection/CargoSection/MTABattleInProgress"}) {
    auto* transform = panel->Find(path);
    auto* rect      = transform ? transform->As<unity::RectTransform>() : nullptr;
    if (!rect)
      continue;
    auto size = rect->sizeDelta();
    size.x += show ? -kRaidCargoShrink : kRaidCargoShrink;
    rect->SetSizeDelta(size);
  }
  // The title makes room for the warning icon beside it, which would otherwise sit under the table.
  if (auto* title = panel->Find("RewardSection/CargoSection/CargoText"))
    title->SetLocalScale(show ? unity::Vector3{kRaidTitleScale, kRaidTitleScale, 1} : unity::Vector3{1, 1, 1});
  auto* icon = panel->Find("RewardSection/CargoSection/WarningIcon");
  if (auto* rect = icon ? icon->As<unity::RectTransform>() : nullptr) {
    auto position = rect->anchoredPosition();
    position.x += show ? -kRaidWarningShift : kRaidWarningShift;
    rect->SetAnchoredPosition(position);
  }
  parts.table->SetAsLastSibling();
  cargo->SetActive(show);
  table->SetActive(show);
}

void RaidPreviewUpdate(PreScanRewardsViewController* panel)
{
  auto* transform = panel->transform();
  if (!transform)
    return;
  auto       parts    = FindRaidParts(transform);
  auto*      target   = panel->Target();
  const bool wanted   = Config::Get().ui.show_raid_preview && !panel->isBattleReport() && target && target->IsStarbase()
                        && target->TargetStarbaseData() && !target->IsOwnStation() && !target->battleResultData();
  const auto services = wanted ? FindRaidPreviewServices() : std::nullopt;
  const auto rows     = services ? RaidPreviewRows(*services, target) : std::vector<RaidRow>{};
  if (rows.empty()) {
    if (parts.table && parts.cargo)
      ShowRaidParts(transform, parts, false);
    return;
  }
  CreateRaidParts(panel, parts);
  if (!parts.table || !parts.cargo) {
    static bool logged = false;
    if (!std::exchange(logged, true))
      spdlog::warn("[RaidPreview] could not build the table; the panel keeps its chest");
    return;
  }
  FillRaidTable(services->specs, parts.table, rows);
  FillRaidCargo(parts.cargo, target);
  ShowRaidParts(transform, parts, true);
}

// --- Hooks ---

void PreScanRewardsViewController_OnTargetDataUpdated_Hook(auto original, PreScanRewardsViewController* _this)
{
  original(_this);
  if (!ModReloading())
    RaidPreviewUpdate(_this);
}

bool InstallRaidPreview()
{
  il2cpp::HookSet hooks("RaidPreview");
  IL2CPP_STAGE(hooks, PreScanRewardsViewController::Class::Method<void()>("OnTargetDataUpdated"),
               PreScanRewardsViewController_OnTargetDataUpdated_Hook);
  return hooks.Commit();
}
} // namespace

const Feature kRaidPreview{"RaidPreview", &Config::Patches::raidpreviewhooks, InstallRaidPreview};
