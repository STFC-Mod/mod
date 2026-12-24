#pragma once

// The Exocomps screen (Digit.Prime.Consumable): the slots, and the owned exocomps that fit the selected slot.

#include "server.h"
#include "ui.h"

#include <il2cpp/il2cpp.h>

#include <cstdint>

struct ConsumableLocaleSettings : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Consumable", "ConsumableLocaleSettings">;

  // The exocomp name, with one {0} slot.
  LocaleTextContext* ConsumableNameIdentifierContext()
  { return Get<"ConsumableNameIdentifierContext", LocaleTextContext*>(); }
};

struct ConsumableManager {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Consumable", "ConsumableManager">;

  // The buff's value at the player's level, which fills the {0} slot of the exocomp's name, as in "+{0}% Damage".
  static double GetConsumableBuffRankedValueAtPlayerLevel(ConsumableSpec* spec)
  { return Class::Call<"GetConsumableBuffRankedValueAtPlayerLevel", double>(spec); }
};

// The right-hand panel of the Exocomps screen: the selected slot's category, the store button and the owned exocomps.
struct ConsumableItemsViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Consumable", "ConsumableItemsViewController">;

  BaseListContainer* inventoryItemList()
  { return Field<"_inventoryItemList", BaseListContainer*>(); }
  // The selected slot's category, the header's title.
  TextLocalizer* selectedCategoryText()
  { return Field<"_selectedCategoryText", TextLocalizer*>(); }
  // The red Clear button left of the store button. It stays active while hidden, faded out by its parent's CanvasGroup.
  unity::Component* clearSlotButton()
  { return Field<"_clearSlotButton", unity::Component*>(); }
  unity::Component* storeButton()
  { return Field<"_storeButton", unity::Component*>(); }
  ConsumableLocaleSettings* consumableLocaleSettings()
  { return Field<"_consumableLocaleSettings", ConsumableLocaleSettings*>(); }
  int32_t selectedSlotIndex()
  { return Field<"_selectedSlotIndex", int32_t>(); }

  // Fills the owned exocomp list for the slot at `index`.
  void UpdateInventoryItemsForSelectedSlotIndex(int32_t index)
  { Call<"UpdateInventoryItemsForSelectedSlotIndex">(index); }
};
