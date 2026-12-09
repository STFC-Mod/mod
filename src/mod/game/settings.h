#pragma once

// SettingsContext builds native category and toggle rows. The game owns navigation, Back and widget pooling.
#include "ui.h"

struct SettingsDelegate : il2cpp::Object {
  using Class = il2cpp::Class<"mscorlib", "System", "Delegate">;
};

struct SettingsOptionContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "OptionContext">;
  bool HasLabel(std::string_view text)
  {
    auto* label = Get<"LabelContext", LocaleTextContext*>();
    return label && label->Identifier() == text;
  }
  SettingsDelegate* Query()
  { return Get<"QueryOptionState", SettingsDelegate*>(); }
};

struct SettingsContainerContext : SettingsOptionContext {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "ContainerOptionContext">;
  // ReadOnlyCollection<OptionContext> supports Count and the indexer.
  il2cpp::List<SettingsOptionContext*>* Children()
  { return Get<"Children", il2cpp::List<SettingsOptionContext*>*>(); }
};

struct SettingsCategoryContext : SettingsContainerContext {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "CategoryOptionContext">;
};

struct ToggleOptionContext : SettingsOptionContext {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "ToggleOptionContext">;
};

struct ToggleOptionWidget : Widget<ToggleOptionContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "ToggleOptionWidget">;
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
};

struct SettingsContext : il2cpp::Object {
  using Class       = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "SettingsContext">;
  using AddCategory = SettingsCategoryContext*(SettingsContainerContext*, Il2CppString*, Il2CppString*,
                                               SettingsDelegate*);
  using AddToggle   = void(SettingsContainerContext*, Il2CppString*, SettingsDelegate*, SettingsDelegate*);
  static il2cpp::GcHandle Delegate(il2cpp::Method factory, size_t parameter, SettingsSectionDirector* owner,
                                   const MethodInfo* callback)
  {
    if (!factory || !factory.Info()->parameters || parameter >= factory.Info()->parameters_count)
      return {};
    auto* type = il2cpp_class_from_type(factory.Info()->parameters[parameter]);
    return il2cpp::GcHandle::Strong(il2cpp::NewClosedDelegate(type, owner, il2cpp::Method(callback)));
  }
};
