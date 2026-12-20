/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "files/SFMaterialResolver.h"
#include "render/GLOffscreenBuffer.h"
#include "render/GLSurface.h"
#include "utils/ConfigurationManager.h"
#include "NormalsGenDialog.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <wx/wx.h>
#include <wx/activityindicator.h>
#include <wx/popupwin.h>
#include <wx/timer.h>
#include <wx/weakref.h>

class BodySlideApp;
class PreviewCanvas;

struct PreviewProjectEntry {
	std::string projectFile;
	std::string setName;
};

// A collision sphere or capsule shown on the preview, in NIF global coordinates
struct PreviewCollisionShape {
	nifly::Vector3 p1;
	float r1 = 0.0f;
	// The other end, for a capsule
	nifly::Vector3 p2;
	float r2 = 0.0f;
	bool capsule = false;
	nifly::Vector3 color;
	float alpha = 0.4f;
	std::string nodeName;
	// Which shape of the collision file this is
	int nodeIndex = -1;
	int shapeIndex = -1;
};

wxDECLARE_EVENT(EVT_PREVIEW_POPOUT, wxCommandEvent);

class PreviewPanel : public wxPanel {
	BodySlideApp* app = nullptr;
	PreviewCanvas* canvas = nullptr;
	std::unique_ptr<wxGLContext> context;
	wxPanel* toolBarPanel = nullptr;
	wxButton* optButton = nullptr;
	wxButton* lockShapeButton = nullptr;
	wxCheckBox* showReferenceCheckbox = nullptr;
	wxCheckBox* showHelperShapesCheckbox = nullptr;
	wxCheckBox* physicsCheckbox = nullptr;
	wxButton* physicsWindButton = nullptr;
	// Created on demand under the window the preview currently lives in, so the
	// controls only exist while the drop-down is around. The values are kept
	// here instead. Weak references: docking the preview back destroys the
	// window the popup hangs off, and the popup with it.
	wxWeakRef<wxPopupTransientWindow> physicsWindPopup;
	wxWeakRef<wxSlider> physicsWindSlider;
	wxWeakRef<wxChoice> physicsWindDir;
	int physicsWindStrength = 0;
	int physicsWindDirIndex = 0;
	wxCheckBox* cbpcPhysicsCheckbox = nullptr;
	wxCheckBox* collisionCheckbox = nullptr;
	wxButton* collisionLoadButton = nullptr;
	wxButton* collisionEditButton = nullptr;
	// The overlays drawing the collision shapes, by shape index. The name says whether it's a
	// sphere or a capsule, so a shape that changes kind gets a new mesh.
	std::vector<std::string> collisionOverlayNames;
	// The shapes drawn, for picking them with the mouse
	std::vector<PreviewCollisionShape> collisionShapes;
	// The editor window, a CBPCCollisionEditor. Made on demand under the window the preview is in.
	wxWeakRef<wxFrame> collisionEditor;
	wxStaticText* poseLabel = nullptr;
	wxChoice* poseChoice = nullptr;
	wxButton* animationButton = nullptr;
	// Created on demand like the wind drop-down. The animation state itself
	// lives in the application.
	wxWeakRef<wxPopupTransientWindow> animationPopup;
	wxWeakRef<wxChoice> animationChoice;
	wxWeakRef<wxBitmapButton> animationFavoriteButton;
	// The star the favorite button shows, so playback doesn't reload its bitmap every frame
	bool animationFavoriteShown = false;
	wxWeakRef<wxButton> animationPlayButton;
	wxWeakRef<wxSlider> animationFrameSlider;
	wxWeakRef<wxStaticText> animationFrameText;
	wxWeakRef<wxCheckBox> animationInterpolateCheck;
	int animationSpeedIndex = 2;
	// Ticks physics and animation playback
	wxTimer pumpTimer;
	wxStaticText* projectLabel = nullptr;
	wxChoice* projectChoice = nullptr;
	wxStaticText* presetLabel = nullptr;
	wxChoice* presetChoice = nullptr;
	wxSlider* weightSlider = nullptr;
	wxBitmapButton* popoutButton = nullptr;

	wxPanel* loadingOverlay = nullptr;
	wxActivityIndicator* loadingIndicator = nullptr;

