#include <pch.h>

#include "Reflex2Bridge.h"

#include <Config.h>
#include <Logger.h>
#include <State.h>
#include <Util.h>
#include <low_latency/Reflex2ExternalPolicy.h>
#include <menu/MenuLayout.h>
#include <menu/input/input_system.h>
#include <menu/menu_common.h>
#include <proxies/KernelBase_Proxy.h>
#include <proxies/NVNGX_Proxy.h>

#include <nvsdk_ngx.h>
#include <nvsdk_ngx_params.h>
#include <reflex2/framewarp_engine.h>
#include <reflex2/math.h>
#include <sl.h>

#include <dxgi1_4.h>
#include <imgui/imgui.h>

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <vector>

namespace Reflex2Bridge
{

namespace
{

std::mutex g_bridgeMutex;
reflex2::FrameWarpEngine& engine()
{
    // Deliberately leaked: never run ~FrameWarpEngine() during DLL_PROCESS_DETACH
    // when worker threads and _nvngx.dll may already be gone. Explicit Shutdown()
    // from ShutdownDx12() is the sole teardown path.
    static auto* instance = new reflex2::FrameWarpEngine();
    return *instance;
}
std::atomic<bool> g_ngxShuttingDown { false };
std::atomic<bool> g_engineInitialized { false };
std::atomic<int> g_frameWarpEnabledState { -1 }; // -1 = unchecked, 0 = off, 1 = on
std::atomic<bool> g_hostFgActive { false };
std::atomic<bool> g_slV2D3D12Seen { false };
std::atomic<bool> g_slHooksAttached { false };
std::atomic<bool> g_initAttempted { false };

bool isFrameWarpEnabledFast()
{
    const int cached = g_frameWarpEnabledState.load(std::memory_order_acquire);
    if (cached >= 0)
        return cached == 1;
    const bool enabled = Config::Instance()->Reflex2FrameWarp.value_or_default();
    g_frameWarpEnabledState.store(enabled ? 1 : 0, std::memory_order_release);
    return enabled;
}
std::atomic<bool> g_waitingForNgx { false };
bool g_loggedWaitingForNgx = false;
bool g_loggedFirstWarp = false;
bool g_loggedFirstCamera = false;
bool g_loggedFirstDepth = false;
bool g_loggedFirstHudless = false;
bool g_loggedFirstMouse = false;
bool g_loggedFirstSimStart = false;
bool g_loggedFirstPresentStart = false;
std::atomic<uint64_t> g_mouseEvents { 0 };
std::atomic<uint64_t> g_arrivedMouseEvents { 0 };
ULONGLONG g_lastStatsLogTickMs = 0;
float g_debugZoomOut = 0.0f;                 // Runtime-only debug FOV scale; always resets on restart.
std::atomic<int> g_runtimeAvailState { -1 }; // -1 = unchecked, 0 = missing, 1 = present
std::wstring g_cachedLatewarpDir;
bool g_loggedRuntimeAvailability = false;

PFN_D3D12_AllocateParameters g_ngxAllocateParams = nullptr;
PFN_D3D12_DestroyParameters g_ngxDestroyParams = nullptr;
PFN_D3D12_CreateFeature g_ngxCreateFeature = nullptr;
PFN_D3D12_EvaluateFeature g_ngxEvaluateFeature = nullptr;
PFN_D3D12_ReleaseFeature g_ngxReleaseFeature = nullptr;

bool loadNgxEntryPoints()
{
    if (!NVNGXProxy::IsDx12Inited())
        return false;

    HMODULE mod = NVNGXProxy::NVNGXModule();
    if (!mod)
    {
        LOG_ERROR("Reflex2: NVNGX module (_nvngx.dll) is not loaded");
        return false;
    }

    auto gp = KernelBaseProxy::GetProcAddress_();
    g_ngxAllocateParams = reinterpret_cast<PFN_D3D12_AllocateParameters>(gp(mod, "NVSDK_NGX_D3D12_AllocateParameters"));
    g_ngxDestroyParams = reinterpret_cast<PFN_D3D12_DestroyParameters>(gp(mod, "NVSDK_NGX_D3D12_DestroyParameters"));
    g_ngxCreateFeature = reinterpret_cast<PFN_D3D12_CreateFeature>(gp(mod, "NVSDK_NGX_D3D12_CreateFeature"));
    g_ngxEvaluateFeature = reinterpret_cast<PFN_D3D12_EvaluateFeature>(gp(mod, "NVSDK_NGX_D3D12_EvaluateFeature"));
    g_ngxReleaseFeature = reinterpret_cast<PFN_D3D12_ReleaseFeature>(gp(mod, "NVSDK_NGX_D3D12_ReleaseFeature"));

    if (!g_ngxAllocateParams || !g_ngxCreateFeature || !g_ngxEvaluateFeature || !g_ngxReleaseFeature)
    {
        LOG_ERROR("Reflex2: missing required NVSDK_NGX_D3D12_* exports on _nvngx.dll");
        return false;
    }
    return true;
}

uint32_t ngxInitCb(void*, ID3D12Device*, const wchar_t*, const wchar_t*)
{
    if (NVNGXProxy::IsDx12Inited())
    {
        LOG_INFO("Reflex2: reusing existing NGX D3D12 context");
        return static_cast<uint32_t>(NVSDK_NGX_Result_Success);
    }

    LOG_WARN("Reflex2: waiting for OptiScaler NGX D3D12 session (refusing to open a second session)");
    return static_cast<uint32_t>(NVSDK_NGX_Result_Fail);
}

uint32_t ngxAllocateParamsCb(void*, reflex2::LatewarpParams** outParams)
{
    if (!g_ngxAllocateParams)
        return static_cast<uint32_t>(NVSDK_NGX_Result_Fail);
    NVSDK_NGX_Parameter* p = nullptr;
    const NVSDK_NGX_Result res = g_ngxAllocateParams(&p);
    *outParams = reinterpret_cast<reflex2::LatewarpParams*>(p);
    return static_cast<uint32_t>(res);
}

uint32_t ngxDestroyParamsCb(void*, reflex2::LatewarpParams* params)
{
    if (!g_ngxDestroyParams || !params)
        return static_cast<uint32_t>(NVSDK_NGX_Result_Success);
    return static_cast<uint32_t>(g_ngxDestroyParams(reinterpret_cast<NVSDK_NGX_Parameter*>(params)));
}

uint32_t ngxCreateFeatureCb(void*, ID3D12GraphicsCommandList* cmdList, uint32_t featureId,
                            reflex2::LatewarpParams* params, reflex2::LatewarpHandle** outHandle)
{
    if (!g_ngxCreateFeature)
        return static_cast<uint32_t>(NVSDK_NGX_Result_Fail);
    NVSDK_NGX_Handle* h = nullptr;
    const NVSDK_NGX_Result res = g_ngxCreateFeature(cmdList, static_cast<NVSDK_NGX_Feature>(featureId),
                                                    reinterpret_cast<NVSDK_NGX_Parameter*>(params), &h);
    *outHandle = reinterpret_cast<reflex2::LatewarpHandle*>(h);
    LOG_INFO("Reflex2: CreateFeature(15) result: 0x{:08X}, handle: {:p}", static_cast<uint32_t>(res),
             static_cast<void*>(h));
    return static_cast<uint32_t>(res);
}

uint32_t ngxEvaluateFeatureCb(void*, ID3D12GraphicsCommandList* cmdList, reflex2::LatewarpHandle* handle,
                              reflex2::LatewarpParams* params)
{
    if (!g_ngxEvaluateFeature)
        return static_cast<uint32_t>(NVSDK_NGX_Result_Fail);
    return static_cast<uint32_t>(g_ngxEvaluateFeature(cmdList, reinterpret_cast<const NVSDK_NGX_Handle*>(handle),
                                                      reinterpret_cast<const NVSDK_NGX_Parameter*>(params), nullptr));
}

uint32_t ngxReleaseFeatureCb(void*, reflex2::LatewarpHandle* handle)
{
    if (!g_ngxReleaseFeature || !handle)
        return static_cast<uint32_t>(NVSDK_NGX_Result_Success);
    return static_cast<uint32_t>(g_ngxReleaseFeature(reinterpret_cast<NVSDK_NGX_Handle*>(handle)));
}

void ngxSetUIntCb(void*, reflex2::LatewarpParams* params, const char* key, uint32_t value)
{
    if (params)
        reinterpret_cast<NVSDK_NGX_Parameter*>(params)->Set(key, value);
}

void ngxSetVoidPtrCb(void*, reflex2::LatewarpParams* params, const char* key, void* value)
{
    if (params)
        reinterpret_cast<NVSDK_NGX_Parameter*>(params)->Set(key, value);
}

void ngxSetResourceCb(void*, reflex2::LatewarpParams* params, const char* key, ID3D12Resource* resource)
{
    if (params)
        reinterpret_cast<NVSDK_NGX_Parameter*>(params)->Set(key, resource);
}

bool probeLatewarpDll(std::wstring& outDir)
{
    std::error_code ec;
    const auto exeDir = Util::ExePath().parent_path();
    if (std::filesystem::is_regular_file(exeDir / L"nvngx_latewarp.dll", ec))
    {
        outDir = exeDir.wstring();
        return true;
    }

    const auto dllDir = Util::DllPath().parent_path();
    if (std::filesystem::is_regular_file(dllDir / L"nvngx_latewarp.dll", ec))
    {
        outDir = dllDir.wstring();
        return true;
    }

    outDir.clear();
    return false;
}

std::wstring findLatewarpDir()
{
    if (!g_cachedLatewarpDir.empty())
        return g_cachedLatewarpDir;

    std::wstring dir;
    if (probeLatewarpDll(dir))
        return dir;

    return Util::ExePath().parent_path().wstring();
}

void syncConfigToEngine()
{
    const auto* cfg = Config::Instance();
    reflex2::WarpConfig wc {};
    wc.enabled = cfg->Reflex2FrameWarp.value_or_default();
    wc.useHudless = cfg->Reflex2UseHudless.value_or_default();
    wc.latencyReduction = cfg->Reflex2LatencyReduction.value_or_default();
    wc.inputDelayMs = cfg->Reflex2InputDelayMs.value_or_default();
    wc.maxAngleDeg = cfg->Reflex2MaxAngleDeg.value_or_default();
    wc.gunMaskDistanceMeters = cfg->Reflex2GunMaskDistanceMeters.value_or_default();
    wc.edgeBlur = cfg->Reflex2EdgeBlur.value_or_default();
    wc.edgeBlurStrength = cfg->Reflex2EdgeBlurStrength.value_or_default();
    wc.overscanZoomIn = cfg->Reflex2OverscanZoomIn.value_or_default();
    wc.debugZoomOut = g_debugZoomOut;
    const int timingVal = cfg->Reflex2FgTimingMode.value_or_default();
    wc.fgTimingMode = (timingVal == 1)   ? reflex2::FgTimingMode::Original
                      : (timingVal == 2) ? reflex2::FgTimingMode::Spaced
                                         : reflex2::FgTimingMode::Auto;
    wc.autoSensitivity = cfg->Reflex2AutoSensitivity.value_or_default();
    wc.skipWhenCameraStill = cfg->Reflex2SkipWhenCameraStill.value_or_default();
    engine().setConfig(wc);
}

bool isFiniteVec3(const sl::float3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

struct ScopedReflex2StatusWrap
{
    explicit ScopedReflex2StatusWrap(float menuScale)
    {
        ImGui::PushTextWrapPos(
            MenuLayout::StatusWrapPosX(ImGui::GetCursorPosX(), ImGui::GetContentRegionAvail().x, menuScale));
    }
    ~ScopedReflex2StatusWrap() { ImGui::PopTextWrapPos(); }
    ScopedReflex2StatusWrap(const ScopedReflex2StatusWrap&) = delete;
    ScopedReflex2StatusWrap& operator=(const ScopedReflex2StatusWrap&) = delete;
};

void Reflex2StatusTextWrapped(float menuScale, const char* fmt, ...)
{
    ScopedReflex2StatusWrap wrap { menuScale };
    va_list args;
    va_start(args, fmt);
    ImGui::TextV(fmt, args);
    va_end(args);
}

void Reflex2StatusTextDisabledWrapped(float menuScale, const char* fmt, ...)
{
    ScopedReflex2StatusWrap wrap { menuScale };
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    va_list args;
    va_start(args, fmt);
    ImGui::TextV(fmt, args);
    va_end(args);
    ImGui::PopStyleColor();
}

bool checkboxWrapped(const char* label, bool* value, float width, bool disabled = false)
{
    ImGui::PushID(label);
    ImGui::BeginGroup();
    const float right = ImGui::GetCursorPosX() + width;
    bool changed = ImGui::Checkbox("##toggle", value);
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::PushTextWrapPos(right);
    ImGui::TextUnformatted(label);
    ImGui::PopTextWrapPos();
    if (!disabled && ImGui::IsItemClicked())
    {
        *value = !*value;
        changed = true;
    }
    ImGui::EndGroup();
    ImGui::PopID();
    return changed;
}

} // namespace

bool IsRuntimeAvailable()
{
    const int cached = g_runtimeAvailState.load(std::memory_order_acquire);
    if (cached >= 0)
        return cached == 1;

    std::scoped_lock lock(g_bridgeMutex);
    const int recheck = g_runtimeAvailState.load(std::memory_order_relaxed);
    if (recheck >= 0)
        return recheck == 1;

    const bool found = probeLatewarpDll(g_cachedLatewarpDir);
    g_runtimeAvailState.store(found ? 1 : 0, std::memory_order_release);

    if (!g_loggedRuntimeAvailability)
    {
        g_loggedRuntimeAvailability = true;
        if (found)
        {
            LOG_INFO("Reflex2: found nvngx_latewarp.dll in {}", wstring_to_string(g_cachedLatewarpDir));
        }
        else if (Config::Instance()->Reflex2FrameWarp.value_or_default())
        {
            LOG_WARN("Reflex2: nvngx_latewarp.dll not found next to the game EXE or OptiScaler DLL; "
                     "Frame Warp disabled");
        }
        else
        {
            LOG_DEBUG("Reflex2: nvngx_latewarp.dll not found (Frame Warp off)");
        }
    }
    return found;
}

void RefreshRuntimeAvailability()
{
    {
        std::scoped_lock lock(g_bridgeMutex);
        g_runtimeAvailState.store(-1, std::memory_order_release);
        g_loggedRuntimeAvailability = false;
        g_cachedLatewarpDir.clear();
    }
    const bool found = IsRuntimeAvailable();
    if (found)
    {
        std::scoped_lock lock(g_bridgeMutex);
        if (g_initAttempted.load(std::memory_order_acquire) && !engine().isInitialized())
            g_initAttempted.store(false, std::memory_order_release);
    }
}

bool IsD3D12Ready() { return g_engineInitialized.load(std::memory_order_acquire); }

void SetStreamlineContext(bool slV2D3D12Seen, bool hooksAttached)
{
    g_slV2D3D12Seen.store(slV2D3D12Seen, std::memory_order_release);
    g_slHooksAttached.store(hooksAttached, std::memory_order_release);
}

void SetFrameWarpEnabledHint(bool enabled)
{
    g_frameWarpEnabledState.store(enabled ? 1 : 0, std::memory_order_release);
}

void OnStreamlineConstants(const sl::Constants& values, uint32_t frameId)
{
    if (!IsRuntimeAvailable() || (!isFrameWarpEnabledFast() && !g_engineInitialized.load(std::memory_order_acquire)))
        return;

    if (!isFiniteVec3(values.cameraRight) || !isFiniteVec3(values.cameraUp) || !isFiniteVec3(values.cameraFwd) ||
        !isFiniteVec3(values.cameraPos))
    {
        return;
    }

    reflex2::CameraConstants cam {};
    cam.right = { values.cameraRight.x, values.cameraRight.y, values.cameraRight.z };
    cam.up = { values.cameraUp.x, values.cameraUp.y, values.cameraUp.z };
    cam.fwd = { values.cameraFwd.x, values.cameraFwd.y, values.cameraFwd.z };
    cam.pos = { values.cameraPos.x, values.cameraPos.y, values.cameraPos.z };

    if (reflex2::math::vec3Length(cam.fwd) < 0.1f || reflex2::math::vec3Length(cam.right) < 0.1f ||
        reflex2::math::vec3Length(cam.up) < 0.1f)
    {
        return;
    }

    std::memcpy(cam.viewToClip.m, &values.cameraViewToClip[0].x, sizeof(float) * 16);
    std::memcpy(cam.clipToView.m, &values.clipToCameraView[0].x, sizeof(float) * 16);

    if (!std::isfinite(cam.viewToClip.m[0]) || !std::isfinite(cam.viewToClip.m[5]) ||
        std::fabs(cam.viewToClip.m[0]) < 1e-5f || std::fabs(cam.viewToClip.m[5]) < 1e-5f)
    {
        return;
    }

    cam.worldToView = reflex2::math::buildWorldToView(cam.pos, cam.right, cam.up, cam.fwd);
    cam.nearPlane = values.cameraNear;
    cam.farPlane = values.cameraFar;
    cam.fovYRad = values.cameraFOV;
    cam.aspectRatio = values.cameraAspectRatio;
    cam.depthInverted =
        (values.depthInverted == sl::Boolean::eInvalid) ? true : (values.depthInverted == sl::Boolean::eTrue);
    cam.frameId = frameId;
    cam.valid = true;

    if (!g_loggedFirstCamera)
    {
        g_loggedFirstCamera = true;
        LOG_INFO("Reflex2: first Streamline camera received (frame={}, fov={:.2f} rad, depthInverted={}, "
                 "near={:.3f}, far={:.1f}, m10={:.4f}, m11={:.2f}, m14={:.4f})",
                 frameId, cam.fovYRad, cam.depthInverted, cam.nearPlane, cam.farPlane, cam.viewToClip.m[10],
                 cam.viewToClip.m[11], cam.viewToClip.m[14]);
    }

    engine().onStreamlineConstants(cam);
}

void OnRawMouseDelta(int32_t dx, int32_t dy)
{
    if ((dx == 0 && dy == 0) || !IsRuntimeAvailable() ||
        (!isFrameWarpEnabledFast() && !g_engineInitialized.load(std::memory_order_acquire)))
        return;

    if (!g_loggedFirstMouse)
    {
        g_loggedFirstMouse = true;
        LOG_INFO("Reflex2: first host raw mouse delta observed ({}, {})", dx, dy);
    }

    g_mouseEvents.fetch_add(1, std::memory_order_relaxed);
    if (g_engineInitialized.load(std::memory_order_acquire))
        engine().onRawMouseDelta(dx, dy);
}

uint64_t OnRawMouseArrived(int32_t dx, int32_t dy)
{
    if ((dx == 0 && dy == 0) || !IsRuntimeAvailable() ||
        (!isFrameWarpEnabledFast() && !g_engineInitialized.load(std::memory_order_acquire)))
        return g_engineInitialized.load(std::memory_order_acquire) ? engine().currentRawMouseSeq() : 0ull;

    if (!g_loggedFirstMouse)
    {
        g_loggedFirstMouse = true;
        LOG_INFO("Reflex2: first live raw mouse arrival observed ({}, {})", dx, dy);
    }

    g_arrivedMouseEvents.fetch_add(1, std::memory_order_relaxed);
    return g_engineInitialized.load(std::memory_order_acquire) ? engine().onRawMouseArrived(dx, dy) : 0ull;
}

void OnRawMouseConsumed(uint64_t seq)
{
    if (seq != 0 && g_engineInitialized.load(std::memory_order_acquire))
        engine().onRawMouseConsumed(seq);
}

uint64_t CurrentRawMouseSeq()
{
    return g_engineInitialized.load(std::memory_order_acquire) ? engine().currentRawMouseSeq() : 0ull;
}

void OnStreamlineTags(const sl::ResourceTag* tags, uint32_t numTags, uint32_t frameId,
                      ID3D12GraphicsCommandList* cmdList)
{
    if (!tags || numTags == 0 || g_ngxShuttingDown.load(std::memory_order_acquire) || !IsRuntimeAvailable() ||
        !isFrameWarpEnabledFast() || !g_engineInitialized.load(std::memory_order_acquire))
        return;

    ID3D12Resource* depth = nullptr;
    uint32_t depthW = 0;
    uint32_t depthH = 0;
    uint32_t depthState = 0;
    uint32_t depthLifecycle = 0;
    uint32_t depthFmt = 0;
    ID3D12Resource* hudless = nullptr;
    uint32_t hudlessW = 0;
    uint32_t hudlessH = 0;
    uint32_t hudlessState = 0;
    uint32_t hudlessLifecycle = 0;
    uint32_t hudlessFmt = 0;

    for (uint32_t i = 0; i < numTags; ++i)
    {
        if (!tags[i].resource || !tags[i].resource->native)
            continue;

        if (tags[i].type == sl::kBufferTypeDepth)
        {
            depth = reinterpret_cast<ID3D12Resource*>(tags[i].resource->native);
            const auto desc = depth->GetDesc();
            depthFmt = static_cast<uint32_t>(desc.Format);
            depthW = tags[i].extent.width;
            depthH = tags[i].extent.height;
            if ((depthW == 0 || depthH == 0) && depth)
            {
                depthW = static_cast<uint32_t>(desc.Width);
                depthH = desc.Height;
            }
            depthState = (tags[i].resource->state != UINT_MAX) ? tags[i].resource->state : 0u;
            depthLifecycle = static_cast<uint32_t>(tags[i].lifecycle);
        }
        else if (tags[i].type == sl::kBufferTypeHUDLessColor)
        {
            hudless = reinterpret_cast<ID3D12Resource*>(tags[i].resource->native);
            const auto desc = hudless->GetDesc();
            hudlessFmt = static_cast<uint32_t>(desc.Format);
            hudlessW = tags[i].extent.width;
            hudlessH = tags[i].extent.height;
            if ((hudlessW == 0 || hudlessH == 0) && hudless)
            {
                hudlessW = static_cast<uint32_t>(desc.Width);
                hudlessH = desc.Height;
            }
            hudlessState = (tags[i].resource->state != UINT_MAX) ? tags[i].resource->state : 0u;
            hudlessLifecycle = static_cast<uint32_t>(tags[i].lifecycle);
        }
    }

    if (depth || hudless)
    {
        ID3D12GraphicsCommandList* safeCmdList =
            g_engineInitialized.load(std::memory_order_acquire) ? cmdList : nullptr;
        if (depth && !g_loggedFirstDepth)
        {
            g_loggedFirstDepth = true;
            LOG_INFO(
                "Reflex2: first Streamline depth tag ({}x{}, format={}, state=0x{:X}, lifecycle={}, hasCmdList={})",
                depthW, depthH, depthFmt, depthState, depthLifecycle, safeCmdList != nullptr);
        }
        if (hudless && !g_loggedFirstHudless)
        {
            g_loggedFirstHudless = true;
            LOG_INFO(
                "Reflex2: first Streamline HUD-less tag ({}x{}, format={}, state=0x{:X}, lifecycle={}, hasCmdList={})",
                hudlessW, hudlessH, hudlessFmt, hudlessState, hudlessLifecycle, safeCmdList != nullptr);
        }
        engine().onStreamlineResources(depth, depthW, depthH, hudless, hudlessW, hudlessH, depthState, hudlessState,
                                       frameId, safeCmdList, depthLifecycle, hudlessLifecycle);
    }
}

void OnStreamlineEvaluate(uint32_t featureId, uint32_t frameId, ID3D12GraphicsCommandList* cmdList)
{
    if (g_ngxShuttingDown.load(std::memory_order_acquire) || !IsRuntimeAvailable() || !isFrameWarpEnabledFast() ||
        !g_engineInitialized.load(std::memory_order_acquire) || !cmdList)
        return;

    // 0 = kFeatureDLSS, 1001 = kFeatureDLSS_RR
    if (featureId == 0u || featureId == 1001u)
        engine().onStreamlineEvaluate(frameId, cmdList);
}

void OnStreamlineMarker(uint32_t marker, uint32_t frameId)
{
    if (!IsRuntimeAvailable() || (!isFrameWarpEnabledFast() && !g_engineInitialized.load(std::memory_order_acquire)))
        return;

    // 0 = eSimulationStart, 4 = ePresentStart
    if (marker == 0u)
    {
        if (!g_loggedFirstSimStart)
        {
            g_loggedFirstSimStart = true;
            LOG_INFO("Reflex2: first eSimulationStart marker received (frame={})", frameId);
        }
        engine().onSimulationStart(frameId);
    }
    else if (marker == 4u)
    {
        if (!g_loggedFirstPresentStart)
        {
            g_loggedFirstPresentStart = true;
            LOG_INFO("Reflex2: first ePresentStart marker received (frame={})", frameId);
        }
        engine().onPresentStart(frameId);
    }
}

void SetHostFrameGenActive(bool active)
{
    g_hostFgActive.store(active, std::memory_order_release);
    if (g_engineInitialized.load(std::memory_order_acquire))
        engine().setHostFrameGenActive(active);
}

void OnBeforePresent(IDXGISwapChain* pSwapChain, ID3D12CommandQueue* cq, uint32_t frameId)
{
    if (!pSwapChain || !cq || g_ngxShuttingDown.load(std::memory_order_acquire) || !IsRuntimeAvailable())
        return;

    const bool enabled = Config::Instance()->Reflex2FrameWarp.value_or_default();
    g_frameWarpEnabledState.store(enabled ? 1 : 0, std::memory_order_release);

    if (!enabled)
    {
        OptiInput::RestoreReflex2OriginalMouseRegistration();
        if (g_engineInitialized.load(std::memory_order_acquire))
        {
            syncConfigToEngine();
            engine().onBeforePresent(cq, nullptr, frameId);
        }
        return;
    }

    if (!g_slHooksAttached.load(std::memory_order_acquire))
    {
        OptiInput::RestoreReflex2OriginalMouseRegistration();
        return;
    }

    syncConfigToEngine();

    std::unique_lock lock(g_bridgeMutex);
    if (g_ngxShuttingDown.load(std::memory_order_acquire))
        return;
    if (!g_initAttempted.load(std::memory_order_acquire))
    {
        if (!NVNGXProxy::IsDx12Inited())
        {
            g_waitingForNgx.store(true, std::memory_order_release);
            if (!g_loggedWaitingForNgx)
            {
                g_loggedWaitingForNgx = true;
                LOG_INFO("Reflex2: waiting for OptiScaler NGX D3D12 session");
            }
            return;
        }

        g_waitingForNgx.store(false, std::memory_order_release);
        g_initAttempted.store(true, std::memory_order_release);
        ID3D12Device* device = nullptr;
        if (SUCCEEDED(cq->GetDevice(IID_PPV_ARGS(&device))) && device)
        {
            if (loadNgxEntryPoints())
            {
                reflex2::NgxD3D12Callbacks cbs {};
                cbs.init = ngxInitCb;
                cbs.allocateParams = ngxAllocateParamsCb;
                cbs.destroyParams = ngxDestroyParamsCb;
                cbs.createFeature = ngxCreateFeatureCb;
                cbs.evaluateFeature = ngxEvaluateFeatureCb;
                cbs.releaseFeature = ngxReleaseFeatureCb;
                cbs.setUInt = ngxSetUIntCb;
                cbs.setVoidPtr = ngxSetVoidPtrCb;
                cbs.setResource = ngxSetResourceCb;

                const std::wstring dir = findLatewarpDir();
                const std::wstring logDir = (Util::ExePath().parent_path() / L"ngx_logs").wstring();
                const bool ok = engine().initialize(device, cbs, dir, logDir, false);
                g_engineInitialized.store(ok, std::memory_order_release);
                if (ok)
                {
                    engine().setHostFrameGenActive(g_hostFgActive.load(std::memory_order_acquire));
                    LOG_INFO("Reflex2: FrameWarpEngine initialized (dir: {})", wstring_to_string(dir));
                }
                else
                {
                    const auto st = engine().status();
                    LOG_ERROR("Reflex2: FrameWarpEngine init failed: {} (dir: {})", st.statusText,
                              wstring_to_string(dir));
                }
            }
            device->Release();
        }
    }
    lock.unlock();

    if (g_engineInitialized.load(std::memory_order_acquire))
        OptiInput::EnsureReflex2LiveMouseTakeover();

    IDXGISwapChain3* sc3 = nullptr;
    if (FAILED(pSwapChain->QueryInterface(IID_PPV_ARGS(&sc3))) || !sc3)
        return;

    ID3D12Resource* backbuffer = nullptr;
    const UINT bbIdx = sc3->GetCurrentBackBufferIndex();
    if (SUCCEEDED(sc3->GetBuffer(bbIdx, IID_PPV_ARGS(&backbuffer))) && backbuffer)
    {
        const bool warped = engine().onBeforePresent(cq, backbuffer, frameId);
        if (g_engineInitialized.load(std::memory_order_acquire))
        {
            const auto st = engine().status();
            if (warped && !g_loggedFirstWarp)
            {
                g_loggedFirstWarp = true;
                const auto bbDesc = backbuffer->GetDesc();
                LOG_INFO("Reflex2: first frame warped ({}x{}, format={}, hudless={}, gunMask={}, depthSnap={})",
                         st.outputWidth, st.outputHeight, static_cast<uint32_t>(bbDesc.Format), st.hudlessActive,
                         st.gunMaskActive, st.usingDepthSnapshot);
            }
            const ULONGLONG nowMs = GetTickCount64();
            if (nowMs - g_lastStatsLogTickMs >= 5000ull)
            {
                g_lastStatsLogTickMs = nowMs;
                LOG_INFO("Reflex2 stats: warped={}, skipped={} (dis={}, marker={}, depth={}, calib={}, mouse={}, "
                         "still={}, ov={}, cam={}, fence={}, other={}), paused={}, hasCam={}, hasDepth={}, hasMark={}, "
                         "fg={}x, fgTiming=(base={:.1f}ms, span={:.1f}ms, earlier={:.1f}ms, age={:.1f}ms), "
                         "turn={:.1f}ms (native={:.1f}ms), hudless={}, gunMask={}, blur={}, delay={:.0f}ms, "
                         "gun={:.2f}m, overscan={:.0f}%, liveMouse={}, sens=({:.4f} [{}], {:.4f} [{}]), "
                         "lastWarp=({:.2f}, {:.2f}) deg, arrivedEvents={}, mouseEvents={}",
                         st.warpedFrames, st.skippedFrames, st.disabledSkips, st.noMarkerSkips, st.noDepthSkips,
                         st.calibratingSkips, st.noLiveMouseSkips, st.stillSkips, st.overflowSkips, st.cameraSkips,
                         st.fenceSkips, st.otherSkips, reflex2::warpPauseReasonName(st.pausedReason), st.hasCamera,
                         st.hasDepth, st.hasPresentMarkers, st.detectedFgMultiplier, st.fgBaseMs, st.fgSpanMs,
                         st.lastEarlierMs, st.lastAnchorAgeMs, st.turnLatencyMs, st.nativeTurnLatencyMs,
                         st.hudlessActive, st.gunMaskActive, st.edgeBlurActive,
                         Config::Instance()->Reflex2InputDelayMs.value_or_default(),
                         Config::Instance()->Reflex2GunMaskDistanceMeters.value_or_default(),
                         Config::Instance()->Reflex2OverscanZoomIn.value_or_default() * 100.0f, st.liveMouseActive,
                         st.measuredYawDegPerCount, st.yawTrusted ? "locked" : "calibrating",
                         st.measuredPitchDegPerCount, st.pitchTrusted ? "locked" : "calibrating", st.lastYawDeltaDeg,
                         st.lastPitchDeltaDeg, g_arrivedMouseEvents.load(std::memory_order_relaxed),
                         g_mouseEvents.load(std::memory_order_relaxed));
            }
        }
        backbuffer->Release();
    }
    sc3->Release();
}

reflex2::WarpStatus GetStatus()
{
    return g_engineInitialized.load(std::memory_order_acquire) ? engine().status() : reflex2::WarpStatus {};
}

void RetryInit()
{
    if (g_ngxShuttingDown.load(std::memory_order_acquire))
        return;
    std::scoped_lock lock(g_bridgeMutex);
    g_engineInitialized.store(false, std::memory_order_release);
    engine().shutdown();
    g_initAttempted.store(false, std::memory_order_release);
    g_waitingForNgx.store(false, std::memory_order_release);
    g_loggedWaitingForNgx = false;
    g_loggedFirstWarp = false;
}

void RenderMenu(Config* config, float menuResScale)
{
    if (!config)
        return;

    const float menuScale = (menuResScale > 0.0f) ? menuResScale : 1.0f;
    const auto& state = State::Instance();

    ImGui::Spacing();
    if (auto header = ScopedCollapsingHeader("Reflex 2 Frame Warp"); header.IsHeaderOpen())
    {
        ScopedIndent indent {};

        const float sectionWidth = MenuLayout::StatusWrapWidth(menuScale);
        const float toggleGap = ImGui::GetStyle().ItemSpacing.x;
        const float toggleWidth = (sectionWidth - toggleGap) * 0.5f;
        const float toggleRight = ImGui::GetCursorPosX() + toggleWidth + toggleGap;
        const float sliderWidth = 220.0f * menuScale;

        bool enabled = config->Reflex2FrameWarp.value_or_default();
        const bool runtimeAvailable = IsRuntimeAvailable();
        const bool waitingForNgx = g_waitingForNgx.load(std::memory_order_acquire);
        const bool slV2D3D12Seen = g_slV2D3D12Seen.load(std::memory_order_acquire);
        const bool slHooksAttached = g_slHooksAttached.load(std::memory_order_acquire);
        const bool engineInit = g_engineInitialized.load(std::memory_order_acquire);
        const bool initAttempted = g_initAttempted.load(std::memory_order_acquire);
        const auto st = (engineInit || initAttempted) ? engine().status() : reflex2::WarpStatus {};
        const auto drawAmber = [&](const char* fmt, ...)
        {
            const auto textColor = ImGui::GetStyleColorVec4(ImGuiCol_Text);
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(textColor.x, textColor.y * 0.8f, 0.0f, textColor.w));
            ScopedReflex2StatusWrap wrap { menuScale };
            va_list args;
            va_start(args, fmt);
            ImGui::TextV(fmt, args);
            va_end(args);
            ImGui::PopStyleColor();
        };
        const auto drawPauseReason = [&](const reflex2::WarpStatus& s)
        {
            switch (s.pausedReason)
            {
            case reflex2::WarpPauseReason::NoPresentMarkers:
                drawAmber("Waiting for Streamline present markers (ePresentStart).");
                break;
            case reflex2::WarpPauseReason::NoDepthBuffer:
                if (s.hasCamera && !s.hasDepth)
                    drawAmber("Camera received, but this game provides no Streamline depth buffer (enable DLSS-G or "
                              "wait for gameplay).");
                else
                    drawAmber("Waiting for Streamline depth buffer.");
                break;
            case reflex2::WarpPauseReason::CalibratingSensitivity:
                drawAmber("Calibrating mouse sensitivity (move the mouse horizontally and vertically).");
                break;
            case reflex2::WarpPauseReason::NoLiveMouse:
                drawAmber("Waiting for live raw mouse input (buffered input games are paused in FG mode).");
                break;
            case reflex2::WarpPauseReason::CameraStillDuringMouse:
                Reflex2StatusTextDisabledWrapped(menuScale, "Paused: camera still while mouse moved (menu/dialogue).");
                break;
            default:
                break;
            }
        };

        if (!runtimeAvailable)
        {
            drawAmber("nvngx_latewarp.dll not found next to the game EXE or OptiScaler DLL. "
                      "Place your own copy there and click Rescan (or restart).");
            if (ImGui::SmallButton("Rescan"))
                RefreshRuntimeAvailability();
        }
        else if (!enabled)
        {
            ImGui::TextDisabled("Frame Warp off.");
            if (st.nativeTurnLatencyMs > 0.1f)
                ImGui::TextDisabled("Turn-to-GPU: %.1f ms (native %.1f ms)", st.turnLatencyMs, st.nativeTurnLatencyMs);
        }
        else if (!slHooksAttached)
        {
            if (slV2D3D12Seen)
                drawAmber("Restart the game to finish enabling Frame Warp.");
            else
                drawAmber("Streamline D3D12 not detected in this game.");
        }
        else if (waitingForNgx)
        {
            drawAmber("Waiting for NGX D3D12 session...");
        }
        else if (!engineInit && !initAttempted)
        {
            drawAmber("Waiting for Present...");
        }
        else if (!st.ngxReady)
        {
            drawAmber("%s", st.statusText.empty() ? "Waiting for D3D12 Present..." : st.statusText.c_str());
            if (ImGui::SmallButton("Retry"))
                RetryInit();
        }
        else if (st.warpedFrames > 0)
        {
            if (st.detectedFgMultiplier > 1)
            {
                Reflex2StatusTextWrapped(menuScale, "Active - %ux%u (FG %ux%s%s) | %llu warped / %llu skipped",
                                         st.outputWidth, st.outputHeight, st.detectedFgMultiplier,
                                         st.hudlessActive ? ", HUD-less" : "", st.gunMaskActive ? ", gun mask" : "",
                                         static_cast<unsigned long long>(st.warpedFrames),
                                         static_cast<unsigned long long>(st.skippedFrames));
            }
            else
            {
                Reflex2StatusTextWrapped(menuScale, "Active - %ux%u (%s%s) | %llu warped / %llu skipped",
                                         st.outputWidth, st.outputHeight, st.hudlessActive ? "HUD-less" : "base",
                                         st.gunMaskActive ? ", gun mask" : "",
                                         static_cast<unsigned long long>(st.warpedFrames),
                                         static_cast<unsigned long long>(st.skippedFrames));
            }
            if (st.nativeTurnLatencyMs > 0.1f)
                ImGui::TextDisabled("Turn-to-GPU: %.1f ms (native %.1f ms)", st.turnLatencyMs, st.nativeTurnLatencyMs);
            Reflex2StatusTextDisabledWrapped(
                menuScale, "Sens: %.4f H (%s) / %.4f V (%s) deg/cnt | Last: %.2f, %.2f deg", st.measuredYawDegPerCount,
                st.yawTrusted ? "locked" : "calibrating", st.measuredPitchDegPerCount,
                st.pitchTrusted ? "locked" : "calibrating", st.lastYawDeltaDeg, st.lastPitchDeltaDeg);
            if (st.pausedReason == reflex2::WarpPauseReason::NoPresentMarkers ||
                st.pausedReason == reflex2::WarpPauseReason::NoDepthBuffer ||
                st.pausedReason == reflex2::WarpPauseReason::CalibratingSensitivity ||
                st.pausedReason == reflex2::WarpPauseReason::NoLiveMouse)
            {
                drawPauseReason(st);
            }
        }
        else if (st.pausedReason == reflex2::WarpPauseReason::NoPresentMarkers ||
                 st.pausedReason == reflex2::WarpPauseReason::NoDepthBuffer ||
                 st.pausedReason == reflex2::WarpPauseReason::CalibratingSensitivity ||
                 st.pausedReason == reflex2::WarpPauseReason::NoLiveMouse ||
                 st.pausedReason == reflex2::WarpPauseReason::CameraStillDuringMouse)
        {
            drawPauseReason(st);
            Reflex2StatusTextDisabledWrapped(menuScale, "Skipped: %llu",
                                             static_cast<unsigned long long>(st.skippedFrames));
        }
        else
        {
            Reflex2StatusTextWrapped(menuScale, "Waiting for Streamline camera and depth (skipped: %llu).",
                                     static_cast<unsigned long long>(st.skippedFrames));
        }

        const bool disableEnableToggle = !runtimeAvailable && !enabled;
        ImGui::BeginDisabled(disableEnableToggle);
        if (checkboxWrapped("Enable Frame Warp", &enabled, toggleWidth, disableEnableToggle))
        {
            config->Reflex2FrameWarp = enabled;
            SetFrameWarpEnabledHint(enabled);
            if (!enabled)
                OptiInput::RestoreReflex2OriginalMouseRegistration();
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Runs NVIDIA Reflex 2 Frame Warp (nvngx_latewarp.dll) in-place before Present.\n"
                              "Enable in OptiScaler.ini ([Reflex2] FrameWarp=true) before launch if Streamline was "
                              "not hooked at startup.");

        const bool disableControls = !runtimeAvailable;
        ImGui::BeginDisabled(disableControls);

        bool autoSens = config->Reflex2AutoSensitivity.value_or_default();
        ImGui::SameLine(toggleRight);
        if (checkboxWrapped("Auto Sensitivity", &autoSens, toggleWidth, disableControls))
            config->Reflex2AutoSensitivity = autoSens;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Measure mouse degrees-per-count from camera motion.");

        bool pauseMenu = config->Reflex2SkipWhenCameraStill.value_or_default();
        if (checkboxWrapped("Pause in Menus", &pauseMenu, toggleWidth, disableControls))
            config->Reflex2SkipWhenCameraStill = pauseMenu;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Pause warping when mouse moves while camera stays still.");

        bool useHudless = config->Reflex2UseHudless.value_or_default();
        ImGui::SameLine(toggleRight);
        if (checkboxWrapped("Preserve HUD (HUD-less)", &useHudless, toggleWidth, disableControls))
            config->Reflex2UseHudless = useHudless;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Separate static HUD from Streamline HUD-less buffers so crosshairs and UI do not warp.");

        const bool nonDlssgFgOutput = state.activeFgOutput == FGOutput::XeFG || state.activeFgOutput == FGOutput::FSRFG;
        const bool optiInterceptsDlssg = state.activeFgInput == FGInput::DLSSG;
        const bool canSuppressFg = Reflex2ExternalPolicy::CanSuppressFgFor1xHudless(
            state.externalFrameGeneration, nonDlssgFgOutput, optiInterceptsDlssg);
        const bool disableSuppressFg = disableControls || !canSuppressFg;
        bool forceHudless1x = config->Reflex2ForceHudlessIn1x.value_or_default();
        ImGui::BeginDisabled(disableSuppressFg);
        if (checkboxWrapped("1x HUD-less (Suppress FG)", &forceHudless1x, toggleWidth, disableSuppressFg))
            config->Reflex2ForceHudlessIn1x = forceHudless1x;
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        {
            if (state.externalFrameGeneration)
                ImGui::SetTooltip("Unavailable in External FG mode: OptiScaler does not rewrite DLSS-G options.");
            else if (nonDlssgFgOutput || optiInterceptsDlssg)
                ImGui::SetTooltip("Unavailable when OptiScaler routes DLSS-G to XeFG or FSR FG.");
            else
                ImGui::SetTooltip("Keep DLSS FG on in-game while suppressing frame generation so the game continues "
                                  "submitting HUD-less frames for locked HUD in 1x mode. Uncheck to use FG normally.");
        }

        bool edgeBlur = config->Reflex2EdgeBlur.value_or_default();
        ImGui::SameLine(toggleRight);
        if (checkboxWrapped("Edge Blur", &edgeBlur, toggleWidth, disableControls))
            config->Reflex2EdgeBlur = edgeBlur;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Soften exposed/inpainted strips at the screen edges during fast turns.");

        if (state.externalFrameGeneration && runtimeAvailable)
        {
            Reflex2StatusTextDisabledWrapped(
                menuScale, "Note: Only '1x HUD-less (Suppress FG)' is unavailable in External FG mode.");
        }

        ImGui::SetNextItemWidth(sliderWidth);
        if (float lr = config->Reflex2LatencyReduction.value_or_default();
            ImGui::SliderFloat("Latency Reduction", &lr, 0.0f, 1.0f, "%.2f"))
            config->Reflex2LatencyReduction = lr;

        ImGui::SetNextItemWidth(sliderWidth);
        float delayMs = config->Reflex2InputDelayMs.value_or_default();
        if (ImGui::SliderFloat("Input Delay", &delayMs, 0.0f, 30.0f, "%.0f ms"))
            config->Reflex2InputDelayMs = delayMs;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Add artificial mouse sample delay to reduce edge smearing and camera floatiness.");
        if (delayMs > 0.5f && st.lastAnchorAgeMs > 0.1f)
        {
            const float headroomMs = st.lastAnchorAgeMs - delayMs;
            if (headroomMs <= 0.5f)
            {
                const auto textColor = ImGui::GetStyleColorVec4(ImGuiCol_Text);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(textColor.x, textColor.y * 0.8f, 0.0f, textColor.w));
                Reflex2StatusTextWrapped(menuScale, "Delay >= %.1f ms anchor age (warp idle)", st.lastAnchorAgeMs);
                ImGui::PopStyleColor();
            }
            else
            {
                Reflex2StatusTextDisabledWrapped(menuScale, "Warp headroom: %.1f ms (anchor age %.1f ms)", headroomMs,
                                                 st.lastAnchorAgeMs);
            }
        }

