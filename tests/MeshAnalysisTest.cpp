#include "components/MeshAnalysis.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <set>

using nifly::Triangle;
using nifly::Vector3;

namespace {
// Closed axis aligned box from -size to +size, triangles wound so normals point outwards
void MakeBox(float size, std::vector<Vector3>& verts, std::vector<Triangle>& tris) {
	verts = {
		{-size, -size, -size}, {size, -size, -size}, {size, size, -size}, {-size, size, -size},
		{-size, -size, size},  {size, -size, size},  {size, size, size},  {-size, size, size},
	};
	tris = {
		{0, 2, 1}, {0, 3, 2}, // -z
		{4, 5, 6}, {4, 6, 7}, // +z
		{0, 1, 5}, {0, 5, 4}, // -y
		{3, 7, 6}, {3, 6, 2}, // +y
		{0, 4, 7}, {0, 7, 3}, // -x
		{1, 2, 6}, {1, 6, 5}, // +x
	};
}

// Flat grid in the XY plane with (n + 1) x (n + 1) vertices spaced by step
void MakeGrid(int n, float step, std::vector<Vector3>& verts, std::vector<Triangle>& tris) {
	verts.clear();
	tris.clear();
	for (int y = 0; y <= n; y++)
		for (int x = 0; x <= n; x++)
			verts.emplace_back(x * step, y * step, 0.0f);

	for (int y = 0; y < n; y++) {
		for (int x = 0; x < n; x++) {
			uint16_t i = static_cast<uint16_t>(y * (n + 1) + x);
			uint16_t right = i + 1;
			uint16_t up = static_cast<uint16_t>(i + n + 1);
			tris.emplace_back(i, right, up);
			tris.emplace_back(right, static_cast<uint16_t>(up + 1), up);
		}
	}
}
} // namespace

TEST_CASE("Penetration depth is measured from the body surface", "[MeshAnalysis]") {
	std::vector<Vector3> bodyVerts;
	std::vector<Triangle> bodyTris;
	MakeBox(1.0f, bodyVerts, bodyTris);

	std::vector<Vector3> outfit = {
		{0.0f, 0.0f, 0.75f},  // 0.25 inside the top face
		{0.0f, 0.0f, 1.05f},  // just outside
		{0.0f, 0.0f, 1.5f},	  // clearly outside
		{0.0f, 0.0f, 20.0f},  // beyond the search radius
	};

	auto stats = MeshAnalysis::AnalyzePenetration(outfit, bodyVerts, bodyTris, 0.1f, 5.0f);
	// Distances are measured along the interpolated vertex normals. On a box those lean towards the
	// corners, so at the middle of a face they come out about 1.5% short.
	REQUIRE(stats.signedDistances.size() == outfit.size());
	CHECK(stats.signedDistances[0] == Catch::Approx(-0.25f).margin(0.01));
	CHECK(stats.signedDistances[1] == Catch::Approx(0.05f).margin(0.01));
	CHECK(stats.signedDistances[2] == Catch::Approx(0.5f).margin(0.01));
	CHECK(stats.signedDistances[3] == FLT_MAX);
	CHECK(stats.penetrating == 1);
	CHECK(stats.nearSurface == 1);
	CHECK(stats.maxDepth == Catch::Approx(0.25f).margin(0.01));
}

TEST_CASE("Points past an open edge of the body are outside", "[MeshAnalysis]") {
	std::vector<Vector3> bodyVerts;
	std::vector<Triangle> bodyTris;
	MakeBox(1.0f, bodyVerts, bodyTris);
	// Without its top, like a body without a head
	bodyTris.erase(bodyTris.begin() + 2, bodyTris.begin() + 4);

	std::vector<Vector3> outfit = {
		{0.9f, 0.0f, 1.2f}, // over the opening, closest to its rim
		{0.9f, 0.0f, 0.0f}, // inside, closest to a side
		{1.0f, 1.0f, 1.3f}, // over a corner of the rim
	};

	auto stats = MeshAnalysis::AnalyzePenetration(outfit, bodyVerts, bodyTris, 0.1f, 5.0f);
	CHECK(stats.signedDistances[0] == Catch::Approx(std::sqrt(0.05f)).margin(0.01));
	CHECK(stats.signedDistances[1] < 0.0f);
	CHECK(stats.signedDistances[2] == Catch::Approx(0.3f).margin(0.01));
	CHECK(stats.penetrating == 1);
}

TEST_CASE("Morph roughness reports both absolute and normalized values", "[MeshAnalysis]") {
	std::vector<Vector3> verts;
	std::vector<Triangle> tris;
	MakeGrid(6, 1.0f, verts, tris);

	// A uniform lift has no roughness
	std::vector<Vector3> uniform(verts.size(), Vector3(0.0f, 0.0f, 1.0f));
	auto smooth = MeshAnalysis::AnalyzeMorph(tris, uniform);
	CHECK(smooth.movedCount == verts.size());
	CHECK(smooth.meanDelta == Catch::Approx(1.0f));
	CHECK(smooth.roughness == Catch::Approx(0.0f).margin(1e-6));
	CHECK(smooth.maxBoundaryRoughness == Catch::Approx(0.0f).margin(1e-6));

	// The same lift on one vertex is a spike with a hard edge
	std::vector<Vector3> spike(verts.size());
	spike[24] = Vector3(0.0f, 0.0f, 1.0f);
	auto rough = MeshAnalysis::AnalyzeMorph(tris, spike);
	CHECK(rough.movedCount == 1);
	CHECK(rough.roughness == Catch::Approx(1.0f));
	CHECK(rough.normalizedRoughness == Catch::Approx(1.0f));
	CHECK(rough.maxBoundaryRoughness == Catch::Approx(1.0f));

	// Halving the spike halves the absolute roughness, the normalized one stays
	spike[24] = Vector3(0.0f, 0.0f, 0.5f);
	auto weaker = MeshAnalysis::AnalyzeMorph(tris, spike);
	CHECK(weaker.roughness == Catch::Approx(0.5f));
	CHECK(weaker.normalizedRoughness == Catch::Approx(1.0f));
}

