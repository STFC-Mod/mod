// [ui] highlight_opc_fleets, fleet_hud_opc_eta and fleet_hud_opc_recall show own-fleet cargo,
// mining indicators and a manual native Recall action from the same observation.
#include "config.h"
#include "features/features.h"
#include "features/fleet_opc_sample.h"
#include "features/game_language.h"
#include "settings/native_boolean_callback.h"
#include "translations.h"

#include "game/fleet_opc.h"
#include "game/settings.h"

#include <il2cpp/hook.h>
#include <spdlog/spdlog.h>
#include <unity/ui.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view         kOpcHighlight     = "CommunityOPCHighlight";
constexpr std::string_view         kNodeHighlight    = "CommunityEmptyNodeHighlight";
constexpr std::string_view         kNodeOpcHighlight = "CommunityEmptyNodeOpcHighlight";
constexpr std::string_view         kOpcLabel         = "CommunityOpcEtaLabel";
constexpr std::string_view         kOpcBacking       = "CommunityOpcEtaBackground";
constexpr std::string_view         kOpcCardLabel     = "CommunityOpcCardEtaLabel";
constexpr std::string_view         kOpcRecall        = "CommunityOpcRecall";
mod_settings::NativeCallback<void> opc_recall_click;
struct OpcRecallRequest {
  uint64_t generation;
  int64_t  fleet;
};
std::optional<OpcRecallRequest> opc_recall_pending;

struct OpcView {
  il2cpp::GcHandle source;
  uint64_t         generation   = 0;
  int64_t          retry        = 0;
  uint8_t          failures     = 0;
  int64_t          fleet        = 0;
  uintptr_t        body         = 0;
  uintptr_t        timer        = 0;
  int64_t          recall_after = 0;
};
struct OpcAppearance {
  il2cpp::GcHandle label, backing;
  bool             selected = false, safe = false, depleted = false, opc = false;

  bool Matches(unity::RectTransform* current_label, unity::RectTransform* current_backing = nullptr) const
  { return label.Get() == current_label && backing.Get() == current_backing; }
};
struct OpcMiningSample {
  il2cpp::GcHandle  fleet;
  int64_t           id       = 0;
  int32_t           state    = 0;
  uint64_t          revision = 0;
  fleet_opc::Status status;
};
using OpcMiningSamples = std::array<OpcMiningSample, 10>;

