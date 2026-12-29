// [ui] orbit_menu_left and orbit_menu_right: fold the buttons in a bottom corner of the HUD into one. Pressing it
// opens a ring of buttons on a dark circle: shortcuts on the left, views on the right. Pressing anywhere else closes
// it. orbit_galaxy_button picks what the Galaxy button on the right does. The opening tutorial points at the game's own
// buttons, so they stay until it is finished.

#include "config.h"
#include "features/features.h"
#include "features/game_language.h"
#include "features/orbit_layout.h"
#include "features/settings_about.h"
#include "mod.h"
#include "settings/native_boolean_callback.h"
#include "shortcuts.h"

#include "game/app.h"
#include "game/hud.h"
#include "game/server.h"
#include "game/settings.h"
#include "game/ui.h"

#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/input.h>
#include <unity/tracker.h>
#include <unity/ui.h>

#include "embedded_orbit_disc.h"
#include "embedded_orbit_icons.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace
{
// --- What the menus hold ---

// The cells of assets/orbit-icons.png, from its top left.
enum class OrbitIcon : int32_t {
  Research    = 0,
  Home        = 1,
  AwayTeams   = 2,
  Commanders  = 3,
  InstantWarp = 4,
  Coordinates = 6,
  Settings    = 7,
  System      = 8,
  Galaxy      = 9,
  Exterior    = 10,
  Interior    = 11,
  Haven       = 12,
  Views       = 13,
  // The inside of the game's round button in greys, light to dark, for a colour to tint.
  Disc        = 14,
  AttackQueue = 15,
};

// One of the game's own texts, and the English shown when its locale has no such text.
struct OrbitText {
  const char* identifier;
  const char* category;
  const char* english;
};

struct OrbitItem {
  OrbitText label;
  OrbitIcon icon;
  // The screen it opens, or the setting it steps through. None for Home, which has no shortcut.
  std::optional<Action> action;
  // The game's own button in the corner, which it presses and borrows the icon and badge of.
  const char* game_button = nullptr;
  // The view it opens, which cannot be opened again from itself.
  std::optional<SectionID> view = std::nullopt;
  // The Operations level it shows from.
  int32_t min_ops_level = 0;
  // It sits on a ring of its own nearest the corner. These come first in their list.
  bool inner = false;
};

// The Operations level that unlocks the Haven.
constexpr int32_t kOrbitHavenOpsLevel = 51;

// The game names its corner buttons by the section they open. The other texts are the titles of the screens.
constexpr OrbitItem kOrbitShortcuts[] = {
    {{"section_-935189311", "thumb_buttons", "ALLIANCE"}, OrbitIcon::Disc, Action::kShowAlliance, "LargeButton"},
    {{"section_-461074414", "thumb_buttons", "INBOX"}, OrbitIcon::Disc, Action::kShowBattlelogs, "SmallButton"},
    {{"game_settings_quality_auto", "game_settings", "AUTO"},
     OrbitIcon::InstantWarp,
     Action::kToggleAutoConfirmInstantWarp},
    {{"attack_queue_tooltip_title", "hud", "ATTACK QUEUE"}, OrbitIcon::AttackQueue, Action::kToggleQueue},
    {{"research_screen_title", "research", "RESEARCH"}, OrbitIcon::Research, Action::kShowResearch},
    {{"away_teams_title", "away_teams", "AWAY TEAMS"}, OrbitIcon::AwayTeams, Action::kShowAwayTeam},
    {{"officer_screen_title", "fleet_commander", "COMMANDERS"}, OrbitIcon::Commanders, Action::kShowCommander},
    {{"bookmarks_search_coordinates_title", "bookmarks", "COORDINATES"}, OrbitIcon::Coordinates, Action::kShowLookup},
    {{"game_settings_title", "game_settings", "SETTINGS"}, OrbitIcon::Settings, Action::kShowSettings},
};

constexpr OrbitItem kOrbitViews[] = {
    // The tag the game puts on the player's station in space.
    {{"navigation_starbase_home_tag", "navigation", "HOME"},
     OrbitIcon::Home,
     std::nullopt,
     nullptr,
     std::nullopt,
     0,
     true},
    // A name, which the game has no button or title for.
    {{nullptr, nullptr, "HAVEN"},
     OrbitIcon::Haven,
     Action::kShowHaven,
     nullptr,
     SectionID::Starbase_Planetary,
     kOrbitHavenOpsLevel,
     true},
    {{"section_-934817094", "thumb_buttons", "SYSTEM"},
     OrbitIcon::System,
     Action::kShowSystem,
     nullptr,
     SectionID::Navigation_System},
    {{"section_-1300757605", "thumb_buttons", "GALAXY"},
     OrbitIcon::Galaxy,
     Action::kShowGalaxy,
     nullptr,
     SectionID::Navigation_Galaxy},
    {{"section_385452890", "thumb_buttons", "EXTERIOR"},
     OrbitIcon::Exterior,
     Action::kShowStationExterior,
     nullptr,
     SectionID::Starbase_Exterior},
    {{"section_-1518342580", "thumb_buttons", "INTERIOR"},
     OrbitIcon::Interior,
     Action::kShowStationInterior,
     nullptr,
     SectionID::Starbase_Interior},
};

// The states of the buttons that show one. The first three are what instant warp answers prompts with.
constexpr OrbitText kOrbitOff{"game_settings_option_off", "game_settings", "OFF"};
constexpr OrbitText kOrbitWarpWarp{"fleetbar_in_warp", "fleet_bar", "WARP"};
constexpr OrbitText kOrbitWarpJump{"navigation_viewer_set_course_instant", "navigation", "JUMP"};
constexpr OrbitText kOrbitOn{"game_settings_option_on", "game_settings", "ON"};

// --- State ---

constexpr unity::Color kOrbitWhite{1.0f, 1.0f, 1.0f, 1.0f};
// The top of a coloured button; the shading darkens the rest.
constexpr unity::Color kOrbitNavy{0.13f, 0.24f, 0.70f, 1.0f};
constexpr unity::Color kOrbitPink{1.0f, 0.74f, 0.85f, 1.0f};
constexpr unity::Color kOrbitGreen{0.10f, 0.62f, 0.27f, 1.0f};
constexpr unity::Color kOrbitMaroon{0.68f, 0.09f, 0.21f, 1.0f};
constexpr unity::Color kOrbitDark{0.08f, 0.10f, 0.22f, 1.0f};
constexpr unity::Color kOrbitFaded{1.0f, 1.0f, 1.0f, 0.35f};

// In the HUD canvas's units.
constexpr float kOrbitRootSize = 130.0f;
constexpr float kOrbitItemSize = 88.0f;
constexpr float kOrbitOpenTime = 0.16f;
// Keeps a label clear of the next one along the ring.
constexpr float kOrbitLabelWidth  = orbit::kSpacing - 6.0f;
constexpr float kOrbitLabelHeight = 40.0f;
// The disc drawn on the game's face sits above the middle of its image, by this much of its size.
constexpr float kOrbitFaceRise  = 0.032f;
constexpr int   kOrbitSortOrder = 30000;

// Presses on the parts that are not items.
constexpr int kOrbitRootPress    = -1;
constexpr int kOrbitOutsidePress = -2;
constexpr int kOrbitQuickPress   = -3;
constexpr int kOrbitStationPress = -4;

struct OrbitButton {
  // `tint` covers the inside of the frame with a colour, on the buttons that show a state.
  il2cpp::GcHandle rect, tint, button, icon, label;
};

// A badge of the game's, moved from its button to ours, and where it was.
struct OrbitBadge {
  il2cpp::GcHandle rect, home;
  unity::Vector2   anchor, position;
  size_t           item;
};

struct OrbitMenu {
  int32_t                    id = 0;
  std::span<const OrbitItem> items;
  bool                       right = false;
  // The corner could not be built over, and is left alone.
  bool failed = false;
  // The game's language when it was built.
  LanguageManager::Language language{};
  // The game's corner, the objects built over it, and the part of them shown only while open. The corner is held
  // weakly. The rest are strong, here and in the lists below: nothing else in managed code need refer to a transform,
  // so a weak handle to one could be collected while the object lives. They go when the corner does.
  il2cpp::GcHandle         corner, host, panel, area, disc;
  OrbitButton              root;
  std::vector<OrbitButton> buttons;
  // Holds a spot for each button that shows, in order.
  orbit::Layout layout;
  // The game's parts scaled away to hide them, with the scale to put back. They stay active, so they keep working.
  std::vector<std::pair<il2cpp::GcHandle, unity::Vector3>> hidden;
  std::vector<OrbitBadge>                                  badges;

  bool                                   open     = false;
  float                                  progress = 0.0f;
  SectionID                              opened_in{};
  std::optional<InstantWarpConfirmation> warp_shown;
  std::optional<bool>                    queue_shown;
};

// Never destroyed: freeing a GC handle in a static destructor can run after the runtime has shut down.
auto&                              orbit_menus   = *new std::vector<OrbitMenu>;
int32_t                            orbit_last_id = 0;
mod_settings::NativeCallback<void> orbit_click;
struct OrbitPress {
  int32_t menu;
  int     part;
};
std::optional<OrbitPress> orbit_press;

// Only notes the press; the frame function acts on it, outside the game's own click handling. Each button's receiver
// is a text that says which menu and part it is.
void OrbitClicked(Il2CppObject* receiver, const MethodInfo*)
{
  const auto  id    = static_cast<LocaleTextContext*>(receiver)->Identifier();
  const auto* end   = id.data() + id.size();
  OrbitPress  press = {};
  const auto  menu  = std::from_chars(id.data(), end, press.menu);
  if (menu.ec == std::errc{} && menu.ptr != end && std::from_chars(menu.ptr + 1, end, press.part).ec == std::errc{})
    orbit_press = press;
}

// --- Words ---

// `text` in the game's language. In capitals, since some of the game's texts have no other form.
std::string OrbitWords(const OrbitText& text)
{
  return text.identifier ? GameText(text.identifier, text.category, text.english)
                         : std::string(Translate(text.english));
}

std::string OrbitWarpWords(InstantWarpConfirmation answer)
{
  auto state = OrbitWords(answer == InstantWarpConfirmation::kNone   ? kOrbitOff
                          : answer == InstantWarpConfirmation::kJump ? kOrbitWarpJump
                                                                     : kOrbitWarpWarp);
  // The game's word for a ship in warp ends in a colon, for the time that follows it.
  for (const std::string_view end : {" ", ":", "：", "\u00a0", " "})
    if (state.ends_with(end))
      state.resize(state.size() - end.size());
  const auto item = std::ranges::find(kOrbitShortcuts, Action::kToggleAutoConfirmInstantWarp, &OrbitItem::action);
  return fmt::format("{}: {}", OrbitWords(item->label), state);
}

// The corner buttons' own labels, which the game has no text for.
std::string_view OrbitRootLabel(const OrbitMenu& menu)
{ return Translate(menu.right ? "VIEWS" : "MENU"); }

// --- Building ---

unity::Sprite* OrbitDiscSprite()
{
  static auto& disc = *new unity::ImageAsset;
  return disc.Load(g_embeddedOrbitDisc, g_embeddedOrbitDisc_SIZE, true) ? disc.Sprite() : nullptr;
}

unity::Sprite* OrbitIconSprite(OrbitIcon icon)
{
  static auto& sheet = *new unity::ImageAsset;
  if (!sheet.Load(g_embeddedOrbitIcons, g_embeddedOrbitIcons_SIZE, true))
    return nullptr;
  constexpr int   kColumns = 4;
  constexpr float kCell    = 128.0f;
  const int       cell     = std::to_underlying(icon);
  // Unity counts a texture's rows from the bottom.
  const unity::Rect area{.x      = kCell * static_cast<float>(cell % kColumns),
                         .y      = kCell * static_cast<float>(kColumns - 1 - cell / kColumns),
                         .width  = kCell,
                         .height = kCell};
  return unity::Sprite::Create(sheet.Texture(), area, {0.5f, 0.5f});
}

// Builds the parts of one menu, all on the HUD's layer.
struct OrbitBuilder {
  int32_t          menu;
  int32_t          layer;
  unity::TMP_Text* text_source;

  // An active object under `parent`, centred on a point `position` away from the parent's middle.
  unity::RectTransform* Part(std::string_view name, unity::Transform* parent, float size, unity::Vector2 position = {})
  {
    il2cpp::GcHandle keep;
    auto*            rect = parent ? unity::CreateUiObject(name, parent, keep) : nullptr;
    if (!rect)
      return nullptr;
    auto* object = keep.Get<unity::GameObject>();
    object->SetLayer(layer);
    rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.5f}, {size, size}, position);
    object->SetActive(true);
    return rect;
  }

  unity::Image* Picture(unity::RectTransform* rect, unity::Sprite* sprite, unity::Color color, bool clickable)
  {
    auto* image = rect ? rect->gameObject()->AddComponent<unity::Image>() : nullptr;
    if (!image)
      return nullptr;
    if (sprite)
      image->SetSprite(sprite);
    image->SetPreserveAspect(true);
    image->SetColor(color);
    image->SetRaycastTarget(clickable);
    return image;
  }

  unity::Button* Clickable(unity::RectTransform* rect, unity::Image* face, int part)
  {
    const auto receiver = il2cpp::GcHandle::Strong(LocaleTextContext::New(fmt::format("{}:{}", menu, part)));
    const auto action   = il2cpp::GcHandle::Strong(
        receiver && face ? unity::UnityAction::New(receiver.Get<il2cpp::Object>(), il2cpp::Method(orbit_click.method()))
                         : nullptr);
    auto* button = action ? rect->gameObject()->AddComponent<unity::Button>() : nullptr;
    if (!button || !button->AddListener(action.Get<unity::UnityAction>()))
      return nullptr;
    button->SetTargetGraphic(face);
    return button;
  }

  unity::TMP_Text* Label(unity::RectTransform* rect, std::string_view words, float font_size)
  {
    auto* text = rect ? rect->gameObject()->AddComponent<unity::TextMeshProUGUI>() : nullptr;
    if (!text)
      return nullptr;
    text->SetFont(text_source->font());
    text->SetFontSharedMaterial(text_source->fontSharedMaterial());
    // Longer words wrap onto a second line, then shrink.
    text->SetFontSize(font_size);
    text->SetFontSizeRange(10.0f, font_size);
    text->SetEnableAutoSizing(true);
    text->SetEnableWordWrapping(true);
    text->SetAlignment(unity::TMP_Text::Alignment::Top);
    text->SetColor(kOrbitWhite);
    text->SetRaycastTarget(false);
    text->SetText(words);
    return text;
  }

  // A round button with an icon and a label below it.
  std::optional<OrbitButton> RoundButton(std::string_view name, unity::Transform* parent, float size, int part,
                                         unity::Sprite* face, unity::Sprite* icon, float icon_size,
                                         std::string_view words)
  {
    auto* rect   = Part(name, parent, size);
    auto* frame  = Picture(rect, face, kOrbitWhite, true);
    auto* button = Clickable(rect, frame, part);
    auto* tint =
        button ? Picture(Part("Tint", rect, size), OrbitIconSprite(OrbitIcon::Disc), kOrbitWhite, false) : nullptr;
    if (tint)
      tint->gameObject()->SetActive(false);
    auto* image =
        tint ? Picture(Part("Icon", rect, size * icon_size, {0.0f, size * kOrbitFaceRise}), icon, kOrbitWhite, false)
             : nullptr;
    auto* below = image ? Part("Label", rect, 0.0f, {0.0f, -size / 2.0f - kOrbitLabelHeight / 2.0f}) : nullptr;
    if (below)
      below->SetSizeDelta({std::max(size, kOrbitLabelWidth), kOrbitLabelHeight});
    auto* label = Label(below, words, 19.0f);
    if (!label)
      return std::nullopt;
    return OrbitButton{il2cpp::GcHandle::Strong(rect), il2cpp::GcHandle::Strong(tint), il2cpp::GcHandle::Strong(button),
                       il2cpp::GcHandle::Strong(image), il2cpp::GcHandle::Strong(label)};
  }
};

