#include "components/Mesh.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>
#include <utility>
#include <vector>

using nifly::Triangle;
using nifly::Vector3;

namespace {
std::unique_ptr<Mesh> MakeMesh(const std::vector<Vector3>& verts, const std::vector<Triangle>& tris) {
	auto m = std::make_unique<Mesh>();
	m->nVerts = static_cast<int>(verts.size());
	m->nTris = static_cast<int>(tris.size());
	m->verts = std::make_unique<Vector3[]>(verts.size());
	m->norms = std::make_unique<Vector3[]>(verts.size());
	m->tris = std::make_unique<Triangle[]>(tris.size());
	std::copy(verts.begin(), verts.end(), m->verts.get());
	std::copy(tris.begin(), tris.end(), m->tris.get());
	return m;
}

// Bumpy strips of quads next to each other. The vertices along their borders are split, like UV seams.
void MakeStrips(int strips, int rows, std::vector<Vector3>& verts, std::vector<Triangle>& tris) {
	for (int s = 0; s < strips; s++) {
		const int first = static_cast<int>(verts.size());
		for (int r = 0; r < rows; r++)
			for (int side = 0; side < 2; side++)
				verts.emplace_back(static_cast<float>(s + side), static_cast<float>(r), std::sin((s + side) * 1.7f + r * 0.9f));

		for (int r = 0; r + 1 < rows; r++) {
			const uint16_t v = static_cast<uint16_t>(first + r * 2);
			tris.emplace_back(v, static_cast<uint16_t>(v + 1), static_cast<uint16_t>(v + 2));
			tris.emplace_back(static_cast<uint16_t>(v + 1), static_cast<uint16_t>(v + 3), static_cast<uint16_t>(v + 2));
		}
	}
}

// Every pair of vertices at the same position, compared one by one
std::vector<std::set<int>> WeldsByPairs(const std::vector<Vector3>& verts) {
	std::vector<std::set<int>> welds(verts.size());
	for (size_t a = 0; a < verts.size(); a++)
		for (size_t b = 0; b < verts.size(); b++)
			if (verts[a] == verts[b])
				welds[a].insert(static_cast<int>(b));
	return welds;
}

// The definition of Mesh::adjVerts: all welds of both ends of each edge are neighbors
std::vector<std::set<int>> NeighborsByPairs(const std::vector<std::set<int>>& welds, const std::vector<Triangle>& tris) {
	std::vector<std::set<int>> neighbors(welds.size());
	for (const Triangle& t : tris) {
		for (auto& edge : {std::pair(t.p1, t.p2), std::pair(t.p2, t.p3), std::pair(t.p3, t.p1)}) {
			for (int a : welds[edge.first]) {
				for (int b : welds[edge.second]) {
					neighbors[a].insert(b);
					neighbors[b].insert(a);
				}
			}
		}
	}
	return neighbors;
}

void CheckAgainstPairs(const std::vector<Vector3>& verts, const std::vector<Triangle>& tris) {
	auto m = MakeMesh(verts, tris);
	m->CalcWeldVerts();
	m->BuildVertexAdjacency();
	REQUIRE(m->adjVerts);

	const auto welds = WeldsByPairs(verts);
	const auto neighbors = NeighborsByPairs(welds, tris);
	for (int v = 0; v < m->nVerts; v++) {
		INFO("vertex " << v);
		std::vector<int> weldSet;
		m->GetWeldSet(v, weldSet);
		REQUIRE(weldSet.size() == welds[v].size());
		CHECK(weldSet[0] == v);
		CHECK(std::set<int>(weldSet.begin(), weldSet.end()) == welds[v]);
		CHECK(m->LeastWeldedVertexIndex(v) == *welds[v].begin());

		std::vector<int> others;
		m->DoForEachWeldedVertex(v, [&](int p) { others.push_back(p); });
		CHECK(others == std::vector<int>(weldSet.begin() + 1, weldSet.end()));

		CHECK(m->adjVerts[v] == std::vector<int>(neighbors[v].begin(), neighbors[v].end()));
	}

	// Normals: the sum of the normals at the same position that are less than the seam angle apart
	std::vector<Vector3> own(verts.size());
	for (const Triangle& t : tris) {
		Triangle tri = t;
		const Vector3 n = tri.trinormal(verts);
		own[t.p1] += n;
		own[t.p2] += n;
		own[t.p3] += n;
	}
	for (auto& n : own)
		n.Normalize();

	for (float angle : {60.0f, 120.0f}) {
		m->smoothSeamNormalsAngle = angle;
		m->SmoothNormals();
		for (int v = 0; v < m->nVerts; v++) {
			Vector3 expected = own[v];
			for (int w : welds[v])
				if (w != v && own[v].angle(own[w]) < angle * nifly::DEG2RAD)
					expected += own[w];
			expected.Normalize();
			INFO("vertex " << v << ", angle " << angle);
			CHECK((m->norms[v] - expected).length() < 1e-5f);
		}
	}
}
} // namespace

