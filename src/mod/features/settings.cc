// [patches] nativesettingshooks adds the Mod Settings pages to the game's Settings screen, with a row for each setting
// in settings/catalog.cc and a search box for matching rows across the game's Settings pages. It leaves out the game's
// Modify Shortcuts entry unless [control] show_modify_shortcuts or the game's own shortcuts are in use. Every row that
// opens a drawer of choices, including the game's, also shows its current choice, and the row that opens Mod Settings
// how many changes are not saved. The General page shows the mod's version below the game's, with a button that opens
// the popup about the mod. Its player id row is masked by streamer.cc.
#include "config.h"
#include "embedded_edit_image.h"
#include "features/features.h"
#include "features/game_language.h"
#include "features/search_box.h"
#include "features/settings_about.h"
#include "features/settings_dialog.h"
#include "features/settings_shortcut_editor.h"
#include "features/settings_text_entry.h"
#include "image_picker.h"
#include "mod.h"
#include "settings/catalog.h"
#include "settings/native_boolean_callback.h"
#include "text.h"
#include "translations.h"

#include "game/settings.h"

#include <il2cpp/hook.h>
#include <spdlog/spdlog.h>
#include <unity/ui.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace
{
using mod_settings::Row;

// --- Rows ---

struct ModRowRef {
  const Row* row = nullptr;
  // Shown among the filter box's matches, where its name says which page it is from.
  bool match = false;
};
// Starts the identifiers of those rows.
constexpr std::string_view kModMatchPrefix = "match.";

const std::map<std::string, const Row*, std::less<>>& ModRowsById()
{
  static const auto rows = [] {
    std::map<std::string, const Row*, std::less<>> map;
    for (const auto& row : mod_settings::Rows())
      map.emplace(row.Id(), &row);
    return map;
  }();
  return rows;
}

ModRowRef ParseModRowId(std::string_view identifier)
{
  ModRowRef ref;
  ref.match = identifier.starts_with(kModMatchPrefix);
  if (ref.match)
    identifier.remove_prefix(kModMatchPrefix.size());
  const auto found = ModRowsById().find(identifier);
  ref.row          = found == ModRowsById().end() ? nullptr : found->second;
  return ref;
}

// --- Native callbacks ---

// The Settings screen calls these through delegates that carry no row, only while a row's widget renders; the
// widget hooks below record which row that is. A choice's drawer calls its pair while it is open, for the row
// that opened it.
mod_settings::NativeCallback<bool>          toggle_get;
mod_settings::NativeCallback<void, bool>    toggle_set;
mod_settings::NativeCallback<float>         slider_get;
mod_settings::NativeCallback<void, float>   slider_set;
mod_settings::NativeCallback<int>           drawer_get;
mod_settings::NativeCallback<void, int>     drawer_set;
mod_settings::NativeCallback<Il2CppString*> text_get;
mod_settings::NativeCallback<int>           settings_query;
thread_local ModRowRef                      rendering_mod_row;
thread_local il2cpp::Object*                rendering_widget = nullptr;
// The Choice row whose drawer was opened last; only one drawer shows at a time.
const Row* drawer_mod_row = nullptr;

bool ToggleGet(Il2CppObject*, const MethodInfo*)
{ return rendering_mod_row.row && mod_settings::ToggleValue(*rendering_mod_row.row); }
float SliderGet(Il2CppObject*, const MethodInfo*)
{ return rendering_mod_row.row ? static_cast<float>(mod_settings::NumberValue(*rendering_mod_row.row)) : 0.0f; }
int DrawerGet(Il2CppObject*, const MethodInfo*)
{ return drawer_mod_row ? mod_settings::ChoiceValue(*drawer_mod_row) : -1; }
void DrawerSet(Il2CppObject*, int index, const MethodInfo*)
{
  if (!drawer_mod_row || index == mod_settings::ChoiceValue(*drawer_mod_row))
    return;
  if (!mod_settings::SetChoice(*drawer_mod_row, index))
    spdlog::warn("[ModSettings] could not change {}.{}", drawer_mod_row->section, drawer_mod_row->key);
}
Il2CppString* TextGet(Il2CppObject*, const MethodInfo*)
{
  if (!rendering_mod_row.row)
    return il2cpp::NewString("");
  const auto* info   = std::get_if<mod_settings::Info>(&rendering_mod_row.row->control);
  const auto* button = std::get_if<mod_settings::Button>(&rendering_mod_row.row->control);
  return il2cpp::NewString(info ? info->text() : button ? button->text() : std::string());
}
// Changes arrive through the widget hooks, which know the row.
void ToggleSet(Il2CppObject*, bool, const MethodInfo*) {}
void SliderSet(Il2CppObject*, float, const MethodInfo*) {}
int  RowVisible(Il2CppObject*, const MethodInfo*)
{ return static_cast<int>(SettingsOptionState::Visible); }

// The row of an option the mod added; empty for the game's own options.
ModRowRef ModRowOf(SettingsOptionContext* option)
{
  if (!option || !settings_query.Owns(reinterpret_cast<Il2CppDelegate*>(option->Query())))
    return {};
  auto* label = option->Label();
  return label ? ParseModRowId(label->Identifier()) : ModRowRef{};
}

// The drawers of the mod's choice and text rows, each held for as long as the page, by the row it changes.
std::map<il2cpp::Object*, std::pair<il2cpp::GcHandle, const Row*>> mod_drawers;

// The Choice or Text row of a drawer row the mod added; null for the game's own.
const Row* ModDrawerRowOf(DropdownDrawerOptionContext* option)
{
  if (!option || !settings_query.Owns(reinterpret_cast<Il2CppDelegate*>(option->Query())))
    return nullptr;
  const auto found = mod_drawers.find(option->Drawer());
  return found == mod_drawers.end() ? nullptr : found->second.second;
}

std::string ModRowText(const ModRowRef& ref)
{
  auto label = ref.row->DisplayLabel();
  return ref.match && ref.row->page != mod_settings::kRootTitle ? std::format("{}: {}", Translate(ref.row->page), label)
                                                                : label;
}

// --- Help and defaults ---

// Every mod setting has a "?" after its name, which shows what it does and can put its default back. The button stays
// with its widget when the game pools it, and is hidden while the widget shows a game row.
struct ModRowHelp {
  il2cpp::GcHandle widget, label, button;
  const Row*       row = nullptr;
  // Draws the row again after its setting changed; null for rows that follow their setting by themselves.
  void (*redraw)(il2cpp::Object*) = nullptr;
  // The "?" moves once the new name has been drawn.
  bool  moved = false;
  float end   = 0.0f;
};
std::map<il2cpp::Object*, ModRowHelp> mod_row_helps;
mod_settings::NativeCallback<void>    row_help_click;

// Puts the "?" just after the last character of the row's name.
void PlaceModRowHelp(ModRowHelp& help)
{
  auto*       label  = help.label.Get<unity::TMP_Text>();
  auto*       rect   = label->gameObject()->GetComponent<unity::RectTransform>();
  auto*       button = help.button.Get<unity::GameObject>()->GetComponent<unity::RectTransform>();
  const auto  text   = label->textBounds();
  const float end    = text.center.x + text.extents.x;
  if (!rect || !button || text.extents.x <= 0.0f || (end == help.end && !help.moved))
    return;
  const auto area = rect->rect();
  help.end        = end;
  help.moved      = false;
  button->SetAnchoredPosition(
      {end - (area.x + area.width * 0.5f) + label->fontSize() * 0.4f, text.center.y - (area.y + area.height * 0.5f)});
}

unity::GameObject* NewModRowHelp(il2cpp::Object* widget, unity::TMP_Text* label)
{
  const auto action =
      il2cpp::GcHandle::Strong(unity::UnityAction::New(widget, il2cpp::Method(row_help_click.method())));
  il2cpp::GcHandle part, mark;
  auto*            font = label->font();
  auto* rect = font && action ? unity::CreateUiObject("CommunityMod_RowHelp", label->transform(), part) : nullptr;
  if (!rect)
    return nullptr;
  auto*       object = part.Get<unity::GameObject>();
  const float size   = label->fontSize();
  rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {0.0f, 0.5f}, {size * 1.2f, size * 1.2f}, {0.0f, 0.0f});
  auto* image    = object->AddComponent<unity::Image>();
  auto* button   = image ? object->AddComponent<unity::Button>() : nullptr;
  auto* textRect = button ? unity::CreateUiObject("Mark", rect, mark) : nullptr;
  auto* text     = textRect ? mark.Get<unity::GameObject>()->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!text) {
    unity::Destroy(object);
    return nullptr;
  }
  image->SetColor({0.18f, 0.34f, 0.43f, 1.0f});
  textRect->Place({0.0f, 0.0f}, {1.0f, 1.0f}, {0.5f, 0.5f}, {0.0f, 0.0f}, {0.0f, 0.0f});
  text->SetFont(font);
  text->SetFontSize(size * 0.8f);
  text->SetAlignment(unity::TMP_Text::Alignment::Center);
  text->SetColor({0.9f, 0.95f, 0.97f, 1.0f});
  text->SetRaycastTarget(false);
  text->SetText("?");
  if (auto* layout = object->AddComponent<unity::LayoutElement>())
    layout->SetIgnoreLayout(true);
  button->SetTargetGraphic(image);
  button->AddListener(action.Get<unity::UnityAction>());
  mark.Get<unity::GameObject>()->SetActive(true);
  return object;
}

// Shows the "?" for `row`, or hides it when the widget shows a row without one.
template <typename WidgetT>
void ShowModRowHelp(WidgetT* widget, const Row* row, void (*redraw)(il2cpp::Object*) = nullptr)
{
  std::erase_if(mod_row_helps, [](const auto& entry) {
    return !unity::Alive(entry.second.button.Get()) || !unity::Alive(entry.second.label.Get());
  });
  auto found = mod_row_helps.find(widget);
  if (found == mod_row_helps.end()) {
    auto* label  = row ? widget->label() : nullptr;
    auto* target = label ? label->Target() : nullptr;
    auto* text   = target ? target->template As<unity::TMP_Text>() : nullptr;
    auto* button = text ? NewModRowHelp(widget, text) : nullptr;
    if (!button)
      return;
    found = mod_row_helps
                .emplace(widget, ModRowHelp{il2cpp::GcHandle::Weak(widget), il2cpp::GcHandle::Weak(text),
                                            il2cpp::GcHandle::Weak(button)})
                .first;
  }
  auto& help  = found->second;
  help.moved  = help.moved || help.row != row;
  help.row    = row;
  help.redraw = redraw;
  help.button.template Get<unity::GameObject>()->SetActive(row != nullptr);
}

void ModRowHelpsFrame()
{
  static Throttle throttle(std::chrono::milliseconds(250));
  if (mod_row_helps.empty())
    return;
  const bool due = throttle.Due();
  for (auto& [widget, help] : mod_row_helps)
    if (help.row && (due || help.moved) && unity::Alive(help.label.Get()) && unity::Alive(help.button.Get())
        && help.label.Get<unity::TMP_Text>()->isActiveAndEnabled())
      PlaceModRowHelp(help);
}

void SaveModNumber();

