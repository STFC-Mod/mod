#pragma once

// The inventory, its use and purchase popups, and the shop and gift screens.

#include "server.h"
#include "ui.h"

#include <il2cpp/il2cpp.h>
#include <unity/core.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

struct InterstitialViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Interstitial", "InterstitialViewController">;
};

// Shows the daily login streak popup when a game session starts.
struct LoginStreakManager : MonoSingleton<LoginStreakManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.LoginStreak", "LoginStreakManager">;

  // The level check the shop's bulk claims share with the login streak.
  bool IsUserAboveOpsLevel()
  { return Call<"IsUserAboveOpsLevel", bool>(); }
};

// The context of a use, purchase or donation popup.
struct InventoryForPopup : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Inventories", "InventoryForPopup">;

  int64_t MaxItemsToUse()
  { return Get<"MaxItemsToUse", int64_t>(); }
  void SetMaxItemsToUse(int64_t value)
  { Set<"MaxItemsToUse">(value); }
  bool IsDonationUse()
  { return Get<"IsDonationUse", bool>(); }
  int64_t AmountOwned()
  { return Get<"AmountOwned", int64_t>(); }
  bool IsChestPurchase()
  { return Get<"IsChestPurchase", bool>(); }
};

struct InventoryUseRowWidget : Widget<InventoryForPopup> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Inventories", "InventoryUseRowWidget">;
};

struct InventoryUsePopupContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Inventories", "InventoryUsePopupContext">;

  // The job a speedup popup is for; null for other uses.
  Job* ActionableJob()
  { return Get<"ActionableJob", Job*>(); }
};

// The use popup, which also exchanges artifact shards.
struct InventoryUsePopupViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Inventories", "InventoryUsePopupViewController">;

  InventoryUsePopupContext* CanvasContext()
  { return Get<"CanvasContext", InventoryUsePopupContext*>(); }
  GenericButtonWidget* oneClickSpeedupButton()
  { return Field<"_oneClickSpeedupButton", GenericButtonWidget*>(); }

  // Only artifact bulk conversion uses this button, not the inventory entry button or single exchanges.
  unity::Component* convertAllButton()
  { return Field<"_convertAllButton", unity::Component*>(); }
};

// An inventory-style list's items. Sort builds the shown list from the sorted copy, through the list's filter, then
// groups it and tells the list to regenerate.
struct InventorySectionContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Inventories", "InventorySectionContext">;

  // The items Sort filters and sorts into the shown list. The client's field names for the two lists do not say
  // which is which, so the properties are used.
  il2cpp::List<InventoryItem*>* UnsortedInventoryItemList()
  { return Get<"UnsortedInventoryItemList", il2cpp::List<InventoryItem*>*>(); }
  void Sort()
  { Call<"Sort">(); }
};

// Also the base of the officer roster and the other inventory-style lists.
struct InventoryListViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Inventories", "InventoryListViewController">;

  InputFieldWidget* inputField()
  { return Field<"_inputField", InputFieldWidget*>(); }
  // Controls that can sit left of the search box: the Officers screen's total officer level, and the store button.
  unity::Behaviour* totalOfficerLevelWidget()
  { return Field<"_totalOfficerLevelWidget", unity::Behaviour*>(); }
  unity::Behaviour* storeButton()
  { return Field<"_storeButon", unity::Behaviour*>(); }
  InventorySectionContext* CanvasContext()
  { return Get<"CanvasContext", InventorySectionContext*>(); }
};

// The Officers screen's items. Its Sort applies the funnel filter, then sorts as the base does.
struct OfficerInventorySectionContext : InventorySectionContext {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Officers", "OfficerInventorySectionContext">;
};

// The Officers screen's list of officers.
struct OfficerRosterViewController : InventoryListViewController {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Inventories", "OfficerRosterViewController">;
};

// The ship construction screen's list of hulls.
struct ShipConstructionInventoryListViewController : InventoryListViewController {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "ShipConstructionInventoryListViewController">;
};

// Digit.Prime.Shop.BundleState, a struct around the state's number: whether an offer is Ready, Expired, Locked,
// Unavailable or Hidden. The client keeps it current for every offer it has loaded.
struct BundleState {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.Prime.Shop", "BundleState">;

