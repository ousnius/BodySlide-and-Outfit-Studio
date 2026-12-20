/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "SceneView.h"
#include "ActorScene.h"
#include "BodyPhysicsApp.h"
#include "components/Mesh.h"
#include "files/GameDataStream.h"
#include "utils/ConfigurationManager.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <iterator>
#include <regex>
#include <unordered_set>

#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/spinctrl.h>
#include <wx/statline.h>
#include <wx/tglbtn.h>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>

#include <mmsystem.h>
#endif

using namespace nifly;

namespace {
void SetHighResolutionTimer(bool enable) {
#ifdef __WXMSW__
	if (enable)
		timeBeginPeriod(1);
	else
		timeEndPeriod(1);
#else
	(void)enable;
#endif
}

// Waits until the next frame is due or the user does something, whichever comes first. Windows 11 doesn't keep the
// 1 ms timer of a window that's covered, and then a 1 ms sleep lasts up to 16 ms; a high resolution waitable timer
// keeps its time.
void WaitForFrameOrInput(long long microseconds) {
#ifdef __WXMSW__
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
	static HANDLE timer = [] {
		HANDLE handle = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
		// Older than Windows 10 1803
		if (!handle)
			handle = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
		return handle;
	}();

	if (timer) {
		LARGE_INTEGER due;
		due.QuadPart = -microseconds * 10; // relative, in 100 ns
		if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
			MsgWaitForMultipleObjectsEx(1, &timer, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
			return;
		}
	}
#endif
	(void)microseconds;
	wxMilliSleep(1);
}

// A rotation that turns the Z axis onto "dir" (of length 1). Which way the other two axes end up doesn't matter, as
// the capsule it places is round about its axis.
Matrix3 RotationFromZ(const Vector3& dir) {
	const Vector3 helper = std::fabs(dir.x) < 0.9f ? Vector3(1.0f, 0.0f, 0.0f) : Vector3(0.0f, 1.0f, 0.0f);
	Vector3 xAxis = helper.cross(dir);
	xAxis.Normalize();
	const Vector3 yAxis = dir.cross(xAxis);

	// The axes are the columns
	return Matrix3(xAxis.x, yAxis.x, dir.x, xAxis.y, yAxis.y, dir.y, xAxis.z, yAxis.z, dir.z);
}

// Playback speeds of the animation
const double animationSpeeds[] = {0.25, 0.5, 1.0, 1.5, 2.0};
const char* const animationSpeedNames[] = {"0.25x", "0.5x", "1x", "1.5x", "2x"};
constexpr int defaultSpeedIndex = 2;

// The first overlay layer of the collision shapes, each on a layer of its own over the meshes
constexpr uint32_t firstCollisionLayer = 1000;
}

