/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "Object3d.hpp"

#include <functional>
#include <istream>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace nifly {
class NifFile;
}

// A port of the bounce physics of CBPC (Collision Based Physics Custom, CBPC/Thing.cpp) for the
// preview: every node a CBPCMasterConfig file maps to a CBPConfig section follows its parent like a
// damped spring, and its collision spheres are pushed out of the colliders of the same body.
//
// What the preview doesn't have is left out: other actors, the belly bulge and openings that only
// their genitals cause, armor amplitudes (the body counts as naked), and the conditional configs of
// other actors. Conditions only know that the actor is female.
namespace CBPC {

class CollisionFile;

using ConfigEntry = std::map<std::string, float>;

// The physics settings CBPC reads from SKSE\Plugins
struct PhysicsConfig {
	// Node -> config section, from the [ConfigMap] of the CBPCMasterConfig files
	std::map<std::string, std::string> configMap;
	// Node -> condition text
	std::map<std::string, std::string> nodeConditions;
	// The nodes in groups. The nodes of a group between '<' and '>' are updated one after another,
	// parents first.
	std::vector<std::vector<std::string>> nodeGroups;
	// Section -> setting -> value, at weight 100 and at weight 0
	std::map<std::string, ConfigEntry> config100;
	std::map<std::string, ConfigEntry> config0;

	// MalePhysics of the [Settings] of a master config. Off, male actors get none of the bones only
	// female bodies have (breasts, butt, belly, pelvis, thighs and calves).
	bool malePhysics = false;
	// TuningMode of the [Settings] of a master config: CBPC reads the collision configs again every
	// 120 frames times this, 0 for never
	int tuningMode = 0;

	// From CBPCSystem.ini
	bool fpsCorrection = false;
	int collisionSkipFrames = 0;

	std::vector<std::string> filesRead;
	std::vector<std::string> warnings;
	// The file each name in filesRead was read from
	std::map<std::string, std::string> filePaths;
	// (section, setting) -> the name of the last file that set it, whose value is the one in use
	std::map<std::pair<std::string, std::string>, std::string> valueSources;

	void Clear();

	// Reads the files of the folder the way CBPC does: CBPCMasterConfig.txt, the other
	// CBPCMasterConfig*.txt|ini, then every CBPConfig*.txt|ini in name order, and CBPCSystem.ini.
	// False if no master config was found.
	bool Load(const std::string& folder);
	// Like Load, with the files of the folders seen as one folder, as Mod Organizer shows the mods: a file of a later
	// folder takes the place of the one of the same name in an earlier folder. An entry can be a single file too.
	bool Load(const std::vector<std::string>& folders);

	// Tuning.rate of the bounce configs: CBPC reads them again every that many frames, 0 for never
	int GetTuningRate() const;

	// The steps of Load, for reading from other sources
	void ParseMaster(std::istream& in, const std::string& name);
	// Gives the sections the master configs name CBPC's defaults. After the masters, before the
	// bounce configs.
	void ApplyDefaults();
	void ParseBounce(std::istream& in, const std::string& name);
	void ParseSystem(std::istream& in);

	// CBPC's default of a setting. False for a setting it doesn't have.
	static bool GetDefault(const std::string& key, float& value);
	// The settings of the sections as a CBPConfig file, which loaded after the others reproduces them. Settings at
	// their default that no file read set are left out, except those named in alwaysWrite (section, setting).
	std::string ToBounceText(const std::vector<std::string>& sections, const std::set<std::pair<std::string, std::string>>& alwaysWrite) const;
	// A CBPConfig file's text with the settings given written in: the lines that set them get the new values, with
	// their comments kept, and settings it doesn't have are added after the section's last line, or at the end.
	// values: (section, setting) -> (weight 100, weight 0)
	static std::string UpdateBounceText(const std::string& text, const std::map<std::pair<std::string, std::string>, std::pair<float, float>>& values);
	// The sections a CBPConfig file's text sets anything of
	static std::set<std::string> SectionsInBounceText(const std::string& text);
	static std::string FormatValue(float value);
};

// Whether CBPC's condition text ("IsFemale() AND NOT IsRaceName(Khajit)") holds for the previewed
// actor, of which only its sex is known. Any other condition counts as false.
bool EvaluateConditions(const std::string& conditions, bool female);

class Simulation {
public:
	Simulation();
	~Simulation();

