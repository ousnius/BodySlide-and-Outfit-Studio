/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "ProjectOperations.h"
#include "components/ClippingFixer.h"
#include "components/StarfieldSpace.h"
#include "components/MaskOps.h"
#include "components/WeightNorm.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <cfloat>
#include <limits>
#include <unordered_set>
#include <wx/filename.h>
#include <wx/log.h>

using namespace nifly;

namespace {
// Moves each rigid part out of the body as a whole where the slider makes it sink in, along the direction the
// distance to the body grows fastest at its deepest vertex, until the part keeps the clearance (or the distance it
// had with all sliders at 0, when that's less). deltas are the rigid deltas of the slider.
void KeepPartsOutside(const std::vector<Vector3>& verts,
					  const std::vector<int>& parts,
					  const std::vector<float>& influence,
					  const std::vector<Vector3>& restBody,
					  const std::vector<Vector3>& sliderBody,
					  const std::vector<Triangle>& bodyTris,
					  float clearance,
					  std::vector<Vector3>& deltas) {
	int partCount = 0;
	for (int p : parts)
		partCount = std::max(partCount, p + 1);
	if (partCount == 0 || restBody.empty() || sliderBody.empty() || bodyTris.empty())
		return;

	// Only fully rigid vertices tell where a part is, partly masked ones blend into the cloth
	std::vector<size_t> members;
	for (size_t v = 0; v < verts.size() && v < parts.size() && v < influence.size(); v++)
		if (parts[v] >= 0 && influence[v] >= 0.999f)
			members.push_back(v);
	if (members.empty())
		return;

	constexpr float searchRadius = 5.0f;
	std::vector<Vector3> points(members.size());
	for (size_t i = 0; i < members.size(); i++)
		points[i] = verts[members[i]];
	std::vector<float> restDistances = ClippingFixer::SignedDistancesToBody(restBody, bodyTris, points, searchRadius);

	std::vector<float> goal(partCount, clearance);
	for (size_t i = 0; i < members.size(); i++)
		if (restDistances[i] != FLT_MAX)
			goal[parts[members[i]]] = std::min(goal[parts[members[i]]], restDistances[i]);

	constexpr float probe = 0.05f;
	constexpr float margin = 0.005f;
	std::vector<Vector3> offset(partCount);
	for (int iteration = 0; iteration < 4; iteration++) {
		for (size_t i = 0; i < members.size(); i++)
			points[i] = verts[members[i]] + deltas[members[i]] + offset[parts[members[i]]];
		std::vector<float> distances = ClippingFixer::SignedDistancesToBody(sliderBody, bodyTris, points, searchRadius);

		// How far each part is short of its goal, at its deepest vertex
		std::vector<float> need(partCount, 0.0f);
		std::vector<int> deepest(partCount, -1);
		for (size_t i = 0; i < members.size(); i++) {
			if (distances[i] == FLT_MAX)
				continue;
			const int p = parts[members[i]];
			const float short_ = goal[p] - distances[i];
			if (short_ > need[p] + 1e-5f) {
				need[p] = short_;
				deepest[p] = static_cast<int>(i);
			}
		}

		// Which way is out: how the distance changes around the deepest vertex
		std::vector<Vector3> probes;
		std::vector<int> probeParts;
		for (int p = 0; p < partCount; p++) {
			if (deepest[p] < 0)
				continue;
			const Vector3 at = points[deepest[p]];
			probes.push_back(at);
			probes.push_back(at + Vector3(probe, 0.0f, 0.0f));
			probes.push_back(at + Vector3(0.0f, probe, 0.0f));
			probes.push_back(at + Vector3(0.0f, 0.0f, probe));
			probeParts.push_back(p);
		}
		if (probes.empty())
			break;

		std::vector<float> probeDistances = ClippingFixer::SignedDistancesToBody(sliderBody, bodyTris, probes, searchRadius);
		for (size_t k = 0; k < probeParts.size(); k++) {
			const float* d = &probeDistances[k * 4];
			if (d[0] == FLT_MAX || d[1] == FLT_MAX || d[2] == FLT_MAX || d[3] == FLT_MAX)
				continue;
			Vector3 outward(d[1] - d[0], d[2] - d[0], d[3] - d[0]);
			if (outward.IsZero(true))
				continue;
			outward.Normalize();
			const int p = probeParts[k];
			offset[p] += outward * (need[p] + margin);
		}
	}

	for (size_t v = 0; v < deltas.size() && v < parts.size() && v < influence.size(); v++)
		if (parts[v] >= 0 && influence[v] > 0.0f)
			deltas[v] += offset[parts[v]] * influence[v];
}

// Masks the connected parts of a shape that are weighted at least 0.99 to one of the bones on every vertex, so
// a weight copy leaves them as they are. Parts that are masked already in part are left alone.
void MaskRigidParts(OutfitProject& project,
					NiShape* shape,
					const std::vector<std::string>& bones,
					std::unordered_map<uint16_t, float>& mask,
					std::vector<std::pair<size_t, std::string>>& outParts) {
	constexpr float rigidWeight = 0.99f;

	std::vector<Vector3> verts;
	project.GetWorkNif()->GetVertsForShape(shape, verts);
	std::vector<Triangle> tris;
	shape->GetTriangles(tris);
	int partCount = 0;
	const std::vector<int> parts = MeshAnalysis::ConnectedParts(verts, tris, 0.001f, nullptr, &partCount);
	if (partCount == 0)
		return;

	// The bone each part is on, -1 while none is found yet and -2 when it isn't rigid
	std::vector<int> partBone(partCount, -1);
	std::vector<size_t> partSize(partCount, 0);
	std::vector<bool> partMasked(partCount, false);
	std::vector<const std::unordered_map<uint16_t, float>*> weights;
	for (auto& bone : bones)
		weights.push_back(project.GetWorkAnim()->GetWeightsPtr(shape->name.get(), bone));

	for (size_t v = 0; v < verts.size() && v < parts.size(); v++) {
		const int p = parts[v];
		if (p < 0)
			continue;
		partSize[p]++;
		auto m = mask.find(static_cast<uint16_t>(v));
		if (m != mask.end() && m->second > 0.0f)
			partMasked[p] = true;
		if (partBone[p] == -2)
			continue;

		int on = -2;
		for (size_t b = 0; b < weights.size(); b++) {
			if (!weights[b])
				continue;
			auto w = weights[b]->find(static_cast<uint16_t>(v));
			if (w != weights[b]->end() && w->second >= rigidWeight) {
				on = static_cast<int>(b);
				break;
			}
		}
		partBone[p] = partBone[p] == -1 || partBone[p] == on ? on : -2;
	}

	for (int p = 0; p < partCount; p++) {
		if (partBone[p] < 0 || partMasked[p])
			continue;
		for (size_t v = 0; v < parts.size(); v++)
			if (parts[v] == p)
				mask[static_cast<uint16_t>(v)] = 1.0f;
		outParts.emplace_back(partSize[p], bones[partBone[p]]);
	}
}
} // namespace

RefreshFlags ProjectOperations::ApplyShapeEdits(UndoStateProject& usp, bool bIsUndo) {
	RefreshFlags refresh = RefreshFlags::PendingChanges;

	if (!usp.sliderName.empty()) {
		float sliderscale = 1 / usp.sliderscale;
		for (auto& uss : usp.usss) {
            // Rest-space slider edits belong to the project even when no viewport mesh exists.
            auto shape = project.GetWorkNif()->FindBlockByName<NiShape>(uss.shapeName);
			if (!shape)
				continue;

			if (!uss.restDiffs.empty()) {
				// Pose-independent undo/redo: use stored rest-space NIF diffs
				std::unordered_map<uint16_t, Vector3> morphDiff;
				for (auto& rd : uss.restDiffs) {
					Vector3 nifDiff = rd.second;
					if (bIsUndo)
						nifDiff *= -1.0f;
					morphDiff[static_cast<uint16_t>(rd.first)] = Mesh::TransformDiffNifToMesh(nifDiff);
				}
				project.UpdateMorphResult(shape, usp.sliderName, morphDiff);
			}
			else {
				std::unordered_map<uint16_t, Vector3> strokeDiff;

				for (auto& ps : uss.pointStartState) {
					auto pe = uss.pointEndState.find(ps.first);
					if (pe == uss.pointEndState.end())
						continue;
					if (bIsUndo)
						strokeDiff[ps.first] = (ps.second - pe->second) * sliderscale;
					else
						strokeDiff[ps.first] = (pe->second - ps.second) * sliderscale;
				}

				if (project.bPose)
					project.UndoPoseDiffs(shape, strokeDiff);

				// Store rest-space NIF diffs for future undo/redo
				for (auto& sd : strokeDiff)
					uss.restDiffs[sd.first] = Mesh::TransformDiffMeshToNif(sd.second);

				project.UpdateMorphResult(shape, usp.sliderName, strokeDiff);
			}
		}

		refresh |= RefreshFlags::SliderData;
	}
	else {
		if (usp.undoType == UndoType::Weight) {
			for (auto& uss : usp.usss) {
				// Headless automation has no viewport mesh, but still applies weight edits.
				if (!project.GetWorkNif()->FindBlockByName<NiShape>(uss.shapeName))
					continue;

				for (auto& bw : uss.boneWeights) {
					if (bw.weights.empty())
						continue;
					project.GetWorkAnim()->AddShapeBone(uss.shapeName, bw.boneName, bw.skinToBone);
					auto weights = project.GetWorkAnim()->GetWeightsPtr(uss.shapeName, bw.boneName);
					if (!weights)
						continue;
					for (auto& p : bw.weights) {
						float val = bIsUndo ? p.second.startVal : p.second.endVal;
						if (val == 0.0f)
							weights->erase(p.first);
						else
							(*weights)[p.first] = val;
					}

					// A bone the edit brought to the shape goes again with it, or when the edit left it without weights
					if (bw.addedBone && weights->empty())
						project.GetWorkAnim()->RemoveShapeBone(uss.shapeName, bw.boneName);
				}
				// Weights change the posed positions
				if (project.bPose)
					project.GetHost().UpdateShapeMesh(uss.shapeName);
			}
		}
		else if (usp.undoType == UndoType::Color) {
			for (auto& uss : usp.usss) {
				Mesh* m = GetMesh(uss.shapeName);
				if (!m)
					continue;

				auto colorPtr = project.GetWorkNif()->GetColorsForShape(m->shapeName);
				if (!colorPtr || colorPtr->empty())
					continue;

				std::vector<Color4> vcolors = (*colorPtr);

				if (bIsUndo) {
					for (auto& p : uss.pointStartState) {
						vcolors[p.first].r = p.second.x;
						vcolors[p.first].g = p.second.y;
						vcolors[p.first].b = p.second.z;
					}
				}
				else {
					for (auto& p : uss.pointEndState) {
						vcolors[p.first].r = p.second.x;
						vcolors[p.first].g = p.second.y;
						vcolors[p.first].b = p.second.z;
					}
				}

				project.GetWorkNif()->SetColorsForShape(m->shapeName, vcolors);
			}
		}
		else if (usp.undoType == UndoType::Alpha) {
			for (auto& uss : usp.usss) {
				Mesh* m = GetMesh(uss.shapeName);
				if (!m)
					continue;

				auto colorPtr = project.GetWorkNif()->GetColorsForShape(m->shapeName);
				if (!colorPtr || colorPtr->empty())
					continue;

				std::vector<Color4> vcolors = (*colorPtr);

				if (bIsUndo) {
					for (auto& p : uss.pointStartState)
						vcolors[p.first].a = p.second.x;
				}
				else {
					for (auto& p : uss.pointEndState)
						vcolors[p.first].a = p.second.x;
				}

				project.GetWorkNif()->SetColorsForShape(m->shapeName, vcolors);
			}
		}
	}

	return refresh;
}

