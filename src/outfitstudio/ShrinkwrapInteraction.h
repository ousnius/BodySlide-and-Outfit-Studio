/*
BodySlide and Outfit Studio
See the included LICENSE file
*/
#pragma once

#include "components/ShrinkwrapSession.h"
#include "components/UndoState.h"
#include "components/Mesh.h"
#include "project/EditorState.h"
#include "project/OutfitProject.h"
#include "render/GLSurface.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

namespace AdaptiveShrinkwrap {
enum class ToolMode { Projection, Attachments, Lattice, Sections };

inline Preview PreviewMode(ToolMode mode, bool includeAttachments) {
	if (mode == ToolMode::Sections)
		return Preview::Sections;
	if (mode == ToolMode::Attachments || (mode == ToolMode::Lattice && includeAttachments))
		return Preview::Attached;
	return Preview::Cage;
}

struct SurfaceVisibility {
	bool projection, attachment;
};

inline SurfaceVisibility VisibleSurfaces(int body, int reference, bool showSurface, bool showReference) {
	// A shared mesh has one visibility switch, even if projection is off.
	return {body > 0 && showSurface, reference > 0 && reference != body && showReference};
}

// Even a single pin drives a whole rigid group. Leave that group out
// when attaching the remaining profiles to a second reference.
inline VertexGroup RemainingGroups(const VertexGroups& groups, const std::vector<Region>& regions, size_t count) {
	std::vector<bool> assigned(count);
	for (const auto& r : regions)
		for (auto i : r.indices)
			assigned[i] = true;
	VertexGroup result;
	for (const auto& members : groups)
		if (std::none_of(members.begin(), members.end(), [&](auto i) { return assigned[i]; }))
			result.insert(result.end(), members.begin(), members.end());
	return result;
}

inline bool GroupAttached(const VertexGroup& members, const VertexGroup& indices) {
	return std::any_of(members.begin(), members.end(), [&](auto i) { return std::binary_search(indices.begin(), indices.end(), i); });
}

// Remove split seam copies together. Check a reduced rigid fit before
// replacing the attachment so a failed edit leaves the preview usable.
inline bool DetachFromRegion(std::vector<Region>& regions, size_t index, const VertexGroup& members) {
	if (index >= regions.size())
		return false;
	const auto& indices = regions[index].indices;
	std::vector<bool> keep(indices.size(), true);
	for (auto i : members) {
		auto it = std::lower_bound(indices.begin(), indices.end(), i);
		if (it != indices.end() && *it == i)
			keep[it - indices.begin()] = false;
	}
	if (std::all_of(keep.begin(), keep.end(), [](bool b) { return b; }))
		return false;
	if (std::none_of(keep.begin(), keep.end(), [](bool b) { return b; })) {
		regions.erase(regions.begin() + index);
		return true;
	}

	Region next = regions[index];
	if (!next.binding.KeepSamples(keep))
		return false;
	if (next.rigid) {
		MeshAnalysis::SimilarityTransform fit;
		if (!next.surface || !next.binding.Rigid(*next.surface, fit))
			return false;
	}
	next.indices.clear();
	for (size_t i = 0; i < indices.size(); ++i)
		if (keep[i])
			next.indices.push_back(indices[i]);
	regions[index] = std::move(next);
	return true;
}

// Share the same bind pose across regions in a single rebind operation.
class AttachmentPose {
	Surface rest;
	Points original;

