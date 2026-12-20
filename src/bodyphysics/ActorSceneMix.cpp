/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

// The project side of ActorScene: where saves go (over the files read, or into Mod Organizer's overwrite folder),
// exports, the CBPC presets added to the project and their mix, the collision shapes added, deleted and hidden in the
// view, what a shape collides with, and FSMP's settings.

#include "ActorScene.h"
#include "BodyPhysicsApp.h"
#include "FsmpConfig.h"
#include "SceneFiles.h"
#include "SceneView.h"
#include "utils/ConfigurationManager.h"
#include "utils/PlatformUtil.h"

#include <algorithm>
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
const char* const pluginsFolder = "SKSE\\Plugins\\";
const char* const fsmpFolder = "SKSE\\Plugins\\hdtSkinnedMeshConfigs\\";

std::string PluginRelPath(const std::string& path) {
	return pluginsFolder + FileNameOf(path);
}

bool FileExists(const std::string& path) {
	return !path.empty() && wxFileExists(wxString::FromUTF8(path));
}

// "Mod: file.txt" for a file in a mod's SKSE\Plugins folder, else "folder: file.txt"
std::string PresetLabel(const std::string& fileName) {
	wxFileName name(wxString::FromUTF8(fileName));
	const wxArrayString dirs = name.GetDirs();
	const size_t count = dirs.size();

	wxString owner;
	if (count >= 3 && dirs[count - 1].IsSameAs("Plugins", false) && dirs[count - 2].IsSameAs("SKSE", false))
		owner = dirs[count - 3];
	else if (count >= 1)
		owner = dirs[count - 1];

	const wxString label = owner.empty() ? name.GetFullName() : owner + ": " + name.GetFullName();
	return label.ToUTF8().data();
}

// The [AffectedNodes] line that lists a node with the colliders it ignores
std::string AffectedEntry(const CBPC::CollisionNode& node) {
	std::vector<std::string> ignores = node.ignoredColliders;
	for (auto& self : node.ignoredSelfColliders)
		ignores.push_back("@" + self);
	if (node.ignoreAllSelfColliders)
		ignores.push_back("@");

	if (ignores.empty())
		return node.name;

	std::string entry = node.name + " (";
	for (size_t i = 0; i < ignores.size(); i++)
		entry += (i ? ", " : "") + ignores[i];
	return entry + ")";
}

std::string JoinNames(const std::vector<std::string>& names, size_t most = 12) {
	std::string text;
	for (size_t i = 0; i < names.size() && i < most; i++)
		text += (i ? ", " : "") + names[i];
	if (names.size() > most)
		text += ", and " + std::to_string(names.size() - most) + " more";
	return text;
}
}

/* Where saves go */

std::string ActorScene::GetOverwriteFolder() const {
	const wxString folder = wxGetApp().FindMo2OverwriteFolder();
	return folder.empty() ? std::string() : WithSeparator(folder.ToUTF8().data());
}

bool ActorScene::IsPresetSourceFile(const std::string& fileName) const {
	if (fileName.empty())
		return false;
	if (IsSamePath(fileName, cbpcCollisionPreset) || (!cbpcPresetFolder.empty() && IsInCbpcPresetFolder(fileName)))
		return true;
	if (!smpPreset.empty() && (IsSamePath(fileName, smpPreset) || IsInFolder(fileName, smpPreset)))
		return true;
	return false;
}

std::string ActorScene::GetTargetPath(const std::string& relPath, const std::string& original, SaveTarget target) const {
	if (FileExists(original) && IsPresetSourceFile(original))
		return original;

	if (target == SaveTarget::Overwrite) {
		const std::string overwrite = GetOverwriteFolder();
		if (!overwrite.empty())
			return overwrite + relPath;
	}

	if (FileExists(original))
		return original;

	// A new file, which Mod Organizer puts into the overwrite folder anyway when it's written into the game's Data
	return WithSeparator(Config["GameDataPath"]) + relPath;
}

std::string ActorScene::GetNewFilePath(const std::string& relPath) const {
	const std::string overwrite = GetOverwriteFolder();
	return (overwrite.empty() ? WithSeparator(Config["GameDataPath"]) : overwrite) + relPath;
}

void ActorScene::CollectCbpcPhysicsWrites(std::map<std::string, SettingValues>& byFile, SettingValues& rest) const {
	for (auto& setting : cbpcEditedSettings) {
		float value0 = 0.0f;
		float value100 = 0.0f;
		if (!GetCbpcSetting(setting.first, setting.second, value0, value100))
			continue;

		// The file that sets a value last is the one whose value CBPC uses. With a preset only its files are written: a
		// value the load order gives goes into the preset's file, or a file of the preset's folder.
		const std::pair<float, float> values{value100, value0};
		const bool presetFile = IsCbpcPresetFile();
		auto source = cbpcConfig.valueSources.find(setting);
		if (source != cbpcConfig.valueSources.end()) {
			auto path = cbpcConfig.filePaths.find(source->second);
			if (path != cbpcConfig.filePaths.end() && FileExists(path->second) && (cbpcPresetFolder.empty() || IsInCbpcPresetFolder(path->second))) {
				byFile[path->second][setting] = values;
				continue;
			}
		}
		if (presetFile)
			byFile[cbpcPresetFolder][setting] = values;
		else
			rest[setting] = values;
	}
}

std::string ActorScene::CbpcRestFile() const {
	// A preset folder's own, whether it has one yet or not
	if (!cbpcPresetFolder.empty() && !IsCbpcPresetFile())
		return GetCbpcPresetDir() + FileNameOf(GetCbpcOverrideFile());

	for (auto& [name, path] : cbpcConfig.filePaths)
		if (Lower(name) == Lower(FileNameOf(GetCbpcOverrideFile())))
			return path;
	return {};
}

std::vector<SaveFile> ActorScene::GetCbpcPhysicsSaveFiles() const {
	std::vector<SaveFile> files;
	if (!cbpcConfigLoaded)
		return files;

	std::map<std::string, SettingValues> byFile;
	SettingValues rest;
	CollectCbpcPhysicsWrites(byFile, rest);

	for (auto& [path, values] : byFile)
		files.push_back({PluginRelPath(path), path, IsPresetSourceFile(path)});

	if (!rest.empty())
		files.push_back({GetCbpcOverrideFile(), CbpcRestFile(), !cbpcPresetFolder.empty() && !IsCbpcPresetFile()});
	return files;
}

