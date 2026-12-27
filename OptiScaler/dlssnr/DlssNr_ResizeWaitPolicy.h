#pragma once
#include <cstdint>

// What a swapchain resize must wait for, per finished-picture slot.
//
// Only NR's own composition list touches the presented picture. The game's command list that fills a slot writes
// NR-owned textures only, so whether the game has reset it is irrelevant here: engines keep the last lists un-reset
// until their next use, and refusing the resize for that left Streamline without buffers (fork issue 73).
// Slot reuse, composition and teardown still need the producer closed (LateContext::Finished, ReadyToDestroy).
namespace DlssNr::ResizeWait
{
enum class Action
{
    None,          // nothing composed, or the composition has finished
    WaitForFence,  // composition submitted, still running
    DeviceRemoved, // the fence can no longer prove completion
};

// Arming a slot sets done == ready (the producer's own signal); composing raises done above ready; discarding an
// unsubmitted capture lowers it. A slot is never re-armed before its last composition finished.
inline bool Composed(uint64_t ready, uint64_t done) { return done > ready; }

inline Action For(uint64_t ready, uint64_t done, uint64_t completed)
{
    if (!Composed(ready, done))
        return Action::None;
    if (completed == UINT64_MAX)
        return Action::DeviceRemoved;
    return completed >= done ? Action::None : Action::WaitForFence;
}
} // namespace DlssNr::ResizeWait
