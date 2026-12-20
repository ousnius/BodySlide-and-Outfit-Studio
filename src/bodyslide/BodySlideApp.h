/*
BodySlide and Outfit Studio

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#pragma once

#include "components/AddOnSliders.h"
#include "components/Anim.h"
#include "components/CBPCPhysics.h"
#include "components/BuildSelection.h"
#include "components/PoseData.h"
#include "components/SliderCategories.h"
#include "components/SliderData.h"
#include "components/SliderGroup.h"
#include "components/SliderManager.h"
#include "files/CBPCollisionFile.h"
#include "physics/Controller.h"
#include "physics/PumpClock.h"
#include "utils/ConfigurationManager.h"
#include "utils/Log.h"
#include "utils/TargetGame.h"

#include <wx/app.h>
#include <wx/cmdline.h>
#include <wx/intl.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class BodySlideFrame;
class PreviewPanel;
class PreviewWindow;
class wxDialog;
class wxTreeListCtrl;

extern ConfigurationManager BodySlideConfig;

// Marks favorites in the outfit, preset and animation lists and on their buttons
constexpr const char* FavoriteStar = "\xE2\x98\x85";
constexpr const char* FavoriteStarIcon = "/res/images/FavoriteStar.png";
constexpr const char* FavoriteStarEmptyIcon = "/res/images/FavoriteStarEmpty.png";

struct ShapePreviewData {
	std::string name;
	std::vector<nifly::Vector3> verts;
	std::vector<nifly::Vector2> uvs;
	std::vector<uint16_t> zapIdx;
	int projectIdx = 0;
};

class BodySlideApp : public wxApp {
	/* UI Managers */
	BodySlideFrame* sliderView = nullptr;
	PreviewPanel* preview = nullptr;
	PreviewWindow* previewWindow = nullptr;
	bool dockPoppedOutOnClose = true;

	/* Command-Line Arguments */
	std::vector<std::string> cmdGroupBuild;
	std::vector<std::string> cmdBuildOutfits; // Outfits to build, given by name.
	std::string cmdBuildFilter;				  // Outfits to build, given as an outfit filter expression.
	bool cmdBuildFilterRegex = false;		  // The filter is a regular expression instead of a substring.
	std::string cmdTargetDir;
	std::string cmdPreset;
	std::string cmdPresetFile;
	bool cmdPresetResolved = false;
	bool cmdPresetPending = false;
	bool cmdTri = false;
	bool cmdQuiet = false; // Command-line builds log instead of asking or showing dialogs, and don't save build choices.
	bool cmdConformAddOns = false; // Command-line builds conform the add-on sliders of the body to outfits.
	std::vector<std::string> cmdPreviewNifs;
	bool cmdPreviewMode = false;

public:
	/* Clipping Fix */
	float clippingFixStrength = 0.0f; // 0-100 scale, 0 disables clipping fix
private:

	/* Reference shape loaded from external project for clipping fix */
	std::unique_ptr<nifly::NifFile> referenceNif;
	SliderSet referenceSliderSet;
	DiffDataSets referenceDiffData;
	std::string referenceShapeName;

	/* Add-ons */
public:
	// What loading a project did with add-ons
	struct ProjectAddOns {
		std::vector<StackedAddOn> stacked;	   // Add-ons whose sliders were added to the project
		std::vector<StackedAddOn> baseStacked; // Variants: add-ons of the base projects whose sliders were added
		std::vector<std::string> conformed;	   // Add-ons of the body whose sliders were conformed to it
		std::string conformBody;			   // The body they belong to
		std::vector<std::string> missing;	   // Add-ons that sliders were made for, but that aren't installed
		std::vector<std::string> warnings;
	};

