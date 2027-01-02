/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "components/AdaptiveShrinkwrap.h"
#include "components/SectionPath.h"
#include "components/SurfaceFit.h"
#include "utils/AABBTree.h"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <iostream>
#include <string>
#include <utility>

namespace {
using namespace nifly;
using Points = std::vector<Vector3>;
using Faces = std::vector<Triangle>;

// Nine rings of eight points, contact at index 1, then two cap centers.

const Points body = {
	{-5.0f, -2, -1.25f},   {-5.0f, 2, -1.25f},	 {-4.5f, -2, -1.0125f}, {-4.5f, 2, -1.0125f},  {-4.0f, -2, -0.8f},	  {-4.0f, 2, -0.8f},	{-3.5f, -2, -0.6125f},
	{-3.5f, 2, -0.6125f},  {-3.0f, -2, -0.45f},	 {-3.0f, 2, -0.45f},	{-2.5f, -2, -0.3125f}, {-2.5f, 2, -0.3125f},  {-2.0f, -2, -0.2f},	{-2.0f, 2, -0.2f},
	{-1.5f, -2, -0.1125f}, {-1.5f, 2, -0.1125f}, {-1.0f, -2, -0.05f},	{-1.0f, 2, -0.05f},	   {-0.5f, -2, -0.0125f}, {-0.5f, 2, -0.0125f}, {0.0f, -2, -0.0f},
	{0.0f, 2, -0.0f},	   {0.5f, -2, -0.0125f}, {0.5f, 2, -0.0125f},	{1.0f, -2, -0.05f},	   {1.0f, 2, -0.05f},	  {1.5f, -2, -0.1125f}, {1.5f, 2, -0.1125f},
	{2.0f, -2, -0.2f},	   {2.0f, 2, -0.2f},	 {2.5f, -2, -0.3125f},	{2.5f, 2, -0.3125f},   {3.0f, -2, -0.45f},	  {3.0f, 2, -0.45f},	{3.5f, -2, -0.6125f},
	{3.5f, 2, -0.6125f},   {4.0f, -2, -0.8f},	 {4.0f, 2, -0.8f},		{4.5f, -2, -1.0125f},  {4.5f, 2, -1.0125f},	  {5.0f, -2, -1.25f},	{5.0f, 2, -1.25f},
};
const Faces bodyFaces = {
	{0, 2, 1},	  {1, 2, 3},	{2, 4, 3},	  {3, 4, 5},	{4, 6, 5},	  {5, 6, 7},	{6, 8, 7},	  {7, 8, 9},	{8, 10, 9},	  {9, 10, 11},
	{10, 12, 11}, {11, 12, 13}, {12, 14, 13}, {13, 14, 15}, {14, 16, 15}, {15, 16, 17}, {16, 18, 17}, {17, 18, 19}, {18, 20, 19}, {19, 20, 21},
	{20, 22, 21}, {21, 22, 23}, {22, 24, 23}, {23, 24, 25}, {24, 26, 25}, {25, 26, 27}, {26, 28, 27}, {27, 28, 29}, {28, 30, 29}, {29, 30, 31},
	{30, 32, 31}, {31, 32, 33}, {32, 34, 33}, {33, 34, 35}, {34, 36, 35}, {35, 36, 37}, {36, 38, 37}, {37, 38, 39}, {38, 40, 39}, {39, 40, 41},
};
const Points rest = {
	{-4, -1, 0.6799999999999999f},
	{-4, 0, 0.6799999999999999f},
	{-4, 1, 0.6799999999999999f},
	{-4, 1, 0.8799999999999999f},
	{-4, 0.2f, 0.8799999999999999f},
	{-4, 0, 0.98f},
	{-4, -0.2f, 0.8799999999999999f},
	{-4, -1, 0.8799999999999999f},
	{-3, -1, 0.8200000000000001f},
	{-3, 0, 0.8200000000000001f},
	{-3, 1, 0.8200000000000001f},
	{-3, 1, 1.02f},
	{-3, 0.2f, 1.02f},
	{-3, 0, 1.12f},
	{-3, -0.2f, 1.02f},
	{-3, -1, 1.02f},
	{-2, -1, 0.92f},
	{-2, 0, 0.92f},
	{-2, 1, 0.92f},
	{-2, 1, 1.12f},
	{-2, 0.2f, 1.12f},
	{-2, 0, 1.22f},
	{-2, -0.2f, 1.12f},
	{-2, -1, 1.12f},
	{-1, -1, 0.98f},
	{-1, 0, 0.98f},
	{-1, 1, 0.98f},
	{-1, 1, 1.18f},
	{-1, 0.2f, 1.18f},
	{-1, 0, 1.28f},
	{-1, -0.2f, 1.18f},
	{-1, -1, 1.18f},
	{0, -1, 1.0f},
	{0, 0, 1.0f},
	{0, 1, 1.0f},
	{0, 1, 1.2f},
	{0, 0.2f, 1.2f},
	{0, 0, 1.3f},
	{0, -0.2f, 1.2f},
	{0, -1, 1.2f},
	{1, -1, 0.98f},
	{1, 0, 0.98f},
	{1, 1, 0.98f},
	{1, 1, 1.18f},
	{1, 0.2f, 1.18f},
	{1, 0, 1.28f},
	{1, -0.2f, 1.18f},
	{1, -1, 1.18f},
	{2, -1, 0.92f},
	{2, 0, 0.92f},
	{2, 1, 0.92f},
	{2, 1, 1.12f},
	{2, 0.2f, 1.12f},
	{2, 0, 1.22f},
	{2, -0.2f, 1.12f},
	{2, -1, 1.12f},
	{3, -1, 0.8200000000000001f},
	{3, 0, 0.8200000000000001f},
	{3, 1, 0.8200000000000001f},
	{3, 1, 1.02f},
	{3, 0.2f, 1.02f},
	{3, 0, 1.12f},
	{3, -0.2f, 1.02f},
	{3, -1, 1.02f},
	{4, -1, 0.6799999999999999f},
	{4, 0, 0.6799999999999999f},
	{4, 1, 0.6799999999999999f},
	{4, 1, 0.8799999999999999f},
	{4, 0.2f, 0.8799999999999999f},
	{4, 0, 0.98f},
	{4, -0.2f, 0.8799999999999999f},
	{4, -1, 0.8799999999999999f},
	{-4, 0, 0.7799999999999999f},
	{4, 0, 0.7799999999999999f},
};
const Faces restFaces = {
	{0, 1, 8},	  {1, 9, 8},	{1, 2, 9},	  {2, 10, 9},	{2, 3, 10},	  {3, 11, 10},	{3, 4, 11},	  {4, 12, 11},	{4, 5, 12},	  {5, 13, 12},	{5, 6, 13},	  {6, 14, 13},
	{6, 7, 14},	  {7, 15, 14},	{7, 0, 15},	  {0, 8, 15},	{8, 9, 16},	  {9, 17, 16},	{9, 10, 17},  {10, 18, 17}, {10, 11, 18}, {11, 19, 18}, {11, 12, 19}, {12, 20, 19},
	{12, 13, 20}, {13, 21, 20}, {13, 14, 21}, {14, 22, 21}, {14, 15, 22}, {15, 23, 22}, {15, 8, 23},  {8, 16, 23},	{16, 17, 24}, {17, 25, 24}, {17, 18, 25}, {18, 26, 25},
	{18, 19, 26}, {19, 27, 26}, {19, 20, 27}, {20, 28, 27}, {20, 21, 28}, {21, 29, 28}, {21, 22, 29}, {22, 30, 29}, {22, 23, 30}, {23, 31, 30}, {23, 16, 31}, {16, 24, 31},
	{24, 25, 32}, {25, 33, 32}, {25, 26, 33}, {26, 34, 33}, {26, 27, 34}, {27, 35, 34}, {27, 28, 35}, {28, 36, 35}, {28, 29, 36}, {29, 37, 36}, {29, 30, 37}, {30, 38, 37},
	{30, 31, 38}, {31, 39, 38}, {31, 24, 39}, {24, 32, 39}, {32, 33, 40}, {33, 41, 40}, {33, 34, 41}, {34, 42, 41}, {34, 35, 42}, {35, 43, 42}, {35, 36, 43}, {36, 44, 43},
	{36, 37, 44}, {37, 45, 44}, {37, 38, 45}, {38, 46, 45}, {38, 39, 46}, {39, 47, 46}, {39, 32, 47}, {32, 40, 47}, {40, 41, 48}, {41, 49, 48}, {41, 42, 49}, {42, 50, 49},
	{42, 43, 50}, {43, 51, 50}, {43, 44, 51}, {44, 52, 51}, {44, 45, 52}, {45, 53, 52}, {45, 46, 53}, {46, 54, 53}, {46, 47, 54}, {47, 55, 54}, {47, 40, 55}, {40, 48, 55},
	{48, 49, 56}, {49, 57, 56}, {49, 50, 57}, {50, 58, 57}, {50, 51, 58}, {51, 59, 58}, {51, 52, 59}, {52, 60, 59}, {52, 53, 60}, {53, 61, 60}, {53, 54, 61}, {54, 62, 61},
	{54, 55, 62}, {55, 63, 62}, {55, 48, 63}, {48, 56, 63}, {56, 57, 64}, {57, 65, 64}, {57, 58, 65}, {58, 66, 65}, {58, 59, 66}, {59, 67, 66}, {59, 60, 67}, {60, 68, 67},
	{60, 61, 68}, {61, 69, 68}, {61, 62, 69}, {62, 70, 69}, {62, 63, 70}, {63, 71, 70}, {63, 56, 71}, {56, 64, 71}, {1, 0, 72},	  {2, 1, 72},	{3, 2, 72},	  {4, 3, 72},
	{5, 4, 72},	  {6, 5, 72},	{7, 6, 72},	  {0, 7, 72},	{73, 64, 65}, {73, 65, 66}, {73, 66, 67}, {73, 67, 68}, {73, 68, 69}, {73, 69, 70}, {73, 70, 71}, {73, 71, 64},
};

constexpr float gap = .05f;
float PathLength(const Points& p) {
	float length = 0;
	for (int i = 9; i <= 65; i += 8)
		length += p[i].DistanceTo(p[i - 8]);
	return length;
}
struct Frame {
	Vector3 contact, up;
	Vector3 Apply(int ring, int index) const {
		auto delta = rest[index] - rest[ring * 8 + 1];
		// The cylindrical bend has constant transverse Y. Transport about Y has zero twist.
		return contact + Vector3{0, delta.y, 0} + up * delta.z;
	}
};

void Measure(const Points& points, const SurfaceFit::SurfaceQuery& surface, const std::array<Frame, 9>& frames, int pins, int method) {
	REQUIRE(points.size() == rest.size());
	float width = 0, thick = 0, ridge = 0, contact = 0, drift = 0, minGap = 1e6f;
	for (int i = 0; i < 9; i++) {
		auto p = points.data() + 8 * i;
		width = std::max(width, std::abs(p[0].DistanceTo(p[2]) / 2 - 1));
		thick = std::max(thick, std::abs((p[0].DistanceTo(p[7]) + p[2].DistanceTo(p[3])) / .4f - 1));
		ridge = std::max(ridge, std::abs((p[5] - (p[4] + p[6]) * .5f).dot(frames[i].up) / .1f - 1));
		contact = std::max(contact, p[1].DistanceTo(frames[i].contact));
		if (i == 0 || (i == 8 && pins == 2))
			for (int j = 0; j < 8; j++)
				drift = std::max(drift, p[j].DistanceTo(frames[i].Apply(i, 8 * i + j)));
	}
	for (auto& p : points) {
		auto h = surface.Closest(p, 3);
		REQUIRE(h.found);
		minGap = std::min(minGap, (p - h.point).dot(h.normal));
	}
	int collapsed = 0, inverted = 0;
	for (auto t : restFaces) {
		auto normal = [&](const Points& p) { return (p[t.p2] - p[t.p1]).cross(p[t.p3] - p[t.p1]); };
		auto n = normal(points);
		if (n.length() <= 1e-6f * normal(rest).length())
			collapsed++;
		else if (n.dot(normal(rest)) < 0)
			inverted++;
	}
	CAPTURE(pins, method, width, thick, ridge, contact, drift, minGap, collapsed, inverted);
	if (method == 3) {
		REQUIRE(width <= .005f);
		REQUIRE(thick <= .005f);
		REQUIRE(ridge <= .005f);
		REQUIRE(contact < 1e-5f);
		REQUIRE(collapsed == 0);
		REQUIRE(inverted == 0);
	}
	// SurfaceFit uses finite lock weights in clipping passes.
	if (method == 0 || method == 3)
		REQUIRE(drift < 1e-5f);
	if (method == 0)
		REQUIRE(collapsed > 0);
}
} // namespace

