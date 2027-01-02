/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "files/MaterialFile.h"
#include "files/SFLayeredMaterial.h"
#include "utils/AABBTree.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/euler_angles.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

class GLMaterial;
struct MeshGpuBuffers; // render/MeshBuffers.h

namespace nifly {
class NifFile;
}

class Mesh {
private:
	std::array<bool, 11> queueUpdate = {false};

public:
	enum class RenderMode {
		// Filled and shaded through the mesh's own material, with its textures, masks and
		// weight colors. The only mode that stands for a shape of the project, so the
		// wireframe overlay and everything asking for "the meshes" mean this one.
		Normal,

		// Filled in the mesh's flat color with no lighting. What the vis primitives are
		// drawn in - a gizmo reads better as a flat tint than as something in the scene.
		UnlitSolid,

		// UnlitSolid that keeps its lighting, for a primitive whose shape the eye has to
		// read: a flat tint says nothing about which way a sphere is turned or how near
		// its front is. Needs per-vertex normals, which not every primitive builds.
		LitSolid,

		// The edge list as lines, with the depth test off, so it is drawn over whatever it
		// crosses however deep in the scene it sits.
		UnlitWire,

		// UnlitWire that is depth tested, so it goes behind the geometry in front of it.
		UnlitWireDepth,

		// The vertices as points, with the depth test off, so none of them are hidden.
		UnlitPoints,

		// UnlitPoints that is depth tested, so points on the far side stay hidden.
		UnlitPointsDepth,

		// Shaded like Normal but filled as lines and drawn double sided - the see-through
		// look shapes are given while something else is being worked on in front of them.
		LitWire
	};
	enum class TintType { None, Skin, Hair };
	enum UpdateType { Position, Normals, Tangents, Bitangents, VertexColors, VertexAlpha, TextureCoordinates, Mask, Weight, Indices, PoseRotations };

	struct ShaderProperties {
		nifly::Vector2 uvOffset;
		nifly::Vector2 uvScale = nifly::Vector2(1.0f, 1.0f);
		nifly::Vector3 specularColor = nifly::Vector3(1.0f, 1.0f, 1.0f);
		float specularStrength = 1.0f;
		float shininess = 30.0f;
		float envReflection = 1.0f;
		nifly::Vector3 emissiveColor = nifly::Vector3(1.0f, 1.0f, 1.0f);
		float emissiveMultiple = 1.0f;
		nifly::Vector3 tintColor = nifly::Vector3(1.0f, 1.0f, 1.0f); // Skin or hair tint color
		float alpha = 1.0f;
		float backlightPower = 0.0f;
		float rimlightPower = 2.0f;
		float softlighting = 0.3f;
		float subsurfaceRolloff = 0.3f;
		float fresnelPower = 5.0f;
		float paletteScale = 0.0f;
	};

	// Groups of vertices at the same position. Each group is stored once for all of its vertices, so a
	// group of thousands of vertices takes no more memory than its size.
	class WeldVertsType {
	public:
		void clear() {
			groups.clear();
			leastOf.clear();
			groupOf.clear();
		}
		bool empty() const { return groups.empty(); }

		// A vertex can only be in one group.
		void AddGroup(std::vector<int> group) {
			for (int p : group)
				groupOf[p] = groups.size();
			leastOf.push_back(*std::min_element(group.begin(), group.end()));
			groups.push_back(std::move(group));
		}

		// The vertices at the position of p, including p itself, or nullptr if p isn't welded to any.
		const std::vector<int>* FindGroup(int p) const {
			auto it = groupOf.find(p);
			return it != groupOf.end() ? &groups[it->second] : nullptr;
		}

		// The lowest vertex index of the group of p, or p itself if it isn't welded to any.
		int LeastIndex(int p) const {
			auto it = groupOf.find(p);
			return it != groupOf.end() ? leastOf[it->second] : p;
		}

		const std::vector<std::vector<int>>& Groups() const { return groups; }

	private:
		std::vector<std::vector<int>> groups;
		std::vector<int> leastOf;				  // Lowest vertex index of each group
		std::unordered_map<int, size_t> groupOf; // Group of each welded vertex
	};

