#include "components/CBPCPhysics.h"
#include "files/CBPCollisionFile.h"

#include "NifFile.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <sstream>

using namespace nifly;
using Catch::Approx;

namespace {
const char* const masterConfig = R"([Settings]
MalePhysics=0

[ConfigMap]   # node = section = conditions
NPC L Breast=Breast=IsFemale()
<
L Breast01=Breast1=IsFemale()
L Breast02=Breast2
>
NPC Belly=Belly=NOT IsFemale()
NPC R Breast=Other
NPC R Breast=OtherAgain
)";

const char* const bounceConfig = R"(# a comment
Breast.stiffness 0.1
Breast.damping 0.1
Breast.linearX 1
Breast.linearY 1
Breast.linearZ 1
Breast.Xmaxoffset 5 4   # weight 100, then weight 0
Tuning.rate 0
)";

CBPC::PhysicsConfig ReadConfig(const char* master, const char* bounce) {
	CBPC::PhysicsConfig config;
	std::istringstream masterStream(master);
	config.ParseMaster(masterStream, "CBPCMasterConfig.txt");
	config.ApplyDefaults();
	std::istringstream bounceStream(bounce);
	config.ParseBounce(bounceStream, "CBPConfig.txt");
	return config;
}

// A spine with a breast in front of it and a hand beside the breast
NifFile MakeSkeleton() {
	NifFile nif;
	nif.Create(NiVersion::getSSE());

	NiNode* spine = nif.AddNode("NPC Spine2 [Spn2]", MatTransform());

	MatTransform breast;
	breast.translation = Vector3(0.0f, 5.0f, 0.0f);
	nif.AddNode("NPC L Breast", breast, spine);

	MatTransform hand;
	hand.translation = Vector3(1.0f, 5.0f, 0.0f);
	nif.AddNode("Hand", hand, spine);
	return nif;
}

// The spine, moved sideways by the animation
CBPC::Simulation::PoseLookup SpineAt(const float& x) {
	return [&x](const std::string& name, MatTransform& world) {
		if (name != "NPC Spine2 [Spn2]")
			return false;

		world = MatTransform();
		world.translation = Vector3(x, 0.0f, 0.0f);
		return true;
	};
}
}

TEST_CASE("CBPC master configs map nodes to sections in groups", "[CBPCPhysics]") {
	auto config = ReadConfig(masterConfig, bounceConfig);

	REQUIRE(config.nodeGroups.size() == 4);
	CHECK(config.nodeGroups[0] == std::vector<std::string>{"NPC L Breast"});
	CHECK(config.nodeGroups[1] == std::vector<std::string>{"L Breast01", "L Breast02"});
	CHECK(config.nodeGroups[2] == std::vector<std::string>{"NPC Belly"});
	CHECK(config.nodeGroups[3] == std::vector<std::string>{"NPC R Breast"});

	// A later line maps an already listed node to another section without listing it again
	CHECK(config.configMap["NPC R Breast"] == "OtherAgain");
	CHECK(config.configMap["NPC L Breast"] == "Breast");
	CHECK(config.configMap["L Breast02"] == "Breast2");
	CHECK(config.nodeConditions["NPC Belly"] == "NOT IsFemale()");
	CHECK(config.nodeConditions.count("L Breast02") == 0);
}

TEST_CASE("CBPC bounce configs give weight 100 and weight 0 values over the defaults", "[CBPCPhysics]") {
	auto config = ReadConfig(masterConfig, bounceConfig);

	CHECK(config.config100["Breast"]["stiffness"] == Approx(0.1f));
	CHECK(config.config0["Breast"]["stiffness"] == Approx(0.1f));
	CHECK(config.config100["Breast"]["Xmaxoffset"] == Approx(5.0f));
	CHECK(config.config0["Breast"]["Xmaxoffset"] == Approx(4.0f));

	// Sections the master configs name start from CBPC's defaults
	CHECK(config.config100["Breast1"]["timetick"] == Approx(4.0f));
	CHECK(config.config100["Breast1"]["linearXrotationY"] == Approx(1.0f));
	CHECK(config.config0["Breast2"]["collisionFriction"] == Approx(0.8f));

	// Settings with conditions only apply to some actors
	std::istringstream conditional("Conditions = IsFemale()\nBreast.stiffness 0.5\n");
	config.ParseBounce(conditional, "CBPConfig_Conditional.txt");
	CHECK(config.config100["Breast"]["stiffness"] == Approx(0.1f));
	CHECK(config.warnings.size() == 1);
}

