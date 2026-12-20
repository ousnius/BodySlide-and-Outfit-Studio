/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "Controller.h"

// The wind direction list is part of the interface both applications build
// their controls from, so it exists with or without Bullet.
namespace Physics {
const std::vector<std::string>& WindDirectionNames() {
	static const std::vector<std::string> names{"Up", "Down", "Forward", "Backward", "Left", "Right"};
	return names;
}

WindDirection WindDirectionFromIndex(int index) {
	static const WindDirection directions[]
		= {WindDirection::Up, WindDirection::Down, WindDirection::Forward, WindDirection::Backward, WindDirection::Left, WindDirection::Right};

	if (index < 0 || index >= static_cast<int>(sizeof(directions) / sizeof(directions[0])))
		return WindDirection::Right;

	return directions[index];
}

namespace {
float* VectorPart(nifly::Vector3& vector, char axis) {
	switch (axis) {
		case 'x': return &vector.x;
		case 'y': return &vector.y;
		case 'z': return &vector.z;
		default: return nullptr;
	}
}

// "name.x" -> the x of the vector named so
float* FindVectorValue(const std::string& key, const std::vector<std::pair<const char*, nifly::Vector3*>>& vectors) {
	const size_t dot = key.rfind('.');
	if (dot == std::string::npos || dot + 2 != key.size())
		return nullptr;

	const std::string name = key.substr(0, dot);
	for (auto& [vectorName, vector] : vectors)
		if (name == vectorName)
			return VectorPart(*vector, key[dot + 1]);
	return nullptr;
}
}

const std::vector<std::string>& SmpBoneValues::Keys() {
	static const std::vector<std::string> keys{"mass",
											   "inertia.x",
											   "inertia.y",
											   "inertia.z",
											   "linearDamping",
											   "angularDamping",
											   "friction",
											   "rollingFriction",
											   "restitution",
											   "gravity-factor",
											   "wind-factor",
											   "margin-multiplier"};
	return keys;
}

float* SmpBoneValues::Find(const std::string& key) {
	if (key == "mass")
		return &mass;
	if (key == "linearDamping")
		return &linearDamping;
	if (key == "angularDamping")
		return &angularDamping;
	if (key == "friction")
		return &friction;
	if (key == "rollingFriction")
		return &rollingFriction;
	if (key == "restitution")
		return &restitution;
	if (key == "margin-multiplier")
		return &marginMultiplier;
	if (key == "gravity-factor")
		return &gravityFactor;
	if (key == "wind-factor")
		return &windFactor;
	return FindVectorValue(key, {{"inertia", &inertia}});
}

const std::vector<std::string>& SmpJointValues::Keys() {
	static const std::vector<std::string> keys = [] {
		std::vector<std::string> all;
		for (auto name : {"linearLowerLimit",
						  "linearUpperLimit",
						  "angularLowerLimit",
						  "angularUpperLimit",
						  "linearStiffness",
						  "angularStiffness",
						  "linearDamping",
						  "angularDamping",
						  "linearEquilibrium",
						  "angularEquilibrium",
						  "linearBounce",
						  "angularBounce"})
			for (auto axis : {".x", ".y", ".z"})
				all.push_back(std::string(name) + axis);
		return all;
	}();
	return keys;
}

float* SmpJointValues::Find(const std::string& key) {
	return FindVectorValue(key,
						   {{"linearLowerLimit", &linearLowerLimit},
							{"linearUpperLimit", &linearUpperLimit},
							{"angularLowerLimit", &angularLowerLimit},
							{"angularUpperLimit", &angularUpperLimit},
							{"linearStiffness", &linearStiffness},
							{"angularStiffness", &angularStiffness},
							{"linearDamping", &linearDamping},
							{"angularDamping", &angularDamping},
							{"linearEquilibrium", &linearEquilibrium},
							{"angularEquilibrium", &angularEquilibrium},
							{"linearBounce", &linearBounce},
							{"angularBounce", &angularBounce}});
}
}

#ifdef USE_BULLET

#include "NiflyBullet.h"
#include "DebugDraw.h"
#include "SystemBuilder.h"
#include "physics/hdt/hdtSkinnedMeshWorld.h"

#include "components/Anim.h"

#include <ExtraData.hpp>
#include <NifFile.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <sstream>
#include <type_traits>

namespace Physics {
// The skinning code takes the override map through Anim.h, which cannot depend
// on this module; keep the two spellings of the type interchangeable.
static_assert(std::is_same<PoseOverrideMap, AnimPoseOverrideMap>::value, "PoseOverrideMap must match AnimPoseOverrideMap");

namespace {
	// The NiStringExtraData name the game scans for (case-insensitive, like
	// BSFixedString comparison in hdtSMP64's DefaultBBP scan).
	const hdt::IDStr physicsExtraDataName("HDT Skinned Mesh Physics Object");

	// Same world units as hdtConvertNi.h upstream
	constexpr float scaleRealWorld = 0.01425f;
	constexpr float scaleSkyrim = 1.0f / scaleRealWorld;

	// Wind strength 1 is well past the strongest vanilla weather wind (which
	// is scaleSkyrim): exaggerated wind is the point of a test tool, and the
	// in-game maximum barely moves stiffer setups.
	constexpr float maxWindScale = 3.0f;

	// How long the grab spring would take to close the gap to the cursor on its
	// own. Short enough that the mesh feels attached to the cursor, long enough
	// that the constraints of the XML still get to resist it - and that the
	// spring stays well inside what a 1/60 explicit step integrates stably,
	// including the stiffening a lever arm longer than the bone adds.
	constexpr float grabResponseTime = 0.08f;

