/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "SmpPanel.h"
#include "SaveDialog.h"
#include "BodyPhysicsApp.h"
#include "Descriptions.h"

#include <algorithm>
#include <cmath>

#include <wx/filedlg.h>
#include <wx/filename.h>

using namespace BodyPhysics;

namespace {
constexpr int wrapWidth = 330;

// Wraps a label whose text changed. wxWidgets skips wrapping at the width it wrapped at last, which would leave the new text
// on one long line.
void Rewrap(wxStaticText* text, int width) {
	text->Wrap(-1);
	text->Wrap(width);
}

wxString XmlFileName(const std::string& xml) {
	return wxFileName(wxString::FromUTF8(xml)).GetFullName();
}

// What the other side's value is, decided when a change starts: shared by the target's get, set and begin
struct MirrorState {
	std::string key;
	float sign = 1.0f;
};
}

SmpPanel::SmpPanel(wxWindow* parent, ActorScene* inScene)
	: wxScrolledWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL)
	, scene(inScene) {
	SetScrollRate(0, FromDIP(10));

	wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);

	// The body's physics
	wxStaticBoxSizer* bodyBox = new wxStaticBoxSizer(wxVERTICAL, this, _("Body Physics"));
	wxWindow* bodyParent = bodyBox->GetStaticBox();

	const wxString modes[2] = {_("CBPC"), _("SMP")};
	modeRadio = new wxRadioBox(bodyParent, wxID_ANY, _("The body bounces with"), wxDefaultPosition, wxDefaultSize, 2, modes, 2, wxRA_SPECIFY_COLS);
	modeRadio->SetToolTip(_("CBPC: the body is moved and edited with CBPC (CBPC page). SMP: the body's SMP physics moves it and gives outfits a body to "
							"collide with, like 3BA's full SMP or HIMBO's SMP bodies in the game, and CBPC is off."));
	bodyBox->Add(modeRadio, 0, wxEXPAND | wxALL, 4);

	wxBoxSizer* objectRow = new wxBoxSizer(wxHORIZONTAL);
	objectLabel = new wxStaticText(bodyParent, wxID_ANY, _("SMP object"));
	objectRow->Add(objectLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
	objectChoice = new wxChoice(bodyParent, wxID_ANY);
	objectRow->Add(objectChoice, 1, wxALIGN_CENTER_VERTICAL);
	bodyBox->Add(objectRow, 0, wxEXPAND | wxALL, 4);

	showObjectCheck = new wxCheckBox(bodyParent, wxID_ANY, _("Show the SMP object"));
	showObjectCheck->SetValue(BodyPhysicsConfig.GetBoolValue("SMP/ShowObject", false));
	showObjectCheck->SetToolTip(_("The game doesn't show it. Showing it shows the collision meshes outfits collide with."));
	bodyBox->Add(showObjectCheck, 0, wxALL, 4);
	genitalPanel = new GenitalPanel(bodyParent, scene);
	bodyBox->Add(genitalPanel, 0, wxEXPAND | wxALL, 4);
	sizer->Add(bodyBox, 0, wxEXPAND | wxALL, 6);

	// The simulation
	wxStaticBoxSizer* smpBox = new wxStaticBoxSizer(wxVERTICAL, this, _("HDT-SMP"));
	wxWindow* smpParent = smpBox->GetStaticBox();

	// Whether SMP simulates is switched above the view, with CBPC
	wxBoxSizer* buttons = new wxBoxSizer(wxHORIZONTAL);
	pauseButton = new wxButton(smpParent, wxID_ANY, _("Pause"));
	pauseButton->SetToolTip(_("Stop the simulation where it is, or go on with it (Ctrl+Shift+P)."));
	wxButton* resetButton = new wxButton(smpParent, wxID_ANY, _("Reset"));
	resetButton->SetToolTip(_("Put the simulated bones back on the pose at rest."));
	wxButton* rebuildButton = new wxButton(smpParent, wxID_ANY, _("Reload XMLs"));
	rebuildButton->SetToolTip(_("Build the simulation again from the XMLs, for changes made in another program. Changes made here stay."));
	buttons->Add(pauseButton, 1, wxRIGHT, 4);
	buttons->Add(resetButton, 1, wxRIGHT, 4);
	buttons->Add(rebuildButton, 1);
	smpBox->Add(buttons, 0, wxEXPAND | wxALL, 4);

	wxFlexGridSizer* windGrid = new wxFlexGridSizer(2, FromDIP(4), FromDIP(6));
	windGrid->AddGrowableCol(1);
	windGrid->Add(new wxStaticText(smpParent, wxID_ANY, _("Wind")), 0, wxALIGN_CENTER_VERTICAL);
	windSlider = new wxSlider(smpParent, wxID_ANY, BodyPhysicsConfig.GetIntValue("SMP/WindStrength", 0), 0, 100, wxDefaultPosition, wxDefaultSize, wxSL_VALUE_LABEL);
	windSlider->SetToolTip(_("Wind strength, 0 for none."));
	windGrid->Add(windSlider, 1, wxEXPAND);
	windGrid->Add(new wxStaticText(smpParent, wxID_ANY, _("Direction")), 0, wxALIGN_CENTER_VERTICAL);
	wxArrayString directions;
	for (auto& name : Physics::WindDirectionNames())
		directions.Add(wxGetTranslation(wxString::FromUTF8(name)));
	windDirection = new wxChoice(smpParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, directions);
	windDirection->SetSelection(std::clamp(BodyPhysicsConfig.GetIntValue("SMP/WindDirection", static_cast<int>(directions.size()) - 1), 0, static_cast<int>(directions.size()) - 1));
	windGrid->Add(windDirection, 1, wxEXPAND);
	smpBox->Add(windGrid, 0, wxEXPAND | wxALL, 4);



	infoText = new wxStaticText(smpParent, wxID_ANY, wxEmptyString);
	smpBox->Add(infoText, 0, wxEXPAND | wxALL, 4);
	showNotesCheck = new wxCheckBox(smpParent, wxID_ANY, _("List the bones that follow the animation too"));
	showNotesCheck->SetToolTip(_("Bones an XML names without values of their own (no mass) are moved by the animation, not the simulation, like the "
								 "fingers a hand collider sits on. HDT-SMP logs them as 'created without default values'; they aren't problems."));
	smpBox->Add(showNotesCheck, 0, wxLEFT | wxRIGHT, 4);
	warningList = new wxListBox(smpParent, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(-1, 110)), wxArrayString(), wxLB_HSCROLL | wxLB_NEEDED_SB);
	warningList->SetToolTip(_("What the physics XMLs ask for that isn't there, like bones the skeleton doesn't have. The game skips them too."));
	smpBox->Add(warningList, 0, wxEXPAND | wxALL, 4);
	sizer->Add(smpBox, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);

	// The values of the bones picked and their joints
	wxStaticBoxSizer* boneBox = new wxStaticBoxSizer(wxVERTICAL, this, _("Bone Values"));
	wxWindow* boneParent = boneBox->GetStaticBox();

	boneList = new wxListBox(boneParent, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(-1, 150)), wxArrayString(), wxLB_EXTENDED | wxLB_HSCROLL | wxLB_NEEDED_SB);
	boneList->SetToolTip(_("The bones the physics XMLs give values to, moved ones (mass above 0) first. Ctrl+click picks more than one, Shift+click a "
						   "run of them; the sliders then change them all. In the view, click an orange bone, Ctrl+click to add or take one out."));
	boneBox->Add(boneList, 0, wxEXPAND | wxALL, 4);

	wxBoxSizer* xmlRow = new wxBoxSizer(wxHORIZONTAL);
	xmlLabel = new wxStaticText(boneParent, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
	xmlRow->Add(xmlLabel, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
	boneBox->Add(xmlRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 4);

	wxBoxSizer* optionRow = new wxBoxSizer(wxHORIZONTAL);
	mirrorCheck = new wxCheckBox(boneParent, wxID_ANY, _("Mirror (L/R)"));
	mirrorCheck->SetValue(BodyPhysicsConfig.GetBoolValue("SMP/Mirror", true));
	mirrorCheck->SetToolTip(_("Change the bones and joints of the other side too, unless they're picked themselves. Values the sides have opposite "
							  "change the opposite way."));
	jointsCheck = new wxCheckBox(boneParent, wxID_ANY, _("Joints"));
	jointsCheck->SetValue(BodyPhysicsConfig.GetBoolValue("SMP/ShowJoints", false));
	jointsCheck->SetToolTip(_("Show the joints (generic constraints) that hold the bones too: how far they may move and turn, and their springs."));
	optionRow->Add(mirrorCheck, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
	optionRow->Add(jointsCheck, 0, wxALIGN_CENTER_VERTICAL);
	optionRow->AddStretchSpacer();
	valueModeButton = new wxRadioButton(boneParent, wxID_ANY, _("Value"), wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
	valueModeButton->SetToolTip(_("The sliders go over the value's range. With several picked, the first takes the value and the others move by as much."));
	percentModeButton = new wxRadioButton(boneParent, wxID_ANY, _("%"));
	percentModeButton->SetToolTip(_("The sliders change each value picked by up to 100% of what it has, more or less, up to the range's ends, and go "
									"back to the middle when let go."));
	(BodyPhysicsConfig["SMP/EditMode"] == "Percent" ? percentModeButton : valueModeButton)->SetValue(true);
	optionRow->Add(valueModeButton, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
	optionRow->Add(percentModeButton, 0, wxALIGN_CENTER_VERTICAL);
	boneBox->Add(optionRow, 0, wxEXPAND | wxALL, 4);

	// The rows lay themselves out (RangeSliders)
	bonePanel = new wxPanel(boneParent);
	boneBox->Add(bonePanel, 0, wxEXPAND | wxALL, 4);

	jointLabel = new wxStaticText(boneParent, wxID_ANY, _("Joints"));
	boneBox->Add(jointLabel, 0, wxLEFT | wxRIGHT | wxTOP, 4);
	jointList = new wxListBox(boneParent, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(-1, 110)), wxArrayString(), wxLB_EXTENDED | wxLB_HSCROLL | wxLB_NEEDED_SB);
	jointList->SetToolTip(_("The joints (generic constraints) of the XMLs that hold the bones picked: bodyA - bodyB. All are picked when the bones "
							"change; Ctrl+click and Shift+click pick some of them."));
	boneBox->Add(jointList, 0, wxEXPAND | wxALL, 4);

	jointButtons = new wxPanel(boneParent);
	wxBoxSizer* jointButtonRow = new wxBoxSizer(wxHORIZONTAL);
	jointButtonRow->Add(new wxStaticText(jointButtons, wxID_ANY, _("Pick")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
	const wxString pickLabels[3] = {_("All"), _("Between them"), _("To others")};
	const wxString pickTips[3] = {_("Pick every joint of the list."),
								  _("Pick the joints between two of the bones picked, like a ring's joints when the ring's bones are picked."),
								  _("Pick the joints from a bone picked to one that isn't, like a chain's joints when a ring's bones are picked.")};
	for (int i = 0; i < 3; i++) {
		wxButton* button = new wxButton(jointButtons, wxID_ANY, pickLabels[i], wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
		button->SetToolTip(pickTips[i]);
		button->Bind(wxEVT_BUTTON, [this, i](wxCommandEvent&) { PickJoints(i); });
		jointButtonRow->Add(button, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
	}
	jointButtonRow->AddStretchSpacer();
	allJointValuesCheck = new wxCheckBox(jointButtons, wxID_ANY, _("All values"));
	allJointValuesCheck->SetValue(BodyPhysicsConfig.GetBoolValue("SMP/AllJointValues", false));
	allJointValuesCheck->SetToolTip(_("Show every value of the joints. Without it, only the values all the joints picked use (not 0) are shown: a 0 "
									  "limit locks the axis, a 0 stiffness is no spring."));
	jointButtonRow->Add(allJointValuesCheck, 0, wxALIGN_CENTER_VERTICAL);
	jointButtons->SetSizer(jointButtonRow);
	boneBox->Add(jointButtons, 0, wxEXPAND | wxLEFT | wxRIGHT, 4);

	jointPanel = new wxPanel(boneParent);
	boneBox->Add(jointPanel, 0, wxEXPAND | wxALL, 4);

	const wxString boneHelp = _("Hover a value's name for what it does and its slider's range. A value can be typed past the range in the box on the "
								"right, or as a change like +20%. Changes take effect while it runs; a mass going to or from 0 and the margin build "
								"the simulation again when the slider is let go. Ctrl+Z undoes. The headings fold with a click.");
	bonePanel->SetToolTip(boneHelp);
	jointPanel->SetToolTip(boneHelp);
	sizer->Add(boneBox, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);

	boneSliders = std::make_unique<RangeSliders>(bonePanel);
	jointSliders = std::make_unique<RangeSliders>(jointPanel);
	for (RangeSliders* sliders : {boneSliders.get(), jointSliders.get()}) {
		sliders->SetMode(GetEditMode());
		sliders->onBegin = [this](const std::string& key) { scene->BeginEdit(ActorScene::EditSmp, "SMP " + key, {}, PickedXmls()); };
		sliders->onEnd = [this]() {
			scene->EndEdit();
			UpdateXmlControls();
		};
		sliders->onChanged = [this]() { UpdateXmlControls(); };
		sliders->isGroupOpen = [](const wxString& group) { return BodyPhysicsConfig.GetBoolValue("SMP/Open/" + RangeSliders::GroupKey(group), true); };
		sliders->onGroupToggled = [](const wxString& group, bool open) { BodyPhysicsConfig.SetBoolValue("SMP/Open/" + RangeSliders::GroupKey(group), open); };
		sliders->onResized = [this]() {
			Layout();
			FitInside();
		};
	}

	// Long names are cut, not widening the page past the panel
	for (wxWindow* window : std::initializer_list<wxWindow*>{objectChoice, windDirection, boneList, jointList, xmlLabel})
		window->SetMinSize(wxSize(FromDIP(60), window->GetMinSize().GetHeight()));

	SetSizer(sizer);
	FitInside();

	modeRadio->Bind(wxEVT_RADIOBOX, &SmpPanel::OnMode, this);
	objectChoice->Bind(wxEVT_CHOICE, &SmpPanel::OnObject, this);
	showObjectCheck->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& event) {
		BodyPhysicsConfig.SetBoolValue("SMP/ShowObject", event.IsChecked());
		scene->SetSmpObjectVisible(event.IsChecked());
	});
	pauseButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { TogglePause(); });
	resetButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { scene->ResetSmp(); });
	rebuildButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
		wxBusyCursor busy;
		scene->SetSmpEnabled(scene->IsSmpEnabled());
		SyncSmp();
	});
	windSlider->Bind(wxEVT_SLIDER, [this](wxCommandEvent&) { ApplyWind(); });
	windDirection->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { ApplyWind(); });

	showNotesCheck->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) { SyncSmp(); });
	boneList->Bind(wxEVT_LISTBOX, &SmpPanel::OnBoneList, this);
	jointList->Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) { RebuildRows(); });

	mirrorCheck->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& event) {
		BodyPhysicsConfig.SetBoolValue("SMP/Mirror", event.IsChecked());
		RebuildRows();
	});
	jointsCheck->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& event) {
		BodyPhysicsConfig.SetBoolValue("SMP/ShowJoints", event.IsChecked());
		RebuildRows();
	});
	allJointValuesCheck->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& event) {
		BodyPhysicsConfig.SetBoolValue("SMP/AllJointValues", event.IsChecked());
		RebuildRows();
	});
	auto onEditMode = [this](wxCommandEvent&) {
		BodyPhysicsConfig.SetValue("SMP/EditMode", GetEditMode() == RangeSliders::Mode::Percent ? "Percent" : "Value");
		boneSliders->SetMode(GetEditMode());
		jointSliders->SetMode(GetEditMode());
	};
	valueModeButton->Bind(wxEVT_RADIOBUTTON, onEditMode);
	percentModeButton->Bind(wxEVT_RADIOBUTTON, onEditMode);
}

