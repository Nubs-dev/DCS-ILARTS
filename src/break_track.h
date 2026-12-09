// Overhead break tracking for an extra camera (the viewer's targets BREAK LEAD / DASH 2 / SEC LEAD / DASH 4).
//
// A Case I flight joins the pattern at the initial, 3 nm astern at 800 ft and 350 kt, flies up the ship's
// starboard side parallel to BRC in echelon right and breaks (a level left turn onto downwind) somewhere between
// the bow and 1-2 nm ahead. The tracker:
//   0. while it waits for a flight, frames the overhead entry: kEntryAft behind the stern at kEntryAlt, kEntryHalfM
//      either side of the run-in (and returns there when a tracking ends);
//   1. acquires a flight: an airborne airplane in the last kGateAft before the stern (the stern = cutoff), at
//      kAltMin..kAltMax, kCasMin..kCasMax calibrated airspeed, its track within kHeadingTol of the ship's heading
//      (BRC), inside the lateral window, for kQualifyS in a row. Its flight = the airplanes flying with it (within
//      kFlightM, same heading), up to 4;
//   2. frames the whole flight (field of view from the flight's extent seen from the camera, plus a margin, never
//      narrower than one aircraft at kFrameM wide, so it narrows as the flight gets farther from the camera);
//   3. when any of them starts the break (heading kBreakDeg off the run-in course), follows the selected position
//      alone: 1 = flight lead, 2 = dash 2, 3 = section lead, 4 = dash 4, taken from the echelon right formation
//      just before the break (lead = the one furthest left and ahead; each next one is right of and behind it).
//      A smaller flight: the last position there is;
//   4. ends once that aircraft has cleared the landing area: taxiing out of the wires or out of the landing area
//      after a trap, or past the landing area's far end in the air after a bolter or wave-off; or when it is gone,
//      or after kMaxFollowS. A flight that passes kNoBreakX ahead without breaking ends the tracking too.
//
// Positions are in the carrier's axes (m from the model origin: x forward, y up, z starboard), from the hook's
// landing-axis coordinates (al along the angled deck from the PLAT camera, lat to its right, ht above it), the
// same conversion as the hook's cameraTrack. Velocities come from successive samples (relative to the ship).
// Pure arithmetic, no Windows: used by extra_cams.cpp and tools/break_track_test.cpp.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace brk {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDeg = kPi / 180.0;
constexpr double kFt = 0.3048, kKt = 0.514444, kNm = 1852.0;

// Acquisition windows (carrier's axes, speeds relative to the ship)
constexpr double kSternX = -165;              // the stern: a flight is acquired only before it gets there
constexpr double kGateAft = 0.75 * kNm;       // acquired in the last 3/4 nm before the stern (2026-12-04, the user)
constexpr double kLatMin = -400, kLatMax = 2400;               // m to starboard of the centreline (- = port)
constexpr double kAltMin = 600 * kFt, kAltMax = 1000 * kFt;    // above the waterline (800 ft nominal)
constexpr double kCasMin = 300 * kKt, kCasMax = 400 * kKt;     // calibrated airspeed (350 kt nominal)
constexpr double kSpeedMin = 200 * kKt;       // relative to the ship: a wingman, or no airspeed in the list
constexpr double kHeadingTol = 20 * kDeg;     // track vs BRC
constexpr double kQualifyS = 1.0;
// Waiting: the overhead entry (1 nm behind the stern, 800 ft, the run-in kEntryZ to starboard, kEntryHalfM either side)
constexpr double kEntryAft = 1.0 * kNm, kEntryAlt = 800 * kFt, kEntryZ = 300, kEntryHalfM = 350;
constexpr double kFlightM = 900;              // a wingman is within this of the one acquired
constexpr int kMaxFlight = 4;
// Framing and following
constexpr double kBreakDeg = 25;              // off the run-in course: in the break
constexpr double kNoBreakX = 2.5 * kNm;       // flight this far ahead without a break: done
constexpr double kMaxFramingS = 150, kMaxFollowS = 420;
constexpr double kLostS = 3;
constexpr double kFrameM = 70;                // one aircraft: the picture this wide at its distance
constexpr double kAircraftM = 16;             // an aircraft's size, added around each one when framing a flight
constexpr double kMargin = 1.35;              // the flight's extent times this
constexpr double kMinFovDeg = 2.5;
constexpr double kCooldownS = 90;             // members of a flight just tracked are not acquired again for this long
// Landing area (the hook's la0, la1, lw: along the landing axis from the PLAT camera, half width)
constexpr double kStopSpeed = 1.5, kWiresM = 3, kTaxiSpeed = 15;