	// Sorted neighbor lists of the vertices. Welded vertices all have the same neighbors, so they share one list.
	class VertexAdjacency {
	public:
		explicit operator bool() const { return !listOf.empty(); }
		const std::vector<int>& operator[](int p) const { return lists[listOf[p]]; }

	private:
		friend class Mesh;
		std::vector<std::vector<int>> lists;
		std::vector<int> listOf; // List of each vertex
	};

	// Use SetXformMeshToModel or SetXformModelToMesh to set matModel,
	// xformMeshToModel, and xformModelToMesh.
	glm::mat4x4 matModel = glm::identity<glm::mat4x4>();
	nifly::MatTransform xformMeshToModel, xformModelToMesh;

	int nVerts = 0;
	std::unique_ptr<nifly::Vector3[]> verts;
	std::unique_ptr<nifly::Vector3[]> norms;
	std::unique_ptr<nifly::Vector3[]> tangents;
	std::unique_ptr<nifly::Vector3[]> bitangents;
	std::unique_ptr<nifly::Vector3[]> vcolors;
	std::unique_ptr<float[]> valpha;
	std::unique_ptr<nifly::Vector2[]> texcoord;
	// Second UV channel, which only Starfield meshes have and which nothing edits
	std::unique_ptr<nifly::Vector2[]> texcoord2;
	std::unique_ptr<float[]> mask;
	std::unique_ptr<float[]> weight;
	// How far the pose turned each vertex, as a quaternion (x, y, z, w) in mesh coordinates. Model space
	// normal maps hold the normals of the unposed shape, which the shader turns by this the way the
	// game's skinning does. Without it the vertex attribute keeps its default, the identity rotation.
	std::unique_ptr<glm::vec4[]> poseRotations;

	std::unique_ptr<nifly::Triangle[]> tris;
	// renderTris is tris re-ordered for rendering with submeshes.  It's
	// created automatically in CreateBuffers as a copy of tris.  If
	// something changes tris, renderTris needs to be updated too.
	std::unique_ptr<nifly::Triangle[]> renderTris;
	int nTris = 0;

	std::unique_ptr<nifly::Edge[]> edges;
	int nEdges = 0;

	// GL buffers, made by CreateBuffers (render/MeshBuffers.cpp) together with the function that frees them,
	// so the mesh data never needs GL itself, e.g. in tests. nullptr until the mesh is drawn.
	std::unique_ptr<MeshGpuBuffers, void (*)(MeshGpuBuffers*)> gpu{nullptr, nullptr};

	std::vector<std::pair<uint32_t, uint32_t>> subMeshes; // Start index and size of each sub mesh
	std::vector<nifly::Vector3> subMeshesColor;			  // Color of each sub mesh
	std::vector<bool> subMeshesVisible;					  // Visibility of each sub mesh
	std::vector<int> triSubMeshes;						  // Original triangle index to sub mesh index

	ShaderProperties prop;
	GLMaterial* material = nullptr;

	uint32_t overlayLayer = 0;					 // Layer for order of rendering overlays

	std::unique_ptr<std::vector<int>[]> vertEdges;		 // Map of edges for which each vert is a member.
	WeldVertsType weldVerts; // Verts that are duplicated for UVs but are in the same position.
	bool bGotWeldVerts = false;							 // Whether weldVerts has been calculated yet.
	// adjVerts: for each vertex p, adjVerts[p] is a list of all vertices that
	// (1) share a triangle with p; (2) share a triangle with a point welded to
	// p; (3) are welded to a point that shares a triangle with p; or (4)
	// are welded to a point that shares a triangle with a point welded to p.
	// Points welded to p are _not_ in adjVerts[p].
	VertexAdjacency adjVerts;

	std::unordered_set<uint32_t> lockedNormalIndices;

