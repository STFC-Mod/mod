// [ui] new_cosmetics_first: the avatar, frame and player title tabs list the items that show the game's "new" marker
// first, each group in the game's own order. The lists are ordered once, when the screen opens, so an item stays in
// place when its marker clears while the screen is open.

#include "config.h"
#include "features/features.h"

#include "game/cosmetics.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>

#include <cstdint>

namespace
{
// --- Ordering ---

bool CosmeticIsNew(NewFlagsManager* flags, UserCosmeticContext* item)
{
  bool is_new = false;
  return item && flags->IsKnown(NewFlagType::InventoryItemCosmetics, item->NewFlagID(), is_new) && is_new;
}

// Moves the new items of `list` to its front, keeping the order within both groups. Each item is shifted through the
// list itself, so every item stays referenced by the list while it moves. True when an item moved.
bool MoveNewCosmeticsFirst(il2cpp::List<UserCosmeticContext*>* list, NewFlagsManager* flags)
{
  if (!list)
    return false;
  const int32_t count = list->Count();
  int32_t       front = 0;
  bool          moved = false;
  for (int32_t i = 0; i < count; ++i) {
    auto* item = (*list)[i];
    if (!CosmeticIsNew(flags, item))
      continue;
    for (int32_t j = i; j > front; --j)
      list->Set(j, (*list)[j - 1]);
    if (i != front) {
      list->Set(front, item);
      moved = true;
    }
    ++front;
  }
  return moved;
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
  auto* flags = NewFlagsManager::Instance();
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
