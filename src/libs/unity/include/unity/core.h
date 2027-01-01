#pragma once

// UnityEngine's core types for IL2CPP bindings: math structs, objects and their lifetime, scene hierarchy, camera,
// screen and time, textures and sprites. Nothing here knows about any particular game.

#include <il2cpp/il2cpp.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>

namespace unity
{
struct Vector2 {
  float x, y;
};

struct Vector3 {
  float x, y, z;
};

struct Vector4 {
  float x, y, z, w;
};

// Each component times `scale`: the same float multiplies as writing them out.
constexpr Vector2 operator*(Vector2 vector, float scale)
{ return {vector.x * scale, vector.y * scale}; }
constexpr Vector3 operator*(Vector3 vector, float scale)
{ return {vector.x * scale, vector.y * scale, vector.z * scale}; }

struct Quaternion {
  float x, y, z, w;
};

struct Color {
  float r, g, b, a;
};

struct Rect {
  float x, y, width, height;
};

struct Bounds {
  Vector3 center, extents;
};

struct Color32 {
  uint8_t r, g, b, a;
};

// System.TimeSpan: 100 ns ticks.
struct TimeSpan {
  int64_t ticks;
};

// System.DateTime: 100 ns ticks since 0001-01-01 in the low 62 bits, the Kind in the top two.
struct DateTime {
  uint64_t dateData;

  // Unix seconds, or empty for DateTime.MinValue (unset).
  std::optional<int64_t> UnixSeconds() const
  {
    const auto ticks = static_cast<int64_t>(dateData & 0x3FFFFFFFFFFFFFFFull);
    if (ticks <= 0)
      return std::nullopt;
    return (ticks - 621355968000000000LL) / 10000000LL;
  }
};

struct Application {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Application">;

  // The game's window has the keyboard.
  static bool isFocused()
  { return Class::Get<"isFocused", bool>(); }
  // Opens `url` in the system's browser.
  static void OpenURL(std::string_view url)
  { Class::Call<"OpenURL">(il2cpp::NewString(url)); }

