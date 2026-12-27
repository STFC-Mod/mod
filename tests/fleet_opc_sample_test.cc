#include "features/fleet_opc_sample.h"
#include <cassert>

int main()
{
  using namespace fleet_opc;
  const Cargo opc{true, true, 101, 100};
  assert(CanRecallCargo(opc, true, true, true, 1, 1));
  assert(!CanRecallCargo(opc, false, true, true, 1, 1));
  assert(!CanRecallCargo(opc, true, false, true, 1, 1));
  assert(!CanRecallCargo(opc, true, true, false, 1, 1));
  assert(!CanRecallCargo(opc, true, true, true, 1, 2));
  assert(!CanRecallCargo(opc, true, true, true, 0, 0));
  assert(!CanRecallCargo({}, true, true, true, 1, 1));
  assert(!CanRecallCargo({true, false, 100, 100}, true, true, true, 1, 1));
  const auto recall = PlaceRecallButton(0, 0, 1920, 1080, 1000, -20, 90);
  assert(recall && recall->height == 40 && recall->y == 22 && recall->width == 86);
  assert(recall->y - recall->height * 0.5f >= 2);
  const auto narrow_recall = PlaceRecallButton(0, 0, 640, 480, 639, 0, 68);
  assert(narrow_recall && narrow_recall->width == 64 && narrow_recall->x + narrow_recall->width * 0.5f <= 638);
  const auto negative_origin = PlaceRecallButton(-100, -100, 100, 100, 0, -150, 90);
  assert(negative_origin && negative_origin->y == -78);
  assert(!PlaceRecallButton(0, 0, 100, 20, 50, 0, 90));
  assert(!PlaceRecallButton(0, 0, 0, 0, 0, 0, 90));
  assert(!PlaceRecallButton(0, 0, 100, 100, 0, 0, std::numeric_limits<float>::quiet_NaN()));
  SampleCache cache;
  int         reads  = 0;
  auto        reader = [&] {
    ++reads;
    return Cargo{true, false, 99, 100};
  };
  cache.Read(0, 1, 2, 4, 1000, reader);
  cache.Read(0, 1, 2, 4, 1999, reader);
  assert(reads == 1);
  cache.Read(0, 1, 2, 4, 2000, reader);
  assert(reads == 2);
  cache.Read(0, 1, 3, 4, 2001, reader);
  assert(reads == 3);
  cache.Invalidate(0);
  cache.Read(0, 1, 3, 4, 2002, reader);
  assert(reads == 4);
  assert(!cache.Read(-1, 1, 2, 4, 2003, reader).known);
  assert(reads == 4);
  cache.Invalidate(0);
  const auto invalidating_read = [&] {
    cache.Invalidate(0);
    return Cargo{true, true, 101, 100};
  };
  assert(!cache.Read(0, 1, 3, 4, 2004, invalidating_read).known);
  assert(!cache.Read(0, 1, 3, 4, 2005, reader).opc && reads == 5);

  NodeWatch watch;
  auto stopped = Evaluate(true, {}, true, 0, true, 7, 10);
  watch.Update(1, true, false, stopped);
  assert(!stopped.depleted && Display(stopped).empty());
  auto zero = Evaluate(true, {}, false, 0, true, 10, 10);
  watch.Update(1, false, true, zero);
  assert(Display(zero) == "0 Node" && CardDisplay(zero) == "Node empty");
  Status missing;
  watch.Update(1, false, true, missing);
  assert(missing.depleted);
  watch.Update(1, true, false, stopped);
  assert(!watch.empty);
  auto both = Evaluate(true, opc, true, 1, true, 10, 10);
  watch.Update(1, true, false, both);
  assert(Display(both) == "0 OPC" && CardDisplay(both) == "Node empty (OPC)");
  missing = {};
  watch.Update(2, false, true, missing);
  assert(!missing.depleted && !watch.fleet);
  assert(!Evaluate(true, {}, false, 0, true, 0, 0).depleted);
  assert(!Evaluate(true, {}, false, 0, true, 11, 10).depleted);
  const Cargo protected_cargo{true, false, 99, 100};
  assert(Display(Evaluate(true, protected_cargo, true, 1, true, 0, 1)) == "SAFE");
  assert(CardDisplay(Evaluate(true, protected_cargo, true, 1, true, 0, 1)) == "OPC: Safe");
  const auto safe_without_rate = Evaluate(true, protected_cargo, false, 0, true, 0, 1);
  assert(Display(safe_without_rate) == "SAFE" && CardDisplay(safe_without_rate) == "OPC: Safe");
  assert(Display(Evaluate(true, protected_cargo, true, 1, true, 0, 2)) == "<1m");
  assert(Display(Evaluate(true, {true, false, 100, 100}, true, 1, true, 0, 2)) == "<1m");
  assert(Display(Evaluate(true, {true, true, 101, 100}, true, 1, true, 0, 2)) == "OPC");
  assert(Display(Evaluate(false, protected_cargo, true, 1, true, 0, 2)).empty());
  assert(Display(Evaluate(true, {}, true, 1, true, 0, 2)).empty());
  assert(Display(Evaluate(true, protected_cargo, true, 0, true, 0, 2)).empty());
  assert(Display(Evaluate(true, protected_cargo, false, 1, true, 0, 2)).empty());
  assert(CardDisplay(Evaluate(true, protected_cargo, false, 1, true, 0, 2)) == "OPC: Unknown");
  assert(!Evaluate(true, protected_cargo, true, 1, true, 3, 2).node_known);
  assert(Duration(60) == "1m");
  assert(Duration(61) == "2m");
  assert(Duration(3601) == "1h 1m");
  assert(Duration(86400) == "1d");
}
