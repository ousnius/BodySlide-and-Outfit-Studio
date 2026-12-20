/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

// The editing side of ActorScene: where saves go, the CBPC preset folder and tuning mode, the mirrored changes, undo,
// turning the body, the SMP values of the bones and joints, and the male SMP bodies.

#include "ActorScene.h"
#include "BodyPhysicsApp.h"
#include "SceneFiles.h"
#include "SceneView.h"
#include "SmpXmlEdit.h"
#include "files/GameDataStream.h"
#include "utils/ConfigurationManager.h"
#include "utils/PlatformUtil.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <fstream>
#include <sstream>

#include <wx/dir.h>
#include <wx/filename.h>
#include <wx/log.h>

using namespace nifly;

namespace BodyPhysics {

using namespace SceneFiles;

namespace {
std::string TrimmedText(const std::string& s) {
	const size_t start = s.find_first_not_of(" \t\r\n");
	if (start == std::string::npos)
		return {};
	const size_t end = s.find_last_not_of(" \t\r\n");
	return s.substr(start, end - start + 1);
}

// "max" and "min" swapped in a CBPC setting name, like Xmaxoffset and Xminoffset. Empty if it has neither.
std::string MinMaxPair(const std::string& key) {
	const std::string lower = Lower(key);
	for (auto [from, to] : {std::pair<const char*, const char*>{"max", "min"}, {"min", "max"}}) {
		const size_t pos = lower.find(from);
		if (pos == std::string::npos)
			continue;

		std::string pair = key;
		std::string replacement = to;
		if (std::isupper(static_cast<unsigned char>(key[pos])))
			replacement[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(replacement[0])));
		pair.replace(pos, 3, replacement);
		return pair;
	}
	return {};
}

// "Lower" and "Upper" swapped in an SMP joint limit, like linearLowerLimit.x and linearUpperLimit.x
std::string LowerUpperPair(const std::string& key) {
	for (auto [from, to] : {std::pair<const char*, const char*>{"Lower", "Upper"}, {"Upper", "Lower"}}) {
		const size_t pos = key.find(from);
		if (pos != std::string::npos) {
			std::string pair = key;
			pair.replace(pos, 5, to);
			return pair;
		}
	}
	return {};
}

// Where a change of one side's value goes on the other side, by how the two sides' values stand now: the same
// setting as it is when they're equal, the paired one (min for max) negated when it mirrors this one, the same
// setting negated when it's this one negated, and else the same setting as it is
struct MirrorTarget {
	std::string key;
	float sign = 1.0f;
};

MirrorTarget MirrorRule(const std::string& key, const std::string& pairKey, float left, float right, bool hasRightPair, float rightPair) {
	constexpr float eps = 1e-4f;
	if (std::fabs(left - right) < eps)
		return {key, 1.0f};
	if (hasRightPair && std::fabs(left + rightPair) < eps)
		return {pairKey, -1.0f};
	if (std::fabs(left + right) < eps)
		return {key, -1.0f};
	return {key, 1.0f};
}

float RoundStep(float value) {
	return std::round(value * 100.0f) / 100.0f;
}

// Sets "key = value" in the section of an ini-like text, keeping the line's comment
std::string SetIniValue(const std::string& text, const std::string& sectionName, const std::string& key, const std::string& value) {
	const std::string nl = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";

	std::vector<std::string> lines;
	{
		std::istringstream in(text);
		std::string line;
		while (std::getline(in, line)) {
			if (!line.empty() && line.back() == '\r')
				line.pop_back();
			lines.push_back(line);
		}
	}

	std::string section;
	int sectionLine = -1;
	bool done = false;
	for (size_t i = 0; i < lines.size() && !done; i++) {
		const std::string trimmed = TrimmedText(lines[i]);
		if (!trimmed.empty() && trimmed[0] == '[') {
			section = trimmed.substr(0, trimmed.find(']') + 1);
			if (section == sectionName)
				sectionLine = static_cast<int>(i);
			continue;
		}

		if (section != sectionName || trimmed.compare(0, key.size(), key) != 0)
			continue;

		const size_t equals = lines[i].find('=');
		if (equals == std::string::npos)
			continue;

		size_t valueStart = equals + 1;
		while (valueStart < lines[i].size() && (lines[i][valueStart] == ' ' || lines[i][valueStart] == '\t'))
			valueStart++;
		size_t valueEnd = valueStart;
		while (valueEnd < lines[i].size() && lines[i][valueEnd] != ' ' && lines[i][valueEnd] != '\t' && lines[i][valueEnd] != '#')
			valueEnd++;

		lines[i].replace(valueStart, valueEnd - valueStart, value);
		done = true;
	}

	if (!done) {
		if (sectionLine >= 0) {
			lines.insert(lines.begin() + sectionLine + 1, key + " = " + value);
		}
		else {
			lines.insert(lines.begin(), "");
			lines.insert(lines.begin(), key + " = " + value);
			lines.insert(lines.begin(), sectionName);
		}
	}

	std::string result;
	for (auto& line : lines)
		result += line + nl;
	return result;
}

const char* const cbpcOverrideName = "CBPConfig_zz_BodyPhysics.txt";
const char* const cbpcTuningName = "CBPConfig_zzz_BodyPhysicsTuning.txt";
constexpr int tuningRateFrames = 120;

bool IsIdentity(const MatTransform& t) {
	return t.translation.IsZero() && t.rotation.IsNearlyEqualTo(Matrix3()) && std::fabs(t.scale - 1.0f) < 1e-6f;
}
}

/* CBPC files */

std::vector<std::string> ActorScene::GetCbpcFolders() const {
	std::vector<std::string> folders{GetPluginFolder()};

	// Saves land in the overwrite folder, which Mod Organizer only shows the game once it starts again
	const std::string overwrite = GetOverwriteFolder();
	if (!overwrite.empty() && !IsSamePath(overwrite + "SKSE\\Plugins\\", GetPluginFolder()) && wxDirExists(wxString::FromUTF8(overwrite + "SKSE\\Plugins")))
		folders.push_back(overwrite + "SKSE\\Plugins\\");

	if (!cbpcPresetFolder.empty())
		folders.push_back(cbpcPresetFolder);
	return folders;
}

bool ActorScene::IsInCbpcPresetFolder(const std::string& fileName) const {
	if (IsCbpcPresetFile())
		return IsSamePath(fileName, cbpcPresetFolder);
	return IsInFolder(fileName, cbpcPresetFolder) || IsSamePath(fileName, cbpcCollisionPreset);
}

