/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "Descriptions.h"

#include <algorithm>
#include <cctype>
#include <utility>

#include <wx/intl.h>

namespace BodyPhysics::Descriptions {

namespace {
std::string Lower(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return s;
}

// The axis a CBPC setting is about, from the letter after its name or before "max"/"min"/"default"
wxString AxisWord(char axis) {
	switch (axis) {
		case 'x': return _("sideways (X)");
		case 'y': return _("forward and back (Y)");
		case 'z': return _("up and down (Z)");
		default: return wxString();
	}
}

wxString AxisName(char axis) {
	return wxString(1, static_cast<char>(std::toupper(static_cast<unsigned char>(axis))));
}
}

wxString CbpcSetting(const std::string& key) {
	const std::string k = Lower(key);
	const char axis = !k.empty() && (k[0] == 'x' || k[0] == 'y' || k[0] == 'z') ? k[0] : 0;
	const char lastAxis = !k.empty() && (k.back() == 'x' || k.back() == 'y' || k.back() == 'z') ? k.back() : 0;
	const bool rot = k.size() > 3 && k.compare(k.size() - 3, 3, "rot") == 0;

	if (k == "stiffness")
		return _("How strongly the bone is pulled back to where the animation has it, like a spring. Higher is firmer and bounces faster; 0 lets it hang loose.");
	if (k == "stiffness2")
		return _("A second spring that grows with the distance squared: hardly felt near rest, strong far out. Keeps big swings from going too far.");
	if (k.rfind("stiffness2", 0) == 0)
		return _("Stiffness 2 for one direction or turn only, used for it instead of stiffness2.");
	if (k.rfind("stiffness", 0) == 0)
		return _("Stiffness for one direction or turn only, used for it instead of stiffness.");
	if (k == "damping")
		return _("How fast the bounce dies down. Higher stops the bone sooner; lower keeps it jiggling longer.");
	if (k.rfind("damping", 0) == 0)
		return _("Damping for one direction or turn only, used for it instead of damping.");
	if (k == "maxoffset")
		return _("The farthest the bone may move from its place, in any direction (the old single limit). The X, Y and Z min and max offsets give each direction its own limit.");
	if (k.rfind("collision", 0) == 0 && (k.find("maxoffset") != std::string::npos || k.find("minoffset") != std::string::npos)) {
		const char a = k.size() > 9 ? k[9] : 0;
		return wxString::Format(_("How far a collision may push the bone %s at most, in game units: max one way, min (negative) the other."), AxisWord(a));
	}
	if (axis && (k.find("maxoffset") != std::string::npos || k.find("minoffset") != std::string::npos)) {
		if (rot)
			return wxString::Format(_("The limit of the turn the movement %s becomes: max one way, min the other."), AxisWord(axis));
		return wxString::Format(
			_("How far the bone may move %s from its place, in game units: max one way, min (negative) the other. The bone stops there instead of stretching the body."),
			AxisWord(axis));
	}
	if (axis && k.find("defaultoffset") != std::string::npos)
		return wxString::Format(_("Moves the bone's resting place %s, in game units. The bone bounces around the new place."), AxisWord(axis));
	if (k == "cogoffset")
		return _("Center of gravity: how far along the bone its weight sits. Further out makes it swing more like a pendulum.");
	if (k == "gravitybias")
		return _("Pulls the bone down by this much, as if its weight dragged it: the sag. Turn the body to see it follow the real down.");
	if (k == "gravitycorrection")
		return _("Lifts the bone back up by this much, to make up for the sag gravity bias gives it at rest.");
	if (k == "gravityinvertedcorrection")
		return _("Lifts the bone when the body leans far over or lies down, so it doesn't fall the wrong way.");
	if (k == "gravityinvertedcorrectionstart" || k == "gravityinvertedcorrectionend")
		return _("The lean at which the inverted gravity correction starts and where it's full.");
	if (k == "timetick")
		return _("The length of one simulation step in milliseconds (4 by default). Smaller steps follow fast movement more closely.");
	if (k == "timetickrot")
		return _("Time tick for the turning, instead of time tick.");
	if (k == "timestep")
		return _("How much of its movement the bone makes in each step (1 by default). Lower makes it slower and softer, like moving through water.");
	if (k == "timesteprot")
		return _("Time step for the turning, instead of time step.");
	if (k.rfind("linear", 0) == 0 && k.size() == 7 && lastAxis)
		return wxString::Format(_("How much of the bounce moves the bone %s. 0 none, 1 all of it; more makes it bigger."), AxisWord(lastAxis));
	if (k.rfind("rotational", 0) == 0 && k.size() == 11 && lastAxis)
		return wxString::Format(_("How much of the bounce turns the bone around %s instead of only moving it."), AxisName(lastAxis));
	if (k.rfind("linear", 0) == 0 && k.find("rotation") != std::string::npos)
		return wxString::Format(_("How much movement along %s turns the bone around %s."), AxisName(k[6]), AxisName(lastAxis));
	if (k.find("spreadforce") != std::string::npos)
		return wxString::Format(_("Lets the bone's movement or turn along %s push it along %s as well, by this much."), AxisName(k[k.find("spreadforce") - 1]), AxisName(lastAxis));
	if (k == "forcemultipler")
		return _("Multiplies the forces the body's movement puts on the bone (1 by default).");
	if (k.find("pushup") != std::string::npos)
		return _("Lifts the breasts by this much while wearing clothes, light armor or heavy armor, as the name says.");
	if (k.find("amplitude") != std::string::npos && k != "amplitude")
		return _("Scales the bounce while wearing clothes, light armor or heavy armor, as the name says.");
	if (k == "amplitude")
		return _("Scales the whole bounce: 1 as it is, 2 double, 0.5 half.");
	if (k == "collisionfriction")
		return _("How much a collider slows the bone sliding along it: 0 slides freely, 1 sticks.");
	if (k == "collisionpenetration")
		return _("How far a collider may sink into the bone's shapes before it pushes.");
	if (k == "collisionmultipler")
		return _("How far a collision pushes the bone: 1 as far as the shapes overlap, more pushes it further.");
	if (k == "collisionmultiplerrot")
		return _("How much a collision turns the bone, as well as moving it.");
	if (k == "collisionelastic")
		return _("1: the bone springs back after a collision. 0: it stays where the collider pushed it.");
	if (k == "collisionelasticconstraints")
		return _("Whether the bone's movement limits (min and max offsets) still hold while a collision pushes it.");
	return {};
}

wxString SmpValue(const std::string& key) {
	const size_t dot = key.rfind('.');
	const std::string name = dot == std::string::npos ? key : key.substr(0, dot);
	const char axis = dot == std::string::npos ? 0 : key[dot + 1];
	const wxString onAxis = axis ? wxString::Format(_(" This is the %s axis of the joint, which the frame of the joint turns with the bone."), AxisName(axis)) : wxString();

	if (name == "mass")
		return _("The bone's weight. 0: the animation moves it. Above 0: the simulation does, and heavier bones swing with more momentum against their joints.");
	if (name == "inertia")
		return wxString::Format(_("How hard the bone is to turn around its %s axis. Higher turns slower."), AxisName(axis));
	if (name == "linearDamping" && !axis)
		return _("Slows the bone's movement every step, 0 to 1. Higher settles sooner, like moving through water.");
	if (name == "angularDamping" && !axis)
		return _("Slows the bone's turning every step, 0 to 1.");
	if (name == "friction")
		return _("How much the bone's collision shapes grip what they slide along.");
	if (name == "rollingFriction")
		return _("How much the bone's collision shapes resist rolling along a surface.");
	if (name == "restitution")
		return _("How bouncy its collisions are: 0 no bounce back, 1 a full one.");
	if (name == "gravity-factor")
		return _("How much gravity pulls the bone, 0 to 1. Turn the body to see it follow the real down.");
	if (name == "wind-factor")
		return _("How much the wind pushes the bone: 0 not at all, 1 as it is, 2 double.");
	if (name == "margin-multiplier")
		return _("Scales the margin around the bone's collision shapes, the gap they keep from what they collide with. The world is built again for it.");
	if (name == "linearLowerLimit" || name == "linearUpperLimit")
		return _("How far the bone may move away from its joint, in game units: the lower (negative) and the upper end. A lower end above the upper end frees the axis.") + onAxis;
	if (name == "angularLowerLimit" || name == "angularUpperLimit")
		return _("How far the bone may turn at its joint, in radians (0.1 is about 6 degrees): the lower and the upper end.") + onAxis;
	if (name == "linearStiffness")
		return _("The spring pulling the bone back to its rest point. Higher is firmer and bounces faster.") + onAxis;
	if (name == "angularStiffness")
		return _("The spring turning the bone back to its rest angle. Higher is firmer.") + onAxis;
	if (name == "linearDamping")
		return _("How fast the joint's moving spring calms down. Higher stops the bounce sooner.") + onAxis;
	if (name == "angularDamping")
		return _("How fast the joint's turning spring calms down.") + onAxis;
	if (name == "linearEquilibrium")
		return _("Where the spring wants the bone, from the joint, in game units: the place it settles at.") + onAxis;
	if (name == "angularEquilibrium")
		return _("The angle the spring wants the bone at, in radians.") + onAxis;
	if (name == "linearBounce" || name == "angularBounce")
		return _("How much the bone bounces back off the limits: 0 stops dead, 1 a full rebound.") + onAxis;
	return {};
}

wxString SmpLabel(const std::string& key) {
	static const std::pair<const char*, const char*> names[] = {
		{"mass", "Mass"},
		{"inertia", "Inertia"},
		{"linearDamping", "Move damping"},
		{"angularDamping", "Turn damping"},
		{"friction", "Friction"},
		{"rollingFriction", "Rolling friction"},
		{"restitution", "Bounciness"},
		{"gravity-factor", "Gravity"},
		{"wind-factor", "Wind"},
		{"margin-multiplier", "Margin"},
		{"linearLowerLimit", "Move limit -"},
		{"linearUpperLimit", "Move limit +"},
		{"angularLowerLimit", "Turn limit -"},
		{"angularUpperLimit", "Turn limit +"},
		{"linearStiffness", "Move stiffness"},
		{"angularStiffness", "Turn stiffness"},
		{"linearEquilibrium", "Move rest"},
		{"angularEquilibrium", "Turn rest"},
		{"linearBounce", "Move bounce"},
		{"angularBounce", "Turn bounce"},
	};

	const size_t dot = key.rfind('.');
	const std::string name = dot == std::string::npos ? key : key.substr(0, dot);
	wxString label = wxString::FromUTF8(name);
	for (auto& [xmlName, shown] : names)
		if (name == xmlName)
			label = wxGetTranslation(shown);

	if (dot != std::string::npos)
		label += " " + AxisName(key[dot + 1]);
	return label;
}

} // namespace BodyPhysics::Descriptions