	// Recover the pose before this slider alone, retaining other active sliders.
	// Never modify the project or the visible snapshot while binding.
	static bool UnapplySlider(OutfitProject& project, const Mesh& mesh, const UndoStateProject& edit, Points& points) {
		auto shape = project.GetWorkNif()->FindBlockByName<nifly::NiShape>(mesh.shapeName);
		if (!shape || shape->GetNumVertices() != points.size())
			return false;
		Points delta(points.size());
		project.GetSliderDiff(shape, edit.sliderName, delta);
		for (size_t i = 0; i < points.size(); ++i)
			points[i] -= mesh.xformMeshToModel.ApplyTransformToDiff(Mesh::TransformDiffNifToMesh(delta[i] * edit.sliderscale));
		return true;
	}

public:
	bool Bind(const Points& source,
			  Region& region,
			  float distance,
			  const Surface& reference,
			  OutfitProject& project,
			  const Mesh& referenceMesh,
			  const Mesh& sourceMesh,
			  const UndoStateProject& edit) {
		// Snap uses the current nearest point. Follow and Rigid transfer
		// movement from the pose before the slider to the visible pose.
		bool live = edit.sliderName.empty() || region.mode == Mode::Snap;
		if (!live && rest.vertices.empty()) {
			rest = reference;
			original = source;
			if (!UnapplySlider(project, referenceMesh, edit, rest.vertices))
				return false;
			// A stationary reference pins the existing edit in place.
			if (rest.vertices != reference.vertices && !UnapplySlider(project, sourceMesh, edit, original))
				return false;
		}
		const auto& points = live ? source : original;
		Points samples;
		for (auto i : region.indices) {
			if (i >= points.size())
				return false;
			samples.push_back(points[i]);
		}
		return bool(region.binding.BindClosest(live ? reference : rest, samples, distance));
	}
};

// Bind into temporary storage so a missing mesh or missed hit cannot
// replace a working attachment set. Each reference has its own slider pose.
template<class Lookup>
bool BindAttachments(const std::vector<RegionSettings>& settings,
					 std::vector<Region>& result,
					 const Points& source,
					 OutfitProject& project,
					 const Mesh& sourceMesh,
					 const UndoStateProject& edit,
					 Lookup lookup) {
	struct Reference {
		const Mesh* mesh = nullptr;
		std::shared_ptr<const Surface> surface;
		AttachmentPose pose;
	};
	std::map<std::string, Reference> references;
	std::vector<Region> next;
	for (const auto& item : settings) {
		auto& ref = references[item.reference];
		if (!ref.mesh) {
			auto [mesh, id] = lookup(item.reference);
			if (!mesh || mesh == &sourceMesh || !id)
				return false;
			ref.mesh = mesh;
			ref.surface = std::make_shared<Surface>(ReadReference(*mesh, id));
		}
		auto& region = next.emplace_back();
		static_cast<RegionSettings&>(region) = item;
		region.surface = ref.surface;
		if (!ref.pose.Bind(source, region, item.distance, *ref.surface, project, *ref.mesh, sourceMesh, edit))
			return false;
	}
	result.swap(next);
	return true;
}

// Capture the same nonzero scale used by the transform brush. ApplyShapeEdits
// converts mesh-space point pairs to rest-space deltas once, on first Apply.
inline bool SliderTarget(OutfitProject& project, const EditorState& editor, nifly::NiShape* shape, UndoStateProject& state) {
	size_t index;
	if (!editor.bEditSlider || !shape || project.IsBaseShape(shape) || editor.activeSlider.empty() || !project.SliderIndexFromName(editor.activeSlider, index)
		|| !project.SliderShow(index) || project.SliderZap(index) || project.SliderUV(index) || project.SliderClamp(index) || project.SliderToggle(index))
		return false;
	float value = project.SliderValue(index);
	if (!std::isfinite(value) || std::abs(value) < 1e-6f)
		return false;
	state.sliderName = editor.activeSlider;
	state.sliderscale = value;
	return true;
}

// Keep the existing orbit and center on the visible target. The default bounding
// sphere wastes most of a wide viewport on narrow or nearly planar garments.
inline void FrameTarget(GLSurface& view, const Points& points, int width, int height) {
	if (points.empty() || width <= 0 || height <= 0)
		return;
	view.FrameModelPoints(points);
	view.camPos.Zero();
	glm::mat4 projection, modelView;
	const float aspect = float(width) / height;
	// At zero distance the orthographic matrix would be singular. Use unit
	// height when measuring the projected extents, then fit the actual view.
	if (!view.perspective)
		view.camPos.z = -1;
	view.ComputeCameraMatrices(aspect, projection, modelView);
	float distance = .0001f;
	for (const auto& p : points) {
		auto eye = modelView * glm::vec4(p.x, p.y, p.z, 1);
		float extent = std::max(std::abs(eye.x * projection[0][0]), std::abs(eye.y * projection[1][1]));
		if (view.perspective)
			distance = std::max(distance, eye.z + 1.1f * extent);
		else
			distance = std::max({distance, 1.1f * extent, eye.z + 1, -eye.z - 1});
	}
	// Leave room in front of the closest point even on an end-on strip.
	view.camPos.z = -distance * 1.02f;
	if (!view.perspective) {
		// Match the offset of GLSurface's orthographic projection window.
		view.camPos.x = view.camOffset.z * aspect * .5f;
		view.camPos.y = view.camOffset.z * .5f;
	}
	// GetPickRay unprojects the far plane. Keep it representable even on
	// tiny ornaments where a fixed far clip rounds to infinity.
	float nearClip = std::min(.1f, distance * .001f);
	view.SetDepthClip(nearClip, std::max(distance * 4, std::min(1000.f, nearClip * 100000)));
	view.UpdateProjection();
}

// Anchor at a fixed screen position in either camera. Orthographic clip.w
// stays at one and its projection window can be offset from the origin.
inline Vector3 CompassOrigin(const glm::mat4& projection, const glm::mat4& model, float depth, float& length) {
	auto clip = projection * glm::vec4(0, 0, -depth, 1);
	length = .095f * clip.w / std::max(projection[0][0], projection[1][1]);
	clip.x = clip.y = -.8f * clip.w;
	auto p = glm::inverse(model) * (glm::inverse(projection) * clip);
	return Vector3(p.x, p.y, p.z) / p.w;
}

inline void ZoomTarget(GLSurface& view, int rotation, bool fine) {
	if (!rotation)
		return;
	float start = view.camPos.z;
	view.DollyCamera(rotation);
	// Bound a wheel step relative to the orbit distance, even below one
	// integer dolly unit. Shift uses one tenth of the normal step.
	float limit = std::abs(start) * .12f;
	float step = std::clamp(view.camPos.z - start, -limit, limit);
	view.camPos.z = std::min(-2 * view.zNear, start + step * (fine ? .1f : 1.f));
}

// Coordinates are in viewport pixels. A box includes all visible cage layers,
// including controls at the same screen position on the far side of the cage.
struct ScreenControl {
	size_t index;
	float x, y, depth;
};

inline int PickControl(const std::vector<ScreenControl>& points, int x, int y, int radius, int after = -1) {
	using Hit = std::tuple<float, float, int>;
	std::optional<Hit> first, current, next;
	auto hit = [&](const ScreenControl& p) {
		float dx = p.x - x, dy = p.y - y;
		return Hit{dx * dx + dy * dy, p.depth, int(p.index)};
	};
	if (after >= 0)
		for (const auto& p : points)
			if (int(p.index) == after && std::get<0>(hit(p)) <= radius * radius)
				current = hit(p);
	for (const auto& p : points) {
		auto candidate = hit(p);
		if (std::get<0>(candidate) > radius * radius)
			continue;
		if (!first || candidate < *first)
			first = candidate;
		if (current && candidate > *current && (!next || candidate < *next))
			next = candidate;
	}
	return next ? std::get<2>(*next) : first ? std::get<2>(*first) : -1;
}

// A click in the middle of a long triangle can be far from every vertex.
// Sum the screen-space barycentric weights of corners belonging to the
// same group so both triangles of a strip switch rows at the same place.
inline int PickVertexGroup(const std::vector<ScreenControl>& points, const Faces& faces, size_t count, int x, int y, int radius, int after = -1) {
	std::vector<ScreenControl> hits(count, {SIZE_MAX, 0, 0, 2});
	auto distance = [&](const ScreenControl& p) { return (p.x - x) * (p.x - x) + (p.y - y) * (p.y - y); };
	auto consider = [&](const ScreenControl& p) {
		if (p.index >= count || distance(p) > radius * radius)
			return;
		auto& hit = hits[p.index];
		if (hit.index == SIZE_MAX || distance(p) < distance(hit) || (distance(p) == distance(hit) && p.depth < hit.depth))
			hit = p;
	};
	for (const auto& p : points)
		if (p.depth >= -1 && p.depth <= 1)
			consider(p);
	for (const auto& face : faces) {
		const auto& a = points[face.p1];
		const auto& b = points[face.p2];
		const auto& c = points[face.p3];
		if (std::abs(a.depth) > 1 || std::abs(b.depth) > 1 || std::abs(c.depth) > 1)
			continue;
		float area = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
		if (std::abs(area) < 1e-6f)
			continue;
		float u = ((b.y - c.y) * (x - c.x) + (c.x - b.x) * (y - c.y)) / area;
		float v = ((c.y - a.y) * (x - c.x) + (a.x - c.x) * (y - c.y)) / area;
		float w = 1 - u - v;
		if (u < 0 || v < 0 || w < 0)
			continue;
		float depth = a.depth * u + b.depth * v + c.depth * w;
		if (a.index == b.index) {
			u += v;
			v = 0;
		}
		if (a.index == c.index) {
			u += w;
			w = 0;
		}
		else if (b.index == c.index) {
			v += w;
			w = 0;
		}
		size_t group = u >= v && u >= w ? a.index : v >= w ? b.index : c.index;
		consider({group, float(x), float(y), depth});
	}
	hits.erase(std::remove_if(hits.begin(), hits.end(), [](const auto& p) { return p.index == SIZE_MAX; }), hits.end());
	return PickControl(hits, x, y, radius, after);
}

enum class Selection { Replace, Add, Subtract, Invert };

inline Selection BoxMode(bool shift, bool ctrl) {
	return ctrl ? Selection::Subtract : shift ? Selection::Add : Selection::Replace;
}

inline std::array<size_t, 3> ControlUVW(size_t i, const Grid& grid) {
	size_t u = grid.count[0], v = grid.count[1];
	return {i % u, i / u % v, i / (u * v)};
}

inline std::vector<size_t> SelectControls(const std::vector<size_t>& selected, const std::vector<size_t>& hits, Selection mode, size_t count) {
	// Preserve order so the most recently added point still defines Select Layer.
	if (mode == Selection::Replace)
		return hits;
	std::vector<bool> inBox(count), wasSelected(count);
	for (auto i : hits)
		inBox[i] = true;
	std::vector<size_t> result;
	for (auto i : selected) {
		wasSelected[i] = true;
		if (!inBox[i] || mode == Selection::Add)
			result.push_back(i);
	}
	if (mode != Selection::Subtract)
		for (auto i : hits)
			if (!wasSelected[i])
				result.push_back(i);
	return result;
}

inline std::vector<size_t> BoxHits(const std::vector<ScreenControl>& points, int x0, int y0, int x1, int y1) {
	std::vector<size_t> hits;
	for (const auto& p : points)
		if (p.x >= std::min(x0, x1) && p.x <= std::max(x0, x1) && p.y >= std::min(y0, y1) && p.y <= std::max(y0, y1))
			hits.push_back(p.index);
	return hits;
}

// Grow/shrink one face-adjacent ring in the undeformed grid. A missing
// neighbor at a boundary is not an unselected control.
inline void SelectRing(std::vector<size_t>& selected, const Lattice& cage, const Grid& grid, bool grow) {
	std::vector<bool> active(cage.Controls().size());
	for (auto i : selected)
		active[i] = true;
	auto next = active;
	for (int w = 0; w < grid.count[2]; ++w)
		for (int v = 0; v < grid.count[1]; ++v)
			for (int u = 0; u < grid.count[0]; ++u) {
				auto i = cage.Index(u, v, w);
				if (active[i] == grow)
					continue;
				for (int d : {-1, 1})
					for (auto j : {cage.Index(u + d, v, w), cage.Index(u, v + d, w), cage.Index(u, v, w + d)})
						if (j < active.size() && active[j] == grow)
							next[i] = grow;
			}
	selected.clear();
	for (size_t i = 0; i < next.size(); ++i)
		if (next[i])
			selected.push_back(i);
}

inline void SelectControl(std::vector<size_t>& selected, int hit, bool shift, bool ctrl) {
	if (!shift && !ctrl)
		selected.clear();
	if (hit < 0)
		return;
	auto it = std::find(selected.begin(), selected.end(), size_t(hit));
	if (it == selected.end()) {
		if (!ctrl)
			selected.push_back(hit);
	}
	else
		selected.erase(it);
}

// Local drag history must never push project edits before Apply.
class CageHistory {
	std::vector<Points> undo, redo;

public:
	void Record(const Points& before, const Points& after) {
		if (before == after)
			return;
		if (undo.size() == 40)
			undo.erase(undo.begin());
		undo.push_back(before);
		redo.clear();
	}

	bool Step(Lattice& cage, bool forward) {
		auto& from = forward ? redo : undo;
		auto& to = forward ? undo : redo;
		if (from.empty())
			return false;
		auto current = cage.Controls();
		if (!cage.SetControls(from.back()))
			return false;
		to.push_back(std::move(current));
		from.pop_back();
		return true;
	}
};

inline bool UsesVector(Direction direction) {
	return direction == Direction::Model || direction == Direction::Lattice;
}
} // namespace AdaptiveShrinkwrap
