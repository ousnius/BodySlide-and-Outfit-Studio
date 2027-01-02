/*
BodySlide and Outfit Studio
See the included LICENSE file
*/
#include "components/ShrinkwrapSession.h"
#include "components/Mesh.h"
#include "components/TweakBrush.h"
#include "components/UndoHistory.h"
#include "components/UndoState.h"
#include "outfitstudio/ShrinkwrapInteraction.h"
#include <catch2/catch_test_macros.hpp>

namespace {
using namespace AdaptiveShrinkwrap;
const Points band{{-1, -.5f, 0}, {-1, .5f, 0}, {0, -.5f, 0}, {0, .5f, 0}, {1, -.5f, 0}, {1, .5f, 0}};
const Faces faces{{0, 2, 1}, {2, 3, 1}, {2, 4, 3}, {4, 5, 3}};
const Surface plane{2, {{-4, -4, -1}, {4, -4, -1}, {4, 4, -1}, {-4, 4, -1}}, {{0, 1, 2}, {0, 2, 3}}};

TEST_CASE("Shrinkwrap configuration selects the evaluator without losing comparison inputs", "[shrinkwrap]") {
	Session s;
	REQUIRE(s.Place({}, band));
	REQUIRE(s.Slice(faces, 0, 2, -1, 3));
	REQUIRE(s.cage.Edit({0, 2, 4, 6}, {0, 0, .125f}));
	auto controls = s.cage.Controls();
	auto ref = plane;
	for (auto& p : ref.vertices)
		p.z += .25f;
	ProjectionSurface body;
	auto lower = plane;
	lower.key = 3;
	REQUIRE(body.Reset(lower));
	PathOptions options;
	auto evaluate = [&](Preview mode) {
		REQUIRE(s.Evaluate(mode, 1, ref, &body, options));
		return s.Result();
	};
	auto mode = Preview::Cage;
	auto lattice = evaluate(mode);
	Region pin;
	pin.indices = s.sections.front().members;
	REQUIRE(s.Bind(pin, plane, 3));
	s.regions.push_back(std::move(pin));
	mode = PreviewMode(ToolMode::Lattice, true);
	REQUIRE(mode == Preview::Attached);
	auto attached = evaluate(mode);
	CHECK(attached[0].z == .25f);
	CHECK(attached != lattice);
	options.direction = Direction::Model;
	mode = PreviewMode(ToolMode::Sections, true);
	REQUIRE(mode == Preview::Sections);
	CHECK(evaluate(mode)[4].z < 0);
	mode = Preview::Cage;
	CHECK(evaluate(mode) == lattice);
	mode = Preview::Attached;
	CHECK(evaluate(mode) == attached);
	mode = PreviewMode(ToolMode::Sections, false);
	REQUIRE(mode == Preview::Sections);
	CHECK(evaluate(mode)[4].z < 0);
	options.direction = Direction::None;
	mode = PreviewMode(ToolMode::Attachments, false);
	CHECK(mode == Preview::Attached);
	CHECK(evaluate(mode) == attached);
	s.regions.clear();
	mode = PreviewMode(ToolMode::Lattice, false);
	CHECK(mode == Preview::Cage);
	CHECK(evaluate(mode) == lattice);
	CHECK(s.cage.Controls() == controls);
	CHECK(PreviewMode(ToolMode::Projection, true) == Preview::Cage);
	REQUIRE(s.Evaluate(Preview::Attached, 0, ref, nullptr, {}));
	CHECK(s.Result() == band);
}

TEST_CASE("Shrinkwrap previews isolate sections, pins and projection", "[shrinkwrap]") {
	Session s;
	REQUIRE(s.Place({}, band));
	REQUIRE(s.Slice(faces, 0, 2, -1, 3));
	REQUIRE_FALSE(s.Slice(faces, 0, 0, 1, 3));
	REQUIRE_FALSE(s.Slice(faces, 0, 2, 1, 5));
	REQUIRE(s.sections.size() == 3);
	Region pin;
	pin.indices = s.sections.front().members;
	REQUIRE(s.Bind(pin, plane, 3));
	s.regions.push_back(std::move(pin));
	Surface ref = plane;
	for (auto& p : ref.vertices)
		p.z += .25f;
	REQUIRE(s.Evaluate(Preview::Attached, 1, ref, nullptr, {}));
	CHECK(s.Result()[0].z == .25f);
	CHECK(s.Result()[2] == band[2]);
	auto result = s.Result();
	++ref.key;
	REQUIRE_FALSE(s.Evaluate(Preview::Attached, 1, ref, nullptr, {}));
	CHECK(s.Result() == result);
	--ref.key;
	ref.faces.pop_back();
	REQUIRE_FALSE(s.Evaluate(Preview::Attached, 1, ref, nullptr, {}));
	CHECK(s.Result() == result);
	REQUIRE(s.Evaluate(Preview::Cage, 1, ref, nullptr, {}));
	CHECK(s.Result() == band);
	ProjectionSurface body;
	auto lower = plane;
	lower.key = 3;
	REQUIRE(body.Reset(lower));
	PathOptions o;
	o.direction = Direction::Model;
	REQUIRE(s.Evaluate(Preview::Sections, 1, plane, &body, o));
	CHECK(s.Result()[0] == band[0]);
	CHECK(s.Result()[1] == band[1]);
	CHECK(s.Result()[4].z < 0);
	result = s.Result();
	o.axis.z = 1;
	REQUIRE_FALSE(s.Evaluate(Preview::Sections, 1, plane, &body, o));
	CHECK(s.Result() == result);
	REQUIRE(s.Place({}, s.cage.Rest()));
	CHECK(s.sections.empty());
	CHECK(s.regions.size() == 1);
	CHECK(s.Result() == band);
}

TEST_CASE("Shrinkwrap commit uses sparse absolute mesh states across transformed shapes", "[shrinkwrap]") {
	Mesh mesh;
	mesh.shapeName = "band";
	mesh.nVerts = 7;
	mesh.nTris = int(faces.size());
	mesh.verts = std::make_unique<Vector3[]>(7);
	mesh.tris = std::make_unique<nifly::Triangle[]>(faces.size());
	std::copy(faces.begin(), faces.end(), mesh.tris.get());
	mesh.SetXformMeshToModel({{2, 3, 4}, Matrix3(0, -1, 0, 1, 0, 0, 0, 0, 1), 2});
	for (int i = 0; i < 6; ++i)
		mesh.verts[i] = mesh.TransformPosModelToMesh(band[i]);
	mesh.verts[6] = mesh.verts[0];
	auto original = ReadMesh(mesh, 1);
	UndoHistory history;
	Session s;
	REQUIRE(s.Place({}, original.vertices));
	REQUIRE(s.cage.Edit({0, 2, 4, 6}, {0, 0, .25f}));
	REQUIRE(s.Evaluate(Preview::Cage, 1, {}, nullptr, {}));
	auto result = s.Result();
	for (int i = 0; i < 10; ++i) {
		REQUIRE(s.Evaluate(Preview::Cage, 1, {}, nullptr, {}));
		CHECK(s.Result() == result);
	}
	CHECK(ReadMesh(mesh, 1).vertices == original.vertices);
	CHECK_FALSE(history.CanUndo());
	s.cage.ResetEdits();
	REQUIRE(s.Evaluate(Preview::Cage, 1, {}, nullptr, {}));
	UndoStateShape empty;
	REQUIRE(s.Changes(mesh, faces, empty));
	CHECK(empty.pointStartState.empty());
	REQUIRE(s.cage.Edit({0, 2, 4, 6}, {0, 0, .25f}));
	REQUIRE(s.Evaluate(Preview::Cage, 1, {}, nullptr, {}));
	REQUIRE_FALSE(s.Changes(mesh, {}, empty));
	auto state = std::make_unique<UndoStateProject>();
	REQUIRE(s.Changes(mesh, faces, state->usss.emplace_back()));
	history.PushState(std::move(state));
	auto& change = history.GetCurState()->usss.front();
	REQUIRE(change.pointStartState.size() == 5);
	CHECK(change.pointStartState.count(4) == 0);
	CHECK(change.pointStartState.count(6) == 1);
	CHECK(change.shapeName == mesh.shapeName);
	for (int i = 0; i < 12; ++i) {
		for (auto& p : change.pointEndState)
			mesh.verts[p.first] = p.second;
		CHECK(ReadMesh(mesh, 1).vertices == result);
		CHECK_FALSE(s.Changes(mesh, faces, empty));
		REQUIRE(history.BackStepHistory());
		for (auto& p : change.pointStartState)
			mesh.verts[p.first] = p.second;
		CHECK(ReadMesh(mesh, 1).vertices == original.vertices);
		REQUIRE(history.ForwardStepHistory());
	}
}

TEST_CASE("Transform brush acts on local lattice controls without touching the target", "[shrinkwrap]") {
	Session s;
	Grid g;
	g.rotation = {0, -1, 0, 1, 0, 0, 0, 0, 1};
	g.center = {1, 2, 3};
	REQUIRE(s.Place(g, band));
	Mesh controls;
	controls.SetXformMeshToModel({g.center, g.rotation, 1});
	controls.nVerts = 2;
	controls.verts = std::make_unique<Vector3[]>(2);
	controls.verts[0] = s.cage.Controls()[0];
	controls.verts[1] = s.cage.Controls()[1];
	TB_XForm brush;
	brush.ConfigureManualPivot();
	brush.setStrength(1);
	auto basis = g.rotation.Transpose();
	brush.SetFrame({basis[0], basis[1], basis[2]}, true);
	TweakPickInfo p{};
	p.center = g.center;
	p.view = {1, 0, 0};
	p.origin = p.center + Vector3(0, 1, 0);
	UndoStateProject stroke;
	stroke.usss.emplace_back();
	brush.strokeInit({&controls}, p, stroke);
	p.origin.y += 2;
	brush.brushAction(&controls, p, nullptr, 0, stroke.usss.front());
	CHECK(controls.verts[0] == s.cage.Controls()[0] + Vector3(2, 0, 0));
	CHECK(controls.verts[1] == s.cage.Controls()[1] + Vector3(2, 0, 0));
	CHECK(s.Result() == band);
	brush.strokeEnd(&controls, stroke.usss.front());
}
TEST_CASE("Projection ignores collapsed reference triangles without editing project topology", "[shrinkwrap]") {
	Mesh m;
	m.nVerts = 4;
	m.nTris = 3;
	m.verts = std::make_unique<Vector3[]>(4);
	m.tris = std::make_unique<nifly::Triangle[]>(3);
	std::copy(plane.vertices.begin(), plane.vertices.end(), m.verts.get());
	m.tris[0] = plane.faces[0];
	m.tris[1] = {0, 1, 1};
	m.tris[2] = plane.faces[1];
	m.SetXformMeshToModel({{1, 2, 3}, Matrix3(0, -1, 0, 1, 0, 0, 0, 0, 1), .5f});
	ProjectionSurface body;
	CHECK_FALSE(body.Reset(ReadMesh(m, 5)));
	auto reference = ReadReference(m, 5);
	CHECK(reference.faces == plane.faces);
	CHECK(reference.vertices[0] == Vector3(3, 0, 2.5f));
	CHECK(body.Reset(reference));
	CHECK(ReadMesh(m, 5).faces.size() == 3);
	m.tris[1] = {0, 1, 4};
	CHECK_FALSE(body.Reset(ReadReference(m, 5)));
}

TEST_CASE("Shrinkwrap point selection and projection modes", "[shrinkwrap]") {
	std::vector<size_t> selected;
	SelectControl(selected, 3, false, false);
	SelectControl(selected, 4, true, false);
	SelectControl(selected, 4, true, false);
	REQUIRE(selected == std::vector<size_t>{3});
	SelectControl(selected, 4, true, false);
	REQUIRE(selected == std::vector<size_t>{3, 4});
	SelectControl(selected, 3, false, true);
	REQUIRE(selected == std::vector<size_t>{4});
	SelectControl(selected, 7, false, true);
	SelectControl(selected, -1, false, true);
	REQUIRE(selected == std::vector<size_t>{4});
	SelectControl(selected, 1, false, false);
	REQUIRE(selected == std::vector<size_t>{1});
	SelectControl(selected, -1, false, false);
	CHECK(selected.empty());
	CHECK(UsesVector(Direction::Model));
	CHECK(UsesVector(Direction::Lattice));
	for (auto d : {Direction::None, Direction::SourceNormal, Direction::ReferenceNormal, Direction::Nearest})
		CHECK_FALSE(UsesVector(d));
}

TEST_CASE("Shrinkwrap frames the current points and zooms without crossing the orbit center", "[shrinkwrap]") {
	GLSurface view;
	view.mFov = 65;
	for (float scale : {.0005f, 1.f, 50.f})
		for (int width : {320, 1600}) {
			Points points = band;
			for (auto& p : points)
				p = Vector3(3, 1, 2) + p * scale;
			points.back().x += scale;
			view.camRot = {20, 64, 0};
			view.camRotOffset = {5, 7, 8};
			view.camOffset = {0, 2, 1};
			view.camPos = {10, 10, 10};
			FrameTarget(view, points, width, 720);
			auto fit = view.GetCamera();
			REQUIRE(fit.camPos.z < 0);
			CHECK(fit.camRotOffset == Vector3());
			glm::mat4 projection, model;
			view.ComputeCameraMatrices(float(width) / 720, projection, model);
			for (auto& p : points) {
				auto v = projection * model * glm::vec4(p.x, p.y, p.z, 1);
				CHECK(v.w > 0);
				CHECK(std::abs(v.x) < v.w);
				CHECK(std::abs(v.y) < v.w);
				CHECK(std::abs(v.z) < v.w);
			}
			FrameTarget(view, points, width, 720);
			CHECK(view.camPos == fit.camPos);
			ZoomTarget(view, 120, false);
			float step = view.camPos.z - fit.camPos.z;
			CHECK(step > 0);
			view.SetCamera(fit);
			ZoomTarget(view, 120, true);
			float fine = view.camPos.z - fit.camPos.z;
			CHECK(fine > 0);
			CHECK(fine < .11f * step);
			for (int i = 0; i < 150; ++i)
				ZoomTarget(view, 120, false);
			CHECK(view.camPos.z < -view.zNear);
			view.PanCamera(80, 35);
			FrameTarget(view, points, width, 720);
			CHECK(view.camPos == fit.camPos);
			CHECK(view.camOffset == fit.camOffset);
		}
}

TEST_CASE("Live section changes on curved narrow irregular bands in rotated cages", "[shrinkwrap]") {
	for (float width : {.005f, .1f})
		for (auto turn : {Matrix3{}, nifly::RotVecToMat({.8f, .1f, .4f})}) {
			Grid grid;
			grid.rotation = turn;
			grid.center = {1, 2, 3};
			Points rest;
			Faces triangles;
			for (int i = 0; i < 12; ++i) {
				float x = (i - 5.5f) * .1f + .005f * (i % 3);
				for (float y : {-width, 0.f, width})
					for (float z : {-.001f, .001f})
						rest.push_back(grid.center + turn * Vector3(x, y + x * x * .2f, z));
				if (i)
					for (int j : {0, 1, 2, 3}) {
						int a = 6 * i + j;
						triangles.emplace_back(a - 6, a, a + 2);
						triangles.emplace_back(a - 6, a + 2, a - 4);
					}
			}
			Session s;
			REQUIRE(s.Place(grid, rest));
			for (int count : {6, 12, 4})
				for (int sign : {1, -1}) {
					REQUIRE(s.Slice(triangles, 0, 2, sign, count));
					REQUIRE(s.sections.size() == size_t(count));
					size_t prev = 0;
					for (auto& row : s.sections) {
						CHECK(row.contact >= prev);
						CHECK(row.contact % 2 == size_t(sign > 0));
						prev = row.contact;
					}
					REQUIRE(s.Evaluate(Preview::Sections, 1, {}, nullptr, {}));
					CHECK(s.Result().size() == rest.size());
				}
		}
}

TEST_CASE("Direct shrinkwrap projects independent vertices and keeps misses and masks", "[shrinkwrap]") {
	ProjectionSurface body;
	REQUIRE(body.Reset(plane));
	PathOptions o;
	o.direction = Direction::Nearest;
	o.offset = .25f;
	o.ray.maxDistance = 2;
	Points result;
	Points source{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 3}};
	REQUIRE(body.ProjectVertices(source, {}, {0, .25f, 1, 0}, o, result));
	REQUIRE(result[0].z == -.75f);
	REQUIRE(result[1].z == -.5625f);
	REQUIRE(result[2] == source[2]);
	REQUIRE(result[3] == source[3]);

