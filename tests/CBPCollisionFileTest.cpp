#include "files/CBPCollisionFile.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <sstream>

using namespace nifly;
using Catch::Approx;

namespace {
// Shaped like the collision files CBBE 3BA ships: node lists, sections with and without a scale
// weight, node names with brackets, comments after values, spheres and capsules
const char* const collisionConfig = R"(##############################################################################
# Conditions
##############################################################################
[Options]
Conditions = IsFemale()
Priority = 20

[ExtraOptions]
BellyBulge=2.0	   			#This is the multiplier

[AffectedNodes] #Define nodes here first
NPC L Breast (@L Breast01,@R Breast01)
L Breast01 (@L Breast01,@R Breast01)
NPC Pelvis [Pelv] (@NPC L Butt,@NPC R Butt)

[ColliderNodes] #Define nodes here first
NPC Head [Head]
L Breast01
NPC L Thigh [LThg]

[NPC L Breast] : 0.5
-0.5,6,-6,6 | 0.5,4,-4.5,4

[NPC Belly]
0,3,-2.5,6.0 | 0,3,-2.5,6.0

[NPC Pelvis [Pelv]] #For Female Genitals
0,-1,-3.5,2.5

[L Breast01] : 0.25
0.25,1.25,-1,4 | -1,2.25,-2,6

[NPC Head [Head]]
0.0,3.0,2.0,7.0 | 0.0,3.0,2.0,7.0
1,2,3,4

[NPC L Thigh [LThg]]
0.5,-1,7,6 & -1,-0.5,29.5,3.5 | 0.5,-2,11,7 & -0.5,-1.5,28.5,4
)";

CBPC::CollisionFile Parse(const std::string& text, CBPC::CollisionFile::Kind kind = CBPC::CollisionFile::Kind::Specific) {
	std::istringstream stream(text);
	CBPC::CollisionFile file;
	file.Parse(stream, kind);
	return file;
}
}

TEST_CASE("CBPC collision file kind follows the file name", "[CBPCollisionFile]") {
	using Kind = CBPC::CollisionFile::Kind;
	CHECK(CBPC::CollisionFile::KindFromFileName("C:\\Data\\SKSE\\Plugins\\CBPCollisionConfig.txt") == Kind::General);
	CHECK(CBPC::CollisionFile::KindFromFileName("cbpcollisionconfig.TXT") == Kind::General);
	CHECK(CBPC::CollisionFile::KindFromFileName("C:/Data/SKSE/Plugins/CBPCollisionConfig_Female.txt") == Kind::Specific);
}

TEST_CASE("CBPC collision file reads the node lists and their shapes", "[CBPCollisionFile]") {
	auto file = Parse(collisionConfig);
	CHECK(file.GetWarnings().empty());

	REQUIRE(file.GetAffectedNodeNames().size() == 3);
	CHECK(file.GetAffectedNodeNames()[0] == "NPC L Breast");
	CHECK(file.GetAffectedNodeNames()[2] == "NPC Pelvis [Pelv]");
	REQUIRE(file.GetColliderNodeNames().size() == 3);
	CHECK(file.GetColliderNodeNames()[0] == "NPC Head [Head]");

	// The option sections aren't nodes
	CHECK(file.FindNode("Options") == nullptr);
	CHECK(file.FindNode("ExtraOptions") == nullptr);

	const auto* breast = file.FindNode("NPC L Breast");
	REQUIRE(breast);
	CHECK(breast->roles == CBPC::RoleAffected);
	CHECK(breast->scaleWeight == Approx(0.5f));
	REQUIRE(breast->shapes.size() == 1);

	const auto& sphere = breast->shapes[0];
	CHECK_FALSE(sphere.capsule);
	CHECK(sphere.hasHighWeight);
	CHECK(sphere.points[0].offset[0].x == Approx(-0.5f));
	CHECK(sphere.points[0].offset[0].y == Approx(6.0f));
	CHECK(sphere.points[0].offset[0].z == Approx(-6.0f));
	CHECK(sphere.points[0].radius[0] == Approx(6.0f));
	CHECK(sphere.points[0].offset[1].x == Approx(0.5f));
	CHECK(sphere.points[0].offset[1].z == Approx(-4.5f));
	CHECK(sphere.points[0].radius[1] == Approx(4.0f));

	// Blended by the actor weight
	CHECK(sphere.points[0].OffsetAt(50.0f).x == Approx(0.0f));
	CHECK(sphere.points[0].OffsetAt(50.0f).y == Approx(5.0f));
	CHECK(sphere.points[0].RadiusAt(50.0f) == Approx(5.0f));
	CHECK(sphere.points[0].RadiusAt(0.0f) == Approx(6.0f));
	CHECK(sphere.points[0].RadiusAt(100.0f) == Approx(4.0f));
}