SmpPanel::~SmpPanel() = default;

RangeSliders::Mode SmpPanel::GetEditMode() const {
	return percentModeButton->GetValue() ? RangeSliders::Mode::Percent : RangeSliders::Mode::Value;
}

std::string SmpPanel::SexKey() const {
	return scene->IsFemale() ? "Female" : "Male";
}

void SmpPanel::LoadSaved() {
	wxBusyCursor busy;

	ApplyWind();

	scene->SetSmpObjectVisible(showObjectCheck->GetValue());
	scene->SetSmpEnabled(BodyPhysicsConfig.GetBoolValue("SMP/Enabled", true));

	// The SMP object the actor wore last time, or the player's; for men the HIMBO SMP body
	const std::string key = "SMP/" + SexKey() + "/Object";
	FillObjects(BodyPhysicsConfig.Exists(key) && !BodyPhysicsConfig[key].empty() ? BodyPhysicsConfig[key] : scene->GetDefaultSmpObject());
	const int index = objectChoice->GetSelection();
	scene->SetSmpObject(index > 0 && static_cast<size_t>(index) <= objectNames.size() ? objectNames[index - 1] : std::string());

	const bool smpBody = BodyPhysicsConfig["SMP/" + SexKey() + "/Mode"] == "SMP";
	modeRadio->SetSelection(smpBody ? 1 : 0);
	scene->SetBodyMode(smpBody ? BodyMode::Smp : BodyMode::Cbpc);

	SyncSmp();
}

