/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include <Object3d.hpp>

#include <functional>
#include <istream>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class AnimInfo;
class GLSurface;

namespace nifly {
class NifFile;
}

namespace Physics {
// Resolves a physics XML path as referenced by a NiStringExtraData (e.g.
// "SKSE\Plugins\hdtSkinnedMeshConfigs\outfit.xml") to a readable stream, or
// nullptr when it cannot be found.
using XmlStreamResolver = std::function<std::unique_ptr<std::istream>(const std::string& xmlPath)>;

// Bone name -> replacement pose-to-global transform produced by the
// simulation, consumed by the skinning code instead of
// AnimBone::xformPoseToGlobal for bones driven by physics. Spelled out again
// instead of including Anim.h, which would pull the skeleton classes into
// every user of this header; Controller.cpp asserts that this stays the
// same type as AnimPoseOverrideMap.
using PoseOverrideMap = std::unordered_map<std::string, nifly::MatTransform>;

// Shape name -> physics XML paths linked to that shape by the NIF it was
// loaded from, for shapes merged into a work NIF that no longer holds the
// node hierarchy the link came from.
using ShapePhysicsFileMap = std::unordered_map<std::string, std::vector<std::string>>;

// Direction the wind blows in. Named as the viewport shows it, which looks
// at the mesh from the front, but anchored to the mesh: the wind keeps
// blowing at the same side of it no matter how far the camera has turned it
// inside the physics world.
enum class WindDirection { Up, Down, Forward, Backward, Left, Right };

// The wind directions in the order both applications list them in their
// controls, so a selection index means the same thing in either.
const std::vector<std::string>& WindDirectionNames();
WindDirection WindDirectionFromIndex(int index);

// One bone of the mesh patch the cursor grabbed: where the patch holds on to
// that bone ("anchor", in NIF global space, same as PoseOverrideMap) and how
// much of the patch that bone carries. Weight 1 is the bone carrying the most
// of it, so the pull does not get stronger the more bones a patch spans.
struct GrabTarget {
	std::string boneName;
	nifly::Vector3 anchor;
	float weight = 1.0f;
};

// The physics values a <bone> element of a physics XML gives its bone, by the names the XML uses. Vector values are
// three keys, like "inertia.x".
struct SmpBoneValues {
	float mass = 0.0f;
	nifly::Vector3 inertia;
	float linearDamping = 0.0f;
	float angularDamping = 0.0f;
	float friction = 0.0f;
	float rollingFriction = 0.0f;
	float restitution = 0.0f;
	float marginMultiplier = 1.0f;
	float gravityFactor = 1.0f;
	float windFactor = 1.0f;

	// The keys in the order they're shown: mass, inertia.x, ..., wind-factor
	static const std::vector<std::string>& Keys();
	float* Find(const std::string& key);
	const float* Find(const std::string& key) const { return const_cast<SmpBoneValues*>(this)->Find(key); }
};

// The values of a <generic-constraint> (a joint) between two bones. All are vectors: "linearLowerLimit.x" and so on.
struct SmpJointValues {
	nifly::Vector3 linearLowerLimit;
	nifly::Vector3 linearUpperLimit;
	nifly::Vector3 angularLowerLimit;
	nifly::Vector3 angularUpperLimit;
	nifly::Vector3 linearStiffness;
	nifly::Vector3 angularStiffness;
	nifly::Vector3 linearDamping;
	nifly::Vector3 angularDamping;
	nifly::Vector3 linearEquilibrium;
	nifly::Vector3 angularEquilibrium;
	nifly::Vector3 linearBounce;
	nifly::Vector3 angularBounce;