  int32_t value;

  static BundleState Ready()
  { return Class::Field<"Ready", BundleState>(); }
  // Not shown to the player, such as an offer that another one stands in for.
  static BundleState Hidden()
  { return Class::Field<"Hidden", BundleState>(); }
  std::string Name() const
  { return il2cpp::ToUtf8(Class::Call<"ValueToKey", Il2CppString*(int32_t)>(value)); }
};

struct Bundle : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Content", "Bundle">;

  int64_t BundleId()
  { return Get<"BundleId", int64_t>(); }
  // The faction whose store sells the offer; its saved bulk selection is kept under this id.
  int64_t FactionsID()
  { return Get<"FactionsID", int64_t>(); }
  BundleState CurrentState()
  { return Get<"CurrentState", BundleState>(); }
  // Whether the offer is neither expired nor held back by an unmet requirement, such as a territory service.
  bool IsReady()
  { return CurrentState().value == BundleState::Ready().value; }
  // Whether the player can select the offer in the bulk header.
  bool IsEligibleForBulkSelection()
  { return Get<"IsEligibleForBulkSelection", bool>(); }
  bool HasActiveCooldown()
  { return Get<"HasActiveCooldown", bool>(); }
  // Purchases left before the limit, or -1 without one.
  int32_t PurchasesRemaining()
  { return Get<"PurchasesRemaining", int32_t>(); }
  // Digit.Prime.Shop.BundleType, a struct wrapping the type's number, which picks the name's locale text. Only passed
  // back to the game.
  struct Type {
    int32_t value;
  };
  Type BundleType()
  { return Get<"BundleType", Type>(); }
};

// A store card's data: the offer, and the bucket it came from.
struct BundleContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop", "BundleContext">;

  // A property in current clients; older ones had a readonly field.
  ::Bundle* Bundle()
  { return Get<"Bundle", ::Bundle*>(); }
};

// Item texts. GetNameContext gives the context of any item's name.
struct InventoryItemLocaleSettings : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "", "InventoryItemLocaleSettings">;

  static InventoryItemLocaleSettings* SharedSettings()
  { return Class::Get<"SharedSettings", InventoryItemLocaleSettings*>(); }
  // `context`, when given, is filled instead of a new one.
  LocaleTextContext* GetNameContext(InventoryItem* item, bool short_version, LocaleTextContext* context = nullptr)
  { return Call<"GetNameContext", LocaleTextContext*>(item, short_version, context); }
};

// Digit.Client.Sorting.SelectableListData<InventoryItem>, a struct held inline: the techs as given, and the copy that
// the dropdown filters and sorts and the grid shows.
struct ForbiddenTechListData {
  il2cpp::List<InventoryItem*>* rawList;
  il2cpp::List<InventoryItem*>* sortedList;
  Il2CppObject*                 readonlyList;
  int32_t                       currentIndex;
  int32_t                       lastMovementDirection;
  Il2CppObject*                 comparer;
  unity::DateTime               expiryTime;
};

// The Forbidden Tech screen's data. Sort fills the grid's list from the techs the dropdown keeps.
struct ForbiddenTechManagementContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ForbiddenTechs", "ForbiddenTechManagementContext">;

  ForbiddenTechListData forbiddenTechList()
  { return Field<"_forbiddenTechList", ForbiddenTechListData>(); }
  void SetCurrentIndex(int32_t index)
  { Call<"SetCurrentIndex">(index); }
};

// The Forbidden Tech screen's texts. A tech's name takes its loca id as the parameter.
struct ForbiddenTechLocaleSettings : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "", "ForbiddenTechLocaleSettings">;

  LocaleTextContext* forbiddenTechNameContext()
  { return Field<"_forbiddenTechNameContext", LocaleTextContext*>(); }
};

