// [ui] new_cosmetics_first: the avatar, frame and player title tabs list the items that show the game's "new" marker
// first, each group in the game's own order. The lists are ordered once, when the screen opens, so an item stays in
// place when its marker clears while the screen is open.

#include "config.h"
#include "features/features.h"

#include "game/cosmetics.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>

#include <cstdint>
#include <vector>

namespace
{
// --- Ordering ---

bool CosmeticIsNew(NewFlagsManager* flags, UserCosmeticContext* item)
{
  bool is_new = false;
  return item && flags->IsKnown(NewFlagType::InventoryItemCosmetics, item->NewFlagID(), is_new) && is_new;
}

// Moves the new items of `list` to its front, keeping the order within both groups. The items are read from a managed
// copy, which keeps each one referenced while the list is rewritten. True when an item moved.
bool MoveNewCosmeticsFirst(il2cpp::List<UserCosmeticContext*>* list, NewFlagsManager* flags)
{
  const int32_t count = list ? list->Count() : 0;
  auto*         items = count > 0 ? list->GetRange(0, count) : nullptr;
  if (!items)
    return false;
  std::vector<UserCosmeticContext*> fresh;
  std::vector<UserCosmeticContext*> rest;
  bool                              moved = false;
  for (auto* item : il2cpp::Items(items)) {
    if (CosmeticIsNew(flags, item)) {
      moved = moved || !rest.empty();
      fresh.push_back(item);
    } else {
      rest.push_back(item);
    }
  }
  if (!moved)
    return false;
  int32_t index = 0;
  for (auto* item : fresh)
    list->Set(index++, item);
  for (auto* item : rest)
    list->Set(index++, item);
  return true;
}

// --- Hooks ---

// The section director fills the context each time the screen opens, before the screen binds it.
void PlayerAvatarsSelectionContext_Populate_Hook(auto original, PlayerAvatarsSelectionContext* _this, void* avatars,
                                                 void* frames, void* player_titles, void* default_frame,
                                                 void* default_player_title, void* user_profile)
{
  original(_this, avatars, frames, player_titles, default_frame, default_player_title, user_profile);
  if (!Config::Get().ui.new_cosmetics_first)
    return;
  auto* flags = NewFlagsManager::Existing();
  if (!flags)
    return;
  bool moved = false;
  for (auto* list : il2cpp::Items(_this->Selection()))
    moved = MoveNewCosmeticsFirst(list, flags) || moved;
  // The equipped item is found by position, so its position is read again from the new order.
  if (moved)
    _this->UpdateIndices();
}

bool InstallNewCosmeticsFirst()
{
  il2cpp::HookSet hooks("NewCosmeticsFirst");
  IL2CPP_STAGE(hooks, PlayerAvatarsSelectionContext::Class::Method("Populate", 6),
               PlayerAvatarsSelectionContext_Populate_Hook);
  return hooks.Commit();
}
} // namespace

const Feature kNewCosmeticsFirst{"NewCosmeticsFirst", &Config::Patches::cosmeticsorthooks, InstallNewCosmeticsFirst};