std::vector<SaveFile> ActorScene::GetCollisionSaveFiles() const {
	if (!collision)
		return {};
	return {{PluginRelPath(collision->GetFileName()), collision->GetFileName(), IsPresetSourceFile(collision->GetFileName())}};
}

std::vector<SaveFile> ActorScene::GetSmpSaveFiles() const {
	std::vector<SaveFile> files;
	for (auto& [key, doc] : smpXmls)
		if (doc.text != doc.original)
			files.push_back({DataRelativePath(doc.path), FileExists(doc.sourceFile) ? doc.sourceFile : std::string(), IsPresetSourceFile(doc.sourceFile)});
	return files;
}

std::vector<SaveFile> ActorScene::GetFsmpSaveFiles() const {
	return {{fsmpFolder + fsmpFileName, fsmpSourcePath}};
}

bool ActorScene::SaveCbpcPhysics(SaveTarget target, std::string& errorOut) {
	if (!cbpcConfigLoaded) {
		errorOut = "The CBPC configs aren't read.";
		return false;
	}

	std::map<std::string, SettingValues> byFile;
	SettingValues rest;
	CollectCbpcPhysicsWrites(byFile, rest);

	// Each change into the file it came from, with the rest of that file as it is
	for (auto& [path, values] : byFile) {
		std::string text;
		if (!ReadTextFile(path, text)) {
			errorOut = "The file couldn't be read: " + path;
			return false;
		}
		if (!WriteTextFile(GetTargetPath(PluginRelPath(path), path, target), CBPC::PhysicsConfig::UpdateBounceText(text, values), errorOut))
			return false;
	}

	if (!rest.empty()) {
		const std::string existingPath = CbpcRestFile();

		std::string text;
		if (existingPath.empty() || !ReadTextFile(existingPath, text))
			text = "# CBPC body physics changed in BodyPhysics. CBPC reads this file after the others, so its values win.\n";
		// A preset folder's file is written in the folder even when it's new, whatever the target: the preset is read
		// over the overwrite folder, and this file is looked for in the preset the next time
		const bool inPreset = !cbpcPresetFolder.empty() && !IsCbpcPresetFile();
		const std::string restPath = inPreset ? existingPath : GetTargetPath(GetCbpcOverrideFile(), existingPath, target);
		if (!WriteTextFile(restPath, CBPC::PhysicsConfig::UpdateBounceText(text, rest), errorOut))
			return false;
	}

	// Read back, so the files the values come from are known again. The mixed in sections are in them now.
	cbpcConfigLoaded = false;
	cbpcPhysicsModified = false;
	cbpcEditedSettings.clear();
	physicsSectionSources.clear();
	installedSections.clear();
	EnsureCbpcConfig();
	if (cbpc)
		cbpc->RefreshParams();

	// What could be undone is from before the save: undoing it would show values the files don't have
	ClearUndo(EditCbpcPhysics);

	NotifyPhysicsChanged();
	if (onPresetsChanged)
		onPresetsChanged();
	return true;
}

void ActorScene::FoldCollisionMix() {
	if (collisionSets.empty())
		return;

	{
		// The mix is the project's file now, with what it took of the presets in it
		*collisionSets[0].file = *collision;
		*collisionSets[0].original = *collision;
		collisionSets[0].nodesOn.clear();
		for (auto& node : collision->GetNodes())
			if (!node.shapes.empty())
				collisionSets[0].nodesOn.insert(node.name);
		for (size_t i = 1; i < collisionSets.size(); i++)
			collisionSets[i].nodesOn.clear();
		RebuildCollisionMix();
	}
}

bool ActorScene::SaveCollision(SaveTarget target, std::string& errorOut) {
	if (!collision) {
		errorOut = "No collision file is loaded.";
		return false;
	}

	const std::string original = collision->GetFileName();
	const std::string path = GetTargetPath(PluginRelPath(original), original, target);

	// The overwrite folder may not have the folders yet
	const wxFileName name(wxString::FromUTF8(path));
	if (!wxFileName::DirExists(name.GetPath()) && !wxFileName::Mkdir(name.GetPath(), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL)) {
		errorOut = "The folder couldn't be made: " + std::string(name.GetPath().ToUTF8().data());
		return false;
	}

	if (!collision->Save(path, &errorOut))
		return false;

	wxLogMessage("Saved CBPC collision file '%s'.", wxString::FromUTF8(path));
	collisionSaved = std::make_unique<CBPC::CollisionFile>(*collision);

	FoldCollisionMix();

	UpdateCollisionShapes();
	NotifyCollisionChanged();
	if (onPresetsChanged)
		onPresetsChanged();
	// What could be undone is from before the save: undoing it would show values the file doesn't have
	ClearUndo(EditCollision);
	return true;
}

bool ActorScene::SaveSmpXmls(SaveTarget target, std::string& errorOut) {
	for (auto& [key, doc] : smpXmls) {
		if (doc.text == doc.original)
			continue;

		const std::string path = GetTargetPath(DataRelativePath(doc.path), FileExists(doc.sourceFile) ? doc.sourceFile : std::string(), target);
		if (!WriteTextFile(path, doc.text, errorOut))
			return false;

		doc.original = doc.text;
		doc.sourceFile = path;
	}

	NotifyPhysicsChanged();
	return true;
}

bool ActorScene::SaveFsmp(SaveTarget target, std::string& errorOut) {
	if (!fsmpConfig)
		LoadFsmpConfig();

	// A file that couldn't be read has settings this would write a file without
	if (!fsmpUnreadPath.empty()) {
		errorOut = "FSMP's " + fsmpUnreadPath + " couldn't be read (it isn't valid JSON), so nothing is saved over it. Fix or move the file, then start BodyPhysics again.";
		return false;
	}

	const std::string path = GetTargetPath(fsmpFolder + fsmpFileName, fsmpSourcePath, target);
	if (!WriteTextFile(path, fsmpConfig->Write() + "\n", errorOut))
		return false;

	fsmpSourcePath = path;
	fsmpModified = false;
	NotifyPhysicsChanged();
	return true;
}

