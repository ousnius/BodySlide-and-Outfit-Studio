/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "GenitalPanel.h"
#include "BodyPhysicsApp.h"

#include <algorithm>
#include <cmath>

using namespace BodyPhysics;

namespace {
std::string SavedKey(const ActorScene* scene) {
	return std::string("Actor/") + (scene->IsFemale() ? "Female" : "Male") + "/Genitals";
}

std::vector<GenitalPanel*>& Panels() {
	static std::vector<GenitalPanel*> panels;
	return panels;
}
}

GenitalPanel::GenitalPanel(wxWindow* parent, ActorScene* inScene)
	: wxPanel(parent, wxID_ANY)
	, scene(inScene) {
	Panels().push_back(this);

	wxBoxSizer* column = new wxBoxSizer(wxVERTICAL);
	wxBoxSizer* sizer = new wxBoxSizer(wxHORIZONTAL);
	sizer->Add(new wxStaticText(this, wxID_ANY, _("Genitals")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
	choice = new wxChoice(this, wxID_ANY);
	choice->SetToolTip(_("A part of the body, with its own physics: the BodySlide genital projects (TNG, TRX, futanari addons) and the SOS and TNG "
						 "meshes of the load order."));
	sizer->Add(choice, 1, wxALIGN_CENTER_VERTICAL);
	column->Add(sizer, 0, wxEXPAND);

	// Shown while a mesh worn has the genital bones
	poseRow = new wxBoxSizer(wxHORIZONTAL);
	poseRow->Add(new wxStaticText(this, wxID_ANY, _("Erection")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
	erectionSlider = new wxSlider(this, wxID_ANY, 100, 0, 100);
	erectionSlider->SetToolTip(_("0 is soft, 100 erect, like SOS and TNG pose it."));
	poseRow->Add(erectionSlider, 1, wxALIGN_CENTER_VERTICAL);
	erectionText = new wxStaticText(this, wxID_ANY, "100", wxDefaultPosition, FromDIP(wxSize(28, -1)));
	poseRow->Add(erectionText, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
	poseRow->Add(new wxStaticText(this, wxID_ANY, _("Angle")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
	angleSlider = new wxSlider(this, wxID_ANY, 0, -9, 9);
	angleSlider->SetToolTip(_("Down (-9) to up (9), like the SOS and TNG bend keys."));
	poseRow->Add(angleSlider, 1, wxALIGN_CENTER_VERTICAL);
	angleText = new wxStaticText(this, wxID_ANY, "0", wxDefaultPosition, FromDIP(wxSize(20, -1)));
	poseRow->Add(angleText, 0, wxALIGN_CENTER_VERTICAL);
	column->Add(poseRow, 0, wxEXPAND | wxTOP, 4);
	SetSizer(column);

	auto applyPose = [this](wxCommandEvent&) {
		if (!syncing)
			scene->SetGenitalPose(static_cast<float>(erectionSlider->GetValue()), static_cast<float>(angleSlider->GetValue()));
	};
	erectionSlider->Bind(wxEVT_SLIDER, applyPose);
	angleSlider->Bind(wxEVT_SLIDER, applyPose);

	choice->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
		if (syncing)
			return;
		const int selection = choice->GetSelection();
		const std::string id = selection > 0 && static_cast<size_t>(selection) <= ids.size() ? ids[static_cast<size_t>(selection) - 1] : std::string();
		wxBusyCursor busy;
		if (!scene->SetGenitals(id))
			wxMessageBox(_("The genitals couldn't be loaded; the log says why."), _("Genitals"), wxOK | wxICON_WARNING, this);
		BodyPhysicsConfig.SetValue(SavedKey(scene), scene->GetGenitals());
		Sync();
	});
}

GenitalPanel::~GenitalPanel() {
	auto& panels = Panels();
	panels.erase(std::remove(panels.begin(), panels.end(), this), panels.end());
}

void GenitalPanel::SyncAll() {
	for (GenitalPanel* panel : Panels())
		panel->Sync();
}

void GenitalPanel::Sync() {
	const auto choices = scene->GetGenitalChoices();
	std::vector<std::string> newIds;
	wxArrayString items;
	items.Add(_("(none)"));
	for (auto& c : choices) {
		newIds.push_back(c.id);
		items.Add(wxString::FromUTF8(c.label));
	}

	syncing = true;
	if (newIds != ids || choice->GetCount() != items.size()) {
		ids = newIds;
		choice->Set(items);
	}
	auto it = std::find(ids.begin(), ids.end(), scene->GetGenitals());
	choice->SetSelection(it == ids.end() ? 0 : static_cast<int>(it - ids.begin()) + 1);

	const int erection = static_cast<int>(std::lround(scene->GetGenitalErection()));
	const int angle = static_cast<int>(std::lround(scene->GetGenitalAngle()));
	erectionSlider->SetValue(erection);
	angleSlider->SetValue(angle);
	erectionText->SetLabel(wxString::Format("%d", erection));
	angleText->SetLabel(wxString::Format("%d", angle));
	syncing = false;

	const bool posable = scene->HasGenitalBones();
	if (GetSizer()->IsShown(poseRow) != posable) {
		GetSizer()->Show(poseRow, posable, true);
		if (wxWindow* parent = GetParent()) {
			parent->Layout();
			if (wxWindow* top = wxGetTopLevelParent(this))
				top->Layout();
		}
	}
}

void GenitalPanel::LoadSaved(ActorScene* scene) {
	const std::string saved = BodyPhysicsConfig[SavedKey(scene)];
	if (!saved.empty())
		scene->SetGenitals(saved);
}
