/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "ActorScene.h"

#include <string>
#include <vector>

#include <wx/wx.h>

class wxDataViewListCtrl;
class wxDataViewEvent;

// The left panel's page for wearing BodySlide's outfits (armor, clothing, hair) over the body, each with its own
// HDT-SMP and CBPC switch
class OutfitPanel : public wxPanel {
public:
	OutfitPanel(wxWindow* parent, BodyPhysics::ActorScene* scene);

	// Fills the project list and wears the outfits the actor wore last time
	void LoadSavedOutfits();

private:
	BodyPhysics::ActorScene* scene = nullptr;

	wxChoice* groupChoice = nullptr;
	wxTextCtrl* filterText = nullptr;
	wxListBox* projectList = nullptr;
	wxDataViewListCtrl* wornList = nullptr;
	wxCheckBox* hideCoveredCheck = nullptr;

	std::vector<std::string> groupNames;
	std::vector<std::string> projectNames;

	std::string SexKey() const;
	void FillGroups();
	void FillProjects();
	void FillWorn();
	void SaveWorn();
	void WearSelected();

	void OnGroup(wxCommandEvent& event);
	void OnWornValueChanged(wxDataViewEvent& event);
	void OnTakeOff(wxCommandEvent& event);
	void OnTakeOffAll(wxCommandEvent& event);
};
