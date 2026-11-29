// Frame pacing diagnostic (frame_pace.h).
//
// The render thread writes each EndFrame's QPC time into a ring; each kind of ILARTS work writes its spans (begin,
// end) into a ring of its own, from the one thread that does that work. One writer per ring, no locks: the reader
// (the hook's Main thread, every 30 s) takes what was written since its last report and keeps clear of the slots a
// writer could be overwriting. A frame is "long" when it takes more than 1.5x the median and at least 4 ms more;
// it counts as "with" a kind of work when a span of that kind of at least 0.5 ms overlaps the frame or the one
// before it (the render thread draws what Main prepared a frame earlier).

#include "frame_pace.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>

namespace lsodiag {
namespace {

constexpr LONG64 kFrameRing = 16384;
constexpr LONG64 kSpanRing = 8192;
constexpr LONG64 kMargin = 64;  // slots a writer may be filling while the reader copies

LONG64 g_ends[kFrameRing];
std::atomic<LONG64> g_frames{0};

struct Work {
    LONG64 pending = 0;  // owner thread only
    PaceSpan ring[kSpanRing];
    std::atomic<LONG64> n{0};
} g_work[kPaceKinds];

LONG64 g_reported = -1;  // index of the last frame end the previous report used (Main thread only)

const char* const kNames[kPaceKinds] = {"hook step", "carrier tick", "hook frame", "share", "share recheck"};

LONG64 Qpc() {
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    return q.QuadPart;
}

double Percentile(std::vector<double> v, double p) {  // nearest rank
    if (v.empty()) return 0;
    size_t k = static_cast<size_t>(p * static_cast<double>(v.size()));
    if (k >= v.size()) k = v.size() - 1;
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(k), v.end());
    return v[k];
}

// The first span of `spans` (chronological) that ends after `a`.
size_t FirstEndingAfter(const std::vector<PaceSpan>& spans, long long a) {
    return static_cast<size_t>(std::upper_bound(spans.begin(), spans.end(), a,
                                                [](long long t, const PaceSpan& s) { return t < s.end; }) -
                               spans.begin());
}

// The longest span of at least minTicks overlapping [a, b]; 0 = none.
long long LongestOverlap(const std::vector<PaceSpan>& spans, long long a, long long b, long long minTicks) {
    long long best = 0;
    for (size_t i = FirstEndingAfter(spans, a); i < spans.size() && spans[i].begin < b; ++i) {
        const long long d = spans[i].end - spans[i].begin;
        if (d >= minTicks && d > best) best = d;
    }
    return best;
}

void Append(std::string& s, const char* fmt, double a, double b = 0, double c = 0) {
    char buf[160];
    _snprintf_s(buf, _countof(buf), _TRUNCATE, fmt, a, b, c);
    s += buf;
}

}  // namespace

void PaceFrame() {
    const LONG64 n = g_frames.load(std::memory_order_relaxed);
    g_ends[n % kFrameRing] = Qpc();
    g_frames.store(n + 1, std::memory_order_release);
}

void PaceBegin(int kind) {
    if (kind >= 0 && kind < kPaceKinds) g_work[kind].pending = Qpc();
}

void PaceEnd(int kind) {
    if (kind < 0 || kind >= kPaceKinds) return;
    Work& w = g_work[kind];
    if (!w.pending) return;
    const LONG64 n = w.n.load(std::memory_order_relaxed);
    w.ring[n % kSpanRing] = PaceSpan{w.pending, Qpc()};
    w.pending = 0;
    w.n.store(n + 1, std::memory_order_release);
}