// The game's button called `name` in `menu`'s corner.
unity::Transform* OrbitGameButton(const OrbitMenu& menu, const char* name)
{
  auto* corner    = menu.corner.Get<ThumbMenuViewController>();
  auto* transform = name && unity::Alive(corner) ? corner->transform() : nullptr;
  return transform ? transform->FindNamed(name) : nullptr;
}

// Builds everything under `host`. False when part of it could not be made.
bool FillOrbitMenu(OrbitMenu& menu, unity::RectTransform* host, unity::RectTransform* large, unity::TMP_Text* text)
{
  auto* object = host->gameObject();
  auto* game   = large->gameObject();
  auto* outer  = unity::RootCanvasOf(large);
  auto* source = game->GetComponent<unity::Image>();
  auto* canvas = outer && source ? object->AddComponent<unity::Canvas>() : nullptr;
  if (!canvas || !object->AddComponent<unity::GraphicRaycaster>())
    return false;
  canvas->SetAdditionalShaderChannels(outer->additionalShaderChannels());

  OrbitBuilder build{menu.id, game->layer(), text};
  auto*        face  = source->sprite();
  auto*        panel = build.Part("Panel", host, 0.0f);
  // Clear, and fitted to the game's part of the screen on opening: it takes every press there that misses the buttons,
  // and cuts off the circle at its edges.
  auto* area = build.Part("Area", panel, 0.0f);
  if (!build.Clickable(area, build.Picture(area, nullptr, {0.0f, 0.0f, 0.0f, 0.0f}, true), kOrbitOutsidePress)
      || !area->gameObject()->AddComponent<unity::RectMask2D>())
    return false;
  // Sized on each opening, for the buttons that show.
  auto* disc = build.Part("Disc", area, 0.0f);
  if (!build.Picture(disc, OrbitDiscSprite(), kOrbitWhite, false))
    return false;
  for (size_t i = 0; i < menu.items.size(); ++i) {
    const auto& item = menu.items[i];
    auto button = build.RoundButton(item.label.english, panel, kOrbitItemSize, static_cast<int>(i), face,
                                    item.game_button ? nullptr : OrbitIconSprite(item.icon), 0.6f, item.label.english);
    if (!button)
      return false;
    menu.buttons.push_back(std::move(*button));
  }
  auto root =
      build.RoundButton("Root", host, kOrbitRootSize, kOrbitRootPress, face,
                        menu.right ? OrbitIconSprite(OrbitIcon::Views) : ModLogoSprite(), 0.62f, OrbitRootLabel(menu));
  if (!root)
    return false;
  menu.root  = std::move(*root);
  menu.panel = il2cpp::GcHandle::Strong(panel);
  menu.area  = il2cpp::GcHandle::Strong(area);
  menu.disc  = il2cpp::GcHandle::Strong(disc);
  panel->gameObject()->SetActive(false);
  return true;
}

