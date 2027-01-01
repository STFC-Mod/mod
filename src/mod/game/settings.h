#pragma once

// The game's Settings screen (Digit.Prime.GameSettings). SettingsContext builds native category, toggle, slider,
// selection and text rows; the game owns navigation, Back and widget pooling.
#include "ui.h"

#include <initializer_list>
#include <span>
#include <string_view>

struct SettingsDelegate : il2cpp::Object {
  using Class = il2cpp::Class<"mscorlib", "System", "Delegate">;
};

// OptionState: what a row's QueryOptionState reports.
enum class SettingsOptionState : int32_t {
  Visible         = 0,
  VisibleDisabled = 1,
  Hidden          = 2,
};

// A plain instance method of T with this signature, whatever its name, to lend its reflection data to a mod callback of
// the same shape, for delegates bound to a T.
template <typename T>
il2cpp::Method InstanceMethodLike(Il2CppTypeEnum result, std::initializer_list<Il2CppTypeEnum> params)
{
  auto* klass = T::Class::Raw();
  void* iter  = nullptr;
  while (const auto* method = klass ? il2cpp_class_get_methods(klass, &iter) : nullptr) {
    if (method->is_generic || method->is_inflated || (method->flags & METHOD_ATTRIBUTE_STATIC)
        || (method->flags & METHOD_ATTRIBUTE_VIRTUAL) || method->parameters_count != params.size()
        || !method->return_type || method->return_type->byref || method->return_type->type != result)
      continue;
    bool same = true;
    for (size_t i = 0; i < params.size(); ++i)
      same &= !method->parameters[i]->byref && method->parameters[i]->type == params.begin()[i];
    if (same)
      return il2cpp::Method(method);
  }
  return {};
}

struct SettingsContainerContext;

// The whole Settings screen.
struct GameSettingsViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "GameSettingsViewController">;
  // The BackButtonViewController, which also answers Escape while enabled.
  unity::Behaviour* backButton()
  { return Field<"_backButtonViewController", unity::Behaviour*>(); }
  // The name of the page shown, in the title bar that every page shares.
  TextLocalizer* title()
  { return Field<"_title", TextLocalizer*>(); }
  // The list of the page's rows, below the title.
  unity::Behaviour* optionPanel()
  { return Field<"_optionTabPanel", unity::Behaviour*>(); }
  // Shows a page, as a press on its entry does. Back then goes to the page's parent.
  void Open(SettingsContainerContext* page)
  { Call<"OnCategorySelected", void(SettingsContainerContext*)>(page); }
};

struct SettingsOptionContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "OptionContext">;
  LocaleTextContext* Label()
  { return Get<"LabelContext", LocaleTextContext*>(); }
  bool HasLabel(std::string_view text)
  {
    auto* label = Label();
    return label && label->Identifier() == text;
  }
  void SetLabel(std::string_view identifier)
  {
    if (auto* label = Label())
      label->Set<"Identifier">(il2cpp::NewString(identifier));
  }
  SettingsDelegate* Query()
  { return Get<"QueryOptionState", SettingsDelegate*>(); }
  void SetQuery(SettingsDelegate* query)
  { Set<"QueryOptionState">(query); }
  SettingsContainerContext* Parent()
  { return Get<"Parent", SettingsContainerContext*>(); }
  void SetParent(SettingsContainerContext* parent)
  { Set<"Parent">(parent); }
};

struct SettingsContainerContext : SettingsOptionContext {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "ContainerOptionContext">;
  // ReadOnlyCollection<OptionContext> supports Count and the indexer.
  il2cpp::List<SettingsOptionContext*>* Children()
  { return Get<"Children", il2cpp::List<SettingsOptionContext*>*>(); }
  int32_t ChildCount()
  {
    auto* children = Children();
    return children ? children->Count() : 0;
  }
  SettingsOptionContext* LastChild()
  { return il2cpp::At(Children(), ChildCount() - 1); }
  void AddChild(SettingsOptionContext* child)
  { Call<"AddChild", void(SettingsOptionContext*)>(child); }
  void RemoveChild(SettingsOptionContext* child)
  { Call<"RemoveChild", void(SettingsOptionContext*)>(child); }
  // Moves the last child to just after `sibling`, one of the others. The game can only add at the end.
  void MoveLastChildAfter(SettingsOptionContext* sibling)
  {
    auto*         children = Field<"_children", il2cpp::List<SettingsOptionContext*>*>();
    const int32_t last     = children ? children->Count() - 1 : 0;
    for (int32_t i = 0; i < last - 1; ++i)
      if ((*children)[i] == sibling) {
        auto* child = (*children)[last];
        children->RemoveAt(last);
        children->Insert(i + 1, child);
        return;
      }
  }
};