TEST_CASE("CBPC collision file keeps a scale weight for headers without one", "[CBPCollisionFile]") {
	auto file = Parse(collisionConfig);

	// [NPC Belly] has no ':' and inherits 0.5 from [NPC L Breast], like CBPC does it. It isn't
	// listed, so CBPC doesn't use it.
	const auto* belly = file.FindNode("NPC Belly");
	REQUIRE(belly);
	CHECK(belly->roles == CBPC::RoleNone);
	CHECK(belly->scaleWeight == Approx(0.5f));

	// Without a scale weight in the file, a specific file starts at 0 and the general one at 1
	const char* const noScale = "[ColliderNodes]\nNPC Head [Head]\n[NPC Head [Head]]\n0,0,0,1\n";
	CHECK(Parse(noScale, CBPC::CollisionFile::Kind::Specific).FindNode("NPC Head [Head]")->scaleWeight == Approx(0.0f));
	CHECK(Parse(noScale, CBPC::CollisionFile::Kind::General).FindNode("NPC Head [Head]")->scaleWeight == Approx(1.0f));
}

TEST_CASE("CBPC collision file reads names with brackets, single weight lines and capsules", "[CBPCollisionFile]") {
	auto file = Parse(collisionConfig);

	const auto* pelvis = file.FindNode("NPC Pelvis [Pelv]");
	REQUIRE(pelvis);
	CHECK(pelvis->roles == CBPC::RoleAffected);
	REQUIRE(pelvis->shapes.size() == 1);
	CHECK_FALSE(pelvis->shapes[0].hasHighWeight);
	// One set of values stands for both weights
	CHECK(pelvis->shapes[0].points[0].offset[1].z == Approx(-3.5f));
	CHECK(pelvis->shapes[0].points[0].radius[1] == Approx(2.5f));

	const auto* breast01 = file.FindNode("L Breast01");
	REQUIRE(breast01);
	CHECK(breast01->roles == (CBPC::RoleAffected | CBPC::RoleCollider));
	CHECK(breast01->scaleWeight == Approx(0.25f));

	const auto* head = file.FindNode("NPC Head [Head]");
	REQUIRE(head);
	CHECK(head->roles == CBPC::RoleCollider);
	REQUIRE(head->shapes.size() == 2);
	CHECK(head->shapes[1].points[0].radius[0] == Approx(4.0f));

	const auto* thigh = file.FindNode("NPC L Thigh [LThg]");
	REQUIRE(thigh);
	REQUIRE(thigh->shapes.size() == 1);
	const auto& capsule = thigh->shapes[0];
	CHECK(capsule.capsule);
	CHECK(capsule.points[0].offset[0].z == Approx(7.0f));
	CHECK(capsule.points[0].radius[0] == Approx(6.0f));
	CHECK(capsule.points[1].offset[0].z == Approx(29.5f));
	CHECK(capsule.points[1].radius[0] == Approx(3.5f));
	CHECK(capsule.points[0].offset[1].z == Approx(11.0f));
	CHECK(capsule.points[0].radius[1] == Approx(7.0f));
	CHECK(capsule.points[1].offset[1].z == Approx(28.5f));
	CHECK(capsule.points[1].radius[1] == Approx(4.0f));

	CHECK(file.CountShapes(false) == 7);
	CHECK(file.CountShapes(true) == 6);
	// Every line is kept for writing the file back
	CHECK(file.GetLines().size() == 38);
	CHECK(file.GetLines()[capsule.line] == "0.5,-1,7,6 & -1,-0.5,29.5,3.5 | 0.5,-2,11,7 & -0.5,-1.5,28.5,4");
}

