/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "Anim.h"
#include "utils/ConfigurationManager.h"
#include "NifUtil.hpp"
#include "utils/StringStuff.h"
#include <algorithm>
#include <unordered_set>
#include <wx/filename.h>
#include <wx/log.h>

using namespace nifly;

bool AnimInfo::AddShapeBone(const std::string& shape, const std::string& boneName, const std::optional<MatTransform>& skinToBone) {
	for (auto& bone : shapeBones[shape])
		if (!bone.compare(boneName))
			return false;

	auto& skin = shapeSkinning[shape];
	auto bind = skinToBone;
	if (!bind && LacksSkeletonBind(boneName))
		bind = FindBindOnOtherShape(shape, boneName);

	skin.boneNames[boneName] = shapeBones[shape].size();
	shapeBones[shape].push_back(boneName);
	GetSkeleton().RefBone(boneName);
	if (bind)
		SetXFormSkinToBone(shape, boneName, *bind);
	else
		RecalcXFormSkinToBone(shape, boneName);
	return true;
}

bool AnimInfo::LacksSkeletonBind(const std::string& boneName) const {
	return refNif && refNif->GetHeader().GetVersion().IsSF() && !GetSkeleton().GetBonePtr(boneName);
}

std::optional<MatTransform> AnimInfo::BindFromShape(const std::string& sourceShape, const std::string& targetShape, const std::string& boneName) const {
	auto source = shapeSkinning.find(sourceShape);
	auto target = shapeSkinning.find(targetShape);
	if (source == shapeSkinning.end() || target == shapeSkinning.end())
		return std::nullopt;
	auto bone = source->second.boneNames.find(boneName);
	if (bone == source->second.boneNames.end())
		return std::nullopt;
	auto weights = source->second.boneWeights.find(bone->second);
	if (weights == source->second.boneWeights.end() || weights->second.guessedBind)
		return std::nullopt;

	// target skin -> global -> source skin -> bone
	return weights->second.xformSkinToBone.ComposeTransforms(source->second.xformGlobalToSkin)
		.ComposeTransforms(target->second.xformGlobalToSkin.InverseTransform());
}

std::optional<MatTransform> AnimInfo::FindBindOnOtherShape(const std::string& targetShape, const std::string& boneName) const {
	// shapeBones is ordered, so the same shape provides the bind every time
	for (auto& shape : shapeBones) {
		if (shape.first == targetShape)
			continue;

		if (auto bind = BindFromShape(shape.first, targetShape, boneName))
			return bind;
	}

	return std::nullopt;
}

std::optional<MatTransform> AnimInfo::GetMissingBoneTransformForCopy(const std::string& sourceShape, const std::string& targetShape, const std::string& boneName) const {
	if (!LacksSkeletonBind(boneName))
		return std::nullopt;

	return BindFromShape(sourceShape, targetShape, boneName);
}

bool AnimInfo::RemoveShapeBone(const std::string& shape, const std::string& boneName) {
	auto& bones = shapeBones[shape];
	if (std::find(bones.begin(), bones.end(), boneName) == bones.end())
		return false;

	bones.erase(std::remove(bones.begin(), bones.end(), boneName), bones.end());
	shapeSkinning[shape].RemoveBone(boneName);

	GetSkeleton().ReleaseBone(boneName);

	if (refNif && refNif->IsValid()) {
		if (GetSkeleton().GetBoneRefCount(boneName) <= 0) {
			if (refNif->CanDeleteNode(boneName))
				refNif->DeleteNode(boneName);
		}
	}

	return true;
}

void AnimInfo::Clear() {
	if (refNif && refNif->IsValid()) {
		for (auto& shapeBoneList : shapeBones) {
			for (auto& boneName : shapeBoneList.second) {
				GetSkeleton().ReleaseBone(boneName);

				if (GetSkeleton().GetBoneRefCount(boneName) <= 0) {
					if (refNif->CanDeleteNode(boneName))
						refNif->DeleteNode(boneName);
				}
			}
		}

		shapeSkinning.clear();
		for (auto& s : refNif->GetShapeNames())
			shapeBones[s].clear();

		refNif = nullptr;
	}
	else {
		for (auto& shapeBoneList : shapeBones)
			for (auto& boneName : shapeBoneList.second)
				GetSkeleton().ReleaseBone(boneName);

		shapeSkinning.clear();
		shapeBones.clear();
	}
}

void AnimInfo::ClearShape(const std::string& shape) {
	if (shape.empty())
		return;

	for (auto& boneName : shapeBones[shape]) {
		GetSkeleton().ReleaseBone(boneName);

		if (refNif && refNif->IsValid()) {
			if (GetSkeleton().GetBoneRefCount(boneName) <= 0) {
				if (refNif->CanDeleteNode(boneName))
					refNif->DeleteNode(boneName);
			}
		}
	}

	shapeBones.erase(shape);
	shapeSkinning.erase(shape);
}

void AnimInfo::DeleteVertsForShape(const std::string& shape, const std::vector<uint16_t>& indices) {
	if (indices.empty())
		return;

	int highestRemoved = indices.back();
	std::vector<int> indexCollapse = GenerateIndexCollapseMap(indices, highestRemoved + 1);

	auto& skin = shapeSkinning[shape];
	for (auto& w : skin.boneWeights) {
		ApplyIndexMapToMapKeys(w.second.weights, indexCollapse, -static_cast<int>(indices.size()));
	}
}

void AnimSkin::InsertVertexIndices(const std::vector<uint16_t>& indices) {
	if (indices.empty())
		return;

	int highestAdded = indices.back();
	std::vector<int> indexExpand = GenerateIndexExpandMap(indices, highestAdded + 1);

	for (auto& w : boneWeights) {
		ApplyIndexMapToMapKeys(w.second.weights, indexExpand, static_cast<int>(indices.size()));
	}
}

void AnimWeight::LoadFromNif(NifFile* loadFromFile, NiShape* shape, const int& index) {
	loadFromFile->GetShapeBoneWeights(shape, index, weights);
	loadFromFile->GetShapeTransformSkinToBone(shape, index, xformSkinToBone);
	loadFromFile->GetShapeBoneBounds(shape, index, bounds);
}

