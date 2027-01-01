#include "components/PhysicsStrands.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cfloat>
#include <cmath>

using namespace nifly;
using Catch::Approx;

namespace {
struct Hair {
	std::vector<Vector3> verts;
	std::vector<std::pair<int, int>> edges;
	std::vector<float> headDistance;

	// A card 1 wide that runs along points, with a row of vertices every half unit
	void Card(const std::vector<Vector3>& points, bool onHead = true) {
		const int base = static_cast<int>(verts.size());
		for (size_t p = 1; p < points.size(); p++) {
			const int rows = std::max(1, static_cast<int>(points[p].DistanceTo(points[p - 1]) / 0.5f));
			for (int r = p == 1 ? 0 : 1; r <= rows; r++) {
				const Vector3 at = points[p - 1] + (points[p] - points[p - 1]) * (static_cast<float>(r) / rows);
				const int row = static_cast<int>(verts.size());
				verts.push_back(at - Vector3(0.5f, 0.0f, 0.0f));
				verts.push_back(at + Vector3(0.5f, 0.0f, 0.0f));
				edges.emplace_back(row, row + 1);
				if (row > base) {
					edges.emplace_back(row - 2, row);
					edges.emplace_back(row - 1, row + 1);
				}
				headDistance.push_back(onHead ? std::max(0.0f, points[0].z - at.z) : 50.0f);
				headDistance.push_back(headDistance.back());
			}
		}
	}

	PhysicsStrands::Mesh Strands(float cut) const { return PhysicsStrands::FindStrands(verts, edges, headDistance, cut); }
};

const Vector3 HeadBone(0.0f, -1.5f, 120.3f);

// Loose hair: cards at the front left, the front right and the back
Hair LooseHair() {
	Hair hair;
	for (float x : {-6.5f, -5.0f})
		hair.Card({Vector3(x, 2.0f, 131.0f), Vector3(x, 3.0f, 95.0f)});
	for (float x : {5.0f, 6.5f})
		hair.Card({Vector3(x, 2.0f, 131.0f), Vector3(x, 3.0f, 95.0f)});
	for (float x : {-3.0f, 0.0f, 3.0f})
		hair.Card({Vector3(x, -7.0f, 131.0f), Vector3(x, -9.0f, 90.0f)});
	return hair;
}

float Sum(const PhysicsStrands::VertexWeights& w) {
	float sum = w.keep;
	for (auto& b : w.bones)
		sum += b.second;
	return sum;
}
} // namespace

TEST_CASE("Strands are the pieces of a mesh and what hangs of them", "[PhysicsStrands]") {
	Hair hair;
	hair.Card({Vector3(0.0f, -7.0f, 131.0f), Vector3(0.0f, -9.0f, 90.0f)});
	// A piece that runs over the head and hangs down on both sides
	hair.Card({Vector3(-8.0f, 0.0f, 110.0f), Vector3(-6.0f, 0.0f, 130.0f), Vector3(6.0f, 0.0f, 130.0f), Vector3(8.0f, 0.0f, 100.0f)}, false);
	// A copy of the first card's vertices along a split seam belongs to the first piece
	hair.verts.push_back(hair.verts[10]);
	hair.headDistance.push_back(hair.headDistance[10]);

	const auto mesh = hair.Strands(121.0f);
	REQUIRE(mesh.strands.size() == 2);
	REQUIRE(mesh.hanging.size() == 3);
	CHECK(mesh.piece.back() == mesh.piece[10]);

	const auto& card = mesh.strands[mesh.piece[0]];
	CHECK(card.attached);
	CHECK(card.tip.z < 97.0f);
	CHECK(card.top == Approx(131.0f).margin(1.0));
	CHECK(card.headDistance > 5.0f);
	CHECK(card.tipHeadDistance > card.headDistance);
	const int other = 1 - mesh.piece[0];
	CHECK_FALSE(mesh.strands[other].attached);
	int ofOther = 0;
	for (auto& h : mesh.hanging) {
		CHECK(h.high.z < 121.0f);
		ofOther += h.piece == other;
	}
	CHECK(ofOther == 2);
}