	NormalsGenDialog* normalsGenDlg = nullptr;
	std::vector<NormalGenLayer> emptyLayers;
	std::vector<NormalGenLayer>& refNormalGenLayers;

	GLSurface gls;
	std::unordered_map<std::string, GLMaterial*> shapeMaterials;
	// Starfield layered materials by shape, kept so a mesh rebuilt from the NIF gets the same one back
	std::unordered_map<std::string, std::shared_ptr<const SFLayeredMaterial>> shapeSFMaterials;
	std::string baseDataPath;

	SFMaterialResolver sfMaterialResolver;
	void CreatePhysicsWindPopup();
	void DestroyPhysicsWindPopup();
	void ApplyPhysicsWind();
	void CreateAnimationPopup();
	void DestroyAnimationPopup();
	// Refills the animation drop-down from the animations loaded so far
	void PopulateAnimationChoice();
	// Re-flows the tool bar above the canvas after a control was shown or
	// hidden. The panel itself keeps its size, so its sizer needs the explicit
	// nudge.
	void LayoutToolBar();
	std::vector<std::string> extraNifPaths;
	std::vector<PreviewProjectEntry> projectEntries;
	std::string initialPresetName;
	bool loadAllProjects = false;
	bool multiProjectMode = false;
	bool readOnlyMode = false;
	int weight = 100;
	bool glInitialized = false;

public:
	PreviewPanel(wxWindow* parent, BodySlideApp* app);
	~PreviewPanel();

	void OnShown();
	void OnWeightSlider(wxScrollEvent& event);
	void OnProjectChoice(wxCommandEvent& event);
	void OnPresetChoice(wxCommandEvent& event);

	void ShowNormalGenWindow(wxCommandEvent& event);
	void OnLockShape(wxCommandEvent& event);
	void OnShowReference(wxCommandEvent& event);
	void OnShowHelperShapes(wxCommandEvent& event);
	void OnPopout(wxCommandEvent& event);

	void OnCbpcPhysics(wxCommandEvent& event);
	// Reflects whether the CBPC simulation runs
	void SetCbpcPhysicsChecked(bool checked);

	void OnCollisionCheck(wxCommandEvent& event);
	void OnCollisionLoad(wxCommandEvent& event);
	// Asks for a CBPC collision config file and loads it. False if none was loaded.
	bool ChooseCollisionFile();
	// Reflects the loaded collision file in the tool tips and the check box
	void UpdateCollisionControls();
	// Replaces the collision shapes drawn on the preview. Doesn't render.
	void SetCollisionShapes(const std::vector<PreviewCollisionShape>& shapes);
	void ClearCollisionShapes();
	void OnCollisionEdit(wxCommandEvent& event);
	void DestroyCollisionEditor();
	// The loaded collision file or its selection changed, which the controls and the editor show
	void CollisionStateChanged();
	// Selects the collision shape under the mouse. Clicking again where the selected one is picks
	// the next one behind it. False if there's none there.
	bool PickCollisionShape(int x, int y);
	// Moves the weight slider and shows the preview at that weight. False if the preview has no
	// weight slider.
	bool SetWeightValue(int newWeight);

	void OnPhysics(wxCommandEvent& event);
	void OnPhysicsWindButton(wxCommandEvent& event);
	void OnPhysicsWind(wxScrollEvent& event);
	void OnPhysicsWindDir(wxCommandEvent& event);
	void OnPumpTimer(wxTimerEvent& event);

	void OnPoseChoice(wxCommandEvent& event);
	void OnAnimationButton(wxCommandEvent& event);
	void OnAnimationChoice(wxCommandEvent& event);
	void OnAnimationFavorite(wxCommandEvent& event);
	void OnLoadAnimation(wxCommandEvent& event);
	void OnAnimationPlayPause(wxCommandEvent& event);
	void OnAnimationFrame(wxScrollEvent& event);
	void OnAnimationSpeed(wxCommandEvent& event);
	void OnAnimationInterpolate(wxCommandEvent& event);

	// One physics and animation tick. Internally paced, so any event source may
	// call it at any rate; a no-op while nothing moves.
	void Pump();
	// Runs the tick timer while physics or an animation is playing
	void SetPumpActive(bool active);