	// The spring only ever pulls as if the cursor were this far away (a quarter
	// meter), so throwing the cursor across the screen cannot feed the
	// simulation unbounded energy - it just pulls at full strength for longer.
	constexpr float grabMaxOffset = 0.25f * scaleSkyrim;

	// NIF axes: +X is the mesh's own right, +Y forward, +Z up. Left and right
	// are swapped against that because the viewport looks at the mesh from the
	// front, where its right side is on the viewer's left - the labels name
	// what the user sees, not the mesh's anatomy.
	btVector3 WindDirectionVector(WindDirection direction) {
		switch (direction) {
			case WindDirection::Up: return btVector3(0, 0, 1);
			case WindDirection::Down: return btVector3(0, 0, -1);
			case WindDirection::Forward: return btVector3(0, 1, 0);
			case WindDirection::Backward: return btVector3(0, -1, 0);
			case WindDirection::Left: return btVector3(1, 0, 0);
			case WindDirection::Right: return btVector3(-1, 0, 0);
		}

		return btVector3(-1, 0, 0);
	}

	// Thin subclass so the controller can drive the protected per-frame hooks
	// in the same order hdtSMP64's SkyrimPhysicsWorld did, and set the same
	// default gravity (hdtSkyrimPhysicsWorld.cpp: (0, 0, -9.8 * scaleSkyrim)).
	class PreviewWorld : public hdt::SkinnedMeshWorld {
	public:
		PreviewWorld() {
			setGravity(btVector3(0, 0, -9.8f * scaleSkyrim));

			// The solver as FSMP's SkyrimPhysicsWorld constructor sets it up; numIterations and erp come from
			// configs.json (Controller::SetEngineSettings)
			gDisableDeactivation = true;
			btContactSolverInfo& info = getSolverInfo();
			info.m_numIterations = 16;
			info.m_erp = 0.2f;
			info.m_friction = 0;
			info.m_splitImpulse = true;
			info.m_splitImpulsePenetrationThreshold = -0.01f;
			info.m_erp2 = 0.15f;
			info.m_globalCfm = 0.001f;
			info.m_restitutionVelocityThreshold = 0.2f;
			info.m_solverMode = SOLVER_SIMD;
			info.m_leastSquaresResidualThreshold = 0.0001f;
		}

		using hdt::SkinnedMeshWorld::readTransform;
		using hdt::SkinnedMeshWorld::writeTransform;
		// FSMP's configs.json sets the solver's iterations and error reduction
		using hdt::SkinnedMeshWorld::getSolverInfo;

		// Ports of SkyrimPhysicsWorld::applyTranslationOffset /
		// restoreTranslationOffset: recenter all rigid bodies around their
		// average position during the step to keep float precision stable.
		btVector3 applyTranslationOffset() {
			btVector3 center;
			center.setZero();
			int count = 0;
			for (int i = 0; i < m_collisionObjects.size(); ++i) {
				auto rig = btRigidBody::upcast(m_collisionObjects[i]);
				if (rig) {
					center += rig->getWorldTransform().getOrigin();
					++count;
				}
			}

			if (count > 0) {
				center /= static_cast<btScalar>(count);
				for (int i = 0; i < m_collisionObjects.size(); ++i) {
					auto rig = btRigidBody::upcast(m_collisionObjects[i]);
					if (rig)
						rig->getWorldTransform().getOrigin() -= center;
				}
			}
			return center;
		}

		void restoreTranslationOffset(const btVector3& offset) {
			for (int i = 0; i < m_collisionObjects.size(); ++i) {
				auto rig = btRigidBody::upcast(m_collisionObjects[i]);
				if (rig)
					rig->getWorldTransform().getOrigin() += offset;
			}
		}
	};

	// One system per distinct XML path, applied to the union of the shapes it
	// was found on.
	struct XmlEntry {
		std::string path; // first-seen spelling
		std::vector<nifly::NiShape*> shapes;
	};

	// Collects the physics XML paths attached to a block via NiStringExtraData
	// named "HDT Skinned Mesh Physics Object".
	std::vector<std::string> GetPhysicsXmlPaths(nifly::NifFile* nif, nifly::NiObjectNET* obj) {
		std::vector<std::string> result;

		for (auto& extraDataRef : obj->extraDataRefs) {
			auto stringExtraData = nif->GetHeader().GetBlock<nifly::NiStringExtraData>(extraDataRef);
			if (!stringExtraData)
				continue;

			if (hdt::IDStr(stringExtraData->name.get()) != physicsExtraDataName)
				continue;

			const std::string& xmlPath = stringExtraData->stringData.get();
			if (!xmlPath.empty())
				result.push_back(xmlPath);
		}

		return result;
	}

