/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

// BodySlide: the CBPC collision spheres and capsules on the preview, and editing them

#include "BodySlideApp.h"
#include "ui/bodyslide/PreviewPanel.h"
#include "utils/PlatformUtil.h"
#include "utils/StringStuff.h"

#include <algorithm>
#include <fstream>

#include <wx/filename.h>

using namespace nifly;

namespace {
// Shapes of nodes that are pushed away, of nodes that push, and of nodes that do both
const Vector3 colorAffected(1.0f, 0.35f, 0.6f);
const Vector3 colorCollider(0.3f, 0.75f, 1.0f);
const Vector3 colorBoth(0.75f, 0.5f, 1.0f);
// The selected shape and the one on the other side that moves along with it
const Vector3 colorSelected(1.0f, 0.85f, 0.2f);
const Vector3 colorMirror(1.0f, 0.55f, 0.15f);

constexpr float alphaNormal = 0.4f;
constexpr float alphaDimmed = 0.22f;
constexpr float alphaSelected = 0.6f;

// A bone of the skeleton by name, which the game matches regardless of case
AnimBone* FindSkeletonBone(AnimSkeleton& skeleton, const std::string& name) {
	if (AnimBone* bone = skeleton.GetBonePtr(name))
		return bone;

	std::vector<std::string> boneNames;
	skeleton.GetBoneNames(boneNames);
	for (auto& boneName : boneNames)
		if (StringsEqualInsens(boneName.c_str(), name.c_str()))
			return skeleton.GetBonePtr(boneName);

	return nullptr;
}
}

bool BodySlideApp::LoadPreviewCollisionFile(const std::string& fileName, std::string& errorOut) {
	auto file = std::make_unique<CBPC::CollisionFile>();
	if (!file->Load(fileName, &errorOut)) {
		wxLogError("Failed to load CBPC collision file '%s': %s", fileName, errorOut);
		return false;
	}

	size_t affected = 0;
	size_t colliders = 0;
	for (auto& node : file->GetNodes()) {
		if (node.roles & CBPC::RoleAffected)
			affected++;
		if (node.roles & CBPC::RoleCollider)
			colliders++;
	}

	wxLogMessage("Loaded CBPC collision file '%s': %zu affected and %zu collider nodes, %zu of %zu shapes in use.",
				 fileName,
				 affected,
				 colliders,
				 file->CountShapes(true),
				 file->CountShapes(false));

	for (auto& warning : file->GetWarnings())
		wxLogWarning("CBPC collision file '%s': %s", fileName, warning);

	previewCollisionSaved = std::make_unique<CBPC::CollisionFile>(*file);
	previewCollision = std::move(file);
	previewCollisionSkeletonFailed = false;
	previewCollisionMissingNodes.clear();
	previewCollisionSelNode = -1;
	previewCollisionSelShape = -1;

	// Pairs of left and right nodes, among the nodes CBPC uses
	auto& nodes = previewCollision->GetNodes();
	previewCollisionMirrorNodes.assign(nodes.size(), -1);

	std::vector<std::string> usedNames;
	for (auto& node : nodes)
		if (node.roles & (CBPC::RoleAffected | CBPC::RoleCollider))
			usedNames.push_back(node.name);

	std::vector<std::pair<std::string, std::string>> pairs;
	std::vector<std::string> singles;
	AnimInfo::MatchSymmetricBoneNames(usedNames, pairs, singles);

	auto indexOf = [&nodes](const std::string& name) {
		for (size_t i = 0; i < nodes.size(); i++)
			if (nodes[i].name == name)
				return static_cast<int>(i);
		return -1;
	};

	for (auto& pair : pairs) {
		const int first = indexOf(pair.first);
		const int second = indexOf(pair.second);
		if (first >= 0 && second >= 0) {
			previewCollisionMirrorNodes[first] = second;
			previewCollisionMirrorNodes[second] = first;
		}
	}

	RefreshPreviewCbpcCollisions();

	UpdatePreviewCollision();
	if (preview) {
		preview->Render();
		preview->CollisionStateChanged();
	}

	return true;
}

