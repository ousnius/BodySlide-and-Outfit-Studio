/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "OutfitStudioMcp.h"
#include "McpHelpers.h"
#include "McpPhysicsRun.h"
#include "components/Anim.h"
#include "components/MeshAnalysis.h"
#include "components/PhysicsChains.h"
#include "components/PhysicsStrands.h"
#include "components/UndoState.h"
#include "files/GameDataStream.h"
#include "physics/Controller.h"
#include "project/ProjectOperations.h"
#include "project/StudioSession.h"
#include "utils/StringStuff.h"

#include <tinyxml2.h>
#include <wx/filename.h>

#include <algorithm>
#include <cfloat>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <sstream>
#include <unordered_set>

using nlohmann::json;
using namespace nifly;

namespace {

Vector3 VectorArg(const json& args, const char* name, const Vector3& fallback) {
	const json* value = McpArgs::Find(args, name);
	if (!value)
		return fallback;
	if (!value->is_array() || value->size() != 3 || !(*value)[0].is_number() || !(*value)[1].is_number() || !(*value)[2].is_number())
		McpArgs::Wrong(name, "an array of three numbers");
	return Vector3((*value)[0].get<float>(), (*value)[1].get<float>(), (*value)[2].get<float>());
}

// Custom bones whose name starts with prefix and a space
std::vector<std::string> PrefixBones(AnimSkeleton& skeleton, const std::string& prefix) {
	std::vector<std::string> names;
	skeleton.GetBoneNames(names);
	std::vector<std::string> found;
	for (auto& name : names) {
		AnimBone* bone = skeleton.GetBonePtr(name);
		if (bone && !bone->isStandardBone && name.size() > prefix.size() && name.compare(0, prefix.size() + 1, prefix + " ") == 0)
			found.push_back(name);
	}
	return found;
}

PhysicsChains::Options ChainOptions(const json& args) {
	PhysicsChains::Options o;
	o.linkDistance = McpArgs::Float(args, "linkDistance", o.linkDistance);
	o.hangStart = McpArgs::Float(args, "hangStart", o.hangStart);
	o.minHang = McpArgs::Float(args, "minHang", o.minHang);
	o.boneSpacing = McpArgs::Float(args, "boneSpacing", o.boneSpacing);
	o.maxBones = std::clamp(McpArgs::Int(args, "maxBones", o.maxBones), 1, 20);
	o.maxChains = std::clamp(McpArgs::Int(args, "maxChains", o.maxChains), 1, 32);
	o.sectorAngle = McpArgs::Float(args, "sectorAngle", o.sectorAngle);
	o.minVertices = std::max(1, McpArgs::Int(args, "minVertices", o.minVertices));
	o.sides = McpArgs::Strings(args, "sides");
	o.minDrop = McpArgs::Float(args, "minDrop", o.minDrop);
	o.minTipGap = McpArgs::Float(args, "minTipGap", o.minTipGap);
	o.lockGap = McpArgs::Float(args, "lockGap", o.lockGap);
	o.minJointDrop = McpArgs::Float(args, "minJointDrop", o.minJointDrop);
	if (McpArgs::Has(args, "hangBelow"))
		o.hangCeiling = McpArgs::Float(args, "hangBelow", 0.0f);
	return o;
}

// Names of the bones of each chain: "<prefix> <side> <n>", with the side numbered when chains share it
std::vector<std::vector<std::string>> ChainBoneNames(const std::string& prefix, const std::vector<PhysicsChains::Chain>& chains) {
	std::map<std::string, int> sideCount;
	for (auto& c : chains)
		sideCount[c.side]++;
	std::map<std::string, int> sideIndex;
	std::vector<std::vector<std::string>> names;
	for (auto& c : chains) {
		std::string side = c.side;
		if (sideCount[c.side] > 1)
			side += std::to_string(++sideIndex[c.side]);
		std::vector<std::string> bones;
		for (size_t j = 0; j < c.joints.size(); j++)
			bones.push_back(prefix + " " + side + " " + std::to_string(j + 1));
		names.push_back(std::move(bones));
	}
	return names;
}

// The shapes rigged together: their vertices are one mesh for finding the chains (a hair and a separate part with
// the rest of its strands), the weights go back to each
std::vector<std::string> RiggedShapes(OutfitStudioMcp& mcp, const json& args) {
	std::vector<std::string> shapeNames = McpArgs::Strings(args, "shapes");
	if (shapeNames.empty())
		shapeNames.push_back(McpArgs::String(args, "shape"));
	for (auto& name : shapeNames)
		mcp.Shape(name);
	return shapeNames;
}

// Positions of shapes at rest: unposed, with all sliders at 0. outOffsets[i] is where shape i's vertices start, with the
// count of all at the end.
std::vector<Vector3> VertsAtRest(OutfitStudioMcp& mcp, const std::vector<std::string>& shapeNames, std::vector<size_t>* outOffsets = nullptr) {
	McpSliderValueScope sliders(mcp.Project());
	sliders.Zero();
	McpPoseScope pose(mcp);
	pose.Set("none");
	std::vector<Vector3> verts;
	for (auto& name : shapeNames) {
		if (outOffsets)
			outOffsets->push_back(verts.size());
		auto shapeVerts = McpGlobalLiveVerts(mcp, mcp.Shape(name));
		verts.insert(verts.end(), shapeVerts.begin(), shapeVerts.end());
	}
	if (outOffsets)
		outOffsets->push_back(verts.size());
	return verts;
}

// Deletes the bones of an earlier run with this prefix. Returns their names.
std::vector<std::string> RemoveOldChains(OutfitStudioMcp& mcp, const json& args, const std::string& prefix) {
	OutfitProject& project = mcp.Project();
	AnimInfo* anim = project.GetWorkAnim();
	AnimSkeleton& skeleton = mcp.Skeleton();
	const std::vector<std::string> prefixBones = PrefixBones(skeleton, prefix);
	const std::set<std::string> oldSet(prefixBones.begin(), prefixBones.end());
	// Bones without a shape, like those left from a file loaded before, aren't in the way: adding them places them again
	auto used = [&](const std::string& b) { return skeleton.GetBoneRefCount(b) > 0; };
	if (std::none_of(prefixBones.begin(), prefixBones.end(), used))
		return {};
	// The roots of chains have no weights, so after loading a file again no shape has them, but their nodes are there
	std::vector<std::string> oldBones;
	for (auto& b : prefixBones)
		if (used(b) || project.GetWorkNif()->FindBlockByName<NiNode>(b))
			oldBones.push_back(b);
	if (!McpArgs::Bool(args, "replace", false))
		throw McpToolError("There are bones named '" + prefix + " ...' already. Pass replace: true to make them again.");
	// Their weights go to the first bone up the skeleton that stays (the anchor), or deleting them would leave the
	// vertices this run doesn't chain again without weights. The roots of chains carry none themselves, but are old too.
	for (auto& shapeName : project.GetWorkNif()->GetShapeNames()) {
		for (auto& old : oldBones) {
			auto w = anim->GetWeightsPtr(shapeName, old);
			if (!w || w->empty())
				continue;
			AnimBone* keep = skeleton.GetBonePtr(old);
			while (keep && oldSet.count(keep->boneName))
				keep = keep->parent;
			if (!keep)
				continue;
			anim->AddShapeBone(shapeName, keep->boneName);
			std::unordered_map<uint16_t, float> merged;
			anim->GetWeights(shapeName, keep->boneName, merged);
			for (auto& vw : *anim->GetWeightsPtr(shapeName, old))
				merged[vw.first] += vw.second;
			anim->SetWeights(shapeName, keep->boneName, merged);
		}
	}
	McpRunStep(mcp, {{"type", "DeleteBones"}, {"BoneNames", oldBones}, {"FromProject", true}});
	return oldBones;
}

// Adds the joints of chains as custom bones, positions in mesh units: each chain's first on the anchor, every other on
// the one before it, all turned like the anchor. Only the rigged shapes get them.
void AddChainBones(OutfitStudioMcp& mcp,
				   const std::string& anchorName,
				   const std::vector<std::vector<std::string>>& boneNames,
				   const std::vector<std::vector<Vector3>>& joints,
				   const std::vector<std::string>& shapeNames) {
	AnimSkeleton& skeleton = mcp.Skeleton();
	const float units = McpBoneUnits(mcp);
	std::vector<std::string> allNew;
	for (size_t c = 0; c < boneNames.size(); c++) {
		for (size_t j = 0; j < boneNames[c].size(); j++) {
			const std::string parentName = j == 0 ? anchorName : boneNames[c][j - 1];
			AnimBone* parent = skeleton.GetBonePtr(parentName);
			if (!parent)
				throw McpToolError("The bone '" + parentName + "' wasn't added.");
			Vector3 local = parent->xformToGlobal.InverseTransform().ApplyTransform(joints[c][j] / units);
			McpRunStep(mcp,
					   {{"type", "AddCustomBone"},
						{"BoneName", boneNames[c][j]},
						{"ParentBone", parentName},
						{"TransX", local.x},
						{"TransY", local.y},
						{"TransZ", local.z},
						{"RotX", 0.0f},
						{"RotY", 0.0f},
						{"RotZ", 0.0f}});
			allNew.push_back(boneNames[c][j]);
		}
	}

	// Custom bones are added to every shape; only the rigged ones should have them, or the other shapes' physics
	// would take them (a head collider would claim the chain's bones as its own)
	json others = json::array();
	for (auto& name : mcp.Project().GetWorkNif()->GetShapeNames())
		if (std::find(shapeNames.begin(), shapeNames.end(), name) == shapeNames.end())
			others.push_back(name);
	if (!others.empty() && !allNew.empty())
		McpRunStep(mcp, {{"type", "DeleteBones"}, {"BoneNames", allNew}, {"FromProject", false}, {"TargetMeshes", others}});
}

McpToolResult MakePhysicsChains(OutfitStudioMcp& mcp, const json& args) {
	OutfitProject& project = mcp.Project();
	IStudioSession* session = &mcp.Session();
	AnimInfo* anim = project.GetWorkAnim();
	AnimSkeleton& skeleton = mcp.Skeleton();

	const std::vector<std::string> shapeNames = RiggedShapes(mcp, args);
	const bool preview = McpArgs::Bool(args, "preview", false);
	const std::string prefix = McpArgs::String(args, "prefix", "");
	if (!preview && prefix.empty())
		McpArgs::Wrong("prefix", "the start of the new bone names, e.g. the name of the hairstyle");

	const std::string anchorName = McpArgs::String(args, "anchorBone", "NPC Head [Head]");
	AnimBone* anchor = skeleton.GetBonePtr(anchorName);
	if (!anchor)
		throw McpToolError("The skeleton has no bone '" + anchorName + "'.");
	const float units = McpBoneUnits(mcp);
	const Vector3 anchorPos = anchor->xformToGlobal.translation * units;

	std::vector<size_t> offsets;
	const std::vector<Vector3> verts = VertsAtRest(mcp, shapeNames, &offsets);

	// The roots: where the mesh sits on the attachment surface, or within a sphere around the anchor
	std::vector<bool> roots(verts.size(), false);
	const float rootMinHeight = McpArgs::Float(args, "rootMinHeight", -6.0f);
	const std::string rootShapeName = McpArgs::String(args, "rootShape", "");
	if (!rootShapeName.empty()) {
		NiShape* rootShape = mcp.Shape(rootShapeName);
		const std::vector<Vector3> surface = VertsAtRest(mcp, {rootShapeName});
		// Close to the surface, or lying over it above ear level: volume on the scalp rests on the head and doesn't
		// hang, however far its outer layers are from it
		const float rootDistance = McpArgs::Float(args, "rootDistance", 2.5f);
		const float supportDistance = std::max(rootDistance, McpArgs::Float(args, "rootSupportDistance", 0.0f));
		const float supportHeight = anchorPos.z + McpArgs::Float(args, "rootSupportHeight", 2.0f);
		auto closest = MeshAnalysis::ClosestSurfacePoints(surface, ShapeTriangles(rootShape), verts, supportDistance);
		for (size_t v = 0; v < verts.size(); v++) {
			if (closest[v].triangle < 0 || verts[v].z < anchorPos.z + rootMinHeight)
				continue;
			roots[v] = closest[v].distance <= rootDistance || verts[v].z >= supportHeight;
		}
	}
	else {
		const Vector3 center = anchorPos + VectorArg(args, "rootCenter", Vector3(0.0f, 1.0f, 5.0f));
		const float radius = McpArgs::Float(args, "rootRadius", 11.0f);
		for (size_t v = 0; v < verts.size(); v++)
			roots[v] = verts[v].DistanceTo(center) <= radius && verts[v].z >= anchorPos.z + rootMinHeight;
	}

	const PhysicsChains::Options options = ChainOptions(args);
	static const std::vector<std::string> sideNames = {"Front", "FrontR", "R", "BackR", "Back", "BackL", "L", "FrontL"};
	for (auto& side : options.sides)
		if (std::find(sideNames.begin(), sideNames.end(), side) == sideNames.end())
			McpArgs::Wrong("sides", "side names: Front, FrontR, R, BackR, Back, BackL, L, FrontL");

	// Vertices an earlier run gave to chains (mostly on custom bones) stay out of this one
	std::vector<bool> blocked;
	if (McpArgs::Bool(args, "skipChained", false)) {
		blocked.assign(verts.size(), false);
		std::vector<float> custom(verts.size(), 0.0f);
		for (size_t i = 0; i < shapeNames.size(); i++) {
			auto it = anim->shapeBones.find(shapeNames[i]);
			if (it == anim->shapeBones.end())
				continue;
			const size_t count = offsets[i + 1] - offsets[i];
			for (auto& b : it->second) {
				AnimBone* bone = skeleton.GetBonePtr(b);
				if (!bone || bone->isStandardBone)
					continue;
				if (auto w = anim->GetWeightsPtr(shapeNames[i], b))
					for (auto& vw : *w)
						if (vw.first < count)
							custom[offsets[i] + vw.first] += vw.second;
			}
		}
		for (size_t v = 0; v < verts.size(); v++)
			blocked[v] = custom[v] >= 0.5f;

		// A separate piece of the mesh (a lock, a hair card) an earlier run chained anywhere is left out whole: a
		// second chain on its upper part would pull the piece apart where the two meet. Large pieces (a hair made
		// of one mesh) are left out only where they are chained.
		for (size_t i = 0; i < shapeNames.size(); i++) {
			const size_t count = offsets[i + 1] - offsets[i];
			std::vector<int> parent(count);
			for (size_t v = 0; v < count; v++)
				parent[v] = int(v);
			auto find = [&](int a) {
				while (parent[a] != a)
					a = parent[a] = parent[parent[a]];
				return a;
			};
			for (auto& t : ShapeTriangles(mcp.Shape(shapeNames[i]))) {
				if (t.p1 >= count || t.p2 >= count || t.p3 >= count)
					continue;
				parent[find(t.p1)] = find(t.p2);
				parent[find(t.p2)] = find(t.p3);
			}
			std::unordered_map<int, size_t> pieceSize;
			std::unordered_set<int> chainedPieces;
			for (size_t v = 0; v < count; v++) {
				const int piece = find(int(v));
				pieceSize[piece]++;
				if (blocked[offsets[i] + v])
					chainedPieces.insert(piece);
			}
			for (size_t v = 0; v < count; v++) {
				const int piece = find(int(v));
				if (chainedPieces.count(piece) && pieceSize[piece] * 4 <= count)
					blocked[offsets[i] + v] = true;
			}
		}
	}

	// Close vertices of all shapes, then each shape's own edges (the shapes' triangles index their own vertices)
	auto neighbors = PhysicsChains::Neighbors(verts, {}, options.linkDistance);
	for (size_t i = 0; i < shapeNames.size(); i++) {
		auto link = [&](size_t a, size_t b) {
			a += offsets[i];
			b += offsets[i];
			if (a == b || a >= offsets[i + 1] || b >= offsets[i + 1])
				return;
			auto& na = neighbors[a];
			if (std::find(na.begin(), na.end(), int(b)) == na.end()) {
				na.push_back(int(b));
				neighbors[b].push_back(int(a));
			}
		};
		for (auto& t : ShapeTriangles(mcp.Shape(shapeNames[i]))) {
			link(t.p1, t.p2);
			link(t.p2, t.p3);
			link(t.p3, t.p1);
		}
	}
	PhysicsChains::Result detected = PhysicsChains::Detect(verts, neighbors, roots, anchorPos, options, blocked.empty() ? nullptr : &blocked);
	auto boneNames = ChainBoneNames(prefix.empty() ? "Chain" : prefix, detected.chains);

	McpToolResult result;
	json chains = json::array();
	for (size_t c = 0; c < detected.chains.size(); c++) {
		auto& chain = detected.chains[c];
		json joints = json::array();
		for (auto& j : chain.joints)
			joints.push_back(McpVector(j));
		chains.push_back({
			{"side", chain.side},
			{"azimuth", std::round(chain.azimuth)},
			{"length", chain.length},
			{"vertices", chain.vertexCount},
			{"bones", boneNames[c]},
			{"joints", joints},
		});
	}
	result.data["chains"] = chains;
	result.data["rootVertices"] = detected.rootVertices;
	result.data["hangingVertices"] = detected.hangingVertices;
	result.data["unreachableVertices"] = detected.unreachableVertices;
	result.data["shortParts"] = detected.shortParts;
	result.data["mergedParts"] = detected.mergedParts;
	if (!options.sides.empty())
		result.data["otherSides"] = detected.otherSides;
	result.data["flatParts"] = detected.flatParts;
	if (!blocked.empty())
		result.data["continuedParts"] = detected.continuedParts;
	float maxDistance = 0.0f;
	for (float d : detected.distance)
		maxDistance = std::max(maxDistance, d);
	result.data["longestHang"] = maxDistance;
	float lowest = verts.empty() ? 0.0f : verts[0].z;
	for (auto& v : verts)
		lowest = std::min(lowest, v.z);
	result.data["lowestPoint"] = lowest;
	if (detected.rootVertices == 0)
		result.data["hint"] = "No vertex is on the attachment. Use rootShape (e.g. a head mesh) or a larger rootRadius.";
	else if (detected.chains.empty())
		result.data["hint"] = "Nothing hangs far enough for a chain (minHang).";

	if (preview || detected.chains.empty()) {
		result.data["preview"] = preview;
		return result;
	}

	// Bones of an earlier run with this prefix go first, with their weights
	const std::vector<std::string> oldBones = RemoveOldChains(mcp, args, prefix);
	if (!oldBones.empty())
		result.data["replacedBones"] = oldBones;

	std::vector<std::vector<Vector3>> joints;
	for (auto& chain : detected.chains)
		joints.push_back(chain.joints);
	AddChainBones(mcp, anchorName, boneNames, joints, shapeNames);

	// The vertices' current bones keep what the chains leave them. One column per bone of any of the shapes, then
	// the chain bones.
	auto weights = PhysicsChains::JointWeights(detected, options);
	std::vector<std::string> bones;
	for (auto& name : shapeNames) {
		auto it = anim->shapeBones.find(name);
		if (it != anim->shapeBones.end())
			for (auto& b : it->second)
				if (std::find(bones.begin(), bones.end(), b) == bones.end())
					bones.push_back(b);
	}
	const size_t oldBoneCount = bones.size();
	std::vector<std::vector<int>> chainColumns(detected.chains.size());
	for (size_t c = 0; c < detected.chains.size(); c++)
		for (size_t j = 0; j < boneNames[c].size(); j++) {
			chainColumns[c].push_back(int(bones.size()));
			bones.push_back(boneNames[c][j]);
		}

	MeshAnalysis::DenseWeights before(verts.size(), std::vector<float>(bones.size(), 0.0f));
	for (size_t i = 0; i < shapeNames.size(); i++) {
		const size_t count = offsets[i + 1] - offsets[i];
		for (size_t b = 0; b < oldBoneCount; b++)
			if (auto w = anim->GetWeightsPtr(shapeNames[i], bones[b]))
				for (auto& vw : *w)
					if (vw.first < count)
						before[offsets[i] + vw.first][b] = vw.second;
	}

	// On a chain, what is left for the other body bones (a hair's neck and shoulder weights on the spine) goes to the
	// anchor the chain hangs on, the more the further down: hair over the chest that follows the spine and a chain at
	// once collides, but can't move out of the body (jitter)
	const bool fadeBody = McpArgs::Bool(args, "fadeBodyBones", true);
	int anchorColumn = -1;
	for (size_t b = 0; b < oldBoneCount; b++)
		if (bones[b] == anchorName)
			anchorColumn = int(b);

	MeshAnalysis::DenseWeights after = before;
	std::vector<float> influence(verts.size(), 0.0f);
	for (size_t v = 0; v < verts.size(); v++) {
		const auto& w = weights[v];
		if (w.keep >= 1.0f)
			continue;
		influence[v] = 1.0f;
		float total = 0.0f;
		for (size_t b = 0; b < oldBoneCount; b++)
			total += before[v][b];
		float moved = 0.0f;
		for (size_t b = 0; b < oldBoneCount; b++) {
			after[v][b] = total > 0.0f ? before[v][b] / total * w.keep : 0.0f;
			if (fadeBody && anchorColumn >= 0 && int(b) != anchorColumn) {
				moved += after[v][b] * (1.0f - w.keep);
				after[v][b] *= w.keep;
			}
		}
		if (anchorColumn >= 0)
			after[v][anchorColumn] += moved;
		const int c = detected.chain[v];
		for (auto& jw : w.joints)
			after[v][chainColumns[c][jw.first]] = jw.second;
	}

	// Blend the chains where their strands touch, so neighboring strands don't tear apart
	const float smoothRadius = McpArgs::Float(args, "smoothRadius", 2.0f);
	if (smoothRadius > 0.0f) {
		std::vector<bool> chainBones(bones.size(), false);
		for (size_t b = oldBoneCount; b < bones.size(); b++)
			chainBones[b] = true;
		double edgeSum = 0.0;
		size_t edgeCount = 0;
		for (size_t v = 0; v < verts.size(); v++)
			for (int n : neighbors[v]) {
				edgeSum += verts[v].DistanceTo(verts[n]);
				edgeCount++;
			}
		const float meanEdge = edgeCount ? float(edgeSum / edgeCount) : 1.0f;
		const float rings = smoothRadius / std::max(0.01f, meanEdge);
		const int iterations = std::clamp(int(std::ceil(rings * rings / 0.5f)), 1, 500);
		after = MeshAnalysis::SmoothWeights(after, neighbors, influence, iterations, 0.5f, &chainBones);
	}

	// Blend the chains and the anchor where a chain's vertices meet those that stay (a strand split off the hair next to it, the
	// hang ceiling): there the weights would jump from the chain to the head across one edge and the planes stretch
	const float borderRadius = McpArgs::Float(args, "borderRadius", 3.0f);
	if (borderRadius > 0.0f) {
		std::vector<float> share(verts.size(), 0.0f);
		for (size_t v = 0; v < verts.size(); v++)
			for (size_t b = oldBoneCount; b < bones.size(); b++)
				share[v] += after[v][b];
		// Distance along the mesh from the edges where the share jumps, up to borderRadius
		std::vector<float> dist(verts.size(), -1.0f);
		using Entry = std::pair<float, int>;
		std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
		for (size_t v = 0; v < verts.size(); v++)
			for (int n : neighbors[v])
				if (std::fabs(share[v] - share[n]) > 0.25f) {
					dist[v] = 0.0f;
					queue.emplace(0.0f, int(v));
					break;
				}
		while (!queue.empty()) {
			auto [d, u] = queue.top();
			queue.pop();
			if (d > dist[u])
				continue;
			for (int n : neighbors[u]) {
				const float nd = d + verts[u].DistanceTo(verts[n]);
				if (nd > borderRadius || (dist[n] >= 0.0f && nd >= dist[n]))
					continue;
				dist[n] = nd;
				queue.emplace(nd, n);
			}
		}
		// Not the roots (they stay on the head) nor what an earlier run chained (its own chains)
		std::vector<float> border(verts.size(), 0.0f);
		size_t borderCount = 0;
		double edgeSum = 0.0;
		size_t edgeCount = 0;
		for (size_t v = 0; v < verts.size(); v++) {
			if (dist[v] < 0.0f || roots[v] || (!blocked.empty() && blocked[v]))
				continue;
			border[v] = 1.0f - 0.5f * dist[v] / borderRadius;
			borderCount++;
			for (int n : neighbors[v]) {
				edgeSum += verts[v].DistanceTo(verts[n]);
				edgeCount++;
			}
		}
		if (borderCount) {
			const float meanEdge = edgeCount ? float(edgeSum / edgeCount) : 1.0f;
			const float rings = borderRadius / std::max(0.01f, meanEdge);
			const int iterations = std::clamp(int(std::ceil(rings * rings / 0.5f)), 1, 500);
			// Between the chains and the anchor only: body bones (spine) stay as they are
			std::vector<bool> blended(bones.size(), false);
			for (size_t b = oldBoneCount; b < bones.size(); b++)
				blended[b] = true;
			if (anchorColumn >= 0)
				blended[anchorColumn] = true;
			after = MeshAnalysis::SmoothWeights(after, neighbors, border, iterations, 0.5f, &blended);
			for (size_t v = 0; v < verts.size(); v++)
				if (border[v] > 0.0f)
					influence[v] = 1.0f;
		}
		result.data["borderVertices"] = borderCount;
	}

	for (size_t i = 0; i < shapeNames.size(); i++) {
		const int maxInfluences = McpArgs::Int(args, "maxInfluences", McpInfluenceLimit(mcp, mcp.Shape(shapeNames[i])));
		for (size_t v = offsets[i]; v < offsets[i + 1]; v++)
			if (influence[v] > 0.0f)
				MeshAnalysis::LimitWeights(after[v], maxInfluences, 0.01f);
	}

	size_t changed = 0;
	for (size_t i = 0; i < shapeNames.size(); i++) {
		std::map<std::string, std::unordered_map<uint16_t, float>> changes;
		for (size_t v = offsets[i]; v < offsets[i + 1]; v++)
			for (size_t b = 0; b < bones.size(); b++)
				if (std::fabs(after[v][b] - before[v][b]) > 1e-6f)
					changes[bones[b]][static_cast<uint16_t>(v - offsets[i])] = after[v][b];
		changed += McpApplyWeights(mcp, mcp.Shape(shapeNames[i]), changes);

		// The roots carry no weights, but the chains hang on them: give the shapes the bones, so they are saved
		for (size_t c = 0; c < detected.chains.size(); c++)
			if (anim->GetShapeBoneIndex(shapeNames[i], boneNames[c][0]) < 0)
				anim->AddShapeBone(shapeNames[i], boneNames[c][0]);
	}
	result.data["changedWeights"] = changed;

	session->UpdateAnimationGUI();
	return result;
}

// A [x, y, z] of args, given or not
bool OptionalVector(const json& args, const char* name, Vector3& out) {
	if (!McpArgs::Has(args, name))
		return false;
	out = VectorArg(args, name, Vector3());
	return true;
}

// Whether a strand is one a chain's select asks for: {"tipY": [null, -3], "headDistance": [2, null], "side": "back"}
bool SelectsStrand(const json& select, const PhysicsStrands::Strand& s, const Vector3& anchor) {
	auto value = [&](const std::string& key, float& out) {
		static const std::map<std::string, const Vector3 PhysicsStrands::Strand::*> points = {
			{"tip", &PhysicsStrands::Strand::tip}, {"mean", &PhysicsStrands::Strand::mean}, {"low", &PhysicsStrands::Strand::low}, {"high", &PhysicsStrands::Strand::high}};
		if (key == "headDistance")
			out = s.headDistance;
		else if (key == "tipHeadDistance")
			out = s.tipHeadDistance;
		else if (key == "vertices")
			out = static_cast<float>(s.vertices.size());
		else if (key == "top")
			out = s.top;
		else {
			auto point = points.find(key.substr(0, key.size() - 1));
			const size_t axis = std::string("XYZ").find(key.back());
			if (point == points.end() || axis == std::string::npos)
				return false;
			out = (s.*point->second)[static_cast<int>(axis)];
		}
		return true;
	};
	for (auto& item : select.items()) {
		if (item.key() == "side") {
			const std::string side = McpArgs::String(select, "side");
			if ((side == "left" && s.mean.x >= anchor.x) || (side == "right" && s.mean.x < anchor.x))
				return false;
			if (side != "left" && side != "right")
				McpArgs::Wrong("side", "left or right");
			continue;
		}
		const json& range = item.value();
		float v = 0.0f;
		if (item.key().size() < 2 || !value(item.key(), v))
			throw McpToolError("select has no '" + item.key() + "'. It takes tip, mean, low and high with X, Y or Z, top, headDistance, tipHeadDistance, vertices and side.");
		if (!range.is_array() || range.size() != 2 || !(range[0].is_null() || range[0].is_number()) || !(range[1].is_null() || range[1].is_number()))
			McpArgs::Wrong(item.key().c_str(), "a range [least, most], with null for no limit");
		if (v < 0.0f && (item.key() == "headDistance" || item.key() == "tipHeadDistance"))
			throw McpToolError("Selecting strands by " + item.key() + " needs rootShape, the head they are measured from.");
		if ((range[0].is_number() && v < range[0].get<float>()) || (range[1].is_number() && v > range[1].get<float>()))
			return false;
	}
	return true;
}

// A chain of make_physics_chains' chains argument
PhysicsStrands::Chain StrandChain(const json& spec, const PhysicsStrands::Mesh& mesh, const Vector3& anchor, float start, bool hasBody) {
	if (!spec.is_object())
		McpArgs::Wrong("chains", "a list of chains, each an object");
	PhysicsStrands::Chain chain;
	chain.name = McpArgs::String(spec, "name");
	chain.strands = McpArgs::Ints(spec, "strands");
	chain.hanging = McpArgs::Ints(spec, "hanging");
	for (int s : chain.strands)
		if (s < 0 || s >= static_cast<int>(mesh.strands.size()))
			throw McpToolError("Chain '" + chain.name + "': there is no strand " + std::to_string(s) + ".");
	for (int s : chain.hanging)
		if (s < 0 || s >= static_cast<int>(mesh.hanging.size()))
			throw McpToolError("Chain '" + chain.name + "': there is no hanging part " + std::to_string(s) + ".");
	const json* selects[] = {McpArgs::Find(spec, "selectStrands"), McpArgs::Find(spec, "selectHanging")};
	for (int i = 0; i < 2; i++) {
		if (!selects[i])
			continue;
		if (!selects[i]->is_object())
			McpArgs::Wrong(i ? "selectHanging" : "selectStrands", "an object of ranges");
		auto& from = i ? mesh.hanging : mesh.strands;
		for (size_t s = 0; s < from.size(); s++)
			if (SelectsStrand(*selects[i], from[s], anchor))
				(i ? chain.hanging : chain.strands).push_back(static_cast<int>(s));
	}
	if (chain.strands.empty() && chain.hanging.empty())
		throw McpToolError("Chain '" + chain.name + "' has no strands: give strands, hanging, selectStrands or selectHanging.");

	// Whole strands (tails, braids, buns) move right from where they start, loose hair takes over softly
	const bool whole = chain.hanging.empty();
	if (const json* path = McpArgs::Find(spec, "path")) {
		if (!path->is_array() || path->empty())
			McpArgs::Wrong("path", "a list of points [x, y, z]");
		for (auto& p : *path)
			chain.path.push_back(VectorArg({{"path", p}}, "path", Vector3()));
	}
	chain.start = McpArgs::Float(spec, "start", chain.path.empty() ? start : chain.path[0].z);
	chain.joints = std::clamp(McpArgs::Int(spec, "joints", 0), 0, 20);
	chain.jointSpacing = McpArgs::Float(spec, "jointSpacing", chain.jointSpacing);
	chain.sideways = std::clamp(McpArgs::Float(spec, "sideways", whole ? 0.35f : chain.sideways), 0.01f, 1.0f);
	chain.blendAbove = McpArgs::Float(spec, "blendAbove", chain.blendAbove);
	chain.blendBelow = McpArgs::Float(spec, "blendBelow", whole ? 0.5f : chain.blendBelow);
	chain.rootLength = chain.strandRootLength = 0.0f;
	if (McpArgs::Has(spec, "rootLength"))
		chain.rootLength = chain.strandRootLength = McpArgs::Float(spec, "rootLength", 0.0f);
	chain.median = McpArgs::Bool(spec, "median", !whole);
	if (const json* fade = McpArgs::Find(spec, "fade")) {
		chain.fadeInner = McpArgs::Float(*fade, "inner", 3.0f);
		chain.fadeOuter = McpArgs::Float(*fade, "outer", 8.5f);
		chain.fadeTop = static_cast<float>(McpArgs::Number(*fade, "top"));
	}
	if (const json* hold = McpArgs::Find(spec, "hold")) {
		if (!OptionalVector(*hold, "center", chain.holdCenter))
			McpArgs::Wrong("hold", "an object with the center [x, y, z] of the tie");
		chain.holdInner = McpArgs::Float(*hold, "inner", 0.6f);
		chain.holdOuter = McpArgs::Float(*hold, "outer", 3.6f);
	}
	chain.clearance = McpArgs::Float(spec, "clearance", hasBody ? 1.2f : 0.0f);
	chain.maxPush = McpArgs::Float(spec, "maxPush", chain.maxPush);
	if (chain.clearance > 0.0f && !hasBody)
		throw McpToolError("Chain '" + chain.name + "' has a clearance, which needs bodyShape.");
	return chain;
}

json StrandJson(const PhysicsStrands::Strand& s, int id, bool hanging) {
	auto point = [](const Vector3& p) { return json::array({RoundTo(p.x, 0.1f), RoundTo(p.y, 0.1f), RoundTo(p.z, 0.1f)}); };
	json j = {{"id", id}, {"vertices", s.vertices.size()}, {"tip", point(s.tip)}, {"mean", point(s.mean)}, {"low", point(s.low)}, {"high", point(s.high)}, {"attached", s.attached}};
	if (hanging) {
		j["strand"] = s.piece;
		j["top"] = RoundTo(s.top, 0.1f);
	}
	if (s.headDistance >= 0.0f) {
		j["headDistance"] = RoundTo(s.headDistance, 0.1f);
		j["tipHeadDistance"] = RoundTo(s.tipHeadDistance, 0.1f);
	}
	return j;
}

// Moves vertices of a shape in the skeleton's space, as one undo step
void MoveVertices(OutfitStudioMcp& mcp, NiShape* shape, const std::vector<Vector3>& moves) {
	OutfitProject& project = mcp.Project();
	std::vector<Vector3> verts;
	project.GetLiveVerts(shape, verts);
	MatTransform toShape = project.GetWorkAnim()->GetTransformGlobalToShape(shape);
	toShape.translation = Vector3();

	UndoStateShape uss;
	uss.shapeName = shape->name.get();
	for (size_t v = 0; v < moves.size() && v < verts.size(); v++) {
		if (moves[v].length() < 1e-4f)
			continue;
		uss.pointStartState[static_cast<int>(v)] = ::Mesh::TransformPosNifToMesh(verts[v]);
		uss.pointEndState[static_cast<int>(v)] = ::Mesh::TransformPosNifToMesh(verts[v] + toShape.ApplyTransform(moves[v]));
	}
	if (uss.pointStartState.empty())
		return;
	UndoStateProject* usp = mcp.Session().Editor().undoHistory.PushState();
	usp->undoType = UndoType::VertexPosition;
	usp->usss.push_back(std::move(uss));
	mcp.Session().ApplyUndoState(usp, false);
}

// make_physics_chains for hair made of strands: each follows the chain it is given to, weighted by where it is
McpToolResult MakeStrandChains(OutfitStudioMcp& mcp, const json& args) {
	OutfitProject& project = mcp.Project();
	AnimInfo* anim = project.GetWorkAnim();
	const std::vector<std::string> shapeNames = RiggedShapes(mcp, args);
	const bool preview = McpArgs::Bool(args, "preview", false);
	const std::string prefix = McpArgs::String(args, "prefix", "");
	if (!preview && prefix.empty())
		McpArgs::Wrong("prefix", "the start of the new bone names, e.g. the name of the hairstyle");
	const std::string anchorName = McpArgs::String(args, "anchorBone", "NPC Head [Head]");
	AnimBone* anchor = mcp.Skeleton().GetBonePtr(anchorName);
	if (!anchor)
		throw McpToolError("The skeleton has no bone '" + anchorName + "'.");
	const Vector3 anchorPos = anchor->xformToGlobal.translation * McpBoneUnits(mcp);

	std::vector<size_t> offsets;
	const std::vector<Vector3> verts = VertsAtRest(mcp, shapeNames, &offsets);
	std::vector<std::pair<int, int>> edges;
	for (size_t i = 0; i < shapeNames.size(); i++) {
		const size_t count = offsets[i + 1] - offsets[i];
		const int first = static_cast<int>(offsets[i]);
		for (auto& t : ShapeTriangles(mcp.Shape(shapeNames[i]))) {
			if (t.p1 >= count || t.p2 >= count || t.p3 >= count)
				continue;
			edges.emplace_back(first + t.p1, first + t.p2);
			edges.emplace_back(first + t.p2, first + t.p3);
			edges.emplace_back(first + t.p3, first + t.p1);
		}
	}

	std::vector<float> headDistance;
	const std::string headName = McpArgs::String(args, "rootShape", "");
	if (!headName.empty()) {
		// Farther away than this hair hangs
		constexpr float SearchRadius = 15.0f;
		for (auto& point : MeshAnalysis::ClosestSurfacePoints(VertsAtRest(mcp, {headName}), ShapeTriangles(mcp.Shape(headName)), verts, SearchRadius))
			headDistance.push_back(point.triangle < 0 ? FLT_MAX : point.distance);
	}

	const float cut = anchorPos.z + McpArgs::Float(args, "hangBelow", 0.7f);
	const float start = anchorPos.z + 4.7f;
	const PhysicsStrands::Mesh mesh = PhysicsStrands::FindStrands(verts, edges, headDistance, cut);

	// The body the strands are moved away from
	const std::string bodyName = McpArgs::String(args, "bodyShape", "");
	std::vector<Vector3> bodyVerts, bodyNormals;
	std::vector<Triangle> bodyTris;
	PhysicsStrands::BodyDistance bodyDistance;
	if (!bodyName.empty()) {
		bodyVerts = VertsAtRest(mcp, {bodyName});
		bodyTris = ShapeTriangles(mcp.Shape(bodyName));
		bodyNormals.resize(bodyVerts.size());
		for (auto& t : bodyTris) {
			const Vector3 n = (bodyVerts[t.p2] - bodyVerts[t.p1]).cross(bodyVerts[t.p3] - bodyVerts[t.p1]);
			for (int p : {t.p1, t.p2, t.p3})
				bodyNormals[p] += n;
		}
		bodyDistance = [&](const std::vector<Vector3>& points, std::vector<float>& distances, std::vector<Vector3>& outward) {
			constexpr float SearchRadius = 8.0f;
			distances.assign(points.size(), SearchRadius);
			outward.assign(points.size(), Vector3());
			const auto closest = MeshAnalysis::ClosestSurfacePoints(bodyVerts, bodyTris, points, SearchRadius);
			for (size_t i = 0; i < points.size(); i++) {
				if (closest[i].triangle < 0)
					continue;
				const Triangle& t = bodyTris[closest[i].triangle];
				const Vector3 at = bodyVerts[t.p1] * closest[i].u + bodyVerts[t.p2] * closest[i].v + bodyVerts[t.p3] * closest[i].w;
				outward[i] = bodyNormals[t.p1] * closest[i].u + bodyNormals[t.p2] * closest[i].v + bodyNormals[t.p3] * closest[i].w;
				outward[i].Normalize();
				distances[i] = (points[i] - at).dot(outward[i]) < 0.0f ? -closest[i].distance : closest[i].distance;
			}
		};
	}

	std::vector<PhysicsStrands::Chain> chains;
	if (const json* given = McpArgs::Find(args, "chains")) {
		if (!given->is_array())
			McpArgs::Wrong("chains", "a list of chains");
		std::set<std::string> names;
		for (auto& spec : *given) {
			chains.push_back(StrandChain(spec, mesh, anchorPos, start, !bodyName.empty()));
			if (!names.insert(chains.back().name).second)
				throw McpToolError("Two chains are named '" + chains.back().name + "'.");
		}
	}
	else {
		chains = PhysicsStrands::PlanLooseHair(mesh, headDistance, anchorPos, start, anchorPos.z - 5.8f);
		for (auto& chain : chains)
			chain.clearance = bodyName.empty() ? 0.0f : 1.2f;
	}

	int maxInfluences = McpArgs::Int(args, "maxInfluences", 0);
	if (maxInfluences <= 0) {
		maxInfluences = McpInfluenceLimit(mcp, mcp.Shape(shapeNames[0]));
		for (auto& name : shapeNames)
			maxInfluences = std::min(maxInfluences, McpInfluenceLimit(mcp, mcp.Shape(name)));
	}
	const PhysicsStrands::Rig rig = PhysicsStrands::MakeRig(mesh, chains, bodyDistance, maxInfluences);

	std::vector<std::vector<std::string>> boneNames;
	std::vector<std::vector<Vector3>> joints;
	McpToolResult result;
	json chainList = json::array();
	for (size_t c = 0; c < chains.size(); c++) {
		const auto& made = rig.chains[c];
		std::vector<std::string> names;
		for (size_t j = 0; j < made.bones.size(); j++)
			names.push_back((prefix.empty() ? "Chain" : prefix) + " " + chains[c].name + " " + std::to_string(j + 1));
		json entry = {{"name", chains[c].name}, {"vertices", made.vertexCount}, {"bones", names}};
		if (made.bones.empty())
			entry["hint"] = "Its strands have too few vertices below the start height for a chain.";
		else {
			const int moving = static_cast<int>(made.joints.size()) - 1;
			const auto s = PhysicsStrands::SuggestSettings(made.length, moving);
			json points = json::array();
			for (auto& j : made.bones)
				points.push_back(McpVector(j));
			entry["joints"] = points;
			entry["length"] = RoundTo(made.length, 0.1f);
			entry["movedOffBody"] = RoundTo(made.moved);
			// As doubles, so they are written to an XML as short as they are here
			auto round = [](float value, double places) { return std::round(value * places) / places; };
			entry["settings"] = {{"mass", round(s.mass, 100.0)},
								 {"inertia", round(s.inertia, 10.0)},
								 {"linearDamping", round(s.linearDamping, 100.0)},
								 {"angularDamping", round(s.angularDamping, 100.0)},
								 {"limits", {round(s.swingX, 1000.0), round(s.swingY, 1000.0), round(s.twist, 1000.0)}}};
		}
		chainList.push_back(entry);
		boneNames.push_back(std::move(names));
		joints.push_back(made.bones);
	}
	result.data["chains"] = chainList;
	size_t onHead = 0;
	for (int c : rig.chain)
		onHead += c < 0;
	result.data["verticesWithoutChain"] = onHead;
	if (headName.empty())
		result.data["hint"] = "Without rootShape (a head mesh) it isn't known which strands start on the head, so none keep their roots there.";

	if (preview) {
		const int minVertices = McpArgs::Int(args, "minVertices", 30);
		const size_t most = static_cast<size_t>(std::max(1, McpArgs::Int(args, "maxStrands", 150)));
		size_t left = 0;
		auto list = [&](const std::vector<PhysicsStrands::Strand>& strands, bool hanging) {
			json entries = json::array();
			for (size_t s = 0; s < strands.size(); s++) {
				if (static_cast<int>(strands[s].vertices.size()) < minVertices || entries.size() >= most) {
					left++;
					continue;
				}
				json entry = StrandJson(strands[s], static_cast<int>(s), hanging);
				const int c = rig.chain[strands[s].vertices[0]];
				if (c >= 0)
					entry["chain"] = chains[c].name;
				entries.push_back(entry);
			}
			return entries;
		};
		result.data["strands"] = list(mesh.strands, false);
		result.data["hanging"] = list(mesh.hanging, true);
		result.data["strandsNotListed"] = left;
		result.data["preview"] = true;
		return result;
	}
	if (std::all_of(joints.begin(), joints.end(), [](const std::vector<Vector3>& j) { return j.empty(); }))
		return result;

	// Everything that can fail on the project's state comes before the first change
	const bool moves = std::any_of(rig.offsets.begin(), rig.offsets.end(), [](const Vector3& o) { return o.length() > 1e-4f; });
	if (moves) {
		mcp.CheckPositionEdit();
		if (mcp.Session().Editor().bEditSlider)
			throw McpToolError("Strands are moved off the body in the base shape, which a slider in edit mode would be saved into. Leave it with set_slider_edit first.");
		if (project.bPose)
			throw McpToolError("Strands are moved off the body in the unposed shape. Clear the preview pose first.");
	}
	const std::vector<std::string> oldBones = RemoveOldChains(mcp, args, prefix);
	if (!oldBones.empty())
		result.data["replacedBones"] = oldBones;
	AddChainBones(mcp, anchorName, boneNames, joints, shapeNames);

	std::vector<std::string> chainBones;
	for (auto& names : boneNames)
		chainBones.insert(chainBones.end(), names.begin(), names.end());

	// A chained strand follows the head and its chain only. What it had of other bones (the spine beside the neck)
	// would hold it back.
	size_t changed = 0;
	for (size_t i = 0; i < shapeNames.size(); i++) {
		const std::string& name = shapeNames[i];
		const size_t count = offsets[i + 1] - offsets[i];
		std::vector<std::string> own;
		if (auto it = anim->shapeBones.find(name); it != anim->shapeBones.end())
			own = it->second;
		if (std::find(own.begin(), own.end(), anchorName) == own.end())
			own.push_back(anchorName);
		std::map<std::string, std::unordered_map<uint16_t, float>> changes;
		for (size_t v = 0; v < count; v++) {
			const auto& w = rig.weights[offsets[i] + v];
			if (w.bones.empty() && rig.chain[offsets[i] + v] < 0)
				continue;
			const uint16_t index = static_cast<uint16_t>(v);
			std::map<std::string, float> target;
			target[anchorName] = w.keep;
			for (auto& b : w.bones)
				target[chainBones[b.first]] += b.second;
			for (auto& bone : own)
				target.emplace(bone, 0.0f);
			for (auto& t : target) {
				float before = 0.0f;
				if (auto weights = anim->GetWeightsPtr(name, t.first))
					if (auto it = weights->find(index); it != weights->end())
						before = it->second;
				if (std::fabs(before - t.second) > 1e-6f)
					changes[t.first][index] = t.second;
			}
		}
		changed += McpApplyWeights(mcp, mcp.Shape(name), changes);

		// The roots carry no weights, but the chains hang on them: give the shapes the bones, so they are saved
		for (auto& names : boneNames)
			if (!names.empty() && anim->GetShapeBoneIndex(name, names[0]) < 0)
				anim->AddShapeBone(name, names[0]);
	}
	result.data["changedWeights"] = changed;

	if (moves)
		for (size_t i = 0; i < shapeNames.size(); i++)
			MoveVertices(mcp, mcp.Shape(shapeNames[i]), std::vector<Vector3>(rig.offsets.begin() + offsets[i], rig.offsets.begin() + offsets[i + 1]));

	mcp.Session().UpdateAnimationGUI();
	return result;
}

// The chains of the project's custom bones with names starting with prefix: from each bone whose parent isn't one of them
// down to the end, following the only child
std::vector<std::vector<std::string>> ChainsFromPrefix(AnimSkeleton& skeleton, AnimInfo* anim, const std::string& prefix) {
	// Only bones a shape of the project has: the skeleton keeps custom bones of files loaded before
	std::set<std::string> used;
	for (auto& sb : anim->shapeBones)
		used.insert(sb.second.begin(), sb.second.end());
	std::vector<std::string> bones;
	for (auto& b : PrefixBones(skeleton, prefix))
		if (used.count(b))
			bones.push_back(b);
	std::set<std::string> set(bones.begin(), bones.end());
	std::map<std::string, std::vector<std::string>> children;
	std::vector<std::string> roots;
	for (auto& b : bones) {
		AnimBone* bone = skeleton.GetBonePtr(b);
		if (bone->parent && set.count(bone->parent->boneName))
			children[bone->parent->boneName].push_back(b);
		else
			roots.push_back(b);
	}
	std::vector<std::vector<std::string>> chains;
	for (auto& root : roots) {
		std::vector<std::string> chain{root};
		while (children[chain.back()].size() == 1)
			chain.push_back(children[chain.back()][0]);
		chains.push_back(std::move(chain));
	}
	return chains;
}

// Child element of an XML element, made when it isn't there
tinyxml2::XMLElement* XmlChild(tinyxml2::XMLElement* parent, const char* name) {
	tinyxml2::XMLElement* child = parent->FirstChildElement(name);
	return child ? child : parent->InsertNewChildElement(name);
}

// Writes what a <bone-default> or <generic-constraint-default> leaves out of the values that other chains' settings change.
// SMP starts each from the one before it in the file, so it would take theirs instead of the template's.
void CompleteDefaults(tinyxml2::XMLElement* element, const std::vector<tinyxml2::XMLElement*>& templates, size_t profile, const std::vector<const char*>& names) {
	static const std::map<std::string, float> smpLimits = {{"angularLowerLimit", 1.0f}, {"angularUpperLimit", -1.0f}}; // Free
	for (const char* name : names) {
		if (element->FirstChildElement(name))
			continue;
		const tinyxml2::XMLElement* source = nullptr;
		for (size_t t = 0; t <= profile && t < templates.size(); t++)
			if (auto* given = templates[t]->FirstChildElement(name))
				source = given;
		if (source) {
			element->InsertEndChild(source->DeepClone(element->GetDocument()));
			continue;
		}
		tinyxml2::XMLElement* made = element->InsertNewChildElement(name);
		const auto limit = smpLimits.find(name);
		const float value = limit != smpLimits.end() ? limit->second : 0.0f;
		if (limit != smpLimits.end() || std::string(name) == "inertia")
			for (const char* axis : {"x", "y", "z"})
				made->SetAttribute(axis, value);
		else
			made->SetText(value);
	}
}

// A number as short as it can be written without losing anything, 0.53 and not 0.52999997
std::string XmlNumber(double value) {
	return json(value).dump();
}

// Reads a number like SMP, with a decimal point or comma. tinyxml2 goes by the language of the UI.
bool ReadXmlNumber(const char* text, double& value) {
	if (!text)
		return false;
	std::string s = TrimString(text);
	std::replace(s.begin(), s.end(), ',', '.');
	if (!s.empty() && s[0] == '+')
		s.erase(0, 1);
	return std::from_chars(s.data(), s.data() + s.size(), value).ec == std::errc();
}

void SetXmlVector(tinyxml2::XMLElement* element, double x, double y, double z) {
	element->SetAttribute("x", XmlNumber(x).c_str());
	element->SetAttribute("y", XmlNumber(y).c_str());
	element->SetAttribute("z", XmlNumber(z).c_str());
}

// Settings of a chain on top of its profile's <bone-default> or <generic-constraint-default>, as make_physics_chains
// suggests them
void ApplyChainSettings(const json& settings, tinyxml2::XMLElement* bone, tinyxml2::XMLElement* constraint) {
	if (!settings.is_object())
		return;
	static const std::set<std::string> known = {"mass", "inertia", "linearDamping", "angularDamping", "limits"};
	for (auto& item : settings.items())
		if (!known.count(item.key()))
			throw McpToolError("The settings of a chain have no '" + item.key() + "'. They take mass, inertia, linearDamping, angularDamping and limits.");
	if (bone) {
		for (const char* name : {"mass", "linearDamping", "angularDamping"})
			if (McpArgs::Has(settings, name))
				XmlChild(bone, name)->SetText(XmlNumber(McpArgs::Number(settings, name)).c_str());
		if (McpArgs::Has(settings, "inertia")) {
			const double inertia = McpArgs::Number(settings, "inertia");
			SetXmlVector(XmlChild(bone, "inertia"), inertia, inertia, inertia);
		}
	}
	if (constraint && McpArgs::Has(settings, "limits")) {
		VectorArg(settings, "limits", Vector3()); // Throws when it isn't one
		const json& limits = settings["limits"];
		const double x = limits[0].get<double>(), y = limits[1].get<double>(), z = limits[2].get<double>();
		SetXmlVector(XmlChild(constraint, "angularLowerLimit"), -x, -y, -z);
		SetXmlVector(XmlChild(constraint, "angularUpperLimit"), x, y, z);
	}
}

McpToolResult WritePhysicsXml(OutfitStudioMcp& mcp, const json& args) {
	using namespace tinyxml2;
	OutfitProject& project = mcp.Project();
	AnimInfo* anim = project.GetWorkAnim();

	const std::string path = McpFilePath(McpArgs::String(args, "path"));
	McpCheckOverwrite(path, args);

	XMLDocument templ;
	const std::string templatePath = McpFilePath(McpArgs::String(args, "template"));
	if (templ.LoadFile(templatePath.c_str()) != XML_SUCCESS || !templ.FirstChildElement("system"))
		throw McpToolError("Can't read the template XML '" + templatePath + "'.");
	XMLElement* templSystem = templ.FirstChildElement("system");
	std::vector<XMLElement*> boneDefaults, constraintDefaults;
	XMLElement* vertexShapeTemplate = nullptr;
	std::map<std::string, XMLElement*> triangleShapes;
	XMLElement* firstTriangleShape = nullptr;
	for (XMLElement* e = templSystem->FirstChildElement(); e; e = e->NextSiblingElement()) {
		const std::string tag = e->Name();
		if (tag == "bone-default" && !e->Attribute("name"))
			boneDefaults.push_back(e);
		else if (tag == "generic-constraint-default" && !e->Attribute("name"))
			constraintDefaults.push_back(e);
		else if (tag == "per-vertex-shape" && !vertexShapeTemplate)
			vertexShapeTemplate = e;
		else if (tag == "per-triangle-shape" && e->Attribute("name")) {
			triangleShapes[e->Attribute("name")] = e;
			if (!firstTriangleShape)
				firstTriangleShape = e;
		}
	}
	if (boneDefaults.empty() || constraintDefaults.empty())
		throw McpToolError("The template has no <bone-default> or <generic-constraint-default>.");

	// Chains: given, or found by bone name prefix
	struct ChainSpec {
		std::vector<std::string> bones;
		size_t profile = 0;
		json settings;
	};
	std::vector<ChainSpec> chains;
	if (const json* given = McpArgs::Find(args, "chains")) {
		if (!given->is_array())
			McpArgs::Wrong("chains", "a list of {bones, profile}");
		for (auto& c : *given) {
			ChainSpec spec;
			spec.bones = McpArgs::Strings(c, "bones");
			spec.profile = size_t(std::max(0, McpArgs::Int(c, "profile", 0)));
			if (const json* settings = McpArgs::Find(c, "settings")) {
				if (!settings->is_object())
					McpArgs::Wrong("settings", "an object");
				spec.settings = *settings;
			}
			if (spec.bones.size() < 2)
				throw McpToolError("A chain needs a root and at least one bone that moves.");
			chains.push_back(std::move(spec));
		}
	}
	for (auto& prefix : McpArgs::Strings(args, "prefixes")) {
		for (auto& bones : ChainsFromPrefix(mcp.Skeleton(), anim, prefix)) {
			if (bones.size() < 2)
				continue;
			ChainSpec spec;
			spec.bones = bones;
			chains.push_back(std::move(spec));
		}
	}
	if (chains.empty())
		throw McpToolError("No chains: give chains or prefixes of chain bones.");

	// Profiles of individual chains by their root bone
	if (const json* profiles = McpArgs::Find(args, "profiles"))
		for (auto& c : chains)
			if (profiles->is_object() && profiles->contains(c.bones[0]) && (*profiles)[c.bones[0]].is_number_integer())
				c.profile = size_t(std::max(0, (*profiles)[c.bones[0]].get<int>()));

	const size_t profileCount = std::min(boneDefaults.size(), constraintDefaults.size());
	for (auto& c : chains)
		if (c.profile >= profileCount)
			throw McpToolError("Chain '" + c.bones[0] + "' uses profile " + std::to_string(c.profile) + ", but the template has profiles 0 to " +
							   std::to_string(profileCount - 1) + " (pairs of <bone-default> and <generic-constraint-default>).");

	std::set<std::string> dynamicBones;
	for (auto& c : chains)
		for (size_t i = 1; i < c.bones.size(); i++)
			dynamicBones.insert(c.bones[i]);

	// Shapes the hair is in: given, or the outfit shapes weighted to a chain bone. Their other bones are
	// declared without mass, so they follow the skeleton.
	std::vector<std::string> vertexShapes = McpArgs::Strings(args, "perVertexShapes");
	std::vector<std::string> kinematic;
	auto addKinematic = [&](const std::string& bone) {
		if (!dynamicBones.count(bone) && std::find(kinematic.begin(), kinematic.end(), bone) == kinematic.end())
			kinematic.push_back(bone);
	};
	for (auto& c : chains)
		addKinematic(c.bones[0]);
	std::vector<std::string> loadedShapes;
	for (auto* shape : project.GetWorkNif()->GetShapes()) {
		auto it = anim->shapeBones.find(shape->name.get());
		if (it == anim->shapeBones.end())
			continue;
		bool chained = std::any_of(it->second.begin(), it->second.end(), [&](const std::string& b) { return dynamicBones.count(b) > 0; });
		if (!chained)
			continue;
		loadedShapes.push_back(shape->name.get());
		for (auto& b : it->second)
			addKinematic(b);
	}
	if (vertexShapes.empty())
		vertexShapes = loadedShapes;
	for (auto& b : McpArgs::Strings(args, "kinematicBones"))
		addKinematic(b);

	XMLDocument doc;
	doc.InsertEndChild(doc.NewDeclaration("xml version=\"1.0\" encoding=\"UTF-8\""));
	XMLElement* system = doc.NewElement("system");
	system->SetAttribute("xmlns:xsi", "http://www.w3.org/2001/XMLSchema-instance");
	system->SetAttribute("xsi:noNamespaceSchemaLocation", "description.xsd");
	doc.InsertEndChild(system);

	// Colliders go last, after every bone is declared: SMP gives a shape all bones it is weighted to, and
	// declarations after it would be skipped. Their bones are declared without mass first, those of loaded
	// colliders here, others with kinematicBones.
	std::vector<XMLElement*> colliderElements;
	json colliders = json::array();
	if (const json* given = McpArgs::Find(args, "perTriangleShapes")) {
		if (!given->is_array())
			McpArgs::Wrong("perTriangleShapes", "a list of names or {name, like}");
		for (auto& entry : *given) {
			std::string name = entry.is_string() ? entry.get<std::string>() : McpArgs::String(entry, "name");
			std::string like = entry.is_object() ? McpArgs::String(entry, "like", name) : name;
			XMLElement* source = triangleShapes.count(like) ? triangleShapes[like] : firstTriangleShape;
			if (!source)
				throw McpToolError("The template has no <per-triangle-shape> to copy for '" + name + "'.");
			XMLElement* copy = source->DeepClone(&doc)->ToElement();
			copy->SetAttribute("name", name.c_str());
			if (entry.is_object())
				for (const char* value : {"margin", "penetration"})
					if (McpArgs::Has(entry, value))
						XmlChild(copy, value)->SetText(XmlNumber(McpArgs::Number(entry, value)).c_str());
			// SMP also reads the misspelled name, which would count instead when it comes later
			if (entry.is_object() && McpArgs::Has(entry, "penetration"))
				if (XMLElement* misspelled = copy->FirstChildElement("prenetration"))
					copy->DeleteChild(misspelled);
			colliderElements.push_back(copy);
			colliders.push_back(name);
			auto it = anim->shapeBones.find(name);
			if (it != anim->shapeBones.end())
				for (auto& b : it->second)
					addKinematic(b);
		}
	}

	for (auto& b : kinematic) {
		XMLElement* bone = doc.NewElement("bone");
		bone->SetAttribute("name", b.c_str());
		system->InsertEndChild(bone);
	}

	// Chains with the same profile and settings share their defaults
	std::set<std::pair<size_t, std::string>> profilesUsed;
	auto profileOf = [](const ChainSpec& c) { return std::make_pair(c.profile, c.settings.is_object() ? c.settings.dump() : std::string()); };
	auto settingsOf = [](const std::pair<size_t, std::string>& p) { return p.second.empty() ? json() : json::parse(p.second); };
	std::vector<const char*> changedBone, changedConstraint;
	for (const char* name : {"mass", "inertia", "linearDamping", "angularDamping"})
		if (std::any_of(chains.begin(), chains.end(), [name](const ChainSpec& c) { return c.settings.is_object() && c.settings.contains(name); }))
			changedBone.push_back(name);
	if (std::any_of(chains.begin(), chains.end(), [](const ChainSpec& c) { return c.settings.is_object() && c.settings.contains("limits"); }))
		changedConstraint = {"angularLowerLimit", "angularUpperLimit"};
	for (auto& c : chains)
		profilesUsed.insert(profileOf(c));
	for (auto& p : profilesUsed) {
		XMLElement* defaults = boneDefaults[std::min(p.first, boneDefaults.size() - 1)]->DeepClone(&doc)->ToElement();
		ApplyChainSettings(settingsOf(p), defaults, nullptr);
		CompleteDefaults(defaults, boneDefaults, p.first, changedBone);
		system->InsertEndChild(defaults);
		for (auto& c : chains) {
			if (profileOf(c) != p)
				continue;
			for (size_t i = 1; i < c.bones.size(); i++) {
				XMLElement* bone = doc.NewElement("bone");
				bone->SetAttribute("name", c.bones[i].c_str());
				system->InsertEndChild(bone);
			}
		}
	}
	// With alignFrames, each joint's constraint frame is turned so its -Z runs along the part of the strand the joint
	// moves (to the next joint, or from the joint above at the tip): the template's limits are meant for hair hanging
	// straight down, where Z is the twist around the strand and X and Y swing it. Unturned, a ponytail sticking out
	// backwards would swing sideways with the twist limits.
	const bool alignFrames = McpArgs::Bool(args, "alignFrames", false);
	AnimSkeleton& skeleton = mcp.Skeleton();
	auto bonePos = [&](const std::string& name, bool& ok) {
		AnimBone* bone = skeleton.GetBonePtr(name);
		ok = bone != nullptr;
		return bone ? bone->xformToGlobal.translation : Vector3();
	};
	auto frameFor = [&](const std::vector<std::string>& bones, size_t i, XMLElement* constraint) {
		bool ok1 = false, ok2 = false;
		Vector3 from, to;
		if (i + 1 < bones.size()) {
			from = bonePos(bones[i], ok1);
			to = bonePos(bones[i + 1], ok2);
		}
		else {
			from = bonePos(bones[i - 1], ok1);
			to = bonePos(bones[i], ok2);
		}
		Vector3 d = to - from;
		if (!ok1 || !ok2 || d.length() < 1e-4f)
			return;
		d.Normalize();
		// Shortest turn from straight down to d, in the joint's own space (its rotation is the parent's, the
		// identity for chains from make_physics_chains)
		AnimBone* bone = skeleton.GetBonePtr(bones[i]);
		Matrix3 toLocal = bone->xformToGlobal.rotation.Transpose();
		d = toLocal * d;
		const Vector3 down(0.0f, 0.0f, -1.0f);
		Vector3 axis = down.cross(d);
		const float cosA = std::clamp(down.dot(d), -1.0f, 1.0f);
		float qx = 0.0f, qy = 0.0f, qz = 0.0f, qw = 1.0f;
		if (axis.length() < 1e-5f) {
			if (cosA < 0.0f) {
				qx = 1.0f;
				qw = 0.0f;
			}
		}
		else {
			axis.Normalize();
			const float half = std::acos(cosA) * 0.5f;
			qx = axis.x * std::sin(half);
			qy = axis.y * std::sin(half);
			qz = axis.z * std::sin(half);
			qw = std::cos(half);
		}
		XMLElement* frame = constraint->InsertNewChildElement("frameInA");
		XMLElement* basis = frame->InsertNewChildElement("basis");
		basis->SetAttribute("x", qx);
		basis->SetAttribute("y", qy);
		basis->SetAttribute("z", qz);
		basis->SetAttribute("w", qw);
		XMLElement* origin = frame->InsertNewChildElement("origin");
		origin->SetAttribute("x", 0);
		origin->SetAttribute("y", 0);
		origin->SetAttribute("z", 0);
	};

	for (auto& p : profilesUsed) {
		XMLElement* defaults = constraintDefaults[std::min(p.first, constraintDefaults.size() - 1)]->DeepClone(&doc)->ToElement();
		ApplyChainSettings(settingsOf(p), nullptr, defaults);
		CompleteDefaults(defaults, constraintDefaults, p.first, changedConstraint);
		system->InsertEndChild(defaults);
		XMLElement* group = doc.NewElement("constraint-group");
		for (auto& c : chains) {
			if (profileOf(c) != p)
				continue;
			for (size_t i = 1; i < c.bones.size(); i++) {
				XMLElement* constraint = doc.NewElement("generic-constraint");
				constraint->SetAttribute("bodyA", c.bones[i].c_str());
				constraint->SetAttribute("bodyB", c.bones[i - 1].c_str());
				if (alignFrames)
					frameFor(c.bones, i, constraint);
				group->InsertEndChild(constraint);
			}
		}
		system->InsertEndChild(group);
	}

	for (auto& name : vertexShapes) {
		XMLElement* shape;
		if (vertexShapeTemplate)
			shape = vertexShapeTemplate->DeepClone(&doc)->ToElement();
		else {
			shape = doc.NewElement("per-vertex-shape");
			shape->InsertNewChildElement("margin")->SetText("0");
			shape->InsertNewChildElement("shared")->SetText("internal");
			shape->InsertNewChildElement("tag")->SetText("hair");
		}
		shape->SetAttribute("name", name.c_str());
		system->InsertEndChild(shape);
	}
	for (XMLElement* collider : colliderElements)
		system->InsertEndChild(collider);

	XMLPrinter printer;
	doc.Print(&printer);
	std::string text = printer.CStr();
	// tinyxml2 indents with 4 spaces; the game's files use tabs
	std::string out;
	std::istringstream lines(text);
	for (std::string line; std::getline(lines, line);) {
		size_t spaces = 0;
		while (spaces < line.size() && line[spaces] == ' ')
			spaces++;
		out += std::string(spaces / 4, '\t') + line.substr(spaces) + "\n";
	}
	std::ofstream file(path, std::ios::binary);
	if (!file)
		throw McpToolError("Can't write '" + path + "'.");
	file << out;

	McpToolResult result;
	json chainList = json::array();
	for (auto& c : chains)
		chainList.push_back({{"bones", c.bones}, {"profile", c.profile}});
	result.data["path"] = path;
	result.data["chains"] = chainList;
	result.data["kinematicBones"] = kinematic;
	result.data["perVertexShapes"] = vertexShapes;
	result.data["perTriangleShapes"] = colliders;
	return result;
}

// Plays the motions of args on a run and returns the whole report
json RunMotions(OutfitStudioMcp& mcp, const json& args, McpPhysicsRun& run, float fps) {
	run.LoadMotions(McpArgs::Strings(args, "motions"), args);

	Physics::MotionTestInput input;
	input.nif = mcp.Project().GetWorkNif();
	input.anim = mcp.Project().GetWorkAnim();
	input.fps = std::clamp(fps, 20.0f, 240.0f);
	input.verts = run.verts;
	for (auto& name : McpArgs::Strings(args, "colliders"))
		input.colliders.push_back(mcp.Shape(name));
	for (auto& name : run.controller.AffectedShapes())
		input.shapes.push_back(mcp.Shape(name));
	return Physics::RunMotionTest(run.controller, run.script, input);
}

// The settings a variant of simulate_physics changes in the physics XML. outColliders gets the names of its margins that
// the XML has a collider for.
std::string EditVariantXml(const std::string& text, const json& variant, std::set<std::string>& outColliders) {
	using namespace tinyxml2;
	XMLDocument doc;
	if (doc.Parse(text.c_str(), text.size()) != XML_SUCCESS)
		return text;

	const bool scaleLimits = McpArgs::Has(variant, "limits");
	const double limits = scaleLimits ? McpArgs::Number(variant, "limits") : 1.0;
	const json* margins = McpArgs::Find(variant, "margins");
	std::function<void(XMLElement*)> edit = [&](XMLElement* element) {
		const std::string tag = element->Name();
		if (tag == "angularLowerLimit" || tag == "angularUpperLimit") {
			double value = 0.0;
			for (const char* axis : {"x", "y", "z"})
				if (scaleLimits && ReadXmlNumber(element->Attribute(axis), value))
					element->SetAttribute(axis, XmlNumber(value * limits).c_str());
		}
		else if (tag == "bone-default" || (tag == "bone" && element->FirstChildElement())) {
			// Also where the XML leaves it at the default
			for (const char* name : {"linearDamping", "angularDamping"})
				if (McpArgs::Has(variant, name))
					XmlChild(element, name)->SetText(XmlNumber(McpArgs::Number(variant, name)).c_str());
		}
		else if (tag == "per-triangle-shape" && margins) {
			const std::string name = element->Attribute("name") ? element->Attribute("name") : "";
			if (margins->is_number())
				XmlChild(element, "margin")->SetText(XmlNumber(margins->get<double>()).c_str());
			else
				for (auto& item : margins->items())
					if (StringsEqualInsens(item.key().c_str(), name.c_str())) { // Like SMP
						XmlChild(element, "margin")->SetText(XmlNumber(item.value().get<double>()).c_str());
						outColliders.insert(item.key());
					}
		}
		for (XMLElement* child = element->FirstChildElement(); child; child = child->NextSiblingElement())
			edit(child);
	};
	if (XMLElement* system = doc.RootElement())
		edit(system);
	XMLPrinter printer;
	doc.Print(&printer);
	return printer.CStr();
}

// The numbers of a motion report that tell variants apart: per motion over all bones, longer chain parts counting more
json MotionSummary(const json& report) {
	const json& bones = report["bones"];
	json motions = json::array();
	double turn = 0.0;
	double drift = 0.0;
	std::string driftBone;
	json invalid = json::array();
	for (size_t m = 0; m < report["motions"].size(); m++) {
		json entry = report["motions"][m];
		entry.erase("seconds");
		double chatter = 0.0, swing = 0.0, limit = 0.0, total = 0.0;
		for (auto& bone : bones.items()) {
			const json& b = bone.value()["motions"][m];
			const double reach = std::max(0.1, bone.value()["reach"].get<double>());
			chatter = std::max(chatter, b["chatter"].get<double>());
			swing += b["swing"].get<double>() * reach;
			limit += b["limit"].get<double>() * reach;
			total += reach;
		}
		entry["chatter"] = chatter;
		entry["swing"] = total > 0.0 ? std::round(swing / total * 10.0) / 10.0 : 0.0;
		entry["limit"] = total > 0.0 ? std::round(limit / total * 100.0) / 100.0 : 0.0;
		motions.push_back(entry);
	}
	for (auto& bone : bones.items()) {
		if (bone.value().contains("invalid"))
			invalid.push_back(bone.key());
		for (auto& m : bone.value()["motions"])
			turn = std::max(turn, m["turn"].get<double>());
		const json& list = bone.value()["motions"];
		if (!list.empty() && list.back()["drift"].get<double>() > drift) {
			drift = list.back()["drift"].get<double>();
			driftBone = bone.key();
		}
	}
	json summary = {{"motions", motions}, {"turn", turn}, {"drift", drift}};
	if (!driftBone.empty())
		summary["driftBone"] = driftBone;
	if (!invalid.empty())
		summary["invalid"] = invalid;
	return summary;
}

// simulate_physics with variants: the same motions for each, with other settings, frame rates or bodies
McpToolResult SimulateVariants(OutfitStudioMcp& mcp, const json& args, McpPoseScope& pose) {
	const json& variants = *McpArgs::Find(args, "variants");
	if (!variants.is_array() || variants.empty())
		McpArgs::Wrong("variants", "a list of variants, each an object");
	if (McpArgs::Strings(args, "motions").empty())
		throw McpToolError("variants need motions, e.g. [\"rest\", \"head\", \"turn\", \"run\", \"rest\"].");
	static const std::set<std::string> known = {"name", "xml", "limits", "margins", "linearDamping", "angularDamping", "fps", "bodyFile", "sliderValues", "preset", "presetWeight"};
	for (auto& variant : variants) {
		if (!variant.is_object())
			McpArgs::Wrong("variants", "a list of variants, each an object");
		for (auto& item : variant.items())
			if (!known.count(item.key()))
				throw McpToolError("A variant has no '" + item.key() + "'.");
		if (const json* margins = McpArgs::Find(variant, "margins"))
			if (!margins->is_number() && (!margins->is_object() || std::any_of(margins->begin(), margins->end(), [](const json& m) { return !m.is_number(); })))
				McpArgs::Wrong("margins", "a number, or an object of numbers by collider name");
	}

	McpToolResult result;
	json list = json::array();
	for (size_t i = 0; i < variants.size(); i++) {
		const json& variant = variants[i];
		json entry = {{"name", McpArgs::String(variant, "name", "variant " + std::to_string(i + 1))}};

		McpSliderValueScope sliders(mcp.Project());
		if (McpHasSliderValuesArg(variant)) {
			sliders.Zero();
			sliders.Set(McpSliderValuesArg(mcp, variant));
		}
		pose.Set("none");
		const std::string xml = McpArgs::String(variant, "xml", McpArgs::String(args, "xml", ""));
		std::set<std::string> colliders;
		McpPhysicsRun run(mcp, xml.empty() ? "" : McpFilePath(xml), [&](const std::string& text) { return EditVariantXml(text, variant, colliders); });
		if (const json* margins = McpArgs::Find(variant, "margins"); margins && margins->is_object())
			for (auto& item : margins->items())
				if (!colliders.count(item.key()))
					throw McpToolError("No physics XML has a <per-triangle-shape> named '" + item.key() + "' to set the margin of.");
		if (McpArgs::Has(variant, "bodyFile"))
			entry["bodyShapes"] = run.UseShapesOf(McpFilePath(McpArgs::String(variant, "bodyFile")));
		if (!run.warnings.empty())
			entry["warnings"] = run.warnings;
		if (run.systems == 0) {
			entry["hint"] = "Nothing to simulate: no physics XML is linked or found.";
			list.push_back(entry);
			continue;
		}
		entry.update(MotionSummary(RunMotions(mcp, args, run, McpArgs::Float(variant, "fps", McpArgs::Float(args, "fps", 60.0f)))));
		list.push_back(entry);
	}
	result.data["variants"] = list;
	return result;
}

// What simulate_physics does with motions: plays them and reports how the bones and the mesh behave in each
McpToolResult SimulateMotions(OutfitStudioMcp& mcp, const json& args, McpPhysicsRun& run) {
	json report = RunMotions(mcp, args, run, McpArgs::Float(args, "fps", 60.0f));

	McpToolResult result;
	result.data["fps"] = report["fps"];
	result.data["motions"] = report["motions"];
	result.data["stretchedBetween"] = report["stretchedBetween"];

	// The bones that shake the most come first, after those the simulation lost
	std::vector<std::pair<double, std::string>> order;
	for (auto& bone : report["bones"].items()) {
		double worst = 0.0;
		for (auto& m : bone.value()["motions"])
			worst = std::max(worst, m["chatter"].get<double>());
		if (bone.value().contains("invalid"))
			worst = std::numeric_limits<double>::infinity();
		order.emplace_back(worst, bone.key());
	}
	std::sort(order.rbegin(), order.rend());
	json bones = json::array();
	const size_t limit = size_t(std::max(1, McpArgs::Int(args, "maxBones", 40)));
	for (size_t i = 0; i < order.size() && i < limit; i++) {
		json bone = {{"bone", order[i].second}};
		bone.update(report["bones"][order[i].second]);
		bones.push_back(bone);
	}
	result.data["simulatedBones"] = order.size();
	result.data["bones"] = bones;
	return result;
}

McpToolResult SimulatePhysics(OutfitStudioMcp& mcp, const json& args) {
	AnimSkeleton& skeleton = mcp.Skeleton();

	const std::string xmlOverride = McpArgs::String(args, "xml", "");
	McpPoseScope pose(mcp);
	pose.Set("none");
	if (McpArgs::Has(args, "variants"))
		return SimulateVariants(mcp, args, pose);

	McpPhysicsRun run(mcp, xmlOverride.empty() ? "" : McpFilePath(xmlOverride));
	Physics::Controller& controller = run.controller;
	if (run.systems > 0 && !McpArgs::Strings(args, "motions").empty()) {
		McpToolResult motions = SimulateMotions(mcp, args, run);
		motions.data["systems"] = run.systems;
		if (!run.warnings.empty())
			motions.data["warnings"] = run.warnings;
		return motions;
	}

	McpToolResult result;
	result.data["systems"] = run.systems;
	if (!run.warnings.empty())
		result.data["warnings"] = run.warnings;
	if (run.systems == 0) {
		result.data["hint"] = "Nothing to simulate: no physics XML is linked or found (pass xml), or physics isn't available in this build.";
		return result;
	}
	controller.ResetDynamics();

	const float settle = std::clamp(McpArgs::Float(args, "settle", 2.0f), 0.0f, 30.0f);
	const float duration = std::clamp(McpArgs::Float(args, "duration", 3.0f), 0.0f, 60.0f);
	const float turnDegrees = McpArgs::Float(args, "turnDegrees", 70.0f);
	const float turnPeriod = std::max(0.2f, McpArgs::Float(args, "turnPeriod", 1.2f));
	const float settleAfter = std::clamp(McpArgs::Float(args, "settleAfter", 2.0f), 0.0f, 30.0f);
	const float units = McpBoneUnits(mcp);
	constexpr float Tick = 1.0f / 60.0f;

	struct BoneTrack {
		Vector3 rest;
		float restLength = 0.0f; // to the parent
		float reach = 0.0f;		 // to the first bone up the chain that the simulation doesn't move
		std::string parent;
		float maxMove = 0.0f;
		float maxStretch = 0.0f;
		float settled = 0.0f;
		Vector3 settledPos;
		float final = 0.0f;
		float returned = 0.0f; // from where it settled at first to where it settled after the motion
		float drop = 0.0f;
		bool invalid = false;
		// In the last second of each settle phase: how much the bone's velocity changes from frame to frame (summed per
		// second), the shaking without the slow swing of a strand still settling. In the first, from its rest pose, a
		// bone that shakes jitters (e.g. pushed by a collider it rests in and pulled back by its constraint). And the
		// path length in the second, after the motion: still swinging (little damping).
		Vector3 lastPos, lastStep;
		int known = 0;
		float shake[2] = {0.0f, 0.0f};
		float path[2] = {0.0f, 0.0f};
	};
	std::map<std::string, BoneTrack> tracks;

	auto positionOf = [&](const std::string& name, bool& known) {
		auto& overrides = controller.PoseOverrides();
		auto it = overrides.find(name);
		known = true;
		if (it != overrides.end())
			return it->second.translation * units;
		AnimBone* bone = skeleton.GetBonePtr(name);
		if (!bone) {
			known = false;
			return Vector3();
		}
		return bone->xformPoseToGlobal.translation * units;
	};

	auto measure = [&](int phase) {
		for (auto& o : controller.PoseOverrides()) {
			BoneTrack& t = tracks[o.first];
			if (t.parent.empty() && t.restLength == 0.0f) {
				AnimBone* bone = skeleton.GetBonePtr(o.first);
				if (bone) {
					t.rest = bone->xformPoseToGlobal.translation * units;
					if (bone->parent) {
						t.parent = bone->parent->boneName;
						t.restLength = t.rest.DistanceTo(bone->parent->xformPoseToGlobal.translation * units);
					}
					AnimBone* fixed = bone->parent;
					while (fixed && controller.PoseOverrides().count(fixed->boneName))
						fixed = fixed->parent;
					if (fixed)
						t.reach = t.rest.DistanceTo(fixed->xformPoseToGlobal.translation * units);
				}
			}
			Vector3 p = o.second.translation * units;
			if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
				t.invalid = true;
				continue;
			}
			const float move = p.DistanceTo(t.rest);
			t.maxMove = std::max(t.maxMove, move);
			if (phase >= 3) {
				const Vector3 step = p - t.lastPos;
				if (t.known >= 1)
					t.path[phase - 3] += step.length();
				if (t.known >= 2)
					t.shake[phase - 3] += (step - t.lastStep).length();
				t.lastPos = p;
				t.lastStep = step;
				t.known++;
				continue;
			}
			if (!t.parent.empty() && t.restLength > 0.01f) {
				bool known = false;
				Vector3 pp = positionOf(t.parent, known);
				if (known)
					t.maxStretch = std::max(t.maxStretch, pp.DistanceTo(p) / t.restLength);
			}
			if (phase == 0) {
				t.settled = move;
				t.settledPos = p;
			}
			else if (phase == 2) {
				t.final = move;
				t.returned = p.DistanceTo(t.settledPos);
				t.drop = t.rest.z - p.z;
			}
		}
	};

