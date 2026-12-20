/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "OutfitPanel.h"
#include "BodyPhysicsApp.h"

#include <algorithm>
#include <cctype>

#include <wx/dataview.h>
#include <wx/tokenzr.h>

using namespace BodyPhysics;

namespace {
enum WornColumn { ColumnShow, ColumnSmp, ColumnCbpc, ColumnName };

std::string ToLowerCase(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return s;
}
}

OutfitPanel::OutfitPanel(wxWindow* parent, ActorScene* inScene)
	: wxPanel(parent, wxID_ANY)
	, scene(inScene) {
	wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);

	// BodySlide's projects
	wxStaticBoxSizer* projectBox = new wxStaticBoxSizer(wxVERTICAL, this, _("BodySlide Projects"));
	wxWindow* projectParent = projectBox->GetStaticBox();

	wxFlexGridSizer* filterGrid = new wxFlexGridSizer(2, FromDIP(4), FromDIP(6));
	filterGrid->AddGrowableCol(1);
	filterGrid->Add(new wxStaticText(projectParent, wxID_ANY, _("Group")), 0, wxALIGN_CENTER_VERTICAL);
	groupChoice = new wxChoice(projectParent, wxID_ANY);
	groupChoice->SetToolTip(_("BodySlide's groups, like its group filter."));
	filterGrid->Add(groupChoice, 1, wxEXPAND);
	filterGrid->Add(new wxStaticText(projectParent, wxID_ANY, _("Filter")), 0, wxALIGN_CENTER_VERTICAL);
	filterText = new wxTextCtrl(projectParent, wxID_ANY);
	filterText->SetHint(_("Part of the name"));
	filterGrid->Add(filterText, 1, wxEXPAND);
	projectBox->Add(filterGrid, 0, wxEXPAND | wxALL, 4);

	projectList = new wxListBox(projectParent, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(-1, 220)), wxArrayString(), wxLB_EXTENDED | wxLB_NEEDED_SB);
	projectList->SetToolTip(_("Double click a project, or choose some and click Wear, to put them on with the body's preset."));
	projectBox->Add(projectList, 1, wxEXPAND | wxLEFT | wxRIGHT, 4);

	wxButton* wearButton = new wxButton(projectParent, wxID_ANY, _("Wear"));
	wearButton->SetToolTip(_("Put the chosen projects on, shaped by the body's preset and weight like BodySlide builds them."));
	projectBox->Add(wearButton, 0, wxALIGN_RIGHT | wxALL, 4);
	sizer->Add(projectBox, 1, wxEXPAND | wxALL, 6);

	// What's worn
	wxStaticBoxSizer* wornBox = new wxStaticBoxSizer(wxVERTICAL, this, _("Worn"));
	wxWindow* wornParent = wornBox->GetStaticBox();

	wornList = new wxDataViewListCtrl(wornParent, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(-1, 160)), wxDV_ROW_LINES | wxDV_SINGLE);
	wornList->AppendToggleColumn(_("Show"), wxDATAVIEW_CELL_ACTIVATABLE, FromDIP(48));
	wornList->AppendToggleColumn(_("SMP"), wxDATAVIEW_CELL_ACTIVATABLE, FromDIP(42));
	wornList->AppendToggleColumn(_("CBPC"), wxDATAVIEW_CELL_ACTIVATABLE, FromDIP(46));
	wornList->AppendTextColumn(_("Outfit"), wxDATAVIEW_CELL_INERT, wxCOL_WIDTH_AUTOSIZE);
	wornList->SetToolTip(_("SMP: simulate the HDT-SMP physics XMLs the outfit links, while SMP simulates (above the view). "
						   "CBPC: let the CBPC simulation move the outfit's bones, while CBPC simulates. "
						   "Outfits marked [SMP] link HDT-SMP physics."));
	wornBox->Add(wornList, 1, wxEXPAND | wxALL, 4);

	wxBoxSizer* wornButtons = new wxBoxSizer(wxHORIZONTAL);
	wxButton* takeOffButton = new wxButton(wornParent, wxID_ANY, _("Take Off"));
	wxButton* takeOffAllButton = new wxButton(wornParent, wxID_ANY, _("Take Off All"));
	wornButtons->Add(takeOffButton, 0, wxRIGHT, 4);
	wornButtons->Add(takeOffAllButton, 0);
	wornBox->Add(wornButtons, 0, wxALL, 4);

	hideCoveredCheck = new wxCheckBox(wornParent, wxID_ANY, _("Hide the body parts the outfits cover"));
	hideCoveredCheck->SetValue(BodyPhysicsConfig.GetBoolValue("Outfits/HideCovered", true));
	hideCoveredCheck->SetToolTip(_("Like the game, an outfit in the body, hands, feet or hair slot (32, 33, 37, 31) takes the place of the body, "
								   "hands, feet or hair."));
	wornBox->Add(hideCoveredCheck, 0, wxALL, 4);
	sizer->Add(wornBox, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);

	SetSizer(sizer);

	groupChoice->Bind(wxEVT_CHOICE, &OutfitPanel::OnGroup, this);
	filterText->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { FillProjects(); });
	projectList->Bind(wxEVT_LISTBOX_DCLICK, [this](wxCommandEvent&) { WearSelected(); });
	wearButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { WearSelected(); });
	wornList->Bind(wxEVT_DATAVIEW_ITEM_VALUE_CHANGED, &OutfitPanel::OnWornValueChanged, this);
	takeOffButton->Bind(wxEVT_BUTTON, &OutfitPanel::OnTakeOff, this);
	takeOffAllButton->Bind(wxEVT_BUTTON, &OutfitPanel::OnTakeOffAll, this);
	hideCoveredCheck->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& event) {
		BodyPhysicsConfig.SetBoolValue("Outfits/HideCovered", event.IsChecked());
		scene->SetHideCoveredParts(event.IsChecked());
	});
}