// Moves the game's badges to the corner button, or to their own items while the menu is open.
void PlaceOrbitBadges(OrbitMenu& menu)
{
  for (auto& badge : menu.badges) {
    auto* rect   = badge.rect.Get<unity::RectTransform>();
    auto* parent = (menu.open ? menu.buttons[badge.item] : menu.root).rect.Get<unity::RectTransform>();
    if (!unity::Alive(rect) || !unity::Alive(parent))
      continue;
    rect->SetParent(parent, false);
    // The first badge sits top right, as in the game. The second goes top left when both share the corner button.
    const bool           left = !menu.open && &badge != &menu.badges.front();
    const unity::Vector2 corner{left ? 0.0f : 1.0f, 1.0f};
    rect->SetAnchorMin(corner);
    rect->SetAnchorMax(corner);
    rect->SetAnchoredPosition({left ? 16.0f : -16.0f, -16.0f});
  }
}

// Hides the game's buttons, once ours are ready to stand in for them.
void HideOrbitCorner(OrbitMenu& menu, unity::Transform* parent, unity::Transform* host)
{
  for (size_t i = 0; i < menu.items.size(); ++i) {
    auto* button = OrbitGameButton(menu, menu.items[i].game_button);
    auto* found  = button ? button->Find("PipContainer") : nullptr;
    if (auto* rect = found ? found->As<unity::RectTransform>() : nullptr)
      menu.badges.push_back({il2cpp::GcHandle::Strong(rect), il2cpp::GcHandle::Strong(button), rect->anchorMin(),
                             rect->anchoredPosition(), i});
  }
  PlaceOrbitBadges(menu);
  for (auto* child : parent->Children()) {
    // The glow of an attack on the alliance still shows, round the new button.
    if (!child || child == host || child->gameObject()->NameIs("VFXContainer"))
      continue;
    menu.hidden.emplace_back(il2cpp::GcHandle::Strong(child), child->localScale());
    child->SetLocalScale({0.0f, 0.0f, 0.0f});
  }
}