// The Forbidden Tech and Chaos Tech screen: the owned techs, sorted by the dropdown at the top right.
struct ForbiddenTechManagementViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ForbiddenTechs", "ForbiddenTechManagementViewController">;

  ForbiddenTechLocaleSettings* localeSettings()
  { return Field<"_localeSettings", ForbiddenTechLocaleSettings*>(); }
  // The tech grid; its data are InventoryItems.
  BaseListContainer* forbiddenTechList()
  { return Field<"_forbiddenTechList", BaseListContainer*>(); }
  SortWidgetReborn* sortWidget()
  { return Field<"_sortWidget", SortWidgetReborn*>(); }
  // Sorts the techs and regenerates the grid.
  void SortAndRegenerateList()
  { Call<"SortAndRegenerateList">(); }
};

// The store's texts. A card's name is the name context for its bundle's type, with the bundle id as its parameter.
struct BundleDataLocaleSettings : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "", "BundleDataLocaleSettings">;

  static BundleDataLocaleSettings* SharedSettings()
  { return Class::Get<"SharedSettings", BundleDataLocaleSettings*>(); }
  LocaleTextContext* GetNameContext(Bundle::Type bundle_type)
  { return Call<"GetNameContext", LocaleTextContext*>(bundle_type); }
};

// Digit.Client.Serialization.OverridableBool: the serialized flag and the runtime override.
struct OverridableBool {
  bool serialized, current, modified;
};

struct TooltipTrigger : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.Tooltip", "TooltipTrigger">;

  // Every appearance field, so a trigger added beside this one looks and loads the same.
  void CopyAppearance(TooltipTrigger* source)
  {
    SetField<"_showHeader">(source->Field<"_showHeader", OverridableBool>());
    SetField<"_header">(source->Field<"_header", LocaleTextContext*>());
    SetField<"_showDescription">(source->Field<"_showDescription", OverridableBool>());
    SetField<"_description">(source->Field<"_description", LocaleTextContext*>());
    SetField<"_overrideLocale">(source->Field<"_overrideLocale", bool>());
    SetField<"_anchorOverride">(source->Field<"_anchorOverride", int32_t>()); // TooltipAnchor
    SetField<"_sizeOverride">(source->Field<"_sizeOverride", unity::Vector2>());
    SetField<"_positionOverrideTarget">(source->Field<"_positionOverrideTarget", unity::Transform*>());
    SetField<"_positionOverrideOffset">(source->Field<"_positionOverrideOffset", unity::Vector2>());
    SetField<"_isInteractable">(source->Field<"_isInteractable", bool>());
    SetField<"<DescriptionOverrideText>k__BackingField">(
        source->Field<"<DescriptionOverrideText>k__BackingField", Il2CppString*>());
    SetField<"_loader">(source->Field<"_loader", il2cpp::Object*>());
  }
};

// A tooltip trigger with action buttons, such as VIEW RESEARCH.
struct TooltipActionTrigger : TooltipTrigger {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.Tooltip", "TooltipActionTrigger">;
};

// The tooltip on an inventory or shop item. Refresh writes the item into `_tooltipTrigger` and sets up the actions on
// `_tooltipActionTrigger`, labelled from its action locale assets, when it has one.
struct InventoryTooltipTriggerWidget : unity::Component {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Inventories", "InventoryTooltipTriggerWidget">;

  TooltipTrigger* tooltipTrigger()
  { return Field<"_tooltipTrigger", TooltipTrigger*>(); }
  TooltipActionTrigger* tooltipActionTrigger()
  { return Field<"_tooltipActionTrigger", TooltipActionTrigger*>(); }
  il2cpp::Object* searchActionLocaleSetting()
  { return Field<"_searchActionLocaleSetting", il2cpp::Object*>(); }
  // Shows the tooltip through `action`, with the action locale assets of `source`.
  void UseActionTrigger(TooltipActionTrigger* action, InventoryTooltipTriggerWidget* source)
  {
    SetField<"_tooltipTrigger">(action);
    SetField<"_tooltipActionTrigger">(action);
    SetField<"_actionLocaleSetting">(source->Field<"_actionLocaleSetting", il2cpp::Object*>());
    SetField<"_searchActionLocaleSetting">(source->searchActionLocaleSetting());
    SetField<"_settings">(source->Field<"_settings", il2cpp::Object*>());
  }
  // Private, and only its own methods can reach it, so the widget's bind path sets up the actions; which of its
  // methods calls it is not visible in the metadata.
  void SetupActionTooltipTrigger()
  { Call<"SetupActionTooltipTrigger">(); }
  void Refresh()
  { Call<"Refresh">(); }
};

