#include "files/PluginHeadParts.h"

#include <catch2/catch_test_macros.hpp>

#include <sstream>
#include <string>

namespace {
std::string U32(uint32_t v) {
	return std::string(reinterpret_cast<const char*>(&v), 4);
}

std::string Field(const std::string& type, const std::string& data) {
	const uint16_t size = static_cast<uint16_t>(data.size());
	return type + std::string(reinterpret_cast<const char*>(&size), 2) + data;
}

std::string Text(const std::string& type, const std::string& text) {
	return Field(type, text + '\0');
}

std::string Record(const std::string& type, uint32_t formId, const std::string& data, uint32_t flags = 0) {
	return type + U32(static_cast<uint32_t>(data.size())) + U32(flags) + U32(formId) + std::string(8, '\0') + data;
}

std::string Group(const std::string& type, const std::string& records) {
	return "GRUP" + U32(static_cast<uint32_t>(records.size() + 24)) + type + U32(0) + std::string(8, '\0') + records;
}

std::string Plugin() {
	// A field too long for its 16 bit size has the size in an XXXX field before it
	const std::string huge(70000, 'x');
	return Record("TES4", 0, Field("HEDR", std::string(12, '\0'))) + Group("ARMO", Record("ARMO", 0x801, Text("EDID", "Wig"))) +
		   Group("HDPT",
				 Record("HDPT", 0x900, Text("EDID", "HairBraids") + Text("MODL", "Hair\\Braids.nif") + Field("HNAM", U32(0x901))) +
					 Record("HDPT", 0x901, Text("EDID", "HairBraidsLine") + Field("XXXX", U32(70000)) + "MODT" + std::string(2, '\0') + huge + Text("MODL", "Hair\\BraidsHL.nif")) +
					 Record("HDPT", 0x902, "compressed", 0x00040000) + Record("HDPT", 0x903, Text("EDID", "HairBraidsElf") + Text("MODL", "hair/braids.NIF"))) +
		   Group("RACE", Record("RACE", 0x904, Text("EDID", "Elf")));
}
} // namespace

TEST_CASE("Head parts are read from a plugin", "[PluginHeadParts]") {
	std::istringstream stream(Plugin());
	PluginHeadParts plugin;
	REQUIRE(plugin.Load(stream));
	REQUIRE(plugin.Parts().size() == 3);
	CHECK(plugin.CompressedParts() == 1);

	const auto braids = plugin.WithModel("meshes/hair/braids.nif");
	REQUIRE(braids.size() == 2);
	CHECK(braids[0]->editorId == "HairBraids");
	CHECK(braids[1]->editorId == "HairBraidsElf");
	REQUIRE(braids[0]->extraParts == std::vector<uint32_t>{0x901});
	REQUIRE(plugin.Find(0x901));
	CHECK(plugin.Find(0x901)->model == "Hair\\BraidsHL.nif");
	CHECK_FALSE(plugin.Find(0x999));
	CHECK(plugin.WithModel("Hair\\Other.nif").empty());
}

TEST_CASE("Files that aren't plugins are refused", "[PluginHeadParts]") {
	PluginHeadParts plugin;
	std::istringstream empty;
	CHECK_FALSE(plugin.Load(empty));
	std::istringstream text("This is a text file, long enough for a header.");
	CHECK_FALSE(plugin.Load(text));
	// Cut off inside the head parts
	const std::string whole = Plugin();
	std::istringstream cut(whole.substr(0, whole.find("HairBraidsElf")));
	CHECK_FALSE(plugin.Load(cut));
}
