// The Pinned ships editor of the Mod Settings pages, opened by features/settings.cc for [ui] pinned_ships. A box with
// a list of the player's unpinned ships that match what is typed, then the pinned ships in pin order, each with
// buttons that move it or unpin it. Both lists scroll. Every change is saved at once by dock.cc, which keeps the pins.
#include "features/settings_pinned_ships.h"

#include "features/features.h"
#include "features/pinned_ship_order.h"
#include "features/settings_dialog.h"
#include "features/settings_text_entry.h"

#include "embedded_arrow_image.h"
#include "embedded_trash_image.h"
#include "translations.h"

#include "game/scan.h"

#include <unity/input.h>
#include <unity/ui.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
// The popup's buttons. All but Close are followed by the number of their slot.
constexpr std::string_view kPinEditorClose = "Close", kPinEditorPick = "Pick", kPinEditorUp = "Up",
                           kPinEditorDown = "Down", kPinEditorUnpin = "Unpin";

// The rows each list shows at once, or fewer on a short screen, and the slots it draws them with: one more for the
// rows cut off at its edges, and one for the frame a fast scroll is ahead.
constexpr size_t kPinEditorMatches = 5, kPinEditorRows = 6;
constexpr size_t kPinEditorMatchSlots = kPinEditorMatches + 2, kPinEditorRowSlots = kPinEditorRows + 2;
constexpr float  kPinEditorMatchHeight = 44.0f, kPinEditorRowHeight = 52.0f, kPinEditorGap = 6.0f;
constexpr float  kPinEditorInputHeight = 64.0f, kPinEditorTop = 10.0f;
// A row, the ship Enter picks, and what a row says after the name.
constexpr unity::Color kPinEditorRowColor{0.04f, 0.08f, 0.11f, 1.0f},
    kPinEditorHighlightColor{0.09f, 0.31f, 0.42f, 1.0f}, kPinEditorDetailColor{0.58f, 0.69f, 0.75f, 1.0f};
// The tech icons after a ship's name, and the gap before each.
constexpr float kPinEditorTechSize = 34.0f, kPinEditorTechGap = 8.0f;
// The rows leave room for the scroll bar at their right.
constexpr float kPinEditorBarWidth = 12.0f, kPinEditorListWidth = kModDialogWidth - 20.0f;

// A scrolling list. Its content is as high as all rows, but only the slots around the shown part exist: they move to
// the rows that come into view, so a long list costs no more than a short one.
struct PinEditorList {
  size_t           visible;
  float            row_height;
  il2cpp::GcHandle box, content, scroll;
  size_t           count = 0, first = 0;
  // How far the list was scrolled when its slots were last placed.
  float offset = 0.0f;

  float Pitch() const
  { return row_height + kPinEditorGap; }
  // The height of `rows` rows, without the gap after the last.
  float Height(size_t rows) const
  { return rows ? static_cast<float>(rows) * Pitch() - kPinEditorGap : 0.0f; }
  float ViewHeight() const
  { return Height(std::min(count, visible)); }
  // The row a slot draws. A row keeps its slot while it is in view, so a click cannot land on another one.
  size_t RowOf(size_t slot, size_t slots) const
  { return first + (slot + slots - first % slots) % slots; }
};

// Each part is a component: the box's Image, its texts, the icons of its Forbidden and Chaos Tech, and the buttons that
// move a pin with their icons, which only the rows of pinned ships have.
struct PinEditorRow {
  il2cpp::GcHandle                box, name, detail;
  std::array<il2cpp::GcHandle, 2> tech;
  il2cpp::GcHandle                up, down, up_icon, down_icon;
};

struct PinnedShipsEditor {
  bool                                       open = false;
  std::vector<pinned_ship_order::ShipChoice> owned;
  std::vector<pinned_ship_order::ShipChoice> matches;
  std::vector<PinnedShipEntry>               pins;
  // The text the matches are for, and the match Enter picks.
  std::string query;
  size_t      highlight = 0;
  bool        focused   = false;
  // Where the pointer last was.
  unity::Vector2 pointer;
  // The height the lists were last fitted to.
  float max_height = 0.0f;
  // Why the last change could not be made.
  std::string                                    problem;
  il2cpp::GcHandle                               input, status, heading;
  PinEditorList                                  match_list{kPinEditorMatches, kPinEditorMatchHeight};
  PinEditorList                                  pin_list{kPinEditorRows, kPinEditorRowHeight};
  std::array<PinEditorRow, kPinEditorMatchSlots> picks;
  std::array<PinEditorRow, kPinEditorRowSlots>   rows;
};
PinnedShipsEditor pin_editor;