struct SettingsCategoryContext : SettingsContainerContext {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "CategoryOptionContext">;
};

struct ToggleOptionContext : SettingsOptionContext {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "ToggleOptionContext">;
};

// A row with a text and a button, such as Game Version with its Copy button.
struct ButtonAndTextOptionContext : SettingsOptionContext {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "ButtonAndTextOptionContext">;
  GenericButtonContext* Button()
  { return Get<"ButtonContext", GenericButtonContext*>(); }
};

struct SliderOptionContext : SettingsOptionContext {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "SliderOptionContext">;
};

// The game's side drawer of buttons, one per choice, as Graphics Settings > Fullscreen uses.
struct DropdownDrawerDataContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "DropdownDrawerDataContext">;
  using Ctor  = void(il2cpp::Object*, SettingsDelegate*, SettingsDelegate*);

  // The constructor taking the items, Action<int> onItemSelected and Func<int> getSelectedItemIndex.
  static il2cpp::Method Constructor()
  { return Class::Method<Ctor>(".ctor"); }

  // The locale category of the drawer's button texts, which are shown as they are rather than looked up.
  static constexpr std::string_view kLiteralCategory = "stfc-mod-literal";

  // A drawer showing `labels`, calling `on_selected` with the picked index and `get_selected` for the current one.
  static DropdownDrawerDataContext* New(std::span<const std::string_view> labels, SettingsDelegate* on_selected,
                                        SettingsDelegate* get_selected)
  {
    const auto ctor = Constructor();
    if (!ctor || !ctor.Info()->parameters)
      return nullptr;
    // The items are a List<GenericButtonContext>, the class the constructor names.
    auto* items = reinterpret_cast<il2cpp::List<GenericButtonContext*>*>(
        il2cpp::NewInstance(il2cpp_class_from_type(ctor.Info()->parameters[0])));
    if (!items)
      return nullptr;
    for (const auto label : labels) {
      auto* button = il2cpp::New<GenericButtonContext>();
      auto* text   = LocaleTextContext::New(label, kLiteralCategory);
      if (!button || !text)
        return nullptr;
      button->SetMainText(text);
      button->SetInteractable(true);
      items->Add(button);
    }
    return il2cpp::New<DropdownDrawerDataContext>(static_cast<il2cpp::Object*>(items), on_selected, get_selected);
  }

  // Null for a drawer that sorts a list rather than picking a value.
  il2cpp::List<GenericButtonContext*>* Items()
  { return Get<"Items", il2cpp::List<GenericButtonContext*>*>(); }
  // Func<int>, the index of the current item.
  Il2CppDelegate* SelectedIndexGetter()
  { return Get<"GetSelectedItemIndex", Il2CppDelegate*>(); }
};

struct DropdownDrawerOptionContext : SettingsOptionContext {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "DropdownDrawerOptionContext">;
  DropdownDrawerDataContext* Drawer()
  { return Get<"DropdownContext", DropdownDrawerDataContext*>(); }
};

struct TextOptionContext : SettingsOptionContext {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "TextOptionContext">;
};

// OptionWidget<T>: every settings row widget draws its label with _label.
template <typename T> struct OptionWidget : Widget<T> {
  TextLocalizer* label()
  { return this->template Field<"_label", TextLocalizer*>(); }
};

struct ToggleOptionWidget : OptionWidget<ToggleOptionContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "ToggleOptionWidget">;
};

