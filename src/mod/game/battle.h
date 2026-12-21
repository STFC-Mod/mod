#pragma once

// Battle reports: the Inbox that lists them, the battle a report shows, each side's fleet, and the battle's log.

#include "server.h"
#include "ui.h"

#include <il2cpp/il2cpp.h>

#include <cstdint>

// The ships of one side's fleet in a battle report.
struct BattleFleet : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "BattleFleet">;

  il2cpp::List<int64_t>* shipLayout()
  { return Field<"_shipLayout", il2cpp::List<int64_t>*>(); }
};

// A forbidden or chaos tech taking effect in a battle, from a battle report's log.
struct ForbiddenTechEvent : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Events", "ForbiddenTechEvent">;

  int64_t ShipId()
  { return Get<"ShipId", int64_t>(); }
  // The tech's spec.
  int64_t AbilityOwnerId()
  { return Get<"AbilityOwnerId", int64_t>(); }
};

// One entry of a battle report's log: a boxed BattleAction struct, read through its fields.
struct BattleAction : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "BattleAction">;

  il2cpp::Object* actionData()
  { return Field<"ActionData", il2cpp::Object*>(); }
  bool isPlayerAction()
  { return Field<"IsPlayerAction", bool>(); }
};

// One battle as its report shows it.
struct BattleResultData : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "BattleResultData">;

  SpecService* specService()
  { return Field<"_specService", SpecService*>(); }
  // The BattleType property; named Type so it does not hide the enum.
  ::BattleType Type()
  { return Get<"BattleType", ::BattleType>(); }
  // A List<IBattleLogEntry>: boxed BattleAction structs, as BattleAction reads them.
  il2cpp::List<il2cpp::Object*>* BattleLogEntries()
  { return Get<"BattleLogEntries", il2cpp::List<il2cpp::Object*>*>(); }
};

// The Inbox's Battle Reports tab: the report list, and the buttons and capacity under it.
struct InboxCombatReportsViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Inbox", "InboxCombatReportsViewController">;

  MultiSelectableList* selectableList()
  { return Field<"_selectableList", MultiSelectableList*>(); }
  unity::Component* capacityWidget()
  { return Field<"_capacityWidget", unity::Component*>(); }
  GenericButtonWidget* markAsReadButton()
  { return Field<"_markAsReadButton", GenericButtonWidget*>(); }
  GenericButtonWidget* exportButton()
  { return Field<"_exportButton", GenericButtonWidget*>(); }

  // Fills the list from the Inbox's battle report headers.
  void PopulateBattleReportList()
  { Call<"PopulateBattleReportList">(); }
};