struct Sample {
    std::string key, name;
    double al = 0, lat = 0, ht = 0;  // landing axis from the PLAT camera (m)
    bool air = true;
    double rs = 0;                   // horizontal speed relative to the ship (m/s)
    double tas = -1;                 // true airspeed (m/s), -1 = not known
    double dh = 0;                   // ground track minus the ship's heading (deg, + = to the right)
};

struct Landing {
    double la0 = -160, la1 = 120, lw = 13;
};

struct Camera {
    double pos[3] = {};            // carrier's axes
    double restFovDeg = 48;        // the widest it zooms out to
    double aspect = 4.0 / 3.0;
};

struct Result {
    int state = 0;            // 0 waiting (aimed at the overhead entry), 1 framing the flight, 2 following one aircraft
    bool aim = false;         // p / fovDeg valid
    bool cut = false;         // the aim point jumped (another thing aimed at): no velocity from the last one
    double p[3] = {};         // aim point (carrier's axes)
    double fovDeg = 0;        // horizontal field of view wanted
    std::string who;          // the selected aircraft (name), once known
    bool started = false;     // a flight was acquired this step
    bool ended = false;       // the tracking ended this step
    std::vector<std::string> log;
};

// Carrier's axes from the landing axis (the hook's cameraTrack: the axis points 9 deg to port of the bow; PLAT camera
// at (-14, 20.5, -14.8713)).
inline void CarrierFromAxis(double al, double lat, double ht, double* p) {
    const double c9 = std::cos(9 * kDeg), s9 = std::sin(9 * kDeg);
    p[0] = -14.0 + al * c9 + lat * s9;
    p[1] = 20.5 + ht;
    p[2] = -14.8713 - al * s9 + lat * c9;
}

// Calibrated airspeed from true airspeed at height h (m): x sqrt(ISA density ratio).
inline double CasFromTas(double tas, double h) { return tas * std::sqrt(std::pow(std::max(0.0, 1 - 2.25577e-5 * h), 4.2559)); }

inline const char* PositionName(int k) {
    static const char* n[] = {"flight lead", "dash 2", "section lead", "dash 4"};
    return k >= 1 && k <= 4 ? n[k - 1] : "?";
}

class Tracker {
public:
    void Reset() {
        state_ = 0;
        members_.clear();
        selKey_.clear();
        seen_.clear();
        done_.clear();
    }
    int State() const { return state_; }

    // One step at model time t (s) with every airplane the hook lists (airborne ones near the ship, and those on deck
    // that are moving or in the landing area). sel = 1..4.
    Result Step(double t, const std::vector<Sample>& list, int sel, const Camera& cam, const Landing& L = Landing()) {
        Result r;
        sel = std::clamp(sel, 1, 4);
        Update(t, list);
        if (state_ == 0) Acquire(t, r);
        if (state_ == 1) Frame(t, sel, cam, r);
        if (state_ == 2) Follow(t, cam, L, r);
        if (state_ == 0) Entry(cam, r);
        r.cut = state_ != lastState_ || !wasAim_;
        lastState_ = state_;
        wasAim_ = r.aim;
        r.state = state_;
        r.who = state_ == 2 ? NameOf(selKey_) : std::string();
        return r;
    }

private:
    struct Seen {
        std::string name;
        double t = -1, x = 0, y = 0, z = 0, vx = 0, vy = 0, vz = 0;
        bool vok = false, air = true, present = false;
        double al = 0, lat = 0, ht = 0, rs = 0, tas = -1, dh = 0;
        double qualSince = -1;
    };
    std::map<std::string, Seen> seen_;
    std::map<std::string, double> done_;
    int state_ = 0, lastState_ = -1;
    bool wasAim_ = false;
    std::vector<std::string> members_;   // in formation order (lead first) once ordered
    double course_[2] = {1, 0};          // run-in course (horizontal unit vector)
    double since_ = 0, lostSince_ = -1;
    std::string selKey_;
    int selPos_ = 0;
    bool touched_ = false, crossed_ = false, stopped_ = false;
    double stopAl_ = 0, stopLat_ = 0;

