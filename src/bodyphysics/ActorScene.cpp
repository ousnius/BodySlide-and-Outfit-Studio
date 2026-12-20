/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "ActorScene.h"
#include "SceneFiles.h"
#include "BodyPhysicsApp.h"
#include "FsmpConfig.h"
#include "SceneView.h"
#include "files/GameDataStream.h"
#include "utils/ConfigurationManager.h"
#include "utils/PlatformUtil.h"
#include "utils/ProjectUtil.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <regex>
#include <sstream>

#include <wx/dir.h>
#include <wx/filename.h>
#include <wx/log.h>
#include <wx/stdpaths.h>

using namespace nifly;

namespace BodyPhysics {

namespace {
// Shapes of nodes that are pushed away, of nodes that push, and of nodes that do both
const Vector3 colorAffected(1.0f, 0.35f, 0.6f);
const Vector3 colorCollider(0.3f, 0.75f, 1.0f);
const Vector3 colorBoth(0.75f, 0.5f, 1.0f);
// The selected shape and the one on the other side that moves along with it
const Vector3 colorSelected(1.0f, 0.85f, 0.2f);
const Vector3 colorMirror(1.0f, 0.55f, 0.15f);

constexpr float alphaNormal = 0.4f;
constexpr float alphaDimmed = 0.22f;
constexpr float alphaSelected = 0.6f;

// The bodies BodyPhysics knows, and the hands and feet that go with them
const char* const femaleDefaultBody = "CBBE 3BBB Body Amazing";
const char* const femaleHands = "CBBE 3BBB Hands";
const char* const femaleFeet = "CBBE 3BBB Feet";
const char* const maleDefaultBody = "HIMBO Body - SOS High Poly Phys CBPC";
const char* const maleHands = "HIMBO Hands";
const char* const maleFeet = "HIMBO Feet";

const char* const headBoneName = "NPC Head [Head]";

std::string ToLower(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return s;
}

bool Contains(const std::string& lowerText, const char* part) {
	return lowerText.find(part) != std::string::npos;
}

std::string Trimmed(const std::string& s) {
	const size_t first = s.find_first_not_of(" \t\r\n");
	if (first == std::string::npos)
		return {};
	const size_t last = s.find_last_not_of(" \t\r\n");
	return s.substr(first, last - first + 1);
}

bool ReadNifFile(const std::string& fileName, NifFile& nif) {
	std::fstream file;
	PlatformUtil::OpenFileStream(file, fileName, std::ios::in | std::ios::binary);
	return file.good() && nif.Load(file) == 0;
}

// A bone of the skeleton by name, which the game matches regardless of case
AnimBone* FindSkeletonBone(AnimSkeleton& skeleton, const std::string& name) {
	if (AnimBone* bone = skeleton.GetBonePtr(name))
		return bone;

	std::vector<std::string> boneNames;
	skeleton.GetBoneNames(boneNames);
	for (auto& boneName : boneNames)
		if (StringsEqualInsens(boneName.c_str(), name.c_str()))
			return skeleton.GetBonePtr(boneName);

	return nullptr;
}

// Moves the vertices by the sliders, without the zaps and the UV sliders. Like BodySlide's ApplySliders.
void ApplySliderMorphs(const std::string& targetShape, std::vector<Slider>& sliders, DiffDataSets& dataSets, std::vector<Vector3>& verts) {
	const std::vector<float> values = ToggledSliderValues(sliders);

	for (size_t i = 0; i < sliders.size(); i++) {
		auto& slider = sliders[i];
		if (slider.zap || slider.uv)
			continue;

		const float value = slider.invert ? 1.0f - values[i] : values[i];
		for (auto& dataSet : slider.linkedDataSets)
			dataSets.ApplyDiff(dataSet, targetShape, value, &verts);
	}

	for (size_t i = 0; i < sliders.size(); i++)
		if (sliders[i].clamp && values[i] > 0)
			for (auto& dataSet : sliders[i].linkedDataSets)
				dataSets.ApplyClamp(dataSet, targetShape, &verts);
}

// The body part slots (dismember partitions) of a shape
std::set<uint16_t> ShapeSlots(NifFile& nif, NiShape* shape) {
	std::set<uint16_t> slots;
	NiVector<BSDismemberSkinInstance::PartitionInfo> partitions;
	std::vector<int> triParts;
	if (nif.GetShapePartitions(shape, partitions, triParts))
		for (auto& partition : partitions)
			slots.insert(partition.partID);
	return slots;
}

// Whether a shape of a head RaceMenu saved is the character's hair: in a hair slot, skinned to the bones of a
// physics hair, or a hair shader by the name
bool IsHairShape(NifFile& nif, NiShape* shape) {
	for (uint16_t slot : ShapeSlots(nif, shape))
		if (slot == 31 || slot == 41 || slot == 131 || slot == 141)
			return true;

	std::vector<std::string> bones;
	nif.GetShapeBoneList(shape, bones);
	for (auto& bone : bones)
		if (ToLower(bone).rfind("hdt_", 0) == 0)
			return true;

	const std::string name = ToLower(shape->name.get());
	NiShader* shader = nif.GetShader(shape);
	return shader && shader->GetShaderType() == BSLSP_HAIRTINT && (Contains(name, "hair") || Contains(name, "scalp"));
}

// The locomotion animations every actor has, in meshes\actors\character\animations
struct StandardAnimation {
	const char* name;
	const char* female;
	const char* male;
};

const StandardAnimation standardAnimations[] = {
	{"Idle", "female\\mt_idle.hkx", "male\\mt_idle.hkx"},
	{"Walk", "female\\mt_walkforward.hkx", "male\\mt_walkforward.hkx"},
	{"Run", "female\\mt_runforward.hkx", "male\\mt_runforward.hkx"},
	{"Sprint", "female\\mt_sprintforward.hkx", "male\\mt_sprintforward.hkx"},
	{"Sneak Walk", "sneakwalk_forward.hkx", "sneakwalk_forward.hkx"},
	{"Sneak Run", "sneakrun_forward.hkx", "sneakrun_forward.hkx"},
};

// Whether a mesh file links HDT-SMP physics, by the name of the extra data, which is in its header's string table
bool FileHasSmpLink(const wxString& fileName) {
	static const char marker[] = "HDT Skinned Mesh Physics Object";

	std::ifstream file(fileName.fn_str(), std::ios::binary);
	if (!file)
		return false;

	std::string data(256 * 1024, '\0');
	file.read(data.data(), static_cast<std::streamsize>(data.size()));
	data.resize(static_cast<size_t>(file.gcount()));
	return data.find(marker) != std::string::npos;
}

// The conditions and priority of the [Options] of a CBPC collision config
void ReadCollisionFileOptions(const wxString& fileName, std::string& conditions, int& priority) {
	conditions.clear();
	priority = 50;

	std::ifstream file(fileName.fn_str());
	std::string section;
	std::string line;
	while (std::getline(file, line)) {
		const size_t comment = line.find('#');
		if (comment != std::string::npos)
			line.erase(comment);

		line = Trimmed(line);
		if (line.empty())
			continue;

		if (line[0] == '[') {
			section = line;
			continue;
		}

		if (section != "[Options]")
			continue;

		const size_t equals = line.find('=');
		if (equals == std::string::npos)
			continue;

		const std::string key = Trimmed(line.substr(0, equals));
		const std::string value = Trimmed(line.substr(equals + 1));
		if (key == "Conditions")
			conditions = value;
		else if (key == "Priority")
			priority = std::atoi(value.c_str());
	}
}

size_t CountAndItems(const std::string& conditions) {
	if (conditions.empty())
		return 0;

	size_t count = 1;
	for (size_t pos = conditions.find(" AND "); pos != std::string::npos; pos = conditions.find(" AND ", pos + 5))
		count++;
	return count;
}

// BodySlide's own choices, for choosing the same body and preset by default
std::string BodySlideSetting(const char* name) {
	ConfigurationManager bodySlideConfig;
	if (bodySlideConfig.LoadConfig(wxGetApp().GetBodySlidePath() + "/BodySlide.xml", "BodySlideConfig") != 0)
		return {};
	return bodySlideConfig[name];
}
}

void ReadCollisionConfigOptions(const std::string& fileName, std::string& conditions, int& priority) {
	ReadCollisionFileOptions(wxString::FromUTF8(fileName), conditions, priority);
}

const char* PartName(PartKind kind) {
	switch (kind) {
		case PartKind::Body: return "Body";
		case PartKind::Hands: return "Hands";
		case PartKind::Feet: return "Feet";
		case PartKind::Head: return "Head";
		case PartKind::Hair: return "Hair";
		case PartKind::Outfit: return "Outfit";
		case PartKind::SmpObject: return "SMP Object";
	}
	return "";
}

ActorScene::ActorScene(SceneView* inView)
	: view(inView) {
	// Where the physics comes from is chosen when the program starts (BodyPhysicsFrame), not taken from last time
}

ActorScene::~ActorScene() {
	// The simulations hold pointers into the skinning, which points at the skeleton
	StopCbpcSimulation();
	smp.reset();
}

Part& ActorScene::GetPartRef(PartKind kind) {
	return *parts[static_cast<size_t>(kind)];
}

std::vector<Part*> ActorScene::AllParts() const {
	std::vector<Part*> all;
	for (auto& part : parts)
		if (part)
			all.push_back(part.get());
	for (auto& outfit : outfits)
		all.push_back(outfit.get());
	if (genitals)
		all.push_back(genitals.get());
	if (smpObject)
		all.push_back(smpObject.get());
	return all;
}

std::vector<std::string> ActorScene::MeshNames(const Part& part) const {
	std::vector<std::string> names;
	for (auto& shapeName : part.shapeNames)
		names.push_back(MeshName(part, shapeName));
	return names;
}

void ActorScene::ReleasePart(Part& part) {
	// The SMP world points into the part
	InvalidateSmp();
	if (view)
		view->RemoveShapes(MeshNames(part));
}

/* Setup */

void ActorScene::ScanProjects() {
	setFiles.clear();
	setOrder.clear();

	const std::string projectPath = ProjectUtil::GetProjectPath();
	wxLogMessage("Reading BodySlide's projects in '%s'...", wxString::FromUTF8(projectPath));

	wxArrayString files;
	wxDir::GetAllFiles(wxString::FromUTF8(projectPath) + "/SliderSets", &files, "*.osp");
	wxDir::GetAllFiles(wxString::FromUTF8(projectPath) + "/SliderSets", &files, "*.xml");

	for (auto& file : files) {
		const std::string fileName{file.ToUTF8()};

		SliderSetFile doc;
		doc.Open(fileName);
		if (doc.fail())
			continue;

		std::vector<std::string> names;
		doc.GetSetNamesUnsorted(names, false);
		for (auto& name : names) {
			if (setFiles.find(name) != setFiles.end())
				continue;

			setFiles[name] = fileName;
			setOrder.push_back(name);
		}
	}

	groups.LoadGroups(projectPath + "/SliderGroups");
	wxLogMessage("Found %zu projects.", setOrder.size());
}

bool ActorScene::SetSex(Sex newSex) {
	StopCbpcSimulation();
	ClearOutfits();
	if (genitals) {
		ReleasePart(*genitals);
		genitals.reset();
	}
	genitalsId.clear();
	if (smpObject) {
		ReleasePart(*smpObject);
		smpObject.reset();
	}
	smpObjectName.clear();
	cbpcBodySet.clear();
	for (size_t i = 0; i < PartCount; i++)
		ClearPart(static_cast<PartKind>(i));

	// The other sex has other bones, so the CBPC configs are read for it again
	cbpcConfigLoaded = false;
	cbpcPhysicsModified = false;
	cbpcEditedSettings.clear();
	DropMixSources(false, true);
	selectedBone.clear();
	moreBones.clear();
	selectedSmpXml.clear();
	selectedSmpBone.clear();
	moreSmpBones.clear();
	ClearUndo();

	// The new body stands where the camera expects it
	bodyTransform = MatTransform();

	// The sex's own body mode is set again once its body is loaded
	bodyMode = BodyMode::Cbpc;
	cbpcStatus.clear();

	sex = newSex;
	bodySet.clear();

	// The skinning goes with the meshes, so the skeleton can be replaced. BodySlide's skeleton is the one the bodies
	// are bound to, so they keep their shape at rest, and its Havok skeleton is what the animations are read against.
	Config.SetValue("Anim/DefaultSkeletonReference", IsFemale() ? "res/skeleton_female_sse.nif" : "res/skeleton_male_sse.nif");

	wxString error;
	skeletonLoaded = LoadDefaultSkeletonReference(skeleton, &error) == 0;
	if (!skeletonLoaded) {
		wxLogError("The skeleton couldn't be loaded: %s", error);
		return false;
	}

	// The game's skeleton (XPMSSE) has bones BodySlide's doesn't, like the knee bones outfits' physics hang colliders on.
	// They're added under their parents, which follow the pose.
	const std::string gameSkeleton = GetGameSkeletonPath();
	NifFile gameNif;
	if (PlatformUtil::FileExists(gameSkeleton) && ReadNifFile(gameSkeleton, gameNif)) {
		size_t added = 0;
		for (auto node : gameNif.GetNodes()) {
			const std::string name = node->name.get();
			if (name.empty() || skeleton.GetBonePtr(name))
				continue;

			if (skeleton.LoadCustomBoneFromNif(&gameNif, name))
				added++;
		}

		wxLogMessage("Skeleton: BodySlide's, with %zu bones of the game's skeleton '%s'.", added, wxString::FromUTF8(gameSkeleton));
	}

	// The other sex walks and runs differently, and the animations are read against the new skeleton
	if (posesLoaded)
		RefreshStandardAnimations();

	ApplySkeletonPose();
	UpdateCollisionShapes();
	if (view)
		view->Render();

	NotifyPhysicsChanged();
	return true;
}

/* Parts */

void ActorScene::ClearPart(PartKind kind) {
	auto& part = parts[static_cast<size_t>(kind)];
	if (!part)
		return;

	ReleasePart(*part);
	part.reset();
	UpdatePump();
}

std::unique_ptr<Part> ActorScene::ReadProject(PartKind kind, const std::string& setName) {
	auto file = setFiles.find(setName);
	if (file == setFiles.end()) {
		wxLogWarning("BodySlide has no project '%s'.", wxString::FromUTF8(setName));
		return nullptr;
	}

	auto part = std::make_unique<Part>();
	part->kind = kind;
	part->label = setName;
	part->fromSliderSet = true;
	part->meshPrefix = kind == PartKind::Outfit ? "Outfit" + std::to_string(++nextOutfitId) + "|" : std::string(PartName(kind)) + "|";

	SliderSetFile doc(file->second);
	if (doc.fail() || doc.GetSet(setName, part->sliderSet) != 0) {
		wxLogWarning("The project '%s' couldn't be read from '%s'.", wxString::FromUTF8(setName), wxString::FromUTF8(file->second));
		return nullptr;
	}

	part->sliderSet.SetBaseDataPath(ProjectUtil::GetProjectPath() + PathSepStr + "ShapeData");
	part->nifPath = part->sliderSet.GetInputFileName();

	part->baseNif = std::make_unique<NifFile>();
	if (!ReadNifFile(part->nifPath, *part->baseNif)) {
		wxLogWarning("The mesh of project '%s' couldn't be loaded: %s", wxString::FromUTF8(setName), wxString::FromUTF8(part->nifPath));
		return nullptr;
	}

	part->sliderSet.LoadSetDiffData(part->dataSets);
	part->sliders.AddSlidersInSet(part->sliderSet);

	wxLogMessage("%s: project '%s' (%s)", PartName(kind), wxString::FromUTF8(setName), wxString::FromUTF8(part->nifPath));
	return part;
}

bool ActorScene::LoadProjectPart(PartKind kind, const std::string& setName) {
	ClearPart(kind);

	auto part = ReadProject(kind, setName);
	if (!part)
		return false;

	parts[static_cast<size_t>(kind)] = std::move(part);
	return true;
}

bool ActorScene::LoadNifPart(PartKind kind, const std::string& filePath) {
	if (filePath.empty()) {
		ClearPart(kind);
		Refresh();
		return true;
	}

	auto part = std::make_unique<Part>();
	part->kind = kind;
	part->label = wxFileName(wxString::FromUTF8(filePath)).GetFullName().ToUTF8().data();
	part->nifPath = filePath;
	part->meshPrefix = std::string(PartName(kind)) + "|";

	part->baseNif = std::make_unique<NifFile>();
	if (!ReadNifFile(filePath, *part->baseNif)) {
		wxLogWarning("%s: the mesh couldn't be loaded: %s", PartName(kind), wxString::FromUTF8(filePath));
		return false;
	}

	// The part worn stays when the file doesn't load
	ClearPart(kind);

	wxLogMessage("%s: %s", PartName(kind), wxString::FromUTF8(filePath));
	parts[static_cast<size_t>(kind)] = std::move(part);

	BuildPartMeshes(GetPartRef(kind));
	UpdateCollisionShapes();
	if (view)
		view->Render();
	return true;
}

void ActorScene::ComputeZaps(Part& part) {
	part.zapIndices.clear();
	if (!part.fromSliderSet)
		return;

	auto& sliders = part.sliders.slidersBig;
	const std::vector<float> values = ToggledSliderValues(sliders);

	for (auto it = part.sliderSet.ShapesBegin(); it != part.sliderSet.ShapesEnd(); ++it) {
		std::vector<uint16_t> indices;
		for (size_t i = 0; i < sliders.size(); i++)
			if (sliders[i].zap && !sliders[i].uv && values[i] > 0.0f)
				for (auto& dataSet : sliders[i].linkedDataSets)
					part.dataSets.GetDiffIndices(dataSet, it->second.targetShape, indices);

		std::sort(indices.begin(), indices.end());
		indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
		if (!indices.empty())
			part.zapIndices[it->first] = std::move(indices);
	}
}

void ActorScene::BuildPartMeshes(Part& part) {
	// The simulation and the skinning are of the NIF about to be replaced
	ReleasePart(part);

	part.shapeNames.clear();
	part.morphedVerts.clear();
	part.anim.reset();

	ComputeZaps(part);

	part.modNif = std::make_unique<NifFile>();
	part.modNif->CopyFrom(*part.baseNif);

	const bool keepZapped = part.fromSliderSet && part.sliderSet.KeepZappedShapes();
	for (auto& [shapeName, indices] : part.zapIndices) {
		auto shape = part.modNif->FindBlockByName<NiShape>(shapeName);
		if (shape && part.modNif->DeleteVertsForShape(shape, indices) && !keepZapped)
			part.modNif->DeleteShape(shape);
	}

	// RaceMenu saves the hair the character wears with the head, which is left out for the hair chosen instead
	if (part.kind == PartKind::Head && hideHeadHair) {
		std::vector<std::string> hairShapes;
		for (auto shape : part.modNif->GetShapes())
			if (IsHairShape(*part.modNif, shape))
				hairShapes.push_back(shape->name.get());

		for (auto& name : hairShapes) {
			wxLogMessage("Head: left out the hair shape '%s'.", wxString::FromUTF8(name));
			part.modNif->DeleteShape(part.modNif->FindBlockByName<NiShape>(name));
		}
	}

	part.shapeNames = part.modNif->GetShapeNames();

	part.slots.clear();
	for (auto shape : part.modNif->GetShapes()) {
		auto shapeSlots = ShapeSlots(*part.modNif, shape);
		part.slots.insert(shapeSlots.begin(), shapeSlots.end());
	}

	part.anim = std::make_unique<AnimInfo>(skeleton);
	part.anim->LoadFromNif(part.modNif.get());
	if (part.kind == PartKind::Head || part.kind == PartKind::Hair)
		AttachLooseBonesToHead(part);

	// The physics XMLs the game gives shapes by their names, as FSMP does: only for a NIF without a link of its own
	LoadDefaultBbps();
	part.bbpFiles.clear();
	const bool ownLink = Physics::HasPhysicsLinks(part.modNif.get(), {});
	for (auto& shapeName : part.shapeNames) {
		if (ownLink)
			break;
		auto bbp = defaultBbps.find(shapeName);
		if (bbp != defaultBbps.end())
			part.bbpFiles[shapeName].push_back(bbp->second);
	}

	part.hasSmpLinks = Physics::HasPhysicsLinks(part.modNif.get(), part.bbpFiles);

	if (view)
		view->AddNif(part.modNif.get(), part.meshPrefix);

	MorphPart(part);
	ApplyPartVisibility(part);

	// Loading the skinning may have added bones of the mesh to the skeleton, which take the pose too
	ApplySkeletonPose();

	SkinPart(part);

	if (part.kind == PartKind::Outfit)
		UpdateCoverage();

	UpdatePump();
}

void ActorScene::AttachLooseBonesToHead(Part& part) {
	// The bones a mesh adds to the skeleton, with a shape that's skinned to each
	std::vector<AnimBone*> customBones;
	std::unordered_map<AnimBone*, std::string> boneShapes;
	for (auto& [shapeName, skin] : part.anim->shapeSkinning) {
		for (auto& boneName : skin.boneNames) {
			AnimBone* bone = skeleton.GetBonePtr(boneName.first);
			if (bone && !bone->isStandardBone && boneShapes.find(bone) == boneShapes.end()) {
				boneShapes[bone] = shapeName;
				customBones.push_back(bone);
			}
		}
	}

	customBones = SortBonesParentsFirst(customBones);

	// A head RaceMenu saved has the nodes of its mouth and hair bones somewhere else than where the skin was bound
	// to them, which would drag their vertices away. The skin tells where they belong.
	for (AnimBone* bone : customBones)
		if (part.anim->BoneHasInconsistentTransforms(boneShapes[bone], bone->boneName))
			part.anim->RecalcCustomBoneXFormsFromSkin(boneShapes[bone], bone->boneName);

	// Those nodes are at the root rather than under the head, so they'd stay put while the head moves
	AnimBone* head = skeleton.GetBonePtr(headBoneName);
	AnimBone* root = skeleton.GetRootBonePtr();
	if (!head)
		return;

	for (AnimBone* bone : customBones) {
		bool underSkeletonBone = false;
		for (AnimBone* parent = bone->parent; parent && parent != root; parent = parent->parent) {
			if (parent->isStandardBone) {
				underSkeletonBone = true;
				break;
			}
		}

		if (underSkeletonBone)
			continue;

		const MatTransform global = bone->xformToGlobal;
		bone->SetParentBone(head);
		bone->SetTransformBoneToParent(head->xformToGlobal.InverseTransform().ComposeTransforms(global));
	}
}

void ActorScene::ApplyPresetToPart(Part& part) {
	if (!part.fromSliderSet)
		return;

	Part* body = parts[static_cast<size_t>(PartKind::Body)].get();
	if (&part == body || !body || !body->fromSliderSet) {
		part.sliders.InitializeSliders(preset);
		return;
	}

	// The hands and feet take the values of the body's preset, slider by slider
	for (auto& slider : part.sliders.slidersBig)
		slider.value = body->sliders.GetBigPresetValue(preset, slider.name, slider.defValue);
	for (auto& slider : part.sliders.slidersSmall)
		slider.value = body->sliders.GetSmallPresetValue(preset, slider.name, slider.defValue);
}

void ActorScene::MorphPart(Part& part) {
	part.morphedVerts.clear();

	std::unordered_map<std::string, std::string> targets;
	if (part.fromSliderSet)
		for (auto it = part.sliderSet.ShapesBegin(); it != part.sliderSet.ShapesEnd(); ++it)
			targets[it->first] = it->second.targetShape;

	const bool genWeights = part.fromSliderSet && part.sliderSet.GenWeights();

	for (auto shape : part.baseNif->GetShapes()) {
		const std::string name = shape->name.get();
		if (!part.modNif->FindBlockByName<NiShape>(name))
			continue;

		std::vector<Vector3> verts;
		if (!part.baseNif->GetVertsForShape(shape, verts))
			continue;

		auto target = targets.find(name);
		if (target != targets.end()) {
			std::vector<Vector3> high = verts;
			ApplySliderMorphs(target->second, part.sliders.slidersBig, part.dataSets, high);

			if (genWeights) {
				std::vector<Vector3> low = verts;
				ApplySliderMorphs(target->second, part.sliders.slidersSmall, part.dataSets, low);
				for (size_t i = 0; i < verts.size(); i++)
					verts[i] = high[i] * (weight / 100.0f) + low[i] * ((100.0f - weight) / 100.0f);
			}
			else {
				verts = std::move(high);
			}
		}

		// Like the NIF shown, without the zapped vertices
		auto zap = part.zapIndices.find(name);
		if (zap != part.zapIndices.end())
			for (auto index = zap->second.rbegin(); index != zap->second.rend(); ++index)
				if (*index < verts.size())
					verts.erase(verts.begin() + *index);

		part.morphedVerts[name] = std::move(verts);
	}

	// Collide with the shapes as the sliders have them
	if (smp)
		for (auto& [name, verts] : part.morphedVerts)
			smp->SetShapeVertices(name, verts);
}

void ActorScene::SkinPart(Part& part) {
	if (!part.anim || !part.modNif)
		return;

	// A mesh that isn't drawn isn't skinned: a body below an outfit, a group switched off
	if (view && !(part.visible && !part.covered && IsPartShown(part))) {
		part.skinStale = true;
		return;
	}
	part.skinStale = false;

	// CBPC moves the bones of the body, HDT-SMP the bones of the meshes in its world
	const AnimPoseOverrideMap* overrides = nullptr;
	if (cbpcRunning && cbpc && part.cbpcEnabled && !cbpc->GetOverrides().empty())
		overrides = &cbpc->GetOverrides();

	if (smp && smp->IsActive() && !smp->PoseOverrides().empty()) {
		if (!overrides) {
			overrides = &smp->PoseOverrides();
		}
		else {
			if (!mergedReady) {
				mergedOverrides = *overrides;
				for (auto& [bone, xform] : smp->PoseOverrides())
					mergedOverrides[bone] = xform;
				mergedReady = skinningAll;
			}
			overrides = &mergedOverrides;
		}
	}

	std::vector<Vector3> verts;
	std::vector<Matrix3> rotations;
	for (auto& [name, morphed] : part.morphedVerts) {
		auto shape = part.modNif->FindBlockByName<NiShape>(name);
		if (!shape)
			continue;

		const std::string meshName = MeshName(part, name);
		verts = morphed;
		rotations.clear();
		std::vector<Matrix3>* outRotations = view && view->WantsPoseRotations(meshName) ? &rotations : nullptr;

		// The skinning indexes the vertices of the NIF it was loaded from
		auto t0 = frameStats.Now();
		if (shape->IsSkinned() && verts.size() == shape->GetNumVertices())
			ApplySkinningToVerts(*part.anim, shape, false, overrides, verts, outRotations);
		frameStats.Add(FrameStats::Skinning, t0);

		t0 = frameStats.Now();
		if (view)
			view->UpdateMesh(meshName, verts, outRotations);
		frameStats.Add(FrameStats::Normals, t0);
	}
}

void ActorScene::SkinAll() {
	skinningAll = true;
	mergedReady = false;
	for (Part* part : AllParts())
		SkinPart(*part);
	skinningAll = false;
	mergedReady = false;
}

void ActorScene::ApplyPartVisibility(Part& part) {
	if (!view)
		return;

	const bool shown = part.visible && !part.covered && IsPartShown(part);
	if (shown && part.skinStale)
		SkinPart(part);

	for (auto& name : part.shapeNames)
		view->SetShapeVisible(MeshName(part, name), shown);
}

void ActorScene::UpdateCoverage() {
	// The slots the outfits shown take
	std::set<uint16_t> taken;
	if (hideCoveredParts)
		for (auto& outfit : outfits)
			if (outfit->visible)
				taken.insert(outfit->slots.begin(), outfit->slots.end());

	auto takes = [&taken](std::initializer_list<uint16_t> slots) {
		for (uint16_t slot : slots)
			if (taken.count(slot))
				return true;
		return false;
	};

	// Body 32, hands 33, feet 37, hair 31 and long hair 41, like the game hides them under armor
	const std::pair<PartKind, bool> coverage[] = {
		{PartKind::Body, takes({32})},
		{PartKind::Hands, takes({33})},
		{PartKind::Feet, takes({37})},
		{PartKind::Hair, takes({31, 41})},
	};

	for (auto& [kind, covered] : coverage) {
		auto& part = parts[static_cast<size_t>(kind)];
		if (part && part->covered != covered) {
			part->covered = covered;
			ApplyPartVisibility(*part);
		}
	}
}

void ActorScene::SetPartVisible(PartKind kind, bool visible) {
	auto& part = parts[static_cast<size_t>(kind)];
	if (!part)
		return;

	part->visible = visible;
	ApplyPartVisibility(*part);
	if (view)
		view->Render();
}

void ActorScene::Refresh() {
	EnsureSmp();
	SkinAll();
	auto t0 = frameStats.Now();
	UpdateCollisionShapes();
	UpdateSkeletonOverlay();
	frameStats.Add(FrameStats::Shapes, t0);
	t0 = frameStats.Now();
	if (view)
		view->Render();
	frameStats.Add(FrameStats::Drawing, t0);
}

/* Outfits */

std::vector<std::string> ActorScene::GetProjectGroups() const {
	std::set<std::string> names;
	const_cast<SliderSetGroupCollection&>(groups).GetAllGroups(names);

	std::vector<std::string> sorted(names.begin(), names.end());
	std::sort(sorted.begin(), sorted.end(), [](const std::string& a, const std::string& b) { return ToLower(a) < ToLower(b); });
	return sorted;
}

std::vector<std::string> ActorScene::GetProjects(const std::string& group, const std::string& filter) const {
	std::vector<std::string> names;
	if (group.empty()) {
		names = setOrder;
	}
	else {
		std::vector<std::string> members;
		const_cast<SliderSetGroupCollection&>(groups).GetGroupMembers(group, members);
		for (auto& member : members)
			if (setFiles.find(member) != setFiles.end() && std::find(names.begin(), names.end(), member) == names.end())
				names.push_back(member);
	}

	// The genitals are chosen as a body part, on the CBPC and SMP pages
	names.erase(std::remove_if(names.begin(), names.end(), [](const std::string& name) { return IsGenitalProject(name); }), names.end());

	const std::string lowerFilter = ToLower(filter);
	if (!lowerFilter.empty())
		names.erase(std::remove_if(names.begin(), names.end(), [&lowerFilter](const std::string& name) { return !Contains(ToLower(name), lowerFilter.c_str()); }),
					names.end());

	std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) { return ToLower(a) < ToLower(b); });
	return names;
}

