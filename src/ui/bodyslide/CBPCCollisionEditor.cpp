/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "CBPCCollisionEditor.h"
#include "PreviewPanel.h"
#include "bodyslide/BodySlideApp.h"
#include "files/CBPCollisionFile.h"

#include <algorithm>
#include <charconv>
#include <cmath>

#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/statline.h>

using namespace nifly;

extern ConfigurationManager BodySlideConfig;

namespace {
// Reads a number with a decimal point or comma, whatever the language of the application
bool ReadNumber(const wxString& text, float& value) {
	std::string s = text.ToStdString();
	s.erase(0, s.find_first_not_of(" \t"));
	s.erase(s.find_last_not_of(" \t") + 1);
	std::replace(s.begin(), s.end(), ',', '.');
	if (!s.empty() && s[0] == '+')
		s.erase(0, 1);
	if (s.empty())
		return false;

	auto result = std::from_chars(s.data(), s.data() + s.size(), value);
	return result.ec == std::errc() && result.ptr == s.data() + s.size();
}

const char* const axisNames[4] = {"X", "Y", "Z", "Size"};

// The speed of a slider held at its end, in game units per second, by default
constexpr float defaultSpeed = 4.0f;
}

/* CBPCCollisionEditor */

CBPCCollisionEditor::CBPCCollisionEditor(wxWindow* parent, BodySlideApp* inApp, PreviewPanel* inPreview)
	: wxFrame(parent,
			  wxID_ANY,
			  _("CBPC Collision Editor"),
			  wxDefaultPosition,
			  wxDefaultSize,
			  wxDEFAULT_FRAME_STYLE | wxFRAME_TOOL_WINDOW | wxFRAME_FLOAT_ON_PARENT)
	, app(inApp)
	, preview(inPreview) {

	wxPanel* panel = new wxPanel(this);
	wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);

	// File
	wxBoxSizer* fileSizer = new wxBoxSizer(wxHORIZONTAL);
	fileLabel = new wxStaticText(panel, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_START);
	wxButton* loadButton = new wxButton(panel, wxID_ANY, _("Load..."), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
	saveButton = new wxButton(panel, wxID_ANY, _("Save"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
	saveAsButton = new wxButton(panel, wxID_ANY, _("Save As..."), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
	saveButton->SetToolTip(_("Write the changes to the loaded file. A copy of it is kept as .bak the first time."));
	saveAsButton->SetToolTip(_("Write the file with the changes under a new name."));
	fileSizer->Add(fileLabel, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
	fileSizer->Add(loadButton, 0, wxALIGN_CENTER_VERTICAL);
	fileSizer->Add(saveButton, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
	fileSizer->Add(saveAsButton, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
	sizer->Add(fileSizer, 0, wxEXPAND | wxALL, 8);

	// Shapes
	shapeList = new wxListBox(panel, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(-1, 180)));
	shapeList->SetToolTip(_("The shapes CBPC uses. You can also click a shape in the preview to select it, and click again to pick the one behind it."));
	sizer->Add(shapeList, 1, wxEXPAND | wxLEFT | wxRIGHT, 8);

	nodeInfo = new wxStaticText(panel, wxID_ANY, wxEmptyString);
	sizer->Add(nodeInfo, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 8);

	mirrorCheck = new wxCheckBox(panel, wxID_ANY, _("Mirror to the other side (L/R)"));
	mirrorCheck->SetValue(true);
	mirrorCheck->SetToolTip(_("Move the shape of the same number on the node of the other side the mirrored way."));
	sizer->Add(mirrorCheck, 0, wxLEFT | wxRIGHT | wxTOP, 8);

	// What the sliders change
	wxBoxSizer* choiceSizer = new wxBoxSizer(wxHORIZONTAL);
	const wxString weightChoices[3] = {_("Weight 0"), _("Weight 100"), _("Both")};
	weightRadio = new wxRadioBox(panel, wxID_ANY, _("Edit values of"), wxDefaultPosition, wxDefaultSize, 3, weightChoices, 1, wxRA_SPECIFY_COLS);
	weightRadio->SetSelection(2);
	weightRadio->SetToolTip(_("CBPC blends between the weight 0 and weight 100 values by the actor's weight. Picking one sets the preview to that weight."));
	const wxString endChoices[3] = {_("End 1"), _("End 2"), _("Both")};
	endRadio = new wxRadioBox(panel, wxID_ANY, _("Capsule end"), wxDefaultPosition, wxDefaultSize, 3, endChoices, 1, wxRA_SPECIFY_COLS);
	endRadio->SetSelection(2);
	endRadio->SetToolTip(_("Which end of a capsule to change: the part before '&' in the file, the part after it, or both."));
	choiceSizer->Add(weightRadio, 1, wxEXPAND | wxRIGHT, 6);
	choiceSizer->Add(endRadio, 1, wxEXPAND);
	sizer->Add(choiceSizer, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 8);

	// The sliders
	wxFlexGridSizer* sliderSizer = new wxFlexGridSizer(3, FromDIP(4), FromDIP(6));
	sliderSizer->AddGrowableCol(1);
	for (int i = 0; i < 4; i++) {
		sliderSizer->Add(new wxStaticText(panel, wxID_ANY, wxGetTranslation(axisNames[i])), 0, wxALIGN_CENTER_VERTICAL);

		sliders[i] = new JoystickSlider(panel);
		sliders[i]->SetToolTip(_("Hold and drag away from the middle: the further out, the faster it moves. Let go to stop."));
		sliders[i]->SetOnGrab([this]() { OnSliderGrab(); });
		sliderSizer->Add(sliders[i], 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);

		valueTexts[i] = new wxTextCtrl(panel, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(110, -1)), wxTE_PROCESS_ENTER);
		valueTexts[i]->SetToolTip(_("Type a value and press Enter."));
		valueTexts[i]->Bind(wxEVT_TEXT_ENTER, [this, i](wxCommandEvent&) { OnValueEntered(i); });
		valueTexts[i]->Bind(wxEVT_KILL_FOCUS, [this, i](wxFocusEvent& event) {
			OnValueEntered(i);
			event.Skip();
		});
		sliderSizer->Add(valueTexts[i], 0, wxALIGN_CENTER_VERTICAL);
	}
	sizer->Add(sliderSizer, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 8);

	wxBoxSizer* speedSizer = new wxBoxSizer(wxHORIZONTAL);
	speedSizer->Add(new wxStaticText(panel, wxID_ANY, _("Top speed (units/s)")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
	const int savedSpeed = BodySlideConfig.GetIntValue("PreviewFrame.cbpcEditSpeedTenths", static_cast<int>(defaultSpeed * 10));
	speedSpin = new wxSpinCtrlDouble(panel, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(80, -1)), wxSP_ARROW_KEYS, 0.1, 50.0, savedSpeed / 10.0, 0.5);
	speedSpin->SetDigits(1);
	speedSpin->SetToolTip(_("How fast a shape moves or grows with a slider held at its end."));
	speedSizer->Add(speedSpin, 0, wxALIGN_CENTER_VERTICAL);
	speedSizer->AddStretchSpacer();
	revertButton = new wxButton(panel, wxID_ANY, _("Revert Shape"));
	revertButton->SetToolTip(_("Put the selected shape, and the mirrored one, back as the file has them."));
	speedSizer->Add(revertButton, 0, wxALIGN_CENTER_VERTICAL);
	sizer->Add(speedSizer, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 8);

	sizer->Add(new wxStaticLine(panel), 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 8);
	wxStaticText* help = new wxStaticText(panel,
										  wxID_ANY,
										  _("X, Y and Z follow the node's own axes, like the values in the file. Yellow is the selected shape, "
											"orange the one mirrored with it."));
	help->Wrap(FromDIP(380));
	sizer->Add(help, 0, wxEXPAND | wxALL, 8);

	panel->SetSizer(sizer);

	wxBoxSizer* frameSizer = new wxBoxSizer(wxVERTICAL);
	frameSizer->Add(panel, 1, wxEXPAND);
	SetSizerAndFit(frameSizer);
	SetMinSize(GetSize());
	SetSize(FromDIP(wxSize(420, -1)).GetWidth(), GetSize().GetHeight() + FromDIP(60));

	loadButton->Bind(wxEVT_BUTTON, &CBPCCollisionEditor::OnLoad, this);
	saveButton->Bind(wxEVT_BUTTON, &CBPCCollisionEditor::OnSave, this);
	saveAsButton->Bind(wxEVT_BUTTON, &CBPCCollisionEditor::OnSaveAs, this);
	shapeList->Bind(wxEVT_LISTBOX, &CBPCCollisionEditor::OnShapeSelected, this);
	weightRadio->Bind(wxEVT_RADIOBOX, &CBPCCollisionEditor::OnWeightChoice, this);
	endRadio->Bind(wxEVT_RADIOBOX, &CBPCCollisionEditor::OnEndChoice, this);
	revertButton->Bind(wxEVT_BUTTON, &CBPCCollisionEditor::OnRevert, this);
	mirrorCheck->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) { UpdateSelectionControls(); });
	speedSpin->Bind(wxEVT_SPINCTRLDOUBLE, [this](wxSpinDoubleEvent&) {
		BodySlideConfig.SetValue("PreviewFrame.cbpcEditSpeedTenths", static_cast<int>(std::lround(speedSpin->GetValue() * 10.0)));
	});
	Bind(wxEVT_CLOSE_WINDOW, &CBPCCollisionEditor::OnClose, this);

	moveTimer.SetOwner(this);
	Bind(wxEVT_TIMER, &CBPCCollisionEditor::OnMoveTimer, this);

	SyncFromApp();
}

CBPCCollisionEditor::~CBPCCollisionEditor() {
	moveTimer.Stop();
}

void CBPCCollisionEditor::OnClose(wxCloseEvent& event) {
	moveTimer.Stop();

	// The preview goes back to showing the shapes at its own weight, without a selection
	if (app) {
		app->SetPreviewCollisionWeightOverride(-1);
		app->SelectPreviewCollisionShape(-1, -1);
	}

	event.Skip();
}

void CBPCCollisionEditor::SyncFromApp() {
	if (!app)
		return;

	const CBPC::CollisionFile* file = app->GetPreviewCollisionFile();
	const std::string fileName = file ? file->GetFileName() : std::string();
	if (file != listedFile || fileName != listedFileName)
		RebuildList();

	UpdateFileLabel();

	int nodeIndex = -1;
	int shapeIndex = -1;
	app->GetPreviewCollisionSelection(nodeIndex, shapeIndex);

	int listIndex = wxNOT_FOUND;
	for (size_t i = 0; i < listShapes.size(); i++)
		if (listShapes[i].first == nodeIndex && listShapes[i].second == shapeIndex)
			listIndex = static_cast<int>(i);

	if (shapeList->GetSelection() != listIndex) {
		if (listIndex == wxNOT_FOUND)
			shapeList->DeselectAll();
		else {
			shapeList->SetSelection(listIndex);
			shapeList->EnsureVisible(listIndex);
		}
	}

	UpdateSelectionControls();
}

void CBPCCollisionEditor::RebuildList() {
	const CBPC::CollisionFile* file = app ? app->GetPreviewCollisionFile() : nullptr;
	listedFile = file;
	listedFileName = file ? file->GetFileName() : std::string();

	listShapes.clear();
	wxArrayString items;

	if (file) {
		auto& nodes = file->GetNodes();
		for (size_t n = 0; n < nodes.size(); n++) {
			auto& node = nodes[n];
			const bool affected = (node.roles & CBPC::RoleAffected) != 0;
			const bool collider = (node.roles & CBPC::RoleCollider) != 0;
			if (!affected && !collider)
				continue;

			for (size_t s = 0; s < node.shapes.size(); s++) {
				wxString item = wxString::FromUTF8(node.name);
				if (node.shapes.size() > 1)
					item += wxString::Format(" #%zu", s + 1);

				item += node.shapes[s].capsule ? _("  - capsule") : _("  - sphere");
				item += affected && collider ? _("  (affected, collider)") : (affected ? _("  (affected)") : _("  (collider)"));

				items.Add(item);
				listShapes.emplace_back(static_cast<int>(n), static_cast<int>(s));
			}
		}
	}

	shapeList->Set(items);
}

void CBPCCollisionEditor::UpdateFileLabel() {
	const CBPC::CollisionFile* file = app ? app->GetPreviewCollisionFile() : nullptr;
	if (!file) {
		fileLabel->SetLabel(_("No file loaded"));
		fileLabel->SetToolTip(wxEmptyString);
	}
	else {
		wxFileName name(wxString::FromUTF8(file->GetFileName()));
		fileLabel->SetLabel((file->IsModified() ? "* " : "") + name.GetFullName());
		fileLabel->SetToolTip(name.GetFullPath());
	}

	saveButton->Enable(file && file->IsModified());
	saveAsButton->Enable(file != nullptr);
}

bool CBPCCollisionEditor::HasSelection(int& nodeIndex, int& shapeIndex) const {
	nodeIndex = -1;
	shapeIndex = -1;
	if (!app || !app->GetPreviewCollisionFile())
		return false;

	app->GetPreviewCollisionSelection(nodeIndex, shapeIndex);
	return nodeIndex >= 0 && shapeIndex >= 0;
}

int CBPCCollisionEditor::GetEnds() const {
	switch (endRadio->GetSelection()) {
		case 0: return 1;
		case 1: return 2;
		default: return 3;
	}
}

int CBPCCollisionEditor::GetWeights() const {
	switch (weightRadio->GetSelection()) {
		case 0: return 1;
		case 1: return 2;
		default: return 3;
	}
}

void CBPCCollisionEditor::UpdateSelectionControls() {
	int nodeIndex = -1;
	int shapeIndex = -1;
	const bool selected = HasSelection(nodeIndex, shapeIndex);

	bool capsule = false;
	wxString info = _("Select a shape in the list or click one in the preview.");

	if (selected) {
		auto& nodes = app->GetPreviewCollisionFile()->GetNodes();
		auto& node = nodes[nodeIndex];
		capsule = node.shapes[shapeIndex].capsule;

		const int mirrorNode = app->GetPreviewCollisionMirrorNode(nodeIndex);
		const bool mirrorHasShape = mirrorNode >= 0 && static_cast<size_t>(shapeIndex) < nodes[mirrorNode].shapes.size();

		info = wxString::Format(_("Line %zu, scale weight %s."),
								node.shapes[shapeIndex].line + 1,
								wxString::FromUTF8(CBPC::CollisionFile::FormatNumber(node.scaleWeight)));
		if (mirrorHasShape)
			info += " " + wxString::Format(_("Other side: %s"), wxString::FromUTF8(nodes[mirrorNode].name));
		else
			info += " " + _("No shape on the other side.");
	}

	nodeInfo->SetLabel(info);
	nodeInfo->Wrap(FromDIP(380));

	endRadio->Enable(selected && capsule);
	weightRadio->Enable(selected);
	mirrorCheck->Enable(selected);
	revertButton->Enable(selected);
	for (int i = 0; i < 4; i++) {
		sliders[i]->Enable(selected);
		valueTexts[i]->Enable(selected);
	}

	UpdateValueTexts();
	UpdateFileLabel();
	GetChildren().front()->Layout();
}

void CBPCCollisionEditor::UpdateValueTexts() {
	int nodeIndex = -1;
	int shapeIndex = -1;
	if (!HasSelection(nodeIndex, shapeIndex)) {
		for (auto text : valueTexts)
			text->ChangeValue(wxEmptyString);
		return;
	}

	const auto& shape = app->GetPreviewCollisionFile()->GetNodes()[nodeIndex].shapes[shapeIndex];
	const int ends = shape.capsule ? GetEnds() : 1;
	const int weights = GetWeights();

	// One value can be typed over. With both weights or both ends chosen, the values are listed:
	// "weight 0 | weight 100", and the ends of a capsule joined by " & " like in the file.
	const bool single = (ends == 1 || ends == 2) && (weights == 1 || weights == 2);

	for (int axis = 0; axis < 4; axis++) {
		auto valueOf = [&](int e, int w) {
			const auto& point = shape.points[e];
			const float value = axis == 0 ? point.offset[w].x : axis == 1 ? point.offset[w].y : axis == 2 ? point.offset[w].z : point.radius[w];
			return wxString::FromUTF8(CBPC::CollisionFile::FormatNumber(value));
		};

		wxString text;
		for (int e = 0; e < 2; e++) {
			if (!(ends & (1 << e)))
				continue;

			if (!text.empty())
				text += " & ";

			if (weights == 3)
				text += valueOf(e, 0) + " | " + valueOf(e, 1);
			else
				text += valueOf(e, weights == 2 ? 1 : 0);
		}

		// Don't overwrite what's being typed
		if (!valueTexts[axis]->HasFocus())
			valueTexts[axis]->ChangeValue(text);

		valueTexts[axis]->SetEditable(single);
	}
}

void CBPCCollisionEditor::OnValueEntered(int axis) {
	int nodeIndex = -1;
	int shapeIndex = -1;
	if (!HasSelection(nodeIndex, shapeIndex) || !valueTexts[axis]->IsEditable())
		return;

	const auto& shape = app->GetPreviewCollisionFile()->GetNodes()[nodeIndex].shapes[shapeIndex];
	const int ends = shape.capsule ? GetEnds() : 1;
	const int weights = GetWeights();
	if ((ends != 1 && ends != 2) || (weights != 1 && weights != 2))
		return;

	float value = 0.0f;
	if (!ReadNumber(valueTexts[axis]->GetValue(), value)) {
		UpdateValueTexts();
		return;
	}

	const auto& point = shape.points[ends == 2 ? 1 : 0];
	const int w = weights == 2 ? 1 : 0;
	const float current = axis == 0 ? point.offset[w].x : axis == 1 ? point.offset[w].y : axis == 2 ? point.offset[w].z : point.radius[w];
	if (std::fabs(value - current) < 1e-6f)
		return;

	Vector3 offsetChange;
	float radiusChange = 0.0f;
	if (axis == 0)
		offsetChange.x = value - current;
	else if (axis == 1)
		offsetChange.y = value - current;
	else if (axis == 2)
		offsetChange.z = value - current;
	else
		radiusChange = value - current;

	app->EditPreviewCollisionShape(nodeIndex, shapeIndex, ends, weights, offsetChange, radiusChange, mirrorCheck->GetValue());

	valueTexts[axis]->ChangeValue(wxEmptyString);
	UpdateValueTexts();
	UpdateFileLabel();
}

void CBPCCollisionEditor::OnSliderGrab() {
	lastTick = wxGetLocalTimeMillis();
	if (!moveTimer.IsRunning())
		moveTimer.Start(30);
}

void CBPCCollisionEditor::OnMoveTimer(wxTimerEvent& WXUNUSED(event)) {
	bool anyHeld = false;
	for (auto slider : sliders)
		if (slider->IsHeld())
			anyHeld = true;

	if (!anyHeld) {
		moveTimer.Stop();
		return;
	}

	const wxLongLong now = wxGetLocalTimeMillis();
	const float seconds = std::min(static_cast<float>((now - lastTick).ToDouble()) / 1000.0f, 0.1f);
	lastTick = now;

	int nodeIndex = -1;
	int shapeIndex = -1;
	if (!HasSelection(nodeIndex, shapeIndex))
		return;

	const float step = static_cast<float>(speedSpin->GetValue()) * seconds;
	const Vector3 offsetChange(sliders[0]->GetSpeedFactor() * step, sliders[1]->GetSpeedFactor() * step, sliders[2]->GetSpeedFactor() * step);
	const float radiusChange = sliders[3]->GetSpeedFactor() * step;

	if (offsetChange.x == 0.0f && offsetChange.y == 0.0f && offsetChange.z == 0.0f && radiusChange == 0.0f)
		return;

	const auto& shape = app->GetPreviewCollisionFile()->GetNodes()[nodeIndex].shapes[shapeIndex];
	app->EditPreviewCollisionShape(nodeIndex, shapeIndex, shape.capsule ? GetEnds() : 1, GetWeights(), offsetChange, radiusChange, mirrorCheck->GetValue());

	UpdateValueTexts();
	UpdateFileLabel();
}

void CBPCCollisionEditor::OnShapeSelected(wxCommandEvent& WXUNUSED(event)) {
	const int listIndex = shapeList->GetSelection();
	if (listIndex == wxNOT_FOUND || static_cast<size_t>(listIndex) >= listShapes.size())
		app->SelectPreviewCollisionShape(-1, -1);
	else
		app->SelectPreviewCollisionShape(listShapes[listIndex].first, listShapes[listIndex].second);

	UpdateSelectionControls();
}

void CBPCCollisionEditor::OnWeightChoice(wxCommandEvent& WXUNUSED(event)) {
	const int selection = weightRadio->GetSelection();
	if (selection == 0 || selection == 1) {
		// Show the body and the shapes at the weight being edited. A preview without a weight
		// slider only shows the shapes at it.
		const int weight = selection == 0 ? 0 : 100;
		if (preview && preview->SetWeightValue(weight))
			app->SetPreviewCollisionWeightOverride(-1);
		else
			app->SetPreviewCollisionWeightOverride(weight);
	}
	else {
		app->SetPreviewCollisionWeightOverride(-1);
	}

	UpdateValueTexts();
}

void CBPCCollisionEditor::OnEndChoice(wxCommandEvent& WXUNUSED(event)) {
	UpdateValueTexts();
}

void CBPCCollisionEditor::OnRevert(wxCommandEvent& WXUNUSED(event)) {
	int nodeIndex = -1;
	int shapeIndex = -1;
	if (!HasSelection(nodeIndex, shapeIndex))
		return;

	app->RevertPreviewCollisionShape(nodeIndex, shapeIndex, mirrorCheck->GetValue());
	UpdateValueTexts();
	UpdateFileLabel();
}

bool CBPCCollisionEditor::ConfirmDiscard() {
	if (!app || !app->IsPreviewCollisionModified())
		return true;

	return wxMessageBox(_("The collision file has unsaved changes. Discard them?"), _("CBPC Collision"), wxYES_NO | wxNO_DEFAULT | wxICON_WARNING, this) == wxYES;
}

void CBPCCollisionEditor::OnLoad(wxCommandEvent& WXUNUSED(event)) {
	if (!preview || !ConfirmDiscard())
		return;

	if (preview->ChooseCollisionFile())
		app->SetPreviewCollisionVisible(true);

	preview->CollisionStateChanged();
}

bool CBPCCollisionEditor::SaveTo(const std::string& fileName) {
	std::string error;
	if (!app->SavePreviewCollisionFile(fileName, error)) {
		wxMessageBox(wxString::Format(_("The CBPC collision config could not be saved:\n%s\n\n%s"), wxString::FromUTF8(fileName), wxString::FromUTF8(error)),
					 _("CBPC Collision"),
					 wxOK | wxICON_ERROR,
					 this);
		return false;
	}

	BodySlideConfig.SetValue("PreviewFrame.cbpcCollisionFile", fileName);
	SyncFromApp();
	return true;
}

void CBPCCollisionEditor::OnSave(wxCommandEvent& WXUNUSED(event)) {
	const CBPC::CollisionFile* file = app ? app->GetPreviewCollisionFile() : nullptr;
	if (!file)
		return;

	const wxString fileName = wxString::FromUTF8(file->GetFileName());

	// The file as it came keeps a copy, once. CBPC only reads .txt and .ini, so it ignores it.
	const wxString backup = fileName + ".bak";
	if (wxFileExists(fileName) && !wxFileExists(backup) && !wxCopyFile(fileName, backup, false)) {
		if (wxMessageBox(wxString::Format(_("No backup could be made at:\n%s\n\nSave anyway?"), backup), _("CBPC Collision"), wxYES_NO | wxNO_DEFAULT | wxICON_WARNING, this)
			!= wxYES)
			return;
	}

	SaveTo(file->GetFileName());
}

void CBPCCollisionEditor::OnSaveAs(wxCommandEvent& WXUNUSED(event)) {
	const CBPC::CollisionFile* file = app ? app->GetPreviewCollisionFile() : nullptr;
	if (!file)
		return;

	wxFileName current(wxString::FromUTF8(file->GetFileName()));
	wxFileDialog dlg(this,
					 _("Save CBPC Collision Config"),
					 current.GetPath(),
					 current.GetFullName(),
					 _("CBPC collision config (CBPCollisionConfig*.txt)|CBPCollisionConfig*.txt;CBPCollisionConfig*.ini|Text files (*.txt)|*.txt|All files (*.*)|*.*"),
					 wxFD_SAVE | wxFD_OVERWRITE_PROMPT);

	if (dlg.ShowModal() != wxID_OK)
		return;

	SaveTo(dlg.GetPath().ToUTF8().data());
}