void RowHelpClick(Il2CppObject* receiver, const MethodInfo*)
{
  const auto found = mod_row_helps.find(static_cast<il2cpp::Object*>(receiver));
  if (found == mod_row_helps.end() || !found->second.row)
    return;
  const auto* row = found->second.row;
  SaveModNumber();
  // A button has no default.
  if (std::holds_alternative<mod_settings::Button>(row->control)) {
    OpenModDialog(found->second.label.Get<unity::Component>(),
                  {.title = row->DisplayLabel(), .text = mod_settings::RowDetails(*row)});
    return;
  }
  const bool is_default = mod_settings::IsDefault(*row);
  ModDialog  dialog{.title          = row->DisplayLabel(),
                    .text           = mod_settings::RowDetails(*row),
                    .action_label   = std::string(Translate(is_default ? "ALREADY DEFAULT" : "USE DEFAULT")),
                    .action_enabled = !is_default};
  dialog.action = [row, widget = std::make_shared<il2cpp::GcHandle>(il2cpp::GcHandle::Weak(found->second.widget.Get())),
                   redraw = found->second.redraw]() -> std::string {
    auto*      shown = widget->Get<il2cpp::Object>();
    const auto prior = mod_row_helps.find(shown);
    if (!unity::Alive(shown) || prior == mod_row_helps.end() || prior->second.row != row)
      return std::string(Translate("This setting changed. Open its details and try again."));
    if (!mod_settings::ResetRow(*row))
      return std::string(
          Translate("The settings file could not be changed. Check that it can be written, then try again."));
    const auto help = mod_row_helps.find(shown);
    if (redraw && unity::Alive(shown) && help != mod_row_helps.end() && help->second.row == row)
      redraw(shown);
    return {};
  };
  OpenModDialog(found->second.label.Get<unity::Component>(), std::move(dialog));
}

// --- Rendering ---

// Widgets whose label shows a mod row's text. The game pools widgets, so one that later shows a game row is put back.
std::unordered_set<il2cpp::Object*> relabelled_mod_widgets;

void RelabelModRow(TextLocalizer* label, il2cpp::Object* widget, std::optional<std::string> text)
{
  if (!label)
    return;
  if (text) {
    label->OverrideLocalizedText(il2cpp::NewString(*text));
    relabelled_mod_widgets.insert(widget);
  } else if (relabelled_mod_widgets.erase(widget)) {
    label->ClearTextOverride();
  }
}

// Draws a widget's row with the getters answering for it, then shows the row's own text.
template <typename WidgetT> void RenderModRow(auto original, WidgetT* widget, const ModRowRef& ref)
{
  struct Scope {
    ModRowRef       previous_row;
    il2cpp::Object* previous_widget;
    ~Scope()
    {
      rendering_mod_row = previous_row;
      rendering_widget  = previous_widget;
    }
  } scope{std::exchange(rendering_mod_row, ref), std::exchange(rendering_widget, widget)};
  original(widget);
  RelabelModRow(widget->label(), widget, ModRowText(ref));
}

template <typename WidgetT> void ModRow_SetWidgetData_Hook(auto original, WidgetT* _this)
{
  const auto ref = ModRowOf(_this->Context());
  if (!ref.row) {
    RelabelModRow(_this->label(), _this, std::nullopt);
    return original(_this);
  }
  RenderModRow(original, _this, ref);
}

template <typename WidgetT> void RedrawModRow(il2cpp::Object* widget)
{ static_cast<WidgetT*>(widget)->template Call<"SetWidgetData">(); }

void ToggleOptionWidget_SetWidgetData_Hook(auto original, ToggleOptionWidget* _this)
{
  ModRow_SetWidgetData_Hook(original, _this);
  ShowModRowHelp(_this, ModRowOf(_this->Context()).row, RedrawModRow<ToggleOptionWidget>);
}

// The mod's sliders use the mod logo as their knob, as on the settings website: the knob's own images turn transparent
// while the logo shows, and still take presses. The game pools slider widgets, so a widget that later shows one of the
// game's sliders gets its knob back.
struct ModSliderKnob {
  il2cpp::GcHandle                                       logo;
  std::vector<std::pair<il2cpp::GcHandle, unity::Color>> hidden;
};
std::map<il2cpp::Object*, ModSliderKnob> mod_slider_knobs;

unity::GameObject* NewModSliderLogo(unity::RectTransform* handle)
{
  auto* sprite = ModLogoSprite();
  if (!sprite)
    return nullptr;
  auto* logo      = unity::GameObject::Create("ModSettingsSliderLogo");
  auto* transform = logo ? logo->GetComponent<unity::Transform>() : nullptr;
  if (!transform)
    return nullptr;
  transform->SetParent(handle, false);
  // Adding a Graphic turns the plain Transform into a RectTransform. PlaceModSlider sizes the logo to its row.
  auto* image = logo->AddComponent<unity::Image>();
  auto* rect  = image ? logo->GetComponent<unity::RectTransform>() : nullptr;
  if (!rect)
    return nullptr;
  rect->Place({0.0f, 0.0f}, {1.0f, 1.0f}, {0.5f, 0.5f}, {0.0f, 0.0f}, {0.0f, 0.0f});
  image->SetSprite(sprite);
  image->SetPreserveAspect(true);
  // A press on the logo goes up to the slider.
  image->SetRaycastTarget(true);
  return logo;
}

void ShowModSliderLogo(SliderOptionWidget* widget, bool show)
{
  std::erase_if(mod_slider_knobs, [](const auto& entry) { return !unity::Alive(entry.second.logo.Get()); });
  auto  found = mod_slider_knobs.find(widget);
  auto* knob  = found == mod_slider_knobs.end() ? nullptr : &found->second;
  if (!show) {
    if (!knob)
      return;
    knob->logo.Get<unity::GameObject>()->SetActive(false);
    for (const auto& [image, color] : knob->hidden)
      if (auto* shown = image.Get<unity::Image>(); unity::Alive(shown))
        shown->SetColor(color);
    knob->hidden.clear();
    return;
  }
  auto* slider = widget->slider();
  auto* handle = slider ? slider->handleRect() : nullptr;
  if (!handle)
    return;
  if (!knob) {
    auto* logo = NewModSliderLogo(handle);
    if (!logo)
      return;
    knob       = &mod_slider_knobs[widget];
    knob->logo = il2cpp::GcHandle::Weak(logo);
  }
  auto* logo = knob->logo.Get<unity::GameObject>();
  logo->SetActive(true);
  if (!knob->hidden.empty())
    return;
  auto* own = logo->GetComponent<unity::Image>();
  for (auto* image : il2cpp::Items(handle->gameObject()->GetComponentsInChildren<unity::Image>(true)))
    if (image && image != own) {
      const auto color = image->color();
      knob->hidden.emplace_back(il2cpp::GcHandle::Weak(image), color);
      image->SetColor({color.r, color.g, color.b, 0.0f});
    }
}

// A mod slider shows its value just left of its track, with both centred in the row, rather than above the knob. The
// value is the mod's own, in a see-through box with a thin border and a pencil, which opens the text box when clicked
// to type an exact value; the game's is made transparent. The game pools slider widgets, so one that later shows one of
// the game's sliders gets its own value and layout back.
struct ModSliderLayout {
  // The value's text, and the box around it.
  il2cpp::GcHandle widget, value, box;
  // The game's value as it was, and the slider with its place.
  il2cpp::GcHandle game_value, slider;
  unity::Color     game_color{};
  bool             game_raycast = false;
  // The font size the value has when it fits its box.
  float font = 0.0f;
  // The room for the value, in characters.
  size_t         length = 0;
  unity::Vector2 offset_min{}, offset_max{};
  // The mod's row shown; null while the widget shows one of the game's.
  const Row* row = nullptr;
  // Frames for which the layout is still followed closely: a row gets its size and text some frames after it is bound.
  int settling = 0;
};
std::map<il2cpp::Object*, ModSliderLayout> mod_slider_layouts;
mod_settings::NativeCallback<void>         slider_value_click;

// In shares of the value's font size: the space around the box, the width of one character at most, the space between
// the text and each side of the box, the thickness of the box's border, and the pencil with the space before it.
constexpr float kModSliderGap       = 0.6f;
constexpr float kModSliderCharWidth = 0.62f;
constexpr float kModSliderPadding   = 0.4f;
constexpr float kModSliderBorder    = 0.06f;
constexpr float kModSliderPencil    = 0.7f;
constexpr float kModSliderPencilGap = 0.35f;
// How far the logo reaches past each side of the game's knob, as a share of the knob, where the row has room.
constexpr float kModSliderLogoOverhang = 0.25f;
constexpr int   kModSliderSettleFrames = 10;

std::string ModSliderText(const Row& row)
{ return mod_settings::FormatNumber(std::get<mod_settings::Number>(row.control), mod_settings::NumberValue(row)); }

// The room every box has for its value, in characters: the longest value of any slider, so that all boxes are alike.
size_t ModSliderTextLength()
{
  size_t length = 0;
  for (const auto& row : mod_settings::Rows())
    if (const auto* number = std::get_if<mod_settings::Number>(&row.control))
      for (const float value : {number->slider_min, number->slider_min + number->step,
                                number->slider_max - number->step, number->slider_max})
        length = std::max(length, mod_settings::FormatNumber(*number, mod_settings::Snap(*number, value)).size());
  return length;
}

// Draws the four sides of a box, `thickness` wide, inside its edges.
void AddModSliderBorder(unity::RectTransform* box, float thickness)
{
  struct Side {
    unity::Vector2 low, high, pivot;
  };
  constexpr Side kSides[] = {
      {{0.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, 0.5f}},
      {{1.0f, 0.0f}, {1.0f, 1.0f}, {1.0f, 0.5f}},
      {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.5f, 0.0f}},
      {{0.0f, 1.0f}, {1.0f, 1.0f}, {0.5f, 1.0f}},
  };
  for (const auto& side : kSides) {
    il2cpp::GcHandle part;
    auto*            rect  = unity::CreateUiObject("Border", box, part);
    auto*            image = rect ? part.Get<unity::GameObject>()->AddComponent<unity::Image>() : nullptr;
    if (!image)
      continue;
    const bool upright = side.low.x == side.high.x;
    // The upright sides end short of the others, as overlapping corners would show through.
    rect->Place(side.low, side.high, side.pivot,
                upright ? unity::Vector2{thickness, -2.0f * thickness} : unity::Vector2{0.0f, thickness}, {0.0f, 0.0f});
    image->SetColor({0.62f, 0.78f, 0.82f, 0.7f});
    image->SetRaycastTarget(false);
    part.Get<unity::GameObject>()->SetActive(true);
  }
}

unity::Sprite* ModSliderPencilSprite()
{
  // Never destroyed: its GC handles must not be released after the runtime has shut down.
  static auto& icon = *new unity::ImageAsset;
  return icon.Load(g_embeddedEditImage, g_embeddedEditImage_SIZE, true) ? icon.Sprite() : nullptr;
}

// Puts the pencil at the right end of a box whose value has the size `font`.
void AddModSliderPencil(unity::RectTransform* box, float font)
{
  auto*            sprite = ModSliderPencilSprite();
  il2cpp::GcHandle part;
  auto*            rect  = sprite ? unity::CreateUiObject("Pencil", box, part) : nullptr;
  auto*            image = rect ? part.Get<unity::GameObject>()->AddComponent<unity::Image>() : nullptr;
  if (!image)
    return;
  rect->Place({1.0f, 0.5f}, {1.0f, 0.5f}, {1.0f, 0.5f}, {kModSliderPencil * font, kModSliderPencil * font},
              {-kModSliderPadding * font, 0.0f});
  image->SetSprite(sprite);
  image->SetPreserveAspect(true);
  image->SetColor({0.81f, 0.89f, 0.92f, 1.0f});
  image->SetRaycastTarget(false);
  part.Get<unity::GameObject>()->SetActive(true);
}