void SmpPanel::FillObjects(const std::string& select) {
	objectNames = scene->GetSmpObjectChoices();

	const bool female = scene->IsFemale();
	objectLabel->SetLabel(female ? _("SMP object") : _("SMP body"));
	objectChoice->SetToolTip(female ? _("The invisible armor 3BA puts on actors for SMP: the player's, or one of the NPC cup sizes. Its physics XML "
										"(3BBB-Amazing.xml, outfits\\3BCA-?-Amazing.xml) moves the body and is what outfits collide with.")
									: _("The HIMBO body worn in SMP mode. Its '... Phys SMP' bodies link HIMBO.xml, which bounces the chest, belly, butt and "
										"thighs; 'SMP Col' only collides. In CBPC mode the body goes back to the one chosen on the Actor page."));
	showObjectCheck->Show(female);

	wxArrayString items;
	items.Add(_("(none)"));
	for (auto& name : objectNames)
		items.Add(wxString::FromUTF8(name));
	objectChoice->Set(items);

	auto it = std::find(objectNames.begin(), objectNames.end(), select);
	objectChoice->SetSelection(it == objectNames.end() ? 0 : static_cast<int>(it - objectNames.begin()) + 1);
	Layout();
}

void SmpPanel::SyncSmp() {
	genitalPanel->Sync();
	const bool smpBody = scene->GetBodyMode() == BodyMode::Smp;
	if (modeRadio->GetSelection() != (smpBody ? 1 : 0))
		modeRadio->SetSelection(smpBody ? 1 : 0);

	objectChoice->Enable(!objectNames.empty() && (scene->IsFemale() || smpBody));
	pauseButton->SetLabel(scene->IsSmpPaused() ? _("Go On") : _("Pause"));
	pauseButton->Enable(scene->IsSmpRunning());

	wxString info;
	if (!scene->IsSmpEnabled())
		info = _("Not simulating.");
	else if (!scene->IsSmpRunning())
		info = _("Nothing to simulate: no mesh shown has HDT-SMP physics.");
	else
		info = wxString::Format(_("Simulating %zu physics systems in one world%s."), scene->GetSmpSystemCount(), scene->IsSmpPaused() ? _(", paused") : wxString());

	if (smpBody && scene->IsFemale() && scene->GetSmpObject().empty())
		info += "\n" + _("No SMP object is worn, so the body doesn't move and outfits have nothing to collide with.");
	if (smpBody && !scene->IsFemale() && objectNames.empty())
		info += "\n" + _("BodySlide has no HIMBO body project with SMP physics (HIMBO's Physics Addon has them).");
	if (!scene->GetSmpInfos().empty())
		info += "\n" + wxString::Format(_("%zu bones named by the XMLs follow the animation (no mass of their own). That's normal."), scene->GetSmpInfos().size());

	infoText->SetLabel(info);
	Rewrap(infoText, FromDIP(wrapWidth));

	wxArrayString warnings;
	for (auto& warning : scene->GetSmpWarnings())
		warnings.Add(wxString::FromUTF8(warning));
	if (showNotesCheck->GetValue())
		for (auto& note : scene->GetSmpInfos())
			warnings.Add(wxString::FromUTF8(note));
	if (warningList->GetStrings() != warnings)
		warningList->Set(warnings);
	warningList->Show(!warnings.empty());
	showNotesCheck->Show(!scene->GetSmpInfos().empty());

	FillBoneList();
	RebuildRows();
	UpdateXmlControls();

	Layout();
	FitInside();
}

