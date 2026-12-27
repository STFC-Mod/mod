#pragma once

// Value-only mining observations shared by the fleet HUD indicators.
// A managed address is only a cache identity token, never retained for dereference.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>

struct FleetPlayerData;

namespace fleet_opc
{
struct Cargo {
  bool   known           = false;
  bool   opc             = false;
  double current         = 0;
  double protected_limit = 0;
};

inline bool CanRecallCargo(const Cargo& cargo, bool enabled, bool tile, bool recallable, int64_t fleet,
                           int64_t expected_fleet)
{ return enabled && tile && recallable && fleet != 0 && fleet == expected_fleet && cargo.known && cargo.opc; }

struct RecallButtonPlacement {
  float                  x, y, width;
  static constexpr float height = 40.0f;
};

inline std::optional<RecallButtonPlacement> PlaceRecallButton(float left, float bottom, float right, float top, float x,
                                                              float y, float tile_width)
{
  if (!std::isfinite(left) || !std::isfinite(bottom) || !std::isfinite(right) || !std::isfinite(top)
      || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(tile_width) || right - left < 68.0f
      || top - bottom < RecallButtonPlacement::height + 4.0f)
    return std::nullopt;
  const float width = std::min(std::clamp(tile_width - 4.0f, 64.0f, 100.0f), right - left - 4.0f);
  return RecallButtonPlacement{std::clamp(x, left + width * 0.5f + 2.0f, right - width * 0.5f - 2.0f),
                               std::clamp(y, bottom + RecallButtonPlacement::height * 0.5f + 2.0f,
                                          top - RecallButtonPlacement::height * 0.5f - 2.0f),
                               width};
}

class SampleCache
{
public:
  void Invalidate(int32_t slot)
  {
    if (slot >= 0 && static_cast<size_t>(slot) < entries_.size()) {
      auto& entry = entries_[slot];
      entry.valid = false;
      ++entry.revision;
    }
  }
  uint64_t Revision(int32_t slot) const
  { return slot >= 0 && static_cast<size_t>(slot) < entries_.size() ? entries_[slot].revision : 0; }

  template <class Reader>
  Cargo Read(int32_t slot, int64_t fleet, uintptr_t object, int32_t state, int64_t now, Reader&& reader)
  {
    if (slot < 0 || static_cast<size_t>(slot) >= entries_.size())
      return {};
    auto& entry = entries_[slot];
    if (entry.valid && entry.fleet == fleet && entry.object == object && entry.state == state && now >= entry.sampled
        && now - entry.sampled < 1000)
      return entry.cargo;
    const auto revision = entry.revision;
    const auto observed = reader();
    if (entry.revision != revision)
      return {};
    entry = {true, fleet, object, state, now, observed, revision};
    return observed;
  }

private:
  struct Entry {
    bool      valid   = false;
    int64_t   fleet   = 0;
    uintptr_t object  = 0;
    int32_t   state   = 0;
    int64_t   sampled = 0;
    Cargo     cargo;
    uint64_t  revision = 0;
  };
  std::array<Entry, 10> entries_{};
};

struct Status {
  bool    mining = false;
  Cargo   cargo;
  bool    rate_known        = false;
  bool    node_known        = false;
  bool    depleted          = false;
  bool    safe_on_node      = false;
  double  rate_per_second   = 0;
  double  node_remaining    = 0;
  int64_t eta_seconds       = -1;
  int64_t depleted_since_ms = -1;
};

// Keep a confirmed zero visible if the client drops MiningData on the transition to idle.
struct NodeWatch {
  int64_t fleet          = 0;
  bool    empty          = false;
  int64_t empty_since_ms = -1;

