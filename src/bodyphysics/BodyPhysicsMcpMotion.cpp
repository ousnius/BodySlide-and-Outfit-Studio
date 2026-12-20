/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

// The MCP tools that read the simulation while it runs, and that change many SMP values at once

#include "BodyPhysicsMcp.h"
#include "ActorScene.h"
#include "mcp/McpArgs.h"

#include <wx/log.h>
#include <wx/utils.h>

#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <map>

using nlohmann::json;
using namespace BodyPhysics;
using namespace nifly;

namespace {
float Round3(float v) {
	return std::round(v * 1000.0f) / 1000.0f;
}

json Vec(const Vector3& v) {
	return json::array({Round3(v.x), Round3(v.y), Round3(v.z)});
}

std::string LowerText(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return s;
}

// * any run of characters, ? one character, case ignored
bool Glob(const std::string& pattern, const std::string& text) {
	const std::string p = LowerText(pattern);
	const std::string t = LowerText(text);
	size_t pi = 0;
	size_t ti = 0;
	size_t star = std::string::npos;
	size_t mark = 0;
	while (ti < t.size()) {
		if (pi < p.size() && (p[pi] == '?' || p[pi] == t[ti])) {
			pi++;
			ti++;
		}
		else if (pi < p.size() && p[pi] == '*') {
			star = pi++;
			mark = ti;
		}
		else if (star != std::string::npos) {
			pi = star + 1;
			ti = ++mark;
		}
		else {
			return false;
		}
	}
	while (pi < p.size() && p[pi] == '*')
		pi++;
	return pi == p.size();
}

bool AnyGlob(const std::vector<std::string>& patterns, const std::string& text) {
	for (auto& pattern : patterns)
		if (Glob(pattern, text))
			return true;
	return false;
}

// A list of patterns given as one string or an array
std::vector<std::string> Patterns(const json& value, const char* name) {
	if (value.is_string())
		return {value.get<std::string>()};
	if (!value.is_array())
		McpArgs::Wrong(name, "a pattern or an array of patterns, like \"L_SoftBody*\"");
	std::vector<std::string> list;
	for (auto& item : value) {
		if (!item.is_string())
			McpArgs::Wrong(name, "an array of patterns");
		list.push_back(item.get<std::string>());
	}
	return list;
}

// The motion of one bone over the samples
struct BoneStats {
	Vector3 minOffset{FLT_MAX, FLT_MAX, FLT_MAX};
	Vector3 maxOffset{-FLT_MAX, -FLT_MAX, -FLT_MAX};
	Vector3 sumOffset;
	double sumDistance = 0.0;
	float maxDistance = 0.0f;
	double sumSpeed = 0.0;
	float maxSpeed = 0.0f;
	size_t samples = 0;
	size_t speedSamples = 0;
	Vector3 last;
	bool hasLast = false;

	void Add(const Vector3& offset, float seconds) {
		minOffset = Vector3(std::min(minOffset.x, offset.x), std::min(minOffset.y, offset.y), std::min(minOffset.z, offset.z));
		maxOffset = Vector3(std::max(maxOffset.x, offset.x), std::max(maxOffset.y, offset.y), std::max(maxOffset.z, offset.z));
		sumOffset += offset;
		const float distance = offset.length();
		sumDistance += distance;
		maxDistance = std::max(maxDistance, distance);
		if (hasLast && seconds > 0.0f) {
			const float speed = (offset - last).length() / seconds;
			sumSpeed += speed;
			maxSpeed = std::max(maxSpeed, speed);
			speedSamples++;
		}
		last = offset;
		hasLast = true;
		samples++;
	}