  static std::string TemporaryCachePath()
  { return il2cpp::ToUtf8(Class::Get<"temporaryCachePath", Il2CppString*>()); }
  static std::string PersistentDataPath()
  { return il2cpp::ToUtf8(Class::Get<"persistentDataPath", Il2CppString*>()); }
  static std::string Identifier()
  { return il2cpp::ToUtf8(Class::Get<"identifier", Il2CppString*>()); }
};

struct Caching {
  // The folder where Unity keeps downloaded asset bundles, or empty when it does not say. The game leaves out
  // Cache.path, so this asks the engine the way that property does.
  static std::string DefaultPath()
  {
    // UnityEngine.Bindings.ManagedSpanWrapper: UTF-16 text that the engine allocated.
    struct Span {
      void*   begin  = nullptr;
      int32_t length = 0;
    };
    using Marshaller = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine.Bindings", "OutStringMarshaller">;
    static const il2cpp::ICall<void(int32_t*)>       default_cache{"UnityEngine.Caching::get_defaultCache_Injected"};
    static const il2cpp::ICall<void(int32_t, Span*)> get_path{"UnityEngine.Cache::Cache_GetPath_Injected"};
    int32_t                                          cache = 0;
    Span                                             path;
    default_cache(&cache);
    if (cache)
      get_path(cache, &path);
    // Also frees the text.
    return path.begin ? il2cpp::ToUtf8(Marshaller::Call<"GetStringAndDispose", Il2CppString*(Span)>(path)) : "";
  }
};

// UnityEngine.Object's static members. il2cpp::ObjectClass() is System.Object, a different class.
struct UnityObject {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Object">;
};

// Unity's bool(Object): false for null, and for objects whose native side was destroyed even while a GC handle
// still holds the managed wrapper.
inline bool Alive(Il2CppObject* object)
{ return object && UnityObject::Class::Call<"op_Implicit", bool>(object); }

// Destroys `object` at the end of the frame, if it is still alive.
inline void Destroy(Il2CppObject* object)
{
  if (Alive(object))
    UnityObject::Class::Call<"Destroy", void(Il2CppObject*)>(object);
}

// The first loaded object of T. Scans every loaded object; keep it off per-frame paths.
template <typename T> T* FindObject()
{
  auto* type = T::Class::TypeObject();
  return type ? static_cast<T*>(UnityObject::Class::Call<"FindObjectOfType", Il2CppObject*>(type)) : nullptr;
}

// Every active loaded T. Scans every loaded object; keep it off per-frame paths.
template <typename T> il2cpp::Array<T*>* FindObjectsOfType()
{
  auto* type = T::Class::TypeObject();
  return type ? UnityObject::Class::Call<"FindObjectsOfType", il2cpp::Array<T*>*>(type) : nullptr;
}

// Every loaded T, active or not, including prefabs and other assets. Scans every loaded object; keep it off
// per-frame paths.
template <typename T> il2cpp::Array<T*>* FindObjectsOfTypeAll()
{
  using Resources = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Resources">;
  auto* type      = T::Class::TypeObject();
  return type ? Resources::Call<"FindObjectsOfTypeAll", il2cpp::Array<T*>*>(type) : nullptr;
}

// A new ScriptableObject of class T. Null when the class is missing.
template <typename T> T* CreateScriptableObject()
{
  using ScriptableObject = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "ScriptableObject">;
  auto* type             = T::Class::TypeObject();
  return type ? static_cast<T*>(ScriptableObject::Call<"CreateInstance", il2cpp::Object*>(type)) : nullptr;
}

// Behaviour.isActiveAndEnabled for any MonoBehaviour. The getter resolves once on Behaviour itself, so bindings
// resolved on their runtime class, such as Widget`1, can share it. It goes through the managed getter rather than an
// internal call: Unity 6 registers only get_isActiveAndEnabled_Injected, which takes the native object pointer. False
// when the getter is missing, like any other binding.
inline bool ActiveAndEnabled(il2cpp::Object* behaviour)
{
  using BehaviourClass      = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Behaviour">;
  static const auto* getter = il2cpp::detail::ResolveProperty(BehaviourClass::Raw(), "isActiveAndEnabled",
                                                              il2cpp::detail::SlotOf<bool>(), false, false);
  return il2cpp::detail::Invoke<bool>(getter, behaviour);
}

struct Transform;

struct GameObject : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "GameObject">;

  std::string Name()
  { return il2cpp::ToUtf8(Get<"name", Il2CppString*>()); }
  bool NameIs(std::string_view ascii)
  { return il2cpp::Equals(Get<"name", Il2CppString*>(), ascii); }
  Transform* transform()
  { return Get<"transform", Transform*>(); }
  void SetActive(bool active)
  { Call<"SetActive">(active); }
  // The layer cameras choose what to draw by.
  int32_t layer()
  { return Get<"layer", int32_t>(); }
  void SetLayer(int32_t value)
  { Set<"layer">(value); }
  bool activeSelf()
  { return Get<"activeSelf", bool>(); }
  // Active, and so are all its parents.
  bool activeInHierarchy()
  { return Get<"activeInHierarchy", bool>(); }

  // Passing System.Type selects the (Type) overloads over the string and generic ones. A null Type would throw in
  // managed code, so a missing class yields null instead.
  template <typename T> T* GetComponent()
  {
    auto* type = T::Class::TypeObject();
    return type ? Call<"GetComponent", T*>(type) : nullptr;
  }
  // The first active T on this GameObject or below it, depth first. Searches one hierarchy, where FindObject
  // searches every loaded object. This Unity only has the (Type, bool includeInactive) overload.
  template <typename T> T* GetComponentInChildren()
  {
    auto* type = T::Class::TypeObject();
    return type ? Call<"GetComponentInChildren", T*>(type, false) : nullptr;
  }
  template <typename T> T* AddComponent()
  {
    auto* type = T::Class::TypeObject();
    return type ? Call<"AddComponent", T*>(type) : nullptr;
  }
  template <typename T> il2cpp::Array<T*>* GetComponentsInChildren(bool include_inactive)
  {
    auto* type = T::Class::TypeObject();
    return type ? Call<"GetComponentsInChildren", il2cpp::Array<T*>*>(type, include_inactive) : nullptr;
  }

