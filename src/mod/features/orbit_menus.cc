// [ui] orbit_menu_left and orbit_menu_right: fold the buttons in a bottom corner of the HUD into one. Pressing it
// opens a ring of buttons on a dark circle: shortcuts on the left, views on the right. Pressing anywhere else closes
// it.

#include "config.h"
#include "features/features.h"
#include "features/game_language.h"
#include "features/orbit_layout.h"
#include "features/settings_about.h"
#include "features/system_picker.h"
#include "mod.h"
#include "settings/native_boolean_callback.h"
#include "shortcuts.h"

#include "game/app.h"
#include "game/hud.h"
#include "game/settings.h"
#include "game/starbase.h"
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
#include <chrono>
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
  Disc        = 14,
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
  // The screen it opens, or the setting it steps through.
  Action action;
  // The game's own button in the corner, which it presses and borrows the icon and badge of.
  const char* game_button = nullptr;
  // The view it opens, which cannot be opened again from itself.
  std::optional<SectionID> view = std::nullopt;
  bool                     veil = false;
};

// The game names its corner buttons by the section they open. The other texts are the titles of the screens.
constexpr OrbitItem kOrbitShortcuts[] = {
    {{"section_-935189311", "thumb_buttons", "ALLIANCE"}, OrbitIcon::Disc, Action::kShowAlliance, "LargeButton"},
    {{"section_-461074414", "thumb_buttons", "INBOX"}, OrbitIcon::Disc, Action::kShowBattlelogs, "SmallButton"},
    {{"game_settings_quality_auto", "game_settings", "AUTO"},
     OrbitIcon::InstantWarp,
     Action::kToggleAutoConfirmInstantWarp},
    {{"research_screen_title", "research", "RESEARCH"}, OrbitIcon::Research, Action::kShowResearch},
    {{"away_teams_title", "away_teams", "AWAY TEAMS"}, OrbitIcon::AwayTeams, Action::kShowAwayTeam},
    {{"officer_screen_title", "fleet_commander", "COMMANDERS"}, OrbitIcon::Commanders, Action::kShowCommander},
    {{"bookmarks_search_coordinates_title", "bookmarks", "COORDINATES"}, OrbitIcon::Coordinates, Action::kShowLookup},
    {{"game_settings_title", "game_settings", "SETTINGS"}, OrbitIcon::Settings, Action::kShowSettings},
};

constexpr OrbitItem kOrbitViews[] = {
    {{nullptr, nullptr, "SYSTEMS"}, OrbitIcon::System, Action::kShowSystem},
    {{"section_-1300757605", "thumb_buttons", "GALAXY"},
     OrbitIcon::Galaxy,
     Action::kShowGalaxy,
     nullptr,
     SectionID::Navigation_Galaxy},
    {{nullptr, nullptr, "VEIL"}, OrbitIcon::Galaxy, Action::kShowGalaxy, nullptr, SectionID::Navigation_Galaxy, true},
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
    // A name, which the game has no button or title for.
    {{nullptr, nullptr, "HAVEN"}, OrbitIcon::Haven, Action::kShowHaven, nullptr, SectionID::Starbase_Planetary},
};

// What the instant warp button answers prompts with.
constexpr OrbitText kOrbitWarpOff{"game_settings_option_off", "game_settings", "OFF"};
constexpr OrbitText kOrbitWarpWarp{"fleetbar_in_warp", "fleet_bar", "WARP"};
constexpr OrbitText kOrbitWarpJump{"navigation_viewer_set_course_instant", "navigation", "JUMP"};

// --- State ---

constexpr unity::Color kOrbitWhite{1.0f, 1.0f, 1.0f, 1.0f};
constexpr unity::Color kOrbitNavy{0.09f, 0.17f, 0.45f, 1.0f};
constexpr unity::Color kOrbitPink{1.0f, 0.74f, 0.85f, 1.0f};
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
constexpr int   kOrbitRootPress       = -1;
constexpr int   kOrbitOutsidePress    = -2;
constexpr int   kOrbitSystemsBack     = -3;
constexpr int   kOrbitSystemsPrevious = -4;
constexpr int   kOrbitSystemsNext     = -5;
constexpr int   kOrbitSystemRow       = 1000;
constexpr float kOrbitSystemsWidth    = 340.0f;
constexpr float kOrbitSystemsHeight   = 350.0f;