bool ActorScene::AddOutfit(const std::string& setName) {
	if (!skeletonLoaded)
		return false;

	auto outfit = ReadProject(PartKind::Outfit, setName);
	if (!outfit)
		return false;

	// The outfit takes the body's preset, slider by slider, like BodySlide builds it with the preset
	ApplyPresetToPart(*outfit);

	outfits.push_back(std::move(outfit));
	BuildPartMeshes(*outfits.back());

	UpdateCollisionShapes();
	if (view)
		view->Render();

	NotifyPhysicsChanged();
	return true;
}

void ActorScene::RemoveOutfit(size_t index) {
	if (index >= outfits.size())
		return;

	ReleasePart(*outfits[index]);
	outfits.erase(outfits.begin() + index);

	UpdateCoverage();
	UpdatePump();
	Refresh();
	NotifyPhysicsChanged();
}

void ActorScene::ClearOutfits() {
	for (auto& outfit : outfits)
		ReleasePart(*outfit);

	outfits.clear();
	UpdateCoverage();
	UpdatePump();
}

void ActorScene::SetOutfitVisible(size_t index, bool visible) {
	if (index >= outfits.size())
		return;

	outfits[index]->visible = visible;
	ApplyPartVisibility(*outfits[index]);
	UpdateCoverage();
	if (view)
		view->Render();

	// Whether CBPC can be edited depends on what's worn
	NotifyPhysicsChanged();
}