std::string PaceAnalyze(const std::vector<long long>& ends, const std::vector<PaceSpan> (&work)[kPaceKinds], double ticksPerMs) {
    if (ends.size() < 20 || ticksPerMs <= 0) return {};
    std::vector<double> d;
    d.reserve(ends.size() - 1);
    for (size_t i = 1; i < ends.size(); ++i) d.push_back(static_cast<double>(ends[i] - ends[i - 1]) / ticksPerMs);
    const double seconds = static_cast<double>(ends.back() - ends.front()) / ticksPerMs / 1000.0;
    const double median = Percentile(d, 0.5), p99 = Percentile(d, 0.99);
    const double mx = *std::max_element(d.begin(), d.end());
    const double limit = std::max(median * 1.5, median + 4.0);
    const long long minTicks = static_cast<long long>(0.5 * ticksPerMs);
    const long long medTicks = static_cast<long long>(median * ticksPerMs);

    int longCount = 0, none = 0, with[kPaceKinds] = {}, groups = 0, paired = 0;
    long long lastLongEnd = 0;
    std::vector<double> gaps;  // seconds between the starts of groups of long frames
    long long groupStart = 0;
    struct Worst {
        double ms;
        size_t i;
    };
    std::vector<Worst> worst;
    for (size_t i = 0; i < d.size(); ++i) {
        if (d[i] <= limit) continue;
        ++longCount;
        const long long a = ends[i] - medTicks, b = ends[i + 1];  // this frame and the one before it
        bool any = false;
        for (int k = 0; k < kPaceKinds; ++k) {
            if (LongestOverlap(work[k], a, b, minTicks)) {
                ++with[k];
                any = true;
            }
        }
        if (!any) ++none;
        // groups: long frames less than 0.25 s apart belong to one group
        if (lastLongEnd && ends[i + 1] - lastLongEnd < static_cast<long long>(250 * ticksPerMs)) {
            ++paired;
        } else {
            if (groupStart) gaps.push_back(static_cast<double>(ends[i + 1] - groupStart) / ticksPerMs / 1000.0);
            groupStart = ends[i + 1];
            ++groups;
        }
        lastLongEnd = ends[i + 1];
        worst.push_back({d[i], i});
    }
    std::sort(worst.begin(), worst.end(), [](const Worst& x, const Worst& y) { return x.ms > y.ms; });
    if (worst.size() > 3) worst.resize(3);

    std::string s;
    Append(s, "%.1f s: %.0f frames", seconds, static_cast<double>(d.size()));
    Append(s, " (%.1f fps), median %.1f ms, 99%% %.1f ms", static_cast<double>(d.size()) / seconds, median, p99);
    Append(s, ", max %.1f ms | long frames (over %.1f ms): %.0f", mx, limit, longCount);
    Append(s, " (%.2f/s)", longCount / seconds);
    if (longCount) {
        Append(s, " in %.0f groups (%.0f in a group with an earlier one)", groups, paired);
        if (!gaps.empty()) Append(s, ", median %.2f s between groups", Percentile(gaps, 0.5));
        s += "; with ILARTS work:";
        for (int k = 0; k < kPaceKinds; ++k) {
            s += std::string(" ") + kNames[k];
            Append(s, " %.0f", with[k]);
        }
        Append(s, ", none %.0f", none);
    }
    s += " | ILARTS work count/avg/max ms:";
    for (int k = 0; k < kPaceKinds; ++k) {
        double sum = 0, top = 0, n = 0;
        for (const auto& w : work[k]) {
            if (w.end <= ends.front()) continue;  // before the window (kept only for the first frames' overlaps)
            ++n;
            const double ms = static_cast<double>(w.end - w.begin) / ticksPerMs;
            sum += ms;
            top = std::max(top, ms);
        }
        s += std::string(k ? ", " : " ") + kNames[k];
        Append(s, " %.0f/%.2f/%.1f", n, n > 0 ? sum / n : 0, top);
    }
    if (!worst.empty()) {
        s += " | longest:";
        for (const auto& w : worst) {
            Append(s, " %.1f ms", w.ms);
            const long long a = ends[w.i] - medTicks, b = ends[w.i + 1];
            std::string who;
            for (int k = 0; k < kPaceKinds; ++k) {
                if (const long long t = LongestOverlap(work[k], a, b, minTicks)) {
                    who += who.empty() ? " (" : ", ";
                    who += kNames[k];
                    Append(who, " %.1f ms", static_cast<double>(t) / ticksPerMs);
                }
            }
            s += who.empty() ? " (no ILARTS work)" : who + ")";
        }
    }
    return s;
}

std::string PaceReport() {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    const LONG64 n = g_frames.load(std::memory_order_acquire);
    LONG64 from = std::max<LONG64>(g_reported < 0 ? 0 : g_reported, n - kFrameRing + kMargin);
    if (from < 0) from = 0;
    if (n - from < 21) return {};
    std::vector<long long> ends;
    ends.reserve(static_cast<size_t>(n - from));
    for (LONG64 i = from; i < n; ++i) ends.push_back(g_ends[i % kFrameRing]);
    const long long a = ends.front() - static_cast<long long>(f.QuadPart / 10);  // 0.1 s before the window: overlaps only
    std::vector<PaceSpan> work[kPaceKinds];
    for (int k = 0; k < kPaceKinds; ++k) {
        const LONG64 m = g_work[k].n.load(std::memory_order_acquire);
        for (LONG64 i = std::max<LONG64>(0, m - kSpanRing + kMargin); i < m; ++i) {
            const PaceSpan& sp = g_work[k].ring[i % kSpanRing];
            if (sp.end >= a && sp.begin <= ends.back()) work[k].push_back(sp);
        }
    }
    g_reported = n - 1;  // the next window starts with this one's last frame end
    return PaceAnalyze(ends, work, static_cast<double>(f.QuadPart) / 1000.0);
}

}  // namespace lsodiag
