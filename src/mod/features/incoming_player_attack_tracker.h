#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

// One cue per attack across both toast queues. Without a notification UUID, only collapse near-simultaneous
// deliveries for the same attacker and ship. Keep no managed objects.
class IncomingPlayerAttackTracker
{
public:
  using Clock = std::chrono::steady_clock;

  bool Accept(const std::string& local, const std::string& target, const std::string& attacker, int64_t fleet,
              const std::string& uuid, Clock::time_point now)
  {
    if (local.empty() || target != local || attacker.empty() || attacker == local || fleet <= 0)
      return false;
    std::erase_if(seen_, [now](const Entry& entry) { return entry.expires <= now; });
    const auto& id = uuid.empty() ? attacker : uuid;
    for (const auto& entry : seen_)
      if (entry.account == local && entry.fleet == fleet && entry.fallback == uuid.empty() && entry.id == id)
        return false;
    if (seen_.size() >= 128)
      seen_.erase(std::ranges::min_element(seen_, {}, &Entry::expires));
    seen_.push_back({local, fleet, uuid.empty(), id, now + std::chrono::seconds(uuid.empty() ? 2 : 60)});
    return true;
  }

private:
  struct Entry {
    std::string       account;
    int64_t           fleet;
    bool              fallback;
    std::string       id;
    Clock::time_point expires;
  };

  std::vector<Entry> seen_;
};
