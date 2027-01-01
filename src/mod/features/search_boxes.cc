// Search boxes the mod adds to game lists that lack one. The mod builds each box itself, so it shows whichever screens
// have been opened, and the focus_search shortcut focuses it like the game's own. Matching ignores case and
// symbols, and every word must appear, in any order.
// - [ui] artifact_search: a search box and a "Hide max" checkbox in the Artifact Gallery, left of the sort dropdown.
//   The checkbox hides artifacts at their maximum level and keeps its state for the session. [ui]
//   artifact_hide_max_default_on is whether it starts ticked. The filter runs after the gallery sorts, by trimming
//   the sorted copy of the artifact list that its tiles show, so the sort dropdown and the gallery's own refreshes
//   keep it.
// - [ui] battlelog_search: a search box left of the buttons under the Inbox's battle reports, matching each side's
//   player or NPC, the enemy's alliance tag and name, and each side's ship. The list is regenerated from a filtered
//   copy each time the tab fills it, and the search stays for the session, so it is kept after reading a report.
// - [ui] battlelog_type_filter: a funnel button left of that search box, and left of any game button in its way such
//   as the page arrows, that opens a panel of options: the result (victory, partial victory, defeat), when (the last
//   hour, day or week), the opponent (players, hostile NPCs, armadas), the role (attacks, defenses), the type
//   (outposts, stations, mission hostiles) and the status (unread, with rewards). With nothing ticked in a
//   group it filters nothing; otherwise a report must fit one ticked option of every group that has one. The options
//   filter the same regenerated copy, and keep their state for the session.
// - [ui] officer_preset_search: a search box in the Officer Presets header, left of the FLEET PRESETS button,
//   matching each saved preset's name, its captain's synergy group (as the row shows it) and its officers' names.
//   The rows are regenerated from a filtered copy of the screen's presets; empty slots hide while searching. Names
//   come from the presets the server sent as well, since the screen fills in a row only once it has drawn it, and
//   the search runs again while the game fills them in. Each visit starts with an empty search.
// - [ui] exocomp_search: a search box above the owned exocomps on the Exocomps screen, left of the store button, and
//   of the Clear button while that shows. The list is regenerated from a filtered copy each time the game fills it.
// - [ui] ship_can_build: a "Can build" checkbox beside the ship construction list's search box that hides the hulls
//   whose blueprints are not all there. The list's sorted copy holds only the buildable hulls while the game sorts.
// - [ui] officer_hide_max: a "Hide max" checkbox beside the Officers screen's search box that hides the officers at
//   their highest rank and level. The list holds only the others while the game sorts, so the funnel filter and the
//   sort dropdown keep it, and the checkbox keeps its state for the session.
// - [ui] ship_can_build_default_on, officer_hide_max_default_on: whether those two checkboxes start ticked.
// - [ui] tech_search: a search box left of the sort dropdown on the Forbidden Tech and Chaos Tech screen. The grid is
//   regenerated from a filtered copy each time the screen sorts it.
// - [ui] store_search: a search box above the card grid of the stores, such as the faction and Alliance Tournaments
//   stores, at its top right. The cards are regenerated from a filtered copy each time the store regenerates them.

#include "config.h"
#include "features/features.h"
#include "features/search_box.h"
#include "text.h"
#include "translations.h"

#include "game/app.h"
#include "game/artifacts.h"
#include "game/battle.h"
#include "game/consumables.h"
#include "game/inventory.h"
#include "game/officers.h"
#include "game/server.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/core.h>
#include <unity/tracker.h>
#include <unity/ui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
// Space between the controls and the sort dropdown, in the dropdown's units.
constexpr float kArtifactSearchGap = 12.0f;
// The checkbox's label width, and its box's size as a share of the dropdown's height.
constexpr float kHideMaxLabelWidth = 130.0f;
constexpr float kHideMaxBoxShare   = 0.6f;
// A search box's width as a multiple of its height, where it has the room.
constexpr float kSearchBoxHeights = 5.0f;
// The Officer Presets search box's width as a multiple of its height: the header has room for a wider one.
constexpr float kOfficerPresetsSearchHeights = 7.0f;

// The gallery screen and the controls added to it. Weak: the gallery owns them and may destroy them.
il2cpp::GcHandle artifact_gallery;
il2cpp::GcHandle artifact_search_box;
il2cpp::GcHandle artifact_hide_max;
// The search the gallery list is filtered by; empty for none.
std::string artifact_query;
// Whether max-level artifacts are hidden, kept across visits to the gallery.
bool artifact_hide_max_on = false;
// The artifact_hide_max_default_on setting the checkbox last followed; empty until it has.
std::optional<bool> artifact_hide_max_default;
// Building the checkbox failed on this visit, so it is not tried again every frame.
bool artifact_hide_max_failed = false;
// The artifact_search setting as the gallery list was last filtered.
bool artifact_filter_enabled = true;
// The gallery list is filtered again once it is on screen: when the gallery comes back, the game can rebuild its
// list without the sort that applies the filter.
bool artifact_refresh_pending = false;
// The last section shown other than the gallery, to tell a return from an artifact's details from a new visit.
SectionID artifact_previous_section{};
// The gallery data whose sorted list the search last trimmed, so only that one is restored before a sort.
il2cpp::GcHandle artifact_trimmed_context;
// Whether the box is showing, so a change of the setting shows or hides it once.
bool artifact_search_shown = false;

ArtifactHallInventoryViewController* ArtifactGallery()
{
  auto* gallery = artifact_gallery.Get<ArtifactHallInventoryViewController>();
  return unity::Alive(gallery) ? gallery : nullptr;
}

unity::TMP_InputField* ArtifactSearchBox()
{
  auto* box = artifact_search_box.Get<unity::TMP_InputField>();
  return unity::Alive(box) ? box : nullptr;
}

unity::Toggle* ArtifactHideMax()
{
  auto* toggle = artifact_hide_max.Get<unity::Toggle>();
  return unity::Alive(toggle) ? toggle : nullptr;
}

// --- Filter ---

// Names read for a search, quoted for the log, so a filter that keeps nothing or everything shows what it compared.
std::string SearchSample(const std::vector<std::string>& names)
{
  std::string joined;
  for (const auto& name : names)
    joined += (joined.empty() ? "\"" : ", \"") + name + "\"";
  return joined.empty() ? "none" : joined;
}

// Keeps the artifacts whose names match the search, and that are below their maximum level when `hide_max`, in their
// sorted order.
void FilterArtifacts(il2cpp::List<Artifact*>* sorted, std::string_view query, bool hide_max)
{
  std::vector<Artifact*> matches;
  const int32_t          count = sorted->Count();
  for (auto* artifact : *sorted)
    if (artifact && (!hide_max || !artifact->IsMaxLevel()) && (query.empty() || SearchMatches(artifact->Name(), query)))
      matches.push_back(artifact);
  if (std::cmp_equal(matches.size(), count))
    return;
  // Every artifact stays in the raw list, which keeps them alive while the sorted copy is rebuilt.
  sorted->Clear();
  for (auto* artifact : matches)
    sorted->Add(artifact);
}

// Puts every artifact back in the sorted copy, before the game sorts it again.
void RestoreArtifacts(const ArtifactListData& data)
{
  data.sortedList->Clear();
  for (auto* artifact : *data.rawList)
    data.sortedList->Add(artifact);
}

void ArtifactHallInventoryContext_Sort_Hook(auto original, ArtifactHallInventoryContext* _this)
{
  const auto data = _this->artifacts();
  // Lists the game hands over directly cannot be trimmed without losing artifacts.
  const bool separate = data.rawList && data.sortedList && data.rawList != data.sortedList;
  // A shorter or cleared search needs back the artifacts a longer one removed.
  if (separate && artifact_trimmed_context.Get<ArtifactHallInventoryContext>() == _this) {
    RestoreArtifacts(data);
    artifact_trimmed_context.Reset();
  }
  original(_this);

  const auto query = StripAsciiWhitespace(artifact_query);
  if ((query.empty() && !artifact_hide_max_on) || !Config::Get().ui.artifact_search)
    return;
  if (!separate) {
    static bool warned = false;
    if (!std::exchange(warned, true))
      spdlog::warn("[ArtifactSearch] the gallery shows its artifact list directly; not filtering it");
    return;
  }
  FilterArtifacts(data.sortedList, query, artifact_hide_max_on);
  artifact_trimmed_context = il2cpp::GcHandle::Weak(_this);
}

// Sorts the gallery again, which applies the search, and regenerates its tiles from the result.
void RefreshArtifactGallery(ArtifactHallInventoryViewController* gallery)
{
  auto* context = gallery->Context();
  auto* list    = gallery->artifactsList();
  auto* shown   = context ? context->Artifacts() : nullptr;
  if (!list || !shown)
    return;
  context->Sort();
  list->Rebuild(gallery, shown);
}

// --- Artifact Gallery controls ---

// Places the controls, children of the sort dropdown kept out of any layout, at the dropdown's height and from right
// to left: the search box, then the checkbox. The first starts left of whichever is further left, the dropdown or the
// info button beside it. The info button's edge is measured where it is drawn, in the dropdown's own space, so this
// runs every frame the gallery shows: the header's layout settles after the screen opens, and the info button can
// come and go.
void PlaceArtifactControls(ArtifactHallInventoryViewController* gallery)
{
  auto* sort      = gallery->sortWidget();
  auto* sort_rect = unity::Alive(sort) ? SearchRectOf(sort) : nullptr;
  if (!sort_rect)
    return;
  const auto sort_area = sort_rect->rect();
  // The right edge of the next control, as an offset from the dropdown's left edge, where the controls are anchored.
  float right = 0.0f;
  auto* info  = gallery->infoButton();
  if (auto* info_rect = unity::Alive(info) && info->isActiveAndEnabled() ? SearchRectOf(info) : nullptr) {
    const auto info_area = info_rect->rect();
    const auto info_left = info_rect->TransformPoint({info_area.x, info_area.y + info_area.height / 2.0f, 0.0f});
    right                = std::min(right, sort_rect->InverseTransformPoint(info_left).x - sort_area.x);
  }
  right -= kArtifactSearchGap;
  const float height = sort_area.height;

  const auto place = [&](il2cpp::Object* control, float width) {
    if (auto* rect = SearchRectOf(control)) {
      rect->Place({0.0f, 0.5f}, {0.0f, 0.5f}, {1.0f, 0.5f}, {width, height}, {right, 0.0f});
      right -= width + kArtifactSearchGap;
    }
  };
  if (auto* box = ArtifactSearchBox())
    place(box, kSearchBoxHeights * height);
  if (auto* toggle = ArtifactHideMax())
    place(toggle, kHideMaxBoxShare * height + kArtifactSearchGap + kHideMaxLabelWidth);
}

// Adds the box under the sort dropdown. Null when something is missing, which then says what.
const char* CreateArtifactSearchBox(ArtifactHallInventoryViewController* gallery)
{
  auto* sort      = gallery->sortWidget();
  auto* sort_rect = unity::Alive(sort) ? SearchRectOf(sort) : nullptr;
  if (!sort_rect)
    return "the gallery has no sort dropdown to place the search box by";
  const char* failure = nullptr;
  auto*       box     = CreateSearchBox(sort_rect, failure);
  if (!box)
    return failure;
  artifact_search_box = il2cpp::GcHandle::Weak(box);
  PlaceArtifactControls(gallery);
  spdlog::info("[ArtifactSearch] added the search box to the Artifact Gallery");
  return nullptr;
}

// --- Hide max checkbox ---

unity::Image* AddHideMaxImage(unity::RectTransform* parent, std::string_view name, unity::Color color, float inset)
{
  il2cpp::GcHandle object;
  auto*            rect  = unity::CreateUiObject(name, parent, object);
  auto*            image = rect ? object.Get<unity::GameObject>()->AddComponent<unity::Image>() : nullptr;
  if (!image)
    return nullptr;
  rect->Place({0.0f, 0.0f}, {1.0f, 1.0f}, {0.5f, 0.5f}, {-2.0f * inset, -2.0f * inset}, {0.0f, 0.0f});
  image->SetColor(color);
  image->SetRaycastTarget(false);
  object.Get<unity::GameObject>()->SetActive(true);
  return image;
}

// Builds a checkbox under `parent`, out of any layout: a square box with a checkmark, and `label` in `font`, sized for
// `height`. Clicking either toggles it. The caller places it. Null on failure, with `failure` saying why.
unity::Toggle* CreateModCheckbox(unity::RectTransform* parent, std::string_view name, std::string_view label_text,
                                 il2cpp::Object* font, float height, bool on, const char*& failure)
{
  const float side = kHideMaxBoxShare * height;
  failure          = "the checkbox could not be drawn";
  // The hierarchy owns the children once parented; only the toggle is returned.
  il2cpp::GcHandle root, box_object, label_object;
  auto*            root_rect = unity::CreateUiObject(name, parent, root);
  auto*            toggle    = root_rect ? root.Get<unity::GameObject>()->AddComponent<unity::Toggle>() : nullptr;
  auto*            layout = root_rect ? root.Get<unity::GameObject>()->AddComponent<unity::LayoutElement>() : nullptr;
  if (!toggle || !layout)
    return nullptr;
  layout->SetIgnoreLayout(true);

  auto* box_rect = unity::CreateUiObject("Box", root_rect, box_object);
  auto* border   = box_rect ? box_object.Get<unity::GameObject>()->AddComponent<unity::Image>() : nullptr;
  if (!border)
    return nullptr;
  box_rect->Place({0.0f, 0.5f}, {0.0f, 0.5f}, {0.0f, 0.5f}, {side, side}, {0.0f, 0.0f});
  border->SetColor({0.55f, 0.75f, 0.9f, 1.0f});
  AddHideMaxImage(box_rect, "Fill", {0.04f, 0.09f, 0.14f, 1.0f}, 2.0f);
  auto* check = AddHideMaxImage(box_rect, "Check", {0.3f, 0.8f, 1.0f, 1.0f}, side / 4.0f);
  box_object.Get<unity::GameObject>()->SetActive(true);

  auto* label_rect = unity::CreateUiObject("Label", root_rect, label_object);
  auto* label = label_rect ? label_object.Get<unity::GameObject>()->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!check || !label)
    return nullptr;
  label_rect->Place({0.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 0.5f}, {-(side + kArtifactSearchGap), 0.0f},
                    {side + kArtifactSearchGap, 0.0f});
  label->SetFont(font);
  label->SetFontSize(0.45f * height);
  label->SetAlignment(unity::TMP_Text::Alignment::Left);
  label->SetColor({1.0f, 1.0f, 1.0f, 1.0f});
  label->SetEnableWordWrapping(false);
  // A translation can be longer than the room, which fits the English texts.
  label->SetFontSizeRange(0.25f * height, 0.45f * height);
  label->SetEnableAutoSizing(true);
  label->SetText(label_text);
  label_object.Get<unity::GameObject>()->SetActive(true);

  toggle->SetTargetGraphic(border);
  toggle->SetGraphic(check);
  toggle->SetIsOn(on);
  root.Get<unity::GameObject>()->SetActive(true);
  failure = nullptr;
  return toggle;
}

// Sets a filter checkbox to its default_on setting the first time it shows in a session, and again whenever that
// setting changes. Otherwise the player's own clicks stand. `followed` is the setting it last followed.
void FollowCheckboxDefault(unity::Toggle* toggle, std::optional<bool>& followed, bool default_on)
{
  if (followed == default_on)
    return;
  followed = default_on;
  toggle->SetIsOn(default_on);
}

