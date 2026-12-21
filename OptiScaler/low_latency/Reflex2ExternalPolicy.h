#pragma once

namespace Reflex2ExternalPolicy
{
constexpr bool ShouldObserveExternalApi(bool isD3D12, bool runtimeAvailable, bool frameWarpEnabled)
{
    return isD3D12 && runtimeAvailable && frameWarpEnabled;
}

constexpr bool CanSuppressFgFor1xHudless(bool externalFg, bool nonDlssgFgOutput, bool optiScalerInterceptsDlssgInput)
{
    return !externalFg && !nonDlssgFgOutput && !optiScalerInterceptsDlssgInput;
}
} // namespace Reflex2ExternalPolicy