  // A new, active GameObject with only a Transform, at the scene root.
  static GameObject* Create(std::string_view name)
  { return il2cpp::New<GameObject>(il2cpp::NewString(name)); }
  static GameObject* Find(std::string_view path)
  { return Class::Call<"Find", GameObject*>(il2cpp::NewString(path)); }
};

struct Transform : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Transform">;

  int32_t childCount()
  { return Get<"childCount", int32_t>(); }
  Transform* parent()
  { return Get<"parent", Transform*>(); }
  GameObject* gameObject()
  { return Get<"gameObject", GameObject*>(); }
  Vector3 localScale()
  { return Get<"localScale", Vector3>(); }
  void SetLocalPosition(Vector3 value)
  { Set<"localPosition">(value); }
  void SetLocalScale(Vector3 value)
  { Set<"localScale">(value); }
  void SetLocalEulerAngles(Vector3 value)
  { Set<"localEulerAngles">(value); }

  Transform* GetChild(int32_t index)
  { return Call<"GetChild", Transform*>(index); }
  // The direct children in order, any of which can be null. childCount is read once, so a loop over them must not
  // add or remove children. The count is floored at zero because iota needs bound >= 0.
  auto Children()
  {
    return std::views::iota(0, std::max(childCount(), 0))
           | std::views::transform([this](int32_t i) { return GetChild(i); });
  }
  // A point from this transform's local space to world space, and back.
  Vector3 TransformPoint(Vector3 position)
  { return Call<"TransformPoint", Vector3(Vector3)>(position); }
  Vector3 InverseTransformPoint(Vector3 position)
  { return Call<"InverseTransformPoint", Vector3(Vector3)>(position); }
  void SetParent(Transform* parent, bool worldPositionStays)
  { Call<"SetParent">(parent, worldPositionStays); }
  bool IsChildOf(Transform* parent)
  { return Call<"IsChildOf", bool>(parent); }
  void SetAsFirstSibling()
  { Call<"SetAsFirstSibling">(); }
  int32_t GetSiblingIndex()
  { return Call<"GetSiblingIndex", int32_t>(); }
  void SetSiblingIndex(int32_t index)
  { Call<"SetSiblingIndex">(index); }
  // A descendant by slash-separated path below this one, e.g. "Hint/Background".
  Transform* Find(std::string_view path)
  { return Call<"Find", Transform*>(il2cpp::NewString(path)); }

  // This transform or the first descendant, depth first, whose GameObject is called `name`.
  Transform* FindNamed(std::string_view name)
  {
    if (auto* object = gameObject(); object && object->NameIs(name))
      return this;
    for (auto* child : Children())
      if (auto* found = child ? child->FindNamed(name) : nullptr)
        return found;
    return nullptr;
  }

  // The first T on this transform's GameObject or its ancestors, active or not. The walk is bounded so a cycle in
  // a half-destroyed hierarchy cannot hang the game; real UI hierarchies are far shallower.
  template <typename T> T* FindInParents(int32_t limit = 32)
  {
    auto* transform = this;
    for (int32_t depth = 0; transform && depth < limit; ++depth) {
      if (auto* object = transform->gameObject())
        if (auto* found = object->GetComponent<T>())
          return found;
      transform = transform->parent();
    }
    return nullptr;
  }
};

struct RectTransform : Transform {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "RectTransform">;

