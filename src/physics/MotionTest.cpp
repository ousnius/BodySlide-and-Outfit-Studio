/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "MotionTest.h"

#include "components/Anim.h"
#include "components/ClippingFixer.h"

#include <NifFile.hpp>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <unordered_set>

using namespace nifly;
using nlohmann::json;

namespace Physics {
namespace {

constexpr float Pi = 3.14159265358979323846f;
constexpr float BlendSeconds = 0.25f;
constexpr float Gravity = 9.8f / 0.01425f;

struct MotionInfo {
	const char* name;
	float duration;
	float speed;		   // of the character, in units per second
	const char* animation; // in the game's data folder
};

// Speeds of the game's default movement types
const MotionInfo Motions[] = {
	{"rest", 3.0f, 0.0f, ""},
	{"turn", 3.6f, 0.0f, ""},
	{"shake", 3.6f, 0.0f, ""},
	{"head", 5.0f, 0.0f, ""},
	{"jump", 2.4f, 0.0f, ""},
	{"wind", 3.0f, 0.0f, ""},
	{"idle", 4.0f, 0.0f, "meshes/actors/character/animations/female/mt_idle.hkx"},
	{"walk", 4.0f, 80.0f, "meshes/actors/character/animations/female/mt_walkforward.hkx"},
	{"run", 4.0f, 370.0f, "meshes/actors/character/animations/female/mt_runforward.hkx"},
	{"sprint", 4.0f, 500.0f, "meshes/actors/character/animations/mt_sprintforward.hkx"},
	{"sneak", 4.0f, 60.0f, "meshes/actors/character/animations/sneakwalk_forward.hkx"},
};

const MotionInfo* FindMotion(const std::string& name) {
	for (auto& m : Motions)
		if (name == m.name)
			return &m;
	return nullptr;
}

float Smooth(float t) {
	t = std::clamp(t, 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// Runs through (time, value) points, easing in and out of each
float Curve(const std::vector<std::pair<float, float>>& points, float t) {
	if (t <= points.front().first)
		return points.front().second;
	for (size_t i = 1; i < points.size(); i++)
		if (t < points[i].first)
			return points[i - 1].second
				   + (points[i].second - points[i - 1].second) * Smooth((t - points[i - 1].first) / (points[i].first - points[i - 1].first));
	return points.back().second;
}

// Turns a bone and everything below it around itself, by a rotation given in the skeleton's space
void TurnBone(AnimSkeleton& skeleton, const char* name, const Matrix3& turn) {
	AnimBone* bone = skeleton.GetBonePtr(name);
	if (!bone)
		return;
	const Matrix3& global = bone->xformPoseToGlobal.rotation;
	const Matrix3 local = global.Transpose() * turn * global;
	bone->poseRotVec = RotMatToVec(RotVecToMat(bone->poseRotVec) * local);
	bone->UpdatePoseTransform();
}

float Percentile(std::vector<float>& values, float q) {
	if (values.empty())
		return 0.0f;
	const size_t n = std::min(values.size() - 1, size_t(q * float(values.size())));
	std::nth_element(values.begin(), values.begin() + n, values.end());
	return values[n];
}

} // namespace

const std::vector<std::string>& MotionScript::MotionNames() {
	static const std::vector<std::string> names = [] {
		std::vector<std::string> n;
		for (auto& m : Motions)
			n.push_back(m.name);
		return n;
	}();
	return names;
}

bool MotionScript::IsMotion(const std::string& name) {
	return FindMotion(name) != nullptr;
}

std::string MotionScript::DefaultAnimation(const std::string& motion) {
	const MotionInfo* info = FindMotion(motion);
	return info ? info->animation : "";
}

bool MotionScript::Build(const std::vector<std::string>& motions, const std::map<std::string, std::string>& animations, const std::string& skeletonHkx, std::string& outError) {
	segments.clear();
	animationData.clear();
	basePose = PoseData();

	auto load = [&](const std::string& name) {
		if (animationData.count(name))
			return true;
		auto file = animations.find(name);
		if (file == animations.end()) {
			outError = "No animation for '" + name + "'.";
			return false;
		}
		std::string error;
		AnimationData data;
		if (!PoseDataCollection::LoadHkxAnimation(skeletonHkx, file->second, data, &error) || data.framePoses.empty()) {
			outError = "Can't read '" + file->second + "'. " + error;
			return false;
		}
		animationData[name] = std::move(data);
		return true;
	};

	if (animations.count("idle")) {
		if (!load("idle"))
			return false;
		basePose = animationData["idle"].framePoses.front();
	}

	float start = 0.0f;
	for (auto& name : motions) {
		const MotionInfo* info = FindMotion(name);
		if (!info) {
			outError = "There is no motion '" + name + "'.";
			return false;
		}
		if (*info->animation && !load(name))
			return false;
		segments.push_back({name, start, info->duration});
		start += info->duration;
	}
	if (segments.empty()) {
		outError = "No motions given.";
		return false;
	}
	return true;
}

MotionScript::State MotionScript::StateAt(const Segment& segment, float t) const {
	State s;
	const std::string& name = segment.name;
	if (name == "turn")
		s.yaw = Curve({{0.2f, 0.0f}, {0.65f, 120.0f}, {1.8f, 120.0f}, {2.25f, 0.0f}}, t);
	else if (name == "shake")
		s.yaw = 70.0f * std::sin(2.0f * Pi * t / 1.2f);
	else if (name == "head") {
		s.headYaw = Curve({{0.2f, 0.0f}, {0.6f, 55.0f}, {1.2f, 55.0f}, {1.8f, -55.0f}, {2.4f, -55.0f}, {2.8f, 0.0f}}, t);
		s.headPitch = Curve({{2.8f, 0.0f}, {3.1f, -30.0f}, {3.6f, -30.0f}, {4.0f, 35.0f}, {4.4f, 35.0f}, {4.8f, 0.0f}}, t);
	}
	else if (name == "jump") {
		// About as high as the game jumps
		const float up = 0.45f;
		const float air = t - 0.3f;
		if (air > 0.0f && air < 2.0f * up)
			s.height = Gravity * 0.5f * air * (2.0f * up - air);
	}
	else if (name == "wind")
		s.wind = 0.3f * Curve({{0.0f, 0.0f}, {0.5f, 1.0f}, {2.0f, 1.0f}, {2.3f, 0.0f}}, t);

	const MotionInfo* info = FindMotion(name);
	if (info && info->speed > 0.0f)
		s.speed = info->speed * Curve({{0.0f, 0.0f}, {0.35f, 1.0f}, {segment.duration - 0.2f, 1.0f}, {segment.duration, 0.0f}}, t);
	return s;
}

void MotionScript::ApplyPose(const Segment& segment, float t, AnimSkeleton& skeleton) {
	auto anim = animationData.find(segment.name);
	const MotionInfo* info = FindMotion(segment.name);
	if (anim != animationData.end() && info && *info->animation) {
		const auto& frames = anim->second.framePoses;
		// The last frame of a loop is the first one again
		const float count = float(std::max<size_t>(1, frames.size() - 1));
		const float frame = std::fmod(t / std::max(1e-3f, anim->second.frameDuration), count);
		const size_t a = size_t(frame);
		PoseData::Interpolate(frames[a], frames[std::min(a + 1, frames.size() - 1)], frame - float(a), currentPose);
	}
	else
		currentPose = basePose;

	if (t < BlendSeconds && segment.start > 0.0f && !previousPose.boneData.empty() && !currentPose.boneData.empty()) {
		PoseData blended;
		PoseData::Interpolate(previousPose, currentPose, Smooth(t / BlendSeconds), blended);
		blended.ApplyToSkeleton(skeleton);
	}
	else
		currentPose.ApplyToSkeleton(skeleton);
}

void MotionScript::Start(AnimSkeleton& skeleton, Controller& controller) {
	elapsed = 0.0f;
	current = 0;
	position = Vector3();
	previousPose = PoseData();
	ApplyPose(segments.front(), 0.0f, skeleton);
	controller.SetRootMotion(position, 0.0f);
	controller.SetWindStrength(0.0f);
	controller.ResetDynamics();
}

int MotionScript::Advance(float seconds, AnimSkeleton& skeleton, Controller& controller) {
	elapsed += seconds;
	while (current < int(segments.size()) && elapsed >= segments[current].start + segments[current].duration - 1e-4f) {
		previousPose = currentPose;
		current++;
	}
	if (current >= int(segments.size()))
		return -1;

	const Segment& segment = segments[current];
	const float t = elapsed - segment.start;
	const State state = StateAt(segment, t);

	ApplyPose(segment, t, skeleton);
	if (state.headYaw != 0.0f || state.headPitch != 0.0f) {
		// The neck takes part of it, like when the game's characters look at something
		const std::pair<const char*, float> parts[] = {{"NPC Neck [Neck]", 0.35f}, {"NPC Head [Head]", 0.65f}};
		for (auto& [bone, share] : parts) {
			const float deg = Pi / 180.0f * share;
			TurnBone(skeleton, bone, RotVecToMat(Vector3(0, 0, state.headYaw * deg)) * RotVecToMat(Vector3(state.headPitch * deg, 0, 0)));
		}
	}

	// She faces along +Y
	const float yaw = state.yaw * Pi / 180.0f;
	position.x -= std::sin(yaw) * state.speed * seconds;
	position.y += std::cos(yaw) * state.speed * seconds;
	position.z = state.height;
	controller.SetRootMotion(position, state.yaw);
	controller.SetWindDirection(WindDirection::Backward);
	controller.SetWindStrength(state.wind);
	return current;
}

namespace {

struct BoneStats {
	Vector3 directionSum; // for the mean of the direction vectors
	int directions = 0;
	double shakeSum = 0.0;
	double limitTicks = 0.0;
	double contactTicks = 0.0;
	double offsetSum = 0.0;
	float maxDepth = 0.0f;
	float maxTurn = 0.0f;
	int flickers = 0;
	int ticks = 0;
	float drift = 0.0f;
};

struct BoneTrack {
	std::string anchor; // the bone its chain hangs on, not simulated
	std::string root;	// the first bone up its chain that isn't simulated
	Vector3 rest;		// in the space of the anchor
	Vector3 rootRest;
	Matrix3 restRotation;
	Vector3 settled;
	bool hasSettled = false;
	Vector3 last, lastStep, lastTurn;
	int known = 0;
	bool inContact = false;
	bool invalid = false;
	std::map<std::string, int> others;
	std::vector<BoneStats> segments;
};

struct MeshStats {
	std::vector<float> stretch995;
	float maxStretch = 0.0f;
	double inBody = 0.0;
	float maxDepth = 0.0f;
	int samples = 0;
};

struct MeshTrack {
	NiShape* shape = nullptr;
	std::vector<Vector3> verts;
	std::vector<Triangle> tris;
	std::vector<std::pair<uint16_t, uint16_t>> edges;
	std::vector<float> edgeLength;
	std::vector<std::string> edgeBones; // the two bones each edge is pulled between: those its ends differ the most in
	std::vector<uint16_t> moving; // vertices that follow the simulation, thinned out for the collider checks
	std::vector<char> insideAtRest;
};

// Where a vertex is in the skeleton's space, from its bones
std::vector<Vector3> SkinGlobal(AnimInfo& anim, NiShape* shape, const std::vector<Vector3>& verts, const PoseOverrideMap* overrides) {
	std::vector<Vector3> out(verts.size());
	std::vector<float> total(verts.size(), 0.0f);
	auto skin = anim.shapeSkinning.find(shape->name.get());
	if (skin == anim.shapeSkinning.end())
		return verts;
	for (auto& bone : skin->second.boneNames) {
		AnimBone* animBone = anim.GetSkeleton().GetBonePtr(bone.first);
		if (!animBone)
			continue;
		const MatTransform* pose = overrides ? &animBone->xformPoseToGlobal : &animBone->xformToGlobal;
		if (overrides) {
			auto it = overrides->find(bone.first);
			if (it != overrides->end())
				pose = &it->second;
		}
		const AnimWeight& weights = skin->second.boneWeights[bone.second];
		const MatTransform transform = pose->ComposeTransforms(weights.xformSkinToBone);
		for (auto& w : weights.weights) {
			if (w.first >= verts.size())
				continue;
			out[w.first] += transform.ApplyTransform(verts[w.first]) * w.second;
			total[w.first] += w.second;
		}
	}
	for (size_t i = 0; i < out.size(); i++)
		out[i] = total[i] > 1e-4f ? out[i] / total[i] : verts[i];
	return out;
}

} // namespace

json RunMotionTest(Controller& controller, MotionScript& script, const MotionTestInput& input) {
	json result;
	if (!controller.IsActive() || !input.nif || !input.anim)
		return result;

	AnimSkeleton& skeleton = input.anim->GetSkeleton();
	// The world doesn't step 1/300 s or less
	const float tick = 1.0f / std::clamp(input.fps, 20.0f, 240.0f);
	const size_t segmentCount = script.Segments().size();

	// The simulated bones and what they hang on
	std::map<std::string, std::string> parentOf;
	for (auto& joint : controller.Joints())
		parentOf.emplace(joint.bone, joint.parent);

	std::map<std::string, BoneTrack> tracks;
	for (auto& p : parentOf) {
		BoneTrack track;
		std::string top = p.second;
		for (int guard = 0; guard < 64 && parentOf.count(top); guard++)
			top = parentOf[top];
		track.root = top;
		AnimBone* root = skeleton.GetBonePtr(top);
		AnimBone* bone = skeleton.GetBonePtr(p.first);
		if (!root || !bone)
			continue;
		// A custom bone at the start of a chain moves with the skeleton bone it is attached to
		AnimBone* anchor = root;
		while (!anchor->isStandardBone && anchor->parent)
			anchor = anchor->parent;
		track.anchor = anchor->boneName;
		const MatTransform toAnchor = anchor->xformToGlobal.InverseTransform();
		track.rest = toAnchor.ApplyTransform(bone->xformToGlobal.translation);
		track.rootRest = toAnchor.ApplyTransform(root->xformToGlobal.translation);
		track.restRotation = toAnchor.rotation * bone->xformToGlobal.rotation;
		track.segments.resize(segmentCount);
		tracks.emplace(p.first, std::move(track));
	}

	// The meshes
	std::vector<MeshTrack> meshes, colliders;
	const bool measureMesh = input.meshInterval > 0.0f;
	auto loadVerts = [&input](MeshTrack& m) {
		input.nif->GetVertsForShape(m.shape, m.verts);
		auto given = input.verts.find(m.shape->name.get());
		if (given != input.verts.end() && given->second.size() == m.verts.size())
			m.verts = given->second;
	};
	if (measureMesh) {
		for (auto* shape : input.shapes) {
			MeshTrack m;
			m.shape = shape;
			loadVerts(m);
			shape->GetTriangles(m.tris);
			std::vector<float> dynamic(m.verts.size(), 0.0f);
			auto skin = input.anim->shapeSkinning.find(shape->name.get());
			if (skin == input.anim->shapeSkinning.end())
				continue;
			for (auto& bone : skin->second.boneNames)
				if (tracks.count(bone.first))
					for (auto& w : skin->second.boneWeights[bone.second].weights)
						if (w.first < dynamic.size())
							dynamic[w.first] += w.second;
			for (auto& t : m.tris)
				for (auto& e : {std::minmax(t.p1, t.p2), std::minmax(t.p2, t.p3), std::minmax(t.p3, t.p1)})
					if (e.second < dynamic.size() && (dynamic[e.first] > 0.02f || dynamic[e.second] > 0.02f))
						m.edges.emplace_back(e.first, e.second);
			std::sort(m.edges.begin(), m.edges.end());
			m.edges.erase(std::unique(m.edges.begin(), m.edges.end()), m.edges.end());
			std::vector<std::pair<uint16_t, uint16_t>> kept;
			for (auto& e : m.edges) {
				const float length = m.verts[e.first].DistanceTo(m.verts[e.second]);
				if (length > 0.3f) {
					kept.push_back(e);
					m.edgeLength.push_back(length);
				}
			}
			m.edges.swap(kept);

			// For telling what stretches: which bones the ends of an edge follow differently
			std::vector<std::pair<std::string, std::vector<float>>> columns;
			for (auto& bone : skin->second.boneNames) {
				columns.emplace_back(bone.first, std::vector<float>(m.verts.size(), 0.0f));
				for (auto& w : skin->second.boneWeights[bone.second].weights)
					if (w.first < m.verts.size())
						columns.back().second[w.first] = w.second;
			}
			for (auto& e : m.edges) {
				float most = 0.0f, least = 0.0f;
				const std::string *high = nullptr, *low = nullptr;
				for (auto& c : columns) {
					const float d = c.second[e.first] - c.second[e.second];
					if (d > most) {
						most = d;
						high = &c.first;
					}
					if (d < least) {
						least = d;
						low = &c.first;
					}
				}
				m.edgeBones.push_back(high && low ? std::min(*high, *low) + " / " + std::max(*high, *low) : std::string());
			}
			std::vector<uint16_t> moving;
			for (size_t v = 0; v < dynamic.size(); v++)
				if (dynamic[v] > 0.3f)
					moving.push_back(uint16_t(v));
			const size_t stride = std::max<size_t>(1, moving.size() / 1500);
			for (size_t i = 0; i < moving.size(); i += stride)
				m.moving.push_back(moving[i]);
			meshes.push_back(std::move(m));
		}
		for (auto* shape : input.colliders) {
			MeshTrack m;
			m.shape = shape;
			loadVerts(m);
			shape->GetTriangles(m.tris);
			colliders.push_back(std::move(m));
		}
	}

	auto distances = [&](MeshTrack& m, const std::vector<Vector3>& posed, const PoseOverrideMap* overrides) {
		// A simulation that explodes gives vertices without a position: those are nowhere near the colliders
		std::vector<Vector3> points;
		for (uint16_t v : m.moving) {
			const Vector3& p = posed[v];
			const bool valid = std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
			points.push_back(valid ? p : Vector3(1e6f, 1e6f, 1e6f));
		}
		std::vector<float> nearest(points.size(), FLT_MAX);
		for (auto& c : colliders) {
			const auto surface = SkinGlobal(*input.anim, c.shape, c.verts, overrides);
			const auto d = ClippingFixer::SignedDistancesToBody(surface, c.tris, points, 5.0f);
			for (size_t i = 0; i < d.size(); i++)
				nearest[i] = std::min(nearest[i], d[i]);
		}
		return nearest;
	};
	for (auto& m : meshes) {
		m.insideAtRest.assign(m.moving.size(), 0);
		const auto d = distances(m, SkinGlobal(*input.anim, m.shape, m.verts, nullptr), nullptr);
		for (size_t i = 0; i < d.size(); i++)
			m.insideAtRest[i] = d[i] < -0.5f;
	}
	std::vector<MeshStats> meshStats(segmentCount);
	std::map<std::string, size_t> stretched;
	size_t edgeSamples = 0;

	script.Start(skeleton, controller);
	controller.RecordContacts(true);

	int segment = 0;
	float nextMesh = 0.0f;
	float time = 0.0f;
	auto endSegment = [&](int s) {
		for (auto& [name, t] : tracks) {
			t.segments[s].drift = t.hasSettled ? t.last.DistanceTo(t.settled) : 0.0f;
			if (!t.hasSettled) {
				t.settled = t.last;
				t.hasSettled = true;
			}
		}
	};

	while (true) {
		const int now = script.Advance(tick, skeleton, controller);
		if (now != segment) {
			endSegment(segment);
			if (now < 0)
				break;
			segment = now;
		}
		controller.Tick(tick);
		time += tick;

		std::unordered_set<std::string> touching;
		for (auto& c : controller.Contacts()) {
			auto it = tracks.find(c.bone);
			if (it == tracks.end() || tracks.count(c.other))
				continue;
			touching.insert(c.bone);
			it->second.others[c.other]++;
			it->second.segments[segment].maxDepth = std::max(it->second.segments[segment].maxDepth, c.depth);
		}

		// The first second is the hair falling into place, which says nothing about how it behaves
		const bool measured = time > 1.0f;
		std::unordered_set<std::string> atLimit;
		for (auto& joint : controller.Joints()) {
			auto it = tracks.find(joint.bone);
			if (it == tracks.end() || !measured)
				continue;
			for (int i = 0; i < 3; i++) {
				const float range = joint.upper[i] - joint.lower[i];
				if (range < 0.02f)
					continue;
				if (joint.angle[i] < joint.lower[i] + 0.03f * range || joint.angle[i] > joint.upper[i] - 0.03f * range) {
					// Once per tick, also for bones held by several joints
					if (atLimit.insert(joint.bone).second)
						it->second.segments[segment].limitTicks++;
					break;
				}
			}
		}

		for (auto& [name, t] : tracks) {
			auto pose = controller.PoseOverrides().find(name);
			AnimBone* anchor = skeleton.GetBonePtr(t.anchor);
			if (pose == controller.PoseOverrides().end() || !anchor)
				continue;
			const Vector3 p = anchor->xformPoseToGlobal.InverseTransform().ApplyTransform(pose->second.translation);
			if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
				t.invalid = true;
				continue;
			}

			const Vector3 step = p - t.last;
			const Vector3 turn = step - t.lastStep;
			BoneStats& s = t.segments[segment];
			const bool contact = touching.count(name) > 0;
			if (measured) {
				s.ticks++;
				// Shaking: the acceleration turns around from tick to tick. A position going a, -a, a changes its
				// step by 4a each time.
				if (t.known >= 3 && turn.dot(t.lastTurn) < 0.0f) {
					const float a = std::min(turn.length(), t.lastTurn.length()) * 0.25f;
					s.shakeSum += double(a) * a;
				}
				Vector3 direction = p - t.rootRest;
				if (direction.length() > 0.01f) {
					direction.Normalize();
					s.directionSum += direction;
					s.directions++;
				}
				s.offsetSum += p.DistanceTo(t.rest);
				const Matrix3 turned = anchor->xformPoseToGlobal.rotation.Transpose() * pose->second.rotation * t.restRotation.Transpose();
				s.maxTurn = std::max(s.maxTurn, RotMatToVec(turned).length() * 180.0f / Pi);
				if (contact)
					s.contactTicks++;
				if (contact != t.inContact)
					s.flickers++;
			}
			t.inContact = contact;
			t.lastTurn = turn;
			t.lastStep = step;
			t.last = p;
			t.known++;
		}

		if (measureMesh && measured && time >= nextMesh) {
			nextMesh = time + input.meshInterval;
			MeshStats& stats = meshStats[segment];
			stats.samples++;
			size_t inside = 0, checked = 0;
			std::vector<float> ratios;
			for (auto& m : meshes) {
				const auto posed = SkinGlobal(*input.anim, m.shape, m.verts, &controller.PoseOverrides());
				for (size_t e = 0; e < m.edges.size(); e++) {
					const float ratio = posed[m.edges[e].first].DistanceTo(posed[m.edges[e].second]) / m.edgeLength[e];
					if (!std::isfinite(ratio))
						continue;
					ratios.push_back(ratio);
					if (ratio > 1.5f)
						stretched[m.edgeBones[e]]++;
				}
				edgeSamples += m.edges.size();
				const auto d = distances(m, posed, &controller.PoseOverrides());
				for (size_t i = 0; i < d.size(); i++) {
					if (m.insideAtRest[i])
						continue;
					checked++;
					if (d[i] < -0.5f) {
						inside++;
						stats.maxDepth = std::max(stats.maxDepth, -d[i]);
					}
				}
			}
			if (!ratios.empty()) {
				stats.maxStretch = std::max(stats.maxStretch, *std::max_element(ratios.begin(), ratios.end()));
				stats.stretch995.push_back(Percentile(ratios, 0.995f));
			}
			if (checked)
				stats.inBody += double(inside) / double(checked);
		}
	}
	controller.RecordContacts(false);

	auto round = [](double v, double places) { return std::round(v * places) / places; };
	json bones = json::object();
	for (auto& [name, t] : tracks) {
		json b;
		b["parent"] = parentOf[name];
		b["root"] = t.root;
		b["reach"] = round(t.rest.DistanceTo(t.rootRest), 10);
		if (t.invalid)
			b["invalid"] = true;
		std::string touched;
		int most = 0;
		for (auto& o : t.others)
			if (o.second > most) {
				most = o.second;
				touched = o.first;
			}
		if (most)
			b["touches"] = touched;
		json& perMotion = b["motions"] = json::array();
		for (size_t i = 0; i < segmentCount; i++) {
			const BoneStats& s = t.segments[i];
			const double n = std::max(1, s.ticks);
			// The mean of unit vectors gets shorter the more they spread: 1 - R is half their angular variance. A bone
			// in the same place as the root has no direction to swing around.
			const double r = s.directions ? std::min(1.0, double(s.directionSum.length()) / s.directions) : 1.0;
			perMotion.push_back({
				{"swing", round(std::sqrt(2.0 * (1.0 - r)) * 180.0 / Pi, 10)},
				{"chatter", round(std::sqrt(s.shakeSum / n), 10000)},
				{"contact", round(s.contactTicks / n, 100)},
				{"flicker", round(s.flickers / (n * tick), 10)},
				{"limit", round(s.limitTicks / n, 100)},
				{"offset", round(s.offsetSum / n, 10)},
				{"depth", round(s.maxDepth, 100)},
				{"turn", round(s.maxTurn, 1)},
				{"drift", round(s.drift, 10)},
			});
		}
		bones[name] = b;
	}

	json motions = json::array();
	for (size_t i = 0; i < segmentCount; i++) {
		json m = {{"motion", script.Segments()[i].name}, {"seconds", script.Segments()[i].duration}};
		MeshStats& s = meshStats[i];
		if (s.samples) {
			// Only what was measured: a 0 would read as a good result
			if (!s.stretch995.empty()) {
				m["stretch"] = round(Percentile(s.stretch995, 0.9f), 100);
				m["maxStretch"] = round(s.maxStretch, 100);
			}
			if (!colliders.empty()) {
				m["inBody"] = round(s.inBody / s.samples, 1000);
				m["maxDepth"] = round(s.maxDepth, 10);
			}
		}
		motions.push_back(m);
	}
	// Where the mesh stretches by half or more: the share of its edges, by the bones that pull them apart
	std::vector<std::pair<size_t, std::string>> worst;
	for (auto& p : stretched)
		worst.emplace_back(p.second, p.first);
	std::sort(worst.rbegin(), worst.rend());
	json between = json::array();
	for (size_t i = 0; i < worst.size() && i < 8; i++)
		between.push_back({{"bones", worst[i].second}, {"edges", round(double(worst[i].first) / double(std::max<size_t>(1, edgeSamples)), 100000)}});
	result["stretchedBetween"] = between;
	result["fps"] = 1.0f / tick;
	result["motions"] = motions;
	result["bones"] = bones;
	return result;
}
}