void ActorScene::SetOutfitSmp(size_t index, bool enable) {
	if (index >= outfits.size())
		return;

	outfits[index]->smpWanted = enable;

	// The world is built again with or without it
	InvalidateSmp();
	Refresh();
	NotifyPhysicsChanged();
}

void ActorScene::SetOutfitCbpc(size_t index, bool enable) {
	if (index >= outfits.size())
		return;

	outfits[index]->cbpcEnabled = enable;
	SkinPart(*outfits[index]);
	if (view)
		view->Render();
}

void ActorScene::SetHideCoveredParts(bool hide) {
	hideCoveredParts = hide;
	UpdateCoverage();
	if (view)
		view->Render();
}

/* Body */

std::vector<std::string> ActorScene::GetBodyChoices(Sex forSex) const {
	std::vector<std::string> choices;
	for (auto& name : setOrder) {
		const std::string lower = ToLower(name);
		if (Contains(lower, "1st"))
			continue;

		if (forSex == Sex::Female) {
			if (Contains(lower, "3bbb body") || Contains(lower, "3ba body") || IsSoftbodyBody(name))
				choices.push_back(name);
		}
		else if (Contains(lower, "himbo body") && !Contains(lower, "resource")) {
			choices.push_back(name);
		}
	}

	std::sort(choices.begin(), choices.end(), [](const std::string& a, const std::string& b) { return ToLower(a) < ToLower(b); });
	return choices;
}

std::string ActorScene::GetDefaultBody(Sex forSex) const {
	const auto choices = GetBodyChoices(forSex);
	if (choices.empty())
		return {};

	auto has = [&choices](const std::string& name) { return std::find(choices.begin(), choices.end(), name) != choices.end(); };

	// The body BodySlide has chosen, if it's one of them
	const std::string bodySlideOutfit = BodySlideSetting("SelectedOutfit");
	if (!bodySlideOutfit.empty() && has(bodySlideOutfit))
		return bodySlideOutfit;

	const char* known = forSex == Sex::Female ? femaleDefaultBody : maleDefaultBody;
	if (has(known))
		return known;

	return choices.front();
}

bool ActorScene::LoadBody(const std::string& newBodySet) {
	if (!skeletonLoaded)
		return false;

	const bool loaded = LoadProjectPart(PartKind::Body, newBodySet);
	bodySet = loaded ? newBodySet : std::string();

	if (!LoadProjectPart(PartKind::Hands, IsFemale() ? femaleHands : maleHands))
		ClearPart(PartKind::Hands);
	if (!LoadProjectPart(PartKind::Feet, IsFemale() ? femaleFeet : maleFeet))
		ClearPart(PartKind::Feet);

	// The presets BodySlide lists for the body, by its groups
	if (loaded) {
		auto& body = GetPartRef(PartKind::Body);
		std::vector<std::string> groupNames;
		groups.GetOutfitGroups(bodySet, groupNames);
		body.sliders.ClearPresets();
		body.sliders.LoadPresets(ProjectUtil::GetProjectPath() + "/SliderPresets", bodySet, groupNames, groupNames.empty());
	}

	const auto presetNames = GetPresetNames();
	if (std::find(presetNames.begin(), presetNames.end(), preset) == presetNames.end()) {
		const std::string bodySlidePreset = BodySlideSetting("SelectedPreset");
		preset = std::find(presetNames.begin(), presetNames.end(), bodySlidePreset) != presetNames.end() ? bodySlidePreset : std::string();
	}

	for (PartKind kind : {PartKind::Body, PartKind::Hands, PartKind::Feet}) {
		auto& part = parts[static_cast<size_t>(kind)];
		if (!part)
			continue;

		ApplyPresetToPart(*part);
		BuildPartMeshes(*part);
	}

	// The outfits, the genitals and the SMP object take the preset of the new body
	for (auto& outfit : outfits) {
		ApplyPresetToPart(*outfit);
		BuildPartMeshes(*outfit);
	}
	if (genitals && genitals->fromSliderSet) {
		ApplyPresetToPart(*genitals);
		BuildPartMeshes(*genitals);
	}
	if (smpObject) {
		ApplyPresetToPart(*smpObject);
		BuildPartMeshes(*smpObject);
	}

	UpdateCoverage();
	UpdateCollisionShapes();
	if (view)
		view->Render();

	return loaded;
}

std::vector<std::string> ActorScene::GetPresetNames() {
	std::vector<std::string> names;
	auto& body = parts[static_cast<size_t>(PartKind::Body)];
	if (body && body->fromSliderSet)
		body->sliders.GetPresetNames(names);

	std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) { return ToLower(a) < ToLower(b); });
	return names;
}

void ActorScene::SetPreset(const std::string& presetName) {
	preset = presetName;

	for (Part* part : AllParts()) {
		if (!part->fromSliderSet)
			continue;

		ApplyPresetToPart(*part);

		// Zaps change the mesh, everything else only moves its vertices
		auto zapsBefore = part->zapIndices;
		ComputeZaps(*part);
		if (part->zapIndices != zapsBefore) {
			BuildPartMeshes(*part);
		}
		else {
			MorphPart(*part);
			SkinPart(*part);
		}
	}

	UpdateCollisionShapes();
	if (view)
		view->Render();
}

void ActorScene::SetWeight(int newWeight) {
	weight = std::clamp(newWeight, 0, 100);

	// CBPC blends its settings by the actor's weight
	if (cbpc)
		cbpc->SetWeight(static_cast<float>(weight));

	for (Part* part : AllParts()) {
		if (part->fromSliderSet) {
			MorphPart(*part);
			SkinPart(*part);
		}
	}

	UpdateCollisionShapes();
	if (view)
		view->Render();
}

/* Head and hair */

std::string ActorScene::GetHeadFolder() const {
	return Config["GameDataPath"] + "SKSE\\Plugins\\CharGen";
}

std::vector<std::string> ActorScene::FindHeads() const {
	std::vector<std::string> heads;
	const wxString folder = wxString::FromUTF8(GetHeadFolder());
	if (!wxDir::Exists(folder))
		return heads;

	wxArrayString files;
	wxDir::GetAllFiles(folder, &files, "*.nif");
	for (auto& file : files) {
		wxFileName name(file);
		name.MakeRelativeTo(folder);
		heads.push_back(name.GetFullPath().ToUTF8().data());
	}

	std::sort(heads.begin(), heads.end(), [](const std::string& a, const std::string& b) { return ToLower(a) < ToLower(b); });
	return heads;
}

