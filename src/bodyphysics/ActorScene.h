/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "components/Anim.h"
#include "components/CBPCPhysics.h"
#include "components/DiffData.h"
#include "components/PoseData.h"
#include "components/SliderGroup.h"
#include "components/SliderManager.h"
#include "components/SliderSet.h"
#include "files/CBPCollisionFile.h"
#include "physics/Controller.h"
#include "physics/PumpClock.h"
#include "utils/StringStuff.h"


#include "NifFile.hpp"

#include <array>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class SceneView;

namespace BodyPhysics {

struct FsmpJson;

enum class Sex { Female, Male };

// The meshes that make up the actor: one of each of the first five, and any number of outfits
enum class PartKind { Body, Hands, Feet, Head, Hair, Outfit, SmpObject };

// Where the body's own bounce comes from: CBPC, or the SMP object of the body (3BA's), which outfits collide with
enum class BodyMode { Cbpc, Smp };
constexpr size_t PartCount = 5;
const char* PartName(PartKind kind);

// What the view draws over the meshes: the bones the physics moves, the collision shapes, the skeleton, all, or nothing
enum class OverlayMode { Physics, Collisions, Skeleton, All, None };
// Whose nodes the Physics overlay shows: the page picked on the Physics tab, every kind's elsewhere
enum class PhysicsFocus { All, Cbpc, Smp, Softbody };
constexpr int OverlayModeCount = 5;
// The meshes the view can hide: the body with its hands and feet, the head, the hair, the outfits
enum class MeshGroup { Body, Head, Hair, Outfits };
constexpr size_t MeshGroupCount = 4;

// Where a save writes: over the files it read (in the mod they came from), or into Mod Organizer's overwrite folder at
// the same path, which wins over the mods and keeps their files as they are
enum class SaveTarget { Original, Overwrite };

// A file a save writes: its path in the data folder (like SKSE\Plugins\X.txt) and the file it was read from, empty
// for a new one
struct SaveFile {
	std::string relPath;
	std::string originalPath;
	// A file of the preset loaded, which is saved where it is whatever the target
	bool inPreset = false;
};

// The Conditions and Priority of the [Options] of a CBPC collision config file
void ReadCollisionConfigOptions(const std::string& fileName, std::string& conditions, int& priority);

// A mesh of the actor: a BodySlide project with the sliders of the preset, or a NIF file as it is
struct Part {
	PartKind kind = PartKind::Body;
	// The project, or the file name
	std::string label;
	std::string nifPath;
	// Put in front of the shape names to name the meshes on the view, which tells apart shapes of the same name in
	// different parts
	std::string meshPrefix;

	bool fromSliderSet = false;
	SliderSet sliderSet;
	DiffDataSets dataSets;
	SliderManager sliders;

	std::unique_ptr<nifly::NifFile> baseNif;
	// The NIF shown, without the zapped vertices
	std::unique_ptr<nifly::NifFile> modNif;
	// The zapped vertices of each shape of the base NIF, sorted
	std::unordered_map<std::string, std::vector<uint16_t>> zapIndices;
	// The shapes as the sliders shape them at the weight, before skinning
	std::unordered_map<std::string, std::vector<nifly::Vector3>> morphedVerts;
	std::vector<std::string> shapeNames;
	// The body part slots (dismember partitions) its shapes are in, like 32 for the body
	std::set<uint16_t> slots;
	bool visible = true;
	// An outfit worn over it has its slot, so the game wouldn't show it
	bool covered = false;
	// Its meshes weren't skinned while it was hidden, and are when it's shown again
	bool skinStale = false;

	// The skinning, which the HDT-SMP simulation holds pointers into
	std::unique_ptr<AnimInfo> anim;
	bool hasSmpLinks = false;
	// The shapes its physics XMLs collide with (per-vertex-shape, per-triangle-shape), while SMP runs
	std::set<std::string> colliderShapes;
	// GT Softbody's: one of its bodies or its collision objects
	bool softbody = false;
	// Physics XMLs of shapes by their names, from the game's defaultBBPs.xml
	Physics::ShapePhysicsFileMap bbpFiles;
	// Whether the part takes part in the HDT-SMP and the CBPC simulation, while those run
	bool smpWanted = true;
	bool cbpcEnabled = true;
};

// The actor on the view: its body, hands, feet, head and hair, the skeleton that poses and animates it, its
// CBPC collision shapes and physics, and HDT-SMP physics for meshes that have it
class ActorScene {
public:
	explicit ActorScene(SceneView* view);
	~ActorScene();

	ActorScene(const ActorScene&) = delete;
	ActorScene& operator=(const ActorScene&) = delete;

	// Called when the collision file, the selected shape or the physics state changed, for the controls
	std::function<void()> onCollisionChanged;
	std::function<void()> onPhysicsChanged;
	// Called when the body project changed without the Actor page choosing it (the male SMP bodies)
	std::function<void()> onBodyChanged;
	// Called when a bone was picked in the view: a CBPC one or an SMP one
	std::function<void()> onCbpcBonePicked;
	std::function<void()> onSmpBonePicked;
	// Called when what can be undone changed
	std::function<void()> onUndoChanged;
	// Called once a second while the view runs, with the frame rate and how long each part of a frame took; with an
	// empty text when it stops
	std::function<void(const std::string&)> onFrameStats;

	// Called when the genitals' pose changed, the body was turned, or the presets added to the project changed
	std::function<void()> onPoseChanged;
	std::function<void()> onBodyTransformChanged;
	std::function<void()> onPresetsChanged;

	/* Saving */
	// Mod Organizer's overwrite folder, ending in a separator. Empty without Mod Organizer.
	std::string GetOverwriteFolder() const;
	// Where a file of the data folder, like "SKSE\Plugins\X.txt", is written to by a save for the target. original is
	// the file it was read from, if any.
	std::string GetTargetPath(const std::string& relPath, const std::string& original, SaveTarget target) const;
	// Whether the file belongs to the CBPC or SMP preset loaded. The preset is read over the load order and the overwrite
	// folder, so a copy of its file saved there would never be read back: its files are saved in place.
	bool IsPresetSourceFile(const std::string& fileName) const;
	// Where files a save makes go, like the tuning mode's: the overwrite folder, or the data folder without Mod Organizer
	std::string GetNewFilePath(const std::string& relPath) const;
	// What each save would write, for the save prompt
	std::vector<SaveFile> GetCbpcPhysicsSaveFiles() const;
	std::vector<SaveFile> GetCollisionSaveFiles() const;
	std::vector<SaveFile> GetSmpSaveFiles() const;
	std::vector<SaveFile> GetFsmpSaveFiles() const;
	// The changes: each changed setting into the file that sets it (one CBPConfig_zz_BodyPhysics.txt for the ones no file
	// sets), the collision file, the changed physics XMLs, FSMP's settings
	bool SaveCbpcPhysics(SaveTarget target, std::string& errorOut);
	bool SaveCollision(SaveTarget target, std::string& errorOut);
	bool SaveSmpXmls(SaveTarget target, std::string& errorOut);
	bool SaveFsmp(SaveTarget target, std::string& errorOut);
	// With a preset folder: all of the actor's physics and collisions in two files, CBPConfig_zz_Preset_AIO_F.txt and
	// CBPCollisionConfig_AIO_F.txt (M for men), in the folder or the overwrite folder
	bool SaveCbpcPresetAio(SaveTarget target, std::string& errorOut);
	// Writes a group's files as they are now into a folder, at their paths in the data folder, like a mod of them
	bool ExportCbpcPhysics(const std::string& folder, std::string& errorOut);
	bool ExportCollision(const std::string& folder, std::string& errorOut);
	bool ExportSmpXmls(const std::string& folder, std::string& errorOut);
	bool ExportFsmp(const std::string& folder, std::string& errorOut);