struct OpcUi {
  std::array<fleet_opc::NodeWatch, 10>                   node_watches{};
  bool                                                   installed      = false;
  bool                                                   updating       = false;
  uint8_t                                                options_active = 0;
  bool                                                   touched        = false;
  uint64_t                                               generation     = 0;
  int64_t                                                next           = 0;
  std::unordered_map<FleetLocalViewController*, OpcView> views;
  std::unordered_map<unity::Transform*, OpcAppearance>   appearances;
};
OpcUi& Opc()
{
  // Weak handles have process lifetime; no IL2CPP API runs at C++ teardown.
  static auto* state = new OpcUi;
  return *state;
}
int64_t OpcNow()
{
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

void OpcSetActive(unity::GameObject* object, bool show)
{
  if (!object)
    return;
  const auto active = object->TryCall<"get_activeSelf", bool>();
  if (!active || active.value != show)
    object->SetActive(show);
}
void OpcShow(unity::Transform* parent, std::string_view name, bool show)
{ OpcSetActive(fleet_opc_binding::ChildObject(parent, name), show); }
unity::Transform* OpcRecallHost(unity::Transform* body)
{ return body ? body->parent() : nullptr; }
void OpcHideBody(unity::Transform* body)
{
  OpcShow(body, kOpcHighlight, false);
  OpcShow(body, kNodeHighlight, false);
  OpcShow(body, kNodeOpcHighlight, false);
  OpcShow(body, kOpcLabel, false);
  OpcShow(body, kOpcBacking, false);
  OpcShow(OpcRecallHost(body), kOpcRecall, false);
}

bool OpcRecallable(FleetState state)
{
  return state == FleetState::IdleInSpace || state == FleetState::Mining || state == FleetState::Impulsing
         || state == FleetState::Capturing;
}

void OpcRecallClicked(Il2CppObject* receiver, const MethodInfo*)
{
  const auto id         = static_cast<LocaleTextContext*>(receiver)->Identifier();
  uint64_t   generation = 0;
  const auto parsed     = std::from_chars(id.data(), id.data() + id.size(), generation);
  if (parsed.ec == std::errc{} && parsed.ptr == id.data() + id.size()) {
    for (const auto& [_, view] : Opc().views)
      if (view.generation == generation) {
        opc_recall_pending = OpcRecallRequest{generation, view.fleet};
        break;
      }
  }
}

std::string_view OpcHighlightName(bool depleted, bool opc)
{ return depleted ? (opc ? kNodeOpcHighlight : kNodeHighlight) : kOpcHighlight; }

unity::Color OpcWarningColor(bool depleted, bool opc)
{
  return depleted ? (opc ? unity::Color{1.0f, 0.15f, 0.12f, 1.0f} : unity::Color{0.18f, 1.0f, 0.38f, 1.0f})
                  : unity::Color{1.0f, 0.66f, 0.12f, 1.0f};
}

unity::GameObject* OpcCreateHighlight(unity::Transform* body, bool depleted, bool opc)
{
  auto* source        = fleet_opc_binding::ChildObject(body, "Background");
  auto* source_mining = fleet_opc_binding::ChildObject(body, "MiningContainer");
  auto* mining        = source_mining ? source_mining->GetComponent<unity::Image>() : nullptr;
  auto* sprite        = mining ? mining->sprite() : nullptr;
  if (!source || !sprite)
    return nullptr;
  auto sprite_root = il2cpp::GcHandle::Strong(sprite);
  if (!sprite_root)
    return nullptr;
  auto* copy = unity::Instantiate(source, body);
  auto  root = il2cpp::GcHandle::Strong(copy);
  if (!copy)
    return nullptr;
  if (!root) {
    unity::Destroy(copy);
    return nullptr;
  }
  copy->SetActive(false);
  auto* transform    = copy->transform();
  auto* outer        = copy->GetComponent<unity::Image>();
  auto* inner_object = fleet_opc_binding::ChildObject(transform, "WaveDefenseBackground");
  auto* inner        = inner_object ? inner_object->GetComponent<unity::Image>() : nullptr;
  if (!transform || !outer || !inner) {
    unity::Destroy(copy);
    return nullptr;
  }
  for (auto* child : transform->Children())
    if (auto* object = child ? child->gameObject() : nullptr)
      object->SetActive(false);
  auto*      source_transform = source->transform();
  const auto source_index =
      source_transform ? source_transform->TryCall<"GetSiblingIndex", int32_t>() : il2cpp::CallResult<int32_t>{};
  const auto border = OpcWarningColor(depleted, opc);
  const auto fill   = depleted
                          ? (opc ? unity::Color{0.80f, 0.05f, 0.04f, 0.62f} : unity::Color{0.04f, 0.65f, 0.20f, 0.62f})
                          : unity::Color{0.78f, 0.40f, 0.06f, 0.62f};
  const auto name   = OpcHighlightName(depleted, opc);
  if (!outer->TryCall<"set_color", void(unity::Color)>(border)
      || !outer->TryCall<"set_raycastTarget", void(bool)>(false)
      || !inner->TryCall<"set_sprite", void(unity::Sprite*)>(sprite_root.Get<unity::Sprite>())
      || !inner->TryCall<"set_type", void(unity::Image::Type)>(unity::Image::Type::Filled)
      || !inner->TryCall<"set_fillAmount", void(float)>(1.0f) || !inner->TryCall<"set_color", void(unity::Color)>(fill)
      || !inner->TryCall<"set_raycastTarget", void(bool)>(false) || !source_index
      || !transform->TryCall<"SetSiblingIndex", void(int32_t)>(source_index.value)
      || !copy->TryCall<"set_name", void(Il2CppString*)>(il2cpp::NewString(name))) {
    unity::Destroy(copy);
    return nullptr;
  }
  inner_object->SetActive(true);
  return copy;
}

bool OpcConfigureLabel(unity::TextMeshProUGUI* label)
{
  return label->TryCall<"set_fontSize", void(float)>(18.0f)
         && label->TryCall<"set_alignment", void(unity::TMP_Text::Alignment)>(unity::TMP_Text::Alignment::Center)
         && label->TryCall<"set_raycastTarget", void(bool)>(false);
}
bool OpcConfigureBacking(unity::Image* image)
{
  return image->TryCall<"set_color", void(unity::Color)>(unity::Color{0.035f, 0.075f, 0.10f, 0.86f})
         && image->TryCall<"set_raycastTarget", void(bool)>(false);
}
unity::TextMeshProUGUI* OpcEnsureLabel(unity::Transform* parent, std::string_view name)
{
  if (!parent)
    return nullptr;
  if (auto* existing = fleet_opc_binding::ChildObject(parent, name)) {
    if (auto* label = existing->GetComponent<unity::TextMeshProUGUI>(); label && label->transform())
      return label;
    // Unity destruction is deferred. Do not create a duplicate discoverable
    // name beside invalid artwork in this frame.
    unity::Destroy(existing);
    return nullptr;
  }
  // Preserve the game's current font when a native label is available locally.
  auto*            parent_object = parent->gameObject();
  auto*            donor = parent_object ? parent_object->GetComponentInChildren<unity::TextMeshProUGUI>() : nullptr;
  auto             font  = il2cpp::GcHandle::Strong(donor ? donor->font() : nullptr);
  il2cpp::GcHandle root;
  auto*            rect   = unity::CreateUiObject(name, parent, root);
  auto*            object = rect ? rect->gameObject() : nullptr;
  auto*            label  = object ? object->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!label || !OpcConfigureLabel(label)) {
    if (object)
      unity::Destroy(object);
    return nullptr;
  }
  if (font)
    label->SetFont(font.Get<il2cpp::Object>());
  label->SetEnableWordWrapping(false);
  label->SetEnableAutoSizing(false);
  label->SetRichText(true);
  if (auto* layout = object->AddComponent<unity::LayoutElement>())
    layout->SetIgnoreLayout(true);
  return label;
}
unity::GameObject* OpcEnsureBacking(unity::Transform* parent)
{
  if (auto* existing = fleet_opc_binding::ChildObject(parent, kOpcBacking)) {
    if (existing->GetComponent<unity::Image>())
      return existing;
    unity::Destroy(existing);
    return nullptr;
  }
  il2cpp::GcHandle root;
  auto*            rect   = unity::CreateUiObject(kOpcBacking, parent, root);
  auto*            object = rect ? rect->gameObject() : nullptr;
  auto*            image  = object ? object->AddComponent<unity::Image>() : nullptr;
  if (!image || !OpcConfigureBacking(image)) {
    if (object)
      unity::Destroy(object);
    return nullptr;
  }
  if (auto* layout = object->AddComponent<unity::LayoutElement>())
    layout->SetIgnoreLayout(true);
  return object;
}
bool OpcText(unity::TextMeshProUGUI* label, const std::string& text)
{
  const auto old = label->TryCall<"get_text", Il2CppString*>();
  return (old && il2cpp::Equals(old.value, text))
         || static_cast<bool>(label->TryCall<"set_text", void(Il2CppString*)>(il2cpp::NewString(text)));
}
bool OpcLabelMatches(unity::Transform* parent, std::string_view name, const std::string& text)
{
  auto* object = fleet_opc_binding::ChildObject(parent, name);
  auto  root   = il2cpp::GcHandle::Strong(object ? object->GetComponent<unity::TextMeshProUGUI>() : nullptr);
  if (!root)
    return false;
  const auto observed = root.Get<unity::TextMeshProUGUI>()->TryCall<"get_text", Il2CppString*>();
  return observed && il2cpp::Equals(observed.value, text);
}
bool OpcPlace(unity::RectTransform* rect, unity::Vector2 anchor, unity::Vector2 pivot, unity::Vector2 size,
              unity::Vector2 position)
{
  return rect->TryCall<"set_anchorMin", void(unity::Vector2)>(anchor)
         && rect->TryCall<"set_anchorMax", void(unity::Vector2)>(anchor)
         && rect->TryCall<"set_pivot", void(unity::Vector2)>(pivot)
         && rect->TryCall<"set_sizeDelta", void(unity::Vector2)>(size)
         && rect->TryCall<"set_anchoredPosition", void(unity::Vector2)>(position)
         && rect->TryCall<"SetAsLastSibling", void>();
}

