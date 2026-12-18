/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "GLHDRiEnvironment.h"
#include "GLMaterial.h"
#include "NifFile.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

#include <wx/glcanvas.h>

class GLSurface {
public:
	enum CursorType {
		None = 0,
		CenterCursor = 1,
		PointCursor = 2,
		CircleCursor = 4,
		SegCursor = 8,
		BrushCursor = CenterCursor | PointCursor | CircleCursor,
		VertexCursor = CenterCursor | PointCursor,
		EdgeCursor = CenterCursor | SegCursor
	};

private:
	wxGLCanvas* canvas = nullptr;
	std::function<void()> beforeRender;
	bool inBeforeRender = false;
	wxGLContext* context = nullptr;

	glm::mat4x4 matProjection = glm::identity<glm::mat4x4>();
	glm::mat4x4 matView = glm::identity<glm::mat4x4>();
	uint32_t vpW = 800;
	uint32_t vpH = 600;

	GLfloat largestAF = 0;

	bool bWireframe = false;
	bool bLighting = true;
	bool bTextured = true;
	bool bMaskVisible = true;
	bool bWeightColors = false;
	bool bVertexColors = false;
	bool bTints = true;
	bool bComplexMaterial = true;
	bool bPBR = true;

	float defLineWidth = 1.0f;
	float defPointSize = 5.0f;
	float cursorSize = 0.5f;
	CursorType cursorType = CursorType::None;
	bool xmirrorCursor = false;

	GLShader::DirectionalLight frontalLight;
	GLShader::DirectionalLight directionalLight0;
	GLShader::DirectionalLight directionalLight1;
	GLShader::DirectionalLight directionalLight2;
	float ambientLight = 0.2f;

	nifly::Vector3 colorBackground = nifly::Vector3(0.82f, 0.82f, 0.82f);
	nifly::Vector3 colorWire = nifly::Vector3(0.3137f, 0.3137f, 0.3137f);
	nifly::Vector3 colorPoints = nifly::Vector3(0.0f, 1.0f, 0.0f);
	nifly::Vector3 colorPointsMasked = nifly::Vector3(1.0f, 0.0f, 0.0f);

	// Vertex point sizing (in logical pixels). Read from Config.xml; see RenderMeshAsPoints.
	float pointSizeMin = 4.0f;
	float pointSizeMax = 14.0f;
	float pointSizeScale = 0.6f;
	nifly::Vector3 colorRed = nifly::Vector3(1.0f, 0.25f, 0.25f);
	nifly::Vector3 colorGreen = nifly::Vector3(0.25f, 1.0f, 0.25f);

	ResourceLoader resLoader;
	GLHDRiEnvironment hdri;
	GLMaterial* pointsMat = nullptr;
	GLMaterial* primitiveMat = nullptr;

	std::vector<Mesh*> meshes;
	std::vector<Mesh*> overlays;

	std::vector<Mesh*> activeMeshes;
	Mesh* selectedMesh = nullptr;

	void InitLighting();
	void InitGLExtensions();
	int InitGLSettings();

public:
	// Get the attributes to use for creating a wxGLCanvas
	static const wxGLAttributes& GetGLAttribs();
	static const wxGLContextAttrs& GetGLContextAttribs();

	bool perspective = true;
	float mFov = 90.0f;
	float zNear = 0.1f;
	float zFar = 1000.0f;
	nifly::Vector3 camPos;
	nifly::Vector3 camOffset;
	nifly::Vector3 camRot; // Turntable camera emulation.
	nifly::Vector3 camRotOffset;

	nifly::Vector3 GetBackgroundColor() const { return colorBackground; }
	void SetBackgroundColor(const nifly::Vector3& color) { colorBackground = color; }

	// Loads an HDRi to use as the environment, given as a file name inside res/hdri. An empty name
	// turns it off and puts the flat background color back. The cube map it builds also stands in
	// for cube map slots that asked for a dynamic one, so this changes reflections as well.
	bool SetHDRiBackground(const std::string& fileName);
	bool HasHDRiBackground() const { return hdri.IsActive(); }

	nifly::Vector3 GetWireColor() const { return colorWire; }
	void SetWireColor(const nifly::Vector3& color) { colorWire = color; }

	nifly::Vector3 GetPointColor() const { return colorPoints; }
	void SetPointColor(const nifly::Vector3& color) { colorPoints = color; }

	nifly::Vector3 GetMaskedPointColor() const { return colorPointsMasked; }
	void SetMaskedPointColor(const nifly::Vector3& color) { colorPointsMasked = color; }