	/* View */
	void SetOverlayMode(OverlayMode mode);
	// On the SMP and Softbody pages the Collisions overlay shows the meshes SMP collides with, tinted
	void UpdateSmpCollisionView();
	OverlayMode GetOverlayMode() const { return overlayMode; }
	void SetPhysicsFocus(PhysicsFocus focus);
	PhysicsFocus GetPhysicsFocus() const { return physicsFocus; }
	void SetMeshGroupShown(MeshGroup group, bool shown);
	bool IsMeshGroupShown(MeshGroup group) const { return meshGroupShown[static_cast<size_t>(group)]; }

	/* Turning the body to set angles: degrees around X, Y and Z, turned in that order */
	nifly::Vector3 GetBodyRotation() const;
	void SetBodyRotation(const nifly::Vector3& degrees);

	// The genitals like SOS and TNG pose them: erection 0 (soft) to 100 (erect), angle -9 (down) to 9 (up)
	bool HasGenitalBones() const;
	void SetGenitalPose(float erection, float angle);
	float GetGenitalErection() const { return genitalErection; }
	float GetGenitalAngle() const { return genitalAngle; }

	/* CBPC presets added to the project, over the collision file and the physics */
	bool AddCollisionPreset(const std::string& fileName, std::string& errorOut);
	bool AddPhysicsPreset(const std::string& fileName, std::string& errorOut);
	void RemoveAddedPresets();
	bool HasAddedPresets() const { return !collisionSets.empty() || !physicsPresets.empty(); }
	// The collision files of the table: the project's first, then the added ones; empty without added ones
	size_t GetCollisionSetCount() const { return collisionSets.size(); }
	std::string GetCollisionSetLabel(size_t set) const;
	// The nodes of the table, of every set
	std::vector<std::string> GetCollisionMixNodes() const;
	// The shapes a set has on a node, -1 without the node
	int CountSetShapes(size_t set, const std::string& node) const;
	bool IsSetNodeOn(size_t set, const std::string& node) const;
	void SetSetNodeOn(size_t set, const std::string& node, bool on);
	size_t GetPhysicsPresetCount() const { return physicsPresets.size(); }
	std::string GetPhysicsPresetLabel(size_t index) const;
	// The actor's sections that an added physics file sets
	std::vector<std::string> GetPhysicsMixSections() const;
	bool PhysicsPresetHasSection(size_t index, const std::string& section) const;
	// Which file a section's values come from: -1 for the installed files, else the added file
	int GetPhysicsSectionSource(const std::string& section) const;
	void SetPhysicsSectionSource(const std::string& section, int source);

	/* Mixing by body region: the project and the presets imported into it are the sources; a region (or one bone of it)
	   takes both its collision shapes and its bounce physics from the source picked */
	enum class CbpcRegion { Breasts, Butt, Belly, Thighs, Calves, Feet, Hands, Vagina, Genitals, Other };
	static const char* RegionName(CbpcRegion region);
	static CbpcRegion RegionOf(const std::string& node);
	// A whole preset (a folder: its collision file for the actor and its bounce configs, mapped through its own node map
	// onto the actor's sections) or one of its files. Node names are put the way the skeleton (3BA's) has them.
	bool ImportCbpcPreset(const std::string& path, std::string& errorOut);
	// The project (0) and the imported presets
	size_t GetMixSourceCount() const;
	std::string GetMixSourceLabel(size_t source) const;
	std::vector<CbpcRegion> GetMixRegions() const;
	// The nodes of a region: those with collision shapes in a source, and those CBPC moves for the actor
	std::vector<std::string> GetRegionNodes(CbpcRegion region) const;
	bool SourceHasNode(size_t source, const std::string& node) const;
	bool SourceHasRegion(size_t source, CbpcRegion region) const;
	// The source a node or a region takes everything from; -1 when it's mixed
	int GetNodeSource(const std::string& node) const;
	int GetRegionSource(CbpcRegion region) const;
	void SetNodeSource(const std::string& node, size_t source);
	void SetRegionSource(CbpcRegion region, size_t source);
	// A node name as the skeleton or the project has it, for one written another way (HDT Belly, NPC L Breast01...)
	std::string CanonicalCbpcNode(const std::string& name) const;

	/* Editing the collision shapes in the view */
	// Shapes hidden from the view, which still collide
	void HideCollisionShapes(const std::vector<std::pair<int, int>>& shapes);
	void RevealAllCollisionShapes();
	size_t GetHiddenShapeCount() const { return hiddenShapes.size(); }
	// More shapes selected with Ctrl, besides the selected one
	void ToggleCollisionMultiSelect(int nodeIndex, int shapeIndex);
	void ClearCollisionMultiSelect();
	// The selected shape and those selected with it
	std::vector<std::pair<int, int>> GetSelectedShapes() const;
	// A sphere or capsule on the bone, which becomes a node of the file with the roles if it isn't one
	bool AddCollisionShape(const std::string& bone, bool capsule, uint8_t roles, std::string& errorOut);
	bool DeleteCollisionShapes(const std::vector<std::pair<int, int>>& shapes);
	// The node's roles in the collision file, 0 if it isn't a node of it
	uint8_t GetCollisionNodeRoles(const std::string& bone) const;
	// What a shape is part of: its bone, whether CBPC moves it, and what it can and can't collide with
	std::string DescribeCollisionShape(int nodeIndex, int shapeIndex) const;
	// The bone of the skeleton overlay under the mouse, from the view
	std::vector<std::string> GetSkeletonBoneNames() const;

