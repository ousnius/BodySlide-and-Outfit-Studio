/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "FsmpPanel.h"
#include "FsmpConfig.h"
#include "SaveDialog.h"

#include <algorithm>
#include <cmath>
#include <thread>

using namespace BodyPhysics;

namespace {
constexpr int wrapWidth = 330;
}

FsmpPanel::FsmpPanel(wxWindow* parent, ActorScene* inScene)
	: wxScrolledWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL)
	, scene(inScene) {
	SetScrollRate(0, FromDIP(10));
	wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);

	// How much the simulation costs
	wxStaticBoxSizer* loadBox = new wxStaticBoxSizer(wxVERTICAL, this, _("Load"));
	wxWindow* loadParent = loadBox->GetStaticBox();
	sizeText = new wxStaticText(loadParent, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(wrapWidth, -1)));
	loadText = new wxStaticText(loadParent, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(wrapWidth, -1)));
	stepText = new wxStaticText(loadParent, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(wrapWidth, -1)));
	loadBox->Add(sizeText, 0, wxEXPAND | wxALL, 4);
	loadBox->Add(loadText, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 4);
	loadBox->Add(stepText, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 4);
	wxStaticText* engineNote = new wxStaticText(loadParent,
												wxID_ANY,
												wxString::Format(_("The simulation is FSMP's own, stepped the way FSMP does it each frame, with its solver settings. The "
																   "collision checks run on all %u threads of the CPU like FSMP's; the game also runs the step in the "
																   "background while it draws, which a one-actor preview doesn't need."),
																 std::max(1u, std::thread::hardware_concurrency())));
	engineNote->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
	engineNote->Wrap(FromDIP(wrapWidth));
	loadBox->Add(engineNote, 0, wxEXPAND | wxALL, 4);
	sizer->Add(loadBox, 0, wxEXPAND | wxALL, 6);

	// FSMP's file and presets
	wxStaticBoxSizer* fileBox = new wxStaticBoxSizer(wxVERTICAL, this, _("Settings"));
	wxWindow* fileParent = fileBox->GetStaticBox();
	sourceLabel = new wxStaticText(fileParent, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_START);
	sourceLabel->SetMinSize(FromDIP(wxSize(40, -1)));
	fileBox->Add(sourceLabel, 0, wxEXPAND | wxALL, 4);

	wxBoxSizer* presetRow = new wxBoxSizer(wxHORIZONTAL);
	presetRow->Add(new wxStaticText(fileParent, wxID_ANY, _("Preset")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
	presetChoice = new wxChoice(fileParent, wxID_ANY);
	presetChoice->SetToolTip(_("FSMP's presets in hdtSkinnedMeshConfigs\\configsPresets, like its in-game menu offers them. Choosing one puts its values "
							   "over the settings below; File > Save > FSMP Settings writes them."));
	presetRow->Add(presetChoice, 1, wxALIGN_CENTER_VERTICAL);
	fileBox->Add(presetRow, 0, wxEXPAND | wxALL, 4);

	wxStaticText* settingsNote = new wxStaticText(fileParent,
												  wxID_ANY,
												  _("Changes apply to the preview at once. The settings marked (game) only matter with many actors in the game, and are "
													"kept in the file as they are set here."));
	settingsNote->Wrap(FromDIP(wrapWidth));
	fileBox->Add(settingsNote, 0, wxEXPAND | wxALL, 4);

	// The settings, by FSMP's groups
	wxFlexGridSizer* grid = nullptr;
	std::string group;
	for (auto& setting : FsmpSettings()) {
		if (group != setting.group) {
			group = setting.group;
			wxStaticText* heading = new wxStaticText(fileParent, wxID_ANY, wxString::FromUTF8(group));
			heading->SetFont(heading->GetFont().Bold());
			fileBox->Add(heading, 0, wxLEFT | wxRIGHT | wxTOP, 6);
			grid = new wxFlexGridSizer(2, FromDIP(3), FromDIP(8));
			grid->AddGrowableCol(0);
			fileBox->Add(grid, 0, wxEXPAND | wxLEFT | wxRIGHT, 10);
		}

		wxString label = wxString::FromUTF8(setting.label);
		if (!setting.usedByPreview)
			label += " " + _("(game)");
		wxStaticText* name = new wxStaticText(fileParent, wxID_ANY, label);
		name->SetToolTip(wxString::FromUTF8(setting.description) + "\n" + wxString::FromUTF8(setting.key));
		if (!setting.usedByPreview)
			name->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
		grid->Add(name, 0, wxALIGN_CENTER_VERTICAL);

		SettingRow row;
		row.key = setting.key;
		if (setting.kind == FsmpSettingInfo::Kind::Bool) {
			row.check = new wxCheckBox(fileParent, wxID_ANY, wxEmptyString);
			row.check->SetToolTip(wxString::FromUTF8(setting.description));
			grid->Add(row.check, 0, wxALIGN_CENTER_VERTICAL);
		}
		else {
			const bool integer = setting.kind == FsmpSettingInfo::Kind::Int;
			const double step = integer ? 1.0 : (setting.max - setting.min > 50.0 ? 1.0 : 0.05);
			row.spin = new wxSpinCtrlDouble(fileParent, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(90, -1)), wxSP_ARROW_KEYS | wxTE_PROCESS_ENTER, setting.min, setting.max, setting.defaultValue, step);
			row.spin->SetDigits(integer ? 0 : 2);
			row.spin->SetToolTip(wxString::FromUTF8(setting.description));
			grid->Add(row.spin, 0, wxALIGN_CENTER_VERTICAL);
		}
		rows.push_back(row);
	}
	sizer->Add(fileBox, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);

	SetSizer(sizer);
	FitInside();

	for (size_t i = 0; i < rows.size(); i++) {
		if (rows[i].check)
			rows[i].check->Bind(wxEVT_CHECKBOX, [this, i](wxCommandEvent&) { OnSetting(rows[i]); });
		if (rows[i].spin) {
			rows[i].spin->Bind(wxEVT_SPINCTRLDOUBLE, [this, i](wxSpinDoubleEvent&) { OnSetting(rows[i]); });
			rows[i].spin->Bind(wxEVT_TEXT_ENTER, [this, i](wxCommandEvent&) { OnSetting(rows[i]); });
		}
	}

	presetChoice->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
		const int selection = presetChoice->GetSelection() - 1;
		if (selection < 0 || static_cast<size_t>(selection) >= presetNames.size())
			return;

		std::string error;
		if (!scene->ApplyFsmpPreset(presetNames[selection], error))
			wxMessageBox(wxString::FromUTF8(error), _("FSMP Preset"), wxOK | wxICON_WARNING, this);
		Sync();
	});

	statsTimer.SetOwner(this);
	Bind(wxEVT_TIMER, [this](wxTimerEvent&) { UpdateStats(); });
	statsTimer.Start(500);
}

