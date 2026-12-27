#include "features/fleet_opc_sample.h"
#include "game/fleet_opc.h"

#include <chrono>

namespace
{
fleet_opc::SampleCache opc_sample_cache;
}

namespace fleet_opc
{
void Invalidate(int32_t slot)
{ opc_sample_cache.Invalidate(slot); }

uint64_t CargoRevision(int32_t slot)
{ return opc_sample_cache.Revision(slot); }

Cargo Read(FleetPlayerData* fleet, int32_t slot, int64_t fleet_id, int32_t state)
{
  if (!fleet)
    return {};
  const auto now =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
          .count();
  return opc_sample_cache.Read(slot, fleet_id, reinterpret_cast<uintptr_t>(fleet), state, now, [fleet] {
    Cargo      result;
    auto       hold     = il2cpp::GcHandle::Strong(fleet->CargoHoldData());
    auto*      cargo    = hold.Get<CargoHoldData>();
    const auto progress =
        cargo ? cargo->TryCall<"get_UnprotectedCargoProgress", IProgressData*>() : il2cpp::CallResult<IProgressData*>{};
    auto       root     = il2cpp::GcHandle::Strong(progress ? progress.value : nullptr);
    if (!root)
      return result;
    auto*      data            = root.Get<IProgressData>();
    const auto current         = data->TryCall<"get_CurrentValue", double>();
    const auto protected_limit = data->TryCall<"get_MinValue", double>();
    if (!current || !protected_limit || !std::isfinite(current.value) || !std::isfinite(protected_limit.value)
        || current.value < 0 || protected_limit.value < 0)
      return result;
    result.known           = true;
    result.current         = current.value;
    result.protected_limit = protected_limit.value;
    result.opc             = result.current > result.protected_limit;
    return result;
  });
}

Status Observe(FleetPlayerData* fleet, int32_t slot, int64_t fleet_id, int32_t state)
{
  const bool mining = state == static_cast<int32_t>(FleetState::Mining);
  if (!fleet || (!mining && state != static_cast<int32_t>(FleetState::IdleInSpace)))
    return {};
  const auto cargo  = Read(fleet, slot, fleet_id, state);
  auto       root   = il2cpp::GcHandle::Strong(fleet->MiningData());
  auto*      model  = root.Get<IMiningSlot>();
  const auto rate   = model ? model->TryCall<"get_MiningSpeed", float>() : il2cpp::CallResult<float>{};
  const auto mined  = model ? model->TryCall<"get_AmountMined", double>() : il2cpp::CallResult<double>{};
  const auto amount = model ? model->TryCall<"get_Amount", int64_t>() : il2cpp::CallResult<int64_t>{};
  return Evaluate(true, cargo, static_cast<bool>(rate), rate.value, mined && amount, mined.value,
                  static_cast<double>(amount.value));
}
} // namespace fleet_opc