bool ActorScene::SetCbpcPresetFolder(const std::string& folder, std::string* errorOut) {
	std::string plugins;
	std::string collisionPreset;
	const bool isFile = !folder.empty() && wxFileExists(wxString::FromUTF8(folder));
	if (isFile) {
		// One file: a collision config goes over the actor's collision file, a physics config over the configs of its name
		const std::string name = Lower(FileNameOf(folder));
		if (name.rfind("cbpcollisionconfig", 0) == 0) {
			collisionPreset = folder;
			plugins = cbpcPresetFolder;
		}
		else if (name.rfind("cbpconfig", 0) == 0 || name.rfind("cbpcmasterconfig", 0) == 0) {
			plugins = folder;
		}
		else {
			if (errorOut)
				*errorOut = "That isn't a CBPC file (CBPConfig*, CBPCMasterConfig*, CBPCollisionConfig*): " + folder;
			return false;
		}
	}
	else if (!folder.empty()) {
		// A mod's folder has its files in SKSE\Plugins
		const wxString chosen = wxString::FromUTF8(folder);
		if (wxDirExists(chosen + "\\SKSE\\Plugins"))
			plugins = WithSeparator(std::string((chosen + "\\SKSE\\Plugins").ToUTF8().data()));
		else if (wxDirExists(chosen + "\\Plugins"))
			plugins = WithSeparator(std::string((chosen + "\\Plugins").ToUTF8().data()));
		else
			plugins = WithSeparator(folder);

		wxArrayString files;
		wxDir::GetAllFiles(wxString::FromUTF8(plugins), &files, "CBP*.*", wxDIR_FILES);
		if (files.empty()) {
			if (errorOut)
				*errorOut = "The folder has no CBPC files (CBPConfig*, CBPCMasterConfig*, CBPCollisionConfig*): " + plugins;
			return false;
		}
	}

	cbpcPresetFolder = plugins;
	cbpcCollisionPreset = collisionPreset;
	wxLogMessage("CBPC preset: %s%s",
				 plugins.empty() ? wxString("(none)") : wxString::FromUTF8(plugins),
				 collisionPreset.empty() ? wxString() : wxString(", collisions ") + wxString::FromUTF8(collisionPreset));

	// Nothing is loaded yet: the actor's loading reads it all
	if (!skeletonLoaded)
		return true;

	// Everything is read again with the folder over the game's files
	const bool wasRunning = cbpcRunning;
	StopCbpcSimulation();
	cbpcConfigLoaded = false;
	cbpcPhysicsModified = false;
	cbpcEditedSettings.clear();
	DropMixSources(false, true);
	ClearUndo();

	bool ok = EnsureCbpcConfig(errorOut);
	const std::string collisionFile = FindActorCollisionFile();
	if (!collisionFile.empty()) {
		std::string error;
		if (!LoadCollisionFile(collisionFile, error)) {
			ok = false;
			if (errorOut)
				*errorOut = error;
		}
	}

	if (wasRunning && ok)
		StartCbpc(errorOut);

	Refresh();
	NotifyPhysicsChanged();
	NotifyCollisionChanged();
	return ok;
}

std::string ActorScene::GetCbpcMirrorSection(const std::string& node) const {
	if (!cbpcConfigLoaded || node.empty())
		return {};

	std::vector<std::string> names;
	for (auto& [configNode, section] : cbpcConfig.configMap)
		names.push_back(configNode);

	std::vector<std::pair<std::string, std::string>> pairs;
	std::vector<std::string> singles;
	AnimInfo::MatchSymmetricBoneNames(names, pairs, singles);

	const std::string section = GetCbpcSection(node);
	for (auto& [first, second] : pairs) {
		std::string other;
		if (StringsEqualInsens(first.c_str(), node.c_str()))
			other = second;
		else if (StringsEqualInsens(second.c_str(), node.c_str()))
			other = first;
		else
			continue;

		const std::string otherSection = GetCbpcSection(other);
		return otherSection == section ? std::string() : otherSection;
	}
	return {};
}

std::vector<std::string> ActorScene::GetActorCbpcSections() const {
	std::vector<std::string> sections;
	for (auto& [node, mapped] : cbpcConfig.configMap) {
		const std::string section = GetCbpcSection(node);
		if (!section.empty() && std::find(sections.begin(), sections.end(), section) == sections.end())
			sections.push_back(section);
	}
	std::sort(sections.begin(), sections.end());
	return sections;
}

std::string ActorScene::GetCbpcSettingSource(const std::string& section, const std::string& key) const {
	auto it = cbpcConfig.valueSources.find({section, key});
	return it == cbpcConfig.valueSources.end() ? std::string() : it->second;
}

std::string ActorScene::GetCbpcPhysicsSourceFile() const {
	if (!cbpcConfigLoaded)
		return {};

	std::set<std::string> files;
	for (auto& section : GetActorCbpcSections()) {
		auto c100 = cbpcConfig.config100.find(section);
		if (c100 == cbpcConfig.config100.end())
			continue;

		for (auto& [key, value] : c100->second) {
			// A setting at CBPC's default gives the body nothing, wherever it was set
			float value0 = value;
			float value100 = value;
			GetCbpcSetting(section, key, value0, value100);
			float defaultValue = 0.0f;
			if (CBPC::PhysicsConfig::GetDefault(key, defaultValue) && value0 == defaultValue && value100 == defaultValue)
				continue;

			auto source = cbpcConfig.valueSources.find({section, key});
			if (source != cbpcConfig.valueSources.end())
				files.insert(source->second);
		}
	}

	// The master configs map the bones and give no values
	return files.size() == 1 ? *files.begin() : std::string();
}