std::string OutfitPanel::SexKey() const {
	return scene->IsFemale() ? "Female" : "Male";
}

void OutfitPanel::LoadSavedOutfits() {
	scene->SetHideCoveredParts(hideCoveredCheck->GetValue());

	FillGroups();
	FillProjects();

	// The actor was set up again, without outfits
	wxBusyCursor busy;
	wxStringTokenizer worn(wxString::FromUTF8(BodyPhysicsConfig["Outfits/" + SexKey() + "/Worn"]), "|");
	while (worn.HasMoreTokens()) {
		const std::string name = worn.GetNextToken().ToUTF8().data();
		if (!name.empty())
			scene->AddOutfit(name);
	}

	FillWorn();
}

void OutfitPanel::FillGroups() {
	groupNames = scene->GetProjectGroups();

	wxArrayString items;
	items.Add(_("(all projects)"));
	for (auto& name : groupNames)
		items.Add(wxString::FromUTF8(name));
	groupChoice->Set(items);

	// The group chosen last for the sex, or else the first group of the body
	std::string group = BodyPhysicsConfig["Outfits/" + SexKey() + "/Group"];
	auto it = std::find(groupNames.begin(), groupNames.end(), group);
	if (it == groupNames.end() && !BodyPhysicsConfig.Exists("Outfits/" + SexKey() + "/Group")) {
		const char* bodyGroup = scene->IsFemale() ? "3ba" : "himbo";
		it = std::find_if(groupNames.begin(), groupNames.end(), [bodyGroup](const std::string& name) { return ToLowerCase(name).find(bodyGroup) != std::string::npos; });
	}

	groupChoice->SetSelection(it == groupNames.end() ? 0 : static_cast<int>(it - groupNames.begin()) + 1);
}

