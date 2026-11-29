// Frame pacing diagnostic: DCS's frame times on the render thread, and when ILARTS's own work ran, so the log
// can say whether DCS's long frames line up with it (FRAMEPACE lines, every 30 s from the hook).
#pragma once

#include <string>
#include <vector>

namespace lsodiag {

enum PaceKind {
    kPaceStep = 0,     // the hook's once-a-second step (Main thread)
    kPaceCarrier = 1,  // the hook's once-a-second carrier / camera / cue tick (Main thread)
    kPaceFrame = 2,    // the hook's whole per-frame callback (Main thread)
    kPaceRender = 3,   // the share's EndFrame work: copies and checks (render thread)
    kPaceRecheck = 4,  // the share's once-a-second render target checks (render thread)
    kPaceKinds = 5
};

struct PaceSpan {
    long long begin = 0, end = 0;  // QPC
};

void PaceFrame();               // render thread, EndFrame (render_callback.cpp): one frame's end time
void PaceBegin(int kind);       // the kind's own thread: its work starts
void PaceEnd(int kind);         // ... and ends
std::string PaceReport();       // the frames and the work since the last report ("" when too few frames); restarts

// The report's arithmetic (also the offline test's): frame end times in QPC ticks, oldest first, and each kind's
// spans in the same window.
std::string PaceAnalyze(const std::vector<long long>& ends, const std::vector<PaceSpan> (&work)[kPaceKinds], double ticksPerMs);

}  // namespace lsodiag
