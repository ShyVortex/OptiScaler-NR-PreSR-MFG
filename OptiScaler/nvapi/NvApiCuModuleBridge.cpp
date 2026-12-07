#include "pch.h"
#include "NvApiCuModuleBridge.h"

#include "Config.h"
#include "State.h"
#include <misc/IdentifyGpu.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace NvApiCuModuleBridge
{
namespace
{

// ---- vkd3d-proton COM extension interfaces (matches vkd3d-proton_interfaces.h) ----
namespace Vkd3d
{

enum D3D12_VK_EXTENSION : uint32_t
{
    D3D12_VK_OPACITY_MICROMAP = 0x0,
    D3D12_VK_NVX_BINARY_IMPORT = 0x1,
    D3D12_VK_NVX_IMAGE_VIEW_HANDLE = 0x2,
    D3D12_VK_NV_LOW_LATENCY_2 = 0x3,
    D3D12_VK_NV_OPTICAL_FLOW = 0x4
};

struct D3D12_CUBIN_DATA_HANDLE
{
    uint64_t vkCuFunction;
    uint64_t vkCuModule;
    UINT32 blockX;
    UINT32 blockY;
    UINT32 blockZ;
};

struct D3D12_UAV_INFO
{
    UINT32 version;
    UINT32 surfaceHandle;
    UINT64 gpuVAStart;
    UINT64 gpuVASize;
};

MIDL_INTERFACE("11ea7a1a-0f6a-49bf-b612-3e30f8e201dd")
ID3D12DeviceExt : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE GetVulkanHandles(void* vk_instance, void* vk_physical_device,
                                                       void* vk_device) = 0;
    virtual BOOL STDMETHODCALLTYPE GetExtensionSupport(D3D12_VK_EXTENSION extension) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateCubinComputeShaderWithName(
        const void* cubin_data, UINT32 cubin_size, UINT32 block_x, UINT32 block_y, UINT32 block_z,
        const char* shader_name, D3D12_CUBIN_DATA_HANDLE** handle) = 0;
    virtual HRESULT STDMETHODCALLTYPE DestroyCubinComputeShader(D3D12_CUBIN_DATA_HANDLE * handle) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCudaTextureObject(D3D12_CPU_DESCRIPTOR_HANDLE srv_handle,
                                                           D3D12_CPU_DESCRIPTOR_HANDLE sampler_handle,
                                                           UINT32 * cuda_texture_handle) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCudaSurfaceObject(D3D12_CPU_DESCRIPTOR_HANDLE uav_handle,
                                                           UINT32 * cuda_surface_handle) = 0;
    virtual HRESULT STDMETHODCALLTYPE CaptureUAVInfo(D3D12_UAV_INFO * uav_info) = 0;
};

MIDL_INTERFACE("77a86b09-2bea-4801-b89a-37648e104af1")
ID3D12GraphicsCommandListExt : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE GetVulkanHandle(void* pVkCommandBuffer) = 0;
    virtual HRESULT STDMETHODCALLTYPE LaunchCubinShader(D3D12_CUBIN_DATA_HANDLE * handle, UINT32 block_x,
                                                        UINT32 block_y, UINT32 block_z, const void* params,
                                                        UINT32 param_size) = 0;
};

MIDL_INTERFACE("d53b0028-afb4-4b65-a4f1-7b0daaa65b4f")
ID3D12GraphicsCommandListExt1 : public ID3D12GraphicsCommandListExt
{
    virtual HRESULT STDMETHODCALLTYPE LaunchCubinShaderEx(
        D3D12_CUBIN_DATA_HANDLE * handle, UINT32 block_x, UINT32 block_y, UINT32 block_z, UINT32 smem_size,
        const void* params, UINT32 param_size, const void* raw_params, UINT32 raw_params_count) = 0;
};

inline constexpr GUID kIID_ID3D12DeviceExt = {
    0x11ea7a1a, 0x0f6a, 0x49bf, { 0xb6, 0x12, 0x3e, 0x30, 0xf8, 0xe2, 0x01, 0xdd }
};
inline constexpr GUID kIID_ID3D12GraphicsCommandListExt = {
    0x77a86b09, 0x2bea, 0x4801, { 0xb8, 0x9a, 0x37, 0x64, 0x8e, 0x10, 0x4a, 0xf1 }
};
inline constexpr GUID kIID_ID3D12GraphicsCommandListExt1 = {
    0xd53b0028, 0xafb4, 0x4b65, { 0xa4, 0xf1, 0x7b, 0x0d, 0xaa, 0xa6, 0x5b, 0x4f }
};

} // namespace Vkd3d

