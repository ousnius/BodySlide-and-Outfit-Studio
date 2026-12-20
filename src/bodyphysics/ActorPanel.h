/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "ActorScene.h"

#include <functional>
#include <string>
#include <vector>

#include <wx/wx.h>
#include <wx/scrolwin.h>

class SceneView;

// The left panel's page that sets up the actor: sex, body and preset, head, hair and which parts are shown
class ActorPanel : public wxScrolledWindow {
public:
	ActorPanel(wxWindow* parent, BodyPhysics::ActorScene* scene, SceneView* view);

	// Called after the actor was set up for another sex, so the collision file can follow
	std::function<void()> onSexChanged;
	// Asked before the sex changes, which drops the unsaved CBPC changes: false keeps the sex
	std::function<bool()> onSexChanging;

	// Sets the actor up as it was last time
	void LoadSavedActor();
	// The HDT-SMP check box follows whether the meshes have physics
	void SyncSmp();
	// Shows the body the scene has, after it was changed elsewhere (a man's SMP body), and keeps it as the choice
	void SyncBody();

private:
	BodyPhysics::ActorScene* scene = nullptr;
	SceneView* view = nullptr;

	wxRadioBox* sexRadio = nullptr;
	wxChoice* bodyChoice = nullptr;
	wxChoice* presetChoice = nullptr;
	wxChoice* headChoice = nullptr;
	wxCheckBox* hideHeadHairCheck = nullptr;
	wxChoice* hairChoice = nullptr;
	wxStaticText* smpInfo = nullptr;

	// The files of the head and hair lists, in their order. The first entry of each list is none.
	std::vector<std::string> headFiles;
	std::vector<std::string> hairFiles;
	std::vector<std::string> bodyNames;
	std::vector<std::string> presetNames;

	std::string SexKey() const;
	void ApplySex(BodyPhysics::Sex sex);
	void FillBodies();
	void FillPresets();
	void FillHeads(const std::string& select);
	void FillHairs(const std::string& select);
	void LoadHead(const std::string& filePath);
	void LoadHair(const std::string& filePath);

	void OnSex(wxCommandEvent& event);
	void OnBody(wxCommandEvent& event);
	void OnPreset(wxCommandEvent& event);
	void OnHead(wxCommandEvent& event);
	void OnHeadBrowse(wxCommandEvent& event);
	void OnHair(wxCommandEvent& event);
	void OnHairBrowse(wxCommandEvent& event);
	void OnRescan(wxCommandEvent& event);
};