// Builds the Hide max checkbox under the sort dropdown, in the dropdown's font. Null when built, otherwise what is
// missing.
const char* CreateHideMaxCheckbox(ArtifactHallInventoryViewController* gallery)
{
  auto* sort      = gallery->sortWidget();
  auto* sort_rect = unity::Alive(sort) ? SearchRectOf(sort) : nullptr;
  auto* sort_text = sort_rect ? sort->gameObject()->GetComponentInChildren<unity::TextMeshProUGUI>() : nullptr;
  auto* font      = sort_text ? sort_text->font() : nullptr;
  if (!font)
    return "the sort dropdown has no label to take the font from";
  const char* failure = nullptr;
  auto*       toggle  = CreateModCheckbox(sort_rect, "CommunityMod_HideMaxArtifacts", Translate("Hide max"), font,
                                          sort_rect->rect().height, artifact_hide_max_on, failure);
  if (!toggle)
    return failure;
  artifact_hide_max = il2cpp::GcHandle::Weak(toggle);
  spdlog::info("[ArtifactSearch] added the Hide max checkbox to the Artifact Gallery");
  return nullptr;
}

void ShowArtifactSearchBox(bool show)
{
  artifact_search_shown = show;
  for (auto* control :
       {static_cast<il2cpp::Object*>(ArtifactSearchBox()), static_cast<il2cpp::Object*>(ArtifactHideMax())})
    if (auto* component = control ? control->As<unity::Component>() : nullptr)
      if (auto* object = component->gameObject())
        object->SetActive(show);
}

void ArtifactHallInventoryViewController_OnDidBindCanvasContext_Hook(auto                                 original,
                                                                     ArtifactHallInventoryViewController* _this)
{
  original(_this);
  artifact_gallery         = il2cpp::GcHandle::Weak(_this);
  artifact_hide_max_failed = false;
  if (!Config::Get().ui.artifact_search) {
    ShowArtifactSearchBox(false);
    return;
  }
  artifact_refresh_pending = true;
  // A new visit starts with an empty search; coming back from an artifact's details keeps it.
  if (auto* box = ArtifactSearchBox()) {
    if (artifact_previous_section != SectionID::ArtifactHall_Details)
      box->SetText("");
    ShowArtifactSearchBox(true);
    return;
  }
  if (const char* failure = CreateArtifactSearchBox(_this)) {
    static bool warned = false;
    if (!std::exchange(warned, true))
      spdlog::warn("[ArtifactSearch] no search box: {}", failure);
    return;
  }
  artifact_search_shown = true;
}

bool InstallArtifactSearch()
{
  il2cpp::HookSet hooks("ArtifactSearch");
  IL2CPP_STAGE(hooks, ArtifactHallInventoryContext::Class::Method("Sort", 0), ArtifactHallInventoryContext_Sort_Hook);
  IL2CPP_STAGE(hooks, ArtifactHallInventoryViewController::Class::Method("OnDidBindCanvasContext", 0),
               ArtifactHallInventoryViewController_OnDidBindCanvasContext_Hook);
  return hooks.Commit();
}

// Follows the box's text, and the setting, while the gallery is on screen.
void ArtifactSearchFrame()
{
  auto* gallery = ArtifactGallery();
  if (!gallery)
    return;
  if (!CanvasController::OnScreen(gallery)) {
    if (const auto section = Hub::CurrentSection(); section != SectionID::ArtifactHall_Inventory)
      artifact_previous_section = section;
    return;
  }
  // The checkbox works without the search box.
  auto*      box     = ArtifactSearchBox();
  const bool enabled = Config::Get().ui.artifact_search;
  // Built here rather than when the gallery binds: the dropdown's label is only found once the screen is up.
  if (enabled && !ArtifactHideMax() && !std::exchange(artifact_hide_max_failed, true))
    if (const char* failure = CreateHideMaxCheckbox(gallery)) {
      static bool warned = false;
      if (!std::exchange(warned, true))
        spdlog::warn("[ArtifactSearch] no Hide max checkbox: {}", failure);
    }
  if (enabled != artifact_search_shown)
    ShowArtifactSearchBox(enabled);
  if (enabled)
    PlaceArtifactControls(gallery);

  // The checkbox keeps its state while the setting is off, so it comes back as it was.
  auto* toggle = ArtifactHideMax();
  if (toggle)
    FollowCheckboxDefault(toggle, artifact_hide_max_default, Config::Get().ui.artifact_hide_max_default_on);
  const bool hide_max = toggle ? toggle->isOn() : artifact_hide_max_on;
  auto       text     = enabled && box ? box->text() : std::string();
  // Only a change in the words changes the filter; trailing spaces while typing do not.
  const bool changed      = enabled != artifact_filter_enabled || hide_max != artifact_hide_max_on
                            || StripAsciiWhitespace(text) != StripAsciiWhitespace(artifact_query);
  artifact_query          = std::move(text);
  artifact_hide_max_on    = hide_max;
  artifact_filter_enabled = enabled;
  if (changed || std::exchange(artifact_refresh_pending, false))
    RefreshArtifactGallery(gallery);
}

void ResetArtifactSearch()
{
  artifact_gallery.Reset();
  artifact_search_box.Reset();
  artifact_trimmed_context.Reset();
  artifact_query.clear();
  artifact_search_shown = false;
  artifact_hide_max.Reset();
  artifact_hide_max_on      = false;
  artifact_hide_max_default.reset();
  artifact_hide_max_failed  = false;
  artifact_filter_enabled   = true;
  artifact_refresh_pending  = false;
  artifact_previous_section = {};
}
// --- Exocomps ---

// The Exocomps screen's right-hand panel and the box added above its list. Weak: the panel owns the box.
il2cpp::GcHandle exocomp_panel;
il2cpp::GcHandle exocomp_search_box;
// The search the owned exocomp list is filtered by; empty for none.
std::string exocomp_query;
// The exocomp_search setting as the list was last filtered.
bool exocomp_filter_enabled = true;
bool exocomp_search_shown   = false;
// The localized name's identifier, such as "x_name_{0}", and category, read once from the screen's locale settings.
std::string exocomp_name_identifier, exocomp_name_category;

ConsumableItemsViewController* ExocompPanel()
{
  auto* panel = exocomp_panel.Get<ConsumableItemsViewController>();
  return unity::Alive(panel) ? panel : nullptr;
}

unity::TMP_InputField* ExocompSearchBox()
{
  auto* box = exocomp_search_box.Get<unity::TMP_InputField>();
  return unity::Alive(box) ? box : nullptr;
}

// The exocomp's name as the list shows it, in the player's language, or its spec's English name when that cannot
// be built.
std::string ExocompName(ConsumableItemsViewController* panel, InventoryItem* item)
{
  if (exocomp_name_identifier.empty()) {
    auto* settings = panel->consumableLocaleSettings();
    if (auto* name = settings ? settings->ConsumableNameIdentifierContext() : nullptr) {
      exocomp_name_identifier = name->Identifier();
      exocomp_name_category   = name->Category();
    }
  }
  auto* spec = item->ConsumableSpec();
  if (const int64_t loca_id = item->GetLocaId(); loca_id > 0 && exocomp_name_identifier.contains("{0}")) {
    // The name's own {0} is the buff's value, as the list fills it.
    auto* value = spec ? il2cpp::Box(ConsumableManager::GetConsumableBuffRankedValueAtPlayerLevel(spec)) : nullptr;
    auto  name = LocaleUtilities::Localize(exocomp_name_identifier, exocomp_name_category, il2cpp::Box(loca_id), value);
    // An unknown identifier localizes to itself.
    auto key = exocomp_name_identifier;
    key.replace(key.find("{0}"), 3, std::to_string(loca_id));
    if (!name.empty() && name != key)
      return name;
  }
  return spec ? spec->Name() : std::string();
}

// Regenerates the list from a copy of what the game put in it, without the exocomps that do not match. The game's
// own list is left whole.
void FilterExocomps(ConsumableItemsViewController* panel)
{
  const auto query = StripAsciiWhitespace(exocomp_query);
  if (query.empty() || !Config::Get().ui.exocomp_search)
    return;
  auto*         list  = panel->inventoryItemList();
  auto*         shown = list ? list->data() : nullptr;
  const int32_t count = shown ? shown->Count() : 0;
  auto*         kept  = count > 0 ? shown->GetRange(0, count) : nullptr;
  if (!kept)
    return;
  for (int32_t index = count - 1; index >= 0; --index) {
    auto* item  = (*kept)[index];
    auto* entry = item ? item->As<InventoryItem>() : nullptr;
    if (!entry || !SearchMatches(ExocompName(panel, entry), query))
      kept->RemoveAt(index);
  }
  if (kept->Count() != count)
    list->ClearAndGenerateContents(panel, kept);
}

void ConsumableItemsViewController_UpdateInventoryItemsForSelectedSlotIndex_Hook(auto original,
                                                                                 ConsumableItemsViewController* _this,
                                                                                 int32_t                        index)
{
  original(_this, index);
  FilterExocomps(_this);
}

// The Clear button's RectTransform while it shows, for a slot whose exocomp can be removed; null while it is hidden.
unity::RectTransform* ShownExocompClearButton(ConsumableItemsViewController* panel)
{
  auto* clear = panel->clearSlotButton();
  if (!unity::Alive(clear) || !unity::ActiveAndEnabled(clear))
    return nullptr;
  auto* rect   = SearchRectOf(clear);
  auto* holder = rect ? rect->parent() : nullptr;
  auto* object = holder ? holder->gameObject() : nullptr;
  auto* fade   = object ? object->GetComponent<unity::CanvasGroup>() : nullptr;
  return fade && fade->alpha() <= 0.0f ? nullptr : rect;
}

// Puts the box between the header's title and the buttons, at the store button's height, measured where they are
// drawn: the panel's layout settles after the screen opens, and the title and the Clear button change with the slot.
void PlaceExocompSearchBox(ConsumableItemsViewController* panel, unity::TMP_InputField* box)
{
  auto* store       = panel->storeButton();
  auto* store_rect  = unity::Alive(store) ? SearchRectOf(store) : nullptr;
  auto* parent      = store_rect ? store_rect->parent() : nullptr;
  auto* parent_rect = parent ? parent->As<unity::RectTransform>() : nullptr;
  auto* box_rect    = SearchRectOf(box);
  if (!parent_rect || !box_rect)
    return;
  const auto store_area  = store_rect->rect();
  const auto parent_area = parent_rect->rect();
  const auto store_left  = parent_rect->InverseTransformPoint(
      store_rect->TransformPoint({store_area.x, store_area.y + store_area.height / 2.0f, 0.0f}));
  const float height = store_area.height;
  float       right  = store_left.x;
  if (auto* clear_rect = ShownExocompClearButton(panel)) {
    const auto clear_area = clear_rect->rect();
    const auto clear_left = parent_rect->InverseTransformPoint(
        clear_rect->TransformPoint({clear_area.x, clear_area.y + clear_area.height / 2.0f, 0.0f}));
    right = std::min(right, clear_left.x);
  }
  right -= kArtifactSearchGap;
  // The title's right edge, from the width its text needs; without one, half the header stays clear.
  float left   = parent_area.x + parent_area.width / 2.0f;
  auto* title  = panel->selectedCategoryText();
  auto* target = title ? title->Target() : nullptr;
  auto* text   = target ? target->As<unity::TMP_Text>() : nullptr;
  if (auto* text_rect = text && unity::Alive(text) ? SearchRectOf(text) : nullptr) {
    const auto text_area = text_rect->rect();
    const auto text_end  = parent_rect->InverseTransformPoint(text_rect->TransformPoint(
        {text_area.x + std::min(text->preferredWidth(), text_area.width), text_area.y, 0.0f}));
    left                 = text_end.x + 2.0f * kArtifactSearchGap;
  }
  const float width = std::max(right - left, 2.0f * height);
  // Anchored at the parent's centre.
  box_rect->Place(
      {0.5f, 0.5f}, {0.5f, 0.5f}, {1.0f, 0.5f}, {width, height},
      {right - (parent_area.x + parent_area.width / 2.0f), store_left.y - (parent_area.y + parent_area.height / 2.0f)});
}

void ShowExocompSearchBox(bool show)
{
  exocomp_search_shown = show;
  auto* box            = ExocompSearchBox();
  if (auto* object = box ? box->gameObject() : nullptr)
    object->SetActive(show);
}

void ConsumableItemsViewController_OnDidBindCanvasContext_Hook(auto original, ConsumableItemsViewController* _this)
{
  original(_this);
  exocomp_panel = il2cpp::GcHandle::Weak(_this);
  if (!Config::Get().ui.exocomp_search) {
    ShowExocompSearchBox(false);
    return;
  }
  // Each visit starts with every exocomp.
  if (auto* box = ExocompSearchBox()) {
    box->SetText("");
    ShowExocompSearchBox(true);
    return;
  }
  auto*       store       = _this->storeButton();
  auto*       store_rect  = unity::Alive(store) ? SearchRectOf(store) : nullptr;
  auto*       parent      = store_rect ? store_rect->parent() : nullptr;
  auto*       parent_rect = parent ? parent->As<unity::RectTransform>() : nullptr;
  const char* failure     = parent_rect ? nullptr : "the panel has no store button to place the search box by";
  auto*       box         = parent_rect ? CreateSearchBox(parent_rect, failure) : nullptr;
  if (!box) {
    static bool warned = false;
    if (!std::exchange(warned, true))
      spdlog::warn("[ExocompSearch] no search box: {}", failure);
    return;
  }
  exocomp_search_box   = il2cpp::GcHandle::Weak(box);
  exocomp_search_shown = true;
  PlaceExocompSearchBox(_this, box);
  spdlog::info("[ExocompSearch] added the search box to the Exocomps screen");
}

bool InstallExocompSearch()
{
  using Panel = ConsumableItemsViewController::Class;
  il2cpp::HookSet hooks("ExocompSearch");
  IL2CPP_STAGE(hooks, Panel::Method<void(int32_t)>("UpdateInventoryItemsForSelectedSlotIndex"),
               ConsumableItemsViewController_UpdateInventoryItemsForSelectedSlotIndex_Hook);
  IL2CPP_STAGE(hooks, Panel::Method("OnDidBindCanvasContext", 0),
               ConsumableItemsViewController_OnDidBindCanvasContext_Hook);
  return hooks.Commit();
}

// Follows the box's text, and the setting, while the panel is on screen.
void ExocompSearchFrame()
{
  auto* panel = ExocompPanel();
  auto* box   = panel ? ExocompSearchBox() : nullptr;
  if (!box || !CanvasController::OnScreen(panel))
    return;
  const bool enabled = Config::Get().ui.exocomp_search;
  if (enabled != exocomp_search_shown)
    ShowExocompSearchBox(enabled);
  if (enabled)
    PlaceExocompSearchBox(panel, box);
  auto       text = enabled ? box->text() : std::string();
  const bool changed =
      enabled != exocomp_filter_enabled || StripAsciiWhitespace(text) != StripAsciiWhitespace(exocomp_query);
  exocomp_query          = std::move(text);
  exocomp_filter_enabled = enabled;
  // The game fills the list again, which runs the filter.
  if (changed)
    panel->UpdateInventoryItemsForSelectedSlotIndex(panel->selectedSlotIndex());
}

void ResetExocompSearch()
{
  exocomp_panel.Reset();
  exocomp_search_box.Reset();
  exocomp_query.clear();
  exocomp_filter_enabled = true;
  exocomp_search_shown   = false;
  exocomp_name_identifier.clear();
  exocomp_name_category.clear();
}
// --- Battle log ---

// The Inbox's Battle Reports tab and the box added to it. Weak: the tab owns the box.
il2cpp::GcHandle battle_log_view;
il2cpp::GcHandle battle_log_search_box;
// The search the reports are filtered by; empty for none.
std::string battle_log_query;
// The battlelog_search setting as the list was last filtered.
bool battle_log_filter_enabled = true;
bool battle_log_search_shown   = false;
// Each report's names by report id, built as reports are filtered. A report's names do not change.
std::unordered_map<int64_t, std::string> battle_log_names;

