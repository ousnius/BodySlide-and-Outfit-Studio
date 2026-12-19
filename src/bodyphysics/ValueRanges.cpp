/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "ValueRanges.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <unordered_map>

namespace BodyPhysics {

namespace {
std::string Lower(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return s;
}

// Rounded away from 0 to one significant digit, like the tables
float RoundOut(float v) {
	if (v == 0.0f)
		return 0.0f;
	const float a = std::fabs(v);
	const float p = std::pow(10.0f, std::floor(std::log10(a)));
	return std::copysign(std::ceil(a / p - 1e-6f) * p, v);
}
}

ValueRange SmpValueRange(const std::string& key) {
	// By the value without its axis: 44 SMP body XMLs (3BA, SOFTBODY, HIMBO, XPMSSE's Softbody copies), the male genital
	// XMLs left out for their outlying values
	static const std::unordered_map<std::string, ValueRange> table = {
		{"mass", {0.0f, 20.0f}},
		{"inertia", {0.0f, 60.0f}},
		{"linearDamping", {0.0f, 1.0f}},
		{"angularDamping", {0.0f, 1.0f}},
		{"friction", {0.0f, 0.4f}},
		{"rollingFriction", {0.0f, 0.2f}},
		{"restitution", {0.0f, 0.8f}},
		{"margin-multiplier", {0.0f, 2.0f}},
		{"gravity-factor", {0.0f, 1.0f}},
		{"wind-factor", {0.0f, 1.0f}},
		{"linearLowerLimit", {-30.0f, 30.0f}},
		{"linearUpperLimit", {-30.0f, 30.0f}},
		{"angularLowerLimit", {-2.0f, 2.0f}},
		{"angularUpperLimit", {-2.0f, 2.0f}},
		{"linearStiffness", {0.0f, 3000.0f}},
		{"angularStiffness", {0.0f, 10000.0f}},
		{"linearDamping.joint", {0.0f, 1000.0f}},
		{"angularDamping.joint", {0.0f, 1000.0f}},
		{"linearEquilibrium", {-5.0f, 5.0f}},
		{"angularEquilibrium", {-0.3f, 0.3f}},
		{"linearBounce", {0.0f, 2.0f}},
		{"angularBounce", {0.0f, 0.5f}},
	};

	std::string base = key;
	const bool axis = base.size() > 2 && base[base.size() - 2] == '.';
	if (axis)
		base = base.substr(0, base.size() - 2);
	// A joint's damping (per axis) is another value than a bone's
	if (axis && (base == "linearDamping" || base == "angularDamping"))
		base += ".joint";

	auto it = table.find(base);
	return it == table.end() ? ValueRange{0.0f, 1.0f} : it->second;
}

ValueRange CbpcValueRange(const std::string& key, float current) {
	// 24 CBPConfig files of the load order, 83 settings
	static const std::unordered_map<std::string, ValueRange> table = {
		{"amplitude", {0.0f, 1.0f}},
		{"breastclothedamplitude", {0.0f, 1.0f}},
		{"breastclothedpushup", {0.0f, 1.0f}},
		{"breastheavyarmoredamplitude", {0.0f, 1.0f}},
		{"breastheavyarmoredpushup", {0.0f, 1.0f}},
		{"breastlightarmoredamplitude", {0.0f, 1.0f}},
		{"breastlightarmoredpushup", {0.0f, 1.0f}},
		{"collisionelastic", {0.0f, 1.0f}},
		{"collisionfriction", {0.0f, 0.8f}},
		{"collisionmultipler", {0.0f, 3.0f}},
		{"collisionmultiplerrot", {0.0f, 1.0f}},
		{"collisionpenetration", {0.0f, 1.0f}},
		{"collisionxmaxoffset", {0.0f, 100.0f}},
		{"collisionxminoffset", {-100.0f, 0.0f}},
		{"collisionymaxoffset", {0.0f, 100.0f}},
		{"collisionyminoffset", {-100.0f, 0.0f}},
		{"collisionzmaxoffset", {0.0f, 100.0f}},
		{"collisionzminoffset", {-100.0f, 0.0f}},
		{"damping", {0.0f, 0.2f}},
		{"dampingx", {0.0f, 0.08f}},
		{"dampingxrot", {0.0f, 0.08f}},
		{"dampingy", {0.0f, 0.08f}},
		{"dampingyrot", {0.0f, 0.08f}},
		{"dampingz", {0.0f, 0.08f}},
		{"dampingzrot", {0.0f, 0.05f}},
		{"gravitybias", {0.0f, 0.05f}},
		{"gravitycorrection", {-0.6f, 0.0f}},
		{"gravityinvertedcorrection", {-9.0f, 0.0f}},
		{"gravityinvertedcorrectionend", {0.0f, 1.0f}},
		{"gravityinvertedcorrectionstart", {0.0f, 0.8f}},
		{"linearx", {0.0f, 3.0f}},
		{"linearxrotationx", {0.0f, 1.0f}},
		{"linearxrotationy", {0.0f, 1.0f}},
		{"linearxrotationz", {0.0f, 1.0f}},
		{"linearxspreadforcey", {0.0f, 1.0f}},
		{"linearxspreadforcez", {0.0f, 0.4f}},
		{"lineary", {0.0f, 2.0f}},
		{"linearyrotationx", {0.0f, 1.0f}},
		{"linearyrotationy", {0.0f, 1.0f}},
		{"linearyrotationz", {0.0f, 1.0f}},
		{"linearyspreadforcex", {0.0f, 1.0f}},
		{"linearyspreadforcez", {0.0f, 1.0f}},
		{"linearz", {0.0f, 2.0f}},
		{"linearzrotationx", {0.0f, 1.0f}},
		{"linearzrotationy", {0.0f, 1.0f}},
		{"linearzrotationz", {0.0f, 1.0f}},
		{"linearzspreadforcex", {-0.4f, 0.4f}},
		{"linearzspreadforcey", {0.0f, 1.0f}},
		{"maxoffset", {0.0f, 7.0f}},
		{"rate", {0.0f, 200.0f}},
		{"rotationalx", {0.0f, 0.2f}},
		{"rotationaly", {0.0f, 0.3f}},
		{"rotationalz", {-0.3f, 0.3f}},
		{"stiffness", {0.0f, 0.04f}},
		{"stiffness2", {0.0f, 0.03f}},
		{"stiffness2x", {0.0f, 0.03f}},
		{"stiffness2xrot", {0.0f, 0.03f}},
		{"stiffness2y", {0.0f, 0.03f}},
		{"stiffness2yrot", {0.0f, 0.03f}},
		{"stiffness2z", {0.0f, 0.03f}},
		{"stiffness2zrot", {0.0f, 0.02f}},
		{"stiffnessx", {0.0f, 0.03f}},
		{"stiffnessxrot", {0.0f, 0.02f}},
		{"stiffnessy", {0.0f, 0.03f}},
		{"stiffnessyrot", {0.0f, 0.02f}},
		{"stiffnessz", {0.0f, 0.03f}},
		{"stiffnesszrot", {0.0f, 0.02f}},
		{"timestep", {0.0f, 0.9f}},
		{"timesteprot", {0.0f, 0.9f}},
		{"timetick", {0.0f, 20.0f}},
		{"timetickrot", {0.0f, 3.0f}},
		{"xmaxoffset", {0.0f, 4.0f}},
		{"xmaxoffsetrot", {0.0f, 3.0f}},
		{"xminoffset", {-4.0f, 0.0f}},
		{"xminoffsetrot", {-3.0f, 0.0f}},
		{"ymaxoffset", {0.0f, 4.0f}},
		{"ymaxoffsetrot", {0.0f, 3.0f}},
		{"yminoffset", {-4.0f, 0.0f}},
		{"yminoffsetrot", {-3.0f, 0.0f}},
		{"zmaxoffset", {0.0f, 4.0f}},
		{"zmaxoffsetrot", {0.0f, 3.0f}},
		{"zminoffset", {-5.0f, 0.0f}},
		{"zminoffsetrot", {-3.0f, 0.0f}},

	};

	auto it = table.find(Lower(key));
	if (it != table.end())
		return it->second;

	// Not in the table: twice the value it has, the same side of 0
	if (current == 0.0f)
		return {0.0f, 1.0f};
	const float out = RoundOut(current * 2.0f);
	return current > 0.0f ? ValueRange{0.0f, out} : ValueRange{out, 0.0f};
}

} // namespace BodyPhysics