bool ActorScene::SaveCbpcPresetAio(SaveTarget target, std::string& errorOut) {
	if (cbpcPresetFolder.empty()) {
		errorOut = "No preset folder is loaded.";
		return false;
	}

	if (!EnsureCbpcConfig(&errorOut))
		return false;

	std::string folder = GetCbpcPresetDir();
	if (target == SaveTarget::Overwrite && !GetOverwriteFolder().empty())
		folder = GetOverwriteFolder() + pluginsFolder;

	const std::string sexTag = IsFemale() ? "F" : "M";

	// Named so CBPC reads it after every other CBPConfig file, CBPConfig_zz_BodyPhysics.txt too, however the folder sorts the
	// underscore against letters, so its values win
	const std::string physicsPath = folder + "CBPConfig_zz_Preset_AIO_" + sexTag + ".txt";
	if (!WriteTextFile(physicsPath, cbpcConfig.ToBounceText(GetActorCbpcSections(), cbpcEditedSettings), errorOut))
		return false;

	std::string collisionPath;
	if (collision) {
		collisionPath = folder + "CBPCollisionConfig_AIO_" + sexTag + ".txt";
		const std::string text = collision->GetKind() == CBPC::CollisionFile::Kind::General ? MakeActorCollisionText(50) : collision->ToText();
		if (!WriteTextFile(collisionPath, text, errorOut))
			return false;
	}

	cbpcConfigLoaded = false;
	cbpcPhysicsModified = false;
	cbpcEditedSettings.clear();
	physicsSectionSources.clear();
	installedSections.clear();
	EnsureCbpcConfig();
	if (cbpc)
		cbpc->RefreshParams();

	if (!collisionPath.empty()) {
		const int node = selNode;
		const int shape = selShape;
		std::string error;
		if (LoadCollisionFile(collisionPath, error))
			SelectCollisionShape(node, shape);
	}

	ClearUndo(EditCollision | EditCbpcPhysics);
	NotifyPhysicsChanged();
	NotifyCollisionChanged();
	return true;
}

/* Exports */

bool ActorScene::ExportCbpcPhysics(const std::string& folder, std::string& errorOut) {
	if (!EnsureCbpcConfig(&errorOut))
		return false;

	// The files the actor's physics comes from, with the changes in them
	std::map<std::string, SettingValues> byFile;
	SettingValues rest;
	CollectCbpcPhysicsWrites(byFile, rest);

	std::set<std::string> sources;
	for (auto& section : GetActorCbpcSections())
		for (auto& key : GetCbpcSettingKeys(section)) {
			auto source = cbpcConfig.valueSources.find({section, key});
			if (source == cbpcConfig.valueSources.end())
				continue;
			auto path = cbpcConfig.filePaths.find(source->second);
			if (path != cbpcConfig.filePaths.end() && FileExists(path->second))
				sources.insert(path->second);
		}

	const std::string base = WithSeparator(folder) + pluginsFolder;
	for (auto& path : sources) {
		std::string text;
		if (!ReadTextFile(path, text)) {
			errorOut = "The file couldn't be read: " + path;
			return false;
		}
		auto changes = byFile.find(path);
		if (changes != byFile.end())
			text = CBPC::PhysicsConfig::UpdateBounceText(text, changes->second);
		if (!WriteTextFile(base + FileNameOf(path), text, errorOut))
			return false;
	}

	if (!rest.empty()) {
		const std::string text = "# CBPC body physics changed in BodyPhysics. CBPC reads this file after the others, so its values win.\n";
		if (!WriteTextFile(WithSeparator(folder) + GetCbpcOverrideFile(), CBPC::PhysicsConfig::UpdateBounceText(text, rest), errorOut))
			return false;
	}
	return true;
}

bool ActorScene::ExportCollision(const std::string& folder, std::string& errorOut) {
	if (!collision) {
		errorOut = "No collision file is loaded.";
		return false;
	}
	return WriteTextFile(WithSeparator(folder) + PluginRelPath(collision->GetFileName()), collision->ToText(), errorOut);
}

bool ActorScene::ExportSmpXmls(const std::string& folder, std::string& errorOut) {
	if (smpXmls.empty()) {
		errorOut = "No physics XML is loaded: the meshes shown have no SMP physics, or it isn't running.";
		return false;
	}

	for (auto& [key, doc] : smpXmls)
		if (!WriteTextFile(WithSeparator(folder) + DataRelativePath(doc.path), doc.text, errorOut))
			return false;
	return true;
}

bool ActorScene::ExportFsmp(const std::string& folder, std::string& errorOut) {
	if (!fsmpConfig)
		LoadFsmpConfig();
	return WriteTextFile(WithSeparator(folder) + fsmpFolder + fsmpFileName, fsmpConfig->Write() + "\n", errorOut);
}

/* Presets added to the project */

bool ActorScene::AddCollisionPreset(const std::string& fileName, std::string& errorOut) {
	if (!collision) {
		errorOut = "Load the actor's collision file first; the presets are added over it.";
		return false;
	}

	auto file = std::make_unique<CBPC::CollisionFile>();
	if (!file->Load(fileName, &errorOut))
		return false;

	if (collisionSets.empty()) {
		// The project's own file is the first column of the mix
		CollisionSet base;
		base.label = FileNameOf(collision->GetFileName()) + " (project)";
		base.file = std::make_unique<CBPC::CollisionFile>(*collision);
		base.original = std::make_unique<CBPC::CollisionFile>(collisionSaved ? *collisionSaved : *collision);
		// Every node with shapes, also those no node list names, whose lines stay as they are
		for (auto& node : base.file->GetNodes())
			if (!node.shapes.empty())
				base.nodesOn.insert(node.name);
		collisionSets.push_back(std::move(base));
	}

	// The nodes as the skeleton names them, so the same bone of another preset lines up
	CanonicalizeNodes(*file);

	CollisionSet added;
	added.label = PresetLabel(fileName);
	added.original = std::make_unique<CBPC::CollisionFile>(*file);
	added.file = std::move(file);

	// On top of the project: it adds the nodes the project has no shapes for, and leaves the others to be picked
	const CBPC::CollisionFile& project = *collisionSets[0].file;
	for (auto& node : added.file->GetNodes()) {
		if (node.shapes.empty() || node.roles == CBPC::RoleNone)
			continue;
		const CBPC::CollisionNode* own = project.FindNode(node.name);
		if (own && !own->shapes.empty())
			continue;
		// Not on top of a preset added before that has the node already: its shapes would be there twice
		bool taken = false;
		for (size_t s = 1; s < collisionSets.size() && !taken; s++)
			taken = collisionSets[s].nodesOn.count(node.name) > 0;
		if (!taken)
			added.nodesOn.insert(node.name);
	}

	wxLogMessage("Added the CBPC collision preset '%s' to the project.", wxString::FromUTF8(fileName));
	mixSources.push_back({added.label, static_cast<int>(collisionSets.size()), -1});
	collisionSets.push_back(std::move(added));
	ClearUndo();
	RebuildCollisionMix();

	if (onPresetsChanged)
		onPresetsChanged();
	return true;
}