// The value's text in a new box; null when it cannot be built. The text is the box's child.
unity::TMP_Text* NewModSliderValue(SliderOptionWidget* widget, unity::TMP_Text* source, il2cpp::GcHandle& box)
{
  auto*      row = widget->As<unity::Component>()->transform();
  const auto action =
      il2cpp::GcHandle::Strong(unity::UnityAction::New(widget, il2cpp::Method(slider_value_click.method())));
  il2cpp::GcHandle words;
  auto*            rect   = row && action ? unity::CreateUiObject("CommunityMod_SliderValue", row, box) : nullptr;
  auto*            object = rect ? box.Get<unity::GameObject>() : nullptr;
  auto*            image  = object ? object->AddComponent<unity::Image>() : nullptr;
  auto*            button = image ? object->AddComponent<unity::Button>() : nullptr;
  auto*            place  = button ? unity::CreateUiObject("Text", rect, words) : nullptr;
  auto*            text   = place ? words.Get<unity::GameObject>()->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!text || !button->AddListener(action.Get<unity::UnityAction>())) {
    if (object)
      unity::Destroy(object);
    return nullptr;
  }
  const float font = source->fontSize();
  // See-through, but still takes the clicks of the whole box.
  image->SetColor({0.0f, 0.0f, 0.0f, 0.0f});
  AddModSliderBorder(rect, kModSliderBorder * font);
  AddModSliderPencil(rect, font);
  // From the left padding to the pencil.
  const float pencil = (kModSliderPencil + kModSliderPencilGap) * font;
  place->Place({0.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 0.5f}, {-2.0f * kModSliderPadding * font - pencil, 0.0f},
               {kModSliderPadding * font, 0.0f});
  text->SetFont(source->font());
  text->SetFontSize(font);
  // A typed value can be longer than any of the slider's; it shrinks to fit.
  text->SetFontSizeRange(0.5f * font, font);
  text->SetEnableAutoSizing(true);
  text->SetColor(source->color());
  text->SetAlignment(unity::TMP_Text::Alignment::Right);
  text->SetEnableWordWrapping(false);
  text->SetOverflowMode(unity::TMP_Text::Overflow::Ellipsis);
  text->SetRichText(false);
  text->SetRaycastTarget(false);
  if (auto* layout = object->AddComponent<unity::LayoutElement>())
    layout->SetIgnoreLayout(true);
  words.Get<unity::GameObject>()->SetActive(true);
  return text;
}

// Puts the slider and its value in their places, measured where the row's parts are drawn: the parts need not share a
// parent, and the game can lay them out again.
void PlaceModSlider(ModSliderLayout& layout)
{
  auto*       widget = layout.widget.Get<SliderOptionWidget>();
  auto*       row    = widget->As<unity::Component>()->gameObject()->GetComponent<unity::RectTransform>();
  auto*       slider = layout.slider.Get<unity::RectTransform>();
  auto*       place  = layout.box.Get<unity::GameObject>()->GetComponent<unity::RectTransform>();
  auto*       handle = widget->slider() ? widget->slider()->handleRect() : nullptr;
  auto*       track  = handle && handle->parent() ? handle->parent()->As<unity::RectTransform>() : nullptr;
  auto*       parent = slider->parent();
  auto*       label  = widget->label();
  auto*       target = label ? label->Target() : nullptr;
  auto*       name   = target ? target->As<unity::TMP_Text>() : nullptr;
  auto*       named  = name ? name->gameObject()->GetComponent<unity::RectTransform>() : nullptr;
  const auto  area   = row ? row->rect() : unity::Rect{};
  const auto  knob   = handle ? handle->rect() : unity::Rect{};
  const float font   = layout.font;
  if (!place || !track || !parent || area.height <= 0.0f || area.width <= 0.0f || knob.height <= 0.0f)
    return;
  const auto middle = unity::Vector3{area.x + area.width / 2.0f, area.y + area.height / 2.0f, 0.0f};
  // A point of one of the parts, in the row's space.
  const auto in_row = [row](unity::RectTransform* part, float x, float y) {
    return row->InverseTransformPoint(part->TransformPoint({x, y, 0.0f}));
  };
  const float knob_x = knob.x + knob.width / 2.0f, knob_y = knob.y + knob.height / 2.0f;

  // Centre the track, which runs through the middle of the knob, in the row.
  const auto  from = parent->InverseTransformPoint(handle->TransformPoint({knob_x, knob_y, 0.0f}));
  const auto  to   = parent->InverseTransformPoint(row->TransformPoint(middle));
  const float rise = to.y - from.y;
  if (std::abs(rise) > 0.5f) {
    const auto low = slider->offsetMin(), high = slider->offsetMax();
    slider->SetOffsetMin({low.x, low.y + rise});
    slider->SetOffsetMax({high.x, high.y + rise});
  }

  // As large as the row has room for.
  const auto  centre      = in_row(handle, knob_x, knob_y);
  const float knob_height = 2.0f * std::abs(in_row(handle, knob_x, knob.y + knob.height).y - centre.y);
  const float overhang =
      knob_height > 0.0f ? std::clamp((area.height / knob_height - 1.0f) / 2.0f, 0.0f, kModSliderLogoOverhang) : 0.0f;
  if (const auto found = mod_slider_knobs.find(widget); found != mod_slider_knobs.end())
    if (auto* logo = found->second.logo.Get<unity::GameObject>(); unity::Alive(logo))
      if (auto* rect = logo->GetComponent<unity::RectTransform>(); rect && rect->anchorMax().x != 1.0f + overhang)
        rect->Place({-overhang, -overhang}, {1.0f + overhang, 1.0f + overhang}, {0.5f, 0.5f}, {0.0f, 0.0f},
                    {0.0f, 0.0f});

  // The box ends clear of the track and of the logo at the track's start.
  const float gap    = kModSliderGap * font;
  const float sides  = (2.0f * kModSliderPadding + kModSliderPencil + kModSliderPencilGap) * font;
  const float wanted = static_cast<float>(layout.length) * kModSliderCharWidth * font + sides;
  const float half   = std::abs(in_row(handle, knob_x + (0.5f + overhang) * knob.width, knob_y).x - centre.x);
  const auto  bar    = slider->rect();
  const auto  ends   = track->rect();
  float       right  = std::min(in_row(slider, bar.x, bar.y).x, in_row(track, ends.x, ends.y).x - half) - gap;
  float       room   = right - area.x;
  if (named) {
    const auto text = name->textBounds();
    if (text.extents.x <= 0.0f)
      return;
    // The "?" follows the name.
    const float end   = text.center.x + text.extents.x + 1.6f * name->fontSize();
    const float start = in_row(named, end, text.center.y).x + gap;
    // A long name takes its room from the track, of which at least half stays.
    const float full = bar.width + (slider->offsetMin().x - layout.offset_min.x);
    if (const float shift = std::min(wanted - (right - start), bar.width - full / 2.0f); shift > 0.5f) {
      const auto low = slider->offsetMin();
      slider->SetOffsetMin({low.x + shift, low.y});
      right += shift;
    }
    room = right - start;
  }
  const float least = font + sides;
  const float width = std::clamp(wanted, least, std::max(least, room));
  place->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {1.0f, 0.5f}, {width, std::min(area.height, 1.6f * font)},
               {right - middle.x, 0.0f});
}

void RefreshModSliderValue(SliderOptionWidget* widget, const Row& row)
{
  const auto found = mod_slider_layouts.find(widget);
  if (found == mod_slider_layouts.end() || found->second.row != &row)
    return;
  if (auto* value = found->second.value.Get<unity::TMP_Text>(); unity::Alive(value)) {
    value->SetText(ModSliderText(row));
    found->second.settling = std::max(found->second.settling, 2);
  }
}

bool ModSliderLayoutAlive(const ModSliderLayout& layout)
{
  return unity::Alive(layout.widget.Get()) && unity::Alive(layout.value.Get()) && unity::Alive(layout.box.Get())
         && unity::Alive(layout.slider.Get()) && unity::Alive(layout.game_value.Get());
}

void ShowModSliderLayout(SliderOptionWidget* widget, const Row* row)
{
  std::erase_if(mod_slider_layouts, [](const auto& entry) { return !ModSliderLayoutAlive(entry.second); });
  auto found = mod_slider_layouts.find(widget);
  if (found == mod_slider_layouts.end()) {
    auto* label  = row ? widget->valueLabel() : nullptr;
    auto* target = label ? label->Target() : nullptr;
    auto* text   = target ? target->As<unity::TMP_Text>() : nullptr;
    auto* slider = widget->slider() ? widget->slider()->gameObject()->GetComponent<unity::RectTransform>() : nullptr;
    il2cpp::GcHandle box;
    auto*            value = text && slider ? NewModSliderValue(widget, text, box) : nullptr;
    if (!value)
      return;
    found = mod_slider_layouts
                .emplace(widget, ModSliderLayout{il2cpp::GcHandle::Weak(widget), il2cpp::GcHandle::Weak(value),
                                                 il2cpp::GcHandle::Weak(box.Get()), il2cpp::GcHandle::Weak(text),
                                                 il2cpp::GcHandle::Weak(slider)})
                .first;
    found->second.font = text->fontSize();
  }
  auto& layout = found->second;
  auto* slider = layout.slider.Get<unity::RectTransform>();
  auto* text   = layout.game_value.Get<unity::TMP_Text>();
  // Each row starts from the game's layout.
  if (layout.row) {
    slider->SetOffsetMin(layout.offset_min);
    slider->SetOffsetMax(layout.offset_max);
    text->SetColor(layout.game_color);
    text->SetRaycastTarget(layout.game_raycast);
  }
  layout.row = row;
  layout.box.Get<unity::GameObject>()->SetActive(row != nullptr);
  if (!row)
    return;
  layout.length       = ModSliderTextLength();
  layout.offset_min   = slider->offsetMin();
  layout.offset_max   = slider->offsetMax();
  layout.game_color   = text->color();
  layout.game_raycast = text->raycastTarget();
  text->SetColor({layout.game_color.r, layout.game_color.g, layout.game_color.b, 0.0f});
  // The slider now lies where this text is, and must get the clicks.
  text->SetRaycastTarget(false);
  RefreshModSliderValue(widget, *row);
  layout.settling = kModSliderSettleFrames;
  PlaceModSlider(layout);
}

void ModSliderLayoutsFrame()
{
  static Throttle throttle(std::chrono::milliseconds(250));
  if (mod_slider_layouts.empty())
    return;
  const bool due = throttle.Due();
  for (auto& [widget, layout] : mod_slider_layouts) {
    if (!layout.row || (!due && layout.settling == 0) || !ModSliderLayoutAlive(layout)
        || !layout.widget.Get<SliderOptionWidget>()->isActiveAndEnabled())
      continue;
    if (layout.settling > 0)
      --layout.settling;
    PlaceModSlider(layout);
  }
}

void SliderOptionWidget_SetWidgetData_Hook(auto original, SliderOptionWidget* _this)
{
  ModRow_SetWidgetData_Hook(original, _this);
  const auto* row = ModRowOf(_this->Context()).row;
  ShowModSliderLogo(_this, row != nullptr);
  ShowModSliderLayout(_this, row);
  ShowModRowHelp(_this, row, RedrawModRow<SliderOptionWidget>);
}
void TextOptionWidget_SetWidgetData_Hook(auto original, TextOptionWidget* _this)
{ ModRow_SetWidgetData_Hook(original, _this); }

// --- Changes ---

void ToggleOptionWidget_OnToggleValueChanged_Hook(auto original, ToggleOptionWidget* _this, bool desired)
{
  auto*      option = _this->Context();
  const auto ref    = ModRowOf(option);
  if (!ref.row)
    return original(_this, desired);
  // Drawing a pooled widget can emit a toggle change. Only a player action changes a setting.
  if (_this == rendering_widget)
    return;
  if (desired != mod_settings::ToggleValue(*ref.row) && !mod_settings::SetToggle(*ref.row, desired)) {
    if (_this->Context() == option)
      _this->Call<"SetWidgetData">();
    return;
  }
  if (_this->Context() == option)
    original(_this, desired);
}

// A slider applies as it moves and saves once it has rested; each save reads the settings again.
struct PendingModNumber {
  const Row*                            row = nullptr;
  double                                value{};
  std::chrono::steady_clock::time_point due;
};
std::optional<PendingModNumber> pending_number;

void SaveModNumber()
{
  if (!pending_number)
    return;
  const auto pending = *std::exchange(pending_number, std::nullopt);
  if (!mod_settings::SetNumber(*pending.row, pending.value))
    spdlog::warn("[ModSettings] could not change {}.{}", pending.row->section, pending.row->key);
}