void ProjectOperations::GetNormalizeBones(std::vector<std::string>* normBones, std::vector<std::string>* notNormBones) {
	std::vector<std::string> activeBones;
	project.GetActiveBones(activeBones);

	for (auto& boneName : activeBones) {
		if (editor.lastNormalizeBones.find(boneName) != editor.lastNormalizeBones.end()) {
			if (normBones)
				normBones->push_back(boneName);
		}
		else {
			if (notNormBones)
				notNormBones->push_back(boneName);
		}
	}
}

bool ProjectOperations::GetTransferGeometry(NiShape* shape, std::vector<Vector3>& points, MatTransform& toGlobal) {
    points.clear();
    auto* nif = project.GetWorkNif();
    if (!shape || !nif->GetVertsForShape(shape, points) || points.empty() || points.size() != shape->GetNumVertices()) {
        points.clear();
        return false;
    }
    toGlobal = ShapeToGlobalForConform(project.GetWorkAnim()->GetTransformShapeToGlobal(shape),
                                       shape->IsSkinned(), nif->GetHeader().GetVersion().IsSF());
    for (auto& point : points)
        point = toGlobal.ApplyTransform(point);
    return true;
}

OpResult ProjectOperations::ValidateTransferWrites(const std::vector<SliderTransferBatch>& plan,
    const std::vector<SliderTransferTarget>& targets) {
    // Automorph indexes both the alias and the stored data by string. Different
    // pairs such as Ring + 2Size and Ring2 + Size can resolve to the same key.
    // Recheck target ownership on Apply and replay too. An imported shape
    // can begin sharing the same morph target after the transfer was made.
    auto targetName = [&](NiShape* shape) {
        const auto& name = shape->name.get();
        auto target = project.activeSet.ShapeToTarget(name);
        return target.empty() ? name : target;
    };
    std::map<std::string, size_t> usage;
    for (auto* shape : project.GetWorkNif()->GetShapes())
        ++usage[targetName(shape)];

    using Owner = std::pair<std::string, std::string>;
    std::map<std::string, Owner> aliases, storage;
    for (const auto& batch : plan) {
        size_t index;
        if (!project.SliderIndexFromName(batch.name, index) || project.SliderUV(index) || project.SliderZap(index)
            || project.SliderClamp(index) || project.SliderToggle(index))
            return OpResult::Fail("Invalid position slider: " + batch.name);
        for (const auto& match : batch.targets) {
            if (match.index >= targets.size())
                return OpResult::Fail("Invalid transfer target.");
            auto* shape = targets[match.index].shape;
            if (!shape || project.IsBaseShape(shape))
                return OpResult::Fail("Invalid transfer shape.");
            const auto target = targetName(shape);
            if (usage[target] != 1)
                return OpResult::Fail("Transfer requires a unique morph target: " + target);
            const Owner owner{target, batch.name};
            const auto alias = target + batch.name;
            auto key = project.activeSet[index].TargetDataName(target);
            if (key.empty())
                key = alias;
            if (aliases.emplace(alias, owner).first->second != owner || storage.emplace(key, owner).first->second != owner
                || project.morpher.ResultDataName(target, batch.name) != key || !project.morpher.CanWriteResult(key, target))
                return OpResult::Fail("Conflicting slider data name: " + key);
        }
    }
    for (size_t i = 0; i < project.SliderCount(); ++i) {
        const auto& slider = project.activeSet[i];
        for (const auto& file : slider.dataFiles) {
            const Owner owner{file.targetName, slider.name};
            auto alias = aliases.find(file.targetName + slider.name);
            auto key = storage.find(file.dataName);
            if ((alias != aliases.end() && alias->second != owner) || (key != storage.end() && key->second != owner))
                return OpResult::Fail("Transfer would conflict with existing slider data: " + file.dataName);
        }
    }
    return {};
}

bool ProjectOperations::RemoveStaleTransferShapes(UndoStateProject& state, bool undo) {
    // Clear, negate and import can replace data without pushing an undo step.
    // Keep unaffected receivers in the same multi-shape transfer.
    auto& shapes = state.usss;
    std::vector<SliderTransferTarget> targets(shapes.size());
    SliderTransferBatch batch;
    batch.name = state.sliderName;
    for (size_t i = 0; i < shapes.size(); ++i) {
        if (!shapes[i].transferVertexCount)
            continue;
        targets[i].shape = project.GetWorkNif()->FindBlockByName<NiShape>(shapes[i].shapeName);
        batch.targets.push_back({i, 0, {}});
    }
    // Normally one metadata scan suffices. Isolate conflicts only on failure.
    const bool valid = ValidateTransferWrites({batch}, targets).ok;
    batch.targets = {{0, 0, {}}};
    auto stale = std::remove_if(shapes.begin(), shapes.end(), [&](const UndoStateShape& shape) {
        if (!shape.transferVertexCount)
            return false;
        if (!valid) {
            SliderTransferTarget target;
            target.shape = project.GetWorkNif()->FindBlockByName<NiShape>(shape.shapeName);
            if (!ValidateTransferWrites({batch}, {target}).ok)
                return true;
        }
        return !TransferStateMatches(shape, state.sliderName, undo);
    });
    if (stale == shapes.end())
        return false;
    shapes.erase(stale, shapes.end());
    return true;
}

bool ProjectOperations::RestoreTransfer(NiShape* receiver, const UndoStateShape& state, const std::string& slider) {
    auto* shape = project.GetWorkNif()->FindBlockByName<NiShape>(state.shapeName);
    std::vector<Vector3> current;
    if (!shape || shape != receiver || project.IsBaseShape(shape) || !project.ValidSlider(slider)
        || project.SliderDataIsExternal(slider, shape) || shape->GetNumVertices() != state.transferVertexCount
        || !GetSliderDeltas(shape, slider, current).ok)
        return false;

    // SetSliderDeltas skips sub-epsilon corrections that can still fail verification.
    TargetDataDiffs updates;
    for (const auto& entry : state.restDiffs) {
        const int vertex = entry.first;
        if (vertex < 0 || static_cast<size_t>(vertex) >= current.size())
            return false;
        const auto correction = state.TransferValueBefore(vertex) - current[vertex];
        if (!std::isfinite(correction.length2()))
            return false;
        if (!correction.IsZero())
            updates[static_cast<uint16_t>(vertex)] = Mesh::TransformDiffNifToMesh(correction);
    }
    if (!updates.empty())
        project.UpdateMorphResult(shape, slider, updates);
    return TransferStateMatches(state, slider, false);
}

bool ProjectOperations::TransferStateMatches(const UndoStateShape& state, const std::string& slider, bool applied) {
    auto* shape = project.GetWorkNif()->FindBlockByName<NiShape>(state.shapeName);
    std::vector<Vector3> current;
    if (!shape || project.IsBaseShape(shape) || !project.ValidSlider(slider) || project.SliderDataIsExternal(slider, shape)
        || !GetSliderDeltas(shape, slider, current).ok || current.size() != state.transferVertexCount)
        return false;
    // For broad edits, expand once during verification instead of binary
    // searching the sparse history for every touched vertex.
    std::vector<Vector3> expanded;
    if (!state.sparseTransferBefore.empty() && state.restDiffs.size() > current.size() / 4) {
        expanded.resize(current.size());
        for (const auto& entry : state.sparseTransferBefore)
            expanded[entry.index] = entry.diff;
    }
    for (const auto& [vertex, change] : state.restDiffs) {
        if (vertex < 0 || size_t(vertex) >= current.size())
            return false;
        const Vector3 before = expanded.empty() ? state.TransferValueBefore(vertex) : expanded[vertex];
        const Vector3 expected = before + (applied ? change : Vector3());
        // SumDiff removes near-zero entries. Other values only incur float roundoff.
        if (expected.IsZero(true) && current[vertex].IsZero(true))
            continue;
        const float tolerance = 8 * std::numeric_limits<float>::epsilon() * std::max({1.0f, expected.length(), change.length()});
        if (!(current[vertex].DistanceTo(expected) <= tolerance))
            return false;
    }
    return true;
}

bool ProjectOperations::CalculateSliderTransfer(const SliderTransferBatch& batch, const SliderTransferTarget& target,
    bool replace, SliderTransferBatch::Match& match, std::unordered_map<uint16_t, Vector3>* changes, std::vector<Vector3>* before) {
    if (!target.shape || (!replace && project.SliderDataIsExternal(batch.name, target.shape)))
        return false;
    std::vector<Vector3> scratch;
    auto& previous = before ? *before : scratch;
    if (!GetSliderDeltas(target.shape, batch.name, previous).ok)
        return false;
    return MeshAnalysis::TransferChanges(target.points, target.groups, batch.motions, target.toLocal, previous,
                                         replace, match.rms, match.clearedGroups, changes);
}

TransferStatus ProjectOperations::PlanSliderTransfer(NiShape* source, MeshAnalysis::TransferSource& geometry, const MatTransform& toGlobal,
    MeshAnalysis::TransferMode mode, const std::vector<SliderTransferTarget>& targets, bool replace, SliderTransferBatch& batch) {
    batch.targets.clear();
    batch.motions.clear();
    batch.needsReview = false;
    std::vector<Vector3> delta;
    if (!GetSliderDeltas(source, batch.name, delta).ok)
        return TransferStatus::ReadError;
    for (auto& d : delta)
        d = toGlobal.ApplyTransformToDiff(d);
    if (std::all_of(delta.begin(), delta.end(), [](const Vector3& d) { return d.IsZero(true); }))
        return TransferStatus::Stationary;
    if (!geometry.Fit(delta, mode, batch.motions))
        return TransferStatus::FitError;
    batch.needsReview = std::any_of(batch.motions.begin(), batch.motions.end(),
        [](const MeshAnalysis::RigidMotion& m) { return m.fit.NeedsReview(); });
    for (size_t j = 0; j < targets.size(); ++j) {
        SliderTransferBatch::Match match{j, 0, {}};
        if (CalculateSliderTransfer(batch, targets[j], replace, match))
            batch.targets.push_back(std::move(match));
    }
    return TransferStatus::Ready;
}