TEST_CASE("Loose hair gets a chain at the front left, front right and back", "[PhysicsStrands]") {
	const Hair hair = LooseHair();
	const auto mesh = hair.Strands(121.0f);
	const auto plan = PhysicsStrands::PlanLooseHair(mesh, hair.headDistance, HeadBone, 125.0f, 114.5f);
	REQUIRE(plan.size() == 3);
	CHECK(plan[0].name == "FrontL");
	CHECK(plan[1].name == "FrontR");
	CHECK(plan[2].name == "Back");
	CHECK(plan[2].start == 126.0f);

	const auto rig = PhysicsStrands::MakeRig(mesh, plan);
	REQUIRE(rig.chains.size() == 3);
	int bone = 0;
	for (size_t c = 0; c < 3; c++) {
		const auto& chain = rig.chains[c];
		REQUIRE(chain.joints.size() == static_cast<size_t>(plan[c].joints) + 1);
		REQUIRE(chain.bones.size() == chain.joints.size() + 1);
		CHECK(chain.firstBone == bone);
		bone += static_cast<int>(chain.bones.size());
		for (size_t j = 1; j < chain.bones.size(); j++)
			CHECK(chain.bones[j].z < chain.bones[j - 1].z);
	}
	CHECK(rig.chains[0].joints.back().x < 0.0f);
	CHECK(rig.chains[1].joints.back().x > 0.0f);

	for (size_t v = 0; v < hair.verts.size(); v++) {
		const auto& w = rig.weights[v];
		REQUIRE(Sum(w) == Approx(1.0f).margin(1e-4));
		REQUIRE(w.bones.size() + (w.keep > 0.0f) <= 4);
		// Only bones of its own chain
		const auto& chain = rig.chains[rig.chain[v]];
		for (auto& b : w.bones) {
			REQUIRE(b.first > chain.firstBone);
			REQUIRE(b.first < chain.firstBone + static_cast<int>(chain.bones.size()));
		}
		if (hair.verts[v].z > 129.5f)
			CHECK(w.keep > 0.95f);
		if (hair.verts[v].z < 110.0f)
			CHECK(w.keep < 0.01f);
	}

	// Vertices at the same place of different cards follow the chain the same
	const size_t left = 0;
	size_t beside = 0;
	for (size_t v = 1; v < hair.verts.size(); v++)
		if (rig.chain[v] == rig.chain[left] && mesh.piece[v] != mesh.piece[left] && hair.verts[v].z == hair.verts[left + 60].z && !beside)
			beside = v;
	REQUIRE(beside);
	CHECK(rig.weights[beside].keep == Approx(rig.weights[left + 60].keep).margin(0.05));

	// The tip bone has a little weight, or it wouldn't be saved
	float tip = 0.0f;
	for (auto& w : rig.weights)
		for (auto& b : w.bones)
			if (b.first == rig.chains[2].firstBone + static_cast<int>(rig.chains[2].bones.size()) - 1)
				tip = std::max(tip, b.second);
	CHECK(tip > 0.05f);
	CHECK(tip < 0.2f);
}

TEST_CASE("Weights change gradually along a strand", "[PhysicsStrands]") {
	// The ends of a few cards joined by long edges would jump from the chain to the head without evening out
	Hair hair;
	hair.Card({Vector3(0.0f, -7.0f, 131.0f), Vector3(0.0f, -9.0f, 90.0f)});
	const auto mesh = hair.Strands(121.0f);
	PhysicsStrands::Chain chain;
	chain.name = "Back";
	chain.strands = {0};
	chain.start = 128.0f;
	chain.blendAbove = 0.01f;
	chain.blendBelow = 0.01f;
	const auto rig = PhysicsStrands::MakeRig(mesh, {chain});
	REQUIRE(rig.chains[0].bones.size() > 3);
	for (auto& e : mesh.edges) {
		const auto& a = rig.weights[e.first];
		const auto& b = rig.weights[e.second];
		// 0.2 per unit, edges are at most 1 long; dropping the smallest weights adds a little
		CHECK(std::fabs(a.keep - b.keep) < 0.25f);
	}
}