void AnimSkin::LoadFromNif(NifFile* loadFromFile, NiShape* shape, AnimSkeleton& skeleton) {
	bool gotGTS = loadFromFile->GetShapeTransformGlobalToSkin(shape, xformGlobalToSkin);
	// SF BSGeometry binds by SkinAttach names, even when a node shares a bone's name
	std::vector<int> idList;
	if (!shape->HasType<BSGeometry>())
		loadFromFile->GetShapeBoneIDList(shape, idList);

	int newID = 0;
	std::vector<MatTransform> eachXformGlobalToSkin;
	for (auto& id : idList) {
		auto node = loadFromFile->GetHeader().GetBlock<NiNode>(id);
		if (!node)
			continue;
		boneWeights[newID].LoadFromNif(loadFromFile, shape, newID);
		boneNames[node->name.get()] = newID;
		if (!gotGTS) {
			MatTransform xformBoneToGlobal;
			if (skeleton.GetBoneTransformToGlobal(node->name.get(), xformBoneToGlobal)) {
				eachXformGlobalToSkin.push_back(xformBoneToGlobal.ComposeTransforms(boneWeights[newID].xformSkinToBone).InverseTransform());
			}
		}
		newID++;
	}

	// SF NIFs have no bone NiNodes — use bone names from SkinAttach instead
	if (newID == 0) {
		std::vector<std::string> nameList;
		loadFromFile->GetShapeBoneList(shape, nameList);
		for (auto& bn : nameList) {
			boneWeights[newID].LoadFromNif(loadFromFile, shape, newID);
			boneNames[bn] = newID;
			if (!gotGTS) {
				MatTransform xformBoneToGlobal;
				if (skeleton.GetBoneTransformToGlobal(bn, xformBoneToGlobal)) {
					eachXformGlobalToSkin.push_back(xformBoneToGlobal.ComposeTransforms(boneWeights[newID].xformSkinToBone).InverseTransform());
				}
			}
			newID++;
		}
	}

	if (!eachXformGlobalToSkin.empty()) {
		xformGlobalToSkin = CalcMedianMatTransform(eachXformGlobalToSkin);
	}
}

bool AnimInfo::LoadFromNif(NifFile* nif) {
	Clear();

	for (auto& s : nif->GetShapes())
		LoadFromNif(nif, s);

	refNif = nif;
	return true;
}

bool AnimInfo::LoadFromNif(NifFile* nif, NiShape* shape, bool newRefNif, bool keepUnusedBones) {
	std::vector<std::string> boneNames;
	std::string nonRefBones;

	if (newRefNif)
		refNif = nif;

	if (!shape)
		return false;

	std::string shapeName = shape->name.get();
	if (!nif->GetShapeBoneList(shape, boneNames)) {
		wxLogWarning("No skinning found in shape '%s'.", shapeName);
		return false;
	}

	for (auto& bn : boneNames) {
		if (!keepUnusedBones && !keepKnownBones)
			GetSkeleton().ReloadUnusedCustomBone(nif, bn);

		if (!GetSkeleton().RefBone(bn)) {
			AnimBone* cstm = GetSkeleton().LoadCustomBoneFromNif(nif, bn);
			if (!cstm) {
				// SF body NIFs have no bone NiNodes — look up in the reference skeleton
				NifFile& skelNif = GetSkeleton().refSkeletonNif;
				cstm = GetSkeleton().LoadCustomBoneFromNif(&skelNif, bn);
			}
			if (cstm) {
				if (!cstm->isStandardBone)
					nonRefBones += bn + "\n";
				GetSkeleton().RefBone(bn);
			}
		}

		shapeBones[shapeName].push_back(bn);
	}

	shapeSkinning[shapeName].LoadFromNif(nif, shape, GetSkeleton());

	if (!nonRefBones.empty())
		wxLogMessage("Bones in shape '%s' not found in reference skeleton and added as custom bones:\n%s", shapeName, nonRefBones);

	return true;
}

bool AnimInfo::CloneShape(NifFile* nif, NiShape* shape, const std::string& newShape) {
	if (!shape || newShape.empty())
		return false;

	std::string shapeName = shape->name.get();

	// The working NIF's bone list is only rewritten on export, so it misses bones that were
	// added or removed since loading. Take the live list, whose order matches the skin's bone indices.
	std::vector<std::string> boneNames;
	auto liveBones = shapeBones.find(shapeName);
	if (liveBones != shapeBones.end())
		boneNames = liveBones->second;
	else if (!nif->GetShapeBoneList(shape, boneNames)) {
		wxLogWarning("No skinning found in shape '%s'.", shapeName);
		return false;
	}

	auto& newBones = shapeBones[newShape];
	for (auto& bn : boneNames) {
		GetSkeleton().RefBone(bn);
		newBones.push_back(bn);
	}

	shapeSkinning[newShape] = shapeSkinning[shapeName];
	return true;
}

void AnimInfo::SetShapeSkin(const std::string& shape, const std::vector<std::string>& bones, const AnimSkin& skin) {
	std::vector<std::string> oldBones = std::move(shapeBones[shape]);

	// Reference the new bones first, so the ones in both lists never drop to zero
	for (auto& bn : bones)
		skeleton->RefBone(bn);

	shapeBones[shape] = bones;
	shapeSkinning[shape] = skin;

	for (auto& bn : oldBones) {
		skeleton->ReleaseBone(bn);

		// Like RemoveShapeBone, drop nodes that no shape uses anymore
		if (refNif && refNif->IsValid() && skeleton->GetBoneRefCount(bn) <= 0) {
			if (refNif->CanDeleteNode(bn))
				refNif->DeleteNode(bn);
		}
	}
}

int AnimInfo::GetShapeBoneIndex(const std::string& shapeName, const std::string& boneName) const {
	const auto& skin = shapeSkinning.find(shapeName);
	if (skin != shapeSkinning.end()) {
		const auto& bone = skin->second.boneNames.find(boneName);
		if (bone != skin->second.boneNames.end())
			return bone->second;
	}

	return -1;
}

std::unordered_map<uint16_t, float>* AnimInfo::GetWeightsPtr(const std::string& shape, const std::string& boneName) {
	int b = GetShapeBoneIndex(shape, boneName);
	if (b < 0)
		return nullptr;

	return &shapeSkinning[shape].boneWeights[b].weights;
}

bool AnimInfo::HasWeights(const std::string& shape, const std::string& boneName) {
	auto weights = GetWeightsPtr(shape, boneName);
	if (weights && weights->size() > 0)
		return true;

	return false;
}

void AnimInfo::GetWeights(const std::string& shape, const std::string& boneName, std::unordered_map<uint16_t, float>& outVertWeights) {
	auto weights = GetWeightsPtr(shape, boneName);
	if (weights)
		outVertWeights = *weights;
}

