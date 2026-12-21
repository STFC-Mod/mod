#pragma once

// Native mining and HUD contracts used by the own-fleet OPC indicators.
#include "fleet.h"

#include <unity/ui.h>

namespace fleet_opc_binding
{
struct Timer : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "TimerWidget">;
};
inline unity::Transform* Transform(il2cpp::Object* object)
{
  auto* component = object ? object->As<unity::Component>() : nullptr;
  return component ? component->transform() : nullptr;
}
inline FleetBarViewController* Bar(il2cpp::Object* object)
{
  auto* transform = Transform(object);
  return transform ? transform->FindInParents<FleetBarViewController>() : nullptr;
}
inline unity::Transform* Body(il2cpp::Object* object)
{
  auto* transform = Transform(object);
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
