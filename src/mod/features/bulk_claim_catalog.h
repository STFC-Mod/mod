#pragma once

// The shop sections of the Auto Bulk Claims pass in bulk_claims.cc, and the [ui] switch each belongs to. Free of game
// types, so the tests can use the list without the bindings.

#include "config.h"

#include <array>
#include <string_view>

namespace bulk_claims
{
// The switches: auto_claim_all_refinery, auto_claim_all_factions and auto_claim_all_stores. The last also covers the
// Independent Archive and the daily Syndicate reward, which have no bulk selection and so no row here.
enum class Group { kRefinery, kFactionStore, kStores };

struct CategorySpec {
  // The section's name in the log and in the pass.
  std::string_view name;
  // The game's lowercase ShopCategory key.
  std::string_view game_key;
  Group            group;
};

inline bool Enabled(const Config::Ui& ui, const CategorySpec& spec)
{
  switch (spec.group) {
    case Group::kRefinery:
      return ui.auto_claim_all_refinery;
    case Group::kFactionStore:
      return ui.auto_claim_all_factions;
    case Group::kStores:
      return ui.auto_claim_all_stores;
  }
  return false;
}

#define STFC_CLAIM_CATEGORY(key, group)                                                                                \
  CategorySpec                                                                                                         \
  { #key, #key, Group::group }

inline constexpr auto kCatalog = std::to_array<CategorySpec>({
    // Refinery subsections, in the tab order of the game's own list, RefiningBundleGroupConfigList. Several keys differ
    // from the name on their tab: season_1 is Outbreak, flashpoints Transogen, discovery Support, event Borg Tech, snw
    // Mantis, fleet_commanders Command Center and emperors_vault GS-31.
    STFC_CLAIM_CATEGORY(refining_materials, kRefinery),
    STFC_CLAIM_CATEGORY(refining_ship_parts, kRefinery),
    STFC_CLAIM_CATEGORY(refining_season_1, kRefinery),
    STFC_CLAIM_CATEGORY(refining_sigma_resources, kRefinery),
    STFC_CLAIM_CATEGORY(refining_academy, kRefinery),
    STFC_CLAIM_CATEGORY(refining_challenge, kRefinery),
    STFC_CLAIM_CATEGORY(refining_outposts, kRefinery),
    STFC_CLAIM_CATEGORY(refining_aggregation, kRefinery),
    STFC_CLAIM_CATEGORY(refining_flashpoints, kRefinery),
    STFC_CLAIM_CATEGORY(refining_continuum_resources, kRefinery),
    STFC_CLAIM_CATEGORY(refining_mirror_resources, kRefinery),
    STFC_CLAIM_CATEGORY(refining_territory_capture, kRefinery),
    STFC_CLAIM_CATEGORY(refining_amalgam, kRefinery),
    STFC_CLAIM_CATEGORY(refining_discovery, kRefinery),
    STFC_CLAIM_CATEGORY(refining_resources, kRefinery),
    STFC_CLAIM_CATEGORY(refining_event, kRefinery),
    STFC_CLAIM_CATEGORY(refining_latinum, kRefinery),
    STFC_CLAIM_CATEGORY(refining_snw, kRefinery),
    STFC_CLAIM_CATEGORY(refining_fleet_commanders, kRefinery),
    STFC_CLAIM_CATEGORY(refining_artifacts, kRefinery),
    STFC_CLAIM_CATEGORY(refining_voyager, kRefinery),
    STFC_CLAIM_CATEGORY(refining_forbidden_tech, kRefinery),
    STFC_CLAIM_CATEGORY(refining_monaveen, kRefinery),
    STFC_CLAIM_CATEGORY(refining_isolytic_resources, kRefinery),
    STFC_CLAIM_CATEGORY(refining_nx01_resources, kRefinery),
    STFC_CLAIM_CATEGORY(refining_vindicator, kRefinery),
    STFC_CLAIM_CATEGORY(refining_emperors_vault, kRefinery),

    // Store subsections. The ShopCategory key of the faction store is "factions", of the alliance store
    // "alliances".
    CategorySpec{"faction_store", "factions", Group::kFactionStore},
    CategorySpec{"alliance_store", "alliances", Group::kStores},
    STFC_CLAIM_CATEGORY(chests, kStores),
    STFC_CLAIM_CATEGORY(consumables, kStores),
    STFC_CLAIM_CATEGORY(away_teams, kStores),
    STFC_CLAIM_CATEGORY(gifts, kStores),
});

#undef STFC_CLAIM_CATEGORY
} // namespace bulk_claims