TEST_CASE("A tail's roots stay in its tie and hair combed into it fades to the head", "[PhysicsStrands]") {
	Hair hair;
	// The tail from its tie, and hair combed into the tie from the other side of the head
	hair.Card({Vector3(5.0f, 1.0f, 113.0f), Vector3(6.0f, 4.0f, 108.0f), Vector3(7.0f, 9.0f, 95.0f)}, false);
	const size_t combed = hair.verts.size();
	hair.Card({Vector3(-5.0f, -2.0f, 128.0f), Vector3(0.0f, -6.0f, 118.0f), Vector3(5.0f, 1.0f, 113.2f)});
	const auto mesh = hair.Strands(121.0f);
	const int tail = mesh.piece[0];
	const int into = mesh.piece[combed];
	REQUIRE(tail != into);

	PhysicsStrands::Chain chain;
	chain.name = "Tail";
	chain.path = {Vector3(5.8f, 0.0f, 121.0f), Vector3(5.5f, 0.5f, 117.0f), Vector3(5.0f, 1.0f, 113.0f)};
	chain.start = 121.0f;
	chain.sideways = 0.5f;
	chain.strands = {tail, into};
	chain.fadeInner = 3.0f;
	chain.fadeOuter = 8.5f;
	chain.fadeTop = 114.0f;
	const auto faded = PhysicsStrands::MakeRig(mesh, {chain});
	// The far end stays on the head, the end at the tie moves with the tail
	CHECK(faded.weights[combed].keep > 0.95f);
	CHECK(faded.weights[hair.verts.size() - 1].keep < 0.2f);
	// The fade doesn't reach the tail itself
	CHECK(faded.weights[combed - 1].keep < 0.01f);

	chain.fadeOuter = 0.0f;
	chain.strands = {tail};
	chain.path.clear();
	chain.start = 113.0f;
	chain.blendBelow = 0.5f;
	const auto loose = PhysicsStrands::MakeRig(mesh, {chain});
	chain.holdCenter = Vector3(5.0f, 1.0f, 113.0f);
	chain.holdInner = 0.6f;
	chain.holdOuter = 3.6f;
	const auto held = PhysicsStrands::MakeRig(mesh, {chain});
	CHECK(loose.weights[0].keep < 0.7f);
	CHECK(held.weights[0].keep > 0.9f);
	CHECK(held.weights[combed - 1].keep == Approx(loose.weights[combed - 1].keep).margin(1e-3));
	// Strands in no chain keep what they have
	CHECK(held.chain[combed] == -1);
	CHECK(held.weights[combed].keep == 1.0f);
	CHECK(held.weights[combed].bones.empty());
}

TEST_CASE("Strands are moved off the body without moving their roots", "[PhysicsStrands]") {
	const Hair hair = LooseHair();
	const auto mesh = hair.Strands(121.0f);
	auto plan = PhysicsStrands::PlanLooseHair(mesh, hair.headDistance, HeadBone, 125.0f, 114.5f);
	// The back of the body is a plane the back hair lies in
	auto body = [](const std::vector<Vector3>& points, std::vector<float>& distances, std::vector<Vector3>& outward) {
		distances.clear();
		outward.assign(points.size(), Vector3(0.0f, -1.0f, 0.0f));
		for (auto& p : points)
			distances.push_back(p.z < 112.0f ? -8.3f - p.y : 20.0f);
	};
	const auto still = PhysicsStrands::MakeRig(mesh, plan, body);
	for (auto& chain : still.chains)
		CHECK(chain.moved == 0.0f);

	plan[2].clearance = 1.2f;
	const auto rig = PhysicsStrands::MakeRig(mesh, plan, body);
	CHECK(rig.chains[0].moved == 0.0f);
	CHECK(rig.chains[2].moved > 0.3f);
	CHECK(rig.chains[2].moved <= plan[2].maxPush + 1e-3f);
	// The first joint stays, the bones below move with the mesh
	CHECK(rig.chains[2].bones[1].DistanceTo(rig.chains[2].joints[0]) < 1e-4f);
	CHECK(rig.chains[2].bones[4].y < rig.chains[2].joints[3].y);
	for (size_t v = 0; v < hair.verts.size(); v++) {
		if (rig.chain[v] != 2 || hair.verts[v].z > 130.0f)
			CHECK(rig.offsets[v].length() < 1e-3f);
		CHECK(rig.offsets[v].z == Approx(0.0f).margin(1e-5));
	}
}

