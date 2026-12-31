// The shop, gift and inventory popups: [ui] auto_open_bulk_claim_flyout on the gifts screen, the chest purchase and
// donation limits, the view button on offers that are cooling down, always_skip_reveal_sequence,
// only_show_first_popup for ads and offers, disable_exchange_all on the artifact shards popup, and
// sort_faction_reputation on the faction store's reputation popup.

#include "config.h"
#include "features/faction_order.h"
#include "features/features.h"
#include "shortcuts.h"

#include "game/factions.h"
#include "game/inventory.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/tracker.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace
{
// --- Gifts: open the bulk claim drawer ---

// The gifts screen that is showing, compared only and never dereferenced, and whether its drawer was opened since it
// appeared.
ShopListScrollerViewController* shown_scroller = nullptr;
bool                            drawer_opened  = false;

void OpenBulkClaimDrawer(ShopListScrollerViewController* controller)
{
  if (!Config::Get().ui.auto_open_bulk_claim_flyout || drawer_opened)
    return;

  auto* drawer  = controller->selectionDrawerWidget();
  auto* context = drawer ? drawer->Context() : nullptr;
  if (!context || !context->Enabled())
    return;

  // Mark first so a native callback cannot cause a nested lifecycle update to open the drawer twice.
  drawer_opened = true;
  drawer->OnOpenButtonClicked();
}

void ShopListScrollerViewController_AboutToShow_Hook(auto original, ShopListScrollerViewController* _this)
{
  shown_scroller = _this;
  drawer_opened  = false;
  original(_this);
  OpenBulkClaimDrawer(_this);
}

void ShopListScrollerViewController_AboutToHide_Hook(auto original, ShopListScrollerViewController* _this)
{
  if (shown_scroller == _this) {
    shown_scroller = nullptr;
    drawer_opened  = false;
  }
  original(_this);
}

// The drawer only becomes usable once the game fills it.
void ShopListScrollerViewController_UpdateDrawer_Hook(auto original, ShopListScrollerViewController* _this)
{
  original(_this);
  if (shown_scroller == _this)
    OpenBulkClaimDrawer(_this);
}

// --- Purchase and donation limits ---

// The most the game's chest purchase popup handles; extend_chest_purchase_max is clamped to it.
constexpr int64_t kMaximumChestPurchaseMax = 160;

// The popup's limits are adjusted where its row is rendered. IsChestPurchase is set too late for the MaxItemsToUse
// setter, and adjusting the context rather than the slider leaves every other slider alone.
void InventoryUseRowWidget_SetWidgetData_Hook(auto original, InventoryUseRowWidget* _this)
{
  auto*       context = _this->Context();
  const auto& ui      = Config::Get().ui;
  if (context && context->IsChestPurchase()) {
    const auto native_max = context->MaxItemsToUse();
    const auto extended   = std::min(int64_t{ui.extend_chest_purchase_max}, kMaximumChestPurchaseMax);
    if (native_max > 0 && extended > native_max)
      context->SetMaxItemsToUse(extended);
  } else if (context && ui.extend_donation_slider && context->IsDonationUse()) {
    // extend_donation_max replaces the game's donation cap; 0 or less means no cap. Either way the slider stops at
    // what the player owns.
    const auto owned  = context->AmountOwned();
    const auto cap    = ui.extend_donation_max > 0 ? int64_t{ui.extend_donation_max} : owned;
    const auto target = owned > 0 ? std::min(cap, owned) : cap;
    if (target > 0 && target != context->MaxItemsToUse())
      context->SetMaxItemsToUse(target);
  }
  original(_this);
}

// --- Offers on cooldown ---

// An offer that is cooling down cannot be bought; its button opens the offer's details instead.
void BundleDataWidget_OnActionButtonPressedCallback_Hook(auto original, BundleDataWidget* _this)
{
  if (_this->currentState() & BundleDataWidget::kCooldownTimerOn)
    return _this->AuxViewButtonPressedHandler();
  original(_this);
}

// --- Reveal sequence ---

bool ShopSceneManager_ShouldShowRevealSequence_Hook(auto original, ShopSceneManager* _this, bool ignore)
{
  // One detour per game method: the Auto Bulk Claims pass shares this hook so its claims stay silent.
  return original(_this, ignore) && !Config::Get().ui.always_skip_reveal_sequence && !BulkClaimSuppressesPresentation();
}

// The chest summary screen, which the Auto Bulk Claims pass skips so it does not interrupt play. Manual claims keep
// it.
bool ShopSceneManager_ShouldSkipChestSummary_Hook(auto original, ShopSceneManager* _this, il2cpp::Object* data)
{
  if (BulkClaimSuppressesPresentation()) {
    spdlog::debug("[AutoBulkClaims] skipping the chest summary for a background claim");
    return true;
  }
  return original(_this, data);
}

// --- First popup only ---

bool popup_shown = false;

// True for every ad or offer popup after the first one this session.
bool SuppressPopup()
{
  if (!Config::Get().ui.only_show_first_popup)
    return false;
  return std::exchange(popup_shown, true);
}

void InterstitialViewController_AboutToShow_Hook(auto original, InterstitialViewController* _this)
{
  if (!SuppressPopup())
    original(_this);
}

void ShopSceneManager_ShowPlcOfferPopup_Hook(auto original, ShopSceneManager* _this)
{
  if (!SuppressPopup())
    original(_this);
}

// --- Artifact Exchange All ---

// Hide the button and its sibling background without disabling their shared container.
void InventoryUsePopupViewController_OnDidBindCanvasContext_Hook(auto original, InventoryUsePopupViewController* _this)
{
  original(_this);
  if (!Config::Get().ui.disable_exchange_all)
    return;
  auto* button = _this->convertAllButton();
  if (auto* object = button ? button->gameObject() : nullptr)
    object->SetActive(false);

  // Observed hierarchy: ArtifactConvertAll/{GenericButton, Footer_BG}.
  auto* transform = button ? button->transform() : nullptr;
  auto* container = transform ? transform->parent() : nullptr;
  auto* footer    = container ? container->Find("Footer_BG") : nullptr;
  if (auto* object = footer ? footer->gameObject() : nullptr)
    object->SetActive(false);
}

// --- Speedup popup ---

// The one-click button of the speedup popup that is showing, or null. The game picks the speedups it spends, and
// spends no more than the job needs to reach its free time.
GenericButtonWidget* ShownOneClickSpeedup()
{
  auto* popup = unity::Newest<InventoryUsePopupViewController>();
  if (!popup || !popup->isActiveAndEnabled())
    return nullptr;
  auto* widget = popup->oneClickSpeedupButton();
  return widget && widget->isActiveAndEnabled() ? widget : nullptr;
}

// --- Faction store: the reputation popup's order ---

// Whether the popup shows "Max Reputation", by the same test it uses.
bool FactionReputationComplete(FactionsData* faction)
{
  if (!faction->Discovered())
    return false;
  auto* highest = faction->MaxTierSpec();
  auto* points  = faction->Points();
  return highest && points && faction->CurrentTierSpec() == highest && points->Amount() >= highest->UpperBound();
}

// The faction's name in the game's language, as the popup shows it.
std::string FactionName(FactionSpec* spec)
{
  auto* refs = spec->IdRefs();
  return refs ? LocaleUtilities::Localize("faction_name_{0}", "factions", il2cpp::Box(refs->locaId())) : std::string();
}

// A sorted copy of the factions, or null to keep the game's order. The game's own list also serves other screens, so
// it is left as it is.
il2cpp::List<FactionsData*>* SortedFactionReputation(FactionsDataCollection* factions)
{
  auto*         source = factions ? factions->list() : nullptr;
  const int32_t count  = source ? source->Count() : 0;
  auto*         sorted = count > 0 ? source->GetRange(0, count) : nullptr;
  if (!sorted)
    return nullptr;
  std::vector<faction_order::Entry> entries;
  for (auto* faction : *source) {
    auto* spec = faction ? faction->Spec() : nullptr;
    if (!spec)
      return nullptr;
    const bool complete = FactionReputationComplete(faction);
    entries.push_back({spec->Id(), spec->SortingIndex(), complete, complete ? FactionName(spec) : std::string(),
                       static_cast<int32_t>(entries.size())});
  }
  faction_order::Sort(entries);
  int32_t index = 0;
  for (const auto& entry : entries)
    sorted->Set(index++, (*source)[entry.index]);
  return sorted;
}

// The popup takes any IList, so it shows the sorted List as it would the game's ReadOnlyCollection.
void UIManager_ShowFactionComparisonListViewController_Hook(auto original, UIManager* _this, il2cpp::Object* factions)
{
  il2cpp::Object* sorted = Config::Get().ui.sort_faction_reputation
                               ? SortedFactionReputation(reinterpret_cast<FactionsDataCollection*>(factions))
                               : nullptr;
  original(_this, sorted ? sorted : factions);
}

bool InstallFactionReputation()
{
  il2cpp::HookSet hooks("FactionReputation");
  IL2CPP_STAGE(hooks, UIManager::Class::Method("ShowFactionComparisonListViewController", 1),
               UIManager_ShowFactionComparisonListViewController_Hook);
  return hooks.Commit();
}

bool InstallGiftsAutoOpen()
{
  using Scroller = ShopListScrollerViewController::Class;
  il2cpp::HookSet hooks("GiftsAutoOpen");
  IL2CPP_STAGE(hooks, Scroller::Method("AboutToShow"), ShopListScrollerViewController_AboutToShow_Hook);
  IL2CPP_STAGE(hooks, Scroller::Method("AboutToHide"), ShopListScrollerViewController_AboutToHide_Hook);
  IL2CPP_STAGE(hooks, Scroller::Method("UpdateDrawer"), ShopListScrollerViewController_UpdateDrawer_Hook);
  return hooks.Commit();
}

bool InstallShopLimits()
{
  il2cpp::HookSet hooks("ShopLimits");
  IL2CPP_STAGE(hooks, InventoryUseRowWidget::Class::Method("SetWidgetData", 0),
               InventoryUseRowWidget_SetWidgetData_Hook);
  IL2CPP_STAGE(hooks, BundleDataWidget::Class::Method("OnActionButtonPressedCallback"),
               BundleDataWidget_OnActionButtonPressedCallback_Hook);
  return hooks.Commit();
}

// The reveal sequence and the first-popup limit share the crash-fix group they were introduced with.
bool InstallSkipRevealSequence()
{
  il2cpp::HookSet hooks("SkipRevealSequence");
  IL2CPP_STAGE(hooks, ShopSceneManager::Class::Method("ShouldShowRevealSequence"),
               ShopSceneManager_ShouldShowRevealSequence_Hook);
  IL2CPP_STAGE(hooks, ShopSceneManager::Class::Method("ShouldSkipChestSummary", 1),
               ShopSceneManager_ShouldSkipChestSummary_Hook);
  IL2CPP_STAGE(hooks, ShopSceneManager::Class::Method("ShowPlcOfferPopup", 0), ShopSceneManager_ShowPlcOfferPopup_Hook);
  IL2CPP_STAGE(hooks, InterstitialViewController::Class::Method("AboutToShow", 0),
               InterstitialViewController_AboutToShow_Hook);
  return hooks.Commit();
}

bool InstallArtifactExchange()
{
  il2cpp::HookSet hooks("ArtifactExchange");
  IL2CPP_STAGE(hooks, InventoryUsePopupViewController::Class::Method("OnDidBindCanvasContext", 0),
               InventoryUsePopupViewController_OnDidBindCanvasContext_Hook);
  return hooks.Commit();
}
} // namespace