	// The node tree the nodes move in: CBPC moves a node relative to its parent, so this should be
	// the game's skeleton, where for example L Breast02 hangs off L Breast01
	void SetSkeleton(const nifly::NifFile& skeleton);
	bool HasSkeleton() const { return !hierarchy.empty(); }

	// Makes the simulated nodes, at the actor weight 0-100. The collision file, if any, gives the
	// collision shapes of the affected nodes and the colliders.
	void Build(const PhysicsConfig& config, const CollisionFile* collisions, bool female, float weight);
	// Blends the settings and shapes for another actor weight
	void SetWeight(float weight);
	// Takes the shapes of the collision file anew, e.g. after they were edited. Null for none.
	void SetCollisions(const CollisionFile* collisions);
	void SetCollisionsEnabled(bool enabled) { collisionsEnabled = enabled; }
	// Puts every node back to rest
	void Reset();

	// The game's frame rate. CBPC moves the nodes once per game frame, and how far they bounce depends on the
	// frame's length (unless CBPCSystem.ini's FpsCorrection is on), so the preview steps at the same rate.
	// Taken as 10 to 240.
	void SetGameFps(float fps);
	float GetGameFps() const { return gameFps; }

	// Where the animation puts a node, for nodes the simulation doesn't move. False for a node the
	// animated skeleton doesn't have, which then follows its parent as at rest.
	using PoseLookup = std::function<bool(const std::string& node, nifly::MatTransform& world)>;
	// Advances by the time in game frames (SetGameFps), like CBPC
	void Step(float seconds, const PoseLookup& pose);

	// World transforms of the simulated nodes and every node below them, after the last step
	const std::unordered_map<std::string, nifly::MatTransform>& GetOverrides() const { return overrides; }
	size_t GetNodeCount() const;
	// The nodes it simulates, by their names in the skeleton
	std::vector<std::string> GetNodeNames() const;
	// Reads the settings of the nodes from the config again, after its values were changed
	void RefreshParams();
	// Nodes of the config that the skeleton doesn't have
	const std::vector<std::string>& GetMissingNodes() const { return missingNodes; }

	// All parameters of a node, as CBPC names them in Thing.h. One set per weight, blended.
	struct Params;
	struct Shape;
	struct Thing;
	struct Collider;

private:
	struct NodeInfo {
		std::string parent;
		nifly::MatTransform local;
	};
	std::unordered_map<std::string, NodeInfo> hierarchy;
	// Lower case name -> name, as the game finds nodes regardless of case
	std::unordered_map<std::string, std::string> lowerNames;

	std::vector<std::vector<Thing>> groups;
	std::vector<Collider> colliders;
	// Nodes that are simulated or below one, whose pose the simulation decides
	std::unordered_set<std::string> movedNodes;
	std::unordered_map<std::string, std::pair<size_t, size_t>> thingIndex;
	std::vector<std::string> missingNodes;

	const PhysicsConfig* config = nullptr;
	float weight = 50.0f;
	bool female = true;
	bool collisionsEnabled = true;
	bool fpsCorrection = false;
	int collisionSkipFrames = 0;
	float accumulator = 0.0f;

	// The game frame: its length, and its length against a 60 fps frame (CBPC's IntervalTimeTickScale)
	float gameFps = 60.0f;
	float frameSeconds = 1.0f / 60.0f;
	float frameScale = 1.0f;
	// The next step is one after a long pause
	bool frameGap = false;
	// BellyBulge of the collision file's [ExtraOptions]; 0 turns the belly's elastic collisions off
	float bellyBulgeMultiplier = 2.0f;

	std::unordered_map<std::string, nifly::MatTransform> overrides;

	// World transforms worked out during a step, dropped whenever a node moved
	std::unordered_map<std::string, nifly::MatTransform> worldCache;
	const PoseLookup* currentPose = nullptr;

	std::string FindNodeName(const std::string& name) const;
	nifly::MatTransform World(const std::string& name);
	void ConfigureThing(Thing& thing);
	void SubStep();
	void UpdateThing(Thing& thing);
};

} // namespace CBPC