// A shop offer.
struct BundleDataWidget : Widget<Bundle> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop", "BundleDataWidget">;

  // ItemState flags; only the one the mod reads is named.
  static constexpr int32_t kCooldownTimerOn = 16384;

  int32_t currentState()
  { return Field<"_currentState", int32_t>(); }
  InventoryTooltipTriggerWidget* invTooltip()
  { return Field<"_invTooltip", InventoryTooltipTriggerWidget*>(); }
  // The list showing the card. OnDidBindContext sets it after the card's tooltip is bound.
  il2cpp::Object* scrollerController()
  { return Field<"_scrollerController", il2cpp::Object*>(); }

  void AuxViewButtonPressedHandler()
  { Call<"AuxViewButtonPressedHandler">(); }
};

struct DrawerContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Prime.SharedFeatures.Scripts.UI.Widgets", "DrawerContext">;

  bool Enabled()
  { return Field<"Enabled", bool>(); }
};

struct DrawerWidget : Widget<DrawerContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Prime.SharedFeatures.Scripts.UI.Widgets", "DrawerWidget">;

  void OnOpenButtonClicked()
  { Call<"OnOpenButtonClicked">(); }
};

// A recycling list. Scrolling calls OnValueChangedCallback, which binds the cards in view.
struct SmartScrollerBase : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "SmartScrollerBase">;

  // Regenerated content can spawn its cards over several frames.
  bool Spawning()
  {
    return Field<"_regeneratingContent", bool>() || Field<"_spawnerCoroutine", il2cpp::Object*>()
           || Field<"_dataHeldWhilstInitializing", il2cpp::Object*>();
  }
  // Binds the cards in view again, as a scroll to where the list already is would.
  void Rebind()
  { Call<"OnValueChangedCallback">(Get<"NormalizedPosition", unity::Vector2>()); }
};

// The gifts screen; its selection drawer holds bulk claim.
struct ShopListScrollerViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop", "ShopListScrollerViewController">;

  DrawerWidget* selectionDrawerWidget()
  { return Field<"_selectionDrawerWidget", DrawerWidget*>(); }
  SmartScrollerBase* smartScroller()
  { return Field<"_smartScroller", SmartScrollerBase*>(); }
  // The card grid; its data are BundleContexts.
  BaseListContainer* bundleScroller()
  { return Field<"_bundleScroller", BaseListContainer*>(); }
  // Sorts the store's offers again and regenerates the cards; `instant` skips their entry animation.
  void RegenerateSortedBundles(bool instant)
  { Call<"RegenerateSortedBundles">(instant); }
};

// The Alliance Games screen's context. It wraps the shop's context and keeps the store's currency list.
struct AllianceGamesSectionContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Alliances.Games", "AllianceGamesSectionContext">;

  bool HasBundles()
  { return !Get<"IsFetchingBundlesInProgress", bool>() && Get<"BundlesCount", int32_t>() > 0; }
  // Rebuilds the currency list from the store's bundles.
  void UpdateStoreCurrency()
  { Call<"UpdateStoreCurrency">(); }
};

// Its OnContextUpdatedEventCallback override is empty, so it does none of the regular store's context handling.
struct AllianceGamesStoreScrollerViewController : ShopListScrollerViewController {
  using Class =
      il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Alliances.Games", "AllianceGamesStoreScrollerViewController">;

  AllianceGamesSectionContext* AllianceGamesContext()
  { return Get<"AllianceGamesContext", AllianceGamesSectionContext*>(); }
};

// Digit.Prime.Shop.ShopCategory, a struct around one int32 like EventCategories; ids of 0 or less are no category.
struct ShopCategoryId {
  int32_t value;
};

// ShopCategory's static members: ids are registered at runtime under lowercase keys such as "refining_materials",
// and some are static fields too.
struct ShopCategoryRegistry {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.Prime.Shop", "ShopCategory">;