void ActorScene::ChangeCbpcSetting(const std::string& section, const std::string& key, int weights, float change, const std::string& mirrorSection) {
	float value0 = 0.0f;
	float value100 = 0.0f;
	if (!GetCbpcSetting(section, key, value0, value100))
		return;

	auto apply = [this, weights](const std::string& s, const std::string& k, float c) {
		float v0 = 0.0f;
		float v100 = 0.0f;
		if (!GetCbpcSetting(s, k, v0, v100))
			return;

		// The changes go in steps of a hundredth, which keeps the values round
		if (weights & 1)
			cbpcConfig.config0[s][k] = RoundStep(v0 + c);
		if (weights & 2)
			cbpcConfig.config100[s][k] = RoundStep(v100 + c);

		cbpcEditedSettings.insert({s, k});
	};

	// Where the other side's change goes is decided before anything changes
	MirrorTarget target;
	bool mirror = !mirrorSection.empty() && mirrorSection != section;
	if (mirror) {
		const bool use100 = (weights & 2) != 0;
		float right0 = 0.0f;
		float right100 = 0.0f;
		mirror = GetCbpcSetting(mirrorSection, key, right0, right100);

		const std::string pairKey = MinMaxPair(key);
		float pair0 = 0.0f;
		float pair100 = 0.0f;
		const bool hasPair = !pairKey.empty() && GetCbpcSetting(mirrorSection, pairKey, pair0, pair100);
		target = MirrorRule(key, pairKey, use100 ? value100 : value0, use100 ? right100 : right0, hasPair, use100 ? pair100 : pair0);
	}

	apply(section, key, change);
	if (mirror)
		apply(mirrorSection, target.key, change * target.sign);

	cbpcPhysicsModified = true;

	// The nodes of the sections take the new values right away
	if (cbpc)
		cbpc->RefreshParams();
}

void ActorScene::SetCbpcSetting(const std::string& section, const std::string& key, int weights, float value, const std::string& mirrorSection) {
	float value0 = 0.0f;
	float value100 = 0.0f;
	if (!GetCbpcSetting(section, key, value0, value100))
		return;

	// The other side changes by as much, the mirrored way
	if (!mirrorSection.empty() && mirrorSection != section) {
		const float current = (weights & 2) ? value100 : value0;
		const float change = value - current;
		ChangeCbpcSetting(section, key, weights, change, mirrorSection);
	}

	if (weights & 1)
		cbpcConfig.config0[section][key] = value;
	if (weights & 2)
		cbpcConfig.config100[section][key] = value;

	cbpcEditedSettings.insert({section, key});
	cbpcPhysicsModified = true;

	if (cbpc)
		cbpc->RefreshParams();
}

bool ActorScene::GetCbpcSettingMirror(const std::string& section, const std::string& mirrorSection, const std::string& key, int weightBit, std::string& otherKey, float& sign) const {
	if (mirrorSection.empty() || mirrorSection == section)
		return false;

	float left0 = 0.0f;
	float left100 = 0.0f;
	float right0 = 0.0f;
	float right100 = 0.0f;
	if (!GetCbpcSetting(section, key, left0, left100) || !GetCbpcSetting(mirrorSection, key, right0, right100))
		return false;

	const bool use100 = weightBit == 2;
	const std::string pairKey = MinMaxPair(key);
	float pair0 = 0.0f;
	float pair100 = 0.0f;
	const bool hasPair = !pairKey.empty() && GetCbpcSetting(mirrorSection, pairKey, pair0, pair100);
	const MirrorTarget target = MirrorRule(key, pairKey, use100 ? left100 : left0, use100 ? right100 : right0, hasPair, use100 ? pair100 : pair0);
	otherKey = target.key;
	sign = target.sign;
	return true;
}

std::string ActorScene::GetCbpcOverrideFile() const {
	// CBPC reads the files in the folder's order, by name, and the last value read wins
	return std::string("SKSE\\Plugins\\") + cbpcOverrideName;
}

bool ActorScene::SaveCbpcPhysicsAs(const std::string& fileName, std::string& errorOut) {
	if (!cbpcConfigLoaded) {
		errorOut = "The CBPC configs aren't read.";
		return false;
	}

	return WriteTextFile(fileName, cbpcConfig.ToBounceText(GetActorCbpcSections(), cbpcEditedSettings), errorOut);
}

bool ActorScene::IsCbpcTuningMode() const {
	return cbpcConfigLoaded && (cbpcConfig.tuningMode > 0 || cbpcConfig.GetTuningRate() > 0);
}

bool ActorScene::SetCbpcTuningMode(bool on, std::string& errorOut) {
	if (!EnsureCbpcConfig(&errorOut))
		return false;

	// TuningMode in CBPC's own master config, for the collision configs
	std::string masterPath;
	for (auto& [name, path] : cbpcConfig.filePaths)
		if (Lower(name) == "cbpcmasterconfig.txt")
			masterPath = path;

	std::string master;
	if (masterPath.empty() || !ReadTextFile(masterPath, master)) {
		errorOut = "CBPC's CBPCMasterConfig.txt wasn't found in SKSE\\Plugins.";
		return false;
	}

	if (!WriteTextFile(GetNewFilePath("SKSE\\Plugins\\CBPCMasterConfig.txt"), SetIniValue(master, "[Settings]", "TuningMode", on ? "1" : "0"), errorOut))
		return false;

	// Tuning.rate, for the bounce configs, in a file read after the others
	const std::string rate = on ? std::to_string(tuningRateFrames) : "0";
	const std::string tuning = "# BodyPhysics' tuning mode: CBPC reads its CBPConfig files again every this many frames, 0 for never.\n"
							   "Tuning.rate " + rate + "\n";
	if (!WriteTextFile(GetNewFilePath(std::string("SKSE\\Plugins\\") + cbpcTuningName), tuning, errorOut))
		return false;

	cbpcConfig.tuningMode = on ? 1 : 0;
	cbpcConfig.config100["Tuning"]["rate"] = on ? static_cast<float>(tuningRateFrames) : 0.0f;
	cbpcConfig.config0["Tuning"]["rate"] = cbpcConfig.config100["Tuning"]["rate"];
	NotifyPhysicsChanged();
	return true;
}

/* Collision saves */