TEST_CASE("CBPC settings written as one config file read back the same", "[CBPCPhysics]") {
	auto config = ReadConfig(masterConfig, bounceConfig);

	// A change at the default value is written too when asked for
	config.config100["Breast"]["damping"] = 0.37f;
	config.config0["Breast"]["damping"] = 0.21f;
	config.config100["Breast1"]["timetick"] = 4.0f;
	const std::string text = config.ToBounceText({"Breast", "Breast1"}, {{"Breast1", "timetick"}});

	CHECK(text.find("Breast.damping 0.37 0.21") != std::string::npos);
	CHECK(text.find("Breast.Xmaxoffset 5 4") != std::string::npos);
	CHECK(text.find("Breast1.timetick 4 4") != std::string::npos);
	// Defaults that weren't changed are left out
	CHECK(text.find("Breast1.collisionFriction") == std::string::npos);

	// Read after the original configs, it gives the same values
	auto reread = ReadConfig(masterConfig, "");
	std::istringstream written(text);
	reread.ParseBounce(written, "CBPConfig_zz_BodyPhysics.txt");
	CHECK(reread.config100["Breast"]["damping"] == Approx(0.37f));
	CHECK(reread.config0["Breast"]["damping"] == Approx(0.21f));
	CHECK(reread.config100["Breast"]["stiffness"] == Approx(0.1f));
	CHECK(reread.config0["Breast"]["Xmaxoffset"] == Approx(4.0f));
}

TEST_CASE("CBPC conditions only know the actor's sex", "[CBPCPhysics]") {
	CHECK(CBPC::EvaluateConditions("", false));
	CHECK(CBPC::EvaluateConditions("IsFemale()", true));
	CHECK_FALSE(CBPC::EvaluateConditions("IsFemale()", false));
	CHECK(CBPC::EvaluateConditions("NOT IsFemale()", false));
	CHECK_FALSE(CBPC::EvaluateConditions("IsFemale() AND IsRaceName(Nord)", true));
	CHECK(CBPC::EvaluateConditions("IsRaceName(Nord) OR IsFemale()", true));
	CHECK(CBPC::EvaluateConditions("IsFemale() AND IsRaceName(Nord) OR IsFemale()", true));
}

TEST_CASE("CBPC simulation lags a node behind its moving parent and settles it again", "[CBPCPhysics]") {
	auto config = ReadConfig(masterConfig, bounceConfig);

	CBPC::Simulation simulation;
	simulation.SetSkeleton(MakeSkeleton());
	simulation.Build(config, nullptr, true, 100.0f);

	// The belly is for males only, the chain and the right breast aren't in the skeleton
	CHECK(simulation.GetNodeCount() == 1);
	CHECK(simulation.GetMissingNodes() == std::vector<std::string>{"L Breast01", "L Breast02", "NPC R Breast"});

	float spineX = 0.0f;
	const auto pose = SpineAt(spineX);

	simulation.Step(1.0f / 60.0f, pose);
	REQUIRE(simulation.GetOverrides().count("NPC L Breast") == 1);
	CHECK(simulation.GetOverrides().at("NPC L Breast").translation.x == Approx(0.0f).margin(0.001f));
	CHECK(simulation.GetOverrides().at("NPC L Breast").translation.y == Approx(5.0f).margin(0.001f));

	// The body moves sideways, the breast follows late
	spineX = 3.0f;
	simulation.Step(1.0f / 60.0f, pose);
	const float lagging = simulation.GetOverrides().at("NPC L Breast").translation.x;
	CHECK(lagging < 3.0f - 0.1f);

	for (int i = 0; i < 600; i++)
		simulation.Step(1.0f / 60.0f, pose);

	CHECK(simulation.GetOverrides().at("NPC L Breast").translation.x == Approx(3.0f).margin(0.05f));
}

TEST_CASE("CBPC simulation steps once per game frame at the game's frame rate", "[CBPCPhysics]") {
	CBPC::Simulation simulation;
	CHECK(simulation.GetGameFps() == Approx(60.0f));
	simulation.SetGameFps(0.0f);
	CHECK(simulation.GetGameFps() == Approx(60.0f));
	simulation.SetGameFps(1000.0f);
	CHECK(simulation.GetGameFps() == Approx(240.0f));

	// The first frame after the body moves: a shorter frame moves the breast a different amount
	auto firstFrame = [](float fps) {
		auto config = ReadConfig(masterConfig, bounceConfig);
		CBPC::Simulation sim;
		sim.SetSkeleton(MakeSkeleton());
		sim.SetGameFps(fps);
		sim.Build(config, nullptr, true, 100.0f);

		float spineX = 0.0f;
		const auto pose = SpineAt(spineX);
		sim.Step(1.0f / fps, pose);
		spineX = 3.0f;
		sim.Step(1.0f / fps, pose);
		const float first = sim.GetOverrides().at("NPC L Breast").translation.x;

		for (int i = 0; i < 1000; i++)
			sim.Step(1.0f / fps, pose);
		return std::make_pair(first, sim.GetOverrides().at("NPC L Breast").translation.x);
	};

	const auto at60 = firstFrame(60.0f);
	const auto at82 = firstFrame(82.0f);
	CHECK(at60.first < 3.0f - 0.1f);
	CHECK(at82.first < 3.0f - 0.1f);
	CHECK(at60.first != Approx(at82.first).margin(0.001f));
	// Both come to rest in the same place
	CHECK(at60.second == Approx(3.0f).margin(0.05f));
	CHECK(at82.second == Approx(3.0f).margin(0.05f));
}

