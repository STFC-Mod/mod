// Bulk claims in the shop. [patches] factionstorebulkclaimhooks lights up the bulk header on the Faction, Alliance,
// Chest, Consumable and Away Team stores. [patches] autobulkclaimhooks adds the Auto Bulk Claims pass, started by the
// auto_bulk_claim shortcut: it claims the bulk selections the player saved in the game, in the Faction Store ([ui]
// auto_claim_all_factions), the refineries (auto_claim_all_refinery) and the other stores (auto_claim_all_stores). The
// last also claims the daily Syndicate reward and the Independent Archive. The reward screens the pass causes are
// skipped by the shop hooks in shop.cc, which ask BulkClaimSuppressesPresentation. [ui] auto_bulk_claim_button puts a
// button in the left orbit menu (orbit_menus.cc) that starts the pass too; it is green while there is something to
// claim, which BulkClaimsReady tells it.
//
// The saved bulk selections keep offers that are not on sale at the moment. The server swaps some offers for another
// one, such as when a resource reaches its maximum, and the game would forget the selection of the one that left.
//
// The game's own bulk claims leave out saved offers that cannot be bought now: their territory service ended, or they
// expired.
//
// The pass works from any screen: it fetches the offers it needs, reads the saved selections by their key, and buys
// with the request behind the in-game Claim All button. No offer is bought twice in one pass.

#include "config.h"
#include "features/bulk_claim_catalog.h"
#include "features/features.h"