	/* FSMP: its configs.json, with the user's userConfigs.json over it, and its presets */
	bool LoadFsmpConfig(std::string* errorOut = nullptr);
	// The presets of configsPresets\, by name without .json
	std::vector<std::string> GetFsmpPresetNames() const;
	bool ApplyFsmpPreset(const std::string& name, std::string& errorOut);
	// A setting by its key, like "solver.numIterations"
	bool GetFsmpValue(const std::string& key, double& value) const;
	void SetFsmpValue(const std::string& key, double value);
	bool IsFsmpModified() const { return fsmpModified; }
	// The file Save writes the settings to, and where they were read from
	std::string GetFsmpSourceFile() const { return fsmpSourcePath; }
	// A settings file that's there but couldn't be read: it isn't written over
	std::string GetFsmpUnreadFile() const { return fsmpUnreadPath; }
	Physics::EngineStats GetSmpStats() const;
	Physics::EngineSettings GetSmpEngineSettings() const { return fsmpEngine; }

	/* Setup */
	// Reads the slider set names and groups of BodySlide's projects
	void ScanProjects();
	Sex GetSex() const { return sex; }
	// Loads the skeleton of the sex and drops every mesh. False if the skeleton couldn't be loaded.
	bool SetSex(Sex newSex);
	bool IsFemale() const { return sex == Sex::Female; }

	/* Body */
	// The bodies to choose from for the sex, and the one taken without a choice
	std::vector<std::string> GetBodyChoices(Sex forSex) const;
	std::string GetDefaultBody(Sex forSex) const;
	// Loads the body project with the hands and feet that go with it
	bool LoadBody(const std::string& bodySet);
	const std::string& GetBodySet() const { return bodySet; }
	std::vector<std::string> GetPresetNames();
	void SetPreset(const std::string& presetName);
	// The preset the next body is loaded with, if it has it
	void SetPendingPreset(const std::string& presetName) { preset = presetName; }
	const std::string& GetPreset() const { return preset; }
	void SetWeight(int newWeight);
	int GetWeight() const { return weight; }

	/* Head and hair */
	// The head meshes RaceMenu saved, relative to SKSE\Plugins\CharGen
	std::vector<std::string> FindHeads() const;
	std::string GetHeadFolder() const;
	// High Poly Head's head of the sex, or the game's, from the loose files or the archives. Empty if there's none.
	std::string GetDefaultHeadPath() const;
	// Loads a head NIF, or removes the head with an empty path
	bool LoadHead(const std::string& filePath);
	// Leaves out the hair a head mesh has of its own: RaceMenu saves the hair the character wears with the head
	void SetHideHeadHair(bool hide);
	// The hair meshes with HDT-SMP physics in the game's hair folder, relative to it
	std::vector<std::string> FindSmpHairs() const;
	std::string GetHairFolder() const;
	bool LoadHair(const std::string& filePath);
	const Part* GetPart(PartKind kind) const { return parts[static_cast<size_t>(kind)].get(); }
	void SetPartVisible(PartKind kind, bool visible);

	/* Genitals: a body part, from a BodySlide project (TNG, TRX, futanari addons) or an SOS or TNG mesh of the load order */
	struct GenitalChoice {
		// "project:<name>" or "nif:<full path>"
		std::string id;
		std::string label;
	};
	std::vector<GenitalChoice> GetGenitalChoices() const;
	static bool IsGenitalProject(const std::string& setName);
	// Wears the genitals, empty for none
	bool SetGenitals(const std::string& id);
	const std::string& GetGenitals() const { return genitalsId; }

	/* Outfits: any BodySlide project, worn over the body with the body's preset */
	std::vector<std::string> GetProjectGroups() const;
	// The projects of a group (all with an empty group) whose names have the filter in them
	std::vector<std::string> GetProjects(const std::string& group, const std::string& filter) const;
	bool AddOutfit(const std::string& setName);
	void RemoveOutfit(size_t index);
	void ClearOutfits();
	size_t GetOutfitCount() const { return outfits.size(); }
	const Part* GetOutfit(size_t index) const { return index < outfits.size() ? outfits[index].get() : nullptr; }
	void SetOutfitVisible(size_t index, bool visible);
	void SetOutfitSmp(size_t index, bool enable);
	void SetOutfitCbpc(size_t index, bool enable);
	// Hides the body, hands, feet and hair where an outfit has their slot, like the game
	void SetHideCoveredParts(bool hide);
	bool IsHideCoveredParts() const { return hideCoveredParts; }

	/* HDT-SMP: one world for all the actor's meshes, like the game */
	bool HasSmpMeshes() const;
	void SetSmpEnabled(bool enable);
	bool IsSmpEnabled() const { return smpEnabled; }
	bool IsSmpRunning() const { return smp != nullptr; }
	void SetSmpPaused(bool paused);
	bool IsSmpPaused() const { return smpPaused; }
	// Puts the simulated bones back on the pose, at rest
	void ResetSmp();
	void SetSmpWind(int directionIndex, int strengthPercent);
	size_t GetSmpSystemCount() const { return smpSystemCount; }
	// What the XMLs ask for that isn't there
	const std::vector<std::string>& GetSmpWarnings() const { return smpWarnings; }
	// Bones the XMLs name without physics values, which follow the animation: what HDT-SMP logs about them
	const std::vector<std::string>& GetSmpInfos() const { return smpInfos; }

	/* Body physics */
	void SetBodyMode(BodyMode mode);
	BodyMode GetBodyMode() const { return bodyMode; }
	// The SMP objects of the body BodySlide has projects for (3BA's for the player and for the NPC cup sizes). For men,
	// the body projects with SMP physics (HIMBO's "... Phys SMP"), which are the body itself.
	std::vector<std::string> GetSmpObjectChoices() const;
	// The SMP object or male SMP body taken without a choice
	std::string GetDefaultSmpObject() const;
	// Wears the SMP object, which takes part in SMP while the body mode is SMP. Empty for none. For men, the body
	// project worn while the body mode is SMP.
	bool SetSmpObject(const std::string& setName);
	const std::string& GetSmpObject() const { return smpObjectName; }
	// The SMP object is invisible in the game; showing it shows its collision meshes
	void SetSmpObjectVisible(bool visible);
	// Wearing outfits other than hair and genitals, which CBPC's body editing is off for
	bool HasWearables() const;
	bool CanEditCbpc() const { return bodyMode == BodyMode::Cbpc && !HasWearables(); }

