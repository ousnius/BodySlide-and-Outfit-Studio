/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "Controller.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <type_traits>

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
}

namespace Physics {
bool ReadWorldSettings(const std::string& text, WorldSettings& out) {
	const auto root = nlohmann::json::parse(text, nullptr, false, true);
	if (!root.is_object())
		return false;

	auto read = [&root](const char* section, const char* key, auto& value) {
		auto s = root.find(section);
		if (s == root.end() || !s->is_object())
			return;
		auto v = s->find(key);
		if (v == s->end())
			return;
		using T = std::decay_t<decltype(value)>;
		if constexpr (std::is_same_v<T, bool>) {
			if (v->is_boolean())
				value = v->template get<bool>();
		}
		else if (v->is_number())
			value = v->template get<T>();
	};

	read("smp", "clampRotations", out.clampRotations);
	read("smp", "rotationSpeedLimit", out.rotationSpeedLimit);
	read("smp", "unclampedResets", out.unclampedResets);
	read("smp", "unclampedResetAngle", out.unclampedResetAngle);
	read("solver", "numIterations", out.numIterations);
	read("solver", "erp", out.erp);
	read("solver", "min-fps", out.minFps);
	// The ranges FSMP allows
	out.rotationSpeedLimit = std::clamp(out.rotationSpeedLimit, 0.0f, 100.0f);
	out.unclampedResetAngle = std::clamp(out.unclampedResetAngle, 0.0f, 360.0f);
	out.numIterations = std::clamp(out.numIterations, 4, 128);
	out.erp = std::clamp(out.erp, 0.01f, 1.0f);
	out.minFps = std::clamp(out.minFps, 60, 300);
	return true;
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

			// The solver setup of SkyrimPhysicsWorld's constructor. Without it contacts are harder than in the
			// game and resting hair shakes.
			auto& solver = getSolverInfo();
			solver.m_friction = 0;
			solver.m_splitImpulse = true;
			solver.m_splitImpulsePenetrationThreshold = -0.01f;
			solver.m_erp2 = 0.15f;
			solver.m_globalCfm = 0.001f;
			solver.m_restitutionVelocityThreshold = 0.2f;
			solver.m_solverMode = SOLVER_SIMD;
			solver.m_leastSquaresResidualThreshold = 0.0001f;
			ApplySettings(WorldSettings());
		}

		void ApplySettings(const WorldSettings& settings) {
			getSolverInfo().m_numIterations = settings.numIterations;
			getSolverInfo().m_erp = settings.erp;
		}

		using hdt::SkinnedMeshWorld::readTransform;
		using hdt::SkinnedMeshWorld::writeTransform;

		// The contacts of the last solver run while recordContacts is set. SkinnedMeshWorld drops the manifolds
		// right after solving, so they have to be read here.
		bool recordContacts = false;
		std::vector<BoneContact> contacts;

		void solveConstraints(btContactSolverInfo& solverInfo) override {
			if (recordContacts) {
				contacts.clear();
				for (int i = 0; i < m_dispatcher1->getNumManifolds(); ++i) {
					const btPersistentManifold* manifold = m_dispatcher1->getManifoldByIndexInternal(i);
					const auto* bone0 = FindBone(manifold->getBody0());
					const auto* bone1 = FindBone(manifold->getBody1());
					if (!bone0 || !bone1 || manifold->getNumContacts() == 0)
						continue;
					float depth = 0.0f;
					for (int c = 0; c < manifold->getNumContacts(); ++c)
						depth = std::max(depth, -float(manifold->getContactPoint(c).getDistance()));
					if (!bone0->m_rig.isStaticOrKinematicObject())
						contacts.push_back({bone0->m_name.str(), bone1->m_name.str(), depth});
					if (!bone1->m_rig.isStaticOrKinematicObject())
						contacts.push_back({bone1->m_name.str(), bone0->m_name.str(), depth});
				}
			}
			hdt::SkinnedMeshWorld::solveConstraints(solverInfo);
		}

		const hdt::SkinnedMeshBone* FindBone(const btCollisionObject* body) const {
			for (auto& system : m_systems)
				for (auto& bone : system->getBones())
					if (&bone->m_rig == body)
						return bone.get();
			return nullptr;
		}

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

	void ApplyRotationSettings(PreviewSystem& system, const WorldSettings& settings) {
		system.m_clampRotations = settings.clampRotations;
		system.m_rotationSpeedLimit = settings.rotationSpeedLimit;
		system.m_unclampedResets = settings.unclampedResets;
		system.m_unclampedResetAngle = settings.unclampedResetAngle;
	}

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
	std::vector<XmlEntry> CollectPhysicsXmlEntries(nifly::NifFile* nif, const ShapePhysicsFileMap& shapePhysicsFiles, bool onlyGivenFiles) {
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
			if (onlyGivenFiles)
				break;

			for (const auto& xmlPath : GetPhysicsXmlPaths(nif, shape))
				addEntry(xmlPath, shape);
		}

