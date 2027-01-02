#pragma once

// System and galaxy navigation: camera zoom and pan, LOD, sections, bookmarks, course prompts.

#include "app.h"
#include "fleet.h"
#include "ui.h"

#include <il2cpp/il2cpp.h>

#include <cstdint>
#include <string>

enum class ZoomLevels : int32_t {
  None   = 0,
  Near   = 1,
  Middle = 2,
  Far    = 3,
};

struct NavigationLOD : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationLOD">;

  // Writes the backing field directly; the managed setter is private.
  void SetTargetLevel(ZoomLevels level)
  { SetField<"<TargetLevel>k__BackingField">(level); }
  void UpdateLOD(ZoomLevels level)
  { Call<"UpdateLOD">(level); }
};

enum class NodeDepth : int32_t;

struct NavigationPan : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationPan">;

  NodeDepth nodeDepth()
  { return Field<"_nodeDepth", NodeDepth>(); }

  unity::Vector2 lastDelta()
  { return Field<"_lastDelta", unity::Vector2>(); }
  void SetLastDelta(unity::Vector2 value)
  { SetField<"_lastDelta">(value); }
  bool panningStarted()
  { return Field<"_panningStarted", bool>(); }
  float deltaScaler()
  { return Field<"_deltaScaler", float>(); }
  void SetDeltaScaler(float value)
  { SetField<"_deltaScaler">(value); }
  float keyboardDeltaScaler()
  { return Field<"_keyboardDeltaScaler", float>(); }
  void SetKeyboardDeltaScaler(float value)
  { SetField<"_keyboardDeltaScaler">(value); }
  // Managed POI; only checked for null or cleared.
  void* trackingPOI()
  { return Field<"_trackingPOI", void*>(); }
  void SetTrackingPOI(void* value)
  { SetField<"_trackingPOI">(value); }

  float farMagRadiusRatioSystemNormal()
  { return Field<"_farMagRadiusRatioSystemNormal", float>(); }
  void SetFarMagRadiusRatioSystemExtended(float value)
  { SetField<"_farMagRadiusRatioSystemExtended">(value); }

  void MoveCamera(unity::Vector2 delta, bool isMomentum = false)
  { Call<"MoveCamera">(delta, isMomentum); }

  static bool BlockPan()
  { return Class::Field<"BlockPan", bool>(); }
};

enum class NodeDepth : int32_t {
  Galaxy       = 1,
  SolarSystem  = 2,
  PlanetSystem = 4,
  Starbase     = 8,
};

struct MathUtils {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.Client.Core", "MathUtils">;

  // The world point under the screen position `mouse`, as seen by `camera`.
  static unity::Vector3 GetMouseWorldPos(unity::Camera* camera, unity::Vector3 mouse)
  { return Class::Call<"GetMouseWorldPos", unity::Vector3>(camera, mouse); }
};

struct NavigationZoom : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationZoom">;

  float Distance()
  { return Get<"Distance", float>(); }
  void SetDistance(float value)
  { Set<"Distance">(value); }
  bool TrySetDistance(float value)
  { return TrySet<"Distance">(value); }
  float NormalizedZoom()
  { return Get<"NormalizedZoom", float>(); }

  NodeDepth depth()
  { return Field<"_depth", NodeDepth>(); }
  ZoomLevels zoomLevel()
  { return Field<"_zoomLevel", ZoomLevels>(); }
  unity::Camera* sceneCamera()
  { return Field<"_sceneCamera", unity::Camera*>(); }

  void SetZoomtotal(float value)
  { SetField<"_zoomtotal">(value); }
  float minimum()
  { return Field<"_minimum", float>(); }
  float maximum()
  { return Field<"_maximum", float>(); }
  void SetMaximum(float value)
  { SetField<"_maximum">(value); }
  void SetZoomDelta(float value)
  { SetField<"_zoomDelta">(value); }
  float viewRadius()
  { return Field<"_viewRadius", float>(); }
  void SetLastZoomDelta(float value)
  { SetField<"_lastZoomDelta">(value); }
  void SetZoomLocation(unity::Vector2 value)
  { SetField<"_zoomLocation">(value); }
  void SetWorldPoint(unity::Vector3 value)
  { SetField<"_worldPoint">(value); }
  void SetFarRatioSystemNormal(float value)
  { SetField<"_farRatioSystemNormal">(value); }
  void SetFarRatioSystemExtended(float value)
  { SetField<"_farRatioSystemExtended">(value); }

  void ZoomCameraAtWorldPoint()
  { Call<"ZoomCameraAtWorldPoint">(); }
};