	/* Bones */
	void SetShowCbpcBones(bool show);
	void SetShowSmpBones(bool show);
	bool IsShowCbpcBones() const { return showCbpcBones; }
	bool IsShowSmpBones() const { return showSmpBones; }
	// Selects a node CBPC simulates, and the first collision shape on it if it has one. Empty for none.
	void SelectBone(const std::string& name);
	const std::string& GetSelectedBone() const { return selectedBone; }
	// The CBPC bones picked: the one SelectBone picked, then the ones Ctrl+click added
	std::vector<std::string> GetSelectedBones() const;
	// Adds a CBPC bone to the picked ones, or takes it out
	void ToggleBone(const std::string& name);
	// Picks a bone marker of the view: a CBPC node, or an SMP bone ("smp:xml|bone"). add: adds it to the bones picked of
	// its kind, or takes it out, like Ctrl+click.
	void PickBone(const std::string& markerName, bool add = false);
	bool IsMarkerSelected(const std::string& markerName) const;
	// How much of the visible meshes moves with the bone at most, 0 to 1: the largest skin weight a vertex gives it
	float GetBoneSkinWeight(const std::string& bone) const;

	/* Where the physics comes from: the load order (the game's Data folder as Mod Organizer shows it), or a preset (a
	   folder or one file) read over it, which is what's edited and saved, the load order filling in what it lacks */
	// What a folder or a file has for each kind of physics
	struct PresetContents {
		std::string cbpcPath;
		std::string collisionFile;
		std::string smpPath;
		size_t cbpcFiles = 0;
		size_t smpXmls = 0;
		bool softbody = false;
		bool IsEmpty() const { return cbpcPath.empty() && collisionFile.empty() && smpPath.empty(); }
	};
	static PresetContents DescribePreset(const std::string& path);
	// Until physics is chosen, CBPC doesn't start and SMP doesn't build
	void SetPhysicsHeld(bool held) { physicsHeld = held; }
	bool IsPhysicsHeld() const { return physicsHeld; }

	/* CBPC files */
	// A folder of CBPC files read over the game's, like a preset mod installed last, or one CBPConfig or
	// CBPCollisionConfig file. A folder's SKSE\Plugins folder is taken if it has one. Empty for none. Reads the configs
	// and the actor's collision file again.
	bool SetCbpcPresetFolder(const std::string& folder, std::string* errorOut = nullptr);
	const std::string& GetCbpcPresetFolder() const { return cbpcPresetFolder; }
	// The collision file a preset gives, which comes before the one the load order gives the actor
	const std::string& GetCbpcCollisionPreset() const { return cbpcCollisionPreset; }
	// The folder of the preset, or of its file
	std::string GetCbpcPresetDir() const;
	bool IsCbpcPresetFile() const;

	/* SMP files */
	// A folder of physics XMLs (a mod's, at their paths in Data, or loose) or one XML read instead of the load order's.
	// An XML no mesh links by its name goes on the body, as its physics. Empty for none.
	bool SetSmpPreset(const std::string& path, std::string* errorOut = nullptr);
	const std::string& GetSmpPreset() const { return smpPreset; }
	// The XMLs the meshes shown link, by their paths in Data
	std::vector<std::string> GetSmpLinkedXmls() const;
	// Whether an XML in use was read from the preset, and not the load order
	bool IsSmpXmlFromPreset(const std::string& xml) const;
	// Another XML's text in place of one in use, as an unsaved change to it
	bool ImportSmpXml(const std::string& xml, const std::string& fileName, std::string& errorOut);
	// Builds the SMP world again now, as the meshes and XMLs are
	void RebuildSmpNow();
	// Whether a mesh shown links a Softbody XML (GT Softbody's bodies), and picks its first bone for the SMP page
	bool HasSoftbody() const;
	std::string GetSoftbodyXml() const;
	void SelectSoftbodyXml();
	// GT Softbody's body projects (GT_Softbody, GT_SoftbodyUltra) and its collision objects (GT_Softbody_*Collision)
	static bool IsSoftbodyBody(const std::string& setName);
	// Whether an XML, or a note that names one, is GT Softbody's: its own XMLs and those its bodies and collision objects link
	bool IsSoftbodyXml(const std::string& text) const;
	static bool IsSoftbodyCollisionObject(const std::string& setName);
	std::vector<std::string> GetSoftbodyBodies() const;
	std::vector<std::string> GetSoftbodyCollisionObjects() const;
	// The Softbody XMLs of the load order (softbodyFix.xml, softbody1-6.xml, softbodyUFix.xml...), full paths
	std::vector<std::string> FindSoftbodyXmls() const;
	// The folders CBPC's files are read from, later ones over earlier ones: the game's, the output folder's, the preset's
	std::vector<std::string> GetCbpcFolders() const;
	bool IsInCbpcPresetFolder(const std::string& fileName) const;

	/* CBPC physics settings */
	// Reads the CBPC configs if they aren't yet, without starting the simulation
	bool EnsureCbpcConfig(std::string* errorOut = nullptr);
	// The section of settings a node is mapped to, empty if CBPC doesn't move it for the actor
	std::string GetCbpcSection(const std::string& node) const;
	// The section of the node on the other side (L/R), empty if there's none or it's the same section
	std::string GetCbpcMirrorSection(const std::string& node) const;
	// The sections of the nodes CBPC moves for the actor
	std::vector<std::string> GetActorCbpcSections() const;
	std::vector<std::string> GetCbpcSettingKeys(const std::string& section) const;
	bool GetCbpcSetting(const std::string& section, const std::string& key, float& value0, float& value100) const;
	// The setting as the files had it when they were read (or saved), before the changes made since
	bool GetCbpcSettingOriginal(const std::string& section, const std::string& key, float& value0, float& value100) const;
	// The file a setting's value comes from, empty for CBPC's default
	std::string GetCbpcSettingSource(const std::string& section, const std::string& key) const;
	// The one file all of the actor's body physics comes from, empty when it comes from several
	std::string GetCbpcPhysicsSourceFile() const;
	// weights is a bit mask: 1 weight 0, 2 weight 100. mirrorSection, if any, gets the mirrored change.
	void ChangeCbpcSetting(const std::string& section, const std::string& key, int weights, float change, const std::string& mirrorSection = {});
	void SetCbpcSetting(const std::string& section, const std::string& key, int weights, float value, const std::string& mirrorSection = {});
	// Where a setting's change goes in the other side's section at a weight (1 weight 0, 2 weight 100): its key (a min
	// offset's mirror can be the max one) and whether it changes the same way (1) or the opposite (-1)
	bool GetCbpcSettingMirror(const std::string& section, const std::string& mirrorSection, const std::string& key, int weightBit, std::string& otherKey, float& sign) const;
	bool IsCbpcPhysicsModified() const { return cbpcPhysicsModified; }
	// The file the changed settings no file sets are saved to, which CBPC reads after its other configs
	std::string GetCbpcOverrideFile() const;
	// The body physics of the actor's sections, all in one file
	bool SaveCbpcPhysicsAs(const std::string& fileName, std::string& errorOut);
	// CBPC's tuning mode: TuningMode in CBPCMasterConfig.txt for the collision files and Tuning.rate for the bounce
	// configs, so the game reads them again every 2 seconds or so
	bool IsCbpcTuningMode() const;
	bool SetCbpcTuningMode(bool on, std::string& errorOut);