		for (auto* node : nif->GetNodes()) {
			if (onlyGivenFiles)
				break;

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
	btVector3 rootPosition = btVector3(0, 0, 0);
	WorldSettings settings;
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

		world.m_enableWind = windStrength > 0.0f;
		world.getWind() = direction * (windStrength * maxWindScale * scaleSkyrim);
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
									   std::vector<std::string>& outWarnings,
									   bool onlyGivenFiles) {
	Clear();

	if (!nif || !anim || !resolver)
		return 0;

	for (auto& entry : CollectPhysicsXmlEntries(nif, shapePhysicsFiles, onlyGivenFiles)) {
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
		ApplyRotationSettings(*system, impl->settings);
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

	return impl->systems.size();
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
	impl->rootPosition.setZero();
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
}

void Controller::Step(float dtSeconds) {
	if (!IsActive())
		return;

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

	for (int i = 0; i < ticks; ++i)
		Tick(fixedTimeStep);
}

void Controller::Tick(float tickSeconds) {
	if (!IsActive() || !(tickSeconds > 0.0f))
		return;

	// Root motion from the accumulated camera yaw: rotate the character about
	// the world Z axis under a fixed camera.
	const btTransform rootMotion(btQuaternion(btVector3(0, 0, 1), impl->rootYawRad), impl->rootPosition);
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
	impl->world.readTransform(tickSeconds);
	// After readTransform, which is what moves the kinematic bones the grab
	// is pulling against, and before the world recenters itself
	impl->applyGrabForces();
	const btVector3 offset = impl->world.applyTranslationOffset();
	// Below the minimum frame rate the game splits the frame into steps of that length
	impl->world.stepSimulation(tickSeconds, 1, std::min(tickSeconds, 1.0f / static_cast<float>(impl->settings.minFps)));
	impl->world.restoreTranslationOffset(offset);
	impl->world.writeTransform();
}

void Controller::SetWorldSettings(const WorldSettings& settings) {
	impl->settings = settings;
	impl->world.ApplySettings(settings);
	for (auto& system : impl->systems)
		ApplyRotationSettings(*system, settings);
}

void Controller::SetRootMotion(const nifly::Vector3& position, float yawDegrees) {
	impl->rootPosition = ToBt(position);
	impl->rootYawRad = yawDegrees * 3.14159265358979323846f / 180.0f;
}

void Controller::RecordContacts(bool record) {
	impl->world.recordContacts = record;
	impl->world.contacts.clear();
}

const std::vector<BoneContact>& Controller::Contacts() const {
	return impl->world.contacts;
}

std::vector<JointAngles> Controller::Joints() const {
	std::vector<JointAngles> joints;
	auto add = [&joints](const hdt::Ref<hdt::BoneScaleConstraint>& scaleConstraint) {
		auto* constraint = dynamic_cast<hdt::Generic6DofConstraint*>(scaleConstraint.get());
		if (!constraint)
			return;

		const auto* a = scaleConstraint->m_boneA;
		const auto* b = scaleConstraint->m_boneB;
		// The bone of the pair that hangs lower in the skeleton is the one the joint moves
		const bool aIsLower = !a->m_rig.isStaticOrKinematicObject()
							  && (b->m_rig.isStaticOrKinematicObject()
								  || static_cast<const PreviewBone*>(a)->m_depth >= static_cast<const PreviewBone*>(b)->m_depth);
		JointAngles joint;
		joint.bone = (aIsLower ? a : b)->m_name.str();
		joint.parent = (aIsLower ? b : a)->m_name.str();
		for (int i = 0; i < 3; i++) {
			const btRotationalLimitMotor2* motor = constraint->getRotationalLimitMotor(i);
			joint.angle[i] = constraint->getAngle(i);
			joint.lower[i] = motor->m_loLimit;
			joint.upper[i] = motor->m_hiLimit;
		}
		joints.push_back(joint);
	};

	for (auto& system : impl->systems) {
		for (auto& constraint : system->constraints())
			add(constraint);
		for (auto& group : system->constraintGroups())
			for (auto& constraint : group->m_constraints)
				add(constraint);
	}
	return joints;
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

struct Controller::Impl {};

Controller::Controller() = default;
Controller::~Controller() = default;

size_t Controller::BuildFromNif(nifly::NifFile*, AnimInfo*, const XmlStreamResolver&, const ShapePhysicsFileMap&, std::vector<std::string>&, bool) {
	return 0;
}

void Controller::Clear() {}

bool Controller::IsActive() const {
	return false;
}

void Controller::SetShapeVertices(const std::string&, const std::vector<nifly::Vector3>&) {}

void Controller::ResetDynamics() {}
void Controller::Step(float) {}
void Controller::Tick(float) {}
void Controller::SetWorldSettings(const WorldSettings&) {}
void Controller::SetRootMotion(const nifly::Vector3&, float) {}
void Controller::RecordContacts(bool) {}

const std::vector<BoneContact>& Controller::Contacts() const {
	static const std::vector<BoneContact> empty;
	return empty;
}

std::vector<JointAngles> Controller::Joints() const {
	return {};
}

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

const PoseOverrideMap& Controller::PoseOverrides() const {
	static const PoseOverrideMap empty;
	return empty;
}

const std::unordered_set<std::string>& Controller::AffectedShapes() const {
	static const std::unordered_set<std::string> empty;
	return empty;
}

void Controller::UpdateDebugVis(GLSurface&, bool) {}
}

#endif	// USE_BULLET