	void SetPointSizeParams(float min, float max, float scale) {
		pointSizeMin = min;
		pointSizeMax = max;
		pointSizeScale = scale;
	}

	void ClearMeshes() {
		SetContext();

		for (auto& m : meshes)
			delete m;

		meshes.clear();
		activeMeshes.clear();
	}

	void DeleteMesh(Mesh* m) {
		if (!m)
			return;

		auto it = std::find(meshes.begin(), meshes.end(), m);
		if (it != meshes.end()) {
			activeMeshes.erase(std::remove(activeMeshes.begin(), activeMeshes.end(), m), activeMeshes.end());
			meshes.erase(it);

			SetContext();
			delete m;
		}
	}

	void DeleteMesh(const std::string& shapeName) { DeleteMesh(GetMesh(shapeName)); }

	void ClearOverlays() {
		SetContext();

		for (auto& m : overlays)
			delete m;

		overlays.clear();
	}

	void DeleteOverlay(Mesh* m) {
		if (!m)
			return;

		auto it = std::find(overlays.begin(), overlays.end(), m);
		if (it != overlays.end()) {
			overlays.erase(it);

			SetContext();
			delete m;
		}
	}

	void DeleteOverlay(const std::string& shapeName) { DeleteOverlay(GetOverlay(shapeName)); }

	void RenameMesh(const std::string& shapeName, const std::string& newShapeName) {
		Mesh* m = GetMesh(shapeName);
		if (m)
			m->shapeName = newShapeName;
	}

	std::vector<Mesh*> GetActiveMeshes() { return activeMeshes; }

	nifly::Vector3 GetActiveCenter(bool useMask = true) {
		if (activeMeshes.empty())
			return nifly::Vector3();

		int count = 0;
		nifly::Vector3 total;

		for (auto& m : activeMeshes) {
			for (int i = 0; i < m->nVerts; i++) {
				if (!useMask || m->mask[i] == 0.0f) {
					total += m->TransformPosMeshToModel(m->verts[i]);
					count++;
				}
			}
		}

		if (count <= 0)
			return nifly::Vector3();

		total /= count;
		return total;
	}

	void AddMesh(Mesh* m) {
		if (!m->shapeName.empty())
			DeleteMesh(m->shapeName);

		meshes.push_back(m);
	}

	void AddOverlay(Mesh* m) {
		if (!m->shapeName.empty())
			DeleteOverlay(m->shapeName);

		overlays.push_back(m);
	}

	Mesh* GetMesh(const std::string& shapeName) {
		auto it = std::find_if(meshes.begin(), meshes.end(), [&shapeName](Mesh* m) { return m->shapeName == shapeName; });
		if (it != meshes.end())
			return (*it);

		return nullptr;
	}

	const std::vector<Mesh*>& GetMeshes() { return meshes; }

	// The meshes that stand for a shape, which is what a caller means when it asks for
	// the meshes to work on. Primitives and shapes that are not drawn normally are left out.
	const std::vector<Mesh*> GetMeshesFiltered() {
		std::vector<Mesh*> filteredMeshes;

		for (auto& m : meshes)
			if (!m->bPrimitive && m->rendermode == Mesh::RenderMode::Normal)
				filteredMeshes.push_back(m);

		return filteredMeshes;
	}

	Mesh* GetOverlay(const std::string& shapeName) {
		auto it = std::find_if(overlays.begin(), overlays.end(), [&shapeName](Mesh* m) { return m->shapeName == shapeName; });
		if (it != overlays.end())
			return (*it);

		return nullptr;
	}

	float GetCursorSize() { return cursorSize; }

	void SetCursorSize(float newsize) { cursorSize = newsize; }

	CursorType GetCursorType() const { return cursorType; }
	void SetCursorType(CursorType newType) { cursorType = newType; }
	void SetXMirrorCursor(bool newval) { xmirrorCursor = newval; }

	int Initialize(wxGLCanvas* canvas, wxGLContext* context);
	void Cleanup();

	void SetStartingView(const nifly::Vector3& camPos, const nifly::Vector3& camRot, const uint32_t& vpWidth, const uint32_t& vpHeight, const float& fov = 65.0f);
	void SetSize(uint32_t w, uint32_t h);
	void GetSize(uint32_t& w, uint32_t& h);
	void UpdateProjection();
	// The projection and view matrices of the camera for a viewport with this aspect ratio
	void ComputeCameraMatrices(float aspect, glm::mat4x4& outProjection, glm::mat4x4& outView) const;

