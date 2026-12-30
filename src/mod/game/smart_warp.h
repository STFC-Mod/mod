#pragma once

// Native route results and the two player course planners used by Smart Warp.
#include "game/fleet.h"

#include <span>

using WarpNodes = il2cpp::Array<NodeAddress*>;
struct WarpResult : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "PathFinderResultData">;
  WarpNodes* Nodes()
  { return Get<"Nodes", WarpNodes*>(); }
  void SetNodes(WarpNodes* nodes)
  { Set<"Nodes">(nodes); }
  bool FreeRoute()
  {
    return Class::HasProperty<"HasToll", bool>() && Class::HasProperty<"HasInaccessibleNode", bool>()
           && Get<"Valid", bool>() && !Get<"HasToll", bool>() && !Get<"HasInaccessibleNode", bool>();
  }
};

struct WarpSearch : il2cpp::Object {
  using Class =
      il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Services", "GalaxyPathFinder/<FindPath>d__4">;
  using Finder = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Services", "GalaxyPathFinder">;
  NodeAddress* Start()
  { return Field<"startAddress", NodeAddress*>(); }
  NodeAddress* End()
  { return Field<"destinationAddress", NodeAddress*>(); }
  WarpResult* Result()
  { return Field<"result", WarpResult*>(); }
  bool YieldLeg(NodeAddress* from, NodeAddress* to, WarpResult* output)
  {
    auto* world = Field<"gameWorldService", il2cpp::Object*>();
    auto  range = Field<"maxWarpDistance", float>();
    if (!world || !(range > 0) || !Class::HasField<"excludeSuperHighways", bool>())
      return false;
    auto* child = Finder::Call<"FindPath", il2cpp::Object*>(world, from, to, range,
                                                            Field<"excludeSuperHighways", bool>(), output);
    if (!child)
      return false;
    SetField<"<>2__current">(child);
    return Field<"<>2__current", il2cpp::Object*>() == child;
  }
};

struct WarpGalaxy : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "OptimisedGalaxy">;
  int64_t Id()
  { return Get<"GalaxyId", int64_t>(); }
  template <il2cpp::Name Name, typename T> std::span<T> Values()
  {
    auto* list  = Get<Name, il2cpp::List<T>*>();
    auto  count = list ? list->Count() : 0;
    auto* array = list ? list->template Field<"array", il2cpp::Array<T>*>() : nullptr;
    if (!array || count < 1 || size_t(count) > array->size())
      return {};
    return {array->data(), size_t(count)};
  }
};

struct WarpWorld : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Services", "GameWorldService">;
  WarpGalaxy* Galaxy()
  { return Get<"ViewingGalaxy", WarpGalaxy*>(); }
};

struct WarpPlanning : il2cpp::Object {
  using Player   = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Services",
                                 "DeploymentService/<PlanCourse>d__134">;
  using Deployed = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Services",
                                 "DeploymentService/<PlanCourse>d__132">;
  WarpResult* Result()
  { return Field<"<pathFindingData>5__4", WarpResult*>(); }
  WarpWorld* World()
  { return Field<"<gameWorldService>5__2", WarpWorld*>(); }
  unity::Vector3 Target()
  { return Field<"targetLocalPosition", unity::Vector3>(); }
};
