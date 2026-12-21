#pragma once

#include <SysUtils.h>
#include "XeMfgSessionPolicy.h"
#include "XeMfgUiPolicy.h"
#include <string>

namespace XeMfgLoader
{
struct Status
{
    bool ModuleFound = false;           // libxess_fg.dll or igxess_fg.dll was located
    bool Patched = false;               // all required unlock patches applied
    bool Applied = false;               // alias for Patched
    unsigned int PatchesApplied = 0;    // count of applied patches (0..5)
    unsigned int PacingDetours = 0;     // count of active pacing detours (0 for native provider pacing)
    bool PacingInstalled = false;       // native provider multi-frame pacing active
    bool VerifiedPacing = false;        // true when native provider pacing verified
    bool PatchFailed = false;           // memory protection or write operation failed
    bool RollbackFailed = false;        // at least one original byte state could not be restored
    unsigned int ConfiguredCeiling = 3; // configured max frames (1..5)
    std::string ModuleVersion;          // file version of libxess_fg.dll
    std::string ErrorMessage;           // optional failure reason

    // Present telemetry from xefgSwapChainGetLastPresentStatus
    unsigned int LastFramesPresented = 0; // frames presented during last cycle
    int LastFrameGenResult = 0;           // xefg_swapchain_result_t (0 = SUCCESS)
    bool IsFrameGenEnabled = false;       // whether FG was enabled in swapchain
    bool HasPresentTelemetry = false;     // true once first status is captured
};

enum class Failure
{
    None,
    PatchFailed,
    RollbackFailed
};

Status LastStatus();
bool EnabledForSession();
// Why XeMFG is not running this session (None while EnabledForSession() is true); for the log and the menu only.
XeMfgSessionPolicy::OffReason SessionOffReason();
bool IsSourceOptiScaler();
inline bool SrEnabledForSession() { return EnabledForSession() && IsSourceOptiScaler(); }
inline bool AnyEnabledForSession() { return EnabledForSession(); }
inline bool IsEnabled() { return EnabledForSession(); }
bool Pending();

// "Force UI Recomposition" with Source=OptiScaler (XeMfgUiPolicy.h). Sync runs on the game thread once per frame
// (XeFG_Dx12::EvaluateState) and forces or restores HUDFix + XeFG UI composition only when the wanted state changes.
XeMfgUiPolicy::Block UiRecompositionBlock();
bool UiRecompositionForced();
void SyncUiRecomposition();

// Dynamic MFG (Source=OptiScaler, XeMfgDynamicPolicy.h). The controller runs on the game's present thread in
// XeFG_Dx12::Present; the target it last used is kept here for the menu.
bool DynamicForSession();
void NoteDynamicTarget(double targetFps, bool fromRefreshRate, bool fromCap);
double LastDynamicTarget();
bool LastDynamicTargetFromRefreshRate();
bool LastDynamicTargetFromCap();

// The generated frame ceiling the patches unlocked, or 1 when unpatched/stock
unsigned int UnlockedMax();

// Clamps or reports effective maximum given native capability
unsigned int EffectiveMax(unsigned int nativeMaximum = 1);

// The maximum reported to the game: EffectiveMax, lowered to [XeMFG] MaxInterpolatedFrames with Source=Game
// (XeMfgGameCeiling.h). The provider ceiling stays EffectiveMax.
unsigned int GameFacingMax(unsigned int nativeMaximum = 1);

// Applies the 5 unlock patches to libxess_fg.dll / igxess_fg.dll
void TryApply(HMODULE module = nullptr);

// Sets the ceiling dynamically, updating in-memory patch sites if already applied
void SetMaxGeneratedFrames(unsigned int maxFrames);

Failure LastFailure();

// Resets and nullifies cached pacing context pointer (no-op)
void ResetPacingContext();

// Cleanly shuts down XeMFG and rolls back all memory patches
void Shutdown();

// Records real-time presentation telemetry from xefgSwapChainGetLastPresentStatus
void RecordPresentStatus(unsigned int framesPresented, int frameGenResult, bool isFrameGenEnabled);

// Transactional memory patch test helper for automated unit tests
bool ApplyToMemory(uint8_t* baseAddress, size_t imageSize, unsigned int maxFrames, bool enablePacing,
                   Status& outStatus);
void RollbackMemory(uint8_t* baseAddress, Status& outStatus);

} // namespace XeMfgLoader