	for (auto direction : {Direction::Model, Direction::Lattice, Direction::SourceNormal, Direction::ReferenceNormal}) {
		o.direction = direction;
		o.ray.direction = AABBTree::RayDirection::Both;
		REQUIRE(body.ProjectVertices(source, Points(source.size(), {0, 0, -1}), {}, o, result));
		REQUIRE(result[2].z == -.75f);
		REQUIRE(result[3] == source[3]);
	}
	o.direction = Direction::Model;
	o.ray.direction = AABBTree::RayDirection::Negative;
	REQUIRE(body.ProjectVertices(source, {}, {}, o, result));
	REQUIRE(result == source);
	o.direction = Direction::SourceNormal;
	o.ray.direction = AABBTree::RayDirection::Both;
	REQUIRE_FALSE(body.ProjectVertices(source, {}, {}, o, result));
	REQUIRE(body.ProjectVertices(source, {{0, 0, -1}, {}, {}, {}}, {}, o, result));
	CHECK(result[0].z == -.75f);
	for (size_t i = 1; i < source.size(); ++i)
		CHECK(result[i] == source[i]);
	auto prior = result;
	REQUIRE_FALSE(body.ProjectVertices(source, {{NAN, 0, 0}, {}, {}, {}}, {}, o, result));
	CHECK(result == prior);
	result = source;
	o.direction = Direction::Nearest;
	REQUIRE_FALSE(body.ProjectVertices(source, {}, {0, 0, 0, 2}, o, result));
	REQUIRE(result == source);
	REQUIRE(body.ProjectVertices(result, {}, {}, o, result));
	REQUIRE(result[0].z == -.75f);