#include "game/app.h"
#include "game/hud.h"
#include "game/inventory.h"
#include "game/settings.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/ui.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace
{
constexpr auto kBulkTag = "[AutoBulkClaims]";

// --- Faction store bulk header ---

// ShopCategory values of the stores the mobile client lights up for bulk purchase
// (Bundle.IsBulkPurchaseEnabledCategory) but the desktop prefab keeps hidden: the ShopSceneManager serialized bulk
// lists omit them, so IsBulkHeaderEnabled answers false. The refinery path is covered by that method's own serialized
// lists and already works.
constexpr int32_t kShopCategoryChests      = 2;
constexpr int32_t kShopCategoryFactions    = 5;
constexpr int32_t kShopCategoryAlliances   = 8;
constexpr int32_t kShopCategoryConsumables = 20;
constexpr int32_t kShopCategoryAwayTeams   = 21;

bool ShopSceneManager_IsBulkHeaderEnabled_Hook(auto original, ShopSceneManager* _this, int32_t category)
{
  if (original(_this, category))
    return true;
  switch (category) {
    case kShopCategoryChests:
    case kShopCategoryFactions:
    case kShopCategoryAlliances:
    case kShopCategoryConsumables:
    case kShopCategoryAwayTeams: {
      // The game also answers false when the server switched bulk claims off or the player's level is too low.
      auto* levels = LoginStreakManager::Instance();
      if (_this->IsBulkClaimFeatureDisabled() || !levels || !levels->IsUserAboveOpsLevel())
        return false;
      spdlog::debug("[FactionStoreBulkClaim] enabled bulk header for ShopCategory {}", category);
      return true;
    }
    default:
      return false;
  }
}

bool InstallFactionStoreBulkClaim()
{
  il2cpp::HookSet hooks("FactionStoreBulkClaim");
  IL2CPP_STAGE(hooks, ShopSceneManager::Class::Method("IsBulkHeaderEnabled", 1),
               ShopSceneManager_IsBulkHeaderEnabled_Hook);
  return hooks.Commit();
}

// --- Selections of offers that come and go ---

// The game drops the selected offers of a category that are missing from the offers it just received, then selects
// those still waiting to be restored. Loading the saved ones first brings back an offer that has returned.
void ShopSceneManager_PurgeSelectedBundles_Hook(auto original, ShopSceneManager* _this, ShopCategoryId category,
                                                il2cpp::List<Bundle*>* available)
{
  auto* context = _this->mainContext();
  // Loading would undo the edits the player is making.
  if (context && !context->IsInBulkSelectionMode() && _this->HasPersistedBulkSelectionLoader()) {
    const auto section = _this->IsRefineryCategory(category.value) ? SectionID::Shop_Refining_List
                         : category.value == kShopCategoryFactions ? SectionID::Shop_MainFactions
                                                                   : SectionID::Shop_List;
    _this->LoadPersistedBulkSelection(std::to_underlying(section));
  }
  original(_this, category, available);
}

// The bundle id of a saved entry, "id:quantity", or 0.
int64_t BulkSavedEntryId(std::string_view entry)
{
  int64_t id = 0;
  std::from_chars(entry.data(), entry.data() + entry.size(), id);
  return id;
}

// Saving replaces the whole list with the offers selected now, so those that are away are put back. The client can
// keep an offer that was swapped out, in the hidden state. An offer that shows and is not selected was taken out by the
// player. So was everything when nothing is left, as after Reset, which clears the whole shop area.
void ShopSceneManager_SaveBulkSelectionCollection_Hook(auto original, ShopSceneManager* _this, bool force)
{
  auto* prefs = PersistentPrefsManager::Instance();
  auto* key   = prefs ? _this->BulkSelectionPrefsKey(std::to_underlying(Hub::CurrentSection())) : nullptr;
  std::vector<std::string> before;
  if (key)
    for (auto* entry : il2cpp::Items(prefs->GetStringList(key)))
      before.push_back(il2cpp::ToUtf8(entry));
  original(_this, force);
  auto* saved = before.empty() ? nullptr : prefs->GetStringList(key);
  if (!saved || saved->Count() == 0)
    return;

  std::unordered_set<int64_t> ids;
  for (auto* entry : il2cpp::Items(saved))
    ids.insert(BulkSavedEntryId(il2cpp::ToUtf8(entry)));
  int32_t kept = 0;
  for (const auto& entry : before) {
    const auto id = BulkSavedEntryId(entry);
    if (id == 0 || ids.contains(id))
      continue;
    if (auto* bundle = _this->LoadedBundle(id);
        bundle && bundle->IsEligibleForBulkSelection() && bundle->CurrentState().value != BundleState::Hidden().value)
      continue;
    saved->Add(il2cpp::NewString(entry));
    ++kept;
  }
  if (kept == 0)
    return;
  prefs->SetStringList(key, saved);
  spdlog::info("[BulkSelectionKeeper] kept {} selected offer(s) that are not on sale now", kept);
}

bool InstallBulkSelectionKeeper()
{
  il2cpp::HookSet hooks("BulkSelectionKeeper");
  IL2CPP_STAGE(hooks,
               ShopSceneManager::Class::Method<void(ShopCategoryId, il2cpp::List<Bundle*>*)>("PurgeSelectedBundles"),
               ShopSceneManager_PurgeSelectedBundles_Hook);
  IL2CPP_STAGE(hooks, ShopSceneManager::Class::Method<void(bool)>("SaveBulkSelectionCollection"),
               ShopSceneManager_SaveBulkSelectionCollection_Hook);
  return hooks.Commit();
}

// --- Pass state ---

using BulkClock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr auto kBulkSessionTimeout     = 10s;
constexpr auto kBulkEditTimeout        = 30s;
constexpr auto kBulkPlayerClaimTimeout = 15s;
constexpr auto kBulkFetchTimeout       = 15s;
constexpr auto kBulkClaimTimeout       = 15s;
// After an answer, for the client to update what the player owns before the next batch is put together.
constexpr auto kBulkSettleDelay    = 500ms;
constexpr int  kBulkMaxStuckClaims = 3;
// Before asking again for offers that did not arrive.
constexpr auto kBulkFetchRetry = 30s;

enum class BulkPhase {
  kIdle,
  kWaitForShop,
  kFetch,
  kShopClaim,
  kSettle,
  kSyndicateClaim,
  kMuseumClaim,
  kFinish,
};
BulkPhase             bulk_phase = BulkPhase::kIdle;
BulkClock::time_point bulk_phase_started;

// One saved selection: a category's, or one faction's in the Faction Store.
struct BulkQueueEntry {
  const bulk_claims::CategorySpec* spec;
  int32_t                          category;
  int64_t                          selection_key;
};
std::vector<BulkQueueEntry> bulk_queue;
size_t                      bulk_queue_index = 0;

ShopCategoryMask            bulk_fetch_categories{};
bool                        bulk_fetch_sent            = false;
bool                        bulk_wait_logged           = false;
bool                        bulk_player_claims_ignored = false;
int                         bulk_stuck_claims          = 0;
int                         bulk_requests_sent         = 0;
bool                        bulk_syndicate_sent        = false;
bool                        bulk_archive_sent          = false;
bool                        bulk_claimed_since_scan    = false;
std::unordered_set<int64_t> bulk_claimed_bundles; // every offer this pass tried to buy
std::vector<int64_t>        bulk_current_offers;  // those of the request the pass waits for

// The request the pass waits for, and when its answer was seen.
il2cpp::GcHandle                     bulk_current_claim;
std::optional<BulkClock::time_point> bulk_answered_at;

// The keys of the claims the pass sent. Rewards can arrive after the pass, so these outlive it.
std::vector<int64_t> bulk_own_claims;
bool                 bulk_presenting_own_rewards = false;

// The pass's requests without an answer yet, and the error of the last one that failed.
std::vector<il2cpp::GcHandle> bulk_open_claims;
int32_t                       bulk_failure_code = 0;

// Offers whose claim went wrong although the client thought they could be bought. After a failure that may pass, such
// as a lost connection, they do not make the button green for a while, but a pass still tries them. Those the server
// called invalid count as unavailable until their own state changes or some hours went by.
constexpr auto kBulkRejectedFor = 30min;
constexpr auto kBulkInvalidFor  = 6h;
struct BulkRejection {
  BulkClock::time_point at;
  bool                  invalid;
};
std::unordered_map<int64_t, BulkRejection> bulk_rejected_offers;

void BulkRememberRejected(bool invalid)
{
  for (const auto id : bulk_current_offers)
    bulk_rejected_offers[id] = {BulkClock::now(), invalid};
}

bool BulkRecentlyRejected(int64_t id)
{
  const auto found = bulk_rejected_offers.find(id);
  return found != bulk_rejected_offers.end() && BulkClock::now() - found->second.at < kBulkRejectedFor;
}

// Offers the pass claimed. The server can go on listing them as available in the fetch right after the claim, and
// refuses them when they are claimed again, so they are left out until a fetch some time later.
constexpr auto kBulkStaleFor = 1min;
struct BulkHeldOffer {
  BulkClock::time_point at;
  int32_t               category;
  bool                  refetching;
};
std::unordered_map<int64_t, BulkHeldOffer> bulk_held_offers;

bool BulkCategoryOutdated(ShopSceneManager* shop, int32_t category)
{
  ShopCategoryMask own{};
  own.Add(category);
  return shop->OutdatedCategories().Overlaps(own);
}

// Has the category's offers fetched again, by the status check or the next pass. False when the game cannot.
bool BulkMarkOutdated(ShopSceneManager* shop, int32_t category)
{
  ShopCategoryMask own{};
  own.Add(category);
  auto* service = shop->Service();
  if (service)
    service->MarkCategoriesOutdated(own);
  return service != nullptr;
}

// Lets go of the held offers whose category has been fetched again since. That fetch waits until the last of them is
// old enough, so that one brings them all.
void BulkReleaseHeldOffers()
{
  auto* shop = bulk_held_offers.empty() ? nullptr : ShopSceneManager::Instance();
  if (!shop)
    return;
  const auto now = BulkClock::now();
  std::erase_if(bulk_held_offers, [shop](const auto& held) {
    return held.second.refetching && !BulkCategoryOutdated(shop, held.second.category);
  });
  if (std::ranges::any_of(bulk_held_offers, [now](const auto& held) { return now - held.second.at < kBulkStaleFor; }))
    return;
  for (auto& [id, held] : bulk_held_offers)
    held.refetching = held.refetching || BulkMarkOutdated(shop, held.category);
}

// Whether the offer can be bought at all now, resources aside. The game's bulk claims never ask: they count a saved
// offer whose territory service ended, or that expired, and the server then answers that the order is not valid.
bool BulkOfferAvailable(Bundle* bundle, bool ready)
{
  const auto rejected = bulk_rejected_offers.find(bundle->BundleId());
  if (!ready || bundle->HasActiveCooldown()) {
    if (rejected != bulk_rejected_offers.end())
      bulk_rejected_offers.erase(rejected);
    return false;
  }
  if (bulk_held_offers.contains(bundle->BundleId()))
    return false;
  return rejected == bulk_rejected_offers.end() || !rejected->second.invalid
         || BulkClock::now() - rejected->second.at >= kBulkInvalidFor;
}

bool BulkOfferAvailable(Bundle* bundle)
{ return BulkOfferAvailable(bundle, bundle->IsReady()); }

void BulkEnterPhase(BulkPhase phase)
{
  bulk_phase         = phase;
  bulk_phase_started = BulkClock::now();
}

bool BulkPhaseLasted(BulkClock::duration duration)
{ return BulkClock::now() - bulk_phase_started >= duration; }

void BulkResetToIdle()
{
  bulk_phase                 = BulkPhase::kIdle;
  bulk_queue_index           = 0;
  bulk_fetch_categories      = {};
  bulk_fetch_sent            = false;
  bulk_wait_logged           = false;
  bulk_player_claims_ignored = false;
  bulk_stuck_claims          = 0;
  bulk_requests_sent         = 0;
  bulk_syndicate_sent        = false;
  bulk_archive_sent          = false;
  bulk_claimed_since_scan    = false;
  bulk_queue.clear();
  bulk_claimed_bundles.clear();
  bulk_current_offers.clear();
  bulk_current_claim.Reset();
  bulk_answered_at.reset();
}

// --- Category ids ---

using BulkStaticId = int32_t (*)();

// The ShopCategory static field of each category that has one, for a client whose key registry has not filled yet.
// Gifts has none.
struct BulkStaticEntry {
  std::string_view name;
  BulkStaticId     id;
};
constexpr BulkStaticEntry kBulkStaticIds[] = {
    {"refining_materials", &ShopCategoryRegistry::Static<"Refining_Materials">},
    {"refining_ship_parts", &ShopCategoryRegistry::Static<"Refining_Ship_Parts">},
    {"refining_sigma_resources", &ShopCategoryRegistry::Static<"Refining_Sigma_Resources">},
    {"refining_territory_capture", &ShopCategoryRegistry::Static<"Refining_Territory_Capture">},
    {"refining_academy", &ShopCategoryRegistry::Static<"Refining_Academy">},
    {"refining_challenge", &ShopCategoryRegistry::Static<"Refining_Challenge">},
    {"refining_outposts", &ShopCategoryRegistry::Static<"Refining_Outposts">},
    {"refining_aggregation", &ShopCategoryRegistry::Static<"Refining_Aggregation">},
    {"refining_continuum_resources", &ShopCategoryRegistry::Static<"Refining_Continuum_Resources">},
    {"refining_mirror_resources", &ShopCategoryRegistry::Static<"Refining_Mirror_Resources">},
    {"refining_amalgam", &ShopCategoryRegistry::Static<"Refining_Amalgam">},
    {"refining_discovery", &ShopCategoryRegistry::Static<"Refining_Discovery">},
    {"refining_resources", &ShopCategoryRegistry::Static<"Refining_Resources">},
    {"refining_latinum", &ShopCategoryRegistry::Static<"Refining_Latinum">},
    {"refining_fleet_commanders", &ShopCategoryRegistry::Static<"Refining_Fleet_Commanders">},
    {"refining_artifacts", &ShopCategoryRegistry::Static<"Refining_Artifacts">},
    {"refining_voyager", &ShopCategoryRegistry::Static<"Refining_Voyager">},
    {"refining_forbidden_tech", &ShopCategoryRegistry::Static<"Refining_Forbidden_Tech">},
    {"refining_isolytic_resources", &ShopCategoryRegistry::Static<"Refining_Isolytic_Resources">},
    {"refining_nx01_resources", &ShopCategoryRegistry::Static<"Refining_Nx01_Resources">},
    {"refining_season_1", &ShopCategoryRegistry::Static<"Refining_Season_1">},
    {"refining_vindicator", &ShopCategoryRegistry::Static<"Refining_Vindicator">},
    {"faction_store", &ShopCategoryRegistry::Static<"Factions">},
    {"alliance_store", &ShopCategoryRegistry::Static<"Alliances">},
    {"chests", &ShopCategoryRegistry::Static<"Chests">},
    {"consumables", &ShopCategoryRegistry::Static<"Consumables">},
    {"away_teams", &ShopCategoryRegistry::Static<"Away_Teams">},
    {"refining_event", &ShopCategoryRegistry::Static<"Refining_Event">},
    {"refining_snw", &ShopCategoryRegistry::Static<"Refining_SNW">},
    {"refining_monaveen", &ShopCategoryRegistry::Static<"Refining_Monaveen">},
    {"refining_emperors_vault", &ShopCategoryRegistry::Static<"Refining_Emperors_Vault">},
    {"refining_flashpoints", &ShopCategoryRegistry::Static<"Refining_Flashpoints">},
};

// A registered id is positive; anything else is reported as INT32_MIN, which no category has.
int32_t BulkValidId(int32_t value)
{ return value <= 0 ? INT32_MIN : value; }

int32_t BulkShopCategoryFromKey(std::string_view key, BulkStaticId static_id)
{
  if (const auto from_key = BulkValidId(ShopCategoryRegistry::KeyToEnum(key)); from_key != INT32_MIN)
    return from_key;
  return static_id ? BulkValidId(static_id()) : INT32_MIN;
}

// The shop id a category claims through, or INT32_MIN when the client has no such category now.
int32_t BulkShopCategoryFor(const bulk_claims::CategorySpec& spec)
{
  if (spec.name == "gifts") {
    // The Gifts shortcut's deep link names the category it opens.
    auto* link = ShopDeepLink::Gifts();
    return link ? BulkValidId(link->SelectedCategory()) : INT32_MIN;
  }
  const auto entry = std::ranges::find(kBulkStaticIds, spec.name, &BulkStaticEntry::name);
  return BulkShopCategoryFromKey(spec.game_key, entry != std::end(kBulkStaticIds) ? entry->id : nullptr);
}

// --- Offers the bulk header counts ---

bool ShopSceneManager_CanPurchaseBundle_Hook(auto original, ShopSceneManager* _this, Bundle* bundle, uint32_t quantity,
                                             il2cpp::Object* budget, int32_t* reason)
{
  // Offers on cooldown stay with the game, which names that reason and shows the time left.
  if (!bundle || bundle->HasActiveCooldown() || BulkOfferAvailable(bundle))
    return original(_this, bundle, quantity, budget, reason);

  static auto& logged = *new std::unordered_set<int64_t>;
  if (const auto id = bundle->BundleId(); logged.insert(id).second) {
    int32_t unused = 0;
    if (original(_this, bundle, quantity, ShopSceneManager::NewResourceBudget(), &unused))
      spdlog::info("[BulkClaimAvailability] offer {} left out of the bulk claims: its state is {}{}", id,
                   bundle->CurrentState().Name(), bundle->IsReady() ? ", but it was claimed or refused before" : "");
  }
  constexpr int32_t kInvalidBundle = 3; // UnpurchaseableBundleReason
  if (reason)
    *reason = kInvalidBundle;
  return false;
}

// --- Whose claim ---

bool BulkOwnsClaim(ShopClaimData* claim)
{ return std::ranges::find(bulk_own_claims, claim->Key()) != bulk_own_claims.end(); }

int32_t BulkOwnActiveClaims(ShopClaimsDataContainer* claims)
{
  return static_cast<int32_t>(
      std::ranges::count_if(bulk_own_claims, [claims](int64_t key) { return claims->Active(key) != nullptr; }));
}

bool BulkPlayerClaimActive(ShopClaimsDataContainer* claims)
{ return claims->ActiveCount() > BulkOwnActiveClaims(claims); }

// Whether rewards about to be shown come from the pass alone. `orders` names the purchases they belong to; chests the
// player opens from the inventory have none.
bool BulkOwnsRewards(ShopSceneManager* shop, il2cpp::List<Il2CppString*>* orders)
{
  if (bulk_own_claims.empty())
    return false;
  auto* claims = shop->Claims();
  if (!claims || !orders || orders->Count() == 0)
    return false;
  bool unknown = false;
  for (auto* order : il2cpp::Items(orders)) {
    auto* claim = order ? claims->ActiveForOrder(order) : nullptr;
    if (claim && !BulkOwnsClaim(claim))
      return false;
    unknown |= !claim;
  }
  // Rewards can overtake the answer that names their order. They are the pass's only when nothing of the player's is
  // running.
  return !unknown || (!BulkPlayerClaimActive(claims) && BulkOwnActiveClaims(claims) > 0);
}

// Opens the reveal, the summary or the flyout for received chests, asking the hooks in shop.cc on the way.
void ShopSceneManager_TriggerOpenSectionChange_Hook(auto original, ShopSceneManager* _this, il2cpp::Object* rewards,
                                                    bool ignore_reveal, int32_t chests,
                                                    il2cpp::List<Il2CppString*>* orders, bool* is_fly_out)
{
  struct Scope {
    bool before;
    ~Scope()
    { bulk_presenting_own_rewards = before; }
  } scope{std::exchange(bulk_presenting_own_rewards, BulkOwnsRewards(_this, orders))};
  original(_this, rewards, ignore_reveal, chests, orders, is_fly_out);
}

bool BulkClaimFailed(ShopClaimData* claim)
{
  using State      = ShopClaimData::State;
  const auto state = claim->RequestState();
  return state == State::Failed || state == State::Cancelled || state == State::TimedOut || state == State::Abandoned;
}

// Whether the failure being reported is that of a request of the pass. The game records the result on the claim, then
// reports it, all in one call, so a failed claim still listed here is the one reported. It can report one failure to
// both hooks below, so the claim stays listed until the next frame.
bool BulkHidesFailure(int32_t code)
{
  const auto failed = std::ranges::find_if(bulk_open_claims, [](const il2cpp::GcHandle& handle) {
    auto* claim = handle.Get<ShopClaimData>();
    return claim && BulkClaimFailed(claim);
  });
  if (failed == bulk_open_claims.end())
    return false;
  bulk_failure_code = code;
  return true;
}

// The Transaction Error box. The game skips the same call for the error codes it ignores, so nothing else is lost.
void ShopSceneManager_OnPurchaseEnds_Hook(auto original, ShopSceneManager* _this, int32_t result, int32_t code,
                                          Bundle* bundle)
{
  const bool failed = result == ShopSceneManager::kPaymentTaken || result == ShopSceneManager::kPaymentNotTaken;
  if (!failed || !BulkHidesFailure(code))
    original(_this, result, code, bundle);
}

// The error box of the other purchases.
void ShopSceneManager_ShowPlatformErrorMessageBox_Hook(auto original, ShopSceneManager* _this, int32_t code)
{
  if (!BulkHidesFailure(code))
    original(_this, code);
}

// --- Pass logic ---

// Restores the saved bulk selections of every shop area. Loading an area replaces the ids still waiting for their
// offers, so this runs in every pass, after the fetch, and ends with the refineries: they have the most categories,
// and the ids of those not fetched stay waiting for the game to resolve.
void BulkRestoreSelections(ShopSceneManager* shop)
{
  static constexpr SectionID kSections[] = {
      SectionID::Shop_List,
      SectionID::Shop_MainFactions,
      SectionID::Shop_Refining_List,
  };

  // Older clients expose only the public loader, which restores the first bulk-enabled section it is given; still
  // give each section a chance so the store selection is not the only one restored.
  const bool has_loader = shop->HasPersistedBulkSelectionLoader();
  for (const auto section : kSections) {
    if (has_loader)
      shop->LoadPersistedBulkSelection(std::to_underlying(section));
    else
      shop->TryLoadPlayerBulkSelectionList(std::to_underlying(section));
    shop->ResolvePendingBulkSelection();
  }
}

bool BulkAnythingEnabled()
{
  const auto& ui = Config::Get().ui;
  return ui.auto_claim_all_factions || ui.auto_claim_all_refinery || ui.auto_claim_all_stores;
}

// The categories opted in whose offers have to be fetched: those never fetched and those the client calls out of date,
// or all of them when it does not say which.
ShopCategoryMask BulkCategoriesToFetch(ShopSceneManager* shop)
{
  const auto&      ui       = Config::Get().ui;
  const auto       outdated = shop->OutdatedCategories();
  const bool       all      = outdated.value == 0 && shop->IsServiceOutdated();
  ShopCategoryMask categories{};
  for (const auto& spec : bulk_claims::kCatalog) {
    if (!bulk_claims::Enabled(ui, spec))
      continue;
    const auto category = BulkShopCategoryFor(spec);
    if (category == INT32_MIN)
      continue;
    ShopCategoryMask own{};
    own.Add(category);
    if (all || outdated.Overlaps(own) || !shop->CachedBundles(category))
      categories.Add(category);
  }
  return categories;
}

// --- Offers ---

BulkSelectionContainer* BulkSelections(ShopSceneManager* shop)
{
  auto* context = shop->mainContext();
  return context ? context->BulkSelectionContainer() : nullptr;
}

// Every saved selection in the categories opted in, whether or not it has something to claim now. `explain` logs why a
// category has none.
std::vector<BulkQueueEntry> BulkSavedEntries(ShopSceneManager* shop, BulkSelectionContainer* container, bool explain)
{
  const auto log = [explain](std::string_view key, std::string_view reason) {
    if (explain)
      spdlog::info("{} '{}' {}", kBulkTag, key, reason);
  };
  const auto&                 ui = Config::Get().ui;
  std::vector<BulkQueueEntry> entries;
  std::unordered_set<int32_t> seen;
  for (const auto& spec : bulk_claims::kCatalog) {
    if (!bulk_claims::Enabled(ui, spec))
      continue;
    const auto category = BulkShopCategoryFor(spec);
    if (category == INT32_MIN) {
      log(spec.name, "has no shop category now; skipped");
      continue;
    }
    if (!seen.insert(category).second)
      continue;
    if (!shop->IsBulkHeaderEnabled(category)) {
      log(spec.name, "has no bulk claims in the game now; skipped");
      continue;
    }
    auto* bundles = shop->CachedBundles(category);
    if (!bundles) {
      log(spec.name, "received no offers; skipped");
      continue;
    }

    const auto found = entries.size();
    if (spec.name == "faction_store") {
      std::unordered_set<int64_t> factions;
      for (auto* bundle : il2cpp::Items(bundles)) {
        const auto faction = bundle ? bundle->FactionsID() : 0;
        if (faction > 0 && factions.insert(faction).second && container->SavedSelection(faction))
          entries.push_back({&spec, category, faction});
      }
    } else if (container->SavedSelection(category)) {
      entries.push_back({&spec, category, category});
    }
    if (entries.size() == found)
      log(spec.name, "has no saved bulk selection; select offers in the in-game bulk header first");
  }
  return entries;
}

// Calls `take` with each selected offer of the entry that can be bought now and its quantity, up to `limit` of them, or
// all for 0. Returns their number. `skip` leaves offers out by id; `budget` is what the rest are paid from, see
// NewResourceBudget.
template <typename Skip, typename Take>
int32_t BulkEachClaimable(ShopSceneManager* shop, const BulkQueueEntry& entry, il2cpp::Object* budget, int32_t limit,
                          Skip skip, Take take)
{
  auto* container = BulkSelections(shop);
  auto* selection = container ? container->SavedSelection(entry.selection_key) : nullptr;
  if (!selection || !budget || selection->Count() == 0)
    return 0;
  auto*   claims = shop->Claims();
  int32_t count  = 0;
  for (auto* bundle : il2cpp::Items(shop->CachedBundles(entry.category))) {
    if (!bundle)
      continue;
    const auto id       = bundle->BundleId();
    const auto quantity = selection->Find(id);
    if (quantity == 0 || skip(id) || !BulkOfferAvailable(bundle) || (claims && claims->ActiveForBundle(id))
        || !shop->CanPurchaseBundle(bundle, quantity, budget))
      continue;
    take(bundle, id, quantity);
    if (++count == limit)
      break;
  }
  return count;
}

template <typename Skip> bool BulkHasClaimable(ShopSceneManager* shop, const BulkQueueEntry& entry, Skip skip)
{
  return BulkEachClaimable(shop, entry, ShopSceneManager::NewResourceBudget(), 1, skip,
                           [](Bundle*, int64_t, uint32_t) {})
         > 0;
}

bool BulkTriedInPass(int64_t id)
{ return bulk_claimed_bundles.contains(id); }

// The saved selections with something to claim now.
std::vector<BulkQueueEntry> BulkClaimableEntries(ShopSceneManager* shop, BulkSelectionContainer* container,
                                                 bool explain)
{
  auto       entries = BulkSavedEntries(shop, container, explain);
  const auto saved   = entries.size();
  std::erase_if(entries,
                [shop](const BulkQueueEntry& entry) { return !BulkHasClaimable(shop, entry, BulkTriedInPass); });
  if (explain)
    spdlog::info("{} {} of {} saved selection(s) have something to claim", kBulkTag, entries.size(), saved);
  return entries;
}

// The Independent Archive's offers that can be claimed now.
std::vector<int64_t> BulkArchiveOffers(MuseumManager* museum, ShopSceneManager* shop)
{
  auto*                claims = shop->Claims();
  std::vector<int64_t> ids;
  for (auto* bundle : il2cpp::Items(museum->ClaimableBundles()))
    if (bundle && BulkOfferAvailable(bundle) && !(claims && claims->ActiveForBundle(bundle->BundleId())))
      ids.push_back(bundle->BundleId());
  return ids;
}

// When BulkSyndicateReward last made the game ask for the Syndicate's offers.
std::optional<BulkClock::time_point> bulk_syndicate_requested_at;

// The daily Syndicate reward when it can be claimed now, or null. Like the Syndicate screen, this goes by the cooldown
// alone. Offers being fetched may still show the one just claimed.
Bundle* BulkSyndicateReward(LoyaltyManager* loyalty, ShopSceneManager* shop)
{
  auto* manager = UserProfileManager::Existing();
  auto* profile = manager ? manager->GetLocalUserProfile() : nullptr;
  if (!profile || profile->Level() < loyalty->MinPlayerLevel())
    return nullptr;
  // Reading offers that are not there requests them, again after each failure.
  const auto now       = BulkClock::now();
  const bool requested = loyalty->hasValidPreviousRequest() || loyalty->isRequestInProgress();
  if (!requested && bulk_syndicate_requested_at && now - *bulk_syndicate_requested_at < kBulkFetchRetry)
    return nullptr;
  auto* offers = loyalty->GetLoyaltyBundles();
  if (!requested && loyalty->isRequestInProgress())
    bulk_syndicate_requested_at = now;
  auto*      bundle = offers && !loyalty->isRequestInProgress() ? offers->DailyPointsBundle() : nullptr;
  auto*      claims = shop->Claims();
  const bool available =
      bundle && BulkOfferAvailable(bundle, true) && !(claims && claims->ActiveForBundle(bundle->BundleId()));
  return available ? bundle : nullptr;
}

// --- Pass steps ---

// Leaves the shop part, whether it is done or given up, for the claims that need no shop data.
void BulkLeaveShop()
{
  bulk_current_claim.Reset();
  BulkEnterPhase(BulkPhase::kSyndicateClaim);
}

void BulkNextQueueEntry()
{
  ++bulk_queue_index;
  BulkEnterPhase(BulkPhase::kShopClaim);
}

// Whether the pass has to hold back for the player. Restoring selections would save the edits being made in the bulk
// header, and two claims could count on the same resources.
bool BulkWaitForPlayer(ShopSceneManager* shop)
{
  auto*      context = shop->mainContext();
  auto*      claims  = shop->Claims();
  const bool editing = context && context->IsInBulkSelectionMode();
  if (!editing && (bulk_player_claims_ignored || !claims || !BulkPlayerClaimActive(claims)))
    return false;
  if (!std::exchange(bulk_wait_logged, true))
    spdlog::info("{} waiting for {}", kBulkTag, editing ? "the bulk selection being edited" : "a claim you started");
  if (editing) {
    if (BulkPhaseLasted(kBulkEditTimeout)) {
      spdlog::info("{} a bulk selection is still being edited; the other claims are skipped", kBulkTag);
      BulkEnterPhase(BulkPhase::kFinish);
    }
    return true;
  }
  if (!BulkPhaseLasted(kBulkPlayerClaimTimeout))
    return true;
  spdlog::info("{} a claim you started is still open; continuing without its offers", kBulkTag);
  bulk_player_claims_ignored = true;
  return false;
}

// Lists the client's refinery categories missing from the catalog, so a newly shipped event refinery shows up in the
// log instead of being skipped silently. Diagnostics only.
void BulkLogUncataloguedRefineryKeys()
{
  static bool logged = false;
  if (std::exchange(logged, true))
    return;
  // Warm the key registry first: a successful lookup guarantees the static tables IndexToKey reads are initialized
  // on this thread.
  if (BulkShopCategoryFromKey("refining_materials", &ShopCategoryRegistry::Static<"Refining_Materials">) == INT32_MIN)
    return;
  const auto length = ShopCategoryRegistry::Length();
  if (length <= 0 || length > 4096)
    return;
  int uncatalogued = 0;
  for (int32_t i = 0; i < length; ++i) {
    const auto key = ShopCategoryRegistry::IndexToKey(i);
    if (!key.starts_with("refining_"))
      continue;
    const bool catalogued = std::ranges::any_of(
        bulk_claims::kCatalog, [&key](const bulk_claims::CategorySpec& spec) { return key == spec.game_key; });
    if (!catalogued) {
      ++uncatalogued;
      spdlog::info("{} client refinery category '{}' is not in the catalog, so it is not claimed", kBulkTag, key);
    }
  }
  if (uncatalogued == 0)
    spdlog::debug("{} every client refinery category is in the catalog", kBulkTag);
}

void BulkUpdateWaitForShop()
{
  auto* shop = ShopSceneManager::Instance();
  if (!shop || !shop->GameSessionStarted()) {
    if (BulkPhaseLasted(kBulkSessionTimeout)) {
      spdlog::warn("{} the game session is not ready; pass aborted", kBulkTag);
      BulkResetToIdle();
    }
    return;
  }
  if (BulkWaitForPlayer(shop))
    return;

  bulk_fetch_categories = BulkCategoriesToFetch(shop);
  BulkEnterPhase(BulkPhase::kFetch);
}

void BulkQueueShopRows(ShopSceneManager* shop)
{
  auto* container = BulkSelections(shop);
  if (!container) {
    spdlog::warn("{} the saved bulk selections are unavailable; shop claims skipped", kBulkTag);
    return BulkLeaveShop();
  }
  BulkRestoreSelections(shop);
  bulk_queue = BulkClaimableEntries(shop, container, true);
  BulkEnterPhase(BulkPhase::kShopClaim);
}

// Queues what the pass's own claims made claimable, such as a refinery that needed the materials of another. False when
// there is nothing more.
bool BulkQueueAgain(ShopSceneManager* shop)
{
  auto* container = std::exchange(bulk_claimed_since_scan, false) ? BulkSelections(shop) : nullptr;
  if (!container)
    return false;
  bulk_queue       = BulkClaimableEntries(shop, container, false);
  bulk_queue_index = 0;
  return !bulk_queue.empty();
}

void BulkUpdateFetch()
{
  auto* shop = ShopSceneManager::Instance();
  if (!shop)
    return BulkLeaveShop();
  if (bulk_fetch_categories.value != 0) {
    if (shop->FetchesInProgress().Overlaps(bulk_fetch_categories)) {
      if (!BulkPhaseLasted(kBulkFetchTimeout))
        return;
      spdlog::warn("{} fetching the offers takes too long; continuing with those already there", kBulkTag);
    } else if (!bulk_fetch_sent) {
      bulk_fetch_sent = true;
      shop->FetchBundles(bulk_fetch_categories);
      BulkEnterPhase(BulkPhase::kFetch);
      return;
    }
    bulk_fetch_categories = {};
    BulkEnterPhase(BulkPhase::kFetch);
  }
  if (!BulkWaitForPlayer(shop))
    BulkQueueShopRows(shop);
}

// Remembers the running claim that buys `bundle_id` as the pass's own.
ShopClaimData* BulkAdoptClaim(ShopSceneManager* shop, int64_t bundle_id)
{
  auto* claims = shop->Claims();
  auto* claim  = claims ? claims->ActiveForBundle(bundle_id) : nullptr;
  if (claim && !BulkOwnsClaim(claim)) {
    bulk_own_claims.push_back(claim->Key());
    bulk_open_claims.push_back(il2cpp::GcHandle::Strong(claim));
  }
  return claim;
}

// Sends one request for the entry's offers that can be bought now, up to the server's limit. Offers past the limit
// follow in the next batch, once this one is answered.
void BulkUpdateShopClaim()
{
  auto* shop = ShopSceneManager::Instance();
  if (!shop || (bulk_queue_index >= bulk_queue.size() && !BulkQueueAgain(shop)))
    return BulkLeaveShop();
  if (BulkWaitForPlayer(shop))
    return;

  const auto entry      = bulk_queue[bulk_queue_index];
  auto*      budget     = ShopSceneManager::NewResourceBudget();
  auto*      purchases  = ShopSceneManager::NewBundleList();
  auto*      quantities = AllianceGamesDataContainer::NewUintList();
  if (!budget || !purchases || !quantities) {
    spdlog::warn("{} a claim request cannot be built; shop claims skipped", kBulkTag);
    return BulkLeaveShop();
  }

  auto*      settings = GameSettingsManager::Instance();
  const auto limit    = settings ? settings->MaxBundlesPerBulkClaim() : 0;
  bulk_current_offers.clear();
  const auto count = BulkEachClaimable(shop, entry, budget, limit, BulkTriedInPass,
                                       [&](Bundle* bundle, int64_t id, uint32_t quantity) {
                                         purchases->Add(bundle);
                                         quantities->Add(quantity);
                                         bulk_claimed_bundles.insert(id);
                                         bulk_current_offers.push_back(id);
                                       });
  if (count == 0) {
    spdlog::debug("{} nothing left to claim in '{}' (selection {})", kBulkTag, entry.spec->name, entry.selection_key);
    return BulkNextQueueEntry();
  }
  // Both lists have to line up, or offers would be bought in the wrong quantity.
  if (purchases->Count() != count || quantities->Count() != count
      || !shop->TryPurchaseMultipleBundles(purchases, quantities)) {
    BulkRememberRejected(false);
    spdlog::warn("{} the game refused to claim {} offer(s) in '{}'", kBulkTag, count, entry.spec->name);
    return BulkNextQueueEntry();
  }

  ++bulk_requests_sent;
  spdlog::info("{} claiming {} offer(s) in '{}' (selection {})", kBulkTag, count, entry.spec->name,
               entry.selection_key);
  bulk_current_claim = il2cpp::GcHandle::Strong(BulkAdoptClaim(shop, bulk_current_offers.front()));
  bulk_answered_at.reset();
  bulk_failure_code = 0;
  BulkEnterPhase(BulkPhase::kSettle);
}

// What the client knows about the offers of the last request, to tell why the server refused them.
void BulkLogOffers(int32_t category)
{
  auto* shop = ShopSceneManager::Instance();
  for (auto* bundle : il2cpp::Items(shop ? shop->CachedBundles(category) : nullptr))
    if (bundle && std::ranges::contains(bulk_current_offers, bundle->BundleId()))
      spdlog::info("{} refused offer {}: state {}, purchases remaining {}, cooldown {}", kBulkTag, bundle->BundleId(),
                   bundle->CurrentState().Name(), bundle->PurchasesRemaining(), bundle->HasActiveCooldown());
}

void BulkHoldOffers(int32_t category)
{
  for (const auto id : bulk_current_offers)
    bulk_held_offers[id] = {BulkClock::now(), category, false};
}

void BulkUpdateSettle()
{
  const auto& entry = bulk_queue[bulk_queue_index];
  auto*       claim = bulk_current_claim.Get<ShopClaimData>();
  if (!bulk_answered_at) {
    if (!claim || claim->ResultPublished())
      bulk_answered_at = BulkClock::now();
    else if (!BulkPhaseLasted(kBulkClaimTimeout))
      return;
  }
  if (bulk_answered_at && BulkClock::now() - *bulk_answered_at < kBulkSettleDelay)
    return;

  const bool failed = claim && BulkClaimFailed(claim);
  if (bulk_answered_at && !failed) {
    bulk_stuck_claims       = 0;
    bulk_claimed_since_scan = true;
    BulkHoldOffers(entry.category);
    BulkEnterPhase(BulkPhase::kShopClaim); // the same entry again, for its next batch
    return;
  }

  if (failed && bulk_failure_code == ShopSceneManager::kNoValidOrders) {
    BulkRememberRejected(true);
    spdlog::warn("{} the server has nothing to claim in '{}'; {} offer(s) are left out from now on", kBulkTag,
                 entry.spec->name, bulk_current_offers.size());
    BulkLogOffers(entry.category);
    if (auto* shop = ShopSceneManager::Instance())
      BulkMarkOutdated(shop, entry.category);
    return BulkNextQueueEntry();
  }
  BulkRememberRejected(false);
  // Without an answer the claim may have gone through.
  if (!failed)
    BulkHoldOffers(entry.category);
  spdlog::warn("{} the claim in '{}' {} (error {})", kBulkTag, entry.spec->name, failed ? "failed" : "got no answer",
               bulk_failure_code);
  if (++bulk_stuck_claims >= kBulkMaxStuckClaims) {
    spdlog::warn("{} {} claims in a row went wrong; the other shop claims are skipped", kBulkTag, bulk_stuck_claims);
    return BulkLeaveShop();
  }
  BulkNextQueueEntry();
}

// Claims the daily Syndicate reward with the request the shop claims use, then fetches the Syndicate's offers again for
// its new cooldown.
void BulkUpdateSyndicateClaim()
{
  auto* loyalty = Config::Get().ui.auto_claim_all_stores ? LoyaltyManager::Instance() : nullptr;
  auto* shop    = ShopSceneManager::Instance();
  if (!loyalty || !shop)
    return BulkEnterPhase(BulkPhase::kMuseumClaim);

  if (!bulk_syndicate_sent) {
    auto* bundle = BulkSyndicateReward(loyalty, shop);
    if (!bundle) {
      if (!loyalty->isRequestInProgress() || BulkPhaseLasted(kBulkFetchTimeout))
        BulkEnterPhase(BulkPhase::kMuseumClaim);
      return;
    }
    if (BulkWaitForPlayer(shop))
      return;
    auto* purchases  = ShopSceneManager::NewBundleList();
    auto* quantities = AllianceGamesDataContainer::NewUintList();
    if (!purchases || !quantities)
      return BulkEnterPhase(BulkPhase::kMuseumClaim);
    purchases->Add(bundle);
    quantities->Add(1u);
    bulk_current_offers = {bundle->BundleId()};
    bulk_failure_code   = 0;
    if (!shop->TryPurchaseMultipleBundles(purchases, quantities)) {
      BulkRememberRejected(false);
      spdlog::warn("{} the game refused to claim the daily Syndicate reward", kBulkTag);
      return BulkEnterPhase(BulkPhase::kMuseumClaim);
    }
    spdlog::info("{} claiming the daily Syndicate reward", kBulkTag);
    ++bulk_requests_sent;
    bulk_syndicate_sent = true;
    bulk_current_claim  = il2cpp::GcHandle::Strong(BulkAdoptClaim(shop, bulk_current_offers.front()));
    return BulkEnterPhase(BulkPhase::kSyndicateClaim);
  }

  auto*      claim    = bulk_current_claim.Get<ShopClaimData>();
  const bool answered = !claim || claim->ResultPublished();
  if (!answered && !BulkPhaseLasted(kBulkClaimTimeout))
    return;
  if (const bool failed = claim && BulkClaimFailed(claim); failed || !answered) {
    BulkRememberRejected(bulk_failure_code == ShopSceneManager::kNoValidOrders);
    spdlog::warn("{} the claim of the daily Syndicate reward {} (error {})", kBulkTag,
                 failed ? "failed" : "got no answer", bulk_failure_code);
  }
  loyalty->RequestLatestLoyaltyBundles();
  BulkEnterPhase(BulkPhase::kMuseumClaim);
}

// Claims everything the Independent Archive offers, in one request.
void BulkUpdateMuseumClaim()
{
  if (!bulk_archive_sent) {
    if (!Config::Get().ui.auto_claim_all_stores)
      return BulkEnterPhase(BulkPhase::kFinish);
    auto* museum = MuseumManager::Instance();
    auto* shop   = ShopSceneManager::Instance();
    if (!museum || !shop) {
      spdlog::warn("{} the Independent Archive is unavailable; its claims are skipped", kBulkTag);
      return BulkEnterPhase(BulkPhase::kFinish);
    }
    auto ids = BulkArchiveOffers(museum, shop);
    if (ids.empty())
      return BulkEnterPhase(BulkPhase::kFinish);
    if (BulkWaitForPlayer(shop))
      return;

    spdlog::info("{} claiming {} archive offer(s)", kBulkTag, ids.size());
    ++bulk_requests_sent;
    bulk_archive_sent   = true;
    bulk_current_offers = std::move(ids);
    bulk_failure_code   = 0;
    museum->ClaimAllBundles();
    ShopClaimData* sent = nullptr;
    for (const auto id : bulk_current_offers)
      if (auto* claim = BulkAdoptClaim(shop, id))
        sent = claim;
    if (!sent) {
      BulkRememberRejected(false);
      spdlog::warn("{} the game refused to claim the archive offers", kBulkTag);
      return BulkEnterPhase(BulkPhase::kFinish);
    }
    bulk_current_claim = il2cpp::GcHandle::Strong(sent);
    return BulkEnterPhase(BulkPhase::kMuseumClaim);
  }

  auto*      claim    = bulk_current_claim.Get<ShopClaimData>();
  const bool answered = !claim || claim->ResultPublished();
  if (!answered && !BulkPhaseLasted(kBulkClaimTimeout))
    return;
  if (const bool failed = claim && BulkClaimFailed(claim); failed || !answered) {
    BulkRememberRejected(bulk_failure_code == ShopSceneManager::kNoValidOrders);
    spdlog::warn("{} the claim of the archive offers {} (error {})", kBulkTag, failed ? "failed" : "got no answer",
                 bulk_failure_code);
  }
  BulkEnterPhase(BulkPhase::kFinish);
}

void AutoBulkClaimsFrame()
{
  // An answer is reported in the call that records it, so a claim answered by now has nothing left to hide.
  std::erase_if(bulk_open_claims, [](const il2cpp::GcHandle& handle) {
    auto* claim = handle.Get<ShopClaimData>();
    return !claim || claim->ResultPublished();
  });
  BulkReleaseHeldOffers();
  switch (bulk_phase) {
    case BulkPhase::kIdle:
      break;
    case BulkPhase::kWaitForShop:
      BulkUpdateWaitForShop();
      break;
    case BulkPhase::kFetch:
      BulkUpdateFetch();
      break;
    case BulkPhase::kShopClaim:
      BulkUpdateShopClaim();
      break;
    case BulkPhase::kSettle:
      BulkUpdateSettle();
      break;
    case BulkPhase::kSyndicateClaim:
      BulkUpdateSyndicateClaim();
      break;
    case BulkPhase::kMuseumClaim:
      BulkUpdateMuseumClaim();
      break;
    case BulkPhase::kFinish:
      spdlog::info("{} pass finished; {} shop and archive request(s) sent", kBulkTag, bulk_requests_sent);
      BulkResetToIdle();
      break;
  }
}

// --- Availability ---

// Whether a pass would have something to claim, for the button. Kept up to date between passes: the offers are fetched
// once and those of a category again after each purchase in it, since the client goes on listing what was bought as
// available until then. One saved selection is checked per frame.
constexpr auto kBulkStatusInterval = 3s;
constexpr auto kBulkStatusRefetch  = 10min; // for categories that brought no offers

struct BulkStatus {
  std::array<bool, 3>                  switches{}; // the auto_claim_all_* settings this was checked for
  bool                                 available = false;
  bool                                 loaded    = false; // the saved selections were restored for these offers
  ShopCategoryMask                     fetching{};
  std::optional<BulkClock::time_point> fetched_at;
  bool                                 fetch_failed = false;
  // The check under way.
  bool                                 checking = false;
  std::optional<BulkClock::time_point> checked_at;
  std::vector<BulkQueueEntry>          entries;
  size_t                               next = 0;
};
BulkStatus bulk_status;

// False while the offers or the saved selections are on their way.
bool BulkLoadStatus(ShopSceneManager* shop)
{
  auto&      status = bulk_status;
  const auto now    = BulkClock::now();
  if (status.fetching.value != 0) {
    if (shop->FetchesInProgress().Overlaps(status.fetching) && now - *status.fetched_at < kBulkFetchTimeout)
      return false;
    status.fetch_failed = shop->IsServiceOutdated() || shop->OutdatedCategories().Overlaps(status.fetching);
    status.fetching     = {};
  }
  const auto age      = status.fetched_at ? now - *status.fetched_at : BulkClock::duration::max();
  const auto outdated = shop->OutdatedCategories();
  const bool stale    = outdated.value != 0 || shop->IsServiceOutdated();
  if (age >= kBulkStatusRefetch || (stale && (!status.fetch_failed || age >= kBulkFetchRetry))) {
    const auto categories = BulkCategoriesToFetch(shop);
    if (categories.value != 0) {
      // The game refuses a request that overlaps one of its own, which may bring only some of these offers.
      if (shop->FetchesInProgress().Overlaps(categories))
        return false;
      // The answer can bring offers that were not here before, whose selections have to be restored.
      status.loaded = false;
      shop->FetchBundles(categories);
      status.fetching   = categories;
      status.fetched_at = now;
      return false;
    }
    if (age >= kBulkStatusRefetch)
      status.fetched_at = now;
  }
  if (!status.loaded) {
    auto* context = shop->mainContext();
    // Restoring would undo the edits the player is making.
    if (!context || context->IsInBulkSelectionMode())
      return false;
    BulkRestoreSelections(shop);
    status.loaded = true;
  }
  return true;
}

bool BulkOtherClaimable(ShopSceneManager* shop)
{
  if (auto* loyalty = Config::Get().ui.auto_claim_all_stores ? LoyaltyManager::Instance() : nullptr)
    if (auto* bundle = BulkSyndicateReward(loyalty, shop); bundle && !BulkRecentlyRejected(bundle->BundleId()))
      return true;
  auto* museum = Config::Get().ui.auto_claim_all_stores ? MuseumManager::Instance() : nullptr;
  return museum && !std::ranges::all_of(BulkArchiveOffers(museum, shop), BulkRecentlyRejected);
}

void BulkUpdateStatus()
{
  auto& status = bulk_status;
  auto* shop   = ShopSceneManager::Instance();
  if (!shop || !shop->GameSessionStarted()) {
    status = {};
    return;
  }
  // Another section switched on needs its own offers and saved selections, so the check starts over.
  const auto& ui = Config::Get().ui;
  if (const std::array switches{ui.auto_claim_all_factions, ui.auto_claim_all_refinery, ui.auto_claim_all_stores};
      status.switches != switches) {
    status          = {};
    status.switches = switches;
  }
  // The pass loads the same data itself. What it leaves is checked right after it.
  if (bulk_phase != BulkPhase::kIdle) {
    status.available = false;
    status.checking  = false;
    status.checked_at.reset();
    return;
  }

  if (!status.checking) {
    const auto now = BulkClock::now();
    if (status.checked_at && now - *status.checked_at < kBulkStatusInterval)
      return;
    // Until the offers are there, the button keeps showing what was known before.
    if (!BulkLoadStatus(shop))
      return;
    status.checked_at = now;
    auto* saved       = BulkSelections(shop);
    status.entries    = saved ? BulkSavedEntries(shop, saved, false) : std::vector<BulkQueueEntry>{};
    // Offers that could not be fetched again after a purchase still look available.
    std::erase_if(status.entries,
                  [shop](const BulkQueueEntry& entry) { return BulkCategoryOutdated(shop, entry.category); });
    status.next     = 0;
    status.checking = true;
    return;
  }
  if (status.next < status.entries.size()) {
    if (!BulkHasClaimable(shop, status.entries[status.next++], BulkRecentlyRejected))
      return;
    status.available = true;
  } else {
    status.available = BulkOtherClaimable(shop);
  }
  status.checking = false;
}

bool InstallBulkClaimAvailability()
{
  il2cpp::HookSet hooks("BulkClaimAvailability");
  IL2CPP_STAGE(hooks,
               ShopSceneManager::Class::Method<bool(Bundle*, uint32_t, il2cpp::Object*, int32_t&)>("CanPurchaseBundle"),
               ShopSceneManager_CanPurchaseBundle_Hook);
  return hooks.Commit();
}

// A reload replaces the shop's managers and counts claims from the start again, so the pass and its claims are
// forgotten.
void ResetAutoBulkClaims()
{
  BulkResetToIdle();
  bulk_own_claims.clear();
  bulk_open_claims.clear();
  bulk_rejected_offers.clear();
  bulk_held_offers.clear();
  bulk_syndicate_requested_at.reset();
  bulk_status = {};
}

bool InstallAutoBulkClaims()
{
  if (!Config::Get().patches.tempcrashfixes)
    spdlog::warn("{} patches.tempcrashfixes is disabled; claims will still show their reward reveal sequences",
                 kBulkTag);
  il2cpp::HookSet hooks("AutoBulkClaims");
  IL2CPP_STAGE(hooks,
               ShopSceneManager::Class::Method<void(il2cpp::Object*, bool, int32_t, il2cpp::Object*, bool&)>(
                   "TriggerOpenSectionChange"),
               ShopSceneManager_TriggerOpenSectionChange_Hook);
  IL2CPP_STAGE(hooks, ShopSceneManager::Class::Method<void(int32_t, int32_t, Bundle*)>("OnPurchaseEnds"),
               ShopSceneManager_OnPurchaseEnds_Hook);
  IL2CPP_STAGE(hooks, ShopSceneManager::Class::Method<void(int32_t)>("ShowPlatformErrorMessageBox"),
               ShopSceneManager_ShowPlatformErrorMessageBox_Hook);
  return hooks.Commit();
}
} // namespace

