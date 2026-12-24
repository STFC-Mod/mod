// [ui] auto_confirm_instant_warp, instant_warp_jump_after and the instant_warp_* ship filters: answers the warp-or-jump
// prompt for the ship, previews that answer on the system card's visit button, and the shortcut that cycles the
// default.

#include "config.h"
#include "features/features.h"
#include "features/game_language.h"
#include "features/instant_warp_choice.h"
#include "mod.h"
#include "text.h"

#include "game/fleet.h"
#include "game/navigation.h"
#include "game/ui.h"
#include "game/viewers.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <toml++/toml.h>
#include <unity/tracker.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
// Indexed by InstantWarpConfirmation, for the log.
constexpr std::array kInstantWarpNames{"none", "warp", "jump"};

// --- Course prompt ---

// What the ship lists say for `fleet`: always-ask wins, then auto-jump, then auto-warp.
std::optional<InstantWarpConfirmation> InstantWarpShipRule(FleetPlayerData* fleet)
{
  const auto& ui      = Config::Get().ui;
  const auto  words   = fleet ? ShipNameWords(fleet->DisplayName()) : std::vector<std::string>();
  const auto  matches = [&words](const ShipFilter& filter) {
    return filter.all
           || std::ranges::any_of(filter.names, [&](const auto& name) { return ShipNameMatches(words, name); });
  };
  if (matches(ui.instant_warp_always_ask))
    return InstantWarpConfirmation::kNone;
  if (matches(ui.instant_warp_auto_jump))
    return InstantWarpConfirmation::kJump;
  if (matches(ui.instant_warp_auto_warp))
    return InstantWarpConfirmation::kWarp;
  return std::nullopt;
}

InstantWarpConfirmation ResolveConfirmation(FleetPlayerData* fleet, std::optional<float> warp_seconds, bool can_jump)
{
  const auto& ui = Config::Get().ui;
  return ChooseInstantWarp(InstantWarpShipRule(fleet), warp_seconds, ui.instant_warp_jump_after, can_jump,
                           ui.auto_confirm_instant_warp);
}

// Pressing the prompt's jump button would jump, rather than do nothing or offer to buy what is missing.
bool CanJump(CoursePromptPopupWidget* widget, CoursePromptPopupDataContext* context)
{
  auto* button = widget->instantWarpButtonContext();
  return button && button->Interactable() && !context->IsOutOfWarpRange()
         && ResourcesUtilities::CanAfford(context->InstantWarpCost());
}

// Says once why a long warp was not turned into a jump.
void ReportNoJump(std::optional<float> warp_seconds, bool can_jump)
{
  static bool reported = false;
  if (Config::Get().ui.instant_warp_jump_after <= 0 || (warp_seconds && can_jump) || std::exchange(reported, true))
    return;
  spdlog::info("[InstantWarp] instant_warp_jump_after is not used when {}",
               warp_seconds ? "the ship cannot jump or the jump cannot be paid for" : "the game gives no warp time");
}

void CoursePromptPopupViewController_AboutToShow_Hook(auto original, CoursePromptPopupViewController* _this)
{
  original(_this);
  if (ModReloading())
    return;
  auto* widget  = _this->coursePromptPopupWidget();
  auto* context = widget ? widget->Context() : nullptr;
  if (!context || !context->HasInstantWarp())
    return;

  auto*      course       = context->CourseData();
  const auto warp_seconds = course ? WarpSeconds(course->TotalDuration()) : std::nullopt;
  const bool can_jump     = CanJump(widget, context);
  ReportNoJump(warp_seconds, can_jump);
  const auto action = ResolveConfirmation(course ? course->PlayerFleet() : nullptr, warp_seconds, can_jump);
  spdlog::debug("[InstantWarp] answering the prompt with {}", kInstantWarpNames[std::to_underlying(action)]);
  switch (action) {
    case InstantWarpConfirmation::kWarp:
      widget->InitiateRegularWarp();
      break;
    case InstantWarpConfirmation::kJump:
      widget->OnInstantWarpButtonClick();
      break;
    case InstantWarpConfirmation::kNone:
      break;
  }
}

// --- System card label ---
//
// The system card's visit button reads WARP or JUMP when auto-confirm would pick one. This runs on the frame tick
// rather than another UI detour, and only overrides the label text: never the button's context, timer, resource
// cost, or click handler.

std::string CurrentLabelText(TextLocalizer* label)
{ return il2cpp::ToUtf8(label->CurrentText()); }

// The label text this file set, so it is only cleared while it still reads that.
struct OwnedLabel {
  il2cpp::GcHandle handle;
  std::string      text;

  TextLocalizer* Get() const
  { return handle.Get<TextLocalizer>(); }

