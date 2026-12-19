/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include <string>

#include <wx/string.h>

// What the physics settings do, for the tooltips of their names, and the short names they're shown with
namespace BodyPhysics::Descriptions {

// A CBPC setting of a CBPConfig section, like "stiffness" or "Xmaxoffset". Empty if it isn't known.
wxString CbpcSetting(const std::string& key);

// A value of an SMP bone or joint, like "mass" or "linearLowerLimit.x"
wxString SmpValue(const std::string& key);
// The short name an SMP value is shown with
wxString SmpLabel(const std::string& key);

} // namespace BodyPhysics::Descriptions