	// Blending absolute positions can round an unchanged coordinate into an edit.
	const Points onSurface{{3.f / 256, 0, -.75f}};
	REQUIRE(body.ProjectVertices(onSurface, {}, {.1f}, o, result));
	CHECK(result == onSurface);
}

TEST_CASE("Shrinkwrap previews and commits selected meshes as one edit without a cage", "[shrinkwrap]") {
	Mesh a, b;
	a.shapeName = "strap";
	b.shapeName = "trim";
	b.SetXformMeshToModel({{0, 0, 1}, Matrix3(), 2});
	ProjectionBatch batch;
	for (auto m : {&a, &b}) {
		m->nVerts = int(band.size());
		m->nTris = int(faces.size());
		m->verts = std::make_unique<Vector3[]>(band.size());
		m->tris = std::make_unique<nifly::Triangle[]>(faces.size());
		std::copy(band.begin(), band.end(), m->verts.get());
		std::copy(faces.begin(), faces.end(), m->tris.get());
		m->mask = std::make_unique<float[]>(band.size());
		m->mask[0] = 1;
		m->mask[1] = .5f;
		REQUIRE(batch.Add(*m));
	}

	// A malformed target must not reach seam indexing or invalidate the batch.
	b.shapeName = "invalid";
	b.verts[0].x = std::numeric_limits<float>::quiet_NaN();
	CHECK_FALSE(batch.Add(b));
	b.verts[0].x = std::numeric_limits<float>::max();
	CHECK_FALSE(batch.Add(b));
	b.verts[0] = band[0];
	b.shapeName = "trim";
	REQUIRE(batch.Size() == 2);

	ProjectionSurface body;
	REQUIRE(body.Reset(plane));
	PathOptions options;
	options.direction = Direction::SourceNormal;
	options.ray.direction = AABBTree::RayDirection::Both;
	options.ray.maxDistance = 10;
	REQUIRE(batch.Project(body, options));
	auto initial = batch.Result(0);
	CHECK_FALSE(batch.Add(a));
	REQUIRE(batch.Project(body, options, .5f));
	CHECK(batch.Result(0)[0] == band[0]);
	CHECK(batch.Result(0)[1].z == -.25f);
	CHECK(batch.Result(0)[2].z == -.5f);
	REQUIRE_FALSE(batch.Project(body, options, 1.5f));
	CHECK(batch.Result(0)[2].z == -.5f);
	REQUIRE(batch.Project(body, options));
	CHECK(initial[0] == band[0]);
	CHECK(initial[1].z == -.5f);
	CHECK(batch.Result(1)[1].z == 0);
	options.offset = .25f;
	REQUIRE(batch.Project(body, options));
	CHECK(batch.Result(0)[2].z == -.75f);
	options.offset = 0;
	REQUIRE(batch.Project(body, options));
	CHECK(batch.Result(0) == initial);
	CHECK(ReadMesh(a, 1).vertices == band);
	CHECK(ReadMesh(b, 1).vertices == batch.Source(1).vertices);

	auto state = std::make_unique<UndoStateProject>();
	b.verts[0].x += 1;
	CHECK_FALSE(batch.Changes({&a, &b}, state->usss));
	CHECK(state->usss.empty());
	b.verts[0] = band[0];
	REQUIRE(batch.Changes({&a, &b}, state->usss));
	REQUIRE(state->usss.size() == 2);
	for (auto& change : state->usss) {
		CHECK(change.pointStartState.count(0) == 0);
		CHECK(change.pointEndState.at(1).z == -.5f);
		CHECK(change.pointEndState.at(2).z == -1);
	}
	UndoHistory history;
	history.PushState(std::move(state));
	REQUIRE(history.BackStepHistory());
	CHECK_FALSE(history.CanUndo());
	REQUIRE(history.ForwardStepHistory());
	CHECK(history.GetCurState()->usss.size() == 2);

	std::vector<UndoStateShape> changes;
	options.ray.maxDistance = 1.5f;
	REQUIRE(batch.Project(body, options));
	REQUIRE(batch.Changes({&a, &b}, changes));
	REQUIRE(changes.size() == 1);
	CHECK(changes.front().shapeName == a.shapeName);
	options.ray.maxDistance = .25f;
	REQUIRE(batch.Project(body, options));
	REQUIRE(batch.Changes({&a, &b}, changes));
	CHECK(changes.empty());
}