TEST_CASE("Flipped triangles are counted", "[MeshAnalysis]") {
	std::vector<Vector3> verts;
	std::vector<Triangle> tris;
	MakeGrid(2, 1.0f, verts, tris);

	std::vector<Vector3> moved = verts;
	CHECK(MeshAnalysis::CountFlippedTriangles(verts, moved, tris) == 0);

	// Pull the center vertex past its neighbors, folding the triangles around it
	moved[4] = Vector3(3.0f, 3.0f, 0.0f);
	CHECK(MeshAnalysis::CountFlippedTriangles(verts, moved, tris) > 0);

	// Every flipped triangle is one around the pulled vertex
	auto flipped = MeshAnalysis::FlippedTriangles(verts, moved, tris);
	CHECK(flipped.size() == MeshAnalysis::CountFlippedTriangles(verts, moved, tris));
	for (size_t t : flipped) {
		REQUIRE(t < tris.size());
		CHECK((tris[t].p1 == 4 || tris[t].p2 == 4 || tris[t].p3 == 4));
	}
}

TEST_CASE("Weight problems are found per vertex", "[MeshAnalysis]") {
	std::unordered_map<uint16_t, float> boneA = {{0, 1.0f}, {1, 0.5f}, {2, 0.2f}, {3, 0.2f}};
	std::unordered_map<uint16_t, float> boneB = {{1, 0.5f}, {2, 0.2f}, {3, 0.2f}};
	std::unordered_map<uint16_t, float> boneC = {{2, 0.2f}, {3, 0.2f}};
	std::unordered_map<uint16_t, float> boneD = {{2, 0.2f}, {3, 0.2f}};
	std::unordered_map<uint16_t, float> boneE = {{2, 0.2f}};

	auto stats = MeshAnalysis::AnalyzeWeights(5, {&boneA, &boneB, &boneC, &boneD, &boneE}, 4, 0.01f);
	CHECK(stats.unweighted == 1);		  // Vertex 4
	CHECK(stats.overInfluenceLimit == 1); // Vertex 2 has 5 bones
	CHECK(stats.badSum == 1);			  // Vertex 3 adds up to 0.8
	CHECK(stats.maxInfluences == 5);
	CHECK(stats.maxSumError == Catch::Approx(0.2f).margin(1e-5));
}

TEST_CASE("Delta comparison reports mean, max and RMS error", "[MeshAnalysis]") {
	std::vector<Vector3> a = {{0, 0, 0}, {1, 0, 0}, {0, 0, 0}, {0, 0, 0}};
	std::vector<Vector3> b = {{0, 0, 0}, {0, 0, 0}, {0, 2, 0}, {0, 0, 0}};

	auto cmp = MeshAnalysis::CompareDeltas(a, b);
	CHECK(cmp.compared == 4);
	CHECK(cmp.meanError == Catch::Approx(0.75f));
	CHECK(cmp.maxError == Catch::Approx(2.0f));
	CHECK(cmp.rmsError == Catch::Approx(std::sqrt(5.0f / 4.0f)));
}

TEST_CASE("Heatmap colors run from blue to red", "[MeshAnalysis]") {
	auto low = MeshAnalysis::HeatmapColor(0.0f);
	auto mid = MeshAnalysis::HeatmapColor(0.5f);
	auto high = MeshAnalysis::HeatmapColor(1.0f);

	CHECK(low.x == 0.0f);
	CHECK(low.z == 1.0f);
	CHECK(mid.y == Catch::Approx(1.0f));
	CHECK(high.x == 1.0f);
	CHECK(high.y == 0.0f);

	// Out of range values are clamped
	CHECK(MeshAnalysis::HeatmapColor(-3.0f).z == 1.0f);
	CHECK(MeshAnalysis::HeatmapColor(7.0f).x == 1.0f);
}

TEST_CASE("Vertex roughness is high where a morph has a bump", "[MeshAnalysis]") {
	std::vector<Vector3> verts;
	std::vector<Triangle> tris;
	MakeGrid(4, 1.0f, verts, tris);

	// Everything moves up by 1, the center vertex by 2
	std::vector<Vector3> deltas(verts.size(), Vector3(0.0f, 0.0f, 1.0f));
	deltas[12] = Vector3(0.0f, 0.0f, 2.0f);

	auto roughness = MeshAnalysis::VertexRoughness(tris, deltas);
	REQUIRE(roughness.size() == verts.size());
	CHECK(roughness[12] == Catch::Approx(1.0f));
	CHECK(roughness[0] == Catch::Approx(0.0f));
	CHECK(roughness[13] > 0.0f);
	CHECK(roughness[13] < roughness[12]);
}

TEST_CASE("Coincident points and connected parts", "[MeshAnalysis]") {
	// Two grids side by side that share their edge at x = 2, and a separate triangle
	std::vector<Vector3> verts, right;
	std::vector<Triangle> tris, rightTris;
	MakeGrid(2, 1.0f, verts, tris);
	MakeGrid(2, 1.0f, right, rightTris);

	const uint16_t offset = static_cast<uint16_t>(verts.size());
	for (auto& v : right)
		verts.push_back(v + Vector3(2.0f, 0.0f, 0.0f));
	for (auto& t : rightTris)
		tris.emplace_back(t.p1 + offset, t.p2 + offset, t.p3 + offset);

	const uint16_t island = static_cast<uint16_t>(verts.size());
	verts.emplace_back(10.0f, 10.0f, 0.0f);
	verts.emplace_back(11.0f, 10.0f, 0.0f);
	verts.emplace_back(10.0f, 11.0f, 0.0f);
	tris.emplace_back(island, island + 1, island + 2);

	auto groups = MeshAnalysis::CoincidentGroups(verts, 1e-4f);
	CHECK(groups.size() == 3); // The shared edge has three vertices
	for (auto& g : groups)
		CHECK(g.size() == 2);

	int count = 0;
	auto parts = MeshAnalysis::ConnectedParts(verts, tris, 1e-4f, nullptr, &count);
	CHECK(count == 2);
	CHECK(parts[0] == 0);
	CHECK(parts[offset + 8] == 0);
	CHECK(parts[island] == 1);

	// Without welding, the grids are separate parts of the same size
	parts = MeshAnalysis::ConnectedParts(verts, tris, 0.0f, nullptr, &count);
	CHECK(count == 3);
	CHECK(parts[0] != parts[offset]);
	CHECK(parts[island] == 2);

	// Left out vertices split the parts they were in
	std::vector<bool> include(verts.size(), true);
	include[island + 1] = false;
	parts = MeshAnalysis::ConnectedParts(verts, tris, 1e-4f, &include, &count);
	CHECK(parts[island + 1] == -1);
	CHECK(parts[island] != parts[island + 2]);
}