// The options of the filter panel, in groups: a report passes a group when no option of it is ticked or it fits one
// that is, and it is shown when it passes every group.
enum BattleLogOption : std::size_t {
  kBattleLogVictory,
  kBattleLogPartialVictory,
  kBattleLogDefeat,
  kBattleLogPlayers,
  kBattleLogHostiles,
  kBattleLogArmadas,
  kBattleLogAttacks,
  kBattleLogDefenses,
  kBattleLogUnread,
  kBattleLogRewards,
  kBattleLogLastHour,
  kBattleLogLastDay,
  kBattleLogLastWeek,
  kBattleLogOutposts,
  kBattleLogStations,
  kBattleLogMissionHostiles,
  kBattleLogOptionCount,
};
using BattleLogSelection = std::array<bool, kBattleLogOptionCount>;

struct BattleLogOptionDef {
  std::string_view name;
  std::string_view label;
};
constexpr BattleLogOptionDef kBattleLogOptionDefs[kBattleLogOptionCount] = {
    {"Victory", "Victory"},    {"PartialVictory", "Partial victory"},
    {"Defeat", "Defeat"},      {"Players", "Players"},
    {"Hostiles", "Hostiles"},  {"Armadas", "Armadas"},
    {"Attacks", "Attacks"},    {"Defenses", "Defenses"},
    {"Unread", "Unread"},      {"Rewards", "With rewards"},
    {"LastHour", "Last hour"}, {"LastDay", "Last day"},
    {"LastWeek", "Last week"}, {"Outposts", "Outposts"},
    {"Stations", "Stations"},  {"MissionHostiles", "Mission hostiles"},
};

// A group of options under a heading, in one of the panel's columns.
struct BattleLogGroup {
  std::string_view heading;
  std::size_t      first;
  std::size_t      count;
  int              column;
};
constexpr int            kBattleLogColumns  = 3;
constexpr BattleLogGroup kBattleLogGroups[] = {
    {"Result", kBattleLogVictory, 3, 0}, {"When", kBattleLogLastHour, 3, 0}, {"Opponent", kBattleLogPlayers, 3, 1},
    {"Role", kBattleLogAttacks, 2, 1},   {"Type", kBattleLogOutposts, 3, 2}, {"Status", kBattleLogUnread, 2, 2},
};

// The panel's measures, in the units of the row of buttons it hangs from.
struct BattleLogPanelLayout {
  float pad        = 0.0f;
  float row        = 0.0f;
  float item_width = 0.0f;
  float width      = 0.0f;
  float height     = 0.0f;
};

// The filter button, the panel it opens, and the options in it. Weak: the tab owns them. The options keep their state
// for the session; the tab's checkboxes are read each frame.
il2cpp::GcHandle                                          battle_log_filter_button;
il2cpp::GcHandle                                          battle_log_filter_fill;
il2cpp::GcHandle                                          battle_log_filter_count;
il2cpp::GcHandle                                          battle_log_filter_panel;
il2cpp::GcHandle                                          battle_log_reset_button;
il2cpp::GcHandle                                          battle_log_close_button;
std::array<il2cpp::GcHandle, kBattleLogOptionCount>       battle_log_option_toggles;
std::array<il2cpp::GcHandle, std::size(kBattleLogGroups)> battle_log_headings;
BattleLogSelection                                        battle_log_selected{};
// What the list was last filtered by, so a change in the options or the setting fills it again.
BattleLogSelection   battle_log_applied{};
BattleLogPanelLayout battle_log_layout;
bool                 battle_log_panel_open = false;
// How many options the button last said were ticked; -1 before it says.
int32_t battle_log_count_shown = -1;
// Building the button and panel failed on this tab, so it is not tried again every frame.
bool battle_log_filters_failed = false;
// The funnel on the button, drawn once and kept while Unity keeps its texture.
unity::ImageAsset battle_log_funnel;

InboxCombatReportsViewController* BattleLogView()
{
  auto* view = battle_log_view.Get<InboxCombatReportsViewController>();
  return unity::Alive(view) ? view : nullptr;
}

unity::TMP_InputField* BattleLogSearchBox()
{
  auto* box = battle_log_search_box.Get<unity::TMP_InputField>();
  return unity::Alive(box) ? box : nullptr;
}

// The names a report's row stands for: each side's player or NPC, the enemy's alliance tag and name, and each side's
// ship.
const std::string& BattleLogNames(BattleResultHeader* header)
{
  const int64_t id = header->ID();
  if (auto found = battle_log_names.find(id); found != battle_log_names.end())
    return found->second;
  std::string names;
  const auto  add = [&](const std::string& name) {
    // NPCs without a name of their own localize to "Unknown".
    if (!name.empty() && name != "Unknown")
      names += (names.empty() ? "" : " ") + name;
  };
  for (auto* profile : {header->PlayerUserProfile(), header->EnemyUserProfile()})
    if (profile) {
      const auto name = il2cpp::ToUtf8(profile->name());
      add(name.empty() ? BattleEnemyName(profile->locaId()) : name);
    }
  if (auto* alliance = header->EnemyAllianceProfile()) {
    add(il2cpp::ToUtf8(alliance->tag()));
    add(il2cpp::ToUtf8(alliance->name()));
  }
  add(BattleHullName(header, header->PlayerShipHullId()));
  add(BattleHullName(header, header->EnemyShipHullId()));
  return battle_log_names.emplace(id, std::move(names)).first->second;
}

bool BattleLogAnySelected(const BattleLogSelection& selection)
{ return std::ranges::any_of(selection, std::identity{}); }

// Whether any option of a group is ticked.
bool BattleLogGroupActive(const BattleLogSelection& selection, std::size_t first, std::size_t count)
{ return std::any_of(selection.begin() + first, selection.begin() + first + count, std::identity{}); }

// The option a report counts as in each group.
BattleLogOption BattleLogResultOf(BattleResultHeader* header)
{
  switch (header->ResultType()) {
    case BattleResultType::Victory:
      return kBattleLogVictory;
    case BattleResultType::PartialVictory:
      return kBattleLogPartialVictory;
    default:
      return kBattleLogDefeat;
  }
}

// An armada battle is one of the armada reports; a fight with an NPC that is not an armada is a hostile, and one with
// another player is a player report.
BattleLogOption BattleLogOpponentOf(BattleResultHeader* header)
{
  if (header->IsArmadaBattle())
    return kBattleLogArmadas;
  return header->IsPlayerVersusPlayer() ? kBattleLogPlayers : kBattleLogHostiles;
}

// The kind of fight a report is, for the Type group; kBattleLogOptionCount for the kinds that group has no option for.
BattleLogOption BattleLogKindOf(BattleResultHeader* header)
{
  switch (header->Type()) {
    // Taking a solo outpost (ARMADA_OUTPOST), and each wave that attacks it afterwards (DEFENSIVE_OUTPOST).
    case BattleType::ArmadaOutpost:
    case BattleType::DefensiveOutpost:
      return kBattleLogOutposts;
    // A player's station, attacked or defended.
    case BattleType::Base:
      return kBattleLogStations;
    // Hostiles a mission or challenge spawns, the Q trials' included. The game's ability texts call them "Mission
    // Hostiles".
    case BattleType::NpcInstantiated:
      return kBattleLogMissionHostiles;
    default:
      return kBattleLogOptionCount;
  }
}

int64_t BattleLogNow()
{
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// Whether a report is as recent as a ticked range. A report with no time cannot be judged, so it stays.
bool BattleLogRecentEnough(const BattleLogSelection& selected, BattleResultHeader* header, int64_t now)
{
  const auto start = header->StartUnixSeconds();
  if (!start)
    return true;
  const int64_t age = now - *start;
  return (selected[kBattleLogLastHour] && age <= 3600) || (selected[kBattleLogLastDay] && age <= 86400)
         || (selected[kBattleLogLastWeek] && age <= 7 * 86400);
}

// Whether the ticked options show a report, `now` being the time in Unix seconds.
bool BattleLogShows(const BattleLogSelection& selected, BattleResultHeader* header, int64_t now)
{
  if (BattleLogGroupActive(selected, kBattleLogVictory, 3) && !selected[BattleLogResultOf(header)])
    return false;
  if (BattleLogGroupActive(selected, kBattleLogPlayers, 3) && !selected[BattleLogOpponentOf(header)])
    return false;
  if (BattleLogGroupActive(selected, kBattleLogAttacks, 2)
      && !selected[header->IsPlayerInitiator() ? kBattleLogAttacks : kBattleLogDefenses])
    return false;
  if (BattleLogGroupActive(selected, kBattleLogUnread, 2)
      && !((selected[kBattleLogUnread] && header->IsNew()) || (selected[kBattleLogRewards] && header->HasReward())))
    return false;
  if (BattleLogGroupActive(selected, kBattleLogLastHour, 3) && !BattleLogRecentEnough(selected, header, now))
    return false;
  if (BattleLogGroupActive(selected, kBattleLogOutposts, 3)) {
    const auto kind = BattleLogKindOf(header);
    if (kind == kBattleLogOptionCount || !selected[kind])
      return false;
  }
  return true;
}

// Regenerates the rows from a copy of what the tab put in its list, without the reports that do not match the search
// or the filter panel's ticked options. The Inbox's own list is left whole.
void FilterBattleReports(InboxCombatReportsViewController* view)
{
  const auto query   = StripAsciiWhitespace(battle_log_query);
  const bool by_name = !query.empty() && Config::Get().ui.battlelog_search;
  const bool by_type = Config::Get().ui.battlelog_type_filter && BattleLogAnySelected(battle_log_selected);
  if (!by_name && !by_type)
    return;
  auto*         list  = view->selectableList();
  auto*         shown = list ? list->Data() : nullptr;
  const int32_t count = shown ? shown->Count() : 0;
  auto*         kept  = count > 0 ? shown->GetRange(0, count) : nullptr;
  if (!kept)
    return;
  std::vector<std::string> sample;
  const int64_t            now = BattleLogNow();
  for (int32_t index = count - 1; index >= 0; --index) {
    auto* item   = (*kept)[index];
    auto* header = item ? item->As<BattleResultHeader>() : nullptr;
    if (header && by_type) {
      if (!BattleLogShows(battle_log_selected, header, now)) {
        kept->RemoveAt(index);
        continue;
      }
    }
    if (!by_name)
      continue;
    // Anything that is not a report header stays, and so does a report without names to match.
    const std::string* names = header ? &BattleLogNames(header) : nullptr;
    if (names && sample.size() < 3)
      sample.push_back(*names);
    if (names && !names->empty() && !SearchMatches(*names, query))
      kept->RemoveAt(index);
  }
  static bool logged = false;
  if (!std::exchange(logged, true))
    spdlog::info("[BattleLogSearch] kept {} of {} reports; names read include {}", kept->Count(), count,
                 SearchSample(sample));
  if (kept->Count() != count) {
    auto* provider = list->provider();
    list->ClearAndGenerateContents(provider ? provider : view, kept);
  }
}

void InboxCombatReportsViewController_PopulateBattleReportList_Hook(auto                              original,
                                                                    InboxCombatReportsViewController* _this)
{
  original(_this);
  FilterBattleReports(_this);
}

// Puts the box left of the buttons under the list, at their height, and clear of the capacity count where that shares
// their row. Measured where they are drawn, in the tab's space: the tab's layout settles after it opens. The buttons
// hide while no report is ticked but keep their place, so a hidden one still marks the row.
void PlaceBattleLogSearchBox(InboxCombatReportsViewController* view, unity::TMP_InputField* box)
{
  auto* box_rect  = SearchRectOf(box);
  auto* parent    = box_rect ? box_rect->parent() : nullptr;
  auto* view_rect = parent ? parent->As<unity::RectTransform>() : nullptr;
  if (!view_rect)
    return;
  // A point of `rect`, as a share of its width and height, in the space of the box's parent.
  const auto at = [&](unity::RectTransform* rect, float x, float y) {
    const auto area = rect->rect();
    return view_rect->InverseTransformPoint(
        rect->TransformPoint({area.x + x * area.width, area.y + y * area.height, 0.0f}));
  };
  // The leftmost button.
  unity::RectTransform* button = nullptr;
  for (auto* candidate : {view->exportButton(), view->markAsReadButton()})
    if (auto* rect = candidate && unity::Alive(candidate) ? SearchRectOf(candidate) : nullptr)
      if (!button || at(rect, 0.0f, 0.5f).x < at(button, 0.0f, 0.5f).x)
        button = rect;
  if (!button) {
    static bool warned = false;
    if (!std::exchange(warned, true))
      spdlog::warn("[BattleLogSearch] the Battle Reports tab has no buttons to place the search box by");
    return;
  }
  const auto  bottom = at(button, 0.0f, 0.0f);
  const auto  top    = at(button, 0.0f, 1.0f);
  const float height = top.y - bottom.y;
  const float right  = bottom.x - kArtifactSearchGap;
  float       left   = right - kSearchBoxHeights * height;
  auto*       count  = view->capacityWidget();
  if (auto* rect = count && unity::ActiveAndEnabled(count) ? SearchRectOf(count) : nullptr) {
    const auto count_end = at(rect, 1.0f, 0.5f);
    if (count_end.x < right && count_end.y > bottom.y && count_end.y < top.y)
      left = std::max(left, count_end.x + kArtifactSearchGap);
  }
  const float width     = std::max(right - left, 2.0f * height);
  const auto  view_area = view_rect->rect();
  // Anchored at the parent's centre.
  box_rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {1.0f, 0.5f}, {width, height},
                  {right - (view_area.x + view_area.width / 2.0f),
                   (top.y + bottom.y) / 2.0f - (view_area.y + view_area.height / 2.0f)});
}

// The row of buttons under the list, in the space of `view_rect`: the leftmost button's left edge, and the row's
// height and middle.
struct BattleLogRow {
  float left;
  float height;
  float mid_y;
};

bool BattleLogRowOf(InboxCombatReportsViewController* view, unity::RectTransform* view_rect, BattleLogRow& row)
{
  const auto at = [&](unity::RectTransform* rect, float x, float y) {
    const auto area = rect->rect();
    return view_rect->InverseTransformPoint(
        rect->TransformPoint({area.x + x * area.width, area.y + y * area.height, 0.0f}));
  };
  unity::RectTransform* button = nullptr;
  for (auto* candidate : {view->exportButton(), view->markAsReadButton()})
    if (auto* rect = candidate && unity::Alive(candidate) ? SearchRectOf(candidate) : nullptr)
      if (!button || at(rect, 0.0f, 0.5f).x < at(button, 0.0f, 0.5f).x)
        button = rect;
  if (!button)
    return false;
  const auto bottom = at(button, 0.0f, 0.0f);
  const auto top    = at(button, 0.0f, 1.0f);
  row               = {bottom.x, top.y - bottom.y, (top.y + bottom.y) / 2.0f};
  return true;
}

unity::Toggle* BattleLogToggle(il2cpp::GcHandle& handle)
{
  auto* toggle = handle.Get<unity::Toggle>();
  return unity::Alive(toggle) ? toggle : nullptr;
}

constexpr float kBattleLogLabelWidth = 120.0f;
constexpr float kBattleLogPanelGap   = 4.0f;
// The funnel's size as a share of the button's height, and the button's width, in its heights, with and without the
// count of ticked options beside the funnel.
constexpr float kBattleLogIconShare     = 0.62f;
constexpr float kBattleLogCountWidth    = 1.9f;
constexpr int   kBattleLogFunnelSize    = 64;
constexpr float kBattleLogBorder[4]     = {0.55f, 0.75f, 0.9f, 1.0f};
constexpr float kBattleLogFillIdle[4]   = {0.07f, 0.15f, 0.23f, 1.0f};
constexpr float kBattleLogFillActive[4] = {0.10f, 0.33f, 0.52f, 1.0f};

unity::Color BattleLogColor(const float (&c)[4])
{ return {c[0], c[1], c[2], c[3]}; }

