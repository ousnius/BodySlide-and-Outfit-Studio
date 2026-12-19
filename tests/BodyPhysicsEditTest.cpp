#include "bodyphysics/SmpXmlEdit.h"
#include "components/CBPCPhysics.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>

using Catch::Approx;

namespace {
void WriteFile(const std::filesystem::path& path, const std::string& text) {
	std::filesystem::create_directories(path.parent_path());
	std::ofstream file(path, std::ios::binary);
	file << text;
}
}

TEST_CASE("CBPC config text gets changed values in place, with comments kept", "[BodyPhysicsEdit]") {
	const std::string text = "# Breasts\n"
							 "LBreast.stiffness 0.2 0.1   # soft\n"
							 "LBreast.damping 0.5 0.5\n"
							 "\n"
							 "RBreast.stiffness 0.2 0.1\n";

	std::map<std::pair<std::string, std::string>, std::pair<float, float>> values;
	values[{"LBreast", "stiffness"}] = {0.25f, 0.15f};
	values[{"LBreast", "gravityBias"}] = {1.0f, 0.5f};
	values[{"Belly", "damping"}] = {0.3f, 0.3f};

	const std::string updated = CBPC::PhysicsConfig::UpdateBounceText(text, values);

	CHECK(updated.find("LBreast.stiffness 0.25 0.15   # soft") != std::string::npos);
	// A missing setting goes after its section's last line, a new section at the end
	CHECK(updated.find("LBreast.damping 0.5 0.5\nLBreast.gravityBias 1 0.5\n") != std::string::npos);
	CHECK(updated.find("Belly.damping 0.3 0.3") > updated.find("RBreast.stiffness"));
	CHECK(updated.find("RBreast.stiffness 0.2 0.1") != std::string::npos);

	const auto sections = CBPC::PhysicsConfig::SectionsInBounceText(updated);
	CHECK(sections.count("LBreast") == 1);
	CHECK(sections.count("RBreast") == 1);
	CHECK(sections.count("Belly") == 1);
}

TEST_CASE("CBPC configs of a later folder take the place of the same files of an earlier one", "[BodyPhysicsEdit]") {
	namespace fs = std::filesystem;
	const fs::path root = fs::temp_directory_path() / "BodyPhysicsEditTest";
	fs::remove_all(root);

	const fs::path game = root / "game";
	const fs::path preset = root / "preset";
	WriteFile(game / "CBPCMasterConfig.txt", "[Settings]\nTuningMode = 0\nMalePhysics=0\n[ConfigMap]\nNPC L Breast=LBreast=IsFemale()\n");
	WriteFile(game / "CBPConfig_BBP.txt", "LBreast.stiffness 0.2 0.1\nLBreast.damping 0.5 0.5\n");
	WriteFile(game / "CBPConfig_belly.txt", "LBreast.amplitude 1.5 1.5\n");
	WriteFile(preset / "cbpconfig_bbp.txt", "LBreast.stiffness 0.4 0.3\n");
	WriteFile(preset / "CBPCMasterConfig.txt", "[Settings]\nTuningMode = 1\n[ConfigMap]\nNPC L Breast=LBreast=IsFemale()\n");

	CBPC::PhysicsConfig config;
	REQUIRE(config.Load(std::vector<std::string>{game.u8string(), preset.u8string()}));

	// The preset's BBP file replaced the game's: its damping is gone, back to the default
	CHECK(config.config100["LBreast"]["stiffness"] == Approx(0.4f));
	CHECK(config.config0["LBreast"]["damping"] == Approx(0.0f));
	CHECK(config.config100["LBreast"]["amplitude"] == Approx(1.5f));
	CHECK(config.tuningMode == 1);
	CHECK(config.valueSources[{"LBreast", "stiffness"}] == "cbpconfig_bbp.txt");
	CHECK(config.valueSources[{"LBreast", "amplitude"}] == "CBPConfig_belly.txt");
	CHECK(config.valueSources.count({"LBreast", "damping"}) == 0);
	CHECK(fs::path(fs::u8path(config.filePaths["cbpconfig_bbp.txt"])).parent_path() == preset);

	fs::remove_all(root);
}