TEST_CASE("Welds, neighbors and seam normals match comparing every pair of vertices", "[Mesh]") {
	std::vector<Vector3> verts;
	std::vector<Triangle> tris;
	MakeStrips(6, 8, verts, tris);

	SECTION("Split seams") {
		CheckAgainstPairs(verts, tris);
	}

	SECTION("Some triangles collapsed to one point") {
		for (int v : {0, 1, 2, 3, 4, 20, 21, 22, 23, 50, 70})
			verts[v] = Vector3(2.5f, 3.5f, 4.0f);
		CheckAgainstPairs(verts, tris);
	}
}

TEST_CASE("Calculating the welds again forgets the old ones", "[Mesh]") {
	const Vector3 a(1.0f, 0.0f, 0.0f);
	const Vector3 b(5.0f, 0.0f, 0.0f);
	auto m = MakeMesh({a, a, Vector3(9.0f, 0.0f, 0.0f), b, b}, {Triangle(0, 2, 3)});
	m->CalcWeldVerts();
	CHECK(m->LeastWeldedVertexIndex(1) == 0);
	CHECK(m->LeastWeldedVertexIndex(4) == 3);

	// Vertex 0 moves away, and 1 to 2
	m->verts[0] = Vector3(20.0f, 0.0f, 0.0f);
	m->verts[1] = m->verts[2];
	m->CalcWeldVerts();
	CHECK(m->LeastWeldedVertexIndex(0) == 0);
	CHECK(m->LeastWeldedVertexIndex(1) == 1);
	CHECK(m->LeastWeldedVertexIndex(2) == 1);
	CHECK(m->LeastWeldedVertexIndex(3) == 3);
	CHECK(m->LeastWeldedVertexIndex(4) == 3);
	CHECK_FALSE(m->weldVerts.FindGroup(0));
}

TEST_CASE("Seam normals of hundreds of triangles that meet at one point match comparing every pair", "[Mesh]") {
	// A fan of separate triangles. No angle between two of them is close to the tested seam angles.
	constexpr int count = 301;
	std::vector<Vector3> verts;
	std::vector<Triangle> tris;
	for (int i = 0; i < count; i++) {
		for (int side = 0; side < 2; side++) {
			const float a = static_cast<float>((i + side) % count) * 2.0f * nifly::PI / count;
			verts.emplace_back(20.0f * std::cos(a), 20.0f * std::sin(a), 0.0f);
		}
		verts.emplace_back(0.0f, 0.0f, 30.0f);
		const uint16_t v = static_cast<uint16_t>(i * 3);
		tris.emplace_back(v, static_cast<uint16_t>(v + 1), static_cast<uint16_t>(v + 2));
	}
	CheckAgainstPairs(verts, tris);
}

TEST_CASE("Thousands of vertices at the same position share their weld group and neighbors", "[Mesh]") {
	std::vector<Vector3> verts;
	std::vector<Triangle> tris;
	MakeStrips(340, 25, verts, tris);

	// The first 18 rows of half of the strips, 6120 of 17000 vertices. Pairing them up for each edge
	// took minutes and gigabytes of memory, so this test never ends if that comes back.
	const Vector3 point(5.5f, 3.5f, 50.0f);
	std::vector<int> collapsed;
	for (int s = 0; s < 340; s += 2) {
		for (int i = 0; i < 36; i++) {
			collapsed.push_back(s * 50 + i);
			verts[collapsed.back()] = point;
		}
	}

	auto m = MakeMesh(verts, tris);
	m->CalcWeldVerts();
	m->BuildVertexAdjacency();
	m->SmoothNormals();

	const auto* group = m->weldVerts.FindGroup(collapsed.back());
	REQUIRE(group);
	CHECK(group->size() == collapsed.size());

	// The group and the next row of each of its strips, in one list for all of the group
	const auto& neighbors = m->adjVerts[collapsed.front()];
	CHECK(&neighbors == &m->adjVerts[collapsed.back()]);
	CHECK(std::is_sorted(neighbors.begin(), neighbors.end()));
	CHECK(std::includes(neighbors.begin(), neighbors.end(), collapsed.begin(), collapsed.end()));
	CHECK(std::binary_search(neighbors.begin(), neighbors.end(), 36));
	CHECK(std::binary_search(neighbors.begin(), neighbors.end(), 37));
	CHECK_FALSE(std::binary_search(neighbors.begin(), neighbors.end(), 38));
	CHECK(m->LeastWeldedVertexIndex(collapsed.back()) == 0);
}