private:
	// The skeleton the preview poses and simulates, and conforming binds the shapes to. Declared before everything
	// bound to it.
	AnimSkeleton skeleton;
	ProjectCatalog projectCatalog;
	bool conformAddOnSliders = false; // Conform the add-on sliders of the body to outfits that don't have them
	ProjectAddOns activeAddOns;
	// Bodies loaded for their add-on sliders, by file, set and shape, and whether they are conformed. Null if it has none.
	std::map<std::string, std::shared_ptr<ConformBody>> conformBodies;
	std::mutex conformBodiesMutex;
	// Projects with conformed add-on sliders, so that they aren't conformed again each time they are shown
	std::map<std::string, std::pair<SliderSet, ProjectAddOns>> conformedSets;
	// Slider values that the next activated outfit keeps, by name: small and big value
	std::map<std::string, std::pair<float, float>> pendingSliderValues;

	std::shared_ptr<ConformBody> GetConformBody(const ConformBodyRef& ref, bool conform, std::vector<std::string>& warnings);
	// Logs the warnings and the vertex counts of stacked add-ons that don't fit the NIF anymore
	void LogProjectAddOns(const SliderSet& set, const ProjectAddOns& addOns, nifly::NifFile* nif = nullptr);
	// Logs what loading the base project of a variant or add-on turned up. With the NIF file, also
	// whether the base project's shapes still fit the data of an add-on.
	static void LogBaseProjectStatus(const SliderSet& set, nifly::NifFile* nif = nullptr);

	/* Localization */
	wxLocale* locale = nullptr;
	int language = 0;

	/* Data Managers */
	SliderManager sliderManager;
	Log logger;

	/* Data Items */
	std::map<std::string, std::string, case_insensitive_compare> outfitNameSource; // All currently defined outfits.
	std::vector<std::string> outfitNameOrder;									   // All currently defined outfits, in their order of appearance.
	std::vector<std::string> outfitHasZaps;										   // All currently defined outfits that have visible zaps.
	std::map<std::string, std::pair<std::string, bool>, case_insensitive_compare> outfitBaseProjects; // Variants and add-ons: base project name, and whether it's an add-on
	std::map<std::string, std::vector<std::string>> groupMembers;				   // All currently defined groups.
	std::map<std::string, std::string> groupAlias;								   // Group name aliases.
	std::vector<std::string> ungroupedOutfits;									   // Outfits without a group.
	std::vector<std::string> filteredOutfits;									   // Filtered outfit names.
	std::vector<std::string> favoriteOutfits;
	std::vector<std::string> favoritePresets;
	std::unordered_set<std::string> favoriteOutfitSet;
	std::unordered_set<std::string> favoritePresetSet;
	std::vector<std::string> presetGroups;
	std::vector<std::string> allGroups;
	SliderSetGroupCollection gCollection;

	/* Cache */
	std::map<std::string, nifly::NifFile, case_insensitive_compare> refNormalsCache; // Cache for reference normals files

	struct ProjectData {
		SliderSet sliderSet;
		DiffDataSets dataSets;
		nifly::NifFile* baseNif = nullptr;
		nifly::NifFile modNif;
		std::string setName;
		std::string inputFileName;

		~ProjectData() { delete baseNif; }
		ProjectData() = default;
		ProjectData(const ProjectData&) = delete;
		ProjectData& operator=(const ProjectData&) = delete;
	};
	std::vector<std::unique_ptr<ProjectData>> projects;
	bool multiProjectMode = false;

	/* Preview skinning, shared by poses, animations and physics */
	// Skinning of each previewed project's NIF (by project index) and of the
	// external reference NIF. Held by pointer because the physics bones keep
	// pointers into them for as long as they exist. Built on demand and dropped
	// whenever the meshes they describe are replaced.
	std::vector<std::unique_ptr<AnimInfo>> previewAnims;
	std::unique_ptr<AnimInfo> previewReferenceAnim;
	bool previewAnimsBuilt = false;
	// NIFs previewed as they are, without a project (--preview with NIF files,
	// or the extra NIFs next to projects). Kept so they can be skinned, with
	// skinning of their own: they are replaced independently of the projects,
	// whose skinning the simulation may be holding on to.
	std::vector<std::unique_ptr<nifly::NifFile>> previewLooseNifs;
	std::vector<std::unique_ptr<AnimInfo>> previewLooseAnims;
	bool previewLooseAnimsBuilt = false;
	// The reference skeleton the skeleton was loaded from
	std::string previewSkeletonPath;
	// Morphed (but not yet skinned) preview vertices per shape, so a physics or
	// animation tick can re-skin without running every slider again.
	std::unordered_map<std::string, std::vector<nifly::Vector3>> previewMorphedVerts;
	std::vector<nifly::Vector3> previewReferenceMorphedVerts;
	// Paces physics and animation ticks alike
	Physics::PumpClock previewClock;

	/* Physics preview (HDT-SMP), one simulation per previewed project */
	struct PreviewPhysicsProject {
		std::unique_ptr<Physics::Controller> controller;
		size_t projectIdx = 0;
	};
	std::vector<PreviewPhysicsProject> previewPhysics;
	// At least one previewed project references a physics XML, so the preview
	// shows its physics controls.
	bool previewPhysicsAvailable = false;
	bool previewPhysicsRunning = false;

	/* Pose preview */
	// Poses from the PoseData folder and the game's SAM/SAF folder, plus the
	// HKX animations loaded this session. Loaded once, on first use.
	PoseDataCollection previewPoses;
	bool previewPosesLoaded = false;
	// PreviewPoseNone, PreviewPoseRest or PreviewPoseFirst + index into
	// previewPoses.poseData
	int previewPoseIndex = 0;
	// Index into previewPoses.animationData, -1 for none. An animation takes
	// precedence over the pose.
	int previewAnimIndex = -1;
	bool previewAnimPlaying = false;
	bool previewAnimInterpolate = true;
	double previewAnimFrame = 0.0;
	double previewAnimSpeed = 1.0;
	PoseData previewAnimBlendPose;

	/* CBPC collision preview */
	// The collision config file shown on the preview, if one was loaded
	std::unique_ptr<CBPC::CollisionFile> previewCollision;
	bool previewCollisionVisible = false;
	// The skeleton couldn't be loaded for the collision shapes, so it isn't tried again for them
	// until another file is loaded
	bool previewCollisionSkeletonFailed = false;
	// Nodes of the file that neither the skeleton nor the previewed NIFs have, logged once per file
	std::vector<std::string> previewCollisionMissingNodes;
	// The file as it was loaded or last saved, for reverting a shape
	std::unique_ptr<CBPC::CollisionFile> previewCollisionSaved;
	// The selected shape, by node and shape index into the file. -1 for none.
	int previewCollisionSelNode = -1;
	int previewCollisionSelShape = -1;
	// The node on the other side of each node (by index), -1 for none
	std::vector<int> previewCollisionMirrorNodes;
	// Shows the shapes at this weight instead of the preview's, -1 to follow the preview
	int previewCollisionWeightOverride = -1;

	/* CBPC physics preview */
	// The bounce simulation of the CBPC configs in the game's SKSE plugin folder
	std::unique_ptr<CBPC::Simulation> previewCbpc;
	CBPC::PhysicsConfig previewCbpcConfig;
	// The game's skeleton, which the simulation moves the nodes in
	std::unique_ptr<nifly::NifFile> previewCbpcSkeleton;
	bool previewCbpcRunning = false;
	// The simulated bones of CBPC and of the HDT-SMP preview together, for skinning a shape both move
	AnimPoseOverrideMap previewMergedOverrides;
	// Stops the simulation without touching the displayed meshes
	void StopPreviewCbpcPhysics();
	// Where a node is in the preview, in NIF global coordinates. Physics, then the posed skeleton,
	// then the node of a previewed NIF.
	bool FindPreviewCollisionNode(const std::string& nodeName, nifly::MatTransform& outXform);

	// Loads the poses and lists the favorite animations if it isn't done yet
	void EnsurePreviewPosesLoaded();
	// The game's section in the animation favorites
	std::string GetAnimationFavoritesGame() const;
	// Builds the skinning of all previewed NIFs if it isn't already.
	bool EnsurePreviewSkinning();
	// Tears down the simulation and drops the skinning, without touching the
	// displayed meshes. For when the meshes are about to be replaced.
	void ReleasePreviewSkinning();
	// A pose or animation is selected, so every skinned shape follows the
	// skeleton rather than only the simulated ones
	bool IsPreviewPosed() const;
	// Whether the previewed meshes have to be skinned at all
	bool IsPreviewSkinned() const;
	AnimationData* GetPreviewAnimationData();
	// Puts the skeleton into the selected pose or animation frame
	void ApplyPreviewSkeletonPose();
	// Moves the skeleton to a different pose or frame in one go and shows it
	void JumpPreviewSkeleton();
	// Skins the shape's morphed vertices with the current skeleton pose, or the
	// simulated bone transforms if a simulation drives the shape. outPoseRotations
	// gets the rotations for PreviewPanel::UpdateMeshes, and stays empty if the
	// shape wasn't skinned or its mesh doesn't need them.
	void ApplyPreviewSkinning(size_t projectIdx,
							  const std::string& shapeName,
							  std::vector<nifly::Vector3>& verts,
							  std::vector<nifly::Matrix3>* outPoseRotations = nullptr);
	void ApplyPreviewReferenceSkinning(std::vector<nifly::Vector3>& verts, std::vector<nifly::Matrix3>* outPoseRotations = nullptr);
	// The pose rotation output for a shape, which is null when its mesh has no use for them
	std::vector<nifly::Matrix3>* PoseRotationsFor(const std::string& shapeName, std::vector<nifly::Matrix3>* outPoseRotations);
	// Shows the loose NIFs posed, or as stored without a pose. Doesn't render.
	void UpdatePreviewLooseMeshes();
	// Skins all cached morphed shapes again, or only those a simulation drives
	void ReskinPreview(bool allShapes);
	// Puts the plain morphed shapes back once nothing needs skinning anymore
	void RestoreUnskinnedPreview();
	// Shows the previewed meshes skinned by whatever currently drives them
	void RefreshPreviewSkinning();
	// Ties the preview's tick timer to whether anything is moving
	void UpdatePreviewPump();

	int CreateSetSliders(const std::string& outfit);
	std::string GetFavoriteConfigKey(const std::string& listName) const;
	std::string SerializeFavoriteNames(const std::vector<std::string>& names) const;
	std::vector<std::string> DeserializeFavoriteNames(const std::string& value) const;
	void SetFavoriteList(std::vector<std::string>& list, std::unordered_set<std::string>& set, const std::vector<std::string>& names);
	bool RemoveFavoriteName(std::vector<std::string>& list, std::unordered_set<std::string>& set, const std::string& name);
	void SortFavoritesFirst(std::vector<std::string>& names, const std::unordered_set<std::string>& favorites) const;

