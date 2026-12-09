// Offline test of the overhead break tracking (src/break_track.h; no DCS).
// Flies simulated Case I flights past the island camera in the carrier's axes and checks what the tracker does:
//   1. a 4-ship in echelon right at the initial (3 nm astern, 800 ft, 350 kt, 300 m to starboard): acquired before
//      the stern, every aircraft inside the picture while framed, the field of view narrower far away than close;
//   2. at the lead's break it follows the selected position (lead, dash 2, section lead, dash 4), keeps it in the
//      picture through the break, downwind, the approach and the trap, and ends as it taxis out of the wires;
//   3. a 2-ship with DASH 4 selected follows dash 2; a flight that passes without breaking ends the tracking;
//   4. not acquired: a Case III straight-in (150 kt, 1200 ft), an aircraft heading away from the ship, a flight
//      first seen already past the stern, an aircraft far too slow or too high;
//   5. the hook's list format (encoded names) parses;
//   6. the island camera's head (src/ptz.h AutoAim, as the DLL drives it at 60 frames a second from the tracker's
//      10 Hz aim points, extrapolated) keeps the flight, then the selected aircraft, in its picture.
//
//   break_track_test.exe [-v]
#include "../src/break_track.h"
#include "../src/ptz.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace brk;

int g_fail = 0;
bool g_verbose = false;
void Check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}

// Landing axis from the carrier's axes (inverse of CarrierFromAxis).
void AxisFromCarrier(const double* p, double* al, double* lat, double* ht) {
    const double c9 = std::cos(9 * kDeg), s9 = std::sin(9 * kDeg);
    const double dx = p[0] + 14.0, dz = p[2] + 14.8713;
    *al = dx * c9 - dz * s9;
    *lat = dx * s9 + dz * c9;
    *ht = p[1] - 20.5;
}

// A flight path: points (carrier's axes) with the speed to fly to each one, and whether it is on deck there.
struct Pt {
    double x, y, z, speed;
    bool deck = false;
};
struct Path {
    std::vector<Pt> pts;
    void to(double x, double y, double z, double speed, bool deck = false) { pts.push_back({x, y, z, speed, deck}); }
    // a turn of `deg` (+ = right, - = left) of radius r from the last point, heading h (rad), height to y1
    double arc(double h, double deg, double r, double y1, double speed) {
        const Pt a = pts.back();
        const double sgn = deg > 0 ? 1 : -1;
        const double cx = a.x - sgn * r * std::sin(h), cz = a.z + sgn * r * std::cos(h);  // centre, to the turn's side
        const int n = static_cast<int>(std::fabs(deg) / 3) + 1;
        for (int i = 1; i <= n; ++i) {
            const double hh = h + sgn * std::fabs(deg) * kDeg * i / n;
            to(cx + sgn * r * std::sin(hh), a.y + (y1 - a.y) * i / n, cz - sgn * r * std::cos(hh), speed);
        }
        return h + deg * kDeg;
    }
    // position at time t (s from the first point), false once past the end
    bool at(double t, double* p, bool* deck) const {
        for (size_t i = 1; i < pts.size(); ++i) {
            const Pt &a = pts[i - 1], &b = pts[i];
            const double len = std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y) + (b.z - a.z) * (b.z - a.z));
            const double dt = len / std::max(b.speed, 0.1);
            if (t <= dt) {
                const double f = dt > 0 ? t / dt : 1;
                p[0] = a.x + (b.x - a.x) * f, p[1] = a.y + (b.y - a.y) * f, p[2] = a.z + (b.z - a.z) * f;
                *deck = b.deck && a.deck;
                return true;
            }
            t -= dt;
        }
        return false;
    }
};

const double kIsland[3] = {-41.6, 29.5, 21.6};
const double kDeckY = 21.5;  // on deck: ht 1.0 above the PLAT camera