TEST_CASE("Thick strap comparison with one and two attached ends", "[shrinkwrap]") {
	auto vertices = body;
	auto faces = bodyFaces;
	AABBTree tree(vertices.data(), faces.data(), uint32_t(faces.size()), 100, 2);
	auto normals = SurfaceFit::VertexNormals(body, bodyFaces, .0001f);
	SurfaceFit::SurfaceQuery surface(body, bodyFaces, normals);
	auto project = [&](Vector3 p) {
		AABBTree::RayOptions options;
		options.maxDistance = 3;
		auto hit = tree.NearestRayHit(p, {0, 0, -1}, options);
		REQUIRE(hit);
		Vector3 up{};
		for (int j = 0; j < 3; j++)
			up += normals[faces[hit->facet][j]] * float(hit->bary[j]);
		up.Normalize();
		return Frame{hit->point + up * gap, up};
	};
	std::array<Frame, 9> frames;
	for (int i = 0; i < 9; i++)
		frames[i] = project(rest[8 * i + 1]);
	for (int pins : {1, 2}) {
		Points input = rest;
		SurfaceFit::Options opts;
		opts.gap = gap;
		opts.maxDistance = 3;
		opts.minGap = .02f;
		opts.minNormalAgreement = 0;
		opts.lock.resize(input.size());
		auto ringOf = [](int j) { return j < 72 ? j / 8 : (j - 72) * 8; };
		for (int j = 0; j < 74; j++) {
			int ring = ringOf(j);
			if (ring == 0 || (pins == 2 && ring == 8)) {
				input[j] = frames[ring].Apply(ring, j);
				opts.lock[j] = 1;
			}
		}
		for (int method = 0; method < 4; method++) {
			CAPTURE(pins, method);
			auto output = input;
			if (method == 0) {
				for (int j = 0; j < 74; j++)
					if (!opts.lock[j])
						output[j] = project(rest[j]).contact;
			}
			else if (method == 3) {
				auto path = frames;
				for (int i = 1; i <= (pins == 2 ? 7 : 8); i++)
					path[i] = project(rest[8 * i + 1]);
				for (int j = 0; j < 74; j++)
					if (!opts.lock[j])
						output[j] = path[ringOf(j)].Apply(ringOf(j), j);
			}
			else {
				opts.reliefSmoothing = method == 1 ? 0 : 3;
				output = SurfaceFit::Fit(input, restFaces, body, bodyFaces, opts).positions;
			}
			Measure(output, surface, frames, pins, method);
		}
	}
}

