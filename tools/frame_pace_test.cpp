// Offline test of src/frame_pace.cpp (no DCS):
//  1. PaceAnalyze on made-up frame times: 72 frames of 13.9 ms a "second" (1.02 s) with a pair of long frames once a second, the first during a
//     6 ms carrier tick, the second during an 8 ms hook step on the next frame; then the same frames with no work
//     (all "none"); then too few frames (no line).
//  2. The rings: PaceFrame / PaceBegin / PaceEnd from a "render" thread and this one, two PaceReport calls in a row
//     (the second covers only the frames after the first, starting with its last frame end).
//
//   frame_pace_test.exe
#include "../src/frame_pace.h"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

using namespace lsodiag;

int g_fail = 0;
void Check(bool ok, const char* what, const std::string& line = {}) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) {
        ++g_fail;
        if (!line.empty()) std::printf("     %s\n", line.c_str());
    }
}
bool Has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

int main() {
    const double tpm = 10000.0;  // ticks per ms (10 MHz, like QPC)
    // 1. 30 s at 13.9 ms, with a 20.9 ms and a 21.9 ms frame back to back once a second
    std::vector<long long> ends;
    std::vector<PaceSpan> work[kPaceKinds];
    long long t = 1000000;
    ends.push_back(t);
    for (int sec = 0; sec < 30; ++sec) {
        for (int f = 0; f < 72; ++f) {
            double ms = 13.9;
            if (f == 40) {
                ms = 20.9;  // the carrier tick: 6 ms of Main thread work in this frame
                work[kPaceCarrier].push_back({t + static_cast<long long>(5 * tpm), t + static_cast<long long>(11 * tpm)});
            } else if (f == 41) {
                ms = 21.9;  // the hook step on the next frame: 8 ms
                work[kPaceStep].push_back({t + static_cast<long long>(4 * tpm), t + static_cast<long long>(12 * tpm)});
            }
            // the per-frame callback: 0.2 ms each (under the 0.5 ms floor: never "with")
            work[kPaceFrame].push_back({t + static_cast<long long>(1 * tpm), t + static_cast<long long>(1.2 * tpm)});
            t += static_cast<long long>(ms * tpm);
            ends.push_back(t);
        }
    }
    std::string r = PaceAnalyze(ends, work, tpm);
    std::printf("     %s\n", r.c_str());
    Check(Has(r, "2160 frames"), "frame count", r);
    Check(Has(r, "median 13.9 ms"), "median", r);
    Check(Has(r, "max 21.9 ms"), "max", r);
    Check(Has(r, "): 60 (1.97/s) in 30 groups (30 in a group"), "long frames found, in pairs", r);
    Check(Has(r, "none 0"), "every long frame has work beside it", r);
    Check(Has(r, "hook step") && Has(r, "carrier tick"), "kinds named", r);
    Check(Has(r, "hook frame 0,") || Has(r, "hook frame 0 "), "short per-frame work is never blamed", r);
    Check(Has(r, "median 1.02 s between groups"), "once a second", r);
    Check(Has(r, "hook step 30/8.00/8.0"), "hook step statistics", r);

    // the same frames, no work recorded
    std::vector<PaceSpan> none[kPaceKinds];
    r = PaceAnalyze(ends, none, tpm);
    Check(!Has(r, "none 0") && Has(r, "none "), "long frames without work are counted as none", r);
    Check(Has(r, "(no ILARTS work)"), "longest frames without work", r);

    // too few frames
    std::vector<long long> few(ends.begin(), ends.begin() + 10);
    Check(PaceAnalyze(few, none, tpm).empty(), "too few frames: no line");

    // 2. the rings, written from another thread
    std::thread render([] {
        for (int i = 0; i < 200; ++i) {
            PaceBegin(kPaceRender);
            Sleep(1);
            PaceEnd(kPaceRender);
            PaceFrame();
        }
    });
    PaceBegin(kPaceStep);
    Sleep(30);
    PaceEnd(kPaceStep);
    render.join();
    const std::string a = PaceReport();
    std::printf("     %s\n", a.c_str());
    Check(Has(a, ": 199 frames (") && Has(a, "share 199/"), "report from the rings (the first span ends before the first frame)", a);
    Check(Has(a, "hook step 1/"), "Main thread span in the report", a);
    for (int i = 0; i < 30; ++i) {
        Sleep(1);
        PaceFrame();
    }
    const std::string b = PaceReport();
    std::printf("     %s\n", b.c_str());
    Check(Has(b, ": 30 frames"), "second report: only the newer frames", b);
    Check(Has(b, "share 0/"), "second report: no work from before its window in the statistics", b);
    Check(PaceReport().empty(), "nothing new: no line");

    std::printf("%d failure(s)\n", g_fail);
    return g_fail;
}
