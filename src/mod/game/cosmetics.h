#pragma once

// The avatar, frame and player title selection screen, and the game's "new" markers on items.

#include "app.h"

#include <il2cpp/il2cpp.h>

#include <cstdint>

// The categories the game keeps its "new" markers in.
enum class NewFlagType : int32_t {
  Default                     = 0,
  InventoryItemOfficers       = 1,
  InventoryItemShips          = 2,
  InventoryItemBlueprints     = 3,
  PlayerShips                 = 4,
  InboxBattleReports          = 5,
  UserProfiles                = 6,
  Missions                    = 7,
  BuildableShips              = 8,
  InGameNews                  = 9,
  HighlightedTournaments      = 10,
  AllianceAttackingArmadas    = 11,
  AllianceDefendingArmadas    = 12,
  AffordableMaterialsRefinery = 13,
  AffordableEventsRefinery    = 14,
  AffordableResourcesRefinery = 15,
  AffordableLatinumRefinery   = 16,
  InventoryItemCosmetics      = 17,
  AwayTeamsAssignment         = 18,
  AwayTeamsAddedAssignment    = 19,
  AffordableStoreItem         = 20,
  ChallengeFailed             = 21,
  ChallengeCompleted          = 22,
  ChallengeMilestone          = 23,
  InventoryItemForbiddenTech  = 24,
  InboxHazardReports          = 25,
  FieldTrainingCategories     = 26,
  FieldTrainings              = 27,
  ArenaAvailable              = 28,
  LoopMuseum                  = 29,
  NewAllianceGameTask         = 30,
  LoopMuseumTask              = 31,
  InGameNewsVideo             = 32,
  ArtifactHallItems           = 33,
  CrossAllianceArmadas        = 34,
  ReferralInviteItems         = 35,
};

// Which items show the game's "new" marker, by category and ID.
struct NewFlagsManager : MonoSingleton<NewFlagsManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.NewFlags", "NewFlagsManager">;

  // Whether the item has an entry; `is_new` is set when it still shows the marker.
  bool IsKnown(NewFlagType type, int64_t id, bool& is_new)
  { return Call<"IsKnown", bool(NewFlagType, int64_t, bool&)>(type, id, is_new); }
};

// One avatar, frame or player title on the selection screen.
struct UserCosmeticContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.PlayerAvatars", "UserCosmeticContext">;

  // The ID its marker is kept under in NewFlagType::InventoryItemCosmetics; -1 when it has none.
  int64_t NewFlagID()
  { return Get<"NewFlagID", int64_t>(); }
};

// The selection screen's data, filled by Populate when the screen opens.
struct PlayerAvatarsSelectionContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.PlayerAvatars", "PlayerAvatarsSelectionContext">;

  // One list per tab (avatars, frames, player titles), in the order the tab shows them.
  il2cpp::Array<il2cpp::List<UserCosmeticContext*>*>* Selection()
  { return reinterpret_cast<il2cpp::Array<il2cpp::List<UserCosmeticContext*>*>*>(Get<"Selection", il2cpp::Object*>()); }
  // Finds each tab's equipped item again, by its position in the lists.
  void UpdateIndices()
  { Call<"UpdateIndices">(); }
};