struct OrbitButton {
  il2cpp::GcHandle rect, frame, button, icon, label;
};

// A badge of the game's, moved from its button to ours, and where it was.
struct OrbitBadge {
  il2cpp::GcHandle rect, home;
  unity::Vector2   anchor, position;
  size_t           item;
};

struct OrbitSystemRow {
  il2cpp::GcHandle rect, button, label;
};

struct OrbitSystems {
  il2cpp::GcHandle                                     root, previous, next, page_label;
  std::vector<il2cpp::GcHandle>                        retained;
  std::array<OrbitSystemRow, system_picker::kPageSize> rows;
  std::vector<system_picker::Entry>                    entries;
  size_t                                               page       = 0;
  uint64_t                                             generation = 0;
  std::chrono::steady_clock::time_point                refresh_at{};
  bool                                                 open = false;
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
  orbit::Layout            layout;
  // The game's parts scaled away to hide them, with the scale to put back. They stay active, so they keep working.
  std::vector<std::pair<il2cpp::GcHandle, unity::Vector3>> hidden;
  std::vector<OrbitBadge>                                  badges;
  // The game's round button face.
  il2cpp::GcHandle face;

  bool                                   open     = false;
  float                                  progress = 0.0f;
  SectionID                              opened_in{};
  std::optional<InstantWarpConfirmation> warp_shown;
  OrbitSystems                           systems;
  std::string                            systems_build_failure;
};

// Never destroyed: freeing a GC handle in a static destructor can run after the runtime has shut down.
auto&                              orbit_menus   = *new std::vector<OrbitMenu>;
int32_t                            orbit_last_id = 0;
mod_settings::NativeCallback<void> orbit_click;
struct OrbitPress {
  int32_t  menu;
  int      part;
  uint64_t system_generation = 0;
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
  if (menu.ec == std::errc{} && menu.ptr != end && std::from_chars(menu.ptr + 1, end, press.part).ec == std::errc{}) {
    if (press.part >= kOrbitSystemRow)
      for (const auto& open_menu : orbit_menus)
        if (open_menu.id == press.menu)
          press.system_generation = open_menu.systems.generation;
    orbit_press = press;
  }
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
  auto state = OrbitWords(answer == InstantWarpConfirmation::kNone   ? kOrbitWarpOff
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
    auto* image =
        button ? Picture(Part("Icon", rect, size * icon_size, {0.0f, size * kOrbitFaceRise}), icon, kOrbitWhite, false)
               : nullptr;
    auto* below = image ? Part("Label", rect, 0.0f, {0.0f, -size / 2.0f - kOrbitLabelHeight / 2.0f}) : nullptr;
    if (below)
      below->SetSizeDelta({std::max(size, kOrbitLabelWidth), kOrbitLabelHeight});
    auto* label = Label(below, words, 19.0f);
    if (!label)
      return std::nullopt;
    return OrbitButton{il2cpp::GcHandle::Strong(rect), il2cpp::GcHandle::Strong(frame),
                       il2cpp::GcHandle::Strong(button), il2cpp::GcHandle::Strong(image),
                       il2cpp::GcHandle::Strong(label)};
  }
};

// The game's button called `name` in `menu`'s corner.
unity::Transform* OrbitGameButton(const OrbitMenu& menu, const char* name)
{
  auto* corner    = menu.corner.Get<ThumbMenuViewController>();
  auto* transform = name && unity::Alive(corner) ? corner->transform() : nullptr;
  return transform ? transform->FindNamed(name) : nullptr;
}