	/* Poses and animation */
	static constexpr int PoseRest = 0;
	static constexpr int PoseFirst = 1;
	std::vector<std::string> GetPoseNames();
	int GetPose() const { return poseIndex; }
	void SetPose(int index);
	bool LoadAnimation(const std::string& filePath, std::string& errorOut);
	std::vector<std::string> GetAnimationNames();
	int GetAnimation() const { return animIndex; }
	bool SetAnimation(int index, std::string* errorOut = nullptr);
	bool IsAnimationPlaying() const { return animPlaying; }
	void SetAnimationPlaying(bool playing);
	size_t GetAnimationFrameCount();
	int GetAnimationFrame() const { return static_cast<int>(animFrame); }
	void SeekAnimation(int frame);
	void SetAnimationSpeed(double speed) { animSpeed = speed; }
	bool IsAnimationInterpolated() const { return animInterpolate; }
	void SetAnimationInterpolate(bool interpolate) { animInterpolate = interpolate; }

	/* Simulation */
	// One tick of the animation and the simulations, then the meshes are skinned again and drawn. Paces itself.
	void Pump();
	bool IsPumping() const { return animPlaying || cbpcRunning || (IsSmpRunning() && !smpPaused) || smpDirty; }
	// Microseconds until the next frame is due; negative when it's overdue
	long long UntilFrameDue() const { return clock.UntilDue().GetValue(); }
	// Puts the CBPC and HDT-SMP bodies back on the pose, at rest
	void ResetPhysics();
	void InjectCameraYaw(float degrees);
	// Times the parts of each frame and reports them through onFrameStats
	void SetFrameStatsEnabled(bool enabled);
	bool IsFrameStatsEnabled() const { return frameStats.enabled; }

	/* CBPC physics */
	// Starts the bounce simulation of the configs in the game's SKSE\Plugins folder. On failure, errorOut says why.
	bool StartCbpc(std::string* errorOut = nullptr);
	void StopCbpc();
	bool IsCbpcRunning() const { return cbpcRunning; }
	// Reads the CBPC configs and the collision file again, and starts the simulation again if it ran
	bool ReloadCbpc(std::string* errorOut = nullptr);
	void SetCbpcCollisionsEnabled(bool enable);
	bool AreCbpcCollisionsEnabled() const { return cbpcCollisions; }
	// The game's frame rate. CBPC moves the nodes once per game frame, and without its FpsCorrection how far they
	// bounce depends on it. Chosen once, it's remembered; until then it's SSE Display Tweaks' frame rate limit, else 60.
	int GetCbpcGameFps();
	void SetCbpcGameFps(int fps);
	// SSE Display Tweaks' FramerateLimit in the plugin folders, and the file it's from. 0 without one.
	int FindGameFpsLimit(std::string* fileOut = nullptr) const;
	// What the last start found, for the controls
	const std::string& GetCbpcStatus() const { return cbpcStatus; }

	/* CBPC collision shapes */
	std::string GetPluginFolder() const;
	// The skeleton the game gives the sex, in the game's data folder
	std::string GetGameSkeletonPath() const;
	// The collision config CBPC gives the actor: the specific file whose conditions match it with the highest
	// priority, or else the general one. Empty if there's none.
	std::string FindActorCollisionFile() const;
	bool LoadCollisionFile(const std::string& fileName, std::string& errorOut);
	const CBPC::CollisionFile* GetCollisionFile() const { return collision.get(); }
	bool IsCollisionModified() const { return collision && collision->IsModified(); }
	void SetCollisionVisible(bool visible);
	bool IsCollisionVisible() const { return collisionVisible; }
	void SelectCollisionShape(int nodeIndex, int shapeIndex);
	void GetCollisionSelection(int& nodeIndex, int& shapeIndex) const {
		nodeIndex = selNode;
		shapeIndex = selShape;
	}
	int GetCollisionMirrorNode(int nodeIndex) const;
	// ends and weights are bit masks: 1 the first end or weight 0, 2 the second end or weight 100
	void EditCollisionShape(int nodeIndex, int shapeIndex, int ends, int weights, const nifly::Vector3& offsetChange, float radiusChange, bool mirror, bool typed = false);
	void RevertCollisionShape(int nodeIndex, int shapeIndex, bool mirror);
	bool SaveCollisionFile(const std::string& fileName, std::string& errorOut);
	// The text of the collision file as a file for the actor's sex: [Options] with its conditions and a priority
	std::string MakeActorCollisionText(int priority) const;

	/* Undo: the changes to the collision shapes, the CBPC physicsand the SMP values */
	enum EditScope : int { EditCollision = 1, EditCbpcPhysics = 2, EditSmp = 4 };
	// Starts a change that undoes as one step, like a slider held and let go. cbpcSections and smpXmls are what it
	// may change.
	void BeginEdit(int scope, const std::string& label, const std::vector<std::string>& cbpcSections = {}, const std::vector<std::string>& smpXmls = {});
	void EndEdit();
	bool IsEditing() const { return pendingEdit != nullptr; }
	bool CanUndo() const { return !undoStack.empty(); }
	bool CanRedo() const { return !redoStack.empty(); }
	std::string GetUndoLabel() const;
	std::string GetRedoLabel() const;
	bool Undo();
	bool Redo();
	void ClearUndo();
	// Forgets what could be undone of the scopes saved; the changes of the others stay
	void ClearUndo(int scope);
	// After the collision file was saved: the mix becomes the project's file
	void FoldCollisionMix();

	/* Turning and moving the body, for the physics to react and to see it from below or lying down */
	bool IsBodyMoved() const;
	// Turns the body around its hips: yaw around the up axis, pitch around the given axis
	void TurnBody(float yawDegrees, float pitchDegrees, const nifly::Vector3& pitchAxis);
	void MoveBody(const nifly::Vector3& offset);
	void ResetBodyTransform();
	// A bone as the pose, the animation and the turned body leave it, without what the physics adds. False if there's none.
	bool GetPoseBone(const std::string& name, nifly::MatTransform& out);
	// The body's bone the ray passes closest to (NIF coordinates), or nothing
	std::string FindPoseBoneNearRay(const nifly::Vector3& origin, const nifly::Vector3& dir);

