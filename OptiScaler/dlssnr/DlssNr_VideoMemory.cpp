#include "pch.h"
#include "DlssNr_VideoMemory.h"
#include "DlssNr_MemoryRelease.h"

#include <Logger.h>
#include <State.h>
#include <proxies/Dxgi_Proxy.h>

#include <d3d12.h>
#include <dxgi1_6.h>
#include <mutex>

namespace DlssNr::VideoMemory
{
namespace
{
struct AdapterCache
{
    LUID luid {};
    IDXGIAdapter3* adapter = nullptr;
    bool failed = false;
};

std::mutex cacheMutex;
// Leaked on purpose: no COM release from a static destructor under the loader lock at process exit.
AdapterCache* cache = new AdapterCache;

bool SameLuid(const LUID& a, const LUID& b) { return a.LowPart == b.LowPart && a.HighPart == b.HighPart; }

// Caller holds cacheMutex.
IDXGIAdapter3* AdapterFor(const LUID& luid)
{
    if (SameLuid(cache->luid, luid) && (cache->adapter || cache->failed))
        return cache->adapter;

    if (cache->adapter)
    {
        cache->adapter->Release();
        cache->adapter = nullptr;
    }
    cache->luid = luid;
    cache->failed = true;

    // The same route IdentifyGpu uses: the real dxgi export, with OptiScaler's adapter spoofing skipped. Spoofing
    // only rewrites adapter descriptions; QueryVideoMemoryInfo is never altered.
    ScopedSkipSpoofingThread skipSpoofing {};
    DxgiProxy::Init();
    auto createFactory = DxgiProxy::CreateDxgiFactory_();
    if (createFactory == nullptr)
        return nullptr;

    IDXGIFactory4* factory = nullptr;
    if (createFactory(__uuidof(IDXGIFactory4), (IDXGIFactory**) &factory) != S_OK || factory == nullptr)
        return nullptr;

    IDXGIAdapter3* adapter = nullptr;
    const auto result = factory->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter));
    factory->Release();
    if (result != S_OK || adapter == nullptr)
    {
        LOG_WARN("DLSS-NR: no DXGI adapter for the NR device ({:X}); memory is judged by DLSS-G refusals only",
                 static_cast<uint32_t>(result));
        return nullptr;
    }

    cache->adapter = adapter;
    cache->failed = false;
    return adapter;
}
} // namespace

std::optional<Reading> Read(ID3D12Device* device)
{
    if (device == nullptr || State::Instance().isShuttingDown)
        return std::nullopt;

    const auto luid = device->GetAdapterLuid();
    std::lock_guard lock(cacheMutex);
    auto* adapter = AdapterFor(luid);
    if (adapter == nullptr)
        return std::nullopt;

    DXGI_QUERY_VIDEO_MEMORY_INFO info {};
    if (adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info) != S_OK)
        return std::nullopt;

    return Reading { info.Budget, info.CurrentUsage };
}

std::optional<uint64_t> Headroom(ID3D12Device* device)
{
    const auto reading = Read(device);
    if (!reading)
        return std::nullopt;
    return MemoryRelease::Headroom(reading->budgetBytes, reading->usageBytes);
}

uint64_t NowMs() { return GetTickCount64(); }

void LogReading(ID3D12Device* device, const char* context)
{
    const auto reading = Read(device);
    if (!reading)
    {
        LOG_INFO("DLSS-NR video memory ({}): unavailable", context);
        return;
    }
    constexpr double MiB = 1024.0 * 1024.0;
    LOG_INFO("DLSS-NR video memory ({}): {:.0f} MB used of a {:.0f} MB budget", context, reading->usageBytes / MiB,
             reading->budgetBytes / MiB);
}
} // namespace DlssNr::VideoMemory