bool AnimInfo::GetXFormSkinToBone(const std::string& shape, const std::string& boneName, MatTransform& stransform) {
	int b = GetShapeBoneIndex(shape, boneName);
	if (b < 0)
		return false;

	stransform = shapeSkinning[shape].boneWeights[b].xformSkinToBone;
	return true;
}

void AnimInfo::SetXFormSkinToBone(const std::string& shape, const std::string& boneName, const MatTransform& stransform) {
	int b = GetShapeBoneIndex(shape, boneName);
	if (b < 0)
		return;

	auto& weight = shapeSkinning[shape].boneWeights[b];
	weight.xformSkinToBone = stransform;
	weight.guessedBind = false;
}

void AnimInfo::RecalcXFormSkinToBone(const std::string& shape, const std::string& boneName) {
	// Calculate a good default value for xformSkinToBone by:
	// Composing: bone -> global -> skin
	// then inverting
	MatTransform xformGlobalToSkin = shapeSkinning[shape].xformGlobalToSkin;
	MatTransform xformBoneToGlobal;
	const bool known = GetSkeleton().GetBoneTransformToGlobal(boneName, xformBoneToGlobal);
	MatTransform xformBoneToSkin = xformGlobalToSkin.ComposeTransforms(xformBoneToGlobal);
	SetXFormSkinToBone(shape, boneName, xformBoneToSkin.InverseTransform());

	int b = GetShapeBoneIndex(shape, boneName);
	if (b >= 0)
		shapeSkinning[shape].boneWeights[b].guessedBind = !known;
}

void AnimInfo::RecursiveRecalcXFormSkinToBone(const std::string& shape, AnimBone* bPtr) {
	RecalcXFormSkinToBone(shape, bPtr->boneName);
	for (AnimBone* cptr : bPtr->children)
		RecursiveRecalcXFormSkinToBone(shape, cptr);
}

void AnimInfo::ChangeGlobalToSkinTransform(const std::string& shape, const MatTransform& newTrans) {
	const auto newSkinToOldSkin = shapeSkinning[shape].xformGlobalToSkin.ComposeTransforms(newTrans.InverseTransform());
	shapeSkinning[shape].xformGlobalToSkin = newTrans;
	for (const std::string& bone : shapeBones[shape]) {
		int b = GetShapeBoneIndex(shape, bone);
		if (b >= 0 && LacksSkeletonBind(bone)) {
			// No skeleton transform exists to reconstruct this cloth bind. Preserve the authored global-to-bone transform while changing skin coordinates.
			auto& weight = shapeSkinning[shape].boneWeights[b];
			weight.xformSkinToBone = weight.xformSkinToBone.ComposeTransforms(newSkinToOldSkin);
		}
		else
			RecalcXFormSkinToBone(shape, bone);
	}
}

bool AnimInfo::BoneHasInconsistentTransforms(const std::string& shape, const std::string& bone) const {
	auto asit = shapeSkinning.find(shape);
	if (asit == shapeSkinning.end())
		return false;
	const AnimSkin& skin = asit->second;

	auto bnit = skin.boneNames.find(bone);
	if (bnit == skin.boneNames.end())
		return false;
	const AnimWeight& aw = skin.boneWeights.at(bnit->second);

	const AnimBone* animB = GetSkeleton().GetBonePtr(bone);
	if (!animB)
		return false;

	// We calculate the loop residual transform by composing:
	// global <- bone <- skin <- global
	// If the three transforms are consistent, then this residual
	// will be the identity transform.
	MatTransform residual = animB->xformToGlobal.ComposeTransforms(aw.xformSkinToBone.ComposeTransforms(skin.xformGlobalToSkin));
	return !residual.IsNearlyEqualTo(MatTransform());
}

void AnimInfo::FindBonesWithInconsistentTransforms(const std::string& shape, std::unordered_map<std::string, MatTransform>& badStandard, std::unordered_map<std::string, MatTransform>& badCustom) {
	AnimSkin& skin = shapeSkinning[shape];
	for (auto& boneName : skin.boneNames) {
		AnimBone* animB = GetSkeleton().GetBonePtr(boneName.first);
		if (!animB)
			continue;
		AnimWeight& aw = skin.boneWeights[boneName.second];

		// We calculate the loop residual transform by composing:
		// global <- bone <- skin <- global
		// If the three transforms are consistent, then this residual
		// will be the identity transform.
		MatTransform residual = animB->xformToGlobal.ComposeTransforms(aw.xformSkinToBone.ComposeTransforms(skin.xformGlobalToSkin));
		if (residual.IsNearlyEqualTo(MatTransform()))
			continue;

		if (animB->isStandardBone)
			badStandard[boneName.first] = residual;
		else
			badCustom[boneName.first] = residual;
	}
}

void AnimInfo::RecalcCustomBoneXFormsFromSkin(const std::string& shape, const std::string& boneName) {
	AnimBone* bptr = GetSkeleton().GetBonePtr(boneName);
	if (!bptr)
		return;	// Shouldn't be possible
	// Calculate boneToGlobal by composing:
	// global -> skin -> bone
	// and inverting.
	MatTransform globalToSkin = shapeSkinning[shape].xformGlobalToSkin;
	MatTransform skinToBone;
	GetXFormSkinToBone(shape, boneName, skinToBone);
	MatTransform globalToBone = skinToBone.ComposeTransforms(globalToSkin);
	MatTransform boneToGlobal = globalToBone.InverseTransform();
	// Calculate globalToParent by inverting parentToGlobal:
	MatTransform parentToGlobal;
	if (bptr->parent)
		parentToGlobal = bptr->parent->xformToGlobal;
	MatTransform globalToParent = parentToGlobal.InverseTransform();
	// Calculate boneToParent by composing:
	// bone -> global -> parent
	MatTransform boneToParent = globalToParent.ComposeTransforms(boneToGlobal);
	// Update the bone
	bptr->SetTransformBoneToParent(boneToParent);
}

