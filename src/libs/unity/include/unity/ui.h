#pragma once

// Unity UI and TextMeshPro: canvases, images, buttons, toggles, text, input fields and the event system, plus the
// small helpers for building UI from native code and keeping a decoded image alive across scene reloads.

#include "core.h"

#include <il2cpp/il2cpp.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace unity
{
struct GridLayoutGroup : Behaviour {
  using Class = il2cpp::Class<"UnityEngine.UI", "UnityEngine.UI", "GridLayoutGroup">;

  Vector2 cellSize()
  { return Get<"cellSize", Vector2>(); }
  void SetCellSize(Vector2 value)
  { Set<"cellSize">(value); }
  // Its columns, when the grid has a fixed number of them.
  int32_t constraintCount()
  { return Get<"constraintCount", int32_t>(); }
  void SetConstraintCount(int32_t value)
  { Set<"constraintCount">(value); }
};

struct LayoutElement : Behaviour {
  using Class = il2cpp::Class<"UnityEngine.UI", "UnityEngine.UI", "LayoutElement">;

  bool ignoreLayout()
  { return Get<"ignoreLayout", bool>(); }
  void SetIgnoreLayout(bool value)
  { Set<"ignoreLayout">(value); }
  // Sizes a layout group gives the object; -1 leaves the choice to its other layout components.
  void SetMinWidth(float value)
  { Set<"minWidth">(value); }
  void SetPreferredWidth(float value)
  { Set<"preferredWidth">(value); }
  void SetMinHeight(float value)
  { Set<"minHeight">(value); }
  void SetPreferredHeight(float value)
  { Set<"preferredHeight">(value); }
};

// Lays its active children out in a row.
struct HorizontalLayoutGroup : Behaviour {
  using Class = il2cpp::Class<"UnityEngine.UI", "UnityEngine.UI", "HorizontalLayoutGroup">;

  float spacing()
  { return Get<"spacing", float>(); }
  // Whether the group sets its children's widths and heights, rather than only placing them.
  bool childControlWidth()
  { return Get<"childControlWidth", bool>(); }
  bool childControlHeight()
  { return Get<"childControlHeight", bool>(); }
};

struct LayoutRebuilder {
  using Class = il2cpp::Class<"UnityEngine.UI", "UnityEngine.UI", "LayoutRebuilder">;

  static void ForceRebuildLayoutImmediate(RectTransform* rect)
  { Class::Call<"ForceRebuildLayoutImmediate">(rect); }
  static void MarkLayoutForRebuild(RectTransform* rect)
  { Class::Call<"MarkLayoutForRebuild">(rect); }
};

struct CanvasScaler : Behaviour {
  using Class = il2cpp::Class<"UnityEngine.UI", "UnityEngine.UI", "CanvasScaler">;

  // The property, which the scaler applies on its next Update; not the managed SetScaleFactor method, which writes
  // Canvas.scaleFactor at once.
  void SetScaleFactor(float value)
  { Set<"scaleFactor">(value); }
};

// UnityEngine.UI.Slider; handleRect is the knob the player drags, null on a slider without one.
struct Slider : Behaviour {
  using Class = il2cpp::Class<"UnityEngine.UI", "UnityEngine.UI", "Slider">;

  RectTransform* handleRect()
  { return Get<"handleRect", RectTransform*>(); }
};

// UnityEngine.UI.Image; color and raycastTarget come from Graphic.
struct Image : Behaviour {
  using Class = il2cpp::Class<"UnityEngine.UI", "UnityEngine.UI", "Image">;

  enum class Type : int32_t {
    Simple = 0,
    Sliced = 1,
    Tiled  = 2,
    Filled = 3,
  };

  Sprite* sprite()
  { return Get<"sprite", Sprite*>(); }
  void SetSprite(Sprite* value)
  { Set<"sprite">(value); }
  Sprite* overrideSprite()
  { return Get<"overrideSprite", Sprite*>(); }
  void SetOverrideSprite(Sprite* value)
  { Set<"overrideSprite">(value); }
  Type type()
  { return Get<"type", Type>(); }
  void SetType(Type value)
  { Set<"type">(value); }
  void SetPreserveAspect(bool value)
  { Set<"preserveAspect">(value); }
  void SetPixelsPerUnitMultiplier(float value)
  { Set<"pixelsPerUnitMultiplier">(value); }
  Color color()
  { return Get<"color", Color>(); }
  void SetColor(Color value)
  { Set<"color">(value); }
  void SetRaycastTarget(bool value)
  { Set<"raycastTarget">(value); }
  void SetVerticesDirty()
  { Call<"SetVerticesDirty">(); }
};

// UnityEngine.Events.UnityAction, a delegate without parameters.
struct UnityAction : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine.Events", "UnityAction">;

  // An action calling the instance method `target` on `receiver`; null when their types do not fit.
  static UnityAction* New(il2cpp::Object* receiver, il2cpp::Method target)
  { return static_cast<UnityAction*>(il2cpp::NewClosedDelegate(Class::Raw(), receiver, target)); }
};