bool OpcLayoutRecall(unity::Transform* body, unity::RectTransform* rect, unity::TextMeshProUGUI* label)
{
  auto* host             = OpcRecallHost(body);
  auto* host_rect        = host ? host->As<unity::RectTransform>() : nullptr;
  auto* body_rect        = body ? body->As<unity::RectTransform>() : nullptr;
  auto* canvas           = host ? unity::RootCanvasOf(host) : nullptr;
  auto* canvas_transform = canvas ? canvas->transform() : nullptr;
  auto* canvas_rect      = canvas_transform ? canvas_transform->As<unity::RectTransform>() : nullptr;
  auto* label_transform  = label ? label->transform() : nullptr;
  auto* label_rect       = label_transform ? label_transform->As<unity::RectTransform>() : nullptr;
  if (!host_rect || !body_rect || !canvas_rect || !label_rect)
    return false;
  const auto screen = canvas_rect->rect();
  const auto bounds = body_rect->rect();
  const auto bottom = canvas_rect->InverseTransformPoint(body->TransformPoint({bounds.x, bounds.y, 0.0f}));
  const auto right =
      canvas_rect->InverseTransformPoint(body->TransformPoint({bounds.x + bounds.width, bounds.y, 0.0f}));
  const auto placement =
      fleet_opc::PlaceRecallButton(screen.x, screen.y, screen.x + screen.width, screen.y + screen.height,
                                   (bottom.x + right.x) * 0.5f, bottom.y - 24.0f, std::abs(right.x - bottom.x));
  if (!placement)
    return false;
  // Native fleet artwork can have its own scale. Keep button and font sizes in canvas units instead.
  const auto origin   = host->InverseTransformPoint(canvas_rect->TransformPoint({0.0f, 0.0f, 0.0f}));
  const auto unit     = host->InverseTransformPoint(canvas_rect->TransformPoint({1.0f, 1.0f, 0.0f}));
  const auto position = host->InverseTransformPoint(canvas_rect->TransformPoint({placement->x, placement->y, 0.0f}));
  if (!std::isfinite(unit.x - origin.x) || !std::isfinite(unit.y - origin.y) || unit.x == origin.x
      || unit.y == origin.y)
    return false;
  rect->SetLocalScale({unit.x - origin.x, unit.y - origin.y, 1.0f});
  label_rect->SetLocalScale({1.0f, 1.0f, 1.0f});
  label->SetColor({1.0f, 1.0f, 1.0f, 1.0f});
  label->SetFontSize(20.0f);
  label->SetFontSizeRange(14.0f, 20.0f);
  label->SetEnableAutoSizing(true);
  const bool ready =
      OpcPlace(rect, host_rect->pivot(), {0.5f, 0.5f}, {placement->width, placement->height}, {position.x, position.y})
      && OpcPlace(label_rect, {0.5f, 0.5f}, {0.5f, 0.5f}, {placement->width - 8.0f, placement->height - 6.0f}, {})
      && OpcText(label, "<b>" + GameText("fleetbar_recall", "fleet_bar", "RECALL") + "</b>");
  // CreateUiObject starts inactive; enabling the button does not enable its text child.
  OpcSetActive(label->gameObject(), ready);
  return ready;
}