bool ActorScene::LoadHead(const std::string& filePath) {
	return LoadNifPart(PartKind::Head, filePath);
}

void ActorScene::SetHideHeadHair(bool hide) {
	if (hide == hideHeadHair)
		return;

	hideHeadHair = hide;

	// The head is built again with or without its hair
	auto& head = parts[static_cast<size_t>(PartKind::Head)];
	if (!head || !head->baseNif)
		return;

	BuildPartMeshes(*head);
	UpdateCollisionShapes();
	if (view)
		view->Render();
}

std::string ActorScene::GetHairFolder() const {
	return Config["GameDataPath"] + "meshes\\actors\\character\\character assets\\hair";
}

std::vector<std::string> ActorScene::FindSmpHairs() const {
	std::vector<std::string> hairs;
	const wxString folder = wxString::FromUTF8(GetHairFolder());
	if (!wxDir::Exists(folder))
		return hairs;

	wxArrayString files;
	wxDir::GetAllFiles(folder, &files, "*.nif");
	for (auto& file : files) {
		if (!FileHasSmpLink(file))
			continue;

		wxFileName name(file);
		name.MakeRelativeTo(folder);
		hairs.push_back(name.GetFullPath().ToUTF8().data());
	}

	std::sort(hairs.begin(), hairs.end(), [](const std::string& a, const std::string& b) { return ToLower(a) < ToLower(b); });
	wxLogMessage("Found %zu hair meshes with HDT-SMP physics of %zu in '%s'.", hairs.size(), files.size(), folder);
	return hairs;
}

bool ActorScene::LoadHair(const std::string& filePath) {
	const bool loaded = LoadNifPart(PartKind::Hair, filePath);
	NotifyPhysicsChanged();
	return loaded;
}

/* HDT-SMP */

bool ActorScene::HasSmpMeshes() const {
	for (Part* part : AllParts())
		if (part->hasSmpLinks && part->kind != PartKind::SmpObject)
			return true;
	return false;
}

void ActorScene::InvalidateSmp() {
	smp.reset();
	smpDirty = true;
}

void ActorScene::EnsureSmp() {
	if (!smpDirty)
		return;

	smpDirty = false;
	RebuildSmp();
}

void ActorScene::LoadDefaultBbps() {
	if (defaultBbpsLoaded)
		return;

	defaultBbpsLoaded = true;
	defaultBbps.clear();

	// <map shape="MaleBody" file="SKSE\Plugins\hdtSkinnedMeshConfigs\MaleBody.xml"/>
	std::fstream file;
	PlatformUtil::OpenFileStream(file, Config["GameDataPath"] + "SKSE\\Plugins\\hdtSkinnedMeshConfigs\\defaultBBPs.xml", std::ios::in | std::ios::binary);
	std::string line;
	while (std::getline(file, line)) {
		auto attribute = [&line](const char* name) {
			const std::string key = std::string(name) + "=\"";
			const size_t start = line.find(key);
			if (start == std::string::npos)
				return std::string();
			const size_t end = line.find('"', start + key.size());
			return end == std::string::npos ? std::string() : line.substr(start + key.size(), end - start - key.size());
		};

		if (line.find("<map") == std::string::npos)
			continue;

		const std::string shape = attribute("shape");
		const std::string xml = attribute("file");
		if (!shape.empty() && !xml.empty())
			defaultBbps[shape] = xml;
	}

	if (!defaultBbps.empty())
		wxLogMessage("HDT-SMP: defaultBBPs.xml gives %zu shapes their physics.", defaultBbps.size());
}

void ActorScene::RebuildSmp() {
	smp.reset();
	smpSystemCount = 0;
	smpWarnings.clear();
	smpInfos.clear();
	smpBones.clear();
	smpJoints.clear();
	softbodyXmls.clear();
	for (Part* part : AllParts()) {
		part->colliderShapes.clear();
		part->softbody = false;
	}

	if (!smpEnabled || !skeletonLoaded || physicsHeld) {
		UpdateSmpCollisionView();
		UpdatePump();
		return;
	}

	// The kinematic bones are read from the pose
	ApplySkeletonPose();

	if (!fsmpLoaded)
		LoadFsmpConfig();

	auto controller = std::make_unique<Physics::Controller>();
	controller->SetEngineSettings(fsmpEngine);
	controller->SetKinematicInputs(&smpKinematicInputs);
	Part* presetBody = FindSmpPresetBodyPart();
	for (Part* part : AllParts()) {
		if (!part->smpWanted || !part->modNif || !part->anim || (!part->hasSmpLinks && part != presetBody))
			continue;

		// The body's SMP object takes the body's physics over only while that's chosen
		if (part->kind == PartKind::SmpObject && bodyMode != BodyMode::Smp)
			continue;

		// The XMLs as changed here, else as saved to the output folder, else the game's
		std::vector<std::string> warnings;
		const std::string nifPath = part->nifPath;
		const bool bodyLink = part == presetBody;
		part->softbody = (part->kind == PartKind::Body && IsSoftbodyBody(bodySet)) || (part->kind == PartKind::SmpObject && IsSoftbodyCollisionObject(smpObjectName));

		// The preset XML on a body without a link of its own: linked from its biggest shape, as defaultBBPs.xml would
		Physics::ShapePhysicsFileMap bbpFiles = part->bbpFiles;
		if (bodyLink && !part->hasSmpLinks) {
			std::string biggest;
			size_t most = 0;
			for (auto shape : part->modNif->GetShapes())
				if (shape->GetNumVertices() > most) {
					most = shape->GetNumVertices();
					biggest = shape->name.get();
				}
			if (!biggest.empty())
				bbpFiles[biggest].push_back("SKSE\\Plugins\\hdtSkinnedMeshConfigs\\BodyPhysicsPreset.xml");
		}

		const size_t systems = controller->AddFromNif(
			part->modNif.get(),
			part->anim.get(),
			[this, part, nifPath, bodyLink](const std::string& xmlPath) -> std::unique_ptr<std::istream> {
				SmpXmlDoc* doc = LoadSmpXml(xmlPath, nifPath, bodyLink);
				if (!doc)
					return nullptr;
				if (part->softbody)
					softbodyXmls.insert(SceneFiles::Lower(xmlPath));
				// The shapes the XML collides with, for the Collisions overlay
				static const std::regex colliderTag("<per-(?:vertex|triangle)-shape\\s+name\\s*=\\s*\"([^\"]*)\"");
				for (std::sregex_iterator it(doc->text.begin(), doc->text.end(), colliderTag), end; it != end; ++it)
					part->colliderShapes.insert((*it)[1].str());
				return std::make_unique<std::istringstream>(doc->text);
			},
			bbpFiles,
			warnings);

		for (auto& warning : warnings) {
			// Bones the XML names without values of their own follow the animation, which HDT-SMP logs as well; they
			// aren't problems
			const bool info = warning.find("created without default values") != std::string::npos || warning.find("will try to create it") != std::string::npos;
			if (info) {
				smpInfos.push_back(part->label + ": " + warning);
				continue;
			}

			smpWarnings.push_back(part->label + ": " + warning);
			wxLogWarning("HDT-SMP (%s): %s", wxString::FromUTF8(part->label), wxString::FromUTF8(warning));
		}

		if (systems > 0)
			wxLogMessage("HDT-SMP: %zu physics systems of '%s'.", systems, wxString::FromUTF8(part->label));

		smpSystemCount += systems;
	}

	if (!smpInfos.empty())
		wxLogMessage("HDT-SMP: %zu bones follow the animation, named by the XMLs without physics values of their own.", smpInfos.size());

	if (smpSystemCount == 0) {
		selectedSmpXml.clear();
		selectedSmpBone.clear();
		moreSmpBones.clear();
		UpdatePump();
		UpdateSmpCollisionView();
		return;
	}

	smpBones = controller->GetBones();
	smpJoints = controller->GetJoints();
	{
		// The picked bones the XMLs still have, the first of them first
		std::vector<std::pair<std::string, std::string>> kept;
		for (auto& picked : GetSelectedSmpBones())
			if (FindSmpBone(picked.first, picked.second))
				kept.push_back(picked);
		selectedSmpXml = kept.empty() ? std::string() : kept.front().first;
		selectedSmpBone = kept.empty() ? std::string() : kept.front().second;
		moreSmpBones.assign(kept.size() > 1 ? kept.begin() + 1 : kept.end(), kept.end());
	}

	// Collide with the shapes as the sliders have them
	for (Part* part : AllParts())
		for (auto& [name, verts] : part->morphedVerts)
			controller->SetShapeVertices(name, verts);

	controller->SetWindDirection(Physics::WindDirectionFromIndex(windDirection));
	controller->SetWindStrength(windStrength / 100.0f);
	controller->ResetDynamics();
	smp = std::move(controller);
	UpdateSmpCollisionView();

	clock.Reset();
	UpdatePump();
}

void ActorScene::SetSmpEnabled(bool enable) {
	smpEnabled = enable;
	InvalidateSmp();
	Refresh();
	NotifyPhysicsChanged();
}

void ActorScene::SetSmpPaused(bool paused) {
	smpPaused = paused;
	clock.Reset();
	UpdatePump();
	NotifyPhysicsChanged();
}

void ActorScene::ResetSmp() {
	ApplySkeletonPose();
	if (smp)
		smp->ResetDynamics();

	clock.Reset();
	Refresh();
}

void ActorScene::SetSmpWind(int directionIndex, int strengthPercent) {
	windDirection = directionIndex;
	windStrength = strengthPercent;
	if (smp) {
		smp->SetWindDirection(Physics::WindDirectionFromIndex(directionIndex));
		smp->SetWindStrength(strengthPercent / 100.0f);
	}
}

void ActorScene::InjectCameraYaw(float degrees) {
	if (smp)
		smp->InjectCameraYaw(degrees);
}

/* Body physics */

void ActorScene::SetBodyMode(BodyMode mode) {
	if (mode == bodyMode)
		return;

	bodyMode = mode;

	// One or the other moves the body's bones
	if (mode == BodyMode::Smp) {
		StopCbpcSimulation();
		cbpcStatus = "Off while the body's physics is SMP.";
		smpEnabled = true;
	}
	else {
		cbpcStatus.clear();
	}

	// A man's SMP physics comes with his body: HIMBO's "... Phys SMP" bodies link HIMBO.xml
	if (!IsFemale()) {
		const auto smpBodies = GetSmpObjectChoices();
		const bool wearingSmpBody = std::find(smpBodies.begin(), smpBodies.end(), bodySet) != smpBodies.end();

		std::string target;
		if (mode == BodyMode::Smp) {
			if (!wearingSmpBody)
				cbpcBodySet = bodySet;
			target = smpObjectName.empty() ? GetDefaultSmpObject() : smpObjectName;
		}
		else if (wearingSmpBody) {
			target = cbpcBodySet.empty() ? MaleBodyVariant(bodySet, false) : cbpcBodySet;
		}

		if (!target.empty() && target != bodySet) {
			LoadBody(target);
			if (onBodyChanged)
				onBodyChanged();
		}
	}

	InvalidateSmp();
	Refresh();
	NotifyPhysicsChanged();
	NotifyCollisionChanged();
}

std::vector<std::string> ActorScene::GetSmpObjectChoices() const {
	std::vector<std::string> choices;

	if (IsFemale()) {
		// 3BA's, and GT Softbody's collision objects (worn in slot 60 in the game)
		for (auto& name : setOrder)
			if (Contains(ToLower(name), "smp object") || IsSoftbodyCollisionObject(name))
				choices.push_back(name);
	}
	else {
		// A man wears no SMP object: HIMBO's SMP bodies have the physics themselves
		for (auto& name : GetBodyChoices(Sex::Male))
			if (Contains(ToLower(name), " smp"))
				choices.push_back(name);
	}

	std::sort(choices.begin(), choices.end(), [](const std::string& a, const std::string& b) { return ToLower(a) < ToLower(b); });
	return choices;
}

bool ActorScene::SetSmpObject(const std::string& setName) {
	if (!IsFemale()) {
		// The body worn in SMP mode
		smpObjectName = setName;
		if (bodyMode == BodyMode::Smp && !setName.empty() && setName != bodySet) {
			const bool loaded = LoadBody(setName);
			if (onBodyChanged)
				onBodyChanged();
			InvalidateSmp();
			Refresh();
			NotifyPhysicsChanged();
			return loaded;
		}
		NotifyPhysicsChanged();
		return true;
	}

	if (smpObject) {
		ReleasePart(*smpObject);
		smpObject.reset();
	}
	smpObjectName.clear();

	bool loaded = true;
	if (!setName.empty() && skeletonLoaded) {
		auto part = ReadProject(PartKind::SmpObject, setName);
		if (part) {
			part->visible = IsSmpObjectShown();
			ApplyPresetToPart(*part);
			smpObject = std::move(part);
			smpObjectName = setName;
			BuildPartMeshes(*smpObject);
		}
		else {
			loaded = false;
		}
	}

	InvalidateSmp();
	Refresh();
	NotifyPhysicsChanged();
	return loaded;
}