std::optional<system_picker::Address> OrbitSystemAddress(NodeAddress* address)
{
  if (!address)
    return std::nullopt;
  auto       root     = il2cpp::GcHandle::Strong(address);
  const auto instance = address->TryCall<"get_Instance", int32_t>();
  const auto galaxy   = address->TryCall<"get_Galaxy", int64_t>();
  const auto system   = address->TryCall<"get_System", int64_t>();
  if (!instance || !galaxy || !system)
    return std::nullopt;
  const system_picker::Address result{instance.value, galaxy.value, system.value};
  return system_picker::Valid(result) ? std::optional(result) : std::nullopt;
}

std::vector<system_picker::Entry> OrbitReadSystems()
{
  std::vector<system_picker::Entry> result;
  auto                              station = il2cpp::GcHandle::Strong(StarbaseManager::Instance());
  auto       home = il2cpp::GcHandle::Strong(station ? station.Get<StarbaseManager>()->GetHomeStarbaseData() : nullptr);
  const auto home_address = OrbitSystemAddress(home ? home.Get<StarbaseData>()->Address() : nullptr);
  if (home_address)
    system_picker::Add(result, *home_address, true);
  else
    result.push_back({{}, {}, true, {}});

  auto* bar     = unity::Newest<FleetBarViewController>();
  auto  context = il2cpp::GcHandle::Strong(bar ? bar->CanvasContext() : nullptr);
  auto  fleets  = il2cpp::GcHandle::Strong(context ? context.Get<FleetBarContext>()->FleetData() : nullptr);
  for (auto* fleet : il2cpp::Items(fleets.Get<il2cpp::Array<FleetPlayerData*>>())) {
    if (!fleet || !fleet->HasShip() || !fleet->IsDeployed() || fleet->IsHome())
      continue;
    if (const auto address = OrbitSystemAddress(fleet->Address()))
      system_picker::Add(result, *address, false, fleet->Index());
  }
  auto world = il2cpp::GcHandle::Strong(GameWorldManager::Existing());
  for (auto& entry : result) {
    if (!system_picker::Valid(entry.address))
      continue;
    auto node =
        il2cpp::GcHandle::Strong(world ? world.Get<GameWorldManager>()->GetTreeNode(entry.address.system) : nullptr);
    auto attributes = il2cpp::GcHandle::Strong(node ? node.Get<TreeNode>()->ParsedAttributes() : nullptr);
    entry.name      = attributes ? attributes.Get<TreeNodeAttributes>()->Name() : std::string{};
    if (entry.name.empty())
      entry.name = fmt::format("{} {}", Translate("SYSTEM"), entry.address.system);
  }
  std::ranges::sort(result.begin() + 1, result.end(), {}, &system_picker::Entry::name);
  return result;
}