void BodySlideApp::SetPreviewCollisionVisible(bool visible) {
	previewCollisionVisible = visible;

	UpdatePreviewCollision();
	if (preview)
		preview->Render();
}

bool BodySlideApp::FindPreviewCollisionNode(const std::string& nodeName, MatTransform& outXform) {
	// A simulated bone is where the simulation put it
	if (previewPhysicsRunning) {
		for (auto& physics : previewPhysics) {
			auto& overrides = physics.controller->PoseOverrides();
			auto it = overrides.find(nodeName);
			if (it != overrides.end()) {
				outXform = it->second;
				return true;
			}
		}
	}

	if (previewCbpcRunning && previewCbpc) {
		auto& overrides = previewCbpc->GetOverrides();
		auto it = overrides.find(nodeName);
		if (it != overrides.end()) {
			outXform = it->second;
			return true;
		}
	}

	// The skeleton is posed like the preview, and at rest without a pose, which is where the
	// game's skeleton has the nodes too
	if (!previewCollisionSkeletonFailed) {
		if (EnsurePreviewSkeleton()) {
			if (AnimBone* bone = FindSkeletonBone(skeleton, nodeName)) {
				outXform = bone->xformPoseToGlobal;
				return true;
			}
		}
		else {
			previewCollisionSkeletonFailed = true;
		}
	}

	// A node only a previewed NIF has, as it's stored there
	for (auto& pp : projects) {
		if (pp->baseNif && pp->modNif.GetNodeTransformToGlobal(nodeName, outXform))
			return true;
	}

	for (auto& nif : previewLooseNifs) {
		if (nif->GetNodeTransformToGlobal(nodeName, outXform))
			return true;
	}

	return false;
}

int BodySlideApp::GetPreviewCollisionWeight() const {
	if (previewCollisionWeightOverride >= 0)
		return previewCollisionWeightOverride;

	return preview ? preview->GetWeight() : 100;
}

void BodySlideApp::SetPreviewCollisionWeightOverride(int weight) {
	previewCollisionWeightOverride = weight < 0 ? -1 : std::clamp(weight, 0, 100);

	UpdatePreviewCollision();
	if (preview)
		preview->Render();
}