  Vector2 anchorMin()
  { return Get<"anchorMin", Vector2>(); }
  Vector2 anchorMax()
  { return Get<"anchorMax", Vector2>(); }
  Vector2 offsetMin()
  { return Get<"offsetMin", Vector2>(); }
  Vector2 offsetMax()
  { return Get<"offsetMax", Vector2>(); }
  // The rectangle in local space, from the pivot: its width and height are the size on screen before scaling.
  Rect rect()
  { return Get<"rect", Rect>(); }
  void SetAnchorMin(Vector2 value)
  { Set<"anchorMin">(value); }
  void SetAnchorMax(Vector2 value)
  { Set<"anchorMax">(value); }
  void SetPivot(Vector2 value)
  { Set<"pivot">(value); }
  void SetOffsetMin(Vector2 value)
  { Set<"offsetMin">(value); }
  void SetOffsetMax(Vector2 value)
  { Set<"offsetMax">(value); }
  Vector2 anchoredPosition()
  { return Get<"anchoredPosition", Vector2>(); }
  void SetAnchoredPosition(Vector2 value)
  { Set<"anchoredPosition">(value); }
  Vector2 pivot()
  { return Get<"pivot", Vector2>(); }
  Vector2 sizeDelta()
  { return Get<"sizeDelta", Vector2>(); }
  void SetSizeDelta(Vector2 value)
  { Set<"sizeDelta">(value); }

  void Place(Vector2 anchor_min, Vector2 anchor_max, Vector2 pivot, Vector2 size, Vector2 position)
  {
    Set<"anchorMin">(anchor_min);
    Set<"anchorMax">(anchor_max);
    Set<"pivot">(pivot);
    Set<"sizeDelta">(size);
    Set<"anchoredPosition">(position);
  }
};

// UnityEngine.Component, the base of every MonoBehaviour. Use As<Component>() on other bindings.
struct Component : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Component">;

  Transform* transform()
  { return Get<"transform", Transform*>(); }
  GameObject* gameObject()
  { return Get<"gameObject", GameObject*>(); }

  // The GameObject of this component's parent transform, or null at the root.
  GameObject* ParentObject()
  {
    auto* own    = transform();
    auto* parent = own ? own->parent() : nullptr;
    return parent ? parent->gameObject() : nullptr;
  }
};

// A copy of `original` (a component copies its whole GameObject) under `parent`. Uses the non-generic
// Instantiate(Object, Transform, bool): some clients expose the two-argument overload only as Instantiate<T>, which
// would need generic inflation.
template <typename T> T* Instantiate(T* original, Transform* parent, bool world_position_stays = false)
{
  return static_cast<T*>(UnityObject::Class::Call<"Instantiate", il2cpp::Object*(il2cpp::Object*, Transform*, bool)>(
      original, parent, world_position_stays));
}

// The base of every MonoBehaviour. Bindings for MonoBehaviours derive from it and name their own Class; one without
// a Class would bind to Behaviour's.
struct Behaviour : Component {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Behaviour">;

  bool enabled()
  { return Get<"enabled", bool>(); }
  void SetEnabled(bool value)
  { Set<"enabled">(value); }
  bool isActiveAndEnabled()
  { return ActiveAndEnabled(this); }
};

struct Camera : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Camera">;

  enum class ClearFlags : int32_t {
    Skybox     = 1,
    SolidColor = 2,
    Depth      = 3,
    Nothing    = 4,
  };

  void SetFarClipPlane(float value)
  { Set<"farClipPlane">(value); }
  void SetClearFlags(ClearFlags value)
  { Set<"clearFlags">(value); }
  void SetBackgroundColor(Color value)
  { Set<"backgroundColor">(value); }
  float farClipPlane()
  { return Get<"farClipPlane", float>(); }
  float nearClipPlane()
  { return Get<"nearClipPlane", float>(); }
  // The vertical angle of view, in degrees.
  float fieldOfView()
  { return Get<"fieldOfView", float>(); }
  bool orthographic()
  { return Get<"orthographic", bool>(); }
  // One bit for each layer the camera draws.
  int32_t cullingMask()
  { return Get<"cullingMask", int32_t>(); }
  // Every enabled camera.
  static il2cpp::Array<Camera*>* All()
  { return Class::Get<"allCameras", il2cpp::Array<Camera*>*>(); }
};