bool PinEditorAlive()
{ return pin_editor.open && unity::Alive(pin_editor.input.Get()) && unity::Alive(pin_editor.pin_list.box.Get()); }

std::string PinEditorShipDetail(int64_t level, int32_t tier)
{
  return Translate("Level {{level}}, Tier {{tier}}",
                   {{"level", std::to_string(level)}, {"tier", std::to_string(tier)}});
}

// The name of a pin and what its row says after it.
std::pair<std::string, std::string> PinEditorEntryTexts(const PinnedShipEntry& entry)
{
  if (entry.id <= 0)
    return {entry.name, std::string(Translate("Pinned by name"))};
  // Until the game has loaded the ships, a pin is not known to be gone.
  if (entry.name.empty())
    return {Translate("Ship {{id}}", {{"id", std::to_string(entry.id)}}),
            std::string(Translate(pin_editor.owned.empty() ? "Loading" : "Not owned"))};
  return {entry.name, PinEditorShipDetail(entry.level, entry.tier)};
}

// The ID pins lead the list; their count is how far one can move.
size_t PinEditorIdPins()
{
  return std::ranges::count_if(pin_editor.pins, [](const PinnedShipEntry& entry) { return entry.id > 0; });
}

void ShowPinEditorPart(il2cpp::GcHandle& part, bool shown)
{
  if (auto* component = part.Get<unity::Component>(); unity::Alive(component))
    component->gameObject()->SetActive(shown);
}

void PlacePinEditorPart(il2cpp::GcHandle& part, float x, float top, float height)
{
  if (auto* component = part.Get<unity::Component>(); unity::Alive(component))
    component->gameObject()->GetComponent<unity::RectTransform>()->SetAnchoredPosition({x, -(top + height * 0.5f)});
}

// The button greys itself out, but not the icon on it.
void EnablePinEditorButton(il2cpp::GcHandle& button, il2cpp::GcHandle& icon, bool enabled)
{
  if (auto* widget = button.Get<GenericButtonWidget>(); unity::Alive(widget))
    widget->OverrideInteractable(enabled);
  if (auto* image = icon.Get<unity::Image>(); unity::Alive(image))
    image->SetColor({1.0f, 1.0f, 1.0f, enabled ? 1.0f : 0.3f});
}

// --- Scrolling ---

// Scrolls to `offset`, or as near as the list allows.
void ScrollPinEditorList(PinEditorList& list, float offset)
{
  list.offset = std::clamp(offset, 0.0f, list.Height(list.count) - list.ViewHeight());
  list.first  = static_cast<size_t>(list.offset / list.Pitch());
  list.scroll.Get<unity::ScrollRect>()->StopMovement();
  list.content.Get<unity::RectTransform>()->SetAnchoredPosition({0.0f, list.offset});
}

// Scrolls no further than it takes to show all of `row`.
void ShowPinEditorListRow(PinEditorList& list, size_t row)
{
  const float top = static_cast<float>(row) * list.Pitch();
  ScrollPinEditorList(list, std::clamp(list.offset, top + list.row_height - list.ViewHeight(), top));
}

// Reads how far the player scrolled; whether that changed.
bool FollowPinEditorList(PinEditorList& list)
{
  const float offset = std::max(list.content.Get<unity::RectTransform>()->anchoredPosition().y, 0.0f);
  if (std::abs(offset - list.offset) < 0.5f)
    return false;
  list.offset = offset;
  list.first  = static_cast<size_t>(offset / list.Pitch());
  return true;
}

// Gives the list `count` rows and puts it `top` below the top of the body. Returns where what follows it starts.
float PlacePinEditorList(PinEditorList& list, size_t count, float top)
{
  list.count = count;
  ShowPinEditorPart(list.box, count > 0);
  const float view = list.ViewHeight();
  list.box.Get<unity::RectTransform>()->SetSizeDelta({kModDialogWidth, view});
  list.content.Get<unity::RectTransform>()->SetSizeDelta({kPinEditorListWidth, list.Height(count)});
  PlacePinEditorPart(list.box, 0.0f, top, view);
  ScrollPinEditorList(list, list.offset);
  return count ? top + view + kPinEditorGap : top;
}