struct CuModule
{
    std::vector<uint8_t> blob;
};

using PFN_CreateCubinWithName = NvAPI_Status(__stdcall*)(ID3D12Device*, const void*, NvU32, NvU32, NvU32, NvU32,
                                                         const char*, NVDX_ObjectHandle*);
using PFN_CreateCubinEx = NvAPI_Status(__stdcall*)(ID3D12Device*, const void*, NvU32, NvU32, NvU32, NvU32, NvU32,
                                                   const char*, NVDX_ObjectHandle*);
using PFN_CreateCubinExV2 = NvAPI_Status(__stdcall*)(CreateCubinShaderParamsV2*);
using PFN_DestroyCubin = NvAPI_Status(__stdcall*)(ID3D12Device*, NVDX_ObjectHandle);

PFN_CreateCubinWithName o_CreateCubinWithName = nullptr;
PFN_CreateCubinEx o_CreateCubinEx = nullptr;
PFN_CreateCubinExV2 o_CreateCubinExV2 = nullptr;
PFN_DestroyCubin o_DestroyCubin = nullptr;

std::atomic<uint32_t> g_swapchainImageCount { 0 };
std::atomic<bool> g_swapchainBoosted { false };
std::atomic<int> g_activeDlssgGeneratedFrames { 0 };

std::mutex g_retargetMutex;
std::unordered_map<NVDX_ObjectHandle, std::vector<uint8_t>> g_retargetedCubins;

std::mutex g_twinMutex;
std::vector<NvApiCuModulePolicy::ElfCubin> g_twins;
std::unordered_set<HMODULE> g_indexedTwinModules;
int g_twinsTargetSm = 0;

std::mutex g_launchMutex;
std::atomic<uint64_t> g_launchFailures { 0 };

// Failed launches repeat every frame: throttled through NvApiCuModulePolicy::ShouldLogLaunchFailure.
void LogLaunchFailure(const char* reason, NvU32 index, NvU32 numKernels, const CuKernelLaunchParams& k, bool ext1,
                      HRESULT hr)
{
    const uint64_t count = g_launchFailures.fetch_add(1, std::memory_order_relaxed) + 1;
    if (!NvApiCuModulePolicy::ShouldLogLaunchFailure(count))
        return;

    LOG_WARN("NvApiCuModuleBridge: kernel launch failed ({}): kernel {}/{}, grid {}x{}x{}, block {}x{}x{}, "
             "shared {} B, {} path, hr=0x{:X} (failure #{})",
             reason, index + 1, numKernels, k.gridDim.x, k.gridDim.y, k.gridDim.z, k.blockDim.x, k.blockDim.y,
             k.blockDim.z, k.dynSharedMemBytes, ext1 ? "LaunchCubinShaderEx" : "LaunchCubinShader",
             static_cast<uint32_t>(hr), count);
}

void KeepRetargeted(NVDX_ObjectHandle handle, std::vector<uint8_t>&& buf)
{
    if (!handle)
        return;
    std::scoped_lock lock(g_retargetMutex);
    g_retargetedCubins[handle] = std::move(buf);
}

void DropRetargeted(NVDX_ObjectHandle handle)
{
    if (!handle)
        return;
    std::scoped_lock lock(g_retargetMutex);
    g_retargetedCubins.erase(handle);
}

