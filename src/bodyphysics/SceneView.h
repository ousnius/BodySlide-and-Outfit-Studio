/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "render/GLSurface.h"

#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <wx/wx.h>
#include <wx/timer.h>

class SceneCanvas;
class wxSpinCtrl;
class wxToggleButton;

namespace BodyPhysics {
class ActorScene;
}

// A collision sphere or capsule on the view, in NIF global coordinates
struct SceneCollisionShape {
	nifly::Vector3 p1;
	float r1 = 0.0f;
	// The other end, for a capsule
	nifly::Vector3 p2;
	float r2 = 0.0f;
	bool capsule = false;
	nifly::Vector3 color;
	float alpha = 0.4f;
	// Which shape of the collision file this is
	int nodeIndex = -1;
	int shapeIndex = -1;
};

// A bone shown as a small ball, in NIF global coordinates
struct SceneBoneMarker {
	nifly::Vector3 position;
	float radius = 0.5f;
	nifly::Vector3 color;
	std::string name;
	// Clicking it selects the bone
	bool pickable = false;
};

// A bone of the skeleton drawn over the meshes, in NIF global coordinates, with a line to its parent
struct SceneSkeletonBone {
	nifly::Vector3 position;
	// Index of the parent in the list, -1 for none
	int parent = -1;
	nifly::Vector3 color;
	float radius = 0.35f;
	std::string name;
};

// The 3D view of the actor, with the weight, pose and animation controls above it
class SceneView : public wxPanel {
public:
	explicit SceneView(wxWindow* parent);
	~SceneView() override;

	void SetScene(BodyPhysics::ActorScene* inScene) { scene = inScene; }
	// Called once OpenGL is set up, which is when meshes can be added
	void SetOnReady(std::function<void()> callback) { onReady = std::move(callback); }
	// A short note for the status bar (what a click did)
	void SetOnNote(std::function<void(const wxString&)> callback) { onNote = std::move(callback); }
	bool IsReady() const { return glReady; }

	/* Meshes */
	// Adds the shapes of the NIF, with their textures. Each mesh is named the prefix and the shape's name, so that
	// shapes of the same name in different meshes, like the body in an outfit and the body itself, stay apart. The
	// other functions take that mesh name.
	void AddNif(nifly::NifFile* nif, const std::string& prefix);
	void RemoveShapes(const std::vector<std::string>& meshNames);
	// poseRotations are the skinning rotations of posed vertices, which model space normals turn by
	void UpdateMesh(const std::string& shapeName, std::vector<nifly::Vector3>& verts, const std::vector<nifly::Matrix3>* poseRotations);
	// Whether the shape's mesh has model space normals, the only ones that need pose rotations
	bool WantsPoseRotations(const std::string& shapeName);
	// Helper shapes (hidden in the game) stay hidden unless asked for
	void SetShapeVisible(const std::string& shapeName, bool visible, bool evenHelper = false);
	// Draws a shape as a tinted see-through solid, like a collision shape, or as it was
	void SetShapeHighlight(const std::string& shapeName, bool highlight);
	bool HasShape(const std::string& shapeName);

	/* Collision shapes */
	void SetCollisionShapes(const std::vector<SceneCollisionShape>& shapes);
	void ClearCollisionShapes();
	// The collision shapes under the mouse, nearest first, as node and shape indices, with their distances
	std::vector<std::pair<float, std::pair<int, int>>> PickCollisionShapes(int x, int y);

	/* Bones */
	void SetBoneMarkers(const std::vector<SceneBoneMarker>& markers);
	// The nearest pickable bone under the mouse and its distance, empty if there's none
	std::string PickBone(int x, int y, float& outDistance);

	/* The skeleton: a ball at each bone and a line to its parent */
	void SetSkeletonOverlay(const std::vector<SceneSkeletonBone>& bones);
	void ClearSkeletonOverlay();
	// The nearest bone of the skeleton under the mouse, empty if there's none
	std::string PickSkeletonBone(int x, int y, float& outDistance);

	// The overlay mode and the meshes shown, as saved, put on the scene
	void RestoreViewSettings();
	// The body's angles as the scene has them, on the turn sliders
	void SyncBodyRotation();

