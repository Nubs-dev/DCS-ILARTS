// The ring of copies per shared target (share_protocol.h, v10): the state changes both sides make. One producer
// (ILARTS.dll, or share_selftest standing in for it) and one consumer (the viewer). Only atomic compare-exchange on
// the shared memory; nothing here waits.
#pragma once

#include "share_protocol.h"

namespace lsoshare {

// 5: the newest picture, one the viewer may be copying, and up to three copies DCS's GPU has not finished yet (it
// runs up to a few frames behind the render thread).
constexpr int kRing = 5;
static_assert(kRing == sizeof(Header::TargetRing::state) / sizeof(LONG), "Header::TargetRing holds kRing states");
enum : LONG { kBufFree = 0, kBufWriting = 1, kBufReady = 2, kBufReading = 3 };

// Producer: a new generation (new textures) - every copy free, none finished yet.
inline void RingReset(Header::TargetRing& r) {
    for (int k = 0; k < kRing; ++k) InterlockedExchange(&r.state[k], kBufFree);
    InterlockedExchange(&r.latest, -1);
}

// Producer: the buffer to copy into next, now marked writing; -1 = none (the GPU or the viewer still has them all:
// skip this frame). A free one first, else a ready one that is not the newest.
inline int RingClaim(Header::TargetRing& r) {
    const LONG latest = r.latest;
    for (LONG want : {kBufFree, kBufReady}) {
        for (int k = 0; k < kRing; ++k) {
            if (k == latest) continue;
            if (InterlockedCompareExchange(&r.state[k], kBufWriting, want) == want) return k;
        }
    }
    return -1;
}

// Producer: buffer k's copy has finished on the GPU: it is the newest picture.
inline void RingPublish(Header::TargetRing& r, int k) {
    InterlockedExchange(&r.state[k], kBufReady);
    InterlockedExchange(&r.latest, k);
}

// Producer: a copy that never finished (the target changed): free again.
inline void RingAbandon(Header::TargetRing& r, int k) { InterlockedCompareExchange(&r.state[k], kBufFree, kBufWriting); }

// Producer: a buffer the viewer has held for too long (it closed or hung mid-copy): ready again.
inline void RingReclaim(Header::TargetRing& r, int k) { InterlockedCompareExchange(&r.state[k], kBufReady, kBufReading); }

// Consumer: the newest finished copy, now marked reading; -1 = none, or DCS took it meanwhile (try again later).
inline int RingAcquire(Header::TargetRing& r) {
    const LONG k = r.latest;
    if (k < 0 || k >= kRing) return -1;
    return InterlockedCompareExchange(&r.state[k], kBufReading, kBufReady) == kBufReady ? k : -1;
}

// Consumer: its copy out of buffer k has finished on its GPU queue.
inline void RingRelease(Header::TargetRing& r, int k) { InterlockedCompareExchange(&r.state[k], kBufReady, kBufReading); }

}  // namespace lsoshare
