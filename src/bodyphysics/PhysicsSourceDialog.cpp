/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "PhysicsSourceDialog.h"
#include "ActorScene.h"
#include "BodyPhysicsApp.h"

#include <wx/dirdlg.h>
#include <wx/filedlg.h>
#include <wx/filename.h>

using namespace BodyPhysics;

/* LastPhysics */

LastPhysics LastPhysics::Read() {
	LastPhysics last;
	last.cbpc = BodyPhysicsConfig["Physics/LastCbpc"];
	last.collision = BodyPhysicsConfig["Physics/LastCollision"];
	last.smp = BodyPhysicsConfig["Physics/LastSmp"];
	last.none = BodyPhysicsConfig.GetBoolValue("Physics/LastNone");
	return last;
}

void LastPhysics::Write() const {
	BodyPhysicsConfig.SetValue("Physics/LastCbpc", cbpc);
	BodyPhysicsConfig.SetValue("Physics/LastCollision", collision);
	BodyPhysicsConfig.SetValue("Physics/LastSmp", smp);
	BodyPhysicsConfig.SetBoolValue("Physics/LastNone", none);
}

std::string LastPhysics::Describe() const {
	if (none)
		return _("No physics.").ToUTF8().data();
	if (IsLoadOrder())
		return _("The load order's physics.").ToUTF8().data();

	std::string text;
	auto add = [&text](const wxString& label, const std::string& path) {
		if (path.empty())
			return;
		if (!text.empty())
			text += "\n";
		text += (label + ": ").ToUTF8().data() + path;
	};
	add(_("CBPC"), cbpc);
	add(_("CBPC collisions"), collision);
	add(_("SMP"), smp);
	return text;
}

/* PhysicsSourceDialog */

PhysicsSourceDialog::PhysicsSourceDialog(wxWindow* parent, const std::string& dataFolder)
	: wxDialog(parent, wxID_ANY, _("Physics to Load"), wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER) {
	wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);
	const int wrap = FromDIP(520);

	wxStaticText* intro = new wxStaticText(this,
										   wxID_ANY,
										   _("The skeleton, the body, the head, the hair and the outfits load as always. Which CBPC, SMP and Softbody physics "
											 "should they get?"));
	intro->Wrap(wrap);
	sizer->Add(intro, 0, wxALL, 12);

	// The load order
	loadOrderRadio = new wxRadioButton(this, wxID_ANY, _("The load order's physics"), wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
	sizer->Add(loadOrderRadio, 0, wxLEFT | wxRIGHT, 12);
	wxStaticText* loadOrderText = new wxStaticText(this,
												   wxID_ANY,
												   wxString::Format(_("The CBPC configs and physics XMLs the game reads, as Mod Organizer shows them in:\n%s"),
																	wxString::FromUTF8(dataFolder)));
	loadOrderText->Wrap(wrap - FromDIP(24));
	loadOrderText->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
	sizer->Add(loadOrderText, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12) + FromDIP(20));

	// A preset
	presetRadio = new wxRadioButton(this, wxID_ANY, _("A preset: one folder or one file, which is what gets edited and saved"));
	sizer->Add(presetRadio, 0, wxLEFT | wxRIGHT, 12);
	wxBoxSizer* pathRow = new wxBoxSizer(wxHORIZONTAL);
	pathText = new wxTextCtrl(this, wxID_ANY, wxString::FromUTF8(BodyPhysicsConfig["Physics/LastPresetPath"]));
	pathText->SetToolTip(_("A preset mod's folder (its SKSE\\Plugins and meshes are looked into), a folder of CBPC files or XMLs, or one CBPConfig, "
						   "CBPCollisionConfig or physics XML file."));
	wxButton* folderButton = new wxButton(this, wxID_ANY, _("Folder..."), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
	wxButton* fileButton = new wxButton(this, wxID_ANY, _("File..."), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
	libraryButton = new wxButton(this, wxID_ANY, _("Library..."), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
	libraryButton->SetToolTip(_("The body physics presets of the mods installed in Mod Organizer, enabled or not."));
	pathRow->Add(pathText, 1, wxALIGN_CENTER_VERTICAL);
	pathRow->Add(folderButton, 0, wxLEFT | wxALIGN_CENTER_VERTICAL, 4);
	pathRow->Add(fileButton, 0, wxLEFT | wxALIGN_CENTER_VERTICAL, 4);
	pathRow->Add(libraryButton, 0, wxLEFT | wxALIGN_CENTER_VERTICAL, 4);
	sizer->Add(pathRow, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(12) + FromDIP(20));
	contentsText = new wxStaticText(this, wxID_ANY, wxEmptyString);
	contentsText->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
	sizer->Add(contentsText, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(12) + FromDIP(20));
	wxStaticText* gapText = new wxStaticText(this, wxID_ANY, _("What the preset doesn't have comes from the load order, and is marked so."));
	gapText->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
	sizer->Add(gapText, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12) + FromDIP(20));

	// The last one
	const LastPhysics last = LastPhysics::Read();
	lastRadio = new wxRadioButton(this, wxID_ANY, _("What was loaded last time"));
	sizer->Add(lastRadio, 0, wxLEFT | wxRIGHT, 12);
	wxStaticText* lastText = new wxStaticText(this, wxID_ANY, wxString::FromUTF8(last.Describe()));
	lastText->Wrap(wrap - FromDIP(24));
	lastText->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
	sizer->Add(lastText, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12) + FromDIP(20));

	noneRadio = new wxRadioButton(this, wxID_ANY, _("No physics for now: the File menu's CBPC, SMP and Softbody items load some later"));
	sizer->Add(noneRadio, 0, wxLEFT | wxRIGHT | wxBOTTOM, 12);

	askCheck = new wxCheckBox(this, wxID_ANY, _("Ask every time the program starts (else what was loaded last time loads)"));
	askCheck->SetValue(BodyPhysicsConfig.GetBoolValue("Physics/AskAtStart", true));
	sizer->Add(askCheck, 0, wxLEFT | wxRIGHT, 12);

	sizer->Add(CreateSeparatedButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxALL, 12);
	SetSizerAndFit(sizer);
	SetMinSize(GetSize());

	// What was chosen last time is offered first
	const std::string lastKind = BodyPhysicsConfig["Physics/LastChoice"];
	if (lastKind == "Preset" && !pathText->IsEmpty())
		presetRadio->SetValue(true);
	else if (lastKind == "Last")
		lastRadio->SetValue(true);
	else if (lastKind == "None")
		noneRadio->SetValue(true);
	else
		loadOrderRadio->SetValue(true);

	folderButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Browse(true); });
	fileButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Browse(false); });
	libraryButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
		if (!pickFromLibrary)
			return;
		const std::string picked = pickFromLibrary(this);
		if (picked.empty())
			return;
		pathText->ChangeValue(wxString::FromUTF8(picked));
		presetRadio->SetValue(true);
		DescribePath();
	});
	// Describing a folder looks through it, so not on every key: once the typing has paused
	describeTimer.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { DescribePath(); });
	pathText->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
		presetRadio->SetValue(true);
		describeTimer.StartOnce(600);
	});
	Bind(wxEVT_BUTTON, [this](wxCommandEvent& event) {
		// A preset that has nothing to load isn't taken
		if (event.GetId() == wxID_OK && presetRadio->GetValue() && ActorScene::DescribePreset(pathText->GetValue().ToUTF8().data()).IsEmpty()) {
			wxMessageBox(_("The preset has no CBPC files and no physics XMLs. Choose another folder or file."), _("Physics to Load"), wxOK | wxICON_WARNING, this);
			return;
		}
		event.Skip();
	});

	DescribePath();
}