struct NavigationFleetWidget : Widget<FleetDeployedData> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationFleetWidget">;

  NavigationLOD* lod()
  { return Field<"_lod", NavigationLOD*>(); }
  TextLocalizer* fleetLevel()
  { return Field<"_fleetLevel", TextLocalizer*>(); }
};

struct POI : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "POI">;

  int64_t ID()
  { return Get<"ID", int64_t>(); }
  auto TryID()
  { return TryCall<"get_ID", int64_t>(); }
  NodeAddress* Address()
  { return Get<"Address", NodeAddress*>(); }
};

struct NavigationViewData : il2cpp::Object {
  // Resolve on the runtime class; this type has moved between client builds.
  NodeAddress* ViewingAddress()
  { return Get<"ViewingAddress", NodeAddress*>(); }
};

struct NavigationCamera : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationCamera">;

  NavigationZoom* NavZoomCamera()
  { return Get<"NavZoomCamera", NavigationZoom*>(); }
};

struct SolarSystemView;
struct NavigationManager : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationManager">;

  SolarSystemView* SolarSystem()
  { return Get<"SolarSystem", SolarSystemView*>(); }
  ::NavigationCamera* NavigationCamera()
  { return Get<"NavigationCamera", ::NavigationCamera*>(); }

  void HideInteraction()
  { Call<"HideInteraction">(); }
  NavigationViewData* ViewData()
  { return Get<"ViewData", NavigationViewData*>(); }
  bool CanSelectPoi(int64_t id)
  { return Call<"CanSelectPoi", bool(int64_t)>(id); }
  bool SelectPoi(int64_t id)
  { return Call<"SelectPoi", bool(int64_t)>(id); }
};

// The player's own station. A plain MonoBehaviour with its own static Instance, not a MonoSingleton.
struct StarbaseManager : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Starbase", "StarbaseManager">;

  static StarbaseManager* Instance()
  { return Class::Get<"Instance", StarbaseManager*>(); }
  // An empty address until the station's data has loaded. GetStarbaseCoordinates throws until then.
  NodeAddress* GetStarbaseAddress()
  { return Call<"GetStarbaseAddress", NodeAddress*>(); }
  unity::Vector3 GetStarbaseCoordinates()
  { return Call<"GetStarbaseCoordinates", unity::Vector3>(); }
};

// A plain MonoBehaviour with its own static Instance, not a MonoSingleton.
struct NavigationSectionManager : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationSectionManager">;

  // Named after the property, so the type needs `::` here.
  ::NavigationManager* NavigationManager()
  { return Get<"NavigationManager", ::NavigationManager*>(); }

  static NavigationSectionManager* Instance()
  { return Class::Get<"Instance", NavigationSectionManager*>(); }
  static void ChangeNavigationSection(SectionID sectionId, int64_t systemId = -1)
  { Class::Call<"ChangeNavigationSection">(sectionId, systemId); }

  // Shows the player's station in its system, from any view, as the game's own home button does when the galaxy on
  // screen is not the player's. Already there, it moves the camera to the station. False before the station has loaded.
  static bool ViewHome()
  {
    auto* starbase = StarbaseManager::Instance();
    auto* address  = unity::Alive(starbase) ? starbase->GetStarbaseAddress() : nullptr;
    if (!address || address->System() == 0)
      return false;
    const auto system = il2cpp::GcHandle::Strong(address->FilterByDepth(NodeDepth::SolarSystem));
    if (!system)
      return false;
    const il2cpp::Nullable<unity::Vector3> position{true, starbase->GetStarbaseCoordinates()};
    const il2cpp::Nullable<ZoomLevels>     zoom{};
    // The flags: zoom by ratio, and show the system's info panel.
    Class::Call<"ChangeNavigationSection">(system.Get<NodeAddress>(), position, false, false, zoom);
    return true;
  }

  // Closes whatever interaction menu is open in space before the mod acts on a fleet.
  static void HideInteraction()
  {
    auto* section = Instance();
    if (auto* navigation = section ? section->NavigationManager() : nullptr)
      navigation->HideInteraction();
  }
};