void SmpPanel::TogglePause() {
	scene->SetSmpPaused(!scene->IsSmpPaused());
	SyncSmp();
}

void SmpPanel::SetSimulate(bool on) {
	if (on == scene->IsSmpEnabled())
		return;

	wxBusyCursor busy;
	BodyPhysicsConfig.SetBoolValue("SMP/Enabled", on);
	scene->SetSmpEnabled(on);
}

void SmpPanel::ApplyWind() {
	BodyPhysicsConfig.SetValue("SMP/WindStrength", windSlider->GetValue());
	BodyPhysicsConfig.SetValue("SMP/WindDirection", windDirection->GetSelection());
	scene->SetSmpWind(windDirection->GetSelection(), windSlider->GetValue());
}

void SmpPanel::OnMode(wxCommandEvent& WXUNUSED(event)) {
	wxBusyCursor busy;
	const bool smpBody = modeRadio->GetSelection() == 1;
	BodyPhysicsConfig.SetValue("SMP/" + SexKey() + "/Mode", smpBody ? "SMP" : "CBPC");

	// SMP moves the body only while it runs
	if (smpBody)
		BodyPhysicsConfig.SetBoolValue("SMP/Enabled", true);

	scene->SetBodyMode(smpBody ? BodyMode::Smp : BodyMode::Cbpc);

	// Back to CBPC, its simulation runs again if it ran before
	if (!smpBody && BodyPhysicsConfig.GetBoolValue("CBPC/Physics") && !scene->IsCbpcRunning())
		scene->StartCbpc();
	SyncSmp();
}