// A white funnel on a clear background, bottom row first, each pixel the average of 4x4 samples so its edges are
// smooth. The button tints it, so one drawing serves every state.
std::vector<uint8_t> BattleLogFunnelPixels()
{
  // The outline in the unit square, y up: a wide mouth that narrows into a stem.
  constexpr std::pair<float, float> outline[] = {{0.08f, 0.86f}, {0.92f, 0.86f}, {0.58f, 0.48f},
                                                 {0.58f, 0.12f}, {0.42f, 0.12f}, {0.42f, 0.48f}};
  constexpr int                     size      = kBattleLogFunnelSize;
  constexpr int                     samples   = 4;
  std::vector<uint8_t>              pixels(static_cast<std::size_t>(size) * size * 4);
  const auto                        inside = [&](float x, float y) {
    bool in = false;
    for (std::size_t i = 0, j = std::size(outline) - 1; i < std::size(outline); j = i++) {
      const auto [xi, yi] = outline[i];
      const auto [xj, yj] = outline[j];
      if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi)
        in = !in;
    }
    return in;
  };
  for (int row = 0; row < size; ++row)
    for (int column = 0; column < size; ++column) {
      int covered = 0;
      for (int sy = 0; sy < samples; ++sy)
        for (int sx = 0; sx < samples; ++sx)
          covered += inside((static_cast<float>(column) + (static_cast<float>(sx) + 0.5f) / samples) / size,
                            (static_cast<float>(row) + (static_cast<float>(sy) + 0.5f) / samples) / size);
      auto* pixel = &pixels[(static_cast<std::size_t>(row) * size + column) * 4];
      pixel[0] = pixel[1] = pixel[2] = 255;
      pixel[3]                       = static_cast<uint8_t>(255 * covered / (samples * samples));
    }
  return pixels;
}

unity::Sprite* BattleLogFunnelSprite()
{
  if (!battle_log_funnel.Texture()) {
    const auto pixels = BattleLogFunnelPixels();
    battle_log_funnel.LoadRgba32(kBattleLogFunnelSize, kBattleLogFunnelSize, pixels.data(), pixels.size());
  }
  return battle_log_funnel.Sprite();
}

// The panel's measures for a row of buttons `row_height` tall under a tab `available_width` wide. The columns
// narrow, and their labels with them, when the tab does not have the room, as with the chat open.
BattleLogPanelLayout BattleLogPanelLayoutFor(float row_height, float available_width)
{
  BattleLogPanelLayout layout;
  layout.row         = 0.8f * row_height;
  layout.pad         = 0.4f * row_height;
  const float wanted = kHideMaxBoxShare * layout.row + kArtifactSearchGap + kBattleLogLabelWidth;
  const float room   = (available_width - 0.8f * row_height - static_cast<float>(kBattleLogColumns + 1) * layout.pad)
                       / static_cast<float>(kBattleLogColumns);
  layout.item_width  = std::clamp(room, 0.7f * wanted, wanted);
  // Each group is a heading and its options, and a half row apart from the one above it in its column.
  float column[kBattleLogColumns] = {};
  for (const auto& group : kBattleLogGroups) {
    if (column[group.column] > 0.0f)
      column[group.column] += 0.5f * layout.row;
    column[group.column] += layout.row * static_cast<float>(1 + group.count);
  }
  layout.width  = static_cast<float>(kBattleLogColumns + 1) * layout.pad
                  + static_cast<float>(kBattleLogColumns) * layout.item_width;
  layout.height = 3.0f * layout.pad + *std::ranges::max_element(column) + layout.row;
  return layout;
}

// Plain text under `parent`, in `font`, left aligned. Null on failure, with `failure` saying why.
unity::RectTransform* CreateModText(unity::RectTransform* parent, std::string_view name, std::string_view text,
                                    il2cpp::Object* font, float height, unity::Color color, const char*& failure)
{
  failure = "the filter text could not be drawn";
  il2cpp::GcHandle object;
  auto*            rect  = unity::CreateUiObject(name, parent, object);
  auto*            label = rect ? object.Get<unity::GameObject>()->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!label)
    return nullptr;
  label->SetFont(font);
  label->SetFontSize(0.45f * height);
  label->SetAlignment(unity::TMP_Text::Alignment::Left);
  label->SetColor(color);
  label->SetEnableWordWrapping(false);
  label->SetRaycastTarget(false);
  label->SetFontSizeRange(0.25f * height, 0.45f * height);
  label->SetEnableAutoSizing(true);
  label->SetText(text);
  object.Get<unity::GameObject>()->SetActive(true);
  failure = nullptr;
  return rect;
}

// A button under `parent`, out of any layout: a bordered, filled box with `text` centred in it. It is a toggle the
// mod reads and puts back each frame, since a click flips it. The caller places it. Null on failure, with `failure`
// saying why.
unity::Toggle* CreateModButton(unity::RectTransform* parent, std::string_view name, std::string_view text,
                               il2cpp::Object* font, float height, const char*& failure)
{
  failure = "the button could not be drawn";
  il2cpp::GcHandle root, label_object;
  auto*            root_rect = unity::CreateUiObject(name, parent, root);
  auto*            toggle    = root_rect ? root.Get<unity::GameObject>()->AddComponent<unity::Toggle>() : nullptr;
  auto*            layout = root_rect ? root.Get<unity::GameObject>()->AddComponent<unity::LayoutElement>() : nullptr;
  auto*            border = root_rect ? root.Get<unity::GameObject>()->AddComponent<unity::Image>() : nullptr;
  if (!toggle || !layout || !border)
    return nullptr;
  layout->SetIgnoreLayout(true);
  border->SetColor(BattleLogColor(kBattleLogBorder));
  AddHideMaxImage(root_rect, "Fill", BattleLogColor(kBattleLogFillIdle), 2.0f);

  auto* label_rect = unity::CreateUiObject("Label", root_rect, label_object);
  auto* label = label_rect ? label_object.Get<unity::GameObject>()->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!label)
    return nullptr;
  label_rect->Place({0.0f, 0.0f}, {1.0f, 1.0f}, {0.5f, 0.5f}, {0.0f, 0.0f}, {0.0f, 0.0f});
  label->SetFont(font);
  label->SetFontSize(0.45f * height);
  label->SetAlignment(unity::TMP_Text::Alignment::Center);
  label->SetColor({1.0f, 1.0f, 1.0f, 1.0f});
  label->SetEnableWordWrapping(false);
  label->SetRaycastTarget(false);
  label->SetFontSizeRange(0.25f * height, 0.45f * height);
  label->SetEnableAutoSizing(true);
  label->SetText(text);
  label_object.Get<unity::GameObject>()->SetActive(true);

  toggle->SetTargetGraphic(border);
  root.Get<unity::GameObject>()->SetActive(true);
  failure = nullptr;
  return toggle;
}

// The filter button: a funnel, with the number of ticked options beside it while there are any, and a brighter fill.
// A toggle the mod reads and puts back, like the other buttons. Null on failure, with `failure` saying why.
unity::Toggle* CreateBattleLogFilterButton(unity::RectTransform* parent, il2cpp::Object* font, float height,
                                           const char*& failure)
{
  failure = "the filter button could not be drawn";
  il2cpp::GcHandle root, icon_object, count_object;
  auto*            root_rect = unity::CreateUiObject("CommunityMod_BattleLogFilters", parent, root);
  auto*            toggle    = root_rect ? root.Get<unity::GameObject>()->AddComponent<unity::Toggle>() : nullptr;
  auto*            layout = root_rect ? root.Get<unity::GameObject>()->AddComponent<unity::LayoutElement>() : nullptr;
  auto*            border = root_rect ? root.Get<unity::GameObject>()->AddComponent<unity::Image>() : nullptr;
  if (!toggle || !layout || !border)
    return nullptr;
  layout->SetIgnoreLayout(true);
  border->SetColor(BattleLogColor(kBattleLogBorder));
  auto* fill   = AddHideMaxImage(root_rect, "Fill", BattleLogColor(kBattleLogFillIdle), 2.0f);
  auto* sprite = BattleLogFunnelSprite();
  if (!fill || !sprite) {
    failure = "the funnel could not be drawn";
    return nullptr;
  }

  // The funnel sits at the left, square, with the same room above and below as to its left.
  auto*       icon_rect = unity::CreateUiObject("Funnel", root_rect, icon_object);
  auto*       icon      = icon_rect ? icon_object.Get<unity::GameObject>()->AddComponent<unity::Image>() : nullptr;
  const float side      = kBattleLogIconShare * height;
  const float pad       = (height - side) / 2.0f;
  if (!icon)
    return nullptr;
  icon_rect->Place({0.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, 0.5f}, {side, -(height - side)}, {pad, 0.0f});
  icon->SetSprite(sprite);
  icon->SetPreserveAspect(true);
  icon->SetColor({0.85f, 0.95f, 1.0f, 1.0f});
  icon->SetRaycastTarget(false);
  icon_object.Get<unity::GameObject>()->SetActive(true);

  // The count takes the rest of the button, and stays hidden while nothing is ticked.
  auto* count_rect = unity::CreateUiObject("Count", root_rect, count_object);
  auto* count = count_rect ? count_object.Get<unity::GameObject>()->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!count)
    return nullptr;
  const float left  = pad + side + 0.08f * height;
  const float right = 0.14f * height;
  count_rect->Place({0.0f, 0.0f}, {1.0f, 1.0f}, {0.5f, 0.5f}, {-(left + right), 0.0f}, {(left - right) / 2.0f, 0.0f});
  count->SetFont(font);
  count->SetFontSize(0.5f * height);
  count->SetAlignment(unity::TMP_Text::Alignment::Center);
  count->SetColor({1.0f, 1.0f, 1.0f, 1.0f});
  count->SetEnableWordWrapping(false);
  count->SetRaycastTarget(false);
  count->SetText("");
  count_object.Get<unity::GameObject>()->SetActive(false);

  toggle->SetTargetGraphic(border);
  root.Get<unity::GameObject>()->SetActive(true);
  battle_log_filter_fill  = il2cpp::GcHandle::Weak(fill);
  battle_log_filter_count = il2cpp::GcHandle::Weak(count);
  failure                 = nullptr;
  return toggle;
}

unity::RectTransform* BattleLogPanelRect()
{
  auto* panel = battle_log_filter_panel.Get<unity::RectTransform>();
  return unity::Alive(panel) ? panel : nullptr;
}

// Puts each heading and option where `layout` says: the groups down their columns, and Close and Reset at the
// bottom.
void ArrangeBattleLogPanel(const BattleLogPanelLayout& layout)
{
  float cursor[kBattleLogColumns];
  std::ranges::fill(cursor, layout.pad);
  const auto place = [&](unity::RectTransform* rect, float x, float y) {
    if (rect)
      rect->Place({0.0f, 1.0f}, {0.0f, 1.0f}, {0.0f, 1.0f}, {layout.item_width, layout.row}, {x, -y});
  };
  for (std::size_t index = 0; index < std::size(kBattleLogGroups); ++index) {
    const auto& group = kBattleLogGroups[index];
    float&      y     = cursor[group.column];
    const float x     = layout.pad + static_cast<float>(group.column) * (layout.item_width + layout.pad);
    if (y > layout.pad)
      y += 0.5f * layout.row;
    auto* heading = battle_log_headings[index].Get<unity::RectTransform>();
    place(unity::Alive(heading) ? heading : nullptr, x, y);
    y += layout.row;
    for (std::size_t option = group.first; option < group.first + group.count; ++option) {
      auto* toggle = BattleLogToggle(battle_log_option_toggles[option]);
      place(toggle ? SearchRectOf(toggle) : nullptr, x, y);
      y += layout.row;
    }
  }
  // Close and Reset sit side by side under the last two columns.
  auto* reset = BattleLogToggle(battle_log_reset_button);
  place(reset ? SearchRectOf(reset) : nullptr,
        layout.pad + static_cast<float>(kBattleLogColumns - 1) * (layout.item_width + layout.pad),
        layout.height - layout.pad - layout.row);
  auto* close = BattleLogToggle(battle_log_close_button);
  place(close ? SearchRectOf(close) : nullptr,
        layout.pad + static_cast<float>(kBattleLogColumns - 2) * (layout.item_width + layout.pad),
        layout.height - layout.pad - layout.row);
}

// The game's own buttons in the toolbar's row, such as the page arrows that appear on a later page of reports, as the
// span each covers in the space of the row. Found now and then, not every frame, and kept.
struct BattleLogSpan {
  float left;
  float right;
};
std::vector<BattleLogSpan> battle_log_obstacles;
int                        battle_log_obstacle_countdown = 0;

// Whether `transform` is one of the mod's own controls here, or inside one.
bool InBattleLogControls(unity::Transform* transform)
{
  unity::Transform* own[3] = {};
  if (auto* filter = BattleLogToggle(battle_log_filter_button))
    own[0] = SearchRectOf(filter);
  own[1] = BattleLogPanelRect();
  if (auto* box = BattleLogSearchBox())
    own[2] = SearchRectOf(box);
  for (int32_t depth = 0; transform && depth < 8; ++depth, transform = transform->parent())
    for (auto* control : own)
      if (control && transform == control)
        return true;
  return false;
}

void RefreshBattleLogObstacles(InboxCombatReportsViewController* view, unity::RectTransform* view_rect,
                               const BattleLogRow& row)
{
  const auto at = [&](unity::Transform* transform, float x, float y) {
    return view_rect->InverseTransformPoint(transform->TransformPoint({x, y, 0.0f}));
  };
  battle_log_obstacles.clear();
  auto* object  = view->gameObject();
  auto* buttons = object ? object->GetComponentsInChildren<unity::Button>(false) : nullptr;
  for (auto* button : il2cpp::Items(buttons)) {
    if (!button || !unity::Alive(button) || !unity::ActiveAndEnabled(button))
      continue;
    auto* rect = SearchRectOf(button);
    if (!rect || InBattleLogControls(rect))
      continue;
    const auto  area  = rect->rect();
    const auto  left  = at(rect, area.x, area.y + area.height / 2.0f);
    const auto  right = at(rect, area.x + area.width, area.y + area.height / 2.0f);
    const float tall  = std::abs(at(rect, area.x, area.y + area.height).y - at(rect, area.x, area.y).y);
    // Only what sits in the toolbar's row: centred within half a row of its middle, no taller than the row, and no
    // wider than a few of its heights. A report row scrolling through is one wide button, and is not in the way.
    const float wide = right.x - left.x;
    if (std::abs(left.y - row.mid_y) < 0.5f * row.height && tall < 1.6f * row.height && wide > 0.0f
        && wide < 2.5f * row.height)
      battle_log_obstacles.push_back({left.x, right.x});
  }
}

// The Battle Reports tab's left and right edges in the space of `view_rect`, which may be only the part of the
// toolbar that holds its buttons. The row's own edges when the tab cannot be measured.
BattleLogSpan BattleLogTabSpan(InboxCombatReportsViewController* view, unity::RectTransform* view_rect)
{
  const auto    view_area = view_rect->rect();
  BattleLogSpan span{view_area.x, view_area.x + view_area.width};
  if (auto* tab = SearchRectOf(view)) {
    const auto area  = tab->rect();
    const auto left  = view_rect->InverseTransformPoint(tab->TransformPoint({area.x, area.y, 0.0f})).x;
    const auto right = view_rect->InverseTransformPoint(tab->TransformPoint({area.x + area.width, area.y, 0.0f})).x;
    if (right > left)
      span = {left, right};
  }
  return span;
}