int GetEffectiveTargetSm()
{
    const auto gpu = IdentifyGpu::getPrimaryGpu();
    const uint32_t archId = static_cast<uint32_t>(gpu.nvidiaArchInfo.architecture_id);
    const uint32_t realArch = archId != 0 ? archId : static_cast<uint32_t>(gpu.nvidiaArchInfo.architecture);

    char envBuf[64] {};
    const DWORD envLen = GetEnvironmentVariableA("DXVK_NVAPI_CUBIN_RETARGET_SM", envBuf, sizeof(envBuf));
    const char* envVal = (envLen > 0 && envLen < sizeof(envBuf)) ? envBuf : nullptr;

    return NvApiCuModulePolicy::ResolveTargetSm(realArch, envVal);
}

void EnsureTwinsLoaded(int targetSm)
{
    std::scoped_lock lock(g_twinMutex);
    if (g_twinsTargetSm != targetSm)
    {
        g_twins.clear();
        g_indexedTwinModules.clear();
        g_twinsTargetSm = targetSm;
    }

    const char* candidates[] = { "nvngx_dlssg.dll", "nvngx_dlss.dll" };
    for (const char* modName : candidates)
    {
        HMODULE hMod = GetModuleHandleA(modName);
        if (!hMod || g_indexedTwinModules.contains(hMod))
            continue;

        g_indexedTwinModules.insert(hMod);

        char path[MAX_PATH] {};
        if (!GetModuleFileNameA(hMod, path, MAX_PATH))
            continue;

        FILE* fp = std::fopen(path, "rb");
        if (!fp)
            continue;

        std::fseek(fp, 0, SEEK_END);
        const long len = std::ftell(fp);
        std::fseek(fp, 0, SEEK_SET);

        std::vector<uint8_t> file;
        if (len > 0)
        {
            file.resize(static_cast<size_t>(len));
            if (std::fread(file.data(), 1, file.size(), fp) != file.size())
                file.clear();
        }
        std::fclose(fp);

        if (!file.empty())
        {
            const size_t found =
                NvApiCuModulePolicy::IndexCubinsFromBuffer(file.data(), file.size(), targetSm, g_twins);
            if (found > 0)
                LOG_INFO("NvApiCuModuleBridge: indexed {} sm_{} cubin twins from {}", found, targetSm, path);
        }
    }
}

bool RewriteCubinIfNeeded(const void* data, size_t size, std::vector<uint8_t>& outBuf)
{
    const int targetSm = GetEffectiveTargetSm();
    if (targetSm < 10 || targetSm > 99 || !data || size < 16)
        return false;

    uint32_t patchedEntries = 0;
    if (NvApiCuModulePolicy::RetargetFatbin(data, size, targetSm, outBuf, &patchedEntries))
    {
        static std::atomic<uint32_t> loggedFatbins { 0 };
        if (loggedFatbins.fetch_add(1) < 8)
            LOG_INFO("NvApiCuModuleBridge: retargeted {} PTX fatbin entry(ies) -> sm_{}", patchedEntries, targetSm);
        return true;
    }

    // Only load twin modules from disk when an incoming raw CUDA ELF actually targets a newer SM.
    NvApiCuModulePolicy::ElfCubin incoming;
    if (!NvApiCuModulePolicy::ParseElfCubin(static_cast<const uint8_t*>(data), size, incoming) ||
        static_cast<int>(incoming.sm) <= targetSm)
    {
        return false;
    }

    EnsureTwinsLoaded(targetSm);
    std::string kernelName;
    std::scoped_lock lock(g_twinMutex);
    if (NvApiCuModulePolicy::SubstituteCubinTwin(data, size, targetSm, g_twins, outBuf, &kernelName))
    {
        static std::atomic<uint32_t> loggedTwins { 0 };
        if (loggedTwins.fetch_add(1) < 8)
            LOG_INFO("NvApiCuModuleBridge: substituted sm_{} ELF cubin twin for '{}'", targetSm, kernelName);
        return true;
    }

    return false;
}

std::atomic<int> g_vkd3dNvidiaCache { -1 };