	RenderMode rendermode = RenderMode::Normal;
	bool doublesided = false;
	enum class CullMode { Back, Front };
	CullMode cullMode = CullMode::Back;
	bool modelSpace = false;
	bool emissive = false;
	bool specular = true;
	bool vertexColors = false;
	// Shows the vertex colors even if the shader doesn't use them, for colors like heatmaps
	bool overrideVertexColors = false;
	bool vertexAlpha = false;
	bool backlight = false;
	bool backlightMap = false;
	bool rimlight = false;
	bool softlight = false;
	bool glowmap = false;
	bool greyscaleColor = false;
	TintType tintType = TintType::None; // Which tint prop.tintColor holds, see HasTintColor()
	bool faceTint = false;				// Applies the face tint map of texture slot 6
	bool cubemap = false;
	// True when the environment mask of texture slot 5 is a Skyrim "Complex Material": glossiness in
	// its green channel and metalness in its blue one, rather than the greyscale reflection mask
	// vanilla puts there. Decided once from the texture itself, see ResourceLoader.
	bool complexMaterial = false;
	// True when the shape is a Community Shaders "True PBR" material, which it says by setting Shader
	// Flags 2 bit 23 - the bit NifSkope shows as "Unused 01". Its texture slots hold different maps
	// than vanilla's: slot 5 an RMAOS map rather than an environment mask, slot 2 an emissive color
	// rather than a glow map, and slot 4 nothing at all. Such a shape is rendered through its own pair
	// of shader files, so this is separate from a Complex Material and the two never both apply.
	bool pbr = false;
	// True when the shape is rendered through a Starfield layered material, see GLSurface::AssignSFMaterial.
	// Its texture slots follow the material rather than any fixed layout, so the slot 4 and 5 meanings
	// of the other games never apply to it, and everything the shader needs to know about the
	// material is in sfRenderData.
	bool sfLayered = false;
	std::shared_ptr<const SFRenderData> sfRenderData;
	// Highest mip of the cubemap in slot 4, how blurry a fully rough reflection is allowed to get.
	float cubemapMaxLod = 0.0f;
	// True when slot 4 asked to be replaced by a dynamic cubemap: either it holds the 1x1 cubemap
	// Community Shaders and ENB mods use to mark one, or it holds nothing at all where the shader
	// property says there is environment mapping. A real cubemap is a reflection the author chose
	// and is left alone.
	bool dynamicCubemap = false;
	// The sRGB F0 reflectance a 1x1 cubemap stood for, which tints what the dynamic one reflects.
	// Black cubemaps carry no color and come back as full reflectance.
	nifly::Vector3 cubemapTint = nifly::Vector3(1.0f, 1.0f, 1.0f);
	bool textured = false;
	// Whether the shape this mesh came from has a shader block. Shapes without one have no textures to
	// assign, so they render untextured instead of falling back to the "no image" placeholder. Meshes that
	// don't come from a NIF shape (import previews, primitives) keep the placeholder behavior.
	bool hasShader = true;

	std::shared_ptr<AABBTree> bvh = nullptr;

	bool bVisible = true;
	bool bHelperShape = false; // true for shapes with no shader or with the hidden flag set (e.g. collisions)
	// True for the meshes the viewport draws for its own sake - the floor grid, the seam
	// edge lines, the physics collision ball. They sit in the mesh list rather than the
	// overlay list so that they are depth tested against the scene, but they stand for no
	// shape in the project, so anything walking the mesh list looking for shapes has to
	// leave them alone.
	bool bPrimitive = false;
	bool bShowPoints = false;
	bool smoothSeamNormals = true; // Smoothing for normals on seams.
	float smoothSeamNormalsAngle = 60.0f; // Smoothing threshold in degrees for generating smooth normals on seams.
	bool lockNormals = false;

	// Average edge length in world space, used for screen-space sizing of vertex points.
	// Negative means "not yet computed" - call ComputeAvgEdgeLength().
	float avgEdgeLengthWS = -1.0f;

	uint16_t alphaFlags = 0;
	uint8_t alphaThreshold = 0;

	std::string shapeName;
	nifly::Vector3 color;

	Mesh();
	~Mesh();

	// Mesh data of a shape of the NIF in mesh coordinates, with no GL buffers yet. nullptr if there's no such shape.
	static std::unique_ptr<Mesh> CreateFromShape(nifly::NifFile* nif, const std::string& shapeName);

