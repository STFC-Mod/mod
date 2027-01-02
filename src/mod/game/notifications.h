#pragma once

// The server payload carried by an IncomingAttack toast.
#include "fleet.h"

struct GameNotification : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "Notification">;

  Il2CppString* Uuid()
  { return Get<"Uuid", Il2CppString*>(); }
};

struct IncomingAttackNotificationData : il2cpp::Object {
  using Class =
      il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "IncomingAttackNotificationData">;

  enum class AttackType : int32_t { Player = 0, Faction = 1 };

  // Player is zero. A missing or throwing getter cannot establish that a player is attacking.
  auto TryAttackType()
  { return TryCall<"get_AttackType", AttackType>(); }
  FleetPlayerData* TargetedFleet()
  { return Get<"TargetedFleet", FleetPlayerData*>(); }
  UserProfile* AttackerUserData()
  { return Get<"AttackerUserData", UserProfile*>(); }
  GameNotification* Notification()
  { return Get<"Notification", GameNotification*>(); }
};