void PhysicsSourceDialog::Browse(bool folder) {
	const wxString current = pathText->GetValue();
	wxString start = current;
	if (!folder || !wxDirExists(start))
		start = wxFileName(current).GetPath();
	if (start.empty())
		start = wxGetApp().FindMo2ModsFolder();

	wxString chosen;
	if (folder) {
		wxDirDialog dlg(this, _("Choose the preset's folder: a mod's folder, or a folder of CBPC files or physics XMLs"), start, wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
		if (dlg.ShowModal() != wxID_OK)
			return;
		chosen = dlg.GetPath();
	}
	else {
		wxFileDialog dlg(this,
						 _("Choose the preset's file"),
						 start,
						 wxEmptyString,
						 _("Physics files (CBP*.txt;CBP*.ini;*.xml)|CBP*.txt;CBP*.ini;*.xml|CBPC files (CBP*.txt;CBP*.ini)|CBP*.txt;CBP*.ini|Physics XMLs (*.xml)|*.xml"),
						 wxFD_OPEN | wxFD_FILE_MUST_EXIST);
		if (dlg.ShowModal() != wxID_OK)
			return;
		chosen = dlg.GetPath();
	}

	pathText->ChangeValue(chosen);
	presetRadio->SetValue(true);
	DescribePath();
}

void PhysicsSourceDialog::DescribePath() {
	describeTimer.Stop();
	wxBusyCursor busy;
	const std::string path = pathText->GetValue().ToUTF8().data();
	wxString text;
	if (path.empty()) {
		text = _("No folder or file chosen.");
	}
	else {
		const ActorScene::PresetContents contents = ActorScene::DescribePreset(path);
		if (contents.IsEmpty()) {
			text = _("Nothing to load there: no CBPC files and no physics XMLs.");
		}
		else {
			wxArrayString parts;
			if (contents.cbpcFiles > 0 && !contents.cbpcPath.empty())
				parts.Add(wxString::Format(_("CBPC: %zu files"), contents.cbpcFiles));
			if (!contents.collisionFile.empty())
				parts.Add(_("CBPC collisions"));
			if (contents.smpXmls > 0)
				parts.Add(wxString::Format(contents.softbody ? _("SMP: %zu XMLs (Softbody)") : _("SMP: %zu XMLs"), contents.smpXmls));
			wxString joined;
			for (auto& part : parts)
				joined += (joined.empty() ? "" : ", ") + part;
			text = wxString::Format(_("Has %s."), joined);
		}
	}
	contentsText->SetLabel(text);
	Layout();
}

PhysicsChoice PhysicsSourceDialog::GetChoice() const {
	PhysicsChoice choice;
	if (presetRadio->GetValue()) {
		choice.kind = PhysicsChoice::Kind::Preset;
		choice.path = pathText->GetValue().ToUTF8().data();
	}
	else if (lastRadio->GetValue()) {
		choice.kind = PhysicsChoice::Kind::Last;
	}
	else if (noneRadio->GetValue()) {
		choice.kind = PhysicsChoice::Kind::None;
	}
	return choice;
}