// A corner of the HUD, with the game's buttons still showing.
OrbitMenu FindOrbitCorner(ThumbMenuViewController* corner)
{
  OrbitMenu menu;
  menu.id     = ++orbit_last_id;
  menu.corner = il2cpp::GcHandle::Weak(corner);
  auto* found = OrbitGameButton(menu, "LargeButton");
  auto* large = found ? found->As<unity::RectTransform>() : nullptr;
  menu.failed = !large;
  if (large)
    menu.right = large->anchorMin().x > 0.5f;
  else
    spdlog::warn("[OrbitMenus] a corner of the HUD has no large button to replace; leaving it alone");
  menu.items = menu.right ? std::span<const OrbitItem>(kOrbitViews) : std::span<const OrbitItem>(kOrbitShortcuts);
  return menu;
}

// Puts our button and its menu in the corner. False when they could not be made; the game's buttons then stay.
bool BuildOrbitMenu(OrbitMenu& menu)
{
  menu.language   = GameLanguage();
  auto* found     = OrbitGameButton(menu, "LargeButton");
  auto* large     = found ? found->As<unity::RectTransform>() : nullptr;
  auto* parent    = large ? large->parent() : nullptr;
  auto* text_rect = OrbitGameButton(menu, "Large_Text");
  auto* text      = text_rect ? text_rect->gameObject()->GetComponent<unity::TextMeshProUGUI>() : nullptr;

  il2cpp::GcHandle keep;
  auto*            host = parent && text ? unity::CreateUiObject("ModOrbitMenu", parent, keep) : nullptr;
  if (!host)
    return false;
  auto* object = keep.Get<unity::GameObject>();
  object->SetLayer(large->gameObject()->layer());
  host->Place(large->anchorMin(), large->anchorMax(), {0.5f, 0.5f}, {0.0f, 0.0f}, large->anchoredPosition());
  object->SetActive(true);
  if (!FillOrbitMenu(menu, host, large, text)) {
    unity::Destroy(object);
    return false;
  }
  menu.host = il2cpp::GcHandle::Strong(host);
  HideOrbitCorner(menu, parent, host);
  return true;
}