FsmpPanel::~FsmpPanel() {
	statsTimer.Stop();
}

void FsmpPanel::FillPresets() {
	presetNames = scene->GetFsmpPresetNames();
	wxArrayString items;
	items.Add(_("(choose to apply)"));
	for (auto& name : presetNames)
		items.Add(wxString::FromUTF8(name));
	presetChoice->Set(items);
	presetChoice->SetSelection(0);
}

void FsmpPanel::Sync() {
	FillPresets();

	const std::string source = scene->GetFsmpSourceFile();
	const std::string unread = scene->GetFsmpUnreadFile();
	if (!unread.empty()) {
		sourceLabel->SetLabel(wxString::Format(_("Couldn't be read (not valid JSON): %s"), wxString::FromUTF8(unread)));
		sourceLabel->SetToolTip(_("The log says where the file goes wrong. Nothing is saved over it."));
	}
	else {
		sourceLabel->SetLabel((scene->IsFsmpModified() ? "* " : "") + (source.empty() ? _("FSMP's configs.json wasn't found; FSMP's defaults") : wxString::FromUTF8(source)));
		sourceLabel->SetToolTip(source.empty() ? _("Save writes a new configs.json.") : wxString::FromUTF8(source));
	}

	syncing = true;
	for (auto& row : rows) {
		double value = 0.0;
		scene->GetFsmpValue(row.key, value);
		if (row.check)
			row.check->SetValue(value != 0.0);
		if (row.spin && !row.spin->HasFocus())
			row.spin->SetValue(value);
	}
	syncing = false;
	UpdateStats();
}

