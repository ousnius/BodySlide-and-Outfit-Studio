/*
BodySlide and Outfit Studio
See the included LICENSE file
*/
#include "SectionPath.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <utility>

namespace AdaptiveShrinkwrap {
namespace {
bool Valid(const Vector3& p) {
	return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}
bool Unit(Vector3& p) {
	float length = p.length();
	if (!(length > 0) || !std::isfinite(length))
		return false;
	p = p / length;
	return true;
}
bool Transverse(Vector3& w, const Vector3& t) {
	if (!Unit(w))
		return false;
	w -= t * t.dot(w);
	return w.length() > 1e-5f && Unit(w);
}
bool Tangent(const Points& path, size_t i, Vector3& t) {
	auto a = i ? path[i] - path[i - 1] : path[1] - path[0];
	auto b = i + 1 < path.size() ? path[i + 1] - path[i] : a;
	if (!Unit(a) || !Unit(b))
		return false;
	t = a + b;
	return t.length() > 1e-4f && Unit(t);
}
// Shortest rotation taking a to b. A half turn has no unique axis.
bool RotateTo(Vector3& w, const Vector3& a, const Vector3& b) {
	float d = 1 + a.dot(b);
	if (d <= 1e-6f)
		return false;
	auto v = a.cross(b);
	w += v.cross(w) + v.cross(v.cross(w)) / d;
	return Valid(w);
}
bool Transport(Vector3& w, const Vector3& a, const Vector3& b) {
	return RotateTo(w, a, b) && Transverse(w, b);
}
float Angle(const Vector3& a, const Vector3& b, const Vector3& t) {
	return std::atan2(t.dot(a.cross(b)), a.dot(b));
}
Vector3 Roll(const Vector3& w, const Vector3& t, float angle) {
	return w * std::cos(angle) + t.cross(w) * std::sin(angle);
}
float TwiceArea(const Points& points, const nifly::Triangle& f) {
	return (points[f.p2] - points[f.p1]).cross(points[f.p3] - points[f.p1]).length();
}
bool InRange(const nifly::Triangle& f, size_t n) {
	return std::max({f.p1, f.p2, f.p3}) < n;
}
} // namespace

Status ProjectionSurface::Reset(Surface surface) {
	if (surface.vertices.empty() || surface.faces.empty() || surface.faces.size() > UINT32_MAX)
		return {Error::MissingSurface};
	for (size_t i = 0; i < surface.vertices.size(); ++i)
		if (!Valid(surface.vertices[i]))
			return {Error::Nonfinite, i};
	for (size_t i = 0; i < surface.faces.size(); ++i) {
		auto f = surface.faces[i];
		if (!InRange(f, surface.vertices.size()))
			return {Error::Facet, i};
		auto& v = surface.vertices;
		auto n = (v[f.p2] - v[f.p1]).cross(v[f.p3] - v[f.p1]);
		if (!Unit(n))
			return {Error::Degenerate, i};
	}
	// Build against the incoming buffers. Vector swaps keep the BVH pointers valid.
	auto count = uint32_t(surface.faces.size());
	auto replacement = std::make_unique<AABBTree>(surface.vertices.data(), surface.faces.data(), count, 100, std::min(count, 2u));
	std::vector<AABBTriangleDistanceData> data;
	AABBTree::BuildTriangleDistanceData(surface.vertices.data(), surface.faces.data(), count, data);
	std::swap(mesh, surface);
	tree.swap(replacement);
	distances.swap(data);
	return {};
}
bool ProjectionSurface::Closest(Vector3 p, float radius, Vector3& point, Vector3& normal) const {
	uint32_t id = 0;
	if (!tree->ClosestFacetInSphere(p, radius, id, &point, &distances))
		return false;
	normal = distances[id].edge12.cross(distances[id].edge13);
	return Valid(point) && Unit(normal);
}

Status SectionPath::Prepare(const Points& rest, Faces faces, std::vector<Section> sections) {
	if (sections.size() < 2 || rest.empty())
		return {Error::Count};
	for (size_t i = 0; i < faces.size(); ++i)
		if (!InRange(faces[i], rest.size()))
			return {Error::Facet, i};
	SectionPath next;
	next.triangles = std::move(faces);
	next.restArea.reserve(next.triangles.size());
	for (auto f : next.triangles) {
		float area = TwiceArea(rest, f);
		if (!std::isfinite(area))
			return {Error::Nonfinite, next.restArea.size()};
		next.restArea.push_back(area);
	}
	next.local.resize(rest.size());
	next.stations.resize(sections.size());
	std::vector<size_t> owner(rest.size(), sections.size());
	Vector3 previous;
	for (size_t i = 0; i < sections.size(); ++i) {
		auto& s = sections[i];
		if (s.members.empty())
			return {Error::Membership, i};
		Vector3 center;
		for (auto j : s.members) {
			if (j >= rest.size() || owner[j] != sections.size())
				return {Error::Membership, i};
			if (!Valid(rest[j]))
				return {Error::Nonfinite, j};
			owner[j] = i;
			center += rest[j] / float(s.members.size());
		}
		if (!Valid(center) || (i && center == previous))
			return {Error::Path, i};
		previous = center;
		for (auto j : {s.contact, s.left, s.right})
			if (j >= rest.size() || owner[j] != i)
				return {Error::Membership, i};
		next.path.push_back(rest[s.contact]);
	}
	for (size_t j = 0; j < rest.size(); ++j)
		if (owner[j] == sections.size())
			return {Error::Membership, j};
	for (size_t i = 0; i < sections.size(); ++i) {
		auto& s = sections[i];
		Vector3 t, w = rest[s.right] - rest[s.left];
		if (!Tangent(next.path, i, t) || !Transverse(w, t))
			return {Error::Path, i};
		Matrix3 frame(t, w, t.cross(w));
		for (auto j : s.members) {
			next.local[j] = frame * (rest[j] - next.path[i]);
			if (!Valid(next.local[j]))
				return {Error::Nonfinite, j};
		}
		auto& station = next.stations[i];
		if (i)
			station.spacing = next.path[i].DistanceTo(next.path[i - 1]);
		station.section = std::move(s);
	}
	*this = std::move(next);
	return {};
}

static Status ValidateProjection(const PathOptions& o) {
	if (o.direction > Direction::Nearest || o.direction < Direction::None || o.ray.side < AABBTree::RaySide::TwoSided || o.ray.side > AABBTree::RaySide::Back
		|| o.ray.direction < AABBTree::RayDirection::Positive || o.ray.direction > AABBTree::RayDirection::Both)
		return {Error::Configuration};
	if (o.direction == Direction::Lattice) {
		for (int i = 0; i < 3; ++i)
			for (int j = 0; j <= i; ++j)
				if (!(std::abs(o.cageRotation[i].dot(o.cageRotation[j]) - (i == j ? 1.f : 0.f)) < 1e-5f))
					return {Error::Configuration};
		if (o.cageRotation.Determinant() < 0)
			return {Error::Configuration};
	}
	if (!(std::isfinite(o.offset) && o.ray.minDistance >= 0 && o.ray.maxDistance >= o.ray.minDistance
		  && std::isfinite(o.ray.maxDistance)))
		return {Error::Configuration};
	return {};
}

namespace {
struct StrapLoop {
	std::array<size_t, 4> corners;
	std::map<size_t, int> links;
	size_t prev = 0, next = 0;
	Vector3 center, tangent;
	float mobility = 1;
};

// Join coincident seam copies for analysis only. The two shortest edges at
// each corner must form a rectangle, and the rectangles one closed band.
struct Strap {
	std::vector<StrapLoop> loops;
	std::vector<size_t> weld, owner;
	std::vector<std::pair<size_t, size_t>> chords;
	bool FindLoops(const Surface& source, const std::vector<float>& mask);
};

bool Strap::FindLoops(const Surface& source, const std::vector<float>& mask) {
	const auto& p = source.vertices;
	std::map<std::array<float, 3>, size_t> positions;

	for (size_t i = 0; i < p.size(); ++i) {
		if (!Valid(p[i]))
			return false;
		weld.push_back(positions.emplace(std::array<float, 3>{p[i].x, p[i].y, p[i].z}, i).first->second);
	}
	if (positions.size() < 12 || positions.size() % 4 || source.faces.size() != 2 * positions.size())
		return false;

	// Consistent winding and exactly two faces per edge are needed for volume.
	std::vector<std::vector<size_t>> edges(p.size());
	for (auto f : source.faces) {
		if (!InRange(f, p.size()))
			return false;
		size_t a = weld[f.p1], b = weld[f.p2], c = weld[f.p3];
		if (a == b || b == c || c == a)
			return false;
		edges[a].push_back(b);
		edges[b].push_back(c);
		edges[c].push_back(a);
	}
	for (size_t i = 0; i < p.size(); ++i) {
		if (weld[i] != i)
			continue;
		auto& e = edges[i];
		if (e.size() < 4 || e.size() > 8)
			return false;
		for (auto j : e)
			if (edges[j].size() > 8 || std::count(edges[j].begin(), edges[j].end(), i) != 1)
				return false;
		std::sort(e.begin(), e.end(), [&](size_t a, size_t b) { return p[i].DistanceTo(p[a]) < p[i].DistanceTo(p[b]); });
	}
	owner.assign(p.size(), SIZE_MAX);
	for (size_t i = 0; i < p.size(); ++i) {
		if (weld[i] != i || owner[i] != SIZE_MAX)
			continue;
		size_t a = edges[i][0], b = edges[i][1];
		size_t opposite = edges[a][0] == i ? edges[a][1] : edges[a][0];
		StrapLoop loop;
		loop.corners = {i, a, opposite, b};
		for (size_t k = 0; k < 4; ++k) {
			auto v = loop.corners[k], left = loop.corners[(k + 3) % 4], right = loop.corners[(k + 1) % 4];
			auto& e = edges[v];
			if (owner[v] != SIZE_MAX || !((e[0] == left && e[1] == right) || (e[0] == right && e[1] == left)))
				return false;
			auto u = p[left] - p[v], w = p[right] - p[v];
			if (!Unit(u) || !Unit(w) || std::abs(u.dot(w)) > .1f)
				return false;
			owner[v] = loops.size();
			loop.center += p[v] * .25f;
		}
		if (((p[i] - p[a]) + (p[opposite] - p[b])).length() > .1f * p[i].DistanceTo(p[a]))
			return false;
		loops.push_back(loop);
	}
	for (size_t i = 0; i < p.size(); ++i) {
		owner[i] = owner[weld[i]];
		auto& loop = loops[owner[i]];
		if (!mask.empty())
			loop.mobility = std::min(loop.mobility, 1 - mask[i]);
	}
	for (auto f : source.faces) {
		auto a = owner[f.p1], b = owner[f.p2], c = owner[f.p3];
		if (a == b)
			b = c;
		else if (a != c && b != c)
			return false;
		if (a == b)
			return false;
		++loops[a].links[b];
		++loops[b].links[a];
	}
	for (size_t i = 0; i < p.size(); ++i)
		for (auto j : edges[i])
			if (owner[i] < owner[j] && loops[owner[i]].mobility == 1 && loops[owner[j]].mobility == 1)
				chords.emplace_back(i, j);
	if (loops.front().links.size() != 2)
		return false;
	size_t current = 0, previous = loops.front().links.begin()->first;
	for (size_t i = 0; i < loops.size(); ++i) {
		auto& loop = loops[current];
		auto& links = loop.links;
		if ((i && !current) || links.size() != 2 || links.begin()->second != 8 || links.rbegin()->second != 8)
			return false;
		loop.prev = previous;
		loop.next = links.begin()->first == previous ? links.rbegin()->first : links.begin()->first;
		previous = current;
		current = loop.next;
	}
	return current == 0;
}

double SignedVolume6(const Points& p, const Faces& faces) {
	double sum = 0;
	for (auto f : faces) {
		auto a = p[f.p1] - p.front(), b = p[f.p2] - p.front(), c = p[f.p3] - p.front();
		sum += a.x * (double(b.y) * c.z - double(b.z) * c.y) + a.y * (double(b.z) * c.x - double(b.x) * c.z)
			   + a.z * (double(b.x) * c.y - double(b.y) * c.x);
	}
	return sum;
}
} // namespace

Status ProjectionSurface::ProjectStrap(const Surface& source, const std::vector<float>& mask, const PathOptions& o, Points& result) const {
	if (!tree)
		return {Error::MissingSurface};
	if (!ValidateProjection(o) || o.direction != Direction::Nearest || o.ray.side != AABBTree::RaySide::TwoSided || o.ray.minDistance)
		return {Error::Configuration};
	const auto& p = source.vertices;
	if (!mask.empty() && (mask.size() != p.size() || std::any_of(mask.begin(), mask.end(), [](float m) { return !(m >= 0 && m <= 1); })))
		return {Error::Weight};
	Strap strap;
	if (!strap.FindLoops(source, mask))
		return {Error::Topology};
	auto& loops = strap.loops;
	const double volume = SignedVolume6(p, source.faces);
	if (!std::isfinite(volume) || !volume)
		return {Error::Degenerate};

	Points centers, next(loops.size()), output(p.size());
	for (auto& loop : loops)
		centers.push_back(loop.center);
	auto tangent = [&](size_t i, Vector3& t) {
		auto a = centers[i] - centers[loops[i].prev], b = centers[loops[i].next] - centers[i];
		if (!Unit(a) || !Unit(b))
			return false;
		t = a + b;
		return Unit(t);
	};
	for (size_t i = 0; i < loops.size(); ++i)
		if (!tangent(i, loops[i].tangent))
			return {Error::Path, i};

	float scale = 1;
	constexpr int relaxSteps = 10, clearanceSteps = 4, steps = relaxSteps + clearanceSteps + 4;
	Points correction(loops.size());
	const float radius = float(std::min(o.ray.maxDistance, double(std::numeric_limits<float>::max())));
	for (int step = 0; step < steps; ++step) {
		for (size_t i = 0; i < loops.size(); ++i) {
			const auto& loop = loops[i];
			const auto& left = loops[loop.prev];
			const auto& right = loops[loop.next];
			Vector3 t;
			if (!tangent(i, t) || t.dot(loop.tangent) <= 0)
				return {Error::Path, i};
			// Relax changes in displacement along the closed path. Uneven
			// spacing is intentional, especially around the tight bends.
			auto center = centers[i];
			if (step > 0 && step <= relaxSteps) {
				float a = left.center.DistanceTo(loop.center), b = right.center.DistanceTo(loop.center);
				auto d = ((centers[loop.prev] - left.center) * b + (centers[loop.next] - right.center) * a) / (a + b);
				center += (loop.center + d - center) * (.5f * loop.mobility);
			}
			float gap = std::numeric_limits<float>::infinity();
			Vector3 normal;
			for (auto k : loop.corners) {
				if (!loop.mobility) {
					output[k] = p[k];
					continue;
				}
				auto local = p[k] - loop.center;
				if (!RotateTo(local, loop.tangent, t))
					return {Error::Path, i};
				output[k] = center + local * (1 + loop.mobility * (scale - 1));
				Vector3 hit, n;
				if (!Closest(output[k], radius, hit, n))
					return {Error::Miss, k};
				float distance = (output[k] - hit).dot(n);
				if (distance < gap) {
					gap = distance;
					normal = n;
				}
			}
			// Move all four corners together, using the innermost as contact.
			next[i] = loop.center;
			if (loop.mobility) {
				float distance = o.offset - gap;
				if (step > relaxSteps && loop.mobility == 1)
					distance = std::max(0.f, distance);
				next[i] += (center + normal * distance - loop.center) * loop.mobility;
				for (auto k : loop.corners)
					output[k] += next[i] - center;
			}
		}
		centers.swap(next);
		if (step < relaxSteps)
			continue;

		// Between loops a straight edge can cut through a convex surface
		// even if both endpoints are clear. Lift both ends of each chord.
		if (step < relaxSteps + clearanceSteps) {
			std::fill(correction.begin(), correction.end(), Vector3{});
			for (auto [a, b] : strap.chords) {
				auto edge = output[b] - output[a];
				for (float t : {.25f, .5f, .75f}) {
					auto sample = output[a] + edge * t;
					Vector3 hit, n;
					if (!Closest(sample, radius, hit, n))
						return {Error::Miss, a};
					float depth = o.offset - (sample - hit).dot(n);
					// Leave a small margin for peaks between chord samples.
					if (depth > edge.length() * 1e-5f)
						depth += edge.length() * .01f;
					for (auto k : {strap.owner[a], strap.owner[b]})
						if (depth > correction[k].length())
							correction[k] = n * depth;
				}
			}
			for (size_t i = 0; i < loops.size(); ++i)
				centers[i] += correction[i];
		}
		for (size_t i = 0; i < p.size(); ++i) {
			output[i] = output[strap.weld[i]];
			if (!Valid(output[i]))
				return {Error::Nonfinite, i};
		}
		double ratio = SignedVolume6(output, source.faces) / volume;
		if (!(ratio > .5 && ratio < 2))
			return {Error::Path};
		// Longitudinal stretch changes the enclosed volume. Correct both
		// transverse axes equally, then re-establish surface contact.
		scale /= float(std::sqrt(ratio));
		if (step == steps - 1 && std::abs(ratio - 1) > .002)
			return {Error::Path};
	}
	// Reject local folds even when the total signed volume is correct.
	for (size_t i = 0; i < loops.size(); ++i) {
		size_t j = loops[i].next;
		auto rest = loops[j].center - loops[i].center, fitted = centers[j] - centers[i];
		if (fitted.dot(rest) <= 0 || fitted.length() < .25f * rest.length() || fitted.length() > 3 * rest.length())
			return {Error::Path, i};
	}
	result.swap(output);
	return {};
}

namespace {
// One pin leaves all rotation free and a line of pins leaves twist free.
// Retain the transported profile in those directions instead of picking
// an arbitrary rotation from equally good fits.
void FitPins(const VertexGroup& group, Points& output, const Points& from, const Points& to, const std::vector<float>& weights) {
	Vector3 axis;
	for (auto p : from) {
		auto d = p - from.front();
		if (d.length() > axis.length())
			axis = d;
	}
	bool line = Unit(axis);
	if (line)
		for (auto p : from)
			if ((p - from.front()).cross(axis).length() > 1e-6f) {
				auto fit = MeshAnalysis::BestFitTransform(from, to, &weights, false);
				for (auto i : group)
					output[i] = fit.Apply(output[i]);
				return;
			}
	Vector3 a, b, direction;
	float total = 0;
	for (size_t i = 0; i < from.size(); ++i) {
		a += from[i] * weights[i];
		b += to[i] * weights[i];
		total += weights[i];
	}
	a /= total;
	b /= total;
	for (size_t i = 0; i < from.size(); ++i)
		direction += (to[i] - b) * ((from[i] - a).dot(axis) * weights[i]);
	bool rotate = line && Unit(direction) && axis.dot(direction) > -1 + 1e-6f;
	for (auto i : group) {
		auto d = output[i] - a;
		if (rotate)
			RotateTo(d, axis, direction);
		output[i] = b + d;
	}
}

// Different Follow surfaces may disagree at a strap end. Keep the
// terminal ring anchored and relax the change in displacement over the
// adjoining rows. Work from the bind pose so re-editing a slider does
// not accumulate the correction. The translation preserves each profile.
void BlendFollowEnds(const VertexGroups& groups,
					 const std::vector<std::set<size_t>>& adjacent,
					 const std::vector<float>& mobility,
					 const std::vector<FollowPoint>& follow,
					 Points& output) {
	std::vector<uint64_t> reference(groups.size());
	Points rest(groups.size()), delta(groups.size());
	for (size_t g = 0; g < groups.size(); ++g) {
		auto key = follow[groups[g].front()].reference;
		if (!key || mobility[g] != 1)
			continue;
		for (auto i : groups[g]) {
			if (follow[i].reference != key) {
				key = 0;
				break;
			}
			rest[g] += follow[i].rest / float(groups[g].size());
			delta[g] += (output[i] - follow[i].rest) / float(groups[g].size());
		}
		reference[g] = key;
	}
	std::vector<bool> active(groups.size());
	for (size_t g = 0; g < groups.size(); ++g) {
		if (!reference[g] || adjacent[g].size() != 1)
			continue;
		auto j = *adjacent[g].begin();
		if (reference[j] && reference[g] != reference[j])
			active[j] = true;
	}
	Points shift = delta;
	for (int pass = 0; pass < 3; ++pass) {
		auto next = shift;
		auto expand = active;
		for (size_t g = 0; g < groups.size(); ++g) {
			if (!active[g] || adjacent[g].size() != 2)
				continue;
			auto a = *adjacent[g].begin(), b = *adjacent[g].rbegin();
			if (!reference[a] || !reference[b] || (reference[a] != reference[g] && reference[b] != reference[g]))
				continue;
			float da = rest[g].DistanceTo(rest[a]), db = rest[g].DistanceTo(rest[b]);
			if (da + db < 1e-6f)
				continue;
			auto average = (shift[a] * db + shift[b] * da) / (da + db);
			next[g] = (shift[g] + average * 2) / 3;
			for (auto j : {a, b})
				if (reference[j] == reference[g])
					expand[j] = true;
		}
		shift.swap(next);
		active.swap(expand);
	}
	for (size_t g = 0; g < groups.size(); ++g)
		for (auto i : groups[g])
			output[i] += shift[g] - delta[g];
}
} // namespace

Status ProjectionSurface::ProjectGroups(const Surface& source,
										const VertexGroups& groups,
										const std::vector<float>& mask,
										const Points& goals,
										const std::vector<float>& weights,
										const PathOptions& o,
										Points& result,
										const std::vector<FollowPoint>& follow) const {
	if (!tree)
		return {Error::MissingSurface};
	if (!ValidateProjection(o) || o.direction != Direction::Nearest || o.ray.side != AABBTree::RaySide::TwoSided || o.ray.minDistance)
		return {Error::Configuration};
	const auto& p = source.vertices;
	if ((!follow.empty() && follow.size() != p.size()) || goals.size() != p.size() || weights.size() != p.size() || (!mask.empty() && mask.size() != p.size()))
		return {Error::Count};
	for (size_t i = 0; i < p.size(); ++i) {
		if (!Valid(p[i]) || (weights[i] && !Valid(goals[i])) || (!follow.empty() && follow[i].reference && !Valid(follow[i].rest)))
			return {Error::Nonfinite, i};
		if (!(weights[i] >= 0 && weights[i] <= 1) || (!mask.empty() && !(mask[i] >= 0 && mask[i] <= 1)))
			return {Error::Weight, i};
	}
	// The old automatic fit is still available without manual groups.
	VertexGroups automatic;
	if (groups.empty()) {
		Strap strap;
		if (!strap.FindLoops(source, mask))
			return {Error::Topology};
		automatic.resize(strap.loops.size());
		for (size_t i = 0; i < p.size(); ++i)
			automatic[strap.owner[i]].push_back(i);
	}
	const auto& members = groups.empty() ? automatic : groups;
	std::vector<size_t> owner(p.size(), SIZE_MAX);
	Points centers(members.size()), shift(members.size()), next(members.size());
	std::vector<float> mobility(members.size(), 1), influence(members.size());
	std::vector<std::set<size_t>> adjacent(members.size());
	for (size_t g = 0; g < members.size(); ++g) {
		if (members[g].size() < 2)
			return {Error::Count, g};
		for (auto i : members[g]) {
			if (i >= p.size() || owner[i] != SIZE_MAX)
				return {Error::Membership, i};
			owner[i] = g;
			centers[g] += p[i] / float(members[g].size());
			influence[g] = std::max(influence[g], weights[i]);
			if (!mask.empty())
				mobility[g] = std::min(mobility[g], 1 - mask[i]);
		}
	}
	struct Link {
		size_t i, j;
		float limit;
	};
	std::vector<Link> links;
	for (auto f : source.faces) {
		if (!InRange(f, p.size()))
			return {Error::Facet};
		auto j = f.p3;
		auto a = owner[j];
		for (auto i : {f.p1, f.p2, f.p3}) {
			auto b = owner[i];
			if (a != b && a != SIZE_MAX && b != SIZE_MAX) {
				adjacent[a].insert(b);
				adjacent[b].insert(a);
				links.push_back({i, j, 1.6f * p[i].DistanceTo(p[j])});
			}
			a = b;
			j = i;
		}
	}
	// Unassigned vertices stay at their visible positions unless explicitly attached.
	Points output = p;
	for (size_t i = 0; i < p.size(); ++i)
		if (owner[i] == SIZE_MAX && weights[i])
			output[i] += (goals[i] - p[i]) * (weights[i] * (mask.empty() ? 1.f : 1 - mask[i]));

	std::vector<bool> settled(members.size());
	float radius = float(std::min(o.ray.maxDistance, double(std::numeric_limits<float>::max())));
	constexpr int steps = 8;
	for (int step = 0; step < steps; ++step) {
		for (size_t g = 0; g < members.size(); ++g) {
			if (!mobility[g] || settled[g]) {
				next[g] = shift[g];
				continue;
			}
			auto center = centers[g];
			auto move = shift[g];
			if (step && !adjacent[g].empty()) {
				Vector3 average;
				float total = 0;
				for (auto j : adjacent[g]) {
					float w = 1 / std::max(centers[j].DistanceTo(center), 1e-6f);
					average += shift[j] * w;
					total += w;
				}
				move += (average / total - move) * (.5f * mobility[g]);
			}
			// Transport a profile with the local bend, retaining its actual
			// corners and allowing the distance between groups to change.
			Vector3 before, after;
			if (adjacent[g].size() == 1 || adjacent[g].size() == 2) {
				float sign = 1;
				for (auto j : adjacent[g]) {
					auto a = centers[j] - center, b = a + shift[j] - shift[g];
					if (Unit(a) && Unit(b)) {
						before += a * sign;
						after += b * sign;
					}
					sign = -1;
				}
			}
			after = before + (after - before) * mobility[g];
			bool rotate = Unit(before) && Unit(after) && before.dot(after) > 0;
			for (auto i : members[g]) {
				auto local = p[i] - center;
				if (rotate && !RotateTo(local, before, after))
					return {Error::Path, i};
				output[i] = center + local;
			}
			// A rigid ornament in a crease can alternate between two opposing
			// surfaces. Refine only unresolved penetrations on the last pass.
			bool refine = step == steps - 1 && adjacent[g].empty() && mobility[g] == 1 && !influence[g] && o.offset >= 0;
			Vector3 displacement;
			float bestGap = -std::numeric_limits<float>::infinity();
			for (int pass = 0; influence[g] < 1 && pass < 24; ++pass) {
				float gap = std::numeric_limits<float>::infinity();
				Vector3 normal;
				for (auto i : members[g]) {
					Vector3 hit, n;
					if (!Closest(output[i] + move, radius, hit, n))
						return {Error::Miss, i};
					float d = (output[i] + move - hit).dot(n);
					if (d < gap) {
						gap = d;
						normal = n;
					}
				}
				if (pass && gap >= 0) {
					displacement = move;
					break;
				}
				auto candidate = (move + normal * (o.offset - gap)) * mobility[g];
				if (!refine || gap >= 0) {
					displacement = candidate;
					break;
				}
				if (gap > bestGap) {
					bestGap = gap;
					displacement = move;
				}
				move = candidate;
			}
			for (auto i : members[g])
				output[i] += displacement;
			if (influence[g]) {
				// A single anchor translates the entire group. Multiple
				// anchors drive one best-fit rigid motion, never a scale.
				Points from, to;
				std::vector<float> fitWeights;
				for (auto i : members[g])
					if (weights[i]) {
						from.push_back(output[i]);
						to.push_back(output[i] + (goals[i] - output[i]) * (weights[i] * mobility[g]));
						fitWeights.push_back(weights[i]);
					}
				FitPins(members[g], output, from, to, fitWeights);
			}
			next[g] = {};
			for (auto i : members[g]) {
				if (!Valid(output[i]))
					return {Error::Nonfinite, i};
				next[g] += (output[i] - p[i]) / float(members[g].size());
			}
		}
		// Limit extreme stretch across short connectors near pins. Only
		// translate profiles, with fixed anchors and masks taking priority.
		Points correction(members.size());
		for (int pass = 0; pass < 12; ++pass) {
			bool changed = false;
			for (auto& link : links) {
				auto a = owner[link.i], b = owner[link.j];
				auto delta = output[link.j] - output[link.i] + correction[b] - correction[a];
				float length = delta.length();
				if (length <= link.limit + 1e-6f)
					continue;
				float wa = mobility[a] * (1 - influence[a]), wb = mobility[b] * (1 - influence[b]);
				if (wa + wb == 0)
					continue;
				auto excess = delta * ((length - link.limit) / length);
				correction[a] += excess * (wa / (wa + wb));
				correction[b] -= excess * (wb / (wa + wb));
				changed = true;
			}
			if (!changed)
				break;
		}
		for (size_t g = 0; g < members.size(); ++g) {
			next[g] += correction[g];
			if (!Valid(next[g]))
				return {Error::Nonfinite, g};
			if (adjacent[g].empty() && next[g].DistanceTo(shift[g]) < 1e-6f)
				settled[g] = true;
			for (auto i : members[g])
				output[i] += correction[g];
		}
		shift.swap(next);
	}
	if (!follow.empty()) {
		BlendFollowEnds(members, adjacent, mobility, follow, output);
		for (size_t i = 0; i < output.size(); ++i)
			if (!Valid(output[i]))
				return {Error::Nonfinite, i};
	}
	result.swap(output);
	return {};
}

Status ProjectionSurface::ProjectVertices(const Points& source, const Points& normals, const std::vector<float>& mask, const PathOptions& o, Points& result) const {
	if (!tree)
		return {Error::MissingSurface};
	if ((!mask.empty() && mask.size() != source.size()) || (o.direction == Direction::SourceNormal && normals.size() != source.size()))
		return {Error::Count};
	if (auto status = ValidateProjection(o); !status)
		return status;
	if (o.direction == Direction::None || ((o.direction == Direction::Model || o.direction == Direction::Lattice) && (!Valid(o.axis) || o.axis.IsZero())))
		return {Error::Configuration};

	Points projected = source;
	for (size_t i = 0; i < source.size(); ++i) {
		if (!Valid(source[i]))
			return {Error::Nonfinite, i};
		float m = mask.empty() ? 0 : mask[i];
		if (!(m >= 0 && m <= 1))
			return {Error::Weight, i};
		if (m == 1)
			continue;
		// An isolated vertex or opposing incident faces have no cast direction.
		// Treat this vertex as a miss without discarding the other shapes.
		if (o.direction == Direction::SourceNormal && normals[i].IsZero())
			continue;
		Vector3 normal;
		auto status = Project(projected[i], normal, o, normals, i);
		if (status.error == Error::Miss)
			continue;
		if (!status)
			return status;
		if (m > 0)
			projected[i] = source[i] + (projected[i] - source[i]) * (1 - m);
	}
	result.swap(projected);
	return {};
}

Status ProjectionSurface::Project(Vector3& position, Vector3& normal, const PathOptions& o, const Points& normals, size_t i) const {
	Vector3 point, d = o.axis;
	if (o.direction == Direction::ReferenceNormal || o.direction == Direction::Nearest) {
		if (!Closest(position, float(std::min(double(std::numeric_limits<float>::max()), o.ray.maxDistance)), point, normal))
			return {Error::Miss, i};
		d = normal;
	}
	if (o.direction == Direction::Nearest) {
		auto delta = position - point;
		float distance = delta.length();
		if (!std::isfinite(distance) || distance > o.ray.maxDistance || distance < o.ray.minDistance || (o.ray.side == AABBTree::RaySide::Front && delta.dot(d) < 0)
			|| (o.ray.side == AABBTree::RaySide::Back && delta.dot(d) > 0))
			return {Error::Miss, i};
	}
	else {
		if (o.direction == Direction::Lattice)
			d = o.cageRotation * d;
		if (o.direction == Direction::SourceNormal)
			d = normals[i];
		if (!Valid(d) || d.IsZero())
			return {Error::Configuration, i};
		auto hit = tree->NearestRayHit(position, d, o.ray);
		if (!hit)
			return {Error::Miss, i};
		point = hit->point;
		normal = hit->normal;
	}
	position = point + normal * o.offset;
	return Valid(position) ? Status{} : Status{Error::Nonfinite, i};
}

Status SectionPath::Relax(const PathOptions& o, PathReport& r) {
	// A distant pin can put the entire height change into a single tiny edge.
	// Spread large jumps over free stations before local length sweeps.
	if (o.iterations)
		for (int sign : {1, -1}) {
			for (size_t anchor = 0; anchor < path.size(); ++anchor) {
				if (stations[anchor].weight != 1)
					continue;
				if ((sign < 0 && anchor == 0) || (sign > 0 && anchor + 1 == path.size()))
					continue;
				auto first = anchor + sign;
				if (stations[first].weight == 1)
					continue;
				auto edge = path[anchor] - path[first];
				float length = edge.length(), spacing = stations[std::max(anchor, first)].spacing;
				if (!std::isfinite(length))
					return {Error::Nonfinite, anchor};
				if (length <= 2 * spacing)
					continue;
				Vector3 forward;
				if (first + sign < path.size())
					forward = path[first + sign] - path[first];
				auto shift = Unit(forward) ? edge + forward * spacing : edge * (1 - spacing / length);
				float distance = 0;
				for (size_t i = first; i < path.size() && stations[i].weight < 1; i += sign) {
					distance += stations[std::max(i, i - sign)].spacing;
					if (distance >= 4 * length)
						break;

					path[i] += shift * ((1 - distance / (4 * length)) * (1 - stations[i].weight));
				}
			}
		}
	// With one fixed end, finish each sweep pair moving away from it.
	bool startBackward = stations.front().weight == 1 && stations.back().weight != 1;
	bool fixed = std::all_of(stations.begin(), stations.end(), [](const Station& s) { return s.weight == 1; });
	for (unsigned pass = 0;; ++pass) {
		float length = 0, rest = 0;
		r.maxStretch = 0;
		for (size_t i = 1; i < path.size(); ++i) {
			float d = path[i].DistanceTo(path[i - 1]), spacing = stations[i].spacing;
			if (!(d > 0) || !std::isfinite(d))
				return {Error::Path, i};
			length += d;
			rest += spacing;
			r.maxStretch = std::max(r.maxStretch, std::abs(d / spacing - 1));
		}
		r.strain = length / rest - 1;
		if (!std::isfinite(r.strain) || !std::isfinite(r.maxStretch))
			return {Error::Nonfinite};
		r.iterations = pass;
		if (fixed || pass == o.iterations || r.maxStretch <= o.strainTolerance)
			return {};
		// Alternate sweep direction. A weak tether retains the projected guide.
		for (size_t i = 0; i < path.size(); ++i) {
			// Do not pull a tapered pin transition back into the original jump.
			if (stations[i].weight == 1)
				continue;
			auto delta = stations[i].goal - path[i];
			float spacing = stations[std::max(i, size_t(1))].spacing;
			// Cap the pull near a pin and let it decay beyond one rest spacing.
			float ratio = spacing / std::max(spacing, delta.length());
			path[i] += delta * (.02f * ratio * ratio);
		}
		for (size_t j = 1; j < path.size(); ++j) {
			size_t i = (pass % 2 != startBackward) ? path.size() - j : j;
			auto edge = path[i] - path[i - 1];
			float a = 1 - stations[i - 1].weight, b = 1 - stations[i].weight;
			if (a + b == 0)
				continue;
			float d = edge.length();
			if (!(d > 0))
				return {Error::Path, i};
			auto correction = edge * ((1 - stations[i].spacing / d) / (a + b));
			if (a > 0)
				path[i - 1] += correction * a;
			if (b > 0)
				path[i] -= correction * b;
		}
	}
}

void SectionPath::Inspect(const ProjectionSurface& body, const PathOptions& o, PathReport& r) const {
	auto sample = [&](Vector3 p) {
		Vector3 q, n;
		if (!body.Closest(p, o.radius, q, n)) {
			++r.ambiguous;
			return;
		}
		auto delta = p - q;
		float gap = delta.dot(n);
		if (!std::isfinite(gap) || gap * gap < .25f * delta.dot(delta)) {
			++r.ambiguous;
			return;
		}
		r.minGap = std::min(r.minGap, gap);
		if (gap < -o.distanceTolerance)
			++r.penetrations;
		else if (std::abs(gap) <= o.distanceTolerance)
			++r.contacts;
		else
			++r.clear;
	};
	for (auto p : scratch)
		sample(p);
	for (auto f : triangles)
		sample((scratch[f.p1] + scratch[f.p2] + scratch[f.p3]) / 3.f);
}

Status SectionPath::Evaluate(const Points& guide,
							 const Points& goals,
							 const std::vector<float>& weights,
							 const ProjectionSurface* body,
							 const Points& normals,
							 const PathOptions& o,
							 Points& result,
							 PathReport& report) {
	if (stations.empty() || guide.size() != local.size() || (!weights.empty() && (weights.size() != guide.size() || goals.size() != guide.size()))
		|| (o.direction == Direction::SourceNormal && normals.size() != stations.size()))
		return {Error::Count};
	if (auto status = ValidateProjection(o); !status)
		return status;
	if ((o.direction != Direction::None || o.clearance) && (!body || !body->tree))
		return {Error::MissingSurface};
	if (!(o.strainTolerance > 0 && std::isfinite(o.strainTolerance) && o.distanceTolerance > 0 && std::isfinite(o.distanceTolerance) && o.alignment >= 0 && o.alignment <= 1
		  && o.twist >= 0 && o.twist <= 1 && o.radius > 0 && std::isfinite(o.radius))
		|| o.iterations > 1024)
		return {Error::Configuration};
	auto weight = [&](size_t j) { return weights.empty() ? 0.f : weights[j]; };
	for (size_t j = 0; j < guide.size(); ++j) {
		float w = weight(j);
		if (!(w >= 0 && w <= 1))
			return {Error::Weight, j};
		if (!Valid(guide[j]) || (w > 0 && !Valid(goals[j])))
			return {Error::Nonfinite, j};
	}
	auto guided = [&](size_t j) {
		float w = weight(j);
		return w == 0 ? guide[j] : w == 1 ? goals[j] : guide[j] * (1 - w) + goals[j] * w;
	};
	PathReport r;
	for (size_t i = 0; i < stations.size(); ++i) {
		auto& s = stations[i];
		auto j = s.section.contact;
		s.weight = weight(j);

		path[i] = guide[j];
		s.normal = {};
		if (s.weight == 1)
			path[i] = goals[j];
		else if (o.direction != Direction::None) {
			if (auto status = body->Project(path[i], s.normal, o, normals, i); !status)
				return status;
			if (s.weight > 0)
				path[i] = path[i] * (1 - s.weight) + goals[j] * s.weight;
		}
		else
			path[i] = guided(j);
		if (!Valid(path[i]))
			return {Error::Nonfinite, i};
		s.goal = path[i];
	}
	if (auto status = Relax(o, r); !status)
		return status;
	scratch.resize(local.size());
	Vector3 previousGuide, previousWidth;
	for (size_t i = 0; i < stations.size(); ++i) {
		auto& s = stations[i];
		const auto& section = s.section;
		auto& t = s.tangent;
		auto landmark = [&](size_t j) { return weight(j) == 1 ? goals[j] : guide[j]; };
		Vector3 w;
		if (!Tangent(path, i, t) || (i && t.dot(stations[i - 1].tangent) <= -0.999999f))
			return {Error::Path, i};
		if (!i || o.twist > 0) {
			w = landmark(section.right) - landmark(section.left);
			if (!Transverse(w, t))
				return {Error::Path, i};
			s.width = w;
		}
		if (i && o.twist != 1) {
			auto& prev = stations[i - 1];
			s.width = previousWidth;
			if (!Transport(s.width, prev.tangent, t) || (o.twist > 0 && !Transport(previousGuide, prev.tangent, t)))
				return {Error::Path, i};
			if (o.twist > 0 && o.twist < 1 && previousGuide.dot(w) < -.999999f)
				return {Error::Path, i};
			if (o.twist > 0)
				s.width = Roll(s.width, t, Angle(previousGuide, w, t) * o.twist);
		}
		previousGuide = w;
		previousWidth = s.width;
		if (o.alignment > 0 && s.weight < 1) {
			auto n = s.normal;
			if (!Transverse(n, t) || n.dot(t.cross(s.width)) < -.95f)
				++r.orientationConflicts;
			else
				s.width = Roll(s.width, t, Angle(t.cross(s.width), n, t) * o.alignment);
		}
		if (!Transverse(s.width, t))
			return {Error::Path, i};
		if (i && s.width.dot(stations[i - 1].width) < 0)
			++r.orientationConflicts;
		Matrix3 frame = Matrix3(t, s.width, t.cross(s.width)).Transpose();
		r.goalError = std::max(r.goalError, path[i].DistanceTo(s.goal));
		for (auto j : section.members) {
			auto p = path[i] + frame * local[j];
			float influence = weight(j);
			if (influence == 1) {
				r.shapeConflict = std::max(r.shapeConflict, p.DistanceTo(goals[j]));
				p = goals[j];
			}
			else if (influence > 0 && j != section.contact) {
				r.shapeConflict = std::max(r.shapeConflict, p.DistanceTo(goals[j]) * influence);
				p = p * (1 - influence) + goals[j] * influence;
			}
			if (!Valid(p))
				return {Error::Nonfinite, j};
			scratch[j] = p;
		}
	}
	if (!std::isfinite(r.goalError) || !std::isfinite(r.shapeConflict))
		return {Error::Nonfinite};
	// A preserved section can still collapse the strip connecting it to its neighbor.
	for (size_t i = 0; i < triangles.size(); ++i) {
		float area = TwiceArea(scratch, triangles[i]);
		if (!std::isfinite(area))
			return {Error::Nonfinite, i};
		if (area <= restArea[i] * .01f || area >= restArea[i] * 100)
			++r.distortedFaces;
	}
	r.clearanceChecked = o.clearance;
	if (o.clearance)
		Inspect(*body, o, r);
	r.unresolved = r.distortedFaces || r.maxStretch > o.strainTolerance || r.goalError > o.distanceTolerance || r.shapeConflict > o.distanceTolerance || r.penetrations
				   || r.ambiguous || r.orientationConflicts;
	result.swap(scratch);
	report = r;
	return {};
}
} // namespace AdaptiveShrinkwrap