TEST_CASE("Attachment and cage on the original thick strap", "[shrinkwrap][lattice]") {
	using namespace AdaptiveShrinkwrap;
	Surface garment{42, {{-6, -3, 0}, {6, -3, 0}, {6, 3, 0}, {-6, 3, 0}}, {{0, 1, 2}, {0, 2, 3}}};
	Attachments attachments;
	REQUIRE(attachments.BindClosest(garment, rest, 3));
	Grid grid;
	grid.count = {3, 2, 2};
	grid.center = {0, 0, 1};
	grid.dimensions = {8, 2, 2};
	Lattice cage;
	REQUIRE(cage.ResetGrid(grid, rest));
	for (char scenario : std::string("ABCDE")) {
		CAPTURE(scenario);
		auto current = garment;
		cage.ResetEdits();
		std::vector<float> weights(rest.size(), 0);
		for (size_t i = 0; i < rest.size(); ++i)
			if (rest[i].x == -4 || (scenario >= 'C' && rest[i].x == 4))
				weights[i] = 1;
		auto move = [](Vector3 v) { return Vector3(1.1f * v.x + .2f * v.y + 1, 2 - v.z, 3 + v.y); };
		if (scenario == 'B')
			for (auto& v : current.vertices)
				v = move(v);
		if (scenario == 'D') {
			float c = std::cos(.6f), s = std::sin(.6f);
			REQUIRE(cage.Edit({1, 4, 7, 10}, {}, Matrix3(1, 0, 0, 0, c, -s, 0, s, c)));
		}
		else if (scenario == 'E') {
			REQUIRE(cage.Edit({2, 5, 8, 11}, {-4, 0, 0}));
			REQUIRE(cage.Inspect().collapsed == 1);
			REQUIRE(cage.Edit({2, 5, 8, 11}, {-1, 0, 0}));
		}
		else {
			REQUIRE(cage.Edit({1, 4, 7, 10}, {0, 0, .7f}));
			REQUIRE(cage.Edit({2, 5, 8, 11}, {0, 0, .4f}));
		}
		auto diag = cage.Inspect();
		REQUIRE(diag.inverted == size_t(scenario == 'E'));
		Points goals, out, snap;
		REQUIRE(attachments.Follow(current, snap, Mode::Snap));
		auto evaluate = [&] { return cage.Evaluate(out) && attachments.Follow(current, goals) && Blend(out, goals, weights); };
		REQUIRE(evaluate());
		auto first = out;
		for (int i = 0; i < 100; ++i)
			if (!evaluate())
				FAIL("Invalid preview");
		float position = 0, offset = 0, drift = 0, width = 0, thick = 0, repeat = 0;
		for (size_t i = 0; i < rest.size(); ++i) {
			repeat = std::max(repeat, out[i].DistanceTo(first[i]));
			if (!weights[i])
				continue;
			auto expected = scenario == 'B' ? move(rest[i]) : rest[i];
			position = std::max(position, out[i].DistanceTo(expected));
			offset = std::max(offset, std::abs(out[i].DistanceTo(snap[i]) - rest[i].z));
			drift = std::max(drift, out[i].DistanceTo(goals[i]));
		}
		for (size_t i = 0; i < 72; i += 8) {
			width = std::max(width, std::abs(out[i].DistanceTo(out[i + 2]) / 2 - 1));
			thick = std::max(thick, std::abs((out[i].DistanceTo(out[i + 7]) + out[i + 2].DistanceTo(out[i + 3])) / .4f - 1));
		}
		float strain = PathLength(out) / PathLength(rest) - 1;
		if (scenario == 'D')
			REQUIRE(out[32].DistanceTo(rest[32]) > .4f);
		if (scenario == 'A')
			REQUIRE(std::abs(out[64].z - rest[64].z - .4f) < 1e-5f);
		if (scenario == 'C')
			REQUIRE(std::abs(out[33].z - rest[33].z - .7f) < 1e-5f);
		cage.ResetEdits();
		REQUIRE(cage.Evaluate(out));
		float reset = 0;
		for (size_t i = 0; i < out.size(); ++i)
			reset = std::max(reset, out[i].DistanceTo(rest[i]));
		CAPTURE(width, thick, strain);
		REQUIRE(position < 1e-5f);
		REQUIRE(offset < 1e-5f);
		REQUIRE(drift == 0);
		REQUIRE(repeat == 0);
		REQUIRE(reset == 0);
	}
}