    static std::string Fmt(const char* f, ...) {
        char b[512];
        va_list a;
        va_start(a, f);
        vsnprintf(b, sizeof(b), f, a);
        va_end(a);
        return b;
    }
    std::string NameOf(const std::string& key) const {
        auto it = seen_.find(key);
        return it != seen_.end() && !it->second.name.empty() ? it->second.name : key;
    }
    const Seen* Get(const std::string& key) const {
        auto it = seen_.find(key);
        return it != seen_.end() && it->second.present ? &it->second : nullptr;
    }

    void Update(double t, const std::vector<Sample>& list) {
        for (auto& [k, s] : seen_) s.present = false;
        for (const Sample& a : list) {
            Seen& s = seen_[a.key];
            double p[3];
            CarrierFromAxis(a.al, a.lat, a.ht, p);
            const double dt = t - s.t;
            if (s.t >= 0 && dt > 0.02 && dt < 2.0) {
                const double vx = (p[0] - s.x) / dt, vy = (p[1] - s.y) / dt, vz = (p[2] - s.z) / dt;
                const double k = s.vok ? 0.5 : 1.0;  // light smoothing of the ~10 Hz samples
                s.vx += k * (vx - s.vx), s.vy += k * (vy - s.vy), s.vz += k * (vz - s.vz);
                s.vok = true;
            } else if (s.t < 0 || dt >= 2.0) {
                s.vok = false;
            }
            if (dt > 0.02 || s.t < 0 || dt >= 2.0 || dt < 0) s.t = t, s.x = p[0], s.y = p[1], s.z = p[2];
            s.name = a.name, s.air = a.air, s.al = a.al, s.lat = a.lat, s.ht = a.ht, s.rs = a.rs, s.tas = a.tas, s.dh = a.dh;
            s.present = true;
        }
        for (auto it = seen_.begin(); it != seen_.end();) {
            if (t - it->second.t > 10 && !IsMember(it->first)) it = seen_.erase(it);
            else ++it;
        }
        for (auto it = done_.begin(); it != done_.end();) {
            if (t - it->second > kCooldownS) it = done_.erase(it);
            else ++it;
        }
    }
    bool IsMember(const std::string& k) const { return std::find(members_.begin(), members_.end(), k) != members_.end(); }

    static double Heading(const Seen& s) { return std::atan2(s.vz, s.vx); }
    static double HSpeed(const Seen& s) { return std::hypot(s.vx, s.vz); }

    // In the gate: the last kGateAft before the stern, inside the windows, its track along BRC, closing on the ship.
    static bool AtInitial(const Seen& s) {
        if (!s.present || !s.air || !s.vok || s.tas < 0) return false;
        if (s.x >= kSternX || s.x < kSternX - kGateAft) return false;
        if (s.z < kLatMin || s.z > kLatMax || s.y < kAltMin || s.y > kAltMax) return false;
        const double cas = CasFromTas(s.tas, s.y);
        return cas >= kCasMin && cas <= kCasMax && std::fabs(s.dh) <= kHeadingTol / kDeg && s.vx > 0;
    }