	Vector3 Range() const { return samples ? maxOffset - minOffset : Vector3(); }
	Vector3 Mean() const { return samples ? sumOffset / static_cast<float>(samples) : Vector3(); }
	float MeanDistance() const { return samples ? static_cast<float>(sumDistance / samples) : 0.0f; }
	float MeanSpeed() const { return speedSamples ? static_cast<float>(sumSpeed / speedSamples) : 0.0f; }
};

json StatsJson(const BoneStats& stats) {
	return {{"range", Vec(stats.Range())},
			{"rangeLength", Round3(stats.Range().length())},
			{"meanOffset", Vec(stats.Mean())},
			{"meanDistance", Round3(stats.MeanDistance())},
			{"maxDistance", Round3(stats.maxDistance)},
			{"meanSpeed", Round3(stats.MeanSpeed())},
			{"maxSpeed", Round3(stats.maxSpeed)}};
}
}

void BodyPhysicsMcp::AddMotionTools() {
	// The bones a simulation moves, without SMP's kinematic ones (mass 0) unless asked for
	auto movingBones = [this](bool withKinematic) {
		std::vector<std::string> names = scene.GetSimulatedBones();
		if (withKinematic)
			return names;
		std::map<std::string, bool> dynamic;
		for (auto& info : scene.GetSmpBones())
			dynamic[info.name] = dynamic[info.name] || info.dynamic;
		names.erase(std::remove_if(names.begin(), names.end(), [&dynamic](const std::string& name) {
						auto it = dynamic.find(name);
						return it != dynamic.end() && !it->second;
					}),
					names.end());
		return names;
	};

	Add({"bone_state",
		 "Where the bones the physics moves are right now, against where the pose or animation alone would put them: each bone's "
		 "offset [x, y, z] in game units (x the actor's right, y forward, z up while the body isn't turned) and its length. A "
		 "snapshot; measure_motion measures over time.",
		 McpSchema({{"bones", McpStringList("Patterns of bone names, * and ? as wildcards, like [\"L_SoftBody*\"]. Default all moving bones.")},
					{"limit", McpProp("integer", "Bones listed at most, the farthest moved first. Default 40.")},
					{"kinematic", McpProp("boolean", "Also SMP's kinematic bones (mass 0). Default false.")}}),
		 {},
		 true,
		 false,
		 [this, movingBones](const json& args) {
			 std::vector<std::string> patterns = McpArgs::Strings(args, "bones");
			 const int limit = std::clamp(McpArgs::Int(args, "limit", 40), 1, 500);
			 struct Row {
				 std::string name;
				 Vector3 offset;
			 };
			 std::vector<Row> rows;
			 for (auto& name : movingBones(McpArgs::Bool(args, "kinematic", false))) {
				 if (!patterns.empty() && !AnyGlob(patterns, name))
					 continue;
				 Vector3 simulated;
				 Vector3 animated;
				 if (scene.GetBoneMotion(name, simulated, animated))
					 rows.push_back({name, simulated - animated});
			 }
			 std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.offset.length() > b.offset.length(); });

			 Vector3 sum;
			 double sumLength = 0.0;
			 for (auto& row : rows) {
				 sum += row.offset;
				 sumLength += row.offset.length();
			 }
			 json bones = json::array();
			 for (size_t i = 0; i < rows.size() && static_cast<int>(i) < limit; i++)
				 bones.push_back({{"bone", rows[i].name}, {"offset", Vec(rows[i].offset)}, {"distance", Round3(rows[i].offset.length())}});

			 McpToolResult result;
			 result.data["count"] = rows.size();
			 result.data["meanOffset"] = rows.empty() ? Vec(Vector3()) : Vec(sum / static_cast<float>(rows.size()));
			 result.data["meanDistance"] = rows.empty() ? 0.0f : Round3(static_cast<float>(sumLength / rows.size()));
			 result.data["bones"] = bones;
			 result.data["animationPlaying"] = scene.IsAnimationPlaying();
			 return result;
		 }});

	McpTool measure{
		"measure_motion",
		"Runs the physics and the animation for a while and measures how the bones move against where the animation alone would put "
		"them, per group of bones: range (how far they travel, per axis and as a length), meanOffset (where they hang on average: z below "
		"0 is sag), meanDistance and maxDistance from the animated place, meanSpeed and maxSpeed (how lively the jiggle is, units per "
		"second). Game units; x the actor's right, y forward, z up while the body isn't turned. Compare groups (like the two breasts) or "
		"runs before and after a change. Play a walk or run first for bounce; paused shows only how the bones settle.",
		McpSchema({{"groups",
					{{"type", "object"},
					 {"additionalProperties", {{"type", "array"}, {"items", {{"type", "string"}}}}},
					 {"description", "Group name -> patterns of bone names, like {\"left\": [\"L_SoftBody*\"], \"right\": [\"R_SoftBody*\"]}. Default one group of all moving bones."}}},
				   {"duration_ms", McpProp("integer", "How long to measure, 200 to 20000. Default 3000.")},
				   {"warmup_ms", McpProp("integer", "Runs this long first without measuring, 0 to 5000. Default 300.")},
				   {"reset", McpProp("boolean", "Puts the simulated bones back on the pose before the warmup. Default false.")},
				   {"per_bone", McpProp("boolean", "Also each bone's numbers, the most moving first, up to 30 per group. Default false.")},
				   {"kinematic", McpProp("boolean", "Also SMP's kinematic bones (mass 0). Default false.")}}),
		{},
		true,
		false,
		[this, movingBones](const json& args) {
			std::map<std::string, std::vector<std::string>> groups;
			if (const json* given = McpArgs::Find(args, "groups")) {
				if (!given->is_object())
					McpArgs::Wrong("groups", "an object of group names to patterns");
				for (auto& item : given->items())
					groups[item.key()] = Patterns(item.value(), "groups");
			}
			if (groups.empty())
				groups["all"] = {"*"};

			const int duration = std::clamp(McpArgs::Int(args, "duration_ms", 3000), 200, 20000);
			const int warmup = std::clamp(McpArgs::Int(args, "warmup_ms", 300), 0, 5000);
			const bool perBone = McpArgs::Bool(args, "per_bone", false);

			if (McpArgs::Bool(args, "reset", false))
				scene.ResetPhysics();

			using clock = std::chrono::steady_clock;
			const auto warmupEnd = clock::now() + std::chrono::milliseconds(warmup);
			while (clock::now() < warmupEnd) {
				scene.Pump();
				wxMilliSleep(1);
			}

			// The bones of each group, once the warmup has the simulation running
			const auto moving = movingBones(McpArgs::Bool(args, "kinematic", false));
			std::map<std::string, std::vector<std::string>> members;
			for (auto& [group, patterns] : groups)
				for (auto& name : moving)
					if (AnyGlob(patterns, name))
						members[group].push_back(name);

			std::map<std::string, BoneStats> stats;
			auto last = clock::now();
			const auto end = last + std::chrono::milliseconds(duration);
			size_t sampleCount = 0;
			while (clock::now() < end) {
				scene.Pump();
				const auto now = clock::now();
				const float seconds = std::chrono::duration<float>(now - last).count();
				if (seconds >= 0.008f) {
					for (auto& [group, names] : members)
						for (auto& name : names) {
							Vector3 simulated;
							Vector3 animated;
							if (scene.GetBoneMotion(name, simulated, animated))
								stats[name].Add(simulated - animated, seconds);
						}
					last = now;
					sampleCount++;
				}
				wxMilliSleep(1);
			}

			json out = json::object();
			for (auto& [group, names] : members) {
				BoneStats total;
				Vector3 sumRange;
				Vector3 sumMean;
				float peakRange = 0.0f;
				float maxDistance = 0.0f;
				float maxSpeed = 0.0f;
				double sumDistance = 0.0;
				double sumSpeed = 0.0;
				size_t counted = 0;
				std::vector<std::pair<float, std::string>> byRange;
				for (auto& name : names) {
					auto it = stats.find(name);
					if (it == stats.end() || it->second.samples == 0)
						continue;
					const BoneStats& s = it->second;
					sumRange += s.Range();
					sumMean += s.Mean();
					peakRange = std::max(peakRange, s.Range().length());
					maxDistance = std::max(maxDistance, s.maxDistance);
					maxSpeed = std::max(maxSpeed, s.maxSpeed);
					sumDistance += s.MeanDistance();
					sumSpeed += s.MeanSpeed();
					byRange.push_back({s.Range().length(), name});
					counted++;
				}
				json g = {{"bones", counted}};
				if (counted) {
					const float n = static_cast<float>(counted);
					g["meanRange"] = Vec(sumRange / n);
					g["meanRangeLength"] = Round3((sumRange / n).length());
					g["peakRangeLength"] = Round3(peakRange);
					g["meanOffset"] = Vec(sumMean / n);
					g["meanDistance"] = Round3(static_cast<float>(sumDistance / counted));
					g["maxDistance"] = Round3(maxDistance);
					g["meanSpeed"] = Round3(static_cast<float>(sumSpeed / counted));
					g["maxSpeed"] = Round3(maxSpeed);
				}
				if (perBone) {
					std::sort(byRange.begin(), byRange.end(), [](auto& a, auto& b) { return a.first > b.first; });
					json list = json::array();
					for (size_t i = 0; i < byRange.size() && i < 30; i++) {
						json one = StatsJson(stats[byRange[i].second]);
						one["bone"] = byRange[i].second;
						list.push_back(one);
					}
					g["perBone"] = list;
				}
				out[group] = g;
			}
			for (auto& [group, patterns] : groups)
				if (!members.count(group))
					out[group] = {{"bones", 0}, {"note", "No moving bone matches the patterns."}};

			McpToolResult result;
			result.data["groups"] = out;
			result.data["durationMs"] = duration;
			result.data["samples"] = sampleCount;
			result.data["animationPlaying"] = scene.IsAnimationPlaying();
			if (!scene.IsAnimationPlaying())
				result.data["note"] = "The animation was paused: the numbers show how the bones settle, not bounce. Play a walk or run with the animation tool.";
			return result;
		}};
	Add(std::move(measure), std::chrono::seconds(60));

	Add({"select_bones",
		 "Picks bones for the user's sliders, like Ctrl+click in the view, and opens their page: SMP bones of an XML whose names match "
		 "the patterns (the SMP page then changes them all, and their joints), or CBPC bones (the CBPC page's Bone Physics). Changes "
		 "no value. An empty list picks none.",
		 McpSchema({{"kind", McpProp("string", "\"smp\" or \"cbpc\".")},
					{"xml", McpProp("string", "The XML, for SMP bones.")},
					{"bones", McpStringList("Patterns of bone names, * and ? as wildcards.")}},
				   {"kind", "bones"}),
		 {},
		 false,
		 false,
		 [this](const json& args) {
			 const std::string kind = McpArgs::String(args, "kind");
			 const auto patterns = McpArgs::Strings(args, "bones");
			 McpToolResult result;
			 json picked = json::array();

			 if (kind == "smp") {
				 const std::string xml = McpArgs::String(args, "xml", "");
				 std::vector<std::pair<std::string, std::string>> bones;
				 for (auto& info : scene.GetSmpBones())
					 if ((xml.empty() || StringsEqualInsens(info.xml.c_str(), xml.c_str())) && AnyGlob(patterns, info.name))
						 bones.emplace_back(info.xml, info.name);
				 if (bones.empty() && !patterns.empty())
					 throw McpToolError("No SMP bone matches the patterns. list_smp_bones lists them.");
				 scene.SetSelectedSmpBones(bones);
				 if (scene.onSmpBonePicked)
					 scene.onSmpBonePicked();
				 for (auto& [boneXml, bone] : scene.GetSelectedSmpBones())
					 picked.push_back({{"xml", boneXml}, {"bone", bone}});
			 }
			 else if (kind == "cbpc") {
				 if (!scene.EnsureCbpcConfig())
					 throw McpToolError("CBPC's configs couldn't be read.");
				 std::vector<std::string> nodes;
				 for (auto& name : scene.GetSkeletonBoneNames())
					 if (!scene.GetCbpcSection(name).empty() && AnyGlob(patterns, name))
						 nodes.push_back(name);
				 if (nodes.empty() && !patterns.empty())
					 throw McpToolError("No bone CBPC moves matches the patterns. list_cbpc_sections lists them.");
				 scene.SelectBone(nodes.empty() ? std::string() : nodes.front());
				 for (size_t i = 1; i < nodes.size(); i++)
					 scene.ToggleBone(nodes[i]);
				 if (scene.onCbpcBonePicked)
					 scene.onCbpcBonePicked();
				 for (auto& bone : scene.GetSelectedBones())
					 picked.push_back(bone);
			 }
			 else {
				 throw McpToolError("kind is \"smp\" or \"cbpc\".");
			 }

			 Changed();
			 result.data["picked"] = picked;
			 return result;
		 }});

	Add({"bulk_smp_bones",
		 "Changes many SMP bones of an XML at once, one undo step: those whose names match the patterns. scale multiplies values "
		 "(like {\"mass\": 0.5}), set gives them (like {\"gravity-factor\": 0.1}); scale goes first.",
		 McpSchema({{"xml", McpProp("string", "The XML.")},
					{"bones", McpStringList("Patterns of bone names, * and ? as wildcards.")},
					{"scale", McpNumberMap("Key -> factor.")},
					{"set", McpNumberMap("Key -> value.")},
					{"kinematic", McpProp("boolean", "Also bones the simulation doesn't move (mass 0). Default false.")}},
				   {"xml", "bones"}),
		 {},
		 false,
		 false,
		 [this](const json& args) {
			 const std::string xml = McpArgs::String(args, "xml");
			 const auto patterns = McpArgs::Strings(args, "bones");
			 const auto scale = McpArgs::FloatMap(args, "scale");
			 const auto set = McpArgs::FloatMap(args, "set");
			 const bool kinematic = McpArgs::Bool(args, "kinematic", false);
			 if (scale.empty() && set.empty())
				 throw McpToolError("Give scale or set.");

			 // The values are read before any change, since a change can rebuild the world
			 std::vector<Physics::SmpBoneInfo> targets;
			 for (auto& info : scene.GetSmpBones())
				 if (StringsEqualInsens(info.xml.c_str(), xml.c_str()) && (kinematic || info.dynamic) && AnyGlob(patterns, info.name))
					 targets.push_back(info);
			 if (targets.empty())
				 throw McpToolError("No bone of " + xml + " matches the patterns.");

			 scene.BeginEdit(ActorScene::EditSmp, "MCP: " + std::to_string(targets.size()) + " bones", {}, {xml});
			 for (auto& info : targets) {
				 for (auto& [key, factor] : scale) {
					 const float* value = info.values.Find(key);
					 if (!value) {
						 scene.EndEdit();
						 throw McpToolError("SMP bones have no value '" + key + "'.");
					 }
					 scene.SetSmpBoneValue(xml, info.name, key, *value * factor, false);
				 }
				 for (auto& [key, value] : set)
					 scene.SetSmpBoneValue(xml, info.name, key, value, false);
			 }
			 scene.EndEdit();
			 Changed();

			 McpToolResult result;
			 json names = json::array();
			 for (auto& info : targets)
				 names.push_back(info.name);
			 result.data["changed"] = targets.size();
			 result.data["bones"] = names;
			 return result;
		 }});

	Add({"bulk_smp_joints",
		 "Changes many SMP joints of an XML at once, one undo step: those whose two bones both match the patterns, and, with require, "
		 "where at least one bone matches require too (like the joints holding chains to the chest: bones [\"L_SoftBody*\"], require "
		 "[\"L_SoftBody*00\"]). Keys are per axis, like \"linearUpperLimit.z\"; a key ending in .* means all three axes. scale "
		 "multiplies, set gives; scale goes first.",
		 McpSchema({{"xml", McpProp("string", "The XML.")},
					{"bones", McpStringList("Patterns both bones of a joint must match.")},
					{"require", McpStringList("Patterns at least one of its bones must match too. Optional.")},
					{"exclude", McpStringList("A joint with a bone matching these is left out. Optional.")},
					{"scale", McpNumberMap("Key -> factor, like {\"linearUpperLimit.*\": 0.5, \"linearStiffness.*\": 1.5}.")},
					{"set", McpNumberMap("Key -> value.")}},
				   {"xml", "bones"}),
		 {},
		 false,
		 false,
		 [this](const json& args) {
			 const std::string xml = McpArgs::String(args, "xml");
			 const auto patterns = McpArgs::Strings(args, "bones");
			 const auto require = McpArgs::Strings(args, "require");
			 const auto exclude = McpArgs::Strings(args, "exclude");
			 const auto scale = McpArgs::FloatMap(args, "scale");
			 const auto set = McpArgs::FloatMap(args, "set");
			 if (scale.empty() && set.empty())
				 throw McpToolError("Give scale or set.");

			 // "key.*" stands for the three axes
			 auto expand = [](const std::map<std::string, float>& given) {
				 std::vector<std::pair<std::string, float>> keys;
				 for (auto& [key, value] : given) {
					 if (key.size() > 2 && key.compare(key.size() - 2, 2, ".*") == 0) {
						 const std::string base = key.substr(0, key.size() - 1);
						 for (const char* axis : {"x", "y", "z"})
							 keys.push_back({base + axis, value});
					 }
					 else {
						 keys.push_back({key, value});
					 }
				 }
				 return keys;
			 };
			 const auto scaleKeys = expand(scale);
			 const auto setKeys = expand(set);

			 std::vector<Physics::SmpJointInfo> targets;
			 for (auto& joint : scene.GetAllSmpJoints()) {
				 if (!StringsEqualInsens(joint.xml.c_str(), xml.c_str()))
					 continue;
				 if (!AnyGlob(patterns, joint.bodyA) || !AnyGlob(patterns, joint.bodyB))
					 continue;
				 if (!require.empty() && !AnyGlob(require, joint.bodyA) && !AnyGlob(require, joint.bodyB))
					 continue;
				 if (!exclude.empty() && (AnyGlob(exclude, joint.bodyA) || AnyGlob(exclude, joint.bodyB)))
					 continue;
				 targets.push_back(joint);
			 }
			 if (targets.empty())
				 throw McpToolError("No joint of " + xml + " matches the patterns.");

			 scene.BeginEdit(ActorScene::EditSmp, "MCP: " + std::to_string(targets.size()) + " joints", {}, {xml});
			 for (auto& joint : targets) {
				 for (auto& [key, factor] : scaleKeys) {
					 const float* value = joint.values.Find(key);
					 if (!value) {
						 scene.EndEdit();
						 throw McpToolError("SMP joints have no value '" + key + "'.");
					 }
					 if (*value != 0.0f)
						 scene.SetSmpJointValue(xml, joint.bodyA, joint.bodyB, key, *value * factor, false);
				 }
				 for (auto& [key, value] : setKeys)
					 scene.SetSmpJointValue(xml, joint.bodyA, joint.bodyB, key, value, false);
			 }
			 scene.EndEdit();
			 Changed();

			 McpToolResult result;
			 json list = json::array();
			 for (size_t i = 0; i < targets.size() && i < 200; i++)
				 list.push_back(targets[i].bodyA + " - " + targets[i].bodyB);
			 result.data["changed"] = targets.size();
			 result.data["joints"] = list;
			 return result;
		 }});
}
