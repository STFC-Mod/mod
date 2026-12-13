#pragma once

// What one press of the repair shortcut does. Free of game types so tests can drive it.

#include <cstdint>

enum class RepairStage : uint8_t {
  kNone,
  kStart,
  kAskHelp,
  kOpenSpeedups,
  kSpendSpeedups,
  kFinish,
};

struct RepairProgress {
  bool can_start = false; // The ship is docked or destroyed, and not being repaired.
  bool repairing = false;
  bool free      = false; // The rest of the repair is within the free time.
  bool help_open = false; // The alliance can be asked for help, and was not asked yet.
  bool popup     = false; // The speedup popup is open for this repair.
  bool speedups  = false; // [control] repair_speedups
};

// Each press does the one stage the repair is at, and leaves the next for another press.
constexpr RepairStage NextRepairStage(const RepairProgress& repair)
{
  if (!repair.repairing)
    return repair.can_start ? RepairStage::kStart : RepairStage::kNone;
  if (repair.speedups && repair.free)
    return RepairStage::kFinish;
  if (repair.speedups && repair.popup)
    return RepairStage::kSpendSpeedups;
  if (repair.help_open)
    return RepairStage::kAskHelp;
  return repair.speedups ? RepairStage::kOpenSpeedups : RepairStage::kNone;
}