    void Acquire(double t, Result& r) {
        const Seen* first = nullptr;
        std::string firstKey;
        for (auto& [k, s] : seen_) {
            if (!AtInitial(s) || done_.count(k)) {
                s.qualSince = -1;
                continue;
            }
            if (s.qualSince < 0) s.qualSince = t;
            if (t - s.qualSince >= kQualifyS && (!first || s.x > first->x)) first = &s, firstKey = k;
        }
        if (!first) return;
        // the flight: airborne, close to it, same heading; nearest first
        std::vector<std::pair<double, std::string>> near;
        for (const auto& [k, s] : seen_) {
            if (!s.present || !s.air || !s.vok || done_.count(k)) continue;
            const double d = std::sqrt((s.x - first->x) * (s.x - first->x) + (s.y - first->y) * (s.y - first->y) +
                                       (s.z - first->z) * (s.z - first->z));
            double dh = std::fabs(Heading(s) - Heading(*first));
            if (dh > kPi) dh = 2 * kPi - dh;
            if (d <= kFlightM && dh <= 35 * kDeg && HSpeed(s) >= kSpeedMin) near.push_back({d, k});
        }
        std::sort(near.begin(), near.end());
        if (near.size() > static_cast<size_t>(kMaxFlight)) near.resize(kMaxFlight);
        members_.clear();
        double cx = 0, cz = 0;
        for (const auto& n : near) {
            members_.push_back(n.second);
            cx += seen_[n.second].vx, cz += seen_[n.second].vz;
        }
        const double l = std::hypot(cx, cz);
        course_[0] = l > 1 ? cx / l : 1, course_[1] = l > 1 ? cz / l : 0;
        Order();
        state_ = 1;
        since_ = t;
        lostSince_ = -1;
        selKey_.clear();
        r.started = true;
        std::string who;
        for (size_t i = 0; i < members_.size(); ++i) who += (i ? ", " : "") + NameOf(members_[i]);
        r.log.push_back(Fmt("flight of %d acquired %.2f nm behind the stern, %.0f ft, %.0f KCAS, track %+.0f deg off BRC, %.0f m to starboard: %s",
                            static_cast<int>(members_.size()), (kSternX - first->x) / kNm, first->y / kFt,
                            CasFromTas(first->tas, first->y) / kKt, first->dh, first->z, who.c_str()));
    }

    // Echelon right: each next one is to the right of and behind the one before. Sorted by (right + behind) of the
    // run-in course, from the flight's centre.
    void Order() {
        double mx = 0, mz = 0;
        int n = 0;
        for (const auto& k : members_)
            if (const Seen* s = Get(k)) mx += s->x, mz += s->z, ++n;
        if (!n) return;
        mx /= n, mz /= n;
        auto key = [&](const std::string& k) {
            const Seen* s = Get(k);
            if (!s) return 1e9;
            const double dx = s->x - mx, dz = s->z - mz;
            const double right = -dx * course_[1] + dz * course_[0], ahead = dx * course_[0] + dz * course_[1];
            return right - ahead;
        };
        std::stable_sort(members_.begin(), members_.end(), [&](const std::string& a, const std::string& b) { return key(a) < key(b); });
    }

    void End(double t, Result& r, const std::string& why) {
        for (const auto& k : members_) done_[k] = t;
        r.log.push_back(Fmt("tracking ended: %s", why.c_str()));
        r.ended = true;
        state_ = 0;
        members_.clear();
        selKey_.clear();
        for (auto& [k, s] : seen_) s.qualSince = -1;
    }

    // The field of view that shows every point (each with an aircraft's size around it) seen from the camera, aiming
    // at aim; never narrower than one aircraft kFrameM wide at the nearest one's distance.
    static double FovFor(const Camera& cam, const double* aim, const std::vector<const Seen*>& pts) {
        double a[3] = {aim[0] - cam.pos[0], aim[1] - cam.pos[1], aim[2] - cam.pos[2]};
        const double la = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
        if (la < 1) return cam.restFovDeg;
        for (double& c : a) c /= la;
        // right = aim x up (x forward, y up, z starboard: forward x up = starboard), up' = right x aim
        double rt[3] = {a[1] * 0 - a[2] * 1, a[2] * 0 - a[0] * 0, a[0] * 1 - a[1] * 0};
        double lr = std::sqrt(rt[0] * rt[0] + rt[1] * rt[1] + rt[2] * rt[2]);
        if (lr < 1e-6) rt[0] = 0, rt[1] = 0, rt[2] = 1, lr = 1;
        for (double& c : rt) c /= lr;
        const double up[3] = {rt[1] * a[2] - rt[2] * a[1], rt[2] * a[0] - rt[0] * a[2], rt[0] * a[1] - rt[1] * a[0]};
        double need = 0, nearest = 1e9;
        for (const Seen* s : pts) {
            const double d[3] = {s->x - cam.pos[0], s->y - cam.pos[1], s->z - cam.pos[2]};
            const double depth = d[0] * a[0] + d[1] * a[1] + d[2] * a[2];
            const double dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            nearest = std::min(nearest, dist);
            if (depth < 1) return cam.restFovDeg;  // one behind the camera: as wide as it goes
            const double size = kAircraftM / depth;
            const double tx = std::fabs(d[0] * rt[0] + d[1] * rt[1] + d[2] * rt[2]) / depth + size;
            const double ty = std::fabs(d[0] * up[0] + d[1] * up[1] + d[2] * up[2]) / depth + size;
            need = std::max(need, std::max(tx, ty * cam.aspect));
        }
        double fov = 2 * std::atan(need * kMargin) / kDeg;
        fov = std::max(fov, 2 * std::atan(kFrameM / 2 / std::max(nearest, 1.0)) / kDeg);
        return std::clamp(fov, kMinFovDeg, cam.restFovDeg);
    }

