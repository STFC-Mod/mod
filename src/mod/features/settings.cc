// [patches] nativesettingshooks adds Mod Settings; its first row edits [graphics] mirror_space_timer.
#include "config.h"
#include "features/features.h"
#include "settings/native_boolean_callback.h"

#include "game/settings.h"

#include <il2cpp/hook.h>
#include <spdlog/spdlog.h>

#include <utility>

namespace
{
constexpr std::string_view               kModSettingsTitle = "Mod Settings";
constexpr std::string_view               kMirrorTimerLabel = "Mirror Space timer";
mod_settings::NativeCallback<bool>       mirror_get;
mod_settings::NativeCallback<void, bool> mirror_set;
mod_settings::NativeCallback<int>        settings_query;

// A single toggle can read the live config directly. Only its input hook writes, never a bind or refresh.
bool MirrorTimerValue(Il2CppObject*, const MethodInfo*)
{ return Config::Get().graphics.mirror_space_timer; }
void MirrorTimerRenderCallback(Il2CppObject*, bool, const MethodInfo*) {}
int  ModSettingsVisible(Il2CppObject*, const MethodInfo*)
{ return 0; } // OptionState.Visible

bool IsMirrorTimer(ToggleOptionContext* row)
{
  return row && settings_query.Owns(reinterpret_cast<Il2CppDelegate*>(row->Query()))
         && row->HasLabel(kMirrorTimerLabel);
}

thread_local ToggleOptionWidget* rendering_timer = nullptr;
void                             ToggleOptionWidget_SetWidgetData_Hook(auto original, ToggleOptionWidget* _this)
{
  if (!IsMirrorTimer(_this->Context()))
    return original(_this);
  struct RenderScope {
    ToggleOptionWidget* previous;
    ~RenderScope()
    { rendering_timer = previous; }
  } scope{std::exchange(rendering_timer, _this)};
  original(_this);
}

void ToggleOptionWidget_OnToggleValueChanged_Hook(auto original, ToggleOptionWidget* _this, bool desired)
{
  auto* row = _this->Context();
  if (!IsMirrorTimer(row))
    return original(_this, desired);
  // A native bind on a recycled widget can emit a toggle change. Only a player action writes TOML.
  if (_this == rendering_timer)
    return;
  if (desired != Config::Get().graphics.mirror_space_timer) {
    if (!Config::SetMirrorSpaceTimer(desired) && _this->Context() == row)
      _this->Call<"SetWidgetData">();
  }
  if (_this->Context() == row && desired == Config::Get().graphics.mirror_space_timer)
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
  auto       getter       = SettingsContext::Delegate(add_toggle, 2, _this, mirror_get.method());
  auto       setter       = SettingsContext::Delegate(add_toggle, 3, _this, mirror_set.method());
  if (!staged || !query || !getter || !setter)
    return;
  // The native localizer displays an unknown identifier as its text.
  auto* title = il2cpp::NewString(kModSettingsTitle);
  if (!title)
    return;
  auto  page     = il2cpp::GcHandle::Strong(context->Call<"AddCategory", SettingsContext::AddCategory>(
      staged.Get<SettingsContainerContext>(), title, title, query.Get<SettingsDelegate>()));
  auto* category = page.Get<SettingsCategoryContext>();
  auto* label    = il2cpp::NewString(kMirrorTimerLabel);
  if (!category || !label || !category->HasLabel(kModSettingsTitle))
    return;
  context->Call<"AddToggle", SettingsContext::AddToggle>(category, label, getter.Get<SettingsDelegate>(),
                                                         setter.Get<SettingsDelegate>());
  auto* rows   = category->Children();
  auto* item   = rows && rows->Count() == 1 ? (*rows)[0] : nullptr;
  auto* toggle = item ? item->As<ToggleOptionContext>() : nullptr;
  if (!toggle || !toggle->HasLabel(kMirrorTimerLabel))
    return;
  toggle->Set<"QueryOptionState">(query.Get<SettingsDelegate>());
  if (!IsMirrorTimer(toggle))
    return;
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
  if (!mirror_get.Initialize(get.Info(), MirrorTimerValue)
      || !mirror_set.Initialize(set.Info(), MirrorTimerRenderCallback)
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