// Aircraft k (0 = lead) of a Case I flight: echelon right (12 m behind and 15 m right of the one ahead), breaks at
// breakX + k * 3 s of flight, 180 deg left turns, downwind 600 ft, lands on the angled deck, rolls out, stops, taxis out.
Path CaseI(int k, double startX, double breakX, bool land = true) {
    Path p;
    const double z0 = 300 + 15 * k, x0 = startX - 12 * k, y0 = 800 * kFt;
    p.to(x0, y0, z0, 0);
    const double bx = breakX + 3 * 170 * k;
    p.to(bx, y0, z0, 170);
    if (!land) {
        p.to(bx + 9000, y0, z0, 170);
        return p;
    }
    const double R = 1100;
    double h = p.arc(0, -180, R, 600 * kFt, 160);  // break: onto downwind, 2R to port
    // downwind, then the final turn onto the groove's start (al -1200 on the landing axis, 110 m up)
    double gs[3];
    CarrierFromAxis(-1200, 0, 110, gs);
    const double zDw = p.pts.back().z;
    const double R2 = (gs[2] - zDw) / 2;
    p.to(gs[0], 600 * kFt, zDw, 85);
    h = p.arc(kPi, -180, R2, gs[1], 70);
    (void)h;
    double td[3], stop[3], out[3];
    CarrierFromAxis(-95, 0, 1.0, td);
    CarrierFromAxis(-20, 0, 1.0, stop);
    CarrierFromAxis(10, 25, 1.0, out);
    p.to(gs[0] + 1, gs[1], gs[2], 65);
    p.to(td[0], td[1], td[2], 65);
    p.pts.back().deck = true;
    p.to(stop[0], stop[1], stop[2], 20, true);
    p.to(stop[0] - 0.5, stop[1], stop[2], 0.25, true);  // the wire pulls it back a little, then it stands
    p.to(stop[0] - 0.5, stop[1], stop[2] + 0.01, 0.002, true);
    p.to(out[0], out[1], out[2], 3, true);
    return p;
}

struct Flight {
    std::vector<Path> paths;
    std::vector<std::string> names;
    double t0 = 0;
};

// The hook's list for time t: every aircraft of every flight that exists then.
std::vector<Sample> ListAt(const std::vector<Flight>& fl, double t) {
    std::vector<Sample> out;
    for (const auto& f : fl)
        for (size_t i = 0; i < f.paths.size(); ++i) {
            double p[3], p2[3];
            bool deck = false, d2 = false;
            if (t < f.t0 || !f.paths[i].at(t - f.t0, p, &deck)) continue;
            Sample s;
            s.key = f.names[i] + "#key";
            s.name = f.names[i];
            AxisFromCarrier(p, &s.al, &s.lat, &s.ht);
            s.air = !deck;
            if (f.paths[i].at(t - f.t0 + 0.1, p2, &d2)) {
                s.rs = std::hypot(p2[0] - p[0], p2[2] - p[2]) / 0.1;
                // the ship stands still here; airspeed = speed + 10 m/s (wind over the deck), track = against x
                s.tas = std::sqrt((p2[0] - p[0]) * (p2[0] - p[0]) + (p2[1] - p[1]) * (p2[1] - p[1]) + (p2[2] - p[2]) * (p2[2] - p[2])) / 0.1 + 10;
                s.dh = s.rs > 0.1 ? std::atan2(p2[2] - p[2], p2[0] - p[0]) / kDeg : 0;
            }
            out.push_back(s);
        }
    return out;
}

// Is the point inside a picture aimed at aim with this horizontal field of view (4:3)?
bool InPicture(const double* aim, double fovDeg, const double* pt, double* offDeg = nullptr) {
    double a[3] = {aim[0] - kIsland[0], aim[1] - kIsland[1], aim[2] - kIsland[2]};
    double d[3] = {pt[0] - kIsland[0], pt[1] - kIsland[1], pt[2] - kIsland[2]};
    const double la = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    for (double& c : a) c /= la;
    double rt[3] = {-a[2], 0, a[0]};
    const double lr = std::hypot(rt[0], rt[2]);
    rt[0] /= lr, rt[2] /= lr;
    const double up[3] = {rt[1] * a[2] - rt[2] * a[1], rt[2] * a[0] - rt[0] * a[2], rt[0] * a[1] - rt[1] * a[0]};
    const double depth = d[0] * a[0] + d[1] * a[1] + d[2] * a[2];
    if (depth <= 0) return false;
    const double tx = std::fabs(d[0] * rt[0] + d[1] * rt[1] + d[2] * rt[2]) / depth;
    const double ty = std::fabs(d[0] * up[0] + d[1] * up[1] + d[2] * up[2]) / depth;
    const double th = std::tan(fovDeg / 2 * kDeg), tv = th * 3 / 4;
    if (offDeg) *offDeg = std::max(std::atan(tx) / std::atan(th), std::atan(ty) / std::atan(tv));
    return tx <= th && ty <= tv;
}