void ActorScene::SetSmpObjectVisible(bool visible) {
	smpObjectVisible = visible;
	if (smpObject) {
		smpObject->visible = IsSmpObjectShown();
		ApplyPartVisibility(*smpObject);
	}
	UpdateSmpCollisionView();

	if (view)
		view->Render();
}

bool ActorScene::HasWearables() const {
	// Hair and genitals don't cover the body
	for (auto& outfit : outfits) {
		if (!outfit->visible)
			continue;

		const std::string name = ToLower(outfit->label);
		if (Contains(name, "hair") || Contains(name, "schlong") || Contains(name, "genital") || Contains(name, "futa") || Contains(name, "penis") ||
			Contains(name, "sos "))
			continue;

		bool onlyHairOrGenitals = !outfit->slots.empty();
		for (uint16_t slot : outfit->slots)
			if (slot != 31 && slot != 41 && slot != 131 && slot != 141 && slot != 52)
				onlyHairOrGenitals = false;

		if (!onlyHairOrGenitals)
			return true;
	}

	return false;
}


/* Poses and animation */

bool ActorScene::EnsurePosesLoaded() {
	if (posesLoaded)
		return true;

	posesLoaded = true;
	poses.LoadData(ProjectUtil::GetProjectPath() + "/PoseData");
	poses.LoadGamePoses(Config["GameDataPath"], false);
	poses.LoadFavoriteAnimations("SkyrimSpecialEdition");
	RefreshStandardAnimations();
	return true;
}

std::string ActorScene::ResolveAnimationFile(const std::string& relPath) const {
	return ResolveDataFile("meshes\\actors\\character\\animations\\" + relPath);
}

std::string ActorScene::GetDefaultHeadPath() const {
	const char* const heads[] = {
		IsFemale() ? "meshes\\KL\\High Poly Head\\femalehead.nif" : "meshes\\KL\\High Poly Head\\malehead.nif",
		IsFemale() ? "meshes\\actors\\character\\character assets\\femalehead.nif" : "meshes\\actors\\character\\character assets\\malehead.nif",
	};

	for (auto head : heads) {
		const std::string path = ResolveDataFile(head);
		if (!path.empty())
			return path;
	}

	return {};
}

std::string ActorScene::ResolveDataFile(const std::string& relPath) const {
	// A loose file, which Mod Organizer shows in the data folder too
	const std::string loose = Config["GameDataPath"] + relPath;
	if (PlatformUtil::FileExists(loose))
		return loose;

	// The readers read files, so the one in the archives is copied out first
	std::string archivePath = ToLower(relPath);
	std::replace(archivePath.begin(), archivePath.end(), '\\', '/');
	auto stream = GameDataStream::OpenArchive(archivePath);
	if (!stream)
		return {};

	wxFileName cache(wxStandardPaths::Get().GetTempDir() + "\\BodyPhysics\\" + wxString::FromUTF8(relPath));
	if (!wxFileName::DirExists(cache.GetPath()) && !wxFileName::Mkdir(cache.GetPath(), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL))
		return {};

	std::ofstream out(cache.GetFullPath().fn_str(), std::ios::binary | std::ios::trunc);
	out << stream->rdbuf();
	if (!out)
		return {};

	return cache.GetFullPath().ToUTF8().data();
}

void ActorScene::RefreshStandardAnimations() {
	// What was chosen, to choose it again among the new ones
	const int oldIndex = animIndex;
	const bool wasStandard = oldIndex >= 0 && static_cast<size_t>(oldIndex) < standardAnimCount;
	const std::string chosenName = wasStandard ? poses.animationData[oldIndex].name : std::string();
	const bool wasPlaying = animPlaying;

	for (size_t i = 0; i < standardAnimCount && !poses.animationData.empty(); i++)
		poses.animationData.pop_front();

	const size_t oldCount = standardAnimCount;
	standardAnimCount = 0;

	// Animations read so far were read against the skeleton of the other sex
	for (auto& anim : poses.animationData)
		anim.framePoses.clear();

	std::vector<AnimationData> found;
	for (auto& standard : standardAnimations) {
		const std::string path = ResolveAnimationFile(IsFemale() ? standard.female : standard.male);
		if (path.empty()) {
			wxLogMessage("The animation '%s' wasn't found.", IsFemale() ? standard.female : standard.male);
			continue;
		}

		AnimationData anim;
		anim.name = standard.name;
		anim.sourcePath = path;
		found.push_back(std::move(anim));
	}

	for (auto it = found.rbegin(); it != found.rend(); ++it)
		poses.animationData.push_front(std::move(*it));

	standardAnimCount = found.size();

	animIndex = -1;
	animPlaying = false;

	int newIndex = -1;
	if (wasStandard) {
		for (size_t i = 0; i < standardAnimCount; i++)
			if (poses.animationData[i].name == chosenName)
				newIndex = static_cast<int>(i);
	}
	else if (oldIndex >= 0) {
		newIndex = oldIndex - static_cast<int>(oldCount) + static_cast<int>(standardAnimCount);
	}

	if (newIndex >= 0 && SetAnimation(newIndex))
		SetAnimationPlaying(wasPlaying);
}

std::vector<std::string> ActorScene::GetPoseNames() {
	EnsurePosesLoaded();

	std::vector<std::string> names;
	for (auto& pose : poses.poseData)
		names.push_back(pose.name);
	return names;
}

void ActorScene::SetPose(int index) {
	if (index < PoseRest || index >= PoseFirst + static_cast<int>(poses.poseData.size()))
		index = PoseRest;

	if (index == poseIndex)
		return;

	poseIndex = index;

	// An animation decides the pose for as long as it's chosen
	if (animIndex >= 0)
		return;

	JumpSkeleton();
}

AnimationData* ActorScene::GetAnimationData() {
	if (animIndex < 0 || static_cast<size_t>(animIndex) >= poses.animationData.size())
		return nullptr;

	return &poses.animationData[animIndex];
}

void ActorScene::ApplySkeletonPose() {
	if (!skeletonLoaded)
		return;

	AnimationData* anim = GetAnimationData();
	if (anim && !anim->framePoses.empty()) {
		const size_t numFrames = anim->framePoses.size();
		const size_t frame = std::min(static_cast<size_t>(animFrame), numFrames - 1);
		const float blend = static_cast<float>(animFrame - static_cast<double>(frame));

		if (animInterpolate && numFrames > 1 && blend > 0.0f) {
			// Playback loops, so the last frame blends back into the first one
			PoseData::Interpolate(anim->framePoses[frame], anim->framePoses[(frame + 1) % numFrames], blend, animBlendPose);
			animBlendPose.ApplyToSkeleton(skeleton);
		}
		else {
			anim->framePoses[frame].ApplyToSkeleton(skeleton);
		}
		ApplyGenitalPose();
		ApplyBodyTransform();
		return;
	}

	const int poseDataIndex = poseIndex - PoseFirst;
	if (poseDataIndex >= 0 && static_cast<size_t>(poseDataIndex) < poses.poseData.size()) {
		poses.poseData[poseDataIndex].ApplyToSkeleton(skeleton);
		ApplyGenitalPose();
		ApplyBodyTransform();
		return;
	}

	// An empty pose puts every bone back where the skeleton has it
	PoseData().ApplyToSkeleton(skeleton);
	ApplyGenitalPose();
	ApplyBodyTransform();
}

void ActorScene::JumpSkeleton() {
	ApplySkeletonPose();

	// The bones teleport, so the simulated bodies are put on them again instead of reading the jump as speed
	if (smp)
		smp->ResetDynamics();

	if (cbpc)
		cbpc->Reset();

	Refresh();
}

bool ActorScene::LoadAnimation(const std::string& filePath, std::string& errorOut) {
	EnsurePosesLoaded();

	// A file that's listed already is chosen instead of being added again
	const size_t prevCount = poses.animationData.size();
	const AnimationData* anim = poses.AddAnimationFile(filePath);

	for (size_t i = 0; i < poses.animationData.size(); i++) {
		if (&poses.animationData[i] != anim)
			continue;

		if (SetAnimation(static_cast<int>(i), &errorOut))
			return true;

		// A file that can't be read isn't worth listing
		if (poses.animationData.size() > prevCount)
			poses.animationData.pop_back();

		return false;
	}

	errorOut = "The animation couldn't be added.";
	return false;
}

std::vector<std::string> ActorScene::GetAnimationNames() {
	EnsurePosesLoaded();

	std::vector<std::string> names;
	for (auto& anim : poses.animationData)
		names.push_back(anim.name);
	return names;
}

bool ActorScene::SetAnimation(int index, std::string* errorOut) {
	EnsurePosesLoaded();

	if (index < 0 || static_cast<size_t>(index) >= poses.animationData.size())
		index = -1;

	// Favorites are only read once they're chosen
	if (index >= 0) {
		wxString error;
		if (!PoseDataCollection::LoadAnimationFrames(poses.animationData[index], error)) {
			if (errorOut)
				*errorOut = error.ToUTF8().data();
			return false;
		}
	}

	animIndex = index;
	animFrame = 0.0;
	if (index < 0)
		animPlaying = false;

	JumpSkeleton();
	UpdatePump();
	return true;
}

void ActorScene::SetAnimationPlaying(bool playing) {
	AnimationData* anim = GetAnimationData();
	if (!anim || anim->framePoses.empty())
		playing = false;

	if (playing == animPlaying)
		return;

	animPlaying = playing;
	if (playing) {
		clock.Reset();
	}
	else {
		// Land on a whole frame, so the pose left is the one the frame slider shows
		animFrame = std::floor(animFrame);
		ApplySkeletonPose();
		Refresh();
	}

	UpdatePump();
}

size_t ActorScene::GetAnimationFrameCount() {
	AnimationData* anim = GetAnimationData();
	return anim ? anim->GetNumFrames() : 0;
}

void ActorScene::SeekAnimation(int frame) {
	const size_t numFrames = GetAnimationFrameCount();
	if (numFrames == 0)
		return;

	animFrame = static_cast<double>(std::clamp(frame, 0, static_cast<int>(numFrames) - 1));
	JumpSkeleton();
}

/* Simulation */

void ActorScene::UpdatePump() {
	const bool pumping = IsPumping();
	if (pumping != wasPumping) {
		wasPumping = pumping;
		// The time it stood still isn't part of any frame
		frameStats.Restart();
		if (!pumping && frameStats.enabled && onFrameStats)
			onFrameStats(std::string());
	}

	if (view)
		view->SetPumpActive(pumping);
}

void ActorScene::Pump() {
	if (!IsPumping())
		return;

	float dtSeconds = 0.0f;
	if (!clock.StepDue(dtSeconds))
		return;

	auto t0 = frameStats.Now();
	if (animPlaying) {
		AnimationData* anim = GetAnimationData();
		if (anim && !anim->framePoses.empty()) {
			const double numFrames = static_cast<double>(anim->framePoses.size());
			const double frameDuration = anim->frameDuration > 0.0f ? anim->frameDuration : 1.0 / 30.0;
			const double prevFrame = animFrame;

			animFrame = std::fmod(animFrame + dtSeconds * animSpeed / frameDuration, numFrames);
			if (!(animFrame >= 0.0))
				animFrame = 0.0;

			// Without interpolation only whole frames are shown
			if (animInterpolate || static_cast<size_t>(animFrame) != static_cast<size_t>(prevFrame)) {
				ApplySkeletonPose();
				if (view)
					view->SyncAnimationControls();
			}
		}
	}

	frameStats.Add(FrameStats::Animation, t0);

	EnsureSmp();

	// Like in the game, both move the same bones: CBPC's colliders on bones SMP moves (an SMP penis) are where SMP put
	// them last, and SMP's collision meshes follow the bones CBPC moved (a CBPC breast under SMP hair)
	t0 = frameStats.Now();
	if (cbpcRunning && cbpc) {
		const Physics::PoseOverrideMap* smpMoved = smp && smp->IsActive() ? &smp->PoseOverrides() : nullptr;
		const CBPC::Simulation::PoseLookup pose = [this, smpMoved](const std::string& name, MatTransform& world) {
			if (smpMoved) {
				auto it = smpMoved->find(name);
				if (it != smpMoved->end()) {
					world = it->second;
					return true;
				}
			}

			AnimBone* bone = skeleton.GetBonePtr(name);
			if (!bone)
				return false;

			world = bone->xformPoseToGlobal;
			return true;
		};
		cbpc->Step(dtSeconds, pose);
	}
	frameStats.Add(FrameStats::Cbpc, t0);

	t0 = frameStats.Now();
	if (smp && !smpPaused) {
		if (cbpcRunning && cbpc)
			smpKinematicInputs = cbpc->GetOverrides();
		else
			smpKinematicInputs.clear();
		smp->Step(dtSeconds);
	}
	frameStats.Add(FrameStats::Smp, t0);

	Refresh();
	EndFrameStats();
}

