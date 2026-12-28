#pragma once

// The object viewer cards shown for targets in space, and their scan, engage and armada buttons.

#include "fleet.h"
#include "mining.h"
#include "navigation.h"
#include "ui.h"

#include <il2cpp/il2cpp.h>

#include <cstdint>

struct ParentObjectViewerViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ObjectViewer", "ParentObjectViewerViewController">;

  bool IsShowing()
  { return Get<"IsShowing", bool>(); }
};

struct ObjectViewerBaseWidget : Widget<NavigationInteractionUIContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ObjectViewer", "ObjectViewerBaseWidget">;

  VisibilityController* visibilityController()
  { return Field<"_visibilityController", VisibilityController*>(); }
  NavigationInteractionUIContext* CanvasContext()
  { return Get<"CanvasContext", NavigationInteractionUIContext*>(); }
  ParentObjectViewerViewController* Parent()
  { return Get<"Parent", ParentObjectViewerViewController*>(); }
  void HideAllViewers()
  { Call<"HideAllViewers">(); }
};

struct RewardsButtonWidget : Widget<BattleTargetData> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Combat", "RewardsButtonWidget">;

  VisibilityController* rewardsController()
  { return Field<"_rewardsController", VisibilityController*>(); }
  TextLocalizer* rewardTitleLabel()
  { return Field<"_rewardTitleLabel", TextLocalizer*>(); }
  TextLocalizer* cargoInfoLabel()
  { return Field<"_cargoInfoLabel", TextLocalizer*>(); }
};

struct ScanEngageButtonsWidget : Widget<BattleTargetData> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Combat", "ScanEngageButtonsWidget">;

  void OnArmadaButtonClicked()
  { Call<"OnArmadaButtonClicked">(); }
  void OnEngageButtonClicked()
  { Call<"OnEngageButtonClicked">(); }
  void OnScanButtonClicked()
  { Call<"OnScanButtonClicked">(); }
};

// Digit.Client.UI.ResourceWidget: an icon and amount in a grid of resources.
struct ResourceWidget : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "ResourceWidget">;

  ImageSelector* iconImageLocalizer()
  { return Field<"_iconImageLocalizer", ImageSelector*>(); }
};

// The rewards panel a pre-scan card opens: the target's cargo, and the chest it may give. Battle reports use it too.
struct PreScanRewardsViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Combat", "PreScanRewardsViewController">;

  BattleTargetData* Target()
  { return Get<"localContext", BattleTargetData*>(); }
  bool isBattleReport()
  { return Field<"_isBattleReport", bool>(); }
};

struct PreScanTargetWidget : ObjectViewerBaseWidget {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Combat", "PreScanTargetWidget">;

  BattleTargetData* battleTargetData()
  { return Field<"_battleTargetData", BattleTargetData*>(); }
  ScanEngageButtonsWidget* scanEngageButtonsWidget()
  { return Field<"_scanEngageButtonsWidget", ScanEngageButtonsWidget*>(); }
  RewardsButtonWidget* rewardsButtonWidget()
  { return Field<"_rewardsButtonWidget", RewardsButtonWidget*>(); }
  GenericButtonWidget* addToQueueButtonWidget()
  { return Field<"_addToQueueButtonWidget", GenericButtonWidget*>(); }
  bool HasInactiveOrMissingAddButton()
  {
    static const bool available =
        PreScanTargetWidget::Class::HasField<"_addToQueueButtonWidget", GenericButtonWidget*>();
    if (!available)
      return false;
    auto* add = addToQueueButtonWidget();
    if (!add)
      return true;
    const auto active = add->TryCall<"get_isActiveAndEnabled", bool>();
    return active && !active.value;
  }
  GenericButtonWidget* armadaAttackButton()
  { return Field<"_armadaAttackButton", GenericButtonWidget*>(); }
};

struct AllianceStarbaseObjectViewerWidget : ObjectViewerBaseWidget {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ObjectViewer", "AllianceStarbaseObjectViewerWidget">;
};

struct ArmadaObjectViewerWidget : ObjectViewerBaseWidget {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ObjectViewer", "ArmadaObjectViewerWidget">;

  GenericButtonContext* joinContext()
  { return Field<"_joinContext", GenericButtonContext*>(); }
  void ValidateThenJoinArmada()
  { Call<"ValidateThenJoinArmada">(); }
};

struct CelestialObjectViewerWidget : ObjectViewerBaseWidget {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ObjectViewer", "CelestialObjectViewerWidget">;
};

struct EmbassyObjectViewer : ObjectViewerBaseWidget {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ObjectViewer", "EmbassyObjectViewer">;
};

struct HousingObjectViewerWidget : ObjectViewerBaseWidget {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ObjectViewer", "HousingObjectViewerWidget">;
};

// MiningObjectViewerWidget.OccupiedState, a private nested enum.
enum class OccupiedState : int32_t {
  NotOccupied         = 0,
  LocalPlayerOccupied = 1,
  OtherPlayerOccupied = 2,
};

struct MiningObjectViewerWidget : ObjectViewerBaseWidget {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ObjectViewer", "MiningObjectViewerWidget">;

  OccupiedState occupiedState()
  { return Field<"_occupiedState", OccupiedState>(); }
  ScanEngageButtonsWidget* scanEngageButtonsWidget()
  { return Field<"_scanEngageButtonsWidget", ScanEngageButtonsWidget*>(); }
  // The slot the card shows; the card is pooled, so read it only while the card is shown.
  MiningSlotData* nodeSlot()
  { return Field<"_nodeSlot", MiningSlotData*>(); }
  void Show()
  { Call<"Show", void()>(); }
  void MineClicked()
  { Call<"MineClicked">(); }
};

struct MissionsObjectViewerWidget : ObjectViewerBaseWidget {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ObjectViewer", "MissionsObjectViewerWidget">;
};

struct WaveDefenseObjectViewerWidget : ObjectViewerBaseWidget {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ObjectViewer", "WaveDefenseObjectViewerWidget">;

  GenericButtonWidget* primaryButton()
  { return Field<"_primaryButton", GenericButtonWidget*>(); }

  // Presses the primary button the viewer shows, through the button's own Press, when the widget is active and its
  // context interactable.
  void PressPrimaryButton()
  {
    auto* widget   = primaryButton();
    auto* listener = widget && widget->isActiveAndEnabled() ? widget->semaphoreButtonListener() : nullptr;
    auto* context  = listener ? widget->Context() : nullptr;
    if (context && context->Interactable())
      listener->Press();
  }
};

struct StarNodeObjectViewerWidget : ObjectViewerBaseWidget {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ObjectViewer", "StarNodeObjectViewerWidget">;

  GenericButtonWidget* visitButton()
  { return Field<"_visitButton", GenericButtonWidget*>(); }
  void OnViewButtonActivation()
  { Call<"OnViewButtonActivation">(); }
  void InitiateWarp()
  { Call<"InitiateWarp">(); }
};