	void RenderFullScreenQuad(GLMaterial* renderShader, unsigned int w, unsigned int h);

	// Returns the applied rotation in degrees
	float TurnTableCamera(int dScreenX);
	void PitchCamera(int dScreenY);
	void PanCamera(int dScreenX, int dScreenY);
	void DollyCamera(int dAmount);
	// Moves the point the camera turns around to the center, in model space, without moving the view
	void SetRotationCenter(const nifly::Vector3& center);
	// Turns around the point the camera offset moves to the origin again, without moving the view
	void ResetRotationCenter();
	// Turns around the center, in model space, and looks at it from the distance, keeping the camera rotation.
	// The orthographic view is as high as the distance.
	void LookAtRotationCenter(const nifly::Vector3& center, float distance);
	void ClampCameraPosition(char axis, float lower, float upper);
	void UnprojectCamera(nifly::Vector3& result);

	void SetView(const char type);
	void SetPerspective(const bool enabled);
	void SetFieldOfView(const int fieldOfView);
	void SetDepthClip(const float zNear, const float zFar);
	void UpdateLights(const int ambient,
					  const int frontal,
					  const int directional0,
					  const int directional1,
					  const int directional2,
					  const nifly::Vector3& directional0Dir,
					  const nifly::Vector3& directional1Dir,
					  const nifly::Vector3& directional2Dir);

	void ProjectPointToScreen(const nifly::Vector3& p, int& x, int& y);
	// Where a point in model space lands in the viewport, in pixels from the top left, with its normalized depth
	// (smaller is closer). False when the point is behind the camera.
	bool ProjectPointToViewport(const nifly::Vector3& p, float& x, float& y, float* depth = nullptr) const;
	// Where a point in model space lands in an image of this size rendered with the current camera (RenderToImage),
	// in pixels from the top left. False when the point is behind the camera.
	bool ProjectPointToImage(const nifly::Vector3& p, uint32_t width, uint32_t height, float& x, float& y) const;

	void GetPickRay(int ScreenX, int ScreenY, Mesh* m, nifly::Vector3& dirVect, nifly::Vector3& outNearPos);
	Mesh* PickMesh(int ScreenX, int ScreenY);

	struct CursorHitResult {
		Mesh* hitMesh = nullptr;
		std::string hitMeshName;
		int hoverPoint = -1;
		float hoverMask = 0.0f;
		float hoverWeight = 0.0f;
		nifly::Vector3 hoverColor = nifly::Vector3(1.0f, 1.0f, 1.0f);
		float hoverAlpha = 1.0f;
		nifly::Edge hoverEdge;
		nifly::Vector3 hoverMeshCoord;
		nifly::Vector3 hoverRealCoord;
		int hoverTri = -1;
	};

	bool UpdateCursor(int ScreenX, int ScreenY, bool allMeshes = true, CursorHitResult* hitResult = nullptr);
	bool GetCursorVertex(int ScreenX, int ScreenY, int* outIndex = nullptr, Mesh* hitMesh = nullptr, Mesh** outHitMesh = nullptr);
	void ShowCursor(bool show = true);
	void HidePointCursor();
	void HideSegCursor();
	void SetPointCursor(const nifly::Vector3 &p, Mesh*m = nullptr);
	void SetCenterCursor(const nifly::Vector3 &p, Mesh*m = nullptr);
	void ShowMirrorPointCursor(const nifly::Vector3 &p, Mesh*m = nullptr);

	// Ray/mesh collision detection. From a screen point, calculates a ray and finds the nearest collision point and surface normal on
	// the active mesh.  The outOrigin and outNormal results are in mesh coordinates.
	bool CollideMeshes(int ScreenX,
					   int ScreenY,
					   nifly::Vector3& outOrigin,
					   nifly::Vector3& outNormal,
					   bool mirrored = false,
					   Mesh** hitMesh = nullptr,
					   bool allMeshes = true,
					   int* outFacet = nullptr);
	bool CollidePlane(int ScreenX, int ScreenY, nifly::Vector3& outOrigin, const nifly::Vector3& inPlaneNormal, float inPlaneDist);
	bool CollideOverlay(int ScreenX, int ScreenY, nifly::Vector3& outOrigin, nifly::Vector3& outNormal, Mesh** hitMesh = nullptr, int* outFacet = nullptr);