	// Creates a new bvh tree for the mesh.
	std::shared_ptr<AABBTree> CreateBVH();
	bool IsFacetVisible(int facet) const;

	void MakeEdges(); // Creates the list of edges from the list of triangles.

	void BuildVertexAdjacency(); // Vertex adjacency optional to reduce overhead when it's not needed.
	void BuildEdgeList();		 // Edge list optional to reduce overhead when it's not needed.

	// Computes (and caches in avgEdgeLengthWS) the mean triangle edge length in world space.
	// Used to scale vertex points to mesh density. Returns the cached value if already computed.
	float ComputeAvgEdgeLength();

	void CalcWeldVerts();

	void CreateBuffers();
	bool HasBuffers() const { return gpu != nullptr; }
	void UpdateBuffers();
	void QueueUpdate(const UpdateType& type);
	void UpdateFromMaterialFile(const MaterialFile& matFile);
	// Whether prop.tintColor is worth multiplying the albedo by. A black tint can only ever render the
	// shape as nothing, which is never what a shape means to say: Fallout 4 skin NIFs leave the shader
	// property's tint at black because the game supplies the actor's own skin tint at runtime.
	bool HasTintColor() const;
	// Whether the shape has something to reflect, which is what puts texture slots 4 and 5 in play.
	// Environment mapping is one way to ask for it; being a True PBR shape is the other, and those say
	// so with their own flag while leaving environment mapping switched off, and so does every Starfield
	// layered material, which is lit the same way.
	bool WantsEnvironment() const { return cubemap || pbr || sfLayered; }
	bool HasAlphaBlend();

	void ScaleVertices(const nifly::Vector3& center, const float& factor);

	// Area-weighted, unsmoothed normal from the current vertex positions.
	nifly::Vector3 LiveVertexNormal(int vertex);
	void FacetNormals();
	void SmoothNormals(const std::unordered_set<int>& vertices = std::unordered_set<int>());
	static void SmoothNormalsStatic(Mesh* m) { m->SmoothNormals(); }
	static void SmoothNormalsStaticArray(Mesh* m, int* vertices, int nVertices) {
		std::unordered_set<int> verts;
		verts.reserve(nVertices * 2);
		verts.insert(vertices, vertices + nVertices);

		for (int i = 0; i < nVertices; i++)
			m->GetAdjacentPoints(vertices[i], verts);

		m->SmoothNormals(verts);
	}
	static void SmoothNormalsStaticMap(Mesh* m, const std::unordered_map<int, nifly::Vector3>& vertices) {
		std::unordered_set<int> verts;
		verts.reserve(vertices.size());

		for (auto& v : vertices) {
			verts.insert(v.first);
			m->GetAdjacentPoints(v.first, verts);
		}

		m->SmoothNormals(verts);
	}

	void CalcTangentSpace();

	// Convenience functions for using weldVerts
	static int LeastWeldedVertexIndex(const WeldVertsType& weldVerts, int p) {
		return weldVerts.LeastIndex(p);
	}
	int LeastWeldedVertexIndex(int p) const {
		return LeastWeldedVertexIndex(weldVerts, p);
	}

	template<typename Func>
	static void DoForEachWeldedVertex(const WeldVertsType& weldVerts, int p, const Func& f) {
		const std::vector<int>* group = weldVerts.FindGroup(p);
		if (!group)
			return;
		for (int wvi : *group)
			if (wvi != p)
				f(wvi);
	}
	template<typename Func>
	void DoForEachWeldedVertex(int p, const Func& f) const {
		DoForEachWeldedVertex(weldVerts, p, f);
	}

	// GetWeldSet: gets the weld set of p, which consists of p and all points
	// welded to p.  The weld set of p always contains at least one point: p.
	// VT is typically std::vector<int>.
	template<typename VT>
	static void GetWeldSet(const WeldVertsType& weldVerts, int p, VT& s) {
		s.resize(1);
		s[0] = p;
		const std::vector<int>* group = weldVerts.FindGroup(p);
		if (!group)
			return;
		s.reserve(group->size());
		for (int wvi : *group)
			if (wvi != p)
				s.push_back(static_cast<typename VT::value_type>(wvi));
	}
	template<typename VT>
	void GetWeldSet(int p, VT& s) const {
		GetWeldSet(weldVerts, p, s);
	}

