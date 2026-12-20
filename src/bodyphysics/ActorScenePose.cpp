/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

// The view side of ActorScene: what's drawn over the meshes, which meshes are shown, the skeleton, the body turned to
// set angles, and the genitals' erection and angle.

#include "ActorScene.h"
#include "SceneFiles.h"
#include "SceneView.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>

using namespace nifly;

namespace BodyPhysics {

namespace {
constexpr float degToRad = 3.14159265358979f / 180.0f;
constexpr float radToDeg = 180.0f / 3.14159265358979f;

// A turn about a unit axis
Matrix3 TurnAbout(const Vector3& n, float angle) {
	const float c = std::cos(angle);
	const float s = std::sin(angle);
	const float t = 1.0f - c;
	return Matrix3(t * n.x * n.x + c,
				   t * n.x * n.y - s * n.z,
				   t * n.x * n.z + s * n.y,
				   t * n.x * n.y + s * n.z,
				   t * n.y * n.y + c,
				   t * n.y * n.z - s * n.x,
				   t * n.x * n.z - s * n.y,
				   t * n.y * n.z + s * n.x,
				   t * n.z * n.z + c);
}

bool StartsWithInsens(const std::string& text, const char* prefix) {
	const size_t length = std::char_traits<char>::length(prefix);
	if (text.size() < length)
		return false;
	for (size_t i = 0; i < length; i++)
		if (std::tolower(static_cast<unsigned char>(text[i])) != std::tolower(static_cast<unsigned char>(prefix[i])))
			return false;
	return true;
}

bool ContainsInsens(const std::string& text, const char* part) {
	std::string lower = text;
	std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	std::string lowerPart = part;
	std::transform(lowerPart.begin(), lowerPart.end(), lowerPart.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return lower.find(lowerPart) != std::string::npos;
}

// The shaft of SOS's and TNG's genitals, base first, and how far each bone bends down when soft (degrees, 90 in all)
const char* const genitalBones[] = {
	"NPC Genitals01 [Gen01]",
	"NPC Genitals02 [Gen02]",
	"NPC Genitals03 [Gen03]",
	"NPC Genitals04 [Gen04]",
	"NPC Genitals05 [Gen05]",
	"NPC Genitals06 [Gen06]",
};
const float genitalDroop[] = {28.0f, 20.0f, 14.0f, 11.0f, 9.0f, 8.0f};
// How far one step of SOS's bend (-9 to 9) turns the shaft at its base
constexpr float genitalBendStep = 5.0f;

const Vector3 colorSkeleton(0.85f, 0.85f, 0.9f);
const Vector3 colorSkeletonCbpc(0.2f, 0.9f, 0.3f);
const Vector3 colorSkeletonSmp(1.0f, 0.5f, 0.1f);
}

/* View */

void ActorScene::SetOverlayMode(OverlayMode mode) {
	overlayMode = mode;
	ApplyOverlayMode();
}

void ActorScene::SetPhysicsFocus(PhysicsFocus focus) {
	if (focus == physicsFocus)
		return;
	physicsFocus = focus;
	ApplyOverlayMode();
}

void ActorScene::ApplyOverlayMode() {
	const bool physics = overlayMode == OverlayMode::Physics || overlayMode == OverlayMode::All;
	const bool collisions = overlayMode == OverlayMode::Collisions || overlayMode == OverlayMode::All;
	showSkeleton = overlayMode == OverlayMode::Skeleton || overlayMode == OverlayMode::All;
	// The page picked on the Physics tab is the physics that runs, and only its own is drawn: CBPC's bones and collision
	// shapes on the CBPC page, SMP's bones on the SMP and Softbody pages. The other tabs show every kind's.
	const bool cbpcSide = physicsFocus == PhysicsFocus::All || physicsFocus == PhysicsFocus::Cbpc;
	const bool smpSide = physicsFocus != PhysicsFocus::Cbpc;
	showCbpcBones = physics && cbpcSide;
	showSmpBones = physics && smpSide;
	collisionVisible = collisions && cbpcSide;
	// SMP collides with meshes, not spheres: the ones of the object worn for it
	smpCollisionOverlay = collisions && physicsFocus != PhysicsFocus::All && !cbpcSide;
	if (smpObject && smpObject->visible != IsSmpObjectShown()) {
		smpObject->visible = IsSmpObjectShown();
		ApplyPartVisibility(*smpObject);
	}
	if (physics)
		EnsureCbpcConfig();

	UpdateCollisionShapes();
	UpdateSkeletonOverlay();
	UpdateSmpCollisionView();
	if (view)
		view->Render();
}

bool ActorScene::IsSoftbodyXml(const std::string& text) const {
	const std::string lower = SceneFiles::Lower(text);
	if (lower.find("softbody") != std::string::npos)
		return true;
	for (auto& xml : softbodyXmls)
		if (lower.find(xml) != std::string::npos)
			return true;
	return false;
}

void ActorScene::UpdateSmpCollisionView() {
	if (!view)
		return;

	// SMP collides mesh against mesh: the shapes its XMLs name. The page's own are tinted, and the SMP object's shown.
	const bool collisions = overlayMode == OverlayMode::Collisions || overlayMode == OverlayMode::All;
	const bool smpPage = physicsFocus == PhysicsFocus::Smp || physicsFocus == PhysicsFocus::Softbody;
	const bool on = collisions && smpPage && smp;

	for (Part* part : AllParts()) {
		const bool ofPage = on && part->softbody == (physicsFocus == PhysicsFocus::Softbody);
		bool any = false;
		for (auto& name : part->shapeNames) {
			const bool collider = ofPage && part->colliderShapes.count(name) > 0;
			view->SetShapeHighlight(MeshName(*part, name), collider);
			any = any || collider;
		}

		// The SMP object isn't shown otherwise
		if (part->kind == PartKind::SmpObject) {
			ApplyPartVisibility(*part);
			if (any)
				for (auto& name : part->shapeNames)
					if (part->colliderShapes.count(name) > 0)
						view->SetShapeVisible(MeshName(*part, name), true, true);
		}
	}
}

bool ActorScene::IsPartShown(const Part& part) const {
	switch (part.kind) {
		case PartKind::Body:
		case PartKind::Hands:
		case PartKind::Feet:
			return IsMeshGroupShown(MeshGroup::Body);
		case PartKind::Head: return IsMeshGroupShown(MeshGroup::Head);
		case PartKind::Hair: return IsMeshGroupShown(MeshGroup::Hair);
		case PartKind::Outfit: return IsMeshGroupShown(MeshGroup::Outfits);
		case PartKind::SmpObject: return true;
	}
	return true;
}

void ActorScene::SetMeshGroupShown(MeshGroup group, bool shown) {
	meshGroupShown[static_cast<size_t>(group)] = shown;
	for (Part* part : AllParts())
		ApplyPartVisibility(*part);
	if (view)
		view->Render();
}

std::vector<std::string> ActorScene::GetSkeletonBoneNames() const {
	std::vector<std::string> names;
	if (skeletonLoaded)
		const_cast<AnimSkeleton&>(skeleton).GetBoneNames(names);
	return names;
}

bool ActorScene::GetPoseBone(const std::string& name, MatTransform& out) {
	if (!skeletonLoaded)
		return false;
	AnimBone* bone = skeleton.GetBonePtr(name);
	if (!bone)
		return false;
	out = bone->xformPoseToGlobal;
	return true;
}

std::string ActorScene::FindPoseBoneNearRay(const Vector3& origin, const Vector3& dir) {
	if (!skeletonLoaded)
		return std::string();

	Vector3 along = dir;
	if (along.length() < 1e-6f)
		return std::string();
	along.Normalize();

	std::vector<std::string> names;
	skeleton.GetBoneNames(names);

	std::string best;
	float bestDistance = 0.0f;
	for (auto& name : names) {
		// The body's own bones: not the root, the nodes weapons and spell effects hang from, nor the helpers before a bone
		if (name.rfind("NPC ", 0) != 0 || name.find("Root") != std::string::npos || name.find("MagicNode") != std::string::npos
			|| name.find(" Pre") != std::string::npos)
			continue;
		AnimBone* bone = skeleton.GetBonePtr(name);
		if (!bone)
			continue;

		const Vector3 to = bone->xformPoseToGlobal.translation - origin;
		const float ahead = to.dot(along);
		if (ahead <= 0.0f)
			continue;
		const float distance = (to - along * ahead).length();
		if (best.empty() || distance < bestDistance) {
			best = name;
			bestDistance = distance;
		}
	}
	return best;
}

void ActorScene::UpdateSkeletonOverlay() {
	if (!view)
		return;

	if (!showSkeleton || !skeletonLoaded) {
		view->ClearSkeletonOverlay();
		return;
	}

	std::vector<std::string> names;
	skeleton.GetBoneNames(names);

	std::vector<SceneSkeletonBone> bones;
	std::unordered_map<std::string, int> indexOf;
	bones.reserve(names.size());

	// Parents before children, so a bone's parent has its index by the time it's needed
	std::vector<AnimBone*> order;
	for (auto& name : names) {
		AnimBone* bone = skeleton.GetBonePtr(name);
		if (bone && !bone->parent)
			order.push_back(bone);
	}
	for (size_t i = 0; i < order.size(); i++)
		for (AnimBone* child : order[i]->children)
			order.push_back(child);

	std::unordered_set<std::string> cbpcNodes;
	if (cbpc)
		for (auto& name : cbpc->GetNodeNames())
			cbpcNodes.insert(name);

	const Physics::PoseOverrideMap* smpMoved = smp ? &smp->PoseOverrides() : nullptr;
	for (AnimBone* bone : order) {
		const std::string& name = bone->boneName;
		const bool physicsBone = cbpcNodes.count(name) || (smpMoved && smpMoved->count(name));

		// The body's bones and those the physics moves; not the nodes weapons, shields and the camera hang off far around it,
		// nor the tail of the beast races
		const bool drawn = physicsBone || (StartsWithInsens(name, "NPC ") && !StartsWithInsens(name, "NPC Root") && !ContainsInsens(name, "Tail"));
		if (!drawn) {
			// Its children still hang off the nearest bone shown above it
			if (bone->parent) {
				auto parent = indexOf.find(bone->parent->boneName);
				if (parent != indexOf.end())
					indexOf[name] = parent->second;
			}
			continue;
		}

		SceneSkeletonBone shown;
		MatTransform xform;
		shown.position = FindCollisionNode(name, xform) ? xform.translation : bone->xformPoseToGlobal.translation;
		shown.name = name;
		shown.parent = -1;
		if (bone->parent) {
			auto parent = indexOf.find(bone->parent->boneName);
			if (parent != indexOf.end())
				shown.parent = parent->second;
		}

		shown.radius = 0.35f;
		if (cbpcNodes.count(name))
			shown.color = colorSkeletonCbpc;
		else if (smpMoved && smpMoved->count(name))
			shown.color = colorSkeletonSmp;
		else
			shown.color = colorSkeleton;

		indexOf[name] = static_cast<int>(bones.size());
		bones.push_back(shown);
	}

	view->SetSkeletonOverlay(bones);
}

/* Turning the body to set angles */

Vector3 ActorScene::GetBodyRotation() const {
	// bodyTransform.rotation = Rz * Ry * Rx
	const Matrix3& r = bodyTransform.rotation;
	const float sy = std::clamp(-r[2].x, -1.0f, 1.0f);
	const float y = std::asin(sy);
	float x = 0.0f;
	float z = 0.0f;
	if (std::fabs(sy) < 0.9999f) {
		x = std::atan2(r[2].y, r[2].z);
		z = std::atan2(r[1].x, r[0].x);
	}
	else {
		// Gimbal lock: X and Z turn about the same axis
		x = std::atan2(-r[1].z, r[1].y);
	}
	return Vector3(x * radToDeg, y * radToDeg, z * radToDeg);
}

void ActorScene::SetBodyRotation(const Vector3& degrees) {
	if (!skeletonLoaded)
		return;

	// Around the hips, which stay where they are now
	if (AnimBone* pelvis = skeleton.GetBonePtr("NPC Pelvis [Pelv]"))
		bodyPivot = pelvis->xformToGlobal.translation;
	else
		bodyPivot = Vector3(0.0f, 0.0f, 65.0f);

	const Vector3 pivot = bodyTransform.ApplyTransform(bodyPivot);
	const Matrix3 rotation = TurnAbout(Vector3(0.0f, 0.0f, 1.0f), degrees.z * degToRad) * TurnAbout(Vector3(0.0f, 1.0f, 0.0f), degrees.y * degToRad)
							 * TurnAbout(Vector3(1.0f, 0.0f, 0.0f), degrees.x * degToRad);

	bodyTransform.rotation = rotation;
	bodyTransform.translation = pivot - rotation * (bodyPivot * bodyTransform.scale);

	ApplySkeletonPose();
	if (!IsPumping())
		Refresh();
}

/* The genitals */

void ActorScene::NotifyPoseChanged() {
	if (onPoseChanged)
		onPoseChanged();
}

bool ActorScene::HasGenitalBones() const {
	if (!skeletonLoaded || !const_cast<AnimSkeleton&>(skeleton).GetBonePtr(genitalBones[0]))
		return false;

	// Some mesh worn is skinned to them
	for (Part* part : AllParts()) {
		if (!part->anim || !part->visible)
			continue;
		for (auto& [shape, skin] : part->anim->shapeSkinning)
			if (skin.boneNames.count(genitalBones[0]))
				return true;
	}
	return false;
}

void ActorScene::SetGenitalPose(float erection, float angle) {
	genitalErection = std::clamp(erection, 0.0f, 100.0f);
	genitalAngle = std::clamp(angle, -9.0f, 9.0f);
	ApplySkeletonPose();
	if (!IsPumping())
		Refresh();
	NotifyPoseChanged();
}

void ActorScene::ApplyGenitalPose() {
	if (!skeletonLoaded)
		return;

	// The genitals bend about the body's side to side axis, as the hips carry it
	if (genitalErection < 100.0f || genitalAngle != 0.0f) {
		Vector3 lateral(1.0f, 0.0f, 0.0f);
		if (AnimBone* pelvis = skeleton.GetBonePtr("NPC Pelvis [Pelv]"))
			lateral = pelvis->xformPoseToGlobal.rotation * (pelvis->xformToGlobal.rotation.Transpose() * lateral);
		lateral.Normalize();

		// Turns a bone about the side to side axis through its joint; up is toward the front and up, positive about +X
		auto bend = [&](AnimBone* bone, float degrees) {
			if (!bone || degrees == 0.0f)
				return;
			const Matrix3& world = bone->xformPoseToGlobal.rotation;
			const Matrix3 delta = world.Transpose() * TurnAbout(lateral, degrees * degToRad) * world;
			bone->poseRotVec = RotMatToVec(RotVecToMat(bone->poseRotVec) * delta);
			bone->UpdatePoseTransform();
		};

		// With SMP genital physics the simulation moves the shaft, so the angle turns the base it hangs off
		const bool shaftSimulated = smp && smp->PoseOverrides().count(genitalBones[0]) > 0;
		if (shaftSimulated)
			bend(skeleton.GetBonePtr("NPC GenitalsBase [GenBase]"), genitalAngle * genitalBendStep);

		const float soft = (100.0f - genitalErection) / 100.0f;
		for (size_t i = 0; i < std::size(genitalBones); i++) {
			float degrees = -soft * genitalDroop[i];
			if (i == 0 && !shaftSimulated)
				degrees += genitalAngle * genitalBendStep;
			bend(skeleton.GetBonePtr(genitalBones[i]), degrees);
		}
	}
}

} // namespace BodyPhysics