  // The id registered under `key`, or 0 or less when there is none.
  static int32_t KeyToEnum(std::string_view key)
  { return Class::Call<"KeyToEnum", int32_t(Il2CppString*)>(il2cpp::NewString(key)); }
  static int32_t Length()
  { return Class::Get<"Length", int32_t>(); }
  static std::string IndexToKey(int32_t index)
  { return il2cpp::ToUtf8(Class::Call<"IndexToKey", Il2CppString*(int32_t)>(index)); }
  // The id in the static field `N`, or 0 when there is none.
  template <il2cpp::Name N> static int32_t Static()
  { return Class::Field<N, ShopCategoryId>().value; }
};

// Digit.Prime.Shop.ShopCategoryMask, a struct around one int64 with a bit for each category.
struct ShopCategoryMask {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.Prime.Shop", "ShopCategoryMask">;

  int64_t value;

  void Add(int32_t category)
  {
    *this =
        Class::Call<"op_Addition", ShopCategoryMask(ShopCategoryMask, ShopCategoryId)>(*this, ShopCategoryId{category});
  }
  bool Overlaps(ShopCategoryMask other) const
  { return (value & other.value) != 0; }
};

// Digit.PrimePlatform.Content.CurrencyType, a struct around one int32.
struct CurrencyTypeId {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Content", "CurrencyType">;

  int32_t value;

  // Offers bought with in-game resources, as refineries and stores sell.
  static CurrencyTypeId Virtual()
  { return Class::Field<"Virtual", CurrencyTypeId>(); }
};

// The saved bulk selections, bundle id to quantity, one set per key: the faction id in the Faction Store, and the
// ShopCategory id everywhere else.
struct BulkSelectionContainer : il2cpp::Object {
  using Class     = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop", "BulkSelectionContainer">;
  using Selection = il2cpp::Dictionary<int64_t, uint32_t>;

  // The set that was saved, without edits still being made; null when there is none.
  Selection* SavedSelection(int64_t key)
  {
    return Call<"HasSelectionForKey", bool(int64_t)>(key)
               ? Call<"GetOrAddBulkSelectionBundlesForKey", Selection*(int64_t)>(key)
               : nullptr;
  }
};

// The context behind the section the shop is showing. One is kept from startup on, so the selections are there before
// a shop screen opens.
struct ShopSectionContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop", "ShopSectionContext">;

  // Whether the player is choosing offers in the bulk header.
  bool IsInBulkSelectionMode()
  { return Get<"IsInBulkSelectionMode", bool>(); }
  ::BulkSelectionContainer* BulkSelectionContainer()
  { return Get<"BulkSelectionContainer", ::BulkSelectionContainer*>(); }
};

// Digit.PrimePlatform.Content.ShopClaimKey, a struct around the number each claim request gets.
struct ShopClaimKey {
  int64_t value;
};

// One purchase or claim request, single or bulk, from sending it until its rewards were shown.
struct ShopClaimData : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Content", "ShopClaimData">;

  enum class State : int32_t {
    Unknown    = 0,
    Purchasing = 1,
    Succeeded  = 2,
    Failed     = 3,
    Cancelled  = 4,
    Deferred   = 5,
    TimedOut   = 6,
    Abandoned  = 7,
  };

  int64_t Key()
  { return Get<"Key", ShopClaimKey>().value; }
  State RequestState()
  { return Get<"RequestState", State>(); }
  // Whether the server's answer was handed to the claim's callbacks.
  bool ResultPublished()
  { return Get<"ResultPublished", bool>(); }
};

struct ShopClaimsDataContainer : il2cpp::Object {
  using Class =
      il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Content", "ShopClaimsDataContainer">;