// --- What the popup shows ---

// Reads the pins and the matches for the typed text again.
void ReloadPinEditor()
{
  auto& editor = pin_editor;
  if (editor.owned.empty())
    editor.owned = OwnedShipsForPinning();
  editor.pins      = PinnedShipEntries(editor.owned);
  editor.matches   = pinned_ship_order::FilterShips(editor.owned, ShipsTakenByPins(), editor.query);
  editor.highlight = std::min(editor.highlight, editor.matches.empty() ? 0 : editor.matches.size() - 1);
}

// The line above the matches, and whether it is about something the player has to mind.
std::pair<std::string, bool> PinEditorStatus()
{
  const auto& editor = pin_editor;
  if (!editor.problem.empty())
    return {editor.problem, true};
  if (editor.owned.empty())
    return {std::string(Translate("Your ships are not loaded yet. Open the ship dock once, then reopen this.")), true};
  if (editor.matches.empty())
    return {std::string(Translate(editor.query.empty() ? "Every ship is pinned." : "No unpinned ship matches.")),
            false};
  return {std::string(Translate("Click a ship, or press Enter, to add it to your pinned ships.")), false};
}

// Shows the tech fitted to ship `id`, as the dock does, right after the row's name.
void FillPinEditorTech(PinEditorRow& row, int64_t id)
{
  auto*       name  = row.name.Get<unity::TMP_Text>();
  auto*       rect  = name->gameObject()->GetComponent<unity::RectTransform>();
  const float width = rect->sizeDelta().x;
  float       left  = rect->anchoredPosition().x - width * 0.5f + std::min(name->preferredWidth(), width);
  const auto  art   = ShipTechArt(id);
  for (size_t i = 0; i < art.size(); ++i) {
    auto* icon = row.tech[i].Get<ImageSelector>();
    if (!unity::Alive(icon))
      continue;
    const bool shown = art[i] > 0 && icon->SetArt(art[i]);
    ShowPinEditorPart(row.tech[i], shown);
    if (!shown)
      continue;
    left += kPinEditorTechGap;
    icon->gameObject()->GetComponent<unity::RectTransform>()->SetAnchoredPosition(
        {left + kPinEditorTechSize * 0.5f, 0.0f});
    left += kPinEditorTechSize;
  }
}

void FillPinEditorMatches()
{
  auto& editor = pin_editor;
  auto& list   = editor.match_list;
  for (size_t slot = 0; slot < editor.picks.size(); ++slot) {
    auto&        row   = editor.picks[slot];
    const size_t index = list.RowOf(slot, editor.picks.size());
    const bool   used  = index < editor.matches.size();
    ShowPinEditorPart(row.box, used);
    if (!used)
      continue;
    const auto& ship = editor.matches[index];
    row.name.Get<unity::TMP_Text>()->SetText(ship.name);
    row.detail.Get<unity::TMP_Text>()->SetText(PinEditorShipDetail(ship.level, ship.tier));
    FillPinEditorTech(row, ship.id);
    row.box.Get<unity::Image>()->SetColor(index == editor.highlight ? kPinEditorHighlightColor : kPinEditorRowColor);
    PlacePinEditorPart(row.box, 0.0f, static_cast<float>(index) * list.Pitch(), list.row_height);
  }
}

void FillPinEditorPins()
{
  auto&      editor = pin_editor;
  auto&      list   = editor.pin_list;
  const auto ids    = PinEditorIdPins();
  for (size_t slot = 0; slot < editor.rows.size(); ++slot) {
    auto&        row   = editor.rows[slot];
    const size_t index = list.RowOf(slot, editor.rows.size());
    const bool   used  = index < editor.pins.size();
    ShowPinEditorPart(row.box, used);
    if (!used)
      continue;
    const auto& entry         = editor.pins[index];
    const auto [name, detail] = PinEditorEntryTexts(entry);
    row.name.Get<unity::TMP_Text>()->SetText(std::format("{}.  {}", index + 1, name));
    row.detail.Get<unity::TMP_Text>()->SetText(detail);
    FillPinEditorTech(row, entry.id);
    const bool by_id = entry.id > 0;
    ShowPinEditorPart(row.up, by_id);
    ShowPinEditorPart(row.down, by_id);
    EnablePinEditorButton(row.up, row.up_icon, by_id && index > 0);
    EnablePinEditorButton(row.down, row.down_icon, by_id && index + 1 < ids);
    PlacePinEditorPart(row.box, 0.0f, static_cast<float>(index) * list.Pitch(), list.row_height);
  }
}