void ActorScene::FrameStats::Restart() {
	for (int i = 0; i < Count; i++)
		current[i] = total[i] = 0.0;
	frames = 0;
	windowStart = Clock::now();
}

void ActorScene::SetFrameStatsEnabled(bool enabled) {
	frameStats.enabled = enabled;
	frameStats.Restart();
	if (!enabled && onFrameStats)
		onFrameStats(std::string());
}

void ActorScene::EndFrameStats() {
	if (!frameStats.enabled)
		return;

	for (int i = 0; i < FrameStats::Count; i++) {
		frameStats.total[i] += frameStats.current[i];
		frameStats.current[i] = 0.0;
	}
	frameStats.frames++;

	const double seconds = std::chrono::duration<double>(FrameStats::Clock::now() - frameStats.windowStart).count();
	if (seconds < 1.0)
		return;

	double average[FrameStats::Count];
	double sum = 0.0;
	for (int i = 0; i < FrameStats::Count; i++) {
		average[i] = frameStats.total[i] / frameStats.frames;
		sum += average[i];
	}

	const wxString text = wxString::Format(_("%.0f fps, %.1f ms of work a frame: SMP %.1f, CBPC %.1f, animation %.1f, skinning %.1f, normals %.1f, shapes %.1f, drawing %.1f"),
										   frameStats.frames / seconds,
										   sum,
										   average[FrameStats::Smp],
										   average[FrameStats::Cbpc],
										   average[FrameStats::Animation],
										   average[FrameStats::Skinning],
										   average[FrameStats::Normals],
										   average[FrameStats::Shapes],
										   average[FrameStats::Drawing]);
	frameStats.Restart();

	if (onFrameStats)
		onFrameStats(text.ToUTF8().data());
}

void ActorScene::ResetPhysics() {
	ApplySkeletonPose();

	if (smp)
		smp->ResetDynamics();

	if (cbpc)
		cbpc->Reset();

	clock.Reset();
	Refresh();
}

/* CBPC physics */

std::string ActorScene::GetGameSkeletonPath() const {
	return Config["GameDataPath"] +
		   (IsFemale() ? "meshes\\actors\\character\\character assets female\\skeleton_female.nif" : "meshes\\actors\\character\\character assets\\skeleton.nif");
}

std::string ActorScene::GetPluginFolder() const {
	return Config["GameDataPath"] + "SKSE\\Plugins\\";
}

void ActorScene::StopCbpcSimulation() {
	cbpcRunning = false;
	cbpc.reset();
	mergedOverrides.clear();
	UpdatePump();
}

void ActorScene::StopCbpc() {
	const bool wasRunning = cbpcRunning;
	StopCbpcSimulation();

	if (wasRunning) {
		cbpcStatus = "Stopped.";
		Refresh();
	}

	NotifyPhysicsChanged();
}

bool ActorScene::StartCbpc(std::string* errorOut) {
	auto fail = [this, errorOut](const std::string& error) {
		if (errorOut)
			*errorOut = error;
		cbpcStatus = error;
		wxLogWarning("CBPC physics: %s", wxString::FromUTF8(error));
		NotifyPhysicsChanged();
		return false;
	};

	if (cbpcRunning)
		return true;

	if (!skeletonLoaded)
		return fail("The skeleton isn't loaded.");

	if (bodyMode != BodyMode::Cbpc)
		return fail("The body's physics is SMP. Choose CBPC on the SMP page to simulate CBPC.");

	// The configs as read, with the changes made to them since
	std::string configError;
	if (!EnsureCbpcConfig(&configError))
		return fail(configError);

	// CBPC moves a node relative to its parent in the game's skeleton, whose node tree differs from the reference
	// skeleton's around the breasts
	const std::string skeletonPath = GetGameSkeletonPath();

	auto simulation = std::make_unique<CBPC::Simulation>();
	cbpcSkeleton = std::make_unique<NifFile>();
	if (PlatformUtil::FileExists(skeletonPath) && ReadNifFile(skeletonPath, *cbpcSkeleton)) {
		simulation->SetSkeleton(*cbpcSkeleton);
		wxLogMessage("CBPC physics: the nodes move in the skeleton '%s'.", wxString::FromUTF8(skeletonPath));
	}
	else {
		cbpcSkeleton.reset();
		simulation->SetSkeleton(skeleton.refSkeletonNif);
		wxLogWarning("CBPC physics: the game's skeleton '%s' wasn't found, so the nodes move in the reference skeleton.", wxString::FromUTF8(skeletonPath));
	}

	simulation->SetGameFps(static_cast<float>(GetCbpcGameFps()));
	simulation->Build(cbpcConfig, collision.get(), IsFemale(), static_cast<float>(weight));
	simulation->SetCollisionsEnabled(cbpcCollisions);

	for (auto& node : simulation->GetMissingNodes())
		wxLogMessage("CBPC physics: the skeleton has no node '%s', which a config maps.", wxString::FromUTF8(node));

	if (simulation->GetNodeCount() == 0)
		return fail("The CBPC configs don't map any node of the skeleton.");

	cbpcStatus = std::to_string(simulation->GetNodeCount()) + " nodes simulated, " + std::to_string(cbpcConfig.filesRead.size()) + " config files read" +
				 (collision ? "." : ", no collision file loaded.");
	wxLogMessage("CBPC physics: %s", wxString::FromUTF8(cbpcStatus));

	ApplySkeletonPose();
	cbpc = std::move(simulation);
	cbpcRunning = true;
	clock.Reset();
	UpdatePump();

	Refresh();
	NotifyPhysicsChanged();
	return true;
}

bool ActorScene::ReloadCbpc(std::string* errorOut) {
	const bool wasRunning = cbpcRunning;
	StopCbpcSimulation();

	// The configs are read from the disk again, without the changes made to them
	cbpcConfigLoaded = false;
	cbpcPhysicsModified = false;
	cbpcEditedSettings.clear();
	DropMixSources(false, true);
	ClearUndo();

	bool ok = true;
	if (collision) {
		const std::string fileName = collision->GetFileName();
		const int node = selNode;
		const int shape = selShape;

		std::string error;
		if (LoadCollisionFile(fileName, error)) {
			SelectCollisionShape(node, shape);
		}
		else {
			ok = false;
			if (errorOut)
				*errorOut = error;
		}
	}

	if (wasRunning && !StartCbpc(ok ? errorOut : nullptr))
		ok = false;

	if (!wasRunning)
		cbpcStatus = "Reloaded.";

	Refresh();
	NotifyPhysicsChanged();
	return ok;
}

void ActorScene::SetCbpcCollisionsEnabled(bool enable) {
	const bool changed = enable != cbpcCollisions;
	cbpcCollisions = enable;
	if (cbpc)
		cbpc->SetCollisionsEnabled(enable);

	// The view's switch follows when the MCP server turns them off
	if (changed)
		NotifyPhysicsChanged();
}

int ActorScene::GetCbpcGameFps() {
	if (cbpcGameFps > 0)
		return cbpcGameFps;

	cbpcGameFps = BodyPhysicsConfig.GetIntValue("CBPC/GameFps", 0);
	if (cbpcGameFps <= 0) {
		std::string file;
		cbpcGameFps = FindGameFpsLimit(&file);
		if (cbpcGameFps > 0)
			wxLogMessage("CBPC physics: steps at the game's %d fps (FramerateLimit of '%s').", cbpcGameFps, wxString::FromUTF8(file));
	}

	if (cbpcGameFps <= 0)
		cbpcGameFps = 60;
	cbpcGameFps = std::clamp(cbpcGameFps, 10, 240);
	return cbpcGameFps;
}

void ActorScene::SetCbpcGameFps(int fps) {
	fps = std::clamp(fps, 10, 240);
	const bool changed = fps != cbpcGameFps;
	cbpcGameFps = fps;
	BodyPhysicsConfig.SetValue("CBPC/GameFps", cbpcGameFps);
	if (cbpc)
		cbpc->SetGameFps(static_cast<float>(cbpcGameFps));

	// The frame rate boxes follow when the MCP server sets it
	if (changed)
		NotifyPhysicsChanged();
}

int ActorScene::FindGameFpsLimit(std::string* fileOut) const {
	// The last folder's file is the one the game gets, as for the CBPC files
	int limit = 0;
	for (auto& folder : GetCbpcFolders()) {
		const std::string fileName = folder + "SSEDisplayTweaks.ini";
		if (!PlatformUtil::FileExists(fileName))
			continue;

		std::fstream file;
		PlatformUtil::OpenFileStream(file, fileName, std::ios::in);
		if (!file.is_open())
			continue;

		std::string section;
		std::string line;
		while (std::getline(file, line)) {
			const size_t comment = line.find_first_of("#;");
			if (comment != std::string::npos)
				line.erase(comment);

			const wxString text = wxString::FromUTF8(line).Trim().Trim(false);
			if (text.empty())
				continue;

			if (text.StartsWith("[")) {
				section = ToLower(std::string(text.ToUTF8().data()));
				continue;
			}

			if (section != "[render]")
				continue;

			const wxString key = text.BeforeFirst('=').Trim();
			if (!key.IsSameAs("FramerateLimit", false) || !text.Contains("="))
				continue;

			double value = 0.0;
			if (text.AfterFirst('=').Trim(false).ToCDouble(&value)) {
				limit = static_cast<int>(std::lround(value));
				if (fileOut)
					*fileOut = fileName;
			}
		}
	}

	return limit;
}

/* CBPC physics settings */

bool ActorScene::EnsureCbpcConfig(std::string* errorOut) {
	if (cbpcConfigLoaded)
		return true;

	// CBPC reads its configs from the SKSE plugin folder of the game data. Started from Mod Organizer, that folder
	// shows the files of all enabled mods. The output folder's and a preset folder's files go over them.
	const auto folders = GetCbpcFolders();
	cbpcConfig.Clear();
	if (!cbpcConfig.Load(folders)) {
		if (errorOut)
			*errorOut = "No CBPCMasterConfig file was found in " + folders.front();
		return false;
	}

	std::string folderList;
	for (auto& folder : folders)
		folderList += (folderList.empty() ? "" : ", ") + folder;
	wxLogMessage("CBPC physics: read %zu files from %s", cbpcConfig.filesRead.size(), wxString::FromUTF8(folderList));
	for (auto& warning : cbpcConfig.warnings)
		wxLogMessage("CBPC physics: %s", wxString::FromUTF8(warning));

	cbpcConfigLoaded = true;
	cbpcPhysicsModified = false;
	cbpcEditedSettings.clear();
	// What changes are measured against, until the files are read again
	cbpcOriginal0 = cbpcConfig.config0;
	cbpcOriginal100 = cbpcConfig.config100;
	return true;
}

std::string ActorScene::GetCbpcSection(const std::string& node) const {
	if (!cbpcConfigLoaded || node.empty())
		return {};

	// CBPC matches the names regardless of case
	for (auto& [configNode, section] : cbpcConfig.configMap) {
		if (!StringsEqualInsens(configNode.c_str(), node.c_str()))
			continue;

		// A node only some actors get, like the breasts for women
		auto conditions = cbpcConfig.nodeConditions.find(configNode);
		if (conditions != cbpcConfig.nodeConditions.end() && !CBPC::EvaluateConditions(conditions->second, IsFemale()))
			return {};

		return section;
	}

	return {};
}

std::vector<std::string> ActorScene::GetCbpcSettingKeys(const std::string& section) const {
	std::vector<std::string> keys;
	auto it = cbpcConfig.config100.find(section);
	if (it != cbpcConfig.config100.end())
		for (auto& entry : it->second)
			keys.push_back(entry.first);
	return keys;
}

bool ActorScene::GetCbpcSetting(const std::string& section, const std::string& key, float& value0, float& value100) const {
	auto c100 = cbpcConfig.config100.find(section);
	auto c0 = cbpcConfig.config0.find(section);
	if (c100 == cbpcConfig.config100.end() || c0 == cbpcConfig.config0.end())
		return false;

	auto v100 = c100->second.find(key);
	auto v0 = c0->second.find(key);
	if (v100 == c100->second.end() || v0 == c0->second.end())
		return false;

	value0 = v0->second;
	value100 = v100->second;
	return true;
}