	/* SMP bones: the values the physics XMLs give the bones and the joints, changed while it runs */
	const std::vector<Physics::SmpBoneInfo>& GetSmpBones() const { return smpBones; }
	const std::vector<Physics::SmpJointInfo>& GetAllSmpJoints() const { return smpJoints; }
	// A joint as the simulation has it now: its axes and how far it's moved along and about them
	bool GetSmpJointState(const std::string& xml, const std::string& bodyA, const std::string& bodyB, Physics::SmpJointState& out) const {
		return smp && smp->GetJointState(xml, bodyA, bodyB, out);
	}
	// Where a bone CBPC or SMP moves is now, and where the pose or animation alone would put it, in NIF space (x the actor's
	// right, y forward, z up while the body isn't turned). False for a bone no simulation moves now.
	bool GetBoneMotion(const std::string& bone, nifly::Vector3& simulated, nifly::Vector3& animated) const;
	// The bones CBPC or SMP move now
	std::vector<std::string> GetSimulatedBones() const;
	const Physics::SmpBoneInfo* FindSmpBone(const std::string& xml, const std::string& bone) const;
	// The joints of the XML that hold the bone
	std::vector<Physics::SmpJointInfo> GetSmpJoints(const std::string& xml, const std::string& bone) const;
	const Physics::SmpJointInfo* FindSmpJoint(const std::string& xml, const std::string& bodyA, const std::string& bodyB) const;
	void SelectSmpBone(const std::string& xml, const std::string& bone);
	const std::string& GetSelectedSmpXml() const { return selectedSmpXml; }
	const std::string& GetSelectedSmpBone() const { return selectedSmpBone; }
	// The SMP bones picked, (xml, bone): the one SelectSmpBone picked, then the ones Ctrl+click or the list added
	std::vector<std::pair<std::string, std::string>> GetSelectedSmpBones() const;
	void SetSelectedSmpBones(const std::vector<std::pair<std::string, std::string>>& bones);
	// Adds an SMP bone to the picked ones, or takes it out
	void ToggleSmpBone(const std::string& xml, const std::string& bone);
	// The bone of the other side (L/R) in the same XML, empty if there's none
	std::string GetSmpMirrorBone(const std::string& xml, const std::string& bone) const;
	// Where a value's change goes on the other side (L/R): the bone or the joint there, its key (a lower limit's mirror
	// can be the upper one) and whether it changes the same way (1) or the opposite (-1). False if there's none.
	bool GetSmpBoneMirror(const std::string& xml, const std::string& bone, const std::string& key, std::string& otherBone, std::string& otherKey, float& sign) const;
	bool GetSmpJointMirror(const std::string& xml,
						   const std::string& bodyA,
						   const std::string& bodyB,
						   const std::string& key,
						   std::string& otherA,
						   std::string& otherB,
						   std::string& otherKey,
						   float& sign) const;
	void ChangeSmpBoneValue(const std::string& xml, const std::string& bone, const std::string& key, float change, bool mirror);
	void SetSmpBoneValue(const std::string& xml, const std::string& bone, const std::string& key, float value, bool mirror);
	void ChangeSmpJointValue(const std::string& xml, const std::string& bodyA, const std::string& bodyB, const std::string& key, float change, bool mirror);
	void SetSmpJointValue(const std::string& xml, const std::string& bodyA, const std::string& bodyB, const std::string& key, float value, bool mirror);
	bool IsSmpXmlModified(const std::string& xml) const;
	std::vector<std::string> GetModifiedSmpXmls() const;
	bool SaveSmpXmlAs(const std::string& xml, const std::string& fileName, std::string& errorOut);
	// Throws the changes to the XML away
	void RevertSmpXml(const std::string& xml);
	// The file the XML was read from
	std::string GetSmpXmlSource(const std::string& xml) const;
	// Shows the shapes at weight 0 or 100 instead of the actor's weight, -1 to follow the actor
	void SetCollisionWeightOverride(int overrideWeight);
	int GetCollisionWeight() const;
	// Places the collision shapes on the nodes as they are now. Doesn't render.
	void UpdateCollisionShapes();

private:
	SceneView* view = nullptr;

	Sex sex = Sex::Female;
	// The skeleton that poses the meshes. Declared before everything bound to it.
	AnimSkeleton skeleton;
	bool skeletonLoaded = false;
	std::array<std::unique_ptr<Part>, PartCount> parts;
	std::vector<std::unique_ptr<Part>> outfits;
	int nextOutfitId = 0;
	bool hideCoveredParts = true;
	std::unique_ptr<Part> smpObject;
	std::string smpObjectName;
	std::unique_ptr<Part> genitals;
	std::string genitalsId;
	// The genital meshes of the load order, found once
	mutable std::vector<GenitalChoice> genitalNifs;
	mutable bool genitalNifsFound = false;
	bool smpObjectVisible = false;
	// The Collisions overlay on the SMP and Softbody pages shows SMP's own collision meshes: the SMP object's or
	// Softbody's collision object's
	bool smpCollisionOverlay = false;
	bool IsSmpObjectShown() const { return smpObjectVisible || smpCollisionOverlay; }
	BodyMode bodyMode = BodyMode::Cbpc;
	// For men, the body worn while the body mode is CBPC, put back when it is again
	std::string cbpcBodySet;

	// Where the body is turned and moved to, around the hips
	nifly::MatTransform bodyTransform;
	nifly::Vector3 bodyPivot;

	// The HDT-SMP world of all the parts. It holds pointers into the parts' NIFs and skinning, so it goes before any
	// of them changes, and is built again once they're done changing.
	std::unique_ptr<Physics::Controller> smp;
	bool smpDirty = false;
	bool smpPaused = false;
	size_t smpSystemCount = 0;
	std::vector<std::string> smpWarnings;
	std::vector<std::string> smpInfos;
	int windDirection = 0;
	int windStrength = 0;
	// Shape name -> physics XML, from defaultBBPs.xml
	std::map<std::string, std::string> defaultBbps;
	bool defaultBbpsLoaded = false;

	// The physics XMLs the world was built from, as read and as changed, by their lower case path
	struct SmpXmlDoc {
		std::string path;
		std::string sourceFile;
		std::string original;
		std::string text;
		// Read from the SMP preset rather than the load order
		bool fromPreset = false;
	};
	std::map<std::string, SmpXmlDoc> smpXmls;
	std::vector<Physics::SmpBoneInfo> smpBones;
	std::vector<Physics::SmpJointInfo> smpJoints;
	std::string selectedSmpXml;
	std::string selectedSmpBone;
	// The SMP bones picked after the first one
	std::vector<std::pair<std::string, std::string>> moreSmpBones;
	// A change the running world couldn't take, so it's built again once the change is done
	bool smpRebuildAfterEdit = false;

	bool showCbpcBones = false;
	bool showSmpBones = false;
	std::string selectedBone;
	// The CBPC bones picked after the first one
	std::vector<std::string> moreBones;