  void Clear()
  {
    auto*      label    = Get();
    const auto previous = std::exchange(text, {});
    handle.Reset();
    if (unity::Alive(label) && label->textOverride() && CurrentLabelText(label) == previous)
      label->ClearTextOverride();
  }

  void Apply(TextLocalizer* label, std::string_view desired)
  {
    if (!label || desired.empty()) {
      Clear();
      return;
    }
    if (Get() != label) {
      Clear();
      // Don't take ownership from an existing text override.
      if (label->textOverride())
        return;
      handle = il2cpp::GcHandle::Weak(label);
    }
    const auto current = CurrentLabelText(label);
    if (!text.empty() && label->textOverride() && current != text) {
      Clear();
      return;
    }
    if (text == desired && label->textOverride() && current == desired)
      return;
    label->OverrideLocalizedText(il2cpp::NewString(desired));
    text = desired;
  }
};
// Never destroyed: freeing a GC handle in a static destructor can run after the runtime has shut down.
auto& action_label = *new OwnedLabel;

void ResetInstantWarp()
{
  // Forget ownership without touching a label whose hierarchy is being destroyed.
  action_label.handle.Reset();
  action_label.text.clear();
}

void InstantWarpFrame()
{
  // Ten times a second is quick enough for a label.
  static Throttle throttle(std::chrono::milliseconds(100));
  if (!throttle.Due())
    return;

  // Without a default, a warp length or a jump/warp filter every prompt resolves to "ask"; skip the fleet lookups.
  const auto& ui    = Config::Get().ui;
  const auto  empty = [](const ShipFilter& filter) { return !filter.all && filter.names.empty(); };
  if (ui.auto_confirm_instant_warp == InstantWarpConfirmation::kNone && ui.instant_warp_jump_after <= 0
      && empty(ui.instant_warp_auto_jump) && empty(ui.instant_warp_auto_warp)) {
    action_label.Clear();
    return;
  }

  auto*       widget = unity::Newest<StarNodeObjectViewerWidget>();
  auto*       button = unity::Alive(widget) && widget->isActiveAndEnabled() ? widget->visitButton() : nullptr;
  std::string desired;
  // The ordinary visit path uses the currently selected fleet. The card's cached popup CourseData is only filled on
  // click, so it cannot preview. Toll and wormhole buttons confirm their own way and keep the game's text.
  if (unity::Alive(button) && button->isActiveAndEnabled() && button->Interactable()) {
    auto* fleets     = FleetsManager::Existing();
    auto* deployment = DeploymentManager::Existing();
    auto* fleet      = unity::Alive(fleets) ? fleets->GetSelectedFleetData() : nullptr;
    if (fleet && unity::Alive(deployment) && deployment->HasInstantWarpAbility(fleet)) {
      // The cost is only known once the prompt opens.
      auto*      context      = widget->CanvasContext();
      const auto warp_seconds = context ? WarpSeconds(context->TimeToPosition()) : std::nullopt;
      switch (ResolveConfirmation(fleet, warp_seconds, true)) {
        case InstantWarpConfirmation::kWarp:
          desired = Translate("WARP");
          break;
        case InstantWarpConfirmation::kJump:
          desired = GameText("navigation_viewer_set_course_instant", "navigation", "JUMP");
          break;
        case InstantWarpConfirmation::kNone:
          break;
      }
    }
  }
  auto* label = desired.empty() ? nullptr : button->mainText();
  action_label.Apply(unity::Alive(label) ? label : nullptr, desired);
}

bool InstallInstantWarp()
{
  il2cpp::HookSet hooks("InstantWarp");
  IL2CPP_STAGE(hooks, CoursePromptPopupViewController::Class::Method("AboutToShow", 0),
               CoursePromptPopupViewController_AboutToShow_Hook);
  return hooks.Commit();
}
} // namespace

void CycleInstantWarpConfirmation()
{
  auto& setting = Config::Get().ui.auto_confirm_instant_warp;
  switch (setting) {
    case InstantWarpConfirmation::kNone:
      setting = InstantWarpConfirmation::kWarp;
      break;
    case InstantWarpConfirmation::kWarp:
      setting = InstantWarpConfirmation::kJump;
      break;
    case InstantWarpConfirmation::kJump:
      setting = InstantWarpConfirmation::kNone;
      break;
  }
  spdlog::info("[InstantWarp] answering prompts with {}", kInstantWarpNames[std::to_underlying(setting)]);
  Config::KeepForSession("ui", "auto_confirm_instant_warp",
                         toml::value<std::string>(kInstantWarpNames[std::to_underlying(setting)]));
}

// Always installed: its only hook answers a prompt the player asked the mod to answer.
const Feature kInstantWarp{"InstantWarp", nullptr, InstallInstantWarp, InstantWarpFrame, ResetInstantWarp};
