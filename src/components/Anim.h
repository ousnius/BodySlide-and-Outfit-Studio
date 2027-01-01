/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "utils/ConfigurationManager.h"
#include "NifFile.hpp"
#include "StarfieldSpace.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

class AnimSkeleton;

struct VertexBoneWeights {
	std::vector<uint8_t> boneIds;
	std::vector<float> weights;

	void Add(const uint8_t inBoneId, const float inWeight) {
		if (inWeight == 0.0f)
			return;

		for (size_t i = 0; i < weights.size(); ++i) {
			if (inWeight < weights[i])
				continue;

			weights.insert(weights.begin() + i, inWeight);
			boneIds.insert(boneIds.begin() + i, inBoneId);
			return;
		}

		weights.push_back(inWeight);
		boneIds.push_back(inBoneId);
	}
};

class AnimBone {
public:
	std::string boneName = "bogus"; // bone names are node names in the nif file
	bool isStandardBone = false;
	AnimBone* parent = nullptr;
	std::vector<AnimBone*> children;
	// xformToGlobal: transforms from this bone's CS to the global CS.
	nifly::MatTransform xformToGlobal;
	// xformToParent: transforms from this bone's CS to its parent's CS.
	nifly::MatTransform xformToParent;
	// pose rotation and translation vectors
	nifly::Vector3 poseRotVec, poseTranVec;
	float poseScale = 1.0f;
	nifly::MatTransform xformPoseToGlobal;

	int refCount = 0; // reference count of this bone

	// Loads the bone and its children from a skeleton NIF into the skeleton
	AnimBone& LoadFromNif(AnimSkeleton& skeleton, nifly::NifFile* skeletonNif, uint32_t srcBlock, AnimBone* parent = nullptr);
	// AddToNif adds this bone to the given nif, as well as its parent
	// if missing, recursively.  The new bone's NiNode is returned.
	nifly::NiNode* AddToNif(nifly::NifFile* nif) const;
	// SetTransformBoneToParent sets xformToParent and updates xformToGlobal
	// and xformPoseToGlobal, for this and for descendants.
	void SetTransformBoneToParent(const nifly::MatTransform& ttp);
	// UpdateTransformToGlobal updates xformToGlobal for this and for
	// descendants.  This should only be called from itself,
	// SetTransformBoneToParent, and SetParentBone.
	void UpdateTransformToGlobal();
	// UpdatePoseTransform updates xformPoseToGlobal for this and all
	// descendants.  Call it after poseRotVec, poseTranVec, or
	// xformToGlobal is changed.
	void UpdatePoseTransform();
	// SetParentBone updates "parent" of this and "children" of the old
	// and new parents.  It also calls UpdateTransformToGlobal and
	// UpdatePoseTranform.
	void SetParentBone(AnimBone* newParent);
	// Returns if the bone is unposed (no trans/rot/scale)
	bool IsUnposed();
	// Returns if the bone and all of its parents are unposed (no trans/rot/scale)
	bool IsFullyUnposed();
};

// Vertex to weight value association. Also keeps track of skin-to-bone transform and bounding sphere.
class AnimWeight {
public:
	std::unordered_map<uint16_t, float> weights;
	nifly::MatTransform xformSkinToBone;
	nifly::BoundingSphere bounds;
	// No skeleton bone or other shape gave this bone a bind, so xformSkinToBone puts it at the origin
	bool guessedBind = false;

	void LoadFromNif(nifly::NifFile* loadFromFile, nifly::NiShape* shape, const int& index);
};

// Bone to weight list association.
class AnimSkin {
public:
	std::unordered_map<int, AnimWeight> boneWeights;
	std::unordered_map<std::string, int> boneNames;
	nifly::MatTransform xformGlobalToSkin;

	// The skeleton gives the global transform of the skin when the shape has none
	void LoadFromNif(nifly::NifFile* loadFromFile, nifly::NiShape* shape, AnimSkeleton& skeleton);

