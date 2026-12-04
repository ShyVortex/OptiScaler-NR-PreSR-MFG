#pragma once

// FGHooks hooks the present of the FG swapchain's class through its vtable, so every swapchain of that class reaches
// FGHooks::FGPresent, not only the registered one (State::currentFGSwapchain). With XeFG the typical case is a game
// that creates a new swapchain without releasing the old one (FGHooks::CreateSwapChain logs it): the old XeFG
// swapchain keeps presenting through the same hook. Its presents must not drive OptiScaler's FG work: they counted as
// FG frames, dispatched XeFG a second time, ran the FPS limiter sleep again and took the V-Sync override.
// Upstream wilsjo2 f590c707; FG-XEFG-FOREIGN-SWAPCHAIN-PRESENT.md.
//
// "Other swapchain" means another COM object, never another pointer: the registered swapchain can present through
// another of its interface pointers. In Lost Soul Aside (Streamline, XeMFG Source=Game) every present of the one XeFG
// swapchain arrived through a pointer that differed from the registered one, and a pointer comparison passed every
// frame through, so XeFG never generated a frame.
//
// XeFG's own internal presents are caught earlier by _skipPresent / _skipPresent1 and never reach this check.
namespace FgForeignPresentPolicy
{
// The last presenting pointer found to be the registered swapchain under another interface.
struct AliasCache
{
    const void* registered = nullptr;
    const void* alias = nullptr;
};

// queryIdentity(pointer) returns the object's COM identity (its IUnknown pointer), or nullptr if the query fails.
// It runs only when the pointers differ and the pair is not the cached alias. A failed query never matches.
template <typename QueryIdentity>
bool SameObject(const void* presenting, const void* registered, AliasCache& cache, QueryIdentity&& queryIdentity,
                bool* newAlias = nullptr)
{
    if (newAlias != nullptr)
        *newAlias = false;

    if (presenting == registered)
        return true;

    if (presenting == nullptr || registered == nullptr)
        return false;

    if (cache.registered == registered && cache.alias == presenting)
        return true;

    const void* presentingIdentity = queryIdentity(presenting);
    const void* registeredIdentity = queryIdentity(registered);
    if (presentingIdentity == nullptr || presentingIdentity != registeredIdentity)
        return false;

    cache.registered = registered;
    cache.alias = presenting;
    if (newAlias != nullptr)
        *newAlias = true;

    return true;
}

constexpr bool PassThrough(bool shuttingDown, bool xefgOutput, bool registeredSwapchain)
{
    return shuttingDown || (xefgOutput && !registeredSwapchain);
}
} // namespace FgForeignPresentPolicy