void SliderOptionWidget_OnSliderValueChanged_Hook(auto original, SliderOptionWidget* _this, float value)
{
  const auto ref = ModRowOf(_this->Context());
  if (!ref.row || _this == rendering_widget)
    return original(_this, value);
  const auto& number  = std::get<mod_settings::Number>(ref.row->control);
  const auto  snapped = mod_settings::Snap(number, value);
  if (pending_number && pending_number->row != ref.row)
    SaveModNumber();
  number.write(Config::Get(), snapped);
  pending_number =
      PendingModNumber{ref.row, snapped, std::chrono::steady_clock::now() + std::chrono::milliseconds(300)};
  original(_this, value);
}

void SliderOptionWidget_UpdateValueLabel_Hook(auto original, SliderOptionWidget* _this, float value)
{
  original(_this, value);
  // The setting itself, which a moving slider has already changed: a typed value can be off the slider's steps or
  // beyond its ends.
  if (const auto* row = ModRowOf(_this->Context()).row)
    RefreshModSliderValue(_this, *row);
}

void SliderValueClick(Il2CppObject* receiver, const MethodInfo*)
{
  auto*       widget = static_cast<SliderOptionWidget*>(receiver);
  const auto* row    = ModRowOf(widget->Context()).row;
  if (!row)
    return;
  SaveModNumber();
  const auto& number = std::get<mod_settings::Number>(row->control);
  TextEntry   entry;
  entry.title  = row->DisplayLabel();
  entry.value  = mod_settings::NumberText(number, mod_settings::NumberValue(*row));
  entry.help   = std::format("{}\n{}", Translate(row->help), mod_settings::NumberLimits(number));
  entry.refuse = [&number](const std::string& text) { return mod_settings::ParseNumber(number, text).error; };
  entry.save   = [row, &number,
                  held = std::make_shared<il2cpp::GcHandle>(il2cpp::GcHandle::Weak(widget))](const std::string& text) {
    const auto parsed = mod_settings::ParseNumber(number, text);
    if (!parsed.error.empty() || !mod_settings::SetExactNumber(*row, parsed.value))
      return false;
    if (auto* shown = held->Get<SliderOptionWidget>(); unity::Alive(shown) && ModRowOf(shown->Context()).row == row)
      shown->Call<"SetWidgetData">();
    return true;
  };
  OpenTextEntry(widget->As<unity::Component>(), std::move(entry));
}

// The Button row on screen, and the text it shows. Changes elsewhere, such as a shortcut or another row, redraw it.
struct ModButtonRow {
  il2cpp::GcHandle widget;
  std::string      shown;
};
ModButtonRow                       mod_button_row;
mod_settings::NativeCallback<void> mod_button_press;
// Widgets whose button shows a mod row's text. The game pools them, so one that later shows a game row is put back.
std::unordered_set<il2cpp::Object*> relabelled_mod_row_buttons;

// The button of the row `widget` shows; null when it is not one of the mod's.
const mod_settings::Button* ModButtonOf(ButtonAndTextOptionWidget* widget)
{
  const auto* row = ModRowOf(widget->Context()).row;
  return row ? std::get_if<mod_settings::Button>(&row->control) : nullptr;
}

void ShowModButton(ButtonAndTextOptionWidget* widget)
{
  const auto* shown  = ModButtonOf(widget);
  auto*       button = widget->button();
  if (!unity::Alive(button) || (!shown && !relabelled_mod_row_buttons.erase(widget)))
    return;
  auto* label = button->mainText();
  button->OverrideInteractable(!shown || shown->ready());
  if (!shown) {
    if (label)
      label->ClearTextOverride();
    return;
  }
  if (label)
    label->OverrideLocalizedText(il2cpp::NewString(Translate(shown->label)));
  relabelled_mod_row_buttons.insert(widget);
  mod_button_row = {il2cpp::GcHandle::Weak(widget), shown->text()};
}

void ModButtonPress(Il2CppObject*, const MethodInfo*)
{
  auto*       widget = mod_button_row.widget.Get<ButtonAndTextOptionWidget>();
  const auto* button = unity::Alive(widget) ? ModButtonOf(widget) : nullptr;
  if (!button)
    return;
  // A slider that has just moved counts too.
  SaveModNumber();
  const bool done = !button->ready() || button->press();
  widget->Call<"SetWidgetData">();
  if (!done)
    OpenModDialog(widget->As<unity::Component>(),
                  {.title = ModRowOf(widget->Context()).row->DisplayLabel(),
                   .text  = std::string(Translate(
                       "The settings file could not be changed. Check that it can be written, then try again."))});
}

void ModButtonFrame()
{
  static Throttle throttle(std::chrono::milliseconds(250));
  auto*           widget = mod_button_row.widget.Get<ButtonAndTextOptionWidget>();
  if (!widget || !throttle.Due() || !unity::Alive(widget) || !widget->isActiveAndEnabled())
    return;
  if (const auto* button = ModButtonOf(widget); button && button->text() != mod_button_row.shown)
    widget->Call<"SetWidgetData">();
}

// The drawer's buttons show their choice's text as it is; the game's locale has no entry for it. The game pools
// buttons, so one that later shows the game's own text gets its text back.
std::unordered_set<il2cpp::Object*> relabelled_mod_buttons;

void GenericButtonWidget_SetWidgetData_Hook(auto original, GenericButtonWidget* _this)
{
  original(_this);
  auto* context = _this->Context();
  auto* text    = context ? context->MainText() : nullptr;
  auto* label   = _this->mainText();
  if (!label)
    return;
  if (text && text->Category() == DropdownDrawerDataContext::kLiteralCategory) {
    label->OverrideLocalizedText(il2cpp::NewString(text->Identifier()));
    relabelled_mod_buttons.insert(_this);
  } else if (relabelled_mod_buttons.erase(_this)) {
    label->ClearTextOverride();
  }
}

// Opens the file dialog on `press`, unless it is open, and returns the file once the player has chosen it.
std::optional<std::string> PickModImage(std::future<std::string>& picked, bool press)
{
  try {
    if (press && !picked.valid())
      picked = PickImageFile(std::string(Translate("Choose a loading image")));
    if (!picked.valid() || picked.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
      return std::nullopt;
    auto path = picked.get();
    return path.empty() ? std::nullopt : std::optional(std::move(path));
  } catch (const std::exception& error) {
    spdlog::warn("[ModSettings] could not choose an image: {}", error.what());
    return std::nullopt;
  }
}

void OpenModText(DropdownDrawerOptionWidget* widget, const Row& row, const mod_settings::Text& text)
{
  TextEntry entry;
  entry.title  = row.DisplayLabel();
  entry.value  = mod_settings::TextValue(row);
  entry.help   = Translate(row.help);
  entry.refuse = text.refuse;
  entry.save   = [&row](const std::string& typed) { return mod_settings::SetText(row, typed); };
  if (text.image) {
    entry.fill_label = Translate("CHOOSE FILE");
    entry.fill       = [picked = std::make_shared<std::future<std::string>>()](bool press) {
      return PickModImage(*picked, press);
    };
  }
  OpenTextEntry(widget->As<unity::Component>(), std::move(entry));
}

// A choice row opens its drawer; the drawer's getter and setter then answer for that row. A text row opens the text box
// instead, and a shortcut its editor.
void DropdownDrawerOptionWidget_OnDropdownDrawerOptionSelected_Hook(auto original, DropdownDrawerOptionWidget* _this)
{
  drawer_mod_row = ModDrawerRowOf(_this->Context());
  if (const auto* text = drawer_mod_row ? std::get_if<mod_settings::Text>(&drawer_mod_row->control) : nullptr)
    return OpenModText(_this, *std::exchange(drawer_mod_row, nullptr), *text);
  if (drawer_mod_row && std::holds_alternative<mod_settings::Keys>(drawer_mod_row->control)) {
    OpenShortcutEditor(_this->As<unity::Component>(), *std::exchange(drawer_mod_row, nullptr));
    return;
  }
  original(_this);
}

// --- Row values ---

// A value shown at the right of a row, before the arrow: the current one of a choice, text or shortcut row, and the
// unsaved changes on the row that opens Mod Settings. The game's row has no label for it, so the mod adds one, to the
// game's own choice rows too. The label stays with its widget when the game pools it.
struct RowValueLabel {
  il2cpp::GcHandle widget, text;
  // The value for the row the widget shows now; empty for none.
  std::string (*value)(il2cpp::Object* widget) = nullptr;
  std::string shown;
  float       row_height = 0.0f;
};
std::vector<RowValueLabel> row_value_labels;

// The current choice of a drawer row as its drawer names it; empty when the row has none.
std::string ChoiceValueText(DropdownDrawerOptionContext* option)
{
  if (const auto* row = ModDrawerRowOf(option)) {
    if (const auto* typed = std::get_if<mod_settings::Text>(&row->control)) {
      auto text = mod_settings::TextValue(*row);
      if (text.empty())
        return std::string(Translate(typed->blank));
      // The row has no room for a whole path.
      return typed->image ? text.substr(text.find_last_of("/\\") + 1) : text;
    }
    if (std::holds_alternative<mod_settings::Keys>(row->control))
      return mod_settings::KeysText(*row);
    const auto& labels = std::get<mod_settings::Choice>(row->control).labels;
    const auto  index  = mod_settings::ChoiceValue(*row);
    return index >= 0 && std::cmp_less(index, labels.size()) ? std::string(Translate(labels[index])) : std::string();
  }
  auto* drawer = option ? option->Drawer() : nullptr;
  auto* items  = drawer ? drawer->Items() : nullptr;
  auto* getter = items ? drawer->SelectedIndexGetter() : nullptr;
  if (!getter)
    return {};
  int32_t index = -1;
  try {
    index = il2cpp::InvokeBound<int32_t>(getter);
  } catch (...) {
    return {};
  }
  auto* button = il2cpp::At(items, index);
  auto* text   = button ? button->MainText() : nullptr;
  return text ? il2cpp::ToUtf8(Localizer::Localise(text)) : std::string();
}

// Whether `option` is the row on the game's main Settings page that opens Mod Settings.
bool OpensModSettings(SettingsOptionContext* option)
{
  return option && settings_query.Owns(reinterpret_cast<Il2CppDelegate*>(option->Query()))
         && option->HasLabel(Translate(mod_settings::kRootTitle));
}

// Nothing when every change is saved.
std::string UnsavedValueText(SettingsOptionContext* option)
{ return OpensModSettings(option) && Config::UnsavedChanges() != 0 ? mod_settings::UnsavedText() : std::string(); }

unity::TMP_Text* NewRowValueText(TextLocalizer* label, unity::RectTransform* row)
{
  auto* target = label ? label->Target() : nullptr;
  auto* source = target ? target->As<unity::TMP_Text>() : nullptr;
  auto* font   = source ? source->font() : nullptr;
  if (!font)
    return nullptr;
  il2cpp::GcHandle root;
  auto*            rect   = unity::CreateUiObject("CommunityMod_RowValue", row, root);
  auto*            object = rect ? rect->gameObject() : nullptr;
  auto*            text   = object ? object->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!text)
    return nullptr;
  text->SetFont(font);
  text->SetFontSize(source->fontSize());
  text->SetAlignment(unity::TMP_Text::Alignment::Right);
  text->SetRaycastTarget(false);
  text->SetEnableWordWrapping(false);
  text->SetOverflowMode(unity::TMP_Text::Overflow::Ellipsis);
  text->SetRichText(false);
  if (auto* layout = object->AddComponent<unity::LayoutElement>())
    layout->SetIgnoreLayout(true);
  object->SetActive(true);
  return text;
}