TEST_CASE("Covered vertices are found along the normal on either side", "[MeshAnalysis]") {
	// The body faces +Z
	std::vector<Vector3> body;
	std::vector<Triangle> bodyTris;
	MakeGrid(10, 1.0f, body, bodyTris);

	// A patch over the corner from x, y = -0.5 to 4.5, at the given height, wound so it faces the body
	auto cover = [](float z, std::vector<Vector3>& verts, std::vector<Triangle>& tris) {
		MakeGrid(5, 1.0f, verts, tris);
		for (auto& v : verts)
			v += Vector3(-0.5f, -0.5f, z);
		for (auto& t : tris)
			std::swap(t.p2, t.p3);
	};
	auto count = [](const std::vector<bool>& covered) { return std::count(covered.begin(), covered.end(), true); };
	auto index = [](int x, int y) { return y * 11 + x; };

	std::vector<Vector3> coverVerts;
	std::vector<Triangle> coverTris;
	cover(1.5f, coverVerts, coverTris);

	// In front of the body: within outside it covers the 5 x 5 vertices under it
	auto covered = MeshAnalysis::CoveredVertices(body, bodyTris, coverVerts, coverTris, 2.0f, 1.0f);
	CHECK(count(covered) == 25);
	CHECK(covered[index(0, 0)]);
	CHECK(covered[index(4, 4)]);
	CHECK_FALSE(covered[index(5, 4)]);
	CHECK(count(MeshAnalysis::CoveredVertices(body, bodyTris, coverVerts, coverTris, 1.0f, 1.0f)) == 0);

	// Sunk into the body: within inside
	cover(-0.5f, coverVerts, coverTris);
	CHECK(count(MeshAnalysis::CoveredVertices(body, bodyTris, coverVerts, coverTris, 2.0f, 1.0f)) == 25);
	CHECK(count(MeshAnalysis::CoveredVertices(body, bodyTris, coverVerts, coverTris, 2.0f, 0.25f)) == 0);

	// Facing away from the body counts the same
	for (auto& t : coverTris)
		std::swap(t.p2, t.p3);
	CHECK(count(MeshAnalysis::CoveredVertices(body, bodyTris, coverVerts, coverTris, 2.0f, 1.0f)) == 25);
}

TEST_CASE("The best fitting transform is found again", "[MeshAnalysis]") {
	std::vector<Vector3> from = {{0, 0, 0}, {1, 0, 0}, {0, 2, 0}, {0, 0, 3}, {1, 1, 1}};

	// Turn 30 degrees about Z, scale by 1.5, move
	const float angle = 30.0f * 3.14159265f / 180.0f;
	auto transform = [&](const Vector3& p, float scale) {
		Vector3 r(p.x * std::cos(angle) - p.y * std::sin(angle), p.x * std::sin(angle) + p.y * std::cos(angle), p.z);
		return r * scale + Vector3(2.0f, -1.0f, 0.5f);
	};

	std::vector<Vector3> to;
	for (auto& p : from)
		to.push_back(transform(p, 1.0f));

	auto rigid = MeshAnalysis::BestFitTransform(from, to, nullptr, false);
	for (size_t i = 0; i < from.size(); i++) {
		Vector3 fitted = rigid.Apply(from[i]);
		CHECK(fitted.x == Catch::Approx(to[i].x).margin(1e-4));
		CHECK(fitted.y == Catch::Approx(to[i].y).margin(1e-4));
		CHECK(fitted.z == Catch::Approx(to[i].z).margin(1e-4));
	}

	to.clear();
	for (auto& p : from)
		to.push_back(transform(p, 1.5f));

	auto similar = MeshAnalysis::BestFitTransform(from, to, nullptr, true);
	CHECK(similar.scale == Catch::Approx(1.5));
	for (size_t i = 0; i < from.size(); i++) {
		Vector3 fitted = similar.Apply(from[i]);
		CHECK(fitted.x == Catch::Approx(to[i].x).margin(1e-4));
		CHECK(fitted.y == Catch::Approx(to[i].y).margin(1e-4));
		CHECK(fitted.z == Catch::Approx(to[i].z).margin(1e-4));
	}

	// Without scale, the size stays: the fit only turns and moves
	auto unscaled = MeshAnalysis::BestFitTransform(from, to, nullptr, false);
	CHECK(unscaled.scale == 1.0);
	CHECK(unscaled.Apply(from[1]).DistanceTo(unscaled.Apply(from[0])) == Catch::Approx(1.0f).margin(1e-4));
}

TEST_CASE("Rigidified parts move without bending", "[MeshAnalysis]") {
	std::vector<Vector3> verts;
	std::vector<Triangle> tris;
	MakeGrid(4, 1.0f, verts, tris);

	// A morph that bends the plate up in the middle
	std::vector<Vector3> deltas;
	for (auto& v : verts)
		deltas.emplace_back(0.0f, 0.0f, 1.0f + (v.x == 2.0f ? 0.5f : 0.0f));

	std::vector<int> parts(verts.size(), 0);
	std::vector<float> influence(verts.size(), 1.0f);
	// Masked opposite corners keep their deltas, and leave the plate symmetric
	influence[0] = 0.0f;
	influence[24] = 0.0f;

	auto result = MeshAnalysis::RigidifyDeltas(verts, deltas, parts, influence, false);
	CHECK(result[0].z == Catch::Approx(1.0f));
	CHECK(result[24].z == Catch::Approx(1.0f));

	// The others move as one: the same delta for a pure lift
	for (size_t v = 1; v < 24; v++) {
		CHECK(result[v].x == Catch::Approx(result[1].x).margin(1e-4));
		CHECK(result[v].y == Catch::Approx(result[1].y).margin(1e-4));
		CHECK(result[v].z == Catch::Approx(result[1].z).margin(1e-4));
	}
	CHECK(result[1].z == Catch::Approx(1.1f).margin(0.02));
}