void SmpPanel::OnObject(wxCommandEvent& WXUNUSED(event)) {
	wxBusyCursor busy;
	const int index = objectChoice->GetSelection();
	const std::string name = index > 0 && static_cast<size_t>(index) <= objectNames.size() ? objectNames[index - 1] : std::string();
	BodyPhysicsConfig.SetValue("SMP/" + SexKey() + "/Object", name);

	if (!scene->SetSmpObject(name))
		wxMessageBox(wxString::Format(_("The project '%s' couldn't be loaded. The log says why."), wxString::FromUTF8(name)), _("HDT-SMP"), wxOK | wxICON_WARNING, this);

	SyncSmp();
}

/* Bone values */

void SmpPanel::FillBoneList() {
	// The moved bones first, then the ones the animation moves, each by XML and name
	auto bones = scene->GetSmpBones();
	std::stable_sort(bones.begin(), bones.end(), [](const Physics::SmpBoneInfo& a, const Physics::SmpBoneInfo& b) {
		if (a.dynamic != b.dynamic)
			return a.dynamic;
		if (a.xml != b.xml)
			return a.xml < b.xml;
		return a.name < b.name;
	});

	std::vector<std::pair<std::string, std::string>> entries;
	wxArrayString items;
	for (auto& bone : bones) {
		entries.emplace_back(bone.xml, bone.name);
		wxString item = wxString::FromUTF8(bone.name) + "  -  " + XmlFileName(bone.xml);
		if (!bone.dynamic)
			item += "  " + _("(follows the animation)");
		items.Add(item);
	}

	if (entries != listedBones) {
		listedBones = entries;
		boneList->Set(items);
	}

	// The list picks what the scene has picked
	const auto picked = scene->GetSelectedSmpBones();
	int first = wxNOT_FOUND;
	for (size_t i = 0; i < listedBones.size(); i++) {
		const bool isPicked = std::find(picked.begin(), picked.end(), listedBones[i]) != picked.end();
		if (boneList->IsSelected(static_cast<int>(i)) != isPicked) {
			if (isPicked)
				boneList->SetSelection(static_cast<int>(i));
			else
				boneList->Deselect(static_cast<int>(i));
		}
		if (isPicked && !picked.empty() && listedBones[i] == picked.front())
			first = static_cast<int>(i);
	}
	if (first != wxNOT_FOUND && picked.size() == 1)
		boneList->EnsureVisible(first);
	boneList->Enable(!listedBones.empty());
}

void SmpPanel::OnBoneList(wxCommandEvent& WXUNUSED(event)) {
	wxArrayInt selections;
	boneList->GetSelections(selections);

	std::vector<std::pair<std::string, std::string>> inList;
	for (int index : selections)
		if (index >= 0 && static_cast<size_t>(index) < listedBones.size())
			inList.push_back(listedBones[index]);

	// The ones picked before keep their order, the first one first; the new ones come after
	std::vector<std::pair<std::string, std::string>> picked;
	for (auto& bone : scene->GetSelectedSmpBones())
		if (std::find(inList.begin(), inList.end(), bone) != inList.end())
			picked.push_back(bone);
	for (auto& bone : inList)
		if (std::find(picked.begin(), picked.end(), bone) == picked.end())
			picked.push_back(bone);

	scene->SetSelectedSmpBones(picked);
}

std::vector<std::string> SmpPanel::PickedXmls() const {
	std::vector<std::string> xmls;
	for (auto& [xml, bone] : scene->GetSelectedSmpBones())
		if (std::find(xmls.begin(), xmls.end(), xml) == xmls.end())
			xmls.push_back(xml);
	return xmls;
}