void RefreshRowValue(RowValueLabel& entry)
{
  auto* widget = entry.widget.Get<il2cpp::Object>();
  auto* text   = entry.text.Get<unity::TMP_Text>();
  if (auto value = entry.value(widget); value != entry.shown) {
    text->SetText(value);
    entry.shown = std::move(value);
  }
  // The row has its size only once laid out. The value takes the right half of the row, less the arrow, whose size
  // follows the row's height.
  auto*       rect   = text->gameObject()->GetComponent<unity::RectTransform>();
  auto*       row    = widget->As<unity::Component>()->gameObject()->GetComponent<unity::RectTransform>();
  const float height = row ? row->rect().height : 0.0f;
  if (!rect || height == entry.row_height)
    return;
  entry.row_height = height;
  rect->SetAnchorMin({0.5f, 0.0f});
  rect->SetAnchorMax({1.0f, 1.0f});
  rect->SetOffsetMin({0.0f, 0.0f});
  rect->SetOffsetMax({-0.65f * height, 0.0f});
}

template <typename WidgetT> void ShowRowValue(WidgetT* widget, std::string (*value)(il2cpp::Object*))
{
  std::erase_if(row_value_labels, [](const RowValueLabel& entry) {
    return !unity::Alive(entry.widget.Get()) || !unity::Alive(entry.text.Get());
  });
  for (auto& entry : row_value_labels)
    if (entry.widget.Get() == widget)
      return RefreshRowValue(entry);
  auto* component = widget->template As<unity::Component>();
  auto* object    = component ? component->gameObject() : nullptr;
  auto* row       = object ? object->template GetComponent<unity::RectTransform>() : nullptr;
  auto* text      = row ? NewRowValueText(widget->label(), row) : nullptr;
  if (!text)
    return;
  row_value_labels.push_back({il2cpp::GcHandle::Weak(widget), il2cpp::GcHandle::Weak(text), value});
  RefreshRowValue(row_value_labels.back());
}

void DropdownDrawerOptionWidget_OnDidBindContext_Hook(auto original, DropdownDrawerOptionWidget* _this)
{
  original(_this);
  ShowModRowHelp(_this, ModDrawerRowOf(_this->Context()));
  ShowRowValue(_this, [](il2cpp::Object* widget) {
    return ChoiceValueText(static_cast<DropdownDrawerOptionWidget*>(widget)->Context());
  });
}

void CategoryOptionWidget_OnDidBindContext_Hook(auto original, CategoryOptionWidget* _this)
{
  original(_this);
  // A widget that showed the row before may now show another.
  const bool labelled =
      std::ranges::any_of(row_value_labels, [&](const auto& entry) { return entry.widget.Get() == _this; });
  if (labelled || OpensModSettings(_this->Context()))
    ShowRowValue(_this, [](il2cpp::Object* widget) {
      return UnsavedValueText(static_cast<CategoryOptionWidget*>(widget)->Context());
    });
}

// The drawer changes a value without redrawing the row it came from, and the game can apply its own later. Changes can
// also be made and saved while the row that opens Mod Settings is on screen.
void RowValuesFrame()
{
  static Throttle throttle(std::chrono::milliseconds(250));
  if (row_value_labels.empty() || !throttle.Due())
    return;
  for (auto& entry : row_value_labels) {
    auto* widget = entry.widget.Get<il2cpp::Object>();
    if (unity::Alive(widget) && unity::Alive(entry.text.Get()) && unity::ActiveAndEnabled(widget))
      RefreshRowValue(entry);
  }
}

// --- Building the pages ---

#if _WIN32 || __APPLE__
// Chat opens the existing notification page. Keep its real parent for search and the normal Notifications route.
struct DesktopPrivacyLink {
  il2cpp::GcHandle link, destination;
  bool             from_chat = false;

  SettingsContainerContext* Follow(SettingsContainerContext* page, SettingsContainerContext* shown)
  {
    auto* shortcut = link.Get<SettingsContainerContext>();
    auto* target   = destination.Get<SettingsContainerContext>();
    if (!shortcut || !target || !page)
      return page;
    if (page == shortcut) {
      from_chat = true;
      return target;
    }
    if (from_chat && shown == target && page == target->Parent()) {
      from_chat = false;
      return shortcut->Parent();
    }
    if (page == target && shown != target)
      from_chat = false;
    return page;
  }
};
DesktopPrivacyLink& desktop_privacy = *new DesktopPrivacyLink;
#endif

class ModPageBuilder
{
public:
  ModPageBuilder(SettingsSectionDirector* director, SettingsContext* context)
      : director_(director)
      , context_(context)
  {
  }

  // The Mod Settings page, built off-screen so the game sees a complete category when it is added. Null when any
  // row could not be added.
  SettingsCategoryContext* Build(SettingsContainerContext* staged)
  {
    // The game builds Settings afresh each time it opens; the previous page's drawers go with it.
    mod_drawers.clear();
    drawer_mod_row = nullptr;
    std::map<std::string_view, SettingsContainerContext*> pages;
    for (const auto& page : mod_settings::Pages()) {
      auto* added = AddPage(page.parent.empty() ? staged : pages[page.parent], Translate(page.title));
      if (!added)
        return nullptr;
      pages[page.title] = added;
    }
    for (const auto& row : mod_settings::Rows()) {
      if (!Add(pages[row.page], row))
        return nullptr;
#if _WIN32 || __APPLE__
      if (row.key == "streamer_keep_chat_closed") {
        auto* link = AddPage(pages[row.page], Translate(mod_settings::kDesktopPrivacy));
        if (!link)
          return nullptr;
        desktop_privacy = {il2cpp::GcHandle::Weak(link), il2cpp::GcHandle::Weak(pages.at(mod_settings::kNotify))};
      }
#endif
    }
    return static_cast<SettingsCategoryContext*>(pages[mod_settings::kRootTitle]);
  }

  // The Mod Settings page with only `rows`, from any page. `drawers` gets the drawers it adds. Null when any row could
  // not be added.
  SettingsCategoryContext* BuildMatches(SettingsContainerContext* staged, const std::vector<const Row*>& rows,
                                        std::vector<il2cpp::Object*>& drawers)
  {
    matches_         = true;
    auto*      page  = AddPage(staged, Translate(mod_settings::kRootTitle));
    const bool built = page && std::ranges::all_of(rows, [&](const Row* row) { return Add(page, *row); });
    drawers          = std::move(added_drawers_);
    if (built)
      return page;
    for (auto* drawer : std::exchange(drawers, {}))
      mod_drawers.erase(drawer);
    return nullptr;
  }

private:
  SettingsCategoryContext* AddPage(SettingsContainerContext* parent, std::string_view name)
  {
    if (!query_)
      query_ = Delegate<SettingsContext::AddCategory>("AddCategory", 3, settings_query.method());
    if (!query_ || !parent)
      return nullptr;
    auto* title = il2cpp::NewString(name);
    auto* added = context_->Call<"AddCategory", SettingsContext::AddCategory>(parent, title, title,
                                                                              query_.Get<SettingsDelegate>());
    return added && added->HasLabel(name) ? added : nullptr;
  }

  template <typename F>
  il2cpp::GcHandle Delegate(std::string_view factory, size_t parameter, const MethodInfo* callback)
  { return SettingsContext::Delegate(SettingsContext::Class::Method<F>(factory), parameter, director_, callback); }

  il2cpp::GcHandle DrawerDelegate(size_t parameter, const MethodInfo* callback)
  { return SettingsContext::Delegate(DropdownDrawerDataContext::Constructor(), parameter, director_, callback); }

  // The option just added to `parent`, labelled `identifier`, given the mod's query so it is known as the mod's.
  bool Claim(SettingsContainerContext* parent, int32_t before, std::string_view identifier)
  {
    auto* added = parent->ChildCount() == before + 1 ? parent->LastChild() : nullptr;
    if (!added || !added->HasLabel(identifier))
      return false;
    added->SetQuery(query_.Get<SettingsDelegate>());
    return ModRowOf(added).row != nullptr;
  }

  bool AddText(SettingsContainerContext* parent, const std::string& identifier)
  {
    const auto before = parent->ChildCount();
    if (!text_)
      text_ = Delegate<SettingsContext::AddText>("AddText", 2, text_get.method());
    context_->Call<"AddText", SettingsContext::AddText>(parent, il2cpp::NewString(identifier),
                                                        text_.Get<SettingsDelegate>(), query_.Get<SettingsDelegate>());
    return Claim(parent, before, identifier);
  }

  bool Add(SettingsContainerContext* parent, const Row& row)
  {
    if (!parent)
      return false;
    const auto id     = matches_ ? std::string(kModMatchPrefix) + row.Id() : row.Id();
    const auto before = parent->ChildCount();
    if (std::holds_alternative<mod_settings::Toggle>(row.control)
        || std::holds_alternative<mod_settings::ListItem>(row.control)) {
      if (!toggle_get_)
        toggle_get_ = Delegate<SettingsContext::AddToggle>("AddToggle", 2, toggle_get.method());
      if (!toggle_set_)
        toggle_set_ = Delegate<SettingsContext::AddToggle>("AddToggle", 3, toggle_set.method());
      context_->Call<"AddToggle", SettingsContext::AddToggle>(
          parent, il2cpp::NewString(id), toggle_get_.Get<SettingsDelegate>(), toggle_set_.Get<SettingsDelegate>());
      return Claim(parent, before, id);
    }
    if (const auto* number = std::get_if<mod_settings::Number>(&row.control)) {
      if (!slider_get_)
        slider_get_ = Delegate<SettingsContext::AddSlider>("AddSlider", 2, slider_get.method());
      if (!slider_set_)
        slider_set_ = Delegate<SettingsContext::AddSlider>("AddSlider", 3, slider_set.method());
      context_->Call<"AddSlider", SettingsContext::AddSlider>(
          parent, il2cpp::NewString(id), slider_get_.Get<SettingsDelegate>(), slider_set_.Get<SettingsDelegate>(),
          query_.Get<SettingsDelegate>(), nullptr, number->whole, number->slider_min, number->slider_max);
      return Claim(parent, before, id);
    }
    if (const auto* button = std::get_if<mod_settings::Button>(&row.control)) {
      const auto press = Delegate<SettingsContext::AddButtonAndText>("AddButtonAndText", 3, mod_button_press.method());
      const auto text  = Delegate<SettingsContext::AddButtonAndText>("AddButtonAndText", 4, text_get.method());
      if (!press || !text)
        return false;
      context_->Call<"AddButtonAndText", SettingsContext::AddButtonAndText>(
          parent, il2cpp::NewString(id), il2cpp::NewString(Translate(button->label)), press.Get<SettingsDelegate>(),
          text.Get<SettingsDelegate>(), il2cpp::NewString(""));
      return Claim(parent, before, id);
    }
    const auto* choice = std::get_if<mod_settings::Choice>(&row.control);
    if (choice || std::holds_alternative<mod_settings::Text>(row.control)
        || std::holds_alternative<mod_settings::Keys>(row.control)) {
      // Like Graphics Settings > Fullscreen: the row opens a drawer of buttons at the side, one per choice. The
      // row shows its own name, so its identifier is the label; the drawer says which setting it changes. Text and
      // shortcut rows look the same and never open their drawer.
      if (!drawer_get_)
        drawer_get_ = DrawerDelegate(2, drawer_get.method());
      if (!drawer_set_)
        drawer_set_ = DrawerDelegate(1, drawer_set.method());
      std::vector<std::string_view> labels = choice ? choice->labels : std::vector<std::string_view>{row.label};
      for (auto& label : labels)
        label = Translate(label);
      auto drawer = il2cpp::GcHandle::Strong(DropdownDrawerDataContext::New(labels, drawer_set_.Get<SettingsDelegate>(),
                                                                            drawer_get_.Get<SettingsDelegate>()));
      if (!drawer)
        return false;
      const auto label = ModRowText({&row, matches_});
      context_->Call<"AddDropdownDrawer", SettingsContext::AddDropdownDrawer>(
          parent, il2cpp::NewString(label), drawer.Get<DropdownDrawerDataContext>(), query_.Get<SettingsDelegate>());
      auto* added = parent->ChildCount() == before + 1 ? parent->LastChild() : nullptr;
      if (!added || !added->HasLabel(label))
        return false;
      auto* key        = drawer.Get<il2cpp::Object>();
      mod_drawers[key] = {std::move(drawer), &row};
      added_drawers_.push_back(key);
      return ModDrawerRowOf(added->As<DropdownDrawerOptionContext>()) == &row;
    }
    return AddText(parent, id);
  }