    // Waiting: aimed at the overhead entry, wide enough for kEntryHalfM either side of it and the height window.
    static void Entry(const Camera& cam, Result& r) {
        r.aim = true;
        r.p[0] = kSternX - kEntryAft, r.p[1] = kEntryAlt, r.p[2] = kEntryZ;
        const double d = std::sqrt((r.p[0] - cam.pos[0]) * (r.p[0] - cam.pos[0]) + (r.p[1] - cam.pos[1]) * (r.p[1] - cam.pos[1]) +
                                   (r.p[2] - cam.pos[2]) * (r.p[2] - cam.pos[2]));
        const double half = std::max(kEntryHalfM, (kAltMax - kAltMin) / 2 * cam.aspect * 1.3);
        r.fovDeg = std::clamp(2 * std::atan(half / std::max(d, 1.0)) / kDeg, kMinFovDeg, cam.restFovDeg);
    }

    void Frame(double t, int sel, const Camera& cam, Result& r) {
        std::vector<const Seen*> pts;
        for (const auto& k : members_)
            if (const Seen* s = Get(k)) pts.push_back(s);
        if (pts.empty()) {
            if (lostSince_ < 0) lostSince_ = t;
            if (t - lostSince_ > kLostS) End(t, r, "the flight is gone");
            return;
        }
        lostSince_ = -1;
        Order();
        // in the break: heading kBreakDeg off the run-in course
        const double runIn = std::atan2(course_[1], course_[0]);
        for (size_t i = 0; i < members_.size(); ++i) {
            const Seen* s = Get(members_[i]);
            if (!s || !s->vok) continue;
            double dh = Heading(*s) - runIn;
            while (dh > kPi) dh -= 2 * kPi;
            while (dh < -kPi) dh += 2 * kPi;
            if (std::fabs(dh) < kBreakDeg * kDeg) continue;
            selPos_ = std::min(sel, static_cast<int>(members_.size()));
            selKey_ = members_[selPos_ - 1];
            std::string order;
            for (size_t k = 0; k < members_.size(); ++k) order += Fmt("%s%d %s", k ? ", " : "", static_cast<int>(k + 1), NameOf(members_[k]).c_str());
            r.log.push_back(Fmt("%s (%s) in the break %.2f nm %s of the bow; formation %s; following the %s%s: %s",
                                NameOf(members_[i]).c_str(), PositionName(static_cast<int>(i + 1)), std::fabs(s->x) / kNm,
                                s->x >= 0 ? "ahead" : "astern", order.c_str(), PositionName(selPos_),
                                selPos_ < sel ? Fmt(" (no %s in a flight of %d)", PositionName(sel), static_cast<int>(members_.size())).c_str() : "",
                                NameOf(selKey_).c_str()));
            state_ = 2;
            since_ = t;
            touched_ = crossed_ = stopped_ = false;
            lostSince_ = -1;
            return;
        }
        double lo[3] = {1e18, 1e18, 1e18}, hi[3] = {-1e18, -1e18, -1e18};
        for (const Seen* s : pts) {
            const double p[3] = {s->x, s->y, s->z};
            for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
        }
        if (lo[0] > kNoBreakX) return End(t, r, Fmt("no break within %.1f nm ahead", kNoBreakX / kNm));
        if (t - since_ > kMaxFramingS) return End(t, r, Fmt("no break within %.0f s", kMaxFramingS));
        r.aim = true;
        for (int k = 0; k < 3; ++k) r.p[k] = (lo[k] + hi[k]) / 2;
        r.p[1] += 1.5;
        r.fovDeg = FovFor(cam, r.p, pts);
    }