namespace {
using namespace AdaptiveShrinkwrap;
std::vector<Section> StrapSections() {
	std::vector<Section> sections;
	for (size_t j = 0; j < 72; j += 8) {
		Section s{{}, j + 1, j, j + 2};
		for (size_t k = 0; k < 8; ++k)
			s.members.push_back(j + k);
		if (j == 0 || j == 64)
			s.members.push_back(j ? 73 : 72);
		sections.push_back(s);
	}
	return sections;
}

TEST_CASE("Transported profiles keep the original strap and expose incompatible goals", "[section]") {
	auto sections = StrapSections();
	SectionPath solver;
	REQUIRE(solver.Prepare(rest, restFaces, sections));
	ProjectionSurface target;
	REQUIRE(target.Reset({3, body, bodyFaces}));
	Surface garment{2, {{-6, -3, 0}, {6, -3, 0}, {6, 3, 0}, {-6, 3, 0}}, {{0, 1, 2}, {0, 2, 3}}};
	Attachments pins;
	REQUIRE(pins.BindClosest(garment, rest, 3));
	Grid grid;
	grid.count = {3, 2, 2};
	grid.center = {0, 0, 1};
	grid.dimensions = {8, 2, 2};
	Lattice cage;
	REQUIRE(cage.ResetGrid(grid, rest));
	for (char scenario : std::string("RABCDES")) {
		CAPTURE(scenario);
		cage.ResetEdits();
		Points guide, out, goals;
		auto current = garment;
		PathOptions o;
		o.clearance = true;
		o.radius = 8;
		o.ray.maxDistance = 3;
		o.offset = gap;
		std::vector<float> weights(rest.size());
		if (scenario == 'A' || scenario == 'S') {
			o.direction = Direction::Model;
			o.alignment = 1;
			if (scenario == 'S')
				o.iterations = 0;
		}
		if (scenario == 'B' || scenario == 'C') {
			float a = scenario == 'C' ? .6f : .3f;
			REQUIRE(
				cage.Edit({1, 4, 7, 10}, {0, scenario == 'B' ? .4f : 0, scenario == 'B' ? .6f : 0}, Matrix3(1, 0, 0, 0, std::cos(a), -std::sin(a), 0, std::sin(a), std::cos(a))));
		}
		if (scenario == 'D') {
			for (auto& v : current.vertices)
				v = {1.1f * v.x + .2f * v.y + 1, 2 - v.z, 3 + v.y};
			o.direction = Direction::Model;
		}
		if (scenario == 'E')
			for (auto& v : current.vertices)
				v.x *= 1.3f;
		REQUIRE(pins.Follow(current, goals));
		REQUIRE(cage.Evaluate(guide));
		if (scenario != 'R')
			for (auto j : sections.front().members)
				weights[j] = 1;
		if (scenario == 'E' || scenario == 'C')
			for (auto j : sections.back().members)
				weights[j] = 1;
		if (scenario == 'A' || scenario == 'S') {
			// Match the projected first end, including its fixed section orientation.
			auto normals = SurfaceFit::VertexNormals(body, bodyFaces, .0001f);
			SurfaceFit::SurfaceQuery query(body, bodyFaces, normals);
			auto h = query.Closest({-4, 0, -.8f}, 1);
			REQUIRE(h.found);
			for (auto j : sections.front().members)
				goals[j] = Frame{h.point + h.normal * gap, h.normal}.Apply(0, j);
		}
		PathReport r;
		auto evaluate = [&] { return solver.Evaluate(guide, goals, weights, &target, {}, o, out, r); };
		REQUIRE(evaluate());
		auto first = out;
		for (int k = 0; k < 20; ++k)
			if (!evaluate())
				FAIL("Repeated solve failed");
		REQUIRE(out == first);
		float shape = 0, width = 0, thickness = 0, ridge = 0, contact = 0, minDot = 1, reset = 0;
		Vector3 prior;
		for (auto& s : sections) {
			auto j = s.left;
			auto axis = out[j + 2] - out[j];
			width = std::max(width, std::abs(axis.length() * .5f - 1));
			axis.Normalize();
			if (j)
				minDot = std::min(minDot, axis.dot(prior));
			prior = axis;
			thickness = std::max(thickness, std::abs((out[j].DistanceTo(out[j + 7]) + out[j + 2].DistanceTo(out[j + 3])) / .4f - 1));
			ridge = std::max(ridge, std::abs((out[j + 5] - (out[j + 4] + out[j + 6]) * .5f).length() / .1f - 1));
			auto p = out[s.contact];
			float x = std::clamp(std::floor(p.x * 2) * .5f, -5.f, 4.5f);
			float slope = -.05f * (2 * x + .5f);
			contact = std::max(contact, std::abs((p.z + .05f * x * x - slope * (p.x - x)) / std::sqrt(1 + slope * slope) - gap));
			for (auto a : s.members) {
				if (weights[a] == 1)
					REQUIRE(out[a] == goals[a]);
				if (scenario == 'R')
					reset = std::max(reset, out[a].DistanceTo(rest[a]));
				for (auto b : s.members)
					shape = std::max(shape, std::abs(out[a].DistanceTo(out[b]) - rest[a].DistanceTo(rest[b])));
			}
		}
		int collapsed = 0, reversed = 0;
		for (auto f : restFaces) {
			auto normal = [&](const Points& p) { return (p[f.p2] - p[f.p1]).cross(p[f.p3] - p[f.p1]); };
			collapsed += normal(out).length() < 1e-7f;
			reversed += normal(out).dot(normal(rest)) < 0;
		}
		CAPTURE(contact, collapsed, reversed, r.strain, r.maxStretch, r.unresolved);
		REQUIRE(reset < 1e-5f);
		if (scenario == 'D') {
			// The pinned garment maps a unit width to (0.2,0,1).
			REQUIRE(std::abs(width - (std::sqrt(1.04f) - 1)) < 1e-5f);
			REQUIRE(std::abs(shape - 2 * width) < 1e-5f);
			REQUIRE(r.shapeConflict > .01f);
			REQUIRE(r.unresolved);
		}
		else {
			REQUIRE(width < .005f);
			REQUIRE(shape < 1e-4f);
		}
		REQUIRE(thickness < .005f);
		REQUIRE(ridge < .005f);

		if (scenario == 'C') {
			REQUIRE(minDot > 0);
			REQUIRE(out[32].DistanceTo(rest[32]) > .3f);
		}
		if (scenario == 'E') {
			REQUIRE(r.unresolved);
			REQUIRE(r.strain > .2f);
		}
	}
}

TEST_CASE("Section projection bounds, transforms and transaction safety", "[section]") {
	SectionPath solver;
	Points p;
	std::vector<Section> sections;
	for (size_t i = 0; i < 4; i++) {
		auto j = p.size();
		sections.push_back({{j, j + 1, j + 2}, j, j + 1, j + 2});
		for (float y : {0.f, -1.f, 1.f})
			p.push_back({float(i), y, 1});
	}
	REQUIRE(solver.Prepare(p, {}, sections));
	auto invalid = sections;
	invalid.back().members.push_back(0);
	REQUIRE_FALSE(solver.Prepare(p, {}, invalid));
	invalid = sections;
	invalid.pop_back();
	REQUIRE_FALSE(solver.Prepare(p, {}, invalid));
	auto bad = p;
	bad[9] = bad[6];
	REQUIRE_FALSE(solver.Prepare(bad, {}, sections));
	ProjectionSurface plane;
	Surface ref{1, {{-8, -8, 0}, {12, -8, 0}, {0, 12, 0}}, {{0, 1, 2}}};
	REQUIRE(plane.Reset(ref));
	Points out, guide = p, normals(4, {0, 0, -1}), goals = p;
	PathOptions o;
	PathReport r;
	std::vector<float> weights(p.size());
	auto run = [&] { return solver.Evaluate(guide, goals, weights, &plane, normals, o, out, r); };
	Matrix3 turn(0, -1, 0, 1, 0, 0, 0, 0, 1);
	for (auto& v : guide)
		v = turn * v + Vector3(1, 2, 3);
	REQUIRE(run());
	REQUIRE(out == guide);
	guide = p;
	o.ray.maxDistance = 1;
	o.offset = .1f;
	for (auto mode : {Direction::Model, Direction::Lattice, Direction::SourceNormal, Direction::ReferenceNormal, Direction::Nearest}) {
		o.direction = mode;
		o.ray.direction = AABBTree::RayDirection::Both;
		REQUIRE(run());
		for (auto v : out)
			REQUIRE(std::abs(v.z - .1f) < 1e-5f);
	}
	auto saved = out;
	o.direction = Direction::Model;
	o.ray.direction = AABBTree::RayDirection::Negative;
	REQUIRE(run().error == Error::Miss);
	REQUIRE(out == saved);
	o.axis = {0, 0, 1};
	REQUIRE(run());
	o.ray.minDistance = 1.1;
	o.ray.maxDistance = 2;
	REQUIRE(run().error == Error::Miss);
	o = {};
	guide[9] = {1, 1e-6f, 1};
	REQUIRE(run().error == Error::Path);
	guide = p;
	goals[4].z = -1;
	weights[4] = 1;
	goals[7].z = 2;
	weights[7] = .5f;
	o.clearance = true;
	o.radius = 3;
	REQUIRE(run());
	REQUIRE(out[4] == goals[4]);
	REQUIRE(out[7].z == 1.5f);
	REQUIRE(r.penetrations > 0);
	REQUIRE(r.unresolved);
	ref.faces[0].p1 = 99;
	REQUIRE_FALSE(plane.Reset(ref));
	REQUIRE(run());
}
} // namespace