	// List connected points within the squared radius of the center.
	// Requires vertEdges and edges.  pointvisit.size() must be nVerts,
	// and it must be initialized to false.  nOutPoints must be initialized
	// to zero.
	void ConnectedPointsInSphere(const nifly::Vector3& center, float sqradius, int startTri, std::vector<bool>& pointvisit, int outPoints[], int& nOutPoints);

	// List connected points within the squared radius of either center.
	// Requires vertEdges and edges.  pointvisit.size() must be nVerts,
	// and it must be initialized to false.  nOutPoints must be initialized
	// to zero.
	void ConnectedPointsInTwoSpheres(const nifly::Vector3& center1, const nifly::Vector3& center2, float sqradius, int startTri1, int startTri2, std::vector<bool>& pointvisit, int outPoints[], int& nOutPoints);

	// Convenience function to gather connected points using adjVerts.
	// That is, it adds all points adjacent to querypoint to outPoints,
	// taking into consideration welds.
	void GetAdjacentPoints(int querypoint, std::unordered_set<int>& outPoints);

	// Convenience function that copies adjVerts[querypoint] into outPoints,
	// with a maximum of maxPoints copies, and returns how many were copied.
	// That is, it puts all points adjacent to querypoint in outPoints,
	// taking into consideration welds.
	int GetAdjacentPoints(int querypoint, int outPoints[], int maxPoints);

	// As above, but also checks if each point has already been looked at (according to vispoint).
	int GetAdjacentUnvisitedPoints(int querypoint, int outPoints[], int maxPoints, bool* visPoint) const;

	// FindAdjacentBalancedPairs: like GetAdjacentPoints, but the points
	// are organized in pairs, with the points of each pair on opposite sides
	// of pt.  The return result will always be even.  outPoints should have
	// size at least MaxAdjacentPoints.
	static constexpr int MaxAdjacentPoints = 1000;
	int FindAdjacentBalancedPairs(int pt, int outPoints[]) const;

	// FindOpposingPoint: tries to find the vertex on the opposite side of p1
	// from p2.  Returns -1 on failure.
	int FindOpposingPoint(int p1, int p2, float maxdot = 1.0f) const;

	// Creates the vertex color array (if necessary) and sets all the colors to the provided value.
	void ColorFill(const nifly::Vector3& color);
	void AlphaFill(float alpha);
	void MaskFill(float maskValue);
	void WeightFill(float weightValue);

	void ColorChannelFill(int channel, float value);

	// Sets poseRotations from the per-vertex skinning rotations of ApplySkinningToVerts, which are in
	// NIF shape coordinates. Only model space meshes use them, any other mesh drops them instead.
	void SetPoseRotations(const std::vector<nifly::Matrix3>& rotations);
	void ClearPoseRotations();

	static constexpr nifly::MatTransform xformNifToMesh{nifly::Vector3(),nifly::Matrix3(-1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f),0.1f};
	static constexpr nifly::MatTransform xformMeshToNif{nifly::Vector3(),nifly::Matrix3(-1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f),10.0f};

	static constexpr nifly::Vector3 TransformPosNifToMesh(const nifly::Vector3& vec) {
		// This function efficiently calculates xformNifToMesh.ApplyTransform(vec)
		return nifly::Vector3(
			vec.x / -10.0f,
			vec.z / 10.0f,
			vec.y / 10.0f);
	}

	static constexpr nifly::Vector3 TransformPosMeshToNif(const nifly::Vector3& vec) {
		// This function efficiently calculates xformMeshToNif.ApplyTransform(vec)
		return nifly::Vector3(
			vec.x * -10.0f,
			vec.z * 10.0f,
			vec.y * 10.0f);
	}