	// Refills the pose list and reflects the selected pose and animation
	void RefreshPoseControls();
	// Reflects the animation's frame and play state in the drop-down
	void SyncAnimationControls();

	// Shows or hides the whole physics block. Only meshes that reference a
	// physics XML can be simulated, so the controls stay out of the way for
	// everything else.
	void ShowPhysicsControls(bool show);
	// Reflects whether the simulation is actually running, and shows the wind
	// controls only while it is.
	void SetPhysicsChecked(bool checked);

	void ShowPopoutButton(bool show);
	void SetPopoutButtonDetachedState(bool detached);

	void SetReadOnlyMode(bool readOnly) {
		readOnlyMode = readOnly;
		if (readOnly) {
			ShowLockShapeButton(false);
			ShowPopoutButton(false);
		}
	}

	bool IsReadOnlyMode() const { return readOnlyMode; }

	void Cleanup();

	bool IsGLInitialized() const { return glInitialized; }

	int GetWeight() { return weight; }

	void ShowWeight(bool show = true) {
		weight = 100;
		if (weightSlider) {
			weightSlider->SetValue(weight);
			weightSlider->Show(show);
			LayoutToolBar();
		}
	}

	void ShowLockShapeButton(bool show = true) {
		if (lockShapeButton) {
			lockShapeButton->Show(show);
			LayoutToolBar();
		}
	}

	void ShowReferenceCheckbox(bool show = true) {
		if (showReferenceCheckbox) {
			showReferenceCheckbox->Show(show);
			LayoutToolBar();
		}
	}

	void SetReferenceCheckboxState(bool checked, bool enabled) {
		if (showReferenceCheckbox) {
			showReferenceCheckbox->SetValue(checked);
			showReferenceCheckbox->Enable(enabled);
		}
	}

	bool IsShowReferenceChecked() const {
		return showReferenceCheckbox && showReferenceCheckbox->IsShown() && showReferenceCheckbox->GetValue();
	}

	void SetMeshVisibility(const std::string& shapeName, bool visible) {
		gls.SetMeshVisibility(shapeName, visible);
	}

	void SetComplexMaterialEnabled(bool enabled) {
		gls.SetComplexMaterialEnabled(enabled);
		Render();
	}

	// Unlike the Complex Material switch this decides which shader files a True PBR shape is given, so
	// the caller has to rebuild the preview meshes afterwards for it to take effect.
	void SetPBREnabled(bool enabled) { gls.SetPBREnabled(enabled); }
	bool IsPBREnabled() const { return gls.IsPBREnabled(); }

	// Textures that weren't found are looked for again the next time the meshes get their materials
	void RetryMissingTextures() { gls.GetResourceLoader()->RetryMissingTextures(); }

	void SetBaseDataPath(const std::string& path) { baseDataPath = path; }
	// Full path of a data folder relative asset: under the base data path, or an extra data folder that has it
	std::string AssetPath(const std::string& relPath) const;

	void SetExtraNifPaths(const std::vector<std::string>& paths) { extraNifPaths = paths; }
	const std::vector<std::string>& GetExtraNifPaths() const { return extraNifPaths; }
	void SetProjectData(const std::vector<PreviewProjectEntry>& entries, bool loadAll = false, const std::string& initialPreset = "");
	void SetNormalsGenerationLayers(std::vector<NormalGenLayer>& normalLayers);
	void LoadNifFiles(const std::vector<std::string>& nifFilePaths);
	void LoadProjects(const std::vector<PreviewProjectEntry>& entries);

	Mesh* GetMesh(const std::string& shapeName);
	void AddMeshFromNif(nifly::NifFile* nif, char* shapeName = nullptr);
	void RefreshMeshFromNif(const std::vector<nifly::NifFile*>& nifs);
	void AddNifShapeTextures(nifly::NifFile* fromNif, const std::string& shapeName);

	// poseRotations are the skinning rotations of posed verts, which model space normals turn by.
	// Unposed verts come without them.
	void UpdateMeshes(const std::string& shapeName,
					  std::vector<nifly::Vector3>* verts,
					  std::vector<nifly::Vector2>* uvs = nullptr,
					  const std::vector<nifly::Matrix3>* poseRotations = nullptr) {
		std::unordered_set<int> changed;
		Mesh* m = gls.GetMesh(shapeName);
		if (!m)
			return;

		gls.Update(m, verts, uvs, &changed);
		m->SmoothNormals(changed);

		if (poseRotations && !poseRotations->empty())
			m->SetPoseRotations(*poseRotations);
		else
			m->ClearPoseRotations();
	}

