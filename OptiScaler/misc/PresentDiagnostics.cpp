#include "pch.h"
#include "PresentDiagnostics.h"

#include <Config.h>
#include <State.h>

#include <dxgi1_6.h>
#include <detours/detours.h>

#include <mutex>

namespace
{
std::mutex g_mutex;
PresentDiagnostics::Accumulator g_accumulator;
PresentDiagnostics::SleepModeFields g_lastSleepMode {};
bool g_haveSleepMode = false;

void* g_lastInspectedPresent = nullptr;
void* g_lastInspectedPresent1 = nullptr;

using PFN_Present = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using PFN_Present1 = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);

PFN_Present o_NativePresent = nullptr;
PFN_Present1 o_NativePresent1 = nullptr;

int64_t NowNs()
{
    static LARGE_INTEGER freq {};
    if (freq.QuadPart == 0)
        QueryPerformanceFrequency(&freq);

    LARGE_INTEGER now {};
    QueryPerformanceCounter(&now);

    const int64_t sec = now.QuadPart / freq.QuadPart;
    const int64_t rem = now.QuadPart % freq.QuadPart;
    return sec * 1000000000LL + (rem * 1000000000LL) / freq.QuadPart;
}

std::string ModuleOf(void* address)
{
    HMODULE module = nullptr;
    if (address == nullptr ||
        !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(address), &module) ||
        module == nullptr)
    {
        return "unknown";
    }

    wchar_t path[MAX_PATH] {};
    const DWORD length = GetModuleFileNameW(module, path, MAX_PATH);
    if (length == 0)
        return "unknown";

    std::wstring name(path, length);
    const auto slash = name.find_last_of(L"\\/");
    if (slash != std::wstring::npos)
        name = name.substr(slash + 1);

    std::string result;
    result.reserve(name.size());
    for (const wchar_t ch : name)
        result.push_back(ch < 128 ? static_cast<char>(ch) : '?');

    return result;
}

HRESULT STDMETHODCALLTYPE hkNativePresent(IDXGISwapChain* swapchain, UINT syncInterval, UINT flags)
{
    if ((flags & DXGI_PRESENT_TEST) == 0)
        PresentDiagnostics::Note(PresentDiagnostics::Site::NativePresent);

    return o_NativePresent(swapchain, syncInterval, flags);
}

HRESULT STDMETHODCALLTYPE hkNativePresent1(IDXGISwapChain1* swapchain, UINT syncInterval, UINT flags,
                                           const DXGI_PRESENT_PARAMETERS* parameters)
{
    if ((flags & DXGI_PRESENT_TEST) == 0)
        PresentDiagnostics::Note(PresentDiagnostics::Site::NativePresent1);

    return o_NativePresent1(swapchain, syncInterval, flags, parameters);
}
} // namespace

bool PresentDiagnostics::Enabled() { return Config::Instance()->FramerateLimiterDiagnostics.value_or_default(); }

void PresentDiagnostics::Note(Site site)
{
    if (!Enabled())
        return;

    std::vector<std::string> lines;
    {
        std::scoped_lock lock(g_mutex);
        const int64_t now = NowNs();
        g_accumulator.Record(site, static_cast<uint32_t>(GetCurrentThreadId()), now);

        if (g_accumulator.Due(now))
            lines = g_accumulator.TakeReport(now);
    }

    for (const auto& line : lines)
        LOG_INFO("{}", line);
}

void PresentDiagnostics::NoteSleepMode(const SleepModeFields& fields)
{
    if (!Enabled())
        return;

    Note(Site::ReflexSetSleepMode);

    bool changed = false;
    {
        std::scoped_lock lock(g_mutex);
        changed = !g_haveSleepMode || !(g_lastSleepMode == fields);
        g_lastSleepMode = fields;
        g_haveSleepMode = true;
    }

    if (changed)
        LOG_INFO("{}", DescribeSleepMode(fields));
}

void PresentDiagnostics::InspectLowerSwapchain(void* realSwapchain)
{
    if (!Enabled() || realSwapchain == nullptr)
        return;

    void** vtable = *reinterpret_cast<void***>(realSwapchain);
    void* present = vtable[8];

    IDXGISwapChain1* swapchain1 = nullptr;
    void* present1 = nullptr;
    if (SUCCEEDED(reinterpret_cast<IUnknown*>(realSwapchain)->QueryInterface(IID_PPV_ARGS(&swapchain1))) &&
        swapchain1 != nullptr)
    {
        present1 = (*reinterpret_cast<void***>(swapchain1))[22];
        swapchain1->Release();
    }

    {
        std::scoped_lock lock(g_mutex);
        if (present == g_lastInspectedPresent && present1 == g_lastInspectedPresent1)
            return;

        g_lastInspectedPresent = present;
        g_lastInspectedPresent1 = present1;
    }

    LOG_INFO("Present diag: swapchain under the wrapper {:X}: Present in {} ({:X}), Present1 in {} ({:X})",
             (size_t) realSwapchain, ModuleOf(present), (size_t) present, ModuleOf(present1), (size_t) present1);

    // Only External FG mode needs this detour: in the other modes FGHooks owns the system Present for XeFG / OptiFG
    // and records there. One detour per session; log only, every call goes to the original unchanged.
    if (!State::Instance().externalFrameGeneration || o_NativePresent != nullptr)
        return;

    o_NativePresent = reinterpret_cast<PFN_Present>(present);
    o_NativePresent1 = reinterpret_cast<PFN_Present1>(present1);

    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourAttach(&(PVOID&) o_NativePresent, hkNativePresent);
    if (o_NativePresent1 != nullptr)
        DetourAttach(&(PVOID&) o_NativePresent1, hkNativePresent1);
    const LONG result = DetourTransactionCommit();

    if (result == NO_ERROR)
    {
        LOG_INFO("Present diag: log-only detour on the swapchain Present below the wrapper installed");
    }
    else
    {
        LOG_WARN("Present diag: detour on the swapchain Present below the wrapper failed: {}", result);
        o_NativePresent = nullptr;
        o_NativePresent1 = nullptr;
    }
}