TEST_CASE("Weight deviation compares with the closest body point", "[MeshAnalysis]") {
	std::vector<Vector3> bodyVerts;
	std::vector<Triangle> bodyTris;
	MakeGrid(2, 1.0f, bodyVerts, bodyTris);

	// The body is weighted to A on the left half, B on the right
	std::unordered_map<uint16_t, float> bodyA, bodyB;
	for (uint16_t i = 0; i < bodyVerts.size(); i++) {
		float right = bodyVerts[i].x / 2.0f;
		bodyB[i] = right;
		bodyA[i] = 1.0f - right;
	}

	std::vector<Vector3> points = {{0.0f, 1.0f, 0.1f}, {2.0f, 1.0f, 0.1f}, {1.0f, 1.0f, 0.1f}, {50.0f, 0.0f, 0.0f}};
	auto closest = MeshAnalysis::ClosestSurfacePoints(bodyVerts, bodyTris, points, 1.0f);
	REQUIRE(closest.size() == 4);
	CHECK(closest[0].distance == Catch::Approx(0.1f).margin(1e-4));
	CHECK(closest[3].triangle == -1);

	// Point 0 matches the body, point 1 has the opposite bone, point 2 is half off
	std::unordered_map<uint16_t, float> pointA = {{0, 1.0f}, {1, 1.0f}, {2, 1.0f}};
	auto deviation = MeshAnalysis::WeightDeviation(closest, bodyTris, {{"A", &bodyA}, {"B", &bodyB}}, {{"A", &pointA}});
	CHECK(deviation[0] == Catch::Approx(0.0f).margin(1e-4));
	CHECK(deviation[1] == Catch::Approx(1.0f).margin(1e-4));
	CHECK(deviation[2] == Catch::Approx(0.5f).margin(1e-4));
	CHECK(deviation[3] == -1.0f);
}

namespace {
// Neighbors of each vertex through the triangles
std::vector<std::vector<int>> GridNeighbors(size_t count, const std::vector<Triangle>& tris) {
	std::vector<std::set<int>> sets(count);
	for (auto& t : tris) {
		const uint16_t p[3] = {t.p1, t.p2, t.p3};
		for (int i = 0; i < 3; i++)
			for (int j = 0; j < 3; j++)
				if (i != j)
					sets[p[i]].insert(p[j]);
	}
	std::vector<std::vector<int>> neighbors(count);
	for (size_t v = 0; v < count; v++)
		neighbors[v].assign(sets[v].begin(), sets[v].end());
	return neighbors;
}
} // namespace

TEST_CASE("Edge strain ignores turns and finds tearing", "[MeshAnalysis]") {
	std::vector<Vector3> verts;
	std::vector<Triangle> tris;
	MakeGrid(2, 1.0f, verts, tris);

	// Turned by 90 degrees about Z: nothing stretches
	std::vector<Vector3> turned;
	for (auto& v : verts)
		turned.emplace_back(-v.y, v.x, v.z);
	auto stats = MeshAnalysis::AnalyzeStrain(verts, turned, tris);
	CHECK(stats.edges == 16);
	CHECK(stats.maxStrain == Catch::Approx(0.0f).margin(1e-5));
	CHECK(stats.stretched == 0);

	// The right column pulled away to x = 4: its edges to the middle double in length
	std::vector<Vector3> torn = verts;
	for (auto& v : torn)
		if (v.x > 1.5f)
			v.x = 4.0f;
	stats = MeshAnalysis::AnalyzeStrain(verts, torn, tris);
	CHECK(stats.maxStrain > 1.0f);
	CHECK(stats.stretched > 0);
	CHECK(stats.vertexStrain[2] > 1.0f);
	CHECK(stats.vertexStrain[0] == Catch::Approx(0.0f).margin(1e-5));

	// Shrinking counts like stretching
	std::vector<Vector3> shrunk;
	for (auto& v : verts)
		shrunk.push_back(v * 0.5f);
	CHECK(MeshAnalysis::AnalyzeStrain(verts, shrunk, tris).maxStrain == Catch::Approx(1.0f));
}

TEST_CASE("Smoothing weights turns a hard border into a gradient", "[MeshAnalysis]") {
	std::vector<Vector3> verts;
	std::vector<Triangle> tris;
	MakeGrid(8, 1.0f, verts, tris);
	auto neighbors = GridNeighbors(verts.size(), tris);

	// Bone 0 on the left half, bone 1 on the right, bone 2 unused
	MeshAnalysis::DenseWeights weights(verts.size(), std::vector<float>(3, 0.0f));
	for (size_t v = 0; v < verts.size(); v++)
		weights[v][verts[v].x < 4.0f ? 0 : 1] = 1.0f;

	auto jumpBefore = MeshAnalysis::WeightJump(weights, neighbors);
	CHECK(*std::max_element(jumpBefore.begin(), jumpBefore.end()) == Catch::Approx(1.0f));

	auto smoothed = MeshAnalysis::SmoothWeights(weights, neighbors, {}, 20, 0.5f);
	auto jumpAfter = MeshAnalysis::WeightJump(smoothed, neighbors);
	CHECK(*std::max_element(jumpAfter.begin(), jumpAfter.end()) < 0.5f);
	for (auto& w : smoothed) {
		CHECK(w[0] + w[1] + w[2] == Catch::Approx(1.0f).margin(1e-4));
		CHECK(w[2] == 0.0f);
	}
	// The far edges keep most of their own bone
	CHECK(smoothed[0][0] > 0.9f);

	// Vertices without influence stay as they are
	std::vector<float> influence(verts.size(), 1.0f);
	influence[3] = 0.0f;
	auto anchored = MeshAnalysis::SmoothWeights(weights, neighbors, influence, 20, 0.5f);
	CHECK(anchored[3] == weights[3]);

	// Only some bones: the others stay, and each vertex keeps its total on the blended ones
	for (auto& w : weights) {
		w[0] *= 0.5f;
		w[1] *= 0.5f;
		w[2] = 0.5f;
	}
	std::vector<bool> bones = {true, true, false};
	auto partial = MeshAnalysis::SmoothWeights(weights, neighbors, {}, 20, 0.5f, &bones);
	for (auto& w : partial) {
		CHECK(w[2] == 0.5f);
		CHECK(w[0] + w[1] == Catch::Approx(0.5f).margin(1e-4));
	}
}