bool OpcRenderRecall(unity::Transform* body, uint64_t generation, bool enabled)
{
  auto* host = OpcRecallHost(body);
  if (!host || !opc_recall_click.method())
    return false;
  const auto label_name = "RecallGeneration" + std::to_string(generation);
  if (auto* existing = fleet_opc_binding::ChildObject(host, kOpcRecall)) {
    if (!existing->transform()->Find(label_name)) {
      existing->Set<"name">(il2cpp::NewString("CommunityOpcRecallRetired"));
      unity::Destroy(existing);
      return false;
    }
    if (auto* button = existing->GetComponent<unity::Button>()) {
      auto* label_object = fleet_opc_binding::ChildObject(existing->transform(), label_name);
      auto* label        = label_object ? label_object->GetComponent<unity::TextMeshProUGUI>() : nullptr;
      auto* rect         = existing->transform()->As<unity::RectTransform>();
      if (!rect || !OpcLayoutRecall(body, rect, label)) {
        OpcSetActive(existing, false);
        return false;
      }
      button->SetInteractable(enabled);
      OpcSetActive(existing, true);
      return true;
    }
    return false;
  }
  il2cpp::GcHandle root;
  auto*            rect   = unity::CreateUiObject(kOpcRecall, host, root);
  auto*            object = rect ? rect->gameObject() : nullptr;
  if (!object)
    return false;
  const auto layer = body->gameObject()->layer();
  object->SetLayer(layer);
  object->SetActive(false);
  auto* donor    = body->gameObject()->GetComponentInChildren<unity::TextMeshProUGUI>();
  auto  font     = il2cpp::GcHandle::Strong(donor ? donor->font() : nullptr);
  auto* image    = object->AddComponent<unity::Image>();
  auto* button   = object->AddComponent<unity::Button>();
  auto  receiver = il2cpp::GcHandle::Strong(LocaleTextContext::New(std::to_string(generation)));
  auto  action   = il2cpp::GcHandle::Strong(
      receiver ? unity::UnityAction::New(receiver.Get<il2cpp::Object>(), il2cpp::Method(opc_recall_click.method()))
               : nullptr);
  auto* label           = OpcEnsureLabel(rect, label_name);
  auto* label_transform = label ? label->transform() : nullptr;
  auto* label_rect      = label_transform ? label_transform->As<unity::RectTransform>() : nullptr;
  if (label) {
    label->gameObject()->SetLayer(layer);
    if (font)
      label->SetFont(font.Get<il2cpp::Object>());
  }
  if (auto* layout = object->AddComponent<unity::LayoutElement>())
    layout->SetIgnoreLayout(true);
  if (!image || !button || !action || !label_rect || !button->AddListener(action.Get<unity::UnityAction>())
      || !OpcLayoutRecall(body, rect, label)) {
    object->Set<"name">(il2cpp::NewString("CommunityOpcRecallRetired"));
    unity::Destroy(object);
    return false;
  }
  image->SetColor({0.55f, 0.18f, 0.08f, 1.0f});
  image->SetRaycastTarget(true);
  button->SetTargetGraphic(image);
  button->SetInteractable(enabled);
  object->SetActive(true);
  return true;
}

void OpcProcessRecall()
{
  if (!opc_recall_pending)
    return;
  const auto request    = std::exchange(opc_recall_pending, std::nullopt).value();
  const auto generation = request.generation;
  auto&      state      = Opc();
  const auto found =
      std::ranges::find_if(state.views, [&](const auto& entry) { return entry.second.generation == generation; });
  if (found == state.views.end() || OpcNow() < found->second.recall_after)
    return;
  const auto expected = request.fleet;
  if (found->second.fleet != expected)
    return;
  auto  source_root = il2cpp::GcHandle::Strong(found->second.source.Get());
  auto* source      = source_root.Get<FleetLocalViewController>();
  if (!source || !unity::Alive(source) || !unity::ActiveAndEnabled(source))
    return;
  auto  fleet_root = il2cpp::GcHandle::Strong(source->fleet());
  auto* fleet      = fleet_root.Get<FleetPlayerData>();
  if (!fleet)
    return;
  const auto slot         = fleet->TryCall<"get_Index", int32_t>();
  const auto id           = fleet->TryCall<"get_Id", int64_t>();
  const auto native_state = fleet->TryCall<"get_CurrentState", FleetState>();
  if (!slot || !id || !native_state)
    return;
  auto* bar      = fleet_opc_binding::Bar(source);
  auto  bar_root = il2cpp::GcHandle::Strong(bar);
  if (!bar || bar->fleetPanelController() == source)
    return;
  fleet_opc::Invalidate(slot.value);
  const auto cargo = fleet_opc::Read(fleet, slot.value, id.value, static_cast<int32_t>(native_state.value));
  if (!fleet_opc::CanRecallCargo(cargo, Config::Get().ui.fleet_hud_opc_recall, true, OpcRecallable(native_state.value),
                                 id.value, expected))
    return;
  const auto current = state.views.find(source);
  if (current == state.views.end() || current->second.generation != generation || source->fleet() != fleet
      || !unity::ActiveAndEnabled(source))
    return;
  current->second.recall_after = OpcNow() + 1500;
  if (source->RequestAction(fleet, ActionType::Recall, 0, ActionBehaviour::Default))
    spdlog::info("[OpcIndicators] Manual recall requested for fleet {}", id.value);
}

