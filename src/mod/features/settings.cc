// [patches] nativesettingshooks adds the native Mod Settings page and its live toggles.
#include "config.h"
#include "features/features.h"
#include "settings/native_boolean_callback.h"

#include "game/settings.h"

#include <il2cpp/hook.h>
#include <spdlog/spdlog.h>

#include <utility>

namespace
{
constexpr std::string_view kModSettingsTitle = "Mod Settings";
struct SettingsToggle {
  std::string_view label;
  bool (*read)();
  bool (*write)(bool);
  mod_settings::NativeCallback<bool> getter;
};
SettingsToggle            save_settings{"Save changes to TOML",
                                        [] { return Config::Get().control.save_settings; },
                                        Config::SetSaveSettings,
                                        {}};
SettingsToggle            mirror_timer{"Mirror Space timer",
                                       [] { return Config::Get().graphics.mirror_space_timer; },
                                       Config::SetMirrorSpaceTimer,
                                       {}};
SettingsToggle            queue_protection{"Protect queue from primary action",
                                           [] { return Config::Get().control.primary_protects_queue; },
                                           Config::SetPrimaryProtectsQueue,
                                           {}};
constexpr SettingsToggle* kToggles[] = {&save_settings, &mirror_timer, &queue_protection};

mod_settings::NativeCallback<void, bool> toggle_set;
mod_settings::NativeCallback<int>        settings_query;

template <SettingsToggle& Row> bool ToggleValue(Il2CppObject*, const MethodInfo*)
{ return Row.read(); }
void ToggleRenderCallback(Il2CppObject*, bool, const MethodInfo*) {}
int  ModSettingsVisible(Il2CppObject*, const MethodInfo*)
{ return 0; } // OptionState.Visible

SettingsToggle* FindToggle(ToggleOptionContext* row)
{
  if (row && settings_query.Owns(reinterpret_cast<Il2CppDelegate*>(row->Query())))
    for (auto* toggle : kToggles)
      if (row->HasLabel(toggle->label))
        return toggle;
  return nullptr;
}

thread_local ToggleOptionWidget* rendering_toggle = nullptr;
void                             ToggleOptionWidget_SetWidgetData_Hook(auto original, ToggleOptionWidget* _this)
{
  if (!FindToggle(_this->Context()))
    return original(_this);
  struct RenderScope {
    ToggleOptionWidget* previous;
    ~RenderScope()
    { rendering_toggle = previous; }
  } scope{std::exchange(rendering_toggle, _this)};
  original(_this);
}

void ToggleOptionWidget_OnToggleValueChanged_Hook(auto original, ToggleOptionWidget* _this, bool desired)
{
  auto* row    = _this->Context();
  auto* toggle = FindToggle(row);
  if (!toggle)
    return original(_this, desired);
  // A native bind on a recycled widget can emit a toggle change. Only a player action changes a setting.
  if (_this == rendering_toggle)
    return;
  if (desired != toggle->read()) {
    if (!toggle->write(desired) && _this->Context() == row)
      _this->Call<"SetWidgetData">();
  }
  if (_this->Context() == row && desired == toggle->read())
    original(_this, desired);
}

void SettingsSectionDirector_AddGeneralSettings_Hook(auto original, SettingsSectionDirector* _this,
                                                     SettingsContext* context)
{
  original(_this, context);
  if (!context)
    return;
  auto* root     = context->Get<"RootOption", SettingsContainerContext*>();
  auto* children = root ? root->Children() : nullptr;
  if (!children)
    return;
  for (auto* child : *children)
    if (!child || child->HasLabel(kModSettingsTitle))
      return;

  // As in 2.x, build the page off-screen. The game sees a complete category on the final AddChild.
  auto       staged       = il2cpp::GcHandle::Strong(il2cpp::New<SettingsContainerContext>());
  const auto add_category = SettingsContext::Class::Method<SettingsContext::AddCategory>("AddCategory");
  const auto add_toggle   = SettingsContext::Class::Method<SettingsContext::AddToggle>("AddToggle");
  auto       query        = SettingsContext::Delegate(add_category, 3, _this, settings_query.method());
  auto       setter       = SettingsContext::Delegate(add_toggle, 3, _this, toggle_set.method());
  if (!staged || !query || !setter)
    return;
  // The native localizer displays an unknown identifier as its text.
  auto* title = il2cpp::NewString(kModSettingsTitle);
  if (!title)
    return;
  auto  page     = il2cpp::GcHandle::Strong(context->Call<"AddCategory", SettingsContext::AddCategory>(
      staged.Get<SettingsContainerContext>(), title, title, query.Get<SettingsDelegate>()));
  auto* category = page.Get<SettingsCategoryContext>();
  if (!category || !category->HasLabel(kModSettingsTitle))
    return;
  int32_t count = 0;
  for (auto* setting : kToggles) {
    auto  getter = SettingsContext::Delegate(add_toggle, 2, _this, setting->getter.method());
    auto* label  = il2cpp::NewString(setting->label);
    if (!getter || !label)
      return;
    context->Call<"AddToggle", SettingsContext::AddToggle>(category, label, getter.Get<SettingsDelegate>(),
                                                           setter.Get<SettingsDelegate>());
    auto* rows = category->Children();
    ++count;
    auto* item   = rows && rows->Count() == count ? (*rows)[count - 1] : nullptr;
    auto* toggle = item ? item->As<ToggleOptionContext>() : nullptr;
    if (!toggle || !toggle->HasLabel(setting->label))
      return;
    toggle->Set<"QueryOptionState">(query.Get<SettingsDelegate>());
    if (FindToggle(toggle) != setting)
      return;
  }
  staged.Get<SettingsContainerContext>()->Call<"RemoveChild", void(SettingsOptionContext*)>(category);
  auto* staged_rows = staged.Get<SettingsContainerContext>()->Children();
  if (staged_rows && staged_rows->Count() == 0 && !category->Get<"Parent", SettingsContainerContext*>())
    root->Call<"AddChild", void(SettingsOptionContext*)>(category);
}

bool InstallModSettings()
{
  const auto get   = SettingsSectionDirector::Class::Method<bool()>("IsBorgCubeCuttingBeamConfirmationOn");
  const auto set   = SettingsSectionDirector::Class::Method<void(bool)>("ToggleBorgCubeCuttingBeamConfirmation");
  const auto query = SettingsSectionDirector::QueryMethod();
  if (!save_settings.getter.Initialize(get.Info(), ToggleValue<save_settings>)
      || !mirror_timer.getter.Initialize(get.Info(), ToggleValue<mirror_timer>)
      || !queue_protection.getter.Initialize(get.Info(), ToggleValue<queue_protection>)
      || !toggle_set.Initialize(set.Info(), ToggleRenderCallback)
      || !settings_query.Initialize(query.Info(), ModSettingsVisible)) {
    spdlog::warn("[ModSettings] native Settings callback signatures unavailable");
    return false;
  }
  il2cpp::HookSet hooks("ModSettings");
  IL2CPP_STAGE(hooks, SettingsSectionDirector::Class::Method<void(SettingsContext*)>("AddGeneralSettings"),
               SettingsSectionDirector_AddGeneralSettings_Hook);
  IL2CPP_STAGE(hooks, ToggleOptionWidget::Class::Method<void()>("SetWidgetData"),
               ToggleOptionWidget_SetWidgetData_Hook);
  IL2CPP_STAGE(hooks, ToggleOptionWidget::Class::Method<void(bool)>("OnToggleValueChanged"),
               ToggleOptionWidget_OnToggleValueChanged_Hook);
  return hooks.Commit();
}
} // namespace

const Feature kModSettings{"ModSettings", &Config::Patches::nativesettingshooks, InstallModSettings};