struct NavigationInteractionUIContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationInteractionUIContext">;

  POI* Poi()
  { return Field<"Poi", POI*>(); }
  std::string UserId()
  { return il2cpp::ToUtf8(Field<"UserId", Il2CppString*>()); }
  // Seconds the selected ship would take, as the card's button shows them.
  float TimeToPosition()
  { return Field<"TimeToPosition", float>(); }
};

struct SetCourseWidget : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "SetCourseWidget">;

  VisibilityController* visibilityController()
  { return Field<"_visibilityController", VisibilityController*>(); }
  SemaphoreButtonListener* joinWaveDefenseButton()
  { return Field<"_joinWaveDefenseButton", SemaphoreButtonListener*>(); }
};

struct MissionLocationWidget : Widget<NavigationInteractionUIContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "MissionLocationWidget">;

  bool IsShown()
  { return Field<"_isVisible", bool>() && isActiveAndEnabled(); }
  SemaphoreButtonListener* SetCourseButton()
  { return Get<"SetCourseButton", SemaphoreButtonListener*>(); }
};

struct ObjectViewerBaseWidget;
struct ParentObjectViewerLoadAndShow : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ObjectViewer", "ParentObjectViewerLoadAndShow">;

  ObjectViewerBaseWidget* activeViewer()
  { return Field<"_activeViewer", ObjectViewerBaseWidget*>(); }
  POI* activePOI()
  { return Field<"_activePOI", POI*>(); }
};

struct NavigationInteractionUIViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationInteractionUIViewController">;

  NavigationInteractionUIContext* CanvasContext()
  { return Get<"CanvasContext", NavigationInteractionUIContext*>(); }
  MissionLocationWidget* missionLocationWidget()
  { return Field<"_missionLocationWidget", MissionLocationWidget*>(); }
  ParentObjectViewerLoadAndShow* objectViewerLoadAndShow()
  { return Field<"_objectViewerLoadAndShow", ParentObjectViewerLoadAndShow*>(); }

  bool IsSetCourseVisible()
  {
    auto* widget     = Field<"_setCourseWidget", SetCourseWidget*>();
    auto* visibility = widget ? widget->visibilityController() : nullptr;
    return visibility && visibility->IsShown() && widget->isActiveAndEnabled();
  }
  void OnSetCourseButtonClick()
  { Call<"OnSetCourseButtonClick">(); }

  // Presses the set-course widget's wave defense join button when it is listening. Button.Press keeps Unity's
  // active and interactable checks and the game's own join callback.
  bool TryPressJoinWaveDefense()
  {
    auto* widget   = IsSetCourseVisible() ? Field<"_setCourseWidget", SetCourseWidget*>() : nullptr;
    auto* listener = widget ? widget->joinWaveDefenseButton() : nullptr;
    if (!listener || !listener->isActiveAndEnabled())
      return false;
    listener->Press();
    return true;
  }
};

// One of the flat pictures a system's background is layered from.
struct FlatRenderable : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.Rendering", "FlatRenderable">;

  unity::MeshRenderer* meshRenderer()
  { return Field<"MeshRenderer", unity::MeshRenderer*>(); }
};

// Shows a system's stars, background, midground and foreground with a fixed pool of pictures, turning on the
// GameObjects of as many as the system needs.
struct FlatRenderableLoader : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.Rendering", "FlatRenderableLoader">;

  il2cpp::Array<FlatRenderable*>* pool()
  { return Field<"_pool", il2cpp::Array<FlatRenderable*>*>(); }
};

// The older kind of system background, a generated nebula and star field.
struct Backdrop : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Universe", "Backdrop">;
};

// The objects of one system.
struct PopulatedSystemData : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "PopulatedSystemData">;

  // Null in a system with the layered background.
  ::Backdrop* Backdrop()
  { return Get<"Backdrop", ::Backdrop*>(); }
};

struct PlanetViewUtils : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "PlanetViewUtils">;

  // The planet's 2D sprite, a Component. Calling this also runs any detour on get_FlatRenderable.
  unity::Component* FlatRenderable()
  { return static_cast<unity::Component*>(Get<"FlatRenderable", Il2CppObject*>()); }
  // The system on screen.
  PopulatedSystemData* populatedSystem()
  { return Field<"_popData", PopulatedSystemData*>(); }
};