TEST_CASE("A part left out of the chains isn't taken by the chain of another part of its piece", "[PhysicsStrands]") {
	Hair hair;
	hair.Card({Vector3(-8.0f, 0.0f, 100.0f), Vector3(-6.0f, 0.0f, 130.0f), Vector3(6.0f, 0.0f, 130.0f), Vector3(8.0f, 0.0f, 100.0f)}, false);
	const auto mesh = hair.Strands(121.0f);
	REQUIRE(mesh.strands.size() == 1);
	REQUIRE(mesh.hanging.size() == 2);
	const int left = mesh.hanging[0].tip.x < 0.0f ? 0 : 1;
	PhysicsStrands::Chain chain;
	chain.name = "Left";
	chain.hanging = {left};
	chain.start = 125.0f;
	const auto rig = PhysicsStrands::MakeRig(mesh, {chain});
	REQUIRE_FALSE(rig.chains[0].bones.empty());
	for (size_t v = 0; v < hair.verts.size(); v++) {
		if (hair.verts[v].z > 110.0f)
			continue;
		if (hair.verts[v].x < 0.0f)
			CHECK(rig.weights[v].keep < 0.01f);
		else
			CHECK(rig.weights[v].keep > 0.99f);
	}
}

TEST_CASE("No joint is moved farther than allowed", "[PhysicsStrands]") {
	Hair hair;
	hair.Card({Vector3(0.0f, -7.0f, 131.0f), Vector3(0.0f, -9.0f, 90.0f)});
	const auto mesh = hair.Strands(121.0f);
	// Deep inside the body everywhere below the first joint
	auto body = [](const std::vector<Vector3>& points, std::vector<float>& distances, std::vector<Vector3>& outward) {
		distances.assign(points.size(), -20.0f);
		outward.assign(points.size(), Vector3(0.0f, -1.0f, 0.0f));
	};
	for (int joints : {2, 3, 4, 7}) {
		PhysicsStrands::Chain chain;
		chain.name = "Back";
		chain.hanging = {0};
		chain.start = 125.0f;
		chain.joints = joints;
		chain.clearance = 1.2f;
		const auto rig = PhysicsStrands::MakeRig(mesh, {chain}, body);
		CHECK(rig.chains[0].moved > 1.0f);
		CHECK(rig.chains[0].moved <= chain.maxPush + 1e-3f);
		for (auto& o : rig.offsets)
			CHECK(o.length() <= chain.maxPush + 1e-3f);
	}
}

TEST_CASE("Strands without enough hair for a chain stay on the head", "[PhysicsStrands]") {
	Hair hair;
	hair.Card({Vector3(0.0f, 5.0f, 131.0f), Vector3(0.0f, 6.0f, 124.0f)});
	const auto mesh = hair.Strands(121.0f);
	CHECK(mesh.hanging.empty());
	CHECK(PhysicsStrands::PlanLooseHair(mesh, hair.headDistance, HeadBone, 125.0f, 114.5f).empty());

	PhysicsStrands::Chain chain;
	chain.name = "Short";
	chain.strands = {0};
	chain.start = 110.0f;
	const auto rig = PhysicsStrands::MakeRig(mesh, {chain});
	CHECK(rig.chains[0].bones.empty());
	CHECK(rig.weights[0].keep == 1.0f);

	const auto none = PhysicsStrands::MakeRig(PhysicsStrands::FindStrands({}, {}, {}, 121.0f), {chain});
	CHECK(none.chains[0].bones.empty());
}

TEST_CASE("Strands left on the head are found", "[PhysicsStrands]") {
	const Hair hair = LooseHair();
	const auto mesh = hair.Strands(121.0f);
	std::vector<float> moving(hair.verts.size());
	for (size_t v = 0; v < moving.size(); v++)
		moving[v] = hair.verts[v].z < 125.0f ? 1.0f : 0.0f;
	CHECK(PhysicsStrands::StrandsLeftBehind(mesh, moving, 114.0f).empty());
	const int forgotten = mesh.piece[0];
	for (int v : mesh.strands[forgotten].vertices)
		moving[v] = 0.0f;
	CHECK(PhysicsStrands::StrandsLeftBehind(mesh, moving, 114.0f) == std::vector<int>{forgotten});
	CHECK(PhysicsStrands::StrandsLeftBehind(mesh, moving, 100.0f).empty());
}

TEST_CASE("Long chains get heavier and tighter settings", "[PhysicsStrands]") {
	const auto loose = PhysicsStrands::SuggestSettings(15.0f, 3);
	const auto longer = PhysicsStrands::SuggestSettings(30.0f, 6);
	CHECK(loose.mass == Approx(0.3f));
	CHECK(loose.swingX == Approx(0.45f));
	CHECK(longer.mass == Approx(0.6f));
	CHECK(longer.angularDamping == Approx(0.97f));
	CHECK(longer.swingX == Approx(0.24f));
	CHECK(longer.swingX * 6 < 2.0f);
}