TEST_CASE("Cage picks and through-selection handle coincident controls and reversed boxes", "[shrinkwrap]") {
	const std::vector<ScreenControl> points{{2, 20, 30, .5f}, {1, 20, 30, -.5f}, {3, 24, 31, 0}, {0, 100, 50, 0}};
	CHECK(PickControl(points, 20, 30, 9) == 1);
	CHECK(PickControl(points, 20, 30, 9, 1) == 2);
	CHECK(PickControl(points, 20, 30, 9, 2) == 3);
	CHECK(PickControl(points, 20, 30, 9, 3) == 1);
	CHECK(PickControl(points, 20, 60, 9) == -1);
	CHECK(PickControl(points, 20, 30, 9, 0) == 1);
	CHECK(BoxMode(false, false) == Selection::Replace);
	CHECK(BoxMode(true, false) == Selection::Add);
	CHECK(BoxMode(false, true) == Selection::Subtract);
	auto hits = BoxHits(points, 20, 30, 10, 40);
	CHECK(hits == std::vector<size_t>{2, 1});
	CHECK(BoxHits(points, 10, 40, 20, 30) == hits);
	CHECK(SelectControls({0, 1}, hits, Selection::Replace, 4) == hits);
	CHECK(SelectControls({0, 1}, hits, Selection::Add, 4) == std::vector<size_t>{0, 1, 2});
	CHECK(SelectControls({0, 1}, hits, Selection::Subtract, 4) == std::vector<size_t>{0});
	CHECK(SelectControls({0, 1}, hits, Selection::Invert, 4) == std::vector<size_t>{0, 2});
	CHECK(SelectControls({0}, {}, Selection::Replace, 4).empty());

	Lattice cage;
	Grid grid;
	grid.count = {3, 4, 5};
	REQUIRE(cage.ResetGrid(grid, band));
	std::vector<size_t> active{cage.Index(0, 0, 0)};
	SelectRing(active, cage, grid, true);
	CHECK(active == std::vector<size_t>{0, 1, 3, 12});
	SelectRing(active, cage, grid, false);
	CHECK(active == std::vector<size_t>{0});
	active = {cage.Index(1, 1, 1)};
	SelectRing(active, cage, grid, true);
	CHECK(active.size() == 7);
}

TEST_CASE("Local cage history and mask apply to complete lattice results", "[shrinkwrap]") {
	Session s;
	CageHistory history;
	REQUIRE(s.Place({}, band));
	auto start = s.cage.Controls();
	REQUIRE(s.cage.Edit({0, 1, 2, 3, 4, 5, 6, 7}, {0, 0, .5f}));
	auto moved = s.cage.Controls();
	history.Record(start, moved);
	std::vector<float> mask{1, .5f, 0, 0, .25f, 1};
	REQUIRE(s.Evaluate(Preview::Cage, 1, {}, nullptr, {}, mask));
	auto expected = s.Result();
	CHECK(expected[0] == band[0]);
	CHECK(expected[1].z == .25f);
	CHECK(expected[2].z == .5f);
	CHECK(expected[4].z == .375f);
	CHECK(expected[5] == band[5]);
	REQUIRE_FALSE(s.Evaluate(Preview::Cage, 1, {}, nullptr, {}, {1}));
	CHECK(s.Result() == expected);
	REQUIRE(history.Step(s.cage, false));
	CHECK(s.cage.Controls() == start);
	CHECK_FALSE(history.Step(s.cage, false));
	REQUIRE(history.Step(s.cage, true));
	CHECK(s.cage.Controls() == moved);
	REQUIRE(history.Step(s.cage, false));
	REQUIRE(s.cage.Edit({0}, {0, 1, 0}));
	history.Record(start, s.cage.Controls());
	CHECK_FALSE(history.Step(s.cage, true));

	s.cage.ResetEdits();
	Region r;
	r.indices = {0, 1};
	r.mode = Mode::Snap;
	REQUIRE(s.Bind(r, plane, 3));
	s.regions.push_back(std::move(r));
	REQUIRE(s.Evaluate(Preview::Attached, 1, plane, nullptr, {}, mask));
	CHECK(s.Result()[0] == band[0]);
	CHECK(s.Result()[1].z == -.5f);
	REQUIRE(s.Slice(faces, 0, 2, -1, 3));
	ProjectionSurface body;
	REQUIRE(body.Reset(plane));
	PathOptions opt;
	opt.direction = Direction::Nearest;
	REQUIRE(s.Evaluate(Preview::Sections, 1, plane, &body, opt, mask));
	CHECK(s.Result()[5] == band[5]);
	CHECK(s.Result()[4].z == -.75f);
}