	// Extra data on a shape applies to that shape; extra data on a NiNode
	// applies to all shapes under that node. "shapePhysicsFiles" adds the links
	// captured when each NIF was loaded: Outfit Studio merges the shapes of
	// every file after the first into one work NIF, dropping the root nodes the
	// links live on, so those shapes are only covered by that map.
	std::vector<XmlEntry> CollectPhysicsXmlEntries(nifly::NifFile* nif, const ShapePhysicsFileMap& shapePhysicsFiles) {
		std::vector<XmlEntry> entries;
		if (!nif)
			return entries;

		auto addEntry = [&entries](const std::string& path, nifly::NiShape* shape) {
			const hdt::IDStr pathId(path);
			for (auto& e : entries) {
				if (hdt::IDStr(e.path) == pathId) {
					if (std::find(e.shapes.begin(), e.shapes.end(), shape) == e.shapes.end())
						e.shapes.push_back(shape);
					return;
				}
			}
			entries.push_back({path, {shape}});
		};

		const auto shapes = nif->GetShapes();

		for (auto* shape : shapes) {
			for (const auto& xmlPath : GetPhysicsXmlPaths(nif, shape))
				addEntry(xmlPath, shape);
		}

		for (auto* node : nif->GetNodes()) {
			const auto xmlPaths = GetPhysicsXmlPaths(nif, node);
			if (xmlPaths.empty())
				continue;

			for (auto* shape : shapes) {
				bool underNode = false;
				for (nifly::NiNode* p = nif->GetParentNode(shape); p; p = nif->GetParentNode(p)) {
					if (p == node) {
						underNode = true;
						break;
					}
				}

				if (underNode) {
					for (const auto& xmlPath : xmlPaths)
						addEntry(xmlPath, shape);
				}
			}
		}

		for (auto& shapePhysicsFile : shapePhysicsFiles) {
			auto* shape = nif->FindBlockByName<nifly::NiShape>(shapePhysicsFile.first);
			if (!shape)
				continue;

			for (const auto& xmlPath : shapePhysicsFile.second)
				addEntry(xmlPath, shape);
		}

		return entries;
	}
}

bool HasPhysicsLinks(nifly::NifFile* nif, const ShapePhysicsFileMap& shapePhysicsFiles) {
	if (!nif)
		return false;

	for (auto& shapePhysicsFile : shapePhysicsFiles) {
		if (!shapePhysicsFile.second.empty() && nif->FindBlockByName<nifly::NiShape>(shapePhysicsFile.first))
			return true;
	}

	// Answering "is there anything at all" does not need the shape sets
	// CollectPhysicsXmlEntries builds, which is what makes this cheap enough to
	// call whenever the loaded meshes change. A link on a node with no shapes
	// under it counts here but builds nothing - it does not exist in practice,
	// since the game only reads the link from the model root.
	const auto shapes = nif->GetShapes();
	if (shapes.empty())
		return false;

	for (auto* shape : shapes) {
		if (!GetPhysicsXmlPaths(nif, shape).empty())
			return true;
	}

	for (auto* node : nif->GetNodes()) {
		if (!GetPhysicsXmlPaths(nif, node).empty())
			return true;
	}

	return false;
}

std::vector<std::string> GetPhysicsLinks(nifly::NifFile* nif) {
	std::vector<std::string> links;
	if (!nif)
		return links;

	auto add = [&links](const std::vector<std::string>& paths) {
		for (auto& path : paths)
			if (std::find(links.begin(), links.end(), path) == links.end())
				links.push_back(path);
	};
	for (auto* shape : nif->GetShapes())
		add(GetPhysicsXmlPaths(nif, shape));
	for (auto* node : nif->GetNodes())
		add(GetPhysicsXmlPaths(nif, node));
	return links;
}

struct Controller::Impl {
	// One bone held by the cursor for as long as a grab lasts.
	struct GrabbedBone {
		PreviewSystem* system = nullptr;
		btRigidBody* body = nullptr;
		// Where the grab took hold, in NIF global space and in the body's own
		// frame. The body carries the local one along as it moves, which is
		// what makes the grab stick to the spot it started on.
		btVector3 anchor = btVector3(0, 0, 0);
		btVector3 localAnchor = btVector3(0, 0, 0);
		float weight = 1.0f;
	};

	PreviewWorld world;
	std::vector<hdt::Ref<PreviewSystem>> systems;
	PoseOverrideMap poseOverrides;
	std::unordered_set<std::string> affectedShapes;
	DebugVis debugVis;
	float rootYawRad = 0.0f;
	// Wall-clock time that has not been simulated yet, kept below one tick
	float leftoverTime = 0.0f;
	float windStrength = 0.0f;
	WindDirection windDirection = WindDirection::Right;
	std::vector<GrabbedBone> grabbed;
	// How far the cursor has dragged the grab, in NIF global space
	btVector3 grabOffset = btVector3(0, 0, 0);

	// The cursor-driven collision sphere, deliberately kept out of "systems" so
	// that IsActive and AffectedShapes keep meaning "there is cloth to simulate"
	hdt::Ref<PreviewSystem> probe;
	float probeRadius = 0.0f;

	EngineSettings settings;
	const PoseOverrideMap* kinematicInputs = nullptr;

	// FSMP's doUpdate: the time since the last step and the running average of the frame times
	float accumulatedInterval = 0.0f;
	float averageInterval = 1.0f / 60.0f;

	// The load, summed over a second
	double lastStepMs = 0.0;
	int lastSubSteps = 0;
	float lastSimulatedTime = 0.0f;
	float lastTick = 1.0f / 60.0f;
	double windowMs = 0.0;
	double windowMaxMs = 0.0;
	int windowSteps = 0;
	double windowSeconds = 0.0;
	double averageStepMs = 0.0;
	double maxStepMs = 0.0;
	double stepsPerSecond = 0.0;

	void applySettingsToSystem(PreviewSystem* system) const {
		system->m_clampRotations = settings.clampRotations;
		system->m_rotationSpeedLimit = settings.rotationSpeedLimit;
		system->m_unclampedResets = settings.unclampedResets;
		system->m_unclampedResetAngle = settings.unclampedResetAngle;
		system->m_kinematicInputs = kinematicInputs;
	}

	void applySettings() {
		btContactSolverInfo& info = world.getSolverInfo();
		info.m_numIterations = std::max(1, settings.numIterations);
		info.m_erp = settings.erp;
		for (auto& system : systems)
			applySettingsToSystem(system.get());
		applyWind();
	}