	void Render();
	void ResetCamera();
	// Puts a turned or moved body back where it stood, and the camera
	void ResetBodyAndCamera();
	void ToggleTextures();
	void ToggleWireframe();
	void ToggleLighting();

	/* Controls above the view */
	int GetWeight() const { return weight; }
	// Moves the weight slider without telling the scene
	void SetWeight(int newWeight);
	// Fills the pose list and the animation list from the scene
	void RefreshPoseControls();
	// Shows the animation's frame and whether it plays
	void SyncAnimationControls();
	// Remembers the chosen animation and whether it plays, and chooses it again
	void SaveAnimationState();
	void RestoreAnimation();
	// Runs the timer that ticks the physics and the animation
	void SetPumpActive(bool active);

	// What the Physics row's switches do; the frame hands them to the pages, which keep the settings
	struct PhysicsHandlers {
		std::function<void(bool)> cbpc;
		std::function<void(bool)> smp;
		std::function<void(bool)> collisions;
		std::function<void()> reset;
		std::function<void(int)> gameFps;
	};
	void SetPhysicsHandlers(PhysicsHandlers handlers) { physicsHandlers = std::move(handlers); }
	// The Physics row as the scene has it: what simulates, and whether CBPC can
	void SyncPhysicsBar();
	// The game's frame rate on the Physics row, without telling anyone
	void SetGameFps(int fps);

	// The view rendered offscreen at a size, with the camera turned to a preset (front, back, left, right, top, bottom)
	// or as it is ("current"). False if OpenGL isn't ready.
	bool RenderImage(int width, int height, const std::string& viewPreset, wxImage& out);
	// Turns the camera to a preset for good, like the mouse would
	bool SetViewPreset(const std::string& name);

	// From the canvas
	void OnGLShown();
	void OnCanvasLeftClick(int x, int y, bool ctrl);
	void OnCanvasRightClick(int x, int y);
	void RightDrag(int dX, int dY);
	void LeftDrag(int dX, int dY);
	void MouseWheel(int dW);
	void TrackMouse(int x, int y);
	void Pump();
	void Resized(uint32_t w, uint32_t h);

private:
	BodyPhysics::ActorScene* scene = nullptr;
	std::function<void()> onReady;
	std::function<void(const wxString&)> onNote;

	SceneCanvas* canvas = nullptr;
	std::unique_ptr<wxGLContext> context;
	GLSurface gls;
	bool glReady = false;

	// The size each collision overlay mesh was built at; it's built again only when that changes
	struct OverlayGeometry {
		float r1 = -1.0f;
		float r2 = -1.0f;
		float length = -1.0f;

		bool SameSize(const OverlayGeometry& other) const {
			constexpr float tolerance = 1e-5f;
			return std::fabs(r1 - other.r1) < tolerance && std::fabs(r2 - other.r2) < tolerance && std::fabs(length - other.length) < tolerance;
		}
	};

	std::vector<std::string> collisionOverlayNames;
	std::vector<OverlayGeometry> collisionGeometry;
	std::vector<SceneCollisionShape> collisionShapes;
	size_t boneOverlayCount = 0;
	std::vector<float> boneMarkerRadii;
	std::vector<SceneBoneMarker> boneMarkers;

	std::vector<SceneSkeletonBone> skeletonBones;
	size_t skeletonDotCount = 0;
	std::vector<float> skeletonDotRadii;
	// The line mesh's parent links, to tell when it has to be built again
	std::vector<int> skeletonLinks;

	// Where the mouse ray enters a sphere, if it does
	bool RayHitsSphere(const nifly::Vector3& origin, const nifly::Vector3& dir, const nifly::Vector3& center, float radius, float& outT) const;

	PhysicsHandlers physicsHandlers;
	wxToggleButton* cbpcToggle = nullptr;
	wxCheckBox* collisionsCheck = nullptr;
	wxToggleButton* smpToggle = nullptr;
	// SMP's wind: how strong, and where it blows to
	wxSlider* windSlider = nullptr;
	wxStaticText* windText = nullptr;
	wxChoice* windDirection = nullptr;
	void ApplyWind();
	wxSpinCtrl* gameFpsSpin = nullptr;