// Puts the filter button left of the search box, or of the buttons where there is none, at the buttons' height. A
// game button in its way, such as the page arrows, moves it further left, as long as it stays well inside the tab.
// The panel goes under the row at the tab's right end, kept inside the tab.
void PlaceBattleLogFilters(InboxCombatReportsViewController* view)
{
  auto*        filter    = BattleLogToggle(battle_log_filter_button);
  auto*        rect      = filter ? SearchRectOf(filter) : nullptr;
  auto*        parent    = rect ? rect->parent() : nullptr;
  auto*        view_rect = parent ? parent->As<unity::RectTransform>() : nullptr;
  BattleLogRow row;
  if (!view_rect || !BattleLogRowOf(view, view_rect, row))
    return;
  const auto  view_area = view_rect->rect();
  const float centre_x  = view_area.x + view_area.width / 2.0f;
  const float centre_y  = view_area.y + view_area.height / 2.0f;
  const float width     = (battle_log_count_shown > 0 ? kBattleLogCountWidth : 1.0f) * row.height;
  const auto  tab       = BattleLogTabSpan(view, view_rect);
  const float tab_width = tab.right - tab.left;

  float right  = row.left - kArtifactSearchGap;
  auto* search = battle_log_search_shown ? BattleLogSearchBox() : nullptr;
  if (auto* box_rect = search ? SearchRectOf(search) : nullptr) {
    const auto area = box_rect->rect();
    right = view_rect->InverseTransformPoint(box_rect->TransformPoint({area.x, area.y + area.height / 2.0f, 0.0f})).x
            - kArtifactSearchGap;
  }
  if (--battle_log_obstacle_countdown <= 0) {
    battle_log_obstacle_countdown = 30;
    RefreshBattleLogObstacles(view, view_rect, row);
  }
  // Each pass moves the button left of one game button that overlaps where it would go.
  float       left   = right - width;
  const float wanted = left;
  for (std::size_t pass = 0; pass <= battle_log_obstacles.size(); ++pass) {
    bool moved = false;
    for (const auto& span : battle_log_obstacles)
      if (span.left < left + width && span.right > left) {
        left  = span.left - kArtifactSearchGap - width;
        moved = true;
      }
    if (!moved)
      break;
  }
  if (left < tab.left + 0.2f * tab_width)
    left = wanted;
  // Anchored at the parent's centre.
  rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {0.0f, 0.5f}, {width, row.height}, {left - centre_x, row.mid_y - centre_y});

  // The panel keeps its columns' measures until the tab or the row changes size.
  const auto layout = BattleLogPanelLayoutFor(row.height, tab_width);
  if (auto* panel = BattleLogPanelRect()) {
    if (std::abs(layout.item_width - battle_log_layout.item_width) > 0.5f
        || std::abs(layout.row - battle_log_layout.row) > 0.5f) {
      battle_log_layout = layout;
      ArrangeBattleLogPanel(layout);
    }
    const float edge       = 0.2f * row.height;
    const float panel_left = std::max(tab.left + edge, tab.right - layout.width - edge);
    const float top        = row.mid_y - row.height / 2.0f - kBattleLogPanelGap - centre_y;
    panel->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {0.0f, 1.0f}, {layout.width, layout.height}, {panel_left - centre_x, top});
  }
}

// Adds the filter button and its panel to the row of buttons under the list, in the font of the nearest text. Null
// when built, otherwise what is missing.
const char* CreateBattleLogFilters(InboxCombatReportsViewController* view)
{
  auto* button      = view->markAsReadButton();
  auto* button_rect = button && unity::Alive(button) ? SearchRectOf(button) : nullptr;
  auto* row_parent  = button_rect ? button_rect->parent() : nullptr;
  auto* parent      = row_parent ? row_parent->As<unity::RectTransform>() : SearchRectOf(view);
  if (!parent)
    return "the Battle Reports tab has no transform to add the filters to";
  BattleLogRow row;
  if (!BattleLogRowOf(view, parent, row))
    return "the Battle Reports tab has no buttons to place the filters by";
  auto* font_source = SearchFontSource(parent);
  if (!font_source)
    return "no text nearby to take a font from";
  auto*       font    = font_source->font();
  const char* failure = nullptr;

  auto* filter = CreateBattleLogFilterButton(parent, font, row.height, failure);
  if (!filter)
    return failure;
  battle_log_filter_button = il2cpp::GcHandle::Weak(filter);

  // The panel is a border with a fill inside it. Its image takes the clicks, so none reach the list under it.
  il2cpp::GcHandle panel_object;
  auto*            panel  = unity::CreateUiObject("CommunityMod_BattleLogFilterPanel", parent, panel_object);
  auto*            border = panel ? panel_object.Get<unity::GameObject>()->AddComponent<unity::Image>() : nullptr;
  if (!border)
    return "the filter panel could not be drawn";
  border->SetColor(BattleLogColor(kBattleLogBorder));
  AddHideMaxImage(panel, "Fill", {0.04f, 0.09f, 0.14f, 1.0f}, 2.0f);
  // PlaceBattleLogFilters finds the panel through this handle.
  battle_log_filter_panel = il2cpp::GcHandle::Weak(panel);

  for (std::size_t index = 0; index < std::size(kBattleLogGroups); ++index) {
    const auto& group = kBattleLogGroups[index];
    auto* heading = CreateModText(panel, std::string("Heading_") + std::string(group.heading), Translate(group.heading),
                                  font, 0.8f * row.height, BattleLogColor(kBattleLogBorder), failure);
    if (!heading)
      return failure;
    battle_log_headings[index] = il2cpp::GcHandle::Weak(heading);
    for (std::size_t option = group.first; option < group.first + group.count; ++option) {
      const auto& definition = kBattleLogOptionDefs[option];
      auto*       toggle =
          CreateModCheckbox(panel, std::string("CommunityMod_BattleLog") + std::string(definition.name),
                            Translate(definition.label), font, 0.8f * row.height, battle_log_selected[option], failure);
      if (!toggle)
        return failure;
      battle_log_option_toggles[option] = il2cpp::GcHandle::Weak(toggle);
    }
  }
  auto* reset =
      CreateModButton(panel, "CommunityMod_BattleLogReset", Translate("Reset"), font, 0.8f * row.height, failure);
  if (!reset)
    return failure;
  battle_log_reset_button = il2cpp::GcHandle::Weak(reset);
  auto* close =
      CreateModButton(panel, "CommunityMod_BattleLogClose", Translate("Close"), font, 0.8f * row.height, failure);
  if (!close)
    return failure;
  battle_log_close_button = il2cpp::GcHandle::Weak(close);
  // Measured against the whole tab: the row holding the buttons can be much narrower than the tab.
  const auto tab    = BattleLogTabSpan(view, parent);
  battle_log_layout = BattleLogPanelLayoutFor(row.height, tab.right - tab.left);
  ArrangeBattleLogPanel(battle_log_layout);
  PlaceBattleLogFilters(view);
  spdlog::info("[BattleLogSearch] added the filter button to the Inbox's battle reports");
  return nullptr;
}

// Adds the button when the tab is on screen, follows it, the panel and the setting, and says whether the list needs
// filtering again. The options keep their state while the setting is off, so they come back as they were.
bool UpdateBattleLogFilters(InboxCombatReportsViewController* view)
{
  const bool enabled = Config::Get().ui.battlelog_type_filter;
  auto*      filter  = BattleLogToggle(battle_log_filter_button);
  if (enabled && !filter && !std::exchange(battle_log_filters_failed, true)) {
    if (const char* failure = CreateBattleLogFilters(view)) {
      static bool warned = false;
      if (!std::exchange(warned, true))
        spdlog::warn("[BattleLogSearch] no filter button: {}", failure);
    }
    filter = BattleLogToggle(battle_log_filter_button);
  }
  if (!filter)
    return false;
  auto* panel = BattleLogPanelRect();
  if (auto* object = filter->gameObject())
    object->SetActive(enabled);
  if (auto* object = panel ? panel->gameObject() : nullptr)
    object->SetActive(enabled && battle_log_panel_open);
  if (enabled) {
    PlaceBattleLogFilters(view);
    // A click flips a button's toggle; read it and put it back.
    if (filter->isOn()) {
      filter->SetIsOn(false);
      battle_log_panel_open = !battle_log_panel_open;
    }
    if (auto* close = BattleLogToggle(battle_log_close_button); close && close->isOn()) {
      close->SetIsOn(false);
      battle_log_panel_open = false;
    }
    if (auto* reset = BattleLogToggle(battle_log_reset_button); reset && reset->isOn()) {
      reset->SetIsOn(false);
      for (auto& handle : battle_log_option_toggles)
        if (auto* toggle = BattleLogToggle(handle))
          toggle->SetIsOn(false);
    }
    for (std::size_t option = 0; option < kBattleLogOptionCount; ++option)
      if (auto* toggle = BattleLogToggle(battle_log_option_toggles[option]))
        battle_log_selected[option] = toggle->isOn();
    const auto count = static_cast<int32_t>(std::ranges::count(battle_log_selected, true));
    if (count != battle_log_count_shown) {
      battle_log_count_shown = count;
      if (auto* label = battle_log_filter_count.Get<unity::TextMeshProUGUI>(); unity::Alive(label)) {
        label->SetText(count > 0 ? std::to_string(count) : std::string());
        if (auto* object = label->gameObject())
          object->SetActive(count > 0);
      }
      if (auto* fill = battle_log_filter_fill.Get<unity::Image>(); unity::Alive(fill))
        fill->SetColor(BattleLogColor(count > 0 ? kBattleLogFillActive : kBattleLogFillIdle));
    }
  }
  const BattleLogSelection effective = enabled ? battle_log_selected : BattleLogSelection{};
  const bool               changed   = effective != battle_log_applied;
  battle_log_applied                 = effective;
  return changed;
}

void ShowBattleLogSearchBox(bool show)
{
  battle_log_search_shown = show;
  auto* box               = BattleLogSearchBox();
  if (auto* object = box ? box->gameObject() : nullptr)
    object->SetActive(show);
}

void InboxCombatReportsViewController_AboutToShow_Hook(auto original, InboxCombatReportsViewController* _this)
{
  // The search stays for the session, so it is still there after reading a report.
  original(_this);
  // A tab built again gets its own filter button, so a failure on the last one does not carry over. The panel starts
  // closed each time the tab opens.
  if (battle_log_view.Get<InboxCombatReportsViewController>() != _this)
    battle_log_filters_failed = false;
  battle_log_panel_open = false;
  battle_log_view       = il2cpp::GcHandle::Weak(_this);
  if (!Config::Get().ui.battlelog_search) {
    ShowBattleLogSearchBox(false);
    return;
  }
  if (BattleLogSearchBox()) {
    ShowBattleLogSearchBox(true);
    return;
  }
  // The box goes in the buttons' row, which is drawn over the list on a canvas of its own: added to the tab itself, it
  // would show faintly through the row.
  auto*       button      = _this->markAsReadButton();
  auto*       button_rect = button && unity::Alive(button) ? SearchRectOf(button) : nullptr;
  auto*       row         = button_rect ? button_rect->parent() : nullptr;
  auto*       parent      = row ? row->As<unity::RectTransform>() : SearchRectOf(_this);
  const char* failure     = parent ? nullptr : "the Battle Reports tab has no transform to add the search box to";
  auto*       box         = parent ? CreateSearchBox(parent, failure) : nullptr;
  if (!box) {
    static bool warned = false;
    if (!std::exchange(warned, true))
      spdlog::warn("[BattleLogSearch] no search box: {}", failure);
    return;
  }
  battle_log_search_box   = il2cpp::GcHandle::Weak(box);
  battle_log_search_shown = true;
  PlaceBattleLogSearchBox(_this, box);
  // Where it went, in its parent's space, to tell an off-screen box from a missing one.
  if (auto* rect = SearchRectOf(box)) {
    const auto area = rect->rect();
    const auto at   = rect->anchoredPosition();
    const auto tab  = parent->rect();
    spdlog::info("[BattleLogSearch] added the search box to the Inbox's battle reports: {:.0f}x{:.0f} at ({:.0f}, "
                 "{:.0f}) from the centre of its {:.0f}x{:.0f} parent",
                 area.width, area.height, at.x, at.y, tab.width, tab.height);
  }
}

bool InstallBattleLogSearch()
{
  using View = InboxCombatReportsViewController::Class;
  il2cpp::HookSet hooks("BattleLogSearch");
  IL2CPP_STAGE(hooks, View::Method("PopulateBattleReportList", 0),
               InboxCombatReportsViewController_PopulateBattleReportList_Hook);
  IL2CPP_STAGE(hooks, View::Method("AboutToShow", 0), InboxCombatReportsViewController_AboutToShow_Hook);
  return hooks.Commit();
}

// Follows the box's text, the checkboxes and the settings while the tab is on screen.
void BattleLogSearchFrame()
{
  auto* view = BattleLogView();
  if (!view || !CanvasController::OnScreen(view))
    return;
  bool changed = UpdateBattleLogFilters(view);
  if (auto* box = BattleLogSearchBox()) {
    const bool enabled = Config::Get().ui.battlelog_search;
    if (enabled != battle_log_search_shown)
      ShowBattleLogSearchBox(enabled);
    if (enabled)
      PlaceBattleLogSearchBox(view, box);
    auto text = enabled ? box->text() : std::string();
    changed |=
        enabled != battle_log_filter_enabled || StripAsciiWhitespace(text) != StripAsciiWhitespace(battle_log_query);
    battle_log_query          = std::move(text);
    battle_log_filter_enabled = enabled;
  }
  // The tab fills its list again, which runs the filter.
  if (changed)
    view->PopulateBattleReportList();
}

void ResetBattleLogSearch()
{
  battle_log_view.Reset();
  battle_log_search_box.Reset();
  battle_log_query.clear();
  battle_log_filter_enabled = true;
  battle_log_search_shown   = false;
  battle_log_names.clear();
  battle_log_filter_button.Reset();
  battle_log_filter_fill.Reset();
  battle_log_filter_count.Reset();
  battle_log_filter_panel.Reset();
  battle_log_reset_button.Reset();
  battle_log_close_button.Reset();
  for (auto& handle : battle_log_option_toggles)
    handle.Reset();
  for (auto& handle : battle_log_headings)
    handle.Reset();
  battle_log_funnel.Reset();
  battle_log_obstacles.clear();
  battle_log_obstacle_countdown = 0;
  battle_log_layout             = {};
  battle_log_selected           = {};
  battle_log_applied            = {};
  battle_log_panel_open         = false;
  battle_log_count_shown        = -1;
  battle_log_filters_failed     = false;
}

// --- Officer presets ---

// The Officer Presets screen and the box added to its header. Weak: the screen owns the box.
il2cpp::GcHandle officer_presets_view;
il2cpp::GcHandle officer_presets_search_box;
// The search the presets are filtered by; empty for none.
std::string officer_presets_query;
// The officer_preset_search setting as the list was last filtered.
bool officer_presets_filter_enabled = true;
bool officer_presets_search_shown   = false;
// Officer texts by kind and id: full and short names by spec id, synergy groups by OfficerSpec::SynergyLocaId. The
// language only changes with a restart.
enum class OfficerText : int32_t { kFullName, kShortName, kSynergy };
std::map<std::pair<OfficerText, int64_t>, std::string> officer_preset_texts;
// The rows last put in the list while searching, to tell when the game's presets change under the search.
std::vector<OfficerPresetItemContext*> officer_presets_shown;
// Frames until the presets are checked again while searching.
int32_t officer_presets_recheck = 0;

OfficerPresetsViewController* OfficerPresetsView()
{
  auto* view = officer_presets_view.Get<OfficerPresetsViewController>();
  return unity::Alive(view) ? view : nullptr;
}

unity::TMP_InputField* OfficerPresetsSearchBox()
{
  auto* box = officer_presets_search_box.Get<unity::TMP_InputField>();
  return unity::Alive(box) ? box : nullptr;
}