TEST_CASE("Section path numerical preview and full clearance", "[.sectionperf]") {
	using namespace AdaptiveShrinkwrap;
	using Clock = std::chrono::steady_clock;
	for (int m : {100, 224}) {
		Surface mesh;
		for (int i = 0; i <= m; ++i)
			for (int j = 0; j <= m; ++j) {
				float x = float(j) / m;
				mesh.vertices.emplace_back(x, float(i) / m, .01f * x * x);
			}
		for (int i = 0; i < m; ++i)
			for (int j = 0; j < m; ++j) {
				int a = i * (m + 1) + j;
				mesh.faces.emplace_back(a, a + 1, a + m + 2);
				mesh.faces.emplace_back(a, a + m + 2, a + m + 1);
			}
		ProjectionSurface bodyQuery;
		for (int n : {1000, 10000, 50000, 100000}) {
			auto time = [&](const char* label, auto fn) {
				double values[7];
				for (int iteration = -1; iteration < 7; ++iteration) {
					auto start = Clock::now();
					if (!fn())
						FAIL("Numerical evaluation failed");
					if (iteration >= 0)
						values[iteration] = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
				}
				std::sort(values, values + 7);
				std::cout << "pathbench " << m << " " << n << " " << label << " " << values[3] << " " << values[6] << '\n';
			};
			if (n == 1000)
				time("surface", [&] { return bodyQuery.Reset(mesh); });
			Points p, guide, out, goals;
			Faces faces;
			std::vector<float> weights(n);
			std::vector<Section> sections;
			for (int j = 0; j < n; j += 50) {
				float x = .1f + .8f * j / n;
				Section s{{}, size_t(j), size_t(j + 37), size_t(j + 13)};
				for (int k = 0; k < 50; ++k) {
					float angle = 6.2831853f * k / 50;
					float y = .5f + .04f * std::sin(angle) + .01f * std::sin(12 * x);
					float z = .025f + .003f * (1 - std::cos(angle)) + (k == 25 ? .001f : 0);
					p.emplace_back(x, y, z);
					s.members.push_back(j + k);
					if (j && n <= 65535) {
						int a = j + k, b = j + (k + 1) % 50;
						faces.emplace_back(a - 50, a, b);
						faces.emplace_back(a - 50, b, b - 50);
					}
				}
				sections.push_back(std::move(s));
			}
			SectionPath solver;
			time("prepare", [&] { return solver.Prepare(p, faces, sections); });
			Grid grid;
			grid.count = {5, 5, 5};
			Lattice l;
			REQUIRE(l.ResetGrid(grid, p));
			REQUIRE(l.Edit({62}, {0, .01f, 0}));
			time("cage", [&] { return l.Evaluate(guide); });
			Attachments pins;
			Surface garment{2, {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}}, {{0, 1, 2}, {0, 2, 3}}};
			REQUIRE(pins.BindClosest(garment, Points(p.begin(), p.begin() + 50), 1));
			Points bound;
			goals.resize(n);
			std::fill_n(weights.begin(), 50, 1.f);
			auto attach = [&] {
				if (!pins.Follow(garment, bound))
					return false;
				std::copy(bound.begin(), bound.end(), goals.begin());
				return true;
			};
			time("attach", attach);
			PathOptions o;
			PathReport report;
			o.iterations = 0;
			o.radius = .05f;
			o.offset = .002f;
			auto solve = [&] { return solver.Evaluate(guide, goals, weights, &bodyQuery, {}, o, out, report); };
			time("rebuild", solve);
			o.direction = Direction::Model;
			time("project", solve);
			o.iterations = 16;
			auto update = [&] { return l.Evaluate(guide) && attach() && solve(); };
			time("preview", update);
			o.clearance = true;
			time("complete", update);
			std::cout << "residual " << m << " " << n << " " << report.maxStretch << " " << report.penetrations << " " << report.ambiguous << " " << report.iterations << " "
					  << report.goalError << " " << report.strain << " " << report.minGap << '\n';
		}
	}
}