bool OpcRenderEta(unity::Transform* body, bool selected, const fleet_opc::Status& status, bool visible)
{
  const auto display = std::string(Translate(fleet_opc::Display(status)));
  if (!body || display.empty()) {
    OpcShow(body, kOpcLabel, false);
    OpcShow(body, kOpcBacking, false);
    return true;
  }
  auto* backing           = OpcEnsureBacking(body);
  auto* label             = OpcEnsureLabel(body, kOpcLabel);
  auto* label_native      = label ? label->transform() : nullptr;
  auto* backing_native    = backing ? backing->transform() : nullptr;
  auto* label_transform   = label_native ? label_native->As<unity::RectTransform>() : nullptr;
  auto* backing_transform = backing_native ? backing_native->As<unity::RectTransform>() : nullptr;
  auto& appearances       = Opc().appearances;
  if (!label_transform || !backing_transform) {
    appearances.erase(body);
    OpcShow(body, kOpcLabel, false);
    OpcShow(body, kOpcBacking, false);
    return false;
  }
  const auto previous = appearances.find(body);
  const bool same_objects =
      previous != appearances.end() && previous->second.Matches(label_transform, backing_transform);
  const bool move    = !same_objects || previous->second.selected != selected;
  const bool recolor = !same_objects || previous->second.safe != status.safe_on_node
                       || previous->second.depleted != status.depleted || previous->second.opc != status.cargo.opc;
  const auto color =
      status.safe_on_node ? unity::Color{0.45f, 0.86f, 1, 1} : OpcWarningColor(status.depleted, status.cargo.opc);
  // Lay out both siblings when either object is replaced so the label stays on top of its backing.
  if ((move
       && (!OpcPlace(backing_transform, {0.5f, 1}, {0.5f, 0}, {108, 30}, {0, selected ? 25.0f : 15.0f})
           || !OpcPlace(label_transform, {0.5f, 1}, {0.5f, 0}, {148, 36}, {0, selected ? 24.0f : 14.0f})))
      || (recolor && !label->TryCall<"set_color", void(unity::Color)>(color))
      || !OpcText(label, "<b>" + display + "</b>")) {
    appearances.erase(body);
    OpcShow(body, kOpcLabel, false);
    OpcShow(body, kOpcBacking, false);
    return false;
  }
  if (!same_objects) {
    appearances.insert_or_assign(body, OpcAppearance{il2cpp::GcHandle::Weak(label_transform),
                                                     il2cpp::GcHandle::Weak(backing_transform), selected,
                                                     status.safe_on_node, status.depleted, status.cargo.opc});
  } else {
    auto& painted    = appearances.at(body);
    painted.selected = selected;
    painted.safe     = status.safe_on_node;
    painted.depleted = status.depleted;
    painted.opc      = status.cargo.opc;
  }
  OpcSetActive(backing, visible);
  OpcSetActive(label_transform->gameObject(), visible);
  return true;
}
bool OpcRenderCard(unity::Transform* timer, const std::string& display, const fleet_opc::Status& status, bool visible)
{
  if (!timer || display.empty()) {
    OpcShow(timer, kOpcCardLabel, false);
    return true;
  }
  auto* label       = OpcEnsureLabel(timer, kOpcCardLabel);
  auto* native      = label ? label->transform() : nullptr;
  auto* rect        = native ? native->As<unity::RectTransform>() : nullptr;
  auto& appearances = Opc().appearances;
  if (!rect) {
    appearances.erase(timer);
    OpcShow(timer, kOpcCardLabel, false);
    return false;
  }
  const auto previous    = appearances.find(timer);
  const bool same_object = previous != appearances.end() && previous->second.Matches(rect);
  const bool recolor =
      !same_object || previous->second.depleted != status.depleted || previous->second.opc != status.cargo.opc;
  const auto color = status.depleted ? OpcWarningColor(true, status.cargo.opc) : unity::Color{0.82f, 0.91f, 0.96f, 1};
  if ((!same_object && !OpcPlace(rect, {0.5f, 0.5f}, {0.5f, 0.5f}, {190, 26}, {7.6f, -39}))
      || (recolor && !label->TryCall<"set_color", void(unity::Color)>(color)) || !OpcText(label, display)) {
    appearances.erase(timer);
    OpcShow(timer, kOpcCardLabel, false);
    return false;
  }
  if (!same_object)
    appearances.insert_or_assign(timer, OpcAppearance{il2cpp::GcHandle::Weak(rect), {}});
  auto& painted    = appearances.at(timer);
  painted.depleted = status.depleted;
  painted.opc      = status.cargo.opc;
  OpcSetActive(rect->gameObject(), visible);
  return true;
}