	// Jitter is measured over the last second of each settle phase
	const int jitterTicks = int(1.0f / Tick);
	auto settleFor = [&](float seconds, int jitterPhase) {
		const int ticks = int(seconds / Tick);
		for (auto& t : tracks)
			t.second.known = 0;
		for (int i = 0; i < ticks; i++) {
			controller.Step(Tick);
			if (i >= ticks - jitterTicks - 1)
				measure(jitterPhase);
		}
	};
	settleFor(settle, 3);
	measure(0);

	// Turn the character back and forth under the hair
	float yaw = 0.0f;
	const int motionTicks = int(duration / Tick);
	for (int i = 1; i <= motionTicks; i++) {
		const float target = turnDegrees * std::sin(2.0f * 3.14159265f * (i * Tick) / turnPeriod);
		controller.InjectCameraYaw(target - yaw);
		yaw = target;
		controller.Step(Tick);
		measure(1);
	}
	controller.InjectCameraYaw(-yaw);
	settleFor(settleAfter, 4);
	measure(2);

	const float maxSag = McpArgs::Float(args, "maxSag", 0.6f);
	const float minReach = std::max(0.1f, McpArgs::Float(args, "minReach", 8.0f));
	const float maxReturn = McpArgs::Float(args, "maxReturn", 0.2f);
	const float maxStretch = McpArgs::Float(args, "maxStretch", 1.5f);
	const float maxMove = McpArgs::Float(args, "maxMove", 80.0f);
	const float maxJitter = McpArgs::Float(args, "maxJitter", 1.0f);
	const float jitterSeconds = float(jitterTicks) * Tick;
	json bones = json::array();
	json problems = json::array();
	std::vector<std::pair<float, std::string>> order;
	for (auto& t : tracks)
		order.emplace_back(t.second.maxMove, t.first);
	std::sort(order.rbegin(), order.rend());
	for (auto& o : order) {
		BoneTrack& t = tracks[o.second];
		json entry = {
			{"bone", o.second},
			{"maxMove", t.maxMove},
			{"settled", t.settled},
			{"final", t.final},
			{"returned", t.returned},
			{"sag", t.settled / std::max(minReach, t.reach)},
			{"drop", t.drop},
			{"maxStretch", t.maxStretch},
			{"jitter", t.shake[0] / jitterSeconds},
			{"swingAfter", t.path[1] / jitterSeconds},
		};
		std::vector<std::string> flags;
		if (t.invalid)
			flags.push_back("invalid");
		if (t.maxMove > maxMove)
			flags.push_back("exploded");
		if (t.settled / std::max(minReach, t.reach) > maxSag)
			flags.push_back("sags");
		if (t.returned > std::max(2.0f, maxReturn * t.reach))
			flags.push_back("doesNotReturn");
		if (t.maxStretch > maxStretch)
			flags.push_back("stretched");
		if (t.shake[0] / jitterSeconds > maxJitter)
			flags.push_back("jitters");
		if (!flags.empty()) {
			entry["flags"] = flags;
			problems.push_back(entry);
		}
		bones.push_back(entry);
	}
	const int limit = std::max(1, McpArgs::Int(args, "maxBones", 40));
	if (bones.size() > size_t(limit))
		bones.erase(bones.begin() + limit, bones.end());
	result.data["simulatedBones"] = tracks.size();
	result.data["bones"] = bones;
	result.data["problems"] = problems;
	result.data["ok"] = problems.empty();
	return result;
}

} // namespace