bool ActorScene::AddPhysicsPreset(const std::string& fileName, std::string& errorOut) {
	if (!EnsureCbpcConfig(&errorOut))
		return false;

	std::fstream file;
	PlatformUtil::OpenFileStream(file, fileName, std::ios::in | std::ios::binary);
	if (!file.is_open()) {
		errorOut = "The file couldn't be opened: " + fileName;
		return false;
	}

	CBPC::PhysicsConfig parsed;
	parsed.ParseBounce(file, FileNameOf(fileName));
	if (parsed.config100.empty()) {
		errorOut = "The file sets no CBPC body physics (lines like 'Breast.stiffness 0.1'): " + fileName;
		return false;
	}

	PhysicsPreset added;
	added.label = PresetLabel(fileName);
	added.path = fileName;
	added.config100 = std::move(parsed.config100);
	added.config0 = std::move(parsed.config0);
	mixSources.push_back({added.label, -1, static_cast<int>(physicsPresets.size())});
	physicsPresets.push_back(std::move(added));

	wxLogMessage("Added the CBPC physics preset '%s' to the project.", wxString::FromUTF8(fileName));
	if (onPresetsChanged)
		onPresetsChanged();
	NotifyPhysicsChanged();
	return true;
}

void ActorScene::RemoveAddedPresets() {
	// The sections taken from presets go back to the installed values
	for (auto& [section, values] : installedSections) {
		// One that has them already may have been changed since
		if (!physicsSectionSources.count(section))
			continue;
		cbpcConfig.config100[section] = values.first;
		cbpcConfig.config0[section] = values.second;
	}
	installedSections.clear();
	physicsSectionSources.clear();
	physicsPresets.clear();
	mixSources.clear();
	if (cbpc)
		cbpc->RefreshParams();

	if (!collisionSets.empty()) {
		// The project's file, with the changes made to it
		collision = std::move(collisionSets[0].file);
		collisionSets.clear();
		mixOrigins.clear();
		hiddenShapes.clear();
		multiSelection.clear();
		selNode = -1;
		selShape = -1;
		RebuildMirrorNodes();
		if (cbpc)
			cbpc->SetCollisions(collision.get());
	}

	ClearUndo();
	Refresh();
	NotifyCollisionChanged();
	NotifyPhysicsChanged();
	if (onPresetsChanged)
		onPresetsChanged();
}

void ActorScene::DropMixSources(bool collisions, bool physics) {
	if (physics) {
		installedSections.clear();
		physicsSectionSources.clear();
		physicsPresets.clear();
	}
	if (mixSources.empty())
		return;

	for (auto& source : mixSources) {
		if (collisions)
			source.collisionSet = -1;
		if (physics)
			source.physicsPreset = -1;
	}
	mixSources.erase(std::remove_if(mixSources.begin(), mixSources.end(), [](const MixSource& source) { return source.collisionSet < 0 && source.physicsPreset < 0; }),
					 mixSources.end());
	if (onPresetsChanged)
		onPresetsChanged();
}

std::string ActorScene::GetCollisionSetLabel(size_t set) const {
	return set < collisionSets.size() ? collisionSets[set].label : std::string();
}

std::vector<std::string> ActorScene::GetCollisionMixNodes() const {
	std::vector<std::string> names;
	for (auto& set : collisionSets)
		for (auto& node : set.file->GetNodes())
			if (!node.shapes.empty() && node.roles != CBPC::RoleNone && std::find(names.begin(), names.end(), node.name) == names.end())
				names.push_back(node.name);
	return names;
}

int ActorScene::CountSetShapes(size_t set, const std::string& node) const {
	if (set >= collisionSets.size())
		return -1;
	const CBPC::CollisionNode* found = collisionSets[set].file->FindNode(node);
	return found && found->roles != CBPC::RoleNone ? static_cast<int>(found->shapes.size()) : -1;
}

bool ActorScene::IsSetNodeOn(size_t set, const std::string& node) const {
	return set < collisionSets.size() && collisionSets[set].nodesOn.count(node) > 0;
}

void ActorScene::SetSetNodeOn(size_t set, const std::string& node, bool on) {
	if (set >= collisionSets.size() || IsSetNodeOn(set, node) == on)
		return;

	BeginEdit(EditCollision, on ? "Take " + node : "Leave out " + node);
	if (on)
		collisionSets[set].nodesOn.insert(node);
	else
		collisionSets[set].nodesOn.erase(node);
	RebuildCollisionMix();
	EndEdit();
}

void ActorScene::RebuildCollisionMix() {
	if (collisionSets.empty())
		return;

	// The selection, by its node's name, to find it in the new mix
	std::string selName;
	if (collision && selNode >= 0 && static_cast<size_t>(selNode) < collision->GetNodes().size())
		selName = collision->GetNodes()[selNode].name;
	const int keepShape = selShape;
	const bool wasModified = collision && collision->IsModified();

	const CollisionSet& base = collisionSets[0];
	auto mix = std::make_unique<CBPC::CollisionFile>(*base.file);

	// The project's nodes that are left out lose their shapes
	std::map<std::string, std::vector<ShapeOrigin>> originsByNode;
	std::vector<std::pair<size_t, size_t>> remove;
	auto& baseNodes = base.file->GetNodes();
	for (size_t n = 0; n < baseNodes.size(); n++) {
		const bool on = base.nodesOn.count(baseNodes[n].name) > 0;
		for (size_t s = 0; s < baseNodes[n].shapes.size(); s++) {
			if (on)
				originsByNode[baseNodes[n].name].push_back({0, baseNodes[n].name, s});
			else
				remove.push_back({n, s});
		}
	}
	if (!remove.empty())
		mix->RemoveShapes(remove);

	// The added presets' nodes that are on add their shapes after the project's
	for (size_t i = 1; i < collisionSets.size(); i++) {
		const CollisionSet& set = collisionSets[i];
		for (auto& node : set.file->GetNodes()) {
			if (!set.nodesOn.count(node.name) || node.roles == CBPC::RoleNone)
				continue;

			const uint8_t roles = node.roles & (CBPC::RoleAffected | CBPC::RoleCollider);
			for (size_t s = 0; s < node.shapes.size(); s++) {
				mix->AddShape(node.name, node.shapes[s], roles, node.scaleWeight, AffectedEntry(node));
				originsByNode[node.name].push_back({i, node.name, s});
			}
		}
	}

	// The mix lists a node's shapes in the order they were added: the project's, then each preset's
	mixOrigins.clear();
	for (auto& node : mix->GetNodes()) {
		std::vector<ShapeOrigin> origins = originsByNode[node.name];
		origins.resize(node.shapes.size());
		mixOrigins.push_back(std::move(origins));
	}

	if (!mix->IsModified() && wasModified)
		mix->SetModified();
	collision = std::move(mix);
	RebuildMirrorNodes();

	selNode = -1;
	selShape = -1;
	if (!selName.empty()) {
		auto& nodes = collision->GetNodes();
		for (size_t n = 0; n < nodes.size(); n++)
			if (nodes[n].name == selName && keepShape >= 0 && static_cast<size_t>(keepShape) < nodes[n].shapes.size()) {
				selNode = static_cast<int>(n);
				selShape = keepShape;
			}
	}
	multiSelection.clear();
	hiddenShapes.clear();

	if (cbpc)
		cbpc->SetCollisions(collision.get());

	UpdateCollisionShapes();
	if (view)
		view->Render();
	NotifyCollisionChanged();
}