TEST_CASE("CBPC simulation keeps the nodes in place after a long pause", "[CBPCPhysics]") {
	auto config = ReadConfig(masterConfig, bounceConfig);

	CBPC::Simulation simulation;
	simulation.SetSkeleton(MakeSkeleton());
	simulation.Build(config, nullptr, true, 100.0f);

	float spineX = 0.0f;
	const auto pose = SpineAt(spineX);
	for (int i = 0; i < 60; i++)
		simulation.Step(1.0f / 60.0f, pose);

	// Half a second later the body is far away: the breast comes along where it was on the body, at rest
	spineX = 30.0f;
	simulation.Step(0.5f, pose);
	CHECK(simulation.GetOverrides().at("NPC L Breast").translation.x == Approx(30.0f).margin(0.01f));

	simulation.Step(1.0f / 60.0f, pose);
	CHECK(simulation.GetOverrides().at("NPC L Breast").translation.x == Approx(30.0f).margin(0.05f));
}

TEST_CASE("CBPC leaves the female bones out on male actors unless male physics is on", "[CBPCPhysics]") {
	auto build = [](const char* master, bool female) {
		auto config = ReadConfig(master, bounceConfig);
		CBPC::Simulation simulation;
		simulation.SetSkeleton(MakeSkeleton());
		simulation.Build(config, nullptr, female, 100.0f);
		return std::make_pair(config.malePhysics, simulation.GetNodeCount());
	};

	const char* const withoutMalePhysics = "[Settings]\nMalePhysics=0\n[ConfigMap]\nNPC L Breast=Breast\nHand=Breast\n";
	const char* const withMalePhysics = "[Settings]\nMalePhysics=1\n[ConfigMap]\nNPC L Breast=Breast\nHand=Breast\n";

	CHECK(build(withoutMalePhysics, true) == std::make_pair(false, size_t(2)));
	CHECK(build(withoutMalePhysics, false) == std::make_pair(false, size_t(1)));
	CHECK(build(withMalePhysics, false) == std::make_pair(true, size_t(2)));
}

TEST_CASE("CBPC simulation pushes an affected node's shapes out of the body's colliders", "[CBPCPhysics]") {
	auto config = ReadConfig(masterConfig, bounceConfig);

	const char* const collisionText = "[AffectedNodes]\nNPC L Breast\n[ColliderNodes]\nHand\n[NPC L Breast]\n0,0,0,2\n[Hand]\n0,0,0,2\n";
	std::istringstream collisionStream(collisionText);
	CBPC::CollisionFile collisions;
	collisions.Parse(collisionStream, CBPC::CollisionFile::Kind::Specific);

	CBPC::Simulation simulation;
	simulation.SetSkeleton(MakeSkeleton());
	simulation.Build(config, &collisions, true, 100.0f);

	float spineX = 0.0f;
	const auto pose = SpineAt(spineX);
	for (int i = 0; i < 120; i++)
		simulation.Step(1.0f / 60.0f, pose);

	// The hand sits 1 to the side of the breast, with spheres of 2 each: the breast gives way
	const float x = simulation.GetOverrides().at("NPC L Breast").translation.x;
	CHECK(x < -1.0f);
	CHECK(x > -10.0f);

	// Without collisions it goes back
	simulation.SetCollisionsEnabled(false);
	for (int i = 0; i < 600; i++)
		simulation.Step(1.0f / 60.0f, pose);

	CHECK(simulation.GetOverrides().at("NPC L Breast").translation.x == Approx(0.0f).margin(0.05f));
}

TEST_CASE("CBPC simulation blends a capsule's radius along its length", "[CBPCPhysics]") {
	auto config = ReadConfig(masterConfig, bounceConfig);

	// A capsule beside the breast, from radius 1 to 5, with its middle 3.2 from the breast's sphere of 0.5. Halfway
	// it's 3 thick, so they touch (CBPC 1.7 took the radius a quarter of the way, 2, and missed it).
	const char* const collisionText = "[AffectedNodes]\nNPC L Breast\n[ColliderNodes]\nHand\n[NPC L Breast]\n0,0,0,0.5\n[Hand]\n"
									  "2.2,0,-10,1 & 2.2,0,10,5\n";
	std::istringstream collisionStream(collisionText);
	CBPC::CollisionFile collisions;
	collisions.Parse(collisionStream, CBPC::CollisionFile::Kind::Specific);
	REQUIRE(collisions.GetWarnings().empty());

	CBPC::Simulation simulation;
	simulation.SetSkeleton(MakeSkeleton());
	simulation.Build(config, &collisions, true, 100.0f);

	float spineX = 0.0f;
	const auto pose = SpineAt(spineX);
	for (int i = 0; i < 120; i++)
		simulation.Step(1.0f / 60.0f, pose);

	const float x = simulation.GetOverrides().at("NPC L Breast").translation.x;
	CHECK(x < -0.05f);
	CHECK(x > -2.0f);
}