        ImGui::SetNextItemWidth(sliderWidth);
        if (float gunDist = config->Reflex2GunMaskDistanceMeters.value_or_default();
            ImGui::SliderFloat("Gun Mask Depth", &gunDist, 0.0f, 2.0f, "%.2f m"))
            config->Reflex2GunMaskDistanceMeters = gunDist;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Exclude first-person weapons/hands nearer than this distance (0 disables). Increase "
                              "for long rifle barrels.");

        ImGui::SetNextItemWidth(sliderWidth);
        if (float overscanPct = config->Reflex2OverscanZoomIn.value_or_default() * 100.0f;
            ImGui::SliderFloat("Edge Overscan", &overscanPct, 0.0f, 15.0f, "%.0f%%"))
            config->Reflex2OverscanZoomIn = overscanPct * 0.01f;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Slightly zooms in the aimed view so Frame Warp pulls real rendered pixels from "
                              "the outer margin instead of smearing edges (0%% = off). With 1x HUD-less enabled, "
                              "the HUD stays un-zoomed. Bump in-game FOV slightly to compensate.");

        ImGui::SetNextItemWidth(sliderWidth);
        if (float maxAng = config->Reflex2MaxAngleDeg.value_or_default();
            ImGui::SliderFloat("Max Warp Angle", &maxAng, 2.0f, 30.0f, "%.1f deg"))
            config->Reflex2MaxAngleDeg = maxAng;

        if (ImGui::TreeNode("Advanced / Debug"))
        {
            static constexpr const char* kTimingItems[] = { "Auto", "Original (Burst)", "Spaced (Live)" };
            int timingMode = config->Reflex2FgTimingMode.value_or_default();
            if (timingMode < 0 || timingMode > 2)
                timingMode = 0;
            ImGui::SetNextItemWidth(sliderWidth);
            if (ImGui::Combo("FG Timing Mode", &timingMode, kTimingItems, IM_ARRAYSIZE(kTimingItems)))
                config->Reflex2FgTimingMode = timingMode;

            ImGui::SetNextItemWidth(sliderWidth);
            if (float blurStr = config->Reflex2EdgeBlurStrength.value_or_default();
                ImGui::SliderFloat("Edge Blur Strength", &blurStr, 0.1f, 1.5f, "%.2f"))
                config->Reflex2EdgeBlurStrength = blurStr;

            ImGui::SetNextItemWidth(sliderWidth);
            ImGui::SliderFloat("Zoom Out (Debug)", &g_debugZoomOut, 0.0f, 1.0f, "%.2f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Widens the aimed FOV inside Latewarp so warped frame edges are visible.\n"
                                  "For inspection only; resets to 0 on restart.");

            Reflex2StatusTextDisabledWrapped(menuScale,
                                             "Bind a quick toggle hotkey under Keybinds -> Reflex 2 Frame Warp.");
            ImGui::TreePop();
        }
        ImGui::EndDisabled();
    }
}