	void RemoveBone(const std::string& boneName) {
		auto bone = boneNames.find(boneName);
		if (bone == boneNames.end())
			return;

		int boneID = bone->second;
		std::unordered_map<int, AnimWeight> bwTemp;
		for (auto& bw : boneWeights) {
			if (bw.first > boneID)
				bwTemp[bw.first - 1] = std::move(bw.second);
			else if (bw.first < boneID)
				bwTemp[bw.first] = std::move(bw.second);
		}

		boneWeights.clear();

		for (auto& bw : bwTemp)
			boneWeights[bw.first] = std::move(bw.second);

		boneNames.erase(boneName);
		for (auto& bn : boneNames)
			if (bn.second > boneID)
				bn.second--;
	}

	void InsertVertexIndices(const std::vector<uint16_t>& indices);
};

class AnimPartition {
public:
	int bodypart;								 // Body part number (from BSDismembermentSkinInstance/partiitons).
	std::vector<nifly::Triangle> tris;			 // Points are indices to the verts list for this partition. (eg. starting at 0).
	std::vector<int> verts;						 // All referenced verts in this partition.
	std::vector<int> bones;						 // All referenced bones in this partition.
	std::vector<std::vector<float>> vertWeights; // Vert order list of weights per vertex.
	std::vector<std::vector<int>> vertBones;	 // Vert order list of bones per vertex.
};

/* Represents animation weighting to a common skeleton across multiple shapes, sourced from nif files*/
class AnimInfo {
private:
	nifly::NifFile* refNif = nullptr;

	// Starfield binds bones by name, so a bone can be skinned without being in the editing skeleton
	bool LacksSkeletonBind(const std::string& boneName) const;
	// The source shape's bind of a bone, converted to the target shape's skin coordinates
	std::optional<nifly::MatTransform> BindFromShape(const std::string& sourceShape, const std::string& targetShape, const std::string& boneName) const;
	std::optional<nifly::MatTransform> FindBindOnOtherShape(const std::string& targetShape, const std::string& boneName) const;

	AnimSkeleton* skeleton = nullptr;

public:
	// The shapes are bound to the bones of the skeleton, which has to outlive the AnimInfo
	explicit AnimInfo(AnimSkeleton& inSkeleton)
		: skeleton(&inSkeleton) {}

	AnimSkeleton& GetSkeleton() const { return *skeleton; }

	std::map<std::string, std::vector<std::string>> shapeBones;
	std::unordered_map<std::string, AnimSkin> shapeSkinning; // Shape to skin association.
	// Loading never changes custom bones the skeleton has already, for a project loaded next to the open one
	bool keepKnownBones = false;

	nifly::NifFile* GetRefNif() { return refNif; };
	const nifly::NifFile* GetRefNif() const { return refNif; };
	void SetRefNif(nifly::NifFile* nif) { refNif = nif; };

	// Returns true if a new bone is added, false if the bone already exists.
	// An explicit bind is used only for a newly added bone; existing binds are preserved.
	// Without one, a Starfield bone missing from the skeleton takes its bind from another shape that has it.
	bool AddShapeBone(const std::string& shape, const std::string& boneName, const std::optional<nifly::MatTransform>& skinToBone = std::nullopt);
	// For Starfield bones absent from the editing skeleton, use the reference shape's authored bind, converted to the target skin coordinates.
	std::optional<nifly::MatTransform> GetMissingBoneTransformForCopy(const std::string& sourceShape, const std::string& targetShape, const std::string& boneName) const;
	bool RemoveShapeBone(const std::string& shape, const std::string& boneName);

	void Clear();
	void ClearShape(const std::string& shape);
	void DeleteVertsForShape(const std::string& shape, const std::vector<uint16_t>& indices);