OpResult ProjectOperations::ChangeSliderDeltas(NiShape* shape, const std::string& sliderName, const std::unordered_map<uint16_t, Vector3>& changes, UndoStateProject& usp) {
	if (!shape)
		return OpResult::Fail("Shape doesn't exist.");
	if (project.IsBaseShape(shape))
		return OpResult::Fail("The morphs of the reference shape aren't changed this way.");
	if (!project.ValidSlider(sliderName))
		return OpResult::Fail("Slider '" + sliderName + "' doesn't exist.");
	if (!usp.sliderName.empty() && usp.sliderName != sliderName)
		return OpResult::Fail("Changes of different sliders can't be one undo step.");

	OpResult result;
	if (changes.empty())
		return result;

	const uint16_t vertexCount = shape->GetNumVertices();
	TargetDataDiffs updates;
	UndoStateShape uss;
	uss.shapeName = shape->name.get();
	for (auto& change : changes) {
		if (change.first >= vertexCount)
			return OpResult::Fail("Vertex " + std::to_string(change.first) + " doesn't exist.");
		if (change.second.IsZero(true))
			continue;

		// Rest-space diffs, which undo applies the same way whatever the slider value and pose
		uss.restDiffs[change.first] = change.second;
		updates[change.first] = Mesh::TransformDiffNifToMesh(change.second);
	}

	if (updates.empty())
		return result;

	project.UpdateMorphResult(shape, sliderName, updates);

	usp.undoType = UndoType::VertexPosition;
	usp.sliderName = sliderName;
	usp.sliderscale = 1.0f;
	usp.usss.push_back(std::move(uss));

	result.refresh = RefreshFlags::PendingChanges | RefreshFlags::SliderData | RefreshFlags::Meshes;
	return result;
}

OpResult ProjectOperations::RigidifySlider(const std::vector<NiShape*>& shapes, const std::string& sliderName, const RigidifyOptions& options, UndoStateProject& usp, size_t* outParts) {
	size_t sliderIndex = 0;
	if (!project.SliderIndexFromName(sliderName, sliderIndex))
		return OpResult::Fail("Slider '" + sliderName + "' doesn't exist.");
	if (project.SliderZap(sliderIndex) || project.SliderUV(sliderIndex))
		return OpResult::Fail("Slider '" + sliderName + "' is a zap or UV slider, it has no morph to rigidify.");

	// The reference with all sliders at 0 and with only this slider, to keep the parts outside it
	NiShape* refShape = project.GetBaseShape();
	const bool keepOutside = options.clearance >= 0.0f && refShape;
	std::vector<Vector3> restBody, sliderBody;
	std::vector<Triangle> bodyTris;
	if (keepOutside) {
		std::vector<float> savedValues;
		for (size_t i = 0; i < project.SliderCount(); i++) {
			savedValues.push_back(project.SliderValue(i));
			project.SliderValue(i) = 0.0f;
		}
		project.GetMorphedVerts(refShape, restBody);
		project.SliderValue(sliderIndex) = 1.0f;
		project.GetMorphedVerts(refShape, sliderBody);
		for (size_t i = 0; i < savedValues.size(); i++)
			project.SliderValue(i) = savedValues[i];
		refShape->GetTriangles(bodyTris);
	}

	OpResult result;
	size_t partCount = 0;
	for (NiShape* shape : shapes) {
		if (!shape)
			continue;
		if (project.IsBaseShape(shape))
			return OpResult::Fail("The reference shape isn't rigidified.");

		std::vector<Vector3> deltas;
		OpResult got = GetSliderDeltas(shape, sliderName, deltas);
		if (!got.ok)
			return got;

		std::vector<Vector3> verts;
		project.GetWorkNif()->GetVertsForShape(shape, verts);
		std::vector<Triangle> tris;
		shape->GetTriangles(tris);
		if (verts.size() != deltas.size())
			continue;

		// Masked vertices keep their deltas, partly masked ones blend
		std::vector<float> influence = MaskOps::FixWeights(GetMesh(shape->name.get()));
		if (influence.size() != verts.size())
			influence.assign(verts.size(), 1.0f);

		std::vector<bool> include(verts.size());
		for (size_t v = 0; v < verts.size(); v++)
			include[v] = influence[v] > 0.0f;

		std::vector<int> parts(verts.size(), -1);
		if (options.perPart) {
			int count = 0;
			parts = MeshAnalysis::ConnectedParts(verts, tris, options.weldDistance, &include, &count);

			if (options.maxPartVertices > 0 || options.maxPartLength > 0.0f) {
				std::vector<int> sizes(count, 0);
				std::vector<Vector3> lows(count, Vector3(FLT_MAX, FLT_MAX, FLT_MAX)), highs(count, Vector3(-FLT_MAX, -FLT_MAX, -FLT_MAX));
				for (size_t v = 0; v < verts.size(); v++) {
					int p = parts[v];
					if (p < 0)
						continue;
					sizes[p]++;
					lows[p] = Vector3(std::min(lows[p].x, verts[v].x), std::min(lows[p].y, verts[v].y), std::min(lows[p].z, verts[v].z));
					highs[p] = Vector3(std::max(highs[p].x, verts[v].x), std::max(highs[p].y, verts[v].y), std::max(highs[p].z, verts[v].z));
				}

				std::vector<bool> bending(count, false);
				for (int p = 0; p < count; p++) {
					Vector3 extent = highs[p] - lows[p];
					float length = std::max({extent.x, extent.y, extent.z});
					bending[p] = (options.maxPartVertices > 0 && sizes[p] > options.maxPartVertices) || (options.maxPartLength > 0.0f && length > options.maxPartLength);
					if (bending[p] && options.outBendingParts)
						(*options.outBendingParts)++;
				}
				for (auto& p : parts)
					if (p >= 0 && bending[p])
						p = -1;
				count -= static_cast<int>(std::count(bending.begin(), bending.end(), true));
			}
			partCount += count;
		}
		else {
			bool any = false;
			for (size_t v = 0; v < verts.size(); v++) {
				if (include[v]) {
					parts[v] = 0;
					any = true;
				}
			}
			partCount += any ? 1 : 0;
		}

		std::vector<Vector3> rigid = MeshAnalysis::RigidifyDeltas(verts, deltas, parts, influence, options.allowScale);
		if (keepOutside)
			KeepPartsOutside(verts, parts, influence, restBody, sliderBody, bodyTris, options.clearance, rigid);

		std::unordered_map<uint16_t, Vector3> changes;
		for (size_t v = 0; v < verts.size(); v++) {
			Vector3 change = rigid[v] - deltas[v];
			if (!change.IsZero(true))
				changes[static_cast<uint16_t>(v)] = change;
		}

		OpResult changed = ChangeSliderDeltas(shape, sliderName, changes, usp);
		result.refresh |= changed.refresh;
		if (!changed.ok) {
			changed.refresh = result.refresh;
			return changed;
		}
	}

	if (outParts)
		*outParts = partCount;
	return result;
}

OpResult ProjectOperations::PrepareAdaptiveRefine(const std::vector<NiShape*>& shapes,
												  const AdaptiveRefineOptions& options,
												  UndoStateProject& usp,
												  std::vector<AdaptiveRefineShape>* outShapes) {
	NifFile* nif = project.GetWorkNif();
	if (!nif)
		return OpResult::Fail("No project is loaded.");

	const bool needsBody = options.select.clipping || options.select.bodyDetail > 0.0f;
	NiShape* bodyShape = options.body ? options.body : project.GetBaseShape();
	if (needsBody && !bodyShape)
		return OpResult::Fail("No reference shape is loaded to measure clipping against.");

	std::vector<Vector3> bodyVerts;
	std::vector<Triangle> bodyTris;
	if (needsBody) {
		project.GetLiveVerts(bodyShape, bodyVerts);
		if (options.bodyTriangles.empty())
			bodyShape->GetTriangles(bodyTris);
		else
			bodyTris = options.bodyTriangles;
	}
	MeshRefine::BodySurface body;
	if (needsBody) {
		body.verts = &bodyVerts;
		body.tris = &bodyTris;
	}

	constexpr size_t maxVerts = std::numeric_limits<uint16_t>::max();
	size_t maxTris = nif->GetTriangleLimit();

	auto edgeKey = [](int a, int b) {
		if (a > b)
			std::swap(a, b);
		return (static_cast<uint32_t>(a) << 16) | static_cast<uint32_t>(b);
	};

	usp.undoType = UndoType::Mesh;
	OpResult result;
	for (NiShape* shape : shapes) {
		if (!shape)
			continue;

		const std::string name = shape->name.get();
		if (needsBody && shape == bodyShape)
			return OpResult::Fail("'" + name + "' can't be measured against itself.");

		Mesh* m = GetMesh(name);
		if (!m)
			return OpResult::Fail("The shape '" + name + "' has no mesh.");
		if (!m->bGotWeldVerts)
			m->CalcWeldVerts();

		std::vector<Vector3> verts;
		project.GetLiveVerts(shape, verts);
		if (static_cast<int>(verts.size()) != m->nVerts)
			return OpResult::Fail("The shape '" + name + "' doesn't match its mesh.");

		std::vector<Triangle> tris;
		shape->GetTriangles(tris);

		std::vector<int> weldIndex(verts.size());
		std::vector<bool> include(verts.size(), true);
		for (size_t v = 0; v < verts.size(); v++) {
			weldIndex[v] = Mesh::LeastWeldedVertexIndex(m->weldVerts, static_cast<int>(v));
			include[v] = !m->mask || m->mask[v] < 1.0f;
		}

		std::vector<bool> excluded;
		auto ex = options.excluded.find(name);
		if (ex != options.excluded.end() && ex->second.size() == verts.size())
			excluded = ex->second;

		AdaptiveRefineShape info;
		info.shapeName = name;
		info.selection = MeshRefine::SelectEdges(verts, tris, weldIndex, include, excluded, body, options.select);

		std::unordered_set<uint32_t> split;
		for (auto& edge : info.selection.edges)
			split.insert(edgeKey(edge.p1, edge.p2));
		auto splitEdge = [&](const Edge& e) { return split.count(edgeKey(weldIndex[e.p1], weldIndex[e.p2])) > 0; };

		// Every copy of the chosen edges, from the triangles that have them
		std::vector<bool> pincs(verts.size(), false);
		std::set<std::pair<uint16_t, uint16_t>> copies;
		for (auto& tri : tris) {
			for (int i = 0; i < 3; i++) {
				Edge e = tri.GetEdge(i);
				if (e.p1 >= verts.size() || e.p2 >= verts.size() || !splitEdge(e))
					continue;
				pincs[e.p1] = true;
				pincs[e.p2] = true;
				copies.emplace(std::min(e.p1, e.p2), std::max(e.p1, e.p2));
			}
		}
		for (auto& c : copies)
			info.edges.emplace_back(c.first, c.second);

		if (!split.empty()) {
			UndoStateShape uss;
			uss.shapeName = name;
			std::vector<Edge> badEdges;
			if (!project.PrepareRefineMesh(shape, uss, pincs, m->weldVerts, options.noCurveOffset, &badEdges, splitEdge))
				return OpResult::Fail("'" + name + "' has " + std::to_string(std::max<size_t>(badEdges.size(), 1))
									  + " edges with triangles of the same orientation on both sides. Fix the orientations before refining.");

			info.newVertices = uss.addVerts.size();
			info.newTriangles = uss.addTris.size() - uss.delTris.size();
			if (shape->GetNumVertices() + info.newVertices > maxVerts || shape->GetNumTriangles() + info.newTriangles > maxTris)
				return OpResult::Fail("Refining '" + name + "' would go over the vertex or triangle limit of the NIF. Limit the edges or refine a smaller area.");

			usp.usss.push_back(std::move(uss));
		}

		if (outShapes)
			outShapes->push_back(std::move(info));
	}

	if (!usp.usss.empty())
		result.refresh = RefreshFlags::PendingChanges | RefreshFlags::Meshes;
	return result;
}