TEST_CASE("Cage views frame off-center controls and produce usable pick rays", "[shrinkwrap]") {
	GLSurface view;
	view.mFov = 65;
	for (bool perspective : {true, false})
		for (auto name : {"front", "right", "top", "back", "left", "bottom"})
			for (float scale : {1.f, .0005f}) {
				CAPTURE(perspective, name, scale);
				view.SetPerspective(perspective);
				REQUIRE(view.SetViewPreset(name));
				Points points = band;
				for (auto& p : points)
					p = Vector3(3, 4, -2) + p * scale;
				FrameTarget(view, points, 800, 600);
				for (auto p : points) {
					float x, y, z;
					REQUIRE(view.ProjectPointToViewport(p, x, y, &z));
					CHECK((x >= 0 && x <= 800 && y >= 0 && y <= 600));
					CHECK(std::abs(z) <= 1);
				}
				Vector3 ray, nearPoint;
				view.GetPickRay(400, 300, nullptr, ray, nearPoint);
				CHECK(std::abs(ray.length() - 1) < .001f);
			}
}

TEST_CASE("Preserve Shape fits a closed rectangular band without flattening the seam", "[shrinkwrap]") {
	Surface strap;
	// Each panel has its own vertex indices on both ends.
	for (int i = 0; i < 12; ++i) {
		for (int j : {i, (i + 1) % 12}) {
			float angle = float(j) * .523598776f;
			for (int k = 0; k < 4; ++k) {
				float radius = (k == 1 || k == 2) ? 2.05f : 1.95f;
				strap.vertices.emplace_back(radius * std::cos(angle), radius * std::sin(angle), k < 2 ? 0.f : .04f);
			}
		}
		for (int k = 0; k < 4; ++k) {
			uint16_t a = i * 8 + k, b = i * 8 + (k + 1) % 4;
			strap.faces.emplace_back(a, b, a + 4);
			strap.faces.emplace_back(b, b + 4, a + 4);
		}
	}
	ProjectionSurface body;
	REQUIRE(body.Reset(plane));
	PathOptions o;
	o.direction = Direction::Nearest;
	o.ray.maxDistance = 2;
	o.offset = .125f;
	Points result;
	REQUIRE(body.ProjectStrap(strap, {}, o, result));
	REQUIRE(result.size() == strap.vertices.size());
	for (size_t i = 0; i < result.size(); ++i)
		CHECK(result[i].DistanceTo(strap.vertices[i] - Vector3(0, 0, .875f)) < 1e-5f);

	// An inclined surface changes the centerline length. Keeping only
	// the original rectangle dimensions would change the total volume.
	auto tilted = plane;
	for (auto& v : tilted.vertices)
		v.z += v.x * .45f;
	REQUIRE(body.Reset(tilted));
	REQUIRE(body.ProjectStrap(strap, {}, o, result));
	auto volume = [&](const Points& points) {
		double sum = 0;
		for (auto f : strap.faces)
			sum += points[f.p1].dot(points[f.p2].cross(points[f.p3]));
		return sum / 6;
	};
	CHECK(std::abs(volume(result) / volume(strap.vertices) - 1) < .002);
	CHECK(result[0].z > result[48].z + 1);
	REQUIRE(body.Reset(plane));

	std::vector<float> mask(result.size());
	mask[0] = 1;
	o.offset = .9f;
	REQUIRE(body.ProjectStrap(strap, mask, o, result));
	for (size_t i = 0; i < 4; ++i) {
		CHECK(result[i] == strap.vertices[i]);
		CHECK(result[i] == result[result.size() - 4 + i]);
	}
	CHECK(result[8] != strap.vertices[8]);
	auto prior = result;
	o.ray.maxDistance = .1;
	CHECK(body.ProjectStrap(strap, {}, o, result).error == Error::Miss);
	CHECK(result == prior);
	o.ray.maxDistance = 2;
	Mesh m;
	m.shapeName = "band";
	m.nVerts = int(strap.vertices.size());
	m.nTris = int(strap.faces.size());
	m.verts = std::make_unique<Vector3[]>(m.nVerts);
	m.tris = std::make_unique<nifly::Triangle[]>(m.nTris);
	std::copy(strap.vertices.begin(), strap.vertices.end(), m.verts.get());
	std::copy(strap.faces.begin(), strap.faces.end(), m.tris.get());
	ProjectionBatch batch;
	REQUIRE(batch.Add(m));
	REQUIRE(batch.Project(body, o, 1, true));
	CHECK(batch.Result(0)[2].z > batch.Result(0)[0].z + .039f);
	m.shapeName = "open";
	--m.nTris;
	REQUIRE(batch.Add(m));
	REQUIRE(batch.Project(body, o));
	auto first = batch.Result(0), second = batch.Result(1);
	CHECK(batch.Project(body, o, 1, true).error == Error::Topology);
	CHECK(batch.Result(0) == first);
	CHECK(batch.Result(1) == second);
}

TEST_CASE("Surface visibility is independent of evaluation and shared attachment meshes", "[shrinkwrap]") {
	for (bool checked : {true, false}) {
		auto shared = VisibleSurfaces(1, 1, checked, true);
		CHECK(shared.projection == checked);
		CHECK_FALSE(shared.attachment);
		auto separate = VisibleSurfaces(1, 2, checked, true);
		CHECK(separate.projection == checked);
		CHECK(separate.attachment);
		CHECK_FALSE(VisibleSurfaces(1, 2, checked, false).attachment);
	}
	CHECK_FALSE(VisibleSurfaces(0, 0, true, true).projection);
	CHECK_FALSE(VisibleSurfaces(0, 0, true, true).attachment);
}

