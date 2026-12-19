/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "SoftbodyPanel.h"
#include "BodyPhysicsApp.h"

#include <wx/filedlg.h>
#include <wx/filename.h>

#include <algorithm>

using namespace BodyPhysics;

namespace {
constexpr int wrapWidth = 330;

wxString FileLabel(const std::string& path) {
	return wxFileName(wxString::FromUTF8(path)).GetFullName();
}
}

SoftbodyPanel::SoftbodyPanel(wxWindow* parent, ActorScene* inScene)
	: wxScrolledWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL)
	, scene(inScene) {
	SetScrollRate(0, FromDIP(10));
	wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);

	wxStaticText* help = new wxStaticText(this,
										  wxID_ANY,
										  _("GT Softbody's bodies carry their own SMP physics: the body's NIF links its XML (softbodyFix.xml, Ultra's "
											"softbodyUFix.xml), which moves its Soft_ bones. In the game its spell menu swaps the XML for another preset; "
											"here the preset chosen takes its place."));
	help->Wrap(FromDIP(wrapWidth));
	sizer->Add(help, 0, wxALL, 8);

	wxStaticBoxSizer* bodyBox = new wxStaticBoxSizer(wxVERTICAL, this, _("Softbody"));
	wxWindow* box = bodyBox->GetStaticBox();
	wxFlexGridSizer* grid = new wxFlexGridSizer(2, FromDIP(6), FromDIP(6));
	grid->AddGrowableCol(1);

	grid->Add(new wxStaticText(box, wxID_ANY, _("Body")), 0, wxALIGN_CENTER_VERTICAL);
	bodyChoice = new wxChoice(box, wxID_ANY);
	bodyChoice->SetToolTip(_("GT_Softbody is the body (femalebody), GT_SoftbodyUltra the SexLab nude suit with its own XML. Built with the preset of "
							 "the Actor page."));
	grid->Add(bodyChoice, 1, wxEXPAND);

	grid->Add(new wxStaticText(box, wxID_ANY, _("Preset")), 0, wxALIGN_CENTER_VERTICAL);
	presetChoice = new wxChoice(box, wxID_ANY);
	presetChoice->SetToolTip(_("The Softbody XML the body gets: its own (the load order's), or another of the load order's presets, or a file of your "
							   "own. The one chosen is what Save writes."));
	grid->Add(presetChoice, 1, wxEXPAND);

	grid->Add(new wxStaticText(box, wxID_ANY, _("Collision object")), 0, wxALIGN_CENTER_VERTICAL);
	objectChoice = new wxChoice(box, wxID_ANY);
	objectChoice->SetToolTip(_("GT Softbody's SMP collision objects, worn in slot 60 in the game (V, A, HV, HA, VA, HVA): extra collision meshes, which "
							   "take part while the body bounces with SMP (SMP page)."));
	grid->Add(objectChoice, 1, wxEXPAND);
	bodyBox->Add(grid, 0, wxEXPAND | wxALL, 4);

	noBodyText = new wxStaticText(box, wxID_ANY, _("No GT Softbody project was found in BodySlide's projects."));
	noBodyText->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
	bodyBox->Add(noBodyText, 0, wxALL, 4);

	// SMP's simulation is switched and reset above the view
	wxButton* bonesButton = new wxButton(box, wxID_ANY, _("Edit Bone Values..."), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
	bonesButton->SetToolTip(_("The SMP page on the Softbody XML: the mass, damping, inertia and the joints' limits and springs of its bones."));
	wxBoxSizer* row = new wxBoxSizer(wxHORIZONTAL);
	row->AddStretchSpacer();
	row->Add(bonesButton, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
	bodyBox->Add(row, 0, wxEXPAND | wxALL, 4);

	statusText = new wxStaticText(box, wxID_ANY, wxEmptyString);
	statusText->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
	bodyBox->Add(statusText, 0, wxEXPAND | wxALL, 4);
	sizer->Add(bodyBox, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);

	wxStaticText* breastNote = new wxStaticText(this,
												wxID_ANY,
												_("Softbody's Breast Physics Spell (slot 59) gives bodies under outfits the same XML in the game; the preview's "
												  "body has it without it."));
	breastNote->Wrap(FromDIP(wrapWidth));
	breastNote->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
	sizer->Add(breastNote, 0, wxALL, 8);

	SetSizer(sizer);
	FitInside();

	bodyChoice->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { OnBody(); });
	presetChoice->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { OnPreset(); });
	objectChoice->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { OnObject(); });
	bonesButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
		scene->SelectSoftbodyXml();
		if (onEditBones)
			onEditBones();
	});
}