TEST_CASE("SMP XML text gets changed bone values in place", "[BodyPhysicsEdit]") {
	std::string text = "<?xml version=\"1.0\"?>\n"
					   "<system>\n"
					   "\t<!-- <bone name=\"NPC L Butt\"> in a comment isn't a bone -->\n"
					   "\t<bone name=\"NPC L Butt\">\n"
					   "\t\t<mass>1.2</mass>\n"
					   "\t\t<inertia x=\"4\" y=\"4\" z=\"4\"/>\n"
					   "\t</bone>\n"
					   "\t<bone name=\"NPC R Butt\"/>\n"
					   "</system>\n";

	Physics::SmpBoneValues values;
	values.mass = 0.75f;
	values.inertia = nifly::Vector3(4.0f, 5.5f, 4.0f);
	values.linearDamping = 0.3f;

	REQUIRE(BodyPhysics::SmpXmlEdit::SetBoneValue(text, "NPC L Butt", "mass", values));
	REQUIRE(BodyPhysics::SmpXmlEdit::SetBoneValue(text, "NPC L Butt", "inertia.y", values));
	REQUIRE(BodyPhysics::SmpXmlEdit::SetBoneValue(text, "NPC L Butt", "linearDamping", values));
	REQUIRE(BodyPhysics::SmpXmlEdit::SetBoneValue(text, "NPC R Butt", "mass", values));
	CHECK_FALSE(BodyPhysics::SmpXmlEdit::SetBoneValue(text, "NPC Belly", "mass", values));

	CHECK(text.find("<!-- <bone name=\"NPC L Butt\"> in a comment isn't a bone -->") != std::string::npos);
	CHECK(text.find("\t\t<mass>0.75</mass>\n") != std::string::npos);
	CHECK(text.find("<inertia x=\"4\" y=\"5.5\" z=\"4\"/>") != std::string::npos);
	CHECK(text.find("\t\t<linearDamping>0.3</linearDamping>\n\t</bone>") != std::string::npos);
	// A bone without values of its own gets an element of its own
	CHECK(text.find("<bone name=\"NPC R Butt\">\n\t\t<mass>0.75</mass>\n\t</bone>") != std::string::npos);
}

TEST_CASE("SMP XML text gets changed joint values in place", "[BodyPhysicsEdit]") {
	std::string text = "<system>\n"
					   "\t<generic-constraint bodyA=\"L Breast01\" bodyB=\"L Breast00\">\n"
					   "\t\t<linearLowerLimit x=\"-3\" y=\"-0.2\" z=\"-3.5\" />\n"
					   "\t</generic-constraint>\n"
					   "</system>\n";

	Physics::SmpJointValues values;
	values.linearLowerLimit = nifly::Vector3(-2.5f, -0.2f, -3.5f);
	values.angularStiffness = nifly::Vector3(90.0f, 95.0f, 90.0f);

	REQUIRE(BodyPhysics::SmpXmlEdit::SetJointValue(text, "L Breast01", "L Breast00", "linearLowerLimit.x", values));
	REQUIRE(BodyPhysics::SmpXmlEdit::SetJointValue(text, "L Breast01", "L Breast00", "angularStiffness.y", values));
	CHECK_FALSE(BodyPhysics::SmpXmlEdit::SetJointValue(text, "R Breast01", "R Breast00", "linearLowerLimit.x", values));

	CHECK(text.find("<linearLowerLimit x=\"-2.5\" y=\"-0.2\" z=\"-3.5\" />") != std::string::npos);
	CHECK(text.find("\t\t<angularStiffness x=\"90\" y=\"95\" z=\"90\"/>\n\t</generic-constraint>") != std::string::npos);
}