TEST_CASE("The lattice compass stays in the viewport for both projections", "[shrinkwrap]") {
	GLSurface view;
	view.mFov = 65;
	view.camRot = {32, 65, 0};
	view.camOffset = {1, -9.5936f, .719f};
	for (bool perspective : {false, true})
		for (float depth : {.25f, 4.6f, 50.f})
			for (float aspect : {.5f, 1.27f, 2.f}) {
				view.perspective = perspective;
				view.camPos = {1, 2, -depth};
				glm::mat4 projection, model;
				view.ComputeCameraMatrices(aspect, projection, model);
				float length;
				auto p = CompassOrigin(projection, model, depth, length);
				auto clip = projection * model * glm::vec4(p.x, p.y, p.z, 1);
				CHECK(std::abs(clip.x / clip.w + .8f) < .0002f);
				CHECK(std::abs(clip.y / clip.w + .8f) < .0002f);
				CHECK(std::abs(length * std::max(projection[0][0], projection[1][1]) / clip.w - .095f) < .0002f);
			}
}

TEST_CASE("Coincident cage picks identify different layers and bind only influenced vertices", "[shrinkwrap]") {
	Grid grid;
	grid.count = {3, 14, 3};
	grid.dimensions = {.0138f, 4.1729f, .5084f};
	Lattice cage;
	Points vertices{{-.005f, 0, 0}, {.005f, 0, 0}, {0, 0, 0}, {0, 4, 0}};
	REQUIRE(cage.ResetGrid(grid, vertices));
	auto a = cage.Index(0, 6, 1), b = cage.Index(1, 6, 1), c = cage.Index(2, 6, 1);
	std::vector<ScreenControl> points{{c, 774, 678, .7f}, {b, 774, 678, .5f}, {a, 774, 678, .3f}};
	int active = -1;
	for (size_t u : {0, 1, 2, 0}) {
		active = PickControl(points, 774, 678, 9, active);
		REQUIRE(active >= 0);
		CHECK(ControlUVW(active, grid) == std::array<size_t, 3>{u, 6, 1});
	}
	CHECK(cage.InfluencedVertices({a}) == std::vector<size_t>{0});
	CHECK(cage.InfluencedVertices({b}) == std::vector<size_t>{0, 1, 2});
	CHECK(cage.InfluencedVertices({a, b, c}) == std::vector<size_t>{0, 1, 2});
	CHECK(cage.InfluencedVertices({}).empty());
	REQUIRE(cage.Edit({b}, {0, 1, 0}));
	Points result;
	REQUIRE(cage.Evaluate(result));
	auto affected = cage.InfluencedVertices({b});
	for (size_t i = 0; i < result.size(); ++i)
		CHECK((result[i] != vertices[i]) == std::binary_search(affected.begin(), affected.end(), i));
}

TEST_CASE("Linked selection visits each seam and connected piece once", "[shrinkwrap]") {
	Surface mesh{1, {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 1, 0}, {1, 1, 0}, {2, 1, 0}, {3, 1, 0}}, {{0, 1, 2}, {3, 4, 5}}};
	VertexPattern pattern(mesh);
	auto linked = pattern.Linked({3, 2, 3, SIZE_MAX});
	CHECK(linked == VertexGroup{2, 0, 1, 4, 5});
	CHECK(pattern.Expand(linked) == VertexGroup{0, 1, 2, 3, 4, 5});
	CHECK(SelectControls({6}, linked, Selection::Add, 7) == VertexGroup{6, 2, 0, 1, 4, 5});
	CHECK(SelectControls({1, 6, 2}, linked, Selection::Subtract, 7) == VertexGroup{6});
}

TEST_CASE("Preserve Shape repeats an open triangular tube across a split seam", "[shrinkwrap]") {
	Surface tube;
	auto& p = tube.vertices;
	for (int row = 0; row < 5; ++row) {
		float x = (row - 2) * .25f;
		p.insert(p.end(), {{x, -.1f, 0}, {x, .1f, 0}, {x, 0, .15f}});
		if (!row)
			continue;
		for (int k = 0; k < 3; ++k) {
			int i = row * 3 + k, j = row * 3 + (k + 1) % 3;
			tube.faces.emplace_back(i - 3, j - 3, i);
			tube.faces.emplace_back(i, j - 3, j);
		}
	}
	p.push_back(p[6]);
	tube.faces[12].p1 = 15;
	VertexPattern pattern(tube);
	VertexGroups groups;
	REQUIRE(pattern.Add(tube, {15, 7, 8}, true, groups));
	REQUIRE(groups.size() == 5);
	REQUIRE(groups.front() == VertexGroup{6, 7, 8, 15});
	CHECK_FALSE(pattern.Add(tube, {6, 7}, false, groups));
	CHECK(groups.size() == 5);

	ProjectionSurface body;
	REQUIRE(body.Reset(plane));
	PathOptions o;
	o.direction = Direction::Nearest;
	o.ray.maxDistance = 10;
	o.offset = .05f;
	Points goals = p, result;
	std::vector<float> weights(p.size()), mask(p.size());
	REQUIRE(body.ProjectGroups(tube, groups, mask, goals, weights, o, result));
	CHECK(std::abs(result[0].z + .95f) < 1e-5f);
	CHECK(std::abs(result[2].z + .80f) < 1e-5f);
	mask[0] = 1;
	weights[6] = 1;
	goals[6].z = -.5f;
	REQUIRE(body.ProjectGroups(tube, groups, mask, goals, weights, o, result));
	CHECK(result[6].DistanceTo(goals[6]) < 1e-5f);
	CHECK(result[6] == result[15]);
	for (int i = 0; i < 3; ++i)
		CHECK(result[i] == p[i]);
	for (auto& group : groups)
		for (auto i : group)
			for (auto j : group)
				CHECK(std::abs(result[i].DistanceTo(result[j]) - p[i].DistanceTo(p[j])) < 1e-5f);
	for (int i = 0; i < 12; ++i)
		CHECK(result[i].DistanceTo(result[i + 3]) < .45f);
	// Two pins rotate an edge in its plane without flipping the third corner.
	goals[6] = {.1f, 0, -.5f};
	goals[7] = {-.1f, 0, -.5f};
	weights[7] = 1;
	REQUIRE(body.ProjectGroups(tube, {groups.front()}, mask, goals, weights, o, result));
	CHECK(result[6].DistanceTo(goals[6]) < 1e-5f);
	CHECK(result[7].DistanceTo(goals[7]) < 1e-5f);
	CHECK(std::abs(result[8].z + .35f) < 1e-5f);
	auto previous = result;
	groups.push_back(groups.front());
	CHECK_FALSE(body.ProjectGroups(tube, groups, mask, goals, weights, o, result));
	CHECK(previous == result);
}

