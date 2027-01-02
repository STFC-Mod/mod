#pragma once

#if __APPLE__
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string_view>

// The game thread retires the previous selection before replacing it. A pending macOS callback
// must finish submitting first or observe a stale generation under the same lock.
namespace mac_banners
{
inline std::mutex            submission;
inline std::atomic<uint64_t> generation{0};
inline std::atomic<uint64_t> private_messages{0};

inline void Invalidate()
{
  std::lock_guard lock(submission);
  generation.fetch_add(1, std::memory_order_relaxed);
}

inline void InvalidatePrivateMessages()
{
  std::lock_guard lock(submission);
  private_messages.fetch_add(1, std::memory_order_relaxed);
}
} // namespace mac_banners

void InitializeMacDesktopNotifications();
void EmitMacDesktopNotification(std::string_view title, std::string_view body,
                                const std::atomic<uint64_t>& selection = mac_banners::generation);
#endif