bool BuildOrbitSystems(OrbitMenu& menu)
{
  const auto report = [&](std::string_view stage) {
    if (menu.systems_build_failure != stage) {
      menu.systems_build_failure = stage;
      spdlog::warn("[OrbitMenus] Could not build the systems list: {}", stage);
    }
    return false;
  };
  auto* host   = menu.panel.Get<unity::RectTransform>();
  auto* source = menu.root.label.Get<unity::TMP_Text>();
  if (!host || !source)
    return report("menu panel or source font is unavailable");
  OrbitBuilder build{menu.id, host->gameObject()->layer(), source};
  auto*        root = build.Part("SystemsList", host, 0.0f);
  if (!root)
    return report("list container creation failed");
  OrbitSystems picker;
  picker.root = il2cpp::GcHandle::Strong(root);
  root->SetSizeDelta({kOrbitSystemsWidth, kOrbitSystemsHeight});
  const auto fail = [&](std::string_view stage) {
    root->gameObject()->SetActive(false);
    unity::Destroy(root->gameObject());
    return report(stage);
  };
  if (!build.Picture(root, nullptr, {0.035f, 0.075f, 0.10f, 0.98f}, true))
    return fail("list background creation failed");
  auto* title_rect = build.Part("Title", root, 0.0f, {0.0f, 153.0f});
  if (!title_rect)
    return fail("title container creation failed");
  title_rect->SetSizeDelta({230.0f, 32.0f});
  auto* title = build.Label(title_rect, Translate("SYSTEMS"), 20.0f);
  if (!title)
    return fail("title text creation failed");
  picker.retained.push_back(il2cpp::GcHandle::Strong(title));
  const auto small_button = [&](std::string_view name, unity::Vector2 position, int part,
                                std::string_view label) -> unity::Button* {
    auto* rect   = build.Part(name, root, 34.0f, position);
    auto* face   = build.Picture(rect, nullptr, {0.11f, 0.21f, 0.28f, 1.0f}, true);
    auto* button = build.Clickable(rect, face, part);
    // Image and TMP_Text are both Graphics; Unity allows only one Graphic on an object.
    auto* text_rect = button ? build.Part("Label", rect, 30.0f) : nullptr;
    auto* text      = text_rect ? build.Label(text_rect, label, 22.0f) : nullptr;
    if (!text)
      return nullptr;
    text->SetAlignment(unity::TMP_Text::Alignment::Center);
    picker.retained.push_back(il2cpp::GcHandle::Strong(button));
    picker.retained.push_back(il2cpp::GcHandle::Strong(text));
    return button;
  };
  if (!small_button("BackToViews", {-146.0f, 152.0f}, kOrbitSystemsBack, "<"))
    return fail("Back button or its text creation failed");
  for (size_t i = 0; i < picker.rows.size(); ++i) {
    auto* rect = build.Part(fmt::format("SystemRow{}", i), root, 0.0f, {0.0f, 105.0f - 52.0f * static_cast<float>(i)});
    if (!rect)
      return fail(fmt::format("system row {} container creation failed", i));
    rect->SetSizeDelta({324.0f, 48.0f});
    auto* face       = build.Picture(rect, nullptr, {0.09f, 0.17f, 0.22f, 1.0f}, true);
    auto* button     = build.Clickable(rect, face, kOrbitSystemRow + static_cast<int>(i));
    auto* label_rect = build.Part("Text", rect, 0.0f);
    if (!button || !label_rect)
      return fail(fmt::format("system row {} button creation failed", i));
    label_rect->SetSizeDelta({308.0f, 44.0f});
    auto* label = build.Label(label_rect, {}, 18.0f);
    if (!label)
      return fail(fmt::format("system row {} text creation failed", i));
    label->SetRichText(false);
    picker.rows[i] = {il2cpp::GcHandle::Strong(rect), il2cpp::GcHandle::Strong(button),
                      il2cpp::GcHandle::Strong(label)};
  }
  picker.previous =
      il2cpp::GcHandle::Strong(small_button("PreviousPage", {-60.0f, -148.0f}, kOrbitSystemsPrevious, "<"));
  picker.next     = il2cpp::GcHandle::Strong(small_button("NextPage", {60.0f, -148.0f}, kOrbitSystemsNext, ">"));
  auto* page_rect = build.Part("Page", root, 0.0f, {0.0f, -148.0f});
  if (!picker.previous || !picker.next || !page_rect)
    return fail("page controls creation failed");
  page_rect->SetSizeDelta({72.0f, 32.0f});
  auto* page_label = build.Label(page_rect, {}, 16.0f);
  if (!page_label)
    return fail("page counter text creation failed");
  page_label->SetAlignment(unity::TMP_Text::Alignment::Center);
  picker.page_label = il2cpp::GcHandle::Strong(page_label);
  root->gameObject()->SetActive(false);
  menu.systems = std::move(picker);
  menu.systems_build_failure.clear();
  return true;
}

