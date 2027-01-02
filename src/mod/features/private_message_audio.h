#pragma once

// Realtime chat queues owned IDs and an optional weak reference. No message text is stored in the inbox.

#include "config.h"
#include "translations.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

namespace private_message_audio
{
struct Message {
  std::string id, sender, receiving_account;
  bool        muted = false;
};

struct Preview {
  bool sender = false;
  bool text   = false;
};

inline Preview VisibleFields(const Config::Ui& ui, bool forced_streamer)
{
  if (!ui.notify_private_message
      || ((ui.streamer_mode || forced_streamer) && !ui.streamer_allow_private_message_previews))
    return {};
  return {!ui.private_message_hide_sender, !ui.private_message_hide_message};
}

// Published on each settings change. A receive callback between frames must never read Config or last frame's choices.
inline std::atomic<Preview> current_preview{};

inline std::string PlainText(std::string_view value)
{
  // Chat can contain literal comparisons and names in angle brackets. Strip only recognized markup.
  constexpr std::string_view tags[]{"b", "i", "u", "s", "color", "size", "link", "sprite", "font", "mark", "style"};
  std::string                result;
  while (!value.empty()) {
    unsigned char c = value.front();
    value.remove_prefix(1);
    if (c == '<') {
      const auto end = value.find_first_of("<>");
      if (end != value.npos && value[end] == '>') {
        auto tag = value.substr(0, end);
        if (tag.starts_with('/'))
          tag.remove_prefix(1);
        const auto name  = tag.substr(0, tag.find_first_of(" =/"));
        const bool color = name.starts_with('#') && name.size() > 1
                           && name.find_first_not_of("0123456789abcdefABCDEF", 1) == name.npos;
        if (name == "br" || color || std::ranges::contains(tags, name)) {
          value.remove_prefix(end + 1);
          if (name != "br")
            continue;
          c = ' ';
        }
      }
    }
    if (c <= 32 || c == 127) {
      if (!result.empty() && result.back() != ' ')
        result += ' ';
    } else {
      result += static_cast<char>(c);
    }
  }
  if (result.ends_with(' '))
    result.pop_back();
  return result;
}

// Resolve only the fields permitted both when the message arrived and when it is delivered.
template <class ReadName, class ReadText, class Emit>
void Notify(const Message& message, Preview received, Preview current, ReadName name, ReadText text, Emit emit)
{
  std::string title(Translate("Private message"));
  if (received.sender && current.sender) {
    const auto sender = PlainText(name());
    if (!sender.empty() && sender != message.sender && sender != message.receiving_account)
      title = Translate("Private message from {{sender}}", {{"sender", sender}});
  }
  auto body = received.text && current.text ? PlainText(text()) : std::string{};
  if (body.empty())
    body = Translate("You received a new private message.");
  emit(title, body);
}

template <class Entry = Message> class Inbox
{
public:
  struct Ticket {
    uint64_t epoch;
    Preview  preview;
  };
  Ticket Capture()
  {
    std::lock_guard lock(mutex_);
    return {epoch_, active_ ? current_preview.load() : Preview{}};
  }
  void Push(uint64_t epoch, Entry message)
  {
    std::lock_guard lock(mutex_);
    if (epoch != epoch_)
      return;
    // Bound the mod's handoff if frame delivery stalls. This does not alter the game's receive path.
    if (pending_.size() == 256)
      pending_.pop_front();
    pending_.push_back(std::move(message));
  }
  std::deque<Entry> Take()
  {
    std::lock_guard lock(mutex_);
    active_ = true;
    std::deque<Entry> messages;
    messages.swap(pending_);
    return messages;
  }
  // Between session teardown and the first resumed frame, capture no preview details.
  void Reset()
  {
    std::lock_guard lock(mutex_);
    ++epoch_;
    active_ = false;
    pending_.clear();
  }

private:
  std::mutex        mutex_;
  uint64_t          epoch_  = 0;
  bool              active_ = true;
  std::deque<Entry> pending_;
};

// Game-thread-only. Keep recent IDs across in-process reloads so reconnect repeats stay silent; a different
// account replaces the cache. Remember muted/disabled deliveries too, independently of audio coalescing.
class Gate
{
public:
  bool Observe(const Message& message, std::string_view local_user, bool enabled)
  {
    if (local_user.empty() || message.receiving_account != local_user || message.id.empty() || message.sender.empty())
      return false;
    if (local_user != local_user_) {
      local_user_ = local_user;
      recent_.clear();
    }
    if (std::ranges::find(recent_, message.id) != recent_.end())
      return false;
    if (recent_.size() == 256)
      recent_.pop_front();
    recent_.push_back(message.id);
    return enabled && !message.muted && message.sender != local_user;
  }

private:
  std::string             local_user_;
  std::deque<std::string> recent_;
};
} // namespace private_message_audio
