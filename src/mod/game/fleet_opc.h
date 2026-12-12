#pragma once

// Native mining and HUD contracts used by the own-fleet OPC indicators.
#include "fleet.h"

#include <unity/ui.h>

namespace fleet_opc_binding
{
struct Progress : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "ProgressData">;
  il2cpp::CallResult<double> Current()
  { return TryCall<"get_CurrentValue", double>(); }
  il2cpp::CallResult<double> Protected()
  { return TryCall<"get_MinValue", double>(); }
};
struct Timer : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "TimerWidget">;
};
struct StateWidget : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.HUD", "FleetStateWidget">;
};
struct FlagWidget : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.HUD", "FleetbarFlagWidget">;
};

inline FleetPlayerData* Fleet(il2cpp::Object* widget, bool local_view)
{
  if (local_view) {
    auto* local = widget->As<FleetLocalViewController>();
    return local ? local->fleet() : nullptr;
  }
  return widget->Get<"Context", FleetPlayerData*>();
}
inline unity::Transform* Transform(il2cpp::Object* object)
{
  auto* component = object ? object->As<unity::Component>() : nullptr;
  return component ? component->transform() : nullptr;
}
inline FleetLocalViewController* LocalView(il2cpp::Object* object)
{
  auto* transform = Transform(object);
  return transform ? transform->FindInParents<FleetLocalViewController>() : nullptr;
}
inline FleetBarViewController* Bar(il2cpp::Object* object)
{
  auto* transform = Transform(object);
  return transform ? transform->FindInParents<FleetBarViewController>() : nullptr;
}
inline unity::Transform* Body(il2cpp::Object* object)
{
  auto* view      = LocalView(object);
  auto* transform = Transform(view);
  return transform ? transform->Find("BodyContainer") : nullptr;
}
inline unity::Transform* TimerAnchor(FleetLocalViewController* panel)
{
  auto* timer = panel ? panel->Field<"_timerWidget", Timer*>() : nullptr;
  return timer ? timer->transform() : nullptr;
}
inline unity::GameObject* ChildObject(unity::Transform* parent, std::string_view name)
{
  auto* child = parent ? parent->Find(name) : nullptr;
  return child ? child->gameObject() : nullptr;
}
} // namespace fleet_opc_binding