void SoftbodyPanel::Sync() {
	syncing = true;

	// The bodies, with the one worn if it's one of them
	bodies = scene->IsFemale() ? scene->GetSoftbodyBodies() : std::vector<std::string>();
	wxArrayString bodyItems;
	bodyItems.Add(_("(not a Softbody body)"));
	for (auto& name : bodies)
		bodyItems.Add(wxString::FromUTF8(name));
	if (bodyChoice->GetStrings() != bodyItems)
		bodyChoice->Set(bodyItems);
	auto body = std::find(bodies.begin(), bodies.end(), scene->GetBodySet());
	bodyChoice->SetSelection(body == bodies.end() ? 0 : static_cast<int>(body - bodies.begin()) + 1);
	bodyChoice->Enable(!bodies.empty());
	noBodyText->Show(bodies.empty());

	// The presets: the body's own, the load order's others, the preset file chosen if it's another
	presets = scene->FindSoftbodyXmls();
	const std::string current = scene->GetSmpPreset();
	const bool currentIsFile = !current.empty() && wxFileExists(wxString::FromUTF8(current));
	if (currentIsFile && std::none_of(presets.begin(), presets.end(), [&current](const std::string& p) { return wxFileName(wxString::FromUTF8(p)).SameAs(wxFileName(wxString::FromUTF8(current))); }))
		presets.push_back(current);

	const std::string own = scene->GetSoftbodyXml();
	wxArrayString presetItems;
	presetItems.Add(own.empty() ? _("The body's own XML") : wxString::Format(_("The body's own (%s)"), FileLabel(own)));
	for (auto& path : presets)
		presetItems.Add(FileLabel(path));
	presetItems.Add(_("Other file..."));
	if (presetChoice->GetStrings() != presetItems)
		presetChoice->Set(presetItems);
	int selection = 0;
	if (currentIsFile)
		for (size_t i = 0; i < presets.size(); i++)
			if (wxFileName(wxString::FromUTF8(presets[i])).SameAs(wxFileName(wxString::FromUTF8(current))))
				selection = static_cast<int>(i) + 1;
	presetChoice->SetSelection(selection);
	presetChoice->Enable(scene->HasSoftbody() || body != bodies.end());

	// The collision objects, which are the SMP page's SMP object
	objects = scene->GetSoftbodyCollisionObjects();
	wxArrayString objectItems;
	objectItems.Add(_("(none)"));
	for (auto& name : objects)
		objectItems.Add(wxString::FromUTF8(name));
	if (objectChoice->GetStrings() != objectItems)
		objectChoice->Set(objectItems);
	auto object = std::find(objects.begin(), objects.end(), scene->GetSmpObject());
	objectChoice->SetSelection(object == objects.end() ? 0 : static_cast<int>(object - objects.begin()) + 1);
	objectChoice->Enable(!objects.empty());

	// What the body's physics is now, and where it comes from
	wxString status;
	if (!scene->HasSoftbody()) {
		status = _("The body shown has no Softbody XML.");
	}
	else {
		const std::string xml = scene->GetSoftbodyXml();
		const std::string source = scene->GetSmpXmlSource(xml);
		status = wxString::Format(_("In use: %s\nRead from %s: %s"),
								  wxString::FromUTF8(xml),
								  scene->IsSmpXmlFromPreset(xml) ? _("the preset") : _("the load order"),
								  wxString::FromUTF8(source));
		if (scene->IsSmpXmlModified(xml))
			status += _("\nChanged, not saved yet.");
		if (!scene->IsSmpRunning())
			status += scene->IsSmpEnabled() ? _("\nThe simulation has nothing to run.") : _("\nThe simulation is off (Simulate SMP, above the view).");
	}
	statusText->SetLabel(status);
	statusText->Wrap(FromDIP(wrapWidth));

	syncing = false;
	Layout();
	FitInside();
}

void SoftbodyPanel::OnBody() {
	if (syncing)
		return;
	const int selection = bodyChoice->GetSelection();
	if (selection <= 0 || static_cast<size_t>(selection) > bodies.size()) {
		Sync();
		return;
	}

	wxBusyCursor busy;
	scene->LoadBody(bodies[static_cast<size_t>(selection) - 1]);
	if (scene->onBodyChanged)
		scene->onBodyChanged();
	Sync();
}

void SoftbodyPanel::OnPreset() {
	if (syncing)
		return;

	const int selection = presetChoice->GetSelection();
	std::string path;
	if (selection == static_cast<int>(presetChoice->GetCount()) - 1) {
		wxFileDialog dlg(this, _("Choose a Softbody XML"), wxEmptyString, wxEmptyString, _("Softbody XMLs (softbody*.xml)|softbody*.xml|Physics XMLs (*.xml)|*.xml"), wxFD_OPEN | wxFD_FILE_MUST_EXIST);
		if (dlg.ShowModal() != wxID_OK) {
			Sync();
			return;
		}
		path = dlg.GetPath().ToUTF8().data();
	}
	else if (selection > 0 && static_cast<size_t>(selection) <= presets.size()) {
		path = presets[static_cast<size_t>(selection) - 1];
		// The body's own file is the load order
		const std::string own = scene->GetSoftbodyXml();
		if (!own.empty() && wxFileName(wxString::FromUTF8(path)).GetFullName().IsSameAs(wxFileName(wxString::FromUTF8(own)).GetFullName(), false))
			path.clear();
	}

	if (onPresetChosen)
		onPresetChosen(path);
	Sync();
}

void SoftbodyPanel::OnObject() {
	if (syncing)
		return;
	const int selection = objectChoice->GetSelection();
	const std::string name = selection > 0 && static_cast<size_t>(selection) <= objects.size() ? objects[static_cast<size_t>(selection) - 1] : std::string();

	wxBusyCursor busy;
	scene->SetSmpObject(name);
	BodyPhysicsConfig.SetValue("SMP/Female/Object", name);
	// The object only takes part while the body bounces with SMP
	if (!name.empty() && scene->GetBodyMode() != BodyMode::Smp) {
		scene->SetBodyMode(BodyMode::Smp);
		BodyPhysicsConfig.SetValue("SMP/Female/Mode", "SMP");
	}
	if (scene->onBodyChanged)
		scene->onBodyChanged();
	Sync();
}
