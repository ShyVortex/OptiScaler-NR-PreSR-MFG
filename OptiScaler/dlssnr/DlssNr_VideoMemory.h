#pragma once

#include <cstdint>
#include <optional>

struct ID3D12Device;

// Live video memory reading for the NR memory release (DlssNr_MemoryRelease.h). Uses the adapter's DXGI budget and
// current usage, the same numbers Streamline compares before refusing DLSS-G with eWarnOutOfVRAM.
namespace DlssNr::VideoMemory
{
struct Reading
{
    uint64_t budgetBytes = 0;
    uint64_t usageBytes = 0;
};

// Local (dedicated) segment of the device's adapter. Empty when the adapter or the query is unavailable.
std::optional<Reading> Read(ID3D12Device* device);

// Budget minus usage, empty when unknown.
std::optional<uint64_t> Headroom(ID3D12Device* device);

// Monotonic milliseconds for the release timers.
uint64_t NowMs();

// Logs the reading with a short context, e.g. "NR created"; used to measure NR's footprint in game.
void LogReading(ID3D12Device* device, const char* context);
} // namespace DlssNr::VideoMemory