SceneView::SceneView(wxWindow* parent)
	: wxPanel(parent, wxID_ANY) {
	wxPanel* toolBar = new wxPanel(this);
	toolBar->SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_3DFACE));

	// The weight and the pose in the first row, the animation in the second, like BodySlide's preview
	weightSlider = new wxSlider(toolBar, wxID_ANY, weight, 0, 100, wxDefaultPosition, wxDefaultSize, wxSL_LABELS);
	weightSlider->SetToolTip(_("The actor's weight, which BodySlide's weight 0 and weight 100 shapes and CBPC's settings blend by."));
	weightSlider->Bind(wxEVT_SLIDER, &SceneView::OnWeightSlider, this);

	poseChoice = new wxChoice(toolBar, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(160, -1)));
	poseChoice->SetToolTip(_("The pose of the skeleton, from BodySlide's PoseData folder and the game's SAM and SAF poses."));
	poseChoice->Bind(wxEVT_CHOICE, &SceneView::OnPoseChoice, this);

	animationChoice = new wxChoice(toolBar, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(160, -1)));
	animationChoice->SetToolTip(_("A Havok (HKX) animation to play. An animation decides the pose while it's chosen."));
	animationChoice->Bind(wxEVT_CHOICE, &SceneView::OnAnimationChoice, this);

	wxButton* loadAnimationButton = new wxButton(toolBar, wxID_ANY, _("Load..."), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
	loadAnimationButton->SetToolTip(_("Load an HKX animation file."));
	loadAnimationButton->Bind(wxEVT_BUTTON, &SceneView::OnLoadAnimation, this);

	playButton = new wxButton(toolBar, wxID_ANY, _("Pause"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
	// As wide as the longer of its two labels, so "Pause" isn't cut off
	playButton->SetMinSize(playButton->GetBestSize());
	playButton->SetLabel(_("Play"));
	playButton->SetToolTip(_("Play or pause the animation (Space)."));
	playButton->Bind(wxEVT_BUTTON, &SceneView::OnPlayPause, this);

	frameSlider = new wxSlider(toolBar, wxID_ANY, 0, 0, 1, wxDefaultPosition, FromDIP(wxSize(140, -1)));
	frameSlider->Bind(wxEVT_SLIDER, &SceneView::OnFrameSlider, this);
	frameText = new wxStaticText(toolBar, wxID_ANY, "0 / 0", wxDefaultPosition, FromDIP(wxSize(70, -1)));

	wxArrayString speeds;
	for (auto name : animationSpeedNames)
		speeds.Add(name);
	speedChoice = new wxChoice(toolBar, wxID_ANY, wxDefaultPosition, wxDefaultSize, speeds);
	speedChoice->SetSelection(defaultSpeedIndex);
	speedChoice->SetToolTip(_("Playback speed"));
	speedChoice->Bind(wxEVT_CHOICE, &SceneView::OnSpeedChoice, this);

	interpolateCheck = new wxCheckBox(toolBar, wxID_ANY, _("Smooth"));
	interpolateCheck->SetValue(true);
	interpolateCheck->SetToolTip(_("Blend between the frames of the animation."));
	interpolateCheck->Bind(wxEVT_CHECKBOX, &SceneView::OnInterpolate, this);

	// What the mouse turns and moves: the camera, or the body, whose physics then react to it
	mouseCameraRadio = new wxRadioButton(toolBar, wxID_ANY, _("Camera"), wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
	mouseBodyRadio = new wxRadioButton(toolBar, wxID_ANY, _("Body"));
	const wxString mouseTip = _("What dragging in the view turns (right button) and moves (left button): the camera, or the body itself. Turning or "
								"moving the body is a movement the physics react to, and turning it shows how gravity pulls it lying down or upside down.");
	mouseCameraRadio->SetToolTip(mouseTip);
	mouseBodyRadio->SetToolTip(mouseTip);
	moveBody = false;
	mouseCameraRadio->SetValue(true);
	mouseCameraRadio->Bind(wxEVT_RADIOBUTTON, [this](wxCommandEvent&) { moveBody = false; });
	mouseBodyRadio->Bind(wxEVT_RADIOBUTTON, [this](wxCommandEvent&) { moveBody = true; });
	wxButton* resetViewButton = new wxButton(toolBar, wxID_ANY, _("Reset View"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
	resetViewButton->SetToolTip(_("Put the body back where it stood, and the camera (Ctrl+Home)."));
	resetViewButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ResetBodyAndCamera(); });
	lockViewToggle = new wxToggleButton(toolBar, wxID_ANY, _("Lock View"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
	lockViewToggle->SetToolTip(_("Lock the view to the area of the body in the middle of it. The camera then follows that area while the body is "
								 "moved, turned or animated, and keeps looking at it from the same side, with the horizon level. The mouse still "
								 "turns, moves and zooms the camera, around the locked area."));
	lockViewToggle->Bind(wxEVT_TOGGLEBUTTON, [this](wxCommandEvent& event) { SetCameraLock(event.IsChecked()); });
	lockTurnCheck = new wxCheckBox(toolBar, wxID_ANY, _("Turn with it"));
	lockTurnCheck->SetValue(BodyPhysicsConfig.GetBoolValue("View/LockTurn", true));
	lockTurnCheck->SetToolTip(_("With the view locked: on, the camera also turns with the locked area, so it keeps showing the same side of the body "
								"however the body is turned (the horizon stays level). Off, the camera keeps its own angle and only follows where "
								"the area goes."));
	lockTurnCheck->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& event) {
		BodyPhysicsConfig.SetBoolValue("View/LockTurn", event.IsChecked());
		// From the camera as it is now, not a jump to where the other way would have had it
		CaptureCameraLock();
		RequestRender();
	});

	// What simulates, in one place for CBPC and SMP; the pages hold their settings
	cbpcToggle = new wxToggleButton(toolBar, wxID_ANY, _("CBPC"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
	cbpcToggle->Bind(wxEVT_TOGGLEBUTTON, [this](wxCommandEvent& event) {
		if (physicsHandlers.cbpc)
			physicsHandlers.cbpc(event.IsChecked());
		SyncPhysicsBar();
	});
	collisionsCheck = new wxCheckBox(toolBar, wxID_ANY, _("Collisions"));
	collisionsCheck->SetValue(true);
	collisionsCheck->SetToolTip(_("While CBPC simulates, the shapes of its collision file push each other, like the actor's own colliders do in the game. "
								  "SMP's collisions come from its XMLs."));
	collisionsCheck->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& event) {
		if (physicsHandlers.collisions)
			physicsHandlers.collisions(event.IsChecked());
		SyncPhysicsBar();
	});
	smpToggle = new wxToggleButton(toolBar, wxID_ANY, _("SMP"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
	smpToggle->Bind(wxEVT_TOGGLEBUTTON, [this](wxCommandEvent& event) {
		if (physicsHandlers.smp)
			physicsHandlers.smp(event.IsChecked());
		SyncPhysicsBar();
	});
	// Both toggles as wide as the wider, so the row doesn't jump
	const wxSize toggleSize(std::max(cbpcToggle->GetBestSize().x, smpToggle->GetBestSize().x) + FromDIP(16), -1);
	cbpcToggle->SetMinSize(toggleSize);
	smpToggle->SetMinSize(toggleSize);
	wxButton* resetPhysicsButton = new wxButton(toolBar, wxID_ANY, _("Reset Physics"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
	resetPhysicsButton->SetToolTip(_("Put the simulated bones back on the pose at rest, for CBPC and SMP (Ctrl+R)."));
	resetPhysicsButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
		if (physicsHandlers.reset)
			physicsHandlers.reset();
	});
	gameFpsSpin = new wxSpinCtrl(toolBar, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(62, -1)), wxSP_ARROW_KEYS | wxTE_PROCESS_ENTER, 10, 240, 60);
	gameFpsSpin->SetToolTip(_("The game's frame rate. CBPC moves the bones once a game frame, so the same settings bounce a little differently at "
							  "other frame rates. The Engine tab can take it from the game's settings."));
	auto applyFps = [this]() {
		if (physicsHandlers.gameFps)
			physicsHandlers.gameFps(gameFpsSpin->GetValue());
	};
	gameFpsSpin->Bind(wxEVT_SPINCTRL, [applyFps](wxSpinEvent&) { applyFps(); });
	gameFpsSpin->Bind(wxEVT_TEXT_ENTER, [applyFps](wxCommandEvent&) { applyFps(); });

	// SMP's wind, for hair, cloth and the body's SMP
	windSlider = new wxSlider(toolBar, wxID_ANY, BodyPhysicsConfig.GetIntValue("SMP/WindStrength", 0), 0, 100, wxDefaultPosition, FromDIP(wxSize(90, -1)));
	windSlider->SetToolTip(_("Wind strength for the SMP simulation, 0 for none."));
	windText = new wxStaticText(toolBar, wxID_ANY, wxString::Format("%d", windSlider->GetValue()), wxDefaultPosition, FromDIP(wxSize(24, -1)));
	wxArrayString windDirections;
	for (auto& name : Physics::WindDirectionNames())
		windDirections.Add(wxGetTranslation(wxString::FromUTF8(name)));
	windDirection = new wxChoice(toolBar, wxID_ANY, wxDefaultPosition, wxDefaultSize, windDirections);
	windDirection->SetSelection(
		std::clamp(BodyPhysicsConfig.GetIntValue("SMP/WindDirection", static_cast<int>(windDirections.size()) - 1), 0, static_cast<int>(windDirections.size()) - 1));
	windDirection->SetToolTip(_("Where the wind blows to."));
	windSlider->Bind(wxEVT_SLIDER, [this](wxCommandEvent&) { ApplyWind(); });
	windDirection->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { ApplyWind(); });

	wxBoxSizer* rowPhysics = new wxBoxSizer(wxHORIZONTAL);
	rowPhysics->Add(new wxStaticText(toolBar, wxID_ANY, _("Simulate")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
	rowPhysics->Add(cbpcToggle, 0, wxALIGN_CENTER_VERTICAL);
	rowPhysics->Add(collisionsCheck, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 6);
	rowPhysics->Add(smpToggle, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 12);
	rowPhysics->Add(resetPhysicsButton, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 12);
	rowPhysics->Add(new wxStaticLine(toolBar, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLI_VERTICAL), 0, wxEXPAND | wxLEFT | wxRIGHT, 8);
	rowPhysics->Add(new wxStaticText(toolBar, wxID_ANY, _("Game")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
	rowPhysics->Add(gameFpsSpin, 0, wxALIGN_CENTER_VERTICAL);
	rowPhysics->Add(new wxStaticText(toolBar, wxID_ANY, _("FPS")), 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
	rowPhysics->Add(new wxStaticLine(toolBar, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLI_VERTICAL), 0, wxEXPAND | wxLEFT | wxRIGHT, 8);
	rowPhysics->Add(new wxStaticText(toolBar, wxID_ANY, _("Wind")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
	rowPhysics->Add(windSlider, 0, wxALIGN_CENTER_VERTICAL);
	rowPhysics->Add(windText, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 2);
	rowPhysics->Add(windDirection, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);

	wxBoxSizer* rowWeight = new wxBoxSizer(wxHORIZONTAL);
	rowWeight->Add(new wxStaticText(toolBar, wxID_ANY, _("Weight")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
	rowWeight->Add(weightSlider, 1, wxALIGN_CENTER_VERTICAL);
	rowWeight->Add(new wxStaticLine(toolBar, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLI_VERTICAL), 0, wxEXPAND | wxLEFT | wxRIGHT, 8);
	rowWeight->Add(new wxStaticText(toolBar, wxID_ANY, _("Pose")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
	rowWeight->Add(poseChoice, 0, wxALIGN_CENTER_VERTICAL);
	rowWeight->Add(new wxStaticLine(toolBar, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLI_VERTICAL), 0, wxEXPAND | wxLEFT | wxRIGHT, 8);
	rowWeight->Add(new wxStaticText(toolBar, wxID_ANY, _("Mouse")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
	rowWeight->Add(mouseCameraRadio, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
	rowWeight->Add(mouseBodyRadio, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
	rowWeight->Add(resetViewButton, 0, wxALIGN_CENTER_VERTICAL);
	rowWeight->Add(lockViewToggle, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
	rowWeight->Add(lockTurnCheck, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);

	wxBoxSizer* rowAnimation = new wxBoxSizer(wxHORIZONTAL);
	rowAnimation->Add(new wxStaticText(toolBar, wxID_ANY, _("Animation")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
	rowAnimation->Add(animationChoice, 1, wxALIGN_CENTER_VERTICAL);
	rowAnimation->Add(loadAnimationButton, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
	rowAnimation->Add(playButton, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 8);
	rowAnimation->Add(frameSlider, 1, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
	rowAnimation->Add(frameText, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
	rowAnimation->Add(speedChoice, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
	rowAnimation->Add(interpolateCheck, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 8);

	// What's drawn over the meshes, and which meshes are shown
	const wxString overlayNames[] = {_("Physics"), _("Collisions"), _("Skeleton"), _("All"), _("Mesh only")};
	overlayChoice = new wxChoice(toolBar, wxID_ANY, wxDefaultPosition, wxDefaultSize, BodyPhysics::OverlayModeCount, overlayNames);
	overlayChoice->SetSelection(1);
	overlayChoice->SetToolTip(_("What's drawn over the meshes, the wheel cycles it. The page picked on the Physics tab is the physics that runs, and only "
								"its own is drawn: CBPC's on the CBPC page, SMP's on the SMP and Softbody pages (as collisions, the collision meshes of "
								"the SMP object or Softbody collision object worn). Physics, the nodes - the "
								"bones CBPC (green), SMP or GT Softbody (orange) move, click one to edit it; "
								"the collision shapes, click one to select it, Ctrl+click for more; the skeleton; all of them, where a right click on "
								"a bone of the skeleton adds a collision shape to it; or the meshes only."));
	overlayChoice->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
		const int selection = overlayChoice->GetSelection();
		BodyPhysicsConfig.SetValue("View/Overlay", selection);
		if (scene && selection >= 0)
			scene->SetOverlayMode(static_cast<BodyPhysics::OverlayMode>(selection));
	});

	const char* const meshNames[] = {"Body", "Head", "Hair", "Outfits"};
	const wxString meshTips[] = {_("Show the body with its hands and feet."), _("Show the head."), _("Show the hair."), _("Show the outfits worn.")};
	for (int i = 0; i < 4; i++) {
		meshChecks[i] = new wxCheckBox(toolBar, wxID_ANY, wxGetTranslation(meshNames[i]));
		meshChecks[i]->SetValue(true);
		meshChecks[i]->SetToolTip(meshTips[i]);
		const std::string key = std::string("View/Show") + meshNames[i];
		meshChecks[i]->Bind(wxEVT_CHECKBOX, [this, i, key](wxCommandEvent& event) {
			BodyPhysicsConfig.SetBoolValue(key, event.IsChecked());
			if (scene)
				scene->SetMeshGroupShown(static_cast<BodyPhysics::MeshGroup>(i), event.IsChecked());
		});
	}

	wxBoxSizer* rowShow = new wxBoxSizer(wxHORIZONTAL);
	rowShow->Add(new wxStaticText(toolBar, wxID_ANY, _("Show")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
	rowShow->Add(overlayChoice, 0, wxALIGN_CENTER_VERTICAL);
	rowShow->Add(new wxStaticLine(toolBar, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLI_VERTICAL), 0, wxEXPAND | wxLEFT | wxRIGHT, 8);
	for (auto check : meshChecks)
		rowShow->Add(check, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);

	// The body turned to set angles, which snap to every 45 degrees
	wxBoxSizer* rowTurn = new wxBoxSizer(wxHORIZONTAL);
	rowTurn->Add(new wxStaticText(toolBar, wxID_ANY, _("Turn")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
	const char* const axisNames[] = {"X", "Y", "Z"};
	const wxString axisTips[] = {_("Tip the body forward and back (around X, its side to side axis)."),
								 _("Lean the body to its sides (around Y, its front to back axis)."),
								 _("Turn the body around (around Z, its up axis).")};
	for (int axis = 0; axis < 3; axis++) {
		turnSliders[axis] = new wxSlider(toolBar, wxID_ANY, 0, -180, 180, wxDefaultPosition, FromDIP(wxSize(130, -1)), wxSL_HORIZONTAL | wxSL_AUTOTICKS);
		turnSliders[axis]->SetTickFreq(45);
		turnSliders[axis]->SetPageSize(45);
		turnSliders[axis]->SetLineSize(5);
		turnSliders[axis]->SetToolTip(axisTips[axis] + " " + _("It snaps to every 45 degrees. The physics swing with the turn."));
		turnSliders[axis]->Bind(wxEVT_SLIDER, [this, axis](wxCommandEvent&) { OnTurnSlider(axis); });
		turnTexts[axis] = new wxStaticText(toolBar, wxID_ANY, wxString::FromUTF8("0\xC2\xB0"), wxDefaultPosition, FromDIP(wxSize(38, -1)));
		rowTurn->Add(new wxStaticText(toolBar, wxID_ANY, axisNames[axis]), 0, wxALIGN_CENTER_VERTICAL | wxLEFT, axis ? 6 : 0);
		rowTurn->Add(turnSliders[axis], 1, wxALIGN_CENTER_VERTICAL);
		rowTurn->Add(turnTexts[axis], 0, wxALIGN_CENTER_VERTICAL);
	}

	wxBoxSizer* toolSizer = new wxBoxSizer(wxVERTICAL);
	toolSizer->Add(rowPhysics, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
	toolSizer->Add(rowWeight, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
	toolSizer->Add(rowAnimation, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
	toolSizer->Add(rowShow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
	toolSizer->Add(rowTurn, 0, wxEXPAND | wxALL, 6);
	toolBar->SetSizer(toolSizer);

	canvas = new SceneCanvas(this, GLSurface::GetGLAttribs());
	context = std::make_unique<wxGLContext>(canvas, nullptr, &GLSurface::GetGLContextAttribs());

	wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);
	sizer->Add(toolBar, 0, wxEXPAND);
	sizer->Add(canvas, 1, wxEXPAND);
	SetSizer(sizer);

	pumpTimer.SetOwner(this);
	Bind(wxEVT_TIMER, &SceneView::OnPumpTimer, this);
}

SceneView::~SceneView() {
	SetPumpActive(false);

	if (glReady && canvas && context) {
		canvas->SetCurrent(*context);
		gls.Cleanup();
	}
}

void SceneView::OnGLShown() {
	if (glReady)
		return;

	if (!context->IsOK()) {
		wxLogError("The 3D view failed: the OpenGL context is not OK.");
		wxMessageBox(_("The 3D view failed: the OpenGL context is not OK."), _("OpenGL Error"), wxICON_ERROR);
		return;
	}

	gls.Initialize(canvas, context.get());
	auto size = canvas->GetClientSize();
	gls.SetStartingView(Vector3(0.0f, -5.0f, -15.0f), Vector3(15.0f, 0.0f, 0.0f), size.GetWidth() > 0 ? size.GetWidth() : 800, size.GetHeight() > 0 ? size.GetHeight() : 600, 65.0);
	gls.SetVertexColors(true);

	auto lightDir = [](const char* name) {
		const std::string key = std::string("Lights/") + name;
		return Vector3(Config.GetIntValue(key + ".x") / 100.0f, Config.GetIntValue(key + ".y") / 100.0f, Config.GetIntValue(key + ".z") / 100.0f);
	};
	gls.UpdateLights(Config.GetIntValue("Lights/Ambient"),
					 Config.GetIntValue("Lights/Frontal"),
					 Config.GetIntValue("Lights/Directional0"),
					 Config.GetIntValue("Lights/Directional1"),
					 Config.GetIntValue("Lights/Directional2"),
					 lightDir("Directional0"),
					 lightDir("Directional1"),
					 lightDir("Directional2"));

	// BodySlide's colors
	if (Config.Exists("Rendering/ColorBackground"))
		gls.SetBackgroundColor(Vector3(Config.GetIntValue("Rendering/ColorBackground.r") / 255.0f,
									   Config.GetIntValue("Rendering/ColorBackground.g") / 255.0f,
									   Config.GetIntValue("Rendering/ColorBackground.b") / 255.0f));
	if (Config.Exists("Rendering/ColorWire"))
		gls.SetWireColor(Vector3(Config.GetIntValue("Rendering/ColorWire.r") / 255.0f,
								 Config.GetIntValue("Rendering/ColorWire.g") / 255.0f,
								 Config.GetIntValue("Rendering/ColorWire.b") / 255.0f));

	gls.SetPerspective(BodyPhysicsConfig.GetBoolValue("Rendering/PerspectiveView", true));
	gls.SetComplexMaterialEnabled(BodyPhysicsConfig.GetBoolValue("Rendering/ComplexMaterial", true));
	gls.SetPBREnabled(BodyPhysicsConfig.GetBoolValue("Rendering/TruePBR", true));

	glReady = true;

	if (onReady)
		onReady();

	gls.RenderOneFrame();
}

void SceneView::AddNif(NifFile* nif, const std::string& prefix) {
	if (!glReady || !gls.SetContext())
		return;

	for (auto& shapeName : nif->GetShapeNames()) {
		auto created = Mesh::CreateFromShape(nif, shapeName);
		if (!created)
			continue;

		const std::string meshName = prefix + shapeName;
		created->shapeName = meshName;
		created->color = Vector3(0.6f, 0.6f, 0.6f);

		Mesh* m = created.release();
		gls.AddMesh(m);

		const std::vector<Color4>* colors = nif->GetColorsForShape(shapeName);
		if (colors) {
			for (size_t v = 0; v < colors->size() && v < static_cast<size_t>(m->nVerts); v++) {
				m->vcolors[v].x = colors->at(v).r;
				m->vcolors[v].y = colors->at(v).g;
				m->vcolors[v].z = colors->at(v).b;
				m->valpha[v] = colors->at(v).a;
			}
		}

		m->BuildVertexAdjacency();
		m->CreateBuffers();

		AddShapeTextures(nif, shapeName, meshName);

		// Collision helpers and other shapes the game doesn't draw
		if (m->bHelperShape)
			gls.SetMeshVisibility(meshName, false);
	}
}

void SceneView::AddShapeTextures(NifFile* nif, const std::string& shapeName, const std::string& meshName) {
	constexpr int maxTexturePaths = 10;
	std::vector<std::string> texFiles(maxTexturePaths);

	auto shape = nif->FindBlockByName<NiShape>(shapeName);
	if (shape && nif->GetShader(shape))
		for (int i = 0; i < maxTexturePaths; i++)
			nif->GetTextureSlot(shape, texFiles[i], i);

	const std::string dataPath = Config["GameDataPath"];
	for (auto& texFile : texFiles) {
		if (texFile.empty())
			continue;

		texFile = std::regex_replace(texFile, std::regex("\\\\+"), "/");

		// RaceMenu's face tints are named from the Data folder ("Data\SKSE\Plugins\CharGen\..."), which comes out of
		// the NIF with "textures\" put in front
		std::string lower = texFile;
		std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		const size_t start = lower.find_first_not_of('/');
		bool fromData = false;
		for (const char* prefix : {"textures/data/", "data/"}) {
			const size_t length = std::strlen(prefix);
			if (start != std::string::npos && lower.compare(start, length, prefix) == 0) {
				texFile = GameDataStream::FindAssetPath(texFile.substr(start + length), dataPath);
				fromData = true;
				break;
			}
		}
		if (fromData)
			continue;

		texFile = std::regex_replace(texFile, std::regex("^(.*?)/textures/", std::regex_constants::icase), "");
		texFile = std::regex_replace(texFile, std::regex("^/+"), "");
		texFile = std::regex_replace(texFile, std::regex("^(?!^textures/)", std::regex_constants::icase), "textures/");
		texFile = GameDataStream::FindAssetPath(texFile, dataPath);
	}

	Mesh* m = gls.GetMesh(meshName);
	if (!m)
		return;

	std::string vShader = Config["AppDir"] + "/res/shaders/default.vert";
	std::string fShader = Config["AppDir"] + "/res/shaders/default.frag";
	bool pbr = false;
	if (m->pbr && gls.IsPBREnabled()) {
		vShader = Config["AppDir"] + "/res/shaders/sk_truepbr.vert";
		fShader = Config["AppDir"] + "/res/shaders/sk_truepbr.frag";
		pbr = true;
	}

	GLMaterial* mat = gls.AddMaterial(texFiles, vShader, fShader, false, m->hasShader, pbr);
	if (mat) {
		m->material = mat;
		gls.UpdateShaders(m);
	}
}

void SceneView::RemoveShapes(const std::vector<std::string>& meshNames) {
	if (!glReady || !gls.SetContext())
		return;

	for (auto& name : meshNames)
		gls.DeleteMesh(name);
}

bool SceneView::HasShape(const std::string& shapeName) {
	return glReady && gls.GetMesh(shapeName) != nullptr;
}

void SceneView::UpdateMesh(const std::string& shapeName, std::vector<Vector3>& verts, const std::vector<Matrix3>* poseRotations) {
	Mesh* m = gls.GetMesh(shapeName);
	if (!m || static_cast<int>(verts.size()) != m->nVerts)
		return;

	// A mesh that didn't move this frame (the hands while only the breasts bounce) keeps its normals and its buffers
	bool moved = false;
	for (int i = 0; i < m->nVerts && !moved; i++)
		moved = m->verts[i] != Mesh::TransformPosNifToMesh(verts[i]);

	if (!moved)
		return;

	// When a mesh moves, nearly all of it does, so its normals are worked out whole. Listing the vertices that moved
	// first cost more than the normals did.
	gls.Update(m, &verts, nullptr, nullptr);
	m->SmoothNormals();

	if (poseRotations && !poseRotations->empty())
		m->SetPoseRotations(*poseRotations);
	else
		m->ClearPoseRotations();
}

bool SceneView::WantsPoseRotations(const std::string& shapeName) {
	Mesh* m = gls.GetMesh(shapeName);
	return m && m->modelSpace;
}

void SceneView::SetShapeVisible(const std::string& shapeName, bool visible, bool evenHelper) {
	Mesh* m = gls.GetMesh(shapeName);
	if (!m)
		return;

	// Helper shapes stay hidden
	gls.SetMeshVisibility(shapeName, visible && (evenHelper || !m->bHelperShape));
}

void SceneView::SetShapeHighlight(const std::string& shapeName, bool highlight) {
	auto saved = highlightedShapes.find(shapeName);
	if (!highlight && saved == highlightedShapes.end())
		return;

	Mesh* m = gls.GetMesh(shapeName);
	if (!m) {
		if (saved != highlightedShapes.end())
			highlightedShapes.erase(saved);
		return;
	}

	if (highlight) {
		// A mesh loaded again under the name is highlighted anew
		if (saved == highlightedShapes.end() || m->rendermode != Mesh::RenderMode::LitSolid)
			highlightedShapes[shapeName] = {m->rendermode, m->color, m->prop.alpha};
		m->rendermode = Mesh::RenderMode::LitSolid;
		m->color = Vector3(0.25f, 0.8f, 0.95f);
		m->prop.alpha = 0.5f;
	}
	else {
		m->rendermode = saved->second.mode;
		m->color = saved->second.color;
		m->prop.alpha = saved->second.alpha;
		highlightedShapes.erase(saved);
	}
}

void SceneView::SetCollisionShapes(const std::vector<SceneCollisionShape>& shapes) {
	if (!glReady || !gls.SetContext())
		return;

	// A sphere of no size has no normals to shade it by
	constexpr float minRadius = 0.001f;

	collisionShapes = shapes;

	for (size_t i = shapes.size(); i < collisionOverlayNames.size(); i++)
		gls.DeleteOverlay(collisionOverlayNames[i]);

	collisionOverlayNames.resize(shapes.size());
	collisionGeometry.resize(shapes.size());

	for (size_t i = 0; i < shapes.size(); i++) {
		const SceneCollisionShape& shape = shapes[i];

		// The name says whether it's a sphere or a capsule, so a shape that changes kind gets a new mesh
		const std::string name = (shape.capsule ? "CBPCCollisionCapsule" : "CBPCCollisionSphere") + std::to_string(i);
		if (collisionOverlayNames[i] != name) {
			if (!collisionOverlayNames[i].empty())
				gls.DeleteOverlay(collisionOverlayNames[i]);

			collisionOverlayNames[i] = name;
			collisionGeometry[i] = OverlayGeometry();
		}

		// The mesh is built around the origin once, and only built again when its size changes. Moving it is a
		// matter of its transform, which costs nothing, where building it every frame took most of the frame.
		const Vector3 p1 = Mesh::TransformPosNifToMesh(shape.p1);
		OverlayGeometry geometry;
		geometry.r1 = std::max(Mesh::xformNifToMesh.ApplyTransformToDist(shape.r1), minRadius);

		MatTransform place;
		place.translation = p1;

		if (shape.capsule) {
			const Vector3 axis = Mesh::TransformPosNifToMesh(shape.p2) - p1;
			geometry.r2 = std::max(Mesh::xformNifToMesh.ApplyTransformToDist(shape.r2), minRadius);
			geometry.length = axis.length();
			if (geometry.length > 1e-6f)
				place.rotation = RotationFromZ(axis / geometry.length);
		}

		Mesh* m = gls.GetOverlay(name);
		if (!m || !geometry.SameSize(collisionGeometry[i])) {
			if (shape.capsule)
				m = gls.AddVis3dCapsule(Vector3(), geometry.r1, Vector3(0.0f, 0.0f, geometry.length), geometry.r2, shape.color, name);
			else
				m = gls.AddVis3dSphere(Vector3(), geometry.r1, shape.color, name);

			collisionGeometry[i] = geometry;
		}

		if (!m)
			continue;

		m->SetXformMeshToModel(place);
		m->color = shape.color;
		m->rendermode = Mesh::RenderMode::LitSolid;
		m->prop.alpha = shape.alpha;
		m->overlayLayer = firstCollisionLayer + static_cast<uint32_t>(i);
		m->bVisible = true;
	}
}

void SceneView::ClearCollisionShapes() {
	collisionShapes.clear();

	if (collisionOverlayNames.empty())
		return;

	if (glReady && gls.SetContext())
		for (auto& name : collisionOverlayNames)
			gls.DeleteOverlay(name);

	collisionOverlayNames.clear();
	collisionGeometry.clear();
}

bool SceneView::RayHitsSphere(const Vector3& origin, const Vector3& dir, const Vector3& center, float radius, float& outT) const {
	const Vector3 toOrigin = origin - center;
	const float b = dir.dot(toOrigin);
	const float c = toOrigin.dot(toOrigin) - radius * radius;
	const float discriminant = b * b - c;
	if (discriminant < 0.0f)
		return false;

	const float root = std::sqrt(discriminant);
	float t = -b - root;
	if (t < 0.0f)
		t = -b + root;
	if (t < 0.0f)
		return false;

	outT = t;
	return true;
}

void SceneView::SetBoneMarkers(const std::vector<SceneBoneMarker>& markers) {
	if (!glReady || !gls.SetContext())
		return;

	boneMarkers = markers;

	for (size_t i = markers.size(); i < boneOverlayCount; i++)
		gls.DeleteOverlay("BoneMarker" + std::to_string(i));
	boneOverlayCount = markers.size();
	boneMarkerRadii.resize(markers.size(), -1.0f);

	// Over the collision shapes
	constexpr uint32_t boneLayer = 5000;
	for (size_t i = 0; i < markers.size(); i++) {
		// Built at the origin once and moved by its transform, like the collision shapes
		const std::string name = "BoneMarker" + std::to_string(i);
		const float radius = Mesh::xformNifToMesh.ApplyTransformToDist(markers[i].radius);
		Mesh* m = gls.GetOverlay(name);
		if (!m || boneMarkerRadii[i] != radius) {
			m = gls.AddVis3dSphere(Vector3(), radius, markers[i].color, name);
			boneMarkerRadii[i] = radius;
		}

		if (!m)
			continue;

		MatTransform place;
		place.translation = Mesh::TransformPosNifToMesh(markers[i].position);
		m->SetXformMeshToModel(place);
		m->color = markers[i].color;
		m->rendermode = Mesh::RenderMode::LitSolid;
		m->prop.alpha = 0.9f;
		m->overlayLayer = boneLayer;
		m->bVisible = true;
	}
}

std::string SceneView::PickBone(int x, int y, float& outDistance) {
	std::string picked;
	if (!glReady || boneMarkers.empty())
		return picked;

	Vector3 dir;
	Vector3 origin;
	gls.GetPickRay(x, y, nullptr, dir, origin);

	float best = FLT_MAX;
	for (auto& marker : boneMarkers) {
		if (!marker.pickable)
			continue;

		// A little bigger than drawn, so the small balls are easy to hit
		float t = 0.0f;
		if (RayHitsSphere(origin, dir, Mesh::TransformPosNifToMesh(marker.position), Mesh::xformNifToMesh.ApplyTransformToDist(marker.radius * 1.5f), t) && t < best) {
			best = t;
			picked = marker.name;
		}
	}

	outDistance = best;
	return picked;
}

void SceneView::SetSkeletonOverlay(const std::vector<SceneSkeletonBone>& bones) {
	if (!glReady || !gls.SetContext())
		return;

	skeletonBones = bones;

	// Over the collision shapes, under the CBPC and SMP bone balls
	constexpr uint32_t skeletonLayer = 4000;

	for (size_t i = bones.size(); i < skeletonDotCount; i++)
		gls.DeleteOverlay("SkeletonDot" + std::to_string(i));
	skeletonDotCount = bones.size();
	skeletonDotRadii.resize(bones.size(), -1.0f);

	for (size_t i = 0; i < bones.size(); i++) {
		// Built at the origin once and moved by its transform, like the other balls
		const std::string name = "SkeletonDot" + std::to_string(i);
		const float radius = Mesh::xformNifToMesh.ApplyTransformToDist(bones[i].radius);
		Mesh* m = gls.GetOverlay(name);
		if (!m || skeletonDotRadii[i] != radius) {
			m = gls.AddVis3dSphere(Vector3(), radius, bones[i].color, name);
			skeletonDotRadii[i] = radius;
		}
		if (!m)
			continue;

		MatTransform place;
		place.translation = Mesh::TransformPosNifToMesh(bones[i].position);
		m->SetXformMeshToModel(place);
		m->color = bones[i].color;
		m->rendermode = Mesh::RenderMode::LitSolid;
		m->prop.alpha = 0.85f;
		m->overlayLayer = skeletonLayer + 1;
		m->bVisible = true;
	}

	// The lines from each bone to its parent, as one mesh of edges
	std::vector<int> links;
	std::vector<Vector3> positions;
	size_t edgeCount = 0;
	for (auto& bone : bones) {
		links.push_back(bone.parent);
		positions.push_back(bone.position);
		if (bone.parent >= 0)
			edgeCount++;
	}

	const std::string linesName = "SkeletonLines";
	Mesh* lines = gls.GetOverlay(linesName);
	if (edgeCount == 0) {
		if (lines)
			gls.DeleteOverlay(linesName);
		skeletonLinks.clear();
		return;
	}

	if (!lines || links != skeletonLinks || lines->nVerts != static_cast<int>(positions.size())) {
		auto m = new Mesh();
		m->nVerts = static_cast<int>(positions.size());
		m->nEdges = static_cast<int>(edgeCount);
		m->verts = std::make_unique<Vector3[]>(m->nVerts);
		m->edges = std::make_unique<Edge[]>(m->nEdges);
		for (int v = 0; v < m->nVerts; v++)
			m->verts[v] = Mesh::TransformPosNifToMesh(positions[v]);

		int e = 0;
		for (size_t i = 0; i < bones.size(); i++)
			if (bones[i].parent >= 0)
				m->edges[e++] = Edge(static_cast<uint16_t>(bones[i].parent), static_cast<uint16_t>(i));

		m->shapeName = linesName;
		m->material = gls.GetPrimitiveMaterial();
		m->bPrimitive = true;
		m->CreateBuffers();
		m->rendermode = Mesh::RenderMode::UnlitWire;
		gls.AddOverlay(m);
		lines = m;
		skeletonLinks = links;
	}
	else {
		gls.Update(lines, &positions);
	}

	lines->color = Vector3(0.75f, 0.75f, 0.8f);
	lines->overlayLayer = skeletonLayer;
	lines->bVisible = true;
}

void SceneView::ClearSkeletonOverlay() {
	skeletonBones.clear();
	if (skeletonDotCount == 0 && skeletonLinks.empty())
		return;

	if (glReady && gls.SetContext()) {
		for (size_t i = 0; i < skeletonDotCount; i++)
			gls.DeleteOverlay("SkeletonDot" + std::to_string(i));
		gls.DeleteOverlay("SkeletonLines");
	}

	skeletonDotCount = 0;
	skeletonDotRadii.clear();
	skeletonLinks.clear();
}

std::string SceneView::PickSkeletonBone(int x, int y, float& outDistance) {
	std::string picked;
	outDistance = FLT_MAX;
	if (!glReady || skeletonBones.empty())
		return picked;

	Vector3 dir;
	Vector3 origin;
	gls.GetPickRay(x, y, nullptr, dir, origin);

	for (auto& bone : skeletonBones) {
		// Bigger than drawn, so the small balls are easy to hit
		float t = 0.0f;
		const float radius = Mesh::xformNifToMesh.ApplyTransformToDist(std::max(bone.radius * 1.8f, 0.8f));
		if (RayHitsSphere(origin, dir, Mesh::TransformPosNifToMesh(bone.position), radius, t) && t < outDistance) {
			outDistance = t;
			picked = bone.name;
		}
	}
	return picked;
}

void SceneView::RestoreViewSettings() {
	const int overlay = std::clamp(BodyPhysicsConfig.GetIntValue("View/Overlay", 1), 0, BodyPhysics::OverlayModeCount - 1);
	overlayChoice->SetSelection(overlay);

	const char* const meshNames[] = {"Body", "Head", "Hair", "Outfits"};
	for (int i = 0; i < 4; i++)
		meshChecks[i]->SetValue(BodyPhysicsConfig.GetBoolValue(std::string("View/Show") + meshNames[i], true));

	if (!scene)
		return;

	for (int i = 0; i < 4; i++)
		scene->SetMeshGroupShown(static_cast<BodyPhysics::MeshGroup>(i), meshChecks[i]->GetValue());
	scene->SetOverlayMode(static_cast<BodyPhysics::OverlayMode>(overlay));
	SyncBodyRotation();
}

void SceneView::SyncBodyRotation() {
	if (!scene || syncingTurn)
		return;

	const Vector3 degrees = scene->GetBodyRotation();
	const float values[3] = {degrees.x, degrees.y, degrees.z};
	for (int axis = 0; axis < 3; axis++) {
		const int value = std::clamp(static_cast<int>(std::lround(values[axis])), -180, 180);
		if (turnSliders[axis]->GetValue() != value)
			turnSliders[axis]->SetValue(value);
		turnTexts[axis]->SetLabel(wxString::Format("%d", value) + wxString::FromUTF8("\xC2\xB0"));
	}
}

void SceneView::OnTurnSlider(int axis) {
	if (!scene || syncingTurn)
		return;

	// Set points every 45 degrees catch the slider as it passes near them
	int value = turnSliders[axis]->GetValue();
	const int nearest = static_cast<int>(std::lround(value / 45.0) * 45);
	if (value != nearest && std::abs(value - nearest) <= 4) {
		value = nearest;
		turnSliders[axis]->SetValue(value);
	}
	turnTexts[axis]->SetLabel(wxString::Format("%d", value) + wxString::FromUTF8("\xC2\xB0"));

	syncingTurn = true;
	scene->SetBodyRotation(Vector3(static_cast<float>(turnSliders[0]->GetValue()), static_cast<float>(turnSliders[1]->GetValue()), static_cast<float>(turnSliders[2]->GetValue())));
	syncingTurn = false;
}

std::vector<std::pair<float, std::pair<int, int>>> SceneView::PickCollisionShapes(int x, int y) {
	std::vector<std::pair<float, std::pair<int, int>>> hits;
	if (!glReady || collisionShapes.empty())
		return hits;

	// The shapes are drawn in model space, where the pick ray of no mesh is
	Vector3 dir;
	Vector3 origin;
	gls.GetPickRay(x, y, nullptr, dir, origin);

	auto hitSphere = [&](const Vector3& center, float radius, float& outT) { return RayHitsSphere(origin, dir, center, radius, outT); };

	for (auto& shape : collisionShapes) {
		const Vector3 p1 = Mesh::TransformPosNifToMesh(shape.p1);
		const float r1 = Mesh::xformNifToMesh.ApplyTransformToDist(shape.r1);

		float best = FLT_MAX;
		float t = 0.0f;
		if (!shape.capsule) {
			if (hitSphere(p1, r1, t))
				best = t;
		}
		else {
			// A capsule is the spheres swept from one end to the other
			const Vector3 p2 = Mesh::TransformPosNifToMesh(shape.p2);
			const float r2 = Mesh::xformNifToMesh.ApplyTransformToDist(shape.r2);
			constexpr int steps = 16;
			for (int i = 0; i <= steps; i++) {
				const float f = static_cast<float>(i) / steps;
				if (hitSphere(p1 + (p2 - p1) * f, r1 + (r2 - r1) * f, t))
					best = std::min(best, t);
			}
		}

		if (best < FLT_MAX)
			hits.push_back({best, {shape.nodeIndex, shape.shapeIndex}});
	}

	std::sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
	return hits;
}

void SceneView::Render() {
	if (glReady)
		DrawFrame();
}

void SceneView::DrawFrame() {
	ApplyCameraLock();
	gls.RenderOneFrame();
}

void SceneView::SetCameraLock(bool on) {
	lockBone.clear();
	if (on && scene && glReady) {
		// The bone the middle of the view looks at
		const wxSize size = canvas->GetClientSize();
		Vector3 dir;
		Vector3 origin;
		gls.GetPickRay(size.GetWidth() / 2, size.GetHeight() / 2, nullptr, dir, origin);
		lockBone = scene->FindPoseBoneNearRay(Mesh::TransformPosMeshToNif(origin), Mesh::TransformDirMeshToNif(dir));
		if (lockBone.empty())
			lockBone = "NPC Pelvis [Pelv]";
		CaptureCameraLock();

		nifly::MatTransform pose;
		if (!scene->GetPoseBone(lockBone, pose))
			lockBone.clear();
		else if (onNote)
			onNote(wxString::Format(_("View locked to %s."), wxString::FromUTF8(lockBone)));
	}

	if (lockViewToggle && lockViewToggle->GetValue() != !lockBone.empty())
		lockViewToggle->SetValue(!lockBone.empty());
	RequestRender();
}

void SceneView::CaptureCameraLock() {
	nifly::MatTransform pose;
	if (lockBone.empty() || !scene || !glReady || !scene->GetPoseBone(lockBone, pose))
		return;

	// The camera turns around the bone from here on, which moves nothing in the view
	gls.SetRotationCenter(Mesh::TransformPosNifToMesh(pose.translation));

	const auto camera = gls.GetCamera();
	lockViewPos = camera.camPos + camera.camRotOffset;

	constexpr float degToRad = 3.14159265f / 180.0f;
	const float yaw = camera.camRot.y * degToRad;
	const float pitch = camera.camRot.x * degToRad;
	const Vector3 forward(std::cos(pitch) * std::sin(yaw), -std::sin(pitch), -std::cos(pitch) * std::cos(yaw));
	lockLocalDir = pose.rotation.Transpose() * Mesh::TransformDirMeshToNif(forward);
}

void SceneView::ApplyCameraLock() {
	nifly::MatTransform pose;
	if (lockBone.empty() || !scene || !glReady || !scene->GetPoseBone(lockBone, pose))
		return;

	auto camera = gls.GetCamera();

	// The side of the body the camera looked from, with no roll: the turntable's yaw and pitch only
	Vector3 forward = Mesh::TransformDirNifToMesh(pose.rotation * lockLocalDir);
	if (lockTurnCheck && lockTurnCheck->GetValue() && forward.length() > 1e-6f) {
		forward.Normalize();
		constexpr float radToDeg = 180.0f / 3.14159265f;
		const float flat = std::sqrt(forward.x * forward.x + forward.z * forward.z);
		// Close to straight up or down the yaw would spin: the last one stays
		if (flat > 0.1f)
			camera.camRot.y = std::atan2(forward.x, -forward.z) * radToDeg;
		camera.camRot.x = std::clamp(std::atan2(-forward.y, flat) * radToDeg, -85.0f, 85.0f);
	}

	// The bone stays where it was in front of the camera
	camera.camRotOffset = Mesh::TransformPosNifToMesh(pose.translation) + camera.camOffset;
	const Vector3 position = lockViewPos - camera.camRotOffset;
	camera.camPos.x = position.x;
	camera.camPos.y = position.y;
	// The orthographic zoom comes from the distance
	if (camera.perspective)
		camera.camPos.z = position.z;
	gls.SetCamera(camera);
}

bool SceneView::RenderImage(int width, int height, const std::string& viewPreset, wxImage& out) {
	if (!glReady || width <= 0 || height <= 0)
		return false;

	const auto camera = gls.GetCamera();
	if (!viewPreset.empty() && viewPreset != "current" && !gls.SetViewPreset(viewPreset))
		return false;

	std::vector<uint8_t> rgba;
	const bool rendered = gls.RenderToImage(static_cast<uint32_t>(width), static_cast<uint32_t>(height), rgba);
	gls.SetCamera(camera);
	Render();
	if (!rendered || rgba.size() < static_cast<size_t>(width) * height * 4)
		return false;

	out.Create(width, height, false);
	unsigned char* rgb = out.GetData();
	for (size_t i = 0; i < static_cast<size_t>(width) * height; i++) {
		rgb[i * 3] = rgba[i * 4];
		rgb[i * 3 + 1] = rgba[i * 4 + 1];
		rgb[i * 3 + 2] = rgba[i * 4 + 2];
	}
	return true;
}

bool SceneView::SetViewPreset(const std::string& name) {
	if (!glReady || !gls.SetViewPreset(name))
		return false;
	CaptureCameraLock();
	Render();
	return true;
}

void SceneView::ResetCamera() {
	if (!glReady)
		return;

	auto size = canvas->GetClientSize();
	gls.SetStartingView(Vector3(0.0f, -5.0f, -15.0f), Vector3(15.0f, 0.0f, 0.0f), size.GetWidth(), size.GetHeight(), 65.0);
	gls.RenderOneFrame();
}

void SceneView::ToggleTextures() {
	gls.ToggleTextures();
	Render();
}

void SceneView::ToggleWireframe() {
	gls.ToggleWireframe();
	Render();
}

void SceneView::ToggleLighting() {
	gls.ToggleLighting();
	Render();
}

void SceneView::SetWeight(int newWeight) {
	weight = std::clamp(newWeight, 0, 100);
	weightSlider->SetValue(weight);
}

void SceneView::OnWeightSlider(wxCommandEvent& WXUNUSED(event)) {
	weight = weightSlider->GetValue();
	if (scene)
		scene->SetWeight(weight);
}

void SceneView::RefreshPoseControls() {
	if (!scene)
		return;

	wxArrayString poseItems;
	poseItems.Add(_("Rest"));
	for (auto& name : scene->GetPoseNames())
		poseItems.Add(wxString::FromUTF8(name));
	poseChoice->Set(poseItems);
	poseChoice->SetSelection(std::clamp(scene->GetPose(), 0, static_cast<int>(poseItems.size()) - 1));

	wxArrayString animationItems;
	animationItems.Add(_("None"));
	for (auto& name : scene->GetAnimationNames())
		animationItems.Add(wxString::FromUTF8(name));
	animationChoice->Set(animationItems);
	animationChoice->SetSelection(scene->GetAnimation() + 1);

	SyncAnimationControls();
}

void SceneView::SyncAnimationControls() {
	if (!scene)
		return;

	const int frameCount = static_cast<int>(scene->GetAnimationFrameCount());
	const bool hasAnimation = frameCount > 0;

	// Called every frame while an animation plays, so only what changed is set
	playButton->Enable(hasAnimation);
	const wxString playLabel = scene->IsAnimationPlaying() ? _("Pause") : _("Play");
	if (playButton->GetLabel() != playLabel)
		playButton->SetLabel(playLabel);
	frameSlider->Enable(hasAnimation);
	const int maxFrame = std::max(frameCount - 1, 1);
	if (frameSlider->GetMax() != maxFrame)
		frameSlider->SetRange(0, maxFrame);
	const int frame = std::clamp(scene->GetAnimationFrame(), 0, std::max(frameCount - 1, 0));
	if (frameSlider->GetValue() != frame)
		frameSlider->SetValue(frame);
	const wxString frameLabel = wxString::Format("%d / %d", hasAnimation ? scene->GetAnimationFrame() + 1 : 0, frameCount);
	if (frameText->GetLabel() != frameLabel)
		frameText->SetLabel(frameLabel);
	poseChoice->Enable(scene->GetAnimation() < 0);

	if (animationChoice->GetSelection() != scene->GetAnimation() + 1)
		animationChoice->SetSelection(scene->GetAnimation() + 1);
}

void SceneView::SaveAnimationState() {
	if (!scene)
		return;

	const auto names = scene->GetAnimationNames();
	const int index = scene->GetAnimation();
	BodyPhysicsConfig.SetValue("Animation/Name", index >= 0 && static_cast<size_t>(index) < names.size() ? names[index] : std::string());
	BodyPhysicsConfig.SetBoolValue("Animation/Playing", scene->IsAnimationPlaying());
}

void SceneView::RestoreAnimation() {
	if (!scene)
		return;

	const std::string name = BodyPhysicsConfig["Animation/Name"];
	const auto names = scene->GetAnimationNames();
	auto it = std::find(names.begin(), names.end(), name);
	if (name.empty() || it == names.end())
		return;

	std::string error;
	if (scene->SetAnimation(static_cast<int>(it - names.begin()), &error)) {
		if (BodyPhysicsConfig.GetBoolValue("Animation/Playing"))
			scene->SetAnimationPlaying(true);
	}
	else {
		wxLogWarning("The animation '%s' couldn't be read: %s", wxString::FromUTF8(name), wxString::FromUTF8(error));
	}

	SyncAnimationControls();
}

void SceneView::OnPoseChoice(wxCommandEvent& WXUNUSED(event)) {
	if (scene)
		scene->SetPose(poseChoice->GetSelection());
}

void SceneView::OnAnimationChoice(wxCommandEvent& WXUNUSED(event)) {
	if (!scene)
		return;

	std::string error;
	if (!scene->SetAnimation(animationChoice->GetSelection() - 1, &error))
		wxMessageBox(wxString::FromUTF8(error), _("Animation"), wxOK | wxICON_ERROR, this);

	SyncAnimationControls();
}

void SceneView::OnLoadAnimation(wxCommandEvent& WXUNUSED(event)) {
	if (!scene)
		return;

	wxString folder = wxString::FromUTF8(BodyPhysicsConfig["LastAnimationFolder"]);
	if (folder.empty())
		folder = wxString::FromUTF8(Config["GameDataPath"] + "meshes\\actors\\character\\animations");

	wxFileDialog dlg(this, _("Load HKX Animation"), folder, wxEmptyString, _("Havok animation (*.hkx)|*.hkx"), wxFD_OPEN | wxFD_FILE_MUST_EXIST);
	if (dlg.ShowModal() != wxID_OK)
		return;

	BodyPhysicsConfig.SetValue("LastAnimationFolder", wxFileName(dlg.GetPath()).GetPath().ToUTF8().data());

	std::string error;
	if (!scene->LoadAnimation(dlg.GetPath().ToUTF8().data(), error))
		wxMessageBox(wxString::FromUTF8(error), _("Animation"), wxOK | wxICON_ERROR, this);
	else
		scene->SetAnimationPlaying(true);

	RefreshPoseControls();
}

void SceneView::OnPlayPause(wxCommandEvent& WXUNUSED(event)) {
	if (scene)
		scene->SetAnimationPlaying(!scene->IsAnimationPlaying());

	SyncAnimationControls();
}

void SceneView::OnFrameSlider(wxCommandEvent& WXUNUSED(event)) {
	if (!scene)
		return;

	scene->SetAnimationPlaying(false);
	scene->SeekAnimation(frameSlider->GetValue());
	SyncAnimationControls();
}

void SceneView::OnSpeedChoice(wxCommandEvent& WXUNUSED(event)) {
	const int index = speedChoice->GetSelection();
	if (scene && index >= 0 && index < static_cast<int>(std::size(animationSpeeds)))
		scene->SetAnimationSpeed(animationSpeeds[index]);
}

void SceneView::OnInterpolate(wxCommandEvent& WXUNUSED(event)) {
	if (scene)
		scene->SetAnimationInterpolate(interpolateCheck->GetValue());
}

void SceneView::SetPumpActive(bool active) {
	if (active == pumpActive)
		return;

	pumpActive = active;

	// Like Outfit Studio's physics preview: Windows' timers tick every 15.6 ms unless asked for 1 ms, which skips every
	// other frame at 60 fps. Idle events then draw each frame when it's due, and the timer covers the times the mouse
	// floods the message queue.
	if (active) {
		SetHighResolutionTimer(true);
		Bind(wxEVT_IDLE, &SceneView::OnIdle, this);
		pumpTimer.Start(Physics::PumpTimerIntervalMS);
	}
	else {
		pumpTimer.Stop();
		Unbind(wxEVT_IDLE, &SceneView::OnIdle, this);
		SetHighResolutionTimer(false);
	}
}

void SceneView::SyncPhysicsBar() {
	if (!scene || !cbpcToggle)
		return;

	// CBPC moves the body only while its physics isn't SMP
	const bool cbpcAvailable = scene->GetBodyMode() == BodyPhysics::BodyMode::Cbpc;
	wxString cbpcStatus = wxString::FromUTF8(scene->GetCbpcStatus());
	if (cbpcStatus.empty())
		cbpcStatus = _("Not simulating.");

	if (cbpcToggle->GetValue() != scene->IsCbpcRunning())
		cbpcToggle->SetValue(scene->IsCbpcRunning());
	cbpcToggle->Enable(cbpcAvailable);
	cbpcToggle->SetToolTip(_("Simulate the CBPC bounce physics of the configs (CBPCMasterConfig*, CBPConfig*, CBPCSystem.ini) on the pose or "
							 "animation (Ctrl+P). The CBPC page edits them.") +
						   "\n\n" + cbpcStatus);

	if (collisionsCheck->GetValue() != scene->AreCbpcCollisionsEnabled())
		collisionsCheck->SetValue(scene->AreCbpcCollisionsEnabled());
	collisionsCheck->Enable(cbpcAvailable);

	wxString smpStatus;
	if (!scene->IsSmpEnabled())
		smpStatus = _("Not simulating.");
	else if (!scene->IsSmpRunning())
		smpStatus = _("Nothing to simulate: no mesh shown has HDT-SMP physics.");
	else
		smpStatus = wxString::Format(_("Simulating %zu physics systems in one world%s."), scene->GetSmpSystemCount(), scene->IsSmpPaused() ? _(", paused") : wxString());

	if (smpToggle->GetValue() != scene->IsSmpEnabled())
		smpToggle->SetValue(scene->IsSmpEnabled());
	smpToggle->SetToolTip(_("Simulate the HDT-SMP physics XMLs of the meshes (hair, outfits and the body's SMP), all in one world like the game, so "
							"they collide with each other by their tags. Shapes defaultBBPs.xml names get their physics too. The SMP page edits them.") +
						  "\n\n" + smpStatus);
}

void SceneView::ApplyWind() {
	BodyPhysicsConfig.SetValue("SMP/WindStrength", windSlider->GetValue());
	BodyPhysicsConfig.SetValue("SMP/WindDirection", windDirection->GetSelection());
	windText->SetLabel(wxString::Format("%d", windSlider->GetValue()));
	if (scene)
		scene->SetSmpWind(windDirection->GetSelection(), windSlider->GetValue());
}

void SceneView::SetGameFps(int fps) {
	if (gameFpsSpin && gameFpsSpin->GetValue() != fps)
		gameFpsSpin->SetValue(fps);
}

void SceneView::Pump() {
	if (scene)
		scene->Pump();
}

void SceneView::OnPumpTimer(wxTimerEvent& WXUNUSED(event)) {
	Pump();
}

void SceneView::OnIdle(wxIdleEvent& event) {
	event.Skip();
	if (!pumpActive || !scene)
		return;

	// Until the next frame is due, unless the user does something first
	const long long untilDue = scene->UntilFrameDue();
	if (untilDue > 200)
		WaitForFrameOrInput(untilDue);

	Pump();
	event.RequestMore();
}

void SceneView::RequestRender() {
	if (!pumpActive)
		DrawFrame();
}

void SceneView::OnCanvasLeftClick(int x, int y, bool ctrl) {
	if (!scene)
		return;

	auto hits = PickCollisionShapes(x, y);
	float boneDistance = FLT_MAX;
	const std::string bone = PickBone(x, y, boneDistance);

	// Ctrl adds the bone there to the bones picked, or takes it out; with no bone there, the shape in front to the
	// selected shapes
	if (ctrl) {
		if (!bone.empty())
			scene->PickBone(bone, true);
		else if (!hits.empty())
			scene->ToggleCollisionMultiSelect(hits[0].second.first, hits[0].second.second);
		return;
	}
	scene->ClearCollisionMultiSelect();

	// A bone is drawn over the shapes it sits in, so it's picked first. Clicking it again goes on to the shapes there;
	// one of several picked becomes the only one.
	const bool severalPicked = bone.rfind("smp:", 0) == 0 ? scene->GetSelectedSmpBones().size() > 1 : scene->GetSelectedBones().size() > 1;
	if (!bone.empty() && (!scene->IsMarkerSelected(bone) || severalPicked)) {
		scene->PickBone(bone);
		return;
	}

	if (hits.empty())
		return;

	// Clicking where the selected shape is picks the next one behind it
	int selNode = -1;
	int selShape = -1;
	scene->GetCollisionSelection(selNode, selShape);

	size_t pick = 0;
	for (size_t i = 0; i < hits.size(); i++) {
		if (hits[i].second.first == selNode && hits[i].second.second == selShape) {
			pick = (i + 1) % hits.size();
			break;
		}
	}

	scene->SelectCollisionShape(hits[pick].second.first, hits[pick].second.second);
}

void SceneView::OnCanvasRightClick(int x, int y) {
	if (!scene)
		return;

	const bool canEdit = scene->CanEditCbpc() && scene->GetCollisionFile();

	// A shape under the mouse becomes the selection, unless one of the shapes there is selected already, like a small
	// one inside a bigger one
	auto hits = PickCollisionShapes(x, y);
	auto selected = scene->GetSelectedShapes();
	bool hitsSelected = false;
	for (auto& hit : hits)
		if (std::find(selected.begin(), selected.end(), hit.second) != selected.end())
			hitsSelected = true;
	if (!hits.empty() && !hitsSelected) {
		scene->ClearCollisionMultiSelect();
		scene->SelectCollisionShape(hits[0].second.first, hits[0].second.second);
		selected = scene->GetSelectedShapes();
	}

	float distance = FLT_MAX;
	const std::string bone = PickSkeletonBone(x, y, distance);
	const bool showsAll = scene->GetOverlayMode() == BodyPhysics::OverlayMode::All;

	enum {
		ID_AddSphere = wxID_HIGHEST + 100,
		ID_AddCapsule = ID_AddSphere + 3,
		ID_Delete = ID_AddSphere + 6,
		ID_Hide,
		ID_Reveal,
		ID_ClearSelection,
	};

	wxMenu menu;
	wxMenu* addMenu = new wxMenu();
	const uint8_t roles = scene->GetCollisionNodeRoles(bone);
	const bool isNode = (roles & (CBPC::RoleAffected | CBPC::RoleCollider)) != 0;
	if (isNode) {
		addMenu->Append(ID_AddSphere, _("Sphere"));
		addMenu->Append(ID_AddCapsule, _("Capsule"));
	}
	else {
		// A bone the file doesn't have yet needs its role
		const wxString roleNames[3] = {_("Pushed Away (Affected Node)"), _("Pushing (Collider Node)"), _("Both")};
		for (int kind = 0; kind < 2; kind++) {
			wxMenu* roleMenu = new wxMenu();
			for (int role = 0; role < 3; role++)
				roleMenu->Append((kind ? ID_AddCapsule : ID_AddSphere) + role, roleNames[role]);
			addMenu->AppendSubMenu(roleMenu, kind ? _("Capsule") : _("Sphere"));
		}
	}

	wxString addLabel;
	if (!showsAll)
		addLabel = _("Add Collision Element (Show: All)");
	else if (bone.empty())
		addLabel = _("Add Collision Element (right click a bone)");
	else
		addLabel = wxString::Format(_("Add Collision Element on %s"), wxString::FromUTF8(bone));
	wxMenuItem* addItem = menu.AppendSubMenu(addMenu, addLabel);
	addItem->Enable(canEdit && showsAll && !bone.empty());

	menu.AppendSeparator();
	menu.Append(ID_Delete, wxString::Format(_("Delete Selected (%zu)"), selected.size()))->Enable(canEdit && !selected.empty());
	menu.Append(ID_Hide, wxString::Format(_("Hide Selected (%zu)"), selected.size()))->Enable(!selected.empty());
	menu.Append(ID_Reveal, wxString::Format(_("Reveal All Hidden (%zu)"), scene->GetHiddenShapeCount()))->Enable(scene->GetHiddenShapeCount() > 0);
	menu.Append(ID_ClearSelection, _("Clear Selection"))->Enable(!selected.empty());

	const int id = canvas->GetPopupMenuSelectionFromUser(menu, wxPoint(x, y));
	if (id == wxID_NONE)
		return;

	if (id >= ID_AddSphere && id < ID_Delete) {
		const bool capsule = id >= ID_AddCapsule;
		const int role = id - (capsule ? ID_AddCapsule : ID_AddSphere);
		const uint8_t newRoles = isNode ? roles : (role == 0 ? CBPC::RoleAffected : role == 1 ? CBPC::RoleCollider : (CBPC::RoleAffected | CBPC::RoleCollider));
		std::string error;
		if (!scene->AddCollisionShape(bone, capsule, newRoles, error))
			wxMessageBox(wxString::FromUTF8(error), _("Add Collision Element"), wxOK | wxICON_WARNING, this);
	}
	else if (id == ID_Delete) {
		scene->DeleteCollisionShapes(selected);
	}
	else if (id == ID_Hide) {
		scene->HideCollisionShapes(selected);
		scene->SelectCollisionShape(-1, -1);
	}
	else if (id == ID_Reveal) {
		scene->RevealAllCollisionShapes();
	}
	else if (id == ID_ClearSelection) {
		scene->ClearCollisionMultiSelect();
		scene->SelectCollisionShape(-1, -1);
	}
}

void SceneView::GetScreenAxes(Vector3& right, Vector3& up) {
	right = Vector3(1.0f, 0.0f, 0.0f);
	up = Vector3(0.0f, 0.0f, 1.0f);
	if (!glReady)
		return;

	// The pick rays through the middle of the view and a little to the right and up of it
	const wxSize size = canvas->GetClientSize();
	const int cx = size.GetWidth() / 2;
	const int cy = size.GetHeight() / 2;
	constexpr int step = 40;

	Vector3 dirs[3];
	Vector3 origins[3];
	gls.GetPickRay(cx, cy, nullptr, dirs[0], origins[0]);
	gls.GetPickRay(cx + step, cy, nullptr, dirs[1], origins[1]);
	gls.GetPickRay(cx, cy - step, nullptr, dirs[2], origins[2]);

	auto axis = [&](int i, const Vector3& fallback) {
		Vector3 diff = dirs[i] - dirs[0];
		if (diff.length() < 1e-6f)
			diff = origins[i] - origins[0];
		if (diff.length() < 1e-6f)
			return fallback;

		Vector3 nif = Mesh::TransformDirMeshToNif(diff);
		nif.Normalize();
		return nif;
	};

	right = axis(1, right);
	up = axis(2, up);
}

void SceneView::RightDrag(int dX, int dY) {
	if (moveBody && scene) {
		// The body turns around the up axis and tips toward or away from the camera, around the screen's right
		Vector3 right;
		Vector3 up;
		GetScreenAxes(right, up);
		scene->TurnBody(dX * 0.5f, dY * 0.5f, right);
		return;
	}

	const float yawDegrees = gls.TurnTableCamera(dX);
	gls.PitchCamera(dY);
	CaptureCameraLock();
	if (scene)
		scene->InjectCameraYaw(yawDegrees);
	RequestRender();
}

void SceneView::LeftDrag(int dX, int dY) {
	if (moveBody && scene) {
		// As far as the mouse went at the distance the camera looks from
		Vector3 right;
		Vector3 up;
		GetScreenAxes(right, up);
		const float height = static_cast<float>(std::max(canvas->GetClientSize().GetHeight(), 1));
		const float unitsPerPixel = std::max(std::fabs(gls.GetCamera().camPos.z), 0.5f) * 10.0f / height;
		scene->MoveBody(right * (dX * unitsPerPixel) - up * (dY * unitsPerPixel));
		return;
	}

	gls.PanCamera(dX, dY);
	CaptureCameraLock();
	RequestRender();
}

void SceneView::ResetBodyAndCamera() {
	SetCameraLock(false);
	if (scene)
		scene->ResetBodyTransform();
	ResetCamera();
}

void SceneView::MouseWheel(int dW) {
	gls.DollyCamera(dW);
	CaptureCameraLock();
	RequestRender();
}

void SceneView::TrackMouse(int x, int y) {
	// Nothing on the view follows the cursor unless it's over a mesh it marks
	if (gls.UpdateCursor(x, y))
		RequestRender();
}

void SceneView::Resized(uint32_t w, uint32_t h) {
	gls.SetSize(w, h);
}

/* SceneCanvas */

SceneCanvas::SceneCanvas(SceneView* inView, const wxGLAttributes& attribs)
	: wxGLCanvas(inView, attribs, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxFULL_REPAINT_ON_RESIZE | wxWANTS_CHARS)
	, view(inView) {
	Bind(wxEVT_PAINT, &SceneCanvas::OnPaint, this);
	Bind(wxEVT_KEY_UP, &SceneCanvas::OnKeyUp, this);
	Bind(wxEVT_LEFT_DOWN, &SceneCanvas::OnLeftDown, this);
	// The second press of a quick pair comes as a double click
	Bind(wxEVT_LEFT_DCLICK, &SceneCanvas::OnLeftDown, this);
	Bind(wxEVT_RIGHT_DCLICK, &SceneCanvas::OnRightDown, this);
	Bind(wxEVT_LEFT_UP, &SceneCanvas::OnLeftUp, this);
	Bind(wxEVT_RIGHT_DOWN, &SceneCanvas::OnRightDown, this);
	Bind(wxEVT_RIGHT_UP, &SceneCanvas::OnRightUp, this);
	Bind(wxEVT_MOTION, &SceneCanvas::OnMotion, this);
	Bind(wxEVT_MOUSEWHEEL, &SceneCanvas::OnMouseWheel, this);
	Bind(wxEVT_ENTER_WINDOW, &SceneCanvas::OnEnter, this);
	Bind(wxEVT_LEAVE_WINDOW, &SceneCanvas::OnLeave, this);
	Bind(wxEVT_SIZE, &SceneCanvas::OnResized, this);
	// A right click opens the view's own menu
	Bind(wxEVT_CONTEXT_MENU, [](wxContextMenuEvent&) {});
}

void SceneCanvas::OnPaint(wxPaintEvent& WXUNUSED(event)) {
	wxPaintDC dc(this);

	// OpenGL is set up the first time the window is painted
	if (firstPaint) {
		firstPaint = false;
		view->OnGLShown();
	}

	view->Render();
}

void SceneCanvas::OnKeyUp(wxKeyEvent& event) {
	switch (event.GetKeyCode()) {
		case 'T': view->ToggleTextures(); break;
		case 'W': view->ToggleWireframe(); break;
		case 'L': view->ToggleLighting(); break;
		default: event.Skip(); break;
	}
}

void SceneCanvas::OnLeftDown(wxMouseEvent& event) {
	leftDownPosition = event.GetPosition();
	lastMousePosition = event.GetPosition();
	leftDragged = false;
	leftPressed = true;
	SetFocus();

	event.Skip();
}

void SceneCanvas::OnLeftUp(wxMouseEvent& event) {
	if (HasCapture())
		ReleaseMouse();

	// A click without moving picks a collision shape, a drag only moved the view
	const bool clicked = leftPressed && !leftDragged;
	leftPressed = false;
	leftDragged = false;
	if (clicked)
		view->OnCanvasLeftClick(event.GetX(), event.GetY(), event.ControlDown());
	event.Skip();
}

void SceneCanvas::OnRightDown(wxMouseEvent& event) {
	rightDownPosition = event.GetPosition();
	lastMousePosition = event.GetPosition();
	rightDragged = false;
	rightPressed = true;
	SetFocus();
	event.Skip();
}

void SceneCanvas::OnRightUp(wxMouseEvent& event) {
	if (rightPressed && !rightDragged)
		view->OnCanvasRightClick(event.GetX(), event.GetY());

	rightPressed = false;
	rightDragged = false;
}

void SceneCanvas::OnMotion(wxMouseEvent& event) {
	if (event.LeftIsDown() && !leftDragged) {
		const wxPoint moved = event.GetPosition() - leftDownPosition;
		if (std::abs(moved.x) + std::abs(moved.y) > FromDIP(3))
			leftDragged = true;
	}
	if (event.RightIsDown() && !rightDragged) {
		const wxPoint moved = event.GetPosition() - rightDownPosition;
		if (std::abs(moved.x) + std::abs(moved.y) > FromDIP(3))
			rightDragged = true;
	}

	// Mouse motion floods the message queue and starves the timer driving the physics, so tick it from here as
	// well (the scene paces itself)
	view->Pump();

	const auto delta = event.GetPosition() - lastMousePosition;
	lastMousePosition = event.GetPosition();

	if (event.LeftIsDown()) {
		view->LeftDrag(delta.x, delta.y);
	}
	else if (event.MiddleIsDown()) {
		if (wxGetKeyState(WXK_SHIFT))
			view->MouseWheel(delta.y);
		else
			view->LeftDrag(delta.x, delta.y);
	}
	else if (event.RightIsDown()) {
		if (wxGetKeyState(WXK_SHIFT))
			view->LeftDrag(delta.x, delta.y);
		else
			view->RightDrag(delta.x, delta.y);
	}
	else {
		view->TrackMouse(event.GetX(), event.GetY());
	}
}

void SceneCanvas::OnMouseWheel(wxMouseEvent& event) {
	view->MouseWheel(event.GetWheelRotation());
}

void SceneCanvas::OnEnter(wxMouseEvent& event) {
	// The keys go to the view while the mouse is over it, unless something is being typed elsewhere
	wxWindow* focus = wxWindow::FindFocus();
	wxTopLevelWindow* top = dynamic_cast<wxTopLevelWindow*>(wxGetTopLevelParent(this));
	if (top && top->IsActive() && !dynamic_cast<wxTextCtrl*>(focus))
		SetFocus();

	event.Skip();
}

void SceneCanvas::OnLeave(wxMouseEvent& event) {
	event.Skip();
}

void SceneCanvas::OnResized(wxSizeEvent& event) {
	view->Resized(event.GetSize().GetWidth(), event.GetSize().GetHeight());
	event.Skip();
}