// Takes `menu` down and shows the game's buttons again.
void RemoveOrbitMenu(OrbitMenu& menu)
{
  for (auto& badge : menu.badges) {
    auto* rect = badge.rect.Get<unity::RectTransform>();
    auto* home = badge.home.Get<unity::Transform>();
    if (!unity::Alive(rect) || !unity::Alive(home))
      continue;
    rect->SetParent(home, false);
    rect->SetAnchorMin(badge.anchor);
    rect->SetAnchorMax(badge.anchor);
    rect->SetAnchoredPosition(badge.position);
  }
  for (auto& [handle, scale] : menu.hidden)
    if (auto* part = handle.Get<unity::Transform>(); unity::Alive(part))
      part->SetLocalScale(scale);
  if (auto* host = menu.host.Get<unity::RectTransform>(); unity::Alive(host))
    unity::Destroy(host->gameObject());
  menu.host.Reset();
  menu.open = false;
  menu.warp_shown.reset();
  menu.queue_shown.reset();
  menu.buttons.clear();
  menu.badges.clear();
  menu.hidden.clear();
}

// --- Opening and closing ---

// Colours the instant warp button by what it answers prompts with.
void ShowOrbitWarp(OrbitMenu& menu)
{
  const auto answer = Config::Get().ui.auto_confirm_instant_warp;
  if (menu.warp_shown == answer)
    return;
  menu.warp_shown = answer;
  const auto item = std::ranges::find(menu.items, Action::kToggleAutoConfirmInstantWarp, &OrbitItem::action);
  if (item == menu.items.end())
    return;
  const auto& button = menu.buttons[static_cast<size_t>(item - menu.items.begin())];
  const bool  off    = answer == InstantWarpConfirmation::kNone;
  const bool  jump   = answer == InstantWarpConfirmation::kJump;
  auto*       tint   = button.tint.Get<unity::Image>();
  // Off is the game's own blue.
  tint->gameObject()->SetActive(!off);
  tint->SetColor(jump ? kOrbitPink : kOrbitNavy);
  button.icon.Get<unity::Image>()->SetColor(jump ? kOrbitDark : kOrbitWhite);
  button.label.Get<unity::TMP_Text>()->SetText(OrbitWarpWords(answer));
}

// Colours the attack queue button by whether the queue is on.
void ShowOrbitQueue(OrbitMenu& menu)
{
  const bool on = Config::Get().control.queue_enabled;
  if (menu.queue_shown == on)
    return;
  menu.queue_shown = on;
  const auto item  = std::ranges::find(menu.items, Action::kToggleQueue, &OrbitItem::action);
  if (item == menu.items.end())
    return;
  const auto& button = menu.buttons[static_cast<size_t>(item - menu.items.begin())];
  auto*       tint   = button.tint.Get<unity::Image>();
  tint->gameObject()->SetActive(true);
  tint->SetColor(on ? kOrbitGreen : kOrbitMaroon);
  button.label.Get<unity::TMP_Text>()->SetText(
      fmt::format("{}: {}", OrbitWords(item->label), OrbitWords(on ? kOrbitOn : kOrbitOff)));
}