	// Adds a step's cost to the second being measured
	void addStepTime(double ms, int subSteps, float simulated, float tick, double wallSeconds) {
		lastStepMs = ms;
		lastSubSteps = subSteps;
		lastSimulatedTime = simulated;
		lastTick = tick;
		windowMs += ms;
		windowMaxMs = std::max(windowMaxMs, ms);
		windowSteps++;
		windowSeconds += wallSeconds;
		if (windowSeconds >= 1.0) {
			averageStepMs = windowMs / windowSteps;
			maxStepMs = windowMaxMs;
			stepsPerSecond = windowSteps / windowSeconds;
			windowMs = 0.0;
			windowMaxMs = 0.0;
			windowSteps = 0;
			windowSeconds = 0.0;
		}
	}

	// Pulls every grabbed bone towards where the cursor wants its anchor, as a
	// force rather than a teleport: the solver still has to get the bone there
	// past its constraints, its collisions and gravity, so a stiff setup barely
	// gives and a loose one follows the cursor almost exactly.
	//
	// Call once per tick, before the world recenters itself in
	// applyTranslationOffset - the spring works in absolute positions.
	void applyGrabForces() {
		// Critically damped, with both gains per unit mass so that the pull
		// feels the same whatever masses the XML handed its bones.
		const btScalar omega = 1.0f / grabResponseTime;

		for (auto& grabbedBone : grabbed) {
			const btScalar inverseMass = grabbedBone.body->getInvMass();
			if (!(inverseMass > 0.0f))
				continue;

			const btTransform& bodyTransform = grabbedBone.body->getWorldTransform();
			const btVector3 anchorNow = bodyTransform * grabbedBone.localAnchor;
			const btVector3 anchorWanted = grabbedBone.system->m_rootMotion * (grabbedBone.anchor + grabOffset);

			btVector3 offset = anchorWanted - anchorNow;
			const btScalar distance = offset.length();
			if (distance > grabMaxOffset)
				offset *= grabMaxOffset / distance;

			// Both the lever arm the force acts on and the velocity to damp are
			// those of the anchor, not of the body's center: pulling a bone by
			// its edge has to turn it, or a grabbed skirt slides instead of
			// folding.
			const btVector3 leverArm = anchorNow - grabbedBone.body->getCenterOfMassPosition();
			const btVector3 anchorVelocity = grabbedBone.body->getVelocityInLocalPoint(leverArm);

			// Bones never sleep (addSkinnedMeshSystem disables deactivation for
			// all of them), so the force always lands.
			const btScalar strength = grabbedBone.weight / inverseMass;
			grabbedBone.body->applyForce(strength * (omega * omega * offset - 2.0f * omega * anchorVelocity), leverArm);
		}
	}