void SmpPanel::FillJointList() {
	const auto bones = scene->GetSelectedSmpBones();

	std::vector<JointRef> entries;
	wxArrayString items;
	for (auto& [xml, bone] : bones) {
		for (auto& joint : scene->GetSmpJoints(xml, bone)) {
			JointRef ref{joint.xml, joint.bodyA, joint.bodyB};
			if (std::find(entries.begin(), entries.end(), ref) != entries.end())
				continue;
			entries.push_back(ref);
			wxString item = wxString::FromUTF8(joint.bodyA) + "  -  " + wxString::FromUTF8(joint.bodyB);
			if (bones.size() > 1 && PickedXmls().size() > 1)
				item += "  (" + XmlFileName(joint.xml) + ")";
			items.Add(item);
		}
	}

	const bool sameBones = bones == jointListBones;
	if (entries != listedJoints) {
		// The joints picked stay picked while the bones are the same
		const auto before = sameBones ? GetPickedJoints() : std::vector<JointRef>();
		listedJoints = entries;
		jointList->Set(items);
		for (size_t i = 0; i < listedJoints.size(); i++)
			if (!sameBones || std::find(before.begin(), before.end(), listedJoints[i]) != before.end())
				jointList->SetSelection(static_cast<int>(i));
	}
	else if (!sameBones) {
		for (size_t i = 0; i < listedJoints.size(); i++)
			jointList->SetSelection(static_cast<int>(i));
	}
	jointListBones = bones;
	if (!listedJoints.empty())
		jointList->EnsureVisible(0);
}

std::vector<SmpPanel::JointRef> SmpPanel::GetPickedJoints() const {
	std::vector<JointRef> picked;
	wxArrayInt selections;
	jointList->GetSelections(selections);
	for (int index : selections)
		if (index >= 0 && static_cast<size_t>(index) < listedJoints.size())
			picked.push_back(listedJoints[index]);
	return picked;
}

void SmpPanel::PickJoints(int which) {
	const auto bones = scene->GetSelectedSmpBones();
	auto isPicked = [&bones](const std::string& xml, const std::string& bone) {
		for (auto& picked : bones)
			if (picked.second == bone && StringsEqualInsens(picked.first.c_str(), xml.c_str()))
				return true;
		return false;
	};

	for (size_t i = 0; i < listedJoints.size(); i++) {
		const auto& joint = listedJoints[i];
		const bool both = isPicked(joint.xml, joint.bodyA) && isPicked(joint.xml, joint.bodyB);
		const bool pick = which == 0 || (which == 1 && both) || (which == 2 && !both);
		if (pick)
			jointList->SetSelection(static_cast<int>(i));
		else
			jointList->Deselect(static_cast<int>(i));
	}
	RebuildRows();
}