void StartBulkClaims()
{
  // The shortcut works without the feature, which would leave a pass that no frame advances.
  if (!FeatureInstalled(kAutoBulkClaims))
    return;
  BulkLogUncataloguedRefineryKeys();
  if (bulk_phase != BulkPhase::kIdle)
    return;
  if (!BulkAnythingEnabled()) {
    spdlog::info("{} no categories are enabled in Mod Settings; nothing to do", kBulkTag);
    return;
  }

  if (auto* shop = ShopSceneManager::Instance(); auto* claims = shop ? shop->Claims() : nullptr)
    std::erase_if(bulk_own_claims, [claims](int64_t key) { return !claims->Active(key); });
  BulkEnterPhase(BulkPhase::kWaitForShop);
  spdlog::info("{} pass starting", kBulkTag);
}

bool BulkClaimButtonWanted()
{ return Config::Get().ui.auto_bulk_claim_button && FeatureInstalled(kAutoBulkClaims) && BulkAnythingEnabled(); }

bool BulkClaimsReady()
{
  BulkUpdateStatus();
  return bulk_status.available && bulk_phase == BulkPhase::kIdle;
}

bool BulkClaimsRunning()
{ return bulk_phase != BulkPhase::kIdle; }

bool BulkClaimSuppressesPresentation()
{ return bulk_presenting_own_rewards; }

const Feature kFactionStoreBulkClaim{"FactionStoreBulkClaim", &Config::Patches::factionstorebulkclaimhooks,
                                     InstallFactionStoreBulkClaim};
const Feature kBulkClaimAvailability{"BulkClaimAvailability", &Config::Patches::factionstorebulkclaimhooks,
                                     InstallBulkClaimAvailability};
const Feature kBulkSelectionKeeper{"BulkSelectionKeeper", &Config::Patches::factionstorebulkclaimhooks,
                                   InstallBulkSelectionKeeper};
const Feature kAutoBulkClaims{"AutoBulkClaims", &Config::Patches::autobulkclaimhooks, InstallAutoBulkClaims,
                              AutoBulkClaimsFrame, ResetAutoBulkClaims};