bool IsVkd3dNvidiaEnvironment()
{
    const int cached = g_vkd3dNvidiaCache.load(std::memory_order_relaxed);
    if (cached >= 0)
        return cached != 0;

    const auto gpu = IdentifyGpu::getPrimaryGpu();
    const bool ok = (State::Instance().isRunningOnLinux || gpu.usesVkd3dProton) && gpu.vendorId == VendorId::Nvidia;
    g_vkd3dNvidiaCache.store(ok ? 1 : 0, std::memory_order_relaxed);
    return ok;
}

Vkd3d::ID3D12DeviceExt* QueryVkd3dDeviceExt(ID3D12Device* pDevice)
{
    if (!pDevice)
        return nullptr;

    Vkd3d::ID3D12DeviceExt* ext = nullptr;
    if (FAILED(pDevice->QueryInterface(Vkd3d::kIID_ID3D12DeviceExt, reinterpret_cast<void**>(&ext))) || !ext)
        return nullptr;

    if (!ext->GetExtensionSupport(Vkd3d::D3D12_VK_NVX_BINARY_IMPORT))
    {
        ext->Release();
        return nullptr;
    }

    return ext;
}

// ---- NVAPI D3D12 CUDA-module bridge entry points ----

NvAPI_Status __stdcall hkNvAPI_D3D12_CreateCuModule(ID3D12Device* pDevice, const void* pBlob, NvU32 size,
                                                    NVDX_ObjectHandle* phModule)
{
    if (!IsVkd3dNvidiaEnvironment())
        return NVAPI_NO_IMPLEMENTATION;

    // DLSS-G 310.9 probes CreateCuModule with null pointers and expects NVAPI_INVALID_POINTER (-14)
    // as confirmation that the CUDA-module API is supported.
    if (!pBlob || !phModule)
        return NVAPI_INVALID_POINTER;

    if (!pDevice || size == 0)
        return NVAPI_INVALID_ARGUMENT;

    auto* devExt = QueryVkd3dDeviceExt(pDevice);
    if (!devExt)
    {
        static std::atomic<bool> logged { false };
        if (!logged.exchange(true))
            LOG_WARN("NvApiCuModuleBridge: CreateCuModule: the D3D12 device has no vkd3d-proton ID3D12DeviceExt with "
                     "VK_NVX_binary_import; DLSS-G cannot create its CUDA modules (update vkd3d-proton / Proton)");
        return NVAPI_NO_IMPLEMENTATION;
    }
    devExt->Release();

    const auto* bytes = static_cast<const uint8_t*>(pBlob);
    auto* mod = new (std::nothrow) CuModule { std::vector<uint8_t>(bytes, bytes + size) };
    if (!mod)
        return NVAPI_OUT_OF_MEMORY;

    *phModule = reinterpret_cast<NVDX_ObjectHandle>(mod);
    return NVAPI_OK;
}

NvAPI_Status __stdcall hkNvAPI_D3D12_CreateCuFunction(ID3D12Device* pDevice, NVDX_ObjectHandle hModule,
                                                      const char* pName, NVDX_ObjectHandle* phFunction)
{
    if (!pName || !phFunction)
        return NVAPI_INVALID_POINTER;

    if (!pDevice || !hModule)
        return NVAPI_INVALID_ARGUMENT;

    auto* devExt = QueryVkd3dDeviceExt(pDevice);
    if (!devExt)
        return NVAPI_NO_IMPLEMENTATION;

    auto* mod = reinterpret_cast<CuModule*>(hModule);
    const void* blobData = mod->blob.data();
    UINT32 blobSize = static_cast<UINT32>(mod->blob.size());

    std::vector<uint8_t> rewritten;
    const bool didRewrite = RewriteCubinIfNeeded(blobData, blobSize, rewritten);
    if (didRewrite)
    {
        blobData = rewritten.data();
        blobSize = static_cast<UINT32>(rewritten.size());
    }

    Vkd3d::D3D12_CUBIN_DATA_HANDLE* cubinHandle = nullptr;
    const HRESULT hr = devExt->CreateCubinComputeShaderWithName(blobData, blobSize, 1, 1, 1, pName, &cubinHandle);
    devExt->Release();

    if (FAILED(hr) || !cubinHandle)
    {
        LOG_WARN("NvApiCuModuleBridge: CreateCuFunction '{}' failed (hr=0x{:X}, size={}, rewritten={})", pName,
                 static_cast<uint32_t>(hr), blobSize, didRewrite);
        return (hr == E_NOTIMPL) ? NVAPI_NO_IMPLEMENTATION : NVAPI_ERROR;
    }

    auto outHandle = reinterpret_cast<NVDX_ObjectHandle>(cubinHandle);
    if (didRewrite)
        KeepRetargeted(outHandle, std::move(rewritten));

    *phFunction = outHandle;
    return NVAPI_OK;
}