void RenderOrbitSystems(OrbitMenu& menu)
{
  auto& picker = menu.systems;
  picker.page  = system_picker::ClampPage(picker.page, picker.entries.size());
  ++picker.generation;
  for (size_t i = 0; i < picker.rows.size(); ++i) {
    const auto  index = picker.page * system_picker::kPageSize + i;
    const auto& row   = picker.rows[i];
    row.rect.Get<unity::RectTransform>()->gameObject()->SetActive(index < picker.entries.size());
    if (index >= picker.entries.size())
      continue;
    const auto& entry = picker.entries[index];
    std::string label = entry.home ? std::string(Translate("HOME")) : std::string{};
    if (!entry.name.empty())
      label += (label.empty() ? "" : " - ") + entry.name;
    if (!entry.docks.empty()) {
      label += "\n";
      for (size_t dock = 0; dock < entry.docks.size(); ++dock) {
        if (dock)
          label += ", ";
        const auto slot = entry.docks[dock];
        label += slot < 26 ? std::string(1, static_cast<char>('A' + slot)) : std::to_string(slot + 1);
      }
    }
    row.label.Get<unity::TMP_Text>()->SetText(label);
    row.button.Get<unity::Button>()->SetInteractable(system_picker::Valid(entry.address));
  }
  const auto pages = system_picker::Pages(picker.entries.size());
  picker.previous.Get<unity::Button>()->SetInteractable(picker.page > 0);
  picker.next.Get<unity::Button>()->SetInteractable(picker.page + 1 < pages);
  picker.page_label.Get<unity::TMP_Text>()->SetText(fmt::format("{} / {}", picker.page + 1, pages));
}

bool OpenOrbitSystems(OrbitMenu& menu)
{
  if (!unity::Alive(menu.systems.root.Get()) && !BuildOrbitSystems(menu)) {
    return false;
  }
  menu.systems.entries    = OrbitReadSystems();
  menu.systems.page       = 0;
  menu.systems.open       = true;
  menu.systems.refresh_at = std::chrono::steady_clock::now() + std::chrono::seconds(1);
  RenderOrbitSystems(menu);
  for (auto& button : menu.buttons)
    button.rect.Get<unity::RectTransform>()->gameObject()->SetActive(false);
  menu.disc.Get<unity::RectTransform>()->gameObject()->SetActive(false);
  menu.systems.root.Get<unity::RectTransform>()->gameObject()->SetActive(true);
  return true;
}

void CloseOrbitSystems(OrbitMenu& menu)
{
  menu.systems.open = false;
  if (unity::Alive(menu.systems.root.Get()))
    menu.systems.root.Get<unity::RectTransform>()->gameObject()->SetActive(false);
  for (auto& button : menu.buttons)
    button.rect.Get<unity::RectTransform>()->gameObject()->SetActive(true);
  menu.disc.Get<unity::RectTransform>()->gameObject()->SetActive(true);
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
  menu.layout = orbit::Arrange(static_cast<int>(menu.items.size()));
  auto* disc  = build.Part("Disc", area, menu.layout.reach * 2.0f);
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
  menu.face  = il2cpp::GcHandle::Strong(face);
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
  menu.buttons.clear();
  menu.systems = OrbitSystems{};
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
  auto*       frame  = button.frame.Get<unity::Image>();
  // The game's face is blue already, so a colour needs a plain one.
  frame->SetSprite(off ? menu.face.Get<unity::Sprite>() : OrbitIconSprite(OrbitIcon::Disc));
  frame->SetColor(off ? kOrbitWhite : jump ? kOrbitPink : kOrbitNavy);
  button.icon.Get<unity::Image>()->SetColor(jump ? kOrbitDark : kOrbitWhite);
  button.label.Get<unity::TMP_Text>()->SetText(OrbitWarpWords(answer));
}