TEST_CASE("CBPC collision file warns about lines CBPC can't use", "[CBPCollisionFile]") {
	const char* const text = "[ColliderNodes]\nNPC Head [Head]\n[NPC Head [Head]]\n1,2,3,4 & 1,2,3,4 & 1,2,3,4\n"
							 "0,0,0,1 & 0,0,1,1 | 0,0,0,2\n[NPC L Hand [LHnd]]\n0,0,0,1\n[ColliderNodes]\nNPC L Hand [LHnd]\n";
	auto file = Parse(text);

	// Three points, the weight 100 half of a capsule with one point, and a shape above its node's listing
	CHECK(file.GetWarnings().size() == 3);

	// CBPC 1.8 leaves both malformed lines out
	const auto* head = file.FindNode("NPC Head [Head]");
	REQUIRE(head);
	CHECK(head->shapes.empty());
}

TEST_CASE("CBPC collision file reads shapes as strictly as CBPC 1.8", "[CBPCollisionFile]") {
	const char* const text = "[ColliderNodes]\nNPC Head [Head]\n[NPC Head [Head]]\n"
							 "1,2,3,4\n"			   // fine
							 "1,2,3x,4\n"			   // text in a number
							 "1,2,3\n"				   // a missing radius
							 "0,0,0,-1\n"			   // a negative radius
							 "0,0,0,1 | 0,0,0,-2\n"	   // a negative radius at weight 100
							 "0,0,0,1,\n"			   // a trailing comma
							 "1.5e0 , -.5 , +2. ,3\n"; // numbers as C++ reads them
	auto file = Parse(text);

	const auto* head = file.FindNode("NPC Head [Head]");
	REQUIRE(head);
	REQUIRE(head->shapes.size() == 2);
	CHECK(head->shapes[0].points[0].radius[0] == Approx(4.0f));
	CHECK(head->shapes[1].points[0].offset[0].x == Approx(1.5f));
	CHECK(head->shapes[1].points[0].offset[0].y == Approx(-0.5f));
	CHECK(head->shapes[1].points[0].offset[0].z == Approx(2.0f));
	CHECK(head->shapes[1].points[0].radius[1] == Approx(3.0f));
	CHECK(file.GetWarnings().size() == 5);
}

TEST_CASE("CBPC collision file reads the belly bulge multiplier", "[CBPCollisionFile]") {
	CHECK(Parse(collisionConfig).GetBellyBulge() == Approx(2.0f));
	CHECK(Parse("[ExtraOptions]\nBellyBulge = 0\n").GetBellyBulge() == Approx(0.0f));
	CHECK(Parse("[ExtraOptions]\nBellyBulgeMax=5\n").GetBellyBulge() == Approx(2.0f));
	CHECK(Parse("[Options]\nBellyBulge=0\n").GetBellyBulge() == Approx(2.0f));
}

TEST_CASE("CBPC collision file writes numbers short and without a minus zero", "[CBPCollisionFile]") {
	CHECK(CBPC::CollisionFile::FormatNumber(6.0f) == "6");
	CHECK(CBPC::CollisionFile::FormatNumber(-1.75f) == "-1.75");
	CHECK(CBPC::CollisionFile::FormatNumber(0.25f) == "0.25");
	CHECK(CBPC::CollisionFile::FormatNumber(1.23456f) == "1.235");
	CHECK(CBPC::CollisionFile::FormatNumber(-0.0001f) == "0");
	CHECK(CBPC::CollisionFile::FormatNumber(0.1f + 0.2f) == "0.3");
}