std::string ActorScene::MakeActorCollisionText(int priority) const {
	if (!collision)
		return {};

	const std::string text = collision->ToText();
	const std::string nl = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
	const std::string conditions = IsFemale() ? "IsFemale()" : "NOT IsFemale()";

	std::vector<std::string> lines;
	{
		std::istringstream in(text);
		std::string line;
		while (std::getline(in, line)) {
			if (!line.empty() && line.back() == '\r')
				line.pop_back();
			lines.push_back(line);
		}
	}

	static const char* const knownSections[] = {"[Options]", "[ExtraOptions]", "[AffectedNodes]", "[ColliderNodes]", "[PlayerNodes]"};
	bool hasOptions = false;
	bool firstNodeDone = false;
	for (auto& line : lines) {
		std::string trimmed = TrimmedText(line.substr(0, line.find('#')));
		if (trimmed.empty() || trimmed[0] != '[')
			continue;

		const std::string section = trimmed.substr(0, trimmed.find(']') + 1);
		bool known = false;
		for (auto name : knownSections)
			if (section == name)
				known = true;

		if (section == "[Options]")
			hasOptions = true;

		// A file for some actors starts the nodes' scale weight at 0 instead of the general file's 1, so the first node
		// says 1, which the ones after it keep
		if (!known && !firstNodeDone) {
			firstNodeDone = true;
			if (trimmed.find(':') == std::string::npos) {
				const size_t close = line.find(']');
				if (close != std::string::npos)
					line.insert(close + 1, ":1");
			}
		}
	}

	std::string result;
	for (auto& line : lines)
		result += line + nl;

	if (hasOptions) {
		result = SetIniValue(result, "[Options]", "Conditions", conditions);
		result = SetIniValue(result, "[Options]", "Priority", std::to_string(priority));
	}
	else {
		result = "[Options]" + nl + "Conditions = " + conditions + nl + "Priority = " + std::to_string(priority) + nl + nl + result;
	}
	return result;
}

/* Bones */

void ActorScene::PickBone(const std::string& markerName, bool add) {
	const std::string smpPrefix = "smp:";
	if (markerName.compare(0, smpPrefix.size(), smpPrefix) == 0) {
		const std::string rest = markerName.substr(smpPrefix.size());
		const size_t bar = rest.find('|');
		if (bar == std::string::npos)
			return;

		if (add)
			ToggleSmpBone(rest.substr(0, bar), rest.substr(bar + 1));
		else
			SelectSmpBone(rest.substr(0, bar), rest.substr(bar + 1));
		if (onSmpBonePicked)
			onSmpBonePicked();
		return;
	}

	if (add)
		ToggleBone(markerName);
	else
		SelectBone(markerName);
	if (onCbpcBonePicked)
		onCbpcBonePicked();
}

bool ActorScene::IsMarkerSelected(const std::string& markerName) const {
	const std::string smpPrefix = "smp:";
	if (markerName.compare(0, smpPrefix.size(), smpPrefix) == 0) {
		for (auto& [xml, bone] : GetSelectedSmpBones())
			if (markerName == smpPrefix + xml + "|" + bone)
				return true;
		return false;
	}

	for (auto& bone : GetSelectedBones())
		if (StringsEqualInsens(markerName.c_str(), bone.c_str()))
			return true;
	return false;
}

std::vector<std::string> ActorScene::GetSelectedBones() const {
	std::vector<std::string> bones;
	if (!selectedBone.empty())
		bones.push_back(selectedBone);
	bones.insert(bones.end(), moreBones.begin(), moreBones.end());
	return bones;
}

void ActorScene::ToggleBone(const std::string& name) {
	if (name.empty())
		return;

	if (selectedBone.empty()) {
		SelectBone(name);
		return;
	}

	auto same = [&name](const std::string& other) { return StringsEqualInsens(other.c_str(), name.c_str()); };
	if (same(selectedBone)) {
		// The next one picked becomes the first
		std::vector<std::string> rest = moreBones;
		SelectBone(rest.empty() ? std::string() : rest.front());
		if (rest.size() > 1)
			moreBones.assign(rest.begin() + 1, rest.end());
	}
	else {
		auto it = std::find_if(moreBones.begin(), moreBones.end(), same);
		if (it != moreBones.end())
			moreBones.erase(it);
		else
			moreBones.push_back(name);
	}

	UpdateCollisionShapes();
	if (view)
		view->Render();
	NotifyCollisionChanged();
}

float ActorScene::GetBoneSkinWeight(const std::string& bone) const {
	if (!skeletonLoaded || bone.empty())
		return 0.0f;

	// The bone and the bones below it, which follow it
	std::set<std::string> moved;
	std::vector<const AnimBone*> pending;
	if (const AnimBone* root = const_cast<AnimSkeleton&>(skeleton).GetBonePtr(bone))
		pending.push_back(root);
	else
		moved.insert(bone);

	while (!pending.empty()) {
		const AnimBone* b = pending.back();
		pending.pop_back();
		moved.insert(b->boneName);
		for (const AnimBone* child : b->children)
			pending.push_back(child);
	}

	float best = 0.0f;
	for (Part* part : AllParts()) {
		if (!part->anim || !part->visible || part->kind == PartKind::SmpObject)
			continue;

		for (auto& [shapeName, skin] : part->anim->shapeSkinning) {
			std::unordered_map<uint16_t, float> sums;
			for (auto& [boneName, boneId] : skin.boneNames) {
				if (!moved.count(boneName))
					continue;

				auto weights = skin.boneWeights.find(boneId);
				if (weights == skin.boneWeights.end())
					continue;

				for (auto& [vertex, vertexWeight] : weights->second.weights)
					sums[vertex] += vertexWeight;
			}

			for (auto& [vertex, sum] : sums)
				best = std::max(best, sum);
		}
	}

	return std::min(best, 1.0f);
}

/* Undo */

void ActorScene::CaptureEditState(const EditEntry& entry, EditState& state) const {
	if ((entry.scope & EditCollision) && collision) {
		state.collision = std::make_unique<CBPC::CollisionFile>(*collision);
		// With presets added, the mix is made from their files, which take every change too
		for (auto& set : collisionSets)
			state.collisionSets.emplace_back(*set.file, set.nodesOn);
	}

	if (entry.scope & EditCbpcPhysics) {
		for (auto& section : entry.cbpcSections) {
			auto c100 = cbpcConfig.config100.find(section);
			auto c0 = cbpcConfig.config0.find(section);
			state.cbpcSections[section] = {c100 != cbpcConfig.config100.end() ? c100->second : CBPC::ConfigEntry(),
										   c0 != cbpcConfig.config0.end() ? c0->second : CBPC::ConfigEntry()};
		}
		state.cbpcEdited = cbpcEditedSettings;
		state.cbpcModified = cbpcPhysicsModified;
		state.sectionSources = physicsSectionSources;
		state.installedSections = installedSections;
	}

	if (entry.scope & EditSmp)
		for (auto& xml : entry.smpXmls)
			if (const SmpXmlDoc* doc = FindSmpXml(xml))
				state.smpTexts[xml] = doc->text;
}