// Shows the buttons the player's Operations level has unlocked, and makes room for just those. Read on each opening,
// since the level can rise, or load after the corner is built.
void ShowOrbitUnlocked(OrbitMenu& menu)
{
  auto* manager = UserProfileManager::Existing();
  auto* profile = manager ? manager->GetLocalUserProfile() : nullptr;
  int   shown   = 0;
  int   inner   = 0;
  for (size_t i = 0; i < menu.items.size(); ++i) {
    const int32_t needed   = menu.items[i].min_ops_level;
    const bool    unlocked = needed == 0 || (profile && profile->Level() >= needed);
    menu.buttons[i].rect.Get<unity::RectTransform>()->gameObject()->SetActive(unlocked);
    shown += unlocked;
    inner += unlocked && menu.items[i].inner;
  }
  menu.layout      = orbit::Arrange(shown, inner);
  const float size = menu.layout.reach * 2.0f;
  menu.disc.Get<unity::RectTransform>()->SetSizeDelta({size, size});
}

// Moves the buttons out from the corner button; `progress` runs from 0 to 1.
void SpreadOrbitMenu(OrbitMenu& menu)
{
  const float rest = 1.0f - menu.progress;
  const float out  = 1.0f - rest * rest * rest;
  size_t      next = 0;
  for (size_t i = 0; i < menu.buttons.size(); ++i) {
    auto* rect = menu.buttons[i].rect.Get<unity::RectTransform>();
    if (!rect->gameObject()->activeSelf())
      continue;
    const auto spot = menu.layout.spots[next++];
    rect->SetAnchoredPosition({(menu.right ? -spot.x : spot.x) * out, spot.y * out});
    rect->SetLocalScale({out, out, 1.0f});
  }
  menu.disc.Get<unity::RectTransform>()->SetLocalScale({out, out, 1.0f});
}

// Fits the menu's area to the game's part of the screen, which docked chat narrows, and keeps the circle round the
// corner button.
void FitOrbitArea(OrbitMenu& menu)
{
  auto* host  = menu.host.Get<unity::RectTransform>();
  auto* frame = host->FindInParents<UIFrameComponent>();
  auto* root  = frame ? nullptr : unity::RootCanvasOf(host);
  auto* space = frame ? frame->transform() : root ? root->transform() : nullptr;
  auto* game  = space ? space->As<unity::RectTransform>() : nullptr;
  if (!game)
    return;
  const auto rect = game->rect();
  const auto low  = host->InverseTransformPoint(game->TransformPoint({rect.x, rect.y, 0.0f}));
  const auto high =
      host->InverseTransformPoint(game->TransformPoint({rect.x + rect.width, rect.y + rect.height, 0.0f}));
  const unity::Vector2 middle{(low.x + high.x) / 2.0f, (low.y + high.y) / 2.0f};
  auto*                area = menu.area.Get<unity::RectTransform>();
  area->SetSizeDelta({high.x - low.x, high.y - low.y});
  area->SetAnchoredPosition(middle);
  menu.disc.Get<unity::RectTransform>()->SetAnchoredPosition({-middle.x, -middle.y});
}

bool OrbitContainsMouse(unity::RectTransform* area)
{
  if (!unity::Alive(area))
    return false;
  const auto mouse = unity::Input::mousePosition();
  const auto local = unity::RectTransformUtility::ScreenPointToLocalPointInRectangle(
      area, {mouse.x, mouse.y}, unity::CanvasCamera(unity::RootCanvasOf(area)));
  const auto rect = area->rect();
  return local && local->x >= rect.x && local->x <= rect.x + rect.width && local->y >= rect.y
         && local->y <= rect.y + rect.height;
}

// Draws the open menu above the rest of the HUD, so that the whole screen closes it. The game puts each of its canvases
// on a sorting layer, from Background, Default and Hud up through Frame to Tutorial, Dialog and Loading, and the layer
// counts before the order. A corner can be on a lower layer than the buttons near it, so the menu goes on Frame: above
// the HUD's layers, below the game's dialogs.
void RaiseOrbitMenu(OrbitMenu& menu, bool raise)
{
  auto* canvas = menu.host.Get<unity::RectTransform>()->gameObject()->GetComponent<unity::Canvas>();
  // Unity keeps a layer and order set on a nested canvas only while it overrides its parent's.
  canvas->SetOverrideSorting(raise);
  if (raise) {
    canvas->SetSortingLayerName("Frame");
    canvas->SetSortingOrder(kOrbitSortOrder);
  }
}