// Takes rows from the longer list until both fit in `room`, with one left in each.
void FitPinEditorLists(float room)
{
  auto& matches   = pin_editor.match_list;
  auto& pins      = pin_editor.pin_list;
  matches.visible = std::min(pin_editor.matches.size(), kPinEditorMatches);
  pins.visible    = std::min(pin_editor.pins.size(), kPinEditorRows);
  while (matches.Height(matches.visible) + pins.Height(pins.visible) > room
         && std::max(matches.visible, pins.visible) > 1)
    --(matches.visible > pins.visible ? matches : pins).visible;
}

// Box, status line, matches, heading, then the pinned ships. The box fits what there is.
void RefreshPinEditor()
{
  auto& editor                 = pin_editor;
  const auto [status, warning] = PinEditorStatus();
  auto* line                   = editor.status.Get<unity::TMP_Text>();
  line->SetText(status);
  line->SetColor(warning ? kDialogWarningColor : kDialogTextColor);
  float top = FitDialogText(line, kPinEditorTop + kPinEditorInputHeight + kPinEditorGap * 2.0f, 28.0f) + kPinEditorGap;

  auto* heading = editor.heading.Get<unity::TMP_Text>();
  heading->SetText(editor.pins.empty()
                       ? std::string(Translate("No pinned ships."))
                       : Translate("{{count}} pinned, in dock order", {{"count", std::to_string(editor.pins.size())}}));
  // Only its height: it is placed once the matches are.
  const float heading_height = FitDialogText(heading, 0.0f, 28.0f);

  editor.max_height = ModDialogMaxHeight();
  FitPinEditorLists(editor.max_height - top - heading_height - kPinEditorGap * 6.0f);
  top = PlacePinEditorList(editor.match_list, editor.matches.size(), top) + kPinEditorGap * 2.0f;
  FillPinEditorMatches();
  top = FitDialogText(heading, top, 28.0f) + kPinEditorGap;

  top = PlacePinEditorList(editor.pin_list, editor.pins.size(), top);
  FillPinEditorPins();
  SetModDialogHeight(top + kPinEditorGap);
}

// Moves the slots to the rows the player scrolled to. Enter only picks a ship that is in view.
void FollowPinEditorScrolling()
{
  auto& editor = pin_editor;
  auto& list   = editor.match_list;
  if (const auto first = list.first; FollowPinEditorList(list) && list.count > 0) {
    const auto top       = std::min(static_cast<size_t>(std::ceil(list.offset / list.Pitch() - 0.1f)), list.count - 1);
    const auto last      = std::min(top + std::min(list.count, list.visible) - 1, list.count - 1);
    const auto highlight = std::clamp(editor.highlight, top, last);
    if (std::exchange(editor.highlight, highlight) != highlight || first != list.first)
      FillPinEditorMatches();
  }
  if (const auto first = editor.pin_list.first; FollowPinEditorList(editor.pin_list) && first != editor.pin_list.first)
    FillPinEditorPins();
}

// Highlights the ship under the pointer when it moves, so that Enter and a click pick the same one.
void FollowPinEditorPointer()
{
  auto&                editor = pin_editor;
  const auto&          list   = editor.match_list;
  const auto           mouse  = unity::Input::mousePosition();
  const unity::Vector2 point{mouse.x, mouse.y};
  const auto           last = std::exchange(editor.pointer, point);
  if ((last.x == point.x && last.y == point.y) || list.count == 0)
    return;
  auto* box    = list.box.Get<unity::RectTransform>();
  auto* camera = unity::CanvasCamera(unity::RootCanvasOf(box));
  if (!unity::RectTransformUtility::RectangleContainsScreenPoint(box, point, camera))
    return;
  // From the middle of the content's top edge.
  const auto local = unity::RectTransformUtility::ScreenPointToLocalPointInRectangle(
      list.content.Get<unity::RectTransform>(), point, camera);
  if (!local)
    return;
  const auto row = static_cast<size_t>(std::max(-local->y, 0.0f) / list.Pitch());
  if (row < list.count && std::exchange(editor.highlight, row) != row)
    FillPinEditorMatches();
}

// --- Changes ---