bool ActorScene::SameEditState(const EditEntry& entry, const EditState& a, const EditState& b) const {
	if (entry.scope & EditCollision) {
		if ((a.collision == nullptr) != (b.collision == nullptr))
			return false;
		if (a.collision && a.collision->ToText() != b.collision->ToText())
			return false;
		if (a.collisionSets.size() != b.collisionSets.size())
			return false;
		for (size_t i = 0; i < a.collisionSets.size(); i++)
			if (a.collisionSets[i].second != b.collisionSets[i].second || a.collisionSets[i].first.ToText() != b.collisionSets[i].first.ToText())
				return false;
	}

	if ((entry.scope & EditCbpcPhysics) && (a.cbpcSections != b.cbpcSections || a.sectionSources != b.sectionSources))
		return false;

	if ((entry.scope & EditSmp) && a.smpTexts != b.smpTexts)
		return false;

	return true;
}

void ActorScene::RestoreEditState(const EditEntry& entry, const EditState& state) {
	if ((entry.scope & EditCollision) && state.collision && collision) {
		hiddenShapes.clear();
		multiSelection.clear();
		if (!collisionSets.empty() && state.collisionSets.size() == collisionSets.size()) {
			for (size_t i = 0; i < collisionSets.size(); i++) {
				*collisionSets[i].file = state.collisionSets[i].first;
				collisionSets[i].nodesOn = state.collisionSets[i].second;
			}
			RebuildCollisionMix();
		}
		else {
			*collision = *state.collision;
			// The selection may be of a node or shape the file as it was doesn't have
			auto& restored = collision->GetNodes();
			if (selNode >= static_cast<int>(restored.size()) || (selNode >= 0 && selShape >= static_cast<int>(restored[selNode].shapes.size()))) {
				selNode = -1;
				selShape = -1;
			}
			multiSelection.clear();
			RebuildMirrorNodes();
			if (cbpc)
				cbpc->SetCollisions(collision.get());
		}
		UpdateCollisionShapes();
		NotifyCollisionChanged();
		if (onPresetsChanged)
			onPresetsChanged();
	}

	if (entry.scope & EditCbpcPhysics) {
		for (auto& [section, values] : state.cbpcSections) {
			cbpcConfig.config100[section] = values.first;
			cbpcConfig.config0[section] = values.second;
		}
		cbpcEditedSettings = state.cbpcEdited;
		cbpcPhysicsModified = state.cbpcModified;
		physicsSectionSources = state.sectionSources;
		installedSections = state.installedSections;
		if (cbpc)
			cbpc->RefreshParams();
		if (onPresetsChanged)
			onPresetsChanged();
	}

	if (entry.scope & EditSmp) {
		for (auto& [xml, text] : state.smpTexts)
			if (SmpXmlDoc* doc = FindSmpXml(xml))
				doc->text = text;

		// The world is built again from the texts
		InvalidateSmp();
	}

	Refresh();
	NotifyPhysicsChanged();
}

void ActorScene::BeginEdit(int scope, const std::string& label, const std::vector<std::string>& sections, const std::vector<std::string>& xmls) {
	if (pendingEdit)
		EndEdit();

	pendingEdit = std::make_unique<EditEntry>();
	pendingEdit->scope = scope;
	pendingEdit->label = label;
	pendingEdit->cbpcSections = sections;
	pendingEdit->smpXmls = xmls;
	CaptureEditState(*pendingEdit, pendingEdit->before);
}

void ActorScene::EndEdit() {
	if (!pendingEdit)
		return;

	auto entry = std::move(pendingEdit);
	CaptureEditState(*entry, entry->after);

	// A change the running world couldn't take: built again now that it's done
	if (smpRebuildAfterEdit) {
		smpRebuildAfterEdit = false;
		InvalidateSmp();
		Refresh();
	}

	if (SameEditState(*entry, entry->before, entry->after))
		return;

	undoStack.push_back(std::move(entry));
	if (undoStack.size() > 200)
		undoStack.erase(undoStack.begin());
	redoStack.clear();
	NotifyUndoChanged();
}

std::string ActorScene::GetUndoLabel() const {
	return undoStack.empty() ? std::string() : undoStack.back()->label;
}

std::string ActorScene::GetRedoLabel() const {
	return redoStack.empty() ? std::string() : redoStack.back()->label;
}

bool ActorScene::Undo() {
	EndEdit();
	if (undoStack.empty())
		return false;

	auto entry = std::move(undoStack.back());
	undoStack.pop_back();
	RestoreEditState(*entry, entry->before);
	redoStack.push_back(std::move(entry));
	NotifyUndoChanged();
	return true;
}

bool ActorScene::Redo() {
	EndEdit();
	if (redoStack.empty())
		return false;

	auto entry = std::move(redoStack.back());
	redoStack.pop_back();
	RestoreEditState(*entry, entry->after);
	undoStack.push_back(std::move(entry));
	NotifyUndoChanged();
	return true;
}

void ActorScene::ClearUndo() {
	pendingEdit.reset();
	if (undoStack.empty() && redoStack.empty())
		return;

	undoStack.clear();
	redoStack.clear();
	NotifyUndoChanged();
}

void ActorScene::ClearUndo(int scope) {
	// A change of several scopes goes as a whole, and with it the other changes of its scopes: what stays must
	// not be of a state from before one that's gone
	for (bool wider = true; wider;) {
		wider = false;
		for (auto* stack : {&undoStack, &redoStack})
			for (auto& entry : *stack)
				if ((entry->scope & scope) && (entry->scope | scope) != scope) {
					scope |= entry->scope;
					wider = true;
				}
	}

	if (pendingEdit && (pendingEdit->scope & scope))
		pendingEdit.reset();

	auto drop = [scope](std::vector<std::unique_ptr<EditEntry>>& stack) {
		const size_t before = stack.size();
		stack.erase(std::remove_if(stack.begin(), stack.end(), [scope](const std::unique_ptr<EditEntry>& entry) { return (entry->scope & scope) != 0; }), stack.end());
		return stack.size() != before;
	};
	const bool undone = drop(undoStack);
	const bool redone = drop(redoStack);
	if (undone || redone)
		NotifyUndoChanged();
}

void ActorScene::NotifyUndoChanged() {
	if (onUndoChanged)
		onUndoChanged();
}

/* Turning and moving the body */

bool ActorScene::IsBodyMoved() const {
	return !IsIdentity(bodyTransform);
}