TEST_CASE("Weights are limited and normalized", "[MeshAnalysis]") {
	std::vector<float> weights = {0.4f, 0.3f, 0.2f, 0.05f, 0.005f};
	CHECK(MeshAnalysis::LimitWeights(weights, 3, 0.01f));
	CHECK(weights[3] == 0.0f);
	CHECK(weights[4] == 0.0f);
	CHECK(weights[0] == Catch::Approx(0.4f / 0.9f));
	CHECK(weights[0] + weights[1] + weights[2] == Catch::Approx(1.0f));

	// The largest stays when all are tiny
	std::vector<float> tiny = {0.002f, 0.001f};
	MeshAnalysis::LimitWeights(tiny, 4, 0.01f);
	CHECK(tiny[0] == Catch::Approx(1.0f));
	CHECK(tiny[1] == 0.0f);

	std::vector<float> fine = {0.5f, 0.5f};
	CHECK_FALSE(MeshAnalysis::LimitWeights(fine, 4, 0.01f));
}

TEST_CASE("Slider transfer pins the chosen vertex and preserves rigid offsets", "[MeshAnalysis][Transfer]") {
    using namespace MeshAnalysis;
    std::vector<Vector3> body{{3,4,0}, {4,4,0}, {3,5,0}};
    std::vector<Triangle> surface{{0,1,2}};
    std::vector<Vector3> delta{{1,2,3}, {0,3,3}, {0,1,3}};
    std::vector<Vector3> target{{3,4,0}, {5,4,0}};
    std::vector<Vector3> out;
    std::vector<TransferFit> fits;
    REQUIRE(TransferRigidSlider(body, surface, delta, {0}, target, {}, TransferMode::Anchored, out, fits));
    REQUIRE((out[0] - delta[0]).length() < 1e-5f);
    REQUIRE((out[1] - Vector3(-1,4,3)).length() < 1e-5f);
    REQUIRE(fits[0].rms < 1e-5);
    delta = {{}, {1,0,0}, {}};
    REQUIRE(TransferRigidSlider(body, surface, delta, {0}, target, {}, TransferMode::Anchored, out, fits));
    REQUIRE(out[1].length() < 1e-5f);
    REQUIRE(TransferRigidSlider(body, surface, delta, {0}, target, {}, TransferMode::Centroid, out, fits));
    REQUIRE(out[1].length() > 0.1f);
    REQUIRE_FALSE(TransferRigidSlider(body, {}, delta, {0}, target, {}, TransferMode::Anchored, out, fits));
    REQUIRE_FALSE(TransferRigidSlider(body, surface, delta, {-1}, target, {}, TransferMode::Move, out, fits));
}

TEST_CASE("Two anchors move whole pieces even across the bisector", "[MeshAnalysis][Transfer]") {
    using namespace MeshAnalysis;
    std::vector<Vector3> body{{-2,0,0}, {2,0,0}}, delta{{-1,1,0}, {1,1,0}};
    std::vector<Vector3> target{{-3,0,0}, {-2,1,0}, {0.2f,0,0}, {2,0,0}, {3,0,0}, {3,1,0}};
    std::vector<Vector3> out;
    std::vector<TransferFit> fits;
    REQUIRE(TransferRigidSlider(body, {}, delta, {0,1}, target, {{0,1,2},{3,4,5}}, TransferMode::Move, out, fits));
    for (size_t i = 0; i < target.size(); i++)
        REQUIRE((out[i] - delta[i / 3]).length() < 1e-6f);
    REQUIRE_FALSE(TransferRigidSlider(body, {}, delta, {0,1}, target, {{0,1,2},{3,4,5},{1,2,3}}, TransferMode::Move, out, fits));
}

TEST_CASE("Automatic anchors and manual master transfer work across unrelated topology", "[MeshAnalysis][Transfer]") {
    using namespace MeshAnalysis;
    std::vector<Vector3> master{{-3,0,0},{-2,1,0},{-2,0,0},{2,0,0},{3,0,0},{2,1,0}};
    std::vector<Triangle> tris{{0,1,2},{3,4,5}};
    std::vector<Vector3> target{{-2,0,0},{2,0,0}};
    auto anchors = DetectTransferAnchors(master, target, true);
    REQUIRE(anchors.size() == 2);
    CHECK(anchors[0] == 2);
    CHECK(anchors[1] == 3);
    CHECK(DetectTransferAnchors(master, {target[0]}, true).empty());
    CHECK(TransferTopology(6, tris) != TransferTopology(7, tris));
    CHECK(TransferTopology(6, tris) != TransferTopology(6, {{0,2,1},{3,4,5}}));
    std::vector<Vector3> deltas;
    for (auto v : master)
        deltas.emplace_back(v.x < 0 ? -1.f : 1.f, 1.6f, -0.35f);
    std::vector<RigidMotion> motions;
    REQUIRE(FitTransfer(master, tris, deltas, anchors, TransferMode::Move, true, motions));
    CHECK((motions[0].Delta(target[0]) - deltas[0]).length() < 1e-5f);
    CHECK((motions[1].Delta(target[1]) - deltas[3]).length() < 1e-5f);
    for (size_t i = 0; i < master.size(); i++)
        deltas[i] = Vector3(-master[i].y, master[i].x, 2) - master[i];
    REQUIRE(FitTransfer(master, tris, deltas, {0}, TransferMode::Centroid, true, motions));
    CHECK((motions[0].Delta({5,1,0}) - Vector3(-6,4,2)).length() < 1e-5f);
}

TEST_CASE("Anchor presets reject changed topology and invalid vertex lists", "[MeshAnalysis][Transfer]") {
    using namespace MeshAnalysis;
    std::vector<Triangle> tris{{0,1,2}};
    auto prefix = "ST1 " + std::to_string(TransferTopology(3, tris)) + " ";
    CHECK(ReadAnchorPreset(prefix + "0", 3, tris) == std::vector<int>{0});
    CHECK(ReadAnchorPreset(prefix + "2 0\n", 3, tris) == std::vector<int>({2,0}));
    CHECK(ReadAnchorPreset(prefix + "0", 3, {{0,2,1}}).empty());
    for (auto bad : {"", "0 0", "3", "-1", "0 1 2", "0 extra", "0 1 extra"})
        CHECK(ReadAnchorPreset(prefix + bad, 3, tris).empty());
}

