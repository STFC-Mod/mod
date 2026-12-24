#pragma once

// The Artifact Gallery (Digit.Prime.ArtifactHall): artifacts, the gallery list's data and the gallery screen.

#include "ui.h"

#include <il2cpp/il2cpp.h>
#include <unity/core.h>

#include <cstdint>
#include <string>

struct ResearchProject : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "ResearchProject">;

  int64_t GetLocaId()
  { return Call<"GetLocaId", int64_t>(); }
};

// An artifact is a research project with a rarity and levels.
struct Artifact : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ArtifactHall", "Artifact">;

  ResearchProject* Project()
  { return Get<"Project", ResearchProject*>(); }
  bool IsMaxLevel()
  { return Get<"IsMaxLevel", bool>(); }

  // The artifact's name in the player's language, from its research project's name; empty when it has none.
  std::string Name()
  {
    auto*         project = Project();
    const int64_t loca_id = project ? project->GetLocaId() : 0;
    if (loca_id <= 0)
      return {};
    auto* context = il2cpp::New<LocaleTextContext>(
        il2cpp::NewString("research_project_name_" + std::to_string(loca_id)), il2cpp::NewString("research"));
    return context ? il2cpp::ToUtf8(Localizer::Localise(context)) : std::string();
  }
};

// Digit.Client.Sorting.SelectableListData<Artifact>, a struct held inline: the list as given, and the copy that the
// gallery sorts and shows. Both are IList<Artifact>, normally List<Artifact>.
struct ArtifactListData {
  il2cpp::List<Artifact*>* rawList;
  il2cpp::List<Artifact*>* sortedList;
  Il2CppObject*            readonlyList;
  int32_t                  currentIndex;
  int32_t                  lastMovementDirection;
  Il2CppObject*            comparer;
  unity::DateTime          expiryTime;
};

struct ArtifactHallInventoryContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ArtifactHall", "ArtifactHallInventoryContext">;

  ArtifactListData artifacts()
  { return Field<"_artifacts", ArtifactListData>(); }
  // ReadOnlyCollection<Artifact> over the sorted list, which the gallery's tiles show.
  il2cpp::Object* Artifacts()
  { return Get<"Artifacts", il2cpp::Object*>(); }

  void Sort()
  { Call<"Sort">(); }
};

// The gallery screen: the artifact tiles and the sort dropdown above them.
struct ArtifactHallInventoryViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ArtifactHall", "ArtifactHallInventoryViewController">;

  // m_context lives on the generic ViewController`1 base; field lookup walks the parents.
  ArtifactHallInventoryContext* Context()
  { return Field<"m_context", ArtifactHallInventoryContext*>(); }
  SelectableList* artifactsList()
  { return Field<"_artifactsList", SelectableList*>(); }
  // A SortWidgetReborn; only its place on screen is used.
  unity::Behaviour* sortWidget()
  { return Field<"_sortWidget", unity::Behaviour*>(); }
  // The "i" button left of the sort dropdown.
  GenericButtonWidget* infoButton()
  { return Field<"_infoButton", GenericButtonWidget*>(); }
};