// The system view. The game turns its GameObject off in the galaxy view.
struct SolarSystemView : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "SolarSystemView">;

  ::PlanetViewUtils* PlanetViewUtil()
  { return Get<"PlanetViewUtil", ::PlanetViewUtils*>(); }
};

struct CoordinateSearchContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Bookmarks", "CoordinateSearchContext">;

  void SetDefaultXCoordinate(Il2CppString* value)
  { Set<"DefaultXCoordinate">(value); }
  void SetDefaultYCoordinate(Il2CppString* value)
  { Set<"DefaultYCoordinate">(value); }
  void SetDefaultSystemInput(Il2CppString* value)
  { Set<"DefaultSystemInput">(value); }
};

struct BookmarksManager : MonoSingleton<BookmarksManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Bookmarks", "BookmarksManager">;

  void ViewBookmarks()
  { Call<"ViewBookmarks">(); }

  void ViewCoordinateSearch()
  {
    auto* context = il2cpp::New<CoordinateSearchContext>();
    // The binding already reported the missing class or constructor; plain bookmarks are the next best view.
    if (!context) {
      ViewBookmarks();
      return;
    }

    auto* zero = il2cpp::NewString("0");
    context->SetDefaultXCoordinate(zero);
    context->SetDefaultYCoordinate(zero);
    context->SetDefaultSystemInput(il2cpp::NewString(""));
    Hub::GotoSection(SectionID::Bookmarks_Search_Coordinates, context);
  }
};

// A bookmark shared in chat. Its text is the markup the game builds from the shared location, with the location's name.
struct BookmarkMessage : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Bookmarks", "BookmarkMessage">;

  Il2CppString* Name()
  { return Get<"Name", Il2CppString*>(); }
  Il2CppString* BeautifiedText()
  { return Get<"BeautifiedText", Il2CppString*>(); }
  void SetBeautifiedText(Il2CppString* value)
  { Set<"BeautifiedText">(value); }
};

// BeautifyBookmarkMessage(message, raw text) builds a chat bookmark's text.
struct BookmarkUtils {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Bookmarks", "BookmarkUtils">;
};

struct ResourcesUtilities {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "", "ResourcesUtilities">;

  // `cost` is a List<ResourceCostData>.
  static bool CanAfford(il2cpp::Object* cost)
  { return cost && Class::Call<"CanAfford", bool>(cost); }
};

struct CoursePromptPopupDataContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "CoursePromptPopupDataContext">;

  bool HasInstantWarp()
  { return Field<"HasInstantWarp", bool>(); }
  // Too far for a regular warp.
  bool IsOutOfWarpRange()
  { return Field<"IsOutOfWarpRange", bool>(); }
  il2cpp::Object* InstantWarpCost()
  { return Field<"InstantWarpCost", il2cpp::Object*>(); }
  // A public field, named after it, so the type needs `::` here.
  ::CourseData* CourseData()
  { return Field<"CourseData", ::CourseData*>(); }
};

struct CoursePromptPopupWidget : Widget<CoursePromptPopupDataContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "CoursePromptPopupWidget">;

  // The jump button, which is not interactable in an arena.
  GenericButtonContext* instantWarpButtonContext()
  { return Field<"_instantWarpButtonContext", GenericButtonContext*>(); }
  void InitiateRegularWarp()
  { Call<"InitiateRegularWarp">(); }
  void OnInstantWarpButtonClick()
  { Call<"OnInstantWarpButtonClick">(); }
};

struct CoursePromptPopupViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ObjectViewer", "CoursePromptPopupViewController">;

  CoursePromptPopupWidget* coursePromptPopupWidget()
  { return Field<"_coursePromptPopupWidget", CoursePromptPopupWidget*>(); }
};

// TouchKit's touch; a held touch reports Stationary, which the pan ignores.
struct TKTouch : il2cpp::Object {
  using Class = il2cpp::Class<"TouchKit", "", "TKTouch">;

  unity::TouchPhase phase()
  { return Field<"phase", unity::TouchPhase>(); }
  void SetPhase(unity::TouchPhase phase)
  { SetField<"phase">(phase); }
};