// Moves the buttons out from the corner button; `progress` runs from 0 to 1.
void SpreadOrbitMenu(OrbitMenu& menu)
{
  const float rest = 1.0f - menu.progress;
  const float out  = 1.0f - rest * rest * rest;
  for (size_t i = 0; i < menu.buttons.size(); ++i) {
    auto*      rect = menu.buttons[i].rect.Get<unity::RectTransform>();
    const auto spot = menu.layout.spots[i];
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
  if (menu.systems.open) {
    auto* picker = menu.systems.root.Get<unity::RectTransform>();
    if (const auto fit = system_picker::Fit(low.x, low.y, high.x, high.y, kOrbitSystemsWidth, kOrbitSystemsHeight)) {
      picker->SetLocalScale({fit->scale, fit->scale, 1.0f});
      picker->SetAnchoredPosition({fit->x, fit->y});
    }
  }
}

// The mouse went down outside the game's part of the screen, such as on docked chat, which gets the press itself.
bool PressedBesideGame(OrbitMenu& menu)
{
  if (!unity::Input::GetKeyDown(unity::KeyCode::Mouse0))
    return false;
  auto*      area  = menu.area.Get<unity::RectTransform>();
  const auto mouse = unity::Input::mousePosition();
  const auto local = unity::RectTransformUtility::ScreenPointToLocalPointInRectangle(
      area, {mouse.x, mouse.y}, unity::CanvasCamera(unity::RootCanvasOf(area)));
  const auto rect = area->rect();
  return local
         && (local->x < rect.x || local->x > rect.x + rect.width || local->y < rect.y
             || local->y > rect.y + rect.height);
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
  CloseOrbitSystems(menu);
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
    for (size_t i = 0; i < menu.items.size(); ++i) {
      const auto& item   = menu.items[i];
      const auto& button = menu.buttons[i];
      // Read on each opening, since the game can still be loading its texts when the corner is built.
      if (item.action != Action::kToggleAutoConfirmInstantWarp)
        button.label.Get<unity::TMP_Text>()->SetText(OrbitWords(item.label));
      if (item.view) {
        const bool galaxy   = *item.view == SectionID::Navigation_Galaxy;
        const bool here     = galaxy ? GalaxyViewActive(item.veil) : *item.view == menu.opened_in;
        const bool disabled = here || (galaxy && !GalaxyViewAvailable(item.veil));
        button.button.Get<unity::Button>()->SetInteractable(!disabled);
        button.icon.Get<unity::Image>()->SetColor(disabled ? kOrbitFaded : kOrbitWhite);
        button.label.Get<unity::TMP_Text>()->SetColor(disabled ? kOrbitFaded : kOrbitWhite);
      }
      auto* game = OrbitGameButton(menu, item.game_button);
      auto* icon = game ? game->Find("Icon") : nullptr;
      if (auto* image = icon ? icon->gameObject()->GetComponent<unity::Image>() : nullptr)
        button.icon.Get<unity::Image>()->SetSprite(image->sprite());
    }
    menu.warp_shown.reset();
    ShowOrbitWarp(menu);
    FitOrbitArea(menu);
    SpreadOrbitMenu(menu);
  }
  if (!open)
    panel->SetActive(false);
}

void RunOrbitItem(OrbitMenu& menu, const OrbitItem& item)
{
  if (menu.right && item.action == Action::kShowSystem) {
    OpenOrbitSystems(menu);
    return;
  }
  if (item.action == Action::kToggleAutoConfirmInstantWarp) {
    // Stays open, to show the new state or step again.
    CycleInstantWarpConfirmation();
    return;
  }
  if (item.action == Action::kShowGalaxy) {
    SetOrbitMenuOpen(menu, false);
    OpenScreen(Config::Get().ui.orbit_galaxy_shortcut ? Action::kShowGalaxy : Action::kNativeShortcutGalaxy);
    return;
  }
  auto* game   = OrbitGameButton(menu, item.game_button);
  auto* button = game ? game->gameObject()->GetComponent<unity::Button>() : nullptr;
  SetOrbitMenuOpen(menu, false);
  if (item.view == SectionID::Navigation_Galaxy)
    OpenGalaxyView(item.veil);
  else if (unity::ActiveAndEnabled(button) && button->IsInteractable())
    button->Press();
  else
    OpenScreen(item.action);
}