struct AnimationCurve : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "AnimationCurve">;

  float Evaluate(float value)
  { return Call<"Evaluate", float>(value); }
};

struct Shader : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Shader">;

  // A shader built into the game by name, or null.
  static Shader* Find(std::string_view name)
  { return Class::Call<"Find", Shader*>(il2cpp::NewString(name)); }
  std::string Name()
  { return il2cpp::ToUtf8(Get<"name", Il2CppString*>()); }
};

// HideFlags.DontUnloadUnusedAsset: Unity keeps the object when nothing in a scene refers to it.
constexpr int32_t kDontUnloadUnusedAsset = 32;

// A loaded texture or mesh.
struct Asset : il2cpp::Object {
  using Class = UnityObject::Class;

  std::string Name()
  { return il2cpp::ToUtf8(Get<"name", Il2CppString*>()); }
  int32_t HideFlags()
  { return Get<"hideFlags", int32_t>(); }
  void SetHideFlags(int32_t flags)
  { Set<"hideFlags">(flags); }
};

struct Mesh : Asset {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Mesh">;

  // A mesh from corners, at most 65535, and triangles of indices into them, clockwise from the front. The texture
  // coordinates start at the bottom left. All but the triangles are as long as `positions`.
  static Mesh* Create(std::span<const Vector3> positions, std::span<const Vector3> normals,
                      std::span<const Vector4> tangents, std::span<const Vector2> uv,
                      std::span<const int32_t> triangles)
  {
    using Vector2Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Vector2">;
    using Vector3Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Vector3">;
    using Vector4Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Vector4">;
    auto* mesh         = il2cpp::New<Mesh>();
    // A mesh without triangles draws nothing.
    if (!mesh || triangles.empty())
      return mesh;
    mesh->Set<"vertices">(Copy(Vector3Class::Raw(), positions));
    mesh->Set<"normals">(Copy(Vector3Class::Raw(), normals));
    mesh->Set<"tangents">(Copy(Vector4Class::Raw(), tangents));
    mesh->Set<"uv">(Copy(Vector2Class::Raw(), uv));
    // This also works out the bounds.
    mesh->Set<"triangles">(Copy(il2cpp::PrimitiveClass<int32_t>(), triangles));
    return mesh;
  }