TEST_CASE("Transfer preserves a stationary side and rejects invalid geometry", "[MeshAnalysis][Transfer]") {
    using namespace MeshAnalysis;
    std::vector<Vector3> source{{-2,0,0},{2,0,0},{3,0,0},{2,1,0}};
    std::vector<Vector3> movement{{},{0,1,0},{0,1,0},{0,1,0}};
    std::vector<RigidMotion> fit;
    REQUIRE(FitTransfer(source, {{1,2,3}}, movement, {0,1}, TransferMode::Centroid, true, fit));
    CHECK(fit[0].Delta({-3,2,1}).IsZero());
    CHECK((fit[1].Delta({3,2,1}) - Vector3(0,1,0)).IsZero(true));
    CHECK_FALSE(FitTransfer(source, {}, movement, {0,0}, TransferMode::Move, false, fit));
    movement[0].x = NAN;
    CHECK_FALSE(FitTransfer(source, {}, movement, {0}, TransferMode::Move, false, fit));
    std::vector<size_t> groups;
    CHECK_FALSE(AssignTransferParts(movement, {}, {source[0], source[1]}, groups));
}

TEST_CASE("Fit review compares residual with source motion for both source types", "[MeshAnalysis][Transfer]") {
    using namespace MeshAnalysis;
    std::vector<Vector3> points{{0,0,0},{1,0,0},{0,1,0}};
    std::vector<RigidMotion> fit;
    for (bool master : {false,true}) {
        REQUIRE(FitTransfer(points, {{0,1,2}}, {{0,1,0},{0,1,0},{0,1,0}}, {0}, TransferMode::Move, master, fit));
        CHECK_FALSE(fit[0].fit.NeedsReview());
        REQUIRE(FitTransfer(points, {{0,1,2}}, {{0,1,0},{0,-1,0},{0,1,0}}, {0}, TransferMode::Move, master, fit));
        CHECK(fit[0].fit.NeedsReview());
    }
}

#include "components/TransferPreset.h"

TEST_CASE("Transfer presets preserve settings and read legacy anchors", "[Transfer]") {
    using namespace MeshAnalysis;
    const std::string legacy = "ST1 18213110940439118376 18061 18076";
    auto old = TransferPreset::Decode(legacy);
    REQUIRE(old);
    CHECK(old->source.empty());
    CHECK(old->anchors == legacy);
    TransferPreset original{"3BA", true, 2, true, {"Breasts", "Name with spaces"}, legacy};
    auto decoded = TransferPreset::Decode(original.Encode());
    REQUIRE(decoded);
    CHECK(decoded->Encode() == original.Encode());
    original.reference = false;
    CHECK_FALSE(TransferPreset::Decode(original.Encode()));
    CHECK_FALSE(TransferPreset::Decode("ST2 {}"));
    CHECK_FALSE(TransferPreset::Decode("ST2 {"));
}

#include <fstream>
#include <iterator>
#ifdef _WIN32
#include <share.h>
#endif

TEST_CASE("Slider Transfer replaces presets without losing previous data on failure", "[Transfer]") {
    using MeshAnalysis::TransferPreset;
    namespace fs = std::filesystem;
    const auto dir = fs::temp_directory_path() / ("bsos-transfer-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    REQUIRE(fs::create_directory(dir));
    const auto path = dir / "test.stanchors";
    auto read = [&]() {
        std::ifstream input(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input), {});
    };
    TransferPreset preset{"3BA", true, 2, true, {"Breasts"}, "ST1 123 45"};
    for (int i = 0; i < 10; ++i) {
        preset.anchors = "ST1 123 " + std::to_string(45 + i);
        REQUIRE(TransferPreset::Save(path, preset.Encode()));
        auto loaded = TransferPreset::Decode(read());
        REQUIRE(loaded);
        CHECK(loaded->Encode() == preset.Encode());
    }
    CHECK_FALSE(TransferPreset::Save(path, "ST2 {"));
    CHECK(read() == preset.Encode());
    // A file cannot replace a directory. Check cleanup after a failed rename.
    CHECK_FALSE(TransferPreset::Save(dir, preset.Encode()));
#ifdef _WIN32
    FILE* locked = _wfsopen(path.c_str(), L"rb", _SH_DENYRW);
    REQUIRE(locked);
    const bool saved = TransferPreset::Save(path, "ST1 123 99");
    std::fclose(locked);
    CHECK_FALSE(saved);
#endif
    CHECK(read() == preset.Encode());
    CHECK(fs::remove(path));
    CHECK(fs::remove(dir));
}

#include "components/OriginTransform.h"
#include "render/CursorDepth.h"

TEST_CASE("Individual origins preserve the mirror seam", "[Origins]") {
    nifly::Matrix4 transform;
    SECTION("Move") { transform.Translate(3, 4, 0); }
    SECTION("Rotate") { transform.Rotate(1.5707963f, 0, 0, 1); }
    SECTION("Scale") { transform.Scale(2, 3, 1); }
    const Vector3 point{0, 2, 1};
    const Vector3 center{1, 0, 0};
    const auto direct = center + transform * (point - center);
    REQUIRE(std::fabs(direct.x) > nifly::EPSILON);
    for (bool mirrored : {false, true}) {
        const Vector3 pivot{mirrored ? -1.0f : 1.0f, 0, 0};
        const auto result = TransformOriginPoint(point, pivot, {}, transform, false, mirrored, true, 0, true);
        CHECK(result.x == 0);
        CHECK(result.y == Catch::Approx(direct.y));
        CHECK(result.z == Catch::Approx(direct.z));
    }
    CHECK(TransformOriginPoint(point, center, {}, transform, false, false, false, 0, true).x == direct.x);
}