void BodySlideApp::UpdatePreviewCollision() {
	if (!preview)
		return;

	if (!previewCollisionVisible || !previewCollision) {
		preview->ClearCollisionShapes();
		return;
	}

	// The actor weight CBPC blends the weight 0 and weight 100 values by
	const float weight = static_cast<float>(GetPreviewCollisionWeight());

	const bool anySelected = previewCollisionSelNode >= 0;
	const int mirrorNode = GetPreviewCollisionMirrorNode(previewCollisionSelNode);

	std::vector<PreviewCollisionShape> shapes;
	std::vector<std::string> missingNodes;

	auto& nodes = previewCollision->GetNodes();
	for (size_t n = 0; n < nodes.size(); n++) {
		auto& node = nodes[n];
		const bool affected = (node.roles & CBPC::RoleAffected) != 0;
		const bool collider = (node.roles & CBPC::RoleCollider) != 0;

		// Nodes that aren't listed have no effect in the game, and the VR hands have no node here
		if (!affected && !collider)
			continue;

		if (node.shapes.empty())
			continue;

		MatTransform xform;
		if (!FindPreviewCollisionNode(node.name, xform)) {
			missingNodes.push_back(node.name);
			continue;
		}

		// CBPC scales the shapes by the node's scale, as much as the scale weight says
		const float nodeScale = 1.0f - (1.0f - xform.scale) * node.scaleWeight;
		const Vector3 roleColor = affected && collider ? colorBoth : (affected ? colorAffected : colorCollider);

		for (size_t s = 0; s < node.shapes.size(); s++) {
			auto& shape = node.shapes[s];

			PreviewCollisionShape visual;
			visual.capsule = shape.capsule;
			visual.nodeName = node.name;
			visual.nodeIndex = static_cast<int>(n);
			visual.shapeIndex = static_cast<int>(s);

			const bool selected = visual.nodeIndex == previewCollisionSelNode && visual.shapeIndex == previewCollisionSelShape;
			const bool mirrored = visual.nodeIndex == mirrorNode && visual.shapeIndex == previewCollisionSelShape;
			if (selected) {
				visual.color = colorSelected;
				visual.alpha = alphaSelected;
			}
			else if (mirrored) {
				visual.color = colorMirror;
				visual.alpha = alphaSelected;
			}
			else {
				visual.color = roleColor;
				visual.alpha = anySelected ? alphaDimmed : alphaNormal;
			}

			visual.p1 = xform.translation + xform.rotation * (shape.points[0].OffsetAt(weight) * nodeScale);
			visual.r1 = shape.points[0].RadiusAt(weight) * nodeScale;

			if (shape.capsule) {
				visual.p2 = xform.translation + xform.rotation * (shape.points[1].OffsetAt(weight) * nodeScale);
				visual.r2 = shape.points[1].RadiusAt(weight) * nodeScale;
			}

			shapes.push_back(visual);
		}
	}

	for (auto& nodeName : missingNodes) {
		if (std::find(previewCollisionMissingNodes.begin(), previewCollisionMissingNodes.end(), nodeName) != previewCollisionMissingNodes.end())
			continue;

		previewCollisionMissingNodes.push_back(nodeName);
		wxLogWarning("CBPC collision: the node '%s' is neither in the skeleton nor in the previewed meshes, so its shapes aren't shown.", nodeName);
	}

	preview->SetCollisionShapes(shapes);
}

void BodySlideApp::SelectPreviewCollisionShape(int nodeIndex, int shapeIndex) {
	if (!previewCollision || nodeIndex < 0 || static_cast<size_t>(nodeIndex) >= previewCollision->GetNodes().size() || shapeIndex < 0
		|| static_cast<size_t>(shapeIndex) >= previewCollision->GetNodes()[nodeIndex].shapes.size()) {
		nodeIndex = -1;
		shapeIndex = -1;
	}

	if (nodeIndex == previewCollisionSelNode && shapeIndex == previewCollisionSelShape)
		return;

	previewCollisionSelNode = nodeIndex;
	previewCollisionSelShape = shapeIndex;

	UpdatePreviewCollision();
	if (preview) {
		preview->Render();
		preview->CollisionStateChanged();
	}
}

int BodySlideApp::GetPreviewCollisionMirrorNode(int nodeIndex) const {
	if (nodeIndex < 0 || static_cast<size_t>(nodeIndex) >= previewCollisionMirrorNodes.size())
		return -1;

	return previewCollisionMirrorNodes[nodeIndex];
}

Matrix3 BodySlideApp::GetPreviewCollisionMirrorTransform(int fromNode, int toNode) {
	// Mirrored across the body's middle, which is X in the skeleton
	const Matrix3 mirrorX(-1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f);

	if (!previewCollision || previewCollisionSkeletonFailed || !EnsurePreviewSkeleton())
		return mirrorX;

	auto& nodes = previewCollision->GetNodes();
	if (fromNode < 0 || toNode < 0 || static_cast<size_t>(fromNode) >= nodes.size() || static_cast<size_t>(toNode) >= nodes.size())
		return mirrorX;

	AnimBone* from = FindSkeletonBone(skeleton, nodes[fromNode].name);
	AnimBone* to = FindSkeletonBone(skeleton, nodes[toNode].name);
	if (!from || !to)
		return mirrorX;

	// From the first node's coordinates to the skeleton's, mirrored there, and into the other
	// node's coordinates, all at rest. For bones that mirror each other this is a flip of X.
	return to->xformToGlobal.rotation.Transpose() * mirrorX * from->xformToGlobal.rotation;
}

