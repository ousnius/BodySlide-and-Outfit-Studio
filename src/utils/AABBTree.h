#pragma once

#include "Object3d.hpp"

#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

struct IntersectResult;

struct AABBTriangleDistanceData {
	nifly::Vector3 v1;
	nifly::Vector3 edge12;
	nifly::Vector3 edge13;
	nifly::Vector3 edge23;
	float areaMetric = 0.0f;
};

struct AABB {
	nifly::Vector3 min;
	nifly::Vector3 max;

	AABB() {}
	AABB(const nifly::Vector3& newMin, const nifly::Vector3& newMax);

	AABB(const nifly::Vector3* points, const uint16_t nPoints);
	AABB(const nifly::Vector3* points, const uint16_t* indices, const uint16_t nPoints);

	void AddBoxToMesh(std::vector<nifly::Vector3>& verts, std::vector<nifly::Edge>& edges);

	void Merge(const nifly::Vector3* points, const uint16_t* indices, const uint16_t nPoints);
	void Merge(const AABB& other);

	bool IntersectAABB(const AABB& other);

	bool IntersectRay(const nifly::Vector3& Origin, const nifly::Vector3& Direction, nifly::Vector3* outCoord);

	float DistanceSquaredToPoint(const nifly::Vector3& point) const;

	bool IntersectSphere(const nifly::Vector3& Origin, const float radius);
};

class AABBTree {
	uint32_t facetCount = 0;
	uint32_t max_depth = 100;
	uint32_t min_facets = 2;
	nifly::Vector3* vertexRef = nullptr;
	nifly::Triangle* triRef = nullptr;

public:
	enum class RayDirection { Positive, Negative, Both };
	enum class RaySide { TwoSided, Front, Back };
	struct RayOptions {
		RayDirection direction = RayDirection::Positive;
		RaySide side = RaySide::TwoSided;
		double minDistance = 0;
		double maxDistance = std::numeric_limits<double>::max();
	};
	struct RayHit {
		uint32_t facet;
		int sign;
		double distance;
		nifly::Vector3 point;
		nifly::Vector3 normal;
		std::array<double, 3> bary;
	};
	// Inclusive distances in tree space. Front faces oppose the signed cast.
	// Equal travel prefers positive, then lower input facet index.
	std::optional<RayHit> NearestRayHit(const nifly::Vector3& origin, const nifly::Vector3& direction, const RayOptions& options) const;

	bool bFlag = false;
	uint32_t depthCounter = 0;
	uint32_t sentinel = 0;

	class AABBTreeNode {
		friend class AABBTree;
		std::unique_ptr<AABBTreeNode> N;
		std::unique_ptr<AABBTreeNode> P;
		AABBTreeNode* parent = nullptr;
		AABB mBB;
		AABBTree* tree = nullptr;
		std::unique_ptr<uint32_t[]> mIFacets;
		uint32_t nFacets = 0;

	public:
		AABBTreeNode() {}

		// Recursively generates AABB Tree nodes using the referenced data.
		AABBTreeNode(std::vector<uint32_t>& facetIndices, AABBTree* treeRef, AABBTreeNode* parentRef, const uint32_t depth);

		// As above, but facetIndices is modified with in-place sorting rather than using vector::push_back to generate sub lists.
		// Sorting swaps from front of list to end when pos midpoints are found at the beginning of the list.
		AABBTreeNode(std::vector<uint32_t>& facetIndices, const uint32_t start, const uint32_t end, AABBTree* treeRef, AABBTreeNode* parentRef, const uint32_t depth);

		nifly::Vector3 Center();

		void AddDebugFrames(std::vector<nifly::Vector3>& verts, std::vector<nifly::Edge>& edges, const uint32_t maxdepth = 0, const uint32_t curdepth = 0);
		void AddRayIntersectFrames(nifly::Vector3& origin, nifly::Vector3& direction, std::vector<nifly::Vector3>& verts, std::vector<nifly::Edge>& edges);
		bool IntersectRay(nifly::Vector3& origin, nifly::Vector3& direction, std::vector<IntersectResult>* results);
		bool IntersectSphere(nifly::Vector3& origin, const float radius, std::vector<IntersectResult>* results);
		bool ClosestFacetInSphere(nifly::Vector3& origin,
								   const float radiusSquared,
								   float& bestDistSquared,
								   uint32_t& facetIndex,
								   nifly::Vector3* closestPoint,
								   const std::vector<AABBTriangleDistanceData>* triangleDistanceData);
		void UpdateAABB(const AABB* childBB = nullptr);
		// Recalculates this node's box and every box below it from the vertex
		// positions as they are now. Unlike UpdateAABB, boxes shrink again
		// rather than only growing to cover what moved.
		void Refit();
	};

	std::unique_ptr<AABBTreeNode> root;

public:
	AABBTree() {}
	AABBTree(nifly::Vector3* vertices, nifly::Triangle* facets, const uint32_t nFacets, const uint32_t maxDepth, const uint32_t minFacets);

	uint32_t MinFacets();
	uint32_t MaxDepth();

	nifly::Vector3 Center();

	// Calculate bounding box and geometric average.
	void CalcAABBandGeoAvg(std::vector<uint32_t>& forFacets, AABB& outBB, nifly::Vector3& outAxisAvg);

	// Calculate bounding box and geometric average for sub list.
	void CalcAABBandGeoAvg(std::vector<uint32_t>& forFacets, const uint32_t start, const uint32_t end, AABB& outBB, nifly::Vector3& outAxisAvg);
	void CalcAABBandGeoAvg(const uint32_t forFacets[], const uint32_t start, const uint32_t end, AABB& outBB, nifly::Vector3& outAxisAvg);
	void BuildDebugFrames(nifly::Vector3** outVerts, uint16_t* outNumVerts, nifly::Edge** outEdges, uint32_t* outNumEdges);
	void BuildRayIntersectFrames(nifly::Vector3& origin, nifly::Vector3& direction, nifly::Vector3** outVerts, uint16_t* outNumVerts, nifly::Edge** outEdges, uint32_t* outNumEdges);
	// Fits every box of the tree to the vertex positions as they are now,
	// keeping the split the tree was built with. Far cheaper than building a
	// new tree, so it is the way to catch a tree up with deformed geometry -
	// but the split gets worse the further the geometry moves, so it does not
	// replace a rebuild.
	void Refit();
	bool IntersectRay(nifly::Vector3& origin, nifly::Vector3& direction, std::vector<IntersectResult>* results = nullptr);
	bool IntersectSphere(nifly::Vector3& origin, const float radius, std::vector<IntersectResult>* results = nullptr);
	bool ClosestFacetInSphere(nifly::Vector3& origin,
						 const float radius,
						 uint32_t& facetIndex,
						 nifly::Vector3* closestPoint = nullptr,
						 const std::vector<AABBTriangleDistanceData>* triangleDistanceData = nullptr);
	static void BuildTriangleDistanceData(const nifly::Vector3* vertices,
									 const nifly::Triangle* facets,
									 uint32_t nFacets,
									 std::vector<AABBTriangleDistanceData>& outData);
};

struct IntersectResult {
	uint32_t HitFacet = 0;
	float HitDistance = 0.0f;
	nifly::Vector3 HitCoord;
	AABBTree::AABBTreeNode* bvhNode = nullptr;
};