TEST_CASE("An origin on an offset mirror plane transforms both sides", "[Origins]") {
    nifly::Matrix4 move;
    move.Translate(1, 2, 0);
    for (bool right : {true, false}) {
        auto apply = [&](float x) {
            return TransformOriginPoint({x,0,0}, {5,0,0}, {}, move, true, false, true, 5, right);
        };
        CHECK(apply(5).x == 5);
        CHECK(apply(7).x == (right ? 8 : 6));
        CHECK(apply(3).x == (right ? 2 : 4));
        CHECK(apply(3).y == 2);
    }
}

TEST_CASE("Cursor depth favors the front mesh even when its vertices are farther away", "[Cursor]") {
    const Vector3 eye{0,0,5};
    const Vector3 front[] = {{-10,-10,1}, {10,-10,1}, {0,10,1}};
    const Vector3 back[] = {{-1,-1,0}, {1,-1,0}, {0,1,0}};
    Triangle face{0,1,2};
    Vector3 nearHit, farHit;
    REQUIRE(face.IntersectRay(front, eye, {0,0,-1}, nullptr, &nearHit));
    REQUIRE(face.IntersectRay(back, eye, {0,0,-1}, nullptr, &farHit));
    REQUIRE(front[2].DistanceTo(eye) > back[2].DistanceTo(eye));
    CursorDepth frontFirst, backFirst;
    CHECK(frontFirst.Accept(eye, nearHit));
    CHECK_FALSE(frontFirst.Accept(eye, farHit));
    CHECK(backFirst.Accept(eye, farHit));
    CHECK(backFirst.Accept(eye, nearHit));
}

#include "components/StarfieldSpace.h"

TEST_CASE("A moving group cannot hide a stationary replacement on the same shape", "[Transfer]") {
    using namespace MeshAnalysis;
    const std::vector<Vector3> points{{-2,0,0}, {-1,0,0}, {2,0,0}};
    const std::vector<Vector3> prior{{0,2,0}, {}, {}};
    std::vector<RigidMotion> motions(2);
    motions[1].movement = {0,1,0};
    double rms;
    std::vector<size_t> cleared;
    std::unordered_map<uint16_t, Vector3> changes;
    CHECK_FALSE(TransferChanges(points, {0,0,1}, motions, {}, prior, false, rms, cleared));
    REQUIRE(TransferChanges(points, {0,0,1}, motions, {}, prior, true, rms, cleared));
    CHECK(cleared == std::vector<size_t>{0});
    REQUIRE(TransferChanges(points, {0,0,1}, motions, {}, prior, true, rms, cleared, &changes));
    CHECK(cleared == std::vector<size_t>{0});
    CHECK(changes.at(0).y == -2);
    CHECK(changes.at(2).y == 1);
    REQUIRE(TransferChanges(points, {0,0,1}, motions, {}, {{},{},{}}, true, rms, cleared));
    CHECK(cleared.empty());
}

TEST_CASE("Centroid fitting follows the patch mean while anchored fitting pins the vertex", "[Transfer]") {
    using namespace MeshAnalysis;
    std::vector<Vector3> points{{3,4,0}, {4,4,0}, {3,5,0}};
    const std::vector<Vector3> delta{{}, {1,0,0}, {}};
    const auto center = (points[0] + points[1] + points[2]) / 3.f;
    std::vector<RigidMotion> motions;
    REQUIRE(FitTransfer(points, {{0,1,2}}, delta, {0}, TransferMode::Centroid, false, motions));
    CHECK(motions[0].Delta(center).DistanceTo({1.f/3,0,0}) < 1e-5f);
    CHECK(motions[0].fit.samples == 3);
    REQUIRE(FitTransfer(points, {{0,1,2}}, delta, {0}, TransferMode::Anchored, false, motions));
    CHECK(motions[0].Delta(points[0]).IsZero(true));
}

TEST_CASE("Auto pairs need both sides and use editor placement for skinned Starfield meshes", "[Transfer]") {
    using namespace MeshAnalysis;
    const std::vector<Vector3> points{{-2,0,0}, {}, {2,0,0}};
    CHECK(DetectTransferAnchors(points, {{},{2,0,0}}, true).empty());
    CHECK(DetectTransferAnchors({{}, {2,0,0}}, points, true).empty());
    CHECK(DetectTransferAnchors(points, {{-0.2f,0,0},{0.2f,0,0}}, true) == std::vector<int>{0,2});
    CHECK(DetectTransferAnchors(points, {{}}, false) == std::vector<int>{1});
    nifly::MatTransform skin;
    skin.translation = {1,0,0};
    const auto placed = ShapeToGlobalForConform(skin, true, true).ApplyTransform({});
    CHECK(DetectTransferAnchors({{1,0,0},{70,0,0}}, {placed}, false) == std::vector<int>{1});
}

TEST_CASE("Origin radius picking covers gaps between samples and degenerate edges", "[Origins]") {
    CHECK(OriginSegmentDistance({13,1}, {0,0}, {26,0}) == Catch::Approx(1.f));
    CHECK(OriginSegmentDistance({34,0}, {0,0}, {26,0}) == Catch::Approx(8.f));
    CHECK(OriginSegmentDistance({3,4}, {}, {}) == Catch::Approx(5.f));
}

TEST_CASE("Preset IDs must be separate unsigned decimal tokens", "[Transfer]") {
    using namespace MeshAnalysis;
    const auto header = "ST1 " + std::to_string(TransferTopology(10, {})) + " ";
    for (auto ids : {"3+5", "3-0", "-0", "+3", "3.5", "3 4294967296"})
        CHECK(ReadAnchorPreset(header + ids, 10, {}).empty());
    CHECK(ReadAnchorPreset(header + "3\t5\r\n", 10, {}) == std::vector<int>{3,5});
}