  SettingsSectionDirector* director_;
  SettingsContext*         context_;
  // Building the filter box's matches.
  bool                         matches_ = false;
  std::vector<il2cpp::Object*> added_drawers_;
  il2cpp::GcHandle query_, text_, toggle_get_, toggle_set_, slider_get_, slider_set_, drawer_get_, drawer_set_;
};

// --- Mod Version ---

// A row below Game Version on the game's General page, with the same Copy button and, right of it, the mod logo, which
// opens the popup about the mod.
constexpr std::string_view                  kModVersionLabel = "Mod Version";
mod_settings::NativeCallback<Il2CppString*> mod_version_get;
mod_settings::NativeCallback<void>          mod_version_copy;

Il2CppString* ModVersionGet(Il2CppObject*, const MethodInfo*)
{ return il2cpp::NewString(ModVersion()); }

void ModVersionCopy(Il2CppObject* director, const MethodInfo*)
{ static_cast<SettingsSectionDirector*>(director)->CopyText(ModVersion()); }

void AddModVersion(SettingsSectionDirector* director, SettingsContext* context, SettingsContainerContext* root)
{
  constexpr std::string_view kGameVersion = "game_settings_option_18";
  for (auto* child : *root->Children()) {
    auto* page = child ? child->As<SettingsContainerContext>() : nullptr;
    if (!page || !page->Children())
      continue;
    for (auto* option : *page->Children()) {
      auto* game = option && option->HasLabel(kGameVersion) ? option->As<ButtonAndTextOptionContext>() : nullptr;
      auto* copy = game && game->Button() ? game->Button()->MainText() : nullptr;
      if (!copy)
        continue;
      const auto factory = SettingsContext::Class::Method<SettingsContext::AddButtonAndText>("AddButtonAndText");
      const auto press   = SettingsContext::Delegate(factory, 3, director, mod_version_copy.method());
      const auto get     = SettingsContext::Delegate(factory, 4, director, mod_version_get.method());
      const auto before  = page->ChildCount();
      if (!press || !get)
        return;
      context->Call<"AddButtonAndText", SettingsContext::AddButtonAndText>(
          page, il2cpp::NewString(Translate(kModVersionLabel)), il2cpp::NewString(copy->Identifier()),
          press.Get<SettingsDelegate>(), get.Get<SettingsDelegate>(), il2cpp::NewString(""));
      if (page->ChildCount() == before + 1)
        page->MoveLastChildAfter(game);
      return;
    }
  }
}

// The Copy button gives up room at its right end for the logo button. The game pools the row's widget, so one that
// later shows another row gets its button's width back.
struct ModVersionLogo {
  il2cpp::GcHandle widget, copy, button;
  // Where the game has the Copy button's right and top edges.
  unity::Vector2 offset_max{};
  bool           shown = false;
};
std::map<il2cpp::Object*, ModVersionLogo> mod_version_logos;
mod_settings::NativeCallback<void>        mod_version_about;

void ModVersionAbout(Il2CppObject* receiver, const MethodInfo*)
{
  const auto found = mod_version_logos.find(static_cast<il2cpp::Object*>(receiver));
  if (found != mod_version_logos.end() && found->second.shown)
    OpenModAbout(found->second.copy.Get<unity::Component>());
}

bool ModVersionLogoAlive(const ModVersionLogo& logo)
{ return unity::Alive(logo.widget.Get()) && unity::Alive(logo.copy.Get()) && unity::Alive(logo.button.Get()); }

unity::GameObject* NewModVersionLogo(il2cpp::Object* widget, unity::Transform* parent)
{
  auto*      sprite = ModLogoSprite();
  const auto action =
      il2cpp::GcHandle::Strong(unity::UnityAction::New(widget, il2cpp::Method(mod_version_about.method())));
  il2cpp::GcHandle part, face;
  auto*            rect = sprite && action ? unity::CreateUiObject("CommunityMod_About", parent, part) : nullptr;
  if (!rect)
    return nullptr;
  auto* object = part.Get<unity::GameObject>();
  auto* image  = object->AddComponent<unity::Image>();
  auto* button = image ? object->AddComponent<unity::Button>() : nullptr;
  auto* inner  = button ? unity::CreateUiObject("Logo", rect, face) : nullptr;
  auto* logo   = inner ? face.Get<unity::GameObject>()->AddComponent<unity::Image>() : nullptr;
  if (!logo || !button->AddListener(action.Get<unity::UnityAction>())) {
    unity::Destroy(object);
    return nullptr;
  }
  image->SetColor({0.18f, 0.34f, 0.43f, 1.0f});
  button->SetTargetGraphic(image);
  inner->Place({0.12f, 0.12f}, {0.88f, 0.88f}, {0.5f, 0.5f}, {0.0f, 0.0f}, {0.0f, 0.0f});
  logo->SetSprite(sprite);
  logo->SetPreserveAspect(true);
  // A press goes to the button behind it.
  logo->SetRaycastTarget(false);
  if (auto* layout = object->AddComponent<unity::LayoutElement>())
    layout->SetIgnoreLayout(true);
  face.Get<unity::GameObject>()->SetActive(true);
  return object;
}

// Gives the logo button the Copy button's frame, so it reads as a button too. The game can change that frame once the
// row has been drawn.
void StyleModVersionLogo(unity::GameObject* copy, unity::Image* frame)
{
  for (auto* image : il2cpp::Items(copy->GetComponentsInChildren<unity::Image>(false))) {
    auto* sprite = image && image->isActiveAndEnabled() ? image->sprite() : nullptr;
    if (!sprite || image->color().a < 0.5f)
      continue;
    if (frame->sprite() != sprite) {
      frame->SetSprite(sprite);
      frame->SetType(unity::Image::Type::Sliced);
    }
    frame->SetColor(image->color());
    return;
  }
}

// A square at the right end of the room the game gave the Copy button, which ends short of it.
void PlaceModVersionLogo(const ModVersionLogo& logo)
{
  // Share of the button's height left between the two.
  constexpr float kGap   = 0.15f;
  auto*           copy   = logo.copy.Get<unity::Component>()->gameObject()->GetComponent<unity::RectTransform>();
  auto*           button = logo.button.Get<unity::GameObject>()->GetComponent<unity::RectTransform>();
  const float     side   = copy ? copy->rect().height : 0.0f;
  // Not laid out yet.
  if (!button || side <= 0.0f)
    return;
  const float right = logo.offset_max.x - side * (1.0f + kGap);
  if (const auto edge = copy->offsetMax(); std::abs(edge.x - right) > 0.5f)
    copy->SetOffsetMax({right, edge.y});
  const auto corner = copy->anchorMax();
  button->Place(corner, corner, {1.0f, 1.0f}, {side, side}, {logo.offset_max.x, copy->offsetMax().y});
  if (auto* frame = button->gameObject()->GetComponent<unity::Image>())
    StyleModVersionLogo(copy->gameObject(), frame);
  button->gameObject()->SetActive(true);
}

void ShowModVersionLogo(ButtonAndTextOptionWidget* widget, bool show)
{
  std::erase_if(mod_version_logos, [](const auto& entry) { return !ModVersionLogoAlive(entry.second); });
  auto  found = mod_version_logos.find(widget);
  auto* copy  = widget->button();
  auto* rect =
      unity::Alive(copy) ? copy->As<unity::Component>()->gameObject()->GetComponent<unity::RectTransform>() : nullptr;
  if (!rect || (!show && found == mod_version_logos.end()))
    return;
  if (found == mod_version_logos.end()) {
    auto* button = NewModVersionLogo(widget, rect->parent());
    if (!button)
      return;
    found = mod_version_logos
                .emplace(widget, ModVersionLogo{il2cpp::GcHandle::Weak(widget), il2cpp::GcHandle::Weak(copy),
                                                il2cpp::GcHandle::Weak(button)})
                .first;
  }
  auto& logo = found->second;
  if (show == logo.shown)
    return;
  logo.shown = show;
  if (show) {
    logo.offset_max = rect->offsetMax();
    PlaceModVersionLogo(logo);
  } else {
    logo.button.Get<unity::GameObject>()->SetActive(false);
    rect->SetOffsetMax({logo.offset_max.x, rect->offsetMax().y});
  }
}

// The row gets its size some frames after it is bound.
void ModVersionLogosFrame()
{
  static Throttle throttle(std::chrono::milliseconds(100));
  if (mod_version_logos.empty() || !throttle.Due())
    return;
  for (const auto& [widget, logo] : mod_version_logos)
    if (logo.shown && ModVersionLogoAlive(logo) && logo.widget.Get<ButtonAndTextOptionWidget>()->isActiveAndEnabled())
      PlaceModVersionLogo(logo);
}

void ButtonAndTextOptionWidget_SetWidgetData_Hook(auto original, ButtonAndTextOptionWidget* _this)
{
  StreamerReleaseSettingsValue(_this);
  ModRow_SetWidgetData_Hook(original, _this);
  StreamerMaskSettingsValue(_this);
  ShowModButton(_this);
  ShowModRowHelp(_this, ModRowOf(_this->Context()).row);
  auto* context = _this->Context();
  ShowModVersionLogo(_this, context && context->HasLabel(Translate(kModVersionLabel)));
}

// --- Settings search ---

// The box searches the Mod Settings page and the current page in the game's Settings tree. Its matching rows can be
// changed directly on the results page.
struct ModSearch {
  // The game owns these settings contexts.
  il2cpp::GcHandle director, context, page, root_page;
  // The screen, the page it shows and the page of matches.
  il2cpp::GcHandle settings, shown, matches, settings_results;
  il2cpp::GcHandle box;
  bool             visible = false, failed = false;
  float            height = 0.0f;
  // The text last typed, when, and the text the page is filtered by.
  std::string                           typed, query;
  std::chrono::steady_clock::time_point typed_at;
  // The drawers of the matches shown, which go with them.
  std::vector<il2cpp::Object*> drawers;
  // The mod is changing the page itself.
  bool opening = false;
  enum class Domain : uint8_t { None, Mod, Settings } domain = Domain::None;
};
ModSearch& mod_search = *new ModSearch;

struct SettingsChildrenSnapshot {
  il2cpp::GcHandle container;
  std::vector<il2cpp::GcHandle> children;
};
std::unordered_map<il2cpp::Object*, SettingsChildrenSnapshot>& settings_children_snapshots =
    *new std::unordered_map<il2cpp::Object*, SettingsChildrenSnapshot>;

void CaptureSettingsChildren(SettingsContainerContext* container)
{
  if (!container || settings_children_snapshots.contains(container))
    return;
  settings_children_snapshots[container].container = il2cpp::GcHandle::Weak(reinterpret_cast<Il2CppObject*>(container));
  if (auto* children = container->Children())
    for (auto* child : *children)
      if (child)
        settings_children_snapshots[container].children.push_back(
            il2cpp::GcHandle::Strong(reinterpret_cast<Il2CppObject*>(child)));
}

void RestoreSettingsTree(bool discard_snapshot)
{
  if (auto* results = mod_search.settings_results.Get<SettingsContainerContext>(); results && results->Children()) {
    std::vector<SettingsOptionContext*> current;
    for (auto* child : *results->Children())
      if (child)
        current.push_back(child);
    for (auto* child : current)
      results->RemoveChild(child);
  }
  for (auto& [_, snapshot] : settings_children_snapshots) {
    auto* container = snapshot.container.Get<SettingsContainerContext>();
    if (!container || !container->Children())
      continue;
    std::vector<SettingsOptionContext*> current;
    for (auto* child : *container->Children())
      if (child)
        current.push_back(child);
    for (auto* child : current)
      container->RemoveChild(child);
    for (auto& held : snapshot.children)
      if (auto* child = held.Get<SettingsOptionContext>())
        container->AddChild(child);
  }
  if (discard_snapshot) {
    settings_children_snapshots.clear();
    mod_search.settings_results.Reset();
  }
}

