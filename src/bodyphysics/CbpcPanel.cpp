/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "CbpcPanel.h"

#include <functional>
#include "BodyPhysicsApp.h"
#include "Descriptions.h"
#include "SaveDialog.h"
#include "SceneView.h"
#include "files/CBPCollisionFile.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <string_view>

#include <wx/dirdlg.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/statline.h>

using namespace nifly;
using namespace BodyPhysics;

namespace {
// Reads a number with a decimal point or comma, whatever the language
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

wxString FormatValue(float value) {
	return wxString::FromUTF8(CBPC::CollisionFile::FormatNumber(value));
}

const char* const axisNames[4] = {"X", "Y", "Z", "Size"};

// The speed of a slider held at its end, in game units per second, by default
constexpr float defaultSpeed = 4.0f;

// The sliders move the values in steps of this, so they stay round
constexpr float valueStep = 0.01f;

// The width text is wrapped at
constexpr int wrapWidth = 330;

// Wraps a label whose text changed. wxWidgets skips wrapping at the width it wrapped at last, which would leave the new text
// on one long line.
void Rewrap(wxStaticText* text, int width) {
	text->Wrap(-1);
	text->Wrap(width);
}

// The CBPC settings shown without "Show all settings", with what they're called
const std::pair<const char*, const char*> commonSettings[] = {
	{"stiffness", "Stiffness"},
	{"stiffness2", "Stiffness 2"},
	{"damping", "Damping"},
	{"timetick", "Time tick"},
	{"timeStep", "Time step"},
	{"maxoffset", "Max offset"},
	{"Xmaxoffset", "X max offset"},
	{"Xminoffset", "X min offset"},
	{"Ymaxoffset", "Y max offset"},
	{"Yminoffset", "Y min offset"},
	{"Zmaxoffset", "Z max offset"},
	{"Zminoffset", "Z min offset"},
	{"Xdefaultoffset", "X default offset"},
	{"Ydefaultoffset", "Y default offset"},
	{"Zdefaultoffset", "Z default offset"},
	{"linearX", "Linear X"},
	{"linearY", "Linear Y"},
	{"linearZ", "Linear Z"},
	{"rotationalX", "Rotational X"},
	{"rotationalY", "Rotational Y"},
	{"rotationalZ", "Rotational Z"},
	{"gravityBias", "Gravity bias"},
	{"gravityCorrection", "Gravity correction"},
	{"cogOffset", "Center of gravity"},
	{"amplitude", "Amplitude"},
	{"collisionFriction", "Collision friction"},
	{"collisionPenetration", "Collision penetration"},
	{"collisionMultipler", "Collision multiplier"},
	{"collisionElastic", "Collision elastic"},
};

wxString SettingLabel(const std::string& key) {
	for (auto& [name, label] : commonSettings)
		if (key == name)
			return wxGetTranslation(label);
	return wxString::FromUTF8(key);
}

bool IsCommonSetting(const std::string& key) {
	for (auto& setting : commonSettings)
		if (key == setting.first)
			return true;
	return false;
}

std::string LowerKey(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return s;
}

// The headings the settings are under, in their order, and whether one is open before it's opened or closed
enum SettingGroupId { GroupSpring, GroupLimits, GroupMotion, GroupGravity, GroupCollision, GroupRotation, GroupClothing, GroupOther, GroupCount };

wxString SettingGroupName(int group) {
	switch (group) {
		case GroupSpring: return _("Spring and timing");
		case GroupLimits: return _("Movement limits");
		case GroupMotion: return _("Motion");
		case GroupGravity: return _("Gravity");
		case GroupCollision: return _("Collision");
		case GroupRotation: return _("Rotation (rot)");
		case GroupClothing: return _("Armor and clothing");
		default: return _("Other");
	}
}

bool IsGroupOpenByDefault(const wxString& name) {
	for (int group : {GroupRotation, GroupClothing, GroupOther})
		if (name == SettingGroupName(group))
			return false;
	return true;
}

// The heading a CBPC setting is under, by its name
int SettingGroup(const std::string& key) {
	const std::string k = LowerKey(key);
	auto has = [&k](std::string_view part) { return k.find(part) != std::string::npos; };
	auto starts = [&k](std::string_view head) { return k.compare(0, head.size(), head) == 0; };
	auto ends = [&k](std::string_view tail) { return k.size() >= tail.size() && k.compare(k.size() - tail.size(), tail.size(), tail) == 0; };

	if (has("breast") && (has("amplitude") || has("pushup")))
		return GroupClothing;
	if (starts("collision"))
		return GroupCollision;
	if (ends("rot"))
		return GroupRotation;
	if (has("gravity") || k == "cogoffset")
		return GroupGravity;
	if (has("offset"))
		return GroupLimits;
	if (starts("linear") || starts("rotational") || k == "amplitude")
		return GroupMotion;
	if (starts("stiffness") || starts("damping") || k == "timetick" || k == "timestep")
		return GroupSpring;
	return GroupOther;
}

// On or off settings: CBPC 1.8 takes them as on above 0.5, after blending the weights
bool IsSwitchSetting(const std::string& key) {
	const std::string k = LowerKey(key);
	return k == "collisionelastic" || k == "collisionelasticconstraints";
}

// The max offset that goes with a min offset (Xminoffset, collisionYminoffset, ZminoffsetRot), as one of the keys has it
std::string MaxOffsetOf(const std::string& key, const std::vector<std::string>& keys) {
	const std::string k = LowerKey(key);
	const size_t pos = k.find("minoffset");
	if (pos == std::string::npos)
		return {};
	std::string wanted = k;
	wanted.replace(pos, 3, "max");
	for (auto& other : keys)
		if (LowerKey(other) == wanted)
			return other;
	return {};
}

// "X min offset" for Xminoffset and Xmaxoffset as one row: "X min/max offset"
wxString PairLabel(const std::string& minKey) {
	wxString label = SettingLabel(minKey);
	const int pos = label.Lower().Find("min");
	if (pos != wxNOT_FOUND)
		label = label.Left(pos + 3) + "/max" + label.Mid(pos + 3);
	return label;
}

// Moves a slider's pending change on by the time passed and gives back the whole steps of it
float TakeSteps(float& pending, float speedFactor, float speed, float seconds) {
	if (speedFactor == 0.0f) {
		pending = 0.0f;
		return 0.0f;
	}

	pending += speedFactor * speed * seconds;
	const float steps = std::trunc(pending / valueStep);
	const float change = steps * valueStep;
	pending -= change;
	return change;
}

wxButton* SmallButton(wxWindow* parent, const wxString& label, const wxString& tooltip) {
	wxButton* button = new wxButton(parent, wxID_ANY, label, wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
	button->SetToolTip(tooltip);
	return button;
}
}

CbpcPanel::CbpcPanel(wxWindow* parent, ActorScene* inScene, SceneView* inView)
	: wxScrolledWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL)
	, scene(inScene)
	, view(inView) {
	SetScrollRate(0, FromDIP(10));

	wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);

	// CBPC: the simulation, the files it reads and what the sliders edit
	wxStaticBoxSizer* cbpcBox = new wxStaticBoxSizer(wxVERTICAL, this, _("CBPC"));
	wxWindow* box = cbpcBox->GetStaticBox();

	genitalPanel = new GenitalPanel(box, scene);
	cbpcBox->Add(genitalPanel, 0, wxEXPAND | wxALL, 4);

	tuningCheck = new wxCheckBox(box, wxID_ANY, _("Tuning mode (the game reads the CBPC files every 2 s)"));
	tuningCheck->SetToolTip(_("Sets TuningMode = 1 in CBPC's CBPCMasterConfig.txt (collision files) and Tuning.rate 120 in a CBPConfig file read last "
							  "(bounce files), written into Mod Organizer's overwrite folder. Saved changes then show up in the game a moment after switching back to it. "
							  "Restart the game once after turning it on, or type 'cbpc reload' in the console. Turn it off when done: reading the "
							  "files costs a little performance."));
	cbpcBox->Add(tuningCheck, 0, wxLEFT | wxRIGHT | wxTOP, 4);

	// Simulate, Collisions and Reset are above the view, with SMP's switch; what CBPC is doing shows here
	statusText = new wxStaticText(box, wxID_ANY, _("Not simulating."));
	cbpcBox->Add(statusText, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 4);

	// The files, shown; the File menu loads and saves them
	wxFlexGridSizer* files = new wxFlexGridSizer(2, FromDIP(3), FromDIP(6));
	files->AddGrowableCol(1);

	files->Add(new wxStaticText(box, wxID_ANY, _("Physics")), 0, wxALIGN_CENTER_VERTICAL);
	physicsFileLabel = new wxStaticText(box, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_START);
	physicsFileLabel->SetMinSize(FromDIP(wxSize(40, -1)));
	files->Add(physicsFileLabel, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);

	files->Add(new wxStaticText(box, wxID_ANY, _("Collisions")), 0, wxALIGN_CENTER_VERTICAL);
	fileLabel = new wxStaticText(box, wxID_ANY, _("No file loaded"), wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_START);
	fileLabel->SetMinSize(FromDIP(wxSize(40, -1)));
	files->Add(fileLabel, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);

	files->Add(new wxStaticText(box, wxID_ANY, _("Preset")), 0, wxALIGN_CENTER_VERTICAL);
	presetLabel = new wxStaticText(box, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_START);
	presetLabel->SetMinSize(FromDIP(wxSize(40, -1)));
	files->Add(presetLabel, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);
	cbpcBox->Add(files, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 4);

	// What the sliders change
	wxBoxSizer* editRow = new wxBoxSizer(wxHORIZONTAL);
	editRow->Add(new wxStaticText(box, wxID_ANY, _("Edit")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
	const wxString weightLabels[3] = {_("Weight 0"), _("Weight 100"), _("Both")};
	for (int i = 0; i < 3; i++) {
		weightButtons[i] = new wxRadioButton(box, wxID_ANY, weightLabels[i], wxDefaultPosition, wxDefaultSize, i == 0 ? wxRB_GROUP : 0);
		weightButtons[i]->SetToolTip(_("CBPC blends between the weight 0 and weight 100 values by the actor's weight. Picking one sets the actor to that weight."));
		editRow->Add(weightButtons[i], 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
	}
	weightButtons[2]->SetValue(true);
	editRow->AddStretchSpacer();
	editRow->Add(new wxStaticText(box, wxID_ANY, _("Speed")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
	const int savedSpeed = BodyPhysicsConfig.GetIntValue("CBPC/EditSpeedTenths", static_cast<int>(defaultSpeed * 10));
	speedSpin = new wxSpinCtrlDouble(box, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(64, -1)), wxSP_ARROW_KEYS, 0.1, 50.0, savedSpeed / 10.0, 0.5);
	speedSpin->SetDigits(1);
	speedSpin->SetToolTip(_("How fast a collision shape moves or grows with its slider held at its end, in game units per second. The shapes always "
							"move in steps of 0.01."));
	editRow->Add(speedSpin, 0, wxALIGN_CENTER_VERTICAL);
	cbpcBox->Add(editRow, 0, wxEXPAND | wxALL, 4);

	gateNote = new wxStaticText(box, wxID_ANY, wxEmptyString);
	gateNote->SetForegroundColour(wxColour(200, 90, 0));
	cbpcBox->Add(gateNote, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 4);
	sizer->Add(cbpcBox, 0, wxEXPAND | wxALL, 6);

	// The presets imported into the project (File > CBPC > Import), shown only when there are some
	mixBox = new wxStaticBoxSizer(wxVERTICAL, this, _("Imported Presets"));
	wxWindow* mixParent = mixBox->GetStaticBox();
	wxStaticText* mixHelp = new wxStaticText(mixParent,
											 wxID_ANY,
											 _("Pick where each body region gets its collision shapes and its bounce from: the project or an imported preset. "
											   "Open a region (+) to pick for single bones. Names other presets write differently are taken as the skeleton's."));
	mixHelp->Wrap(FromDIP(wrapWidth));
	mixBox->Add(mixHelp, 0, wxEXPAND | wxALL, 4);
	regionPanel = new wxPanel(mixParent, wxID_ANY);
	mixBox->Add(regionPanel, 0, wxEXPAND | wxALL, 4);
	sizer->Add(mixBox, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);
	// The selected collision shape
	wxStaticBoxSizer* shapeBox = new wxStaticBoxSizer(wxVERTICAL, this, _("Collision Shape"));
	wxWindow* shapeParent = shapeBox->GetStaticBox();

	nodeInfo = new wxStaticText(shapeParent, wxID_ANY, wxEmptyString);
	shapeBox->Add(nodeInfo, 0, wxEXPAND | wxLEFT | wxRIGHT, 4);

	wxBoxSizer* shapeOptions = new wxBoxSizer(wxHORIZONTAL);
	mirrorCheck = new wxCheckBox(shapeParent, wxID_ANY, _("Mirror (L/R)"));
	mirrorCheck->SetValue(BodyPhysicsConfig.GetBoolValue("CBPC/Mirror", true));
	mirrorCheck->SetToolTip(_("Move the shape of the same number on the node of the other side the mirrored way."));
	const wxString endChoices[3] = {_("End 1"), _("End 2"), _("Both")};
	endRadio = new wxRadioBox(shapeParent, wxID_ANY, _("Capsule end"), wxDefaultPosition, wxDefaultSize, 3, endChoices, 3, wxRA_SPECIFY_COLS);
	endRadio->SetSelection(2);
	endRadio->SetToolTip(_("Which end of a capsule to change: the part before '&' in the file, the part after it, or both."));
	shapeOptions->Add(mirrorCheck, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
	shapeOptions->Add(endRadio, 1, wxEXPAND);
	shapeBox->Add(shapeOptions, 0, wxEXPAND | wxALL, 4);

	wxFlexGridSizer* sliderSizer = new wxFlexGridSizer(3, FromDIP(4), FromDIP(6));
	sliderSizer->AddGrowableCol(1);
	for (int i = 0; i < 4; i++) {
		sliderSizer->Add(new wxStaticText(shapeParent, wxID_ANY, wxGetTranslation(axisNames[i])), 0, wxALIGN_CENTER_VERTICAL);

		sliders[i] = new JoystickSlider(shapeParent);
		sliders[i]->SetToolTip(_("Hold and drag away from the middle: the further out, the faster it moves, in steps of 0.01. Let go to stop."));
		sliders[i]->SetOnGrab([this]() { OnShapeSliderGrab(); });
		sliderSizer->Add(sliders[i], 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);

		valueTexts[i] = new wxTextCtrl(shapeParent, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(86, -1)), wxTE_PROCESS_ENTER);
		valueTexts[i]->SetToolTip(_("Type a value and press Enter."));
		valueTexts[i]->Bind(wxEVT_TEXT_ENTER, [this, i](wxCommandEvent&) { OnValueEntered(i); });
		valueTexts[i]->Bind(wxEVT_KILL_FOCUS, [this, i](wxFocusEvent& event) {
			OnValueEntered(i);
			event.Skip();
		});
		sliderSizer->Add(valueTexts[i], 0, wxALIGN_CENTER_VERTICAL);
	}
	shapeBox->Add(sliderSizer, 0, wxEXPAND | wxALL, 4);

	revertButton = new wxButton(shapeParent, wxID_ANY, _("Revert Shape"));
	revertButton->SetToolTip(_("Put the selected shape, and the mirrored one, back as the file has them."));
	shapeBox->Add(revertButton, 0, wxALIGN_RIGHT | wxALL, 4);
	sizer->Add(shapeBox, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);

	// The physics settings of the selected bone
	wxStaticBoxSizer* settingsBox = new wxStaticBoxSizer(wxVERTICAL, this, _("Bone Physics"));
	wxWindow* settingsParent = settingsBox->GetStaticBox();

	boneLabel = new wxStaticText(settingsParent, wxID_ANY, wxEmptyString);
	settingsBox->Add(boneLabel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 4);
	skinLabel = new wxStaticText(settingsParent, wxID_ANY, wxEmptyString);
	skinLabel->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
	settingsBox->Add(skinLabel, 0, wxEXPAND | wxLEFT | wxRIGHT, 4);

	wxBoxSizer* settingOptions = new wxBoxSizer(wxHORIZONTAL);
	physicsMirrorCheck = new wxCheckBox(settingsParent, wxID_ANY, _("Mirror (L/R)"));
	physicsMirrorCheck->SetValue(BodyPhysicsConfig.GetBoolValue("CBPC/PhysicsMirror", true));
	physicsMirrorCheck->SetToolTip(_("Change the same setting of the bone on the other side too (LBreast and RBreast, ExtraBreast1L and ExtraBreast1R...), "
									 "unless it's picked itself. Values the two sides have opposite, like the X offsets and rotational Z, change the "
									 "opposite way."));
	allSettingsCheck = new wxCheckBox(settingsParent, wxID_ANY, _("Show all settings"));
	allSettingsCheck->SetToolTip(_("Show every setting CBPC has for the bones, not only the common ones."));
	valueModeButton = new wxRadioButton(settingsParent, wxID_ANY, _("Value"), wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
	valueModeButton->SetToolTip(_("The sliders go over the setting's range. With several bones or both weights, the first takes the value and the "
								  "others move by as much."));
	percentModeButton = new wxRadioButton(settingsParent, wxID_ANY, _("%"));
	percentModeButton->SetToolTip(_("The sliders change each value by up to 100% of what it has, more or less, up to the range's ends, and go back to "
									"the middle when let go."));
	(BodyPhysicsConfig["CBPC/EditMode"] == "Percent" ? percentModeButton : valueModeButton)->SetValue(true);
	settingOptions->Add(physicsMirrorCheck, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
	settingOptions->Add(allSettingsCheck, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
	settingOptions->AddStretchSpacer();
	settingOptions->Add(valueModeButton, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
	settingOptions->Add(percentModeButton, 0, wxALIGN_CENTER_VERTICAL);
	settingsBox->Add(settingOptions, 0, wxEXPAND | wxALL, 4);

	// The rows lay themselves out under their headings (RangeSliders)
	settingsPanel = new wxPanel(settingsParent);
	settingsBox->Add(settingsPanel, 0, wxEXPAND | wxALL, 4);

	settingSliders = std::make_unique<RangeSliders>(settingsPanel);
	settingSliders->SetMode(GetEditMode());
	settingSliders->onBegin = [this](const std::string& key) { scene->BeginEdit(ActorScene::EditCbpcPhysics, "Physics " + key, EditedSections()); };
	settingSliders->onEnd = [this]() {
		scene->EndEdit();
		UpdateFileLabels();
	};
	settingSliders->isGroupOpen = [](const wxString& group) {
		return BodyPhysicsConfig.GetBoolValue("CBPC/Open/" + RangeSliders::GroupKey(group), IsGroupOpenByDefault(group));
	};
	settingSliders->onGroupToggled = [](const wxString& group, bool open) { BodyPhysicsConfig.SetBoolValue("CBPC/Open/" + RangeSliders::GroupKey(group), open); };
	settingSliders->onResized = [this]() {
		Layout();
		FitInside();
	};

	const wxString settingsHelp = _("Hover a setting's name for what it does, its slider's range and the file its value comes from. Ctrl+click bones in "
									"the view to change several at once; only the settings they all have are shown. A value can be typed past the "
									"range in the box on the right, or as a change like +20%. A changed setting shows in bold with a mark where "
									"it was; the arrow at the end of its row, or double-clicking its thumb, puts the files' value back.");
	boneLabel->SetToolTip(settingsHelp);
	settingsPanel->SetToolTip(settingsHelp);
	sizer->Add(settingsBox, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);

	SetSizer(sizer);
	FitInside();

	tuningCheck->Bind(wxEVT_CHECKBOX, &CbpcPanel::OnTuning, this);
	for (auto button : weightButtons)
		button->Bind(wxEVT_RADIOBUTTON, [this](wxCommandEvent&) { OnWeightChoice(); });
	endRadio->Bind(wxEVT_RADIOBOX, [this](wxCommandEvent&) { UpdateValueTexts(); });
	revertButton->Bind(wxEVT_BUTTON, &CbpcPanel::OnRevert, this);
	mirrorCheck->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& event) {
		BodyPhysicsConfig.SetBoolValue("CBPC/Mirror", event.IsChecked());
		UpdateSelectionControls();
	});
	physicsMirrorCheck->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& event) {
		BodyPhysicsConfig.SetBoolValue("CBPC/PhysicsMirror", event.IsChecked());
		RebuildSettings();
	});
	auto onEditMode = [this](wxCommandEvent&) {
		BodyPhysicsConfig.SetValue("CBPC/EditMode", GetEditMode() == RangeSliders::Mode::Percent ? "Percent" : "Value");
		settingSliders->SetMode(GetEditMode());
	};
	valueModeButton->Bind(wxEVT_RADIOBUTTON, onEditMode);
	percentModeButton->Bind(wxEVT_RADIOBUTTON, onEditMode);
	speedSpin->Bind(wxEVT_SPINCTRLDOUBLE, [this](wxSpinDoubleEvent&) {
		BodyPhysicsConfig.SetValue("CBPC/EditSpeedTenths", static_cast<int>(std::lround(speedSpin->GetValue() * 10.0)));
	});
	allSettingsCheck->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) { RebuildSettings(); });

	moveTimer.SetOwner(this);
	Bind(wxEVT_TIMER, &CbpcPanel::OnMoveTimer, this);

	SyncCollision();
	SyncPhysics();
	SyncPresets();
}

CbpcPanel::~CbpcPanel() {
	moveTimer.Stop();
}

std::string CbpcPanel::SexKey() const {
	return scene->IsFemale() ? "Female" : "Male";
}

/* Physics */

void CbpcPanel::SyncPhysics() {
	genitalPanel->Sync();
	tuningCheck->SetValue(scene->IsCbpcTuningMode());

	wxString status = wxString::FromUTF8(scene->GetCbpcStatus());
	if (status.empty())
		status = _("Not simulating.");
	if (scene->IsCbpcPhysicsModified())
		status += " " + _("Unsaved changes.");

	statusText->SetLabel(status);
	statusText->SetToolTip(status);

	UpdateEditing();
	UpdateFileLabels();
	Layout();
	FitInside();
}

void CbpcPanel::UpdateEditing() {
	// CBPC is edited on the bare body, with CBPC moving it
	wxString note;
	if (scene->GetBodyMode() != BodyMode::Cbpc)
		note = _("The body's physics is SMP (SMP page), so CBPC is off. The shapes and bones can still be shown.");
	else if (scene->HasWearables())
		note = _("Editing CBPC is off while outfits are worn (hair and genitals don't count). The shapes and bones can still be shown.");

	gateNote->SetLabel(note);
	Rewrap(gateNote, FromDIP(wrapWidth));
	gateNote->Show(!note.empty());

	const bool canEdit = scene->CanEditCbpc();

	for (auto button : weightButtons)
		button->Enable(canEdit);
	settingsPanel->Enable(canEdit);
	allSettingsCheck->Enable(canEdit);
	physicsMirrorCheck->Enable(canEdit);
	UpdateSelectionControls();
}

void CbpcPanel::UpdateFileLabels() {
	// The physics: the one file it all comes from, if it does
	const std::string physicsFile = scene->GetCbpcPhysicsSourceFile();
	physicsFileLabel->SetLabel((scene->IsCbpcPhysicsModified() ? "* " : "") + wxString::FromUTF8(physicsFile.empty() ? std::string("(several files)") : physicsFile));
	physicsFileLabel->SetToolTip(physicsFile.empty() ? _("The body physics comes from several CBPConfig files. Hover a setting's name to see which.")
													 : _("All of the body physics in use comes from this file."));

	const CBPC::CollisionFile* file = scene->GetCollisionFile();
	if (!file) {
		fileLabel->SetLabel(_("No file loaded"));
		fileLabel->SetToolTip(wxEmptyString);
	}
	else {
		wxFileName name(wxString::FromUTF8(file->GetFileName()));
		const bool chosen = !BodyPhysicsConfig["CBPC/" + SexKey() + "/CollisionFile"].empty();
		wxString label = (file->IsModified() ? "* " : "") + name.GetFullName();
		if (scene->GetCollisionSetCount() > 1)
			label += " " + wxString::Format(_("+ %zu presets"), scene->GetCollisionSetCount() - 1);
		fileLabel->SetLabel(label);
		fileLabel->SetToolTip(name.GetFullPath() + "\n" + (chosen ? _("Chosen for this sex.") : _("The file CBPC gives this actor.")));
	}

	const std::string preset = scene->GetCbpcPresetFolder();
	presetLabel->SetLabel(preset.empty() ? _("(none)") : wxString::FromUTF8(preset));
	presetLabel->SetToolTip(preset.empty() ? _("No preset folder is read over the installed CBPC files.") : wxString::FromUTF8(preset));
}

void CbpcPanel::SetPhysics(bool on) {
	// CBPC doesn't move the body while its physics is SMP
	if (on && scene->GetBodyMode() != BodyMode::Cbpc)
		return;

	BodyPhysicsConfig.SetBoolValue("CBPC/Physics", on);

	if (on) {
		wxBusyCursor busy;
		std::string error;
		if (!scene->StartCbpc(&error))
			wxMessageBox(wxString::FromUTF8(error), _("CBPC Physics"), wxOK | wxICON_WARNING, this);
	}
	else {
		scene->StopCbpc();
	}

	SyncPhysics();
}

void CbpcPanel::OnTuning(wxCommandEvent& event) {
	const bool on = event.IsChecked();

	std::string error;
	if (!scene->SetCbpcTuningMode(on, error)) {
		wxMessageBox(wxString::FromUTF8(error), _("CBPC Tuning Mode"), wxOK | wxICON_ERROR, this);
		tuningCheck->SetValue(scene->IsCbpcTuningMode());
		return;
	}

	if (on)
		wxMessageBox(wxString::Format(_("Tuning mode is on: TuningMode = 1 in CBPCMasterConfig.txt and Tuning.rate %d in %s, in Mod Organizer's overwrite folder.\n\n"
										"CBPC reads its settings when the game starts, so start the game again once, or type 'cbpc reload' in the "
										"console. From then on it reads the CBPC files again every 2 seconds, so what you save here shows up in the "
										"game shortly after switching back to it.\n\nTurn it off here when you're done."),
									  120,
									  "CBPConfig_zzz_BodyPhysicsTuning.txt"),
					 _("CBPC Tuning Mode"),
					 wxOK | wxICON_INFORMATION,
					 this);

	SyncPhysics();
}

void CbpcPanel::TogglePhysics() {
	SetPhysics(!scene->IsCbpcRunning());
}

void CbpcPanel::ResetPhysics() {
	scene->ResetPhysics();
}

void CbpcPanel::ReloadCbpc() {
	if (!ConfirmDiscard())
		return;

	wxBusyCursor busy;
	std::string error;
	if (!scene->ReloadCbpc(&error))
		wxMessageBox(wxString::FromUTF8(error), _("CBPC"), wxOK | wxICON_WARNING, this);

	shownSection.clear();
	SyncCollision();
	SyncPhysics();
}

bool CbpcPanel::SavePhysics() {
	if (!scene->EnsureCbpcConfig())
		return false;

	const std::vector<SaveFile> files = scene->GetCbpcPhysicsSaveFiles();
	const bool preset = !scene->GetCbpcPresetFolder().empty();
	if (files.empty() && !preset) {
		wxMessageBox(_("The CBPC physics has no changes to save."), _("Save CBPC Physics"), wxOK | wxICON_INFORMATION, this);
		return true;
	}

	SaveTarget target = SaveTarget::Overwrite;
	bool aio = false;
	if (!AskSaveTarget(this, _("Save CBPC Physics"), files, scene->GetOverwriteFolder(), target, preset && !scene->IsCbpcPresetFile() ? &aio : nullptr))
		return false;

	wxBusyCursor busy;
	std::string error;
	const bool ok = aio ? scene->SaveCbpcPresetAio(target, error) : scene->SaveCbpcPhysics(target, error);
	if (!ok) {
		wxMessageBox(wxString::FromUTF8(error), _("Save CBPC Physics"), wxOK | wxICON_ERROR, this);
		return false;
	}

	shownSection.clear();
	SyncCollision();
	SyncPhysics();
	return true;
}

void CbpcPanel::SavePhysicsAs() {
	if (!scene->EnsureCbpcConfig())
		return;

	const wxString folder = scene->GetCbpcPresetFolder().empty() ? wxString::FromUTF8(scene->GetPluginFolder()) : wxString::FromUTF8(scene->GetCbpcPresetFolder());
	wxFileDialog dlg(this,
					 _("Save CBPC Physics As"),
					 folder,
					 scene->IsFemale() ? "CBPConfig_zz_Preset_AIO_F.txt" : "CBPConfig_zz_Preset_AIO_M.txt",
					 _("CBPC physics config (CBPConfig*.txt)|CBPConfig*.txt|Text files (*.txt)|*.txt|All files (*.*)|*.*"),
					 wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
	if (dlg.ShowModal() != wxID_OK)
		return;

	std::string error;
	if (!scene->SaveCbpcPhysicsAs(dlg.GetPath().ToUTF8().data(), error)) {
		wxMessageBox(wxString::FromUTF8(error), _("CBPC Physics"), wxOK | wxICON_ERROR, this);
		return;
	}

	if (!wxFileName(dlg.GetPath()).GetFullName().Lower().StartsWith("cbpconfig"))
		wxMessageBox(_("CBPC only reads physics files whose names start with CBPConfig, so rename it before using it in the game."),
					 _("CBPC Physics"),
					 wxOK | wxICON_INFORMATION,
					 this);
}

void CbpcPanel::LoadPresetFolder() {
	if (!SaveOrDiscard())
		return;

	wxString start = wxString::FromUTF8(scene->GetCbpcPresetFolder());
	if (start.empty())
		start = wxGetApp().FindMo2ModsFolder();

	wxDirDialog dlg(this, _("Choose a folder of CBPC files: a CBPC preset mod, or its SKSE\\Plugins folder"), start, wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
	if (dlg.ShowModal() != wxID_OK)
		return;

	wxBusyCursor busy;
	std::string error;
	BodyPhysicsConfig.SetValue("CBPC/" + SexKey() + "/CollisionFile", "");
	if (!scene->SetCbpcPresetFolder(dlg.GetPath().ToUTF8().data(), &error))
		wxMessageBox(wxString::FromUTF8(error), _("CBPC Preset Folder"), wxOK | wxICON_WARNING, this);

	shownSection.clear();
	SyncCollision();
	SyncPhysics();
}

void CbpcPanel::UnloadPresetFolder() {
	if (scene->GetCbpcPresetFolder().empty() || !SaveOrDiscard())
		return;

	wxBusyCursor busy;
	std::string error;
	BodyPhysicsConfig.SetValue("CBPC/" + SexKey() + "/CollisionFile", "");
	if (!scene->SetCbpcPresetFolder(std::string(), &error))
		wxMessageBox(wxString::FromUTF8(error), _("CBPC Preset Folder"), wxOK | wxICON_WARNING, this);

	shownSection.clear();
	SyncCollision();
	SyncPhysics();
}

/* Collision file */

void CbpcPanel::LoadActorCollisionFile() {
	const bool asked = changesHandled;
	changesHandled = false;

	// No physics chosen yet
	if (scene->IsPhysicsHeld()) {
		shownSection.clear();
		SyncCollision();
		SyncPhysics();
		return;
	}

	// The other sex has a file of its own, so changes to this one would be lost
	if (scene->IsCollisionModified() && !asked) {
		const CBPC::CollisionFile* file = scene->GetCollisionFile();
		if (wxMessageBox(wxString::Format(_("Save the changes to the collision file?\n%s"), wxString::FromUTF8(file->GetFileName())),
						 _("CBPC Collision"),
						 wxYES_NO | wxICON_QUESTION,
						 this) == wxYES)
			SaveCollision();
	}

	// A preset's file for the actor, else the one loaded last time, else the load order's
	std::string fileName = scene->FindActorCollisionFile();
	if (fileName.empty() || !scene->IsInCbpcPresetFolder(fileName)) {
		const std::string saved = BodyPhysicsConfig["CBPC/" + SexKey() + "/CollisionFile"];
		if (!saved.empty() && wxFileExists(wxString::FromUTF8(saved)))
			fileName = saved;
	}

	if (fileName.empty())
		wxLogWarning("No CBPC collision config file was found in '%s'.", wxString::FromUTF8(scene->GetPluginFolder()));
	else
		LoadFile(fileName);

	scene->EnsureCbpcConfig();

	// The simulation was running for the actor before
	if (BodyPhysicsConfig.GetBoolValue("CBPC/Physics") && !scene->IsCbpcRunning() && scene->GetBodyMode() == BodyMode::Cbpc)
		scene->StartCbpc();

	shownSection.clear();
	SyncCollision();
	SyncPhysics();
}

bool CbpcPanel::LoadFile(const std::string& fileName) {
	wxBusyCursor busy;
	std::string error;
	if (!scene->LoadCollisionFile(fileName, error)) {
		wxMessageBox(wxString::Format(_("The CBPC collision config could not be loaded:\n%s\n\n%s"), wxString::FromUTF8(fileName), wxString::FromUTF8(error)),
					 _("CBPC Collision"),
					 wxOK | wxICON_ERROR,
					 this);
		return false;
	}

	SyncCollision();
	return true;
}

bool CbpcPanel::ConfirmDiscard() {
	if (!scene->IsCollisionModified() && !scene->IsCbpcPhysicsModified())
		return true;

	return wxMessageBox(_("The collision file or the physics has unsaved changes. Discard them?"), _("CBPC"), wxYES_NO | wxNO_DEFAULT | wxICON_WARNING, this) == wxYES;
}

bool CbpcPanel::SaveOrDiscard() {
	if (!scene->IsCollisionModified() && !scene->IsCbpcPhysicsModified())
		return true;


	if (scene->IsCollisionModified()) {
		const int answer = wxMessageBox(wxString::Format(_("Save the changes to the collision file?\n%s"), wxString::FromUTF8(scene->GetCollisionFile()->GetFileName())),
										_("CBPC Collision"),
										wxYES_NO | wxCANCEL | wxICON_QUESTION,
										this);
		if (answer == wxCANCEL)
			return false;
		if (answer == wxYES && !SaveCollision())
			return false;
	}

	if (scene->IsCbpcPhysicsModified()) {
		const int answer = wxMessageBox(_("Save the changes to the CBPC physics?"), _("CBPC Physics"), wxYES_NO | wxCANCEL | wxICON_QUESTION, this);
		if (answer == wxCANCEL)
			return false;
		if (answer == wxYES && !SavePhysics())
			return false;
	}

	return true;
}

void CbpcPanel::LoadCollisionDialog() {
	if (scene->IsCollisionModified() &&
		wxMessageBox(_("The collision file has unsaved changes. Discard them?"), _("CBPC Collision"), wxYES_NO | wxNO_DEFAULT | wxICON_WARNING, this) != wxYES)
		return;

	wxString folder = wxString::FromUTF8(scene->GetPluginFolder());
	wxString name;
	if (const CBPC::CollisionFile* file = scene->GetCollisionFile()) {
		wxFileName current(wxString::FromUTF8(file->GetFileName()));
		folder = current.GetPath();
		name = current.GetFullName();
	}

	wxFileDialog dlg(this,
					 _("Load CBPC Collision Config"),
					 folder,
					 name,
					 _("CBPC collision config (CBPCollisionConfig*.txt)|CBPCollisionConfig*.txt;CBPCollisionConfig*.ini|Text files (*.txt)|*.txt|All files (*.*)|*.*"),
					 wxFD_OPEN | wxFD_FILE_MUST_EXIST);
	if (dlg.ShowModal() != wxID_OK)
		return;

	const std::string fileName = dlg.GetPath().ToUTF8().data();
	if (LoadFile(fileName))
		BodyPhysicsConfig.SetValue("CBPC/" + SexKey() + "/CollisionFile", fileName);
}

void CbpcPanel::LoadActorsFile() {
	if (scene->IsCollisionModified() &&
		wxMessageBox(_("The collision file has unsaved changes. Discard them?"), _("CBPC Collision"), wxYES_NO | wxNO_DEFAULT | wxICON_WARNING, this) != wxYES)
		return;

	BodyPhysicsConfig.SetValue("CBPC/" + SexKey() + "/CollisionFile", "");

	const std::string fileName = scene->FindActorCollisionFile();
	if (fileName.empty()) {
		wxMessageBox(wxString::Format(_("No CBPC collision config file was found in:\n%s"), wxString::FromUTF8(scene->GetPluginFolder())), _("CBPC Collision"), wxOK | wxICON_WARNING, this);
		return;
	}

	LoadFile(fileName);
}

bool CbpcPanel::SaveTo(const std::string& fileName) {
	std::string error;
	if (!scene->SaveCollisionFile(fileName, error)) {
		wxMessageBox(wxString::Format(_("The CBPC collision config could not be saved:\n%s\n\n%s"), wxString::FromUTF8(fileName), wxString::FromUTF8(error)),
					 _("CBPC Collision"),
					 wxOK | wxICON_ERROR,
					 this);
		return false;
	}

	SyncCollision();
	return true;
}

bool CbpcPanel::SaveCollision() {
	const CBPC::CollisionFile* file = scene->GetCollisionFile();
	if (!file)
		return false;

	const bool preset = !scene->GetCbpcPresetFolder().empty();
	wxString title = _("Save CBPC Collisions");
	if (file->GetKind() == CBPC::CollisionFile::Kind::General)
		title += " " + _("(the general file: every actor without a file of its own uses it)");

	SaveTarget target = SaveTarget::Overwrite;
	bool aio = false;
	if (!AskSaveTarget(this, title, scene->GetCollisionSaveFiles(), scene->GetOverwriteFolder(), target, preset && !scene->IsCbpcPresetFile() ? &aio : nullptr))
		return false;

	wxBusyCursor busy;
	std::string error;
	const bool ok = aio ? scene->SaveCbpcPresetAio(target, error) : scene->SaveCollision(target, error);
	if (!ok) {
		wxMessageBox(wxString::Format(_("The CBPC collision config could not be saved:\n%s"), wxString::FromUTF8(error)), _("CBPC Collision"), wxOK | wxICON_ERROR, this);
		return false;
	}

	if (const CBPC::CollisionFile* saved = scene->GetCollisionFile())
		BodyPhysicsConfig.SetValue("CBPC/" + SexKey() + "/CollisionFile", saved->GetFileName());
	SyncCollision();
	SyncPhysics();
	return true;
}

void CbpcPanel::SaveCollisionAs() {
	const CBPC::CollisionFile* file = scene->GetCollisionFile();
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

	const std::string fileName = dlg.GetPath().ToUTF8().data();
	if (SaveTo(fileName))
		BodyPhysicsConfig.SetValue("CBPC/" + SexKey() + "/CollisionFile", fileName);
}

/* Presets added to the project */

void CbpcPanel::AddCollisionPresets() {
	if (!scene->GetCollisionFile()) {
		wxMessageBox(_("Load the actor's collision file first; the presets are added over it."), _("Add to Project"), wxOK | wxICON_INFORMATION, this);
		return;
	}

	wxString start = wxGetApp().FindMo2ModsFolder();
	if (start.empty())
		start = wxString::FromUTF8(scene->GetPluginFolder());
	wxFileDialog dlg(this,
					 _("Add CBPC Collision Presets to the Project"),
					 wxString::FromUTF8(BodyPhysicsConfig["CBPC/LastPresetFolder"]).empty() ? start : wxString::FromUTF8(BodyPhysicsConfig["CBPC/LastPresetFolder"]),
					 wxEmptyString,
					 _("CBPC collision config (CBPCollisionConfig*.txt)|CBPCollisionConfig*.txt;CBPCollisionConfig*.ini|Text files (*.txt)|*.txt|All files (*.*)|*.*"),
					 wxFD_OPEN | wxFD_FILE_MUST_EXIST | wxFD_MULTIPLE);
	if (dlg.ShowModal() != wxID_OK)
		return;

	wxArrayString paths;
	dlg.GetPaths(paths);
	if (!paths.empty())
		BodyPhysicsConfig.SetValue("CBPC/LastPresetFolder", wxFileName(paths[0]).GetPath().ToUTF8().data());

	wxBusyCursor busy;
	wxString errors;
	for (auto& path : paths) {
		std::string error;
		if (!scene->AddCollisionPreset(path.ToUTF8().data(), error))
			errors += path + ": " + wxString::FromUTF8(error) + "\n";
	}
	if (!errors.empty())
		wxMessageBox(errors, _("Add to Project"), wxOK | wxICON_WARNING, this);

	SyncPresets();
	SyncCollision();
}

void CbpcPanel::AddPhysicsPresets() {
	wxString start = wxGetApp().FindMo2ModsFolder();
	if (start.empty())
		start = wxString::FromUTF8(scene->GetPluginFolder());
	wxFileDialog dlg(this,
					 _("Add CBPC Physics Presets to the Project"),
					 wxString::FromUTF8(BodyPhysicsConfig["CBPC/LastPresetFolder"]).empty() ? start : wxString::FromUTF8(BodyPhysicsConfig["CBPC/LastPresetFolder"]),
					 wxEmptyString,
					 _("CBPC physics config (CBPConfig*.txt)|CBPConfig*.txt;CBPConfig*.ini|Text files (*.txt)|*.txt|All files (*.*)|*.*"),
					 wxFD_OPEN | wxFD_FILE_MUST_EXIST | wxFD_MULTIPLE);
	if (dlg.ShowModal() != wxID_OK)
		return;

	wxArrayString paths;
	dlg.GetPaths(paths);
	if (!paths.empty())
		BodyPhysicsConfig.SetValue("CBPC/LastPresetFolder", wxFileName(paths[0]).GetPath().ToUTF8().data());

	wxBusyCursor busy;
	wxString errors;
	for (auto& path : paths) {
		std::string error;
		if (!scene->AddPhysicsPreset(path.ToUTF8().data(), error))
			errors += path + ": " + wxString::FromUTF8(error) + "\n";
	}
	if (!errors.empty())
		wxMessageBox(errors, _("Add to Project"), wxOK | wxICON_WARNING, this);

	SyncPresets();
}

void CbpcPanel::RemoveAddedPresets() {
	if (!scene->HasAddedPresets())
		return;

	if (wxMessageBox(_("Take the added presets out of the project? The collision shapes go back to the project's file, with the changes made to it, and the "
					   "physics sections taken from presets go back to the installed values."),
					 _("Remove Added Presets"),
					 wxYES_NO | wxICON_QUESTION,
					 this) != wxYES)
		return;

	scene->RemoveAddedPresets();
	shownSection.clear();
	SyncPresets();
	SyncCollision();
	SyncPhysics();
}

void CbpcPanel::ImportPresetFolder() {
	wxString start = wxString::FromUTF8(BodyPhysicsConfig["CBPC/LastPresetFolder"]);
	if (start.empty())
		start = wxGetApp().FindMo2ModsFolder();
	wxDirDialog dlg(this, _("Choose a CBPC preset to import: a mod's folder, or a folder of CBPC files"), start, wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
	if (dlg.ShowModal() != wxID_OK)
		return;

	BodyPhysicsConfig.SetValue("CBPC/LastPresetFolder", dlg.GetPath().ToUTF8().data());
	wxBusyCursor busy;
	std::string error;
	if (!scene->ImportCbpcPreset(dlg.GetPath().ToUTF8().data(), error))
		wxMessageBox(wxString::FromUTF8(error), _("Import Preset"), wxOK | wxICON_WARNING, this);
	SyncPresets();
	SyncCollision();
	SyncPhysics();
}

void CbpcPanel::SyncPresets() {
	const bool mix = scene->GetMixSourceCount() > 1;
	FillRegionTable();

	GetSizer()->Show(mixBox, mix, true);
	Layout();
	FitInside();
}

void CbpcPanel::FillRegionTable() {
	regionPanel->Freeze();
	regionPanel->DestroyChildren();

	const size_t sources = scene->GetMixSourceCount();
	if (sources < 2) {
		regionPanel->SetSizer(nullptr);
		regionPanel->Thaw();
		return;
	}

	wxFlexGridSizer* grid = new wxFlexGridSizer(static_cast<int>(sources) + 1, FromDIP(3), FromDIP(8));

	// The sources over their columns, short, with the whole name in the tip
	grid->Add(new wxStaticText(regionPanel, wxID_ANY, wxEmptyString));
	for (size_t s = 0; s < sources; s++) {
		const wxString full = wxString::FromUTF8(scene->GetMixSourceLabel(s));
		wxString shown = s == 0 ? _("Project") : full;
		if (shown.length() > 14)
			shown = shown.Left(13) + wxString::FromUTF8("\xE2\x80\xA6");
		wxStaticText* header = new wxStaticText(regionPanel, wxID_ANY, shown);
		header->SetToolTip(full);
		header->SetFont(header->GetFont().Bold());
		grid->Add(header, 0, wxALIGN_CENTER_HORIZONTAL);
	}

	const bool canEdit = scene->CanEditCbpc();
	auto addRow = [&](wxWindow* label, int chosen, const std::function<bool(size_t)>& has, const std::function<void(size_t)>& pick) {
		grid->Add(label, 0, wxALIGN_CENTER_VERTICAL);
		for (size_t s = 0; s < sources; s++) {
			wxRadioButton* radio = new wxRadioButton(regionPanel, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, s == 0 ? wxRB_GROUP : 0);
			radio->SetValue(static_cast<int>(s) == chosen);
			radio->Enable(canEdit && has(s));
			radio->SetToolTip(has(s) ? wxString::Format(_("Take it from %s"), wxString::FromUTF8(scene->GetMixSourceLabel(s))) : _("This source has nothing for it."));
			radio->Bind(wxEVT_RADIOBUTTON, [pick, s, this](wxCommandEvent&) { CallAfter([pick, s]() { pick(s); }); });
			grid->Add(radio, 0, wxALIGN_CENTER);
		}
	};

	for (auto region : scene->GetMixRegions()) {
		const int key = static_cast<int>(region);
		const bool open = openRegions.count(key) > 0;
		const wxString name = wxGetTranslation(ActorScene::RegionName(region));
		const int chosen = scene->GetRegionSource(region);

		wxButton* toggle = new wxButton(regionPanel, wxID_ANY, (open ? wxString::FromUTF8("\xE2\x88\x92 ") : wxString("+ ")) + name + (chosen < 0 ? _(" (mixed)") : wxString()), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT | wxBU_LEFT | wxBORDER_NONE);
		toggle->SetToolTip(open ? _("Close the region's bones.") : _("Open the region, to pick for its bones one by one."));
		toggle->Bind(wxEVT_BUTTON, [this, key](wxCommandEvent&) {
			if (openRegions.count(key))
				openRegions.erase(key);
			else
				openRegions.insert(key);
			CallAfter([this]() { SyncPresets(); });
		});
		addRow(toggle, chosen, [this, region](size_t s) { return scene->SourceHasRegion(s, region); }, [this, region](size_t s) {
			scene->SetRegionSource(region, s);
			shownSection.clear();
			SyncPresets();
			SyncCollision();
			SyncPhysics();
		});

		if (!open)
			continue;
		for (auto& node : scene->GetRegionNodes(region)) {
			wxStaticText* label = new wxStaticText(regionPanel, wxID_ANY, "      " + wxString::FromUTF8(node));
			const std::string section = scene->GetCbpcSection(node);
			label->SetToolTip(section.empty() ? _("Only collision shapes: CBPC doesn't move this bone for the actor.") : wxString::Format(_("Its bounce is the section %s, which other bones may share."), wxString::FromUTF8(section)));
			const std::string nodeName = node;
			addRow(label, scene->GetNodeSource(node), [this, nodeName](size_t s) { return scene->SourceHasNode(s, nodeName); }, [this, nodeName](size_t s) {
				scene->SetNodeSource(nodeName, s);
				shownSection.clear();
				SyncPresets();
				SyncCollision();
				SyncPhysics();
			});
		}
	}

	regionPanel->SetSizer(grid);
	regionPanel->Layout();
	regionPanel->Thaw();
}
/* Shapes */

void CbpcPanel::SyncCollision() {
	UpdateEditing();
	UpdateFileLabels();
	RebuildSettings();
	if (scene->GetMixSourceCount() > 1)
		FillRegionTable();
}
bool CbpcPanel::HasSelection(int& nodeIndex, int& shapeIndex) const {
	nodeIndex = -1;
	shapeIndex = -1;
	if (!scene->GetCollisionFile())
		return false;

	scene->GetCollisionSelection(nodeIndex, shapeIndex);
	return nodeIndex >= 0 && shapeIndex >= 0;
}

int CbpcPanel::GetEnds() const {
	switch (endRadio->GetSelection()) {
		case 0: return 1;
		case 1: return 2;
		default: return 3;
	}
}

int CbpcPanel::GetWeightChoice() const {
	for (int i = 0; i < 3; i++)
		if (weightButtons[i]->GetValue())
			return i;
	return 2;
}

int CbpcPanel::GetWeights() const {
	switch (GetWeightChoice()) {
		case 0: return 1;
		case 1: return 2;
		default: return 3;
	}
}

void CbpcPanel::UpdateSelectionControls() {
	int nodeIndex = -1;
	int shapeIndex = -1;
	const bool selected = HasSelection(nodeIndex, shapeIndex);
	const bool canEdit = scene->CanEditCbpc();

	bool capsule = false;
	wxString info = _("Click a shape in the view to select it (Ctrl+click for more), or a bone in Show: Physics. Right click for adding, deleting and "
					  "hiding shapes.");

	if (selected) {
		auto& nodes = scene->GetCollisionFile()->GetNodes();
		auto& node = nodes[nodeIndex];
		capsule = node.shapes[shapeIndex].capsule;

		const int mirrorNode = scene->GetCollisionMirrorNode(nodeIndex);
		const bool mirrorHasShape = mirrorNode >= 0 && static_cast<size_t>(shapeIndex) < nodes[mirrorNode].shapes.size();

		scene->EnsureCbpcConfig();
		info = wxString::FromUTF8(scene->DescribeCollisionShape(nodeIndex, shapeIndex));
		info += "\n" + wxString::Format(_("Line %zu, scale weight %s."), node.shapes[shapeIndex].line + 1, FormatValue(node.scaleWeight));
		if (mirrorHasShape)
			info += " " + wxString::Format(_("Other side: %s"), wxString::FromUTF8(nodes[mirrorNode].name));
		else
			info += " " + _("No shape on the other side.");

		const size_t more = scene->GetSelectedShapes().size();
		if (more > 1)
			info += "\n" + wxString::Format(_("%zu shapes selected (right click to delete or hide them); the sliders edit this one."), more);
	}
	else if (!scene->GetSelectedBone().empty()) {
		info = wxString::Format(_("The bone '%s' has no collision shape."), wxString::FromUTF8(scene->GetSelectedBone()));
	}

	nodeInfo->SetLabel(info);
	Rewrap(nodeInfo, FromDIP(wrapWidth));

	const bool editShape = selected && canEdit;
	endRadio->Enable(editShape && capsule);
	mirrorCheck->Enable(editShape);
	revertButton->Enable(editShape);
	for (int i = 0; i < 4; i++) {
		sliders[i]->Enable(editShape);
		valueTexts[i]->Enable(editShape);
	}

	UpdateValueTexts();
	UpdateFileLabels();
	Layout();
	FitInside();
}

void CbpcPanel::UpdateValueTexts() {
	int nodeIndex = -1;
	int shapeIndex = -1;
	if (!HasSelection(nodeIndex, shapeIndex)) {
		for (auto text : valueTexts)
			text->ChangeValue(wxEmptyString);
		return;
	}

	const auto& shape = scene->GetCollisionFile()->GetNodes()[nodeIndex].shapes[shapeIndex];
	const int ends = shape.capsule ? GetEnds() : 1;
	const int weights = GetWeights();

	// One value can be typed over. With both weights or both ends chosen, the values are listed: "weight 0 | weight 100",
	// and the ends of a capsule joined by " & " like in the file.
	const bool single = (ends == 1 || ends == 2) && (weights == 1 || weights == 2);

	for (int axis = 0; axis < 4; axis++) {
		auto valueOf = [&](int e, int w) {
			const auto& point = shape.points[e];
			return FormatValue(axis == 0 ? point.offset[w].x : axis == 1 ? point.offset[w].y : axis == 2 ? point.offset[w].z : point.radius[w]);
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

		// Don't overwrite what's being typed. A box that only has the focus follows the value, or leaving it
		// would put its old number back.
		if (!valueTexts[axis]->HasFocus() || !valueTexts[axis]->IsModified()) {
			valueTexts[axis]->ChangeValue(text);
			valueTexts[axis]->DiscardEdits();
		}

		valueTexts[axis]->SetEditable(single);
	}
}

void CbpcPanel::OnValueEntered(int axis) {
	int nodeIndex = -1;
	int shapeIndex = -1;
	if (!HasSelection(nodeIndex, shapeIndex) || !valueTexts[axis]->IsEditable() || !scene->CanEditCbpc())
		return;

	// Only what was typed is a value to set
	if (!valueTexts[axis]->IsModified())
		return;
	valueTexts[axis]->DiscardEdits();

	const auto& shape = scene->GetCollisionFile()->GetNodes()[nodeIndex].shapes[shapeIndex];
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
	// The box shows three decimals: the text it showed given back, as on leaving the box, changes nothing
	if (std::fabs(value - current) < 1e-6f || CBPC::CollisionFile::FormatNumber(value) == CBPC::CollisionFile::FormatNumber(current))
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

	scene->BeginEdit(ActorScene::EditCollision, "Collision shape");
	scene->EditCollisionShape(nodeIndex, shapeIndex, ends, weights, offsetChange, radiusChange, mirrorCheck->GetValue(), true);
	scene->EndEdit();

	valueTexts[axis]->ChangeValue(wxEmptyString);
	UpdateValueTexts();
	UpdateFileLabels();
}

void CbpcPanel::OnShapeSliderGrab() {
	scene->BeginEdit(ActorScene::EditCollision, "Collision shape");
	lastTick = wxGetLocalTimeMillis();
	if (!moveTimer.IsRunning())
		moveTimer.Start(30);
}

void CbpcPanel::OnMoveTimer(wxTimerEvent& WXUNUSED(event)) {
	bool anyHeld = false;
	for (auto slider : sliders)
		if (slider->IsHeld())
			anyHeld = true;

	if (!anyHeld || !scene->CanEditCbpc()) {
		moveTimer.Stop();
		for (auto& pending : pendingMoves)
			pending = 0.0f;

		// The slider let go ends the step that undoes
		scene->EndEdit();
		UpdateFileLabels();
		return;
	}

	const wxLongLong now = wxGetLocalTimeMillis();
	const float seconds = std::min(static_cast<float>((now - lastTick).ToDouble()) / 1000.0f, 0.1f);
	lastTick = now;

	// The shape
	int nodeIndex = -1;
	int shapeIndex = -1;
	if (HasSelection(nodeIndex, shapeIndex)) {
		const float speed = static_cast<float>(speedSpin->GetValue());
		float changes[4];
		for (int i = 0; i < 4; i++)
			changes[i] = TakeSteps(pendingMoves[i], sliders[i]->GetSpeedFactor(), speed, seconds);

		const Vector3 offsetChange(changes[0], changes[1], changes[2]);
		if (changes[0] != 0.0f || changes[1] != 0.0f || changes[2] != 0.0f || changes[3] != 0.0f) {
			const auto& shape = scene->GetCollisionFile()->GetNodes()[nodeIndex].shapes[shapeIndex];
			scene->EditCollisionShape(nodeIndex, shapeIndex, shape.capsule ? GetEnds() : 1, GetWeights(), offsetChange, changes[3], mirrorCheck->GetValue());
			UpdateValueTexts();
			UpdateFileLabels();
		}
	}
}

void CbpcPanel::SetActorWeight(int weight) {
	view->SetWeight(weight);
	scene->SetWeight(weight);
	BodyPhysicsConfig.SetValue("Actor/Weight", weight);
}

void CbpcPanel::OnWeightChoice() {
	// The body and the shapes are shown at the weight being edited
	const int selection = GetWeightChoice();
	if (selection == 0 || selection == 1)
		SetActorWeight(selection == 0 ? 0 : 100);

	UpdateValueTexts();
	RebuildSettings();
}

void CbpcPanel::OnRevert(wxCommandEvent& WXUNUSED(event)) {
	int nodeIndex = -1;
	int shapeIndex = -1;
	if (!HasSelection(nodeIndex, shapeIndex))
		return;

	scene->BeginEdit(ActorScene::EditCollision, "Revert shape");
	scene->RevertCollisionShape(nodeIndex, shapeIndex, mirrorCheck->GetValue());
	scene->EndEdit();
	UpdateValueTexts();
	UpdateFileLabels();
}

/* Bone physics */

RangeSliders::Mode CbpcPanel::GetEditMode() const {
	return percentModeButton->GetValue() ? RangeSliders::Mode::Percent : RangeSliders::Mode::Value;
}

namespace {
// The other side's setting, decided when a change starts: shared by the target's get, set and begin
struct CbpcMirrorState {
	std::string key;
	float sign = 1.0f;
};
}

std::vector<std::string> CbpcPanel::EditedSections() const {
	std::vector<std::string> sections;
	auto add = [&sections](const std::string& section) {
		if (!section.empty() && std::find(sections.begin(), sections.end(), section) == sections.end())
			sections.push_back(section);
	};
	for (auto& bone : scene->GetSelectedBones())
		add(scene->GetCbpcSection(bone));
	if (physicsMirrorCheck->GetValue())
		for (auto& bone : scene->GetSelectedBones())
			add(scene->GetCbpcMirrorSection(bone));
	return sections;
}

void CbpcPanel::RebuildSettings() {
	// Not while a slider is held: it would be destroyed under the mouse
	if (settingSliders->IsChanging())
		return;

	const auto bones = scene->GetSelectedBones();
	const bool all = allSettingsCheck->GetValue();
	const bool mirror = physicsMirrorCheck->GetValue();
	const int weights = GetWeights();

	// The sections of the bones picked, and the other side's of each
	std::vector<std::string> sections;
	std::vector<std::string> mirrorOf;
	std::vector<std::string> unmoved;
	for (auto& bone : bones) {
		const std::string section = scene->GetCbpcSection(bone);
		if (section.empty()) {
			unmoved.push_back(bone);
			continue;
		}
		if (std::find(sections.begin(), sections.end(), section) != sections.end())
			continue;
		sections.push_back(section);
		mirrorOf.push_back(mirror ? scene->GetCbpcMirrorSection(bone) : std::string());
	}

	if (bones.empty()) {
		boneLabel->SetLabel(_("Select a bone or a collision shape: click it in the view, Ctrl+click for more bones. Show: Physics shows the bones CBPC moves."));
	}
	else if (bones.size() == 1 && sections.empty()) {
		boneLabel->SetLabel(wxString::Format(_("CBPC doesn't move '%s' for this actor."), wxString::FromUTF8(bones.front())));
	}
	else if (bones.size() == 1) {
		wxString label = wxString::Format(_("%s  (settings '%s')"), wxString::FromUTF8(bones.front()), wxString::FromUTF8(sections.front()));
		const std::string other = scene->GetCbpcMirrorSection(bones.front());
		if (!other.empty())
			label += "\n" + wxString::Format(_("Other side: '%s'"), wxString::FromUTF8(other));
		boneLabel->SetLabel(label);
	}
	else {
		wxString names;
		for (auto& section : sections)
			names += (names.empty() ? "" : ", ") + wxString::FromUTF8(section);
		wxString label = wxString::Format(_("%zu bones picked, settings: %s"), bones.size(), names.empty() ? _("(none)") : names);
		if (!unmoved.empty())
			label += "\n" + wxString::Format(_("%zu of them CBPC doesn't move for this actor."), unmoved.size());
		boneLabel->SetLabel(label);
	}
	Rewrap(boneLabel, FromDIP(wrapWidth));

	// How much of the skin follows the bone, which the collision shapes on it follow all the way
	if (bones.size() == 1) {
		const float skin = scene->GetBoneSkinWeight(bones.front());
		skinLabel->SetLabel(wxString::Format(_("The skin moves with this bone by up to %d%%; its collision shapes move with it fully."), static_cast<int>(std::lround(skin * 100.0f))));
		skinLabel->SetToolTip(_("A vertex of the body is moved by several bones, each by its weight. The collision shapes sit on the bone itself, "
								"so they move as far as the bone does, the same as in the game, while the skin moves only by the share of it this "
								"bone and the bones below it have."));
		Rewrap(skinLabel, FromDIP(wrapWidth));
	}
	skinLabel->Show(bones.size() == 1);

	// What the rows are for; the same rows only take the values again
	std::string signature = std::to_string(weights) + (all ? "a" : "") + (mirror ? "m" : "") + "|";
	for (size_t i = 0; i < sections.size(); i++)
		signature += sections[i] + ">" + mirrorOf[i] + ";";

	if (signature == shownSection && (settingSliders->RowCount() > 0 || sections.empty())) {
		settingSliders->Sync();
		settingsPanel->Enable(scene->CanEditCbpc());
		return;
	}
	shownSection = signature;

	Freeze();

	std::vector<RangeSliders::Row> rows;
	if (!sections.empty()) {
		// The settings all the sections have: the common ones in their order, then the rest by name
		auto keys = scene->GetCbpcSettingKeys(sections.front());
		for (size_t i = 1; i < sections.size(); i++) {
			const auto more = scene->GetCbpcSettingKeys(sections[i]);
			keys.erase(std::remove_if(keys.begin(), keys.end(), [&more](const std::string& key) { return std::find(more.begin(), more.end(), key) == more.end(); }), keys.end());
		}

		std::vector<std::string> shown;
		for (auto& setting : commonSettings)
			if (std::find(keys.begin(), keys.end(), setting.first) != keys.end())
				shown.push_back(setting.first);
		if (all)
			for (auto& key : keys)
				if (!IsCommonSetting(key))
					shown.push_back(key);

		// The weights the sliders change
		std::vector<int> weightBits;
		if (weights & 1)
			weightBits.push_back(1);
		if (weights & 2)
			weightBits.push_back(2);

		auto valueAt = [](float value0, float value100, int bit) { return bit == 2 ? value100 : value0; };

		// Every value a setting's row changes: the picked sections' at the weights, and the other side's sections'
		auto makeTargets = [&](const std::string& key) {
			std::vector<RangeSliders::Target> targets;
			for (auto& section : sections) {
				for (int bit : weightBits) {
					RangeSliders::Target target;
					target.get = [this, section, key, bit, valueAt](float& value) {
						float value0 = 0.0f;
						float value100 = 0.0f;
						if (!scene->GetCbpcSetting(section, key, value0, value100))
							return false;
						value = valueAt(value0, value100, bit);
						return true;
					};
					target.set = [this, section, key, bit](float value) { scene->SetCbpcSetting(section, key, bit, value); };
					target.original = [this, section, key, bit, valueAt](float& value) {
						float value0 = 0.0f;
						float value100 = 0.0f;
						if (!scene->GetCbpcSettingOriginal(section, key, value0, value100))
							return false;
						value = valueAt(value0, value100, bit);
						return true;
					};
					targets.push_back(std::move(target));
				}
			}

			// The other side's sections that aren't picked themselves
			for (size_t i = 0; i < sections.size(); i++) {
				const std::string& section = sections[i];
				const std::string& other = mirrorOf[i];
				if (other.empty() || std::find(sections.begin(), sections.end(), other) != sections.end())
					continue;

				for (int bit : weightBits) {
					auto state = std::make_shared<CbpcMirrorState>();
					if (!scene->GetCbpcSettingMirror(section, other, key, bit, state->key, state->sign))
						continue;

					RangeSliders::Target target;
					target.mirrored = true;
					target.begin = [this, section, other, key, bit, state]() {
						scene->GetCbpcSettingMirror(section, other, key, bit, state->key, state->sign);
						return state->sign;
					};
					target.get = [this, other, bit, state, valueAt](float& value) {
						float value0 = 0.0f;
						float value100 = 0.0f;
						if (!scene->GetCbpcSetting(other, state->key, value0, value100))
							return false;
						value = valueAt(value0, value100, bit);
						return true;
					};
					target.set = [this, other, bit, state](float value) { scene->SetCbpcSetting(other, state->key, bit, value); };
					target.original = [this, other, bit, state, valueAt](float& value) {
						float value0 = 0.0f;
						float value100 = 0.0f;
						if (!scene->GetCbpcSettingOriginal(other, state->key, value0, value100))
							return false;
						value = valueAt(value0, value100, bit);
						return true;
					};
					targets.push_back(std::move(target));
				}
			}
			return targets;
		};

		// One section at both weights: "weight 0 | weight 100" when they differ (shorter in a pair's half box)
		auto makeDisplay = [&](const std::string& key, bool compact) -> std::function<wxString()> {
			if (sections.size() != 1 || weightBits.size() != 2)
				return {};
			const std::string section = sections.front();
			return [this, section, key, compact]() {
				float value0 = 0.0f;
				float value100 = 0.0f;
				if (!scene->GetCbpcSetting(section, key, value0, value100))
					return wxString();
				if (std::fabs(value0 - value100) <= 1e-6f * std::max(1.0f, std::fabs(value100)))
					return RangeSliders::Format(value100);
				return RangeSliders::Format(value0) + (compact ? "|" : " | ") + RangeSliders::Format(value100);
			};
		};

		// The faint ring: the first picked section's value at the weight the slider doesn't show
		const int shownBit = weightBits.empty() ? 2 : weightBits.front();
		const int ghostBit = shownBit == 1 ? 2 : 1;
		auto makeGhosts = [&](const std::string& key) -> std::function<std::vector<float>()> {
			const std::string section = sections.front();
			return [this, section, key, ghostBit, valueAt]() {
				float value0 = 0.0f;
				float value100 = 0.0f;
				if (!scene->GetCbpcSetting(section, key, value0, value100))
					return std::vector<float>();
				return std::vector<float>{valueAt(value0, value100, ghostBit)};
			};
		};

		// What it does, and the file its value comes from
		auto makeTip = [&](const std::string& key) {
			wxString tip = Descriptions::CbpcSetting(key);
			if (!tip.empty())
				tip += "\n\n";
			for (auto& section : sections) {
				const std::string source = scene->GetCbpcSettingSource(section, key);
				tip += wxString::FromUTF8(section + "." + key) + ": " + (source.empty() ? _("no file sets it, CBPC's default") : wxString::Format(_("from %s"), wxString::FromUTF8(source))) + "\n";
			}
			return tip.Trim();
		};

		// The table's range (RangeSliders widens it past values outside it)
		auto rangeOf = [&](const std::string& key) {
			float first0 = 0.0f;
			float first100 = 0.0f;
			scene->GetCbpcSetting(sections.front(), key, first0, first100);
			return CbpcValueRange(key, first100);
		};

		// Under their headings, in the order they had within each
		std::stable_sort(shown.begin(), shown.end(), [](const std::string& a, const std::string& b) { return SettingGroup(a) < SettingGroup(b); });

		// The max offsets that go on a min offset's row, wherever they come in the list
		std::vector<std::string> paired;
		for (auto& key : shown) {
			const std::string maxKey = MaxOffsetOf(key, shown);
			if (!maxKey.empty())
				paired.push_back(maxKey);
		}

		for (auto& key : shown) {
			if (std::find(paired.begin(), paired.end(), key) != paired.end())
				continue;

			RangeSliders::Row row;
			row.key = key;
			row.group = SettingGroupName(SettingGroup(key));
			row.range = rangeOf(key);
			row.tip = makeTip(key);
			row.targets = makeTargets(key);

			const std::string maxKey = MaxOffsetOf(key, shown);
			if (!maxKey.empty()) {
				// The min and max offsets on one slider: the left thumb the min, the right one the max
				row.label = PairLabel(key);
				const BodyPhysics::ValueRange high = rangeOf(maxKey);
				row.range.min = std::min(row.range.min, high.min);
				row.range.max = std::max(row.range.max, high.max);
				row.tip += "\n\n" + makeTip(maxKey);
				row.display = makeDisplay(key, true);
				row.ghosts = makeGhosts(key);
				row.highKey = maxKey;
				row.highTargets = makeTargets(maxKey);
				row.highDisplay = makeDisplay(maxKey, true);
				row.highGhosts = makeGhosts(maxKey);
			}
			else {
				row.label = SettingLabel(key);
				if (IsSwitchSetting(key))
					row.kind = RangeSliders::Kind::Check;
				row.display = makeDisplay(key, false);
				row.ghosts = makeGhosts(key);
			}

			rows.push_back(std::move(row));
		}
	}

	settingSliders->SetRows(std::move(rows));
	settingsPanel->Enable(scene->CanEditCbpc());
	Layout();
	FitInside();
	Thaw();
}

