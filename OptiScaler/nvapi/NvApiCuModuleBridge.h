#pragma once

#include "NvApiTypes.h"
#include "NvApiCuModulePolicy.h"

#include <cstdint>

namespace NvApiCuModuleBridge
{

// Exact ABI mirrors of NVIDIA NVAPI D3D12 CUDA-module & Cubin-V2 parameter structs
// so this bridge compiles regardless of the pinned external/nvapi header version.
struct Dim3
{
    NvU32 x;
    NvU32 y;
    NvU32 z;
};

struct CuKernelLaunchParams
{
    NVDX_ObjectHandle hFunction;
    Dim3 gridDim;
    Dim3 blockDim;
    NvU32 dynSharedMemBytes;
    const void* pParams;
    NvU32 paramSize;
};

struct CuKernelLaunchParamsEx
{
    NVDX_ObjectHandle hFunction;
    Dim3 gridDim;
    Dim3 blockDim;
    NvU32 dynSharedMemBytes;
    const void* pParams;
    NvU32 paramSize;
    void** kernelParams;
};

struct CreateCubinShaderParamsV2
{
    size_t structSizeIn;
    size_t structSizeOut;
    ID3D12Device* pDevice;
    const void* pCubin;
    NvU32 size;
    NvU32 blockX;
    NvU32 blockY;
    NvU32 blockZ;
    NvU32 dynSharedMemBytes;
    const char* pShaderName;
    NvU32 flags;
    NVDX_ObjectHandle hShader;
};

// Called from NvApiHooks::hkNvAPI_QueryInterface (both External FG and normal modes).
// Returns a bridge/wrapper function pointer if InterfaceId is handled on Linux/vkd3d-proton,
// or nullptr if the caller should proceed with normal NVAPI dispatch.
void* TryResolveInterface(unsigned int InterfaceId, PFN_NvApi_QueryInterface origQueryInterface);

// Active DLSS-G generated frame count (1 = 2X .. 5 = 6X, 0 = FG inactive) reported from NGX evaluate/release.
void NoteActiveDlssgGeneratedFrames(int generatedFrames);
int GetActiveDlssgGeneratedFrames();

// Linux External MFG Vulkan swapchain image count telemetry (updated by Vulkan_Hooks).
void NoteLinuxSwapchainImages(uint32_t imageCount, bool boosted);
void GetLinuxSwapchainStatus(uint32_t& outImageCount, bool& outBoosted);

} // namespace NvApiCuModuleBridge