McpPhysicsRun::McpPhysicsRun(OutfitStudioMcp& inMcp, const std::string& xmlPath, const XmlEdit& xmlEdit)
	: mcp(inMcp) {
	OutfitProject& project = mcp.Project();
	Physics::XmlStreamResolver resolver;
	if (!xmlPath.empty())
		resolver = [xmlPath](const std::string&) -> std::unique_ptr<std::istream> {
			auto stream = std::make_unique<std::ifstream>(std::filesystem::u8path(xmlPath), std::ios::binary);
			if (!*stream)
				return nullptr;
			return stream;
		};
	else
		resolver = [&project](const std::string& link) { return project.GetPhysicsXmlStream(link); };
	if (xmlEdit)
		resolver = [resolver, xmlEdit](const std::string& link) -> std::unique_ptr<std::istream> {
			auto stream = resolver(link);
			if (!stream)
				return nullptr;
			std::ostringstream text;
			text << stream->rdbuf();
			return std::make_unique<std::istringstream>(xmlEdit(text.str()));
		};

	// Links of the shapes; with a file given, every outfit shape is linked to it
	Physics::ShapePhysicsFileMap links = project.shapePhysicsFiles;
	if (!xmlPath.empty())
		for (auto* shape : project.GetWorkNif()->GetShapes())
			links[shape->name.get()] = {xmlPath};

	// Simulate with the settings the game is played with: FSMP's own, then the ones changed in its menu on top
	Physics::WorldSettings settings;
	for (const char* file : {"configs.json", "userConfigs.json"}) {
		const std::string settingsPath = GameDataStream::FindAssetPath(std::string("SKSE/Plugins/hdtSkinnedMeshConfigs/") + file);
		if (auto stream = GameDataStream::OpenLoose(settingsPath)) {
			std::ostringstream text;
			text << stream->rdbuf();
			Physics::ReadWorldSettings(text.str(), settings);
		}
	}
	controller.SetWorldSettings(settings);

	// With a file given, the links in the NIF would simulate a second copy of the shapes with it
	systems = controller.BuildFromNif(project.GetWorkNif(), project.GetWorkAnim(), resolver, links, warnings, !xmlPath.empty());

	// The systems are built from the shapes of the NIF, without the sliders
	for (auto* shape : project.GetWorkNif()->GetShapes()) {
		std::vector<Vector3>& morphed = verts[shape->name.get()];
		project.GetMorphedVerts(shape, morphed);
		controller.SetShapeVertices(shape->name.get(), morphed);
	}
}