void BodySlideApp::EditPreviewCollisionShape(int nodeIndex, int shapeIndex, int ends, int weights, const Vector3& offsetChange, float radiusChange, bool mirror) {
	if (!previewCollision)
		return;

	auto& nodes = previewCollision->GetNodes();

	auto apply = [&](int n, int s, const Vector3& change) {
		if (n < 0 || static_cast<size_t>(n) >= nodes.size() || s < 0 || static_cast<size_t>(s) >= nodes[n].shapes.size())
			return;

		auto& shape = nodes[n].shapes[s];
		for (int e = 0; e < (shape.capsule ? 2 : 1); e++) {
			if (!(ends & (1 << e)))
				continue;

			for (int w = 0; w < 2; w++) {
				if (!(weights & (1 << w)))
					continue;

				shape.points[e].offset[w] += change;
				shape.points[e].radius[w] = std::max(0.0f, shape.points[e].radius[w] + radiusChange);
			}
		}

		shape.edited = true;
		previewCollision->SetModified();
	};

	apply(nodeIndex, shapeIndex, offsetChange);

	if (mirror) {
		const int mirrorNode = GetPreviewCollisionMirrorNode(nodeIndex);
		if (mirrorNode >= 0)
			apply(mirrorNode, shapeIndex, GetPreviewCollisionMirrorTransform(nodeIndex, mirrorNode) * offsetChange);
	}

	RefreshPreviewCbpcCollisions();
	UpdatePreviewCollision();
	if (preview)
		preview->Render();
}

void BodySlideApp::RevertPreviewCollisionShape(int nodeIndex, int shapeIndex, bool mirror) {
	if (!previewCollision || !previewCollisionSaved)
		return;

	auto& nodes = previewCollision->GetNodes();
	auto& savedNodes = previewCollisionSaved->GetNodes();

	auto revert = [&](int n, int s) {
		if (n < 0 || static_cast<size_t>(n) >= nodes.size() || static_cast<size_t>(n) >= savedNodes.size() || s < 0
			|| static_cast<size_t>(s) >= nodes[n].shapes.size() || static_cast<size_t>(s) >= savedNodes[n].shapes.size())
			return;

		nodes[n].shapes[s] = savedNodes[n].shapes[s];
	};

	revert(nodeIndex, shapeIndex);
	if (mirror)
		revert(GetPreviewCollisionMirrorNode(nodeIndex), shapeIndex);

	previewCollision->RefreshModified();

	RefreshPreviewCbpcCollisions();
	UpdatePreviewCollision();
	if (preview)
		preview->Render();
}

bool BodySlideApp::SavePreviewCollisionFile(const std::string& fileName, std::string& errorOut) {
	if (!previewCollision) {
		errorOut = "No CBPC collision file is loaded.";
		return false;
	}

	if (!previewCollision->Save(fileName, &errorOut)) {
		wxLogError("Failed to save CBPC collision file '%s': %s", fileName, errorOut);
		return false;
	}

	wxLogMessage("Saved CBPC collision file '%s'.", fileName);
	previewCollisionSaved = std::make_unique<CBPC::CollisionFile>(*previewCollision);

	if (preview)
		preview->CollisionStateChanged();

	return true;
}

void BodySlideApp::RefreshPreviewCbpcCollisions() {
	if (previewCbpc)
		previewCbpc->SetCollisions(previewCollision.get());
}

void BodySlideApp::StopPreviewCbpcPhysics() {
	const bool wasRunning = previewCbpcRunning;
	previewCbpcRunning = false;
	previewCbpc.reset();
	previewMergedOverrides.clear();

	if (wasRunning && preview)
		preview->SetCbpcPhysicsChecked(false);

	UpdatePreviewPump();
}