TEST_CASE("CBPC collision file writes back only the edited shapes", "[CBPCollisionFile]") {
	auto file = Parse(collisionConfig);
	const std::string unchanged = file.ToText();
	CHECK(unchanged == collisionConfig);
	CHECK_FALSE(file.IsModified());

	// A sphere with both weights, on a line without a comment
	auto* breast = file.FindNode("NPC L Breast");
	REQUIRE(breast);
	breast->shapes[0].points[0].offset[1].z += 1.0f;
	breast->shapes[0].edited = true;

	// A single weight sphere with a comment on its header only, which grows a weight 100 part now
	auto* pelvis = file.FindNode("NPC Pelvis [Pelv]");
	REQUIRE(pelvis);
	pelvis->shapes[0].points[0].radius[1] = 3.0f;
	pelvis->shapes[0].edited = true;

	// A capsule edited without changing its values keeps its form
	auto* thigh = file.FindNode("NPC L Thigh [LThg]");
	REQUIRE(thigh);
	thigh->shapes[0].edited = true;

	file.SetModified();
	CHECK(file.IsModified());

	const std::string text = file.ToText();
	CHECK(text.find("-0.5,6,-6,6 | 0.5,4,-3.5,4\n") != std::string::npos);
	CHECK(text.find("0,-1,-3.5,2.5 | 0,-1,-3.5,3\n") != std::string::npos);
	CHECK(text.find("0.5,-1,7,6 & -1,-0.5,29.5,3.5 | 0.5,-2,11,7 & -0.5,-1.5,28.5,4\n") != std::string::npos);

	// Everything else stays as it was
	CHECK(text.find("[NPC Pelvis [Pelv]] #For Female Genitals") != std::string::npos);
	CHECK(text.find("BellyBulge=2.0	   			#This is the multiplier") != std::string::npos);

	// And reads back the same
	auto reread = Parse(text);
	CHECK(reread.FindNode("NPC L Breast")->shapes[0].points[0].offset[1].z == Approx(-3.5f));
	CHECK(reread.FindNode("NPC Pelvis [Pelv]")->shapes[0].points[0].radius[1] == Approx(3.0f));
	CHECK(reread.FindNode("NPC Pelvis [Pelv]")->shapes[0].points[0].radius[0] == Approx(2.5f));
	CHECK(reread.GetLines().size() == file.GetLines().size());
}

TEST_CASE("CBPC collision file keeps comments, indentation and line endings of edited lines", "[CBPCollisionFile]") {
	auto file = Parse("[ColliderNodes]\r\nNPC Head [Head]\r\n[NPC Head [Head]]\r\n\t1,2,3,4   # the head\r\n0,0,0,1");
	auto* head = file.FindNode("NPC Head [Head]");
	REQUIRE(head);
	REQUIRE(head->shapes.size() == 2);

	head->shapes[0].points[0].radius[0] = 5.0f;
	head->shapes[0].points[0].radius[1] = 5.0f;
	head->shapes[0].edited = true;
	head->shapes[1].points[0].offset[0].x = 0.5f;
	head->shapes[1].points[0].offset[1].x = 0.5f;
	head->shapes[1].edited = true;

	// No newline after the last line, as the file had none
	CHECK(file.ToText() == "[ColliderNodes]\r\nNPC Head [Head]\r\n[NPC Head [Head]]\r\n\t1,2,3,5   # the head\r\n0.5,0,0,1");
}

TEST_CASE("CBPC collision file reads numbers with spaces and CRLF", "[CBPCollisionFile]") {
	auto file = Parse("[ColliderNodes]\r\nNPC Head [Head]\r\n[NPC Head [Head]]\r\n 1.5 , +2,3 ,4.25 \r\n");
	const auto* head = file.FindNode("NPC Head [Head]");
	REQUIRE(head);
	REQUIRE(head->shapes.size() == 1);
	CHECK(head->shapes[0].points[0].offset[0].x == Approx(1.5f));
	CHECK(head->shapes[0].points[0].offset[0].y == Approx(2.0f));
	CHECK(head->shapes[0].points[0].offset[0].z == Approx(3.0f));
	CHECK(head->shapes[0].points[0].radius[0] == Approx(4.25f));
	CHECK(file.GetLines()[3] == " 1.5 , +2,3 ,4.25 ");
	CHECK(file.GetWarnings().empty());
}