void CollectSettingsResultOptions(SettingsOptionContext* option, std::vector<SettingsOptionContext*>& results,
                                  bool parent_matches = false)
{
  if (!option)
    return;
  bool matches = parent_matches || mod_search.query.empty();
  if (!matches) {
    if (auto* label = option->Label()) {
      const auto  id   = label->Identifier();
      const auto  name = il2cpp::ToUtf8(LocaleUtilities::Localize(label));
      const auto* row  = ModRowOf(option).row;
      matches          = SearchMatches(id, mod_search.query) || SearchMatches(name, mod_search.query)
                         || (row && mod_settings::RowMatches(*row, mod_search.query));
    }
  }
  if (auto* container = option->As<SettingsContainerContext>()) {
    if (auto* children = container->Children())
      for (auto* child : *children)
        CollectSettingsResultOptions(child, results, matches);
    return;
  }
  if (matches)
    results.push_back(option);
}

SettingsContainerContext* SettingsSearchResultsPage(SettingsContainerContext* scope)
{
  auto* results = mod_search.settings_results.Get<SettingsContainerContext>();
  if (results) {
    results->SetParent(scope);
    return results;
  }

  auto* context  = mod_search.context.Get<SettingsContext>();
  auto* director = mod_search.director.Get<SettingsSectionDirector>();
  auto  staged   = il2cpp::GcHandle::Strong(il2cpp::New<SettingsContainerContext>());
  if (!context || !director || !staged)
    return nullptr;
  const auto factory = SettingsContext::Class::Method<SettingsContext::AddCategory>("AddCategory");
  auto       query   = SettingsContext::Delegate(factory, 3, director, settings_query.method());
  if (!query)
    return nullptr;
  const auto title = GameText("emojis_group_search_results", "emojis", "Search Results", false);
  auto*      page  = context->Call<"AddCategory", SettingsContext::AddCategory>(
      staged.Get<SettingsContainerContext>(), il2cpp::NewString(title), il2cpp::NewString(title),
      query.Get<SettingsDelegate>());
  if (!page || !page->HasLabel(title))
    return nullptr;
  staged.Get<SettingsContainerContext>()->RemoveChild(page);
  if (staged.Get<SettingsContainerContext>()->ChildCount() != 0 || page->Parent())
    return nullptr;
  page->SetParent(scope);
  mod_search.settings_results       = il2cpp::GcHandle::Strong(reinterpret_cast<Il2CppObject*>(page));
  return page;
}

SettingsContainerContext* PrepareSettingsSearch(SettingsContainerContext* scope)
{
  if (!scope)
    return nullptr;
  RestoreSettingsTree(false);
  std::vector<SettingsOptionContext*> options;
  CollectSettingsResultOptions(scope, options);
  auto* results = SettingsSearchResultsPage(scope);
  if (!results)
    return nullptr;
  for (auto* option : options)
    if (auto* parent = option->Parent()) {
      CaptureSettingsChildren(parent);
      parent->RemoveChild(option);
      results->AddChild(option);
    }
  return results;
}

// In the title bar's units.
constexpr float kModSearchMinHeight = 32.0f;
constexpr float kModSearchMaxHeight = 56.0f;
constexpr float kModSearchWidth     = 360.0f;
constexpr float kModSearchGap       = 12.0f;
// The text's size as a share of the box's height.
constexpr float kModSearchFontShare = 0.46f;

unity::TMP_InputField* ModSearchBox()
{
  auto* box = mod_search.box.Get<unity::TMP_InputField>();
  return unity::Alive(box) ? box : nullptr;
}

GameSettingsViewController* ModSearchScreen()
{
  auto* settings = mod_search.settings.Get<GameSettingsViewController>();
  return unity::Alive(settings) ? settings : nullptr;
}

// Whether the Settings screen shows the Mod Settings page, filtered or not, rather than one of the pages below it.
bool OnModSearchPage()
{
  auto* shown = mod_search.shown.Get();
  return shown && (shown == mod_search.page.Get() || shown == mod_search.matches.Get());
}

bool IsOnSettingsTree(SettingsOptionContext* page)
{
  auto* root = mod_search.root_page.Get<SettingsContainerContext>();
  for (auto* current = page; current; current = current->Parent())
    if (current == root)
      return true;
  return false;
}

ModSearch::Domain SearchDomain(SettingsContainerContext* page)
{
  if (!page)
    return ModSearch::Domain::None;
  if (page == mod_search.page.Get() || page == mod_search.matches.Get())
    return ModSearch::Domain::Mod;
  if (IsOnSettingsTree(page))
    return ModSearch::Domain::Settings;
  return ModSearch::Domain::None;
}

void ShowModSearchBox(bool show)
{
  auto* box = ModSearchBox();
  if (box && show != std::exchange(mod_search.visible, show))
    box->gameObject()->SetActive(show);
}

bool FilterModSettings(GameSettingsViewController* settings, const std::string& query);

void GameSettingsViewController_OnCategorySelected_Hook(auto original, GameSettingsViewController* _this,
                                                        SettingsContainerContext* page)
{
  if (mod_search.settings.Get() != _this) {
    // Another screen gets its own box.
    RestoreSettingsTree(true);
    ShowModSearchBox(false);
    mod_search.box.Reset();
    mod_search.visible  = false;
    mod_search.settings = il2cpp::GcHandle::Weak(_this);
    mod_search.failed   = false;
    mod_search.domain   = ModSearch::Domain::None;
  }
  const bool returning_from_results = !mod_search.opening && mod_search.settings_results.Get()
                                      && mod_search.shown.Get() == mod_search.settings_results.Get()
                                      && page != mod_search.settings_results.Get()
                                      && SearchDomain(page) == ModSearch::Domain::Settings;
  if (returning_from_results) {
    RestoreSettingsTree(true);
    mod_search.query.clear();
    mod_search.typed.clear();
    if (auto* box = ModSearchBox())
      box->SetText("");
  }
#if _WIN32 || __APPLE__
  if (!mod_search.opening && !returning_from_results)
    page = desktop_privacy.Follow(page, mod_search.shown.Get<SettingsContainerContext>());
#endif
  const auto domain = SearchDomain(page);
  const bool apply_settings_query_to_mod = !mod_search.opening && mod_search.domain == ModSearch::Domain::Settings
                                           && domain == ModSearch::Domain::Mod && !mod_search.query.empty();
  if (!mod_search.opening && domain != mod_search.domain) {
    if (mod_search.domain == ModSearch::Domain::Settings)
      RestoreSettingsTree(true);
    if (!apply_settings_query_to_mod) {
      mod_search.query.clear();
      mod_search.typed.clear();
      if (auto* box = ModSearchBox())
        box->SetText("");
    }
  }
  mod_search.domain = domain;
  auto* target_page = page;
  if (!mod_search.opening && domain == ModSearch::Domain::Settings && !mod_search.query.empty()) {
    if (auto* results = PrepareSettingsSearch(page))
      target_page = results;
  }
  original(_this, target_page);
  mod_search.shown = target_page ? il2cpp::GcHandle::Weak(target_page) : il2cpp::GcHandle();
  ShowModSearchBox(domain != ModSearch::Domain::None);
  if (apply_settings_query_to_mod)
    FilterModSettings(_this, mod_search.query);
}

// The text of the title bar, where the box goes.
unity::TMP_Text* ModSearchTitle(GameSettingsViewController* settings)
{
  auto* title  = settings->title();
  auto* target = title ? title->Target() : nullptr;
  auto* text   = target ? target->As<unity::TMP_Text>() : nullptr;
  return unity::Alive(text) ? text : nullptr;
}

void CreateModSearchBox(GameSettingsViewController* settings)
{
  auto*       title   = ModSearchTitle(settings);
  auto*       rect    = title ? SearchRectOf(title) : nullptr;
  auto*       parent  = rect ? rect->parent() : nullptr;
  auto*       bar     = parent ? parent->As<unity::RectTransform>() : nullptr;
  const char* failure = "the Settings screen has no title to place it by";
  auto*       box     = bar ? CreateSearchBox(bar, failure) : nullptr;
  if (!box) {
    mod_search.failed    = true;
    static bool reported = false;
    if (!std::exchange(reported, true))
      spdlog::warn("[ModSettings] no filter box: {}", failure);
    return;
  }
  mod_search.box     = il2cpp::GcHandle::Weak(box);
  mod_search.height  = 0.0f;
  mod_search.visible = true;
  // Until it has a place.
  ShowModSearchBox(false);
}

// Puts the box in the title bar, level with the title and ending where the list does, clear of the title's text.
// Measured where they are drawn, each frame: the layout settles after the screen opens. False until the title has been
// drawn.
bool PlaceModSearchBox(GameSettingsViewController* settings, unity::TMP_InputField* box)
{
  auto* title      = ModSearchTitle(settings);
  auto* panel      = settings->optionPanel();
  auto* title_rect = title ? SearchRectOf(title) : nullptr;
  auto* panel_rect = unity::Alive(panel) ? SearchRectOf(panel) : nullptr;
  auto* box_rect   = SearchRectOf(box);
  auto* parent     = box_rect ? box_rect->parent() : nullptr;
  auto* bar        = parent ? parent->As<unity::RectTransform>() : nullptr;
  if (!title_rect || !panel_rect || !bar)
    return false;
  const auto text = title->textBounds();
  if (text.extents.x <= 0.0f)
    return false;
  const auto list = panel_rect->rect();
  const auto area = bar->rect();
  const auto title_end =
      bar->InverseTransformPoint(title_rect->TransformPoint({text.center.x + text.extents.x, text.center.y, 0.0f}));
  const auto list_corner =
      bar->InverseTransformPoint(panel_rect->TransformPoint({list.x + list.width, list.y + list.height, 0.0f}));
  // The title is in the middle of the bar, and the list starts below the bar.
  const float bar_height = 2.0f * (title_end.y - list_corner.y);
  const float height     = std::clamp(0.8f * bar_height, kModSearchMinHeight, kModSearchMaxHeight);
  const float right      = list_corner.x - kModSearchGap;
  const float room       = right - (title_end.x + 2.0f * kModSearchGap);
  const float width      = std::clamp(room, 2.0f * height, kModSearchWidth);
  // Anchored at the bar's centre.
  box_rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {1.0f, 0.5f}, {width, height},
                  {right - (area.x + area.width / 2.0f), title_end.y - (area.y + area.height / 2.0f)});
  if (height != std::exchange(mod_search.height, height))
    box->SetPointSize(kModSearchFontShare * height);
  return true;
}

// Shows the settings that match `query` in place of the Mod Settings page, or the page itself for a blank one. Each
// query builds a new page, under the same title and with the same way back; the game lets go of the last one.
bool FilterModSettings(GameSettingsViewController* settings, const std::string& query)
{
  auto* director = mod_search.director.Get<SettingsSectionDirector>();
  auto* context  = mod_search.context.Get<SettingsContext>();
  auto* page     = mod_search.page.Get<SettingsContainerContext>();
  if (!director || !context || !page)
    return false;
  std::vector<il2cpp::Object*> drawers;
  auto*                        shown = page;
  il2cpp::GcHandle             staged, held;
  if (!query.empty()) {
    staged = il2cpp::GcHandle::Strong(il2cpp::New<SettingsContainerContext>());
    if (!staged)
      return false;
    ModPageBuilder builder(director, context);
    shown = builder.BuildMatches(staged.Get<SettingsContainerContext>(), mod_settings::SearchRows(query), drawers);
    if (!shown)
      return false;
    held = il2cpp::GcHandle::Strong(shown);
    staged.Get<SettingsContainerContext>()->RemoveChild(shown);
    shown->SetParent(page->Parent());
    mod_search.matches = il2cpp::GcHandle::Weak(shown);
  }
  mod_search.opening = true;
  settings->Open(shown);
  mod_search.opening = false;
  for (auto* drawer : std::exchange(mod_search.drawers, std::move(drawers)))
    mod_drawers.erase(drawer);
  return true;
}