NvAPI_Status __stdcall hkNvAPI_D3D12_LaunchCuKernelChain(ID3D12GraphicsCommandList* pCommandList,
                                                         const CuKernelLaunchParams* pKernels, NvU32 numKernels)
{
    if (!IsVkd3dNvidiaEnvironment())
        return NVAPI_NO_IMPLEMENTATION;

    // Capability probe: real NVIDIA driver returns NVAPI_INVALID_POINTER (-14).
    if (!pKernels || numKernels == 0)
        return NVAPI_INVALID_POINTER;

    if (!pCommandList)
        return NVAPI_INVALID_ARGUMENT;

    Vkd3d::ID3D12GraphicsCommandListExt1* cmdExt1 = nullptr;
    Vkd3d::ID3D12GraphicsCommandListExt* cmdExt = nullptr;

    if (SUCCEEDED(pCommandList->QueryInterface(Vkd3d::kIID_ID3D12GraphicsCommandListExt1,
                                               reinterpret_cast<void**>(&cmdExt1))) &&
        cmdExt1)
    {
        cmdExt = cmdExt1;
    }
    else if (FAILED(pCommandList->QueryInterface(Vkd3d::kIID_ID3D12GraphicsCommandListExt,
                                                 reinterpret_cast<void**>(&cmdExt))) ||
             !cmdExt)
    {
        static std::atomic<bool> logged { false };
        if (!logged.exchange(true))
            LOG_WARN("NvApiCuModuleBridge: LaunchCuKernelChain: the command list has no vkd3d-proton "
                     "ID3D12GraphicsCommandListExt(1); DLSS-G kernels cannot run");
        return NVAPI_NO_IMPLEMENTATION;
    }

    NvAPI_Status status = NVAPI_OK;
    {
        std::scoped_lock lock(g_launchMutex);
        for (NvU32 i = 0; i < numKernels; ++i)
        {
            const auto& k = pKernels[i];
            auto* handle = reinterpret_cast<Vkd3d::D3D12_CUBIN_DATA_HANDLE*>(k.hFunction);
            if (!handle)
            {
                LogLaunchFailure("null function handle", i, numKernels, k, cmdExt1 != nullptr, E_INVALIDARG);
                status = NVAPI_INVALID_ARGUMENT;
                break;
            }

            if (!cmdExt1 && k.dynSharedMemBytes != 0)
            {
                LogLaunchFailure("dynamic shared memory needs ID3D12GraphicsCommandListExt1", i, numKernels, k, false,
                                 E_NOTIMPL);
                status = NVAPI_NO_IMPLEMENTATION;
                break;
            }

            handle->blockX = k.blockDim.x;
            handle->blockY = k.blockDim.y;
            handle->blockZ = k.blockDim.z;

            HRESULT hr = E_FAIL;
            if (cmdExt1)
            {
                hr = cmdExt1->LaunchCubinShaderEx(handle, k.gridDim.x, k.gridDim.y, k.gridDim.z, k.dynSharedMemBytes,
                                                  k.pParams, k.paramSize, nullptr, 0);
            }
            else
            {
                hr = cmdExt->LaunchCubinShader(handle, k.gridDim.x, k.gridDim.y, k.gridDim.z, k.pParams, k.paramSize);
            }

            if (FAILED(hr))
            {
                LogLaunchFailure("vkd3d-proton refused the launch", i, numKernels, k, cmdExt1 != nullptr, hr);
                status = (hr == E_NOTIMPL) ? NVAPI_NO_IMPLEMENTATION : NVAPI_ERROR;
                break;
            }
        }
    }

    cmdExt->Release();
    return status;
}

