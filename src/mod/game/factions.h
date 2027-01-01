#pragma once

// The factions, the player's reputation with them, and the faction store's reputation popup.

#include "app.h"
#include "mining.h"
#include "server.h"

#include <il2cpp/il2cpp.h>

#include <cstdint>

struct FactionTier : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "FactionSpec/Types/Tier">;

  int64_t UpperBound()
  { return Get<"UpperBound", int64_t>(); }
};

struct FactionSpec : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "FactionSpec">;

  int64_t Id()
  { return Get<"Id", int64_t>(); }
  // The faction store sorts its tabs by this.
  int32_t SortingIndex()
  { return Get<"SortingIndex", int32_t>(); }
  ::IdRefs* IdRefs()
  { return Get<"IdRefs", ::IdRefs*>(); }
};

struct FactionsData : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "FactionsData">;

  // Null for the store's banner tabs, which are not factions.
  FactionSpec* Spec()
  { return Get<"Spec", FactionSpec*>(); }
  ResourceData* Points()
  { return Get<"Points", ResourceData*>(); }
  // False until the server has sent a standing, which CurrentTierSpec needs.
  bool Discovered()
  { return Get<"Discovered", bool>(); }
  FactionTier* CurrentTierSpec()
  { return Get<"CurrentTierSpec", FactionTier*>(); }
  FactionTier* MaxTierSpec()
  { return Get<"MaxTierSpec", FactionTier*>(); }
};

// ReadOnlyCollection<FactionsData>, a view of the list it holds. Bound on its runtime class.
struct FactionsDataCollection : il2cpp::Object {
  il2cpp::List<FactionsData*>* list()
  { return Field<"list", il2cpp::List<FactionsData*>*>(); }
};

struct FactionsManager : MonoSingleton<FactionsManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Factions", "FactionsManager">;

  // What the reputation popup shows, in the order the server sent it.
  FactionsDataCollection* PrimaryFactionsData()
  { return Get<"PrimaryFactionsData", FactionsDataCollection*>(); }
};

struct FactionsStoreViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Factions", "FactionsStoreViewController">;
};

struct UIManager : MonoSingleton<UIManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.SharedFeatures", "UIManager">;

  // Opens the faction store's reputation popup, which lists `factions` in the order given.
  void ShowFactionComparisonListViewController(il2cpp::List<FactionsData*>* factions)
  { Call<"ShowFactionComparisonListViewController">(factions); }
};
