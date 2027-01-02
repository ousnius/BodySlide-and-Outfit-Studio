/*
BodySlide and Outfit Studio
See the included LICENSE file
*/
#pragma once
#include "SectionPath.h"
#include <memory>
#include <set>
#include <string>

class Mesh;
struct UndoStateShape;

namespace AdaptiveShrinkwrap {
Surface ReadMesh(const Mesh& mesh, uint64_t key);
Surface ReadReference(const Mesh& mesh, uint64_t key);

// Vertex selection from the garment, independent of lattice controls.
class VertexPattern {
	std::vector<size_t> root;
	std::vector<std::set<size_t>> edges;

public:
	explicit VertexPattern(const Surface& surface);
	bool Primary(size_t i) const { return root[i] == i; }
	VertexGroup Expand(const VertexGroup& selected) const;
	VertexGroup Linked(const VertexGroup& selected) const;
	bool Add(const Surface& surface, const VertexGroup& selected, bool repeat, VertexGroups& groups) const;
};

class Session;

// Snapshots of the visible meshes, including any live slider edits.
// A failed evaluation never publishes a partial set of previews.
class ProjectionBatch {
	struct Target {
		std::string name;
		Surface source;
		Points normals;
		std::vector<float> mask;
	};
	std::vector<Target> targets;
	std::vector<Points> results;

public:
	bool Add(const Mesh& mesh);
	size_t Size() const { return targets.size(); }
	Status Project(const ProjectionSurface& body, const PathOptions& options, float influence = 1, bool preserveShape = false);
	Status ProjectGroups(const ProjectionSurface& body, const PathOptions& options, const VertexGroups& groups, Session& session, const Surface& reference, bool attach);
	const std::vector<float>& Mask(size_t i) const { return targets[i].mask; }
	const Surface& Source(size_t i) const { return targets[i].source; }
	const Points& Result(size_t i) const { return results[i]; }
	bool Changes(const std::vector<Mesh*>& meshes, std::vector<UndoStateShape>& changes) const;
};

enum class Preview { Cage, Attached, Sections };

struct RegionSettings {
	std::vector<size_t> indices;
	std::string reference;
	float distance = 10;
	float weight = 1;
	Mode mode = Mode::Follow;
	bool rigid = false;
};

struct Region : RegionSettings {
	Attachments binding;
	// Dialog snapshots are shared by regions on the same mesh. Standalone
	// sessions can still supply a dynamic surface to Evaluate.
	std::shared_ptr<const Surface> surface;
	Points samples;
	Status Resolve(const Surface& current);
};

struct ShrinkwrapPreset {
	static constexpr size_t MaxFileSize = 4 * 1024 * 1024;
	std::string surface;
	float distance = 10, offset = 0;
	bool useAttachments = true;
	VertexGroups groups;
	std::vector<RegionSettings> attachments;

	std::string Encode(const std::string& target, const Surface& mesh) const;
	static std::optional<ShrinkwrapPreset> Decode(const std::string& data, const std::string& target, const Surface& mesh);
};

// A single target in viewport model space. Reference keys are valid for one dialog.
class Session {
	friend class ProjectionBatch;
	Status AttachmentGoals(size_t count, const Surface& reference);
	SectionPath path;
	Points normals, guide, goals;
	std::vector<float> weights;
	Points result;

public:
	Grid grid;
	Lattice cage;
	std::vector<Region> regions;
	std::vector<Section> sections;
	PathReport report;

	Status Place(const Grid& placement, const Points& rest);
	Status Bind(Region& region, const Surface& reference, float distance);
	// Slice an open, approximately straight band along one cage axis.
	Status Slice(const Faces& faces, int length, int depth, int sign, int count);
	Status Evaluate(Preview preview, float strength, const Surface& reference, const ProjectionSurface* body, PathOptions options,
					const std::vector<float>& mask = {});
	const Points& Result() const { return result; }
	bool Changes(const Mesh& mesh, const Faces& faces, UndoStateShape& change) const;
};
} // namespace AdaptiveShrinkwrap