// An officer text in the player's language, from the officer roster's texts; empty when there is none.
const std::string& OfficerPresetText(OfficerText kind, int64_t id)
{
  static const std::string none;
  if (id <= 0)
    return none;
  if (auto found = officer_preset_texts.find({kind, id}); found != officer_preset_texts.end())
    return found->second;
  auto* manager  = OfficerManager::Existing();
  auto* settings = manager && unity::Alive(manager) ? manager->LocaleSettings() : nullptr;
  auto* context  = !settings                         ? nullptr
                   : kind == OfficerText::kFullName  ? settings->OfficerFullName()
                   : kind == OfficerText::kShortName ? settings->OfficerShortName()
                                                     : settings->SynergyGroup();
  // Not cached while the texts are not there, so a later search can still find them.
  if (!context)
    return none;
  const auto  identifier = context->Identifier();
  const auto  category   = context->Category();
  std::string text;
  if (const auto slot = identifier.find("{0}"); slot != std::string::npos) {
    text = LocaleUtilities::Localize(identifier, category, il2cpp::Box(id));
    // An unknown identifier localizes to itself.
    auto key = identifier;
    key.replace(slot, 3, std::to_string(id));
    if (text == key)
      text.clear();
  }
  static bool reported = false;
  if (text.empty() && !std::exchange(reported, true))
    spdlog::info("[OfficerPresetSearch] no text from \"{}\" in \"{}\" for {}; presets are matched without it",
                 identifier, category, id);
  return officer_preset_texts.emplace(std::pair{kind, id}, std::move(text)).first->second;
}

// The names a preset stands for: its name, its captain's synergy group, and each officer's full and short names. Read
// from both the row and the preset the server sent, since the screen fills in a row only once it has drawn it.
std::string OfficerPresetNames(OfficerPresetItemContext* item, OfficerPresetSlotParams* saved)
{
  std::string names;
  const auto  add = [&](const std::string& name) {
    if (!name.empty() && names.find(name) == std::string::npos)
      names += (names.empty() ? "" : " ") + name;
  };
  const auto add_officer = [&](int64_t spec_id) {
    add(OfficerPresetText(OfficerText::kFullName, spec_id));
    add(OfficerPresetText(OfficerText::kShortName, spec_id));
  };
  add(il2cpp::ToUtf8(item->PresetName()));
  if (saved)
    add(il2cpp::ToUtf8(saved->Name()));
  auto* officers = item->Officers();
  // The row names the captain's synergy group.
  if (auto* captain = il2cpp::At(officers, 0))
    if (auto* spec = captain->Spec())
      add(OfficerPresetText(OfficerText::kSynergy, spec->SynergyLocaId()));
  for (auto* officer : il2cpp::Items(officers))
    if (auto* spec = officer ? officer->Spec() : nullptr)
      add_officer(spec->Id());
  // A player's officer has its spec's id.
  if (saved)
    for (const int64_t id : il2cpp::Items(saved->OfficerIds()))
      add_officer(id);
  return names;
}

// Regenerates the rows from the screen's presets: those that match while there is a search, or all of them. The
// screen's own list is left whole. Empty slots and the row that offers more have nothing to match, so a search hides
// them. Unless `force`, the list is left alone when it already shows the rows that match.
void FilterOfficerPresets(OfficerPresetsViewController* view, bool force, bool keep_scroll)
{
  auto* context  = view->context();
  auto* presets  = context ? context->PresetsItemsContext() : nullptr;
  auto* scroller = view->smartScroller();
  if (!presets || !scroller)
    return;
  const auto    query = Config::Get().ui.officer_preset_search ? StripAsciiWhitespace(officer_presets_query) : "";
  const int32_t count = presets->Count();
  auto*         kept  = count > 0 ? presets->GetRange(0, count) : nullptr;
  if (!kept)
    return;
  if (!query.empty()) {
    // The presets the server sent, by slot.
    std::unordered_map<int64_t, OfficerPresetSlotParams*> saved;
    auto*                                                 manager = OfficerManager::Existing();
    if (manager && unity::Alive(manager))
      for (auto* slot : il2cpp::Items(manager->PresetSlots()))
        if (auto* params = slot ? slot->OfficerPresetSlotParams() : nullptr)
          saved.emplace(slot->Id(), params);
    std::vector<std::string> sample;
    int32_t                  named = 0, drawn = 0;
    for (int32_t index = count - 1; index >= 0; --index) {
      auto*      item  = (*kept)[index];
      auto       found = item ? saved.find(item->SlotId()) : saved.end();
      const auto names = item ? OfficerPresetNames(item, found != saved.end() ? found->second : nullptr) : "";
      named += !names.empty();
      drawn += item && item->IsOccupied();
      if (!names.empty() && sample.size() < 3)
        sample.push_back(names);
      if (names.empty() || !SearchMatches(names, query))
        kept->RemoveAt(index);
    }
    static bool logged = false;
    if (!std::exchange(logged, true))
      spdlog::info("[OfficerPresetSearch] kept {} of {} rows; {} saved presets, {} rows with names, {} filled in; "
                   "names read include {}",
                   kept->Count(), count, saved.size(), named, drawn, SearchSample(sample));
  }
  std::vector<OfficerPresetItemContext*> shown;
  for (auto* item : il2cpp::Items(kept))
    shown.push_back(item);
  // The game regenerates the list itself, such as when its presets arrive; the count tells.
  if (!force && shown == officer_presets_shown && scroller->Count() == kept->Count())
    return;
  officer_presets_shown = std::move(shown);
  const float scroll    = keep_scroll ? scroller->ScrollPosition() : 0.0f;
  scroller->ClearAndGenerateContents(view, kept);
  if (keep_scroll)
    scroller->RestoreScrollPosition(scroll);
}

// Puts the box in the header, left of the FLEET PRESETS button, or of the slot count while that button is hidden, at
// the button's height. Measured where they are drawn, in the box's parent's space: the header's layout settles after
// the screen opens.
void PlaceOfficerPresetsSearchBox(OfficerPresetsViewController* view, unity::TMP_InputField* box)
{
  auto* box_rect    = SearchRectOf(box);
  auto* parent      = box_rect ? box_rect->parent() : nullptr;
  auto* parent_rect = parent ? parent->As<unity::RectTransform>() : nullptr;
  auto* button      = view->fleetPresetButton();
  auto* button_rect = button ? SearchRectOf(button) : nullptr;
  if (!parent_rect || !button_rect)
    return;
  const auto at = [&](unity::RectTransform* rect, float x, float y) {
    const auto area = rect->rect();
    return parent_rect->InverseTransformPoint(
        rect->TransformPoint({area.x + x * area.width, area.y + y * area.height, 0.0f}));
  };
  auto*      visibility = view->fleetPresetButtonVisibility();
  const bool shown      = unity::ActiveAndEnabled(button) && (!visibility || visibility->IsShown());
  auto*      count      = view->slotsCountLocalizer();
  auto*      edge       = shown ? button_rect : (count ? SearchRectOf(count) : nullptr);
  if (!edge)
    edge = button_rect;
  const auto  bottom = at(button_rect, 0.0f, 0.0f);
  const auto  top    = at(button_rect, 0.0f, 1.0f);
  const float height = top.y - bottom.y;
  const float right  = at(edge, 0.0f, 0.5f).x - kArtifactSearchGap;
  const float width  = kOfficerPresetsSearchHeights * height;
  const auto  area   = parent_rect->rect();
  // Anchored at the parent's centre.
  box_rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {1.0f, 0.5f}, {width, height},
                  {right - (area.x + area.width / 2.0f), (top.y + bottom.y) / 2.0f - (area.y + area.height / 2.0f)});
}

void ShowOfficerPresetsSearchBox(bool show)
{
  officer_presets_search_shown = show;
  auto* box                    = OfficerPresetsSearchBox();
  if (auto* object = box ? box->gameObject() : nullptr)
    object->SetActive(show);
}

// Each visit starts with an empty search, so the screen opens as the game shows it.
void OfficerPresetsViewController_OnDidBindCanvasContext_Hook(auto original, OfficerPresetsViewController* _this)
{
  original(_this);
  officer_presets_view = il2cpp::GcHandle::Weak(_this);
  officer_presets_query.clear();
  officer_presets_shown.clear();
  officer_presets_filter_enabled = Config::Get().ui.officer_preset_search;
  if (auto* box = OfficerPresetsSearchBox())
    box->SetText("");
  if (!Config::Get().ui.officer_preset_search) {
    ShowOfficerPresetsSearchBox(false);
    return;
  }
  if (OfficerPresetsSearchBox()) {
    ShowOfficerPresetsSearchBox(true);
    return;
  }
  // The box goes in the header beside the button, which may be drawn on a canvas of its own.
  auto*       button      = _this->fleetPresetButton();
  auto*       button_rect = button ? SearchRectOf(button) : nullptr;
  auto*       header      = button_rect ? button_rect->parent() : nullptr;
  auto*       parent      = header ? header->As<unity::RectTransform>() : nullptr;
  const char* failure     = parent ? nullptr : "the screen has no FLEET PRESETS button to place the search box by";
  auto*       box         = parent ? CreateSearchBox(parent, failure) : nullptr;
  if (!box) {
    static bool warned = false;
    if (!std::exchange(warned, true))
      spdlog::warn("[OfficerPresetSearch] no search box: {}", failure);
    return;
  }
  officer_presets_search_box   = il2cpp::GcHandle::Weak(box);
  officer_presets_search_shown = true;
  PlaceOfficerPresetsSearchBox(_this, box);
  if (auto* rect = SearchRectOf(box)) {
    const auto area = rect->rect();
    const auto at   = rect->anchoredPosition();
    const auto room = parent->rect();
    spdlog::info("[OfficerPresetSearch] added the search box to Officer Presets: {:.0f}x{:.0f} at ({:.0f}, {:.0f}) "
                 "from the centre of its {:.0f}x{:.0f} parent",
                 area.width, area.height, at.x, at.y, room.width, room.height);
  }
}

// Puts the crew just saved in the screen's own list. The game makes a new row for it, but only in the list the scroller
// holds, which is a copy once there was a search; filtering again would then bring the old crew back.
void UpdateSavedOfficerPreset(OfficerPresetsViewController* view)
{
  auto* context  = view->context();
  auto* presets  = context ? context->PresetsItemsContext() : nullptr;
  auto* saved    = context ? context->CurrentCachedItemContext() : nullptr;
  auto* scroller = view->smartScroller();
  if (!presets || !saved || !scroller || scroller->data() == static_cast<il2cpp::Object*>(presets))
    return;
  const int32_t order = saved->OrderId();
  auto*         row   = il2cpp::At(presets, order);
  if (!row || row->SlotId() != saved->SlotId())
    return;
  if (auto* updated = OfficerPresetItemContext::GenerateContext(OfficerPresetItemContext::PresentationType::MiddleItem,
                                                                context, context->CurrentCrew(), saved->SlotId(), order,
                                                                saved->PresetName()))
    presets->Set(order, updated);
}

// Saving a crew fills the list again; the search, and where the list was, stay.
void OfficerPresetsViewController_OnSaveSlotsSuccess_Hook(auto original, OfficerPresetsViewController* _this,
                                                          bool increase)
{
  if (officer_presets_view.Get() == _this)
    UpdateSavedOfficerPreset(_this);
  original(_this, increase);
  if (officer_presets_view.Get() == _this && Config::Get().ui.officer_preset_search
      && !StripAsciiWhitespace(officer_presets_query).empty())
    FilterOfficerPresets(_this, true, true);
}

bool InstallOfficerPresetSearch()
{
  using View = OfficerPresetsViewController::Class;
  il2cpp::HookSet hooks("OfficerPresetSearch");
  IL2CPP_STAGE(hooks, View::Method("OnDidBindCanvasContext", 0),
               OfficerPresetsViewController_OnDidBindCanvasContext_Hook);
  IL2CPP_STAGE(hooks, View::Method<void(bool)>("OnSaveSlotsSuccess"),
               OfficerPresetsViewController_OnSaveSlotsSuccess_Hook);
  return hooks.Commit();
}

// Follows the box's text, and the setting, while the screen is on screen.
void OfficerPresetSearchFrame()
{
  auto* view = OfficerPresetsView();
  auto* box  = view ? OfficerPresetsSearchBox() : nullptr;
  if (!box || !CanvasController::OnScreen(view))
    return;
  const bool enabled = Config::Get().ui.officer_preset_search;
  if (enabled != officer_presets_search_shown)
    ShowOfficerPresetsSearchBox(enabled);
  if (enabled)
    PlaceOfficerPresetsSearchBox(view, box);
  auto       text    = enabled ? box->text() : std::string();
  const bool changed = enabled != officer_presets_filter_enabled
                       || StripAsciiWhitespace(text) != StripAsciiWhitespace(officer_presets_query);
  officer_presets_query          = std::move(text);
  officer_presets_filter_enabled = enabled;
  // While searching, the presets are checked twice a second, since the game can fill them in after the list shows.
  if (changed)
    FilterOfficerPresets(view, true, false);
  else if (enabled && !StripAsciiWhitespace(officer_presets_query).empty() && --officer_presets_recheck <= 0) {
    officer_presets_recheck = 30;
    FilterOfficerPresets(view, false, true);
  }
}

void ResetOfficerPresetSearch()
{
  officer_presets_view.Reset();
  officer_presets_search_box.Reset();
  officer_presets_query.clear();
  officer_presets_filter_enabled = true;
  officer_presets_search_shown   = false;
  officer_preset_texts.clear();
  officer_presets_shown.clear();
  officer_presets_recheck = 0;
}

// --- Stores ---

// A store search box's size, in the store screen's units.
constexpr float kStoreSearchWidth  = 320.0f;
constexpr float kStoreSearchHeight = 40.0f;

// The store whose cards were last regenerated, and the box added to it. Weak: the store owns the box.
il2cpp::GcHandle store_screen;
il2cpp::GcHandle store_search_box;
// The search the store's cards are filtered by; empty for none.
std::string store_query;
bool        store_filter_enabled = true;
// Whether the store was on screen last frame, so a new visit starts with an empty search.
bool store_on_screen = false;
// Card names by bundle id, built as cards are filtered. The language only changes with a restart.
std::unordered_map<int64_t, std::string> store_names;

ShopListScrollerViewController* StoreScreen()
{
  auto* store = store_screen.Get<ShopListScrollerViewController>();
  return store && unity::Alive(store->As<unity::Behaviour>()) ? store : nullptr;
}

unity::TMP_InputField* StoreSearchBox()
{
  auto* box = store_search_box.Get<unity::TMP_InputField>();
  return unity::Alive(box) ? box : nullptr;
}

// The card's name as the store shows it: the name text for the bundle's type, with the bundle id as its parameter.
const std::string& StoreCardName(Bundle* bundle)
{
  const int64_t id = bundle->BundleId();
  if (auto found = store_names.find(id); found != store_names.end())
    return found->second;
  std::string name;
  auto*       settings = BundleDataLocaleSettings::SharedSettings();
  if (auto* context = settings ? settings->GetNameContext(bundle->BundleType()) : nullptr)
    name = LocaleUtilities::Localize(context->Identifier(), context->Category(),
                                     reinterpret_cast<Il2CppObject*>(il2cpp::NewString(std::to_string(id))));
  if (name.empty()) {
    static bool warned = false;
    if (!std::exchange(warned, true))
      spdlog::warn("[StoreSearch] no name for offer {}; offers without one are not filtered", id);
  }
  return store_names.emplace(id, std::move(name)).first->second;
}