TEST_CASE("Parallel transport at inflections and independent normal alignment", "[section]") {
	using namespace AdaptiveShrinkwrap;
	for (float scale : {.01f, 1.f, 100.f}) {
		Points p;
		std::vector<Section> sections;
		for (auto v : Points{{0, 0, 0}, {1, 0, 0}, {2, .1f, .1f}, {4, -.1f, -.1f}, {5, 0, 0}}) {
			size_t j = p.size();
			sections.push_back({{j, j + 1, j + 2, j + 3}, j, j + 1, j + 2});
			for (auto offset : Points{{}, {0, -1, 0}, {0, 1, 0}, {.1f, .3f, .7f}})
				p.push_back((v + offset) * scale);
		}
		SectionPath solver;
		PathOptions o;
		o.twist = 0;
		PathReport r;
		Points out;
		REQUIRE(solver.Prepare(p, {}, sections));
		REQUIRE(solver.Evaluate(p, {}, {}, nullptr, {}, o, out, r));
		for (auto s : sections) {
			REQUIRE(std::abs(out[s.left].DistanceTo(out[s.right]) / scale - 2) < 1e-5f);
			REQUIRE(std::abs(out[s.contact + 3].DistanceTo(out[s.left]) / scale - p[s.contact + 3].DistanceTo(p[s.left]) / scale) < 1e-5f);
			if (s.contact)
				REQUIRE((out[s.right] - out[s.left]).dot(out[s.right - 4] - out[s.left - 4]) > 0);
		}
	}
	Points p{{0, 0, 1}, {0, -1, 1}, {0, 1, 1}, {1, 0, 1}, {1, -1, 1}, {1, 1, 1}};
	SectionPath solver;
	REQUIRE(solver.Prepare(p, {{0, 1, 4}}, {{{0, 1, 2}, 0, 1, 2}, {{3, 4, 5}, 3, 4, 5}}));
	ProjectionSurface bodyQuery;
	REQUIRE(bodyQuery.Reset({1, {{-4, -4, -2}, {6, -4, -2}, {0, 6, 3}}, {{0, 1, 2}}}));
	PathOptions o;
	o.direction = Direction::Lattice;
	o.cageRotation = Matrix3(0, 0, 1, 0, 1, 0, -1, 0, 0);
	o.axis = {1, 0, 0};
	o.clearance = true;
	o.radius = 4;
	PathReport r;
	Points out;
	for (float align : {0.f, .5f, 1.f}) {
		o.alignment = align;
		REQUIRE(solver.Evaluate(p, {}, {}, &bodyQuery, {}, o, out, r));
		REQUIRE(std::abs(out[0].z) < 1e-5f);
		REQUIRE(std::abs(out[2].z - std::sin(align * std::atan(.5f))) < 1e-5f);
		REQUIRE(std::abs(out[5].z - out[2].z) < 1e-5f);
		REQUIRE(r.clear + r.contacts + r.penetrations + r.ambiguous == 7);
	}
}

TEST_CASE("Reconstruction rejects stale membership, collapsed guides and ambiguous turns", "[section]") {
	using namespace AdaptiveShrinkwrap;
	SectionPath solver;
	auto sections = StrapSections();
	REQUIRE(solver.Prepare(rest, restFaces, sections));
	sections[0].right = 999;
	REQUIRE_FALSE(solver.Prepare(rest, restFaces, sections));
	sections[0].members.clear();
	REQUIRE_FALSE(solver.Prepare(rest, restFaces, sections));
	Points out, guide = rest;
	PathReport r;
	PathOptions o;
	auto solve = [&] { return solver.Evaluate(guide, {}, {}, nullptr, {}, o, out, r); };
	REQUIRE(solve());
	auto saved = out;
	guide[66] = guide[64];
	REQUIRE_FALSE(solve());
	REQUIRE(out == saved);
	guide = rest;
	guide[65].z = std::numeric_limits<float>::infinity();
	REQUIRE_FALSE(solve());
	guide = rest;
	std::swap(guide[66], guide[64]);
	o.twist = .5f;
	REQUIRE_FALSE(solve());
	REQUIRE(out == saved);
	o.twist = 1;
	guide = rest;
	REQUIRE(solve());
	REQUIRE(out == saved);
}