void ActorScene::ApplyBodyTransform() {
	if (!skeletonLoaded || IsIdentity(bodyTransform))
		return;

	std::vector<std::string> names;
	skeleton.GetBoneNames(names);
	for (auto& name : names)
		if (AnimBone* bone = skeleton.GetBonePtr(name))
			bone->xformPoseToGlobal = bodyTransform.ComposeTransforms(bone->xformPoseToGlobal);
}

void ActorScene::TurnBody(float yawDegrees, float pitchDegrees, const Vector3& pitchAxis) {
	if (!skeletonLoaded)
		return;

	// Around the hips as they are now
	if (AnimBone* pelvis = skeleton.GetBonePtr("NPC Pelvis [Pelv]"))
		bodyPivot = pelvis->xformToGlobal.translation;
	else
		bodyPivot = Vector3(0.0f, 0.0f, 65.0f);

	const Vector3 pivot = bodyTransform.ApplyTransform(bodyPivot);

	constexpr float degToRad = 3.14159265f / 180.0f;
	Vector3 axis = pitchAxis;
	if (axis.length() > 1e-6f)
		axis.Normalize();
	const Matrix3 rotation = RotVecToMat(Vector3(0.0f, 0.0f, 1.0f) * (yawDegrees * degToRad)) * RotVecToMat(axis * (pitchDegrees * degToRad));

	bodyTransform.rotation = rotation * bodyTransform.rotation;
	bodyTransform.translation = pivot + rotation * (bodyTransform.translation - pivot);

	ApplySkeletonPose();
	if (!IsPumping())
		Refresh();
	if (onBodyTransformChanged)
		onBodyTransformChanged();
}

void ActorScene::MoveBody(const Vector3& offset) {
	if (!skeletonLoaded)
		return;

	bodyTransform.translation += offset;
	ApplySkeletonPose();
	// A running simulation draws its next frame soon anyway, and a mouse sends far more moves than frames
	if (!IsPumping())
		Refresh();
}

void ActorScene::ResetBodyTransform() {
	bodyTransform = MatTransform();

	// A jump back, not a movement the physics should swing from
	JumpSkeleton();
	if (onBodyTransformChanged)
		onBodyTransformChanged();
}

/* SMP bones */

ActorScene::SmpXmlDoc* ActorScene::FindSmpXml(const std::string& xml) {
	std::string key = Lower(xml);
	std::replace(key.begin(), key.end(), '/', '\\');
	auto it = smpXmls.find(key);
	return it == smpXmls.end() ? nullptr : &it->second;
}

ActorScene::SmpXmlDoc* ActorScene::LoadSmpXml(const std::string& xmlPath, const std::string& nifPath, bool bodyLink) {
	if (SmpXmlDoc* doc = FindSmpXml(xmlPath))
		return doc;

	std::string relPath = xmlPath;
	std::replace(relPath.begin(), relPath.end(), '/', '\\');

	SmpXmlDoc doc;
	doc.path = relPath;

	// The preset's XML takes the place of the load order's; else a copy saved to the overwrite folder is what the game
	// reads once Mod Organizer starts it again
	const std::string presetFile = FindSmpPresetFile(relPath, bodyLink);
	const std::string overwrite = GetOverwriteFolder();
	if (!presetFile.empty() && ReadTextFile(presetFile, doc.text)) {
		doc.sourceFile = presetFile;
		doc.fromPreset = true;
		wxLogMessage("HDT-SMP: %s from the preset: %s", wxString::FromUTF8(relPath), wxString::FromUTF8(presetFile));
	}
	else if (!overwrite.empty() && ReadTextFile(overwrite + DataRelativePath(relPath), doc.text)) {
		doc.sourceFile = overwrite + DataRelativePath(relPath);
	}
	else {
		auto stream = GameDataStream::OpenPhysicsXml(xmlPath, nifPath);
		if (!stream)
			return nullptr;

		std::ostringstream content;
		content << stream->rdbuf();
		doc.text = content.str();

		const std::string loose = WithSeparator(Config["GameDataPath"]) + DataRelativePath(relPath);
		doc.sourceFile = wxFileExists(wxString::FromUTF8(loose)) ? loose : relPath + " (in an archive)";
	}

	doc.original = doc.text;
	std::string key = Lower(relPath);
	return &(smpXmls[key] = std::move(doc));
}

const Physics::SmpBoneInfo* ActorScene::FindSmpBone(const std::string& xml, const std::string& bone) const {
	for (auto& info : smpBones)
		if (StringsEqualInsens(info.xml.c_str(), xml.c_str()) && info.name == bone)
			return &info;
	return nullptr;
}

std::vector<Physics::SmpJointInfo> ActorScene::GetSmpJoints(const std::string& xml, const std::string& bone) const {
	std::vector<Physics::SmpJointInfo> joints;
	for (auto& joint : smpJoints)
		if (StringsEqualInsens(joint.xml.c_str(), xml.c_str()) && (joint.bodyA == bone || joint.bodyB == bone))
			joints.push_back(joint);
	return joints;
}

const Physics::SmpJointInfo* ActorScene::FindSmpJoint(const std::string& xml, const std::string& bodyA, const std::string& bodyB) const {
	for (auto& joint : smpJoints)
		if (StringsEqualInsens(joint.xml.c_str(), xml.c_str()) && joint.bodyA == bodyA && joint.bodyB == bodyB)
			return &joint;
	return nullptr;
}

void ActorScene::SelectSmpBone(const std::string& xml, const std::string& bone) {
	SetSelectedSmpBones(bone.empty() ? std::vector<std::pair<std::string, std::string>>() : std::vector<std::pair<std::string, std::string>>{{xml, bone}});
}

std::vector<std::pair<std::string, std::string>> ActorScene::GetSelectedSmpBones() const {
	std::vector<std::pair<std::string, std::string>> bones;
	if (!selectedSmpBone.empty())
		bones.emplace_back(selectedSmpXml, selectedSmpBone);
	bones.insert(bones.end(), moreSmpBones.begin(), moreSmpBones.end());
	return bones;
}

void ActorScene::SetSelectedSmpBones(const std::vector<std::pair<std::string, std::string>>& bones) {
	std::vector<std::pair<std::string, std::string>> unique;
	for (auto& picked : bones)
		if (!picked.second.empty() && std::find(unique.begin(), unique.end(), picked) == unique.end())
			unique.push_back(picked);

	selectedSmpXml = unique.empty() ? std::string() : unique.front().first;
	selectedSmpBone = unique.empty() ? std::string() : unique.front().second;
	moreSmpBones.assign(unique.size() > 1 ? unique.begin() + 1 : unique.end(), unique.end());

	UpdateCollisionShapes();
	if (view)
		view->Render();
	NotifyPhysicsChanged();
}

