/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "ActorPanel.h"
#include "BodyPhysicsApp.h"
#include "SceneView.h"

#include <algorithm>

#include <wx/busyinfo.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/statline.h>

using namespace BodyPhysics;

namespace {
// Stands for High Poly Head's head in the head list and the settings
const std::string defaultHead = "<default head>";

wxString NoneItem() {
	return _("(none)");
}
}

ActorPanel::ActorPanel(wxWindow* parent, ActorScene* inScene, SceneView* inView)
	: wxScrolledWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL)
	, scene(inScene)
	, view(inView) {
	SetScrollRate(0, FromDIP(10));

	wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);

	// Actor
	wxStaticBoxSizer* actorBox = new wxStaticBoxSizer(wxVERTICAL, this, _("Actor"));
	wxWindow* actorParent = actorBox->GetStaticBox();

	const wxString sexChoices[2] = {_("Female (3BA)"), _("Male (HIMBO)")};
	sexRadio = new wxRadioBox(actorParent, wxID_ANY, _("Sex"), wxDefaultPosition, wxDefaultSize, 2, sexChoices, 2, wxRA_SPECIFY_COLS);
	sexRadio->SetToolTip(_("The body, skeleton and CBPC settings of a female or a male actor."));
	actorBox->Add(sexRadio, 0, wxEXPAND | wxALL, 4);

	wxFlexGridSizer* actorGrid = new wxFlexGridSizer(2, FromDIP(4), FromDIP(6));
	actorGrid->AddGrowableCol(1);
	actorGrid->Add(new wxStaticText(actorParent, wxID_ANY, _("Body")), 0, wxALIGN_CENTER_VERTICAL);
	bodyChoice = new wxChoice(actorParent, wxID_ANY);
	bodyChoice->SetToolTip(_("The BodySlide project of the body. The hands and feet that go with it are loaded too."));
	actorGrid->Add(bodyChoice, 1, wxEXPAND);
	actorGrid->Add(new wxStaticText(actorParent, wxID_ANY, _("Preset")), 0, wxALIGN_CENTER_VERTICAL);
	presetChoice = new wxChoice(actorParent, wxID_ANY);
	presetChoice->SetToolTip(_("The BodySlide preset the body is shaped with, from the presets BodySlide lists for it."));
	actorGrid->Add(presetChoice, 1, wxEXPAND);
	actorBox->Add(actorGrid, 0, wxEXPAND | wxALL, 4);
	sizer->Add(actorBox, 0, wxEXPAND | wxALL, 6);

	// Head
	wxStaticBoxSizer* headBox = new wxStaticBoxSizer(wxVERTICAL, this, _("Head"));
	wxWindow* headParent = headBox->GetStaticBox();
	wxBoxSizer* headRow = new wxBoxSizer(wxHORIZONTAL);
	headChoice = new wxChoice(headParent, wxID_ANY);
	headChoice->SetToolTip(_("The head meshes RaceMenu saved in SKSE\\Plugins\\CharGen."));
	wxButton* headBrowse = new wxButton(headParent, wxID_ANY, _("Browse..."), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
	headBrowse->SetToolTip(_("Load another head mesh."));
	headRow->Add(headChoice, 1, wxALIGN_CENTER_VERTICAL);
	headRow->Add(headBrowse, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
	headBox->Add(headRow, 0, wxEXPAND | wxALL, 4);
	hideHeadHairCheck = new wxCheckBox(headParent, wxID_ANY, _("Leave out the hair saved with the head"));
	hideHeadHairCheck->SetToolTip(_("RaceMenu saves the hair the character wears with the head, without its physics. Leave it out to wear the hair chosen below instead."));
	headBox->Add(hideHeadHairCheck, 0, wxALL, 4);
	sizer->Add(headBox, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);

	// Hair
	wxStaticBoxSizer* hairBox = new wxStaticBoxSizer(wxVERTICAL, this, _("Hair"));
	wxWindow* hairParent = hairBox->GetStaticBox();
	wxBoxSizer* hairRow = new wxBoxSizer(wxHORIZONTAL);
	hairChoice = new wxChoice(hairParent, wxID_ANY);
	hairChoice->SetToolTip(_("The hair meshes with HDT-SMP physics in the game's hair folder (meshes\\actors\\character\\character assets\\hair)."));
	wxButton* hairBrowse = new wxButton(hairParent, wxID_ANY, _("Browse..."), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
	hairBrowse->SetToolTip(_("Load another hair mesh, from anywhere."));
	hairRow->Add(hairChoice, 1, wxALIGN_CENTER_VERTICAL);
	hairRow->Add(hairBrowse, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
	hairBox->Add(hairRow, 0, wxEXPAND | wxALL, 4);
	smpInfo = new wxStaticText(hairParent, wxID_ANY, wxEmptyString);
	hairBox->Add(smpInfo, 0, wxEXPAND | wxALL, 4);
	wxButton* rescanButton = new wxButton(hairParent, wxID_ANY, _("Rescan Heads and Hair"));
	rescanButton->SetToolTip(_("Look for head and hair meshes again, after adding some in the game data."));
	hairBox->Add(rescanButton, 0, wxALL, 4);
	sizer->Add(hairBox, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);

	wxStaticText* help = new wxStaticText(this,
										  wxID_ANY,
										  _("Right drag to turn the view, left drag to move it, wheel to zoom. T, W and L switch textures, wireframe "
											"and lighting. The view's Show list picks what's drawn over the meshes, and its boxes which meshes are shown."));
	help->Wrap(FromDIP(330));
	sizer->Add(help, 0, wxEXPAND | wxALL, 8);

	SetSizer(sizer);
	FitInside();

	sexRadio->Bind(wxEVT_RADIOBOX, &ActorPanel::OnSex, this);
	bodyChoice->Bind(wxEVT_CHOICE, &ActorPanel::OnBody, this);
	presetChoice->Bind(wxEVT_CHOICE, &ActorPanel::OnPreset, this);
	headChoice->Bind(wxEVT_CHOICE, &ActorPanel::OnHead, this);
	headBrowse->Bind(wxEVT_BUTTON, &ActorPanel::OnHeadBrowse, this);
	hideHeadHairCheck->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& event) {
		scene->SetHideHeadHair(event.IsChecked());
		BodyPhysicsConfig.SetBoolValue("Actor/HideHeadHair", event.IsChecked());
	});
	hairChoice->Bind(wxEVT_CHOICE, &ActorPanel::OnHair, this);
	hairBrowse->Bind(wxEVT_BUTTON, &ActorPanel::OnHairBrowse, this);
	rescanButton->Bind(wxEVT_BUTTON, &ActorPanel::OnRescan, this);
}

std::string ActorPanel::SexKey() const {
	return scene->IsFemale() ? "Female" : "Male";
}

void ActorPanel::LoadSavedActor() {
	const bool male = BodyPhysicsConfig["Actor/Sex"] == "Male";
	sexRadio->SetSelection(male ? 1 : 0);

	hideHeadHairCheck->SetValue(BodyPhysicsConfig.GetBoolValue("Actor/HideHeadHair", true));
	scene->SetHideHeadHair(hideHeadHairCheck->GetValue());

	const int weight = std::clamp(BodyPhysicsConfig.GetIntValue("Actor/Weight", 100), 0, 100);
	view->SetWeight(weight);
	scene->SetWeight(weight);

	ApplySex(male ? Sex::Male : Sex::Female);
}

void ActorPanel::ApplySex(Sex sex) {
	wxBusyCursor busy;
	wxBusyInfo info(_("Loading the actor..."), wxGetTopLevelParent(this));

	BodyPhysicsConfig.SetValue("Actor/Sex", sex == Sex::Male ? "Male" : "Female");
	scene->SetSex(sex);

	scene->SetPendingPreset(BodyPhysicsConfig["Actor/" + SexKey() + "/Preset"]);
	FillBodies();
	FillPresets();
	const std::string headKey = "Actor/" + SexKey() + "/Head";
	FillHeads(BodyPhysicsConfig.Exists(headKey) ? BodyPhysicsConfig[headKey] : defaultHead);
	LoadHead(headFiles[std::max(headChoice->GetSelection(), 0)]);
	FillHairs(BodyPhysicsConfig["Actor/" + SexKey() + "/Hair"]);
	LoadHair(hairFiles[std::max(hairChoice->GetSelection(), 0)]);


	SyncSmp();

	if (onSexChanged)
		onSexChanged();
}

void ActorPanel::FillBodies() {
	bodyNames = scene->GetBodyChoices(scene->GetSex());

	wxArrayString items;
	for (auto& name : bodyNames)
		items.Add(wxString::FromUTF8(name));

	bodyChoice->Set(items);
	bodyChoice->Enable(!bodyNames.empty());

	if (bodyNames.empty()) {
		wxLogWarning("BodySlide has no %s body project.", scene->IsFemale() ? "3BA" : "HIMBO");
		return;
	}

	std::string body = BodyPhysicsConfig["Actor/" + SexKey() + "/Body"];
	if (std::find(bodyNames.begin(), bodyNames.end(), body) == bodyNames.end())
		body = scene->GetDefaultBody(scene->GetSex());

	bodyChoice->SetSelection(static_cast<int>(std::find(bodyNames.begin(), bodyNames.end(), body) - bodyNames.begin()));
	scene->LoadBody(body);
}

void ActorPanel::FillPresets() {
	presetNames = scene->GetPresetNames();

	wxArrayString items;
	items.Add(_("(slider defaults)"));
	for (auto& name : presetNames)
		items.Add(wxString::FromUTF8(name));

	presetChoice->Set(items);

	auto it = std::find(presetNames.begin(), presetNames.end(), scene->GetPreset());
	presetChoice->SetSelection(it == presetNames.end() ? 0 : static_cast<int>(it - presetNames.begin()) + 1);
}

void ActorPanel::FillHeads(const std::string& select) {
	// High Poly Head's head first, so there's a head without a RaceMenu one, then none
	headFiles = {defaultHead, std::string()};

	wxArrayString items;
	items.Add(_("(default head)"));
	items.Add(NoneItem());

	const std::string folder = scene->GetHeadFolder();
	for (auto& head : scene->FindHeads()) {
		headFiles.push_back(folder + "\\" + head);
		items.Add(wxString::FromUTF8(head));
	}

	// A head loaded from elsewhere stays listed
	if (!select.empty() && select != defaultHead && std::find(headFiles.begin(), headFiles.end(), select) == headFiles.end() &&
		wxFileExists(wxString::FromUTF8(select))) {
		headFiles.push_back(select);
		items.Add(wxFileName(wxString::FromUTF8(select)).GetFullName());
	}

	headChoice->Set(items);
	auto it = std::find(headFiles.begin(), headFiles.end(), select);
	headChoice->SetSelection(it == headFiles.end() ? 0 : static_cast<int>(it - headFiles.begin()));
}

void ActorPanel::FillHairs(const std::string& select) {
	hairFiles.assign(1, std::string());

	wxArrayString items;
	items.Add(NoneItem());

	const std::string folder = scene->GetHairFolder();
	for (auto& hair : scene->FindSmpHairs()) {
		hairFiles.push_back(folder + "\\" + hair);
		items.Add(wxString::FromUTF8(hair));
	}

	if (!select.empty() && std::find(hairFiles.begin(), hairFiles.end(), select) == hairFiles.end() && wxFileExists(wxString::FromUTF8(select))) {
		hairFiles.push_back(select);
		items.Add(wxFileName(wxString::FromUTF8(select)).GetFullName());
	}

	hairChoice->Set(items);
	auto it = std::find(hairFiles.begin(), hairFiles.end(), select);
	hairChoice->SetSelection(it == hairFiles.end() ? 0 : static_cast<int>(it - hairFiles.begin()));
}

void ActorPanel::LoadHead(const std::string& filePath) {
	wxBusyCursor busy;

	std::string file = filePath;
	if (file == defaultHead) {
		file = scene->GetDefaultHeadPath();
		if (file.empty())
			wxLogWarning("Neither High Poly Head's nor the game's head was found.");
	}

	// A file that doesn't load isn't remembered, to be tried at every start
	if (scene->LoadHead(file) || file.empty())
		BodyPhysicsConfig.SetValue("Actor/" + SexKey() + "/Head", filePath);
	else
		wxMessageBox(wxString::Format(_("The head couldn't be loaded:\n%s"), wxString::FromUTF8(file)), _("Head"), wxOK | wxICON_WARNING, this);
}

void ActorPanel::LoadHair(const std::string& filePath) {
	wxBusyCursor busy;
	if (scene->LoadHair(filePath) || filePath.empty())
		BodyPhysicsConfig.SetValue("Actor/" + SexKey() + "/Hair", filePath);
	else
		wxMessageBox(wxString::Format(_("The hair couldn't be loaded:\n%s"), wxString::FromUTF8(filePath)), _("Hair"), wxOK | wxICON_WARNING, this);
	SyncSmp();
}

void ActorPanel::SyncSmp() {
	const Part* hair = scene->GetPart(PartKind::Hair);

	wxString text;
	if (hair && !hair->hasSmpLinks)
		text = _("This hair has no HDT-SMP physics.");
	else if (hair)
		text = scene->IsSmpEnabled() ? _("Its physics runs on the SMP page.") : _("Its physics is off on the SMP page.");

	smpInfo->SetLabel(text);
	Layout();
}

void ActorPanel::OnSex(wxCommandEvent& WXUNUSED(event)) {
	const Sex sex = sexRadio->GetSelection() == 1 ? Sex::Male : Sex::Female;
	if (sex == scene->GetSex())
		return;
	if (onSexChanging && !onSexChanging()) {
		sexRadio->SetSelection(scene->GetSex() == Sex::Male ? 1 : 0);
		return;
	}
	ApplySex(sex);
}

void ActorPanel::OnBody(wxCommandEvent& WXUNUSED(event)) {
	const int index = bodyChoice->GetSelection();
	if (index < 0 || static_cast<size_t>(index) >= bodyNames.size())
		return;

	wxBusyCursor busy;
	BodyPhysicsConfig.SetValue("Actor/" + SexKey() + "/Body", bodyNames[index]);
	scene->LoadBody(bodyNames[index]);
	FillPresets();
}

void ActorPanel::OnPreset(wxCommandEvent& WXUNUSED(event)) {
	const int index = presetChoice->GetSelection();
	const std::string presetName = index > 0 && static_cast<size_t>(index) <= presetNames.size() ? presetNames[index - 1] : std::string();

	wxBusyCursor busy;
	BodyPhysicsConfig.SetValue("Actor/" + SexKey() + "/Preset", presetName);
	scene->SetPreset(presetName);
}

void ActorPanel::OnHead(wxCommandEvent& WXUNUSED(event)) {
	const int index = headChoice->GetSelection();
	if (index >= 0 && static_cast<size_t>(index) < headFiles.size())
		LoadHead(headFiles[index]);
}

void ActorPanel::OnHeadBrowse(wxCommandEvent& WXUNUSED(event)) {
	wxFileDialog dlg(this, _("Load Head Mesh"), wxString::FromUTF8(scene->GetHeadFolder()), wxEmptyString, _("Meshes (*.nif)|*.nif"), wxFD_OPEN | wxFD_FILE_MUST_EXIST);
	if (dlg.ShowModal() != wxID_OK)
		return;

	const std::string file = dlg.GetPath().ToUTF8().data();
	FillHeads(file);
	LoadHead(file);
}

void ActorPanel::OnHair(wxCommandEvent& WXUNUSED(event)) {
	const int index = hairChoice->GetSelection();
	if (index >= 0 && static_cast<size_t>(index) < hairFiles.size())
		LoadHair(hairFiles[index]);
}

void ActorPanel::OnHairBrowse(wxCommandEvent& WXUNUSED(event)) {
	wxFileDialog dlg(this, _("Load Hair Mesh"), wxString::FromUTF8(scene->GetHairFolder()), wxEmptyString, _("Meshes (*.nif)|*.nif"), wxFD_OPEN | wxFD_FILE_MUST_EXIST);
	if (dlg.ShowModal() != wxID_OK)
		return;

	const std::string file = dlg.GetPath().ToUTF8().data();
	FillHairs(file);
	LoadHair(file);
}

void ActorPanel::OnRescan(wxCommandEvent& WXUNUSED(event)) {
	wxBusyCursor busy;

	const int head = headChoice->GetSelection();
	const int hair = hairChoice->GetSelection();
	FillHeads(head >= 0 && static_cast<size_t>(head) < headFiles.size() ? headFiles[head] : std::string());
	FillHairs(hair >= 0 && static_cast<size_t>(hair) < hairFiles.size() ? hairFiles[hair] : std::string());
}

void ActorPanel::SyncBody() {
	const std::string body = scene->GetBodySet();
	auto it = std::find(bodyNames.begin(), bodyNames.end(), body);
	if (it == bodyNames.end())
		return;

	bodyChoice->SetSelection(static_cast<int>(it - bodyNames.begin()));
	BodyPhysicsConfig.SetValue("Actor/" + SexKey() + "/Body", body);
	FillPresets();
}