  // For a mesh that changes all the time: arrays to fill and set again and again, one value for each corner.
  static il2cpp::Array<Vector3>* NewVertices(size_t count)
  {
    return il2cpp::Array<Vector3>::New(il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Vector3">::Raw(), count);
  }
  static il2cpp::Array<Color32>* NewColors(size_t count)
  {
    return il2cpp::Array<Color32>::New(il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Color32">::Raw(), count);
  }
  static il2cpp::Array<Vector2>* NewUv(size_t count)
  {
    return il2cpp::Array<Vector2>::New(il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Vector2">::Raw(), count);
  }
  void MarkDynamic()
  { Call<"MarkDynamic">(); }
  // Leaves the bounds alone, by which Unity decides whether the mesh is in view.
  void SetVertices(il2cpp::Array<Vector3>* values)
  { Set<"vertices">(values); }
  void SetColors(il2cpp::Array<Color32>* values)
  { Set<"colors32">(values); }
  void SetUv(il2cpp::Array<Vector2>* values)
  { Set<"uv">(values); }
  void SetBounds(Bounds value)
  { Set<"bounds">(value); }

private:
  template <typename T> static il2cpp::Array<T>* Copy(Il2CppClass* element, std::span<const T> values)
  {
    auto* array = il2cpp::Array<T>::New(element, values.size());
    std::ranges::copy(values, array->data());
    return array;
  }
};

struct MeshFilter : Component {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "MeshFilter">;

  Mesh* sharedMesh()
  { return Get<"sharedMesh", Mesh*>(); }
  void SetSharedMesh(Mesh* mesh)
  { Set<"sharedMesh">(mesh); }
};

struct Texture : Asset {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Texture">;
};

struct Texture2D : Texture {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Texture2D">;

  int32_t width()
  { return Get<"width", int32_t>(); }
  int32_t height()
  { return Get<"height", int32_t>(); }

  // A texture decoded from PNG or JPG bytes, or null. `mipmaps` keep it smooth when drawn far below its own size.
  static Texture2D* Decode(const uint8_t* data, size_t size, bool mipmaps = false)
  {
    using ImageConversion = il2cpp::Class<"UnityEngine.ImageConversionModule", "UnityEngine", "ImageConversion">;
    auto* bytes = data && size ? il2cpp::Array<uint8_t>::New(il2cpp::PrimitiveClass<uint8_t>(), size) : nullptr;
    if (!bytes)
      return nullptr;
    std::memcpy(bytes->data(), data, size);
    // Texture2D(width, height, TextureFormat.RGBA32, mipChain); LoadImage resizes it.
    auto* texture = il2cpp::New<Texture2D>(int32_t{2}, int32_t{2}, int32_t{4}, mipmaps);
    return texture && ImageConversion::Call<"LoadImage", bool>(texture, bytes, false) ? texture : nullptr;
  }

  // A texture from DXT1 data, or DXT5 with `alpha`: every mipmap, largest first, bottom row first. The colours are
  // sRGB. Its pixels live only on the GPU, so they cannot be read back.
  static Texture2D* FromDxt(int32_t width, int32_t height, bool alpha, const uint8_t* data, size_t size)
  {
    auto* bytes = data && size ? il2cpp::Array<uint8_t>::New(il2cpp::PrimitiveClass<uint8_t>(), size) : nullptr;
    if (!bytes)
      return nullptr;
    std::memcpy(bytes->data(), data, size);
    // Texture2D(width, height, TextureFormat, mipChain), then Apply(updateMipmaps, makeNoLongerReadable).
    auto* texture = il2cpp::New<Texture2D>(width, height, alpha ? int32_t{12} : int32_t{10}, true);
    if (!texture)
      return nullptr;
    texture->Call<"LoadRawTextureData", void(il2cpp::Array<uint8_t>*)>(bytes);
    texture->Call<"Apply", void(bool, bool)>(false, true);
    return texture;
  }
};

struct Material : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Material">;

  std::string Name()
  { return il2cpp::ToUtf8(Get<"name", Il2CppString*>()); }
  Shader* shader()
  { return Get<"shader", Shader*>(); }
  float GetFloat(Il2CppString* name)
  { return Call<"GetFloat", float>(name); }
  void SetFloat(Il2CppString* name, float value)
  { Call<"SetFloat">(name, value); }
  bool HasProperty(Il2CppString* name)
  { return Call<"HasProperty", bool>(name); }
  Texture* GetTexture(Il2CppString* name)
  { return Call<"GetTexture", Texture*>(name); }
  void SetTexture(Il2CppString* name, Texture* texture)
  { Call<"SetTexture", void(Il2CppString*, Texture*)>(name, texture); }
  Vector4 GetVector(Il2CppString* name)
  { return Call<"GetVector", Vector4(Il2CppString*)>(name); }
  // Also sets colours.
  void SetVector(Il2CppString* name, Vector4 value)
  { Call<"SetVector", void(Il2CppString*, Vector4)>(name, value); }
  bool IsKeywordEnabled(Il2CppString* keyword)
  { return Call<"IsKeywordEnabled", bool(Il2CppString*)>(keyword); }
  void SetKeyword(Il2CppString* keyword, bool on)
  {
    if (on)
      Call<"EnableKeyword", void(Il2CppString*)>(keyword);
    else
      Call<"DisableKeyword", void(Il2CppString*)>(keyword);
  }
  // Transparent things are drawn in this order, and those that share a number from far to near.
  void SetRenderQueue(int32_t value)
  { Set<"renderQueue">(value); }
  void CopyPropertiesFrom(Material* other)
  { Call<"CopyPropertiesFromMaterial", void(Material*)>(other); }
};

// The scene's lighting.
struct RenderSettings {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "RenderSettings">;

  // How strongly everything mirrors the sky, from 0 to 1.
  static float ReflectionIntensity()
  { return Class::Get<"reflectionIntensity", float>(); }
  static void SetReflectionIntensity(float value)
  { Class::Set<"reflectionIntensity">(value); }
};

struct Renderer : Component {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Renderer">;

  il2cpp::Array<Material*>* sharedMaterials()
  { return Get<"sharedMaterials", il2cpp::Array<Material*>*>(); }
  void SetSharedMaterial(Material* material)
  { Set<"sharedMaterial">(material); }
  // In world space.
  Bounds bounds()
  { return Get<"bounds", Bounds>(); }
  bool enabled()
  { return Get<"enabled", bool>(); }
  void SetEnabled(bool value)
  { Set<"enabled">(value); }
};

struct MeshRenderer : Renderer {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "MeshRenderer">;
};

struct Canvas : Behaviour {
  using Class = il2cpp::Class<"UnityEngine.UIModule", "UnityEngine", "Canvas">;

  enum class RenderMode : int32_t {
    ScreenSpaceOverlay = 0,
    ScreenSpaceCamera  = 1,
    WorldSpace         = 2,
  };

  RenderMode renderMode()
  { return Get<"renderMode", RenderMode>(); }
  Camera* worldCamera()
  { return Get<"worldCamera", Camera*>(); }
  // The top canvas of a nested hierarchy; itself when it is not nested.
  Canvas* rootCanvas()
  { return Get<"rootCanvas", Canvas*>(); }
  // Whether a nested canvas sorts by its own order instead of its parent's. Unity ignores this on an inactive canvas.
  void SetOverrideSorting(bool value)
  { Set<"overrideSorting">(value); }
  void SetSortingOrder(int32_t value)
  { Set<"sortingOrder">(value); }
  // One of the game's sorting layers, which count before the order.
  void SetSortingLayerName(std::string_view name)
  { Set<"sortingLayerName">(il2cpp::NewString(name)); }
  // AdditionalCanvasShaderChannels, the extra vertex data its graphics get. TextMeshPro needs its parent's.
  int32_t additionalShaderChannels()
  { return Get<"additionalShaderChannels", int32_t>(); }
  void SetAdditionalShaderChannels(int32_t value)
  { Set<"additionalShaderChannels">(value); }
};

// Fades its GameObject and everything under it; nested groups multiply.
struct CanvasGroup : Behaviour {
  using Class = il2cpp::Class<"UnityEngine.UIModule", "UnityEngine", "CanvasGroup">;

  float alpha()
  { return Get<"alpha", float>(); }
  void SetAlpha(float value)
  { Set<"alpha">(value); }
};

struct Screen {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Screen">;

  static int32_t width()
  { return Class::Get<"width", int32_t>(); }
  static int32_t height()
  { return Class::Get<"height", int32_t>(); }
};

// Only hooked.
using Cursor = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Cursor">;

// UnityEngine.Time through its internal calls, which skip the managed wrappers.
struct Time {
  // -1 when Unity lacks the call.
  static int32_t frameCount()
  {
    static const il2cpp::ICall<int32_t()> call{"UnityEngine.Time::get_frameCount()"};
    return call ? call() : -1;
  }
  static float deltaTime()
  {
    static const il2cpp::ICall<float()> call{"UnityEngine.Time::get_deltaTime()"};
    return call();
  }
};

struct Sprite : il2cpp::Object {
  using Class = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Sprite">;

  float pixelsPerUnit()
  { return Get<"pixelsPerUnit", float>(); }

  static Sprite* Create(Texture2D* texture, Rect rect, Vector2 pivot)
  { return Class::Call<"Create", Sprite*>(texture, rect, pivot); }
};
} // namespace unity