TEST_CASE("Interior clearance sample detects a ridge under a pinned triangle", "[section]") {
	using namespace AdaptiveShrinkwrap;
	Points p{{-1, 0, .25f}, {-1, -1, .25f}, {-1, 1, .25f}, {2, 0, .25f}, {2, -1, .25f}, {2, 1, .25f}};
	SectionPath solver;
	REQUIRE(solver.Prepare(p, {{1, 2, 3}}, {{{0, 1, 2}, 0, 1, 2}, {{3, 4, 5}, 3, 4, 5}}));
	ProjectionSurface surface;
	REQUIRE(surface.Reset({5, {{-3, -3, 0}, {3, -3, 0}, {3, 3, 0}, {-3, 3, 0}, {0, 0, .3f}}, {{0, 1, 4}, {1, 2, 4}, {2, 3, 4}, {3, 0, 4}}}));
	PathOptions o;
	o.clearance = true;
	PathReport report;
	Points out;
	REQUIRE(solver.Evaluate(p, p, std::vector<float>(6, 1), &surface, {}, o, out, report));
	REQUIRE(out == p);
	REQUIRE(report.penetrations == 1);
	REQUIRE(report.clear == 6);
	REQUIRE(report.unresolved);
}

TEST_CASE("Free section members expose pin movement during relaxation", "[section]") {
	using namespace AdaptiveShrinkwrap;
	Points p;
	std::vector<Section> sections;
	for (size_t j = 0; j < 21; j += 3) {
		sections.push_back({{j, j + 1, j + 2}, j, j + 1, j + 2});
		for (float y : {0.f, -1.f, 1.f})
			p.emplace_back(float(j / 3), y, 0);
	}
	SectionPath solver;
	REQUIRE(solver.Prepare(p, {}, sections));
	PathOptions o;
	o.iterations = 1024;
	Points out, goals = p;
	PathReport r;
	for (unsigned mask : {1u, 8u, 65u, 99u, 127u, 0u}) {
		CAPTURE(mask);
		std::vector<float> weights(p.size());
		for (size_t i = 0; i < 7; ++i) {
			if (mask & (1u << i))
				weights[3 * i] = 1;
			goals[3 * i].z = (i % 2 ? -.5f : .5f) * 20;
		}
		if (mask == 0) {
			weights.assign(p.size(), 1);
			goals = p;
			goals.back().x += 2;
		}
		else if (mask == 1)
			weights[3] = .5f;
		REQUIRE(solver.Evaluate(p, goals, weights, nullptr, {}, o, out, r));
		float peak = 0, length = 0;
		for (size_t j = 0; j < p.size(); j += 3) {
			if (weights[j] == 1) {
				REQUIRE(out[j] == goals[j]);
				if (mask)
					REQUIRE(((out[j + 1] + out[j + 2]) * .5f).DistanceTo(goals[j]) < 1e-5f);
			}
			if (j) {
				float d = out[j].DistanceTo(out[j - 3]);
				length += d;
				peak = std::max(peak, std::abs(d - 1));
			}
		}
		REQUIRE(r.maxStretch == peak);
		REQUIRE(std::abs(r.strain - (length / 6 - 1)) < 1e-5f);
		if (mask == 99) {
			REQUIRE(r.iterations == 1024);
			REQUIRE(r.unresolved);
		}
		if (!mask) {
			REQUIRE(out == goals);
			REQUIRE(r.iterations == 0);
			REQUIRE(r.unresolved);
		}
	}
}

TEST_CASE("Surface replacement, movement and projection failure preserve valid results", "[section]") {
	using namespace AdaptiveShrinkwrap;
	ProjectionSurface surface;
	Surface ref{4, {{-3, -3, 0}, {5, -3, 0}, {-3, 5, 0}}, {{0, 1, 2}}};
	Points p{{0, 0, 2}, {0, -1, 2}, {0, 1, 2}, {1, 0, 2}, {1, -1, 2}, {1, 1, 2}}, out, normals(2, {0, 0, -1});
	SectionPath solver;
	REQUIRE(solver.Prepare(p, {}, {{{0, 1, 2}, 0, 1, 2}, {{3, 4, 5}, 3, 4, 5}}));
	PathReport r;
	PathOptions o;
	o.direction = Direction::Model;
	auto run = [&] { return solver.Evaluate(p, {}, {}, &surface, normals, o, out, r); };
	REQUIRE(surface.Reset(ref));
	REQUIRE(run());
	REQUIRE(out[0].z == 0);
	REQUIRE_FALSE(r.clearanceChecked);
	ref.vertices.push_back({5, 5, 0});
	ref.faces.push_back({1, 3, 2});
	for (auto& v : ref.vertices)
		v.z = 1;
	REQUIRE(surface.Reset(ref));
	ProjectionSurface moved(std::move(surface));
	REQUIRE(run().error == Error::MissingSurface);
	REQUIRE(surface.Reset(ref));
	surface = std::move(moved);
	ref.faces.back().p1 = 99;
	REQUIRE_FALSE(surface.Reset(ref));
	o.clearance = true;
	REQUIRE(run());
	REQUIRE(out[0].z == 1);
	REQUIRE(r.clearanceChecked);
	auto saved = out;
	auto contacts = r.contacts;
	o.direction = static_cast<Direction>(99);
	REQUIRE_FALSE(run());
	o.direction = Direction::SourceNormal;
	normals.back() = {};
	REQUIRE_FALSE(run());
	normals.back().x = std::numeric_limits<float>::infinity();
	REQUIRE_FALSE(run());
	o.direction = Direction::Nearest;
	o.ray.side = AABBTree::RaySide::Back;
	REQUIRE(run().error == Error::Miss);
	o.ray.side = AABBTree::RaySide::Front;
	o.ray.maxDistance = .99;
	REQUIRE(run().error == Error::Miss);
	REQUIRE(out == saved);
	REQUIRE(r.contacts == contacts);
	o.ray.maxDistance = 1.01;
	REQUIRE(run());
}

