/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "ui/JoystickSlider.h"

#include <string>
#include <utility>
#include <vector>

#include <wx/wx.h>
#include <wx/spinctrl.h>
#include <wx/timer.h>

class BodySlideApp;
class PreviewPanel;

// The window for editing the CBPC collision shapes shown on the preview: a list of the shapes, the
// sliders that move and grow the selected one (and the one on the other side), and saving the file.
class CBPCCollisionEditor : public wxFrame {
public:
	CBPCCollisionEditor(wxWindow* parent, BodySlideApp* app, PreviewPanel* preview);
	~CBPCCollisionEditor();

	// Shows the loaded file, its shapes and the selected one as the application has them
	void SyncFromApp();

private:
	BodySlideApp* app = nullptr;
	PreviewPanel* preview = nullptr;

	wxStaticText* fileLabel = nullptr;
	wxButton* saveButton = nullptr;
	wxButton* saveAsButton = nullptr;
	wxListBox* shapeList = nullptr;
	wxCheckBox* mirrorCheck = nullptr;
	wxRadioBox* weightRadio = nullptr;
	wxRadioBox* endRadio = nullptr;
	JoystickSlider* sliders[4] = {};
	wxTextCtrl* valueTexts[4] = {};
	wxSpinCtrlDouble* speedSpin = nullptr;
	wxButton* revertButton = nullptr;
	wxStaticText* nodeInfo = nullptr;

	// The node and shape index of each list entry
	std::vector<std::pair<int, int>> listShapes;
	// What the list was built from, to tell when it needs building again
	const void* listedFile = nullptr;
	std::string listedFileName;

	wxTimer moveTimer;
	wxLongLong lastTick = 0;

	void RebuildList();
	void UpdateFileLabel();
	void UpdateSelectionControls();
	void UpdateValueTexts();

	// Bit masks of the ends and weights the controls choose
	int GetEnds() const;
	int GetWeights() const;
	bool HasSelection(int& nodeIndex, int& shapeIndex) const;

	// Asks before unsaved changes are thrown away. True to go ahead.
	bool ConfirmDiscard();
	bool SaveTo(const std::string& fileName);

	void OnClose(wxCloseEvent& event);
	void OnLoad(wxCommandEvent& event);
	void OnSave(wxCommandEvent& event);
	void OnSaveAs(wxCommandEvent& event);
	void OnShapeSelected(wxCommandEvent& event);
	void OnWeightChoice(wxCommandEvent& event);
	void OnEndChoice(wxCommandEvent& event);
	void OnRevert(wxCommandEvent& event);
	void OnValueEntered(int axis);
	void OnSliderGrab();
	void OnMoveTimer(wxTimerEvent& event);
};