  void Update(int64_t id, bool mining, bool idle, Status& sample, int64_t now)
  {
    if (fleet != id || (!mining && !idle))
      *this = {};
    if (mining)
      fleet = id;
    if (!fleet)
      return;
    if (sample.node_known)
      empty = sample.depleted;
    if (!empty)
      empty_since_ms = -1;
    else if (empty_since_ms < 0 || now < empty_since_ms)
      empty_since_ms = now;
    if (!mining)
      sample.mining = false;
    sample.depleted          = empty;
    sample.depleted_since_ms = empty_since_ms;
  }
};

inline bool WarningVisible(const Status& status, int64_t now)
{
  if (!status.depleted || status.depleted_since_ms < 0 || now < status.depleted_since_ms)
    return true;
  const auto elapsed = now - status.depleted_since_ms;
  if (!status.cargo.opc)
    return elapsed < 60000 || ((elapsed - 60000) / 1000) % 2 != 0;
  return (elapsed / 1000) % 2 == 0;
}

inline Status Evaluate(bool mining, Cargo cargo, bool rate_observed, double rate, bool node_observed,
                       double amount_mined, double node_amount)
{
  Status result;
  result.mining = mining;
  result.cargo  = cargo;
  if (!mining)
    return result;
  result.rate_known      = rate_observed && std::isfinite(rate) && rate > 0;
  result.rate_per_second = rate;
  result.node_known = node_observed && std::isfinite(amount_mined) && std::isfinite(node_amount) && amount_mined >= 0
                      && node_amount > 0 && node_amount >= amount_mined;
  if (result.node_known)
    result.node_remaining = node_amount - amount_mined;
  result.depleted = result.node_known && result.node_remaining == 0;
  if (!cargo.known || result.depleted)
    return result;
  if (cargo.opc) {
    result.eta_seconds = 0;
    return result;
  }
  // A known remainder that fits in protected cargo is safe regardless of the current mining rate.
  result.safe_on_node = result.node_known && result.node_remaining <= cargo.protected_limit - cargo.current;
  if (!result.rate_known)
    return result;
  const auto seconds = std::ceil(std::max(0.0, cargo.protected_limit - cargo.current) / rate);
  // 2^63 cannot be converted to int64_t; avoid a rounded double max boundary.
  if (std::isfinite(seconds) && seconds >= 0 && seconds < 0x1p63)
    result.eta_seconds = static_cast<int64_t>(seconds);
  return result;
}

inline std::string Duration(int64_t seconds)
{
  if (seconds < 0)
    return {};
  if (seconds < 60)
    return "<1m";
  const auto minutes = seconds / 60 + (seconds % 60 != 0);
  if (minutes < 60)
    return std::to_string(minutes) + "m";
  const auto hours = minutes / 60;
  if (hours < 24)
    return std::to_string(hours) + "h" + (minutes % 60 ? " " + std::to_string(minutes % 60) + "m" : "");
  return std::to_string(hours / 24) + "d" + (hours % 24 ? " " + std::to_string(hours % 24) + "h" : "");
}

inline std::string Display(const Status& status)
{
  if (status.depleted)
    return status.cargo.opc ? "0 OPC" : "0 Node";
  if (!status.mining || !status.cargo.known)
    return {};
  if (status.cargo.opc)
    return "OPC";
  if (status.safe_on_node)
    return "SAFE";
  if (!status.rate_known || status.eta_seconds < 0)
    return {};
  return Duration(status.eta_seconds);
}

inline std::string CardDisplay(const Status& status)
{
  if (status.depleted)
    return status.cargo.opc ? "Node empty (OPC)" : "Node empty";
  if (!status.mining || !status.cargo.known)
    return {};
  if (status.safe_on_node)
    return "OPC: Safe";
  return "OPC: "
         + (status.cargo.opc          ? std::string("Now")
            : status.eta_seconds >= 0 ? Duration(status.eta_seconds)
                                      : std::string("Unknown"));
}

Cargo    Read(FleetPlayerData* fleet, int32_t slot, int64_t fleet_id, int32_t state);
void     Invalidate(int32_t slot);
uint64_t CargoRevision(int32_t slot);
Status   Observe(FleetPlayerData* fleet, int32_t slot, int64_t fleet_id, int32_t state);
} // namespace fleet_opc