void SmpPanel::RebuildRows() {
	// Not while a slider is held: it would be destroyed under the mouse
	if (boneSliders->IsChanging() || jointSliders->IsChanging())
		return;

	const auto bones = scene->GetSelectedSmpBones();
	const bool joints = jointsCheck->GetValue() && !bones.empty();
	const bool mirror = mirrorCheck->GetValue();

	if (joints)
		FillJointList();
	const auto pickedJoints = joints ? GetPickedJoints() : std::vector<JointRef>();

	jointLabel->Show(joints);
	jointList->Show(joints && !listedJoints.empty());
	jointButtons->Show(joints && !listedJoints.empty());
	jointPanel->Show(joints);
	if (joints && listedJoints.empty())
		jointLabel->SetLabel(bones.size() > 1 ? _("No joint of the XMLs holds these bones.") : _("No joint of the XML holds this bone."));
	else if (joints)
		jointLabel->SetLabel(wxString::Format(_("Joints: %zu of %zu picked"), pickedJoints.size(), listedJoints.size()));

	// What the rows are for; the same rows only take the values again
	std::string signature = std::string(mirror ? "m" : "") + (joints ? "j" : "") + (allJointValuesCheck->GetValue() ? "a" : "") + "|";
	for (auto& [xml, bone] : bones)
		signature += xml + "|" + bone + ";";
	signature += "#";
	for (auto& joint : pickedJoints)
		signature += joint.xml + "|" + joint.bodyA + "|" + joint.bodyB + ";";

	if (signature == shownRows && (boneSliders->RowCount() > 0 || bones.empty())) {
		boneSliders->Sync();
		jointSliders->Sync();
		return;
	}
	shownRows = signature;

	Freeze();

	// The bones' values: every bone has them all
	std::vector<RangeSliders::Row> boneRows;
	if (!bones.empty()) {
		for (auto& key : Physics::SmpBoneValues::Keys()) {
			RangeSliders::Row row;
			row.key = key;
			row.label = Descriptions::SmpLabel(key);
			row.tip = Descriptions::SmpValue(key) + "\n\n" + wxString::FromUTF8(key);
			row.range = SmpValueRange(key);

			for (auto& [xml, bone] : bones) {
				if (!scene->FindSmpBone(xml, bone))
					continue;
				RangeSliders::Target target;
				target.get = [this, xml = xml, bone = bone, key](float& value) {
					const Physics::SmpBoneInfo* info = scene->FindSmpBone(xml, bone);
					const float* found = info ? info->values.Find(key) : nullptr;
					if (found)
						value = *found;
					return found != nullptr;
				};
				target.set = [this, xml = xml, bone = bone, key](float value) { scene->SetSmpBoneValue(xml, bone, key, value, false); };
				row.targets.push_back(std::move(target));
			}

			// The other side's bones that aren't picked themselves
			if (mirror) {
				for (auto& [xml, bone] : bones) {
					auto state = std::make_shared<MirrorState>();
					std::string other;
					if (!scene->GetSmpBoneMirror(xml, bone, key, other, state->key, state->sign))
						continue;
					if (std::find(bones.begin(), bones.end(), std::make_pair(xml, other)) != bones.end())
						continue;

					RangeSliders::Target target;
					target.mirrored = true;
					target.begin = [this, xml = xml, bone = bone, key, state]() {
						std::string otherBone;
						scene->GetSmpBoneMirror(xml, bone, key, otherBone, state->key, state->sign);
						return state->sign;
					};
					target.get = [this, xml = xml, other, state](float& value) {
						const Physics::SmpBoneInfo* info = scene->FindSmpBone(xml, other);
						const float* found = info ? info->values.Find(state->key) : nullptr;
						if (found)
							value = *found;
						return found != nullptr;
					};
					target.set = [this, xml = xml, other, state](float value) { scene->SetSmpBoneValue(xml, other, state->key, value, false); };
					row.targets.push_back(std::move(target));
				}
			}

			if (row.targets.empty())
				continue;

			// Under headings by what the value does
			const std::string name = key.substr(0, key.find('.'));
			if (name == "mass" || name == "inertia" || name == "margin-multiplier")
				row.group = _("Mass and shape");
			else if (name == "gravity-factor" || name == "wind-factor")
				row.group = _("Forces");
			else
				row.group = _("Damping and contact");
			boneRows.push_back(std::move(row));
		}

		std::stable_sort(boneRows.begin(), boneRows.end(), [](const RangeSliders::Row& a, const RangeSliders::Row& b) {
			auto order = [](const wxString& group) { return group == _("Mass and shape") ? 0 : group == _("Damping and contact") ? 1 : 2; };
			return order(a.group) < order(b.group);
		});
	}

	// The joints' values: those all the joints picked use, or all of them
	std::vector<RangeSliders::Row> jointRows;
	if (joints && !pickedJoints.empty()) {
		const bool allValues = allJointValuesCheck->GetValue();
		auto isUsed = [&](const std::string& key) {
			for (auto& joint : pickedJoints) {
				const Physics::SmpJointInfo* info = scene->FindSmpJoint(joint.xml, joint.bodyA, joint.bodyB);
				const float* value = info ? info->values.Find(key) : nullptr;
				if (!value || *value == 0.0f)
					return false;
			}
			return true;
		};

		auto jointTargets = [&](const std::string& key) {
			std::vector<RangeSliders::Target> targets;
			for (auto& joint : pickedJoints) {
				RangeSliders::Target target;
				target.get = [this, joint, key](float& value) {
					const Physics::SmpJointInfo* info = scene->FindSmpJoint(joint.xml, joint.bodyA, joint.bodyB);
					const float* found = info ? info->values.Find(key) : nullptr;
					if (found)
						value = *found;
					return found != nullptr;
				};
				target.set = [this, joint, key](float value) { scene->SetSmpJointValue(joint.xml, joint.bodyA, joint.bodyB, key, value, false); };
				targets.push_back(std::move(target));
			}

			if (mirror) {
				for (auto& joint : pickedJoints) {
					auto state = std::make_shared<MirrorState>();
					JointRef other{joint.xml, {}, {}};
					if (!scene->GetSmpJointMirror(joint.xml, joint.bodyA, joint.bodyB, key, other.bodyA, other.bodyB, state->key, state->sign))
						continue;
					if (std::find(pickedJoints.begin(), pickedJoints.end(), other) != pickedJoints.end())
						continue;

					RangeSliders::Target target;
					target.mirrored = true;
					target.begin = [this, joint, key, state]() {
						std::string otherA;
						std::string otherB;
						scene->GetSmpJointMirror(joint.xml, joint.bodyA, joint.bodyB, key, otherA, otherB, state->key, state->sign);
						return state->sign;
					};
					target.get = [this, other, state](float& value) {
						const Physics::SmpJointInfo* info = scene->FindSmpJoint(other.xml, other.bodyA, other.bodyB);
						const float* found = info ? info->values.Find(state->key) : nullptr;
						if (found)
							value = *found;
						return found != nullptr;
					};
					target.set = [this, other, state](float value) { scene->SetSmpJointValue(other.xml, other.bodyA, other.bodyB, state->key, value, false); };
					targets.push_back(std::move(target));
				}
			}
			return targets;
		};

		// The limits' lower and upper ends of an axis on one slider; the rest one row each, under headings by kind
		const auto& keys = Physics::SmpJointValues::Keys();
		for (auto& key : keys) {
			const size_t dot = key.find('.');
			const std::string name = key.substr(0, dot);
			const std::string axis = dot == std::string::npos ? std::string() : key.substr(dot);
			if (name == "linearUpperLimit" || name == "angularUpperLimit")
				continue;

			const bool limit = name == "linearLowerLimit" || name == "angularLowerLimit";
			const std::string upperKey = limit ? (name == "linearLowerLimit" ? "linearUpperLimit" : "angularUpperLimit") + axis : std::string();
			const bool used = limit ? isUsed(key) || isUsed(upperKey) : isUsed(key);
			if (!used && !allValues)
				continue;

			RangeSliders::Row row;
			row.key = key;
			row.range = SmpValueRange(key);
			row.tip = Descriptions::SmpValue(key) + "\n\n" + wxString::FromUTF8(key);
			row.targets = jointTargets(key);

			if (limit) {
				row.label = (name == "linearLowerLimit" ? _("Move limits") : _("Turn limits")) + " " + Descriptions::SmpLabel(key).AfterLast(' ');
				row.tip += ", " + wxString::FromUTF8(upperKey) + "\n" + _("A lower end above the upper end frees the axis.");
				const BodyPhysics::ValueRange upper = SmpValueRange(upperKey);
				row.range.min = std::min(row.range.min, upper.min);
				row.range.max = std::max(row.range.max, upper.max);
				row.highKey = upperKey;
				row.highTargets = jointTargets(upperKey);
				row.group = _("Limits");
			}
			else {
				row.label = Descriptions::SmpLabel(key);
				if (name == "linearStiffness" || name == "angularStiffness" || name == "linearDamping" || name == "angularDamping")
					row.group = _("Springs");
				else
					row.group = _("Rest and bounce");
			}

			jointRows.push_back(std::move(row));
		}

		std::stable_sort(jointRows.begin(), jointRows.end(), [](const RangeSliders::Row& a, const RangeSliders::Row& b) {
			auto order = [](const wxString& group) { return group == _("Limits") ? 0 : group == _("Springs") ? 1 : 2; };
			return order(a.group) < order(b.group);
		});
	}

	boneSliders->SetRows(std::move(boneRows));
	jointSliders->SetRows(std::move(jointRows));

	Layout();
	FitInside();
	Thaw();
}

