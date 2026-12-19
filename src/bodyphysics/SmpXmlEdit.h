/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "physics/Controller.h"

#include <string>

// Writes changed values into the text of an HDT-SMP physics XML, leaving the rest of the text as it is: its layout,
// comments and everything the preview doesn't edit.
namespace BodyPhysics::SmpXmlEdit {

// Writes one value into the first <bone name="bone"> element, like HDT-SMP uses the first one: the text of <key>, or
// one attribute of a vector element like <inertia x="" y="" z=""/>. An element the bone doesn't have yet is added,
// with all three values of a vector from "values". False if the XML has no element for the bone.
bool SetBoneValue(std::string& text, const std::string& bone, const std::string& key, const Physics::SmpBoneValues& values);

// The same for the first <generic-constraint bodyA="bodyA" bodyB="bodyB">
bool SetJointValue(std::string& text, const std::string& bodyA, const std::string& bodyB, const std::string& key, const Physics::SmpJointValues& values);

} // namespace BodyPhysics::SmpXmlEdit