	// BodySlide's projects: the file of each slider set, in the order they were found
	std::map<std::string, std::string, case_insensitive_compare> setFiles;
	std::vector<std::string> setOrder;
	SliderSetGroupCollection groups;

	std::string bodySet;
	std::string preset;
	int weight = 100;
	bool hideHeadHair = true;
	bool smpEnabled = false;

	PoseDataCollection poses;
	bool posesLoaded = false;
	// The walk, run and other locomotion animations of the sex at the start of the animation list
	size_t standardAnimCount = 0;
	int poseIndex = PoseRest;
	int animIndex = -1;
	bool animPlaying = false;
	bool animInterpolate = true;
	double animFrame = 0.0;
	double animSpeed = 1.0;
	PoseData animBlendPose;
	Physics::PumpClock clock;

	// How long the parts of the frames took, summed until they're reported
	struct FrameStats {
		enum Stage { Animation, Smp, Cbpc, Skinning, Normals, Shapes, Drawing, Count };
		using Clock = std::chrono::steady_clock;

		bool enabled = false;
		double current[Count] = {};
		double total[Count] = {};
		int frames = 0;
		Clock::time_point windowStart;

		Clock::time_point Now() const { return enabled ? Clock::now() : Clock::time_point(); }
		void Add(Stage stage, Clock::time_point since) {
			if (enabled)
				current[stage] += std::chrono::duration<double, std::milli>(Clock::now() - since).count();
		}
		void Restart();
	};
	FrameStats frameStats;
	bool wasPumping = false;
	// Adds the frame just drawn and reports once a second
	void EndFrameStats();

	CBPC::PhysicsConfig cbpcConfig;
	bool cbpcConfigLoaded = false;
	std::string cbpcPresetFolder;
	std::string cbpcCollisionPreset;
	std::string smpPreset;
	// The preset folder's XMLs: by their lower case path below it, and by their lower case file names
	std::map<std::string, std::string> smpPresetByPath;
	std::map<std::string, std::string> smpPresetByName;
	// A preset XML some mesh links by its name, so it doesn't go on the body
	bool smpPresetLinked = false;
	bool physicsHeld = false;
	// The preset's file for an XML linked by that path, empty if it has none; bodyLink for the body's own XML
	std::string FindSmpPresetFile(const std::string& relPath, bool bodyLink) const;
	// The part a preset XML no mesh links goes on (the SMP object in SMP mode, else the body), null when it's linked or
	// there's no such preset. Sets smpPresetLinked.
	Part* FindSmpPresetBodyPart();
	// The file the changed settings no file of the preset (or of the load order) sets go into
	std::string CbpcRestFile() const;
	bool cbpcPhysicsModified = false;
	// Settings changed in the preview, as section and setting, which a save writes even at their default
	std::set<std::pair<std::string, std::string>> cbpcEditedSettings;
	// The settings as the files had them when read
	std::map<std::string, CBPC::ConfigEntry> cbpcOriginal0;
	std::map<std::string, CBPC::ConfigEntry> cbpcOriginal100;
	std::unique_ptr<CBPC::Simulation> cbpc;
	std::unique_ptr<nifly::NifFile> cbpcSkeleton;
	bool cbpcRunning = false;
	bool cbpcCollisions = true;
	// 0 until it's looked up
	int cbpcGameFps = 0;
	std::string cbpcStatus;
	AnimPoseOverrideMap mergedOverrides;
	// Within SkinAll the merged overrides are made once, not for each part
	bool skinningAll = false;
	bool mergedReady = false;

	std::unique_ptr<CBPC::CollisionFile> collision;
	std::unique_ptr<CBPC::CollisionFile> collisionSaved;
	bool collisionVisible = true;
	int selNode = -1;
	int selShape = -1;
	std::vector<int> mirrorNodes;
	int collisionWeightOverride = -1;
	std::vector<std::string> missingCollisionNodes;

	// What an edit may change, before and after
	struct EditState {
		std::unique_ptr<CBPC::CollisionFile> collision;
		// The files of the added presets and the nodes the mix takes of each
		std::vector<std::pair<CBPC::CollisionFile, std::set<std::string>>> collisionSets;
		std::map<std::string, std::pair<CBPC::ConfigEntry, CBPC::ConfigEntry>> cbpcSections;
		std::set<std::pair<std::string, std::string>> cbpcEdited;
		bool cbpcModified = false;
		// Which imported preset each section's values come from
		std::map<std::string, int> sectionSources;
		// The installed values of the sections a preset took, which go back with the sources
		std::map<std::string, std::pair<CBPC::ConfigEntry, CBPC::ConfigEntry>> installedSections;
		std::map<std::string, std::string> smpTexts;
	};
	struct EditEntry {
		int scope = 0;
		std::string label;
		std::vector<std::string> cbpcSections;
		std::vector<std::string> smpXmls;
		EditState before;
		EditState after;
	};
	std::unique_ptr<EditEntry> pendingEdit;
	std::vector<std::unique_ptr<EditEntry>> undoStack;
	std::vector<std::unique_ptr<EditEntry>> redoStack;
	void CaptureEditState(const EditEntry& entry, EditState& state) const;
	bool SameEditState(const EditEntry& entry, const EditState& a, const EditState& b) const;
	void RestoreEditState(const EditEntry& entry, const EditState& state);
	void NotifyUndoChanged();

	Part& GetPartRef(PartKind kind);
	// The parts there are, outfits last
	std::vector<Part*> AllParts() const;
	std::string MeshName(const Part& part, const std::string& shapeName) const { return part.meshPrefix + shapeName; }
	std::vector<std::string> MeshNames(const Part& part) const;
	// Takes the part's meshes off the view and stops its simulation
	void ReleasePart(Part& part);
	void ClearPart(PartKind kind);
	std::unique_ptr<Part> ReadProject(PartKind kind, const std::string& setName);
	bool LoadProjectPart(PartKind kind, const std::string& setName);
	// Shows or hides the body, hands, feet and hair by the slots the outfits have
	void UpdateCoverage();
	bool LoadNifPart(PartKind kind, const std::string& filePath);
	// Makes the NIF shown out of the base NIF, adds its meshes to the view and skins it
	void BuildPartMeshes(Part& part);
	// Bones of a head or hair NIF without a parent in it follow the head
	void AttachLooseBonesToHead(Part& part);
	void ApplyPresetToPart(Part& part);
	// The zapped vertices of the part's shapes, as the sliders have them
	void ComputeZaps(Part& part);
	// Runs the sliders at the weight into the morphed vertices
	void MorphPart(Part& part);
	void SkinPart(Part& part);
	void SkinAll();
	void ApplyPartVisibility(Part& part);

