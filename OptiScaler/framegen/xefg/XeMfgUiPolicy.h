#pragma once

// "Force UI Recomposition" for XeMFG with Source=OptiScaler. Kept free of Windows headers so unit tests can include it.
//
// With Source=OptiScaler XeFG gets no hudless image, so it interpolates the HUD together with the scene, and the HUD
// flickers (more at low base FPS, where each generated frame covers more motion). XeFG recomposes the UI only from a
// hudless image (UI mode AUTO -> BACKBUFFER_HUDLESS) or a UI texture. Without the game's help the only hudless source
// is HUDFix, so forcing recomposition means: HUDFix captures the hudless image, and XeFG's UI composition is on. It
// only helps where HUDFix finds a hudless candidate; it is the closest XeFG gets to DLSS-G preset B.
//
// The forced values are volatile: the user's own [OptiFG] HUDFix and [XeFG] UIComposition are never saved over.

namespace XeMfgUiPolicy
{
enum class Block
{
    None,
    NotOptiScalerSource, // XeMFG is off this session, or Source=Game (the game tags its own hudless)
    HudfixDisabled,      // [OptiFG] DisableHUDFix or the game's DisableHudfix quirk (known HUDFix crashes)
    SwapchainInterop,    // D3D11 bridge: HUDFix never runs there, and its backbuffer tagging must stay
};

constexpr Block BlockReason(bool ownsSource, bool hudfixDisabled, bool swapchainInterop)
{
    if (!ownsSource)
        return Block::NotOptiScalerSource;
    if (hudfixDisabled)
        return Block::HudfixDisabled;
    if (swapchainInterop)
        return Block::SwapchainInterop;
    return Block::None;
}

constexpr bool ShouldForce(bool forceSetting, Block block) { return forceSetting && block == Block::None; }

// What to do this frame. Applied only on a change, so the user's values are touched once per toggle.
enum class Action
{
    None,
    Force,   // HUDFix and UI composition on (volatile)
    Restore, // back to the user's own values
};

constexpr Action Sync(bool wantForce, bool forced)
{
    if (wantForce == forced)
        return Action::None;
    return wantForce ? Action::Force : Action::Restore;
}

enum class HudlessStatus
{
    Off,
    Searching, // forced, but HUDFix has not found a hudless image yet: UI is not recomposed
    Captured,  // XeFG receives a hudless image and recomposes the UI
};

constexpr HudlessStatus Status(bool forced, bool usingHudless)
{
    if (!forced)
        return HudlessStatus::Off;
    return usingHudless ? HudlessStatus::Captured : HudlessStatus::Searching;
}
} // namespace XeMfgUiPolicy