NvAPI_Status __stdcall hkNvAPI_D3D12_LaunchCuKernelChainEx(ID3D12GraphicsCommandList* pCommandList,
                                                           const CuKernelLaunchParamsEx* pKernels, NvU32 numKernels)
{
    if (!IsVkd3dNvidiaEnvironment())
        return NVAPI_NO_IMPLEMENTATION;

    if (!pKernels || numKernels == 0)
        return NVAPI_INVALID_POINTER;

    if (!pCommandList)
        return NVAPI_INVALID_ARGUMENT;

    std::vector<CuKernelLaunchParams> flat(numKernels);
    for (NvU32 i = 0; i < numKernels; ++i)
    {
        if (pKernels[i].kernelParams != nullptr)
            return NVAPI_NO_IMPLEMENTATION;

        flat[i] = CuKernelLaunchParams { pKernels[i].hFunction,         pKernels[i].gridDim, pKernels[i].blockDim,
                                         pKernels[i].dynSharedMemBytes, pKernels[i].pParams, pKernels[i].paramSize };
    }

    return hkNvAPI_D3D12_LaunchCuKernelChain(pCommandList, flat.data(), numKernels);
}

NvAPI_Status __stdcall hkNvAPI_D3D12_DestroyCuModule(ID3D12Device* pDevice, NVDX_ObjectHandle hModule)
{
    if (!pDevice || !hModule)
        return NVAPI_INVALID_ARGUMENT;

    delete reinterpret_cast<CuModule*>(hModule);
    return NVAPI_OK;
}

NvAPI_Status __stdcall hkNvAPI_D3D12_DestroyCuFunction(ID3D12Device* pDevice, NVDX_ObjectHandle hFunction)
{
    if (!pDevice || !hFunction)
        return NVAPI_INVALID_ARGUMENT;

    auto* devExt = QueryVkd3dDeviceExt(pDevice);
    if (!devExt)
        return NVAPI_NO_IMPLEMENTATION;

    const HRESULT hr = devExt->DestroyCubinComputeShader(reinterpret_cast<Vkd3d::D3D12_CUBIN_DATA_HANDLE*>(hFunction));
    devExt->Release();
    DropRetargeted(hFunction);

    return SUCCEEDED(hr) ? NVAPI_OK : NVAPI_ERROR;
}

// ---- Cubin shader retarget wrappers (for legacy CreateCubinComputeShader* fallback paths) ----

NvAPI_Status __stdcall hkNvAPI_D3D12_CreateCubinComputeShaderWithName(ID3D12Device* pDevice, const void* pCubin,
                                                                      NvU32 size, NvU32 blockX, NvU32 blockY,
                                                                      NvU32 blockZ, const char* pShaderName,
                                                                      NVDX_ObjectHandle* phShader)
{
    if (!o_CreateCubinWithName)
        return NVAPI_NO_IMPLEMENTATION;

    std::vector<uint8_t> rewritten;
    const bool didRewrite = RewriteCubinIfNeeded(pCubin, size, rewritten);
    const void* dataPtr = didRewrite ? rewritten.data() : pCubin;
    const NvU32 dataSize = didRewrite ? static_cast<NvU32>(rewritten.size()) : size;

    const auto status =
        o_CreateCubinWithName(pDevice, dataPtr, dataSize, blockX, blockY, blockZ, pShaderName, phShader);
    if (status == NVAPI_OK && didRewrite && phShader && *phShader)
        KeepRetargeted(*phShader, std::move(rewritten));
    return status;
}