void BeginNgxShutdown()
{
    g_ngxShuttingDown.store(true, std::memory_order_release);
    Shutdown();
}

void EndNgxShutdown() { g_ngxShuttingDown.store(false, std::memory_order_release); }

void Shutdown()
{
    {
        std::scoped_lock lock(g_bridgeMutex);
        g_engineInitialized.store(false, std::memory_order_release);
        engine().shutdown();
        g_ngxAllocateParams = nullptr;
        g_ngxDestroyParams = nullptr;
        g_ngxCreateFeature = nullptr;
        g_ngxEvaluateFeature = nullptr;
        g_ngxReleaseFeature = nullptr;
        g_initAttempted.store(false, std::memory_order_release);
        g_waitingForNgx.store(false, std::memory_order_release);
        g_loggedWaitingForNgx = false;
        g_loggedFirstWarp = false;
        g_loggedFirstCamera = false;
        g_loggedFirstDepth = false;
        g_loggedFirstHudless = false;
        g_loggedFirstMouse = false;
        g_loggedFirstSimStart = false;
        g_loggedFirstPresentStart = false;
        g_mouseEvents.store(0, std::memory_order_relaxed);
        g_arrivedMouseEvents.store(0, std::memory_order_relaxed);
        g_lastStatsLogTickMs = 0;
        g_debugZoomOut = 0.0f;
    }
    OptiInput::RestoreReflex2OriginalMouseRegistration();
}

} // namespace Reflex2Bridge