TEST_CASE("Linked ornaments repeat once per piece and leave unmatched geometry alone", "[shrinkwrap]") {
	Surface s{1,
			  {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {2, 0, 0}, {3, 0, 0}, {2, 1, 0}, {0, 0, 1e-7f}, {-2, 0, 0}},
			  {{0, 1, 2}, {3, 4, 5}}};
	VertexPattern pattern(s);
	VertexGroups groups;
	auto linked = pattern.Linked({6});
	CHECK(linked.size() == 3);
	CHECK(pattern.Expand(linked) == VertexGroup{0, 1, 2, 6});
	REQUIRE(pattern.Add(s, linked, true, groups));
	CHECK(groups == VertexGroups{{0, 1, 2, 6}, {3, 4, 5}});
	ProjectionSurface body;
	REQUIRE(body.Reset(plane));
	PathOptions o;
	o.direction = Direction::Nearest;
	o.ray.maxDistance = 10;
	Points result;
	REQUIRE(body.ProjectGroups(s, groups, {}, s.vertices, std::vector<float>(8), o, result));
	CHECK(result[7] == s.vertices[7]);
	CHECK(result[0].z == -1);
	CHECK(result[3].z == -1);
}

TEST_CASE("A grouped preview can follow an attachment without a lattice", "[shrinkwrap]") {
	Mesh mesh;
	mesh.nVerts = int(band.size());
	mesh.nTris = int(faces.size());
	mesh.verts = std::make_unique<Vector3[]>(band.size());
	mesh.tris = std::make_unique<nifly::Triangle[]>(faces.size());
	std::copy(band.begin(), band.end(), mesh.verts.get());
	std::copy(faces.begin(), faces.end(), mesh.tris.get());
	ProjectionBatch batch;
	REQUIRE(batch.Add(mesh));
	VertexGroups groups;
	VertexPattern pattern(batch.Source(0));
	REQUIRE(pattern.Add(batch.Source(0), {2, 3}, false, groups));
	Session session;
	auto& pin = session.regions.emplace_back();
	pin.indices = {2, 3};
	REQUIRE(pin.binding.BindClosest(plane, {band[2], band[3]}, 10));
	auto reference = plane;
	for (auto& v : reference.vertices)
		v.z -= .4f;
	ProjectionSurface body;
	REQUIRE(body.Reset(plane));
	PathOptions o;
	o.direction = Direction::Nearest;
	o.ray.maxDistance = 10;
	REQUIRE(batch.ProjectGroups(body, o, groups, session, reference, true));
	auto preview = batch.Result(0);
	CHECK(session.cage.Rest().empty());
	CHECK(preview[0] == band[0]);
	CHECK(std::abs(preview[2].z + .4f) < 1e-5f);
	CHECK(std::abs(preview[3].z + .4f) < 1e-5f);
	CHECK(ReadMesh(mesh, 1).vertices == band);
	reference.key++;
	CHECK_FALSE(batch.ProjectGroups(body, o, groups, session, reference, true));
	CHECK(batch.Result(0) == preview);
	REQUIRE(batch.ProjectGroups(body, o, groups, session, reference, false));
	CHECK(batch.Result(0)[2].z == -1);
	REQUIRE(batch.Project(body, o));
	CHECK(batch.Result(0)[0].z == -1);
}

TEST_CASE("Shrinkwrap presets restore groups and independent attachments across poses", "[shrinkwrap]") {
	Surface mesh{1, band, faces};
	ShrinkwrapPreset preset;
	preset.surface = "Body";
	preset.distance = 50;
	preset.offset = -.125f;
	preset.groups = {{0, 1}, {2, 3}, {4, 5}};
	RegionSettings a, b;
	a.indices = {0, 1};
	a.reference = "Trim";
	a.distance = 2;
	a.rigid = true;
	b.indices = {2, 3, 4, 5};
	b.reference = "Body";
	b.mode = Mode::Snap;
	b.weight = .25f;
	preset.attachments = {a, b};
	const auto data = preset.Encode("Strap", mesh);
	auto pose = mesh;
	pose.vertices[1].z += .25f;
	auto decoded = ShrinkwrapPreset::Decode(data, "Strap", pose);
	REQUIRE(decoded);
	CHECK(decoded->Encode("Strap", pose) == data);
	CHECK(decoded->groups == preset.groups);
	CHECK(decoded->attachments[0].reference == "Trim");
	CHECK(decoded->attachments[1].reference == "Body");
	CHECK_FALSE(ShrinkwrapPreset::Decode(data, "Other", mesh));
	std::swap(pose.faces[0], pose.faces[1]);
	CHECK_FALSE(ShrinkwrapPreset::Decode(data, "Strap", pose));
	CHECK_FALSE(ShrinkwrapPreset::Decode("{", "Strap", mesh));
	auto valid = [&] { return bool(ShrinkwrapPreset::Decode(preset.Encode("Strap", mesh), "Strap", mesh)); };
	preset.groups.push_back({2, 4});
	CHECK_FALSE(valid());
	preset.groups.pop_back();
	preset.attachments.back().indices = {1, 2};
	CHECK_FALSE(valid());
	preset.attachments.back().indices = {3, 6};
	CHECK_FALSE(valid());
	preset.attachments.back().indices = {2, 3};
	preset.attachments.back().weight = 1.1f;
	CHECK_FALSE(valid());
}

TEST_CASE("An ornament between opposing slopes clears both sides without changing width", "[shrinkwrap]") {
	Surface crease{2,
				   {{-1, -1, 4}, {0, -1, 0}, {1, -1, 4}, {-1, 1, 4}, {0, 1, 0}, {1, 1, 4}},
				   {{0, 1, 3}, {1, 4, 3}, {1, 2, 4}, {2, 5, 4}}};
	Surface ornament{1, {{-.1f, 0, .27f}, {.1f, 0, .27f}, {0, .1f, .28f}}, {{0, 1, 2}}};
	ProjectionSurface body;
	REQUIRE(body.Reset(crease));
	PathOptions o;
	o.direction = Direction::Nearest;
	o.ray.maxDistance = 10;
	o.offset = .01f;
	Points fitted;
	REQUIRE(body.ProjectGroups(ornament, {{0, 1, 2}}, {}, ornament.vertices, {0, 0, 0}, o, fitted));
	for (auto v : fitted)
		CHECK(v.z >= 4 * std::abs(v.x));
	CHECK(std::abs(fitted[0].DistanceTo(fitted[1]) - .2f) < 1e-6f);
}

