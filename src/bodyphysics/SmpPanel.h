/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "ActorScene.h"
#include "GenitalPanel.h"
#include "RangeSliders.h"

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <wx/wx.h>
#include <wx/scrolwin.h>

// The left panel's page for HDT-SMP: whether the body's physics is CBPC or SMP, which SMP object (3BA's player one or
// the NPC cup sizes) or, for men, which HIMBO SMP body, running, pausing and resetting the simulation, and the values the
// physics XMLs give the bones and their joints
class SmpPanel : public wxScrolledWindow {
public:
	// Body: the SMP page, with the SMP object and every physics XML. Softbody: the Softbody page's, GT Softbody's XMLs only.
	enum class Kind { Body, Softbody };
	SmpPanel(wxWindow* parent, BodyPhysics::ActorScene* scene, Kind kind = Kind::Body);
	~SmpPanel() override;

	// Sets the body physics and the SMP object up as they were last time for the sex
	void LoadSaved();
	// Shows what the simulation runs, and the selected bone's values
	void SyncSmp();

	void TogglePause();
	// Simulates the SMP XMLs or stops, which the view's Physics row switches
	void SetSimulate(bool on);
	// The body's physics: SMP, or CBPC. The page shown on the Physics tab picks it.
	void SetBodyMode(bool smpBody);
	// The body's physics the page shown asks for: 1 SMP, 0 CBPC, -1 none (the saved one stays)
	std::function<int()> pageMode;
	// Puts a window of the page's own above the SMP controls
	void SetHeader(wxWindow* header);
	// Asks whether to save the changed XMLs. False if the user cancelled.
	bool SaveOrDiscard();

	/* The File menu's SMP items */
	// Asks where to and saves the changed XMLs. False if cancelled or it failed.
	bool SaveXmls();
	void SaveSelectedXmlAs();
	void RevertSelectedXml();

private:
	GenitalPanel* genitalPanel = nullptr;
	// A joint of the XMLs: the XML and its two bones
	struct JointRef {
		std::string xml;
		std::string bodyA;
		std::string bodyB;
		bool operator==(const JointRef& other) const { return xml == other.xml && bodyA == other.bodyA && bodyB == other.bodyB; }
	};

	BodyPhysics::ActorScene* scene = nullptr;
	Kind kind = Kind::Body;
	// Whether the page lists the bones of an XML
	bool ListsXml(const std::string& xml) const;

	wxStaticText* objectLabel = nullptr;
	wxChoice* objectChoice = nullptr;
	wxCheckBox* showObjectCheck = nullptr;
	wxButton* pauseButton = nullptr;
	wxStaticText* infoText = nullptr;
	wxCheckBox* showNotesCheck = nullptr;
	wxListBox* warningList = nullptr;

	wxListBox* boneList = nullptr;
	wxStaticText* xmlLabel = nullptr;
	wxCheckBox* mirrorCheck = nullptr;
	wxCheckBox* jointsCheck = nullptr;
	wxRadioButton* valueModeButton = nullptr;
	wxRadioButton* percentModeButton = nullptr;
	wxPanel* bonePanel = nullptr;
	wxStaticText* jointLabel = nullptr;
	wxListBox* jointList = nullptr;
	wxPanel* jointButtons = nullptr;
	wxCheckBox* allJointValuesCheck = nullptr;
	wxPanel* jointPanel = nullptr;
	std::unique_ptr<RangeSliders> boneSliders;
	std::unique_ptr<RangeSliders> jointSliders;

	std::vector<std::string> objectNames;
	// (xml, bone) of each entry of the bone list
	std::vector<std::pair<std::string, std::string>> listedBones;
	// The joints of the bones picked, each entry of the joint list
	std::vector<JointRef> listedJoints;
	// The bones the joint list was filled for
	std::vector<std::pair<std::string, std::string>> jointListBones;
	// What the rows were built for
	std::string shownRows;

	std::string SexKey() const;
	void FillObjects(const std::string& select);
	void FillBoneList();
	// The joints of the bones picked in the list, all of them picked when the bones change
	void FillJointList();
	std::vector<JointRef> GetPickedJoints() const;
	// Picks the joints of the list: 0 all, 1 those between two bones picked, 2 those to other bones
	void PickJoints(int which);
	void RebuildRows();
	void UpdateXmlControls();
	RangeSliders::Mode GetEditMode() const;
	// The XMLs of the bones picked, for the step that undoes
	std::vector<std::string> PickedXmls() const;

	void OnObject(wxCommandEvent& event);
	void OnBoneList(wxCommandEvent& event);
};