McpPhysicsRun::~McpPhysicsRun() = default;

std::vector<std::string> McpPhysicsRun::UseShapesOf(const std::string& nifPath) {
	NifFile nif;
	if (nif.Load(std::filesystem::u8path(nifPath)) != 0)
		throw McpToolError("Can't read the NIF '" + nifPath + "'.");
	std::vector<std::string> found;
	for (auto* shape : nif.GetShapes()) {
		auto loaded = verts.find(shape->name.get());
		if (loaded == verts.end())
			continue;
		std::vector<Vector3> other;
		nif.GetVertsForShape(shape, other);
		if (other.size() != loaded->second.size())
			throw McpToolError("The shape '" + loaded->first + "' has " + std::to_string(other.size()) + " vertices in '" + nifPath + "' and " + std::to_string(loaded->second.size()) + " in the project.");
		loaded->second = other;
		controller.SetShapeVertices(loaded->first, other);
		found.push_back(loaded->first);
	}
	if (found.empty())
		throw McpToolError("No shape of '" + nifPath + "' has the name of a loaded shape.");
	return found;
}

void McpPhysicsRun::LoadMotions(const std::vector<std::string>& motions, const json& args) {
	for (auto& motion : motions)
		if (!Physics::MotionScript::IsMotion(motion))
			throw McpToolError("There is no motion '" + motion + "'.");

	std::string skeletonHkx;
	wxString skeletonError;
	if (!PoseDataCollection::FindReferenceSkeletonHkx(skeletonHkx, skeletonError))
		throw McpToolError(std::string(skeletonError.ToUTF8()));

	std::map<std::string, std::string> given;
	if (const json* list = McpArgs::Find(args, "animations")) {
		if (!list->is_object())
			McpArgs::Wrong("animations", "an object of HKX files by motion name");
		for (auto& item : list->items()) {
			if (!item.value().is_string() || !Physics::MotionScript::IsMotion(item.key()))
				McpArgs::Wrong("animations", "an object of HKX files by motion name");
			given[item.key()] = McpFilePath(item.value().get<std::string>());
		}
	}

	// Animations in an archive are read through a temporary file
	std::vector<std::string> temporary;
	auto gameFile = [&](const std::string& motion) -> std::string {
		const std::string relative = Physics::MotionScript::DefaultAnimation(motion);
		if (relative.empty())
			return "";
		const std::string loose = GameDataStream::FindAssetPath(relative);
		if (wxFileName::FileExists(wxString::FromUTF8(loose)))
			return loose;
		auto stream = GameDataStream::OpenArchive(relative);
		if (!stream)
			return "";
		const std::string file = std::string(wxFileName::CreateTempFileName("bsosanim").ToUTF8());
		std::ofstream out(std::filesystem::u8path(file), std::ios::binary);
		out << stream->rdbuf();
		temporary.push_back(file);
		return file;
	};

	std::map<std::string, std::string> files;
	std::vector<std::string> needed = motions;
	needed.push_back("idle"); // the pose of the motions without an animation
	std::string missing;
	for (auto& motion : needed) {
		if (files.count(motion))
			continue;
		const std::string file = given.count(motion) ? given[motion] : gameFile(motion);
		if (!file.empty())
			files[motion] = file;
		else if (!Physics::MotionScript::DefaultAnimation(motion).empty() && std::find(motions.begin(), motions.end(), motion) != motions.end())
			missing = motion;
	}

	std::string error;
	const bool built = missing.empty() && script.Build(motions, files, skeletonHkx, error);
	for (auto& file : temporary)
		wxRemoveFile(wxString::FromUTF8(file));
	if (!missing.empty())
		throw McpToolError("The animation of '" + missing + "' isn't in the game data folder or the loaded archives. Give an HKX file in animations.");
	if (!built)
		throw McpToolError(error);
}