// Makes the weights of each vertex a weight copy changed add up to 1, in the copy's undo state. The copy's own
// normalizer only lowers weights that add up to more, so vertices it left short are scaled up here by the same
// normalizer with every copied bone open to it. Bones outside the copy stay locked, like masked vertices.
static void NormalizeCopiedWeights(AnimInfo& workAnim, const std::string& shapeName, const std::vector<std::string>& boneList, const std::unordered_map<uint16_t, float>& mask, UndoStateShape& uss) {
	std::vector<std::string> lockedBones;
	for (auto& bone : workAnim.shapeBones[shapeName])
		if (std::find(boneList.begin(), boneList.end(), bone) == boneList.end())
			lockedBones.push_back(bone);

	std::set<uint16_t> changed;
	for (auto& bw : uss.boneWeights)
		for (auto& w : bw.weights)
			changed.insert(w.first);

	BoneWeightAutoNormalizer nzer;
	nzer.SetUp(&uss, &workAnim, shapeName, boneList, lockedBones, 0, false);
	for (uint16_t v : changed) {
		auto masked = mask.find(v);
		if (masked != mask.end() && masked->second > 0.0f)
			continue;
		nzer.GrabOneVertexStartingWeights(v);
		nzer.AdjustWeights(v);
	}
}

OpResult ProjectOperations::CopyBoneWeights(const std::vector<NiShape*>& shapes,
											const BoneWeightCopyOptions& options,
											UndoStateProject& usp,
											std::map<std::string, BoneWeightCopyReport>* outReport) {
	NiShape* baseShape = project.GetBaseShape();
	if (!baseShape)
		return OpResult::Fail("No reference shape is loaded.");

	IProjectHost& host = project.GetHost();
	AnimInfo& workAnim = *project.GetWorkAnim();
	usp.undoType = UndoType::Weight;

	std::vector<std::string> baseBones;
	if (!options.selectedBones.empty())
		baseBones = options.selectedBones;
	else
		baseBones = workAnim.shapeBones[baseShape->name.get()];

	std::sort(baseBones.begin(), baseBones.end());

	int nCopyBones = static_cast<int>(baseBones.size());
	std::vector<std::string> lockedBones;
	bool bSpreadWeight = false;

	// When copying a subset of bones, compute normalization info
	if (!options.selectedBones.empty()) {
		std::unordered_set<std::string> selBones{baseBones.begin(), baseBones.end()};
		std::vector<std::string> normBones, notNormBones;
		GetNormalizeBones(&normBones, &notNormBones);

		for (auto& bone : normBones)
			if (!selBones.count(bone))
				baseBones.push_back(bone);

		bSpreadWeight = static_cast<int>(baseBones.size()) > nCopyBones;

		if (bSpreadWeight) {
			for (auto& bone : notNormBones)
				if (!selBones.count(bone))
					lockedBones.push_back(bone);
		}
		else {
			for (auto& bone : notNormBones)
				if (!selBones.count(bone))
					baseBones.push_back(bone);
		}
	}

	OpResult result;
	const int inc = shapes.empty() ? 0 : 100 / static_cast<int>(shapes.size()) - 1;

	for (size_t i = 0; i < shapes.size(); i++) {
		NiShape* shape = shapes[i];
		if (project.IsBaseShape(shape)) {
			wxLogWarning("Shape '%s' is the reference shape, its weights are not copied.", shape->name.get());
			continue;
		}

		const std::string shapeName = shape->name.get();
		const std::vector<std::string> bonesBefore = workAnim.shapeBones[shapeName];
		auto hadBone = [&bonesBefore](const std::string& bone) { return std::find(bonesBefore.begin(), bonesBefore.end(), bone) != bonesBefore.end(); };
		BoneWeightCopyReport report;

		// The bones copied to this shape, without those it may not get
		std::vector<std::string> copied(baseBones.begin(), baseBones.begin() + nCopyBones);
		if (options.mayAddBone) {
			auto blocked = std::remove_if(copied.begin(), copied.end(), [&](const std::string& bone) { return !hadBone(bone) && !options.mayAddBone(shapeName, bone); });
			report.notAdded.assign(blocked, copied.end());
			copied.erase(blocked, copied.end());
		}
		if (copied.empty()) {
			wxLogWarning("No bones are left to copy to '%s'.", shapeName);
			if (outReport)
				(*outReport)[shapeName] = std::move(report);
			continue;
		}

		wxLogMessage("Copying bone weights to '%s'...", shapeName);
		host.StartSubProgress(static_cast<int>(i) * inc, static_cast<int>(i) * inc + inc);

		if (options.copySkinTransform) {
			MatTransform globalToBaseShape = workAnim.GetTransformGlobalToShape(baseShape);
			MatTransform globalToShape = workAnim.GetTransformGlobalToShape(shape);

			if (options.transformGeometry && !globalToBaseShape.IsNearlyEqualTo(globalToShape)) {
				MatTransform shapeToBaseShape = globalToBaseShape.ComposeTransforms(globalToShape.InverseTransform());
				project.ApplyTransformToShapeGeometry(shape, shapeToBaseShape);
			}

			workAnim.SetTransformGlobalToShape(shape, globalToBaseShape);
			result.refresh |= RefreshFlags::ShapeList;
		}

		usp.usss.resize(usp.usss.size() + 1);
		usp.usss.back().shapeName = shapeName;

		std::unordered_map<uint16_t, float> mask;
		if (Mesh* m = GetMesh(shapeName))
			mask = MaskOps::GetMasked(*m);

		if (options.keepRigidParts)
			MaskRigidParts(project, shape, copied, mask, report.rigidParts);

		std::vector<std::string> mergedBones = copied;
		std::vector<std::string> shapeLockedBones = lockedBones;
		bool shapeSpreadWeight = bSpreadWeight;

		if (options.keepOtherBones) {
			// Bones of the shape that the reference doesn't have keep their weights. Reference bones left out of the
			// copy (excluded ones) are normalized with the copied bones as before.
			const std::vector<std::string>& referenceBones = workAnim.shapeBones[baseShape->name.get()];
			shapeLockedBones.clear();
			shapeSpreadWeight = false;
			for (auto& bone : bonesBefore) {
				if (std::find(copied.begin(), copied.end(), bone) != copied.end())
					continue;
				if (std::find(referenceBones.begin(), referenceBones.end(), bone) != referenceBones.end()) {
					mergedBones.push_back(bone);
					continue;
				}
				shapeLockedBones.push_back(bone);
				auto weights = workAnim.GetWeightsPtr(shapeName, bone);
				if (weights && !weights->empty())
					report.keptBones.push_back(bone);
			}
		}
		else {
			mergedBones.insert(mergedBones.end(), baseBones.begin() + nCopyBones, baseBones.end());

			// For full copy, also add shape-specific bones not already in baseBones
			if (options.selectedBones.empty()) {
				for (auto& b : bonesBefore)
					if (!std::binary_search(baseBones.begin(), baseBones.end(), b))
						mergedBones.push_back(b);
			}
		}

		project.CopyBoneWeights(shape,
								options.proximityRadius,
								options.maxResults,
								mask,
								mergedBones,
								static_cast<int>(copied.size()),
								shapeLockedBones,
								usp.usss.back(),
								shapeSpreadWeight);
		if (options.normalize)
			NormalizeCopiedWeights(workAnim, shapeName, mergedBones, mask, usp.usss.back());
		if (outReport)
			(*outReport)[shapeName] = std::move(report);
		for (auto& bw : usp.usss.back().boneWeights)
			bw.addedBone = std::find(bonesBefore.begin(), bonesBefore.end(), bw.boneName) == bonesBefore.end();
		host.EndProgress();
	}

	if (!usp.usss.empty())
		result.refresh |= ApplyShapeEdits(usp, false);

	project.morpher.ClearProximityCache();
	workAnim.CleanupBones();
	result.refresh |= RefreshFlags::Anim;
	return result;
}