struct Button : Behaviour {
  using Class = il2cpp::Class<"UnityEngine.UI", "UnityEngine.UI", "Button">;

  // Declared on Selectable.
  void SetInteractable(bool value)
  { Set<"interactable">(value); }
  bool IsInteractable()
  { return Call<"IsInteractable", bool>(); }
  // Declared on Selectable: the graphic tinted on hover and press.
  void SetTargetGraphic(Image* value)
  { Set<"targetGraphic">(value); }
  // Selectable.Transition: 0 None.
  void SetTransition(int32_t value)
  { Set<"transition">(value); }
  // Calls `action` on each click; the button keeps it alive.
  bool AddListener(UnityAction* action)
  {
    auto* event = Get<"onClick", il2cpp::Object*>();
    return event && event->TryCall<"AddListener", void(UnityAction*)>(action);
  }

  void Press()
  { Call<"Press">(); }
  bool TryPress()
  { return static_cast<bool>(TryCall<"Press">()); }
};

// Lets the graphics of its canvas take clicks. A nested canvas needs its own.
struct GraphicRaycaster : Behaviour {
  using Class = il2cpp::Class<"UnityEngine.UI", "UnityEngine.UI", "GraphicRaycaster">;
};

struct EventSystem : Behaviour {
  using Class = il2cpp::Class<"UnityEngine.UI", "UnityEngine.EventSystems", "EventSystem">;

  GameObject* currentSelectedGameObject()
  { return Get<"currentSelectedGameObject", GameObject*>(); }
  void SetSelectedGameObject(GameObject* object)
  { Call<"SetSelectedGameObject">(object); }

  // Keyboard navigation: arrows move the selection, Enter presses it.
  bool sendNavigationEvents()
  { return Get<"sendNavigationEvents", bool>(); }
  void SetSendNavigationEvents(bool value)
  { Set<"sendNavigationEvents">(value); }

  static EventSystem* current()
  { return Class::Get<"current", EventSystem*>(); }
};

struct PointerEventData : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.UI", "UnityEngine.EventSystems", "PointerEventData">;
};

// UnityEngine.UI.Scrollbar; the handle slides in its parent.
struct Scrollbar : Behaviour {
  using Class = il2cpp::Class<"UnityEngine.UI", "UnityEngine.UI", "Scrollbar">;

  enum class Direction : int32_t {
    LeftToRight = 0,
    RightToLeft = 1,
    BottomToTop = 2,
    TopToBottom = 3,
  };

  void SetHandleRect(RectTransform* value)
  { Set<"handleRect">(value); }
  void SetDirection(Direction value)
  { Set<"direction">(value); }
  // Declared on Selectable: the graphic tinted on hover and press.
  void SetTargetGraphic(Image* value)
  { Set<"targetGraphic">(value); }
};

// Scrolls its content inside its viewport.
struct ScrollRect : Behaviour {
  using Class = il2cpp::Class<"UnityEngine.UI", "UnityEngine.UI", "ScrollRect">;

  void SetViewport(RectTransform* value)
  { Set<"viewport">(value); }
  void SetContent(RectTransform* value)
  { Set<"content">(value); }
  void SetHorizontal(bool value)
  { Set<"horizontal">(value); }
  void SetVertical(bool value)
  { Set<"vertical">(value); }
  // ScrollRect.MovementType: 2 Clamped.
  void SetMovementType(int32_t value)
  { Set<"movementType">(value); }
  void SetScrollSensitivity(float value)
  { Set<"scrollSensitivity">(value); }
  void SetVerticalScrollbar(Scrollbar* value)
  { Set<"verticalScrollbar">(value); }
  // ScrollRect.ScrollbarVisibility: 1 AutoHide, which hides the bar while everything fits.
  void SetVerticalScrollbarVisibility(int32_t value)
  { Set<"verticalScrollbarVisibility">(value); }
  void StopMovement()
  { Call<"StopMovement">(); }
};

struct Toggle : Behaviour {
  using Class = il2cpp::Class<"UnityEngine.UI", "UnityEngine.UI", "Toggle">;

  bool isOn()
  { return Get<"isOn", bool>(); }
  void SetIsOn(bool value)
  { Set<"isOn">(value); }
  // The graphic that shows the toggle is on, such as a checkmark; the toggle shows and hides it.
  void SetGraphic(Image* value)
  { SetField<"graphic">(value); }
  // The graphic clicked and tinted, declared on Selectable.
  void SetTargetGraphic(Image* value)
  { Set<"targetGraphic">(value); }