struct SliderOptionWidget : OptionWidget<SliderOptionContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "SliderOptionWidget">;
  TextLocalizer* valueLabel()
  { return Field<"_valueLabel", TextLocalizer*>(); }
  unity::Slider* slider()
  { return Field<"_slider", unity::Slider*>(); }
};

// The row that opens a page.
struct CategoryOptionWidget : OptionWidget<SettingsCategoryContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "CategoryOptionWidget">;
};

struct DropdownDrawerOptionWidget : OptionWidget<DropdownDrawerOptionContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "DropdownDrawerOptionWidget">;
};

struct ButtonAndTextOptionWidget : OptionWidget<ButtonAndTextOptionContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "ButtonAndTextOptionWidget">;
  GenericButtonWidget* button()
  { return Field<"_button", GenericButtonWidget*>(); }
  TextLocalizer* valueLabel()
  { return Field<"_valueLabel", TextLocalizer*>(); }
};

struct TextOptionWidget : OptionWidget<TextOptionContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "TextOptionWidget">;
};

struct SettingsSectionDirector : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "SettingsSectionDirector">;
  static il2cpp::Method QueryMethod()
  {
    const auto  method = Class::Method<int32_t()>("QueryShouldShowGenericPcSetting");
    auto*       klass  = method ? il2cpp_class_from_type(method.Info()->return_type) : nullptr;
    const auto* base   = klass && il2cpp_class_is_enum(klass) ? il2cpp_class_enum_basetype(klass) : nullptr;
    return base && base->type == IL2CPP_TYPE_I4 ? method : il2cpp::Method{};
  }
  // Lends a mod callback that the Settings screen calls through a delegate bound to the director.
  static il2cpp::Method Donor(Il2CppTypeEnum result, std::initializer_list<Il2CppTypeEnum> params)
  { return InstanceMethodLike<SettingsSectionDirector>(result, params); }
  // Puts `text` on the clipboard, as the Copy buttons on the General page do.
  void CopyText(std::string_view text)
  { Call<"CopyText">(il2cpp::NewString(text)); }
};

struct SettingsContext : il2cpp::Object {
  using Class       = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "SettingsContext">;
  using AddCategory = SettingsCategoryContext*(SettingsContainerContext*, Il2CppString*, Il2CppString*,
                                               SettingsDelegate*);
  using AddToggle   = void(SettingsContainerContext*, Il2CppString*, SettingsDelegate*, SettingsDelegate*);
  // Parent, label, getter, setter, query, localized values, whole numbers, min, max.
  using AddSlider = void(SettingsContainerContext*, Il2CppString*, SettingsDelegate*, SettingsDelegate*,
                         SettingsDelegate*, il2cpp::Array<LocaleTextContext*>*, bool, float, float);
  // Parent, label, drawer, query. The row opens the drawer at the side of the screen.
  using AddDropdownDrawer = void(SettingsContainerContext*, Il2CppString*, DropdownDrawerDataContext*,
                                 SettingsDelegate*);
  // Parent, label, button text, button callback, getter, button icon.
  using AddButtonAndText = void(SettingsContainerContext*, Il2CppString*, Il2CppString*, SettingsDelegate*,
                                SettingsDelegate*, Il2CppString*);
  // Parent, label, getter, query.
  using AddText = void(SettingsContainerContext*, Il2CppString*, SettingsDelegate*, SettingsDelegate*);

  SettingsContainerContext* Root()
  { return Get<"RootOption", SettingsContainerContext*>(); }

  // A delegate of the type `factory` takes as its parameter `parameter`, calling `callback` on `owner`.
  static il2cpp::GcHandle Delegate(il2cpp::Method factory, size_t parameter, SettingsSectionDirector* owner,
                                   const MethodInfo* callback)
  {
    if (!factory || !callback || !factory.Info()->parameters || parameter >= factory.Info()->parameters_count)
      return {};
    auto* type = il2cpp_class_from_type(factory.Info()->parameters[parameter]);
    return il2cpp::GcHandle::Strong(il2cpp::NewClosedDelegate(type, owner, il2cpp::Method(callback)));
  }
};
