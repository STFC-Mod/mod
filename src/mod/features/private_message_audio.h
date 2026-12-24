#pragma once

// Realtime chat hands off owned metadata only. No message body or managed object survives the receive callback.

#include <algorithm>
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

class Inbox
{
public:
  uint64_t Epoch()
  {
    std::lock_guard lock(mutex_);
    return epoch_;
  }
  void Push(uint64_t epoch, Message message)
  {
    std::lock_guard lock(mutex_);
    if (epoch != epoch_)
      return;
    // Bound the mod's handoff if frame delivery stalls. This does not alter the game's receive path.
    if (pending_.size() == 256)
      pending_.pop_front();
    pending_.push_back(std::move(message));
  }
  std::deque<Message> Take()
  {
    std::lock_guard     lock(mutex_);
    std::deque<Message> messages;
    messages.swap(pending_);
    return messages;
  }
  void Reset()
  {
    std::lock_guard lock(mutex_);
    ++epoch_;
    pending_.clear();
  }

private:
  std::mutex          mutex_;
  uint64_t            epoch_ = 0;
  std::deque<Message> pending_;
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