	Mesh* AddVisCircle(const nifly::Vector3& center, const nifly::Vector3& normal, float radius, const std::string& name = "RingMesh");
	Mesh* AddVis3dSphere(const nifly::Vector3& center, float radius, const nifly::Vector3& color, const std::string& name, bool asMesh = false);
	Mesh* AddVis3dRing(const nifly::Vector3& center, const nifly::Vector3& normal, float holeRadius, float ringRadius, const nifly::Vector3& color, const std::string& name);
	Mesh* AddVis3dArrow(
		const nifly::Vector3& origin, const nifly::Vector3& direction, float stemRadius, float pointRadius, float length, const nifly::Vector3& color, const std::string& name);
	Mesh* AddVis3dCube(const nifly::Vector3& center, const nifly::Vector3& normal, float radius, const nifly::Vector3& color, const std::string& name);
	Mesh* AddVisPoint(const nifly::Vector3& p, const std::string& name = "PointMesh", const nifly::Vector3* color = nullptr);
	Mesh* AddVisPlane(const nifly::Matrix4& mat,
					  const nifly::Vector2& size,
					  float uvScale = 1.0f,
					  float uvOffset = 0.0f,
					  const std::string& name = "PlaneMesh",
					  const nifly::Vector3* color = nullptr,
					  const bool asMesh = false);
	Mesh* AddVisSeg(const nifly::Vector3& p1, const nifly::Vector3& p2, const std::string& name = "", const bool asMesh = false);
	Mesh* AddVisEdges(const Mesh* refMesh, const std::vector<nifly::Edge>& edges, const std::string& name, const nifly::Vector3& color = nifly::Vector3(1.0f, 0.0f, 0.0f));
	Mesh* AddVisSeamEdges(const Mesh* refMesh, bool asMesh = false);
	std::vector<Mesh*> AddFloor(float width = 100.0f, float stepSmall = 1.0f, float stepBig = 5.0f);

	Mesh* AddMeshFromNif(nifly::NifFile* nif, const std::string& shapeName, nifly::Vector3* color = nullptr);
	void Update(const std::string& shapeName, std::vector<nifly::Vector3>* vertices, std::vector<nifly::Vector2>* uvs = nullptr, std::unordered_set<int>* changed = nullptr);
	void Update(Mesh* m, std::vector<nifly::Vector3>* vertices, std::vector<nifly::Vector2>* uvs = nullptr, std::unordered_set<int>* changed = nullptr);
	Mesh* ReloadMeshFromNif(nifly::NifFile* nif, std::string shapeName);
	void RecalculateMeshBVH(const std::string& shapeName);

	bool SetMeshVisibility(const std::string& name, bool visible = true);
	void SetOverlayVisibility(const std::string& name, bool visible = true);
	void SetActiveMeshes(const std::vector<std::string>& shapeNames);
	void SetSelectedMesh(const std::string& shapeName);

	Mesh::RenderMode SetMeshRenderMode(const std::string& name, Mesh::RenderMode mode);

	// isPBR says the slots are filled the way Community Shaders' True PBR fills them, which keeps the
	// environment mask classifier off slot 5 - a True PBR shape keeps its RMAOS map there instead.
	GLMaterial* AddMaterial(const std::vector<std::string>& textureFiles,
							const std::string& vShaderFile,
							const std::string& fShaderFile,
							const bool reloadTextures = false,
							const bool useDefaultTexture = true,
							const bool isPBR = false);
	// Renders the mesh with a Starfield layered material, whose texture paths have to be resolved
	// already. The material also decides whether the mesh is two sided and how it blends, which a
	// Starfield NIF leaves to it entirely.
	void AssignSFMaterial(Mesh* m,
						  const SFLayeredMaterial& material,
						  const std::string& vShaderFile,
						  const std::string& fShaderFile,
						  const bool reloadTextures = false);
	GLMaterial* GetPointsMaterial();
	GLMaterial* GetPrimitiveMaterial();
	ResourceLoader* GetResourceLoader() { return &resLoader; }

	bool SetContext();

	// Sort function for overlay layer
	struct SortOverlaysLayer {
		bool operator()(const Mesh* lhs, const Mesh* rhs) { return rhs->overlayLayer > lhs->overlayLayer; }
	};

	// Runs before every frame is drawn, to bring overlays up to date in one place.
	// Render requests made from inside it are dropped, the frame is drawn right after.
	void SetBeforeRender(std::function<void()> callback) { beforeRender = std::move(callback); }
	void RenderOneFrame();
	// Draws the scene into the bound framebuffer, using the current viewport
	void RenderScene();
	void RunBeforeRender();