// Regenerates the cards from a copy of what the store put in its grid, without the cards that do not match. The
// store's own list is left whole.
void FilterStore(ShopListScrollerViewController* store)
{
  const auto query = StripAsciiWhitespace(store_query);
  if (query.empty() || !Config::Get().ui.store_search)
    return;
  auto*         list  = store->bundleScroller();
  auto*         shown = list ? list->data() : nullptr;
  const int32_t count = shown ? shown->Count() : 0;
  auto*         kept  = count > 0 ? shown->GetRange(0, count) : nullptr;
  if (!kept)
    return;
  std::vector<std::string> sample;
  for (int32_t index = count - 1; index >= 0; --index) {
    auto* item   = (*kept)[index];
    auto* card   = item ? item->As<BundleContext>() : nullptr;
    auto* bundle = card ? card->Bundle() : item ? item->As<Bundle>() : nullptr;
    // Anything that is not an offer, such as a web store card, stays, and so does an offer without a name to match.
    const std::string* name = bundle ? &StoreCardName(bundle) : nullptr;
    if (name && sample.size() < 3)
      sample.push_back(*name);
    if (name && !name->empty() && !SearchMatches(*name, query))
      kept->RemoveAt(index);
  }
  static bool logged = false;
  if (!std::exchange(logged, true))
    spdlog::info("[StoreSearch] kept {} of {} cards; names read include {}", kept->Count(), count,
                 SearchSample(sample));
  if (kept->Count() != count)
    list->ClearAndGenerateContents(store, kept);
}

// Puts the box above the card grid's top-right corner, where the store's title bar is, measured where the grid is
// drawn: the store's layout settles after the screen opens.
void PlaceStoreSearchBox(ShopListScrollerViewController* store, unity::TMP_InputField* box)
{
  auto* grid       = store->bundleScroller();
  auto* grid_rect  = grid && unity::Alive(grid->As<unity::Behaviour>()) ? SearchRectOf(grid) : nullptr;
  auto* store_rect = SearchRectOf(store);
  auto* box_rect   = SearchRectOf(box);
  if (!grid_rect || !store_rect || !box_rect)
    return;
  const auto grid_area  = grid_rect->rect();
  const auto store_area = store_rect->rect();
  const auto corner     = store_rect->InverseTransformPoint(
      grid_rect->TransformPoint({grid_area.x + grid_area.width, grid_area.y + grid_area.height, 0.0f}));
  // Anchored at the store's centre.
  box_rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {1.0f, 0.0f}, {kStoreSearchWidth, kStoreSearchHeight},
                  {corner.x - (store_area.x + store_area.width / 2.0f) - kArtifactSearchGap,
                   corner.y - (store_area.y + store_area.height / 2.0f) + kArtifactSearchGap / 2.0f});
}

bool InstallStoreSearch()
{ return InstallStoreSearchRegenerate(); }

// Adds the box to the store on screen, follows its text and the setting, and regenerates the cards on a change.
void StoreSearchFrame()
{
  auto*      store     = StoreScreen();
  const bool on_screen = store && CanvasController::OnScreen(store->As<unity::Behaviour>());
  const bool new_visit = on_screen && !std::exchange(store_on_screen, on_screen);
  store_on_screen      = on_screen;
  auto* box            = on_screen ? StoreSearchBox() : nullptr;
  if (!on_screen)
    return;
  const bool enabled = Config::Get().ui.store_search;
  // A store seen before still has the box it was given.
  if (!box) {
    auto* parent   = SearchRectOf(store);
    auto* existing = parent ? parent->Find("CommunityMod_SearchBox") : nullptr;
    auto* object   = existing ? existing->gameObject() : nullptr;
    if ((box = object ? object->GetComponent<unity::TMP_InputField>() : nullptr))
      store_search_box = il2cpp::GcHandle::Weak(box);
  }
  if (enabled && !box) {
    auto*       parent  = SearchRectOf(store);
    const char* failure = parent ? nullptr : "the store has no transform to add the search box to";
    box                 = parent ? CreateSearchBox(parent, failure) : nullptr;
    if (!box) {
      static bool warned = false;
      if (!std::exchange(warned, true))
        spdlog::warn("[StoreSearch] no search box: {}", failure);
      return;
    }
    store_search_box   = il2cpp::GcHandle::Weak(box);
    static bool logged = false;
    if (!std::exchange(logged, true))
      spdlog::info("[StoreSearch] added the search box to a store");
  }
  if (!box)
    return;
  if (new_visit)
    box->SetText("");
  if (auto* object = box->gameObject())
    object->SetActive(enabled);
  if (enabled)
    PlaceStoreSearchBox(store, box);
  auto       text = enabled ? box->text() : std::string();
  const bool changed =
      enabled != store_filter_enabled || StripAsciiWhitespace(text) != StripAsciiWhitespace(store_query);
  store_query          = std::move(text);
  store_filter_enabled = enabled;
  // The store regenerates its cards, which runs the filter.
  if (changed)
    store->RegenerateSortedBundles(true);
}

void ResetStoreSearch()
{
  store_screen.Reset();
  store_search_box.Reset();
  store_query.clear();
  store_filter_enabled = true;
  store_on_screen      = false;
  store_names.clear();
}

// --- Ship construction: Can build ---

// The checkbox on the ship construction list, and whether it is on, kept for the session. Weak: the list owns it.
il2cpp::GcHandle can_build_toggle;
bool             can_build_on = false;
// The ship_can_build_default_on setting the checkbox last followed; empty until it has.
std::optional<bool> can_build_default;
// The list the checkbox was added to; a list built again gets its own. Its items, which the checkbox filters.
il2cpp::GcHandle can_build_list;
il2cpp::GcHandle can_build_context;
// Building the checkbox failed on this list, so it is not tried again every frame.
bool can_build_failed = false;

unity::Toggle* CanBuildToggle()
{
  auto* toggle = can_build_toggle.Get<unity::Toggle>();
  return unity::Alive(toggle) ? toggle : nullptr;
}

// Whether a hull's blueprints are all there, so it can be built.
bool CanBuildHull(InventoryItem* item)
{
  const auto state = item->BlueprintStatus();
  return state == InventoryItem::BlueprintState::UnlockedBlueprints
         || state == InventoryItem::BlueprintState::UnlockedSchematics;
}

// Sorting builds the shown list from the unsorted list, so with the checkbox on, that list holds only the hulls that
// can be built while the game sorts, then gets every hull back.
void InventorySectionContext_Sort_Hook(auto original, InventorySectionContext* _this)
{
  auto* sorted =
      can_build_on && Config::Get().ui.ship_can_build && can_build_context.Get<InventorySectionContext>() == _this
          ? _this->UnsortedInventoryItemList()
          : nullptr;
  const int32_t count = sorted ? sorted->Count() : 0;
  auto*         all   = count > 0 ? sorted->GetRange(0, count) : nullptr;
  if (!all) {
    original(_this);
    return;
  }
  for (int32_t index = count - 1; index >= 0; --index)
    if (auto* item = (*sorted)[index]; !item || !CanBuildHull(item))
      sorted->RemoveAt(index);
  static bool logged = false;
  if (!std::exchange(logged, true))
    spdlog::info("[CanBuildFilter] showing {} of {} hulls", sorted->Count(), count);
  original(_this);
  sorted->Clear();
  for (auto* item : *all)
    sorted->Add(item);
}

// The ship construction list on screen, or null.
ShipConstructionInventoryListViewController* ShipConstructionList()
{
  for (auto* list : unity::Instances<InventoryListViewController>())
    if (auto* ships = list->As<ShipConstructionInventoryListViewController>();
        ships && CanvasController::OnScreen(ships))
      return ships;
  return nullptr;
}

// Puts a checkbox left of an inventory list's search box, at its height, measured where the box is drawn. Controls the
// game shows on the same row just left of the box, such as the Officers screen's total officer level, are skipped.
void PlaceListCheckbox(InventoryListViewController* list, unity::Toggle* toggle)
{
  auto* search      = list->inputField();
  auto* search_rect = unity::Alive(search) ? SearchRectOf(search) : nullptr;
  auto* parent      = search_rect ? search_rect->parent() : nullptr;
  auto* parent_rect = parent ? parent->As<unity::RectTransform>() : nullptr;
  auto* toggle_rect = SearchRectOf(toggle);
  if (!parent_rect || !toggle_rect)
    return;
  const auto search_area = search_rect->rect();
  const auto parent_area = parent_rect->rect();
  auto       search_left = parent_rect->InverseTransformPoint(
      search_rect->TransformPoint({search_area.x, search_area.y + search_area.height / 2.0f, 0.0f}));
  const float height = search_area.height;
  const float width  = kHideMaxBoxShare * height + kArtifactSearchGap + kHideMaxLabelWidth;
  // Each pass moves past one control that ends at or just right of where the checkbox would end.
  unity::Behaviour* const obstacles[] = {list->totalOfficerLevelWidget(), list->storeButton()};
  for (std::size_t pass = 0; pass < std::size(obstacles); ++pass)
    for (auto* obstacle : obstacles) {
      auto* rect = unity::Alive(obstacle) && unity::ActiveAndEnabled(obstacle) ? SearchRectOf(obstacle) : nullptr;
      if (!rect || rect == toggle_rect)
        continue;
      const auto area = rect->rect();
      const auto left =
          parent_rect->InverseTransformPoint(rect->TransformPoint({area.x, area.y + area.height / 2.0f, 0.0f}));
      const auto right = parent_rect->InverseTransformPoint(
          rect->TransformPoint({area.x + area.width, area.y + area.height / 2.0f, 0.0f}));
      const bool same_row = std::abs(left.y - search_left.y) < height / 2.0f;
      if (same_row && left.x < search_left.x && right.x > search_left.x - width - kArtifactSearchGap)
        search_left.x = left.x;
    }
  // Anchored at the parent's centre.
  toggle_rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {1.0f, 0.5f}, {width, height},
                     {search_left.x - (parent_area.x + parent_area.width / 2.0f) - kArtifactSearchGap,
                      search_left.y - (parent_area.y + parent_area.height / 2.0f)});
}

// Adds a checkbox beside an inventory list's search box, in its font, and places it. Null with `failure` set to what
// is missing when it cannot.
unity::Toggle* CreateListCheckbox(InventoryListViewController* list, std::string_view name, std::string_view label,
                                  bool on, const char*& failure)
{
  auto* search      = list->inputField();
  auto* search_rect = unity::Alive(search) ? SearchRectOf(search) : nullptr;
  auto* parent      = search_rect ? search_rect->parent() : nullptr;
  auto* parent_rect = parent ? parent->As<unity::RectTransform>() : nullptr;
  if (!parent_rect) {
    failure = "the list has no search box to place the checkbox by";
    return nullptr;
  }
  auto* font_source = SearchFontSource(search_rect);
  if (!font_source) {
    failure = "no text nearby to take a font from";
    return nullptr;
  }
  auto* toggle =
      CreateModCheckbox(parent_rect, name, label, font_source->font(), search_rect->rect().height, on, failure);
  if (toggle)
    PlaceListCheckbox(list, toggle);
  return toggle;
}

// Adds the checkbox beside the list's search box. Null when built, otherwise what is missing.
const char* CreateCanBuildToggle(InventoryListViewController* list)
{
  const char* failure = nullptr;
  auto*       toggle = CreateListCheckbox(list, "CommunityMod_CanBuild", Translate("Can build"), can_build_on, failure);
  if (!toggle)
    return failure;
  can_build_toggle = il2cpp::GcHandle::Weak(toggle);
  spdlog::info("[CanBuildFilter] added the Can build checkbox to ship construction");
  return nullptr;
}

bool InstallCanBuildFilter()
{
  il2cpp::HookSet hooks("CanBuildFilter");
  IL2CPP_STAGE(hooks, InventorySectionContext::Class::Method("Sort", 0), InventorySectionContext_Sort_Hook);
  return hooks.Commit();
}

// Adds the checkbox to the ship construction list on screen and sorts the list again when it changes.
void CanBuildFilterFrame()
{
  auto* list = ShipConstructionList();
  if (!list)
    return;
  if (can_build_list.Get<ShipConstructionInventoryListViewController>() != list) {
    can_build_list   = il2cpp::GcHandle::Weak(list);
    can_build_failed = false;
  }
  auto*      context     = list->CanvasContext();
  const bool new_context = context != can_build_context.Get<InventorySectionContext>();
  if (new_context)
    can_build_context = il2cpp::GcHandle::Weak(context);
  const bool enabled = Config::Get().ui.ship_can_build;
  auto*      toggle  = CanBuildToggle();
  if (enabled && !toggle && !std::exchange(can_build_failed, true)) {
    if (const char* failure = CreateCanBuildToggle(list)) {
      static bool warned = false;
      if (!std::exchange(warned, true))
        spdlog::warn("[CanBuildFilter] no Can build checkbox: {}", failure);
      return;
    }
    toggle = CanBuildToggle();
  }
  if (!toggle)
    return;
  if (auto* object = toggle->gameObject())
    object->SetActive(enabled);
  if (enabled)
    PlaceListCheckbox(list, toggle);
  FollowCheckboxDefault(toggle, can_build_default, Config::Get().ui.ship_can_build_default_on);
  // Off with the setting, so the list shows every hull; the checkbox keeps its state for when it comes back.
  const bool on      = enabled && toggle->isOn();
  // The game sorted a new context before the filter knew it, so a ticked checkbox has yet to apply.
  const bool changed = on != (can_build_on && enabled) || (on && new_context);
  if (enabled)
    can_build_on = toggle->isOn();
  if (changed && context) {
    spdlog::debug("[CanBuildFilter] {} the hulls that cannot be built", on ? "hiding" : "showing");
    context->Sort();
  }
}

void ResetCanBuildFilter()
{
  can_build_toggle.Reset();
  can_build_list.Reset();
  can_build_context.Reset();
  can_build_on     = false;
  can_build_default.reset();
  can_build_failed = false;
}

// --- Officers: Hide max ---

// The checkbox on the Officers screen, and whether it is on, kept for the session. Weak: the list owns it.
il2cpp::GcHandle officer_hide_max_toggle;
bool             officer_hide_max_on = false;
// The officer_hide_max_default_on setting the checkbox last followed; empty until it has.
std::optional<bool> officer_hide_max_default;
// The list the checkbox was added to; a list built again gets its own. Its items, which the checkbox filters.
il2cpp::GcHandle officer_hide_max_list;
il2cpp::GcHandle officer_hide_max_context;
// Building the checkbox failed on this list, so it is not tried again every frame.
bool officer_hide_max_failed = false;

unity::Toggle* OfficerHideMaxToggle()
{
  auto* toggle = officer_hide_max_toggle.Get<unity::Toggle>();
  return unity::Alive(toggle) ? toggle : nullptr;
}

// Whether an item is an officer at its highest rank and level.
bool OfficerIsMaxed(InventoryItem* item)
{
  auto* officer = item->Officer();
  return officer && officer->IsMaxed();
}

// Sorting builds the shown list from the unsorted list, so with the checkbox on, that list holds only the officers
// below max while the game sorts, then gets every officer back.
void OfficerInventorySectionContext_Sort_Hook(auto original, OfficerInventorySectionContext* _this)
{
  auto*         unsorted = officer_hide_max_on && Config::Get().ui.officer_hide_max
                                   && officer_hide_max_context.Get<OfficerInventorySectionContext>() == _this
                               ? _this->UnsortedInventoryItemList()
                               : nullptr;
  const int32_t count    = unsorted ? unsorted->Count() : 0;
  auto*         all      = count > 0 ? unsorted->GetRange(0, count) : nullptr;
  if (!all) {
    original(_this);
    return;
  }
  for (int32_t index = count - 1; index >= 0; --index)
    if (auto* item = (*unsorted)[index]; item && OfficerIsMaxed(item))
      unsorted->RemoveAt(index);
  static bool logged = false;
  if (!std::exchange(logged, true))
    spdlog::info("[OfficerHideMax] showing {} of {} officers", unsorted->Count(), count);
  original(_this);
  unsorted->Clear();
  for (auto* item : *all)
    unsorted->Add(item);
}

// The Officers screen's list on screen, or null.
OfficerRosterViewController* OfficerRoster()
{
  for (auto* list : unity::Instances<InventoryListViewController>())
    if (auto* roster = list->As<OfficerRosterViewController>(); roster && CanvasController::OnScreen(roster))
      return roster;
  return nullptr;
}

