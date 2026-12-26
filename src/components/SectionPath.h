/*
BodySlide and Outfit Studio
See the included LICENSE file
*/
#pragma once
#include "AdaptiveShrinkwrap.h"
#include "utils/AABBTree.h"
#include <limits>
#include <memory>

namespace AdaptiveShrinkwrap {
// All positions are in model space. The contact and two width landmarks
// are members of the section. Supply sections in open path order.
struct Section {
	std::vector<size_t> members;
	size_t contact = SIZE_MAX, left = SIZE_MAX, right = SIZE_MAX;
};

using VertexGroup = std::vector<size_t>;
using VertexGroups = std::vector<VertexGroup>;

struct FollowPoint {
	uint64_t reference = 0;
	Vector3 rest;
};

enum class Direction { None, Model, Lattice, SourceNormal, ReferenceNormal, Nearest };
struct PathOptions {
	Direction direction = Direction::None;
	Vector3 axis{0, 0, -1};
	Matrix3 cageRotation;
	AABBTree::RayOptions ray;
	float offset = 0, alignment = 0, twist = 1, strainTolerance = .001f, distanceTolerance = .001f;
	unsigned iterations = 16;
	bool clearance = false;
	float radius = 1;
};
struct PathReport {
	unsigned iterations = 0;
	// goalError is distance to the blended contact goal, not surface clearance.
	float strain = 0, maxStretch = 0, goalError = 0, shapeConflict = 0, minGap = std::numeric_limits<float>::infinity();
	size_t penetrations = 0, ambiguous = 0, contacts = 0, clear = 0, orientationConflicts = 0;
	size_t distortedFaces = 0;
	bool clearanceChecked = false, unresolved = false;
};

// Own the BVH inputs. Rebuild explicitly when the projection mesh changes.
class ProjectionSurface {
	Surface mesh;
	std::unique_ptr<AABBTree> tree;
	std::vector<AABBTriangleDistanceData> distances;
	friend class SectionPath;
	bool Closest(Vector3 p, float radius, Vector3& point, Vector3& normal) const;

	Status Project(Vector3& position, Vector3& normal, const PathOptions& options, const Points& normals, size_t i) const;

public:
	// Model-space projection without reconstruction. Misses and fully masked vertices stay put.
	// Supply one source normal per vertex only for SourceNormal. An empty mask means full influence.
	Status ProjectVertices(const Points& source, const Points& normals, const std::vector<float>& mask, const PathOptions& options, Points& result) const;
	// Closed rectangular bands only. A masked corner protects its entire loop.
	Status ProjectStrap(const Surface& source, const std::vector<float>& mask, const PathOptions& options, Points& result) const;
	// Each group moves rigidly. Without user groups, use automatic strap loops.
	// A full mask protects its group. Ungrouped vertices move only with attachments.
	Status ProjectGroups(const Surface& source,
						 const VertexGroups& groups,
						 const std::vector<float>& mask,
						 const Points& goals,
						 const std::vector<float>& weights,
						 const PathOptions& options,
						 Points& result,
						 const std::vector<FollowPoint>& follow = {}) const;
	Status Reset(Surface surface);
};

class SectionPath {
	struct Station {
		Section section;
		float spacing = 0;
		Vector3 goal, normal, tangent, width;
		float weight = 0;
	};
	std::vector<Station> stations;
	Points local, path, scratch;
	Faces triangles;
	std::vector<float> restArea;
	Status Relax(const PathOptions& options, PathReport& report);
	void Inspect(const ProjectionSurface& body, const PathOptions& options, PathReport& report) const;

public:
	Status Prepare(const Points& rest, Faces faces, std::vector<Section> sections);
	// Pass cage-only positions, optional dense Stage 2 goals and weights, and
	// one source normal per station when requested. Only success publishes output.
	Status Evaluate(const Points& guide,
					const Points& goals,
					const std::vector<float>& weights,
					const ProjectionSurface* body,
					const Points& normals,
					const PathOptions& options,
					Points& result,
					PathReport& report);
};
} // namespace AdaptiveShrinkwrap
