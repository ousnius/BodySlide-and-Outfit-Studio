/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

// Mixing CBPC presets by body region: a region, or one bone of it, takes its collision shapes and its bounce physics
// from one source, the project or a preset imported into it

#include "ActorScene.h"
#include "SceneFiles.h"
#include "utils/PlatformUtil.h"

#include <wx/dir.h>
#include <wx/filename.h>
#include <wx/log.h>

#include <algorithm>
#include <fstream>

namespace BodyPhysics {

using namespace SceneFiles;

namespace {
// The name without what other presets write differently: case, "NPC " and "HDT ", the bracketed short name, spaces
std::string NodeKey(const std::string& name) {
	std::string key;
	bool bracket = false;
	for (char c : Lower(name)) {
		if (c == '[')
			bracket = true;
		else if (c == ']')
			bracket = false;
		else if (!bracket && c != ' ' && c != '_' && c != '.' && c != '-')
			key += c;
	}
	for (const char* prefix : {"npc", "hdt"})
		if (key.rfind(prefix, 0) == 0)
			key = key.substr(std::string(prefix).size());
	return key;
}

bool Has(const std::string& lower, const char* part) {
	return lower.find(part) != std::string::npos;
}
}

const char* ActorScene::RegionName(CbpcRegion region) {
	switch (region) {
		case CbpcRegion::Breasts: return "Breasts";
		case CbpcRegion::Butt: return "Butt";
		case CbpcRegion::Belly: return "Belly";
		case CbpcRegion::Thighs: return "Thighs";
		case CbpcRegion::Calves: return "Calves";
		case CbpcRegion::Feet: return "Feet";
		case CbpcRegion::Hands: return "Hands";
		case CbpcRegion::Vagina: return "Vagina";
		case CbpcRegion::Genitals: return "Genitals";
		default: return "Other";
	}
}

ActorScene::CbpcRegion ActorScene::RegionOf(const std::string& node) {
	const std::string lower = Lower(node);
	if (Has(lower, "breast"))
		return CbpcRegion::Breasts;
	if (Has(lower, "butt"))
		return CbpcRegion::Butt;
	if (Has(lower, "belly"))
		return CbpcRegion::Belly;
	if (Has(lower, "pussy") || Has(lower, "vagina") || Has(lower, "clit") || Has(lower, "labia") || Has(lower, "anus") || Has(lower, "anal"))
		return CbpcRegion::Vagina;
	if (Has(lower, "genital") || Has(lower, "genbase") || Has(lower, "genmid") || Has(lower, "genhead") || Has(lower, "penis") || Has(lower, "scrot") ||
		Has(lower, "testicle"))
		return CbpcRegion::Genitals;
	if (Has(lower, "thigh"))
		return CbpcRegion::Thighs;
	if (Has(lower, "calf"))
		return CbpcRegion::Calves;
	if (Has(lower, "foot") || Has(lower, "toe"))
		return CbpcRegion::Feet;
	if (Has(lower, "hand") || Has(lower, "finger"))
		return CbpcRegion::Hands;
	return CbpcRegion::Other;
}

std::string ActorScene::CanonicalCbpcNode(const std::string& name) const {
	// The skeleton's bones, the project's nodes and those CBPC's configs map, as they're written there
	std::vector<std::string> known = GetSkeletonBoneNames();
	if (!collisionSets.empty()) {
		for (auto& node : collisionSets[0].file->GetNodes())
			known.push_back(node.name);
	}
	else if (collision) {
		for (auto& node : collision->GetNodes())
			known.push_back(node.name);
	}
	for (auto& [node, section] : cbpcConfig.configMap)
		known.push_back(node);

	for (auto& candidate : known)
		if (StringsEqualInsens(candidate.c_str(), name.c_str()))
			return candidate;

	const std::string key = NodeKey(name);
	for (auto& candidate : known)
		if (NodeKey(candidate) == key)
			return candidate;
	return name;
}

void ActorScene::CanonicalizeNodes(CBPC::CollisionFile& file) const {
	std::vector<std::string> names;
	for (auto& node : file.GetNodes())
		names.push_back(node.name);

	for (auto& name : names) {
		const std::string canonical = CanonicalCbpcNode(name);
		if (canonical == name || file.FindNode(canonical))
			continue;
		if (CBPC::CollisionNode* node = file.FindNode(name)) {
			wxLogMessage("CBPC preset: node '%s' taken as '%s'.", wxString::FromUTF8(name), wxString::FromUTF8(canonical));
			node->name = canonical;
		}
	}
}

bool ActorScene::ImportCbpcPreset(const std::string& path, std::string& errorOut) {
	const wxString wxPath = wxString::FromUTF8(path);
	if (wxFileExists(wxPath)) {
		const std::string name = Lower(FileNameOf(path));
		if (name.rfind("cbpcollisionconfig", 0) == 0)
			return AddCollisionPreset(path, errorOut);
		return AddPhysicsPreset(path, errorOut);
	}
	if (!wxDirExists(wxPath)) {
		errorOut = "There's no such file or folder: " + path;
		return false;
	}
	if (!EnsureCbpcConfig(&errorOut))
		return false;

	// A mod's files are in its SKSE\Plugins
	std::string plugins = WithSeparator(path);
	if (wxDirExists(wxPath + "\\SKSE\\Plugins"))
		plugins = WithSeparator(path) + "SKSE\\Plugins\\";
	else if (wxDirExists(wxPath + "\\Plugins"))
		plugins = WithSeparator(path) + "Plugins\\";

	std::string trimmed = path;
	while (!trimmed.empty() && (trimmed.back() == '\\' || trimmed.back() == '/'))
		trimmed.pop_back();
	const std::string label = FileNameOf(trimmed);
	MixSource source;
	source.label = label;

	// Its collision file for the actor
	const std::string collisionFile = FindActorCollisionFileIn({plugins});
	if (!collisionFile.empty()) {
		std::string error;
		if (AddCollisionPreset(collisionFile, error)) {
			source.collisionSet = mixSources.back().collisionSet;
			mixSources.pop_back();
		}
		else {
			wxLogWarning("CBPC preset %s: %s", wxString::FromUTF8(label), wxString::FromUTF8(error));
		}
	}

	// Its bounce, read the way CBPC reads a folder, with its own node map: a section of the preset goes to the actor's
	// section of the same node, whatever the two are called
	CBPC::PhysicsConfig presetConfig;
	// Most presets ship no master config of their own, so their sections count without a node map too
	presetConfig.Load(std::vector<std::string>{plugins});
	if (!presetConfig.config100.empty()) {
		PhysicsPreset mapped;
		mapped.label = label;
		mapped.path = plugins;
		for (auto& [node, section] : cbpcConfig.configMap) {
			const std::string actorSection = GetCbpcSection(node);
			if (actorSection.empty() || mapped.config100.count(actorSection))
				continue;

			const std::string key = NodeKey(node);
			for (auto& [presetNode, presetSection] : presetConfig.configMap) {
				if (NodeKey(presetNode) != key)
					continue;
				auto values = presetConfig.config100.find(presetSection);
				if (values == presetConfig.config100.end())
					break;
				mapped.config100[actorSection] = values->second;
				auto low = presetConfig.config0.find(presetSection);
				mapped.config0[actorSection] = low != presetConfig.config0.end() ? low->second : values->second;
				break;
			}
		}
		// A preset without a node map of its own: its sections by their names
		if (mapped.config100.empty())
			for (auto& section : GetActorCbpcSections()) {
				auto values = presetConfig.config100.find(section);
				if (values == presetConfig.config100.end())
					continue;
				mapped.config100[section] = values->second;
				auto low = presetConfig.config0.find(section);
				mapped.config0[section] = low != presetConfig.config0.end() ? low->second : values->second;
			}

		if (!mapped.config100.empty()) {
			source.physicsPreset = static_cast<int>(physicsPresets.size());
			physicsPresets.push_back(std::move(mapped));
		}
	}

	if (source.collisionSet < 0 && source.physicsPreset < 0) {
		errorOut = "The folder has no CBPC collision file for the actor and no bounce physics: " + plugins;
		return false;
	}

	mixSources.push_back(source);
	wxLogMessage("Imported the CBPC preset '%s' (collisions: %s, physics: %zu sections).",
				 wxString::FromUTF8(label),
				 source.collisionSet >= 0 ? "yes" : "no",
				 source.physicsPreset >= 0 ? physicsPresets[static_cast<size_t>(source.physicsPreset)].config100.size() : size_t(0));
	if (onPresetsChanged)
		onPresetsChanged();
	NotifyPhysicsChanged();
	return true;
}

size_t ActorScene::GetMixSourceCount() const {
	return mixSources.empty() ? 0 : mixSources.size() + 1;
}

std::string ActorScene::GetMixSourceLabel(size_t source) const {
	if (source == 0)
		return "Project";
	return source <= mixSources.size() ? mixSources[source - 1].label : std::string();
}

std::vector<std::string> ActorScene::GetRegionNodes(CbpcRegion region) const {
	std::vector<std::string> nodes;
	auto add = [&](const std::string& node) {
		if (RegionOf(node) != region)
			return;
		for (auto& known : nodes)
			if (StringsEqualInsens(known.c_str(), node.c_str()))
				return;
		nodes.push_back(node);
	};
	for (auto& node : GetCollisionMixNodes())
		add(node);
	if (collisionSets.empty() && collision)
		for (auto& node : collision->GetNodes())
			if (!node.shapes.empty())
				add(node.name);
	for (auto& [node, section] : cbpcConfig.configMap)
		if (!GetCbpcSection(node).empty())
			add(node);
	return nodes;
}

std::vector<ActorScene::CbpcRegion> ActorScene::GetMixRegions() const {
	std::vector<CbpcRegion> regions;
	for (int r = 0; r <= static_cast<int>(CbpcRegion::Other); r++) {
		const auto region = static_cast<CbpcRegion>(r);
		for (size_t source = 1; source < GetMixSourceCount(); source++)
			if (SourceHasRegion(source, region)) {
				regions.push_back(region);
				break;
			}
	}
	return regions;
}

bool ActorScene::SourceHasNode(size_t source, const std::string& node) const {
	if (source == 0) {
		const CBPC::CollisionFile* file = collisionSets.empty() ? collision.get() : collisionSets[0].file.get();
		const CBPC::CollisionNode* found = file ? file->FindNode(node) : nullptr;
		return (found && !found->shapes.empty()) || !GetCbpcSection(node).empty();
	}
	if (source > mixSources.size())
		return false;

	const MixSource& mix = mixSources[source - 1];
	if (mix.collisionSet >= 0 && CountSetShapes(static_cast<size_t>(mix.collisionSet), node) > 0)
		return true;
	const std::string section = GetCbpcSection(node);
	return mix.physicsPreset >= 0 && !section.empty() && PhysicsPresetHasSection(static_cast<size_t>(mix.physicsPreset), section);
}

bool ActorScene::SourceHasRegion(size_t source, CbpcRegion region) const {
	for (auto& node : GetRegionNodes(region))
		if (SourceHasNode(source, node))
			return true;
	return false;
}

int ActorScene::GetNodeSource(const std::string& node) const {
	// Where its shapes come from, and where its section's values come from: one source for both, or mixed
	int collisionSource = -2;
	if (!collisionSets.empty()) {
		std::vector<size_t> on;
		for (size_t set = 0; set < collisionSets.size(); set++)
			if (IsSetNodeOn(set, node) && CountSetShapes(set, node) > 0)
				on.push_back(set);
		if (on.size() > 1)
			return -1;
		if (on.size() == 1) {
			collisionSource = on[0] == 0 ? 0 : -1;
			for (size_t m = 0; m < mixSources.size(); m++)
				if (mixSources[m].collisionSet == static_cast<int>(on[0]))
					collisionSource = static_cast<int>(m) + 1;
		}
	}

	int physicsSource = -2;
	const std::string section = GetCbpcSection(node);
	if (!section.empty()) {
		const int sectionSource = GetPhysicsSectionSource(section);
		physicsSource = sectionSource < 0 ? 0 : -1;
		for (size_t m = 0; m < mixSources.size(); m++)
			if (sectionSource >= 0 && mixSources[m].physicsPreset == sectionSource)
				physicsSource = static_cast<int>(m) + 1;
	}

	if (collisionSource == -2)
		return physicsSource == -2 ? 0 : physicsSource;
	if (physicsSource == -2 || physicsSource == collisionSource)
		return collisionSource;
	// The source gives only one of the two: it's the one that differs from the project
	const size_t other = static_cast<size_t>(collisionSource == 0 ? physicsSource : collisionSource);
	if (collisionSource >= 0 && physicsSource >= 0 && (collisionSource == 0 || physicsSource == 0) && other > 0 && other <= mixSources.size()) {
		const MixSource& mix = mixSources[other - 1];
		const bool onlyCollisions = mix.physicsPreset < 0 || !PhysicsPresetHasSection(static_cast<size_t>(mix.physicsPreset), section);
		const bool onlyPhysics = mix.collisionSet < 0 || CountSetShapes(static_cast<size_t>(mix.collisionSet), node) <= 0;
		if ((collisionSource == static_cast<int>(other) && onlyCollisions) || (physicsSource == static_cast<int>(other) && onlyPhysics))
			return static_cast<int>(other);
	}
	return -1;
}

int ActorScene::GetRegionSource(CbpcRegion region) const {
	int found = -2;
	for (auto& node : GetRegionNodes(region)) {
		const int source = GetNodeSource(node);
		if (found == -2)
			found = source;
		else if (source != found)
			return -1;
	}
	return found == -2 ? 0 : found;
}

void ActorScene::ApplyNodeSource(const std::string& node, size_t source) {
	if (source > mixSources.size())
		return;

	// The collision shapes: the source's alone, when it has some for the node
	const int set = source == 0 ? 0 : mixSources[source - 1].collisionSet;
	if (!collisionSets.empty() && set >= 0 && CountSetShapes(static_cast<size_t>(set), node) > 0) {
		for (size_t s = 0; s < collisionSets.size(); s++) {
			if (static_cast<int>(s) == set)
				collisionSets[s].nodesOn.insert(node);
			else
				collisionSets[s].nodesOn.erase(node);
		}
	}
	else if (!collisionSets.empty() && source == 0) {
		// The project has no shapes for the node: taking the project's is having none
		for (size_t s = 1; s < collisionSets.size(); s++)
			collisionSets[s].nodesOn.erase(node);
	}

	// The bounce of the node's section, when the source has it
	const std::string section = GetCbpcSection(node);
	if (section.empty())
		return;
	if (source == 0)
		ApplyPhysicsSectionSource(section, -1);
	else if (mixSources[source - 1].physicsPreset >= 0 && PhysicsPresetHasSection(static_cast<size_t>(mixSources[source - 1].physicsPreset), section))
		ApplyPhysicsSectionSource(section, mixSources[source - 1].physicsPreset);
}

void ActorScene::SetNodeSource(const std::string& node, size_t source) {
	if (source >= GetMixSourceCount() || !CanEditCbpc())
		return;

	std::vector<std::string> sections;
	if (!GetCbpcSection(node).empty())
		sections.push_back(GetCbpcSection(node));
	BeginEdit(EditCollision | EditCbpcPhysics, node + " from " + GetMixSourceLabel(source), sections);
	ApplyNodeSource(node, source);
	RebuildCollisionMix();
	EndEdit();
	NotifyPhysicsChanged();
	if (onPresetsChanged)
		onPresetsChanged();
}

void ActorScene::SetRegionSource(CbpcRegion region, size_t source) {
	if (source >= GetMixSourceCount() || !CanEditCbpc())
		return;

	const auto nodes = GetRegionNodes(region);
	std::vector<std::string> sections;
	for (auto& node : nodes) {
		const std::string section = GetCbpcSection(node);
		if (!section.empty() && std::find(sections.begin(), sections.end(), section) == sections.end())
			sections.push_back(section);
	}

	BeginEdit(EditCollision | EditCbpcPhysics, std::string(RegionName(region)) + " from " + GetMixSourceLabel(source), sections);
	for (auto& node : nodes)
		ApplyNodeSource(node, source);
	RebuildCollisionMix();
	EndEdit();
	NotifyPhysicsChanged();
	if (onPresetsChanged)
		onPresetsChanged();
}

} // namespace BodyPhysics