	static constexpr nifly::Vector3 TransformDiffNifToMesh(const nifly::Vector3& diff) {
		// This function efficiently calculates xformNifToMesh::ApplyTransformToDiff(diff)
		return nifly::Vector3(
			diff.x / -10.0f,
			diff.z / 10.0f,
			diff.y / 10.0f);
	}

	static constexpr nifly::Vector3 TransformDiffMeshToNif(const nifly::Vector3& diff) {
		// This function efficiently calculates xformMeshToNif::ApplyTransformToDiff(diff)
		return nifly::Vector3(
			diff.x * -10.0f,
			diff.z * 10.0f,
			diff.y * 10.0f);
	}

	static constexpr nifly::Vector3 TransformDirNifToMesh(const nifly::Vector3& dir) {
		// This function efficiently calculates xformNifToMesh::ApplyTransformToDir(dir)
		return nifly::Vector3(
			-dir.x,
			dir.z,
			dir.y);
	}

	static constexpr nifly::Vector3 TransformDirMeshToNif(const nifly::Vector3& dir) {
		// This function efficiently calculates xformMeshToNif::ApplyTransformToDir(dir)
		return nifly::Vector3(
			-dir.x,
			dir.z,
			dir.y);
	}

	static constexpr float TransformDistNifToMesh(float d) {
		// This function calculates xformMeshToNif::ApplyTransformToDist(d)
		return d / 10.0f;
	}

	static constexpr float TransformDistMeshToNif(float d) {
		// This function calculates xformMeshToNif::ApplyTransformToDist(d)
		return d * 10.0f;
	}

	void SetXformMeshToModel(const nifly::MatTransform& tMeshToModel) {
		xformMeshToModel = tMeshToModel;
		xformModelToMesh = tMeshToModel.InverseTransform();
		matModel = xformMeshToModel.ToGLMMatrix<glm::mat4x4>();
	}

	void SetXformModelToMesh(const nifly::MatTransform& tModelToMesh) {
		xformModelToMesh = tModelToMesh;
		xformMeshToModel = tModelToMesh.InverseTransform();
		matModel = xformMeshToModel.ToGLMMatrix<glm::mat4x4>();
	}

	nifly::Vector3 TransformPosMeshToModel(const nifly::Vector3 &pos) {
		return xformMeshToModel.ApplyTransform(pos);
	}

	nifly::Vector3 TransformPosModelToMesh(const nifly::Vector3 &pos) {
		return xformModelToMesh.ApplyTransform(pos);
	}

	nifly::Vector3 TransformDirMeshToModel(const nifly::Vector3 &dir) {
		return xformMeshToModel.ApplyTransformToDir(dir);
	}

	nifly::Vector3 TransformDirModelToMesh(const nifly::Vector3 &dir) {
		return xformModelToMesh.ApplyTransformToDir(dir);
	}

	nifly::Vector3 TransformDiffMeshToModel(const nifly::Vector3 &diff) {
		return xformMeshToModel.ApplyTransformToDiff(diff);
	}

	nifly::Vector3 TransformDiffModelToMesh(const nifly::Vector3 &diff) {
		return xformModelToMesh.ApplyTransformToDiff(diff);
	}

	float TransformDistMeshToModel(float dist) {
		return xformMeshToModel.ApplyTransformToDist(dist);
	}

	float TransformDistModelToMesh(float dist) {
		return xformModelToMesh.ApplyTransformToDist(dist);
	}

	static nifly::Vector3 ApplyMatrix4(const glm::mat4x4& mat, const nifly::Vector3& p) {
		glm::vec3 gp(mat * glm::vec4(p.x, p.y, p.z, 1.0f));
		return nifly::Vector3(gp.x, gp.y, gp.z);
	}
};


struct MeshVertexAnchorRef {
	Mesh* mesh = nullptr;
	int vertexIndex = -1;
};

// Resolve an arithmetic centroid from mesh vertices after transforming each
// anchor into model space. Returns false without changing center if any anchor
// cannot be resolved.
bool CalculateMeshVertexAnchorCentroid(const std::vector<MeshVertexAnchorRef>& anchors, nifly::Vector3& center);