void OutfitPanel::FillProjects() {
	const int groupIndex = groupChoice->GetSelection();
	const std::string group = groupIndex > 0 && static_cast<size_t>(groupIndex) <= groupNames.size() ? groupNames[groupIndex - 1] : std::string();

	projectNames = scene->GetProjects(group, filterText->GetValue().ToUTF8().data());

	wxArrayString items;
	for (auto& name : projectNames)
		items.Add(wxString::FromUTF8(name));

	projectList->Freeze();
	projectList->Set(items);
	projectList->Thaw();
}

void OutfitPanel::FillWorn() {
	wornList->DeleteAllItems();

	for (size_t i = 0; i < scene->GetOutfitCount(); i++) {
		const Part* outfit = scene->GetOutfit(i);

		wxVector<wxVariant> row;
		row.push_back(wxVariant(outfit->visible));
		row.push_back(wxVariant(outfit->smpWanted && outfit->hasSmpLinks));
		row.push_back(wxVariant(outfit->cbpcEnabled));
		row.push_back(wxVariant(wxString::FromUTF8(outfit->label) + (outfit->hasSmpLinks ? " [SMP]" : "")));
		wornList->AppendItem(row);
	}
}

void OutfitPanel::SaveWorn() {
	std::string worn;
	for (size_t i = 0; i < scene->GetOutfitCount(); i++) {
		if (!worn.empty())
			worn += "|";
		worn += scene->GetOutfit(i)->label;
	}

	BodyPhysicsConfig.SetValue("Outfits/" + SexKey() + "/Worn", worn);
}

void OutfitPanel::WearSelected() {
	wxArrayInt selections;
	projectList->GetSelections(selections);
	if (selections.empty())
		return;

	wxBusyCursor busy;
	for (int index : selections) {
		if (index < 0 || static_cast<size_t>(index) >= projectNames.size())
			continue;

		if (!scene->AddOutfit(projectNames[index]))
			wxMessageBox(wxString::Format(_("The project '%s' couldn't be loaded. The log says why."), wxString::FromUTF8(projectNames[index])),
						 _("Outfits"),
						 wxOK | wxICON_WARNING,
						 this);
	}

	FillWorn();
	SaveWorn();
}

void OutfitPanel::OnGroup(wxCommandEvent& WXUNUSED(event)) {
	const int groupIndex = groupChoice->GetSelection();
	BodyPhysicsConfig.SetValue("Outfits/" + SexKey() + "/Group", groupIndex > 0 && static_cast<size_t>(groupIndex) <= groupNames.size() ? groupNames[groupIndex - 1] : std::string());
	FillProjects();
}

void OutfitPanel::OnWornValueChanged(wxDataViewEvent& event) {
	const int row = wornList->ItemToRow(event.GetItem());
	if (row < 0 || static_cast<size_t>(row) >= scene->GetOutfitCount())
		return;

	const int column = event.GetColumn();
	if (column != ColumnShow && column != ColumnSmp && column != ColumnCbpc)
		return;

	const bool value = wornList->GetToggleValue(row, column);
	wxBusyCursor busy;

	if (column == ColumnShow) {
		scene->SetOutfitVisible(row, value);
	}
	else if (column == ColumnSmp) {
		if (value && !scene->GetOutfit(row)->hasSmpLinks) {
			// Nothing to simulate
			wornList->SetToggleValue(false, row, column);
			return;
		}
		scene->SetOutfitSmp(row, value);
	}
	else {
		scene->SetOutfitCbpc(row, value);
	}
}

void OutfitPanel::OnTakeOff(wxCommandEvent& WXUNUSED(event)) {
	const int row = wornList->GetSelectedRow();
	if (row == wxNOT_FOUND)
		return;

	scene->RemoveOutfit(row);
	FillWorn();
	SaveWorn();
}

void OutfitPanel::OnTakeOffAll(wxCommandEvent& WXUNUSED(event)) {
	while (scene->GetOutfitCount() > 0)
		scene->RemoveOutfit(scene->GetOutfitCount() - 1);

	FillWorn();
	SaveWorn();
}