	// Loads the skinning information contained in the nif for all shapes.
	// Returns false if there is no skinning information.
	bool LoadFromNif(nifly::NifFile* nif);
	// Custom bones left in the skeleton that no shape uses get the transforms of the NIF, unless keepUnusedBones is set
	bool LoadFromNif(nifly::NifFile* nif, nifly::NiShape* shape, bool newRefNif = true, bool keepUnusedBones = false);
	bool CloneShape(nifly::NifFile* nif, nifly::NiShape* shape, const std::string& newShape);
	// Replaces the shape's bones and weights, e.g. with the ones captured before it was deleted
	void SetShapeSkin(const std::string& shape, const std::vector<std::string>& bones, const AnimSkin& skin);

	int GetShapeBoneIndex(const std::string& shapeName, const std::string& boneName) const;
	std::unordered_map<uint16_t, float>* GetWeightsPtr(const std::string& shape, const std::string& boneName);
	bool HasWeights(const std::string& shape, const std::string& boneName);
	void GetWeights(const std::string& shape, const std::string& boneName, std::unordered_map<uint16_t, float>& outVertWeights);
	void SetWeights(const std::string& shape, const std::string& boneName, std::unordered_map<uint16_t, float>& inVertWeights);
	bool GetXFormSkinToBone(const std::string& shape, const std::string& boneName, nifly::MatTransform& stransform);
	void SetXFormSkinToBone(const std::string& shape, const std::string& boneName, const nifly::MatTransform& stransform);
	// RecalcXFormSkinToBone recalculates a shape bone's xformSkinToBone
	// from other transforms.
	void RecalcXFormSkinToBone(const std::string& shape, const std::string& boneName);
	// RecursiveRecalcXFormSkinToBone calls RecalcXFormSkinToBone for the
	// given bone and all its descendants.
	void RecursiveRecalcXFormSkinToBone(const std::string& shape, AnimBone* bPtr);
	// ChangeGlobalToSkinTransform sets the global-to-skin transform for a
	// shape and updates all skin-to-bone transforms.
	void ChangeGlobalToSkinTransform(const std::string& shape, const nifly::MatTransform& newTrans);
	bool BoneHasInconsistentTransforms(const std::string& shape, const std::string& bone) const;
	void FindBonesWithInconsistentTransforms(const std::string& shape, std::unordered_map<std::string, nifly::MatTransform>& badStandard, std::unordered_map<std::string, nifly::MatTransform>& badCustom);
	void RecalcCustomBoneXFormsFromSkin(const std::string& shape, const std::string& boneName);
	bool CalcShapeSkinBounds(const std::string& shapeName, const int& boneIndex);
	// Most bones any vertex of the shape is weighted to. Weights too small to survive the 16 bits of a Starfield mesh
	// don't count.
	uint8_t GetMostBonesPerVertex(const std::string& shapeName) const;
	void CleanupBones();
	void WriteNodesToNif(nifly::NifFile* nif, const std::string& shapeException = "");
	// Returns false if a skinned bone is missing from the reference skeleton.
	// Starfield BSGeometry binds bones by name, so only its bones without a known bind count as missing.
	// A Starfield BSGeometry is saved with the bones per vertex lockedBonesPerVertex gives for it, or, without one or
	// when it gives 0, the most any of its vertices needs, up to 8.
	bool WriteToNif(nifly::NifFile* nif,
					const std::string& shapeException = "",
					const std::function<uint8_t(const std::string&)>& lockedBonesPerVertex = {});

	void RenameShape(const std::string& shapeName, const std::string& newShapeName);

	static void MatchSymmetricBoneNames(std::vector<std::string> boneNames, std::vector<std::pair<std::string, std::string>>& pairs, std::vector<std::string>& singles);
	void SwapBonesLR(const std::string& shapeName);

	nifly::MatTransform GetTransformShapeToGlobal(nifly::NiShape* shape) const;
	nifly::MatTransform GetTransformGlobalToShape(nifly::NiShape* shape) const;
	void SetTransformShapeToGlobal(nifly::NiShape* shape, const nifly::MatTransform& newShapeToGlobal);
	void SetTransformGlobalToShape(nifly::NiShape* shape, const nifly::MatTransform& newGlobalToShape);
};