void SetOrbitMenuOpen(OrbitMenu& menu, bool open)
{
  menu.open     = open;
  menu.progress = 0.0f;
  auto* panel   = menu.panel.Get<unity::RectTransform>()->gameObject();
  // The badges only ever move between active parents, so that the game does not see them switched off.
  if (open)
    panel->SetActive(true);
  PlaceOrbitBadges(menu);
  RaiseOrbitMenu(menu, open);
  if (open) {
    menu.opened_in = Hub::CurrentSection();
    ShowOrbitUnlocked(menu);
    for (size_t i = 0; i < menu.items.size(); ++i) {
      const auto& item   = menu.items[i];
      const auto& button = menu.buttons[i];
      // Read on each opening, since the game can still be loading its texts when the corner is built.
      if (item.action != Action::kToggleAutoConfirmInstantWarp && item.action != Action::kToggleQueue)
        button.label.Get<unity::TMP_Text>()->SetText(OrbitWords(item.label));
      if (item.view) {
        const bool here = *item.view == menu.opened_in;
        button.button.Get<unity::Button>()->SetInteractable(!here);
        button.icon.Get<unity::Image>()->SetColor(here ? kOrbitFaded : kOrbitWhite);
        button.label.Get<unity::TMP_Text>()->SetColor(here ? kOrbitFaded : kOrbitWhite);
      }
      auto* game = OrbitGameButton(menu, item.game_button);
      auto* icon = game ? game->Find("Icon") : nullptr;
      if (auto* image = icon ? icon->gameObject()->GetComponent<unity::Image>() : nullptr)
        button.icon.Get<unity::Image>()->SetSprite(image->sprite());
    }
    menu.warp_shown.reset();
    menu.queue_shown.reset();
    ShowOrbitWarp(menu);
    ShowOrbitQueue(menu);
    FitOrbitArea(menu);
    SpreadOrbitMenu(menu);
  }
  if (!open)
    panel->SetActive(false);
}

// The game's own view button in `menu`'s corner, or null when the current view has none there. The corner reuses its
// buttons, so the current binding is read on each press.
unity::Button* OrbitGameViewButton(const OrbitMenu& menu, SectionID section)
{
  auto* corner = menu.corner.Get<ThumbMenuViewController>();
  auto* object = unity::Alive(corner) ? corner->gameObject() : nullptr;
  if (!object)
    return nullptr;
  for (auto* widget : il2cpp::Items(object->GetComponentsInChildren<SectionChangeActionWidget>(false))) {
    auto* context = widget ? widget->Context() : nullptr;
    auto* bound   = context ? context->As<ThumbActionContext>() : nullptr;
    auto* action  = bound ? bound->action() : nullptr;
    if (action && action->sectionID() == section)
      return widget->button();
  }
  return nullptr;
}

void OpenOrbitView(OrbitMenu& menu, Action destination, bool restore, bool right_click = false)
{
  if (menu.open)
    SetOrbitMenuOpen(menu, false);
  const bool galaxy  = destination == Action::kShowGalaxy;
  const auto section = galaxy ? SectionID::Navigation_Galaxy : SectionID::Navigation_System;
  auto*      button  = restore ? nullptr : OrbitGameViewButton(menu, section);
  if (button && (!unity::ActiveAndEnabled(button) || !button->IsInteractable()))
    return;
  if (right_click)
    ClearOrbitTarget();
  if (restore) {
    OpenScreen(destination);
  } else if (button) {
    button->Press();
  } else if (galaxy) {
    OpenScreen(Action::kNativeShortcutGalaxy);
  } else {
    NavigationSectionManager::ChangeNavigationSection(section);
  }
}

void RunOrbitItem(OrbitMenu& menu, const OrbitItem& item)
{
  if (!item.action) {
    SetOrbitMenuOpen(menu, false);
    if (!NavigationSectionManager::ViewHome())
      spdlog::warn("[OrbitMenus] the game has not loaded where your station is");
    return;
  }
  if (item.action == Action::kToggleAutoConfirmInstantWarp) {
    // Stays open, to show the new state or step again.
    CycleInstantWarpConfirmation();
    return;
  }
  if (item.action == Action::kToggleQueue) {
    ToggleActionQueue();
    return;
  }
  if (item.action == Action::kShowGalaxy || item.action == Action::kShowSystem) {
    const auto& ui = Config::Get().ui;
    const bool restore = item.action == Action::kShowGalaxy ? ui.orbit_galaxy_button == OrbitGalaxyButton::kMod
                                                            : ui.orbit_system_restore_view;
    OpenOrbitView(menu, *item.action, restore);
    return;
  }
  auto* game   = OrbitGameButton(menu, item.game_button);
  auto* button = game ? game->gameObject()->GetComponent<unity::Button>() : nullptr;
  SetOrbitMenuOpen(menu, false);
  if (unity::ActiveAndEnabled(button) && button->IsInteractable())
    button->Press();
  else
    OpenScreen(*item.action);
}

Action OrbitStationView(SectionID current, bool interior_first)
{
  if (current == SectionID::Starbase_Exterior)
    return Action::kShowStationInterior;
  if (current == SectionID::Starbase_Interior)
    return Action::kShowStationExterior;
  return interior_first ? Action::kShowStationInterior : Action::kShowStationExterior;
}