  // Goes through the pointer handler instead of the isOn setter, so interactable checks and listeners behave as for
  // a real click.
  void SimulateClick()
  {
    if (auto* event = il2cpp::New<PointerEventData>(EventSystem::current()))
      Call<"OnPointerClick">(event);
  }
};

struct TMP_Text : Behaviour {
  using Class = il2cpp::Class<"Unity.TextMeshPro", "TMPro", "TMP_Text">;

  // TMPro.TextAlignmentOptions, the ones in use.
  enum class Alignment : int32_t {
    TopLeft = 0x101,
    Top     = 0x102,
    Left    = 0x201,
    Center  = 0x202,
    Right   = 0x204,
  };
  // TMPro.FontStyles, the flags in use.
  enum class Style : int32_t {
    Underline = 4,
  };
  // TMPro.TextOverflowModes, the ones in use.
  enum class Overflow : int32_t {
    Overflow = 0,
    Ellipsis = 1,
  };

  // A TMP_FontAsset.
  il2cpp::Object* font()
  { return Get<"font", il2cpp::Object*>(); }
  void SetFont(il2cpp::Object* value)
  { Set<"font">(value); }
  // The Material the text draws with, which carries its outline and shadow. Shared by other text in it.
  il2cpp::Object* fontSharedMaterial()
  { return Get<"fontSharedMaterial", il2cpp::Object*>(); }
  void SetFontSharedMaterial(il2cpp::Object* value)
  { Set<"fontSharedMaterial">(value); }
  float fontSize()
  { return Get<"fontSize", float>(); }
  // The width the text needs on one line, in its own units.
  float preferredWidth()
  { return Get<"preferredWidth", float>(); }
  // The size the text needs when wrapped at `width`, with room for `height`.
  Vector2 GetPreferredValues(float width, float height)
  { return Call<"GetPreferredValues", Vector2(float, float)>(width, height); }
  // The box around the drawn characters, in local space; empty until the text is first drawn.
  Bounds textBounds()
  { return Get<"textBounds", Bounds>(); }
  void SetFontSize(float value)
  { Set<"fontSize">(value); }
  Style fontStyle()
  { return Get<"fontStyle", Style>(); }
  void SetFontStyle(Style value)
  { Set<"fontStyle">(value); }
  void SetAlignment(Alignment value)
  { Set<"alignment">(value); }
  Color color()
  { return Get<"color", Color>(); }
  void SetColor(Color value)
  { Set<"color">(value); }
  bool raycastTarget()
  { return Get<"raycastTarget", bool>(); }
  void SetRaycastTarget(bool value)
  { Set<"raycastTarget">(value); }
  void SetEnableWordWrapping(bool value)
  { Set<"enableWordWrapping">(value); }
  void SetRichText(bool value)
  { Set<"richText">(value); }
  void SetOverflowMode(Overflow value)
  { Set<"overflowMode">(value); }
  void SetEnableAutoSizing(bool value)
  { Set<"enableAutoSizing">(value); }
  // The sizes auto-sizing picks between.
  void SetFontSizeRange(float min, float max)
  {
    Set<"fontSizeMin">(min);
    Set<"fontSizeMax">(max);
  }
  void SetText(std::string_view value)
  { Set<"text">(il2cpp::NewString(value)); }
};

struct TextMeshProUGUI : TMP_Text {
  using Class = il2cpp::Class<"Unity.TextMeshPro", "TMPro", "TextMeshProUGUI">;
};

struct TMP_InputField : Behaviour {
  using Class = il2cpp::Class<"Unity.TextMeshPro", "TMPro", "TMP_InputField">;

  bool isFocused()
  { return Get<"isFocused", bool>(); }
  void ActivateInputField()
  { Call<"ActivateInputField">(); }
  std::string text()
  { return il2cpp::ToUtf8(Get<"text", Il2CppString*>()); }
  void SetText(std::string_view value)
  { Set<"text">(il2cpp::NewString(value)); }

  // The parts an input field is built from: the masked area the text scrolls in, the text, and the placeholder shown
  // while it is empty.
  void SetTextViewport(RectTransform* value)
  { Set<"textViewport">(value); }
  void SetTextComponent(TMP_Text* value)
  { Set<"textComponent">(value); }
  void SetPlaceholder(TMP_Text* value)
  { Set<"placeholder">(value); }
  // A TMP_FontAsset, applied to the text and placeholder.
  void SetFontAsset(il2cpp::Object* value)
  { Set<"fontAsset">(value); }
  void SetPointSize(float value)
  { Set<"pointSize">(value); }
  // Off shows typed tags as they are.
  void SetRichText(bool value)
  { Set<"richText">(value); }
  void SetCaretColor(Color value)
  {
    Set<"customCaretColor">(true);
    Set<"caretColor">(value);
  }
  // Declared on Selectable: the graphic tinted on hover and press.
  void SetTargetGraphic(Image* value)
  { Set<"targetGraphic">(value); }
};