	// The root motion turns the mesh inside the physics world, so a wind
	// vector fixed in world space would blow at a different side of the mesh
	// after every camera turn. Turning it along with the mesh keeps it where
	// the user aimed it. Call after anything that changes yaw, strength or
	// direction.
	void applyWind() {
		const btVector3 direction = btMatrix3x3(btQuaternion(btVector3(0, 0, 1), rootYawRad)) * WindDirectionVector(windDirection);

		// FSMP's windStrength scales the weather's wind; the preview's wind stands for the weather at FSMP's default 2
		const float fsmpScale = settings.windEnabled ? std::max(0.0f, settings.windStrength) / 2.0f : 0.0f;
		world.m_enableWind = windStrength > 0.0f && fsmpScale > 0.0f;
		world.getWind() = direction * (windStrength * fsmpScale * maxWindScale * scaleSkyrim);
	}
};

Controller::Controller()
	: impl(std::make_unique<Impl>()) {}

Controller::~Controller() {
	Clear();
}

size_t Controller::BuildFromNif(nifly::NifFile* nif,
									   AnimInfo* anim,
									   const XmlStreamResolver& resolver,
									   const ShapePhysicsFileMap& shapePhysicsFiles,
									   std::vector<std::string>& outWarnings) {
	Clear();
	AddFromNif(nif, anim, resolver, shapePhysicsFiles, outWarnings);
	return impl->systems.size();
}

size_t Controller::AddFromNif(nifly::NifFile* nif,
									 AnimInfo* anim,
									 const XmlStreamResolver& resolver,
									 const ShapePhysicsFileMap& shapePhysicsFiles,
									 std::vector<std::string>& outWarnings) {
	if (!nif || !anim || !resolver)
		return 0;

	const size_t systemsBefore = impl->systems.size();

	for (auto& entry : CollectPhysicsXmlEntries(nif, shapePhysicsFiles)) {
		auto stream = resolver(entry.path);
		if (!stream) {
			outWarnings.push_back("physics XML not found: " + entry.path);
			continue;
		}

		std::ostringstream contents;
		contents << stream->rdbuf();
		const std::string xmlData = contents.str();

		BuildInput input;
		input.xmlData = &xmlData;
		input.xmlName = entry.path;
		input.nif = nif;
		input.anim = anim;
		input.shapes = entry.shapes;

		SystemBuilder builder;
		auto system = builder.Build(input, outWarnings);
		if (!system)
			continue;

		system->m_poseOverrides = &impl->poseOverrides;
		impl->applySettingsToSystem(system.get());
		impl->world.addSkinnedMeshSystem(system.get());
		impl->systems.push_back(system);

		// A shape needs re-skinning against pose overrides when its skin
		// references at least one dynamic (non-kinematic) bone of the system.
		for (auto* shape : entry.shapes) {
			const std::string shapeName = shape->name.get();
			auto skinIt = anim->shapeSkinning.find(shapeName);
			if (skinIt == anim->shapeSkinning.end())
				continue;

			bool affected = false;
			for (const auto& bn : skinIt->second.boneNames) {
				const hdt::IDStr boneName(bn.first);
				for (const auto& bone : system->getBones()) {
					if (bone->m_name == boneName && !bone->m_rig.isStaticOrKinematicObject()) {
						affected = true;
						break;
					}
				}
				if (affected)
					break;
			}

			if (affected)
				impl->affectedShapes.insert(shapeName);
		}
	}

	return impl->systems.size() - systemsBefore;
}

void Controller::Clear() {
	if (!impl)
		return;

	// The grab points straight at the rigid bodies about to go away
	EndGrab();
	ClearProbe();

	for (auto& system : impl->systems)
		impl->world.removeSkinnedMeshSystem(system.get());

	impl->systems.clear();
	impl->poseOverrides.clear();
	impl->affectedShapes.clear();
	impl->rootYawRad = 0.0f;
	impl->leftoverTime = 0.0f;
}

bool Controller::IsActive() const {
	return impl && !impl->systems.empty();
}

void Controller::SetShapeVertices(const std::string& shapeName, const std::vector<nifly::Vector3>& verts) {
	if (!IsActive())
		return;

	for (auto& system : impl->systems)
		for (auto& body : system->meshes())
			static_cast<PreviewBody*>(body.get())->setShapeVertices(shapeName, verts);
}

void Controller::ResetDynamics() {
	if (!IsActive())
		return;

	// Everything is about to be teleported back onto the pose, which would
	// leave the grab holding on to a spot that no longer exists
	EndGrab();

	// Mirrors hdtSMP64 SkyrimPhysicsWorld::resetSystems (and the reset call in
	// SkinnedMeshWorld::addSkinnedMeshSystem).
	for (auto& system : impl->systems)
		system->readTransform(system->prepareForRead(hdt::RESET_PHYSICS));

	impl->leftoverTime = 0.0f;
	impl->accumulatedInterval = 0.0f;

	// What the last step gave the bones is of the pose before: they're given again, now on the pose, which
	// also holds while the simulation is paused. The bones stay listed, which is how the simulated ones are known.
	impl->world.writeTransform();
}

void Controller::Step(float dtSeconds) {
	if (!IsActive())
		return;

	if (impl->settings.fsmpTiming) {
		// Port of FSMP's SkyrimPhysicsWorld::doUpdate and doUpdate2ndStep: the frame times are averaged, a step is
		// at most 1/min-fps long and a frame simulates at most maxSubSteps of them, in one go of all the time since
		// the last frame that stepped
		const float interval = std::max(dtSeconds, 0.0f);
		impl->accumulatedInterval += interval;
		impl->averageInterval += (interval - impl->averageInterval) * 0.125f;

		const float timeTick = 1.0f / static_cast<float>(std::max(impl->settings.minFps, 1));
		const float tick = std::min(impl->averageInterval, timeTick);
		if (!(tick > 0.0f) || !(impl->accumulatedInterval * 2.0f > tick))
			return;

		const float remainingTimeStep = std::min(impl->accumulatedInterval, tick * std::max(impl->settings.maxSubSteps, 1));
		const double wallSeconds = impl->accumulatedInterval;
		impl->accumulatedInterval = 0.0f;

		const btTransform rootMotion(btQuaternion(btVector3(0, 0, 1), impl->rootYawRad));
		for (auto& system : impl->systems)
			system->m_rootMotion = rootMotion;
		if (impl->probe)
			impl->probe->m_rootMotion = rootMotion;
		impl->applyWind();

		const auto start = std::chrono::steady_clock::now();
		impl->world.readTransform(remainingTimeStep);
		impl->applyGrabForces();
		const btVector3 offset = impl->world.applyTranslationOffset();
		impl->world.stepSimulation(remainingTimeStep, 0, tick);
		impl->world.restoreTranslationOffset(offset);
		impl->world.writeTransform();
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

		// The steps stepSimulation took: whole ticks, and one of the rest when it's longer than 1/300 s
		int subSteps = static_cast<int>(remainingTimeStep / tick);
		if (remainingTimeStep - subSteps * tick > 1.0f / 300.0f)
			subSteps++;
		impl->addStepTime(ms, subSteps, remainingTimeStep, tick, wallSeconds);
		return;
	}

	const auto start = std::chrono::steady_clock::now();
	const float leftoverBefore = impl->leftoverTime;

	// Like hdtSMP64's SkyrimPhysicsWorld::doUpdate, the simulation only ever
	// advances in whole ticks of a fixed length, so its behavior does not
	// depend on the frame rate. Time that does not fill a tick is carried over
	// to the next call; time beyond maxTicksPerStep is dropped so a stall
	// (breakpoint, window drag) cannot turn into a burst of catch-up steps.
	constexpr float fixedTimeStep = 1.0f / 60.0f;
	constexpr int maxTicksPerStep = 3;

	if (dtSeconds > 0.0f)
		impl->leftoverTime += dtSeconds;

	int ticks = static_cast<int>(impl->leftoverTime / fixedTimeStep);
	if (ticks <= 0)
		return;

	impl->leftoverTime -= ticks * fixedTimeStep;
	ticks = std::min(ticks, maxTicksPerStep);

	// Root motion from the accumulated camera yaw: rotate the character about
	// the world Z axis under a fixed camera.
	const btTransform rootMotion(btQuaternion(btVector3(0, 0, 1), impl->rootYawRad));
	for (auto& system : impl->systems)
		system->m_rootMotion = rootMotion;

	// The probe is placed in the same space the mesh is modelled in, so it has
	// to turn with the mesh or it would slide off as the camera goes around.
	if (impl->probe)
		impl->probe->m_rootMotion = rootMotion;

	// Keep the wind aimed at the same side of the mesh as it turns
	impl->applyWind();

	// Same call order as hdtSMP64's SkyrimPhysicsWorld::doUpdate /
	// doUpdate2ndStep: readTransform (which runs prepareForRead per system) ->
	// translation offset -> stepSimulation -> restore offset ->
	// writeTransform. SkinnedMeshWorld::stepSimulation does not call
	// readTransform/writeTransform itself.
	for (int i = 0; i < ticks; ++i) {
		impl->world.readTransform(fixedTimeStep);
		// After readTransform, which is what moves the kinematic bones the grab
		// is pulling against, and before the world recenters itself
		impl->applyGrabForces();
		const btVector3 offset = impl->world.applyTranslationOffset();
		impl->world.stepSimulation(fixedTimeStep, 1, fixedTimeStep);
		impl->world.restoreTranslationOffset(offset);
		impl->world.writeTransform();
	}

	const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	impl->addStepTime(ms, ticks, ticks * fixedTimeStep, fixedTimeStep, std::max(dtSeconds, 0.0f) + leftoverBefore - impl->leftoverTime);
}

void Controller::SetEngineSettings(const EngineSettings& settings) {
	impl->settings = settings;
	impl->applySettings();
}

const EngineSettings& Controller::GetEngineSettings() const {
	return impl->settings;
}

EngineStats Controller::GetStats() const {
	EngineStats stats;
	for (auto& system : impl->systems) {
		stats.systems++;
		for (auto& bone : system->getBones()) {
			stats.bones++;
			if (!bone->m_rig.isStaticOrKinematicObject())
				stats.dynamicBones++;
		}
		stats.constraints += system->constraints().size();
		for (auto& group : system->constraintGroups())
			stats.constraints += group->m_constraints.size();
		stats.collisionMeshes += system->meshes().size();
	}

	stats.lastStepMs = impl->lastStepMs;
	stats.lastSubSteps = impl->lastSubSteps;
	stats.lastSimulatedTime = impl->lastSimulatedTime;
	stats.averageStepMs = impl->averageStepMs;
	stats.maxStepMs = impl->maxStepMs;
	stats.stepsPerSecond = impl->stepsPerSecond;
	stats.tick = impl->lastTick;
	stats.pendingTime = impl->settings.fsmpTiming ? impl->accumulatedInterval : impl->leftoverTime;
	return stats;
}

void Controller::SetKinematicInputs(const PoseOverrideMap* inputs) {
	impl->kinematicInputs = inputs;
	for (auto& system : impl->systems)
		system->m_kinematicInputs = inputs;
}

void Controller::InjectCameraYaw(float deltaDegrees) {
	if (!IsActive())
		return;

	// The camera orbits the mesh, so the mesh turns with the camera rather
	// than against it: same sign, or the cloth swings the wrong way.
	constexpr float degToRad = 3.14159265358979323846f / 180.0f;
	impl->rootYawRad += deltaDegrees * degToRad;

	// Only ever used as a rotation, so wrapping is exact and prevents float
	// precision loss from unbounded accumulation.
	constexpr float twoPi = 2.0f * 3.14159265358979323846f;
	impl->rootYawRad = std::fmod(impl->rootYawRad, twoPi);
}

void Controller::SetWindStrength(float strength) {
	impl->windStrength = std::max(0.0f, std::min(strength, 1.0f));
	impl->applyWind();
}

void Controller::SetWindDirection(WindDirection direction) {
	impl->windDirection = direction;
	impl->applyWind();
}

bool Controller::BeginGrab(const std::vector<GrabTarget>& targets) {
	EndGrab();

	if (!IsActive())
		return false;

	for (const auto& target : targets) {
		if (!(target.weight > 0.0f))
			continue;

		const hdt::IDStr boneName(target.boneName);
		for (auto& system : impl->systems) {
			auto* bone = system->findBone(boneName);
			if (!bone)
				continue;

			// A kinematic bone is an input to the simulation, not part of it:
			// it goes where the pose says and there is nothing to pull it off.
			if (bone->m_rig.isStaticOrKinematicObject())
				break;

			Impl::GrabbedBone grabbedBone;
			grabbedBone.system = system.get();
			grabbedBone.body = &bone->m_rig;
			grabbedBone.anchor = ToBt(target.anchor);
			// The bodies stand in root motion space and carry the anchor along
			// from here on, so bind it in the frame they are in right now.
			grabbedBone.localAnchor = bone->m_rig.getWorldTransform().inverse() * (system->m_rootMotion * grabbedBone.anchor);
			grabbedBone.weight = std::max(0.0f, std::min(target.weight, 1.0f));
			impl->grabbed.push_back(grabbedBone);
			break;
		}
	}

	return !impl->grabbed.empty();
}

void Controller::UpdateGrab(const nifly::Vector3& offset) {
	if (!impl)
		return;

	impl->grabOffset = ToBt(offset);
}

void Controller::EndGrab() {
	if (!impl)
		return;

	impl->grabbed.clear();
	impl->grabOffset.setZero();
}

bool Controller::IsGrabbing() const {
	return impl && !impl->grabbed.empty();
}

void Controller::SetProbe(const nifly::Vector3& position, float radius) {
	if (!IsActive() || !(radius > 0.0f))
		return;

	if (!impl->probe) {
		impl->probe = SystemBuilder::BuildProbe(radius);
		if (!impl->probe)
			return;

		impl->probeRadius = radius;
		impl->probe->m_rootMotion = btTransform(btQuaternion(btVector3(0, 0, 1), impl->rootYawRad));
		static_cast<ProbeBone*>(impl->probe->getBones()[0].get())->m_position = position;

		// Only now: addSkinnedMeshSystem ends with a RESET_PHYSICS readTransform,
		// which seats the sphere wherever the bone currently says it is. Adding
		// it before the position is set would spawn it at the origin and sweep it
		// to the cursor over the first tick, flinging everything on the way.
		impl->world.addSkinnedMeshSystem(impl->probe.get());
		return;
	}

	static_cast<ProbeBone*>(impl->probe->getBones()[0].get())->m_position = position;

	if (radius != impl->probeRadius) {
		impl->probeRadius = radius;
		SystemBuilder::SetProbeRadius(impl->probe.get(), radius);
	}
}

void Controller::ClearProbe() {
	if (!impl || !impl->probe)
		return;

	impl->world.removeSkinnedMeshSystem(impl->probe.get());
	impl->probe.reset();
	impl->probeRadius = 0.0f;
}

bool Controller::IsProbeActive() const {
	return impl && impl->probe;
}

std::vector<SmpBoneInfo> Controller::GetBones() const {
	std::vector<SmpBoneInfo> bones;
	for (auto& system : impl->systems) {
		for (auto& record : system->m_boneRecords) {
			// The first system of an XML speaks for the others, which were built from the same values
			auto known = std::find_if(bones.begin(), bones.end(), [&](const SmpBoneInfo& b) { return b.xml == system->m_xmlName && b.name == record.name; });
			if (known != bones.end())
				continue;

			SmpBoneInfo info;
			info.xml = system->m_xmlName;
			info.name = record.name;
			info.dynamic = record.values.mass > 0.0f;
			info.values = record.values;
			bones.push_back(info);
		}
	}
	return bones;
}

std::vector<SmpJointInfo> Controller::GetJoints() const {
	std::vector<SmpJointInfo> joints;
	for (auto& system : impl->systems) {
		for (auto& record : system->m_jointRecords) {
			auto known = std::find_if(joints.begin(), joints.end(), [&](const SmpJointInfo& j) {
				return j.xml == system->m_xmlName && j.bodyA == record.bodyA && j.bodyB == record.bodyB;
			});
			if (known != joints.end())
				continue;

			SmpJointInfo info;
			info.xml = system->m_xmlName;
			info.bodyA = record.bodyA;
			info.bodyB = record.bodyB;
			info.values = record.values;
			joints.push_back(info);
		}
	}
	return joints;
}

bool Controller::SetBoneValue(const std::string& xml, const std::string& bone, const std::string& key, float value) {
	bool live = true;
	for (auto& system : impl->systems) {
		if (system->m_xmlName != xml)
			continue;

		for (auto& record : system->m_boneRecords) {
			if (record.name != bone)
				continue;

			float* target = record.values.Find(key);
			if (!target)
				return false;

			const float oldMass = record.values.mass;
			*target = value;
			auto& v = record.values;
			btRigidBody& rig = record.bone->m_rig;

			if (key == "mass" || key.rfind("inertia", 0) == 0) {
				// A body with no mass is moved by the animation; that changes how the world is built
				if ((oldMass > 0.0f) != (v.mass > 0.0f)) {
					live = false;
				}
				else if (v.mass > 0.0f) {
					rig.setMassProps(v.mass, btVector3(v.inertia.x, v.inertia.y, v.inertia.z));
					rig.updateInertiaTensor();
				}
			}
			else if (key == "linearDamping" || key == "angularDamping") {
				rig.setDamping(v.linearDamping, v.angularDamping);
			}
			else if (key == "friction") {
				rig.setFriction(v.friction);
			}
			else if (key == "rollingFriction") {
				rig.setRollingFriction(v.rollingFriction);
			}
			else if (key == "restitution") {
				rig.setRestitution(v.restitution);
			}
			else if (key == "gravity-factor") {
				record.bone->m_gravityFactor = btClamped(v.gravityFactor, 0.0f, 1.0f);
			}
			else if (key == "wind-factor") {
				record.bone->m_windFactor = std::max(v.windFactor, 0.0f);
			}
			else {
				// The margin goes into the collision shapes when they're made
				live = false;
			}

			rig.activate(true);
		}
	}
	return live;
}

bool Controller::GetJointState(const std::string& xml, const std::string& bodyA, const std::string& bodyB, SmpJointState& out) const {
	for (auto& system : impl->systems) {
		if (system->m_xmlName != xml)
			continue;

		for (auto& record : system->m_jointRecords) {
			if (record.bodyA != bodyA || record.bodyB != bodyB || !record.constraint)
				continue;

			auto* c = record.constraint;
			c->calculateTransforms();
			const btMatrix3x3& basis = c->getCalculatedTransformA().getBasis();
			// nifly's Matrix3 multiplies as rotation * v, like btMatrix3x3, so the rows carry over
			out.axes = nifly::Matrix3(basis[0].x(), basis[0].y(), basis[0].z(), basis[1].x(), basis[1].y(), basis[1].z(), basis[2].x(), basis[2].y(), basis[2].z());
			out.linearDiff = nifly::Vector3(c->getRelativePivotPosition(0), c->getRelativePivotPosition(1), c->getRelativePivotPosition(2));
			out.angularDiff = nifly::Vector3(c->getAngle(0), c->getAngle(1), c->getAngle(2));
			return true;
		}
	}
	return false;
}

bool Controller::SetJointValue(const std::string& xml, const std::string& bodyA, const std::string& bodyB, const std::string& key, float value) {
	for (auto& system : impl->systems) {
		if (system->m_xmlName != xml)
			continue;

		for (auto& record : system->m_jointRecords) {
			if (record.bodyA != bodyA || record.bodyB != bodyB || !record.constraint)
				continue;

			float* target = record.values.Find(key);
			if (!target)
				return false;
			*target = value;

			auto toBt = [](const nifly::Vector3& v) { return btVector3(v.x, v.y, v.z); };
			auto& v = record.values;
			auto* c = record.constraint;
			c->setLinearLowerLimit(toBt(v.linearLowerLimit));
			c->setLinearUpperLimit(toBt(v.linearUpperLimit));
			c->setAngularLowerLimit(toBt(v.angularLowerLimit));
			c->setAngularUpperLimit(toBt(v.angularUpperLimit));
			for (int i = 0; i < 3; ++i) {
				c->setStiffness(i, toBt(v.linearStiffness)[i], record.linearStiffnessLimited);
				c->setStiffness(i + 3, toBt(v.angularStiffness)[i], record.angularStiffnessLimited);
				c->setDamping(i, toBt(v.linearDamping)[i], record.springDampingLimited);
				c->setDamping(i + 3, toBt(v.angularDamping)[i], record.springDampingLimited);
				c->setEquilibriumPoint(i, toBt(v.linearEquilibrium)[i]);
				c->setEquilibriumPoint(i + 3, toBt(v.angularEquilibrium)[i]);
				c->setServoTarget(i, toBt(v.linearEquilibrium)[i]);
				c->setServoTarget(i + 3, toBt(v.angularEquilibrium)[i]);
			}
			c->getTranslationalLimitMotor()->m_bounce = toBt(v.linearBounce);
			for (int i = 0; i < 3; ++i)
				c->getRotationalLimitMotor(i)->m_bounce = toBt(v.angularBounce)[i];

			// Asleep bodies wouldn't notice
			c->getRigidBodyA().activate(true);
			c->getRigidBodyB().activate(true);
		}
	}
	return true;
}

const PoseOverrideMap& Controller::PoseOverrides() const {
	return impl->poseOverrides;
}

const std::unordered_set<std::string>& Controller::AffectedShapes() const {
	return impl->affectedShapes;
}

void Controller::UpdateDebugVis(GLSurface& gls, bool enabled) {
	if (enabled && IsActive())
		impl->debugVis.Update(gls, impl->systems);
	else
		impl->debugVis.Clear(gls);
}
}