bool AnimInfo::CalcShapeSkinBounds(const std::string& shapeName, const int& boneIndex) {
	if (!refNif || !refNif->IsValid()) // Check for existence of reference nif
		return false;

	if (shapeSkinning.find(shapeName) == shapeSkinning.end()) // Check for shape in skinning data
		return false;

	auto shape = refNif->FindBlockByName<NiShape>(shapeName);

	std::vector<Vector3> verts;
	refNif->GetVertsForShape(shape, verts);
	if (verts.size() == 0) // Check for empty shape
		return false;

	bool isSF = refNif->GetHeader().GetVersion().IsSF();

	std::vector<Vector3> boundVerts;
	for (auto& w : shapeSkinning[shapeName].boneWeights[boneIndex].weights) {
		if (w.first >= verts.size()) // Incoming weights have a larger set of possible verts.
			return false;

		boundVerts.push_back(verts[w.first]);
	}

	BoundingSphere bounds(boundVerts);

	// SF vertices are scaled by havokScale internally but BSSkin::BoneData
	// bounds must be in the NIF's native meter-scale coordinate space
	if (isSF) {
		bounds.center /= sfHavokScale;
		bounds.radius /= sfHavokScale;
	}

	const MatTransform& xformSkinToBone = shapeSkinning[shapeName].boneWeights[boneIndex].xformSkinToBone;

	bounds.center = xformSkinToBone.ApplyTransform(bounds.center);
	bounds.radius = xformSkinToBone.ApplyTransformToDist(bounds.radius);
	shapeSkinning[shapeName].boneWeights[boneIndex].bounds = bounds;
	return true;
}

void AnimInfo::SetWeights(const std::string& shape, const std::string& boneName, std::unordered_map<uint16_t, float>& inVertWeights) {
	int bid = GetShapeBoneIndex(shape, boneName);
	if (bid == -1)
		return;

	shapeSkinning[shape].boneWeights[bid].weights = inVertWeights;
}

void AnimInfo::CleanupBones() {
	// Starfield BSGeometry binds skin to skeleton by bone name via SkinAttach block, per vertex weights index into that list
	// "cleaning" up bones break those indices so skip for starfield. ASSUMPTION: keeping unused bones in SF is harmless
	if (refNif && refNif->IsValid() && refNif->GetHeader().GetVersion().IsSF()) {
		return;
	}

	for (auto& skin : shapeSkinning) {
		std::vector<std::string> bonesToDelete;

		for (auto& bone : skin.second.boneNames) {
			bool hasInfluence = false;
			for (auto& bw : skin.second.boneWeights[bone.second].weights) {
				if (bw.second > 0.0f) {
					hasInfluence = true;
					break;
				}
			}

			if (!hasInfluence)
				bonesToDelete.push_back(bone.first);
		}

		for (auto& bone : bonesToDelete)
			RemoveShapeBone(skin.first, bone);
	}
}

void AnimInfo::WriteNodesToNif(NifFile* nif, const std::string& shapeException) {
	bool isSF = nif->GetHeader().GetVersion().IsSF();

	// Collect list of needed bones.  Also delete bones used by shapeException
	// and no other shape if they have no children and have root parent.
	std::unordered_set<const AnimBone*> neededBones;
	for (auto& bones : shapeBones) {
		for (auto& bone : bones.second) {
			const AnimBone* bptr = GetSkeleton().GetBonePtr(bone);
			if (!bptr)
				continue;

			if (bones.first == shapeException) {
				if (bptr->refCount <= 1) {
					if (nif->CanDeleteNode(bone))
						nif->DeleteNode(bone);
				}
				continue;
			}

			neededBones.insert(bptr);
		}
	}

	// Starfield BSGeometry NIFs don't use bone NiNodes — the game resolves
	// bones from SkinAttach names against the skeleton at runtime.
	// Delete any existing bone NiNodes that OS may have loaded from the skeleton.
	if (isSF) {
		for (const AnimBone* bptr : neededBones) {
			NiNode* node = nif->FindBlockByName<NiNode>(bptr->boneName);
			if (node && nif->CanDeleteNode(node))
				nif->DeleteNode(bptr->boneName);
		}
		return;
	}

	// Make sure each needed bone has a node by creating it if necessary.
	// Also, for each custom bone, set parent and transform to parent.
	// Also, generate map of bone names to node IDs.
	std::unordered_map<std::string, int> boneIDMap;
	for (const AnimBone* bptr : neededBones) {
		NiNode* node = nif->FindBlockByName<NiNode>(bptr->boneName);
		if (!node) {
			if (bptr->isStandardBone)
				// If new standard bone, add to root and use xformToGlobal
				node = nif->AddNode(bptr->boneName, bptr->xformToGlobal);
			else
				// If new custom bone, add to parent, recursively
				node = bptr->AddToNif(nif);
		}
		else if (!bptr->isStandardBone) {
			// If old (exists in nif) custom bone...
			if (!bptr->parent) {
				// If old custom bone with no parent, set parent node to root.
				nif->SetParentNode(node, nullptr);
			}
			else {
				// If old custom bone with parent, find parent bone's node
				NiNode* pNode = nif->FindBlockByName<NiNode>(bptr->parent->boneName);
				if (!pNode)
					// No parent: add parent recursively.
					pNode = bptr->parent->AddToNif(nif);
				nif->SetParentNode(node, pNode);
			}
			node->SetTransformToParent(bptr->xformToParent);
		}
		boneIDMap[bptr->boneName] = nif->GetBlockID(node);
	}

	// Set the node-to-parent transform for every standard-bone node,
	// even ones we don't use.
	for (NiNode* node : nif->GetNodes()) {
		const AnimBone* bptr = GetSkeleton().GetBonePtr(node->name.get());
		if (!bptr)
			continue; // Don't touch bones we don't know about
		if (!bptr->isStandardBone)
			continue; // Custom bones have already been set
		NiNode* pNode = nif->GetParentNode(node);
		if (!pNode || pNode == nif->GetRootNode())
			// Parent node is root: use xformToGlobal
			node->SetTransformToParent(bptr->xformToGlobal);
		else if (bptr->parent && pNode->name.get() == bptr->parent->boneName)
			// Parent node is bone's parent's node: use xformToParent
			node->SetTransformToParent(bptr->xformToParent);
		else {
			// The parent node does not match our skeletal structure, so we
			// must calculate the transform.
			const AnimBone* nparent = GetSkeleton().GetBonePtr(pNode->name.get());
			if (nparent) {
				MatTransform p2g = nparent->xformToGlobal;
				// Now compose: bone cs -> global cs -> parent node's bone cs
				MatTransform b2p = p2g.InverseTransform().ComposeTransforms(bptr->xformToGlobal);
				node->SetTransformToParent(b2p);
			}
			// if nparent is nullptr, give up: the node has an unknown
			// parent, so we can't sensibly set its node-to-parent transform.
		}
	}
}

