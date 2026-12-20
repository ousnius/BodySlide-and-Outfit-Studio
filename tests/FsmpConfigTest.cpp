#include "bodyphysics/FsmpConfig.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace BodyPhysics;
using Catch::Approx;

namespace {
// Shaped like FSMP 4's configs.json
const char* const configs = R"({
  "smp": {
    "logLevel": 0,
    "backupNodeByName": [],
    "clampRotations": true,
    "rotationSpeedLimit": 10.0
  },
  "solver": {
    "numIterations": 16,
    "erp": 0.2,
    "min-fps": 60,
    "maxSubSteps": 4
  },
  "validation": {
    "mods-dir": ""
  }
})";
}

TEST_CASE("FSMP settings read from JSON by their keys", "[FsmpConfig]") {
	FsmpJson json;
	std::string error;
	REQUIRE(FsmpJson::Parse(configs, json, &error));

	const FsmpJson* iterations = json.FindPath("solver.numIterations");
	REQUIRE(iterations);
	CHECK(iterations->type == FsmpJson::Type::Number);
	CHECK(iterations->integer);
	CHECK(iterations->number == Approx(16.0));

	const FsmpJson* clamp = json.FindPath("smp.clampRotations");
	REQUIRE(clamp);
	CHECK(clamp->type == FsmpJson::Type::Bool);
	CHECK(clamp->boolean);

	CHECK(json.FindPath("solver.missing") == nullptr);
	CHECK(json.FindPath("smp.backupNodeByName")->type == FsmpJson::Type::Array);
}

TEST_CASE("FSMP settings write back as they were laid out", "[FsmpConfig]") {
	FsmpJson json;
	REQUIRE(FsmpJson::Parse(configs, json));
	CHECK(json.Write() == configs);
}

TEST_CASE("FSMP presets go over the settings key by key", "[FsmpConfig]") {
	FsmpJson json;
	REQUIRE(FsmpJson::Parse(configs, json));

	FsmpJson preset;
	REQUIRE(FsmpJson::Parse(R"({"solver": {"numIterations": 32}, "wind": {"enabled": false}})", preset));
	json.MergeFrom(preset);

	CHECK(json.FindPath("solver.numIterations")->number == Approx(32.0));
	CHECK(json.FindPath("solver.erp")->number == Approx(0.2));
	CHECK_FALSE(json.FindPath("wind.enabled")->boolean);

	// A value set by a key path that isn't there yet
	json.MemberPath("smp.budgetMs").type = FsmpJson::Type::Number;
	json.MemberPath("smp.budgetMs").number = 4.0;
	CHECK(json.FindPath("smp.budgetMs")->number == Approx(4.0));
}

TEST_CASE("FSMP settings report bad JSON", "[FsmpConfig]") {
	FsmpJson json;
	std::string error;
	CHECK_FALSE(FsmpJson::Parse(R"({"solver": {"numIterations": })", json, &error));
	CHECK_FALSE(error.empty());
}
