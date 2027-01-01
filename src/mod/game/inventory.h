#pragma once

// The inventory, its use and purchase popups, and the shop and gift screens.

#include "server.h"
#include "ui.h"

#include <il2cpp/il2cpp.h>
#include <unity/core.h>

#include <cstdint>
#include <string>
#include <string_view>

struct InterstitialViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Interstitial", "InterstitialViewController">;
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

struct Bundle : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Content", "Bundle">;

  int64_t BundleId()
  { return Get<"BundleId", int64_t>(); }
  // Digit.Prime.Shop.BundleType, a struct wrapping the type's number, which picks the name's locale text. Only passed
  // back to the game.
  struct Type {
    int32_t value;
  };
  Type BundleType()
  { return Get<"BundleType", Type>(); }
};

// Digit.Prime.Shop.BundleType's own lookup, from the text a response carries (such as "virtual") to the type.
struct BundleTypes {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.Prime.Shop", "BundleType">;

  static Bundle::Type FromKey(std::string_view key)
  { return {Class::Call<"KeyToValue", int32_t>(il2cpp::NewString(key))}; }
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
  // An offer's name in the game's language, or empty when the texts are not loaded yet.
  static std::string Name(Bundle::Type bundle_type, int64_t bundle_id)
  {
    auto* settings = SharedSettings();
    auto* context  = settings ? settings->GetNameContext(bundle_type) : nullptr;
    return context ? LocaleUtilities::Localize(
                         context->Identifier(), context->Category(),
                         reinterpret_cast<Il2CppObject*>(il2cpp::NewString(std::to_string(bundle_id))))
                   : std::string{};
  }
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

// Shows the shop's reveal sequences and offer popups. Only hooked.
using ShopSceneManager = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Shop", "ShopSceneManager">;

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