  int32_t ActiveCount()
  {
    auto* claims = Field<"_activeClaims", il2cpp::Dictionary<ShopClaimKey, ShopClaimData*>*>();
    return claims ? claims->Count() : 0;
  }
  // The running claim with this key, that buys this bundle, or that placed this order; null when there is none.
  ShopClaimData* Active(int64_t key)
  {
    ShopClaimData* claim = nullptr;
    Call<"TryGetActiveClaim", bool(ShopClaimKey, ShopClaimData*&)>(ShopClaimKey{key}, claim);
    return claim;
  }
  ShopClaimData* ActiveForBundle(int64_t bundle_id)
  {
    ShopClaimData* claim = nullptr;
    Call<"TryGetActiveClaimByBundleId", bool(int64_t, ShopClaimData*&)>(bundle_id, claim);
    return claim;
  }
  ShopClaimData* ActiveForOrder(Il2CppString* order_id)
  {
    ShopClaimData* claim = nullptr;
    Call<"TryGetClaimByOrderId", bool(Il2CppString*, ShopClaimData*&)>(order_id, claim);
    return claim;
  }
};

struct ShopClaimsService : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Content", "ShopClaimsService">;

  ShopClaimsDataContainer* dataContainer()
  { return Field<"_dataContainer", ShopClaimsDataContainer*>(); }
};

// Holds the game's only List<uint> outside its UI code, whose class a bulk purchase's quantities need.
struct AllianceGamesDataContainer : il2cpp::Object {
  using Class =
      il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Content", "AllianceGamesDataContainer">;

  static il2cpp::List<uint32_t>* NewUintList()
  {
    return static_cast<il2cpp::List<uint32_t>*>(
        il2cpp::NewForField<AllianceGamesDataContainer, "_visitedCategories">());
  }
};

// The server's settings for the client.
struct FeaturesConfig : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Models", "FeaturesConfig">;

  int32_t RefineSelectionMaxBundlesPerBatch()
  { return Field<"RefineSelectionMaxBundlesPerBatch", int32_t>(); }
};

struct PlatformConfig : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Models", "PlatformConfig">;

  ::FeaturesConfig* FeaturesConfig()
  { return Field<"FeaturesConfig", ::FeaturesConfig*>(); }
};

struct GameSettingsManager : MonoSingleton<GameSettingsManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "GameSettingsManager">;

  // The most offers one bulk claim request may hold; 0 for no limit.
  int32_t MaxBundlesPerBulkClaim()
  {
    auto* platform = Get<"PlatformConfig", PlatformConfig*>();
    auto* features = platform ? platform->FeaturesConfig() : nullptr;
    return features ? features->RefineSelectionMaxBundlesPerBatch() : 0;
  }
};

// CallbackContainer<T>, a request's callbacks, read on its runtime class.
struct CallbackContainer : il2cpp::Object {
  // CallbackErrorHandling.HandleError: the caller deals with a failure, so the client shows no error of its own.
  void HandleErrors()
  { SetField<"_callbackErrorHandling">(int32_t{2}); }
};

// Keeps the offers the client fetched.
struct ShopService : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Content", "ShopService">;

  // What a purchase does to the categories it bought from. Fetching them ends it.
  void MarkCategoriesOutdated(ShopCategoryMask categories)
  { Call<"MarkCategoriesOutdated", void(ShopCategoryMask)>(categories); }
};

