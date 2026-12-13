/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "Anim.h"
#include "DiffData.h"
#include "utils/AABBTree.h"
#include "files/MaterialFile.h"
#include "files/SFLayeredMaterial.h"
#include "NifFile.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

enum class UndoType { VertexPosition, Mask, Weight, Color, Alpha, Mesh, Mirror, ShapeDelete, NodeTransform, BoneEdit };

// A custom bone's transform to its parent before and after an edit
struct UndoStateBoneXform {
	std::string boneName;
	nifly::MatTransform startXformToParent;
	nifly::MatTransform endXformToParent;
};

struct UndoStateVertexWeight {
	float startVal, endVal;
};

struct UndoStateBoneWeights {
	std::string boneName;
	std::unordered_map<uint16_t, UndoStateVertexWeight> weights;
	// Bind for a newly copied bone missing from the skeleton. Keep it with the weights so preview/apply/redo do not depend on a later reference shape.
	std::optional<nifly::MatTransform> skinToBone;
	// The edit added the bone to the shape, so undo removes it again when it's left without weights
	bool addedBone = false;
};

struct UndoStateVertexBoneWeight {
	std::string boneName;
	float w;
};

struct UndoStateVertexSliderDiff {
	std::string sliderName; // NOT the set name
	nifly::Vector3 diff;
};

struct UndoStateVertex {
	uint16_t index = 0; // index into array of vertices
	nifly::Vector3 pos; // position in skin coordinates
	nifly::Vector2 uv;
	nifly::Color4 color;
	// normal, tangent, and bitangent are directions in skin coordinates
	// (so use ApplyTransformToDir instead of ApplyTransform).
	nifly::Vector3 normal, tangent, bitangent;
	float eyeData = 0.0f;
	float mask = 0.0f;
	std::vector<UndoStateVertexBoneWeight> weights;
	std::vector<UndoStateVertexSliderDiff> diffs;
};

struct UndoStateTriangle {
	uint32_t index = 0; // index into array of triangles
	nifly::Triangle t;
	int partID = -1; // partition ID if there are partitions or segments
};

inline bool operator<(const UndoStateTriangle& t1, const UndoStateTriangle& t2) {
	return t1.index < t2.index;
}

struct UndoStateShape {
	std::string shapeName;
	// pointStartState and pointEndState are only meaningful for
	// UndoType::VertexPosition, UndoType::Mask, UndoType::Color,
	// and UndoType::Alpha.
	// For UndoType::Mask and UndoType::Alpha, only the x coordinate
	// is meaningful.
	std::unordered_map<int, nifly::Vector3> pointStartState;
	std::unordered_map<int, nifly::Vector3> pointEndState;
	// uvStartState and uvEndState are only meaningful for
	// UndoType::VertexPosition edits that also correct base mesh UVs.
	std::unordered_map<int, nifly::Vector2> uvStartState;
	std::unordered_map<int, nifly::Vector2> uvEndState;
	// restDiffs is only meaningful for UndoType::VertexPosition when the
	// edit occurred while posed. Contains rest-space NIF diffs per vertex,
	// used for pose-independent undo/redo (so changing the pose between
	// the edit and the undo doesn't break the mesh).
	std::unordered_map<int, nifly::Vector3> restDiffs;
    // A nonzero count identifies a transfer even when the old morph was empty.
    size_t transferVertexCount = 0;
    std::vector<nifly::Vector3> transferBefore;
    TargetDataDiffList sparseTransferBefore;
    void SetTransferBaseline(std::vector<nifly::Vector3> before);
    nifly::Vector3 TransferValueBefore(int vertex) const;
	// boneWeights is only meaningful for UndoType::Weight.
	std::vector<UndoStateBoneWeights> boneWeights;
	// delVerts, addVerts, delTris, and addTris are only meaningful for
	// UndoType::Mesh.  They are stored in sorted order by index.
	std::vector<UndoStateVertex> delVerts, addVerts;
	std::vector<UndoStateTriangle> delTris, addTris;
	// Optional segment/partition metadata snapshots used for mesh edits that
	// reconcile part assignments (for example merge geometry).
	bool hasSegmentInfo = false;
	nifly::NifSegmentationInfo segmentInfoBefore;
	nifly::NifSegmentationInfo segmentInfoAfter;
	bool hasPartitionInfo = false;
	nifly::NiVector<nifly::BSDismemberSkinInstance::PartitionInfo> partitionInfoBefore;
	nifly::NiVector<nifly::BSDismemberSkinInstance::PartitionInfo> partitionInfoAfter;
	bool hadVertexColors = false;
	// The LOD triangle lists of a Starfield shape before the mesh edit, recorded when the edit is first
	// applied. Undo restores them, since the edit drops the LOD triangles of deleted vertices.
	bool hasLodsBefore = false;
	std::vector<std::vector<nifly::Triangle>> lodsBefore;
	bool hasClothSources = false;
	std::vector<std::string> clothSourcesBefore, clothSourcesAfter;
};

struct UndoStateShapeSliderDiff {
	std::string sliderName;
	std::string targetDataName;
	std::unordered_map<uint16_t, nifly::Vector3> diffs;
};

struct UndoStateShapeDelete {
	std::string shapeName;
	bool wasBaseShape = false;
	nifly::NifFile nifBackup;
	std::vector<UndoStateShapeSliderDiff> sliderDiffs;
	std::vector<std::string> textures;
	std::optional<MaterialFile> materialFile;
	std::shared_ptr<const SFLayeredMaterial> sfMaterial;
	std::vector<std::string> physicsFiles;
	std::vector<std::string> clothSources;
	// Skinning as it was in the editor. The backup NIF only has the bones the shape was loaded with.
	bool hadSkinning = false;
	std::vector<std::string> bones;
	AnimSkin skin;
	// Reference info captured when wasBaseShape, restored on undo
	std::string refProjectFile;
	std::string refProjectName;
	std::string refShapeName;
};

struct UndoStateProject {
	UndoType undoType = UndoType::VertexPosition;
	std::vector<UndoStateShape> usss;

	// Shapes that were fully deleted. Used by UndoType::ShapeDelete and
	// UndoType::Mesh (when vertex deletion removes an entire shape).
	std::vector<UndoStateShapeDelete> deletedShapes;

	// if undoType is UndoType::VertexPosition and sliderName is not empty,
	// this is a slider shape edit rather than a base shape edit.
	std::string sliderName;

	// sliderscale is only set if this is a slider shape edit.  Non-zero.
	float sliderscale = 1.0f;

	bool mirrorX = false;
	bool mirrorY = false;
	bool mirrorZ = false;
	bool swapBonesX = false;

	// Fields below are only meaningful for UndoType::NodeTransform.  They
	// record the start/end transform-to-parent of a single bone/node whose
	// local transform was edited by the user.
	std::string boneName;
	nifly::MatTransform nodeStartXformToParent;
	nifly::MatTransform nodeEndXformToParent;

	// Only meaningful for UndoType::BoneEdit: custom bones whose transforms
	// were changed with their skin binds recalculated, parents first.
	std::vector<UndoStateBoneXform> boneXforms;
};