void PinEditorChanged(bool saved)
{
  auto& editor = pin_editor;
  editor.problem =
      saved ? std::string_view{}
            : Translate("The pins could not be saved. Check that the mod's files can be written, then try again.");
  ReloadPinEditor();
  RefreshPinEditor();
  // A click took the keyboard from the box.
  editor.focused = false;
}

// Scrolls the pinned ships to the pin of ship `id`.
void ShowPinEditorPin(int64_t id)
{
  const auto pin = std::ranges::find(pin_editor.pins, id, &PinnedShipEntry::id);
  if (pin == pin_editor.pins.end())
    return;
  ShowPinEditorListRow(pin_editor.pin_list, static_cast<size_t>(pin - pin_editor.pins.begin()));
  FillPinEditorPins();
}

void PickPinEditorMatch(size_t index)
{
  auto& editor = pin_editor;
  if (index >= editor.matches.size())
    return;
  const auto id    = editor.matches[index].id;
  const bool saved = PinShipById(id);
  // Without a search the list stays where it is, to pick the next ship from.
  if (saved && !editor.query.empty()) {
    editor.query.clear();
    editor.highlight         = 0;
    editor.match_list.offset = 0.0f;
    editor.input.Get<unity::TMP_InputField>()->SetText("");
  }
  PinEditorChanged(saved);
  ShowPinEditorPin(id);
}

// The row that the button of a slot, whose number `slot` is, is for; past every list when it is not a number.
size_t PinEditorRowOf(const PinEditorList& list, std::string_view slot, size_t slots)
{
  size_t number = 0;
  if (std::from_chars(slot.data(), slot.data() + slot.size(), number).ec != std::errc{} || number >= slots)
    return SIZE_MAX;
  return list.RowOf(number, slots);
}

void PinEditorClick(std::string_view pressed)
{
  auto& editor = pin_editor;
  if (pressed == kPinEditorClose || !PinEditorAlive())
    return CloseModDialog();
  if (pressed.starts_with(kPinEditorPick))
    return PickPinEditorMatch(
        PinEditorRowOf(editor.match_list, pressed.substr(kPinEditorPick.size()), editor.picks.size()));
  // A copy, since a change reads the pins again.
  const auto entry_of = [&](std::string_view prefix) -> std::optional<PinnedShipEntry> {
    const auto index = PinEditorRowOf(editor.pin_list, pressed.substr(prefix.size()), editor.rows.size());
    return index < editor.pins.size() ? std::optional(editor.pins[index]) : std::nullopt;
  };
  for (const auto [prefix, delta] : {std::pair{kPinEditorUp, -1}, std::pair{kPinEditorDown, 1}})
    if (pressed.starts_with(prefix))
      if (const auto entry = entry_of(prefix)) {
        PinEditorChanged(MovePinnedShip(entry->id, delta));
        return ShowPinEditorPin(entry->id);
      }
  if (pressed.starts_with(kPinEditorUnpin))
    if (const auto entry = entry_of(kPinEditorUnpin))
      PinEditorChanged(UnpinShipEntry(*entry));
}

// --- Content ---

