#pragma once

// What one press of the repair shortcut does. Free of game types so tests can drive it.

#include <chrono>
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
  bool can_start = false; // The ship is docked with damage or destroyed, and not being repaired.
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

// How long after `last` a press that would do `next` is still waiting for the game. The server takes about two seconds
// to answer, and refuses the same request again with an error window.
constexpr std::chrono::milliseconds RepairWait(RepairStage last, RepairStage next)
{
  constexpr std::chrono::milliseconds kServer{5000};
  // The popup opens without the server, and can be opened again after the player closes it.
  constexpr std::chrono::milliseconds kPopup{1500};
  if (last == next)
    return next == RepairStage::kOpenSpeedups ? kPopup : kServer;
  // The popup closes before its speedups arrive, and a finished repair can still show its damage.
  const bool unanswered = (last == RepairStage::kSpendSpeedups && next == RepairStage::kOpenSpeedups)
                          || (last == RepairStage::kFinish && next == RepairStage::kStart);
  return unanswered ? kServer : std::chrono::milliseconds{0};
}