	static const std::vector<std::string>& Keys();
	float* Find(const std::string& key);
	const float* Find(const std::string& key) const { return const_cast<SmpJointValues*>(this)->Find(key); }
};

struct SmpBoneInfo {
	// The XML as the mesh links it, like "SKSE\Plugins\hdtSkinnedMeshConfigs\3BBB-Amazing.xml"
	std::string xml;
	std::string name;
	// Moved by the simulation (mass above 0), rather than by the animation
	bool dynamic = false;
	SmpBoneValues values;
};

// A joint as it is now: its axes in the world (the columns: x, y, z), where its second bone is against the first along
// them (the numbers the limits and the equilibrium are given in) and its turn about them
struct SmpJointState {
	nifly::Matrix3 axes;
	nifly::Vector3 linearDiff;
	nifly::Vector3 angularDiff;
};

struct SmpJointInfo {
	std::string xml;
	std::string bodyA;
	std::string bodyB;
	SmpJointValues values;
};

// The values of FSMP's configs.json the simulation of one actor uses: the solver, the frequency, the rotation limits
// and the wind. The defaults are FSMP's own.
struct EngineSettings {
	// solver: numIterations, erp
	int numIterations = 16;
	float erp = 0.2f;
	// solver: min-fps (a step is at most 1/minFps long) and maxSubSteps (steps a frame at most)
	int minFps = 60;
	int maxSubSteps = 4;
	// How a frame's time becomes steps. Off: whole 1/60 s ticks, the remainder carried to the next frame (the
	// preview's own way). On: like FSMP each frame, all the time since the last step, in steps of the tick and one
	// step of what's left.
	bool fsmpTiming = false;
	// smp: clampRotations, rotationSpeedLimit (rad/s), unclampedResets, unclampedResetAngle
	bool clampRotations = true;
	float rotationSpeedLimit = 10.0f;
	bool unclampedResets = true;
	float unclampedResetAngle = 130.0f;
	// wind: enabled, windStrength. The preview's wind strength is measured against FSMP's default of 2.
	bool windEnabled = true;
	float windStrength = 2.0f;
};

// How much the simulation costs and how it steps, for a load display
struct EngineStats {
	size_t systems = 0;
	size_t bones = 0;
	size_t dynamicBones = 0;
	size_t constraints = 0;
	size_t collisionMeshes = 0;
	// The last frame that stepped: its time in ms, its steps and the time it simulated in seconds
	double lastStepMs = 0.0;
	int lastSubSteps = 0;
	float lastSimulatedTime = 0.0f;
	// Averaged over the last second
	double averageStepMs = 0.0;
	double maxStepMs = 0.0;
	double stepsPerSecond = 0.0;
	// The length of a step (FSMP's tick) and the time waiting to be simulated
	float tick = 0.0f;
	float pendingTime = 0.0f;
};

// True when "nif" or "shapePhysicsFiles" reference at least one physics XML,
// i.e. when a physics preview has anything to simulate. Only looks at extra
// data, so it is cheap enough to call whenever the loaded meshes change; the
// XMLs are neither resolved nor parsed. Always false without Bullet.
bool HasPhysicsLinks(nifly::NifFile* nif, const ShapePhysicsFileMap& shapePhysicsFiles);
// The physics XMLs the NIF links itself (on its shapes and nodes), each once
std::vector<std::string> GetPhysicsLinks(nifly::NifFile* nif);

/*
App-facing facade over the physics core ported from Faster HDT-SMP (see
src/physics/hdt/README.md for its origin, license and the port notes). Owns
the Bullet world and all physics systems built from the XMLs referenced by a
NIF's shapes. App-agnostic: depends only on nifly, AnimInfo/AnimSkeleton and
Bullet, never on OutfitProject or any UI type.

Without USE_BULLET every method is an inert stub so call sites stay valid in
builds without Bullet.
*/
class Controller {
public:
	Controller();
	~Controller();

	Controller(const Controller&) = delete;
	Controller& operator=(const Controller&) = delete;

	// Scans all shapes and nodes of the NIF for NiStringExtraData named
	// "HDT Skinned Mesh Physics Object" and adds the links of
	// "shapePhysicsFiles", which cover shapes whose original node hierarchy
	// is not part of this NIF. Resolves each XML through "resolver" and
	// builds one physics system per (xml, shape set).
	// Bones referenced by an XML but missing from the skeleton and the NIF
	// are reported in "outWarnings" and skipped.
	// Returns the number of systems built.
	size_t BuildFromNif(nifly::NifFile* nif,
						AnimInfo* anim,
						const XmlStreamResolver& resolver,
						const ShapePhysicsFileMap& shapePhysicsFiles,
						std::vector<std::string>& outWarnings);

	// Like BuildFromNif, but adds the systems of the NIF to the ones there are instead of replacing them, so the
	// meshes of one actor (body, outfits, hair) share a world and collide with each other by their tags, like the
	// game puts them. The NIF and its skinning have to outlive the controller like the first one's.
	// Returns the number of systems added.
	size_t AddFromNif(nifly::NifFile* nif,
					  AnimInfo* anim,
					  const XmlStreamResolver& resolver,
					  const ShapePhysicsFileMap& shapePhysicsFiles,
					  std::vector<std::string>& outWarnings);

	// Tears down all systems and the physics world.
	void Clear();