NvAPI_Status __stdcall hkNvAPI_D3D12_CreateCubinComputeShaderEx(ID3D12Device* pDevice, const void* pCubin, NvU32 size,
                                                                NvU32 blockX, NvU32 blockY, NvU32 blockZ,
                                                                NvU32 dynSharedMemBytes, const char* pShaderName,
                                                                NVDX_ObjectHandle* phShader)
{
    if (!o_CreateCubinEx)
        return NVAPI_NO_IMPLEMENTATION;

    std::vector<uint8_t> rewritten;
    const bool didRewrite = RewriteCubinIfNeeded(pCubin, size, rewritten);
    const void* dataPtr = didRewrite ? rewritten.data() : pCubin;
    const NvU32 dataSize = didRewrite ? static_cast<NvU32>(rewritten.size()) : size;

    const auto status =
        o_CreateCubinEx(pDevice, dataPtr, dataSize, blockX, blockY, blockZ, dynSharedMemBytes, pShaderName, phShader);
    if (status == NVAPI_OK && didRewrite && phShader && *phShader)
        KeepRetargeted(*phShader, std::move(rewritten));
    return status;
}

NvAPI_Status __stdcall hkNvAPI_D3D12_CreateCubinComputeShaderExV2(CreateCubinShaderParamsV2* pParams)
{
    if (!o_CreateCubinExV2)
        return NVAPI_NO_IMPLEMENTATION;
    if (!pParams || !pParams->pCubin || pParams->size == 0)
        return o_CreateCubinExV2(pParams);

    std::vector<uint8_t> rewritten;
    if (!RewriteCubinIfNeeded(pParams->pCubin, pParams->size, rewritten))
        return o_CreateCubinExV2(pParams);

    CreateCubinShaderParamsV2 local = *pParams;
    local.pCubin = rewritten.data();
    local.size = static_cast<NvU32>(rewritten.size());

    const auto status = o_CreateCubinExV2(&local);
    pParams->hShader = local.hShader;
    pParams->structSizeOut = local.structSizeOut;

    if (status == NVAPI_OK && local.hShader)
        KeepRetargeted(local.hShader, std::move(rewritten));
    return status;
}

NvAPI_Status __stdcall hkNvAPI_D3D12_DestroyCubinComputeShader(ID3D12Device* pDevice, NVDX_ObjectHandle hShader)
{
    if (!o_DestroyCubin)
        return NVAPI_NO_IMPLEMENTATION;
    const auto status = o_DestroyCubin(pDevice, hShader);
    if (status == NVAPI_OK)
        DropRetargeted(hShader);
    return status;
}

} // namespace