TEST_CASE("Detach removes one profile and leaves the other bindings alone", "[shrinkwrap]") {
	std::vector<Region> regions(2);
	regions[0].indices = {0, 1};
	regions[0].reference = "Heart";
	regions[1].indices = {2, 3, 4, 5};
	regions[1].reference = "Body";
	regions[1].weight = .75f;
	VertexGroups groups{{0, 1}, {3, 2}, {4, 5}};
	CHECK_FALSE(DetachFromRegion(regions, 0, groups[1]));
	CHECK_FALSE(DetachFromRegion(regions, 1, groups[1]));
	regions[1].surface = std::make_shared<Surface>(plane);
	REQUIRE(regions[1].binding.BindClosest(plane, {band[2], band[3], band[4], band[5]}, 10));
	regions[1].rigid = true;
	CHECK_FALSE(DetachFromRegion(regions, 1, groups[1]));
	CHECK(regions[1].indices == VertexGroup{2, 3, 4, 5});
	regions[1].rigid = false;
	REQUIRE(DetachFromRegion(regions, 1, groups[1]));
	REQUIRE(regions.size() == 2);
	CHECK(regions[1].indices == VertexGroup{4, 5});
	CHECK(regions[1].reference == "Body");
	CHECK(regions[1].weight == .75f);
	CHECK(regions[1].binding.Rest() == Points{band[4], band[5]});
	CHECK(regions[1].samples == Points{band[4], band[5]});
	Points result;
	REQUIRE(regions[1].binding.Follow(plane, result));
	CHECK(result == Points{band[4], band[5]});
	CHECK(RemainingGroups(groups, regions, band.size()) == groups[1]);
	CHECK(regions[0].indices == groups[0]);
	REQUIRE(DetachFromRegion(regions, 0, groups[0]));
	REQUIRE(regions.size() == 1);
	CHECK(regions.front().reference == "Body");
	CHECK(regions.front().indices == VertexGroup{4, 5});
}

TEST_CASE("Remaining groups exclude partially pinned profiles", "[shrinkwrap]") {
	VertexGroups groups{{0, 1, 2}, {3, 4}, {5, 6}};
	std::vector<Region> regions(2);
	regions[0].indices = {1};
	regions[1].indices = {5, 6};
	CHECK(RemainingGroups(groups, regions, 8) == VertexGroup{3, 4});
}

TEST_CASE("Repeat separates complete end rings after a change in corner count", "[shrinkwrap]") {
	Surface tube;
	for (float x : {0.f, 1.f, 2.f})
		tube.vertices.insert(tube.vertices.end(), {{x, -.1f, 0}, {x, .1f, 0}, {x, 0, .15f}});
	for (float x : {3.f, 4.f})
		tube.vertices.insert(tube.vertices.end(), {{x, -.1f, 0}, {x, .1f, 0}, {x, .1f, .15f}, {x, -.1f, .15f}});
	tube.faces = {{6, 7, 9}, {7, 10, 9}, {7, 8, 10}, {8, 11, 10}, {8, 6, 11}, {6, 12, 11}, {6, 9, 12}};
	auto connect = [&](int start, int count) {
		for (int k = 0; k < count; ++k) {
			int i = start + k, j = start + (k + 1) % count;
			tube.faces.emplace_back(i, j, i + count);
			tube.faces.emplace_back(i + count, j, j + count);
		}
	};
	connect(0, 3);
	connect(3, 3);
	connect(9, 4);
	VertexGroups groups;
	REQUIRE(VertexPattern(tube).Add(tube, {0, 1, 2}, true, groups));
	REQUIRE(groups.size() == 5);
	CHECK(groups[3] == VertexGroup{9, 10, 11, 12});
	CHECK(groups[4] == VertexGroup{13, 14, 15, 16});
	groups.clear();
	REQUIRE(VertexPattern(tube).Add(tube, {9, 10, 11, 12, 13, 14, 15, 16}, false, groups));
	CHECK(groups.size() == 1);
}

TEST_CASE("Follow blends a change of reference next to a pinned end only", "[shrinkwrap]") {
	Surface strip;
	VertexGroups groups;
	std::vector<FollowPoint> follow;
	for (size_t row = 0; row < 6; ++row) {
		auto i = row * 2;
		groups.push_back({i, i + 1});
		for (float y : {-.1f, .1f}) {
			strip.vertices.emplace_back(float(row), y, 0);
			follow.push_back({row ? 1u : 2u, strip.vertices.back()});
		}
		if (row) {
			strip.faces.emplace_back(i - 2, i - 1, i);
			strip.faces.emplace_back(i, i - 1, i + 1);
		}
	}
	ProjectionSurface body;
	REQUIRE(body.Reset(plane));
	PathOptions o;
	o.direction = Direction::Nearest;
	o.ray.maxDistance = 10;
	Points goals = strip.vertices, result;
	goals[0].z = goals[1].z = .5f;
	std::vector<float> weights(goals.size(), 1), mask(goals.size());
	auto project = [&] { return body.ProjectGroups(strip, groups, mask, goals, weights, o, result, follow); };
	REQUIRE(project());
	CHECK(result[0] == goals[0]);
	for (size_t i = 2; i <= 6; i += 2) {
		CHECK(result[i].z > result[i + 2].z);
		CHECK(result[i].z < result[i - 2].z);
		CHECK(std::abs(result[i].DistanceTo(result[i + 1]) - .2f) < 1e-6f);
	}
	CHECK(result[8] == goals[8]);
	mask[2] = 1;
	REQUIRE(project());
	CHECK(result == goals);
	mask[2] = 0;
	follow[0].reference = follow[1].reference = 1;
	REQUIRE(project());
	CHECK(result == goals);
}

TEST_CASE("Group picking includes faces between distant rows and cycles overlapping straps", "[shrinkwrap]") {
	std::vector<ScreenControl> points{{0, 0, 0, .5f}, {0, 0, 100, .5f}, {1, 100, 0, .5f}, {1, 100, 100, .5f}};
	Faces strip{{0, 2, 1}, {1, 2, 3}};
	CHECK(PickVertexGroup(points, strip, 2, 40, 30, 9) == 0);
	CHECK(PickVertexGroup(points, strip, 2, 60, 70, 9) == 1);
	CHECK(PickVertexGroup(points, strip, 2, 104, 103, 9) == 1);
	CHECK(PickVertexGroup(points, strip, 2, 130, 103, 9) == -1);
	points.insert(points.end(), {{2, 0, 0, -.5f}, {2, 0, 100, -.5f}, {2, 100, 0, -.5f}});
	strip.emplace_back(4, 5, 6);
	CHECK(PickVertexGroup(points, strip, 3, 40, 30, 9) == 2);
	CHECK(PickVertexGroup(points, strip, 3, 40, 30, 9, 2) == 0);
	CHECK(PickVertexGroup(points, strip, 3, 40, 30, 9, 0) == 2);
	points[4].depth = 2;
	CHECK(PickVertexGroup(points, strip, 3, 40, 30, 9) == 0);
}

} // namespace