// Builds an empty list on `body`: the area the wheel and drags scroll, its clipped content and the scroll bar.
// Returns the content, which the rows go on; null when it could not be made.
unity::Transform* AddPinEditorList(PinEditorList& list, unity::Transform* body, std::string_view name)
{
  constexpr float kWheelStep = 30.0f;
  auto*           box        = AddDialogPart(body, name, {kModDialogWidth, 0.0f}, {0.0f, 0.0f});
  if (!box)
    return nullptr;
  // The parts look for each other when they are enabled.
  box->SetActive(false);
  auto* view    = AddDialogPart(box->transform(), "Viewport", {}, {});
  auto* content = view ? AddDialogPart(view->transform(), "Content", {kPinEditorListWidth, 0.0f}, {}) : nullptr;
  auto* bar     = AddDialogPart(box->transform(), "Scrollbar", {}, {});
  auto* handle  = bar ? AddDialogPart(bar->transform(), "Handle", {}, {}) : nullptr;
  // Clear, but it takes the wheel and drags between the rows.
  if (!content || !handle || !AddDialogImage(box, {0.0f, 0.0f, 0.0f, 0.0f}) || !view->AddComponent<unity::RectMask2D>()
      || !AddDialogImage(bar, {0.04f, 0.08f, 0.11f, 1.0f}))
    return nullptr;
  auto* grip   = AddDialogImage(handle, {0.35f, 0.55f, 0.65f, 1.0f});
  auto* slider = bar->AddComponent<unity::Scrollbar>();
  auto* scroll = box->AddComponent<unity::ScrollRect>();
  if (!grip || !slider || !scroll)
    return nullptr;

  auto* view_rect    = view->GetComponent<unity::RectTransform>();
  auto* content_rect = content->GetComponent<unity::RectTransform>();
  auto* handle_rect  = handle->GetComponent<unity::RectTransform>();
  view_rect->Place({0.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, 0.5f}, {kPinEditorListWidth, 0.0f}, {});
  content_rect->Place({0.5f, 1.0f}, {0.5f, 1.0f}, {0.5f, 1.0f}, {kPinEditorListWidth, 0.0f}, {});
  bar->GetComponent<unity::RectTransform>()->Place({1.0f, 0.0f}, {1.0f, 1.0f}, {1.0f, 0.5f}, {kPinEditorBarWidth, 0.0f},
                                                   {});
  handle_rect->Place({0.0f, 0.0f}, {1.0f, 1.0f}, {0.5f, 0.5f}, {}, {});

  slider->SetHandleRect(handle_rect);
  slider->SetTargetGraphic(grip);
  slider->SetDirection(unity::Scrollbar::Direction::BottomToTop);
  scroll->SetViewport(view_rect);
  scroll->SetContent(content_rect);
  scroll->SetHorizontal(false);
  scroll->SetVertical(true);
  scroll->SetMovementType(2);
  scroll->SetScrollSensitivity(kWheelStep);
  scroll->SetVerticalScrollbar(slider);
  scroll->SetVerticalScrollbarVisibility(1);

  list.box     = il2cpp::GcHandle::Weak(box->GetComponent<unity::RectTransform>());
  list.content = il2cpp::GcHandle::Weak(content_rect);
  list.scroll  = il2cpp::GcHandle::Weak(scroll);
  // The game's buttons set themselves up as they are added, which takes an active parent.
  box->SetActive(true);
  return content->transform();
}

// Rows are placed from the top of the content, which grows downwards.
void HangPinEditorRow(unity::GameObject* row)
{
  auto* rect = row->GetComponent<unity::RectTransform>();
  rect->SetAnchorMin({0.5f, 1.0f});
  rect->SetAnchorMax({0.5f, 1.0f});
}

// A hidden icon that shows a tech item's artwork once it is given one, as the ship management screen's tech slots do.
ImageSelector* AddPinEditorTech(unity::Transform* row)
{
  auto* object = AddDialogPart(row, "Tech", {kPinEditorTechSize, kPinEditorTechSize}, {0.0f, 0.0f});
  if (!object)
    return nullptr;
  // The selector looks for its artwork when it is enabled, so not before it has any.
  object->SetActive(false);
  auto* image    = AddDialogImage(object, {1.0f, 1.0f, 1.0f, 1.0f});
  auto* selector = image ? object->AddComponent<ImageSelector>() : nullptr;
  if (!selector)
    return nullptr;
  image->SetPreserveAspect(true);
  image->SetRaycastTarget(false);
  selector->SetArtPattern("forbiddentech/token_{0}");
  return selector;
}

// A row's box with the ship's name, which starts `left` from the box's left edge, and the detail, which ends `right`
// from its right edge.
bool AddPinEditorShip(PinEditorRow& row, unity::Transform* list, il2cpp::Object* font, float height, float left,
                      float right)
{
  constexpr float kWidth = kPinEditorListWidth, kGap = 14.0f, kDetail = 180.0f;
  // The longest name still leaves room for both tech icons.
  constexpr float kTechWidth = (kPinEditorTechGap + kPinEditorTechSize) * 2.0f;
  auto*           box        = AddDialogPart(list, "Ship", {kWidth, height}, {0.0f, 0.0f});
  auto*           image      = AddDialogImage(box, kPinEditorRowColor);
  if (!image)
    return false;
  HangPinEditorRow(box);
  const float name_width = kWidth - left - kTechWidth - kDetail - kGap - right;
  auto*       name       = AddDialogText(box->transform(), "Name", font, 22.0f, {name_width, height - 8.0f},
                                         {left + (name_width - kWidth) * 0.5f, 0.0f}, unity::TMP_Text::Alignment::Left);
  auto*       detail     = AddDialogText(box->transform(), "Detail", font, 20.0f, {kDetail, height - 8.0f},
                                         {(kWidth - kDetail) * 0.5f - right, 0.0f}, unity::TMP_Text::Alignment::Right);
  if (!name || !detail)
    return false;
  for (auto* text : {name, detail}) {
    text->SetEnableWordWrapping(false);
    text->SetOverflowMode(unity::TMP_Text::Overflow::Ellipsis);
  }
  detail->SetColor(kPinEditorDetailColor);
  // Every part is kept as a component, which the layout reaches its game object through.
  row = {il2cpp::GcHandle::Weak(image), il2cpp::GcHandle::Weak(name), il2cpp::GcHandle::Weak(detail)};
  for (auto& tech : row.tech)
    tech = il2cpp::GcHandle::Weak(AddPinEditorTech(box->transform()));
  return true;
}