// Shows the shop's reveal sequences, offer popups and chest summaries, and holds the bulk selections.
struct ShopSceneManager : MonoSingleton<ShopSceneManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop", "ShopSceneManager">;

  bool GameSessionStarted()
  { return Field<"_isGameSessionStarted", bool>(); }
  bool IsServiceOutdated()
  { return Get<"IsServiceOutdated", bool>(); }
  // Those whose cached offers a purchase made stale. Only fetching them clears them here, while any fetch at all
  // resets IsServiceOutdated.
  ShopCategoryMask OutdatedCategories()
  { return Get<"OutdatedCategories", ShopCategoryMask>(); }
  // Null until the game has asked for it.
  ShopService* Service()
  { return Field<"_shopServiceCache", CachedShopService>().cached_service; }
  // The section context currently driving the shop UI.
  ShopSectionContext* mainContext()
  { return Field<"_mainContext", ShopSectionContext*>(); }

  // The server's switch for bulk claims in the stores; refineries ignore it.
  bool IsBulkClaimFeatureDisabled()
  { return Call<"IsBulkClaimFeatureDisabled", bool>(); }
  // Whether the category offers bulk claims now.
  bool IsBulkHeaderEnabled(int32_t category)
  { return Call<"IsBulkHeaderEnabled", bool(ShopCategoryId)>(ShopCategoryId{category}); }

  // The client keeps one bulk-selection snapshot per shop area, and its public loader restores at most one of them
  // per save epoch. The two private helpers load and resolve one area's snapshot; both are safe to repeat.
  void TryLoadPlayerBulkSelectionList(int32_t section)
  { Call<"TryLoadPlayerBulkSelectionList", void(int32_t)>(section); }
  bool HasPersistedBulkSelectionLoader()
  { return HasMethod<void(int32_t)>("LoadBulkSelectionFromPersistentPrefs"); }
  void LoadPersistedBulkSelection(int32_t section)
  { Call<"LoadBulkSelectionFromPersistentPrefs", void(int32_t)>(section); }
  void ResolvePendingBulkSelection()
  { Call<"TryResolvePendingBulkSelection">(); }
  // The preference that stores the snapshot, a list of "bundle id:quantity".
  Il2CppString* BulkSelectionPrefsKey(int32_t section)
  { return Call<"GetPersistentPrefsKey", Il2CppString*(int32_t)>(section); }
  bool IsRefineryCategory(int32_t category)
  { return Call<"IsRefineryCategory", bool(ShopCategoryId)>(ShopCategoryId{category}); }
  // The offer if the client has it loaded, or null.
  Bundle* LoadedBundle(int64_t id)
  {
    Bundle* bundle = nullptr;
    return Call<"TryGetBundle", bool(int64_t, Bundle*&)>(id, bundle) ? bundle : nullptr;
  }

  // The category's offers, or null when they were never fetched.
  il2cpp::List<Bundle*>* CachedBundles(int32_t category)
  { return Call<"GetBundlesFromCache", il2cpp::List<Bundle*>*(ShopCategoryId)>(ShopCategoryId{category}); }
  ShopCategoryMask FetchesInProgress()
  { return Call<"GetFetchCategoriesInProgress", ShopCategoryMask()>(); }
  // Asks the server for the offers of `categories`. A request overlapping one in progress is refused, so wait for
  // that first. The callbacks object only carries the class the client expects: FetchesInProgress tells the end.
  void FetchBundles(ShopCategoryMask categories)
  {
    static const auto method    = Class::Method("FetchBundles", 4);
    auto*             callbacks = static_cast<CallbackContainer*>(il2cpp::NewForParameter(method, 2));
    if (!callbacks)
      return;
    callbacks->HandleErrors();
    Call<"FetchBundles", void(CurrencyTypeId, ShopCategoryMask, CallbackContainer*, int32_t)>(CurrencyTypeId::Virtual(),
                                                                                              categories, callbacks, 0);
  }

  // PlatformError.ReponseCodes: none of the offers in a request can be bought ("No valid orders").
  static constexpr int32_t kNoValidOrders = 14;
  // TransactionResult of a purchase that failed.
  static constexpr int32_t kPaymentTaken    = 2;
  static constexpr int32_t kPaymentNotTaken = 4;

  // The resources left while a batch is put together. CanPurchaseBundle fills it and takes each accepted offer's
  // cost off, so offers sharing a resource are not all counted as affordable.
  static il2cpp::Object* NewResourceBudget()
  {
    static const auto method = Class::Method("CanPurchaseBundle", 4);
    if (!method || !method.Info()->parameters)
      return nullptr;
    return il2cpp::NewInstance(il2cpp_class_from_type(method.Info()->parameters[2]));
  }
  bool CanPurchaseBundle(Bundle* bundle, uint32_t quantity, il2cpp::Object* budget)
  {
    int32_t reason = 0; // UnpurchaseableBundleReason
    return Call<"CanPurchaseBundle", bool(Bundle*, uint32_t, il2cpp::Object*, int32_t&)>(bundle, quantity, budget,
                                                                                         reason);
  }
  static il2cpp::List<Bundle*>* NewBundleList()
  { return static_cast<il2cpp::List<Bundle*>*>(il2cpp::NewForField<ShopSceneManager, "_categoryBundles">()); }
  // Buys every listed offer in one request, as the bulk header does. False when nothing was sent.
  bool TryPurchaseMultipleBundles(il2cpp::List<Bundle*>* bundles, il2cpp::List<uint32_t>* quantities)
  { return Call<"TryPurchaseMultipleBundles", bool>(bundles, quantities); }

  // The claim requests in progress, or null.
  ShopClaimsDataContainer* Claims()
  {
    auto* service = CallOnField<"_shopClaimsServiceCache", CachedClaimsService, "get_Service", ShopClaimsService*>();
    return service ? service->dataContainer() : nullptr;
  }

