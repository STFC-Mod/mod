#pragma once

// Mining nodes in space: their slots, the resource each holds, and the client's cache of them.

#include "app.h"
#include "fleet.h"
#include "server.h"

#include <il2cpp/il2cpp.h>

#include <cstdint>

struct ResourceData : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "ResourceData">;

  int64_t ID()
  { return Get<"ID", int64_t>(); }
  int64_t Amount()
  { return Get<"Amount", int64_t>(); }
  ResourceSpec* Spec()
  { return Get<"Spec", ResourceSpec*>(); }
};

// The server's view of one slot: a DockPoint with a mining rate.
struct MiningSlot : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "MiningSlot">;

  // Declared on DockPoint.
  int64_t ParentID()
  { return Get<"ParentID", int64_t>(); }
  int64_t PerHourRate()
  { return Get<"PerHourRate", int64_t>(); }
};

struct MiningSlotData : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "MiningSlotData">;

  int64_t ID()
  { return Get<"ID", int64_t>(); }
  MiningSlot* SlotData()
  { return Get<"SlotData", MiningSlot*>(); }
  // What the slot still holds.
  ResourceData* SlotResourceData()
  { return Get<"SlotResourceData", ResourceData*>(); }
  FleetDeployedData* DockedFleet()
  { return Get<"DockedFleet", FleetDeployedData*>(); }
  // Seconds until the docked fleet empties the slot.
  float TimeToDepletion()
  { return Call<"TimeToDepletion", float>(); }
};

struct MiningNodeData : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "MiningNodeData">;

  il2cpp::List<MiningSlotData*>* MiningSlots()
  { return Get<"MiningSlots", il2cpp::List<MiningSlotData*>*>(); }
};

struct MiningManager : MonoSingleton<MiningManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Mining", "MiningManager">;

  // Null when the node is not in the client's cache.
  MiningNodeData* GetCachedNodeData(int64_t nodeId)
  { return Call<"GetCachedNodeData", MiningNodeData*>(nodeId); }
};