void ActorScene::StoreMixShape(int nodeIndex, int shapeIndex) {
	if (collisionSets.empty() || !collision || nodeIndex < 0 || shapeIndex < 0 || static_cast<size_t>(nodeIndex) >= mixOrigins.size()
		|| static_cast<size_t>(shapeIndex) >= mixOrigins[nodeIndex].size())
		return;

	const ShapeOrigin& origin = mixOrigins[nodeIndex][shapeIndex];
	if (origin.set >= collisionSets.size() || origin.node.empty())
		return;

	CBPC::CollisionNode* node = collisionSets[origin.set].file->FindNode(origin.node);
	if (!node || origin.shape >= node->shapes.size())
		return;

	auto& nodes = collision->GetNodes();
	if (static_cast<size_t>(nodeIndex) >= nodes.size() || static_cast<size_t>(shapeIndex) >= nodes[nodeIndex].shapes.size())
		return;

	// Its own line in its own file
	const size_t line = node->shapes[origin.shape].line;
	node->shapes[origin.shape] = nodes[nodeIndex].shapes[shapeIndex];
	node->shapes[origin.shape].line = line;
	node->shapes[origin.shape].edited = true;
	collisionSets[origin.set].file->SetModified();
}

bool ActorScene::GetOriginalShape(int nodeIndex, int shapeIndex, CBPC::CollisionShape& out) const {
	if (nodeIndex < 0 || shapeIndex < 0)
		return false;

	if (collisionSets.empty()) {
		if (!collisionSaved)
			return false;
		auto& savedNodes = collisionSaved->GetNodes();
		if (static_cast<size_t>(nodeIndex) >= savedNodes.size() || static_cast<size_t>(shapeIndex) >= savedNodes[nodeIndex].shapes.size())
			return false;
		// A shape added or deleted since moved the others of the node: which was which isn't known then
		auto& liveNodes = collision->GetNodes();
		if (!collision || static_cast<size_t>(nodeIndex) >= liveNodes.size() || liveNodes[nodeIndex].name != savedNodes[nodeIndex].name
			|| liveNodes[nodeIndex].shapes.size() != savedNodes[nodeIndex].shapes.size())
			return false;
		out = savedNodes[nodeIndex].shapes[shapeIndex];
		return true;
	}

	if (static_cast<size_t>(nodeIndex) >= mixOrigins.size() || static_cast<size_t>(shapeIndex) >= mixOrigins[nodeIndex].size())
		return false;

	const ShapeOrigin& origin = mixOrigins[nodeIndex][shapeIndex];
	if (origin.set >= collisionSets.size() || !collisionSets[origin.set].original)
		return false;

	const CBPC::CollisionNode* node = collisionSets[origin.set].original->FindNode(origin.node);
	if (!node || origin.shape >= node->shapes.size())
		return false;
	const CBPC::CollisionNode* live = collisionSets[origin.set].file ? collisionSets[origin.set].file->FindNode(origin.node) : nullptr;
	if (!live || live->shapes.size() != node->shapes.size())
		return false;

	out = node->shapes[origin.shape];
	return true;
}

std::string ActorScene::GetPhysicsPresetLabel(size_t index) const {
	return index < physicsPresets.size() ? physicsPresets[index].label : std::string();
}

std::vector<std::string> ActorScene::GetPhysicsMixSections() const {
	std::vector<std::string> sections;
	for (auto& section : GetActorCbpcSections())
		for (auto& added : physicsPresets)
			if (added.config100.count(section)) {
				sections.push_back(section);
				break;
			}
	return sections;
}

bool ActorScene::PhysicsPresetHasSection(size_t index, const std::string& section) const {
	return index < physicsPresets.size() && physicsPresets[index].config100.count(section) > 0;
}

int ActorScene::GetPhysicsSectionSource(const std::string& section) const {
	auto it = physicsSectionSources.find(section);
	return it == physicsSectionSources.end() ? -1 : it->second;
}

void ActorScene::SetPhysicsSectionSource(const std::string& section, int source) {
	if (source >= static_cast<int>(physicsPresets.size()) || (source >= 0 && !PhysicsPresetHasSection(static_cast<size_t>(source), section)))
		return;
	if (GetPhysicsSectionSource(section) == source)
		return;

	BeginEdit(EditCbpcPhysics, "Physics of " + section, {section});
	ApplyPhysicsSectionSource(section, source);
	EndEdit();
	NotifyPhysicsChanged();
	if (onPresetsChanged)
		onPresetsChanged();
}

void ActorScene::ApplyPhysicsSectionSource(const std::string& section, int source) {
	if (source >= static_cast<int>(physicsPresets.size()) || (source >= 0 && !PhysicsPresetHasSection(static_cast<size_t>(source), section)))
		return;
	if (GetPhysicsSectionSource(section) == source)
		return;

	// The installed values, kept the first time a preset takes the section
	// Kept again whenever the section has the installed values, with the changes made to them since
	if (!installedSections.count(section) || !physicsSectionSources.count(section))
		installedSections[section] = {cbpcConfig.config100[section], cbpcConfig.config0[section]};

	const auto& installed = installedSections[section];
	cbpcConfig.config100[section] = installed.first;
	cbpcConfig.config0[section] = installed.second;

	if (source < 0) {
		physicsSectionSources.erase(section);
	}
	else {
		// Like CBPC reading the preset's file after the others: its settings replace those it sets
		const PhysicsPreset& chosen = physicsPresets[static_cast<size_t>(source)];
		for (auto& [key, value] : chosen.config100.at(section)) {
			cbpcConfig.config100[section][key] = value;
			cbpcEditedSettings.insert({section, key});
		}
		auto low = chosen.config0.find(section);
		if (low != chosen.config0.end())
			for (auto& [key, value] : low->second)
				cbpcConfig.config0[section][key] = value;
		physicsSectionSources[section] = source;
	}

	cbpcPhysicsModified = true;
	if (cbpc)
		cbpc->RefreshParams();
}

