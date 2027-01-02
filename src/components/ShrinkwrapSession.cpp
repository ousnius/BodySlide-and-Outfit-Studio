/*
BodySlide and Outfit Studio
See the included LICENSE file
*/
#include "ShrinkwrapSession.h"
#include "Mesh.h"
#include "UndoState.h"
#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <numeric>
#include <utility>

namespace AdaptiveShrinkwrap {
Surface ReadMesh(const Mesh& mesh, uint64_t key) {
	Surface s;
	s.key = key;
	if (mesh.nTris <= 0 || mesh.nVerts <= 0 || !mesh.tris || !mesh.verts)
		return s;
	s.faces.assign(mesh.tris.get(), mesh.tris.get() + mesh.nTris);
	s.vertices.reserve(mesh.nVerts);
	for (int i = 0; i < mesh.nVerts; ++i)
		s.vertices.push_back(mesh.xformMeshToModel.ApplyTransform(mesh.verts[i]));
	return s;
}

Surface ReadReference(const Mesh& mesh, uint64_t key) {
	auto s = ReadMesh(mesh, key);
	// A zero-area face has no projection normal. Drop it only from the
	// temporary query geometry, retaining vertex IDs and all valid winding.
	auto& faces = s.faces;
	faces.erase(std::remove_if(faces.begin(),
							   faces.end(),
							   [&](const nifly::Triangle& f) { return std::max({f.p1, f.p2, f.p3}) < s.vertices.size() && f.trinormal(s.vertices) == Vector3{}; }),
				faces.end());
	return s;
}

static bool MeshChanges(const Mesh& mesh, const Faces& faces, const Points& source, const Points& result, UndoStateShape& change) {
	auto current = ReadMesh(mesh, 1);
	if (current.vertices != source || current.faces != faces || result.size() != source.size())
		return false;
	change.shapeName = mesh.shapeName;
	for (int i = 0; i < mesh.nVerts; ++i) {
		// Transform only the displacement so untouched local coordinates stay exact.
		auto p = mesh.verts[i] + mesh.xformModelToMesh.ApplyTransformToDiff(result[i] - source[i]);
		if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
			return false;
		if (p != mesh.verts[i]) {
			change.pointStartState[i] = mesh.verts[i];
			change.pointEndState[i] = p;
		}
	}
	return true;
}

// Treat seam copies as one selectable point. Output groups still contain
// the original mesh indices, including every UV and normal split.
static constexpr float seamTolerance = 1e-6f;

VertexPattern::VertexPattern(const Surface& surface) {
	const auto& p = surface.vertices;
	root.resize(p.size());
	std::iota(root.begin(), root.end(), size_t(0));
	for (const auto& seam : MeshAnalysis::CoincidentGroups(p, seamTolerance))
		for (int i : seam)
			root[i] = seam.front();
	edges.resize(p.size());
	for (auto f : surface.faces) {
		if (f.p1 >= p.size() || f.p2 >= p.size() || f.p3 >= p.size())
			continue;
		size_t a = root[f.p3];
		for (auto index : {f.p1, f.p2, f.p3}) {
			size_t b = root[index];
			if (a != b) {
				edges[a].insert(b);
				edges[b].insert(a);
			}
			a = b;
		}
	}
}

VertexGroup VertexPattern::Expand(const VertexGroup& selected) const {
	std::vector<bool> used(root.size());
	for (auto i : selected)
		if (i < root.size())
			used[root[i]] = true;
	VertexGroup result;
	for (size_t i = 0; i < root.size(); ++i)
		if (used[root[i]])
			result.push_back(i);
	return result;
}

VertexGroup VertexPattern::Linked(const VertexGroup& selected) const {
	std::vector<unsigned char> seen(root.size());
	VertexGroup result;
	for (auto i : selected)
		if (i < root.size() && !std::exchange(seen[root[i]], 1))
			result.push_back(root[i]);
	for (size_t i = 0; i < result.size(); ++i)
		for (auto j : edges[result[i]])
			if (!std::exchange(seen[j], 1))
				result.push_back(j);
	return result;
}

// A change in corner count can leave several complete rings at a strap
// end. Follow the edge front from the last accepted row. Keep an irregular
// cap intact unless every layer is a single cycle of the same size.
static VertexGroups EndRings(const std::vector<std::set<size_t>>& edges, const VertexGroup& last, const VertexGroup& part) {
	std::set<size_t> remaining(part.begin(), part.end());
	VertexGroups rings;
	while (!remaining.empty()) {
		std::set<size_t> row;
		for (auto i : rings.empty() ? last : rings.back())
			for (auto j : edges[i])
				if (remaining.erase(j))
					row.insert(j);
		if (row.size() < 3 || (!rings.empty() && row.size() != rings.front().size()))
			return {};
		for (auto i : row)
			if (std::count_if(edges[i].begin(), edges[i].end(), [&](auto j) { return row.count(j); }) != 2)
				return {};
		auto& ring = rings.emplace_back();
		ring.push_back(*row.begin());
		row.erase(row.begin());
		for (size_t i = 0; i < ring.size(); ++i)
			for (auto j : edges[ring[i]])
				if (row.erase(j))
					ring.push_back(j);
		if (!row.empty())
			return {};
	}
	return rings;
}

bool VertexPattern::Add(const Surface& surface, const VertexGroup& selected, bool repeat, VertexGroups& groups) const {
	const auto& p = surface.vertices;
	if (p.size() != root.size())
		return false;
	std::set<size_t> seed;
	std::vector<bool> taken(root.size());
	for (const auto& group : groups)
		for (auto i : group) {
			if (i >= root.size())
				return false;
			taken[root[i]] = true;
		}
	for (auto i : selected) {
		if (i >= root.size() || taken[root[i]])
			return false;
		seed.insert(root[i]);
	}
	if (seed.size() < 2)
		return false;

	VertexGroups found{VertexGroup(seed.begin(), seed.end())};
	for (auto i : seed)
		taken[i] = true;
	auto radius = [&](const VertexGroup& group) {
		Vector3 center;
		for (auto i : group)
			center += p[i] / float(group.size());
		float r = 0;
		for (auto i : group)
			r = std::max(r, p[i].DistanceTo(center));
		return r;
	};
	float size = radius(found.front());
	auto accept = [&](VertexGroup& group) {
		if (group.size() != seed.size())
			return;
		float extent = radius(group);
		if (extent < size * .5f || extent > size * 2)
			return;
		for (auto i : group)
			taken[i] = true;
		found.push_back(std::move(group));
	};
	bool whole = repeat && Linked(found.front()).size() == seed.size();
	if (whole) {
		if (Linked({*seed.begin()}).size() != seed.size())
			return false;
		// A whole ornament repeats on disconnected pieces, not along edges.
		int count = 0;
		auto parts = MeshAnalysis::ConnectedParts(p, surface.faces, seamTolerance, nullptr, &count);
		VertexGroups pieces(count);
		std::vector<bool> skip(count);
		for (size_t i = 0; i < p.size(); ++i) {
			if (taken[root[i]])
				skip[parts[i]] = true;
			if (i == root[i])
				pieces[parts[i]].push_back(i);
		}
		for (int i = 0; i < count; ++i)
			if (!skip[i] && pieces[i].size() == seed.size())
				found.push_back(std::move(pieces[i]));
	}
	else if (repeat) {
		// Each connected piece of the one-edge frontier is a possible next
		// row. Walk both ways and stop at gaps and changes in vertex count.
		for (size_t k = 0; k < found.size(); ++k) {
			std::set<size_t> frontier;
			for (auto i : found[k])
				for (auto j : edges[i])
					if (!taken[j])
						frontier.insert(j);
			while (!frontier.empty()) {
				VertexGroup row{*frontier.begin()};
				frontier.erase(frontier.begin());
				for (size_t i = 0; i < row.size(); ++i)
					for (auto j : edges[row[i]])
						if (frontier.erase(j))
							row.push_back(j);
				accept(row);
			}
		}
	}
	// Short end caps and connectors can have a different topology. Keep
	// them as separate, removable groups rather than tearing them away.
	if (repeat && !whole && found.size() > 1) {
		std::vector<bool> visited = taken;
		size_t rows = found.size();
		for (size_t k = 0; k < rows; ++k) {
			VertexGroups caps;
			for (auto i : found[k])
				for (auto j : edges[i]) {
					if (visited[j])
						continue;
					VertexGroup part{j};
					visited[j] = true;
					for (size_t n = 0; n < part.size(); ++n)
						for (auto v : edges[part[n]])
							if (!visited[v]) {
								visited[v] = true;
								part.push_back(v);
							}
					if (part.size() < 2 || part.size() > 4 * seed.size() || part.size() >= rows * seed.size())
						continue;
					auto rings = EndRings(edges, found[k], part);
					if (rings.empty())
						caps.push_back(std::move(part));
					else
						for (auto& ring : rings)
							caps.push_back(std::move(ring));
				}
			for (auto& part : caps)
				found.push_back(std::move(part));
		}
	}
	std::vector<size_t> owner(root.size(), SIZE_MAX);
	for (size_t i = 0; i < found.size(); ++i)
		for (auto j : found[i])
			owner[j] = i;
	size_t start = groups.size();
	groups.resize(start + found.size());
	for (size_t i = 0; i < root.size(); ++i)
		if (owner[root[i]] != SIZE_MAX)
			groups[start + owner[root[i]]].push_back(i);
	return true;
}

bool ProjectionBatch::Add(const Mesh& mesh) {
	if (std::any_of(targets.begin(), targets.end(), [&](const Target& t) { return t.name == mesh.shapeName; }))
		return false;
	if (!mesh.verts || !mesh.tris || mesh.nVerts <= 0 || mesh.nTris <= 0)
		return false;
	Target target;
	target.name = mesh.shapeName;
	target.source = ReadMesh(mesh, 1);
	const auto& points = target.source.vertices;
	// CoincidentGroups indexes floor(coordinate / seamTolerance) in int64_t cells.
	for (auto& p : points)
		for (int k = 0; k < 3; ++k)
			if (!(std::abs(p[k] / seamTolerance) < float(INT64_MAX)))
				return false;
	target.normals.resize(points.size());
	for (auto f : target.source.faces) {
		if (std::max({f.p1, f.p2, f.p3}) >= points.size())
			return false;
		auto n = f.trinormal(points.data());
		for (auto i : {f.p1, f.p2, f.p3})
			target.normals[i] += n;
	}
	for (auto& n : target.normals)
		if (!n.IsZero())
			n.Normalize();
	if (mesh.mask)
		target.mask.assign(mesh.mask.get(), mesh.mask.get() + mesh.nVerts);
	targets.push_back(std::move(target));
	results.clear();
	return true;
}

Status ProjectionBatch::Project(const ProjectionSurface& body, const PathOptions& options, float influence, bool preserveShape) {
	if (!(influence >= 0 && influence <= 1))
		return {Error::Weight};
	std::vector<Points> next(targets.size());
	for (size_t i = 0; i < targets.size(); ++i) {
		const auto& t = targets[i];
		if (preserveShape) {
			if (influence != 1)
				return {Error::Configuration};
			if (auto status = body.ProjectStrap(t.source, t.mask, options, next[i]); !status)
				return status;
			continue;
		}
		if (auto status = body.ProjectVertices(t.source.vertices, t.normals, t.mask, options, next[i]); !status)
			return status;
		if (influence < 1) {
			for (size_t j = 0; j < next[i].size(); ++j) {
				const auto& p = t.source.vertices[j];
				next[i][j] = p + (next[i][j] - p) * influence;
			}
		}
	}
	results.swap(next);
	return {};
}

bool ProjectionBatch::Changes(const std::vector<Mesh*>& meshes, std::vector<UndoStateShape>& changes) const {
	if (meshes.size() != targets.size() || results.size() != targets.size())
		return false;
	std::vector<UndoStateShape> next;
	for (size_t i = 0; i < targets.size(); ++i) {
		const auto& t = targets[i];
		auto mesh = meshes[i];
		if (!mesh || mesh->shapeName != t.name || !MeshChanges(*mesh, t.source.faces, t.source.vertices, results[i], next.emplace_back()))
			return false;
		if (next.back().pointStartState.empty())
			next.pop_back();
	}
	changes.swap(next);
	return true;
}

bool Session::Changes(const Mesh& mesh, const Faces& faces, UndoStateShape& change) const {
	return MeshChanges(mesh, faces, cage.Rest(), Result(), change);
}

Status Session::Place(const Grid& placement, const Points& rest) {
	if (!cage.Rest().empty() && &rest != &cage.Rest() && rest != cage.Rest())
		return {Error::Configuration};
	if (auto status = cage.ResetGrid(placement, rest); !status)
		return status;
	grid = placement;
	sections.clear();
	path = {};
	normals.clear();
	result = cage.Rest();
	return {};
}

Status Session::Bind(Region& region, const Surface& reference, float distance) {
	Points points;
	for (auto i : region.indices) {
		if (i >= cage.Rest().size())
			return {Error::Membership, i};
		points.push_back(cage.Rest()[i]);
	}
	return region.binding.BindClosest(reference, points, distance);
}

Status Session::Slice(const Faces& faces, int length, int depth, int sign, int count) {
	const auto& rest = cage.Rest();
	if (length < 0 || length > 2 || depth < 0 || depth > 2 || depth == length || (sign != 1 && sign != -1) || count < 2 || size_t(count) > rest.size())
		return {Error::Configuration};
	const int width = 3 - length - depth;
	auto local = [&](size_t i) { return grid.rotation.Transpose() * (rest[i] - grid.center); };
	float lo = local(0)[length], hi = lo;
	for (size_t i = 1; i < rest.size(); ++i) {
		float x = local(i)[length];
		lo = std::min(lo, x);
		hi = std::max(hi, x);
	}
	if (!(hi > lo) || !std::isfinite(hi - lo))
		return {Error::Path};
	std::vector<Section> rows(count);
	for (size_t i = 0; i < rest.size(); ++i) {
		float t = (local(i)[length] - lo) / (hi - lo);
		rows[std::min(count - 1, int(t * count))].members.push_back(i);
	}
	Points source(count);
	for (auto& row : rows) {
		if (row.members.size() < 2)
			return {Error::Membership};
		auto bounds = std::minmax_element(row.members.begin(), row.members.end(), [&](size_t a, size_t b) { return local(a)[width] < local(b)[width]; });
		row.left = *bounds.first;
		row.right = *bounds.second;
		float mid = (local(row.left)[width] + local(row.right)[width]) * .5f;
		// Pick a central vertex on the requested contact side. Break ties by
		// transverse position, so alternating triangle order cannot flip sides.
		auto score = [&](size_t i) {
			auto p = local(i);
			return std::make_pair(std::abs(p[width] - mid) - sign * p[depth], p[width]);
		};
		row.contact = *std::min_element(row.members.begin(), row.members.end(), [&](size_t a, size_t b) { return score(a) < score(b); });
	}
	if (auto status = path.Prepare(rest, faces, rows); !status)
		return status;
	std::vector<int> contacts(rest.size(), -1);
	for (size_t i = 0; i < rows.size(); ++i)
		contacts[rows[i].contact] = int(i);
	for (auto f : faces) {
		auto n = f.trinormal(rest.data());
		for (auto j : {f.p1, f.p2, f.p3})
			if (contacts[j] >= 0)
				source[contacts[j]] += n;
	}
	for (auto& n : source)
		if (!n.IsZero())
			n.Normalize();
	normals.swap(source);
	sections.swap(rows);
	return {};
}

// Presets contain indexed regions and reference names. Recompute the
// bindings in each slider pose, never restore old positions or deltas.
std::string ShrinkwrapPreset::Encode(const std::string& target, const Surface& mesh) const {
	using Json = nlohmann::json;
	Json regions = Json::array();
	for (const auto& r : attachments)
		regions.push_back({{"reference", r.reference}, {"indices", r.indices}, {"distance", r.distance},
						   {"weight", r.weight}, {"behavior", r.rigid ? "rigid" : r.mode == Mode::Snap ? "snap" : "follow"}});
	Json data{{"version", 1}, {"target", target}, {"topology", std::to_string(MeshAnalysis::TransferTopology(mesh.vertices.size(), mesh.faces))},
			  {"surface", surface}, {"distance", distance}, {"offset", offset}, {"useAttachments", useAttachments},
			  {"groups", groups}, {"attachments", std::move(regions)}};
	return data.dump();
}

std::optional<ShrinkwrapPreset> ShrinkwrapPreset::Decode(const std::string& data, const std::string& target, const Surface& mesh) {
	using Json = nlohmann::json;
	if (data.size() > MaxFileSize)
		return {};
	const auto j = Json::parse(data, nullptr, false);
	if (!j.is_object() || !j.contains("version") || j["version"] != 1 || !j.contains("target") || j["target"] != target
		|| !j.contains("topology") || j["topology"] != std::to_string(MeshAnalysis::TransferTopology(mesh.vertices.size(), mesh.faces)))
		return {};
	ShrinkwrapPreset preset;
	auto number = [](const Json& value, float& out, float lo, float hi) {
		if (!value.is_number())
			return false;
		out = value.get<float>();
		return out >= lo && out <= hi;
	};
	std::vector<bool> used(mesh.vertices.size());
	auto indices = [&](const Json& values, VertexGroup& result) {
		if (!values.is_array() || values.empty() || values.size() > used.size())
			return false;
		for (auto& id : values) {
			if (!id.is_number_unsigned() || id.get<uint64_t>() >= used.size())
				return false;
			auto v = id.get<size_t>();
			if (used[v])
				return false;
			used[v] = true;
			result.push_back(v);
		}
		return true;
	};
	try {
		preset.surface = j.at("surface").get<std::string>();
		preset.useAttachments = j.at("useAttachments").get<bool>();
		if (preset.surface.empty() || !number(j.at("distance"), preset.distance, .0001f, 100000)
			|| !number(j.at("offset"), preset.offset, -100000, 100000) || !j.at("groups").is_array() || !j.at("attachments").is_array())
			return {};
		for (auto& group : j.at("groups"))
			if (!indices(group, preset.groups.emplace_back()) || group.size() < 2)
				return {};
		std::fill(used.begin(), used.end(), false);
		for (auto& item : j.at("attachments")) {
			auto& r = preset.attachments.emplace_back();
			r.reference = item.at("reference").get<std::string>();
			auto behavior = item.at("behavior").get<std::string>();
			if (r.reference.empty() || !indices(item.at("indices"), r.indices) || !number(item.at("distance"), r.distance, .0001f, 100000)
				|| !number(item.at("weight"), r.weight, 0, 1) || (behavior != "follow" && behavior != "rigid" && behavior != "snap"))
				return {};
			std::sort(r.indices.begin(), r.indices.end());
			r.rigid = behavior == "rigid";
			r.mode = behavior == "snap" ? Mode::Snap : Mode::Follow;
		}
	}
	catch (const Json::exception&) {
		return {};
	}
	return preset;
}

Status Region::Resolve(const Surface& current) {
	if (!rigid)
		return binding.Follow(current, samples, mode);
	MeshAnalysis::SimilarityTransform fit;
	if (auto status = binding.Rigid(current, fit); !status)
		return status;
	samples.clear();
	for (auto p : binding.Rest())
		samples.push_back(fit.Apply(p));
	return {};
}

Status Session::AttachmentGoals(size_t count, const Surface& reference) {
	weights.assign(count, 0);
	goals.resize(count);
	for (auto& region : regions) {
		if (region.weight == 0)
			continue;
		// The dialog resolves its fixed snapshots when binding. Only a live
		// reference supplied by the caller needs to be sampled every frame.
		if (!region.surface) {
			if (auto status = region.Resolve(reference); !status)
				return status;
		}
		const auto& samples = region.samples;
		if (region.indices.size() != samples.size() || samples.size() != region.binding.Rest().size())
			return {Error::Count};
		for (size_t k = 0; k < samples.size(); ++k) {
			size_t i = region.indices[k];
			if (i >= weights.size() || weights[i] != 0)
				return {Error::Membership, i};
			weights[i] = region.weight;
			goals[i] = samples[k];
		}
	}
	return {};
}

Status ProjectionBatch::ProjectGroups(
	const ProjectionSurface& body, const PathOptions& options, const VertexGroups& groups, Session& session, const Surface& reference, bool attach) {
	if (targets.size() != 1)
		return {Error::Count};
	const auto& t = targets.front();
	if (attach) {
		if (auto status = session.AttachmentGoals(t.source.vertices.size(), reference); !status)
			return status;
	}
	else {
		session.weights.assign(t.source.vertices.size(), 0);
		session.goals.resize(t.source.vertices.size());
	}
	std::vector<FollowPoint> follow;
	if (attach && session.regions.size() > 1) {
		follow.resize(t.source.vertices.size());
		for (const auto& r : session.regions) {
			if (r.rigid || r.mode != Mode::Follow || r.weight != 1 || !r.surface)
				continue;
			for (size_t k = 0; k < r.indices.size(); ++k)
				follow[r.indices[k]] = {r.surface->key, r.binding.Rest()[k]};
		}
	}
	std::vector<Points> next(1);
	if (auto status = body.ProjectGroups(t.source, groups, t.mask, session.goals, session.weights, options, next.front(), follow); !status)
		return status;
	results.swap(next);
	return {};
}

Status Session::Evaluate(Preview preview, float strength, const Surface& reference, const ProjectionSurface* body, PathOptions options,
						 const std::vector<float>& mask) {
	if (!mask.empty() && mask.size() != cage.Rest().size())
		return {Error::Count};
	for (size_t i = 0; i < mask.size(); ++i)
		if (!(mask[i] >= 0 && mask[i] <= 1))
			return {Error::Weight, i};
	// Mask the complete displacement, even when attachments or the path move
	// a vertex independently of the cage. Always start from the captured rest pose.
	auto publish = [&]() -> Status {
		if (!mask.empty())
			return Blend(result, cage.Rest(), mask);
		return {};
	};
	if (auto status = cage.Evaluate(guide, strength); !status)
		return status;
	if (preview == Preview::Cage) {
		result.swap(guide);
		return publish();
	}
	if (auto status = AttachmentGoals(guide.size(), reference); !status)
		return status;
	if (preview == Preview::Sections) {
		options.cageRotation = grid.rotation;
		if (auto status = path.Evaluate(guide, goals, weights, body, normals, options, result, report); !status)
			return status;
		return publish();
	}
	if (auto status = Blend(guide, goals, weights); !status)
		return status;
	result.swap(guide);
	return publish();
}
} // namespace AdaptiveShrinkwrap