json McpPhysicsRun::MotionsSchema() {
	json names = json::array();
	for (auto& name : Physics::MotionScript::MotionNames())
		names.push_back(name);
	return {{"type", "array"},
			{"items", {{"type", "string"}, {"enum", names}}},
			{"description",
			 "What the character does, one after the other: rest, idle, head (looks around and up and down with the body still), turn, shake (turns back and "
			 "forth), walk, run, sprint, sneak (with the game's animation and speed, stopping at the end), jump, wind. Start with rest, so the hair settles first."}};
}

json McpPhysicsRun::AnimationsSchema() {
	return McpProp("object", "HKX files by motion name, e.g. {\"run\": \"D:\\\\run.hkx\"}, instead of the game's animations. idle is also the pose of the motions without an animation.");
}

void AddPhysicsTools(OutfitStudioMcp& mcp) {
	McpTool chains;
	chains.name = "make_physics_chains";
	chains.description =
		"Gives the hanging parts of a shape (the strands of a hairstyle, ponytails, braids, ribbons) chains of custom "
		"bones for SMP physics and weights them, like rigging by hand: finds the vertices on the attachment (rootShape, "
		"e.g. a head mesh, or a sphere around the anchor bone), measures how far each vertex is from them along the mesh "
		"(separate hair cards closer than linkDistance count as joined), and gives every part that hangs farther than "
		"minHang a chain. Parts that start hanging around the head over a wider angle than sectorAngle are split (the "
		"back and the sides of open hair). Each chain has a root on the attachment, parented to anchorBone, and moving "
		"joints every boneSpacing along the strand, named '<prefix> <side> <n>' (side: Front, FrontR, R, BackR, Back, "
		"BackL, L, FrontL as seen from her). Vertices keep their bones up to hangStart and then blend along the chain; "
		"chains are blended where strands touch (smoothRadius). preview only reports the chains. Bones aren't in the undo "
		"history (an automatic snapshot is taken), the weights are one undo step. Then write_physics_xml writes the XML "
		"and simulate_physics tests it. Parts it can't find on its own (braids that start on the crown, jewelry, bead "
		"curtains) are rigged by hand with add_custom_bone (globalPosition) and set_weights; get_guide physics-chains "
		"has the whole workflow. "
		"For hair made of separate strands or cards, mode strands gives better results than that: every strand follows one "
		"chain, picked by where it hangs, and is weighted only by where it is, so nothing stretches sideways and layers move "
		"together. Without chains it plans the front left, front right and back of loose hair; a preview lists all strands with "
		"their positions, and chains then assigns them, e.g. a ponytail from its tie. With bodyShape it also moves the strands "
		"a little away from the body (one undo step per shape) and it suggests settings per chain for write_physics_xml.";
	chains.inputSchema = McpSchema(
		{
			{"shape", McpProp("string", "Shape to rig")},
			{"shapes", McpStringList("Several shapes to rig together, instead of shape: a hair and a separate part with the rest of its strands (locks, a braid) get the same chains, each with its own weights")},
			{"prefix", McpProp("string", "Start of the bone names, e.g. the hairstyle's name")},
			{"anchorBone", McpProp("string", "Bone the chain roots hang on. Default \"NPC Head [Head]\".")},
			{"rootShape", McpProp("string", "Shape whose surface the mesh is attached to, e.g. a head collision mesh. Vertices within rootDistance of it are roots.")},
			{"rootDistance", McpProp("number", "With rootShape: how close to it roots are. Default 2.5.")},
			{"rootSupportDistance", McpProp("number", "With rootShape: above rootSupportHeight, vertices this close to it are roots too, the volume lying on the scalp. Default 0, off.")},
			{"rootSupportHeight", McpProp("number", "Height relative to the anchor bone above which rootSupportDistance applies, about ear level for the head. Default 2.")},
			{"rootCenter", McpProp("array", "Without rootShape: center of the root sphere relative to the anchor bone. Default [0, 1, 5].")},
			{"rootRadius", McpProp("number", "Without rootShape: radius of the root sphere. Default 11.")},
			{"rootMinHeight", McpProp("number", "Roots aren't lower than this relative to the anchor bone. Default -6.")},
			{"linkDistance", McpProp("number", "Vertices closer than this count as joined. Default 1.")},
			{"hangStart", McpProp("number", "Distance from the roots where the first moving joint is. Default 4.")},
			{"minHang", McpProp("number", "How far a part hangs at least to get a chain. Default 12.")},
			{"boneSpacing", McpProp("number", "Distance between joints. Default 8.")},
			{"maxBones", McpProp("integer", "Most moving joints per chain. Default 7.")},
			{"maxChains", McpProp("integer", "Most chains. Default 6.")},
			{"sectorAngle", McpProp("number", "Split parts that start over a wider angle around the head (degrees). Default 110.")},
			{"minVertices", McpProp("integer", "Parts with fewer vertices get no chain. Default 30.")},
			{"hangBelow", McpProp("number", "Height relative to the anchor bone above which nothing hangs: chains start below it, the hair above keeps its bones. E.g. 2 for strands framing the face, so the volume on the head doesn't move with them. Default no limit.")},
			{"minJointDrop", McpProp("number", "Each joint after the first has to be this much lower than the one above, relative to boneSpacing; the chain ends where it isn't, so strands that turn around the head don't get joints that swing down. Default 0, off (ponytails may stick out first).")},
			{"lockGap", McpProp("number", "Where a strand falls apart into pieces farther apart than this (separate locks, dreads), a chain follows one piece instead of running between them. Default 2.")},
			{"minTipGap", McpProp("number", "A part split by sectorAngle stays one chain when its groups end closer together than this, like a thick ponytail. Default 6.")},
			{"minDrop", McpProp("number", "How far a part has to go down from where it starts hanging to its tip, relative to its length along the mesh. Parts running around the head stay rigid. Default 0.5.")},
			{"sides", McpStringList("Only chains starting at these sides, e.g. [\"Front\", \"FrontR\", \"R\", \"FrontL\", \"L\"] for strands framing the face. Default all.")},
			{"skipChained", McpProp("boolean", "Leave out vertices weighted at least half to custom bones, e.g. by an earlier run with another prefix: a second run with short settings then adds chains to the loose strands. Default false.")},
			{"smoothRadius", McpProp("number", "Blends the chains' weights over this distance where strands touch. 0 for off. Default 2.")},
			{"borderRadius", McpProp("number", "Blends the chains and the anchor bone over this distance where a chain's vertices meet hair that stays, so planes across the border don't stretch. 0 for off. Default 3.")},
			{"fadeBodyBones", McpProp("boolean", "On a chain, move what the vertices keep of body bones other than the anchor (spine, neck) to the anchor, the more the further down the chain, so hair over the chest follows only the head and the chain. Default true.")},
			{"maxInfluences", McpProp("integer", "Most bones per vertex. Default what each shape keeps when saved: 4, Starfield 8 or the bones per vertex the shape is locked to.")},
			{"replace", McpProp("boolean", "Delete bones named '<prefix> ...' from an earlier run first, their weights going to the bone they hang on. Default false, which refuses.")},
			{"preview", McpProp("boolean", "Only find and report the chains. Default false.")},
			{"mode", {{"type", "string"}, {"enum", {"parts", "strands"}}, {"description", "parts measures how far the mesh hangs from its roots, strands assigns separate strands to chains. Default strands when chains is given, else parts. strands uses shape(s), prefix, anchorBone, rootShape, hangBelow (default 0.7), minVertices, maxInfluences, replace and preview of the arguments above, and the ones below."}}},
			{"chains", {{"type", "array"}, {"items", {{"type", "object"}}}, {"description",
				"Strands mode: the chains, each {name, and its strands}: strands (whole pieces by id from the preview: ponytails, braids, buns), hanging (parts that hang below hangBelow by id: loose "
				"hair, which stays on the head above), selectStrands or selectHanging (ranges [least, most] or null for no limit, all have to match: tipX, tipY, tipZ, the same with mean, low and high, "
				"top, headDistance, tipHeadDistance, vertices, and side left or right). The first chain that takes a strand gets it, whole pieces first. Strands in no chain stay on the head. "
				"Optional: start (height of the first moving joint; default 4.7 above the anchor, or where path starts. Hanging parts are followed below hangBelow only, so their chain starts at most about 1.5 above it: raise hangBelow too to start higher), path (points the chain runs through at its start, e.g. from the tie over the bend "
				"of a ponytail), joints (default one per jointSpacing 5.3, 2 to 8), sideways (0 to 1, how much the distance from the chain sideways counts against the height; 1 for a braid lying around "
				"the head), blendAbove and blendBelow (in joints, how the chain takes over from the head; default 0.5, and below 1.5 for hanging parts, 0.5 for whole strands), rootLength (strands that "
				"start on the head keep their roots there over this length), hold {center, inner 0.6, outer 3.6} (the roots of a tail stay in its tie), fade {top, inner 3, outer 8.5} (strands that start "
				"above height top are hair combed into the tail: they follow it near the chain and fade to the head), median, clearance (1.2 with bodyShape) and maxPush (1.5). Heights and points are global."}}},
			{"bodyShape", McpProp("string", "Strands mode: a body (collision) mesh to keep the strands clear of at rest, so the physics doesn't start inside it. A body with large shapes leaves room for all.")},
			{"maxStrands", McpProp("integer", "Strands mode: most strands a preview lists, largest first; minVertices leaves out small ones. Default 150.")},
		},
		{});
	chains.handler = [&mcp](const json& args) {
		const std::string mode = McpArgs::String(args, "mode", McpArgs::Has(args, "chains") ? "strands" : "parts");
		if (mode != "parts" && mode != "strands")
			McpArgs::Wrong("mode", "parts or strands");
		return mode == "strands" ? MakeStrandChains(mcp, args) : MakePhysicsChains(mcp, args);
	};
	mcp.AddTool(std::move(chains));

	McpTool xml;
	xml.name = "write_physics_xml";
	xml.description =
		"Writes an SMP physics XML for bone chains (e.g. from make_physics_chains), with the bone and constraint "
		"settings of a template XML: its <bone-default> and <generic-constraint-default> blocks, numbered from 0 as "
		"profiles, its first <per-vertex-shape> for the shapes and its <per-triangle-shape>s for the colliders. Chain "
		"roots and the other bones of the simulated shapes are declared without mass so they follow the skeleton, the "
		"moving joints with their profile's settings and constrained to the joint above. A chain's first bone can be a "
		"skeleton bone (e.g. the head) for chains made by hand. Link the XML to the NIF with set_extra_data (\"HDT "
		"Skinned Mesh Physics Object\" on the root node); a NIF links one XML, so everything that moves in it (the hair "
		"and an accessory in the same NIF) goes into one file. Changing only settings needs only the XML written again, "
		"not the NIF.";
	xml.inputSchema = McpSchema(
		{
			{"path", McpProp("string", "XML file to write")},
			{"template", McpProp("string", "XML whose settings are copied")},
			{"prefixes", McpStringList("Find the chains among the custom bones starting with these, e.g. the prefix of make_physics_chains")},
			{"chains", {{"type", "array"}, {"description", "Chains as {bones: [root, ..., tip], profile, settings}, instead of or with prefixes. The root doesn't move; it can be a custom bone or a skeleton bone like the head. settings go on top of the profile: {mass, inertia, linearDamping, angularDamping, limits: [x, y, z]} with the largest angles of the joints in radians, like make_physics_chains suggests in strands mode."}}},
			{"profiles", {{"type", "object"}, {"description", "Profile number by chain root bone, e.g. {\"Hair Back 1\": 1}. Default 0."}}},
			{"perVertexShapes", McpStringList("Names of the simulated shapes, also of shapes in other files (e.g. the elf variant). Default the loaded shapes weighted to a chain.")},
			{"perTriangleShapes", {{"type", "array"}, {"description", "Colliders: names, or {name, like, margin, penetration} to copy the template collider 'like' and set its margin and penetration"}}},
			{"kinematicBones", McpStringList("More bones to declare without mass, e.g. the bones of colliders in other files")},
			{"alignFrames", McpProp("boolean", "Turn each joint's constraint frame so its -Z runs along the strand below the joint, so the template's limits (meant for hair hanging down: Z twist, X and Y swing) mean the same for parts sticking out, like a ponytail. Default false, the template's frames.")},
			{"overwrite", McpProp("boolean", "Replace an existing file. Default false.")},
		},
		{"path", "template"});
	xml.handler = [&mcp](const json& args) { return WritePhysicsXml(mcp, args); };
	mcp.AddTool(std::move(xml));

	McpTool simulate;
	simulate.name = "simulate_physics";
	simulate.description =
		"Runs the SMP physics of the loaded shapes without the window's preview: lets them settle at rest, turns the "
		"character back and forth (turnDegrees every turnPeriod seconds, for duration), lets them settle again, and "
		"reports per moving bone how far it moved from its rest position (maxMove), where it settled before (settled) and "
		"after the motion (final, returned: between the two), how far it sagged relative to its distance from the chain's "
		"fixed root (sag) and how much the link to its parent stretched. Hair always sags a little under gravity. Flags "
		"bones that explode (invalid, exploded), hang far off their pose (sags: falling chains, too soft constraints), "
		"don't come back to where they settled (doesNotReturn: tangled or caught on a collider), stretch, or keep moving "
		"at rest (jitter: how much its velocity changes from frame to frame, summed over the last second of the first "
		"settle; jitters: e.g. resting inside a collider's margin; swingAfter: path length in the last second after the "
		"motion, still swinging). xml "
		"simulates every shape with that file instead of the linked ones. With motions it plays those instead of the "
		"turning, with the game's animations, and reports per motion how each bone behaves relative to the head: swing "
		"(degrees), chatter (amplitude of tick-to-tick shaking), contact and flicker (share of the time on a collider, how "
		"often per second that changes), limit (share of the time at a joint limit), offset (distance from the modeled "
		"place), turn (most degrees turned from the modeled pose), drift (from where it settled), and of the mesh: stretch "
		"and maxStretch of its edges and, with colliders, inBody and maxDepth inside them. stretchedBetween names the pairs of bones that pull edges to 1.5 times their "
		"length and the share of the edges. Changes nothing.";
	simulate.inputSchema = McpSchema({
		{"xml", McpProp("string", "Physics XML for every shape, instead of the links of the NIFs")},
		{"motions", McpPhysicsRun::MotionsSchema()},
		{"animations", McpPhysicsRun::AnimationsSchema()},
		{"colliders", McpStringList("With motions: shapes the mesh shouldn't go into, e.g. the body collider, for inBody and maxDepth")},
		{"variants", {{"type", "array"}, {"items", {{"type", "object"}}}, {"description",
			"With motions: run them once per variant and only compare, e.g. [{\"name\": \"now\"}, {\"name\": \"tighter\", \"limits\": 0.65}, {\"name\": \"large body, 30 fps\", \"bodyFile\": \"D:\\\\big.nif\", \"fps\": 30}]. "
			"A variant changes the physics XML in memory: limits multiplies the angular limits of the joints, margins sets the margin of the colliders (a number, or an "
			"object by collider name), linearDamping and angularDamping set those of the bones. xml uses another file, fps another frame rate, bodyFile the vertices of the shapes with the same names in "
			"another NIF (a body collider built with another preset), sliderValues or preset (with presetWeight) the shapes at those slider values. Each gives per motion the worst "
			"chatter, the average swing and limit, stretch, maxStretch and inBody, and over all of them turn, drift after the last motion and the bone with the most."}}},
		{"fps", McpProp("number", "With motions: frame rate of the game, 20 to 240. Below the min-fps of FSMP's configs.json (60) each frame is simulated in several steps. Default 60.")},
		{"settle", McpProp("number", "Without motions: seconds to settle first. Default 2.")},
		{"duration", McpProp("number", "Seconds of turning. Default 3.")},
		{"turnDegrees", McpProp("number", "How far she turns each way. Default 70.")},
		{"turnPeriod", McpProp("number", "Seconds per turn back and forth. Default 1.2.")},
		{"settleAfter", McpProp("number", "Seconds to settle after. Default 2.")},
		{"maxSag", McpProp("number", "Settled distance from rest relative to the distance from the chain's fixed root (at least minReach) that is flagged. Default 0.6.")},
		{"minReach", McpProp("number", "Smallest distance from the chain's root sag is measured against, so bones next to it aren't flagged for small pushes. Default 8.")},
		{"maxReturn", McpProp("number", "Distance between where a bone settled before and after the motion that is flagged, relative to its distance from the chain's fixed root (at least 2 units). Default 0.2.")},
		{"maxStretch", McpProp("number", "Stretch of a link (length / rest length) that is flagged. Default 1.5.")},
		{"maxMove", McpProp("number", "Distance from rest that counts as exploded. Default 80.")},
		{"maxJitter", McpProp("number", "Frame-to-frame velocity change per second at rest that is flagged as jitter. Default 1.")},
		{"maxBones", McpProp("integer", "Most bones to list, those moving most first. Default 40.")},
	});
	simulate.readOnly = true;
	simulate.handler = [&mcp](const json& args) { return SimulatePhysics(mcp, args); };
	mcp.AddTool(std::move(simulate));
}
