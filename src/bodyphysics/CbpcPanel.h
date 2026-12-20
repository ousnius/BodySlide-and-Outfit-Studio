/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "ActorScene.h"
#include "GenitalPanel.h"
#include "RangeSliders.h"
#include "ui/JoystickSlider.h"

#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <wx/wx.h>
#include <wx/scrolwin.h>
#include <wx/spinctrl.h>
#include <wx/timer.h>

class SceneView;
class wxGrid;

// The left panel's page for CBPC: the bounce physics and its reset, the files it reads (shown; the File menu loads and
// saves them), the presets added to the project as tables to mix them by, the editor of the selected sphere or capsule
// with what it collides with, and the physics settings of the selected bone
class CbpcPanel : public wxScrolledWindow {
public:
	CbpcPanel(wxWindow* parent, BodyPhysics::ActorScene* scene, SceneView* view);
	~CbpcPanel() override;

	// Loads the collision file chosen for the actor's sex, or the one CBPC gives the actor
	void LoadActorCollisionFile();
	// Shows the loaded file, its shapes and the selected shape and bone as the scene has them
	void SyncCollision();
	// Shows whether the simulation runs and whether CBPC can be edited
	void SyncPhysics();

	// Asks before unsaved changes of the collision file or the physics are thrown away. True to go ahead.
	bool ConfirmDiscard();
	// Asks whether to save unsaved changes. False if the user cancelled.
	bool SaveOrDiscard();
	// Set once the user was asked about the unsaved changes, so loading the actor's file doesn't ask again
	bool changesHandled = false;

	// Starts or stops CBPC's simulation, which the view's Physics row and Ctrl+P switch
	void SetPhysics(bool on);
	void TogglePhysics();
	void ResetPhysics();
	void ReloadCbpc();
	// Reads a folder of CBPC files (a preset mod) over the game's, or stops doing so
	void LoadPresetFolder();
	void UnloadPresetFolder();

	/* The File menu's CBPC items */
	void LoadCollisionDialog();
	// The file CBPC gives the actor
	void LoadActorsFile();
	// Ask where to, then save. False if cancelled or it failed.
	bool SavePhysics();
	bool SaveCollision();
	void SavePhysicsAs();
	void SaveCollisionAs();
	// Presets added to the project, to mix with the loaded files
	void AddCollisionPresets();
	void AddPhysicsPresets();
	// A whole preset (a mod's folder): its collisions for the actor and its bounce, by body region
	void ImportPresetFolder();
	void RemoveAddedPresets();
	// The tables of the added presets, as the scene has them
	void SyncPresets();

private:
	GenitalPanel* genitalPanel = nullptr;

	BodyPhysics::ActorScene* scene = nullptr;
	SceneView* view = nullptr;

	wxCheckBox* tuningCheck = nullptr;
	wxStaticText* statusText = nullptr;
	wxStaticText* gateNote = nullptr;

	wxStaticText* physicsFileLabel = nullptr;
	wxStaticText* fileLabel = nullptr;
	wxStaticText* presetLabel = nullptr;

	// The presets imported into the project: a row per body region (and, opened, per bone), a choice per source
	wxStaticBoxSizer* mixBox = nullptr;
	wxPanel* regionPanel = nullptr;
	std::set<int> openRegions;
	void FillRegionTable();

	wxRadioButton* weightButtons[3] = {};
	wxSpinCtrlDouble* speedSpin = nullptr;

	wxStaticText* nodeInfo = nullptr;
	wxCheckBox* mirrorCheck = nullptr;
	wxRadioBox* endRadio = nullptr;
	JoystickSlider* sliders[4] = {};
	wxTextCtrl* valueTexts[4] = {};
	float pendingMoves[4] = {};
	wxButton* revertButton = nullptr;

	wxStaticText* boneLabel = nullptr;
	wxStaticText* skinLabel = nullptr;
	wxCheckBox* physicsMirrorCheck = nullptr;
	wxCheckBox* allSettingsCheck = nullptr;
	wxRadioButton* valueModeButton = nullptr;
	wxRadioButton* percentModeButton = nullptr;
	wxPanel* settingsPanel = nullptr;
	std::unique_ptr<RangeSliders> settingSliders;
	// What the setting rows were built for
	std::string shownSection;

	wxTimer moveTimer;
	wxLongLong lastTick = 0;

	std::string SexKey() const;
	bool LoadFile(const std::string& fileName);
	void UpdateFileLabels();
	void UpdateSelectionControls();
	void UpdateValueTexts();
	void UpdateEditing();
	int GetEnds() const;
	int GetWeights() const;
	int GetWeightChoice() const;
	bool HasSelection(int& nodeIndex, int& shapeIndex) const;
	bool SaveTo(const std::string& fileName);
	void SetActorWeight(int weight);

	// The physics settings of the bones picked: the ones they all have
	void RebuildSettings();
	RangeSliders::Mode GetEditMode() const;
	// The sections the settings rows change: the picked bones' and, while the mirror is on, the other side's
	std::vector<std::string> EditedSections() const;

	void OnTuning(wxCommandEvent& event);
	void OnWeightChoice();
	void OnRevert(wxCommandEvent& event);
	void OnValueEntered(int axis);
	void OnShapeSliderGrab();
	void OnMoveTimer(wxTimerEvent& event);
};