struct Run {
    int acquired = 0, ended = 0, breakState = 0;
    double acqT = -1, acqLeadX = 0, followT = -1, endT = -1;
    std::string who, endWhy;
    bool allFramed = true, selFramed = true;
    double fovFirst = 0, fovWidest = 0, fovFollowFar = 0;
    int framingTicks = 0, followTicks = 0;
    int idleTicks = 0, idleAtEntry = 0, afterEnd = 0, afterEndAtEntry = 0;
};

Run Fly(const std::vector<Flight>& fl, int sel, double tEnd, const char* label) {
    Tracker tr;
    Camera cam;
    memcpy(cam.pos, kIsland, sizeof(cam.pos));
    cam.restFovDeg = 48;
    Run r;
    for (double t = 0; t <= tEnd; t += 0.1) {
        const auto list = ListAt(fl, t);
        const Result o = tr.Step(t, list, sel, cam);
        for (const auto& l : o.log)
            if (g_verbose) std::printf("     [%s %6.1f] %s\n", label, t, l.c_str());
        if (o.started) {
            ++r.acquired;
            r.acqT = t;
            r.acqLeadX = -1e9;  // the one furthest ahead
            for (const auto& s : list) {
                double p[3];
                CarrierFromAxis(s.al, s.lat, s.ht, p);
                if (s.air) r.acqLeadX = std::max(r.acqLeadX, p[0]);
            }
        }
        if (o.ended) {
            ++r.ended;
            r.endT = t;
            r.endWhy = o.log.empty() ? "" : o.log.back();
        }
        if (o.state == 2 && r.followT < 0) r.followT = t, r.who = o.who;
        if (o.state == 0) {  // waiting: aimed at the overhead entry (1 nm behind the stern, 800 ft)
            const bool entry = o.aim && std::fabs(o.p[0] - (kSternX - kNm)) < 1 && std::fabs(o.p[1] - 800 * kFt) < 1 && o.fovDeg > 5;
            ++r.idleTicks, r.idleAtEntry += entry;
            if (r.ended) ++r.afterEnd, r.afterEndAtEntry += entry;
        }
        if (o.state == 1 && o.aim) {
            ++r.framingTicks;
            for (const auto& s : list) {
                if (!s.air) continue;
                double p[3];
                CarrierFromAxis(s.al, s.lat, s.ht, p);
                if (p[1] < 150) continue;  // another flight's aircraft low in the pattern
                if (!InPicture(o.p, o.fovDeg, p)) {
                    if (r.allFramed && g_verbose) std::printf("     [%s %6.1f] %s out of the framed picture\n", label, t, s.name.c_str());
                    r.allFramed = false;
                }
            }
            const double d = std::hypot(o.p[0] - kIsland[0], o.p[2] - kIsland[2]);
            (void)d;
            if (r.framingTicks == 1) r.fovFirst = o.fovDeg;
            r.fovWidest = std::max(r.fovWidest, o.fovDeg);
        }
        if (o.state == 2 && o.aim) {
            ++r.followTicks;
            for (const auto& s : list) {
                if (s.name != o.who) continue;
                double p[3];
                CarrierFromAxis(s.al, s.lat, s.ht, p);
                double off = 0;
                if (!InPicture(o.p, o.fovDeg, p, &off)) r.selFramed = false;
            }
            const double d = std::hypot(o.p[0] - kIsland[0], o.p[2] - kIsland[2]);
            if (d > 2000) r.fovFollowFar = std::max(r.fovFollowFar, o.fovDeg);
        }
    }
    return r;
}