uint8_t AnimInfo::GetMostBonesPerVertex(const std::string& shapeName) const {
	auto skin = shapeSkinning.find(shapeName);
	if (skin == shapeSkinning.end())
		return 0;

	// Rounds to 0 in the 16 bit weights of a Starfield mesh
	constexpr float minWeight = 0.5f / 65535.0f;

	std::vector<uint8_t> boneCounts;
	uint8_t most = 0;
	for (auto& bw : skin->second.boneWeights) {
		for (auto& vw : bw.second.weights) {
			if (vw.second < minWeight)
				continue;

			if (vw.first >= boneCounts.size())
				boneCounts.resize(vw.first + 1, 0);

			uint8_t& count = boneCounts[vw.first];
			if (count < 0xFF)
				count++;
			most = std::max(most, count);
		}
	}

	return most;
}

bool AnimInfo::WriteToNif(NifFile* nif, const std::string& shapeException, const std::function<uint8_t(const std::string&)>& lockedBonesPerVertex) {
	// Add/remove nodes and set transforms
	WriteNodesToNif(nif, shapeException);

	// Generate map of bone names to node IDs in a single pass.
	std::unordered_map<std::string, int> boneIDMap;
	for (auto& bones : shapeBones) {
		if (bones.first == shapeException)
			continue;

		for (auto& bone : bones.second) {
			if (boneIDMap.find(bone) != boneIDMap.end())
				continue;

			const AnimBone* bptr = GetSkeleton().GetBonePtr(bone);
			if (!bptr)
				continue;

			NiNode* node = nif->FindBlockByName<NiNode>(bptr->boneName);
			if (node)
				boneIDMap[bptr->boneName] = nif->GetBlockID(node);
		}
	}

	// Generate bone node ID list for each shape and set it.
	bool isSF = nif->GetHeader().GetVersion().IsSF();
	for (auto& bones : shapeBones) {
		if (bones.first == shapeException)
			continue;

		auto shape = nif->FindBlockByName<NiShape>(bones.first);

		// SF BSGeometry binds its skin by the bone names in SkinAttach, not NiNode block refs.
		// Write the current bone names so bones added in the editor are bound too.
		if (isSF && shape && shape->HasType<BSGeometry>()) {
			nif->SetShapeBoneList(shape, bones.second);
			continue;
		}

		std::vector<int> bids;
		for (auto& bone : bones.second) {
			auto it = boneIDMap.find(bone);
			if (it != boneIDMap.end())
				bids.push_back(it->second);
		}
		nif->SetShapeBoneIDList(shape, bids);
	}

	bool incomplete = false;
	bool isFO = nif->GetHeader().GetVersion().IsFO4() || nif->GetHeader().GetVersion().IsFO76();

	for (auto& shapeBoneList : shapeBones) {
		if (shapeBoneList.first == shapeException)
			continue;

		auto shape = nif->FindBlockByName<NiShape>(shapeBoneList.first);
		if (!shape)
			continue;

		const bool isSFShape = isSF && shape->HasType<BSGeometry>();

		// BSGeometry (Starfield) stores per-vertex weights inline (like BSTriShape's vertex data). so we want to make sure they get updated.
		bool isBSShape = shape->HasType<BSTriShape>() || shape->HasType<BSGeometry>();

		std::unordered_map<uint16_t, VertexBoneWeights> vertWeights;
		for (auto& boneName : shapeBoneList.second) {
			AnimBone* bptr = GetSkeleton().GetBonePtr(boneName);

			int bid = GetShapeBoneIndex(shapeBoneList.first, boneName);
			AnimWeight& bw = shapeSkinning[shapeBoneList.first].boneWeights[bid];

			if (isBSShape)
				for (auto vw : bw.weights)
					vertWeights[vw.first].Add(bid, vw.second);

			nif->SetShapeTransformSkinToBone(shape, bid, bw.xformSkinToBone);
			if (isSFShape ? bw.guessedBind : !bptr)
				incomplete = true;
			if (!isFO)
				nif->SetShapeBoneWeights(shapeBoneList.first, bid, bw.weights);

			if (CalcShapeSkinBounds(shapeBoneList.first, bid))
				nif->SetShapeBoneBounds(shapeBoneList.first, bid, bw.bounds);
		}

		if (isSFShape) {
			// Each Starfield mesh stores its own number of bones per vertex
			uint8_t bonesPerVertex = lockedBonesPerVertex ? lockedBonesPerVertex(shapeBoneList.first) : 0;
			if (bonesPerVertex == 0)
				bonesPerVertex = std::max<uint8_t>(GetMostBonesPerVertex(shapeBoneList.first), 1);

			nif->SetShapeBonesPerVertex(shape, std::min(bonesPerVertex, nif->GetShapeMaxBonesPerVertex(shape)));
		}

		if (isBSShape) {
			nif->ClearShapeVertWeights(shapeBoneList.first);

			for (auto& vid : vertWeights)
				nif->SetShapeVertWeights(shapeBoneList.first, vid.first, vid.second.boneIds, vid.second.weights);
		}
	}

	return !incomplete;
}

void AnimInfo::RenameShape(const std::string& shapeName, const std::string& newShapeName) {
	if (shapeSkinning.find(shapeName) != shapeSkinning.end()) {
		shapeSkinning[newShapeName] = std::move(shapeSkinning[shapeName]);
		shapeSkinning.erase(shapeName);
	}

	if (shapeBones.find(shapeName) != shapeBones.end()) {
		shapeBones[newShapeName] = move(shapeBones[shapeName]);
		shapeBones.erase(shapeName);
	}
}

void AnimInfo::MatchSymmetricBoneNames(std::vector<std::string> boneNames, std::vector<std::pair<std::string, std::string>>& pairs, std::vector<std::string>& singles) {
	std::vector<bool> done(boneNames.size(), false);
	for (size_t bi1 = 0; bi1 < boneNames.size(); ++bi1) {
		if (done[bi1])
			continue;
		done[bi1] = true;

		const size_t b1len = boneNames[bi1].length();
		int bestFlips = 0;
		size_t bestbi2 = 0;
		for (size_t bi2 = 0; bi2 < boneNames.size(); ++bi2) {
			if (done[bi2])
				continue;
			if (b1len != boneNames[bi2].length())
				continue;

			int flips = 0;
			bool nomatch = false;
			for (size_t i = 0; i < b1len && !nomatch; ++i) {
				char b1c = ToLower(boneNames[bi1][i]);
				char b2c = ToLower(boneNames[bi2][i]);
				if (b1c == 'l' && b2c == 'r')
					++flips;
				else if (b1c == 'r' && b2c == 'l')
					++flips;
				else if (b1c != b2c)
					nomatch = true;
			}

			if (nomatch)
				continue;
			if (flips <= bestFlips)
				continue;

			bestFlips = flips;
			bestbi2 = bi2;
		}
		if (bestFlips > 0) {
			pairs.emplace_back(boneNames[bi1], boneNames[bestbi2]);
			done[bestbi2] = true;
		}
		else
			singles.push_back(boneNames[bi1]);
	}
}