class AnimSkeleton {
	std::map<std::string, AnimBone> allBones;
	std::map<std::string, AnimBone> customBones;
	std::string rootBone;
	int unknownCount = 0;
	bool allowCustomTransforms = true;

public:
	AnimSkeleton() = default;
	// Bones point at their parents and children in the skeleton
	AnimSkeleton(const AnimSkeleton&) = delete;
	AnimSkeleton& operator=(const AnimSkeleton&) = delete;

	nifly::NifFile refSkeletonNif;

	void Clear();

	// Loads the reference skeleton. On failure returns non-zero and, if given, sets errorMessage to a translated message for the user.
	int LoadFromNif(const std::string& fileName, wxString* errorMessage = nullptr);
	AnimBone& AddStandardBone(const std::string& boneName);
	AnimBone& AddCustomBone(const std::string& boneName);
	std::string GenerateBoneName();
	AnimBone* LoadCustomBoneFromNif(nifly::NifFile* nif, const std::string& boneName);
	// A custom bone that no shape uses, nor any bone below it: left from a file loaded earlier
	bool IsUnusedCustomBone(const std::string& boneName) const;
	// Gives a custom bone and the ones above it the transforms and parents they have in the NIF. The skeleton keeps the
	// bones of files loaded earlier, and another file can have bones of the same names elsewhere. Only for unused ones.
	void ReloadUnusedCustomBone(nifly::NifFile* nif, const std::string& boneName);

	bool RefBone(const std::string& boneName);
	bool ReleaseBone(const std::string& boneName);
	int GetBoneRefCount(const std::string& boneName);

	AnimBone* GetBonePtr(const std::string& boneName, const bool allowCustom = true);
	AnimBone* GetRootBonePtr();
	bool GetBoneTransformToGlobal(const std::string& boneName, nifly::MatTransform& xform);

	size_t GetActiveBoneCount() const;
	size_t GetActiveBoneNames(std::vector<std::string>& outBoneNames) const;
	size_t GetBoneNames(std::vector<std::string>& outBoneNames) const;
	void DisableCustomTransforms();
};

// Reflects a bone-to-global transform across the YZ plane (x -> -x). The
// rotation stays proper: the bone's Y and Z axes are mirrored and its X axis
// is flipped, so the mirrored bone is the left/right counterpart.
nifly::MatTransform MirrorTransformX(const nifly::MatTransform& xform);

// Orders bones so that every bone comes after its ancestors among them.
std::vector<AnimBone*> SortBonesParentsFirst(std::vector<AnimBone*> bones);

// Loads the skeleton configured as "Anim/DefaultSkeletonReference" into the
// skeleton, resolving a relative path against the application directory.
// Returns 0 on success.
int LoadDefaultSkeletonReference(AnimSkeleton& skeleton, wxString* errorMessage = nullptr);

// Bone name -> replacement pose-to-global transform, e.g. produced by the
// physics preview simulation.
using AnimPoseOverrideMap = std::unordered_map<std::string, nifly::MatTransform>;

// Applies CPU linear-blend skinning with the current pose to the given
// shape-space vertices of the shape. Bones present in poseOverrides use the
// override transform instead of their AnimBone::xformPoseToGlobal.
// outRotations, if given, gets the weight-blended bone rotation of each vertex
// in shape space, for turning model space normals along with the pose. Being
// blended, they aren't proper rotations.
void ApplySkinningToVerts(AnimInfo& anim,
						  nifly::NiShape* shape,
						  bool isSF,
						  const AnimPoseOverrideMap* poseOverrides,
						  std::vector<nifly::Vector3>& verts,
						  std::vector<nifly::Matrix3>* outRotations = nullptr);
