// Arresting wires: which cross-deck pendant an aircraft caught, and when it is back at the ready position.
//
// The Nimitz-class carriers' models have their four arresting wires on draw arguments 141..144
// (CoreMods/tech/USS_Nimitz/Database/USS_CVN_7x.lua: GT.animation_arguments.arresting_wires). The arguments only show
// or hide the wire's static geometry: a negative value or 1.0 hides it (range -1 .. 1). DCS hides the wire an aircraft
// has caught while it draws the "dynamic" wire that runs to the hook, and shows it again once that one is back at
// the ready position - so a hidden wire is a wire out of the ready position (the user, 2026-12-05). The DLL reads the
// four values whenever NGModel parses the PLAT's carrier for one of ILARTS's views (own_canopy.cpp's parse wrapper,
// which already reads every object's arguments) and WireState turns them into a mask. Pure arithmetic: used by
// arresting_wires.cpp and tools/wires_test.cpp.
#pragma once

namespace wires {

constexpr int kWires = 4;
constexpr int kFirstArg = 141;    // wire 1's draw argument; wires 2..4 follow
constexpr float kHide = 0.999f;   // at or above: hidden (1.0); below 0: hidden

// A wire's argument hides its static geometry: caught, the dynamic wire drawn instead.
inline bool Hidden(float v) { return v < 0.0f || v >= kHide; }

class WireState {
public:
    // The four arguments now; returns bit i = wire i + 1 is out (hidden).
    unsigned Update(const float* v) {
        unsigned m = 0;
        for (int i = 0; i < kWires; ++i)
            if (Hidden(v[i])) m |= 1u << i;
        mask_ = m;
        return m;
    }
    unsigned Mask() const { return mask_; }
    void Reset() { mask_ = 0; }

private:
    unsigned mask_ = 0;
};

// The lowest wire in a mask (1..4), 0 = none.
inline int FirstWire(unsigned mask) {
    for (int i = 0; i < kWires; ++i)
        if (mask & (1u << i)) return i + 1;
    return 0;
}

}  // namespace wires
