#pragma once

// The missions screen and its daily goals.

#include "app.h"
#include "server.h"

#include <il2cpp/il2cpp.h>
#include <unity/ui.h>

// An ITournament from the missions screen's claimable dailies; today an EventModel. Read on its runtime class.
struct DailyGoal : il2cpp::Object {
  il2cpp::List<InventoryItem*>* factionPointRewards()
  { return Field<"_factionPointRewards", il2cpp::List<InventoryItem*>*>(); }
};

struct MissionViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Missions", "MissionViewController">;

  unity::Toggle* claimAllToggle()
  { return Field<"_claimAllToggle", unity::Toggle*>(); }
};

// The player's archive, which the game keeps in its cloud save.
struct ArchivedMissions : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.Prime.Missions", "ArchivedMissions">;

  // A RepeatedField<long>; List resolves Count/get_Item on it.
  il2cpp::List<int64_t>* MissionIds()
  { return Get<"MissionIds", il2cpp::List<int64_t>*>(); }
};

struct MissionManager : MonoSingleton<MissionManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Missions", "MissionManager">;

  // Null until the cloud save is loaded.
  ArchivedMissions* archivedMissions()
  { return Field<"_archivedMissions", ArchivedMissions*>(); }
};