    void Follow(double t, const Camera& cam, const Landing& L, Result& r) {
        const Seen* s = Get(selKey_);
        if (!s) {
            if (lostSince_ < 0) lostSince_ = t;
            if (t - lostSince_ > kLostS) End(t, r, NameOf(selKey_) + " is gone");
            return;
        }
        lostSince_ = -1;
        const std::string who = NameOf(selKey_);
        if (s->air) {
            if (s->al > L.la0 && s->al < L.la1 && std::fabs(s->lat) < 60 && s->ht < 40) crossed_ = true;  // over the deck, low
            if ((touched_ || crossed_) && s->al > L.la1) return End(t, r, who + (touched_ ? " bolter" : " wave-off") + ": past the landing area");
        } else {
            if (!touched_) r.log.push_back(Fmt("%s on deck", who.c_str()));
            touched_ = true;
            const bool inArea = std::fabs(s->lat) <= L.lw && s->al <= L.la1 && s->al >= L.la0;
            if (s->rs < kStopSpeed) {
                if (!stopped_ || s->al < stopAl_) stopAl_ = s->al, stopLat_ = s->lat;
                stopped_ = true;
            } else if (stopped_ && (s->al - stopAl_ > kWiresM || std::fabs(s->lat - stopLat_) > kWiresM)) {
                return End(t, r, who + " taxiing out of the wires");
            }
            if (!inArea && s->rs < kTaxiSpeed) return End(t, r, who + " taxiing out of the landing area");
        }
        if (t - since_ > kMaxFollowS) return End(t, r, Fmt("time limit (%.0f s)", kMaxFollowS));
        r.aim = true;
        r.p[0] = s->x, r.p[1] = s->y + 1.5, r.p[2] = s->z;
        const double d = std::sqrt((s->x - cam.pos[0]) * (s->x - cam.pos[0]) + (s->y - cam.pos[1]) * (s->y - cam.pos[1]) +
                                   (s->z - cam.pos[2]) * (s->z - cam.pos[2]));
        r.fovDeg = std::clamp(2 * std::atan(kFrameM / 2 / std::max(d, 1.0)) / kDeg, kMinFovDeg, cam.restFovDeg);
    }
};

// The hook's list: "key|al|lat|ht|air|rs|name|tas|dh;..." with key and name %XX-encoded (FEED_QUERY's enc); tas = true
// airspeed (m/s), dh = ground track minus the ship's heading (deg).
inline std::string Decode(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            o += static_cast<char>(std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        } else {
            o += s[i];
        }
    }
    return o;
}
inline std::vector<Sample> Parse(const std::string& list) {
    std::vector<Sample> out;
    size_t at = 0;
    while (at < list.size()) {
        size_t end = list.find(';', at);
        if (end == std::string::npos) end = list.size();
        std::vector<std::string> f;
        size_t a = at;
        while (a <= end) {
            size_t b = list.find('|', a);
            if (b == std::string::npos || b > end) b = end;
            f.push_back(list.substr(a, b - a));
            a = b + 1;
        }
        if (f.size() >= 6) {
            Sample s;
            s.key = Decode(f[0]);
            s.al = std::atof(f[1].c_str()), s.lat = std::atof(f[2].c_str()), s.ht = std::atof(f[3].c_str());
            s.air = std::atoi(f[4].c_str()) != 0;
            s.rs = std::atof(f[5].c_str());
            s.name = f.size() >= 7 ? Decode(f[6]) : s.key;
            if (f.size() >= 9) s.tas = std::atof(f[7].c_str()), s.dh = std::atof(f[8].c_str());
            if (!s.key.empty()) out.push_back(s);
        }
        at = end + 1;
    }
    return out;
}

}  // namespace brk
