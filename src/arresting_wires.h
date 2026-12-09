// Arresting wires of the PLAT's carrier (wires.h): the values of its draw arguments 141..144, read when NGModel
// parses the carrier for one of ILARTS's views (own_canopy.cpp's parse wrapper), and which wires are out of the
// ready position. Needs the own-canopy parse hook installed (OWN_CANOPY on in the hook).
#pragma once

#include <cstddef>
#include <string>

namespace lsodiag {

// The carrier to watch, by its DCS type ("CVN_71" .. "CVN_75"; anything else or "" = none). Lua thread.
void WiresWatch(const char* carrierType);
// For the parse wrapper: a generation number that changes with the watch, and whether a model name is the watched
// carrier's (case-insensitive: the type in the model's name, e.g. "Nimitz_CVN_71").
long WiresGeneration();
bool WiresModelMatches(const char* modelName);
// From the parse wrapper (any thread): the watched carrier's arguments, as parsed for one of ILARTS's views.
void WiresNote(const float* args, size_t count, const char* modelName);
// Lua thread, ~10 times a second: "mask age_ms v1 v2 v3 v4 model" (mask: bit i = wire i + 1 hidden, i.e. caught and
// not yet back at the ready position: wires.h), or "none" when the carrier has not been parsed in the last 2 s.
std::string WiresPoll();
void WiresReset();

}  // namespace lsodiag
