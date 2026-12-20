/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

// Where the physics comes from: the load order, or a preset (a folder or one file) read over it

#include "ActorScene.h"
#include "BodyPhysicsApp.h"
#include "SceneFiles.h"
#include "SceneView.h"
#include "utils/ConfigurationManager.h"

#include <wx/dir.h>
#include <wx/filename.h>

using namespace nifly;

namespace BodyPhysics {

using namespace SceneFiles;

namespace {
bool StartsWithLower(const std::string& lower, const char* prefix) {
	return lower.rfind(prefix, 0) == 0;
}

bool IsCbpcFileName(const std::string& lower) {
	return (StartsWithLower(lower, "cbpconfig") || StartsWithLower(lower, "cbpcmasterconfig") || StartsWithLower(lower, "cbpcollisionconfig")) &&
		   (lower.size() > 4 && (lower.compare(lower.size() - 4, 4, ".txt") == 0 || lower.compare(lower.size() - 4, 4, ".ini") == 0));
}

// An HDT-SMP physics XML: its root is <system>
bool IsSmpXml(const std::string& fileName) {
	std::fstream file;
	PlatformUtil::OpenFileStream(file, fileName, std::ios::in | std::ios::binary);
	if (!file.is_open())
		return false;

	std::string head(4096, '\0');
	file.read(head.data(), static_cast<std::streamsize>(head.size()));
	head.resize(static_cast<size_t>(file.gcount()));
	return Lower(head).find("<system") != std::string::npos;
}

// The SMP XMLs of a folder and below it, leaving out an installer's
std::vector<std::string> FindSmpXmls(const std::string& folder) {
	std::vector<std::string> found;
	wxArrayString files;
	wxDir::GetAllFiles(wxString::FromUTF8(folder), &files, "*.xml", wxDIR_FILES | wxDIR_DIRS);
	for (auto& file : files) {
		const std::string path = file.ToUTF8().data();
		if (Lower(path).find("\\fomod\\") != std::string::npos)
			continue;
		if (IsSmpXml(path))
			found.push_back(path);
	}
	return found;
}

std::string CbpcPluginsOf(const std::string& folder) {
	const wxString chosen = wxString::FromUTF8(folder);
	if (wxDirExists(chosen + "\\SKSE\\Plugins"))
		return WithSeparator(std::string((chosen + "\\SKSE\\Plugins").ToUTF8().data()));
	if (wxDirExists(chosen + "\\Plugins"))
		return WithSeparator(std::string((chosen + "\\Plugins").ToUTF8().data()));
	return WithSeparator(folder);
}
}

ActorScene::PresetContents ActorScene::DescribePreset(const std::string& path) {
	PresetContents contents;
	if (path.empty())
		return contents;

	const wxString wxPath = wxString::FromUTF8(path);
	if (wxFileExists(wxPath)) {
		const std::string name = Lower(FileNameOf(path));
		if (IsCbpcFileName(name)) {
			if (StartsWithLower(name, "cbpcollisionconfig"))
				contents.collisionFile = path;
			else
				contents.cbpcPath = path;
			contents.cbpcFiles = 1;
		}
		else if (name.size() > 4 && name.compare(name.size() - 4, 4, ".xml") == 0 && IsSmpXml(path)) {
			contents.smpPath = path;
			contents.smpXmls = 1;
			contents.softbody = name.find("softbody") != std::string::npos;
		}
		return contents;
	}

	if (!wxDirExists(wxPath))
		return contents;

	// CBPC's files, in the folder's SKSE\Plugins if it's a mod's
	const std::string plugins = CbpcPluginsOf(path);
	wxArrayString cbpcFiles;
	wxDir::GetAllFiles(wxString::FromUTF8(plugins), &cbpcFiles, "CBP*.*", wxDIR_FILES);
	for (auto& file : cbpcFiles)
		if (IsCbpcFileName(Lower(FileNameOf(file.ToUTF8().data()))))
			contents.cbpcFiles++;
	if (contents.cbpcFiles > 0)
		contents.cbpcPath = path;

	const auto xmls = FindSmpXmls(path);
	contents.smpXmls = xmls.size();
	if (!xmls.empty())
		contents.smpPath = path;
	for (auto& xml : xmls)
		if (Lower(FileNameOf(xml)).find("softbody") != std::string::npos)
			contents.softbody = true;
	return contents;
}

std::string ActorScene::GetCbpcPresetDir() const {
	if (cbpcPresetFolder.empty())
		return cbpcCollisionPreset.empty() ? std::string() : WithSeparator(wxFileName(wxString::FromUTF8(cbpcCollisionPreset)).GetPath().ToUTF8().data());
	if (IsCbpcPresetFile())
		return WithSeparator(wxFileName(wxString::FromUTF8(cbpcPresetFolder)).GetPath().ToUTF8().data());
	return cbpcPresetFolder;
}

bool ActorScene::IsCbpcPresetFile() const {
	return !cbpcPresetFolder.empty() && wxFileExists(wxString::FromUTF8(cbpcPresetFolder));
}

/* SMP */

bool ActorScene::SetSmpPreset(const std::string& path, std::string* errorOut) {
	std::map<std::string, std::string> byPath;
	std::map<std::string, std::string> byName;
	if (!path.empty()) {
		const wxString wxPath = wxString::FromUTF8(path);
		if (wxFileExists(wxPath)) {
			if (!IsSmpXml(path)) {
				if (errorOut)
					*errorOut = "That isn't an HDT-SMP physics XML (no <system> in it): " + path;
				return false;
			}
		}
		else if (wxDirExists(wxPath)) {
			const auto xmls = FindSmpXmls(path);
			if (xmls.empty()) {
				if (errorOut)
					*errorOut = "The folder has no HDT-SMP physics XMLs: " + path;
				return false;
			}
			for (auto& xml : xmls) {
				byPath[Lower(PathBelow(xml, path))] = xml;
				byName.emplace(Lower(FileNameOf(xml)), xml);
			}
		}
		else {
			if (errorOut)
				*errorOut = "There's no such file or folder: " + path;
			return false;
		}
	}

	smpPreset = path;
	smpPresetByPath = std::move(byPath);
	smpPresetByName = std::move(byName);
	wxLogMessage("SMP preset: %s", path.empty() ? wxString("(none, the load order's XMLs)") : wxString::FromUTF8(path));

	// The XMLs are read again, from the preset where it has them
	smpXmls.clear();
	selectedSmpXml.clear();
	selectedSmpBone.clear();
	moreSmpBones.clear();
	ClearUndo();
	if (!skeletonLoaded)
		return true;

	InvalidateSmp();
	EnsureSmp();
	Refresh();
	NotifyPhysicsChanged();
	return true;
}

std::string ActorScene::FindSmpPresetFile(const std::string& relPath, bool bodyLink) const {
	if (smpPreset.empty())
		return {};

	const std::string name = Lower(FileNameOf(relPath));
	if (smpPresetByPath.empty() && smpPresetByName.empty()) {
		// One XML: for the link of its name, else for the body's
		if (Lower(FileNameOf(smpPreset)) == name || (bodyLink && !smpPresetLinked))
			return smpPreset;
		return {};
	}

	std::string key = Lower(relPath);
	std::replace(key.begin(), key.end(), '/', '\\');
	if (key.rfind("data\\", 0) == 0)
		key = key.substr(5);
	auto byPath = smpPresetByPath.find(key);
	if (byPath != smpPresetByPath.end())
		return byPath->second;
	auto byName = smpPresetByName.find(name);
	return byName != smpPresetByName.end() ? byName->second : std::string();
}

Part* ActorScene::FindSmpPresetBodyPart() {
	smpPresetLinked = false;
	if (smpPreset.empty() || !smpPresetByName.empty() || !wxFileExists(wxString::FromUTF8(smpPreset)))
		return nullptr;

	const std::string presetName = Lower(FileNameOf(smpPreset));
	for (Part* part : AllParts()) {
		if (!part->modNif)
			continue;
		for (auto& link : Physics::GetPhysicsLinks(part->modNif.get()))
			if (Lower(FileNameOf(link)) == presetName)
				smpPresetLinked = true;
		for (auto& [shape, files] : part->bbpFiles)
			for (auto& file : files)
				if (Lower(FileNameOf(file)) == presetName)
					smpPresetLinked = true;
	}
	if (smpPresetLinked)
		return nullptr;

	// A body with physics of its own, like a Softbody one, takes the preset: the object worn with it is its
	// collisions. Else the object is what moves the body.
	Part* body = parts[static_cast<size_t>(PartKind::Body)].get();
	if (bodyMode == BodyMode::Smp && smpObject && smpObject->modNif && !(body && body->hasSmpLinks))
		return smpObject.get();
	return body;
}

std::vector<std::string> ActorScene::GetSmpLinkedXmls() const {
	std::vector<std::string> xmls;
	auto add = [&xmls](const std::string& xml) {
		for (auto& known : xmls)
			if (StringsEqualInsens(known.c_str(), xml.c_str()))
				return;
		xmls.push_back(xml);
	};
	for (Part* part : AllParts()) {
		if (!part->modNif)
			continue;
		for (auto& link : Physics::GetPhysicsLinks(part->modNif.get()))
			add(link);
		for (auto& [shape, files] : part->bbpFiles)
			for (auto& file : files)
				add(file);
	}
	return xmls;
}

bool ActorScene::IsSmpXmlFromPreset(const std::string& xml) const {
	std::string key = Lower(xml);
	std::replace(key.begin(), key.end(), '/', '\\');
	auto it = smpXmls.find(key);
	return it != smpXmls.end() && it->second.fromPreset;
}

bool ActorScene::ImportSmpXml(const std::string& xml, const std::string& fileName, std::string& errorOut) {
	SmpXmlDoc* doc = FindSmpXml(xml);
	if (!doc) {
		errorOut = "The XML isn't in use: " + xml;
		return false;
	}

	std::string text;
	if (!ReadTextFile(fileName, text) || !IsSmpXml(fileName)) {
		errorOut = "That isn't an HDT-SMP physics XML: " + fileName;
		return false;
	}

	doc->text = text;
	wxLogMessage("HDT-SMP: %s takes the physics of %s (not saved yet).", wxString::FromUTF8(xml), wxString::FromUTF8(fileName));
	RebuildSmpNow();
	NotifyPhysicsChanged();
	return true;
}

void ActorScene::RebuildSmpNow() {
	InvalidateSmp();
	EnsureSmp();
	Refresh();
}

std::string ActorScene::GetSoftbodyXml() const {
	for (auto& xml : GetSmpLinkedXmls())
		if (Lower(FileNameOf(xml)).find("softbody") != std::string::npos)
			return xml;
	// A preset XML on the body takes its place under the body's link
	if (!smpPreset.empty() && Lower(FileNameOf(smpPreset)).find("softbody") != std::string::npos)
		for (auto& [key, doc] : smpXmls)
			if (doc.fromPreset)
				return doc.path;
	return {};
}

bool ActorScene::IsSoftbodyBody(const std::string& setName) {
	const std::string name = Lower(setName);
	if (name.find("softbody") == std::string::npos)
		return false;
	for (const char* other : {"collision", "convert", "breast", "spell", "reference", "1st"})
		if (name.find(other) != std::string::npos)
			return false;
	return true;
}

bool ActorScene::IsSoftbodyCollisionObject(const std::string& setName) {
	const std::string name = Lower(setName);
	return name.find("softbody") != std::string::npos && name.find("collision") != std::string::npos;
}

std::vector<std::string> ActorScene::GetSoftbodyBodies() const {
	std::vector<std::string> bodies;
	for (auto& name : setOrder)
		if (IsSoftbodyBody(name))
			bodies.push_back(name);
	std::sort(bodies.begin(), bodies.end());
	return bodies;
}

std::vector<std::string> ActorScene::GetSoftbodyCollisionObjects() const {
	std::vector<std::string> objects;
	for (auto& name : setOrder)
		if (IsSoftbodyCollisionObject(name))
			objects.push_back(name);
	std::sort(objects.begin(), objects.end());
	return objects;
}

std::vector<std::string> ActorScene::FindSoftbodyXmls() const {
	std::vector<std::string> xmls;
	const wxString folder = wxString::FromUTF8(Config["GameDataPath"] + "meshes\\actors\\character\\character assets");
	if (!wxDirExists(folder))
		return xmls;
	wxArrayString files;
	wxDir::GetAllFiles(folder, &files, "softbody*.xml", wxDIR_FILES);
	for (auto& file : files) {
		const std::string path = file.ToUTF8().data();
		// The body's presets, not the head's XMLs; an empty preset file has nothing in it
		if (Lower(FileNameOf(path)).find("head") == std::string::npos && IsSmpXml(path))
			xmls.push_back(path);
	}
	std::sort(xmls.begin(), xmls.end(), [](const std::string& a, const std::string& b) { return Lower(a) < Lower(b); });
	return xmls;
}

bool ActorScene::HasSoftbody() const {
	return !GetSoftbodyXml().empty();
}

void ActorScene::SelectSoftbodyXml() {
	const std::string xml = GetSoftbodyXml();
	if (xml.empty())
		return;

	for (auto& info : smpBones)
		if (StringsEqualInsens(info.xml.c_str(), xml.c_str()) && info.dynamic) {
			SelectSmpBone(info.xml, info.name);
			return;
		}
}

} // namespace BodyPhysics