void SmpPanel::UpdateXmlControls() {
	const auto bones = scene->GetSelectedSmpBones();
	const auto xmls = PickedXmls();

	if (bones.empty()) {
		xmlLabel->SetLabel(_("(no bone picked: use the list above or click an orange bone)"));
		xmlLabel->SetToolTip(wxEmptyString);
	}
	else if (xmls.size() == 1) {
		const std::string& xml = xmls.front();
		const bool modified = scene->IsSmpXmlModified(xml);
		const wxString name = bones.size() > 1 ? wxString::Format(_("%zu bones of %s"), bones.size(), XmlFileName(xml)) : XmlFileName(xml);
		xmlLabel->SetLabel((modified ? "* " : "") + name);
		xmlLabel->SetToolTip(wxString::FromUTF8(xml) + "\n" + wxString::Format(_("Read from %s"), wxString::FromUTF8(scene->GetSmpXmlSource(xml))));
	}
	else {
		bool modified = false;
		wxString tip;
		for (auto& xml : xmls) {
			modified = modified || scene->IsSmpXmlModified(xml);
			tip += (tip.empty() ? "" : "\n") + wxString::FromUTF8(xml);
		}
		xmlLabel->SetLabel((modified ? "* " : "") + wxString::Format(_("%zu bones of %zu XMLs"), bones.size(), xmls.size()));
		xmlLabel->SetToolTip(tip);
	}
}

bool SmpPanel::SaveXmls() {
	const auto files = scene->GetSmpSaveFiles();
	if (files.empty()) {
		wxMessageBox(_("The SMP physics XMLs have no changes to save."), _("Save SMP XMLs"), wxOK | wxICON_INFORMATION, this);
		return true;
	}

	SaveTarget target = SaveTarget::Overwrite;
	if (!AskSaveTarget(this, _("Save SMP Physics XMLs"), files, scene->GetOverwriteFolder(), target))
		return false;

	std::string error;
	if (!scene->SaveSmpXmls(target, error)) {
		wxMessageBox(wxString::FromUTF8(error), _("HDT-SMP"), wxOK | wxICON_ERROR, this);
		return false;
	}

	UpdateXmlControls();
	return true;
}

void SmpPanel::SaveSelectedXmlAs() {
	const std::string xml = scene->GetSelectedSmpXml();
	if (xml.empty()) {
		wxMessageBox(_("Pick a bone of the XML first: in the list on the SMP page, or click an orange bone in the view (Show: Physics)."),
					 _("Save SMP XML As"),
					 wxOK | wxICON_INFORMATION,
					 this);
		return;
	}

	wxFileDialog dlg(this,
					 _("Save SMP Physics XML As"),
					 wxFileName(wxString::FromUTF8(scene->GetSmpXmlSource(xml))).GetPath(),
					 XmlFileName(xml),
					 _("HDT-SMP physics XML (*.xml)|*.xml|All files (*.*)|*.*"),
					 wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
	if (dlg.ShowModal() != wxID_OK)
		return;

	std::string error;
	if (!scene->SaveSmpXmlAs(xml, dlg.GetPath().ToUTF8().data(), error))
		wxMessageBox(wxString::FromUTF8(error), _("HDT-SMP"), wxOK | wxICON_ERROR, this);
}

void SmpPanel::RevertSelectedXml() {
	const std::string xml = scene->GetSelectedSmpXml();
	if (xml.empty() || !scene->IsSmpXmlModified(xml))
		return;

	if (wxMessageBox(wxString::Format(_("Throw away the changes to %s?"), XmlFileName(xml)), _("HDT-SMP"), wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION, this) != wxYES)
		return;

	wxBusyCursor busy;
	scene->RevertSmpXml(xml);
	SyncSmp();
}

bool SmpPanel::SaveOrDiscard() {
	const auto modified = scene->GetModifiedSmpXmls();
	if (modified.empty())
		return true;

	wxString names;
	for (auto& xml : modified)
		names += "\n" + wxString::FromUTF8(xml);

	const int answer = wxMessageBox(_("Save the changes to the SMP physics XMLs?") + names, _("HDT-SMP"), wxYES_NO | wxCANCEL | wxICON_QUESTION, this);
	if (answer == wxCANCEL)
		return false;
	if (answer == wxNO)
		return true;

	return SaveXmls();
}