bool ActorScene::GetCbpcSettingOriginal(const std::string& section, const std::string& key, float& value0, float& value100) const {
	auto c100 = cbpcOriginal100.find(section);
	auto c0 = cbpcOriginal0.find(section);
	if (c100 == cbpcOriginal100.end() || c0 == cbpcOriginal0.end())
		return false;

	auto v100 = c100->second.find(key);
	auto v0 = c0->second.find(key);
	if (v100 == c100->second.end() || v0 == c0->second.end())
		return false;

	value0 = v0->second;
	value100 = v100->second;
	return true;
}

/* Bones */

void ActorScene::SetShowCbpcBones(bool show) {
	showCbpcBones = show;
	if (show)
		EnsureCbpcConfig();

	UpdateCollisionShapes();
	if (view)
		view->Render();
}

void ActorScene::SetShowSmpBones(bool show) {
	showSmpBones = show;
	UpdateCollisionShapes();
	if (view)
		view->Render();
}

void ActorScene::SelectBone(const std::string& name) {
	selectedBone = name;
	moreBones.clear();

	// The node's first collision shape, if it has one
	int nodeIndex = -1;
	if (collision) {
		auto& nodes = collision->GetNodes();
		for (size_t n = 0; n < nodes.size(); n++) {
			const bool used = (nodes[n].roles & (CBPC::RoleAffected | CBPC::RoleCollider)) != 0;
			if (used && !nodes[n].shapes.empty() && StringsEqualInsens(nodes[n].name.c_str(), name.c_str())) {
				nodeIndex = static_cast<int>(n);
				break;
			}
		}
	}

	selNode = nodeIndex;
	selShape = nodeIndex >= 0 ? 0 : -1;

	UpdateCollisionShapes();
	if (view)
		view->Render();

	NotifyCollisionChanged();
}

void ActorScene::UpdateBoneMarkers() {
	if (!view)
		return;

	std::vector<SceneBoneMarker> markers;
	if (showCbpcBones && cbpcConfigLoaded) {
		// The nodes CBPC moves for the actor, or would
		std::vector<std::string> names;
		if (cbpc) {
			names = cbpc->GetNodeNames();
		}
		else {
			for (auto& [node, section] : cbpcConfig.configMap)
				if (!GetCbpcSection(node).empty())
					names.push_back(node);
		}

		for (auto& name : names) {
			MatTransform xform;
			if (!FindCollisionNode(name, xform))
				continue;

			SceneBoneMarker marker;
			marker.position = xform.translation;
			marker.radius = 0.8f;
			marker.name = name;
			marker.pickable = true;
			marker.color = IsMarkerSelected(name) ? Vector3(1.0f, 0.85f, 0.2f) : Vector3(0.2f, 0.9f, 0.3f);
			markers.push_back(marker);
		}
	}

	if (showSmpBones && smp) {
		// The bones the simulation moves, which can be picked to edit their values; on the Softbody page, GT Softbody's
		// Each page has its own: GT Softbody's on the Softbody page, the others' on the SMP page
		const bool softbodyOnly = physicsFocus == PhysicsFocus::Softbody;
		const bool noSoftbody = physicsFocus == PhysicsFocus::Smp;
		auto& overrides = smp->PoseOverrides();
		for (auto& info : smpBones) {
			if (!info.dynamic)
				continue;
			const bool softbodyXml = IsSoftbodyXml(info.xml);
			if ((softbodyOnly && !softbodyXml) || (noSoftbody && softbodyXml))
				continue;

			auto xform = overrides.find(info.name);
			if (xform == overrides.end())
				continue;

			SceneBoneMarker marker;
			marker.position = xform->second.translation;
			marker.radius = 0.6f;
			marker.name = "smp:" + info.xml + "|" + info.name;
			const bool selected = IsMarkerSelected(marker.name);
			marker.pickable = true;
			marker.color = selected ? Vector3(1.0f, 0.85f, 0.2f) : Vector3(1.0f, 0.5f, 0.1f);
			markers.push_back(marker);
		}
	}

	view->SetBoneMarkers(markers);
}

/* CBPC collision shapes */

std::string ActorScene::FindActorCollisionFile() const {
	// A preset's collision file, or a preset folder's own file for the actor, comes first, as it's what loading it is for
	if (!cbpcCollisionPreset.empty() && wxFileExists(wxString::FromUTF8(cbpcCollisionPreset)))
		return cbpcCollisionPreset;
	if (!cbpcPresetFolder.empty() && !IsCbpcPresetFile()) {
		const std::string presetFile = FindActorCollisionFileIn({cbpcPresetFolder});
		if (!presetFile.empty())
			return presetFile;
	}

	return FindActorCollisionFileIn(GetCbpcFolders());
}

std::string ActorScene::FindActorCollisionFileIn(const std::vector<std::string>& folders) const {
	// The files of the folders as one folder: a later folder's file takes the place of one of the same name
	std::map<std::string, wxString> byName;
	for (auto& folderName : folders) {
		const wxString folder = wxString::FromUTF8(folderName);
		if (!wxDir::Exists(folder))
			continue;

		wxArrayString found;
		wxDir::GetAllFiles(folder, &found, "CBPCollisionConfig*.txt", wxDIR_FILES);
		for (auto& file : found)
			byName[ToLower(wxFileName(file).GetFullName().ToUTF8().data())] = file;
	}

	wxArrayString files;
	for (auto& [name, file] : byName)
		files.Add(file);

	std::string general;
	std::string best;
	int bestPriority = INT_MIN;
	size_t bestAndItems = 0;

	for (auto& file : files) {
		const wxString name = wxFileName(file).GetFullName();
		if (name.IsSameAs("CBPCollisionConfig.txt", false)) {
			general = file.ToUTF8().data();
			continue;
		}

		// A specific config applies to the actors its conditions match, the highest priority first
		std::string conditions;
		int priority = 50;
		ReadCollisionFileOptions(file, conditions, priority);
		if (!CBPC::EvaluateConditions(conditions, IsFemale()))
			continue;

		const size_t andItems = CountAndItems(conditions);
		if (best.empty() || priority > bestPriority || (priority == bestPriority && andItems > bestAndItems)) {
			best = file.ToUTF8().data();
			bestPriority = priority;
			bestAndItems = andItems;
		}
	}

	return best.empty() ? general : best;
}

bool ActorScene::LoadCollisionFile(const std::string& fileName, std::string& errorOut) {
	auto file = std::make_unique<CBPC::CollisionFile>();
	if (!file->Load(fileName, &errorOut)) {
		wxLogError("Failed to load CBPC collision file '%s': %s", wxString::FromUTF8(fileName), wxString::FromUTF8(errorOut));
		return false;
	}

	size_t affected = 0;
	size_t colliders = 0;
	for (auto& node : file->GetNodes()) {
		if (node.roles & CBPC::RoleAffected)
			affected++;
		if (node.roles & CBPC::RoleCollider)
			colliders++;
	}

	wxLogMessage("Loaded CBPC collision file '%s': %zu affected and %zu collider nodes, %zu of %zu shapes in use.",
				 wxString::FromUTF8(fileName),
				 affected,
				 colliders,
				 file->CountShapes(true),
				 file->CountShapes(false));

	for (auto& warning : file->GetWarnings())
		wxLogWarning("CBPC collision file '%s': %s", wxString::FromUTF8(fileName), wxString::FromUTF8(warning));

	collisionSaved = std::make_unique<CBPC::CollisionFile>(*file);
	collision = std::move(file);
	missingCollisionNodes.clear();
	selNode = -1;
	selShape = -1;
	collisionSets.clear();
	mixOrigins.clear();
	DropMixSources(true, false);
	hiddenShapes.clear();
	multiSelection.clear();

	// What could be undone was another file's
	ClearUndo();
	RebuildMirrorNodes();

	if (cbpc)
		cbpc->SetCollisions(collision.get());

	UpdateCollisionShapes();
	if (view)
		view->Render();

	NotifyCollisionChanged();
	if (onPresetsChanged)
		onPresetsChanged();
	return true;
}

void ActorScene::RebuildMirrorNodes() {
	mirrorNodes.clear();
	if (!collision)
		return;

	// Pairs of left and right nodes, among the nodes CBPC uses
	auto& nodes = collision->GetNodes();
	mirrorNodes.assign(nodes.size(), -1);

	std::vector<std::string> usedNames;
	for (auto& node : nodes)
		if (node.roles & (CBPC::RoleAffected | CBPC::RoleCollider))
			usedNames.push_back(node.name);

	std::vector<std::pair<std::string, std::string>> pairs;
	std::vector<std::string> singles;
	AnimInfo::MatchSymmetricBoneNames(usedNames, pairs, singles);

	auto indexOf = [&nodes](const std::string& name) {
		for (size_t i = 0; i < nodes.size(); i++)
			if (nodes[i].name == name)
				return static_cast<int>(i);
		return -1;
	};

	for (auto& pair : pairs) {
		const int first = indexOf(pair.first);
		const int second = indexOf(pair.second);
		if (first >= 0 && second >= 0) {
			mirrorNodes[first] = second;
			mirrorNodes[second] = first;
		}
	}
}

void ActorScene::SetCollisionVisible(bool visible) {
	collisionVisible = visible;
	UpdateCollisionShapes();
	if (view)
		view->Render();
}

bool ActorScene::FindCollisionNode(const std::string& nodeName, MatTransform& outXform) {
	// A simulated node is where the simulation put it
	if (cbpcRunning && cbpc) {
		auto& overrides = cbpc->GetOverrides();
		auto it = overrides.find(nodeName);
		if (it != overrides.end()) {
			outXform = it->second;
			return true;
		}
	}

	if (smp) {
		auto& overrides = smp->PoseOverrides();
		auto it = overrides.find(nodeName);
		if (it != overrides.end()) {
			outXform = it->second;
			return true;
		}
	}

	// The skeleton is posed like the meshes
	if (skeletonLoaded) {
		if (AnimBone* bone = FindSkeletonBone(skeleton, nodeName)) {
			outXform = bone->xformPoseToGlobal;
			return true;
		}
	}

	// A node only a mesh has, as it's stored there
	for (Part* part : AllParts())
		if (part->modNif && part->modNif->GetNodeTransformToGlobal(nodeName, outXform))
			return true;

	return false;
}

int ActorScene::GetCollisionWeight() const {
	return collisionWeightOverride >= 0 ? collisionWeightOverride : weight;
}

void ActorScene::SetCollisionWeightOverride(int overrideWeight) {
	collisionWeightOverride = overrideWeight < 0 ? -1 : std::clamp(overrideWeight, 0, 100);
	UpdateCollisionShapes();
	if (view)
		view->Render();
}

void ActorScene::UpdateCollisionShapes() {
	if (!view)
		return;

	UpdateBoneMarkers();

	if (!collisionVisible || !collision) {
		view->ClearCollisionShapes();
		return;
	}

	// The actor weight CBPC blends the weight 0 and weight 100 values by
	const float shapeWeight = static_cast<float>(GetCollisionWeight());

	const bool anySelected = selNode >= 0;
	const int mirrorNode = GetCollisionMirrorNode(selNode);

	std::vector<SceneCollisionShape> shapes;
	std::vector<std::string> missingNodes;

	auto& nodes = collision->GetNodes();
	for (size_t n = 0; n < nodes.size(); n++) {
		auto& node = nodes[n];
		const bool affected = (node.roles & CBPC::RoleAffected) != 0;
		const bool collider = (node.roles & CBPC::RoleCollider) != 0;

		// Nodes that aren't listed have no effect in the game
		if ((!affected && !collider) || node.shapes.empty())
			continue;

		MatTransform xform;
		if (!FindCollisionNode(node.name, xform)) {
			missingNodes.push_back(node.name);
			continue;
		}

		// CBPC scales the shapes by the node's scale, as much as the scale weight says
		const float nodeScale = 1.0f - (1.0f - xform.scale) * node.scaleWeight;
		const Vector3 roleColor = affected && collider ? colorBoth : (affected ? colorAffected : colorCollider);

		for (size_t s = 0; s < node.shapes.size(); s++) {
			auto& shape = node.shapes[s];
			if (!hiddenShapes.empty() && hiddenShapes.count({node.name, static_cast<int>(s)}))
				continue;

			SceneCollisionShape visual;
			visual.capsule = shape.capsule;
			visual.nodeIndex = static_cast<int>(n);
			visual.shapeIndex = static_cast<int>(s);

			const bool selected = (visual.nodeIndex == selNode && visual.shapeIndex == selShape)
								  || std::find(multiSelection.begin(), multiSelection.end(), std::make_pair(visual.nodeIndex, visual.shapeIndex)) != multiSelection.end();
			const bool mirrored = visual.nodeIndex == mirrorNode && visual.shapeIndex == selShape;
			if (selected) {
				visual.color = colorSelected;
				visual.alpha = alphaSelected;
			}
			else if (mirrored) {
				visual.color = colorMirror;
				visual.alpha = alphaSelected;
			}
			else {
				visual.color = roleColor;
				visual.alpha = anySelected ? alphaDimmed : alphaNormal;
			}

			visual.p1 = xform.translation + xform.rotation * (shape.points[0].OffsetAt(shapeWeight) * nodeScale);
			visual.r1 = shape.points[0].RadiusAt(shapeWeight) * nodeScale;

			if (shape.capsule) {
				visual.p2 = xform.translation + xform.rotation * (shape.points[1].OffsetAt(shapeWeight) * nodeScale);
				visual.r2 = shape.points[1].RadiusAt(shapeWeight) * nodeScale;
			}

			shapes.push_back(visual);
		}
	}

	for (auto& nodeName : missingNodes) {
		if (std::find(missingCollisionNodes.begin(), missingCollisionNodes.end(), nodeName) != missingCollisionNodes.end())
			continue;

		missingCollisionNodes.push_back(nodeName);
		wxLogWarning("CBPC collision: the node '%s' is neither in the skeleton nor in the meshes, so its shapes aren't shown.", wxString::FromUTF8(nodeName));
	}

	view->SetCollisionShapes(shapes);
}

