/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "Controller.h"

#include "components/PoseData.h"

#include <nlohmann/json.hpp>

#include <map>
#include <string>
#include <vector>

class AnimInfo;
class AnimSkeleton;

namespace nifly {
class NifFile;
class NiShape;
}

namespace Physics {
/*
What the character does while physics is measured: a list of motions played one after the other, blended into
each other. Each drives the pose of the skeleton and where the character stands and faces.

Motions: rest (stands still), turn (turns around quickly, waits, turns back), shake (keeps turning back and
forth), head (looks left, right, up and down with the body still), jump, wind (stands still in the wind), and the
ones that play an animation: idle, walk, run, sprint, sneak, moving at the speed of the game and stopping at the end.
*/
class MotionScript {
public:
	struct Segment {
		std::string name;
		float start = 0.0f;
		float duration = 0.0f;
	};

	static const std::vector<std::string>& MotionNames();
	static bool IsMotion(const std::string& name);
	// The animation of the game a motion plays, relative to the data folder. Empty for motions without one.
	static std::string DefaultAnimation(const std::string& motion);

	// animations: the HKX file per motion name. "idle" is also the pose of the motions without an animation of
	// their own; without it they use the skeleton's rest pose. Returns false with the reason in outError.
	bool Build(const std::vector<std::string>& motions,
			   const std::map<std::string, std::string>& animations,
			   const std::string& skeletonHkx,
			   std::string& outError);

	const std::vector<Segment>& Segments() const { return segments; }
	float Duration() const { return segments.empty() ? 0.0f : segments.back().start + segments.back().duration; }

	// Puts the skeleton and the character where the script starts
	void Start(AnimSkeleton& skeleton, Controller& controller);
	// Goes on by one tick. Returns the index of the segment it is in, or -1 at the end.
	int Advance(float seconds, AnimSkeleton& skeleton, Controller& controller);

private:
	struct State {
		float yaw = 0.0f; // degrees
		float headYaw = 0.0f;
		float headPitch = 0.0f;
		float speed = 0.0f;
		float height = 0.0f;
		float wind = 0.0f;
	};

	State StateAt(const Segment& segment, float time) const;
	void ApplyPose(const Segment& segment, float time, AnimSkeleton& skeleton);

	std::vector<Segment> segments;
	std::map<std::string, AnimationData> animationData;
	PoseData basePose;
	PoseData currentPose;
	PoseData previousPose;
	float elapsed = 0.0f;
	int current = -1;
	nifly::Vector3 position;
};

struct MotionTestInput {
	nifly::NifFile* nif = nullptr;
	AnimInfo* anim = nullptr;
	// The simulated shapes, and the ones they collide with, for the measurements of the mesh
	std::vector<nifly::NiShape*> shapes;
	std::vector<nifly::NiShape*> colliders;
	// Vertices by shape name instead of the ones in the NIF, e.g. as the sliders morph them
	std::map<std::string, std::vector<nifly::Vector3>> verts;
	float fps = 60.0f; // 20 to 240
	// Measure the mesh every this many seconds; 0 measures only the bones
	float meshInterval = 0.1f;
};

/*
Plays the script and measures how the simulated bones and the mesh on them behave, per motion:

bones, all relative to the bone their chain hangs on (the head):
	swing      how far the bone swings around its mean direction from the chain's root, RMS in degrees
	chatter    amplitude of tick-to-tick back and forth shaking, in units. Smooth motion has none, however fast.
	contact    share of the ticks it is pushed off a collider
	flicker    how often per second that contact starts or ends
	limit      share of the ticks its joint stands at an angular limit
	offset     how far it is from where it hangs unsimulated, on average
	turn       the most it is turned from how it is modeled, in degrees: hair that flips over
	drift      how far from where it settled in the first motion it is at the end of this one

mesh, relative to the unposed mesh:
	stretch    length of the edges over their rest length, 99.5th percentile and largest
	inBody     share of the moving vertices more than half a unit inside a collider, and the depth of the deepest.
	           Only with colliders.
*/
nlohmann::json RunMotionTest(Controller& controller, MotionScript& script, const MotionTestInput& input);
}