#else  // USE_BULLET

// Inert stubs keep call sites valid in builds without Bullet.
namespace Physics {
// Nothing can be simulated, so the applications keep their physics controls
// hidden.
bool HasPhysicsLinks(nifly::NifFile*, const ShapePhysicsFileMap&) {
	return false;
}

std::vector<std::string> GetPhysicsLinks(nifly::NifFile*) {
	return {};
}

struct Controller::Impl {};

Controller::Controller() = default;
Controller::~Controller() = default;

size_t Controller::BuildFromNif(nifly::NifFile*, AnimInfo*, const XmlStreamResolver&, const ShapePhysicsFileMap&, std::vector<std::string>&) {
	return 0;
}

size_t Controller::AddFromNif(nifly::NifFile*, AnimInfo*, const XmlStreamResolver&, const ShapePhysicsFileMap&, std::vector<std::string>&) {
	return 0;
}

void Controller::Clear() {}

bool Controller::IsActive() const {
	return false;
}

void Controller::SetShapeVertices(const std::string&, const std::vector<nifly::Vector3>&) {}

void Controller::ResetDynamics() {}
void Controller::Step(float) {}
void Controller::InjectCameraYaw(float) {}
void Controller::SetWindStrength(float) {}
void Controller::SetWindDirection(WindDirection) {}

bool Controller::BeginGrab(const std::vector<GrabTarget>&) {
	return false;
}

void Controller::UpdateGrab(const nifly::Vector3&) {}
void Controller::EndGrab() {}

bool Controller::IsGrabbing() const {
	return false;
}

void Controller::SetProbe(const nifly::Vector3&, float) {}
void Controller::ClearProbe() {}

bool Controller::IsProbeActive() const {
	return false;
}

std::vector<SmpBoneInfo> Controller::GetBones() const {
	return {};
}

std::vector<SmpJointInfo> Controller::GetJoints() const {
	return {};
}

bool Controller::GetJointState(const std::string&, const std::string&, const std::string&, SmpJointState&) const {
	return false;
}

bool Controller::SetBoneValue(const std::string&, const std::string&, const std::string&, float) {
	return true;
}

bool Controller::SetJointValue(const std::string&, const std::string&, const std::string&, const std::string&, float) {
	return true;
}

const PoseOverrideMap& Controller::PoseOverrides() const {
	static const PoseOverrideMap empty;
	return empty;
}

const std::unordered_set<std::string>& Controller::AffectedShapes() const {
	static const std::unordered_set<std::string> empty;
	return empty;
}

void Controller::SetEngineSettings(const EngineSettings&) {}

const EngineSettings& Controller::GetEngineSettings() const {
	static const EngineSettings settings;
	return settings;
}

EngineStats Controller::GetStats() const {
	return {};
}

void Controller::SetKinematicInputs(const PoseOverrideMap*) {}

void Controller::UpdateDebugVis(GLSurface&, bool) {}
}

#endif	// USE_BULLET