void ActorScene::ToggleSmpBone(const std::string& xml, const std::string& bone) {
	auto bones = GetSelectedSmpBones();
	const std::pair<std::string, std::string> picked{xml, bone};
	auto it = std::find(bones.begin(), bones.end(), picked);
	if (it != bones.end())
		bones.erase(it);
	else
		bones.push_back(picked);
	SetSelectedSmpBones(bones);
}

bool ActorScene::GetSmpBoneMirror(const std::string& xml, const std::string& bone, const std::string& key, std::string& otherBone, std::string& otherKey, float& sign) const {
	const Physics::SmpBoneInfo* info = FindSmpBone(xml, bone);
	const float* left = info ? info->values.Find(key) : nullptr;
	if (!left)
		return false;

	otherBone = GetSmpMirrorBone(xml, bone);
	const Physics::SmpBoneInfo* otherInfo = otherBone.empty() ? nullptr : FindSmpBone(xml, otherBone);
	const float* right = otherInfo ? otherInfo->values.Find(key) : nullptr;
	if (!right || otherInfo == info)
		return false;

	const MirrorTarget target = MirrorRule(key, std::string(), *left, *right, false, 0.0f);
	otherKey = target.key;
	sign = target.sign;
	return true;
}

bool ActorScene::GetSmpJointMirror(const std::string& xml,
								   const std::string& bodyA,
								   const std::string& bodyB,
								   const std::string& key,
								   std::string& otherA,
								   std::string& otherB,
								   std::string& otherKey,
								   float& sign) const {
	const Physics::SmpJointInfo* info = FindSmpJoint(xml, bodyA, bodyB);
	const float* left = info ? info->values.Find(key) : nullptr;
	if (!left)
		return false;

	// The joint between the bones of the other side
	otherA = GetSmpMirrorBone(xml, bodyA);
	otherB = GetSmpMirrorBone(xml, bodyB);
	if (otherA.empty())
		otherA = bodyA;
	if (otherB.empty())
		otherB = bodyB;

	const Physics::SmpJointInfo* otherInfo = FindSmpJoint(xml, otherA, otherB);
	if (!otherInfo || otherInfo == info)
		return false;

	const std::string pairKey = LowerUpperPair(key);
	const float* right = otherInfo->values.Find(key);
	const float* rightPair = pairKey.empty() ? nullptr : otherInfo->values.Find(pairKey);
	if (!right)
		return false;

	const MirrorTarget target = MirrorRule(key, pairKey, *left, *right, rightPair != nullptr, rightPair ? *rightPair : 0.0f);
	otherKey = target.key;
	sign = target.sign;
	return true;
}

std::string ActorScene::GetSmpMirrorBone(const std::string& xml, const std::string& bone) const {
	// The bones and joint ends of the XML
	std::vector<std::string> names;
	auto add = [&names](const std::string& name) {
		if (std::find(names.begin(), names.end(), name) == names.end())
			names.push_back(name);
	};
	for (auto& info : smpBones)
		if (StringsEqualInsens(info.xml.c_str(), xml.c_str()))
			add(info.name);
	for (auto& joint : smpJoints) {
		if (StringsEqualInsens(joint.xml.c_str(), xml.c_str())) {
			add(joint.bodyA);
			add(joint.bodyB);
		}
	}

	std::vector<std::pair<std::string, std::string>> pairs;
	std::vector<std::string> singles;
	AnimInfo::MatchSymmetricBoneNames(names, pairs, singles);
	for (auto& [first, second] : pairs) {
		if (first == bone)
			return second;
		if (second == bone)
			return first;
	}
	return {};
}

void ActorScene::ApplySmpBoneValue(const std::string& xml, const std::string& bone, const std::string& key, float value) {
	Physics::SmpBoneInfo* info = nullptr;
	for (auto& candidate : smpBones)
		if (StringsEqualInsens(candidate.xml.c_str(), xml.c_str()) && candidate.name == bone)
			info = &candidate;
	if (!info)
		return;

	float* target = info->values.Find(key);
	if (!target)
		return;

	// Values the physics can't take
	if (key == "mass" || key.rfind("inertia", 0) == 0 || key == "margin-multiplier" || key == "wind-factor" || key == "rollingFriction" || key == "friction" ||
		key == "restitution")
		value = std::max(value, 0.0f);
	if (key == "linearDamping" || key == "angularDamping" || key == "gravity-factor")
		value = std::clamp(value, 0.0f, 1.0f);

	*target = value;
	info->dynamic = info->values.mass > 0.0f;

	if (SmpXmlDoc* doc = FindSmpXml(info->xml))
		SmpXmlEdit::SetBoneValue(doc->text, bone, key, info->values);

	if (smp && !smp->SetBoneValue(info->xml, bone, key, value)) {
		if (pendingEdit)
			smpRebuildAfterEdit = true;
		else
			InvalidateSmp();
	}
}

void ActorScene::ApplySmpJointValue(const std::string& xml, const std::string& bodyA, const std::string& bodyB, const std::string& key, float value) {
	Physics::SmpJointInfo* info = nullptr;
	for (auto& candidate : smpJoints)
		if (StringsEqualInsens(candidate.xml.c_str(), xml.c_str()) && candidate.bodyA == bodyA && candidate.bodyB == bodyB)
			info = &candidate;
	if (!info)
		return;

	float* target = info->values.Find(key);
	if (!target)
		return;

	if (key.rfind("linearStiffness", 0) == 0 || key.rfind("angularStiffness", 0) == 0 || key.rfind("linearDamping", 0) == 0 ||
		key.rfind("angularDamping", 0) == 0 || key.rfind("linearBounce", 0) == 0 || key.rfind("angularBounce", 0) == 0)
		value = std::max(value, 0.0f);

	*target = value;

	if (SmpXmlDoc* doc = FindSmpXml(info->xml))
		SmpXmlEdit::SetJointValue(doc->text, bodyA, bodyB, key, info->values);

	if (smp)
		smp->SetJointValue(info->xml, bodyA, bodyB, key, value);
}