/* Collision shapes edited in the view */

void ActorScene::HideCollisionShapes(const std::vector<std::pair<int, int>>& shapes) {
	if (!collision)
		return;

	auto& nodes = collision->GetNodes();
	for (auto& [n, s] : shapes)
		if (n >= 0 && static_cast<size_t>(n) < nodes.size() && s >= 0 && static_cast<size_t>(s) < nodes[n].shapes.size())
			hiddenShapes.insert({nodes[n].name, s});

	multiSelection.clear();
	UpdateCollisionShapes();
	if (view)
		view->Render();
	NotifyCollisionChanged();
}

void ActorScene::RevealAllCollisionShapes() {
	hiddenShapes.clear();
	UpdateCollisionShapes();
	if (view)
		view->Render();
	NotifyCollisionChanged();
}

void ActorScene::ToggleCollisionMultiSelect(int nodeIndex, int shapeIndex) {
	if (!collision || nodeIndex < 0 || shapeIndex < 0)
		return;

	// The first one Ctrl picks becomes the selected shape, which the sliders edit
	if (selNode < 0) {
		SelectCollisionShape(nodeIndex, shapeIndex);
		return;
	}

	const std::pair<int, int> shape{nodeIndex, shapeIndex};
	if (nodeIndex == selNode && shapeIndex == selShape) {
		// Ctrl on the selected one passes the selection on to another of the multi-selection, if there is one
		if (!multiSelection.empty()) {
			const auto next = multiSelection.front();
			multiSelection.erase(multiSelection.begin());
			SelectCollisionShape(next.first, next.second);
		}
		else {
			SelectCollisionShape(-1, -1);
		}
		return;
	}

	auto it = std::find(multiSelection.begin(), multiSelection.end(), shape);
	if (it != multiSelection.end())
		multiSelection.erase(it);
	else
		multiSelection.push_back(shape);

	UpdateCollisionShapes();
	if (view)
		view->Render();
	NotifyCollisionChanged();
}

void ActorScene::ClearCollisionMultiSelect() {
	if (multiSelection.empty())
		return;

	multiSelection.clear();
	UpdateCollisionShapes();
	if (view)
		view->Render();
}

std::vector<std::pair<int, int>> ActorScene::GetSelectedShapes() const {
	std::vector<std::pair<int, int>> shapes;
	if (selNode >= 0 && selShape >= 0)
		shapes.push_back({selNode, selShape});
	for (auto& shape : multiSelection)
		if (std::find(shapes.begin(), shapes.end(), shape) == shapes.end())
			shapes.push_back(shape);
	return shapes;
}

uint8_t ActorScene::GetCollisionNodeRoles(const std::string& bone) const {
	if (!collision)
		return CBPC::RoleNone;
	const CBPC::CollisionNode* node = collision->FindNode(bone);
	return node ? node->roles : CBPC::RoleNone;
}

bool ActorScene::AddCollisionShape(const std::string& bone, bool capsule, uint8_t roles, std::string& errorOut) {
	if (!collision) {
		errorOut = "Load a collision file first.";
		return false;
	}

	// A small one at the bone, along its length for a capsule, to be shaped with the sliders
	CBPC::CollisionShape shape;
	shape.capsule = capsule;
	shape.hasHighWeight = false;
	for (int w = 0; w < 2; w++) {
		shape.points[0].radius[w] = 3.0f;
		shape.points[1].radius[w] = 3.0f;
		shape.points[1].offset[w] = capsule ? Vector3(0.0f, 4.0f, 0.0f) : Vector3();
		shape.points[0].offset[w] = capsule ? Vector3(0.0f, -4.0f, 0.0f) : Vector3();
	}

	// A node the file has keeps the roles it has
	const CBPC::CollisionNode* existing = collision->FindNode(bone);
	const uint8_t nodeRoles = existing && existing->roles != CBPC::RoleNone ? existing->roles : roles;
	if (!(nodeRoles & (CBPC::RoleAffected | CBPC::RoleCollider))) {
		errorOut = "Choose whether the bone pushes (collider) or is pushed (affected).";
		return false;
	}

	BeginEdit(EditCollision, capsule ? "Add capsule" : "Add sphere");
	int newShape = -1;
	if (!collisionSets.empty()) {
		// Into the project's file, which the mix is made from
		CollisionSet& base = collisionSets[0];
		newShape = base.file->AddShape(bone, shape, nodeRoles & (CBPC::RoleAffected | CBPC::RoleCollider));
		base.nodesOn.insert(bone);
		RebuildCollisionMix();
	}
	else {
		newShape = collision->AddShape(bone, shape, nodeRoles & (CBPC::RoleAffected | CBPC::RoleCollider));
		hiddenShapes.clear();
		multiSelection.clear();
		RebuildMirrorNodes();
		if (cbpc)
			cbpc->SetCollisions(collision.get());
	}
	EndEdit();

	if (newShape < 0) {
		errorOut = "The shape couldn't be added to the file.";
		return false;
	}

	// Select the new shape: the last one of its node, or in a mix the project's, which come before the presets'
	auto& nodes = collision->GetNodes();
	for (size_t n = 0; n < nodes.size(); n++)
		if (nodes[n].name == bone && !nodes[n].shapes.empty()) {
			const int last = static_cast<int>(nodes[n].shapes.size()) - 1;
			selNode = -2; // so SelectCollisionShape doesn't take it as already selected
			SelectCollisionShape(static_cast<int>(n), collisionSets.empty() ? last : std::min(newShape, last));
		}

	if (roles & CBPC::RoleAffected) {
		// Only nodes CBPC moves can be pushed
		EnsureCbpcConfig();
		if (GetCbpcSection(bone).empty())
			wxLogWarning("CBPC doesn't move '%s' for this actor (no [ConfigMap] entry), so the new shape can't be pushed; it still pushes if it's a collider.",
						 wxString::FromUTF8(bone));
	}

	UpdateCollisionShapes();
	if (view)
		view->Render();
	NotifyCollisionChanged();
	if (onPresetsChanged)
		onPresetsChanged();
	return true;
}