// Follows the box's text while the Mod Settings page is on screen.
void ModSearchFrame()
{
  auto* settings = ModSearchScreen();
  if (!settings || !CanvasController::OnScreen(settings))
    return;
  if (!OnModSearchPage() && mod_search.domain != ModSearch::Domain::Settings)
    return ShowModSearchBox(false);
  if (!ModSearchBox() && !mod_search.failed)
    CreateModSearchBox(settings);
  auto* box = ModSearchBox();
  if (!box)
    return;
  if (PlaceModSearchBox(settings, box))
    ShowModSearchBox(true);
  const auto now = std::chrono::steady_clock::now();
  // Only a change in the words filters again; trailing spaces while typing do not.
  if (auto text = std::string(StripAsciiWhitespace(box->text())); text != mod_search.typed) {
    mod_search.typed    = std::move(text);
    mod_search.typed_at = now;
  }
  // A short pause first, as each change draws the whole list again. An emptied box shows the page at once.
  if (mod_search.typed == mod_search.query
      || (!mod_search.typed.empty() && now - mod_search.typed_at < std::chrono::milliseconds(200)))
    return;
  mod_search.query = mod_search.typed;
  bool filtered = false;
  if (mod_search.domain == ModSearch::Domain::Settings) {
    auto* shown = mod_search.shown.Get<SettingsContainerContext>();
    if (shown) {
      if (shown == mod_search.settings_results.Get())
        shown = shown->Parent();
      if (!shown)
        return;
      if (mod_search.query.empty()) {
        RestoreSettingsTree(true);
        mod_search.opening = true;
        settings->Open(shown);
        mod_search.opening = false;
        mod_search.shown = il2cpp::GcHandle::Weak(shown);
      } else {
        auto* results = PrepareSettingsSearch(shown);
        if (!results)
          return;
        mod_search.opening = true;
        settings->Open(results);
        mod_search.opening = false;
        mod_search.shown = il2cpp::GcHandle::Weak(results);
      }
      filtered = true;
    }
  } else {
    filtered = FilterModSettings(settings, mod_search.query);
  }
  if (!filtered) {
    static bool reported = false;
    if (!std::exchange(reported, true))
      spdlog::warn("[ModSettings] the settings could not be filtered");
  }
}

void SettingsSectionDirector_AddGeneralSettings_Hook(auto original, SettingsSectionDirector* _this,
                                                     SettingsContext* context)
{
  original(_this, context);
  if (!context)
    return;
  auto* root = context->Root();
  if (!root || !root->Children())
    return;
  mod_search.root_page = il2cpp::GcHandle::Weak(root);
  for (auto* child : *root->Children())
    if (!child || child->HasLabel(Translate(mod_settings::kRootTitle)))
      return;
  AddModVersion(_this, context, root);

  // The matches of the last Settings screen go with its drawers.
  mod_search.drawers.clear();
  // As in 2.x, build the page off-screen. The game sees a complete category on the final AddChild.
  auto staged = il2cpp::GcHandle::Strong(il2cpp::New<SettingsContainerContext>());
  if (!staged)
    return;
  ModPageBuilder builder(_this, context);
  auto*          page = builder.Build(staged.Get<SettingsContainerContext>());
  if (!page) {
    static bool reported = false;
    if (!std::exchange(reported, true))
      spdlog::warn("[ModSettings] the Mod Settings page could not be built");
    return;
  }
  staged.Get<SettingsContainerContext>()->RemoveChild(page);
  if (staged.Get<SettingsContainerContext>()->ChildCount() != 0 || page->Parent())
    return;
  root->AddChild(page);
  mod_search.director = il2cpp::GcHandle::Weak(_this);
  mod_search.context  = il2cpp::GcHandle::Weak(context);
  mod_search.page     = il2cpp::GcHandle::Weak(page);
}

void ModSettingsFrame()
{
  ModDialogFrame();
  ModAboutFrame();
  TextEntryFrame();
  ShortcutEditorFrame();
  ModSearchFrame();
  RowValuesFrame();
  ModSliderLayoutsFrame();
  ModVersionLogosFrame();
  ModButtonFrame();
  ModRowHelpsFrame();
  if (pending_number && std::chrono::steady_clock::now() >= pending_number->due)
    SaveModNumber();
}

// The game's own shortcuts ask this before they do anything, so they leave the keys to a popup of the mod's too.
bool ShortcutsManager_get_CanUseShortcuts_Hook(auto original)
{ return original() && !unity::Key::IsInputHeld(); }

bool InstallModSettings()
{
  using Director       = SettingsSectionDirector;
  const auto bool_get  = Director::Donor(IL2CPP_TYPE_BOOLEAN, {});
  const auto bool_set  = Director::Donor(IL2CPP_TYPE_VOID, {IL2CPP_TYPE_BOOLEAN});
  const auto float_get = Director::Donor(IL2CPP_TYPE_R4, {});
  const auto float_set = Director::Donor(IL2CPP_TYPE_VOID, {IL2CPP_TYPE_R4});
  const auto int_get   = Director::Donor(IL2CPP_TYPE_I4, {});
  const auto int_set   = Director::Donor(IL2CPP_TYPE_VOID, {IL2CPP_TYPE_I4});
  const auto text      = Director::Donor(IL2CPP_TYPE_STRING, {});
  const auto query     = Director::QueryMethod();
  if (!toggle_get.Initialize(bool_get.Info(), ToggleGet) || !toggle_set.Initialize(bool_set.Info(), ToggleSet)
      || !slider_get.Initialize(float_get.Info(), SliderGet) || !slider_set.Initialize(float_set.Info(), SliderSet)
      || !drawer_get.Initialize(int_get.Info(), DrawerGet) || !drawer_set.Initialize(int_set.Info(), DrawerSet)
      || !text_get.Initialize(text.Info(), TextGet) || !settings_query.Initialize(query.Info(), RowVisible)
      || !slider_value_click.Initialize(InstanceMethodLike<SliderOptionWidget>(IL2CPP_TYPE_VOID, {}).Info(),
                                        SliderValueClick)
      || !row_help_click.Initialize(InstanceMethodLike<unity::Behaviour>(IL2CPP_TYPE_VOID, {}).Info(), RowHelpClick)
      || !mod_version_about.Initialize(InstanceMethodLike<unity::Behaviour>(IL2CPP_TYPE_VOID, {}).Info(),
                                       ModVersionAbout)
      || !mod_version_get.Initialize(text.Info(), ModVersionGet)
      || !mod_button_press.Initialize(Director::Donor(IL2CPP_TYPE_VOID, {}).Info(), ModButtonPress)
      || !mod_version_copy.Initialize(Director::Donor(IL2CPP_TYPE_VOID, {}).Info(), ModVersionCopy)) {
    spdlog::warn("[ModSettings] native Settings callback signatures unavailable");
    return false;
  }
  il2cpp::HookSet hooks("ModSettings");
  IL2CPP_STAGE(hooks, Director::Class::Method<void(SettingsContext*)>("AddGeneralSettings"),
               SettingsSectionDirector_AddGeneralSettings_Hook);
  IL2CPP_STAGE(hooks, ToggleOptionWidget::Class::Method<void()>("SetWidgetData"),
               ToggleOptionWidget_SetWidgetData_Hook);
  IL2CPP_STAGE(hooks, ToggleOptionWidget::Class::Method<void(bool)>("OnToggleValueChanged"),
               ToggleOptionWidget_OnToggleValueChanged_Hook);
  IL2CPP_STAGE(hooks, SliderOptionWidget::Class::Method<void()>("SetWidgetData"),
               SliderOptionWidget_SetWidgetData_Hook);
  IL2CPP_STAGE(hooks, SliderOptionWidget::Class::Method<void(float)>("OnSliderValueChanged"),
               SliderOptionWidget_OnSliderValueChanged_Hook);
  IL2CPP_STAGE(hooks, SliderOptionWidget::Class::Method<void(float)>("UpdateValueLabel"),
               SliderOptionWidget_UpdateValueLabel_Hook);
  IL2CPP_STAGE(hooks, DropdownDrawerOptionWidget::Class::Method<void()>("OnDidBindContext"),
               DropdownDrawerOptionWidget_OnDidBindContext_Hook);
  IL2CPP_STAGE(hooks, DropdownDrawerOptionWidget::Class::Method<void()>("OnDropdownDrawerOptionSelected"),
               DropdownDrawerOptionWidget_OnDropdownDrawerOptionSelected_Hook);
  IL2CPP_STAGE(hooks, CategoryOptionWidget::Class::Method<void()>("OnDidBindContext"),
               CategoryOptionWidget_OnDidBindContext_Hook);
  IL2CPP_STAGE(hooks, ButtonAndTextOptionWidget::Class::Method<void()>("SetWidgetData"),
               ButtonAndTextOptionWidget_SetWidgetData_Hook);
  IL2CPP_STAGE(hooks, TextOptionWidget::Class::Method<void()>("SetWidgetData"), TextOptionWidget_SetWidgetData_Hook);
  IL2CPP_STAGE(hooks, GenericButtonWidget::Class::Method<void()>("SetWidgetData"),
               GenericButtonWidget_SetWidgetData_Hook);
  IL2CPP_STAGE(hooks, GameSettingsViewController::Class::Method<void(SettingsContainerContext*)>("OnCategorySelected"),
               GameSettingsViewController_OnCategorySelected_Hook);
  IL2CPP_STAGE(hooks, ShortcutsManager::Class::StaticMethod<bool()>("get_CanUseShortcuts"),
               ShortcutsManager_get_CanUseShortcuts_Hook);
  if (!hooks.Commit())
    return false;
  if (!PrepareModDialogs())
    spdlog::warn("[ModSettings] help and editor popups are unavailable");
  return true;
}

// --- Modify Shortcuts ---

// The game's shortcut editor changes the game's own shortcuts, which only apply while the mod's are not in use.
bool ShowShortcutsEntry()
{
  const auto& config = Config::Get();
  return config.control.show_modify_shortcuts || config.control.use_scopely_hotkeys || !config.control.hotkeys_enabled
         || !config.patches.hotkeyhooks;
}

// The Settings list draws every entry of its top level, whatever the entry's state, so the entry is taken out rather
// than hidden. The game builds the list each time Settings opens, so a change shows the next time.
void SettingsSectionDirector_AddKeybindingsSettings_Hook(auto original, SettingsSectionDirector* _this,
                                                         SettingsContext* context)
{
  auto*      root   = context ? context->Root() : nullptr;
  const auto before = root ? root->ChildCount() : 0;
  original(_this, context);
  if (!root || ShowShortcutsEntry())
    return;
  for (auto i = root->ChildCount(); i-- > before;)
    if (auto* entry = il2cpp::At(root->Children(), i))
      root->RemoveChild(entry);
}

bool InstallShortcutsEntry()
{
  il2cpp::HookSet hooks("ShortcutsEntry");
  IL2CPP_STAGE(hooks, SettingsSectionDirector::Class::Method<void(SettingsContext*)>("AddKeybindingsSettings"),
               SettingsSectionDirector_AddKeybindingsSettings_Hook);
  return hooks.Commit();
}
} // namespace

bool FocusModSettingsSearch()
{
  auto* settings = ModSearchScreen();
  auto* box      = ModSearchBox();
  if (!settings || !box || !unity::ActiveAndEnabled(box) || !CanvasController::OnScreen(settings))
    return false;
  ActivateModSearchBox(box);
  return true;
}

const Feature kModSettings{"ModSettings", &Config::Patches::nativesettingshooks, InstallModSettings, ModSettingsFrame,
                           ResetModDialogs};
const Feature kShortcutsEntry{"ShortcutsEntry", &Config::Patches::nativesettingshooks, InstallShortcutsEntry};