void ActorScene::ChangeSmpBoneValue(const std::string& xml, const std::string& bone, const std::string& key, float change, bool mirror) {
	const Physics::SmpBoneInfo* info = FindSmpBone(xml, bone);
	if (!info)
		return;

	const float* current = info->values.Find(key);
	if (!current)
		return;
	const float left = *current;

	if (mirror) {
		const std::string other = GetSmpMirrorBone(xml, bone);
		if (const Physics::SmpBoneInfo* otherInfo = other.empty() ? nullptr : FindSmpBone(xml, other)) {
			const float right = *otherInfo->values.Find(key);
			const MirrorTarget target = MirrorRule(key, std::string(), left, right, false, 0.0f);
			ApplySmpBoneValue(xml, other, target.key, RoundStep(right + change * target.sign));
		}
	}

	ApplySmpBoneValue(xml, bone, key, RoundStep(left + change));
}

void ActorScene::SetSmpBoneValue(const std::string& xml, const std::string& bone, const std::string& key, float value, bool mirror) {
	const Physics::SmpBoneInfo* info = FindSmpBone(xml, bone);
	if (!info || !info->values.Find(key))
		return;

	const float change = value - *info->values.Find(key);
	if (mirror)
		ChangeSmpBoneValue(xml, bone, key, change, true);
	ApplySmpBoneValue(xml, bone, key, value);
}

void ActorScene::ChangeSmpJointValue(const std::string& xml, const std::string& bodyA, const std::string& bodyB, const std::string& key, float change, bool mirror) {
	const Physics::SmpJointInfo* info = FindSmpJoint(xml, bodyA, bodyB);
	if (!info)
		return;

	const float* current = info->values.Find(key);
	if (!current)
		return;
	const float left = *current;

	if (mirror) {
		// The joint between the bones of the other side
		std::string otherA = GetSmpMirrorBone(xml, bodyA);
		std::string otherB = GetSmpMirrorBone(xml, bodyB);
		if (otherA.empty())
			otherA = bodyA;
		if (otherB.empty())
			otherB = bodyB;

		const Physics::SmpJointInfo* otherInfo = FindSmpJoint(xml, otherA, otherB);
		if (otherInfo && otherInfo != info) {
			const std::string pairKey = LowerUpperPair(key);
			const float right = *otherInfo->values.Find(key);
			const float* rightPair = pairKey.empty() ? nullptr : otherInfo->values.Find(pairKey);
			const MirrorTarget target = MirrorRule(key, pairKey, left, right, rightPair != nullptr, rightPair ? *rightPair : 0.0f);
			const float targetValue = *otherInfo->values.Find(target.key);
			ApplySmpJointValue(xml, otherA, otherB, target.key, RoundStep(targetValue + change * target.sign));
		}
	}

	ApplySmpJointValue(xml, bodyA, bodyB, key, RoundStep(left + change));
}

void ActorScene::SetSmpJointValue(const std::string& xml, const std::string& bodyA, const std::string& bodyB, const std::string& key, float value, bool mirror) {
	const Physics::SmpJointInfo* info = FindSmpJoint(xml, bodyA, bodyB);
	if (!info || !info->values.Find(key))
		return;

	const float change = value - *info->values.Find(key);
	if (mirror)
		ChangeSmpJointValue(xml, bodyA, bodyB, key, change, true);
	ApplySmpJointValue(xml, bodyA, bodyB, key, value);
}

bool ActorScene::IsSmpXmlModified(const std::string& xml) const {
	const SmpXmlDoc* doc = FindSmpXml(xml);
	return doc && doc->text != doc->original;
}

std::vector<std::string> ActorScene::GetModifiedSmpXmls() const {
	std::vector<std::string> modified;
	for (auto& [key, doc] : smpXmls)
		if (doc.text != doc.original)
			modified.push_back(doc.path);
	return modified;
}

bool ActorScene::SaveSmpXmlAs(const std::string& xml, const std::string& fileName, std::string& errorOut) {
	const SmpXmlDoc* doc = FindSmpXml(xml);
	if (!doc) {
		errorOut = "The XML isn't loaded: " + xml;
		return false;
	}

	return WriteTextFile(fileName, doc->text, errorOut);
}

void ActorScene::RevertSmpXml(const std::string& xml) {
	SmpXmlDoc* doc = FindSmpXml(xml);
	if (!doc || doc->text == doc->original)
		return;

	doc->text = doc->original;
	ClearUndo();
	InvalidateSmp();
	Refresh();
	NotifyPhysicsChanged();
}

std::string ActorScene::GetSmpXmlSource(const std::string& xml) const {
	const SmpXmlDoc* doc = FindSmpXml(xml);
	return doc ? doc->sourceFile : std::string();
}

/* Male SMP bodies */

std::string ActorScene::MaleBodyVariant(const std::string& body, bool withSmp) const {
	auto exists = [this](const std::string& name) { return setFiles.find(name) != setFiles.end(); };
	auto replaced = [](std::string name, const std::string& from, const std::string& to) {
		const size_t pos = name.rfind(from);
		if (pos == std::string::npos)
			return std::string();
		name.replace(pos, from.size(), to);
		return name;
	};

	std::vector<std::string> candidates;
	if (withSmp) {
		// SMP with bounce, not the collision-only "SMP Col"
		candidates.push_back(replaced(body, "Phys CBPC", "Phys SMP"));
		candidates.push_back(replaced(body, "Phys SMP Col", "Phys SMP"));
	}
	else {
		candidates.push_back(replaced(body, "Phys SMP Col", "Phys CBPC"));
		candidates.push_back(replaced(body, "Phys SMP", "Phys CBPC"));
	}

	for (auto& candidate : candidates)
		if (!candidate.empty() && candidate != body && exists(candidate))
			return candidate;
	return {};
}

std::string ActorScene::GetDefaultSmpObject() const {
	const auto choices = GetSmpObjectChoices();
	if (choices.empty())
		return {};

	if (IsFemale()) {
		for (auto& name : choices)
			if (name.find("Player") != std::string::npos)
				return name;
		return choices.front();
	}

	// The SMP body of the body worn
	const std::string fromBody = MaleBodyVariant(cbpcBodySet.empty() ? bodySet : cbpcBodySet, true);
	if (std::find(choices.begin(), choices.end(), fromBody) != choices.end())
		return fromBody;
	if (std::find(choices.begin(), choices.end(), bodySet) != choices.end())
		return bodySet;
	return choices.front();
}

} // namespace BodyPhysics