bool ActorScene::DeleteCollisionShapes(const std::vector<std::pair<int, int>>& shapes) {
	if (!collision || shapes.empty())
		return false;

	BeginEdit(EditCollision, shapes.size() == 1 ? "Delete shape" : "Delete shapes");
	bool ok = false;
	if (!collisionSets.empty()) {
		// Out of the files they came from
		std::map<size_t, std::vector<std::pair<size_t, size_t>>> bySet;
		for (auto& [n, s] : shapes) {
			if (n < 0 || s < 0 || static_cast<size_t>(n) >= mixOrigins.size() || static_cast<size_t>(s) >= mixOrigins[n].size())
				continue;
			const ShapeOrigin& origin = mixOrigins[n][s];
			auto& setNodes = collisionSets[origin.set].file->GetNodes();
			for (size_t i = 0; i < setNodes.size(); i++)
				if (setNodes[i].name == origin.node)
					bySet[origin.set].push_back({i, origin.shape});
		}
		for (auto& [set, list] : bySet)
			ok = collisionSets[set].file->RemoveShapes(list) || ok;
		RebuildCollisionMix();
	}
	else {
		std::vector<std::pair<size_t, size_t>> list;
		for (auto& [n, s] : shapes)
			if (n >= 0 && s >= 0)
				list.push_back({static_cast<size_t>(n), static_cast<size_t>(s)});
		ok = collision->RemoveShapes(list);
		RebuildMirrorNodes();
		if (cbpc)
			cbpc->SetCollisions(collision.get());
	}
	EndEdit();

	selNode = -1;
	selShape = -1;
	selectedBone.clear();
	moreBones.clear();
	multiSelection.clear();
	hiddenShapes.clear();
	UpdateCollisionShapes();
	if (view)
		view->Render();
	NotifyCollisionChanged();
	if (onPresetsChanged)
		onPresetsChanged();
	return ok;
}

std::string ActorScene::DescribeCollisionShape(int nodeIndex, int shapeIndex) const {
	if (!collision || nodeIndex < 0 || static_cast<size_t>(nodeIndex) >= collision->GetNodes().size())
		return {};

	auto& nodes = collision->GetNodes();
	const CBPC::CollisionNode& node = nodes[nodeIndex];
	if (shapeIndex < 0 || static_cast<size_t>(shapeIndex) >= node.shapes.size())
		return {};

	const bool affected = (node.roles & CBPC::RoleAffected) != 0;
	const bool collider = (node.roles & CBPC::RoleCollider) != 0;
	const auto& shape = node.shapes[shapeIndex];

	std::string text = std::string(shape.capsule ? "Capsule" : "Sphere") + " " + std::to_string(shapeIndex + 1) + " of " + std::to_string(node.shapes.size())
					   + " on the bone " + node.name + ", which carries it along rigidly.";

	if (!collisionSets.empty() && static_cast<size_t>(nodeIndex) < mixOrigins.size() && static_cast<size_t>(shapeIndex) < mixOrigins[nodeIndex].size())
		text += " From " + GetCollisionSetLabel(mixOrigins[nodeIndex][shapeIndex].set) + ".";

	if (affected && collider)
		text += "\nRole: both. It's pushed away by colliders and pushes the other affected nodes; it never collides with itself.";
	else if (affected)
		text += "\nRole: affected. Colliders push it away; it doesn't push anything.";
	else if (collider)
		text += "\nRole: collider. It pushes affected nodes away; nothing pushes it, and colliders don't touch each other.";
	else
		text += "\nRole: none. No node list names the bone, so CBPC doesn't use this shape.";

	// The other nodes by role, with shapes
	std::vector<std::string> colliders;
	std::vector<std::string> affectedNodes;
	for (auto& other : nodes) {
		if (other.shapes.empty())
			continue;
		if (other.roles & CBPC::RoleCollider)
			colliders.push_back(other.name);
		if (other.roles & CBPC::RoleAffected)
			affectedNodes.push_back(other.name);
	}

	if (affected) {
		const std::string section = GetCbpcSection(node.name);
		if (section.empty())
			text += "\nCBPC doesn't move this bone for the actor (no [ConfigMap] entry, or MalePhysics is off), so collisions can't push it.";
		else
			text += "\nCBPC moves it with the settings of [" + section + "]; collision penetration, multiplier, friction and elastic there decide how it gives.";

		// What pushes it, as CBPC filters the actor's own colliders
		std::vector<std::string> pushedBy;
		std::vector<std::string> skipped;
		for (auto& name : colliders) {
			const bool ignored = node.ignoreAllSelfColliders || std::find(node.ignoredSelfColliders.begin(), node.ignoredSelfColliders.end(), name) != node.ignoredSelfColliders.end()
								 || std::find(node.ignoredColliders.begin(), node.ignoredColliders.end(), name) != node.ignoredColliders.end()
								 || name.find("Genital") != std::string::npos || name == node.name;
			(ignored ? skipped : pushedBy).push_back(name);
		}

		text += "\nPushed by: " + (pushedBy.empty() ? std::string("nothing of this actor") : JoinNames(pushedBy)) + ".";
		if (!skipped.empty())
			text += "\nNot by: " + JoinNames(skipped) + ".";
		if (node.ignoreAllSelfColliders)
			text += " Its list entry has '@': none of its own actor's colliders push it, only other actors'.";
		text += "\nThe ground pushes it up too, at the skeleton's root.";
	}

	if (collider) {
		std::vector<std::string> pushes;
		for (auto& other : nodes) {
			if (other.shapes.empty() || !(other.roles & CBPC::RoleAffected) || other.name == node.name)
				continue;
			const bool ignored = other.ignoreAllSelfColliders
								 || std::find(other.ignoredSelfColliders.begin(), other.ignoredSelfColliders.end(), node.name) != other.ignoredSelfColliders.end()
								 || std::find(other.ignoredColliders.begin(), other.ignoredColliders.end(), node.name) != other.ignoredColliders.end();
			if (!ignored)
				pushes.push_back(other.name);
		}

		if (node.name.find("Genital") != std::string::npos)
			text += "\nPushes: other actors' affected nodes only. CBPC skips an actor's own genital colliders against its own body, so it does nothing in a "
					"one-actor preview.";
		else
			text += "\nPushes: " + (pushes.empty() ? std::string("no affected node of this actor") : JoinNames(pushes)) + ".";
	}

	text += "\nIt doesn't collide with SMP meshes, armor or the world. SMP collision meshes on a bone CBPC moves follow that bone, though.";
	return text;
}

/* FSMP */

