/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "physics/MotionTest.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("The physics settings of the game's configs.json are read", "[physics]") {
	Physics::WorldSettings settings;
	REQUIRE(Physics::ReadWorldSettings(R"({"smp": {"clampRotations": false, "rotationSpeedLimit": 5.0}, "solver": {"numIterations": 16, "erp": 0.3, "min-fps": 60}})", settings));
	CHECK(settings.numIterations == 16);
	CHECK(settings.erp == 0.3f);
	CHECK_FALSE(settings.clampRotations);
	CHECK(settings.rotationSpeedLimit == 5.0f);
	// Not in the file: stays
	CHECK(settings.unclampedResets);

	// Wrong types and values out of range don't break the solver
	REQUIRE(Physics::ReadWorldSettings(R"({"smp": 1, "solver": {"numIterations": 100000, "erp": "x"}})", settings));
	CHECK(settings.numIterations == 128);
	CHECK(settings.erp == 0.3f);
	CHECK_FALSE(Physics::ReadWorldSettings("not json", settings));

	// FSMP doesn't go below 60 fps. A second file only changes what it has.
	REQUIRE(Physics::ReadWorldSettings(R"({"smp": {"rotationSpeedLimit": -1}, "solver": {"min-fps": 30}})", settings));
	CHECK(settings.minFps == 60);
	CHECK(settings.rotationSpeedLimit == 0.0f);
	CHECK(settings.numIterations == 128);
}

TEST_CASE("A motion script needs known motions and their animations", "[physics]") {
	Physics::MotionScript script;
	std::string error;
	CHECK_FALSE(script.Build({"dance"}, {}, "", error));
	CHECK_FALSE(script.Build({"run"}, {}, "", error));
	CHECK_FALSE(script.Build({}, {}, "", error));

	REQUIRE(script.Build({"rest", "head", "turn"}, {}, "", error));
	REQUIRE(script.Segments().size() == 3);
	CHECK(script.Segments()[1].start == script.Segments()[0].duration);
	CHECK(script.Duration() > script.Segments()[2].start);
}