unity::Sprite* PinEditorArrowSprite()
{
  // Never destroyed: its GC handles must not be released after the runtime has shut down.
  static auto& icon = *new unity::ImageAsset;
  return icon.Load(g_embeddedArrowImage, g_embeddedArrowImage_SIZE, true) ? icon.Sprite() : nullptr;
}

unity::Sprite* PinEditorTrashSprite()
{
  static auto& icon = *new unity::ImageAsset;
  return icon.Load(g_embeddedTrashImage, g_embeddedTrashImage_SIZE, true) ? icon.Sprite() : nullptr;
}

// A small square button on `row`, its middle `x` from the row's, that shows `sprite`. Without one it shows `label`.
GenericButtonWidget* AddPinEditorIconButton(unity::Transform* row, ModDialogButton button, float size, float x,
                                            unity::Sprite* sprite, il2cpp::GcHandle& icon, bool flipped = false)
{
  // In the units of the button, which is 60 high before it is scaled.
  constexpr float kIcon = 38.0f;
  // The game shows a button's label again after it is hidden, so an icon gets a blank one.
  if (sprite)
    button.label = " ";
  auto* widget = AddDialogButton(row, button, {size, size}, {x, 0.0f});
  if (!widget || !sprite)
    return widget;
  auto* object = AddDialogPart(widget->As<unity::Component>()->transform(), "Icon", {kIcon, kIcon}, {0.0f, 0.0f});
  auto* image  = AddDialogImage(object, {1.0f, 1.0f, 1.0f, 1.0f});
  if (!image)
    return nullptr;
  if (auto* layout = object->AddComponent<unity::LayoutElement>())
    layout->SetIgnoreLayout(true);
  if (flipped)
    object->transform()->SetLocalScale({1.0f, -1.0f, 1.0f});
  image->SetSprite(sprite);
  image->SetPreserveAspect(true);
  image->SetRaycastTarget(false);
  icon = il2cpp::GcHandle::Weak(image);
  return widget;
}

// A pinned ship's row: buttons that move it up and down, its name, then the red button that unpins it.
bool AddPinEditorRow(unity::Transform* list, il2cpp::Object* font, size_t slot)
{
  constexpr float kSize = 38.0f, kEdge = 8.0f, kGap = 6.0f, kTextGap = 14.0f;
  constexpr float kFirst = kEdge + (kSize - kPinEditorListWidth) * 0.5f;
  auto&           row    = pin_editor.rows[slot];
  if (!AddPinEditorShip(row, list, font, kPinEditorRowHeight, kEdge + kSize * 2.0f + kGap + kTextGap,
                        kEdge + kSize + kTextGap))
    return false;
  auto*            box   = row.box.Get<unity::Component>()->transform();
  auto*            arrow = PinEditorArrowSprite();
  const auto       id    = [slot](std::string_view name) { return std::format("{}{}", name, slot); };
  il2cpp::GcHandle trash;
  auto* up    = AddPinEditorIconButton(box, {.id = id(kPinEditorUp), .label = "^"}, kSize, kFirst, arrow, row.up_icon);
  auto* down  = AddPinEditorIconButton(box, {.id = id(kPinEditorDown), .label = "v"}, kSize, kFirst + kSize + kGap,
                                       arrow, row.down_icon, true);
  auto* unpin = AddPinEditorIconButton(box, {.id = id(kPinEditorUnpin), .label = "X", .destructive = true}, kSize,
                                       -kFirst, PinEditorTrashSprite(), trash);
  if (!up || !down || !unpin)
    return false;
  row.up   = il2cpp::GcHandle::Weak(up);
  row.down = il2cpp::GcHandle::Weak(down);
  return true;
}