	wxSlider* weightSlider = nullptr;
	wxChoice* poseChoice = nullptr;
	wxChoice* animationChoice = nullptr;
	wxButton* playButton = nullptr;
	wxSlider* frameSlider = nullptr;
	wxStaticText* frameText = nullptr;
	wxChoice* speedChoice = nullptr;
	wxCheckBox* interpolateCheck = nullptr;
	wxRadioButton* mouseCameraRadio = nullptr;
	wxRadioButton* mouseBodyRadio = nullptr;
	wxChoice* overlayChoice = nullptr;
	wxCheckBox* meshChecks[4] = {};
	wxSlider* turnSliders[3] = {};
	wxStaticText* turnTexts[3] = {};
	// Set while the sliders are moved to the scene's angles, which mustn't turn the body again
	bool syncingTurn = false;
	void OnTurnSlider(int axis);
	int weight = 100;
	// The mouse turns and moves the body instead of the camera
	bool moveBody = false;

	// The view locked to an area of the body: the camera follows the bone there as the body moves, turns and is animated, and
	// keeps looking at it from the same side. The horizon stays level.
	// What the highlighted shapes looked like before
	struct ShapeLook {
		Mesh::RenderMode mode;
		nifly::Vector3 color;
		float alpha;
	};
	std::unordered_map<std::string, ShapeLook> highlightedShapes;

	wxToggleButton* lockViewToggle = nullptr;
	// The locked camera also turns with the area, to keep looking at it from the same side. Off, it only follows where it goes.
	wxCheckBox* lockTurnCheck = nullptr;
	std::string lockBone;
	// Where the bone sits in front of the camera, and the direction the camera looks in as the bone has it
	nifly::Vector3 lockViewPos;
	nifly::Vector3 lockLocalDir;
	void SetCameraLock(bool on);
	// Takes the camera as it is now as what the lock keeps
	void CaptureCameraLock();
	// Moves the camera to where the lock has it, before a frame is drawn
	void ApplyCameraLock();
	void DrawFrame();

	// The screen's right and up in NIF coordinates, as the camera looks now
	void GetScreenAxes(nifly::Vector3& right, nifly::Vector3& up);

	wxTimer pumpTimer;
	bool pumpActive = false;

	// Draws now, or leaves it to the next frame of the running physics or animation
	void RequestRender();

	void AddShapeTextures(nifly::NifFile* nif, const std::string& shapeName, const std::string& meshName);

	void OnWeightSlider(wxCommandEvent& event);
	void OnPoseChoice(wxCommandEvent& event);
	void OnAnimationChoice(wxCommandEvent& event);
	void OnLoadAnimation(wxCommandEvent& event);
	void OnPlayPause(wxCommandEvent& event);
	void OnFrameSlider(wxCommandEvent& event);
	void OnSpeedChoice(wxCommandEvent& event);
	void OnInterpolate(wxCommandEvent& event);
	void OnPumpTimer(wxTimerEvent& event);
	void OnIdle(wxIdleEvent& event);
};

class SceneCanvas : public wxGLCanvas {
public:
	SceneCanvas(SceneView* view, const wxGLAttributes& attribs);

private:
	SceneView* view = nullptr;
	bool firstPaint = true;
	wxPoint lastMousePosition;
	// Where the left button went down, and whether the mouse moved far enough since to be a drag rather than a click
	wxPoint leftDownPosition;
	bool leftDragged = false;
	// The button went down on the canvas: a release alone, like a dialog's double click leaves, isn't a click
	bool leftPressed = false;
	bool rightPressed = false;
	wxPoint rightDownPosition;
	bool rightDragged = false;

	void OnPaint(wxPaintEvent& event);
	void OnKeyUp(wxKeyEvent& event);
	void OnLeftDown(wxMouseEvent& event);
	void OnLeftUp(wxMouseEvent& event);
	void OnRightDown(wxMouseEvent& event);
	void OnRightUp(wxMouseEvent& event);
	void OnEnter(wxMouseEvent& event);
	void OnLeave(wxMouseEvent& event);
	void OnMotion(wxMouseEvent& event);
	void OnMouseWheel(wxMouseEvent& event);
	void OnResized(wxSizeEvent& event);
};