// 6: the camera itself, frame by frame. The DLL takes each aim point with the model time, its velocity from successive
// ones (lightly smoothed), and every frame extrapolates the newest one by its age (at most 0.5 s).
struct CamRun {
    int framing = 0, framingIn = 0, following = 0, followingIn = 0;
    double worst = 0;  // the followed aircraft's offset at its worst, in half pictures (1 = at the edge)
};
CamRun FlyCamera(const std::vector<Flight>& fl, int sel, double tEnd) {
    Tracker tr;
    Camera cam;
    memcpy(cam.pos, kIsland, sizeof(cam.pos));
    cam.restFovDeg = 48;
    lsodiag::AimCamera ac;
    memcpy(ac.pos, kIsland, sizeof(ac.pos));
    const double look[3] = {-103.4, 26.2, -4.3};
    const double rx = look[0] - kIsland[0], ry = look[1] - kIsland[1], rz = look[2] - kIsland[2];
    ac.restPan = std::atan2(rz, rx), ac.restTilt = std::atan2(ry, std::hypot(rx, rz)), ac.restFov = 48 * kDeg;
    ac.panRate = 60 * kDeg, ac.panRamp = 0.3, ac.panDeadband = 8 * kDeg, ac.panOnly = 1;
    lsodiag::PanState pan;
    pan.pan = ac.restPan;
    double tilt = ac.restTilt, fov = ac.restFov;
    lsodiag::AimTarget at;
    double sampleT = -1, nextStep = 0;
    Result o;
    CamRun r;
    const double dt = 1.0 / 60;
    for (double t = 0; t <= tEnd; t += dt) {
        if (t >= nextStep) {  // the hook's tick
            nextStep += 0.1;
            o = tr.Step(t, ListAt(fl, t), sel, cam);
            if (o.aim) {
                const double d = t - sampleT;
                if (at.on && d > 0.02 && d < 1.0)
                    for (int k = 0; k < 3; ++k) at.v[k] = 0.5 * at.v[k] + 0.5 * (o.p[k] - at.p[k]) / d;
                else if (!at.on)
                    at.v[0] = at.v[1] = at.v[2] = 0;
                memcpy(at.p, o.p, sizeof(at.p));
                at.on = at.free = true;
                at.fov = o.fovDeg * kDeg;
                sampleT = t;
            } else {
                at.on = false;
            }
        }
        at.age = t - sampleT;
        lsodiag::AutoAim(pan, tilt, fov, ac, at, dt);
        const double aim[3] = {kIsland[0] + 100 * std::cos(tilt) * std::cos(pan.pan), kIsland[1] + 100 * std::sin(tilt),
                               kIsland[2] + 100 * std::cos(tilt) * std::sin(pan.pan)};
        if (!o.aim) continue;
        const auto list = ListAt(fl, t);
        if (o.state == 1) {
            ++r.framing;
            bool all = true;
            for (const auto& s : list) {
                double p[3];
                CarrierFromAxis(s.al, s.lat, s.ht, p);
                if (s.air && p[1] > 150 && !InPicture(aim, fov / kDeg, p)) all = false;
            }
            r.framingIn += all;
        } else if (o.state == 2) {
            for (const auto& s : list) {
                if (s.name != o.who) continue;
                double p[3], off = 0;
                CarrierFromAxis(s.al, s.lat, s.ht, p);
                ++r.following;
                r.followingIn += InPicture(aim, fov / kDeg, p, &off);
                r.worst = std::max(r.worst, off);
            }
        }
    }
    return r;
}

Flight FourShip(double t0 = 0, bool land = true, int n = 4, double startX = -3 * kNm - 400, const char* prefix = "Hawk 1-") {
    Flight f;
    f.t0 = t0;
    for (int k = 0; k < n; ++k) {
        f.paths.push_back(CaseI(k, startX, 600, land));
        f.names.push_back(prefix + std::to_string(k + 1));
    }
    return f;
}

