/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include <cstdint>
#include <istream>
#include <string>
#include <vector>

// The head parts (HDPT records: hair, hairlines, scars...) of a Skyrim plugin. In game, the mesh of a head part is named
// after its editor ID, not after the shape in the NIF.
class PluginHeadParts {
public:
	struct Part {
		uint32_t formId = 0;
		std::string editorId;
		std::string model; // Relative to meshes, as in the plugin
		std::vector<uint32_t> extraParts; // Form IDs, in the numbering of this plugin
	};

	// Returns false when the stream isn't a plugin or is cut off
	bool Load(std::istream& stream);

	const std::vector<Part>& Parts() const { return parts; }
	// Records left out because they are compressed
	size_t CompressedParts() const { return compressed; }

	const Part* Find(uint32_t formId) const;
	// The parts with this model. Case and the kind of slashes don't matter, nor does a leading meshes folder.
	std::vector<const Part*> WithModel(const std::string& model) const;

private:
	std::vector<Part> parts;
	size_t compressed = 0;
};