void UpdateOrbitMenu(OrbitMenu& menu, std::optional<int> pressed)
{
  if (menu.open || pressed == kOrbitQuickPress || pressed == kOrbitStationPress) {
    auto* sections = Hub::Sections();
    if (!CanvasController::OnScreen(menu.corner.Get<ThumbMenuViewController>()) || !sections
        || sections->IsSectionChangeInProgress() || (menu.open && sections->CurrentSection() != menu.opened_in)) {
      if (menu.open)
        SetOrbitMenuOpen(menu, false);
      return;
    }
  }
  if (pressed == kOrbitStationPress) {
    if (menu.open)
      SetOrbitMenuOpen(menu, false);
    ClearOrbitTarget();
    OpenScreen(OrbitStationView(Hub::CurrentSection(), Config::Get().ui.orbit_station_interior_first));
    return;
  }
  if (pressed == kOrbitQuickPress) {
    if (menu.right && Hub::IsInSystemOrGalaxyOrStarbase()) {
      const auto target = Hub::CurrentSection() == SectionID::Navigation_System ? Action::kShowGalaxy
                                                                              : Action::kShowSystem;
      OpenOrbitView(menu, target, Config::Get().ui.orbit_right_click_restore_view, true);
    }
    return;
  }
  if (pressed == kOrbitRootPress)
    SetOrbitMenuOpen(menu, !menu.open);
  else if (pressed && menu.open) {
    if (*pressed >= 0 && static_cast<size_t>(*pressed) < menu.items.size())
      RunOrbitItem(menu, menu.items[static_cast<size_t>(*pressed)]);
    else
      SetOrbitMenuOpen(menu, false);
  }
  if (!menu.open)
    return;
  // Chat can open, close or be resized under an open menu.
  FitOrbitArea(menu);
  if (unity::Input::GetKeyDown(unity::KeyCode::Mouse0) && !OrbitContainsMouse(menu.area.Get<unity::RectTransform>())) {
    SetOrbitMenuOpen(menu, false);
    return;
  }
  ShowOrbitWarp(menu);
  ShowOrbitQueue(menu);
  if (menu.progress < 1.0f) {
    menu.progress = std::min(menu.progress + unity::Time::deltaTime() / kOrbitOpenTime, 1.0f);
    SpreadOrbitMenu(menu);
  }
}

void OrbitMenusFrame()
{
  const auto press = std::exchange(orbit_press, std::nullopt);
  // Copied: opening a screen can reload the settings.
  const bool left = Config::Get().ui.orbit_menu_left, right = Config::Get().ui.orbit_menu_right;
  if (!left && !right && orbit_menus.empty())
    return;
  // A corner the game has destroyed took its menu with it.
  std::erase_if(orbit_menus, [](const OrbitMenu& menu) { return !unity::Alive(menu.corner.Get()); });
  for (auto* corner : unity::Instances<ThumbMenuViewController>())
    if (unity::ActiveAndEnabled(corner)
        && std::ranges::none_of(orbit_menus, [&](const auto& menu) { return menu.corner.Get() == corner; }))
      orbit_menus.push_back(FindOrbitCorner(corner));
  const auto language = GameLanguage();
  const bool allowed  = TutorialManager::Completed();
  for (auto& menu : orbit_menus) {
    const bool on    = allowed && !menu.failed && (menu.right ? right : left);
    const bool built = unity::Alive(menu.host.Get());
    // Another language can need another font, so the corner is built again.
    if (built && (!on || menu.language != language)) {
      if (menu.open)
        SetOrbitMenuOpen(menu, false);
      RemoveOrbitMenu(menu);
    } else if (built) {
      // Shortcuts run on mouse-down, before Unity sends the click on release. The open panel owns the
      // whole game area, including presses between buttons, but leaves docked chat alone.
      if (unity::Key::Down(unity::KeyCode::Mouse1)
          && CanvasController::OnScreen(menu.corner.Get<ThumbMenuViewController>())
          && (OrbitContainsMouse(menu.root.rect.Get<unity::RectTransform>())
              || (menu.open && OrbitContainsMouse(menu.area.Get<unity::RectTransform>()))))
        unity::Key::ConsumeDown(unity::KeyCode::Mouse1);
      UpdateOrbitMenu(menu, press && press->menu == menu.id ? std::optional(press->part) : std::nullopt);
    } else if (on && !BuildOrbitMenu(menu)) {
      menu.failed = true;
      menu.buttons.clear();
      spdlog::warn("[OrbitMenus] could not build the {} menu; leaving the game's buttons",
                   menu.right ? "right" : "left");
    }
  }
}

// The menus themselves stay known: a corner that outlives the reload still has its buttons hidden.
void ResetOrbitMenus()
{ orbit_press.reset(); }

bool InstallOrbitMenus()
{
  if (orbit_click.Initialize(InstanceMethodLike<LocaleTextContext>(IL2CPP_TYPE_VOID, {}).Info(), OrbitClicked)) {
    if (!InstallButtonPointerClick())
      spdlog::warn("[OrbitMenus] right-click navigation unavailable");
    return true;
  }
  spdlog::warn("[OrbitMenus] the game has no method to model a button press on");
  return false;
}
} // namespace

bool QueueOrbitRightClick(unity::Button* button)
{
  for (const auto& menu : orbit_menus) {
    if (menu.right && menu.root.button.Get<unity::Button>() == button && button->IsInteractable()) {
      // Capture Shift at click time, before the next frame dispatches the press.
      unity::Key::Poll();
      const bool shift =
          unity::Key::Pressed(unity::KeyCode::LeftShift) || unity::Key::Pressed(unity::KeyCode::RightShift);
      orbit_press = OrbitPress{menu.id, shift ? kOrbitStationPress : kOrbitQuickPress};
      return true;
    }
  }
  return false;
}

// Needs the object tracker to find the corners.
const Feature kOrbitMenus{"OrbitMenus", &Config::Patches::objecttracker, InstallOrbitMenus, OrbitMenusFrame,
                          ResetOrbitMenus};
