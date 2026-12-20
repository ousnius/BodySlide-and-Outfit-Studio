/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "SaveDialog.h"
#include "BodyPhysicsApp.h"

#include <wx/filename.h>

using namespace BodyPhysics;

bool AskSaveTarget(wxWindow* parent, const wxString& title, const std::vector<SaveFile>& files, const std::string& overwriteFolder, SaveTarget& target, bool* aio) {
	wxDialog dlg(parent, wxID_ANY, title, wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
	wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);

	// What's written, and from where
	wxStaticText* intro = new wxStaticText(&dlg, wxID_ANY, files.size() == 1 ? _("This file is written:") : wxString::Format(_("These %zu files are written:"), files.size()));
	sizer->Add(intro, 0, wxLEFT | wxRIGHT | wxTOP, 10);

	wxArrayString items;
	for (auto& file : files) {
		wxString item = wxString::FromUTF8(file.relPath);
		if (file.inPreset)
			item += "   " + wxString::Format(_("(the preset's file, saved where it is: %s)"), wxString::FromUTF8(file.originalPath));
		else if (file.originalPath.empty())
			item += "   " + _("(new)");
		else
			item += "   " + wxString::Format(_("(read from %s)"), wxString::FromUTF8(file.originalPath));
		items.Add(item);
	}
	wxListBox* list = new wxListBox(&dlg, wxID_ANY, wxDefaultPosition, dlg.FromDIP(wxSize(640, std::min(60 + 18 * static_cast<int>(files.size()), 200))), items);
	sizer->Add(list, 1, wxEXPAND | wxALL, 10);

	const bool hasOverwrite = !overwriteFolder.empty();
	wxRadioButton* originalRadio = new wxRadioButton(&dlg, wxID_ANY, _("Overwrite the original files"), wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
	wxStaticText* originalNote = new wxStaticText(&dlg, wxID_ANY, _("Changes the files where they were read, inside the mods they came from. New files go into the game's Data folder."));
	originalNote->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
	wxRadioButton* overwriteRadio = new wxRadioButton(&dlg, wxID_ANY, _("Save to Mod Organizer's overwrite folder"));
	wxStaticText* overwriteNote = new wxStaticText(&dlg,
												   wxID_ANY,
												   hasOverwrite ? wxString::Format(_("Into %s at the same paths. They win over the mods, whose files stay as their authors made them."),
																				   wxString::FromUTF8(overwriteFolder))
																: _("No Mod Organizer instance was found for BodyPhysics, so there's no overwrite folder."));
	overwriteNote->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
	overwriteRadio->Enable(hasOverwrite);

	const bool savedOverwrite = BodyPhysicsConfig["Saves/Target"] != "Original";
	if (hasOverwrite && savedOverwrite)
		overwriteRadio->SetValue(true);
	else
		originalRadio->SetValue(true);

	sizer->Add(originalRadio, 0, wxLEFT | wxRIGHT, 10);
	sizer->Add(originalNote, 0, wxLEFT | wxRIGHT | wxBOTTOM, 10);
	sizer->Add(overwriteRadio, 0, wxLEFT | wxRIGHT, 10);
	sizer->Add(overwriteNote, 0, wxLEFT | wxRIGHT | wxBOTTOM, 10);
	originalNote->Wrap(dlg.FromDIP(620));
	overwriteNote->Wrap(dlg.FromDIP(620));

	wxCheckBox* aioCheck = nullptr;
	if (aio) {
		aioCheck = new wxCheckBox(&dlg, wxID_ANY, _("Instead, put all of the actor's physics and collisions into two AIO files of the preset folder"));
		aioCheck->SetToolTip(_("CBPConfig_zz_Preset_AIO_F.txt and CBPCollisionConfig_AIO_F.txt (M for men), in the preset folder or in the overwrite folder. "
							   "Its name makes CBPC read the physics file after every other, so its values win."));
		aioCheck->SetValue(*aio);
		sizer->Add(aioCheck, 0, wxLEFT | wxRIGHT | wxBOTTOM, 10);
	}

	sizer->Add(dlg.CreateSeparatedButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxALL, 10);
	if (wxWindow* ok = dlg.FindWindow(wxID_OK))
		static_cast<wxButton*>(ok)->SetLabel(_("Save"));

	dlg.SetSizerAndFit(sizer);
	dlg.CentreOnParent();

	if (dlg.ShowModal() != wxID_OK)
		return false;

	target = overwriteRadio->GetValue() ? SaveTarget::Overwrite : SaveTarget::Original;
	BodyPhysicsConfig.SetValue("Saves/Target", target == SaveTarget::Overwrite ? "Overwrite" : "Original");
	if (aio && aioCheck)
		*aio = aioCheck->GetValue();
	return true;
}