void OpcRelease(FleetLocalViewController* source)
{
  auto& state = Opc();
  auto  found = state.views.find(source);
  if (found == state.views.end())
    return;
  auto root = il2cpp::GcHandle::Strong(found->second.source.Get());
  state.views.erase(found);
  auto* view = root.Get<FleetLocalViewController>();
  if (!state.touched || !unity::Alive(view))
    return;
  auto body = il2cpp::GcHandle::Strong(fleet_opc_binding::Body(view));
  OpcHideBody(body.Get<unity::Transform>());
  if (auto* recall = fleet_opc_binding::ChildObject(OpcRecallHost(body.Get<unity::Transform>()), kOpcRecall)) {
    recall->Set<"name">(il2cpp::NewString("CommunityOpcRecallRetired"));
    unity::Destroy(recall);
  }
  OpcShow(fleet_opc_binding::TimerAnchor(view), kOpcCardLabel, false);
}

fleet_opc::Status OpcObserveMining(il2cpp::GcHandle& fleet_root, int32_t slot, int64_t id, int32_t fleet_state,
                                   OpcMiningSamples* samples)
{
  auto*      fleet    = fleet_root.Get<FleetPlayerData>();
  auto*      sample   = samples ? &(*samples)[slot] : nullptr;
  const auto revision = fleet_opc::CargoRevision(slot);
  if (sample && sample->fleet.Get() == fleet && sample->id == id && sample->state == fleet_state
      && sample->revision == revision)
    return sample->status;

  const auto status = fleet_opc::Observe(fleet, slot, id, fleet_state);
  // A cargo callback can run inside an observation. The next view must resample the invalidated fleet.
  if (fleet_opc::CargoRevision(slot) != revision)
    return {};
  if (sample)
    *sample = {std::move(fleet_root), id, fleet_state, revision, status};
  return status;
}

