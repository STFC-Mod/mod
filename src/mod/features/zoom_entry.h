#pragma once

#include <cstdint>

namespace ZoomEntry
{
// Per-controller entry detection, including a controller first observed inside a system or reused after hiding.
struct Gate {
  bool     in_system = false;
  bool     pending   = false;
  uint64_t revision  = 0;

  void Observe(bool system, bool view_visible = true)
  {
    system = system && view_visible;
    if (system != in_system) {
      in_system = system;
      // Keep an explicit setup request when its entering System first becomes visible.
      if (!system || !pending)
        Request(system);
    }
  }

  void Request(bool apply = true)
  {
    pending = apply;
    ++revision;
  }

  bool Consume(bool ready)
  {
    if (!in_system || !pending || !ready)
      return false;
    pending = false;
    return true;
  }
};
} // namespace ZoomEntry