std::optional<int32_t> SpeedupPopupJob()
{
  if (!ShownOneClickSpeedup())
    return std::nullopt;
  auto* context = unity::Newest<InventoryUsePopupViewController>()->CanvasContext();
  auto* job     = context ? context->ActionableJob() : nullptr;
  return job ? std::optional(job->Id()) : std::nullopt;
}

// Uses the same button as a normal click, including its confirmation flow.
bool PressOneClickSpeedup()
{
  auto* widget   = ShownOneClickSpeedup();
  auto* listener = widget ? widget->semaphoreButtonListener() : nullptr;
  if (!widget || !widget->Interactable() || !listener || !listener->isActiveAndEnabled())
    return false;
  listener->Press();
  return true;
}

// The primary action presses the speedup popup's one-click button.
bool SpeedupShortcuts()
{
  if (!Shortcut::IsDown(Action::kActionPrimary) || !ShownOneClickSpeedup())
    return false;
  PressOneClickSpeedup();
  // Consume the press even while unavailable, so it cannot command a fleet behind the popup.
  return true;
}

const Feature kGiftsAutoOpen{"GiftsAutoOpen", &Config::Patches::giftsbulkclaimhooks, InstallGiftsAutoOpen};
const Feature kShopLimits{"ShopLimits", &Config::Patches::miscpatches, InstallShopLimits};
const Feature kSkipRevealSequence{"SkipRevealSequence", &Config::Patches::tempcrashfixes, InstallSkipRevealSequence};
const Feature kArtifactExchange{"ArtifactExchange", &Config::Patches::artifactexchangehooks, InstallArtifactExchange};
const Feature kFactionReputation{"FactionReputation", &Config::Patches::factionreputationhooks,
                                 InstallFactionReputation};