bool ActorScene::LoadFsmpConfig(std::string* errorOut) {
	fsmpLoaded = true;
	fsmpModified = false;
	fsmpConfig = std::make_unique<FsmpJson>();
	fsmpConfig->type = FsmpJson::Type::Object;
	fsmpSourcePath.clear();
	fsmpUnreadPath.clear();
	fsmpFileName = "configs.json";

	// The game's file, or the one saved to the overwrite folder, which Mod Organizer shows the game once it starts again
	auto findFile = [this](const std::string& name) {
		std::string found;
		const std::string data = WithSeparator(Config["GameDataPath"]) + fsmpFolder + name;
		if (FileExists(data))
			found = data;
		const std::string overwrite = GetOverwriteFolder();
		if (!overwrite.empty() && FileExists(overwrite + fsmpFolder + name))
			found = overwrite + fsmpFolder + name;
		return found;
	};

	bool ok = true;
	// Like FSMP: its configs.json, with the in-game menu's userConfigs.json over it
	for (const char* name : {"configs.json", "userConfigs.json"}) {
		const std::string path = findFile(name);
		if (path.empty())
			continue;

		std::string text;
		std::string error;
		FsmpJson json;
		if (!ReadTextFile(path, text) || !FsmpJson::Parse(text, json, &error)) {
			wxLogWarning("FSMP's '%s' couldn't be read: %s", wxString::FromUTF8(path), wxString::FromUTF8(error));
			if (errorOut)
				*errorOut = "FSMP's " + path + " couldn't be read: " + error;
			fsmpUnreadPath = path;
			ok = false;
			continue;
		}

		fsmpConfig->MergeFrom(json);
		fsmpSourcePath = path;
		fsmpFileName = name;
	}

	if (fsmpSourcePath.empty())
		wxLogMessage("FSMP's configs.json wasn't found; the simulation uses FSMP's defaults.");
	else
		wxLogMessage("FSMP settings: %s", wxString::FromUTF8(fsmpSourcePath));

	UpdateFsmpEngine();
	return ok;
}

void ActorScene::UpdateFsmpEngine() {
	auto value = [this](const char* key) {
		double v = 0.0;
		GetFsmpValue(key, v);
		return v;
	};

	Physics::EngineSettings engine;
	engine.numIterations = static_cast<int>(std::lround(value("solver.numIterations")));
	engine.erp = static_cast<float>(value("solver.erp"));
	engine.minFps = static_cast<int>(std::lround(value("solver.min-fps")));
	engine.maxSubSteps = static_cast<int>(std::lround(value("solver.maxSubSteps")));
	engine.fsmpTiming = true;
	engine.clampRotations = value("smp.clampRotations") != 0.0;
	engine.rotationSpeedLimit = static_cast<float>(value("smp.rotationSpeedLimit"));
	engine.unclampedResets = value("smp.unclampedResets") != 0.0;
	engine.unclampedResetAngle = static_cast<float>(value("smp.unclampedResetAngle"));
	engine.windEnabled = value("wind.enabled") != 0.0;
	engine.windStrength = static_cast<float>(value("wind.windStrength"));
	fsmpEngine = engine;

	if (smp)
		smp->SetEngineSettings(fsmpEngine);
}

std::vector<std::string> ActorScene::GetFsmpPresetNames() const {
	std::vector<std::string> names;
	std::vector<std::string> folders{WithSeparator(Config["GameDataPath"]) + fsmpFolder + "configsPresets"};
	const std::string overwrite = GetOverwriteFolder();
	if (!overwrite.empty())
		folders.push_back(overwrite + fsmpFolder + "configsPresets");

	for (auto& folder : folders) {
		if (!wxDirExists(wxString::FromUTF8(folder)))
			continue;
		wxArrayString files;
		wxDir::GetAllFiles(wxString::FromUTF8(folder), &files, "*.json", wxDIR_FILES);
		for (auto& file : files) {
			const std::string name = wxFileName(file).GetName().ToUTF8().data();
			if (std::find(names.begin(), names.end(), name) == names.end())
				names.push_back(name);
		}
	}

	std::sort(names.begin(), names.end());
	return names;
}

bool ActorScene::ApplyFsmpPreset(const std::string& name, std::string& errorOut) {
	std::string path;
	for (auto& folder : {WithSeparator(Config["GameDataPath"]) + fsmpFolder, GetOverwriteFolder().empty() ? std::string() : GetOverwriteFolder() + fsmpFolder})
		if (!folder.empty() && FileExists(folder + "configsPresets\\" + name + ".json"))
			path = folder + "configsPresets\\" + name + ".json";

	std::string text;
	FsmpJson presetJson;
	if (path.empty() || !ReadTextFile(path, text) || !FsmpJson::Parse(text, presetJson, &errorOut)) {
		if (errorOut.empty())
			errorOut = "The preset couldn't be read: " + name;
		return false;
	}

	if (!fsmpConfig)
		LoadFsmpConfig();

	// Like the in-game menu: the preset's values over the settings
	fsmpConfig->MergeFrom(presetJson);
	fsmpModified = true;
	UpdateFsmpEngine();
	NotifyPhysicsChanged();
	return true;
}

bool ActorScene::GetFsmpValue(const std::string& key, double& value) const {
	const FsmpSettingInfo* info = FindFsmpSetting(key);
	value = info ? info->defaultValue : 0.0;

	const FsmpJson* json = fsmpConfig ? fsmpConfig->FindPath(key) : nullptr;
	if (!json)
		return info != nullptr;

	if (json->type == FsmpJson::Type::Number)
		value = json->number;
	else if (json->type == FsmpJson::Type::Bool)
		value = json->boolean ? 1.0 : 0.0;
	return true;
}

void ActorScene::SetFsmpValue(const std::string& key, double value) {
	if (!fsmpConfig)
		LoadFsmpConfig();

	const FsmpSettingInfo* info = FindFsmpSetting(key);
	FsmpJson& json = fsmpConfig->MemberPath(key);
	if (info) {
		value = std::clamp(value, info->min, info->max);
		if (info->kind == FsmpSettingInfo::Kind::Bool) {
			json.type = FsmpJson::Type::Bool;
			json.boolean = value != 0.0;
		}
		else {
			json.type = FsmpJson::Type::Number;
			json.integer = info->kind == FsmpSettingInfo::Kind::Int;
			json.number = json.integer ? std::round(value) : value;
		}
	}
	else {
		json.type = FsmpJson::Type::Number;
		json.number = value;
	}

	fsmpModified = true;
	UpdateFsmpEngine();
}

Physics::EngineStats ActorScene::GetSmpStats() const {
	return smp ? smp->GetStats() : Physics::EngineStats();
}

} // namespace BodyPhysics