void* TryResolveInterface(unsigned int InterfaceId, PFN_NvApi_QueryInterface origQueryInterface)
{
    const bool isCuModule = NvApiCuModulePolicy::IsCuModuleInterfaceId(InterfaceId);
    const bool isCubin = !isCuModule && NvApiCuModulePolicy::IsCubinShaderInterfaceId(InterfaceId);
    if (!isCuModule && !isCubin)
        return nullptr;

    const auto gpu = IdentifyGpu::getPrimaryGpu();
    const bool onLinux = State::Instance().isRunningOnLinux;
    const bool usesVkd3d = gpu.usesVkd3dProton;
    const bool isNvidia = (gpu.vendorId == VendorId::Nvidia);
    if ((!onLinux && !usesVkd3d) || !isNvidia)
        return nullptr;

    if (!NvApiCuModulePolicy::BridgeAllowedByConfig(Config::Instance()->FGDLSSGLinuxCuModuleBridge.value_or_default()))
    {
        static std::atomic<bool> loggedOff { false };
        if (!loggedOff.exchange(true))
            LOG_INFO("NvApiCuModuleBridge: turned off by [DLSSG] LinuxCuModuleBridge=false; DLSS-G gets plain "
                     "dxvk-nvapi (no CuModule functions, no kernel retargeting)");
        return nullptr;
    }

    if (isCuModule)
    {
        void* realFunc = origQueryInterface ? origQueryInterface(InterfaceId) : nullptr;
        if (!NvApiCuModulePolicy::ShouldProvideCuModuleBridge(onLinux, usesVkd3d, isNvidia, realFunc))
            return nullptr;

        static std::atomic<bool> loggedBridge { false };
        if (!loggedBridge.exchange(true))
            LOG_INFO("NvApiCuModuleBridge: providing Linux/vkd3d-proton D3D12 CuModule bridge (target sm_{})",
                     GetEffectiveTargetSm());

        switch (InterfaceId)
        {
        case NvApiCuModulePolicy::kIdCreateCuModule:
            return reinterpret_cast<void*>(&hkNvAPI_D3D12_CreateCuModule);
        case NvApiCuModulePolicy::kIdCreateCuFunction:
            return reinterpret_cast<void*>(&hkNvAPI_D3D12_CreateCuFunction);
        case NvApiCuModulePolicy::kIdLaunchCuKernelChain:
            return reinterpret_cast<void*>(&hkNvAPI_D3D12_LaunchCuKernelChain);
        case NvApiCuModulePolicy::kIdLaunchCuKernelChainEx:
            return reinterpret_cast<void*>(&hkNvAPI_D3D12_LaunchCuKernelChainEx);
        case NvApiCuModulePolicy::kIdDestroyCuModule:
            return reinterpret_cast<void*>(&hkNvAPI_D3D12_DestroyCuModule);
        case NvApiCuModulePolicy::kIdDestroyCuFunction:
            return reinterpret_cast<void*>(&hkNvAPI_D3D12_DestroyCuFunction);
        default:
            return nullptr;
        }
    }

    if (isCubin)
    {
        void* realFunc = origQueryInterface ? origQueryInterface(InterfaceId) : nullptr;
        const int targetSm = GetEffectiveTargetSm();
        if (!NvApiCuModulePolicy::ShouldWrapCubinShaders(onLinux, usesVkd3d, isNvidia, targetSm, realFunc))
            return nullptr;

        switch (InterfaceId)
        {
        case NvApiCuModulePolicy::kIdCreateCubinComputeShaderWithName:
            o_CreateCubinWithName = reinterpret_cast<PFN_CreateCubinWithName>(realFunc);
            return reinterpret_cast<void*>(&hkNvAPI_D3D12_CreateCubinComputeShaderWithName);
        case NvApiCuModulePolicy::kIdCreateCubinComputeShaderEx:
            o_CreateCubinEx = reinterpret_cast<PFN_CreateCubinEx>(realFunc);
            return reinterpret_cast<void*>(&hkNvAPI_D3D12_CreateCubinComputeShaderEx);
        case NvApiCuModulePolicy::kIdCreateCubinComputeShaderExV2:
            o_CreateCubinExV2 = reinterpret_cast<PFN_CreateCubinExV2>(realFunc);
            return reinterpret_cast<void*>(&hkNvAPI_D3D12_CreateCubinComputeShaderExV2);
        case NvApiCuModulePolicy::kIdDestroyCubinComputeShader:
            o_DestroyCubin = reinterpret_cast<PFN_DestroyCubin>(realFunc);
            return reinterpret_cast<void*>(&hkNvAPI_D3D12_DestroyCubinComputeShader);
        default:
            return nullptr;
        }
    }

    return nullptr;
}

void NoteActiveDlssgGeneratedFrames(int generatedFrames)
{
    g_activeDlssgGeneratedFrames.store(generatedFrames > 0 ? generatedFrames : 0, std::memory_order_relaxed);
}

int GetActiveDlssgGeneratedFrames() { return g_activeDlssgGeneratedFrames.load(std::memory_order_relaxed); }

void NoteLinuxSwapchainImages(uint32_t imageCount, bool boosted)
{
    g_swapchainImageCount.store(imageCount, std::memory_order_relaxed);
    g_swapchainBoosted.store(boosted, std::memory_order_relaxed);
}

void GetLinuxSwapchainStatus(uint32_t& outImageCount, bool& outBoosted)
{
    outImageCount = g_swapchainImageCount.load(std::memory_order_relaxed);
    outBoosted = g_swapchainBoosted.load(std::memory_order_relaxed);
}

} // namespace NvApiCuModuleBridge
