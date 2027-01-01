#pragma once

// Native route results and the two player course planners used by Smart Warp.
#include "game/fleet.h"

#include <span>

using WarpNodes = il2cpp::Array<NodeAddress*>;
struct WarpResult : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "PathFinderResultData">;
  WarpNodes* Nodes()
  { return Get<"Nodes", WarpNodes*>(); }
  bool SetNodes(WarpNodes* nodes)
  { return TrySet<"Nodes">(nodes) && Nodes() == nodes; }

  bool FreeRoute()
  {
    if (!Get<"Valid", bool>())
      return false;
    const auto toll   = TryCall<"get_HasToll", bool>();
    const auto locked = TryCall<"get_HasInaccessibleNode", bool>();
    return toll && !toll.value && locked && !locked.value;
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
  void WaitOneFrame()
  { SetField<"<>2__current">(static_cast<il2cpp::Object*>(nullptr)); }

  il2cpp::Object* Leg(NodeAddress* from, NodeAddress* to, WarpResult* output)
  {
    auto* world = Field<"gameWorldService", il2cpp::Object*>();
    auto  range = Field<"maxWarpDistance", float>();
    if (!world || !(range > 0) || !Class::HasField<"excludeSuperHighways", bool>())
      return nullptr;
    return Finder::Call<"FindPath", il2cpp::Object*>(world, from, to, range, Field<"excludeSuperHighways", bool>(),
                                                     output);
  }
};

// The pathfinder nests FindPathImpl and FindShortestPath. Resolve the two
// IEnumerator operations against each iterator's own runtime type.
struct WarpIterator : il2cpp::Object {
  auto Advance()
  { return TryCall<"MoveNext", bool>(); }
  il2cpp::Object* Nested()
  {
    auto* current = Field<"<>2__current", il2cpp::Object*>();
    return current && current->HasMethod<bool()>("MoveNext") ? current : nullptr;
  }
};

struct WarpSection : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "CourseSection">;
  int32_t Depth()
  { return Get<"Depth", int32_t>(); }
  float Seconds()
  {
    const auto duration = TryCall<"get_Duration", float>();
    return duration ? duration.value : -1;
  }
};
using WarpSections = il2cpp::Array<WarpSection*>;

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
  float Radius(int64_t id)
  {
    const auto radius = TryCall<"GetSystemRadius", float>(id);
    return radius ? radius.value : 0;
  }
  WarpGalaxy* Galaxy()
  { return Get<"ViewingGalaxy", WarpGalaxy*>(); }
};

// Keep the hook signature and checked calls to the same overload together.
// The game accepts IList<NodeAddress>. Smart Warp only supplies native node arrays.
using BuildSections = WarpSections*(WarpWorld*, WarpNodes*, unity::Vector3, unity::Vector3, float, float);

struct WarpCourse : CourseData {
  WarpSections* Preview(WarpWorld* world, WarpNodes* nodes, unity::Vector3 start, unity::Vector3 target, float impulse,
                        float warp)
  { return TryCall<"CreateSections", BuildSections>(world, nodes, start, target, impulse, warp).value; }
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
  float ImpulseSpeed()
  {
    auto* fleet = Field<"fleet", il2cpp::Object*>();
    if (!fleet)
      return 0;
    const auto speed = fleet->TryCall<"get_MaxImpulseSpeed", float>();
    return speed ? speed.value : 0;
  }
  unity::Vector3 Target()
  { return Field<"targetLocalPosition", unity::Vector3>(); }
};