bool BuildPinnedShipsEditor(unity::Transform* body, il2cpp::Object* font)
{
  auto& editor = pin_editor;
  auto* input =
      AddTextEntryInput(body, font, -(kPinEditorTop + kPinEditorInputHeight * 0.5f), Translate("Search your ships"));
  if (!input)
    return false;
  editor.input  = il2cpp::GcHandle::Weak(input);
  auto* matches = AddPinEditorList(editor.match_list, body, "Ships");
  auto* pins    = matches ? AddPinEditorList(editor.pin_list, body, "Pinned Ships") : nullptr;
  if (!pins)
    return false;
  for (size_t slot = 0; slot < editor.picks.size(); ++slot) {
    auto& row = editor.picks[slot];
    if (!AddPinEditorShip(row, matches, font, kPinEditorMatchHeight, 14.0f, 14.0f)
        || !MakeDialogPartButton(row.box.Get<unity::Component>()->gameObject(),
                                 std::format("{}{}", kPinEditorPick, slot)))
      return false;
  }
  const auto text = [&](std::string_view name) {
    return il2cpp::GcHandle::Weak(AddDialogText(body, name, font, 22.0f, {kModDialogWidth, 28.0f}, {0.0f, 0.0f},
                                                unity::TMP_Text::Alignment::TopLeft));
  };
  editor.status  = text("Status");
  editor.heading = text("Heading");
  for (size_t slot = 0; slot < editor.rows.size(); ++slot)
    if (!AddPinEditorRow(pins, font, slot))
      return false;
  if (!editor.status || !editor.heading)
    return false;
  DynamicSpriteDatabase::LoadTechTokens();
  ReloadPinEditor();
  RefreshPinEditor();
  return true;
}
} // namespace

bool OpenPinnedShipsEditor(unity::Component* row)
{
  if (pin_editor.open)
    return false;
  pin_editor.open = true;
  ModDialog dialog{.title = std::string(Translate("Pinned ships"))};
  dialog.build   = BuildPinnedShipsEditor;
  dialog.height  = 600.0f;
  dialog.click   = PinEditorClick;
  dialog.closed  = [] { pin_editor = {}; };
  dialog.buttons = {{std::string(kPinEditorClose), std::string(Translate("CLOSE")), true}};
  if (OpenModDialog(row, std::move(dialog)))
    return true;
  pin_editor = {};
  return false;
}

void PinnedShipsEditorFrame()
{
  auto& editor = pin_editor;
  if (!PinEditorAlive() || !unity::Application::isFocused() || !ModDialogReady())
    return;
  auto* input = editor.input.Get<unity::TMP_InputField>();
  if (!std::exchange(editor.focused, true)) {
    if (auto* events = unity::EventSystem::current())
      events->SetSelectedGameObject(input->gameObject());
    input->ActivateInputField();
  }
  if (unity::Key::Down(unity::KeyCode::Escape))
    return CloseModDialog();
  if (auto typed = input->text(); typed != editor.query) {
    editor.query             = std::move(typed);
    editor.highlight         = 0;
    editor.match_list.offset = 0.0f;
    editor.problem.clear();
    ReloadPinEditor();
    RefreshPinEditor();
  }
  // The window was resized, or the interface scale changed.
  if (std::abs(ModDialogMaxHeight() - editor.max_height) > 0.5f)
    RefreshPinEditor();
  FollowPinEditorScrolling();
  FollowPinEditorPointer();
  const auto shown = editor.matches.size();
  if (shown > 0 && (unity::Key::Down(unity::KeyCode::DownArrow) || unity::Key::Down(unity::KeyCode::UpArrow))) {
    const bool down  = unity::Key::Down(unity::KeyCode::DownArrow);
    editor.highlight = (editor.highlight + (down ? 1 : shown - 1)) % shown;
    ShowPinEditorListRow(editor.match_list, editor.highlight);
    FillPinEditorMatches();
  }
  if (shown > 0 && (unity::Key::Down(unity::KeyCode::Return) || unity::Key::Down(unity::KeyCode::KeypadEnter)))
    PickPinEditorMatch(editor.highlight);
}

std::string PinnedShipsSummary(std::string_view blank)
{
  const auto count = PinnedShipEntries({}).size();
  return count ? Translate("{{count}} pinned", {{"count", std::to_string(count)}}) : std::string(Translate(blank));
}