	// Renders the scene offscreen at the given size, as RGBA rows from top to bottom
	bool RenderToImage(uint32_t width, uint32_t height, std::vector<uint8_t>& outRGBA, int samples = 4);

	// The camera as a whole, to change it for a render and restore it afterwards
	struct CameraState {
		nifly::Vector3 camPos;
		nifly::Vector3 camOffset;
		nifly::Vector3 camRot;
		nifly::Vector3 camRotOffset;
		bool perspective = true;
		float fov = 90.0f;
	};

	// Turns the camera to a named view: front, back, left, right, top or bottom. Keeps what it looks at.
	bool SetViewPreset(const std::string& name);

	// Looks at the center of the points, in model space, from far enough away that all of them fit.
	// Keeps the camera rotation.
	void FrameModelPoints(const std::vector<nifly::Vector3>& points, float margin = 1.1f);

	CameraState GetCamera() const { return {camPos, camOffset, camRot, camRotOffset, perspective, mFov}; }
	void SetCamera(const CameraState& camera) {
		camPos = camera.camPos;
		camOffset = camera.camOffset;
		camRot = camera.camRot;
		camRotOffset = camera.camRotOffset;
		perspective = camera.perspective;
		mFov = camera.fov;
	}
	void RenderToTexture(GLMaterial* renderShader);
	void RenderMesh(Mesh* m);
	void RenderMeshAsPoints(Mesh* m);

	void UpdateShaders(Mesh* m);

	void ToggleTextures() { SetTextures(!bTextured); }

	void SetTextures(bool bEnable = true) {
		bTextured = bEnable;

		for (auto& m : meshes)
			UpdateShaders(m);

		for (auto& o : overlays)
			UpdateShaders(o);
	}

	// Complex Material shading is still decided per texture and per pixel; this only says whether
	// the ones that qualify are allowed to use it, so that the legacy look stays available.
	void SetComplexMaterialEnabled(bool bEnable = true) { bComplexMaterial = bEnable; }

	// Whether a shape carrying the True PBR flag is allowed to be rendered as one. Unlike the Complex
	// Material switch this picks a different pair of shader files rather than feeding a uniform, so
	// the caller has to re-assign the meshes' materials for a change here to show.
	void SetPBREnabled(bool bEnable = true) { bPBR = bEnable; }
	bool IsPBREnabled() const { return bPBR; }

	void ToggleWireframe() { SetWireframe(!bWireframe); }

	void SetWireframe(bool bEnable = true) { bWireframe = bEnable; }

	void ToggleLighting() { SetLighting(!bLighting); }

	void SetLighting(bool bEnable = true) {
		bLighting = bEnable;

		for (auto& m : meshes)
			UpdateShaders(m);

		for (auto& o : overlays)
			UpdateShaders(o);
	}

	// Skin and hair tint colors and the face tint map. Those are applied while rendering, so nothing
	// has to be updated here.
	void SetTints(bool bEnable = true) { bTints = bEnable; }

	void SetMaskVisible(bool bVisible = true) {
		bMaskVisible = bVisible;

		for (auto& m : meshes)
			UpdateShaders(m);

		for (auto& o : overlays)
			UpdateShaders(o);
	}

	void SetWeightColors(bool bVisible = true) {
		bWeightColors = bVisible;

		for (auto& m : meshes)
			UpdateShaders(m);

		for (auto& o : overlays)
			UpdateShaders(o);
	}

	bool GetWeightColors() const { return bWeightColors; }

	// The display toggles as a whole, to change them for a render and restore them afterwards
	struct DisplaySettings {
		bool wireframe = false;
		bool lighting = true;
		bool textures = true;
		bool mask = true;
		bool weightColors = false;
		bool vertexColors = false;
		bool tints = true;
	};

	DisplaySettings GetDisplaySettings() const { return {bWireframe, bLighting, bTextured, bMaskVisible, bWeightColors, bVertexColors, bTints}; }

	void SetDisplaySettings(const DisplaySettings& settings) {
		bWireframe = settings.wireframe;
		bLighting = settings.lighting;
		bTextured = settings.textures;
		bMaskVisible = settings.mask;
		bWeightColors = settings.weightColors;
		bVertexColors = settings.vertexColors;
		bTints = settings.tints;

		for (auto& m : meshes)
			UpdateShaders(m);

		for (auto& o : overlays)
			UpdateShaders(o);
	}

	void SetVertexColors(bool bVisible = true) {
		bVertexColors = bVisible;

		for (auto& m : meshes)
			UpdateShaders(m);

		for (auto& o : overlays)
			UpdateShaders(o);
	}
};
