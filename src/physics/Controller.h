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

// True when "nif" or "shapePhysicsFiles" reference at least one physics XML,
// i.e. when a physics preview has anything to simulate. Only looks at extra
// data, so it is cheap enough to call whenever the loaded meshes change; the
// XMLs are neither resolved nor parsed. Always false without Bullet.
bool HasPhysicsLinks(nifly::NifFile* nif, const ShapePhysicsFileMap& shapePhysicsFiles);

// The settings of FSMP's configs.json that change how the simulation behaves. The defaults are FSMP's own.
struct WorldSettings {
	int numIterations = 10;
	float erp = 0.2f;
	bool clampRotations = true;
	float rotationSpeedLimit = 10.0f;
	bool unclampedResets = true;
	float unclampedResetAngle = 120.0f;
	int minFps = 60;
};

// Reads the settings from the contents of a configs.json or userConfigs.json (SKSE/Plugins/hdtSkinnedMeshConfigs).
// Values that aren't in it keep what outSettings has. Returns false when it can't be parsed.
bool ReadWorldSettings(const std::string& json, WorldSettings& outSettings);

// A contact the solver worked with in the last tick: a simulated bone pushed off another one
struct BoneContact {
	std::string bone;
	std::string other;
	float depth = 0.0f;
};

// Where a joint stands inside its angular limits, in radians. An axis with lower > upper is free.
struct JointAngles {
	std::string bone;	// the simulated bone, the lower one of a chain's link
	std::string parent; // the bone it hangs on
	float angle[3] = {0.0f, 0.0f, 0.0f};
	float lower[3] = {0.0f, 0.0f, 0.0f};
	float upper[3] = {0.0f, 0.0f, 0.0f};
};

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
	// With "onlyGivenFiles" the links in the NIF itself are ignored, for
	// simulating with other files than the linked ones.
	// Returns the number of systems built.
	size_t BuildFromNif(nifly::NifFile* nif,
						AnimInfo* anim,
						const XmlStreamResolver& resolver,
						const ShapePhysicsFileMap& shapePhysicsFiles,
						std::vector<std::string>& outWarnings,
						bool onlyGivenFiles = false);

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

	// Advances the simulation by exactly one tick of this length, like the game does once per frame at that frame
	// rate: ticks longer than the minimum frame rate of the settings allows are solved in several steps. For
	// measuring; Step is for playing in real time. Ticks have to be longer than 1/300 s, Bullet doesn't step less.
	void Tick(float tickSeconds);

	// Applies the settings of the game's configs.json, for the systems built already and later ones
	void SetWorldSettings(const WorldSettings& settings);

	// Where the character stands and faces in the world: moves the skeleton under the hair without the pose
	// knowing. Replaces the camera yaw.
	void SetRootMotion(const nifly::Vector3& position, float yawDegrees);

	// Records the contacts of every tick from now on
	void RecordContacts(bool record);
	// The contacts of the last tick, one per pair of bones
	const std::vector<BoneContact>& Contacts() const;
	// The joints with angular limits, as the solver last saw them
	std::vector<JointAngles> Joints() const;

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

	// Simulated replacement transforms for physics-driven bones.
	const PoseOverrideMap& PoseOverrides() const;

	// Names of shapes whose skinning uses at least one physics-driven bone.
	const std::unordered_set<std::string>& AffectedShapes() const;

	// Draws (or removes, when disabled) collider and constraint overlays.
	void UpdateDebugVis(GLSurface& gls, bool enabled);

private:
	struct Impl;
	std::unique_ptr<Impl> impl;
};
}