public:
	virtual ~BodySlideApp();
	// Loads the reference skeleton of the current game into the application
	// skeleton if it isn't already.
	bool EnsurePreviewSkeleton();
	AnimSkeleton& GetSkeleton() { return skeleton; }
	virtual bool OnInit();
	virtual void OnInitCmdLine(wxCmdLineParser& parser);
	virtual bool OnCmdLineParsed(wxCmdLineParser& parser);

	virtual bool OnExceptionInMainLoop();
	virtual void OnUnhandledException();
	virtual void OnFatalException();

	SliderCategoryCollection cCollection;
	TargetGame targetGame = TargetGame::FO3;
	std::map<std::string, std::vector<std::string>, case_insensitive_compare> outFileCount; // Counts how many sets write to the same output file

	bool SetDefaultConfig();
	bool ShowSetup();

	// Pushes the Complex Material render setting to the preview, if one is open.
	void ApplyComplexMaterialSetting();

	// Pushes the True PBR render setting to the preview, if one is open, rebuilding its meshes when
	// the setting actually changed - unlike Complex Material this one selects the shader files.
	void ApplyPBRSetting();
	// Textures the preview didn't find are looked for again after the data folders or archives changed
	void RetryMissingTextures();

	std::string GetOutputDataPath() const;
	SliderSet& GetActiveSet() { return projects[0]->sliderSet; }
	DiffDataSets& GetActiveDataSets() { return projects[0]->dataSets; }
	bool HasActiveProject() const { return !projects.empty(); }

	int AddProjectSliders(const std::string& projectFile, const std::string& setName);

	// Loads a set of a project file with the sliders of its add-ons, and with 'conform' the conformed add-on sliders of
	// its body. Returns non-zero if the file or set couldn't be loaded. Safe to call on several threads at once.
	int LoadProjectSet(const std::string& fileName, const std::string& setName, SliderSet& outSet, bool conform, ProjectAddOns& outAddOns, nifly::NifFile* nif = nullptr);
	// Adds the sliders of add-ons to a loaded set. 'nif' is the set's NIF file if it's loaded already.
	void AddProjectAddOns(SliderSet& set, bool conform, ProjectAddOns& outAddOns, nifly::NifFile* nif = nullptr, const std::string& setFile = "");
	const ProjectAddOns& GetActiveAddOns() const { return activeAddOns; }
	const ProjectCatalog& GetProjectCatalog() const { return projectCatalog; }
	bool GetConformAddOnSliders() const { return conformAddOnSliders; }
	// Turns conforming of add-on sliders on or off, and loads the outfit again
	void SetConformAddOnSliders(bool conform);
	// Loads a NIF file with the external geometry of Starfield NIFs
	static bool LoadNifFile(const std::string& fileName, nifly::NifFile& nif);

	void InitLanguage();

	void LoadData();
	void CharHook(wxKeyEvent& event);

	bool OutfitExists(const std::string& name) const { return outfitNameSource.find(name) != outfitNameSource.end(); }
	// Name of the outfit's base project, empty for a project without one. 'addOn' tells whether it's an add-on or a variant.
	std::string GetOutfitBaseProject(const std::string& name, bool* addOn = nullptr) const {
		auto base = outfitBaseProjects.find(name);
		if (addOn)
			*addOn = base != outfitBaseProjects.end() && base->second.second;
		return base != outfitBaseProjects.end() ? base->second.first : "";
	}
	bool PresetExists(const std::string& name);

	void LoadFavorites();
	void SaveFavorites();
	bool IsFavoriteOutfit(const std::string& name) const;
	bool IsFavoritePreset(const std::string& name) const;
	void SortOutfitNamesForDisplay(std::vector<std::string>& names) const;
	void SortPresetNamesForDisplay(std::vector<std::string>& names) const;
	void ToggleFavoriteOutfit(const std::string& name);
	void ToggleFavoritePreset(const std::string& name);
	void RemoveFavoriteOutfit(const std::string& name);
	void RemoveFavoritePreset(const std::string& name);

	void LoadAllCategories();

	void SetPresetGroups(const std::string& setName);
	void LoadAllGroups();
	void GetAllGroupNames(std::vector<std::string>& outGroups);
	int SaveGroupList(const std::string& filename, const std::string& groupname);

	void PopulateFilterData();
	void ApplyOutfitFilter();
	// Matches outfit names the same way the outfit filter text box does, either as a
	// case insensitive substring or, with useRegex, as a case insensitive regular expression.
	// An invalid regular expression matches nothing and is reported through regexError.
	std::vector<std::string> FilterOutfitNames(const std::vector<std::string>& names, const std::string& filter, bool useRegex, std::string* regexError = nullptr) const;
	std::vector<std::string> ApplyPresetFilter(const std::vector<std::string>& presetNames);
	int GetOutfits(std::vector<std::string>& outList);
	int GetFilteredOutfits(std::vector<std::string>& outList);

	void LoadPresets(const std::string& sliderSet);
	void LoadCmdPresetFile();
	void GetPresetNames(std::vector<std::string>& outNames);
	std::string GetPresetFileName(const std::string& presetName);
	void GetPresetGroups(const std::string& presetName, std::vector<std::string>& outGroups);
	void InitializeSliders(const std::string& presetName = "");
	void RefreshPresetsForCurrentOutfit();
	void PopulatePresetList(const std::string& select);
	void PopulateOutfitList(const std::string& select);
	void DisplayActiveSet();

	void GetBuildSelection(BuildSelectionFile& file, BuildSelection& buildSel);

	// Outfit that wins a conflicting output by default: the saved choice, otherwise the outfit last built to the data folder.
	// Empty if neither names an outfit that still writes the output.
	std::string GetDefaultOutputChoice(BuildSelection& buildSelection, const std::string& outputPath, const std::string& dataFolder);

	// Records the outfits built to (or removed from) the data folder in the build selection file.
	// The built records need their path, set and changes from the preset, the rest is filled in.
	void RecordBuilds(std::vector<BuildRecord>& builtRecords, const std::vector<std::string>& removedOutputs, const std::string& dataFolder);

	// Record of a single build of the active set, with the UI values that differ from the preset
	BuildRecord ActiveSetBuildRecord();

	void UpdateConflictManager();
	void UpdateBuildRecordLabel();
	void SetDefaultBuildSelection();

	bool UpdateZapChoices();
	void SetZapChoice(const std::string& zap, bool choice);

	int LoadSliderSets();
	void RefreshOutfitList();

	void RefreshSliders();
	// Shows the sliders that ticked toggles hold at the values they set, and gives them back to the user once unticked
	void UpdateToggledSliders();
	// Zaps that zap the mesh, with the toggles applied
	std::vector<bool> ZappedSliders();
	// Whether a toggle sets zaps that change the mesh
	bool ToggleSetsZaps(const wxString& sliderName);

	void ActivateOutfit(const std::string& name);
	void ActivatePreset(const std::string& presetName, const bool updatePreview = true);

	std::vector<std::string> GetConflictingOutfits() {
		if (projects.empty())
			return {};
		return outFileCount.find(GetActiveSet().GetOutputFilePath())->second;
	}

	// Projects that are variants or add-ons of the outfit.
	std::vector<std::string> GetDerivedProjects(const std::string& outfitName);
	void DeleteOutfit(const std::string& outfitName);
	void DeletePreset(const std::string& presetName);

	void EditProject(const std::string& projectName);
	void LaunchOutfitStudio(const wxString& args = "");

	void ApplySliders(const std::string& targetShape,
					  std::vector<Slider>& sliderSet,
					  DiffDataSets& dataSets,
					  std::vector<nifly::Vector3>& verts,
					  std::vector<uint16_t>& zapidx,
					  std::vector<nifly::Vector2>* uvs = nullptr);
	bool WriteMorphTRI(const std::string& triPath, SliderSet& sliderSet, nifly::NifFile& nif, std::unordered_map<std::string, std::vector<uint16_t>>& zapIndices);
	bool WriteSFMorphFile(const std::string& morphFolder, SliderSet& sliderSet, nifly::NifFile& nif, std::unordered_map<std::string, std::vector<uint16_t>>& zapIndices);

	void CopySliderValues(bool toHigh);
	void CopyPreviewWeightToSliders();
	void ShowPreview();
	void InitPreviewPanel();
	void BuildPreviewMesh(ProjectData* pp, bool freshLoad);
	void InitPreview();
	bool IsPreviewRenderable() const;
	void CleanupPreview();
	void LoadPreviewNifs(const std::vector<std::string>& nifFilePaths);
	void ClosePreview();
	void PreviewClosed();
	void PopOutPreview();
	void DockPreview(bool attachToMain = true, bool preservePoppedOutState = false);
	bool IsPreviewPoppedOut() const { return previewWindow != nullptr; }
	void SetDockPoppedOutOnClose(bool dock) { dockPoppedOutOnClose = dock; }
	bool ShouldDockPoppedOutOnClose() const { return dockPoppedOutOnClose; }

	/* Async preview loading */
	std::atomic<uint64_t> previewLoadGeneration{0};
	std::thread previewLoadThread;
	bool previewLoading = false;

	void ApplyClippingFix(nifly::NifFile& nif,
						const std::vector<nifly::Vector3>& bodyVerts,
						const std::vector<nifly::Triangle>& bodyTris,
						std::unordered_map<std::string, std::vector<nifly::Vector3>*>& shapeVerts);
	bool LoadExternalReference(const SliderSet& sliderSet);
	void UpdateReferenceCheckboxState();
	void UpdatePreview();
	void RebuildPreviewMeshes();

	/* Physics preview */
	// Rescans the previewed meshes for physics XML links and shows or hides the
	// preview's physics controls accordingly. Always tears the simulation down
	// first, because whatever led here replaced the meshes it was built on; only
	// a rebuild of a preview that was simulating ("restart") starts it again,
	// so a newly opened preview always begins with physics off.
	void UpdatePreviewPhysicsAvailability(bool restart = false);
	bool IsPreviewPhysicsAvailable() const { return previewPhysicsAvailable; }
	// Builds or tears down the simulation for all previewed projects.
	void EnablePreviewPhysics(bool enable);
	bool IsPreviewPhysicsRunning() const { return previewPhysicsRunning; }
	// One animation and simulation tick plus the resulting re-skin and redraw.
	// Internally paced, so it is safe to call from any event source at any rate.
	void PumpPreview();
	// Physics or an animation is moving the preview, so it needs ticks
	bool IsPreviewPumping() const { return previewPhysicsRunning || previewCbpcRunning || previewAnimPlaying; }

	/* CBPC physics preview */
	// Starts or stops the CBPC bounce simulation, read from the SKSE plugin folder of the game data.
	// On failure, errorOut says why.
	bool EnablePreviewCbpcPhysics(bool enable, std::string* errorOut = nullptr);
	bool IsPreviewCbpcRunning() const { return previewCbpcRunning; }
	// The collision shapes changed, so the simulation collides with the new ones
	void RefreshPreviewCbpcCollisions();

	/* Pose preview */
	static constexpr int PreviewPoseNone = 0;
	static constexpr int PreviewPoseRest = 1;
	static constexpr int PreviewPoseFirst = 2;
	// Names of the loadable poses, in the order PreviewPoseFirst counts from
	std::vector<std::string> GetPreviewPoseNames();
	int GetPreviewPose() const { return previewPoseIndex; }
	void SetPreviewPose(int poseIndex);
	// Forgets the loaded poses, animations and skeleton, for a change of the
	// target game or reference skeleton
	void ResetPreviewPoses();
	// Takes over the NIFs the preview loaded without a project, replacing the
	// previous ones, and shows them in the current pose
	void SetPreviewLooseNifs(std::vector<std::unique_ptr<nifly::NifFile>> nifs);

	// HKX animations exist for Skyrim and Fallout 4 only
	bool CanLoadPreviewAnimations() const;
	// Loads an HKX animation and selects it. Returns false with a message in
	// errorOut on failure.
	bool LoadPreviewAnimation(const std::string& filePath, std::string& errorOut);
	// Loaded animations and favorites, in the order of their indices
	std::vector<std::string> GetPreviewAnimationNames();
	int GetPreviewAnimation() const { return previewAnimIndex; }
	// Selects an animation (-1 for none), reading it first if it's a favorite
	// that wasn't read yet. On failure the selection stays as it was.
	bool SetPreviewAnimation(int animIndex, std::string* errorOut = nullptr);
	// Favorites are shared with Outfit Studio
	bool IsPreviewAnimationFavorite(int animIndex) const;
	void SetPreviewAnimationFavorite(int animIndex, bool favorite);
	bool IsPreviewAnimationPlaying() const { return previewAnimPlaying; }
	void SetPreviewAnimationPlaying(bool playing);
	size_t GetPreviewAnimationFrameCount();
	int GetPreviewAnimationFrame() const { return static_cast<int>(previewAnimFrame); }
	void SeekPreviewAnimation(int frame);
	void SetPreviewAnimationSpeed(double speed) { previewAnimSpeed = speed; }
	bool IsPreviewAnimationInterpolated() const { return previewAnimInterpolate; }
	void SetPreviewAnimationInterpolate(bool interpolate);
	// Feeds a horizontal camera rotation into the simulation so cloth and hair
	// react as if the character turned under a fixed camera.
	void InjectPreviewCameraYaw(float deltaDegrees);
	// Wind direction as an index into Physics::WindDirectionNames(), strength in
	// percent.
	void SetPreviewWind(int directionIndex, int strengthPercent);

	/* CBPC collision preview */
	// Reads a CBPC collision config file for the preview to show. On failure the file shown so far stays.
	bool LoadPreviewCollisionFile(const std::string& fileName, std::string& errorOut);
	bool HasPreviewCollisionFile() const { return previewCollision != nullptr; }
	const CBPC::CollisionFile* GetPreviewCollisionFile() const { return previewCollision.get(); }
	void SetPreviewCollisionVisible(bool visible);
	bool IsPreviewCollisionVisible() const { return previewCollisionVisible; }
	// Places the collision shapes on the nodes as they are now posed, at the preview weight.
	// Doesn't render.
	void UpdatePreviewCollision();

	/* CBPC collision editing */
	CBPC::CollisionFile* GetPreviewCollisionFileForEdit() { return previewCollision.get(); }
	// Selects a shape by node and shape index, or nothing with -1, and shows it highlighted
	void SelectPreviewCollisionShape(int nodeIndex, int shapeIndex);
	void GetPreviewCollisionSelection(int& nodeIndex, int& shapeIndex) const {
		nodeIndex = previewCollisionSelNode;
		shapeIndex = previewCollisionSelShape;
	}
	// The node on the other side (L and R) of a node, -1 if it has none
	int GetPreviewCollisionMirrorNode(int nodeIndex) const;
	// Turns an offset change of a node's shape into the matching change for the node on the other
	// side, both in their own node's coordinates. Worked out from the skeleton at rest, and without
	// it, X is flipped.
	nifly::Matrix3 GetPreviewCollisionMirrorTransform(int fromNode, int toNode);
	// Moves and grows a shape by the given amounts, in the node's coordinates. ends and weights are
	// bit masks: 1 the first end or weight 0, 2 the second end or weight 100. With mirror, the
	// shape of the same index on the other side moves the mirrored way.
	void EditPreviewCollisionShape(int nodeIndex, int shapeIndex, int ends, int weights, const nifly::Vector3& offsetChange, float radiusChange, bool mirror);
	// Puts back the shape, and its mirror with mirror, as the file had it when loaded or saved
	void RevertPreviewCollisionShape(int nodeIndex, int shapeIndex, bool mirror);
	bool IsPreviewCollisionModified() const { return previewCollision && previewCollision->IsModified(); }
	// Writes the collision file to the file name, which becomes the file's name
	bool SavePreviewCollisionFile(const std::string& fileName, std::string& errorOut);
	// Shows the shapes at weight 0 or 100 while one of them is edited, -1 for the preview weight
	void SetPreviewCollisionWeightOverride(int weight);
	// The weight the shapes are shown at
	int GetPreviewCollisionWeight() const;

	std::vector<ShapePreviewData> ComputeMorphedShapeData(int weight);
	void PostProcessPreview(std::vector<ShapePreviewData>& shapeData, int weight);
	void UpdateExternalReferenceMesh(int weight, std::vector<nifly::Vector3>* outVerts = nullptr);
	void UpdateMeshesFromSet(SliderSet& set);
	void ApplyReferenceNormals(nifly::NifFile& nif);

	int BuildBodies(bool localPath = false, bool clean = false, bool tri = false, bool forceNormals = false);
	int BuildListBodies(std::vector<std::string>& outfitList,
						std::map<std::string, std::string>& failedOutfits,
						bool remove = false,
						bool tri = false,
						bool forceNormals = false,
						const std::string& custPath = "");
	int ShowBuildOverrideWithPreview(wxDialog* dlg, wxTreeListCtrl* treeListCtrl);
	// Lets the user choose which of the outfits that write the same file are built, and removes the others from
	// outfitList. False if the user cancelled.
	bool ChooseBuildOutputs(const std::vector<std::string>& outFileList,
							std::vector<wxArrayString>& choicesList,
							BuildSelection& buildSelection,
							const std::string& datapath,
							std::vector<std::string>& outfitList);
	// Moves the shapes of the built NIF files out of their reference body shape, if the clipping fix is on.
	// nifSmall is the low weight NIF, null without one.
	void FixBuildClipping(nifly::NifFile& nifBig, nifly::NifFile* nifSmall, const SliderSet& set);
	// Recalculates the normals and tangents of the shapes of the built NIF files and removes their zapped vertices
	void FinishBuiltShapes(nifly::NifFile& nifBig,
						   nifly::NifFile* nifSmall,
						   const SliderSet& set,
						   const std::unordered_map<std::string, std::vector<uint16_t>>& zapIndices,
						   bool forceNormals);
	// Writes the morph file of a built outfit (TRI, or morph.dat for Starfield) and links the NIF files to it,
	// or removes the body TRI file of an earlier build without morphs. False if the TRI file couldn't be written.
	bool WriteBuildMorphs(SliderSet& set,
						  nifly::NifFile& nifBig,
						  nifly::NifFile* nifSmall,
						  const std::string& outFileName,
						  const std::string& dataPath,
						  bool tri,
						  std::unordered_map<std::string, std::vector<uint16_t>>& zapIndices);

	// True if any of the command-line options that select outfits for a build was given.
	bool HasCmdLineBuild() const { return !cmdGroupBuild.empty() || !cmdBuildOutfits.empty() || !cmdBuildFilter.empty(); }
	// Resolves the outfits selected by the command line, in the order they were loaded in.
	// Outfit names that don't exist and filters that match nothing are reported through failedOutfits.
	std::vector<std::string> GetCmdLineBuildOutfits(std::map<std::string, std::string>& failedOutfits);
	// Builds the outfits selected by the command line and closes the application.
	void CommandLineBuild();

	// Removes all BODYTRI extra data from the file and attaches a single fresh one
	// to the root node (toRoot) or else to the first shape with vertices.
	void SetTriData(nifly::NifFile& nif, const std::string& triPath, bool toRoot = false);

	// Lists every vertex in a LOCKEDNORM extra data block on each shape with locked normals,
	// so RaceMenu doesn't recalculate those normals after applying in-game morphs.
	void SetLockedNormalsData(nifly::NifFile& nif, SliderSet& sliderSet);

	float GetSliderValue(const wxString& sliderName, bool isLo);
	bool IsUVSlider(const wxString& sliderName);
	bool IsToggleSlider(const wxString& sliderName);
	std::vector<std::string> GetSliderZapToggles(const wxString& sliderName);
	void SetSliderValue(const wxString& sliderName, bool isLo, float val);
	void SetSliderChanged(const wxString& sliderName, bool isLo);

	int UpdateSliderPositions(const std::string& presetName);
	int SaveSliderPositions(const std::string& outputFile, const std::string& presetName, std::vector<std::string>& groups);
	int SavePresetGroups(const std::string& outputFile, const std::string& presetName, std::vector<std::string>& groups);
};

wxDECLARE_APP(BodySlideApp);
