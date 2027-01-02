#pragma once

// The chat manager, the full-screen and side chat views, and the chat message rows.

#include "ui.h"

#include <il2cpp/il2cpp.h>

#include <cstdint>

enum class ChatChannelCategory : int32_t {
  None            = -1,
  Newbie          = 0,
  Global          = 1,
  Alliance        = 2,
  Private         = 3,
  Private_Message = 4,
  Block           = 5,
  Regional        = 6,
};

enum class ChatViewMode : int32_t {
  Fullscreen = 0,
  Side       = 1,
};

struct ChatManager : MonoSingleton<ChatManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Chat", "ChatManager">;

  bool isContextInitialised()
  { return Field<"_isContextInitialised", bool>(); }
  bool IsSideChatAllowed()
  { return Get<"IsSideChatAllowed", bool>(); }
  bool IsSideChatOpen()
  { return Get<"IsSideChatOpen", bool>(); }
  ChatViewMode ViewMode()
  { return Get<"ViewMode", ChatViewMode>(); }
  void SetViewMode(ChatViewMode value)
  { Set<"ViewMode">(value); }

  bool CanSeeNewbieChat()
  { return Call<"CanSeeNewbieChat", bool>(); }
  bool CanSeeRegionalChat()
  { return Call<"CanSeeRegionalChat", bool>(); }
  void OpenChannel(ChatChannelCategory category = ChatChannelCategory::Alliance)
  { Call<"OpenChannel">(category, il2cpp::NewString("")); }

  void OpenChannel(ChatChannelCategory category, ChatViewMode viewMode)
  {
    SetViewMode(viewMode);
    OpenChannel(category);
  }
};

struct SwipeScroller : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "SwipeScroller">;

  int32_t currentContentIndex()
  { return Field<"_currentContentIndex", int32_t>(); }
  void FocusOnInstantly(int32_t index)
  { Call<"FocusOnInstantly">(index); }
};

struct ChatPreviewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Chat", "ChatPreviewController">;

  SwipeScroller* swipeScroller()
  { return Field<"_swipeScroller", SwipeScroller*>(); }
  void SetFocusedPanel(ChatChannelCategory value)
  { SetField<"_focusedPanel">(value); }
  // Set by the game after its visibility refresh for a section change.
  bool isSectionChangedCompleted()
  { return Field<"_isSectionChangedCompleted", bool>(); }
};

struct ChatMessageListLocalViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Chat", "ChatMessageListLocalViewController">;

  unity::TMP_InputField* inputField()
  { return Field<"_inputField", unity::TMP_InputField*>(); }
};

struct ChatMessage : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "Message">;

  il2cpp::CallResult<Il2CppString*> TrySenderId()
  { return TryCall<"get_SenderId", Il2CppString*>(); }
  il2cpp::CallResult<Il2CppString*> TryMessageId()
  { return TryCall<"get_MessageId", Il2CppString*>(); }
  il2cpp::CallResult<Il2CppString*> TrySenderName()
  { return TryCall<"get_SenderName", Il2CppString*>(); }
  il2cpp::CallResult<Il2CppString*> TryText()
  { return TryCall<"get_Text", Il2CppString*>(); }
  il2cpp::CallResult<bool> TryIsPrivate()
  { return TryCall<"get_IsPrivate", bool()>(); }
  il2cpp::CallResult<bool> TryIsMuted()
  { return TryCall<"get_IsMuted", bool()>(); }
};

struct ChatService : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Services", "ChatService">;

  Il2CppString* CachedLocalUserId()
  { return Field<"_cacheLocalUserID", Il2CppString*>(); }
};

struct FullScreenChatViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Chat", "FullScreenChatViewController">;

  ChatMessageListLocalViewController* messageList()
  { return Field<"_messageList", ChatMessageListLocalViewController*>(); }
  TabBarViewController* categoriesTabBarViewController()
  { return Field<"_categoriesTabBarViewController", TabBarViewController*>(); }
};

struct PlayerTitleWidget : unity::Component {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.PlayerAvatars", "PlayerTitleWidget">;

  unity::GameObject* container()
  { return Field<"_container", unity::GameObject*>(); }
};

// A player's name, avatar and title, on chat rows and other screens.
struct UserProfileWidget : unity::Component {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.PlayerProfile", "UserProfileWidget">;

  PlayerTitleWidget* playerTitleWidget()
  { return Field<"_playerTitleWidget", PlayerTitleWidget*>(); }
};

struct ChatMessageWidget : unity::Component {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Chat", "ChatMessageWidget">;

  void SetWidgetData()
  { Call<"SetWidgetData">(); }
};
