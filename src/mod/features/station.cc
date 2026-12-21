// [ui] show_dock_letters: the level badge on each drydock platform in the station's exterior view reads the dock's
// letter after the module's level, such as "69 A". The badge grows to fit, while its text keeps the game's size.

#include "config.h"
#include "features/features.h"

#include "game/fleet.h"
#include "game/starbase.h"
#include "game/ui.h"

#include <il2cpp/il2cpp.h>
#include <spdlog/fmt/fmt.h>
#include <unity/core.h>
#include <unity/tracker.h>
#include <unity/ui.h>

#include <chrono>
#include <string>
#include <unordered_map>
#include <utility>

namespace
{
// --- Dock letters ---

// How much larger a dock's badge is drawn, so its upgrade diamond holds the level and the letter.
constexpr float kDockBadgeScale = 1.5f;

// A badge this file relabelled: the text it set and the scales it changed, so a badge the pool hands to another
// module gets the game's text and size back.
struct DockBadge {
  std::string       text;
  unity::Transform* widget = nullptr;
  unity::Transform* label  = nullptr;
  unity::Vector3    widget_scale{};
  unity::Vector3    label_scale{};
};
std::unordered_map<TextLocalizer*, DockBadge> dock_badges;

unity::Transform* TransformOf(il2cpp::Object* component)
{
  auto* as_component = component->As<unity::Component>();
  return as_component ? as_component->transform() : nullptr;
}

// The dock letter for each drydock module, from the platforms that show a dock's ship.
std::unordered_map<ModuleData*, char> DockLettersByModule()
{
  std::unordered_map<ModuleData*, char> letters;
  for (auto* visuals : unity::Instances<DrydockFleetVisuals>()) {
    auto* fleet  = visuals->fleetData();
    auto* module = visuals->moduleController();
    auto* data   = module ? module->ModuleData() : nullptr;
    // FleetPlayerData.Index is the dock's position from 0, which the game names from A.
    const auto index = fleet ? fleet->Index() : -1;
    if (data && index >= 0 && index < 26)
      letters.insert_or_assign(data, static_cast<char>('A' + index));
  }
  return letters;
}

void RestoreDockBadge(TextLocalizer* label)
{
  const auto owned = dock_badges.find(label);
  if (owned == dock_badges.end())
    return;
  auto& badge = owned->second;
  if (unity::Alive(label) && label->textOverride() && il2cpp::ToUtf8(label->CurrentText()) == badge.text)
    label->ClearTextOverride();
  if (unity::Alive(badge.widget))
    badge.widget->SetLocalScale(badge.widget_scale);
  if (unity::Alive(badge.label))
    badge.label->SetLocalScale(badge.label_scale);
  dock_badges.erase(owned);
}

void RestoreDockBadges()
{
  while (!dock_badges.empty())
    RestoreDockBadge(dock_badges.begin()->first);
}

// Draws the badge larger and its text back at the game's size, so only the diamond behind the text grows.
void EnlargeDockBadge(StationFloatyDetailsWidget* widget, TextLocalizer* label, DockBadge& badge)
{
  if (badge.widget)
    return;
  auto* widget_transform = TransformOf(widget);
  auto* label_transform  = TransformOf(label);
  if (!widget_transform || !label_transform || widget_transform == label_transform)
    return;
  badge.widget       = widget_transform;
  badge.label        = label_transform;
  badge.widget_scale = widget_transform->localScale();
  badge.label_scale  = label_transform->localScale();
  widget_transform->SetLocalScale(badge.widget_scale * kDockBadgeScale);
  label_transform->SetLocalScale(badge.label_scale * (1.0f / kDockBadgeScale));
}

void DockLettersFrame()
{
  // Four times a second follows a level-up quickly enough.
  static Throttle throttle(std::chrono::milliseconds(250));
  if (!throttle.Due())
    return;
  if (!Config::Get().ui.show_dock_letters) {
    RestoreDockBadges();
    return;
  }

  std::erase_if(dock_badges, [](const auto& entry) { return !unity::Alive(entry.first); });
  std::unordered_map<ModuleData*, char> letters;
  bool                                  letters_read = false;
  for (auto* widget : unity::Instances<StationFloatyDetailsWidget>()) {
    auto* label = widget->levelLabel();
    if (!unity::Alive(label))
      continue;
    auto* context = widget->Context();
    auto* module  = context ? context->As<ModuleData>() : nullptr;
    if (module && !std::exchange(letters_read, true))
      letters = DockLettersByModule();
    const auto letter = module ? letters.find(module) : letters.end();
    if (letter == letters.end()) {
      RestoreDockBadge(label);
      continue;
    }
    auto       text  = fmt::format("{} {}", module->CurrentLevel(), letter->second);
    const auto owned = dock_badges.find(label);
    // Leave a badge alone that something else has relabelled.
    if (label->textOverride() && owned == dock_badges.end())
      continue;
    auto& badge = owned != dock_badges.end() ? owned->second : dock_badges[label];
    EnlargeDockBadge(widget, label, badge);
    if (label->textOverride() && badge.text == text && il2cpp::ToUtf8(label->CurrentText()) == text)
      continue;
    // Keep the level and letter on one line, even where the text is wider than the badge.
    auto* target = label->Target();
    if (auto* tmp = target ? target->As<unity::TMP_Text>() : nullptr) {
      tmp->SetEnableWordWrapping(false);
      tmp->SetOverflowMode(unity::TMP_Text::Overflow::Overflow);
    }
    label->OverrideLocalizedText(il2cpp::NewString(text));
    badge.text = std::move(text);
  }
}

void ResetDockLetters()
{
  // The badges are going with the scene; forget them without touching them.
  dock_badges.clear();
}
} // namespace

const Feature kDockLetters{"DockLetters", nullptr, nullptr, DockLettersFrame, ResetDockLetters};