TEST_CASE("Transport without twist ignores subsequent collapsed landmarks and reports a folded strip", "[section]") {
	using namespace AdaptiveShrinkwrap;
	Points p{{0, 0, 0}, {0, -1, 0}, {0, 1, 0}, {1, 0, 1}, {1, 0, 0}, {1, -1, 0}, {1, 1, 0}}, guide = p, out;
	SectionPath solver;
	REQUIRE(solver.Prepare(p, {{0, 3, 5}}, {{{0, 1, 2, 3}, 0, 1, 2}, {{4, 5, 6}, 4, 5, 6}}));
	PathReport r;
	PathOptions o;
	auto run = [&] { return solver.Evaluate(guide, {}, {}, nullptr, {}, o, out, r); };
	guide[6] = guide[5];
	o.twist = 0;
	REQUIRE(run());
	REQUIRE(out == p);
	o.twist = .5f;
	REQUIRE_FALSE(run());
	guide = p;
	guide[1] = {0, 0, -1};
	guide[2] = {0, 0, 1};
	o.twist = 1;
	REQUIRE(run());
	REQUIRE(out[3] == out[5]);
	REQUIRE(r.distortedFaces == 1);
	REQUIRE(r.unresolved);
	REQUIRE(r.maxStretch == 0);
}

TEST_CASE("Distance tolerance scales independently from strain", "[section]") {
	using namespace AdaptiveShrinkwrap;
	for (float scale : {.01f, 1.f, 100.f}) {
		Points p{{0, 0, 0}, {0, -1, 0}, {0, 1, 0}, {1, 0, 0}, {1, -1, 0}, {1, 1, 0}};
		for (auto& v : p)
			v *= scale;
		SectionPath solver;
		REQUIRE(solver.Prepare(p, {}, {{{0, 1, 2}, 0, 1, 2}, {{3, 4, 5}, 3, 4, 5}}));
		auto guide = p;
		for (size_t j = 3; j < 6; ++j)
			guide[j].x += scale * .01f;
		PathOptions o;
		o.distanceTolerance = scale * .001f;
		PathReport r;
		Points out;
		REQUIRE(solver.Evaluate(guide, {}, {}, nullptr, {}, o, out, r));
		REQUIRE(r.maxStretch < 1e-5f);
		REQUIRE(std::abs(r.goalError / scale - .005f) < 1e-5f);
		REQUIRE(r.unresolved);
	}
}

TEST_CASE("Irregular sections preserve residuals and expose transition strain", "[section]") {
	using namespace AdaptiveShrinkwrap;
	Points restPath;
	Faces faces;
	std::vector<Section> sections;
	for (float x : {0.f, .7f, 2.f, 2.9f, 4.5f}) {
		size_t j = restPath.size();
		if (j) {
			size_t a = sections.back().contact;
			for (int k = 1; k < 4; ++k) {
				faces.emplace_back(a + k, j + k, j + k + 1);
				faces.emplace_back(a + k, j + k + 1, a + k + 1);
			}
		}
		Section s{{j, j + 1, j + 2, j + 3, j + 4}, j, j + 1, j + 4};
		for (auto offset : Points{{}, {0, -.6f, 0}, {.18f, -.23f, .13f}, {-.16f, .1f, .4f}, {0, .45f, 0}})
			restPath.push_back(Vector3(x, 0, 0) + offset);
		if (sections.size() % 2) {
			s.members.push_back(j + 5);
			restPath.emplace_back(x + .21f, .28f, .19f);
		}
		sections.push_back(s);
	}
	SectionPath solver;
	REQUIRE(solver.Prepare(restPath, faces, sections));
	for (int mode = 0; mode < 5; ++mode) {
		auto guide = restPath;
		Matrix3 turn(0, 0, 1, 1, 0, 0, 0, 1, 0);
		for (auto& p : guide) {
			if (mode == 2 || mode == 3)
				p = turn * p;
			if (mode == 1 || mode == 3)
				p += Vector3(2, 3, -1);
		}
		Points goals = guide, out;
		std::vector<float> weights(guide.size());
		if (mode == 4)
			for (auto& s : sections) {
				auto j = s.contact;
				float x = guide[j].x;
				for (auto k : s.members) {
					auto d = guide[k] - guide[j];
					guide[k] = {x, .45f * std::sin(1.2f * x) + d.y * std::cos(.55f * x), .4f * std::cos(x) + d.y * std::sin(.55f * x)};
				}
				if (j == 0 || j == sections.back().contact) {
					weights[j] = 1;
					goals[j] = guide[j] + Vector3(0, j ? .2f : -.15f, 0);
				}
			}
		PathReport report;
		REQUIRE(solver.Evaluate(guide, goals, weights, nullptr, {}, {}, out, report));
		float profile = 0, residual = 0, edge = 0, area = 0, error = 0;
		int flips = 0, collapsed = 0;
		for (size_t i = 0; i < sections.size(); ++i) {
			auto& s = sections[i];
			auto j = s.contact;
			if (weights[j])
				REQUIRE(out[j] == goals[j]);
			auto axis = [&](size_t k) { return out[sections[k].contact]; };
			auto a = i ? axis(i) - axis(i - 1) : axis(1) - axis(0);
			auto b = i + 1 < sections.size() ? axis(i + 1) - axis(i) : a;
			auto t = a / a.length() + b / b.length();
			t = t / t.length();
			for (auto u : s.members) {
				error = std::max(error, out[u].DistanceTo(guide[u]));
				residual = std::max(residual, std::abs((out[u] - out[j]).dot(t) - (restPath[u].x - restPath[j].x)));
				for (auto v : s.members)
					profile = std::max(profile, std::abs(out[u].DistanceTo(out[v]) - restPath[u].DistanceTo(restPath[v])));
			}
		}
		for (auto f : faces) {
			auto normal = [&](const Points& p) { return (p[f.p2] - p[f.p1]).cross(p[f.p3] - p[f.p1]); };
			auto n = normal(restPath), m = normal(out);
			if (mode == 2 || mode == 3)
				n = turn * n;
			area = std::max(area, std::abs(m.length() / n.length() - 1));
			flips += n.dot(m) < 0;
			collapsed += m.length() < 1e-6f;
			for (int k = 0; k < 3; k++) {
				auto u = f[k], v = f[(k + 1) % 3];
				edge = std::max(edge, std::abs(out[u].DistanceTo(out[v]) / restPath[u].DistanceTo(restPath[v]) - 1));
			}
		}
		CAPTURE(mode, report.orientationConflicts);
		REQUIRE(profile < 2e-6f);
		REQUIRE(residual < 2e-6f);
		REQUIRE(collapsed == 0);
		if (mode < 4) {
			REQUIRE(error < 2e-6f);
			REQUIRE(edge < 2e-6f);
			REQUIRE(area < 2e-6f);
			REQUIRE(flips == 0);
		}
	}
}
