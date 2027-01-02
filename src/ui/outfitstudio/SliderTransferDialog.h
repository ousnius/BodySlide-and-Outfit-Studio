/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "project/ProjectOperations.h"

#include <string>
#include <utility>
#include <vector>

#include <wx/dialog.h>

class OutfitProject;
class wxButton;
class wxCheckBox;
class wxCheckListBox;
class wxChoice;
class wxStaticText;
class wxTextCtrl;

// What the dialog starts with: the shapes that receive the transfer, the pivot anchors picked in
// the viewport (shape name and vertex) and the sliders for the slider list's buttons.
struct SliderTransferSetup {
	std::vector<nifly::NiShape*> receivers;
	std::vector<std::pair<std::string, int>> pickedAnchors;
	std::vector<std::string> checkedSliders;
	std::string activeSlider;
};

// Slider Transfer: fits the movement of the reference or a master shape around one or two anchor
// vertices and plans it for the receiving shapes. Nothing is written; the caller applies the plan
// after the dialog closes with wxID_OK.
class SliderTransferDialog : public wxDialog {
public:
	SliderTransferDialog(wxWindow* parent, OutfitProject* project, ProjectOperations& ops, const SliderTransferSetup& setup);

	const std::vector<SliderTransferBatch>& GetPlan() const { return plan; }
	const std::vector<SliderTransferTarget>& GetTargets() const { return targets; }
	bool ReplaceExisting() const;
	// Anchor groups of the targets whose existing movement the plan removes
	size_t GetClearedGroupCount() const { return clearing; }
	// Sliders whose fit error is high compared to the source movement
	size_t GetWarningCount() const { return warnings.size(); }

private:
	enum class SliderPick { Active, Checked, All, None };

	struct FitWarning {
		size_t index;
		double ratio;
	};

	void UpdateSource();
	void UpdateScaling();
	void ShowAnchors();
	void Invalidate(bool keepRows = false);
	void RebuildChecklist();
	void SelectSliders(SliderPick pick);
	void AutoAnchors(bool paired);
	void SavePreset();
	void LoadPreset();
	void Analyze();

	OutfitProject* project = nullptr;
	ProjectOperations& ops;
	SliderTransferSetup setup;

	nifly::NiShape* reference = nullptr;
	std::vector<nifly::NiShape*> sources;
	// The source shape and its geometry in the space the fit uses
	nifly::NiShape* origin = nullptr;
	std::vector<nifly::Vector3> body;
	std::vector<nifly::Triangle> surface;
	nifly::MatTransform toGlobal;
	std::vector<int> anchors;

	// Position sliders in project order, and the checklist row each one is shown in
	std::vector<std::string> names;
	std::vector<unsigned int> rowFor;

	std::vector<SliderTransferTarget> targets;
	std::vector<SliderTransferBatch> plan;
	size_t clearing = 0;
	std::vector<FitWarning> warnings;

	wxChoice* sourceChoice = nullptr;
	wxChoice* modeChoice = nullptr;
	wxStaticText* targetsLabel = nullptr;
	wxStaticText* anchorLabel = nullptr;
	wxButton* btnAutoOne = nullptr;
	wxButton* btnAutoPair = nullptr;
	wxButton* btnLoadPreset = nullptr;
	wxButton* btnSavePreset = nullptr;
	wxCheckListBox* sliderList = nullptr;
	wxButton* btnActiveOnly = nullptr;
	wxCheckBox* cbAllowScaling = nullptr;
	wxCheckBox* cbReplace = nullptr;
	wxTextCtrl* report = nullptr;
	wxButton* btnAnalyze = nullptr;
	wxButton* btnApply = nullptr;
};
