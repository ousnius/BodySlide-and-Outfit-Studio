/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include <string>

namespace BodyPhysics {

// The span a value's slider covers. Taken from the body physics of a large load order (the SMP body XMLs and the CBPC
// configs), rounded away from 0 to one significant digit; values that are never below 0 start at 0. A value typed in can
// be outside it; the slider then sits at its end.
struct ValueRange {
	float min = 0.0f;
	float max = 1.0f;
	bool Contains(float v) const { return v >= min && v <= max; }
};

// An SMP bone or joint value, like "mass" or "linearLowerLimit.x"
ValueRange SmpValueRange(const std::string& key);
// A CBPC setting, like "stiffness" or "Xmaxoffset" (case doesn't matter). One the table doesn't know gets a span around
// the value it has.
ValueRange CbpcValueRange(const std::string& key, float current);

} // namespace BodyPhysics