void ActorScene::SelectCollisionShape(int nodeIndex, int shapeIndex) {
	if (!collision || nodeIndex < 0 || static_cast<size_t>(nodeIndex) >= collision->GetNodes().size() || shapeIndex < 0 ||
		static_cast<size_t>(shapeIndex) >= collision->GetNodes()[nodeIndex].shapes.size()) {
		nodeIndex = -1;
		shapeIndex = -1;
	}

	if (nodeIndex == selNode && shapeIndex == selShape)
		return;

	selNode = nodeIndex;
	selShape = shapeIndex;

	// The node of the shape is the bone whose physics settings go with it
	selectedBone = nodeIndex >= 0 ? collision->GetNodes()[nodeIndex].name : std::string();
	moreBones.clear();

	UpdateCollisionShapes();
	if (view)
		view->Render();

	NotifyCollisionChanged();
}

int ActorScene::GetCollisionMirrorNode(int nodeIndex) const {
	if (nodeIndex < 0 || static_cast<size_t>(nodeIndex) >= mirrorNodes.size())
		return -1;

	return mirrorNodes[nodeIndex];
}

Matrix3 ActorScene::GetCollisionMirrorTransform(int fromNode, int toNode) {
	// Mirrored across the body's middle, which is X in the skeleton
	const Matrix3 mirrorX(-1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f);

	if (!collision || !skeletonLoaded)
		return mirrorX;

	auto& nodes = collision->GetNodes();
	if (fromNode < 0 || toNode < 0 || static_cast<size_t>(fromNode) >= nodes.size() || static_cast<size_t>(toNode) >= nodes.size())
		return mirrorX;

	AnimBone* from = FindSkeletonBone(skeleton, nodes[fromNode].name);
	AnimBone* to = FindSkeletonBone(skeleton, nodes[toNode].name);
	if (!from || !to)
		return mirrorX;

	// From the first node's coordinates to the skeleton's, mirrored there, and into the other node's coordinates,
	// all at rest. For bones that mirror each other this is a flip of X.
	return to->xformToGlobal.rotation.Transpose() * mirrorX * from->xformToGlobal.rotation;
}

void ActorScene::EditCollisionShape(int nodeIndex, int shapeIndex, int ends, int weights, const Vector3& offsetChange, float radiusChange, bool mirror, bool typed) {
	if (!collision)
		return;

	auto& nodes = collision->GetNodes();

	auto apply = [&](int n, int s, const Vector3& change) {
		if (n < 0 || static_cast<size_t>(n) >= nodes.size() || s < 0 || static_cast<size_t>(s) >= nodes[n].shapes.size())
			return;

		auto& shape = nodes[n].shapes[s];
		for (int e = 0; e < (shape.capsule ? 2 : 1); e++) {
			if (!(ends & (1 << e)))
				continue;

			for (int w = 0; w < 2; w++) {
				if (!(weights & (1 << w)))
					continue;

				// The values that change land on hundredths, which keeps them round. A value that was typed is kept to
				// the thousandths the file is written with.
				const float steps = typed ? 1000.0f : 100.0f;
				auto round = [steps](float value) { return std::round(value * steps) / steps; };
				Vector3& offset = shape.points[e].offset[w];
				if (change.x != 0.0f)
					offset.x = round(offset.x + change.x);
				if (change.y != 0.0f)
					offset.y = round(offset.y + change.y);
				if (change.z != 0.0f)
					offset.z = round(offset.z + change.z);
				if (radiusChange != 0.0f)
					shape.points[e].radius[w] = std::max(0.0f, round(shape.points[e].radius[w] + radiusChange));
			}
		}

		shape.edited = true;
		collision->SetModified();
	};

	apply(nodeIndex, shapeIndex, offsetChange);
	StoreMixShape(nodeIndex, shapeIndex);

	if (mirror) {
		const int mirrorNode = GetCollisionMirrorNode(nodeIndex);
		if (mirrorNode >= 0) {
			apply(mirrorNode, shapeIndex, GetCollisionMirrorTransform(nodeIndex, mirrorNode) * offsetChange);
			StoreMixShape(mirrorNode, shapeIndex);
		}
	}

	if (cbpc)
		cbpc->SetCollisions(collision.get());

	UpdateCollisionShapes();
	if (view)
		view->Render();
}

void ActorScene::RevertCollisionShape(int nodeIndex, int shapeIndex, bool mirror) {
	if (!collision || !collisionSaved)
		return;

	auto& nodes = collision->GetNodes();

	auto revert = [&](int n, int s) {
		if (n < 0 || static_cast<size_t>(n) >= nodes.size() || s < 0 || static_cast<size_t>(s) >= nodes[n].shapes.size())
			return;

		CBPC::CollisionShape original;
		if (!GetOriginalShape(n, s, original))
			return;

		// A mix wrote its lines from the shapes as they were then, so a put back shape is written anew
		const size_t line = nodes[n].shapes[s].line;
		nodes[n].shapes[s] = original;
		nodes[n].shapes[s].line = line;
		// Its line may hold the changed values, written there when a shape was added or deleted
		if (!collisionSets.empty() || collision->IsStructureChanged())
			nodes[n].shapes[s].edited = true;
	};

	revert(nodeIndex, shapeIndex);
	StoreMixShape(nodeIndex, shapeIndex);
	if (mirror) {
		revert(GetCollisionMirrorNode(nodeIndex), shapeIndex);
		StoreMixShape(GetCollisionMirrorNode(nodeIndex), shapeIndex);
	}

	collision->RefreshModified();

	if (cbpc)
		cbpc->SetCollisions(collision.get());

	UpdateCollisionShapes();
	if (view)
		view->Render();
}

bool ActorScene::SaveCollisionFile(const std::string& fileName, std::string& errorOut) {
	if (!collision) {
		errorOut = "No CBPC collision file is loaded.";
		return false;
	}

	if (!collision->Save(fileName, &errorOut)) {
		wxLogError("Failed to save CBPC collision file '%s': %s", wxString::FromUTF8(fileName), wxString::FromUTF8(errorOut));
		return false;
	}

	wxLogMessage("Saved CBPC collision file '%s'.", wxString::FromUTF8(fileName));
	collisionSaved = std::make_unique<CBPC::CollisionFile>(*collision);
	FoldCollisionMix();
	ClearUndo(EditCollision);
	NotifyCollisionChanged();
	return true;
}

void ActorScene::NotifyCollisionChanged() {
	if (onCollisionChanged)
		onCollisionChanged();
}

void ActorScene::NotifyPhysicsChanged() {
	if (onPhysicsChanged)
		onPhysicsChanged();
}

/* Genitals */

bool ActorScene::IsGenitalProject(const std::string& setName) {
	const std::string name = ToLower(setName);
	const bool genital = Contains(name, "penis") || Contains(name, "schlong") || Contains(name, "futanari") || Contains(name, "futa ") || Contains(name, "[tng]") ||
						 Contains(name, "genital");
	if (!genital)
		return false;
	// Not the cages, bodies, underwear and collision helpers that name them
	for (const char* other : {"cage", "himbo", "undies", "underwear", "collis", "boxer", "pants", "shorts", "loincloth", "body"})
		if (Contains(name, other))
			return false;
	return true;
}

std::vector<ActorScene::GenitalChoice> ActorScene::GetGenitalChoices() const {
	std::vector<GenitalChoice> choices;
	for (auto& name : setOrder)
		if (IsGenitalProject(name))
			choices.push_back({"project:" + name, name + " (BodySlide)"});

	// SOS's and TNG's meshes in the load order: the heavy one of the two weights
	if (!genitalNifsFound) {
		genitalNifsFound = true;
		const std::string assets = Config["GameDataPath"] + "meshes\\actors\\character\\character assets\\";
		for (const char* folder : {"SOS", "TNG"}) {
			const wxString dir = wxString::FromUTF8(assets + folder);
			if (!wxDirExists(dir))
				continue;
			wxArrayString files;
			wxDir::GetAllFiles(dir, &files, "*.nif", wxDIR_FILES | wxDIR_DIRS);
			for (auto& file : files) {
				const std::string path = file.ToUTF8().data();
				const std::string lower = ToLower(path);
				if ((lower.size() >= 6 && lower.compare(lower.size() - 6, 6, "_0.nif") == 0) || Contains(lower, "cage") || Contains(lower, "collis") || Contains(lower, "1stperson"))
					continue;
				genitalNifs.push_back({"nif:" + path, path.substr(assets.size())});
			}
		}
		std::sort(genitalNifs.begin(), genitalNifs.end(), [](const GenitalChoice& a, const GenitalChoice& b) { return ToLower(a.label) < ToLower(b.label); });
		wxLogMessage("Genitals: %zu SOS and TNG meshes in the load order.", genitalNifs.size());
	}
	choices.insert(choices.end(), genitalNifs.begin(), genitalNifs.end());
	return choices;
}

bool ActorScene::SetGenitals(const std::string& id) {
	if (id == genitalsId && (genitals || id.empty()))
		return true;

	if (genitals) {
		ReleasePart(*genitals);
		genitals.reset();
	}
	genitalsId.clear();

	std::unique_ptr<Part> part;
	if (id.rfind("project:", 0) == 0) {
		part = ReadProject(PartKind::Outfit, id.substr(8));
		if (part)
			ApplyPresetToPart(*part);
	}
	else if (id.rfind("nif:", 0) == 0) {
		const std::string path = id.substr(4);
		part = std::make_unique<Part>();
		part->kind = PartKind::Outfit;
		part->label = wxFileName(wxString::FromUTF8(path)).GetFullName().ToUTF8().data();
		part->nifPath = path;
		part->baseNif = std::make_unique<NifFile>();
		if (!ReadNifFile(path, *part->baseNif)) {
			wxLogWarning("Genitals: the mesh couldn't be loaded: %s", wxString::FromUTF8(path));
			part.reset();
		}
	}

	if (part && skeletonLoaded) {
		part->meshPrefix = "Genitals|";
		genitals = std::move(part);
		genitalsId = id;
		BuildPartMeshes(*genitals);
		wxLogMessage("Genitals: %s", wxString::FromUTF8(genitals->label));
	}

	InvalidateSmp();
	UpdatePump();
	Refresh();
	NotifyPhysicsChanged();
	return id.empty() || genitals != nullptr;
}

/* Reading the simulation */

bool ActorScene::GetBoneMotion(const std::string& boneName, Vector3& simulated, Vector3& animated) const {
	bool found = false;
	if (cbpcRunning && cbpc) {
		auto& overrides = cbpc->GetOverrides();
		auto it = overrides.find(boneName);
		if (it != overrides.end()) {
			simulated = it->second.translation;
			found = true;
		}
	}
	if (!found && smp) {
		auto& overrides = smp->PoseOverrides();
		auto it = overrides.find(boneName);
		if (it != overrides.end()) {
			simulated = it->second.translation;
			found = true;
		}
	}
	if (!found || !skeletonLoaded)
		return false;

	// Where the pose puts it: the bone of the skeleton, posed like the meshes
	AnimBone* bone = FindSkeletonBone(const_cast<AnimSkeleton&>(skeleton), boneName);
	if (!bone)
		return false;
	animated = bone->xformPoseToGlobal.translation;
	return true;
}

std::vector<std::string> ActorScene::GetSimulatedBones() const {
	std::vector<std::string> names;
	if (cbpcRunning && cbpc)
		for (auto& [name, xform] : cbpc->GetOverrides())
			names.push_back(name);
	if (smp)
		for (auto& [name, xform] : smp->PoseOverrides())
			if (std::find(names.begin(), names.end(), name) == names.end())
				names.push_back(name);
	return names;
}

} // namespace BodyPhysics