// Clips its children to its rectangle, as an input field's text area needs.
struct RectMask2D : Behaviour {
  using Class = il2cpp::Class<"UnityEngine.UI", "UnityEngine.UI", "RectMask2D">;
};

// Converts between a canvas's world points, the screen, and a RectTransform's local points.
struct RectTransformUtility {
  using Class = il2cpp::Class<"UnityEngine.UIModule", "UnityEngine", "RectTransformUtility">;

  static bool RectangleContainsScreenPoint(RectTransform* rect, Vector2 point, Camera* camera)
  { return Class::Call<"RectangleContainsScreenPoint", bool>(rect, point, camera); }
  // `camera` is the one drawing the canvas, null for a screen-space overlay canvas.
  static Vector2 WorldToScreenPoint(Camera* camera, Vector3 point)
  { return Class::Call<"WorldToScreenPoint", Vector2(Camera*, Vector3)>(camera, point); }
  // The screen point in `rect`'s local space, from its pivot; nothing when it misses the rectangle's plane.
  static std::optional<Vector2> ScreenPointToLocalPointInRectangle(RectTransform* rect, Vector2 point, Camera* camera)
  {
    Vector2 local{};
    if (!Class::Call<"ScreenPointToLocalPointInRectangle",
                     bool(RectTransform*, Vector2, Camera*, std::reference_wrapper<Vector2>)>(rect, point, camera,
                                                                                              std::ref(local)))
      return std::nullopt;
    return local;
  }
};

// The root canvas `transform` is drawn on, or null.
inline Canvas* RootCanvasOf(Transform* transform)
{
  auto* canvas = transform ? transform->FindInParents<Canvas>() : nullptr;
  auto* root   = canvas ? canvas->rootCanvas() : nullptr;
  return root ? root : canvas;
}

// The camera that draws `canvas`, null for a screen-space overlay one, as RectTransformUtility expects.
inline Camera* CanvasCamera(Canvas* canvas)
{ return canvas && canvas->renderMode() != Canvas::RenderMode::ScreenSpaceOverlay ? canvas->worldCamera() : nullptr; }

// The nearest ancestor of `transform` (or itself) with a Canvas, so an overlay attached there covers the screen.
// `transform` when there is none.
inline Transform* CanvasRoot(Transform* transform)
{
  auto* canvas = transform ? transform->FindInParents<Canvas>() : nullptr;
  auto* root   = canvas ? canvas->transform() : nullptr;
  return root ? root : transform;
}

// An inactive GameObject with a RectTransform under `parent`, for building UI. `root` keeps it alive while the
// caller builds it; once parented, the hierarchy owns it.
inline RectTransform* CreateUiObject(std::string_view name, Transform* parent, il2cpp::GcHandle& root)
{
  auto* object = GameObject::Create(name);
  root         = il2cpp::GcHandle::Strong(object);
  if (!object)
    return nullptr;
  object->SetActive(false);
  auto* transform = object->AddComponent<RectTransform>();
  if (transform)
    transform->SetParent(parent, false);
  return transform;
}

// An image decoded once and kept while Unity keeps it: a scene reload unloads the texture, and the next use
// decodes it again. Holds strong GC handles, so an instance must not outlive the runtime.
class ImageAsset
{
public:
  // Decodes `data` unless the texture is still loaded. False when it cannot be decoded.
  bool Load(const uint8_t* data, size_t size, bool mipmaps = false)
  {
    if (Texture())
      return true;
    sprite_.Reset();
    texture_ = il2cpp::GcHandle::Strong(Texture2D::Decode(data, size, mipmaps));
    return Texture() != nullptr;
  }

  Texture2D* Texture() const
  {
    auto* texture = texture_.Get<Texture2D>();
    return Alive(texture) ? texture : nullptr;
  }

  // A sprite over the whole texture, created on first use.
  unity::Sprite* Sprite()
  {
    if (auto* sprite = sprite_.Get<unity::Sprite>(); Alive(sprite))
      return sprite;
    auto* texture = Texture();
    if (!texture)
      return nullptr;
    const Rect whole{.width = static_cast<float>(texture->width()), .height = static_cast<float>(texture->height())};
    auto*      sprite = unity::Sprite::Create(texture, whole, Vector2{.x = 0.5f, .y = 0.5f});
    sprite_           = il2cpp::GcHandle::Strong(sprite);
    return sprite;
  }

  // Height over width; 1 without a texture.
  float AspectRatio() const
  {
    auto* texture = Texture();
    return texture && texture->width() > 0 ? static_cast<float>(texture->height()) / texture->width() : 1.0f;
  }

private:
  il2cpp::GcHandle texture_;
  il2cpp::GcHandle sprite_;
};
} // namespace unity