int main(int argc, char** argv) {
    g_verbose = argc > 1 && strcmp(argv[1], "-v") == 0;
    const char* posName[] = {"", "lead", "dash 2", "section lead", "dash 4"};
    // 1 + 2: a 4-ship, each position selected
    for (int sel = 1; sel <= 4; ++sel) {
        const Run r = Fly({FourShip()}, sel, 400, posName[sel]);
        const std::string tag = std::string(" (") + posName[sel] + ")";
        Check(r.acquired == 1, "1. acquired once" + tag);
        Check(r.acqLeadX >= kSternX - kGateAft && r.acqLeadX < kSternX,
              "1. acquired in the last 3/4 nm before the stern (lead " + std::to_string((kSternX - r.acqLeadX) / kNm) + " nm behind it)" + tag);
        Check(r.idleTicks > 0 && r.idleAtEntry == r.idleTicks && r.afterEnd > 0 && r.afterEndAtEntry == r.afterEnd,
              "0. waiting and after the end: aimed at the overhead entry" + tag);
        Check(r.allFramed && r.framingTicks > 100, "1. every aircraft in the picture while framed" + tag);
        Check(r.fovFirst > 0 && r.fovFirst < 10 && r.fovWidest > r.fovFirst,
              "1. framing: narrow far out (" + std::to_string(r.fovFirst) + " deg), wider close (" + std::to_string(r.fovWidest) + " deg)" + tag);
        Check(r.who == "Hawk 1-" + std::to_string(sel), "2. follows " + std::string(posName[sel]) + " after the break: " + r.who + tag);
        Check(r.selFramed && r.followTicks > 500, "2. it stays in the picture through the trap" + tag);
        Check(r.fovFollowFar > 0 && r.fovFollowFar < 4, "2. zoomed in on it far out (" + std::to_string(r.fovFollowFar) + " deg)" + tag);
        Check(r.ended == 1 && r.endWhy.find("taxiing out of the wires") != std::string::npos, "2. ends as it taxis out of the wires: " + r.endWhy + tag);
    }
    // 2b: the positions come from the formation, not from names or list order: names shuffled over the positions
    {
        Flight f = FourShip();
        f.names = {"Bravo", "Delta", "Alpha", "Charlie"};  // lead, dash 2, section lead, dash 4
        std::swap(f.paths[0], f.paths[3]), std::swap(f.names[0], f.names[3]);  // and listed in another order
        const char* want[] = {"", "Bravo", "Delta", "Alpha", "Charlie"};
        for (int sel = 1; sel <= 4; ++sel) {
            const Run r = Fly({f}, sel, 250, "shuffled");
            Check(r.who == want[sel], std::string("2. positions from the echelon: ") + posName[sel] + " = " + want[sel] + " (" + r.who + ")");
        }
    }
    // 3: a 2-ship with DASH 4 selected; a flight that does not break
    {
        const Run r = Fly({FourShip(0, true, 2)}, 4, 400, "2-ship");
        Check(r.who == "Hawk 1-2", "3. 2-ship, DASH 4 selected: follows dash 2 (" + r.who + ")");
        const Run nb = Fly({FourShip(0, false)}, 1, 200, "no break");
        Check(nb.acquired == 1 && nb.ended == 1 && nb.followT < 0 && nb.endWhy.find("no break") != std::string::npos,
              "3. a flight that does not break: framed, then ended (" + nb.endWhy + ")");
    }
    // 3b: two flights one after the other: the second is acquired after the first's tracking ended
    {
        const Run r = Fly({FourShip(), FourShip(200, true, 4, -3 * kNm - 400, "Hawk 2-")}, 1, 650, "two flights");
        Check(r.acquired == 2 && r.ended == 2, "3. two flights in turn: both tracked (" + std::to_string(r.acquired) + " acquired)");
    }
    // 4: not acquired
    {
        Flight f;  // Case III straight-in on the landing axis: 1200 ft, 150 kt
        Path p;
        double a[3], b[3];
        CarrierFromAxis(-11000, 0, 1200 * kFt, a);
        CarrierFromAxis(-200, 0, 15, b);
        p.to(a[0], a[1], a[2], 0);
        p.to(b[0], b[1], b[2], 77);
        f.paths.push_back(p);
        f.names.push_back("straight-in");
        const Run r = Fly({f}, 1, 150, "case III");
        Check(r.acquired == 0, "4. a Case III straight-in is not acquired");
    }
    {
        Flight f;  // heading away from the ship, astern, at 800 ft and 350 kt
        Path p;
        p.to(-300, 244, 300, 0);
        p.to(-9000, 244, 300, 170);
        f.paths.push_back(p);
        f.names.push_back("outbound");
        Check(Fly({f}, 1, 60, "outbound").acquired == 0, "4. an aircraft heading away is not acquired");
    }
    {
        Flight f = FourShip(0, true, 4, -100);  // first seen already past the stern
        Check(Fly({f}, 1, 120, "past stern").acquired == 0, "4. a flight first seen past the stern is not acquired");
    }
    {
        Flight f;  // slow (190 kt) and high (3000 ft)
        Path p, q;
        p.to(-6000, 244, 300, 0);
        p.to(2000, 244, 300, 98);
        q.to(-6000, 915, 300, 0);
        q.to(2000, 915, 300, 170);
        f.paths = {p, q};
        f.names = {"slow", "high"};
        Check(Fly({f}, 1, 90, "slow/high").acquired == 0, "4. too slow or too high: not acquired");
    }
    // 6: the camera's head
    for (int sel = 1; sel <= 4; sel += 3) {
        const CamRun c = FlyCamera({FourShip()}, sel, 400);
        const double fIn = c.framing ? 100.0 * c.framingIn / c.framing : 0, sIn = c.following ? 100.0 * c.followingIn / c.following : 0;
        if (g_verbose) std::printf("     camera %s: framed %d frames, %.1f%% all in; followed %d frames, %.1f%% in, worst %.2f half pictures\n",
                                   posName[sel], c.framing, fIn, c.following, sIn, c.worst);
        Check(c.framing > 500 && fIn >= 95, std::string("6. camera head: the flight in the picture ") + std::to_string(fIn) + "% of the time (" + posName[sel] + ")");
        Check(c.following > 5000 && sIn >= 98, std::string("6. camera head: the ") + posName[sel] + " in the picture " + std::to_string(sIn) + "% of the time");
    }
    // 4b: just outside the gate's windows (a 4-ship on the usual run-in otherwise)
    {
        auto variant = [&](double dAlt, double dTas, double dHdgDeg, const char* what) {
            Flight f = FourShip();
            for (auto& path : f.paths) {
                for (auto& q : path.pts) q.y += dAlt;
                if (dHdgDeg != 0) {  // the run-in rotated about its break point
                    const double c = std::cos(dHdgDeg * kDeg), s2 = std::sin(dHdgDeg * kDeg), bx = path.pts[1].x, bz = path.pts[1].z;
                    const double dx = path.pts[0].x - bx, dz = path.pts[0].z - bz;
                    path.pts[0].x = bx + dx * c - dz * s2, path.pts[0].z = bz + dx * s2 + dz * c;
                }
                if (dTas != 0) path.pts[1].speed += dTas;
            }
            Check(Fly({f}, 1, 60, what).acquired == 0, std::string("4. not acquired: ") + what);
        };
        variant(1150 * kFt - 800 * kFt, 0, 0, "at 1150 ft");
        variant(450 * kFt - 800 * kFt, 0, 0, "at 450 ft");
        variant(0, 430 * kKt - 350 * kKt, 0, "at 430 KCAS");
        variant(0, 0, 25, "track 25 deg off BRC");
        Flight ok = FourShip();
        for (auto& path : ok.paths) path.pts[1].speed += 385 * kKt - 350 * kKt;  // fast, but inside 400
        Check(Fly({ok}, 1, 60, "385 kt").acquired == 1, "4. acquired at 385 KCAS");
    }
    // 5: the hook's list
    {
        const auto v = Parse("Hawk%201-1%20%7C%20551|-5000.0|120.5|224.0|1|170.00|Hawk%201-1%20%7C%20551%20Boot|180.5|-3.0;16777481|-20.0|0.0|1.0|0|0.00|x");
        Check(v.size() == 2 && v[0].key == "Hawk 1-1 | 551" && v[0].name == "Hawk 1-1 | 551 Boot" && v[0].air && v[0].al == -5000 &&
                  v[0].tas == 180.5 && v[0].dh == -3.0 && v[1].tas < 0 &&
                  v[1].key == "16777481" && !v[1].air && v[1].ht == 1.0,
              "5. the hook's list parses");
    }
    std::printf("%d failure(s)\n", g_fail);
    return g_fail;
}