private:
  // CachedService<ShopService> and CachedService<ShopClaimsService>: structs around the service, empty until something
  // asks for it.
  struct CachedShopService {
    ShopService* cached_service;
  };
  struct CachedClaimsService {
    ShopClaimsService* cached_service;
  };
};

// The Independent Archive.
struct MuseumManager : MonoSingleton<MuseumManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Museum", "MuseumManager">;

  il2cpp::List<Bundle*>* ClaimableBundles()
  { return Call<"GetClaimableBundles", il2cpp::List<Bundle*>*>(); }
  void ClaimAllBundles()
  { Call<"ClaimAllBundles">(); }
};

// The offers of the Syndicate, which the client calls loyalty.
struct LoyaltyBundles : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Loyalty", "LoyaltyBundles">;

  // The free daily reward, also while it is on cooldown; null when the server sent none.
  Bundle* DailyPointsBundle()
  { return Get<"DailyPointsBundle", Bundle*>(); }
};

struct LoyaltyManager : MonoSingleton<LoyaltyManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Loyalty", "LoyaltyManager">;

  // Requests the offers when they have not been fetched yet.
  LoyaltyBundles* GetLoyaltyBundles()
  { return Call<"GetLoyaltyBundles", LoyaltyBundles*>(); }
  void RequestLatestLoyaltyBundles()
  { Call<"RequestLatestLoyaltyBundles">(); }
  bool isRequestInProgress()
  { return Field<"_isRequestInProgress", bool>(); }
  // False until the offers were requested, and again once a request failed.
  bool hasValidPreviousRequest()
  { return Field<"_hasValidPreviousRequest", bool>(); }
  // The Operations level that unlocks the Syndicate.
  int32_t MinPlayerLevel()
  { return Get<"MinPlayerLevel", int32_t>(); }
};

// The deep link the Gifts shortcut follows, read on its runtime class: it names the shop category Gifts opens.
struct ShopDeepLink : il2cpp::Object {
  // The Gifts shortcut's link, or null.
  static ShopDeepLink* Gifts()
  {
    auto* shortcuts = ShortcutsManager::Instance();
    return shortcuts ? shortcuts->Field<"_giftsDeepLink", ShopDeepLink*>() : nullptr;
  }
  il2cpp::Object* bundleGroupConfig()
  { return Field<"_bundleGroupConfig", il2cpp::Object*>(); }
  int32_t bundleGroupConfigIndex()
  { return Field<"_bundleGroupConfigIndex", int32_t>(); }
  // The category of the link's selected bundle group, or 0 when it cannot be read. The groups are a struct array
  // whose first field is the category.
  int32_t SelectedCategory()
  {
    auto*   list     = bundleGroupConfig();
    auto*   groups   = list ? list->Field<"_bundleGroupConfigs", il2cpp::Array<std::byte>*>() : nullptr;
    int32_t category = 0;
    return il2cpp::ReadStructElement(groups, bundleGroupConfigIndex(), category) ? category : 0;
  }
};

// The forbidden tech inventory tiles and the large selected-item panel.
struct ForbiddenTechInventoryItemWidget : Widget<InventoryItem> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ForbiddenTechs", "ForbiddenTechInventoryItemWidget">;

  // ForbiddenTechInventoryItemWidget.WidgetType.
  enum class Type : int32_t {
    ScrollerEntry = 0,
    LargeShowcase = 1,
  };

  Type widgetType()
  { return Field<"_widgetType", Type>(); }
  // SmartScroller
  unity::Component* buffListScroller()
  { return Field<"_buffListScroller", unity::Component*>(); }
  TextLocalizer* name()
  { return Field<"_name", TextLocalizer*>(); }
};