void RunOrbitSystemSelection(OrbitMenu& menu, const OrbitPress& press)
{
  auto&      picker = menu.systems;
  const auto row    = static_cast<size_t>(press.part - kOrbitSystemRow);
  if (!system_picker::CurrentSelection(picker.generation, press.system_generation, row, picker.page,
                                       picker.entries.size()))
    return;
  const auto destination = picker.entries[picker.page * system_picker::kPageSize + row].address;
  if (!system_picker::Valid(destination))
    return;
  auto current = OrbitReadSystems();
  if (std::ranges::find(current, destination, &system_picker::Entry::address) == current.end()) {
    picker.entries = std::move(current);
    RenderOrbitSystems(menu);
    return;
  }
  auto address = il2cpp::GcHandle::Strong(
      il2cpp::New<NodeAddress>(destination.instance, destination.galaxy, destination.system, int64_t{-1}));
  auto data = il2cpp::GcHandle::Strong(il2cpp::New<GotoNodeSceneData>());
  if (!address || !data || !data.Get<GotoNodeSceneData>()->SetAddress(address.Get<NodeAddress>()))
    return;
  SetOrbitMenuOpen(menu, false);
  spdlog::debug("[OrbitMenus] Viewing system {} in galaxy {}, instance {}", destination.system, destination.galaxy,
                destination.instance);
  NavigationSectionManager::ChangeNode(data.Get<GotoNodeSceneData>());
}

void UpdateOrbitMenu(OrbitMenu& menu, std::optional<OrbitPress> press)
{
  const auto pressed = press ? std::optional(press->part) : std::nullopt;
  if (menu.open) {
    auto* sections = Hub::Sections();
    if (!CanvasController::OnScreen(menu.corner.Get<ThumbMenuViewController>()) || !sections
        || sections->IsSectionChangeInProgress() || sections->CurrentSection() != menu.opened_in) {
      SetOrbitMenuOpen(menu, false);
      return;
    }
  }
  if (pressed == kOrbitRootPress)
    SetOrbitMenuOpen(menu, !menu.open);
  else if (pressed && menu.open) {
    if (menu.systems.open && *pressed >= kOrbitSystemRow)
      RunOrbitSystemSelection(menu, *press);
    else if (menu.systems.open && *pressed == kOrbitSystemsBack)
      CloseOrbitSystems(menu);
    else if (menu.systems.open && *pressed == kOrbitSystemsPrevious) {
      if (menu.systems.page > 0)
        --menu.systems.page;
      RenderOrbitSystems(menu);
    } else if (menu.systems.open && *pressed == kOrbitSystemsNext) {
      if (menu.systems.page + 1 < system_picker::Pages(menu.systems.entries.size()))
        ++menu.systems.page;
      RenderOrbitSystems(menu);
    } else if (!menu.systems.open && *pressed >= 0 && static_cast<size_t>(*pressed) < menu.items.size())
      RunOrbitItem(menu, menu.items[static_cast<size_t>(*pressed)]);
    else
      SetOrbitMenuOpen(menu, false);
  }
  if (!menu.open)
    return;
  if (menu.systems.open && std::chrono::steady_clock::now() >= menu.systems.refresh_at) {
    menu.systems.refresh_at = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    auto current            = OrbitReadSystems();
    if (current != menu.systems.entries) {
      menu.systems.entries = std::move(current);
      RenderOrbitSystems(menu);
    }
  }
  // Chat can open, close or be resized under an open menu.
  FitOrbitArea(menu);
  if (PressedBesideGame(menu)) {
    SetOrbitMenuOpen(menu, false);
    return;
  }
  ShowOrbitWarp(menu);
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
  for (auto& menu : orbit_menus) {
    const bool on    = !menu.failed && (menu.right ? right : left);
    const bool built = unity::Alive(menu.host.Get());
    // Another language can need another font, so the corner is built again.
    if (built && (!on || menu.language != language)) {
      if (menu.open)
        SetOrbitMenuOpen(menu, false);
      RemoveOrbitMenu(menu);
    } else if (built) {
      UpdateOrbitMenu(menu, press && press->menu == menu.id ? press : std::nullopt);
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
  if (orbit_click.Initialize(InstanceMethodLike<LocaleTextContext>(IL2CPP_TYPE_VOID, {}).Info(), OrbitClicked))
    return true;
  spdlog::warn("[OrbitMenus] the game has no method to model a button press on");
  return false;
}
} // namespace

// Needs the object tracker to find the corners.
const Feature kOrbitMenus{"OrbitMenus", &Config::Patches::objecttracker, InstallOrbitMenus, OrbitMenusFrame,
                          ResetOrbitMenus};