	// True when at least one system was built.
	bool IsActive() const;

	// Replaces the rest shape the collision meshes of "shapeName" were built
	// from, e.g. with the shape as the sliders morphed it. "verts" are
	// unskinned and indexed like the vertices of the NIF shape; a different
	// vertex count (e.g. after zapping) leaves the meshes as they are.
	void SetShapeVertices(const std::string& shapeName, const std::vector<nifly::Vector3>& verts);

	// Re-seats all dynamic bodies on the current kinematic pose. Call after
	// enabling physics, seeking an animation or any other teleport.
	void ResetDynamics();

	// Advances the simulation by the given wall-clock time. Simulates whole
	// 1/60 ticks only and carries the remainder over to the next call, so the
	// result does not depend on the rate this is called at. Time beyond a few
	// ticks is dropped rather than simulated, so a stall cannot explode the
	// simulation.
	void Step(float dtSeconds);

	// Reports a horizontal camera turntable rotation in degrees. Accumulated
	// into a root yaw offset so cloth/hair reacts as if the character turned
	// under a fixed camera.
	void InjectCameraYaw(float deltaDegrees);

	// World wind strength, 0 (off) to 1. Per-bone and per-system wind factors
	// from the XMLs still apply.
	void SetWindStrength(float strength);

	// Direction the wind blows in, relative to the mesh.
	void SetWindDirection(WindDirection direction);

	// Starts dragging the given bones by their anchors, as if the user had
	// taken hold of the mesh there. Bones no system simulates and bones the
	// pose drives (kinematic ones) are dropped; returns false when that leaves
	// nothing to drag. Replaces a grab still in progress.
	//
	// Nothing is moved directly: each bone is pulled towards where the cursor
	// wants its anchor through a critically damped spring, so the constraints,
	// collisions and gravity of the physics XML decide what the mesh actually
	// does on the way, and how far it gets at all.
	bool BeginGrab(const std::vector<GrabTarget>& targets);

	// Moves the grab to "offset" away from where it started (NIF global space).
	void UpdateGrab(const nifly::Vector3& offset);

	// Lets go. The bones keep whatever velocity the drag gave them, so a fast
	// release flings them.
	void EndGrab();

	bool IsGrabbing() const;

	// Places a sphere the simulation collides with at "position" (NIF global
	// space), creating it on first use. It is kinematic: cloth and hair are
	// pushed out of its way through the normal contact solver, so the
	// constraints, collisions and gravity of the physics XML still decide the
	// result, and nothing the sphere hits can move it.
	void SetProbe(const nifly::Vector3& position, float radius);

	// Takes the sphere back out of the world.
	void ClearProbe();

	bool IsProbeActive() const;

	// The bones <bone> elements gave physics values, and the generic constraints, of every system
	std::vector<SmpBoneInfo> GetBones() const;
	std::vector<SmpJointInfo> GetJoints() const;
	// The joint of the XML between the two bones as it is now. False if there's no such joint.
	bool GetJointState(const std::string& xml, const std::string& bodyA, const std::string& bodyB, SmpJointState& out) const;
	// Changes one value of a bone or a joint of the XML, in every system built from it, while it runs. False when the
	// change needs the world built again: a mass going to or from 0, or the margin of the collision shapes.
	bool SetBoneValue(const std::string& xml, const std::string& bone, const std::string& key, float value);
	bool SetJointValue(const std::string& xml, const std::string& bodyA, const std::string& bodyB, const std::string& key, float value);

	// Simulated replacement transforms for physics-driven bones.
	const PoseOverrideMap& PoseOverrides() const;

	// FSMP's settings for the solver, the stepping, the rotation limits and the wind
	void SetEngineSettings(const EngineSettings& settings);
	const EngineSettings& GetEngineSettings() const;
	EngineStats GetStats() const;

	// Bones another simulation moved (CBPC's), in NIF global space like PoseOverrideMap: the kinematic bones read
	// these instead of the skeleton's pose, the way the game's nodes carry every plugin's changes. The map has to
	// stay valid while the controller steps; null for none.
	void SetKinematicInputs(const PoseOverrideMap* inputs);

	// Names of shapes whose skinning uses at least one physics-driven bone.
	const std::unordered_set<std::string>& AffectedShapes() const;

	// Draws (or removes, when disabled) collider and constraint overlays.
	void UpdateDebugVis(GLSurface& gls, bool enabled);

private:
	struct Impl;
	std::unique_ptr<Impl> impl;
};
}