TEST_CASE("A transfer reuses topology but chooses a fresh patch per slider", "[MeshAnalysis][Transfer]") {
    using namespace MeshAnalysis;
    const std::vector<Vector3> points{{1,0,0}, {2,0,0}, {1,1,0}, {2,1,0}};
    const std::vector<Triangle> surface{{0,1,2}, {1,3,2}};
    TransferSource source(points, surface, {0}, false);
    std::vector<RigidMotion> motions;
    // Collapse the first ring onto the X axis. The next ring is still usable.
    std::vector<Vector3> delta(points.size());
    delta[2] = {0,-1,0};
    REQUIRE(source.Fit(delta, TransferMode::Anchored, motions));
    CHECK(motions.front().fit.samples == 3);
    CHECK(motions.front().fit.NeedsReview());
    delta[3] = {0,-1,0};
    CHECK_FALSE(source.Fit(delta, TransferMode::Anchored, motions));

    // A quarter turn about (1,0,0) needs just the first ring.
    delta = {{}, {-1,1,0}, {-1,-1,0}, {0,12,0}};
    REQUIRE(source.Fit(delta, TransferMode::Anchored, motions));
    const auto& motion = motions.front();
    CHECK(motion.fit.samples == 2);
    CHECK_FALSE(motion.fit.NeedsReview());
    const Vector3 rest{3,0,0};
    const auto end = rest + motion.Delta(rest);
    CHECK(end.DistanceTo({1,2,0}) < 1e-5f);
    CHECK(end.DistanceTo(points[0]) == Catch::Approx(2));
    CHECK((rest + motion.Delta(rest) * 0.5f).DistanceTo(points[0]) == Catch::Approx(std::sqrt(2.f)));

    // Receiver-local offsets must not include the receiver's own translation.
    nifly::MatTransform receiver;
    receiver.translation = {3,0,0};
    receiver.rotation = nifly::Matrix3(0,1,0, -1,0,0, 0,0,1);
    receiver.scale = 0.5f;
    const std::vector<Vector3> target{rest, {5,0,0}};
    REQUIRE(receiver.ApplyTransform({0,4,0}) == target[1]);
    std::unordered_map<uint16_t, Vector3> changes;
    std::vector<size_t> cleared;
    double rms;
    REQUIRE(TransferChanges(target, {0,0}, motions, receiver.InverseTransform(), {{},{}}, false, rms, cleared, &changes));
    const auto p = receiver.ApplyTransform(changes.at(0));
    const auto q = receiver.ApplyTransform(Vector3(0,4,0) + changes.at(1));
    CHECK(p.DistanceTo({1,2,0}) < 1e-5f);
    CHECK(q.DistanceTo({1,4,0}) < 1e-5f);
    CHECK(p.DistanceTo(q) == Catch::Approx(2));

    // A stretch should raise a warning without scaling the accessory.
    delta = {{}, {1,0,0}, {0,1,0}, {}};
    REQUIRE(source.Fit(delta, TransferMode::Anchored, motions));
    CHECK(motions.front().fit.NeedsReview());
    CHECK(motions.front().Delta(rest).IsZero(true));
}

TEST_CASE("Master groups retain separate corrections across sliders", "[MeshAnalysis][Transfer]") {
    using namespace MeshAnalysis;
    const std::vector<Vector3> points{{-2,0,0},{-1,0,0},{-2,1,0},{2,0,0},{1,0,0},{2,1,0}};
    const std::vector<Triangle> surface{{0,1,2},{3,4,5}};
    TransferSource master(points, surface, {0,3}, true);
    std::vector<RigidMotion> motions;
    std::vector<Vector3> delta(points.size());
    for (int k : {0,1}) {
        std::fill(delta.begin(), delta.end(), Vector3());
        std::fill_n(delta.begin() + k * 3, 3, Vector3(0,2,0));
        REQUIRE(master.Fit(delta, TransferMode::Centroid, motions));
        REQUIRE(motions.size() == 2);
        CHECK(motions[k].Delta({4,1,0}).DistanceTo({0,2,0}) < 1e-5f);
        CHECK(motions[1-k].Delta({4,1,0}).IsZero());
    }
    CHECK_FALSE(FitTransfer({{1,0,0},{1,0,0}}, {}, {{},{0,2,0}}, {0,1}, TransferMode::Move, false, motions));
}

TEST_CASE("Uniform transfer scaling is optional and preserves the fitted pivot", "[MeshAnalysis][Transfer]") {
    using namespace MeshAnalysis;
    const std::vector<Vector3> points{{4,2,1}, {5,2,1}, {4,3,1}};
    const std::vector<Triangle> triangles{{0,1,2}};
    for (bool master : {false, true}) {
        TransferSource rigid(points, triangles, {0}, master);
        TransferSource scaled(points, triangles, {0}, master, true);
        for (float factor : {0.5f, 2.0f}) {
            // Rotate 90 degrees around Z, scale and translate.
            const std::vector<Vector3> delta{{1,2,0}, {0,2+factor,0}, {1-factor,1,0}};
            std::vector<RigidMotion> motions;
            for (auto mode : {TransferMode::Anchored, TransferMode::Centroid}) {
                REQUIRE(rigid.Fit(delta, mode, motions));
                CHECK(motions.front().turn.scale == 1.0);
                REQUIRE(scaled.Fit(delta, mode, motions));
                REQUIRE(motions.size() == 1);
                CHECK(motions.front().turn.scale == Catch::Approx(factor));
                CHECK(motions.front().fit.rms < 1e-5);
                CHECK(motions.front().Delta(points[0]).DistanceTo(delta[0]) < 1e-5f);
                CHECK(motions.front().Delta({4,2,3}).DistanceTo({1,2,2*factor-2}) < 1e-5f);
            }
            REQUIRE(scaled.Fit(delta, TransferMode::Move, motions));
            CHECK(motions.front().turn.scale == 1.0);
        }
    }
}

TEST_CASE("Transfer scaling defaults off for older presets", "[Transfer]") {
    using namespace MeshAnalysis;
    TransferPreset preset{"Body", true, 1, false, {"Size"}, "ST1 123 0"};
    preset.allowScale = true;
    auto decoded = TransferPreset::Decode(preset.Encode());
    REQUIRE(decoded);
    CHECK(decoded->allowScale);
    auto data = nlohmann::json::parse(preset.Encode().substr(4));
    data.erase("allowScale");
    decoded = TransferPreset::Decode("ST2 " + data.dump());
    REQUIRE(decoded);
    CHECK_FALSE(decoded->allowScale);
    data["allowScale"] = "false";
    CHECK_FALSE(TransferPreset::Decode("ST2 " + data.dump()));
    preset.mode = 0;
    decoded = TransferPreset::Decode(preset.Encode());
    REQUIRE(decoded);
    CHECK_FALSE(decoded->allowScale);
}