	// Drops the SMP world before the parts change, and builds it again once they're done
	void InvalidateSmp();
	void EnsureSmp();
	void RebuildSmp();
	void LoadDefaultBbps();
	// The physics XML as the world reads it: changed, from the output folder, or from the game
	// bodyLink: the XML is the body's own, which a preset XML no mesh links takes the place of
	SmpXmlDoc* LoadSmpXml(const std::string& xmlPath, const std::string& nifPath, bool bodyLink = false);
	SmpXmlDoc* FindSmpXml(const std::string& xml);
	const SmpXmlDoc* FindSmpXml(const std::string& xml) const { return const_cast<ActorScene*>(this)->FindSmpXml(xml); }
	void ApplySmpBoneValue(const std::string& xml, const std::string& bone, const std::string& key, float value);
	void ApplySmpJointValue(const std::string& xml, const std::string& bodyA, const std::string& bodyB, const std::string& key, float value);
	// The male body project of the other kind of physics: "... Phys SMP" for "... Phys CBPC" and back
	std::string MaleBodyVariant(const std::string& body, bool smp) const;
	// Puts the body's turn and move on the posed skeleton
	void ApplyBodyTransform();
	// The CBPC and SMP bones on the view
	void UpdateBoneMarkers();

	bool EnsurePosesLoaded();
	// Puts the locomotion animations of the sex at the start of the animation list, keeping a chosen one chosen
	void RefreshStandardAnimations();
	// The file of an animation in meshes\actors\character\animations: the loose one, or a copy of the one in the
	// game's archives in the temporary folder. Empty if there's none.
	std::string ResolveAnimationFile(const std::string& relPath) const;
	// A file of the data folder: the loose one, or a copy of the one in the archives in the temporary folder
	std::string ResolveDataFile(const std::string& relPath) const;
	AnimationData* GetAnimationData();
	void ApplySkeletonPose();
	// The skeleton jumped to another pose, so the simulations start over on it
	void JumpSkeleton();
	void Refresh();

	/* View */
	OverlayMode overlayMode = OverlayMode::Collisions;
	PhysicsFocus physicsFocus = PhysicsFocus::All;
	// The XMLs GT Softbody's parts link, in lower case
	std::set<std::string> softbodyXmls;
	bool meshGroupShown[MeshGroupCount] = {true, true, true, true};
	bool showSkeleton = false;
	// Whether a part's group is shown
	bool IsPartShown(const Part& part) const;
	// The skeleton over the meshes
	void UpdateSkeletonOverlay();
	// Puts the view's overlays as the mode has them
	void ApplyOverlayMode();

	/* The genitals' pose */
	float genitalErection = 100.0f;
	float genitalAngle = 0.0f;
	// Puts the genitals' pose on the posed skeleton, before the body's turn
	void ApplyGenitalPose();
	void NotifyPoseChanged();

	/* Added presets */
	struct CollisionSet {
		std::string label;
		std::unique_ptr<CBPC::CollisionFile> file;
		// As it was read, for putting shapes back
		std::unique_ptr<CBPC::CollisionFile> original;
		// The nodes whose shapes the mix takes
		std::set<std::string> nodesOn;
	};
	// The project's collision file first, then the added ones. With any, "collision" is the mix of them.
	std::vector<CollisionSet> collisionSets;
	// Where each shape of the mix comes from, by the mix's node and shape index
	struct ShapeOrigin {
		size_t set = 0;
		std::string node;
		size_t shape = 0;
	};
	std::vector<std::vector<ShapeOrigin>> mixOrigins;
	// Makes "collision" the mix of the sets' shapes that are on
	void RebuildCollisionMix();
	// The shape as its file had it when it was read
	bool GetOriginalShape(int nodeIndex, int shapeIndex, CBPC::CollisionShape& out) const;
	// The changed settings by the file that sets them, and those no file sets
	using SettingValues = std::map<std::pair<std::string, std::string>, std::pair<float, float>>;
	void CollectCbpcPhysicsWrites(std::map<std::string, SettingValues>& byFile, SettingValues& rest) const;
	// Copies a shape of the mix back to the set it came from, so a new mix keeps the change
	void StoreMixShape(int nodeIndex, int shapeIndex);

	struct PhysicsPreset {
		std::string label;
		std::string path;
		std::map<std::string, CBPC::ConfigEntry> config100;
		std::map<std::string, CBPC::ConfigEntry> config0;
	};
	std::vector<PhysicsPreset> physicsPresets;
	// An imported preset: its collision set and its physics preset, -1 for none
	struct MixSource {
		std::string label;
		int collisionSet = -1;
		int physicsPreset = -1;
	};
	std::vector<MixSource> mixSources;
	// Forgets the added presets' collisions (their sets were dropped) or physics (the configs are read again), and the
	// sources left with neither
	void DropMixSources(bool collisions, bool physics);
	// Takes the node's shapes from the set only, and its section from the physics preset (-1 the installed values)
	void ApplyNodeSource(const std::string& node, size_t source);
	void ApplyPhysicsSectionSource(const std::string& section, int source);
	// Renames an imported collision file's nodes the way the skeleton or the project has them
	void CanonicalizeNodes(CBPC::CollisionFile& file) const;
	// Section -> the added file its values come from
	std::map<std::string, int> physicsSectionSources;
	// The installed values of the sections taken from added files, to put back
	std::map<std::string, std::pair<CBPC::ConfigEntry, CBPC::ConfigEntry>> installedSections;

	// Shapes hidden from the view, by node name and shape index
	std::set<std::pair<std::string, int>> hiddenShapes;
	std::vector<std::pair<int, int>> multiSelection;

	/* FSMP */
	std::unique_ptr<FsmpJson> fsmpConfig;
	bool fsmpLoaded = false;
	bool fsmpModified = false;
	std::string fsmpSourcePath;
	std::string fsmpUnreadPath;
	std::string fsmpFileName;
	Physics::EngineSettings fsmpEngine;
	// The FSMP settings the simulation uses, from the JSON
	void UpdateFsmpEngine();

	// The bones CBPC moved this frame, which SMP reads like the game's nodes carry them
	Physics::PoseOverrideMap smpKinematicInputs;

	void StopCbpcSimulation();
	// The collision file CBPC gives the actor from the files of the folders, a later folder's over an earlier one's
	std::string FindActorCollisionFileIn(const std::vector<std::string>& folders) const;
	bool FindCollisionNode(const std::string& nodeName, nifly::MatTransform& outXform);
	nifly::Matrix3 GetCollisionMirrorTransform(int fromNode, int toNode);
	// Pairs the left and right nodes of the collision file
	void RebuildMirrorNodes();
	void NotifyCollisionChanged();
	void NotifyPhysicsChanged();
	void UpdatePump();
};

} // namespace BodyPhysics
