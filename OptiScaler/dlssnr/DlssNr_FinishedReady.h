#pragma once
#include <cstdint>

namespace DlssNr
{
// A producer's queued signal can itself depend on presentation completing first.
// Same-queue submission order is sufficient; cross-queue input must already be complete.
inline bool FinishedInputReady(bool sameQueue, uint64_t completed, uint64_t required)
{
    return completed != UINT64_MAX && (sameQueue || completed >= required);
}

// May a composition read a slot the game's command list filled?
//  finished: the list was reset or destroyed and all its executions completed.
//  orderedOnQueue: every execution so far went to the composing queue, so the writes run before the composition.
//    A later replay on that queue runs after it. Requiring the reset here left most frames without NR: engines keep
//    their lists for several frames, and the picture flickered (The Last of Us Part II, NR on 30 % of the frames).
//  compositionDone: the slot's own last composition finished, so its command allocator can be reset.
// Reusing or freeing a slot always needs `finished`.
inline bool ComposeInputReady(bool finished, bool orderedOnQueue, bool compositionDone)
{
    return finished || (orderedOnQueue && compositionDone);
}
} // namespace DlssNr