void AnimInfo::SwapBonesLR(const std::string& shapeName) {
	auto shapeBonesIt = shapeBones.find(shapeName);
	auto shapeSkinningIt = shapeSkinning.find(shapeName);
	if (shapeBonesIt != shapeBones.end() && shapeSkinningIt != shapeSkinning.end()) {
		std::vector<std::string> boneNames;
		GetSkeleton().GetBoneNames(boneNames);

		std::vector<std::pair<std::string, std::string>> pairs;
		std::vector<std::string> singles;
		MatchSymmetricBoneNames(boneNames, pairs, singles);

		for (auto& pair : pairs) {
			// Get index of each bone by name
			bool otherSideMissing = false;
			std::string boneName = pair.first;
			std::string boneNameOther = pair.second;

			auto boneIt = shapeSkinningIt->second.boneNames.find(boneName);
			auto boneOtherIt = shapeSkinningIt->second.boneNames.find(boneNameOther);

			if (boneIt != shapeSkinningIt->second.boneNames.end() && boneOtherIt != shapeSkinningIt->second.boneNames.end()) {
				// Both bones exist on shape, get weights of each bone by index
				auto boneWeightsA = shapeSkinningIt->second.boneWeights.find(boneIt->second);
				auto boneWeightsB = shapeSkinningIt->second.boneWeights.find(boneOtherIt->second);
				if (boneWeightsA != shapeSkinningIt->second.boneWeights.end() && boneWeightsB != shapeSkinningIt->second.boneWeights.end()) {
					// Swap weights between bone A and B
					std::swap(boneWeightsA->second.weights, boneWeightsB->second.weights);
				}
			}
			else if (boneIt != shapeSkinningIt->second.boneNames.end()) {
				// Only bone A exists on shape
				otherSideMissing = true;
			}
			else if (boneOtherIt != shapeSkinningIt->second.boneNames.end()) {
				// Only bone B exists on shape
				otherSideMissing = true;
				std::swap(boneIt, boneOtherIt);
				std::swap(boneName, boneNameOther);
			}

			if (otherSideMissing) {
				auto boneWeights = shapeSkinningIt->second.boneWeights.find(boneIt->second);
				if (boneWeights != shapeSkinningIt->second.boneWeights.end()) {
					// Add bone of other side
					AddShapeBone(shapeName, boneNameOther);
					auto boneOther = shapeSkinningIt->second.boneNames.find(boneNameOther);

					auto boneWeightsOther = shapeSkinningIt->second.boneWeights.find(boneOther->second);
					if (boneWeightsOther != shapeSkinningIt->second.boneWeights.end()) {
						// Move weights to bone
						boneWeightsOther->second.weights = std::move(boneWeights->second.weights);
						RemoveShapeBone(shapeName, boneName);
					}
				}
			}
		}
	}
}

MatTransform AnimInfo::GetTransformShapeToGlobal(NiShape* shape) const {
    if (shape->IsSkinned())
        return GetTransformGlobalToShape(shape).InverseTransform();
    else {
        MatTransform ttg = shape->GetTransformToParent();
        NiNode* parent = refNif->GetParentNode(shape);
        while (parent) {
            ttg = parent->GetTransformToParent().ComposeTransforms(ttg);
            parent = refNif->GetParentNode(parent);
        }
        return ttg;
    }
}

MatTransform AnimInfo::GetTransformGlobalToShape(NiShape* shape) const {
	if (shape->IsSkinned())
		if (shapeSkinning.find(shape->name.get()) != shapeSkinning.end())
			return shapeSkinning.at(shape->name.get()).xformGlobalToSkin;
		else
			return MatTransform();
    else
        return GetTransformShapeToGlobal(shape).InverseTransform();
}

void AnimInfo::SetTransformShapeToGlobal(NiShape* shape, const MatTransform& newShapeToGlobal) {
    if (shape->IsSkinned())
        SetTransformGlobalToShape(shape, newShapeToGlobal.InverseTransform());
    else {
        // Derive the node-to-parent transform from the new node-to-global and
        // old parent-to-global transforms.
        NiNode* parent = refNif->GetParentNode(shape);
        MatTransform parentToGlobal;
        while (parent) {
            parentToGlobal = parent->GetTransformToParent().ComposeTransforms(parentToGlobal);
            parent = refNif->GetParentNode(parent);
        }
        shape->SetTransformToParent(parentToGlobal.InverseTransform().ComposeTransforms(newShapeToGlobal));
    }
}

void AnimInfo::SetTransformGlobalToShape(NiShape* shape, const MatTransform& newGlobalToShape) {
    if (shape->IsSkinned()) {
        ChangeGlobalToSkinTransform(shape->name.get(), newGlobalToShape);
        // Note that not all nifs have this transform, so setting it in
        // AnimInfo is the important one, not setting it in refNif.
        refNif->SetShapeTransformGlobalToSkin(shape, newGlobalToShape);
    }
    else
        SetTransformShapeToGlobal(shape, newGlobalToShape.InverseTransform());
}

AnimBone& AnimBone::LoadFromNif(AnimSkeleton& skeleton, NifFile* skeletonNif, uint32_t srcBlock, AnimBone* inParent) {
	parent = inParent;
	isStandardBone = false;
	auto node = skeletonNif->GetHeader().GetBlock<NiNode>(srcBlock);
	if (!node)
		return *this;
	isStandardBone = true;

	boneName = node->name.get();
	refCount = 0;

	SetTransformBoneToParent(node->GetTransformToParent());

	for (auto& child : node->childRefs) {
		std::string name = skeletonNif->GetNodeName(child.index);
		if (!name.empty()) {
			if (name == "_unnamed_")
				name = skeleton.GenerateBoneName();

			AnimBone& bone = skeleton.AddStandardBone(name).LoadFromNif(skeleton, skeletonNif, child.index, this);
			children.push_back(&bone);
		}
	}

	return *this;
}

NiNode* AnimBone::AddToNif(NifFile* nif) const {
	NiNode* pnode = nullptr;
	if (parent) {
		pnode = nif->FindBlockByName<NiNode>(parent->boneName);
		if (!pnode)
			pnode = parent->AddToNif(nif);
	}
	return nif->AddNode(boneName, xformToParent, pnode);
}

