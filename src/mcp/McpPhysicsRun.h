/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "OutfitStudioMcp.h"
#include "physics/MotionTest.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

// The SMP physics of the loaded shapes, apart from the window's preview: built from the linked XMLs, or from one
// file for every shape. With motions, also what the character does while it runs. Poses the skeleton, so it has to
// live inside a McpPoseScope.
class McpPhysicsRun {
public:
	// Changes the text of a physics XML before it is used
	using XmlEdit = std::function<std::string(const std::string&)>;

	// xmlPath: a file for every outfit shape instead of the links of the NIFs, or empty
	McpPhysicsRun(OutfitStudioMcp& mcp, const std::string& xmlPath, const XmlEdit& xmlEdit = {});
	~McpPhysicsRun();

	size_t systems = 0;
	std::vector<std::string> warnings;
	Physics::Controller controller;
	Physics::MotionScript script;
	// The shapes as the sliders morph them, which is what they collide as
	std::map<std::string, std::vector<nifly::Vector3>> verts;

	// Loads the motions with their animations: the files in args["animations"] by motion name, or the game's own.
	// Throws when one can't be found or read.
	void LoadMotions(const std::vector<std::string>& motions, const nlohmann::json& args);

	// Gives the loaded shapes the vertices of the shapes of the same names in a NIF, e.g. a body collider built with
	// another preset. Returns the names of those it found. Throws when a vertex count differs.
	std::vector<std::string> UseShapesOf(const std::string& nifPath);

	// Properties of the animations argument for the schemas of tools
	static nlohmann::json MotionsSchema();
	static nlohmann::json AnimationsSchema();

private:
	OutfitStudioMcp& mcp;
};