	// Whether the shape's mesh has model space normals, the only ones that need pose rotations
	bool WantsPoseRotations(const std::string& shapeName) {
		Mesh* m = gls.GetMesh(shapeName);
		return m && m->modelSpace;
	}

	void SetShapeTextures(const std::string& shapeName,
						  const std::vector<std::string>& textureFiles,
						  const std::string& vShader,
						  const std::string& fShader,
						  const bool hasMatFile = false,
						  const MaterialFile& matFile = MaterialFile(),
						  const bool isPBR = false) {
		Mesh* m = gls.GetMesh(shapeName);
		if (!m)
			return;

		GLMaterial* mat = gls.AddMaterial(textureFiles, vShader, fShader, false, m->hasShader, isPBR);
		if (mat) {
			m->material = mat;
			shapeMaterials[shapeName] = mat;

			if (hasMatFile)
				m->UpdateFromMaterialFile(matFile);

			gls.UpdateShaders(m);
		}
	}

	// A skinned Starfield shape has no bone nodes in its NIF to be placed by, so its skin space is placed
	// by the reference skeleton's bones instead, the same way Outfit Studio does it.
	void SetSFSkinTransform(nifly::NifFile* nif, const std::string& shapeName, Mesh* m);

	void SetShapeSFMaterial(const std::string& shapeName, const std::shared_ptr<const SFLayeredMaterial>& material) {
		Mesh* m = gls.GetMesh(shapeName);
		if (!m || !material)
			return;

		gls.AssignSFMaterial(m, *material, Config["AppDir"] + "/res/shaders/sf_default.vert", Config["AppDir"] + "/res/shaders/sf_default.frag");
		shapeSFMaterials[shapeName] = material;
		gls.UpdateShaders(m);
	}

	void SetShapeVertexColors(nifly::NifFile* nif, const std::string& shapeName, Mesh* mesh) {
		const std::vector<nifly::Color4>* vcolors = nif->GetColorsForShape(shapeName);
		if (vcolors) {
			for (size_t v = 0; v < vcolors->size(); v++) {
				mesh->vcolors[v].x = vcolors->at(v).r;
				mesh->vcolors[v].y = vcolors->at(v).g;
				mesh->vcolors[v].z = vcolors->at(v).b;
				mesh->valpha[v] = vcolors->at(v).a;
			}
		}
	}

	void Render() { gls.RenderOneFrame(); }

	void Resized(uint32_t w, uint32_t h) { gls.SetSize(w, h); }

	void ToggleTextures() {
		gls.ToggleTextures();
		gls.RenderOneFrame();
	}

	void ToggleWireframe() {
		gls.ToggleWireframe();
		gls.RenderOneFrame();
	}

	void ToggleLighting() {
		gls.ToggleLighting();
		gls.RenderOneFrame();
	}

	void RenderNormalMap(const std::string& outfilename = "");

	void RightDrag(int dX, int dY);
	void LeftDrag(int dX, int dY);
	void MouseWheel(int dW);
	void TrackMouse(int X, int Y);

	void ShowLoadingIndicator(bool show = true);

	wxDECLARE_EVENT_TABLE();
};

class PreviewCanvas : public wxGLCanvas {
	PreviewPanel* previewPanel = nullptr;
	bool firstPaint = true;
	wxPoint lastMousePosition;
	// Where the left button went down, and whether the mouse moved far enough since to be a drag
	// rather than a click
	wxPoint leftDownPosition;
	bool leftDragged = false;

public:
	PreviewCanvas(PreviewPanel* pp, const wxGLAttributes& attribs);

	void OnPaint(wxPaintEvent& event);
	void OnKeyUp(wxKeyEvent& event);
	void OnLeftDown(wxMouseEvent& event);
	void OnLeftUp(wxMouseEvent& event);
	void OnMotion(wxMouseEvent& event);
	void OnMouseWheel(wxMouseEvent& event);
	void OnResized(wxSizeEvent& event);

	wxDECLARE_EVENT_TABLE();
};
