/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include <string>
#include <utility>
#include <vector>

namespace BodyPhysics {

// A JSON value, enough for FSMP's configs.json and its presets. Objects keep their keys in order, so a file is
// written back laid out as it was read.
struct FsmpJson {
	enum class Type { Null, Bool, Number, String, Array, Object };

	Type type = Type::Null;
	bool boolean = false;
	double number = 0.0;
	// The number was written without a decimal point, and is written back so
	bool integer = false;
	std::string text;
	std::vector<FsmpJson> items;
	std::vector<std::pair<std::string, FsmpJson>> members;

	static bool Parse(const std::string& text, FsmpJson& out, std::string* errorOut = nullptr);
	// The value as JSON, indented by two spaces a level like FSMP's own files
	std::string Write(int indent = 0) const;

	const FsmpJson* Find(const std::string& key) const;
	FsmpJson* Find(const std::string& key);
	// The member, added at the end if it isn't there
	FsmpJson& Member(const std::string& key);
	// "section.key"
	const FsmpJson* FindPath(const std::string& path) const;
	FsmpJson& MemberPath(const std::string& path);
	// The values of "other" over these, key by key, the way FSMP reads userConfigs.json over configs.json
	void MergeFrom(const FsmpJson& other);
};

// FSMP's settings, as the FSMP page shows them
struct FsmpSettingInfo {
	enum class Kind { Bool, Int, Float };

	const char* key;
	const char* group;
	const char* label;
	const char* description;
	Kind kind;
	double min;
	double max;
	// The preview's simulation uses it; the others only matter in the game, where there are many actors
	bool usedByPreview;
	// What FSMP takes when the file doesn't have it
	double defaultValue;
};

const std::vector<FsmpSettingInfo>& FsmpSettings();
const FsmpSettingInfo* FindFsmpSetting(const std::string& key);

} // namespace BodyPhysics