OpResult ProjectOperations::NormalizeWeights(const std::vector<NiShape*>& shapes, UndoStateProject& usp, size_t* outChangedVertices) {
	AnimInfo& workAnim = *project.GetWorkAnim();
	usp.undoType = UndoType::Weight;

	OpResult result;
	size_t changedVertices = 0;
	for (NiShape* shape : shapes) {
		const std::string shapeName = shape->name.get();
		auto shapeBones = workAnim.shapeBones.find(shapeName);
		if (shapeBones == workAnim.shapeBones.end() || shapeBones->second.empty())
			continue;

		const size_t limit = project.GetBonesPerVertexLimit(shape);
		std::vector<float> influence = MaskOps::FixWeights(GetMesh(shapeName));

		// The weights of each vertex, by bone index
		std::vector<std::vector<std::pair<float, size_t>>> vertexWeights(shape->GetNumVertices());
		const std::vector<std::string>& bones = shapeBones->second;
		for (size_t bi = 0; bi < bones.size(); bi++) {
			auto weights = workAnim.GetWeightsPtr(shapeName, bones[bi]);
			if (!weights)
				continue;
			for (auto& w : *weights)
				if (w.first < vertexWeights.size() && w.second > 0.0f)
					vertexWeights[w.first].emplace_back(w.second, bi);
		}

		UndoStateShape uss;
		uss.shapeName = shapeName;
		uss.boneWeights.resize(bones.size());
		for (size_t bi = 0; bi < bones.size(); bi++)
			uss.boneWeights[bi].boneName = bones[bi];

		for (size_t v = 0; v < vertexWeights.size(); v++) {
			auto& weights = vertexWeights[v];
			if (weights.empty() || (v < influence.size() && influence[v] <= 0.0f))
				continue;

			// Keep the largest weights
			std::sort(weights.begin(), weights.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
			float sum = 0.0f;
			for (size_t i = 0; i < weights.size() && i < limit; i++)
				sum += weights[i].first;

			bool changed = false;
			for (size_t i = 0; i < weights.size(); i++) {
				float goal = i < limit ? weights[i].first / sum : 0.0f;
				if (std::fabs(goal - weights[i].first) < 1e-6f)
					continue;

				auto& bw = uss.boneWeights[weights[i].second].weights[static_cast<uint16_t>(v)];
				bw.startVal = weights[i].first;
				bw.endVal = goal;
				changed = true;
			}

			if (changed)
				changedVertices++;
		}

		uss.boneWeights.erase(std::remove_if(uss.boneWeights.begin(), uss.boneWeights.end(), [](const UndoStateBoneWeights& bw) { return bw.weights.empty(); }),
							  uss.boneWeights.end());
		if (!uss.boneWeights.empty())
			usp.usss.push_back(std::move(uss));
	}

	if (!usp.usss.empty()) {
		result.refresh |= ApplyShapeEdits(usp, false);
		result.refresh |= RefreshFlags::WeightDisplay;
	}

	if (outChangedVertices)
		*outChangedVertices = changedVertices;
	return result;
}

RefreshFlags ProjectOperations::ZeroSliders() {
	if (project.AllSlidersZero())
		return RefreshFlags::None;

	for (size_t s = 0; s < project.SliderCount(); s++) {
		if (project.SliderClamp(s))
			continue;

		project.SliderValue(s) = 0.0f;
	}

	return RefreshFlags::SliderValues | RefreshFlags::Meshes;
}

std::map<std::string, float> ProjectOperations::GetPresetValues(PresetCollection& presets, const std::string& preset, bool high) {
	std::map<std::string, float> values;
	for (size_t i = 0; i < project.SliderCount(); i++) {
		if (project.SliderClamp(i))
			continue;

		const std::string name = project.GetSliderName(i);
		float value = 0.0f;
		bool found = high ? presets.GetBigPreset(preset, name, value) : presets.GetSmallPreset(preset, name, value);

		if (!found) {
			// Zaps without a value in the preset are cleared so they don't show up as protruding shapes
			if (project.SliderZap(i)) {
				values[name] = 0.0f;
				continue;
			}

			// Sliders without a value in the preset fall back to their default for the chosen weight
			value = project.SliderDefault(i, high) / 100.0f;
		}

		if (project.SliderInvert(i))
			value = 1.0f - value;

		values[name] = value;
	}

	return values;
}

OpResult ProjectOperations::SetSliderValues(const std::map<std::string, float>& values) {
	for (auto& value : values)
		if (!project.ValidSlider(value.first))
			return OpResult::Fail("Slider '" + value.first + "' doesn't exist.");

	for (auto& value : values)
		project.SliderValue(value.first) = value.second;

	OpResult result;
	result.refresh = RefreshFlags::SliderValues | RefreshFlags::Meshes;
	return result;
}

OpResult ProjectOperations::SetSlidersChecked(const std::map<std::string, bool>& checked) {
	for (auto& check : checked) {
		if (!project.ValidSlider(check.first))
			return OpResult::Fail("Slider '" + check.first + "' doesn't exist.");
		if (!check.second && editor.bEditSlider && check.first == editor.activeSlider)
			return OpResult::Fail("Slider '" + check.first + "' is in edit mode, which keeps it checked.");
	}

	for (auto& check : checked)
		project.SliderShow(check.first) = check.second;

	OpResult result;
	result.refresh = RefreshFlags::SliderValues | RefreshFlags::Meshes;
	return result;
}

OpResult ProjectOperations::ConformSliders(const std::vector<NiShape*>& shapes, const ConformOptions& options) {
	if (!project.GetBaseShape())
		return OpResult::Fail("No reference shape is loaded.");

	IProjectHost& host = project.GetHost();

	OpResult result;
	result.refresh = ZeroSliders();

	project.InitConform();

	const int inc = shapes.empty() ? 0 : 100 / static_cast<int>(shapes.size()) - 1;
	for (size_t i = 0; i < shapes.size(); i++) {
		NiShape* shape = shapes[i];
		if (project.IsBaseShape(shape))
			continue;

		std::string shapeName = shape->name.get();
		wxLogMessage("Conforming '%s'...", shapeName);
		host.UpdateProgress(static_cast<int>(i) * inc, _("Conforming: ") + shapeName);
		host.StartSubProgress(static_cast<int>(i) * inc, static_cast<int>(i) * inc + inc);

		if (Mesh* m = GetMesh(shapeName))
			project.morpher.CopyMeshMask(m, shapeName);

		project.ConformShape(shape, options);
		host.EndProgress();
	}

	project.morpher.ClearProximityCache();
	project.morpher.UnlinkRefDiffData();

	result.refresh |= RefreshFlags::SliderData | RefreshFlags::PendingChanges;
	return result;
}

OpResult ProjectOperations::FixClipping(const std::vector<NiShape*>& shapes, ClippingFixMode mode, float strength, const std::vector<std::string>& sliderNames) {
	NiShape* refShape = project.GetBaseShape();
	if (!refShape)
		return OpResult::Fail("No reference shape is set.");

	ClippingFixOptions options;
	options.strength = std::max(0.0f, std::min(1.0f, strength));
	options.fixPokeThrough = true;

	OpResult result;
	if (options.strength <= 0.0f) {
		wxLogWarning("Fix clipping: strength is 0, nothing to do.");
		return result;
	}

	// How much of the fix each vertex takes: none where masked, all where unmasked, and a blend
	// on a soft mask border
	auto fixWeights = [&](NiShape* shape) { return MaskOps::FixWeights(GetMesh(shape->name.get())); };

	if (mode == ClippingFixMode::Shapes) {
		// Fix the base geometry of the shapes, with no sliders applied
		std::vector<Vector3> bodyVerts;
		std::vector<Triangle> bodyTris;
		project.GetWorkNif()->GetVertsForShape(refShape, bodyVerts);
		refShape->GetTriangles(bodyTris);

		for (auto* shape : shapes) {
			if (project.IsBaseShape(shape))
				continue;

			if (!ClippingFixer::IsEligibleForFix(*project.GetWorkNif(), shape))
				continue;

			std::vector<Vector3> outfitVerts;
			project.GetWorkNif()->GetVertsForShape(shape, outfitVerts);

			std::vector<Triangle> outfitTris;
			shape->GetTriangles(outfitTris);

			std::vector<Vector3> fixedVerts = outfitVerts;
			ClippingFixer::FixClipping(bodyVerts, bodyTris, fixedVerts, outfitTris, options);

			std::vector<float> weights = fixWeights(shape);
			for (size_t i = 0; i < weights.size() && i < fixedVerts.size(); i++)
				fixedVerts[i] = outfitVerts[i] + (fixedVerts[i] - outfitVerts[i]) * weights[i];

			bool changed = false;
			for (size_t i = 0; i < outfitVerts.size(); i++) {
				if (!(fixedVerts[i] - outfitVerts[i]).IsZero(true)) {
					changed = true;
					break;
				}
			}

			if (changed) {
				wxLogMessage("Fix clipping: fixed the base geometry of '%s'.", shape->name.get());
				project.GetWorkNif()->SetVertsForShape(shape, fixedVerts);
				result.refresh |= RefreshFlags::Meshes | RefreshFlags::PendingChanges;
			}
		}

		return result;
	}

	// Sliders mode: fix the clipping of each slider on its own
	std::vector<size_t> sliderIndices;
	if (sliderNames.empty()) {
		for (size_t i = 0; i < project.SliderCount(); i++) {
			if (project.activeSet[i].bZap || project.activeSet[i].bUV)
				continue;
			sliderIndices.push_back(i);
		}
	}
	else {
		for (const auto& name : sliderNames) {
			size_t idx;
			if (!project.SliderIndexFromName(name, idx))
				return OpResult::Fail("Slider '" + name + "' doesn't exist.");
			sliderIndices.push_back(idx);
		}
	}

	for (size_t si : sliderIndices) {
		std::string sliderName = project.GetSliderName(si);
		wxLogMessage("Fix clipping: processing slider '%s'...", sliderName);

		for (auto* shape : shapes) {
			if (project.IsBaseShape(shape))
				continue;

			TargetDataDiffs* diffSet = project.GetDiffSet(project.activeSet[si], shape);
			if (!diffSet || diffSet->empty())
				continue;

			std::vector<float> weights = fixWeights(shape);
			std::unordered_set<uint16_t> allowed;
			for (size_t i = 0; i < weights.size(); i++)
				if (weights[i] > 0.0f)
					allowed.insert(static_cast<uint16_t>(i));

			if (!weights.empty() && allowed.empty())
				continue;

			// Applies only this slider while calculating, other slider values don't matter
			TargetDataDiffs morphDiffs;
			project.CalcSliderClippingCorrection(shape, sliderName, options.strength, morphDiffs, weights.empty() ? nullptr : &allowed);

			for (auto& diff : morphDiffs)
				if (diff.first < weights.size())
					diff.second *= weights[diff.first];

			if (!morphDiffs.empty()) {
				wxLogMessage("Fix clipping: updated %zu vertices of '%s' for slider '%s'.", morphDiffs.size(), shape->name.get(), sliderName);
				project.UpdateMorphResult(shape, sliderName, morphDiffs);
				result.refresh |= RefreshFlags::Meshes | RefreshFlags::SliderData | RefreshFlags::PendingChanges;
			}
		}
	}

	return result;
}

OpResult ProjectOperations::FixClippingCombination(const std::vector<NiShape*>& shapes,
													 const std::map<std::string, float>& values,
													 const std::vector<std::string>& receivers,
													 float strength,
													 size_t* outChanged) {
	NiShape* refShape = project.GetBaseShape();
	if (!refShape)
		return OpResult::Fail("No reference shape is set.");
	if (values.empty())
		return OpResult::Fail("The combination has no slider values.");

	for (auto& value : values)
		if (!project.ValidSlider(value.first))
			return OpResult::Fail("Slider '" + value.first + "' doesn't exist.");

	// The sliders taking the fix: they need a value in the combination to divide by
	std::vector<std::string> targets = receivers;
	if (targets.empty()) {
		for (auto& value : values) {
			size_t index = 0;
			project.SliderIndexFromName(value.first, index);
			if (value.second != 0.0f && !project.SliderZap(index) && !project.SliderUV(index))
				targets.push_back(value.first);
		}
	}
	for (auto& target : targets) {
		size_t index = 0;
		if (!project.SliderIndexFromName(target, index))
			return OpResult::Fail("Slider '" + target + "' doesn't exist.");
		if (project.SliderZap(index) || project.SliderUV(index))
			return OpResult::Fail("Slider '" + target + "' is a zap or UV slider, it has no morph to take the fix.");
		auto value = values.find(target);
		if (value == values.end() || value->second == 0.0f)
			return OpResult::Fail("Slider '" + target + "' needs a value other than 0 in the combination to take a part of the fix.");
	}
	if (targets.empty())
		return OpResult::Fail("No slider of the combination can take the fix.");

	ClippingFixOptions options;
	options.strength = std::clamp(strength, 0.0f, 1.0f);
	options.fixPokeThrough = true;

	OpResult result;
	if (options.strength <= 0.0f)
		return result;

	// Measured unposed with only the combination, like the sliders mode measures each slider on its own
	std::vector<float> savedValues;
	for (size_t i = 0; i < project.SliderCount(); i++) {
		savedValues.push_back(project.SliderValue(i));
		project.SliderValue(i) = 0.0f;
	}
	// Zaps hide vertices rather than move them, so they stay off
	for (auto& value : values) {
		size_t index = 0;
		project.SliderIndexFromName(value.first, index);
		if (!project.SliderZap(index))
			project.SliderValue(value.first) = value.second;
	}

	std::vector<Vector3> bodyVerts;
	std::vector<Triangle> bodyTris;
	project.GetMorphedVerts(refShape, bodyVerts);
	refShape->GetTriangles(bodyTris);

	size_t changed = 0;
	for (auto* shape : shapes) {
		if (project.IsBaseShape(shape) || !ClippingFixer::IsEligibleForFix(*project.GetWorkNif(), shape))
			continue;

		std::vector<Vector3> live;
		project.GetMorphedVerts(shape, live);
		std::vector<Triangle> tris;
		shape->GetTriangles(tris);

		std::vector<Vector3> fixed = live;
		ClippingFixer::FixClipping(bodyVerts, bodyTris, fixed, tris, options);
		std::vector<float> weights = MaskOps::FixWeights(GetMesh(shape->name.get()));

		std::map<std::string, std::vector<Vector3>> deltas;
		for (auto& target : targets)
			GetSliderDeltas(shape, target, deltas[target]);

		std::map<std::string, TargetDataDiffs> updates;
		for (size_t v = 0; v < live.size() && v < fixed.size(); v++) {
			Vector3 correction = fixed[v] - live[v];
			if (v < weights.size())
				correction *= weights[v];
			if (correction.IsZero(true))
				continue;

			// Each slider takes the part of the push that matches how much it moves the vertex
			std::map<std::string, float> share;
			float sum = 0.0f;
			for (auto& target : targets) {
				float s = std::fabs(values.at(target)) * (v < deltas[target].size() ? deltas[target][v].length() : 0.0f);
				share[target] = s;
				sum += s;
			}
			if (sum <= 1e-6f) {
				// None of them moves it, so the slider with the largest value takes it all
				auto largest = std::max_element(targets.begin(), targets.end(), [&](const auto& a, const auto& b) { return std::fabs(values.at(a)) < std::fabs(values.at(b)); });
				share[*largest] = 1.0f;
				sum = 1.0f;
			}

			for (auto& target : targets) {
				if (share[target] <= 0.0f)
					continue;
				// A slider set low in the combination would need its morph changed many times over to take its part,
				// which shows as a spike when it's set high on its own: it takes at most twice its part
				const float value = values.at(target);
				const float divisor = std::copysign(std::max(std::fabs(value), 0.5f), value);
				Vector3 part = correction * (share[target] / sum) / divisor;
				updates[target][static_cast<uint16_t>(v)] = Mesh::TransformDiffNifToMesh(part);
			}
			changed++;
		}

		for (auto& update : updates) {
			if (update.second.empty())
				continue;
			wxLogMessage("Fix clipping: updated %zu vertices of '%s' for slider '%s' in the combination.", update.second.size(), shape->name.get(), update.first);
			project.UpdateMorphResult(shape, update.first, update.second);
			result.refresh |= RefreshFlags::Meshes | RefreshFlags::SliderData | RefreshFlags::PendingChanges;
		}
	}

	for (size_t i = 0; i < savedValues.size() && i < project.SliderCount(); i++)
		project.SliderValue(i) = savedValues[i];

	if (outChanged)
		*outChanged = changed;
	return result;
}

OpResult ProjectOperations::GetSliderDeltas(NiShape* shape, const std::string& sliderName, std::vector<Vector3>& outDeltas) {
	if (!shape)
		return OpResult::Fail("Shape doesn't exist.");
	if (!project.ValidSlider(sliderName))
		return OpResult::Fail("Slider '" + sliderName + "' doesn't exist.");

	outDeltas.assign(shape->GetNumVertices(), Vector3());
	project.GetSliderDiff(shape, sliderName, outDeltas);
	return OpResult();
}

OpResult ProjectOperations::SetSliderDeltas(NiShape* shape, const std::string& sliderName, const std::unordered_map<uint16_t, Vector3>& deltas, bool add) {
	std::vector<Vector3> current;
	OpResult result = GetSliderDeltas(shape, sliderName, current);
	if (!result.ok)
		return result;

	std::unordered_map<uint16_t, Vector3> updates;
	for (auto& delta : deltas) {
		if (delta.first >= current.size())
			return OpResult::Fail("Vertex " + std::to_string(delta.first) + " doesn't exist.");

		Vector3 change = add ? delta.second : delta.second - current[delta.first];
		if (!change.IsZero(true))
			updates[delta.first] = Mesh::TransformDiffNifToMesh(change);
	}

	if (updates.empty())
		return result;

	project.UpdateMorphResult(shape, sliderName, updates);
	result.refresh = RefreshFlags::Meshes | RefreshFlags::SliderData | RefreshFlags::PendingChanges;
	return result;
}

OpResult ProjectOperations::ScaleSliderDeltas(NiShape* shape, const std::string& sliderName, float factor) {
	if (!shape)
		return OpResult::Fail("Shape doesn't exist.");
	if (!project.ValidSlider(sliderName))
		return OpResult::Fail("Slider '" + sliderName + "' doesn't exist.");

	// Masked vertices keep their deltas, partly masked ones a share. UV morphs are scaled as a whole.
	size_t sliderIndex = 0;
	project.SliderIndexFromName(sliderName, sliderIndex);
	std::vector<float> weights = project.SliderUV(sliderIndex) ? std::vector<float>() : MaskOps::FixWeights(GetMesh(shape->name.get()));
	if (weights.empty())
		project.ScaleMorphResult(shape, sliderName, factor);
	else {
		std::vector<Vector3> deltas;
		GetSliderDeltas(shape, sliderName, deltas);
		TargetDataDiffs updates;
		for (size_t i = 0; i < deltas.size() && i < weights.size(); i++) {
			Vector3 change = deltas[i] * ((factor - 1.0f) * weights[i]);
			if (!change.IsZero(true))
				updates[static_cast<uint16_t>(i)] = Mesh::TransformDiffNifToMesh(change);
		}
		if (!updates.empty())
			project.UpdateMorphResult(shape, sliderName, updates);
	}

	OpResult result;
	result.refresh = RefreshFlags::Meshes | RefreshFlags::SliderData | RefreshFlags::PendingChanges;
	return result;
}

OpResult ProjectOperations::SmoothSliderDeltas(NiShape* shape, const std::string& sliderName, int iterations, float strength) {
	if (!shape)
		return OpResult::Fail("Shape doesn't exist.");
	if (project.IsBaseShape(shape))
		return OpResult::Fail("The morphs of the reference shape can't be smoothed.");
	if (!project.ValidSlider(sliderName))
		return OpResult::Fail("Slider '" + sliderName + "' doesn't exist.");

	OpResult result;
	if (!project.SmoothSliderDiff(shape, sliderName, iterations, strength))
		return result;
	result.refresh = RefreshFlags::Meshes | RefreshFlags::SliderData | RefreshFlags::PendingChanges;
	return result;
}

std::unique_ptr<EditSnapshot> ProjectOperations::CaptureSnapshot() {
	auto snapshot = std::make_unique<EditSnapshot>();
	snapshot->project = project.CaptureSnapshot();

	for (auto& shapeName : project.GetWorkNif()->GetShapeNames())
		if (Mesh* m = GetMesh(shapeName))
			snapshot->masks[shapeName] = MaskOps::GetMask(*m);

	return snapshot;
}

RefreshFlags ProjectOperations::RestoreSnapshot(const EditSnapshot& snapshot) {
	if (!snapshot.project)
		return RefreshFlags::None;

	project.RestoreSnapshot(*snapshot.project);

	// Slider edit mode refers to a slider that might not exist anymore
	editor.activeSlider.clear();
	editor.bEditSlider = false;

	return RefreshFlags::ShapeList | RefreshFlags::SliderSet | RefreshFlags::SliderValues | RefreshFlags::Meshes | RefreshFlags::SliderData
		| RefreshFlags::Anim | RefreshFlags::PendingChanges;
}

void ProjectOperations::RestoreMasks(const EditSnapshot& snapshot) {
	for (auto& mask : snapshot.masks)
		if (Mesh* m = GetMesh(mask.first))
			MaskOps::SetMask(*m, mask.second);
}

RefreshFlags ProjectOperations::SetPreviewPose(const PoseData& pose) {
	pose.ApplyToSkeleton(project.GetSkeleton());
	project.bPose = true;
	return RefreshFlags::Pose | RefreshFlags::Meshes;
}

RefreshFlags ProjectOperations::ClearPreviewPose() {
	project.bPose = false;
	return RefreshFlags::Pose | RefreshFlags::Meshes;
}

void ProjectOperations::ResetPose() {
	std::vector<std::string> bones;
	project.GetSkeleton().GetBoneNames(bones);

	for (const std::string& boneName : bones) {
		AnimBone* bone = project.GetSkeleton().GetBonePtr(boneName);
		if (!bone || bone->IsUnposed())
			continue;

		bone->poseRotVec = Vector3(0.0f, 0.0f, 0.0f);
		bone->poseTranVec = Vector3(0.0f, 0.0f, 0.0f);
		bone->poseScale = 1.0f;
		bone->UpdatePoseTransform();
	}
}

WeightBrushBones ProjectOperations::GetWeightBrushBones(const std::string& xMirrorBone) {
	WeightBrushBones bones;

	std::vector<std::string> normBones, notNormBones;
	GetNormalizeBones(&normBones, &notNormBones);

	const std::string& activeBone = editor.activeBone;
	bones.boneNames.push_back(activeBone);

	if (!xMirrorBone.empty()) {
		bones.boneNames.push_back(xMirrorBone);
		bones.xMirrorBone = true;
	}

	for (auto& bone : normBones) {
		if (bone != activeBone && bone != xMirrorBone) {
			bones.boneNames.push_back(bone);
			bones.spreadWeight = true;
		}
	}

	for (auto& bone : notNormBones) {
		if (bone == activeBone || bone == xMirrorBone)
			continue;

		if (bones.spreadWeight)
			bones.lockedBoneNames.push_back(bone);
		else
			bones.boneNames.push_back(bone);
	}

	return bones;
}

void ProjectOperations::UpdateShapeFromMesh(NiShape* shape) {
	if (Mesh* m = GetMesh(shape->name.get())) {
		project.UpdateShapeFromMesh(shape, m);
		return;
	}

	// Without a mesh, bake the live (slider-applied) vertices into the shape instead
	std::vector<Vector3> liveVerts;
	project.GetLiveVerts(shape, liveVerts);
	if (!liveVerts.empty())
		project.GetWorkNif()->SetVertsForShape(shape, liveVerts);
}

OpResult ProjectOperations::AnalyzeSlider(NiShape* shape, const std::string& sliderName, MeshAnalysis::MorphStats& outStats) {
	std::vector<Vector3> deltas;
	OpResult result = GetSliderDeltas(shape, sliderName, deltas);
	if (!result.ok)
		return result;

	std::vector<Triangle> tris;
	shape->GetTriangles(tris);
	outStats = MeshAnalysis::AnalyzeMorph(tris, deltas);
	return result;
}

OpResult ProjectOperations::AnalyzeClipping(NiShape* shape, MeshAnalysis::PenetrationStats& outStats, float nearDistance) {
	NiShape* baseShape = project.GetBaseShape();
	if (!baseShape)
		return OpResult::Fail("No reference shape is loaded.");
	if (!shape || shape == baseShape)
		return OpResult::Fail("Choose a shape other than the reference.");

	std::vector<Vector3> bodyVerts, outfitVerts;
	project.GetLiveVerts(baseShape, bodyVerts);
	project.GetLiveVerts(shape, outfitVerts);

	std::vector<Triangle> bodyTris;
	baseShape->GetTriangles(bodyTris);

	outStats = MeshAnalysis::AnalyzePenetration(outfitVerts, bodyVerts, bodyTris, nearDistance);
	return OpResult();
}

OpResult ProjectOperations::AnalyzeWeights(NiShape* shape, MeshAnalysis::WeightStats& outStats, int influenceLimit) {
	if (!shape)
		return OpResult::Fail("Shape doesn't exist.");

	AnimInfo& workAnim = *project.GetWorkAnim();
	std::string shapeName = shape->name.get();

	std::vector<const std::unordered_map<uint16_t, float>*> boneWeights;
	auto shapeBones = workAnim.shapeBones.find(shapeName);
	if (shapeBones != workAnim.shapeBones.end())
		for (auto& bone : shapeBones->second)
			boneWeights.push_back(workAnim.GetWeightsPtr(shapeName, bone));

	outStats = MeshAnalysis::AnalyzeWeights(shape->GetNumVertices(), boneWeights, influenceLimit);
	return OpResult();
}

void ProjectOperations::FillWeightColors(const std::string& bone, const std::vector<NiShape*>& shapes) {
	auto fillFromBone = [&](NiShape* shape) {
		Mesh* m = GetMesh(shape->name.get());
		if (!m)
			return;

		m->WeightFill(0.0f);
		if (auto weights = project.GetWorkAnim()->GetWeightsPtr(shape->name.get(), bone))
			for (auto& bw : *weights)
				m->weight[bw.first] = bw.second;

		m->QueueUpdate(Mesh::UpdateType::Weight);
	};

	for (auto& s : project.GetWorkNif()->GetShapes()) {
		if (Mesh* m = GetMesh(s->name.get())) {
			m->WeightFill(0.0f);
			m->QueueUpdate(Mesh::UpdateType::Weight);
		}
	}

	if (bone.empty())
		return;

	for (auto* shape : shapes)
		if (!project.IsBaseShape(shape))
			fillFromBone(shape);

	// The weights of the reference are always shown, for comparison
	if (NiShape* baseShape = project.GetBaseShape())
		fillFromBone(baseShape);
}

OpResult ProjectOperations::LoadReference(const ReferenceSource& source, std::vector<std::string>* outAddOnSliders) {
	if (source.file.empty())
		return OpResult::Fail("No reference file was given.");

	wxString ext = wxFileName(wxString::FromUTF8(source.file)).GetExt().Lower();

	int err = 0;
	if (ext == "nif")
		err = project.LoadReferenceNif(source.file, source.shape, source.mergeSliders, source.mergeZaps);
	else if (!source.set.empty())
		err = project.LoadReference(source.file, source.set, source.shape, source.mergeSliders, source.mergeZaps, source.appendNewSliders);
	else
		err = project.LoadReferenceTemplate(source.file, source.set, source.shape, source.loadAll, source.mergeSliders, source.mergeZaps, source.appendNewSliders);

	if (err)
		return OpResult::Fail("Loading the reference failed with error " + std::to_string(err) + ".");

	if (source.loadAddOns && ext != "nif") {
		std::vector<std::string> addOnSliders = LoadReferenceAddOns();
		if (outAddOnSliders)
			*outAddOnSliders = std::move(addOnSliders);
	}

	project.SetTextures();

	OpResult result;
	result.refresh = RefreshFlags::ShapeList | RefreshFlags::SliderSet | RefreshFlags::SliderValues | RefreshFlags::Meshes | RefreshFlags::Anim
		| RefreshFlags::PendingChanges;
	return result;
}

std::vector<std::string> ProjectOperations::LoadReferenceAddOns() {
	std::vector<std::string> addOnSliders = project.LoadReferenceAddOns();

	// An add-on of an outfit conforms only the new sliders, the others are its base project's
	if (!addOnSliders.empty() && project.activeSet.IsAddOn())
		for (size_t i = 0; i < project.SliderCount(); i++)
			project.SliderShow(i) = std::find(addOnSliders.begin(), addOnSliders.end(), project.GetSliderName(i)) != addOnSliders.end();

	return addOnSliders;
}

OpResult ProjectOperations::AddProject(const std::string& file, const std::string& set, bool appendNewSliders) {
	int err = project.AddFromSliderSet(file, set, false, appendNewSliders);
	if (err)
		return OpResult::Fail("Adding the project failed with error " + std::to_string(err) + ".");

	project.SetTextures();

	OpResult result;
	result.refresh = RefreshFlags::ShapeList | RefreshFlags::SliderSet | RefreshFlags::SliderValues | RefreshFlags::Meshes | RefreshFlags::Anim
		| RefreshFlags::PendingChanges;
	return result;
}

OpResult ProjectOperations::SaveProject(const SaveProjectOptions& options) {
	if (options.sliderSetFile.empty() || options.outputFileName.empty())
		return OpResult::Fail("A slider set file and an output file name are needed to save.");

	if (!options.sfMorphTargetShape.empty() && !project.GetWorkNif()->FindBlockByName<NiShape>(options.sfMorphTargetShape))
		wxLogWarning("Starfield morph target shape '%s' not found in the project.", options.sfMorphTargetShape);

	std::string error = project.Save(wxFileName(wxString::FromUTF8(options.sliderSetFile)),
									 wxString::FromUTF8(options.displayName),
									 wxString::FromUTF8(options.shapeDataFolder),
									 wxString::FromUTF8(options.shapeDataFile),
									 wxString::FromUTF8(options.outputDataPath),
									 wxString::FromUTF8(options.outputFileName),
									 options.genWeights,
									 options.copyReference,
									 project.bPreventMorphFile,
									 project.bKeepZappedShapes,
									 wxString::FromUTF8(options.sfMorphPath),
									 wxString::FromUTF8(options.sfMorphTargetShape));

	if (!error.empty())
		return OpResult::Fail(error);

	return OpResult();
}

OpResult ProjectOperations::ExportFile(const std::string& fileName, const ExportOptions& options) {
	wxString ext = wxFileName(wxString::FromUTF8(fileName)).GetExt().Lower();

	std::vector<NiShape*> shapes;
	for (auto* s : project.GetWorkNif()->GetShapes()) {
		if (!options.shapes.empty()) {
			if (std::find(options.shapes.begin(), options.shapes.end(), s->name.get()) != options.shapes.end())
				shapes.push_back(s);
		}
		else if (options.withReference || !project.IsBaseShape(s))
			shapes.push_back(s);
	}

	if (shapes.size() < options.shapes.size())
		return OpResult::Fail("Some of the shapes to export don't exist.");

	const wxString folder = wxFileName(wxString::FromUTF8(fileName)).GetPath();
	if (!folder.empty() && !wxFileName::DirExists(folder) && !wxFileName::Mkdir(folder, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL))
		return OpResult::Fail("The folder '" + std::string(folder.ToUTF8().data()) + "' couldn't be created.");

	int err = 0;
	if (ext == "nif" && !options.shapes.empty()) {
		// Like Export Selected Shapes in the window
		err = project.ExportShapeNIF(fileName, options.shapes);
	}
	else if (ext == "nif") {
		// Writes the live mesh positions and normals, the same as the window
		std::vector<Mesh*> shapeMeshes;
		for (auto* s : shapes)
			if (Mesh* m = GetMesh(s->name.get()))
				shapeMeshes.push_back(m);

		err = project.ExportNIF(fileName, shapeMeshes, options.withReference);
	}
	else if (ext == "obj")
		err = project.ExportOBJ(fileName, shapes, options.global);
	else if (ext == "fbx") {
#ifdef USE_FBXSDK
		err = project.ExportFBX(fileName, shapes, options.global);
#else
		return OpResult::Fail("FBX export isn't available in this build.");
#endif
	}
	else if (ext == "osd")
		err = project.SaveSliderData(fileName) ? 0 : 1;
	else if (ext == "tri" && options.headTri) {
		if (shapes.size() != 1)
			return OpResult::Fail("A head TRI file is written for one shape.");
		err = project.WriteHeadTRI(shapes.front(), fileName) ? 0 : 1;
	}
	else if (ext == "tri")
		err = project.WriteMorphTRI(fileName) ? 0 : 1;
	else
		return OpResult::Fail("Files with the extension '" + std::string(ext.ToUTF8().data()) + "' can't be exported.");

	if (err)
		return OpResult::Fail("Exporting '" + fileName + "' failed with error " + std::to_string(err) + ".");

	return OpResult();
}

OpResult ProjectOperations::ShowHeatmap(NiShape* shape, const std::vector<float>& values, float minValue, float maxValue) {
	if (!shape)
		return OpResult::Fail("Shape doesn't exist.");

	Mesh* m = GetMesh(shape->name.get());
	if (!m || !m->vcolors)
		return OpResult::Fail("The shape has no mesh to color.");
	if (static_cast<int>(values.size()) != m->nVerts)
		return OpResult::Fail("There has to be one value per vertex.");

	const float range = maxValue - minValue;
	for (int i = 0; i < m->nVerts; i++) {
		if (values[i] == FLT_MAX)
			m->vcolors[i] = Vector3(0.5f, 0.5f, 0.5f);
		else
			m->vcolors[i] = MeshAnalysis::HeatmapColor(range > 0.0f ? (values[i] - minValue) / range : 0.0f);

		if (m->valpha)
			m->valpha[i] = 1.0f;
	}

	m->overrideVertexColors = true;
	m->QueueUpdate(Mesh::UpdateType::VertexColors);
	m->QueueUpdate(Mesh::UpdateType::VertexAlpha);

	OpResult result;
	result.refresh = RefreshFlags::Shaders;
	return result;
}

OpResult ProjectOperations::CompareToProject(const std::string& file,
											 const std::string& set,
											 const std::map<std::string, std::string>& shapeMap,
											 ProjectComparison& outComparison) {
	outComparison = ProjectComparison();

	// Unattended and without loading the skeleton both projects share, so the open project isn't affected
	OutfitProject other(project.GetSkeleton(), nullptr, false);

	// A project from another BodySlide folder has its ShapeData next to its SliderSets
	std::string shapeDataPath;
	wxFileName fileName(wxString::FromUTF8(file));
	if (fileName.GetDirCount() > 0 && fileName.GetDirs().Last().IsSameAs("SliderSets", false)) {
		fileName.RemoveLastDir();
		fileName.AppendDir("ShapeData");
		shapeDataPath = fileName.GetPath().ToUTF8().data();
	}

	if (int err = other.LoadFromSliderSet(file, set, nullptr, shapeDataPath))
		return OpResult::Fail("Loading '" + set + "' from '" + file + "' failed with error " + std::to_string(err) + ".");

	std::set<std::string> sliderNames;
	for (size_t i = 0; i < project.SliderCount(); i++)
		if (!project.SliderUV(i))
			sliderNames.insert(project.GetSliderName(i));
	for (size_t i = 0; i < other.SliderCount(); i++)
		if (!other.SliderUV(i))
			sliderNames.insert(other.GetSliderName(i));

	for (auto* shape : project.GetWorkNif()->GetShapes()) {
		if (project.IsBaseShape(shape))
			continue;

		std::string shapeName = shape->name.get();
		auto mapped = shapeMap.find(shapeName);
		std::string otherName = mapped != shapeMap.end() ? mapped->second : shapeName;

		NiShape* otherShape = other.GetWorkNif()->FindBlockByName<NiShape>(otherName);
		if (!otherShape) {
			outComparison.skippedShapes.emplace_back(shapeName, "no shape '" + otherName + "' in the other project");
			continue;
		}

		const size_t vertexCount = shape->GetNumVertices();
		if (otherShape->GetNumVertices() != vertexCount) {
			outComparison.skippedShapes.emplace_back(shapeName, "different vertex count");
			continue;
		}

		for (auto& sliderName : sliderNames) {
			std::vector<Vector3> here(vertexCount), there(vertexCount);
			bool hasHere = project.ValidSlider(sliderName);
			bool hasThere = other.ValidSlider(sliderName);
			if (hasHere)
				project.GetSliderDiff(shape, sliderName, here);
			if (hasThere)
				other.GetSliderDiff(otherShape, sliderName, there);

			ProjectComparison::SliderDifference difference;
			difference.shape = shapeName;
			difference.slider = sliderName;
			difference.onlyHere = !hasThere;
			difference.onlyThere = !hasHere;
			difference.deltas = MeshAnalysis::CompareDeltas(here, there);
			outComparison.sliders.push_back(difference);
		}

		AnimInfo& hereAnim = *project.GetWorkAnim();
		AnimInfo& thereAnim = *other.GetWorkAnim();
		std::set<std::string> bones;
		if (auto it = hereAnim.shapeBones.find(shapeName); it != hereAnim.shapeBones.end())
			bones.insert(it->second.begin(), it->second.end());
		if (auto it = thereAnim.shapeBones.find(otherName); it != thereAnim.shapeBones.end())
			bones.insert(it->second.begin(), it->second.end());

		for (auto& bone : bones) {
			auto hereWeights = hereAnim.GetWeightsPtr(shapeName, bone);
			auto thereWeights = thereAnim.GetWeightsPtr(otherName, bone);

			std::set<uint16_t> vertices;
			if (hereWeights)
				for (auto& w : *hereWeights)
					vertices.insert(w.first);
			if (thereWeights)
				for (auto& w : *thereWeights)
					vertices.insert(w.first);

			if (vertices.empty())
				continue;

			auto weightOf = [](const std::unordered_map<uint16_t, float>* weights, uint16_t v) {
				if (!weights)
					return 0.0f;
				auto it = weights->find(v);
				return it != weights->end() ? it->second : 0.0f;
			};

			ProjectComparison::WeightDifference difference;
			difference.shape = shapeName;
			difference.bone = bone;
			difference.vertices = vertices.size();

			double sum = 0.0;
			for (uint16_t v : vertices) {
				float error = std::fabs(weightOf(hereWeights, v) - weightOf(thereWeights, v));
				sum += error;
				difference.maxError = std::max(difference.maxError, error);
			}
			difference.meanError = static_cast<float>(sum / static_cast<double>(vertices.size()));
			outComparison.weights.push_back(difference);
		}
	}

	return OpResult();
}

ZapSource ProjectOperations::CaptureZaps(OutfitProject& fromProject, NiShape* shape, const std::vector<std::string>& sliderNames) {
	ZapSource source;
	if (!shape)
		return source;

	source.shapeName = shape->name.get();
	fromProject.GetWorkNif()->GetVertsForShape(shape, source.verts);
	shape->GetTriangles(source.tris);

	for (size_t i = 0; i < fromProject.SliderCount(); i++) {
		SliderData& slider = fromProject.activeSet[i];
		if (!slider.bZap)
			continue;
		if (!sliderNames.empty() && std::find(sliderNames.begin(), sliderNames.end(), slider.name) == sliderNames.end())
			continue;

		ZapSource::Zap zap;
		zap.zapped = fromProject.GetZappedVertices(shape, slider.name);
		if (std::find(zap.zapped.begin(), zap.zapped.end(), true) == zap.zapped.end())
			continue;

		zap.defSmallValue = slider.defSmallValue;
		zap.defBigValue = slider.defBigValue;
		zap.hidden = slider.bHidden;
		source.zaps[slider.name] = std::move(zap);
	}

	return source;
}

OpResult ProjectOperations::CaptureZapsFromProject(const std::string& file,
												   const std::string& set,
												   const std::string& shapeName,
												   const std::vector<std::string>& sliderNames,
												   ZapSource& outSource) {
	// Unattended and without loading the skeleton both projects share, so the open project isn't affected
	OutfitProject other(project.GetSkeleton(), nullptr, false);

	std::string shapeDataPath;
	wxFileName fileName(wxString::FromUTF8(file));
	if (fileName.GetDirCount() > 0 && fileName.GetDirs().Last().IsSameAs("SliderSets", false)) {
		fileName.RemoveLastDir();
		fileName.AppendDir("ShapeData");
		shapeDataPath = fileName.GetPath().ToUTF8().data();
	}

	if (int err = other.LoadFromSliderSet(file, set, nullptr, shapeDataPath))
		return OpResult::Fail("Loading '" + set + "' from '" + file + "' failed with error " + std::to_string(err) + ".");

	NiShape* shape = other.GetWorkNif()->FindBlockByName<NiShape>(shapeName);
	if (!shape)
		shape = other.GetWorkNif()->FindBlockByName<NiShape>(other.activeSet.TargetToShape(shapeName));
	if (!shape)
		return OpResult::Fail("'" + set + "' has no shape or target '" + shapeName + "'.");

	for (auto& name : sliderNames) {
		size_t index = 0;
		if (!other.SliderIndexFromName(name, index) || !other.SliderZap(index))
			return OpResult::Fail("'" + set + "' has no zap slider '" + name + "'.");
	}

	outSource = CaptureZaps(other, shape, sliderNames);
	return OpResult();
}

OpResult ProjectOperations::ApplyZaps(const ZapSource& source, NiShape* target, float maxDistance, std::vector<ZapTransfer>& outTransfers) {
	outTransfers.clear();
	if (!target)
		return OpResult::Fail("Shape doesn't exist.");

	OpResult result;
	if (source.zaps.empty())
		return result;

	std::vector<Vector3> verts;
	project.GetWorkNif()->GetVertsForShape(target, verts);
	auto closest = MeshAnalysis::ClosestSurfacePoints(source.verts, source.tris, verts, maxDistance);

	// The source vertex each target vertex takes its zaps from: the corner of the closest triangle nearest to it
	std::vector<int> nearest(verts.size(), -1);
	for (size_t v = 0; v < verts.size(); v++) {
		const MeshAnalysis::SurfacePoint& sp = closest[v];
		if (sp.triangle < 0)
			continue;

		const Triangle& t = source.tris[sp.triangle];
		if (sp.u >= sp.v && sp.u >= sp.w)
			nearest[v] = t.p1;
		else if (sp.v >= sp.w)
			nearest[v] = t.p2;
		else
			nearest[v] = t.p3;
	}

	for (auto& zap : source.zaps) {
		ZapTransfer transfer;
		transfer.slider = zap.first;
		transfer.sourceZapped = static_cast<size_t>(std::count(zap.second.zapped.begin(), zap.second.zapped.end(), true));

		size_t index = 0;
		if (!project.SliderIndexFromName(zap.first, index)) {
			index = project.activeSet.CreateSlider(zap.first);
			project.activeSet[index].bZap = true;
			project.activeSet[index].defSmallValue = zap.second.defSmallValue;
			project.activeSet[index].defBigValue = zap.second.defBigValue;
			project.activeSet[index].bHidden = zap.second.hidden;
			transfer.created = true;
			result.refresh |= RefreshFlags::SliderSet;
		}
		else if (!project.SliderZap(index))
			return OpResult::Fail("Slider '" + zap.first + "' isn't a zap slider here.");

		std::vector<bool> zapped(verts.size(), false);
		for (size_t v = 0; v < verts.size(); v++) {
			if (nearest[v] >= 0 && static_cast<size_t>(nearest[v]) < zap.second.zapped.size() && zap.second.zapped[nearest[v]]) {
				zapped[v] = true;
				transfer.zapped++;
			}
		}

		project.SetZappedVertices(target, zap.first, zapped);
		outTransfers.push_back(transfer);
	}

	result.refresh |= RefreshFlags::SliderData | RefreshFlags::Meshes | RefreshFlags::PendingChanges;
	return result;
}