// Adds the checkbox beside the roster's search box. Null when built, otherwise what is missing.
const char* CreateOfficerHideMaxToggle(OfficerRosterViewController* roster)
{
  const char* failure = nullptr;
  auto*       toggle =
      CreateListCheckbox(roster, "CommunityMod_HideMaxOfficers", Translate("Hide max"), officer_hide_max_on, failure);
  if (!toggle)
    return failure;
  officer_hide_max_toggle = il2cpp::GcHandle::Weak(toggle);
  spdlog::info("[OfficerHideMax] added the Hide max checkbox to the Officers screen");
  return nullptr;
}

bool InstallOfficerHideMax()
{
  il2cpp::HookSet hooks("OfficerHideMax");
  IL2CPP_STAGE(hooks, OfficerInventorySectionContext::Class::Method("Sort", 0),
               OfficerInventorySectionContext_Sort_Hook);
  return hooks.Commit();
}

// Adds the checkbox to the Officers screen and sorts the list again when it changes.
void OfficerHideMaxFrame()
{
  auto* roster = OfficerRoster();
  if (!roster)
    return;
  if (officer_hide_max_list.Get<OfficerRosterViewController>() != roster) {
    officer_hide_max_list   = il2cpp::GcHandle::Weak(roster);
    officer_hide_max_failed = false;
  }
  auto* section = roster->CanvasContext();
  auto* context = section ? section->As<OfficerInventorySectionContext>() : nullptr;
  const bool new_context = context != officer_hide_max_context.Get<OfficerInventorySectionContext>();
  if (new_context)
    officer_hide_max_context = il2cpp::GcHandle::Weak(context);
  const bool enabled = Config::Get().ui.officer_hide_max;
  auto*      toggle  = OfficerHideMaxToggle();
  if (enabled && !toggle && !std::exchange(officer_hide_max_failed, true)) {
    if (const char* failure = CreateOfficerHideMaxToggle(roster)) {
      static bool warned = false;
      if (!std::exchange(warned, true))
        spdlog::warn("[OfficerHideMax] no Hide max checkbox: {}", failure);
      return;
    }
    toggle = OfficerHideMaxToggle();
  }
  if (!toggle)
    return;
  if (auto* object = toggle->gameObject())
    object->SetActive(enabled);
  if (enabled)
    PlaceListCheckbox(roster, toggle);
  FollowCheckboxDefault(toggle, officer_hide_max_default, Config::Get().ui.officer_hide_max_default_on);
  // Off with the setting, so the list shows every officer; the checkbox keeps its state for when it comes back.
  const bool on      = enabled && toggle->isOn();
  // The game sorted a new context before the filter knew it, so a ticked checkbox has yet to apply.
  const bool changed = on != (officer_hide_max_on && enabled) || (on && new_context);
  if (enabled)
    officer_hide_max_on = toggle->isOn();
  if (changed && context) {
    spdlog::debug("[OfficerHideMax] {} the maxed officers", on ? "hiding" : "showing");
    context->Sort();
  }
}

void ResetOfficerHideMax()
{
  officer_hide_max_toggle.Reset();
  officer_hide_max_list.Reset();
  officer_hide_max_context.Reset();
  officer_hide_max_on     = false;
  officer_hide_max_default.reset();
  officer_hide_max_failed = false;
}

// --- Forbidden and Chaos Tech ---

// The Forbidden Tech screen and the box added beside its sort dropdown. Weak: the screen owns the box.
il2cpp::GcHandle tech_screen;
il2cpp::GcHandle tech_search_box;
// The search the tech grid is filtered by; empty for none.
std::string tech_query;
bool        tech_filter_enabled = true;
bool        tech_search_shown   = false;
// Tech names by item, built as the grid is filtered. The language only changes with a restart.
std::unordered_map<int64_t, std::string> tech_names;
// The context whose sorted list the search last trimmed. Weak: the screen owns it.
il2cpp::GcHandle tech_trimmed_context;

ForbiddenTechManagementViewController* TechScreen()
{
  auto* screen = tech_screen.Get<ForbiddenTechManagementViewController>();
  return unity::Alive(screen) ? screen : nullptr;
}

unity::TMP_InputField* TechSearchBox()
{
  auto* box = tech_search_box.Get<unity::TMP_InputField>();
  return unity::Alive(box) ? box : nullptr;
}

// The tech's name as its tile shows it: the screen's name text with the tech's loca id, or else the inventory's.
const std::string& TechName(ForbiddenTechManagementViewController* screen, InventoryItem* item)
{
  const int64_t id = item->GetLocaId();
  if (auto found = tech_names.find(id); found != tech_names.end())
    return found->second;
  std::string name;
  auto*       locale  = screen ? screen->localeSettings() : nullptr;
  auto*       context = locale ? locale->forbiddenTechNameContext() : nullptr;
  if (const auto identifier = context ? context->Identifier() : std::string(); id > 0 && identifier.contains("{0}")) {
    name = LocaleUtilities::Localize(identifier, context->Category(), il2cpp::Box(id));
    // An unknown identifier localizes to itself.
    auto key = identifier;
    key.replace(key.find("{0}"), 3, std::to_string(id));
    if (name == key)
      name.clear();
  }
  if (name.empty()) {
    auto* settings = InventoryItemLocaleSettings::SharedSettings();
    if (auto* fallback = settings ? settings->GetNameContext(item, false) : nullptr)
      name = il2cpp::ToUtf8(Localizer::Localise(fallback));
  }
  return tech_names.emplace(id, std::move(name)).first->second;
}

// Trims the techs the dropdown kept to those that match, in sorted order. The grid, the selection and the details
// panel all index this list, so they stay in step.
void FilterTech(il2cpp::List<InventoryItem*>* sorted, std::string_view query)
{
  auto*                       screen = TechScreen();
  std::vector<InventoryItem*> matches;
  std::vector<std::string>    sample;
  const int32_t               count = sorted->Count();
  for (auto* tech : *sorted) {
    const std::string* name = tech ? &TechName(screen, tech) : nullptr;
    if (name && sample.size() < 3)
      sample.push_back(*name);
    // A tech without a name is kept, rather than hidden by a lookup that failed.
    if (tech && (name->empty() || SearchMatches(*name, query)))
      matches.push_back(tech);
  }
  static bool logged = false;
  if (!std::exchange(logged, true))
    spdlog::info("[TechSearch] kept {} of {} techs; names read include {}", matches.size(), count,
                 SearchSample(sample));
  if (std::cmp_equal(matches.size(), count))
    return;
  // Every tech stays in the raw list, which keeps them alive while the sorted copy is rebuilt.
  sorted->Clear();
  for (auto* tech : matches)
    sorted->Add(tech);
}

void ForbiddenTechManagementContext_Sort_Hook(auto original, ForbiddenTechManagementContext* _this)
{
  const auto data = _this->forbiddenTechList();
  // Lists the game hands over directly cannot be trimmed without losing techs.
  const bool separate = data.rawList && data.sortedList && data.rawList != data.sortedList;
  // A shorter or cleared search needs back the techs a longer one removed.
  if (separate && tech_trimmed_context.Get<ForbiddenTechManagementContext>() == _this) {
    data.sortedList->Clear();
    for (auto* tech : *data.rawList)
      data.sortedList->Add(tech);
    tech_trimmed_context.Reset();
  }
  original(_this);

  const auto query = StripAsciiWhitespace(tech_query);
  if (query.empty() || !Config::Get().ui.tech_search || !TechScreen())
    return;
  if (!separate) {
    static bool warned = false;
    if (!std::exchange(warned, true))
      spdlog::warn("[TechSearch] the screen shows its tech list directly; not filtering it");
    return;
  }
  // Sort picked the selection by index into the whole list; keep the same tech selected when it still shows.
  const int32_t  current  = _this->forbiddenTechList().currentIndex;
  InventoryItem* selected = current >= 0 && current < data.sortedList->Count() ? (*data.sortedList)[current] : nullptr;
  FilterTech(data.sortedList, query);
  tech_trimmed_context = il2cpp::GcHandle::Weak(_this);
  int32_t index        = 0;
  for (auto* tech : *data.sortedList) {
    if (tech == selected)
      break;
    ++index;
  }
  if (data.sortedList->Count() > 0)
    _this->SetCurrentIndex(index < data.sortedList->Count() ? index : 0);
}

// Puts the box left of the sort dropdown's button, at its height. The sort widget itself is far wider than the button.
void PlaceTechSearchBox(ForbiddenTechManagementViewController* screen, unity::TMP_InputField* box)
{
  auto* sort      = screen->sortWidget();
  auto* sort_rect = unity::Alive(sort) ? SearchRectOf(sort) : nullptr;
  auto* box_rect  = SearchRectOf(box);
  if (!sort_rect || !box_rect)
    return;
  auto*      dropdown      = sort->dropdown();
  auto*      dropdown_rect = unity::Alive(dropdown) ? SearchRectOf(dropdown) : nullptr;
  auto*      button_rect   = dropdown_rect ? dropdown_rect : sort_rect;
  const auto button_area   = button_rect->rect();
  const auto sort_area     = sort_rect->rect();
  const auto button_left   = sort_rect->InverseTransformPoint(
      button_rect->TransformPoint({button_area.x, button_area.y + button_area.height / 2.0f, 0.0f}));
  const float height = button_area.height;
  // Anchored at the sort widget's centre.
  box_rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {1.0f, 0.5f}, {kSearchBoxHeights * height, height},
                  {button_left.x - (sort_area.x + sort_area.width / 2.0f) - kArtifactSearchGap,
                   button_left.y - (sort_area.y + sort_area.height / 2.0f)});
}

void ShowTechSearchBox(bool show)
{
  tech_search_shown = show;
  auto* box         = TechSearchBox();
  if (auto* object = box ? box->gameObject() : nullptr)
    object->SetActive(show);
}

void ForbiddenTechManagementViewController_OnDidBindCanvasContext_Hook(auto                                   original,
                                                                       ForbiddenTechManagementViewController* _this)
{
  original(_this);
  tech_screen = il2cpp::GcHandle::Weak(_this);
  if (!Config::Get().ui.tech_search) {
    ShowTechSearchBox(false);
    return;
  }
  // Each visit starts with every tech.
  if (auto* box = TechSearchBox()) {
    box->SetText("");
    ShowTechSearchBox(true);
    return;
  }
  auto*       sort      = _this->sortWidget();
  auto*       sort_rect = unity::Alive(sort) ? SearchRectOf(sort) : nullptr;
  const char* failure   = sort_rect ? nullptr : "the screen has no sort dropdown to place the search box by";
  auto*       box       = sort_rect ? CreateSearchBox(sort_rect, failure) : nullptr;
  if (!box) {
    static bool warned = false;
    if (!std::exchange(warned, true))
      spdlog::warn("[TechSearch] no search box: {}", failure);
    return;
  }
  tech_search_box   = il2cpp::GcHandle::Weak(box);
  tech_search_shown = true;
  PlaceTechSearchBox(_this, box);
  spdlog::info("[TechSearch] added the search box to the Forbidden Tech screen");
}

bool InstallTechSearch()
{
  using Screen = ForbiddenTechManagementViewController::Class;
  il2cpp::HookSet hooks("TechSearch");
  IL2CPP_STAGE(hooks, ForbiddenTechManagementContext::Class::Method("Sort", 0),
               ForbiddenTechManagementContext_Sort_Hook);
  IL2CPP_STAGE(hooks, Screen::Method("OnDidBindCanvasContext", 0),
               ForbiddenTechManagementViewController_OnDidBindCanvasContext_Hook);
  return hooks.Commit();
}

// Follows the box's text, and the setting, while the screen is on screen.
void TechSearchFrame()
{
  auto* screen = TechScreen();
  auto* box    = screen ? TechSearchBox() : nullptr;
  if (!box || !CanvasController::OnScreen(screen))
    return;
  const bool enabled = Config::Get().ui.tech_search;
  if (enabled != tech_search_shown)
    ShowTechSearchBox(enabled);
  if (enabled)
    PlaceTechSearchBox(screen, box);
  auto       text    = enabled ? box->text() : std::string();
  const bool changed = enabled != tech_filter_enabled || StripAsciiWhitespace(text) != StripAsciiWhitespace(tech_query);
  tech_query         = std::move(text);
  tech_filter_enabled = enabled;
  // The screen sorts and fills the grid again, which runs the filter.
  if (changed)
    screen->SortAndRegenerateList();
}

void ResetTechSearch()
{
  tech_screen.Reset();
  tech_search_box.Reset();
  tech_trimmed_context.Reset();
  tech_query.clear();
  tech_filter_enabled = true;
  tech_search_shown   = false;
  tech_names.clear();
}
} // namespace

void StoreSearchRegenerated(ShopListScrollerViewController* store)
{
  // A screen can hold more than one store list. The box stays with the store it is on while that store is on screen,
  // and moves only when that store has gone; every list is still filtered.
  auto* current = StoreScreen();
  if (store != current && (!current || !CanvasController::OnScreen(current->As<unity::Behaviour>()))) {
    // The old store keeps its box, hidden, for when it comes back.
    if (auto* old_box = StoreSearchBox())
      if (auto* object = old_box->gameObject())
        object->SetActive(false);
    store_screen = il2cpp::GcHandle::Weak(store);
    store_search_box.Reset();
    store_on_screen = false;
  }
  FilterStore(store);
}

// Focuses the search box the mod added to whichever screen is showing.
bool FocusModSearchBox()
{
  const auto focus = [](il2cpp::Object* screen, unity::TMP_InputField* box) {
    if (!box || !unity::ActiveAndEnabled(box) || !CanvasController::OnScreen(screen->As<unity::Behaviour>()))
      return false;
    ActivateModSearchBox(box);
    return true;
  };
  if (auto* gallery = ArtifactGallery(); gallery && focus(gallery, ArtifactSearchBox()))
    return true;
  if (auto* view = BattleLogView(); view && focus(view, BattleLogSearchBox()))
    return true;
  if (auto* view = OfficerPresetsView(); view && focus(view, OfficerPresetsSearchBox()))
    return true;
  if (auto* panel = ExocompPanel(); panel && focus(panel, ExocompSearchBox()))
    return true;
  if (auto* store = StoreScreen(); store && focus(store, StoreSearchBox()))
    return true;
  if (auto* tech = TechScreen(); tech && focus(tech, TechSearchBox()))
    return true;
  return FocusModSettingsSearch();
}

const Feature kArtifactSearch{"ArtifactSearch", &Config::Patches::artifactsearchhooks, InstallArtifactSearch,
                              ArtifactSearchFrame, ResetArtifactSearch};
const Feature kBattleLogSearch{"BattleLogSearch", &Config::Patches::battlelogsearchhooks, InstallBattleLogSearch,
                               BattleLogSearchFrame, ResetBattleLogSearch};
const Feature kOfficerPresetSearch{"OfficerPresetSearch", &Config::Patches::officerpresetsearchhooks,
                                   InstallOfficerPresetSearch, OfficerPresetSearchFrame, ResetOfficerPresetSearch};
const Feature kExocompSearch{"ExocompSearch", &Config::Patches::exocompsearchhooks, InstallExocompSearch,
                             ExocompSearchFrame, ResetExocompSearch};
const Feature kCanBuildFilter{"CanBuildFilter", &Config::Patches::canbuildfilterhooks, InstallCanBuildFilter,
                              CanBuildFilterFrame, ResetCanBuildFilter};
const Feature kOfficerHideMax{"OfficerHideMax", &Config::Patches::officerhidemaxhooks, InstallOfficerHideMax,
                              OfficerHideMaxFrame, ResetOfficerHideMax};
const Feature kTechSearch{"TechSearch", &Config::Patches::techsearchhooks, InstallTechSearch, TechSearchFrame,
                          ResetTechSearch};
const Feature kStoreSearch{"StoreSearch", &Config::Patches::storesearchhooks, InstallStoreSearch, StoreSearchFrame,
                           ResetStoreSearch};