void OpcRefresh(FleetLocalViewController* key, OpcMiningSamples* samples = nullptr)
{
  auto&      state = Opc();
  const auto found = state.views.find(key);
  if (found == state.views.end())
    return;
  auto* observed_source = found->second.source.Get();
  if (!observed_source) {
    state.views.erase(found);
    return;
  }
  auto  source_root = il2cpp::GcHandle::Strong(observed_source);
  auto* source      = source_root.Get<FleetLocalViewController>();
  if (!source)
    return;
  if (!unity::Alive(source)) {
    state.views.erase(found);
    return;
  }
  const auto generation  = found->second.generation;
  const auto still_owned = [&] {
    const auto current = state.views.find(key);
    return current != state.views.end() && current->second.generation == generation;
  };
  const bool eta               = Config::Get().ui.fleet_hud_opc_eta;
  const bool highlight_enabled = Config::Get().ui.highlight_opc_fleets;
  const bool recall_enabled    = Config::Get().ui.fleet_hud_opc_recall;
  if (!eta && !highlight_enabled && !recall_enabled && !state.touched)
    return;
  state.touched   = state.touched || eta || highlight_enabled || recall_enabled;
  auto* body      = fleet_opc_binding::Body(source);
  auto  body_root = il2cpp::GcHandle::Strong(body);
  if (!still_owned())
    return;
  if (!eta && !highlight_enabled && !recall_enabled) {
    OpcHideBody(body);
    OpcShow(fleet_opc_binding::TimerAnchor(source), kOpcCardLabel, false);
    return;
  }
  auto       fleet_root  = il2cpp::GcHandle::Strong(source->fleet());
  auto*      fleet       = fleet_root.Get<FleetPlayerData>();
  const auto slot        = fleet ? fleet->TryCall<"get_Index", int32_t>() : il2cpp::CallResult<int32_t>{};
  const auto id          = fleet ? fleet->TryCall<"get_Id", int64_t>() : il2cpp::CallResult<int64_t>{};
  const auto fleet_state = fleet ? fleet->TryCall<"get_CurrentState", FleetState>() : il2cpp::CallResult<FleetState>{};
  const bool active      = unity::ActiveAndEnabled(source);
  const bool usable      = active && slot && slot.value >= 0 && slot.value < 10 && id && id.value != 0 && fleet_state;
  auto*      bar         = fleet_opc_binding::Bar(source);
  auto       bar_root    = il2cpp::GcHandle::Strong(bar);
  auto*      panel       = bar ? bar->fleetPanelController() : nullptr;
  auto       panel_root  = il2cpp::GcHandle::Strong(panel);
  const auto selected =
      bar && slot ? bar->TryCall<"IsIndexSelected", bool(int32_t)>(slot.value) : il2cpp::CallResult<bool>{};
  const bool panel_component = panel == source;
  const bool selected_view   = panel_component || (selected && selected.value);
  if (!still_owned())
    return;
  if (!usable) {
    OpcHideBody(body);
    if (panel_component)
      OpcShow(fleet_opc_binding::TimerAnchor(panel), kOpcCardLabel, false);
    return;
  }

  // Setup backoff must not keep artwork visible after its data ceases to apply.
  // These observations retain the shared cargo cache and frame cadence; only
  // allocation/configuration work below waits for the retry deadline.
  const auto has_ship      = highlight_enabled ? fleet->TryCall<"get_HasShip", bool>() : il2cpp::CallResult<bool>{};
  const auto native_state  = static_cast<int32_t>(fleet_state.value);
  const bool deployed      = (native_state & static_cast<int32_t>(FleetState::Deployed)) != 0;
  const bool can_highlight = highlight_enabled && body && has_ship && has_ship.value && deployed;
  auto&      watch         = state.node_watches[slot.value];
  const bool mining        = eta && fleet_state.value == FleetState::Mining;
  const bool idle          = eta && fleet_state.value == FleetState::IdleInSpace;
  const bool can_observe_mining = mining || (idle && watch.fleet == id.value);
  auto       status = can_observe_mining ? OpcObserveMining(fleet_root, slot.value, id.value, native_state, samples)
                                         : fleet_opc::Status{};
  if (!still_owned())
    return;
  const auto now = OpcNow();
  watch.Update(id.value, mining, idle, status, now);
  const bool warning_visible = fleet_opc::WarningVisible(status, now);
  const auto cargo = can_observe_mining
                         ? status.cargo
                         : (can_highlight || recall_enabled ? fleet_opc::Read(fleet, slot.value, id.value, native_state)
                                                            : fleet_opc::Cargo{});
  const bool show  = can_highlight && (status.depleted || cargo.opc);
  const bool show_recall  = body
                            && fleet_opc::CanRecallCargo(cargo, recall_enabled, bar && !panel_component,
                                                         OpcRecallable(fleet_state.value), id.value, id.value);
  const auto display      = std::string(Translate(fleet_opc::Display(status)));
  auto*      timer        = panel_component ? fleet_opc_binding::TimerAnchor(source) : nullptr;
  auto       timer_root   = il2cpp::GcHandle::Strong(timer);
  const auto card_display = timer ? std::string(Translate(fleet_opc::CardDisplay(status))) : std::string{};
  if (!still_owned())
    return;
  const auto highlight_name = OpcHighlightName(status.depleted, cargo.opc);
  for (const auto name : {kOpcHighlight, kNodeHighlight, kNodeOpcHighlight})
    if (!show || !warning_visible || name != highlight_name)
      OpcShow(body, name, false);
  if (!show_recall)
    OpcShow(OpcRecallHost(body), kOpcRecall, false);
  if (display.empty()) {
    OpcShow(body, kOpcLabel, false);
    OpcShow(body, kOpcBacking, false);
  }
  if (card_display.empty())
    OpcShow(timer, kOpcCardLabel, false);
  const auto current = state.views.find(key);
  if (current == state.views.end() || current->second.generation != generation)
    return;
  // Backoff belongs to this fleet and native anchor, not to a reused widget.
  const auto body_id  = reinterpret_cast<uintptr_t>(body);
  const auto timer_id = reinterpret_cast<uintptr_t>(timer);
  if (current->second.fleet != id.value || current->second.body != body_id || current->second.timer != timer_id) {
    current->second.fleet    = id.value;
    current->second.body     = body_id;
    current->second.timer    = timer_id;
    current->second.retry    = 0;
    current->second.failures = 0;
  }
  if (!show && !show_recall && display.empty() && card_display.empty()) {
    current->second.retry    = 0;
    current->second.failures = 0;
    return;
  }
  if (current->second.retry > OpcNow()) {
    // A failure in one surface must not keep another surface's previous
    // nonempty value visible when the current status has changed.
    if (!display.empty() && !OpcLabelMatches(body, kOpcLabel, "<b>" + display + "</b>")) {
      OpcShow(body, kOpcLabel, false);
      OpcShow(body, kOpcBacking, false);
    }
    if (!card_display.empty() && !OpcLabelMatches(timer, kOpcCardLabel, card_display))
      OpcShow(timer, kOpcCardLabel, false);
    return;
  }
  bool success = true;
  if (show_recall)
    success = OpcRenderRecall(body, generation, OpcNow() >= current->second.recall_after);
  if (show) {
    auto* highlight = fleet_opc_binding::ChildObject(body, highlight_name);
    if (!highlight)
      highlight = OpcCreateHighlight(body, status.depleted, cargo.opc);
    OpcSetActive(highlight, warning_visible);
    success = highlight != nullptr && success;
  }
  if (!display.empty())
    success = OpcRenderEta(body, selected_view, status, warning_visible) && success;
  if (!card_display.empty())
    success = OpcRenderCard(timer, card_display, status, warning_visible) && success;
  // Native calls may rebind/release a row. Do not publish bookkeeping through a
  // stale unordered_map iterator or apply the previous generation's backoff.
  const auto latest = state.views.find(key);
  if (latest == state.views.end() || latest->second.generation != generation) {
    // Rebinding during refresh defers the new generation's draw, so retire the old draw before the next frame.
    if (unity::Alive(body_root.Get()))
      OpcHideBody(body_root.Get<unity::Transform>());
    if (unity::Alive(timer_root.Get()))
      OpcShow(timer_root.Get<unity::Transform>(), kOpcCardLabel, false);
    return;
  }
  if (success) {
    latest->second.retry    = 0;
    latest->second.failures = 0;
  } else {
    latest->second.failures = std::min<uint8_t>(6, latest->second.failures + 1);
    latest->second.retry    = OpcNow() + std::min<int64_t>(30000, int64_t{1000} << (latest->second.failures - 1));
  }
}
void OpcBind(FleetLocalViewController* source)
{
  auto& state = Opc();
  if (!state.installed)
    return;
  std::erase_if(state.views, [](const auto& entry) { return !entry.second.source.Get(); });
  auto weak = il2cpp::GcHandle::Weak(source);
  if (!weak)
    return;
  state.views.insert_or_assign(source, OpcView{std::move(weak), ++state.generation});
  if (!state.updating
      && (Config::Get().ui.highlight_opc_fleets || Config::Get().ui.fleet_hud_opc_eta
          || Config::Get().ui.fleet_hud_opc_recall)) {
    state.updating = true;
    OpcRefresh(source);
    state.updating = false;
  }
}
void OpcFrame()
{
  auto& state = Opc();
  if (state.updating)
    return;
  OpcProcessRecall();
  if (state.views.empty()) {
    state.appearances.clear();
    state.node_watches = {};
    return;
  }
  const auto& ui      = Config::Get().ui;
  const auto  enabled = uint8_t{static_cast<uint8_t>((ui.highlight_opc_fleets ? 1 : 0) | (ui.fleet_hud_opc_eta ? 2 : 0)
                                                     | (ui.fleet_hud_opc_recall ? 4 : 0))};
  const bool  changed = enabled != state.options_active;
  if (!enabled && !changed)
    return;
  const auto now = OpcNow();
  if (now < state.next && !changed)
    return;
  if (changed) {
    for (int32_t slot = 0; slot < 10; ++slot)
      fleet_opc::Invalidate(slot);
    for (auto& [_, view] : state.views) {
      view.retry    = 0;
      view.failures = 0;
    }
  }
  state.options_active = enabled;
  state.next           = now + 1000;
  std::erase_if(state.appearances, [](const auto& entry) { return !entry.second.label.Get(); });
  std::vector<FleetLocalViewController*> keys;
  keys.reserve(state.views.size());
  for (const auto& [key, view] : state.views)
    keys.push_back(key);
  state.updating = true;
  OpcMiningSamples samples;
  for (auto* key : keys)
    OpcRefresh(key, &samples);
  state.updating = false;
}

