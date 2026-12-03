#pragma once

// The NVIDIA driver's NGX core (_nvngx.dll / nvngx.dll) exports NVSDK_NGX_{D3D11,D3D12,VULKAN}_Shutdown1 with a
// second argument that the public SDK wrapper supplies: a pointer to a 32-bit word the driver writes during shutdown.
// Driver 580.196.07: Shutdown1 forwards its second argument as the 4th argument of the internal shutdown routine,
// which stores through it (`movl %eax, (%r14)`); the plain Shutdown passes the address of a zeroed local there.
// Calling Shutdown1(device) with one argument therefore lets the driver write 4 bytes wherever the second argument
// register happens to point (upstream wilsjo2 7cd3e6c4; SR-NGX-SHUTDOWN1-OUTPUT-ARGUMENT.md).
//
// Only the driver core has this form. A feature snippet's own export (nvngx_dlssnr.dll 310.8 / 310.9.16, used by
// DlssNr::CompatibilityRuntime) and the FG replacement DLLs take the device only: never route those through here.
namespace NgxDriverShutdown
{
template <typename Fn, typename Device> auto Call(Fn shutdown1, Device device)
{
    unsigned int shutdownState = 0;
    return shutdown1(device, &shutdownState);
}
} // namespace NgxDriverShutdown