void AnimSkeleton::Clear() {
	allBones.clear();
	customBones.clear();
	refSkeletonNif.Clear();
	rootBone.clear();
	unknownCount = 0;
}

int AnimSkeleton::LoadFromNif(const std::string& fileName, wxString* errorMessage) {
	Clear();

	int error = refSkeletonNif.Load(fileName);
	if (error) {
		wxLogError("Failed to load skeleton '%s'!", fileName);
		if (errorMessage)
			*errorMessage = wxString::Format(_("Failed to load skeleton '%s'!"), fileName);
		return 1;
	}

	rootBone = Config["Anim/SkeletonRootName"];
	uint32_t nodeID = refSkeletonNif.GetBlockID(refSkeletonNif.FindBlockByName<NiNode>(rootBone));
	if (nodeID == 0xFFFFFFFF) {
		wxLogError("Root '%s' not found in skeleton '%s'!", rootBone, fileName);
		if (errorMessage)
			*errorMessage = wxString::Format(_("Root '%s' not found in skeleton '%s'!"), rootBone, fileName);
		return 2;
	}

	allBones.clear();
	customBones.clear();

	AddStandardBone(rootBone).LoadFromNif(*this, &refSkeletonNif, nodeID, nullptr);
	wxLogMessage("Loaded skeleton '%s' with root '%s'.", fileName, rootBone);
	return 0;
}

AnimBone& AnimSkeleton::AddStandardBone(const std::string& boneName) {
	return allBones[boneName];
}

AnimBone& AnimSkeleton::AddCustomBone(const std::string& boneName) {
	AnimBone* cb = &customBones[boneName];
	cb->boneName = boneName;
	return *cb;
}

std::string AnimSkeleton::GenerateBoneName() {
	return wxString::Format("UnnamedBone_%i", unknownCount++).ToStdString();
}

AnimBone* AnimSkeleton::LoadCustomBoneFromNif(NifFile* nif, const std::string& boneName) {
	NiNode* node = nif->FindBlockByName<NiNode>(boneName);
	if (!node)
		return nullptr;
	AnimBone* parentBone = nullptr;
	NiNode* parentNode = nif->GetParentNode(node);
	if (parentNode) {
		parentBone = GetBonePtr(parentNode->name.get());
		if (!parentBone)
			parentBone = LoadCustomBoneFromNif(nif, parentNode->name.get());
	}
	if (!parentBone)
		parentBone = GetRootBonePtr();
	AnimBone& cstm = AddCustomBone(boneName);
	cstm.SetTransformBoneToParent(node->GetTransformToParent());
	cstm.SetParentBone(parentBone);
	return &cstm;
}

bool AnimSkeleton::IsUnusedCustomBone(const std::string& boneName) const {
	auto it = customBones.find(boneName);
	if (it == customBones.end())
		return false;

	// The parents of bones left from several files can form a loop
	std::vector<const AnimBone*> below{&it->second};
	std::unordered_set<const AnimBone*> seen{&it->second};
	while (!below.empty()) {
		const AnimBone* bone = below.back();
		below.pop_back();
		if (bone->refCount > 0)
			return false;
		for (const AnimBone* child : bone->children)
			if (seen.insert(child).second)
				below.push_back(child);
	}
	return true;
}

void AnimSkeleton::ReloadUnusedCustomBone(NifFile* nif, const std::string& boneName) {
	// The bone and the ones above it in the NIF, up to the reference skeleton's. Some of them can be new.
	std::vector<std::string> chain;
	for (NiNode* node = nif->FindBlockByName<NiNode>(boneName); node; node = nif->GetParentNode(node)) {
		const std::string name = node->name.get();
		if (allBones.find(name) != allBones.end() || std::find(chain.begin(), chain.end(), name) != chain.end())
			break;
		chain.push_back(name);
	}

	// From the top down, so a bone never gets one of its own children as its parent
	for (auto name = chain.rbegin(); name != chain.rend(); ++name)
		if (IsUnusedCustomBone(*name))
			LoadCustomBoneFromNif(nif, *name);
}

bool AnimSkeleton::RefBone(const std::string& boneName) {
	if (allBones.find(boneName) != allBones.end()) {
		allBones[boneName].refCount++;
		return true;
	}
	if (customBones.find(boneName) != customBones.end()) {
		customBones[boneName].refCount++;
		return true;
	}
	return false;
}

bool AnimSkeleton::ReleaseBone(const std::string& boneName) {
	if (allBones.find(boneName) != allBones.end()) {
		allBones[boneName].refCount--;
		return true;
	}
	if (customBones.find(boneName) != customBones.end()) {
		customBones[boneName].refCount--;
		return true;
	}
	return false;
}

int AnimSkeleton::GetBoneRefCount(const std::string& boneName) {
	if (allBones.find(boneName) != allBones.end())
		return allBones[boneName].refCount;

	if (customBones.find(boneName) != customBones.end())
		return customBones[boneName].refCount;

	return 0;
}

AnimBone* AnimSkeleton::GetBonePtr(const std::string& boneName, const bool allowCustom) {
	if (allBones.find(boneName) != allBones.end())
		return &allBones[boneName];

	if (allowCustom && customBones.find(boneName) != customBones.end())
		return &customBones[boneName];

	return nullptr;
}

AnimBone* AnimSkeleton::GetRootBonePtr() {
	return &allBones[rootBone];
}

bool AnimSkeleton::GetBoneTransformToGlobal(const std::string& boneName, MatTransform& xform) {
	auto bone = GetBonePtr(boneName, allowCustomTransforms);
	if (!bone)
		return false;

	xform = bone->xformToGlobal;
	//xform.scale = 1.0f; // Scale should be ignored?
	return true;
}

size_t AnimSkeleton::GetActiveBoneCount() const {
	size_t c = 0;
	for (auto& ab : allBones) {
		if (ab.second.refCount > 0) {
			c++;
		}
	}

	for (auto& cb : customBones) {
		if (cb.second.refCount > 0) {
			c++;
		}
	}

	return c;
}

size_t AnimSkeleton::GetActiveBoneNames(std::vector<std::string>& outBoneNames) const {
	size_t c = 0;
	for (auto& ab : allBones) {
		if (ab.second.refCount > 0) {
			outBoneNames.push_back(ab.first);
			c++;
		}
	}

	for (auto& cb : customBones) {
		if (cb.second.refCount > 0) {
			outBoneNames.push_back(cb.first);
			c++;
		}
	}

	return c;
}