void FsmpPanel::OnSetting(const SettingRow& row) {
	if (syncing)
		return;

	const double value = row.check ? (row.check->GetValue() ? 1.0 : 0.0) : row.spin->GetValue();
	scene->SetFsmpValue(row.key, value);
	sourceLabel->SetLabel("* " + wxString::FromUTF8(scene->GetFsmpSourceFile()));
}

void FsmpPanel::UpdateStats() {
	if (!IsShownOnScreen())
		return;

	const Physics::EngineStats stats = scene->GetSmpStats();
	const Physics::EngineSettings settings = scene->GetSmpEngineSettings();

	if (stats.systems == 0) {
		sizeText->SetLabel(_("Nothing is simulated: no mesh shown has SMP physics, or SMP is off (Simulate SMP, above the view)."));
		sizeText->Wrap(-1);
		sizeText->Wrap(FromDIP(wrapWidth));
		loadText->SetLabel(wxEmptyString);
		stepText->SetLabel(wxEmptyString);
		return;
	}

	sizeText->SetLabel(wxString::Format(_("%zu physics systems: %zu bones (%zu moved by the physics), %zu joints, %zu collision meshes."),
										stats.systems,
										stats.bones,
										stats.dynamicBones,
										stats.constraints,
										stats.collisionMeshes));

	double budget = 3.0;
	scene->GetFsmpValue("smp.budgetMs", budget);
	const double share = budget > 0.0 ? stats.averageStepMs / budget * 100.0 : 0.0;
	loadText->SetLabel(wxString::Format(_("Cost: %.2f ms a frame on average, %.2f ms at worst over the last second, %.0f%% of FSMP's budget of %.1f ms. "
										  "The game pays this for every actor in view."),
										stats.averageStepMs,
										stats.maxStepMs,
										share,
										budget));

	const float tickMs = stats.tick * 1000.0f;
	stepText->SetLabel(wxString::Format(_("Stepping: %.0f times a second, the last one %d steps of up to %.1f ms (%.1f ms simulated); %.1f ms waiting for "
										  "the next. %d solver iterations, at most %d steps a frame below %.0f fps."),
										stats.stepsPerSecond,
										stats.lastSubSteps,
										tickMs,
										stats.lastSimulatedTime * 1000.0f,
										stats.pendingTime * 1000.0f,
										settings.numIterations,
										settings.maxSubSteps,
										static_cast<double>(settings.minFps) / std::max(settings.maxSubSteps, 1)));

	// wxWidgets skips wrapping at the width it wrapped at last, which would leave the new text on one long line
	for (auto text : {sizeText, loadText, stepText}) {
		text->Wrap(-1);
		text->Wrap(FromDIP(wrapWidth));
	}
	Layout();
	FitInside();
}

bool FsmpPanel::SaveSettings() {
	SaveTarget target = SaveTarget::Overwrite;
	if (!AskSaveTarget(this, _("Save FSMP Settings"), scene->GetFsmpSaveFiles(), scene->GetOverwriteFolder(), target))
		return false;

	std::string error;
	if (!scene->SaveFsmp(target, error)) {
		wxMessageBox(wxString::FromUTF8(error), _("Save FSMP Settings"), wxOK | wxICON_ERROR, this);
		return false;
	}

	Sync();
	return true;
}

bool FsmpPanel::SaveOrDiscard() {
	if (!scene->IsFsmpModified())
		return true;

	const int answer = wxMessageBox(_("Save the changes to FSMP's settings?"), _("FSMP"), wxYES_NO | wxCANCEL | wxICON_QUESTION, this);
	if (answer == wxCANCEL)
		return false;
	return answer == wxNO || SaveSettings();
}