TEST_CASE("CBPC collision file adds a shape after the node's last line", "[CBPCollisionFile]") {
	CBPC::CollisionFile file = Parse(collisionConfig);
	const size_t linesBefore = file.GetLines().size();

	CBPC::CollisionShape sphere;
	sphere.points[0].offset[0] = Vector3(1.0f, 2.0f, 3.0f);
	sphere.points[0].offset[1] = Vector3(1.0f, 2.0f, 3.0f);
	sphere.points[0].radius[0] = 4.0f;
	sphere.points[0].radius[1] = 4.0f;

	const int index = file.AddShape("NPC Head [Head]", sphere, CBPC::RoleCollider);
	REQUIRE(index == 2);
	CHECK(file.IsModified());
	CHECK(file.GetLines().size() == linesBefore + 1);

	const CBPC::CollisionNode* head = file.FindNode("NPC Head [Head]");
	REQUIRE(head);
	REQUIRE(head->shapes.size() == 3);
	CHECK(head->shapes[2].points[0].offset[0].x == Approx(1.0f));
	CHECK(head->shapes[2].points[0].radius[0] == Approx(4.0f));
	// The other nodes keep their shapes
	CHECK(file.FindNode("NPC L Thigh [LThg]")->shapes.size() == 1);
	CHECK(file.FindNode("NPC L Thigh [LThg]")->shapes[0].capsule);
}

TEST_CASE("CBPC collision file adds a new node with its section and list entries", "[CBPCollisionFile]") {
	CBPC::CollisionFile file = Parse(collisionConfig);

	CBPC::CollisionShape capsule;
	capsule.capsule = true;
	for (int w = 0; w < 2; w++) {
		capsule.points[0].radius[w] = 2.0f;
		capsule.points[1].radius[w] = 3.0f;
		capsule.points[1].offset[w] = Vector3(0.0f, 4.0f, 0.0f);
	}

	REQUIRE(file.AddShape("NPC R Hand [RHnd]", capsule, CBPC::RoleCollider | CBPC::RoleAffected, 0.5f, "NPC R Hand [RHnd] (@)") == 0);

	const CBPC::CollisionNode* hand = file.FindNode("NPC R Hand [RHnd]");
	REQUIRE(hand);
	CHECK(hand->roles == (CBPC::RoleCollider | CBPC::RoleAffected));
	CHECK(hand->ignoreAllSelfColliders);
	CHECK(hand->scaleWeight == Approx(0.5f));
	REQUIRE(hand->shapes.size() == 1);
	CHECK(hand->shapes[0].capsule);
	CHECK(hand->shapes[0].points[1].radius[0] == Approx(3.0f));
	CHECK(file.GetWarnings().empty());

	// The text reads back the same
	CBPC::CollisionFile again = Parse(file.ToText());
	REQUIRE(again.FindNode("NPC R Hand [RHnd]"));
	CHECK(again.FindNode("NPC R Hand [RHnd]")->shapes.size() == 1);
	CHECK(again.FindNode("NPC L Breast")->scaleWeight == Approx(0.5f));
}

TEST_CASE("CBPC collision file removes shapes and keeps the edits of the others", "[CBPCollisionFile]") {
	CBPC::CollisionFile file = Parse(collisionConfig);

	// An edit, then a removal that reads the file again
	CBPC::CollisionNode* thigh = file.FindNode("NPC L Thigh [LThg]");
	REQUIRE(thigh);
	thigh->shapes[0].points[0].radius[0] = 9.0f;
	thigh->shapes[0].edited = true;
	file.SetModified();

	size_t headIndex = 0;
	for (size_t n = 0; n < file.GetNodes().size(); n++)
		if (file.GetNodes()[n].name == "NPC Head [Head]")
			headIndex = n;

	REQUIRE(file.RemoveShape(headIndex, 0));
	CHECK(file.IsModified());

	const CBPC::CollisionNode* head = file.FindNode("NPC Head [Head]");
	REQUIRE(head);
	REQUIRE(head->shapes.size() == 1);
	CHECK(head->shapes[0].points[0].offset[0].x == Approx(1.0f));
	CHECK(file.FindNode("NPC L Thigh [LThg]")->shapes[0].points[0].radius[0] == Approx(9.0f));

	// Still changed after a shape is put back, since the file lost a line
	file.RefreshModified();
	CHECK(file.IsModified());
}