size_t AnimSkeleton::GetBoneNames(std::vector<std::string>& outBoneNames) const {
	size_t c = 0;
	for (auto& ab : allBones) {
		outBoneNames.push_back(ab.first);
		c++;
	}

	for (auto& cb : customBones) {
		outBoneNames.push_back(cb.first);
		c++;
	}

	return c;
}

void AnimSkeleton::DisableCustomTransforms() {
	allowCustomTransforms = false;
}

void AnimBone::UpdateTransformToGlobal() {
	if (parent)
		xformToGlobal = parent->xformToGlobal.ComposeTransforms(xformToParent);
	else
		xformToGlobal = xformToParent;
	for (AnimBone* cptr : children)
		cptr->UpdateTransformToGlobal();
}

void AnimBone::UpdatePoseTransform() {
	// this bone's pose -> this bone -> parent bone's pose -> global
	MatTransform xformPoseToBone;
	xformPoseToBone.translation = poseTranVec;
	xformPoseToBone.rotation = RotVecToMat(poseRotVec);
	xformPoseToBone.scale = poseScale;
	MatTransform xformPoseToParent = xformToParent.ComposeTransforms(xformPoseToBone);
	if (parent)
		xformPoseToGlobal = parent->xformPoseToGlobal.ComposeTransforms(xformPoseToParent);
	else
		xformPoseToGlobal = xformPoseToParent;
	for (AnimBone* cptr : children)
		cptr->UpdatePoseTransform();
}

void AnimBone::SetTransformBoneToParent(const MatTransform& ttp) {
	xformToParent = ttp;
	UpdateTransformToGlobal();
	UpdatePoseTransform();
}

void AnimBone::SetParentBone(AnimBone* newParent) {
	if (parent == newParent)
		return;
	if (parent) {
		//std::erase(parent->children, this);
		auto it = std::remove(parent->children.begin(), parent->children.end(), this);
		parent->children.erase(it, parent->children.end());
	}
	parent = newParent;
	if (parent)
		parent->children.push_back(this);
	UpdateTransformToGlobal();
	UpdatePoseTransform();
}

bool AnimBone::IsUnposed() {
	return poseTranVec.IsZero() && poseRotVec.IsZero() && poseScale == 1.0f;
}

bool AnimBone::IsFullyUnposed() {
	auto p = parent;
	while (p) {
		if (!p->IsUnposed())
			return false;

		p = p->parent;
	}
	return IsUnposed();
}

MatTransform MirrorTransformX(const MatTransform& xform) {
	// M * xform * M with M = diag(-1, 1, 1)
	MatTransform mirrored = xform;
	mirrored.translation.x = -mirrored.translation.x;
	mirrored.rotation[0].y = -mirrored.rotation[0].y;
	mirrored.rotation[0].z = -mirrored.rotation[0].z;
	mirrored.rotation[1].x = -mirrored.rotation[1].x;
	mirrored.rotation[2].x = -mirrored.rotation[2].x;
	return mirrored;
}

std::vector<AnimBone*> SortBonesParentsFirst(std::vector<AnimBone*> bones) {
	auto depth = [](const AnimBone* bone) {
		int d = 0;
		for (const AnimBone* p = bone->parent; p; p = p->parent)
			++d;
		return d;
	};

	std::stable_sort(bones.begin(), bones.end(), [&](const AnimBone* a, const AnimBone* b) { return depth(a) < depth(b); });
	return bones;
}

int LoadDefaultSkeletonReference(AnimSkeleton& skeleton, wxString* errorMessage) {
	std::string defSkelFile = Config["Anim/DefaultSkeletonReference"];
	if (wxFileName(wxString::FromUTF8(defSkelFile)).IsRelative())
		return skeleton.LoadFromNif(Config["AppDir"] + PathSepStr + defSkelFile, errorMessage);

	return skeleton.LoadFromNif(defSkelFile, errorMessage);
}

void ApplySkinningToVerts(AnimInfo& anim,
						  NiShape* shape,
						  bool isSF,
						  const AnimPoseOverrideMap* poseOverrides,
						  std::vector<Vector3>& verts,
						  std::vector<Matrix3>* outRotations) {
	size_t nv = verts.size();
	std::vector<Vector3> pv(nv);
	std::vector<float> wv(nv, 0.0f);

	// Rotations are summed, so they start at zero
	if (outRotations)
		outRotations->assign(nv, Matrix3() * 0.0f);
	AnimSkin& animSkin = anim.shapeSkinning[shape->name.get()];
	MatTransform globalToSkin = anim.GetTransformGlobalToShape(shape);

	for (auto& boneNamesIt : animSkin.boneNames) {
		AnimBone* animB = anim.GetSkeleton().GetBonePtr(boneNamesIt.first);
		if (animB) {
			AnimWeight& animW = animSkin.boneWeights[boneNamesIt.second];

			const MatTransform* poseToGlobal = &animB->xformPoseToGlobal;
			if (poseOverrides) {
				auto overrideIt = poseOverrides->find(boneNamesIt.first);
				if (overrideIt != poseOverrides->end())
					poseToGlobal = &overrideIt->second;
			}

			// Compose transform: skin -> (posed) bone -> global -> skin
			MatTransform transform = globalToSkin.ComposeTransforms(poseToGlobal->ComposeTransforms(animW.xformSkinToBone));

			if (isSF)
				transform.translation *= sfHavokScale;

			if (transform.IsNearlyEqualTo(MatTransform()))
				transform.Clear();

			// Add weighted contributions to vertex for this bone
			for (auto& wIt : animW.weights) {
				int ind = wIt.first;
				float w = wIt.second;
				pv[ind] += w * transform.ApplyTransform(verts[ind]);
				wv[ind] += w;
				if (outRotations)
					(*outRotations)[ind] += transform.rotation * w;
			}
		}
	}

	// Check if total weight for each vertex was 1
	for (size_t ind = 0; ind < nv; ++ind) {
		if (wv[ind] < EPSILON) { // If weights are missing for this vertex
			pv[ind] = verts[ind];
			if (outRotations)
				(*outRotations)[ind] = Matrix3();
		}
		else if (std::fabs(wv[ind] - 1.0f) >= EPSILON) // If weights are bad for this vertex
			pv[ind] /= wv[ind];
		// else do nothing because weights totaled 1.

		// New position is nearly equal to old position (reduce noise)
		if (pv[ind].IsNearlyEqualTo(verts[ind]))
			pv[ind] = verts[ind];
	}

	verts.swap(pv);
}