bool BodySlideApp::EnablePreviewCbpcPhysics(bool enable, std::string* errorOut) {
	auto fail = [errorOut](const std::string& error) {
		if (errorOut)
			*errorOut = error;
		wxLogWarning("CBPC physics: %s", error);
		return false;
	};

	if (!enable) {
		if (previewCbpcRunning) {
			StopPreviewCbpcPhysics();
			// Back to the shapes as the sliders and the pose have them
			RefreshPreviewSkinning();
		}
		return true;
	}

	if (previewCbpcRunning)
		return true;

	if (!IsPreviewRenderable() || projects.empty())
		return fail("Show an outfit or body in the preview first.");

	// The simulation reads the posed skeleton for the nodes it doesn't move
	if (!EnsurePreviewSkinning())
		return fail("The reference skeleton could not be loaded.");

	// CBPC reads its configs from the SKSE plugin folder of the game data. Started from Mod
	// Organizer, that folder shows the files of all enabled mods.
	wxFileName pluginFolder = wxFileName::DirName(wxString::FromUTF8(Config["GameDataPath"]));
	pluginFolder.AppendDir("SKSE");
	pluginFolder.AppendDir("Plugins");
	const std::string folder = pluginFolder.GetPath(wxPATH_GET_VOLUME | wxPATH_GET_SEPARATOR).ToUTF8().data();

	if (!previewCbpcConfig.Load(folder))
		return fail("No CBPCMasterConfig file was found in " + folder);

	wxLogMessage("CBPC physics: read %zu files from %s", previewCbpcConfig.filesRead.size(), folder);
	for (auto& warning : previewCbpcConfig.warnings)
		wxLogMessage("CBPC physics: %s", warning);

	auto simulation = std::make_unique<CBPC::Simulation>();

	// CBPC moves a node relative to its parent in the game's skeleton, whose node tree differs from
	// the reference skeleton's around the breasts
	wxFileName skeletonFile = wxFileName::DirName(wxString::FromUTF8(Config["GameDataPath"]));
	skeletonFile.AppendDir("meshes");
	skeletonFile.AppendDir("actors");
	skeletonFile.AppendDir("character");
	skeletonFile.AppendDir("character assets female");
	skeletonFile.SetFullName("skeleton_female.nif");
	const std::string skeletonPath = skeletonFile.GetFullPath().ToUTF8().data();

	previewCbpcSkeleton = std::make_unique<nifly::NifFile>();
	bool gameSkeleton = false;
	if (PlatformUtil::FileExists(skeletonPath)) {
		std::fstream file;
		PlatformUtil::OpenFileStream(file, skeletonPath, std::ios::in | std::ios::binary);
		gameSkeleton = previewCbpcSkeleton->Load(file) == 0;
	}

	if (gameSkeleton) {
		simulation->SetSkeleton(*previewCbpcSkeleton);
		wxLogMessage("CBPC physics: the nodes move in the skeleton '%s'.", skeletonPath);
	}
	else {
		previewCbpcSkeleton.reset();
		simulation->SetSkeleton(skeleton.refSkeletonNif);
		wxLogWarning("CBPC physics: the game's skeleton '%s' wasn't found, so the nodes move in the reference skeleton.", skeletonPath);
	}

	const float weight = preview ? static_cast<float>(preview->GetWeight()) : 100.0f;
	simulation->Build(previewCbpcConfig, previewCollision.get(), true, weight);

	for (auto& node : simulation->GetMissingNodes())
		wxLogMessage("CBPC physics: the skeleton has no node '%s', which a config maps.", node);

	if (simulation->GetNodeCount() == 0)
		return fail("The CBPC configs don't map any node of the skeleton.");

	wxLogMessage("CBPC physics: simulating %zu nodes%s.",
				 simulation->GetNodeCount(),
				 previewCollision ? ", colliding with the shapes of the loaded collision file" : " without collisions (no collision file is loaded)");

	previewCbpc = std::move(simulation);
	previewCbpcRunning = true;
	previewClock.Reset();
	UpdatePreviewPump();

	// Fills the morphed vertex cache and shows the first frame
	UpdatePreview();
	return true;
}