void FleetLocalViewController_BindDataContext_OpcHook(auto original, FleetLocalViewController* _this,
                                                      il2cpp::Object* provider, il2cpp::Object* context)
{
  OpcRelease(_this);
  original(_this, provider, context);
  OpcBind(_this);
}
void FleetLocalViewController_OnCurrentCargoReactiveEvent_OpcHook(auto original, FleetLocalViewController* _this,
                                                                  int32_t dirty_flags)
{
  original(_this, dirty_flags);
  if (!Config::Get().ui.highlight_opc_fleets && !Config::Get().ui.fleet_hud_opc_eta
      && !Config::Get().ui.fleet_hud_opc_recall)
    return;
  auto       root = il2cpp::GcHandle::Strong(_this->fleet());
  const auto slot = root ? root.Get<FleetPlayerData>()->TryCall<"get_Index", int32_t>() : il2cpp::CallResult<int32_t>{};
  if (slot)
    fleet_opc::Invalidate(slot.value);
  if (!Opc().updating) {
    Opc().updating = true;
    OpcRefresh(_this);
    Opc().updating = false;
  }
}
bool InstallOpcIndicators()
{
  if (!opc_recall_click.Initialize(InstanceMethodLike<LocaleTextContext>(IL2CPP_TYPE_VOID, {}).Info(),
                                   OpcRecallClicked))
    spdlog::warn("[OpcIndicators] Recall button unavailable: native callback schema changed");
  using View       = FleetLocalViewController::Class;
  const auto bind  = View::Method<void(il2cpp::Object*, il2cpp::Object*)>("BindDataContext");
  const auto cargo = View::Method<void(int32_t)>("OnCurrentCargoReactiveEvent");
  // Only the concrete local view owns the tile and the selected panel. Reject inherited hooks and shared entries.
  if (!bind || !cargo || bind.Info()->klass != View::Raw() || cargo.Info()->klass != View::Raw()) {
    spdlog::warn("[OpcIndicators] local view callbacks are unavailable");
    return false;
  }
  auto* bind_entry  = il2cpp::DetourTarget(bind);
  auto* cargo_entry = il2cpp::DetourTarget(cargo);
  if (bind_entry == cargo_entry) {
    spdlog::warn("[OpcIndicators] incompatible callbacks share a native entry; indicators unavailable");
    return false;
  }
  il2cpp::HookSet hooks("OpcIndicators");
  IL2CPP_STAGE_AT(hooks, bind_entry, FleetLocalViewController_BindDataContext_OpcHook);
  IL2CPP_STAGE_AT(hooks, cargo_entry, FleetLocalViewController_OnCurrentCargoReactiveEvent_OpcHook);
  Opc().installed = hooks.Commit();
  return Opc().installed;
}

} // namespace

const Feature kOpcIndicators{"OpcIndicators", &Config::Patches::opcindicatorhooks, InstallOpcIndicators, OpcFrame};
