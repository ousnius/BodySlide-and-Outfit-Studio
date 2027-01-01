/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "PhysicsStrands.h"
#include "MeshAnalysis.h"
#include "utils/ParallelFor.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <numeric>

using namespace nifly;

namespace PhysicsStrands {

namespace {

// Strands whose start is this close to the head are attached to it
constexpr float AttachDistance = 2.2f;
// Chains with fewer vertices than this can't be placed
constexpr size_t MinChainVertices = 20;

float SmoothStep(float x) {
	x = std::clamp(x, 0.0f, 1.0f);
	return x * x * (3.0f - 2.0f * x);
}

// Interpolated between the values next to it. Sorts the values partly.
float Percentile(std::vector<float>& values, float percent) {
	if (values.empty())
		return 0.0f;
	const float at = (values.size() - 1) * percent / 100.0f;
	const size_t low = static_cast<size_t>(at);
	std::nth_element(values.begin(), values.begin() + low, values.end());
	const float a = values[low];
	if (low + 1 >= values.size())
		return a;
	const float b = *std::min_element(values.begin() + low + 1, values.end());
	return a + (b - a) * (at - low);
}

// Numbers the groups of connected vertices. Only vertices with include set take part, the others get -1.
std::vector<int> Connected(size_t count, const std::vector<std::pair<int, int>>& edges, const std::vector<bool>* include, int& outGroups) {
	std::vector<int> parent(count);
	std::iota(parent.begin(), parent.end(), 0);
	auto find = [&](int v) {
		while (parent[v] != v)
			v = parent[v] = parent[parent[v]];
		return v;
	};
	for (auto& e : edges) {
		if (include && (!(*include)[e.first] || !(*include)[e.second]))
			continue;
		const int a = find(e.first);
		const int b = find(e.second);
		if (a != b)
			parent[std::max(a, b)] = std::min(a, b);
	}
	std::vector<int> number(count, -1);
	std::vector<int> group(count, -1);
	outGroups = 0;
	for (size_t v = 0; v < count; v++) {
		if (include && !(*include)[v])
			continue;
		int& n = number[find(static_cast<int>(v))];
		if (n < 0)
			n = outGroups++;
		group[v] = n;
	}
	return group;
}

std::vector<Strand> MakeStrands(const std::vector<Vector3>& verts, const std::vector<int>& group, int groups) {
	std::vector<Strand> strands(groups);
	for (size_t v = 0; v < verts.size(); v++)
		if (group[v] >= 0)
			strands[group[v]].vertices.push_back(static_cast<int>(v));
	for (Strand& s : strands) {
		std::vector<float> heights;
		heights.reserve(s.vertices.size());
		s.low = s.high = verts[s.vertices[0]];
		for (int v : s.vertices) {
			const Vector3& p = verts[v];
			s.mean += p;
			s.low = Vector3(std::min(s.low.x, p.x), std::min(s.low.y, p.y), std::min(s.low.z, p.z));
			s.high = Vector3(std::max(s.high.x, p.x), std::max(s.high.y, p.y), std::max(s.high.z, p.z));
			heights.push_back(p.z);
		}
		s.mean = s.mean / static_cast<float>(s.vertices.size());
		const float below = Percentile(heights, 30.0f);
		size_t count = 0;
		for (int v : s.vertices)
			if (verts[v].z <= below) {
				s.tip += verts[v];
				count++;
			}
		s.tip = count ? s.tip / static_cast<float>(count) : s.low;
	}
	std::stable_sort(strands.begin(), strands.end(), [](const Strand& a, const Strand& b) { return a.vertices.size() > b.vertices.size(); });
	return strands;
}

// The middle of the hair at each height from top down
std::vector<Vector3> Slices(const std::vector<Vector3>& points, float top, float bottom, bool median) {
	constexpr float Step = 1.5f;
	constexpr size_t MinPoints = 6;
	std::vector<Vector3> middles;
	for (float z = top; z > bottom; z -= Step) {
		std::vector<float> x, y;
		for (auto& p : points)
			if (std::fabs(p.z - z) < Step) {
				x.push_back(p.x);
				y.push_back(p.y);
			}
		if (x.size() < MinPoints)
			continue;
		if (median)
			middles.emplace_back(Percentile(x, 50.0f), Percentile(y, 50.0f), z);
		else
			middles.emplace_back((Percentile(x, 15.0f) + Percentile(x, 85.0f)) * 0.5f, (Percentile(y, 15.0f) + Percentile(y, 85.0f)) * 0.5f, z);
	}
	return middles;
}

void SmoothPath(std::vector<Vector3>& path, int iterations) {
	for (int i = 0; i < iterations && path.size() > 2; i++) {
		const std::vector<Vector3> old = path;
		for (size_t p = 1; p + 1 < path.size(); p++)
			path[p] = old[p - 1] * 0.25f + old[p] * 0.5f + old[p + 1] * 0.25f;
	}
}

float PathLength(const std::vector<Vector3>& path) {
	float length = 0.0f;
	for (size_t p = 1; p < path.size(); p++)
		length += path[p].DistanceTo(path[p - 1]);
	return length;
}

// count + 1 points at even distances along a path
std::vector<Vector3> EvenPath(const std::vector<Vector3>& path, int count) {
	std::vector<Vector3> even;
	const float length = PathLength(path);
	size_t p = 1;
	float done = 0.0f;
	for (int i = 0; i <= count; i++) {
		const float at = length * i / count;
		while (p + 1 < path.size() && done + path[p].DistanceTo(path[p - 1]) < at) {
			done += path[p].DistanceTo(path[p - 1]);
			p++;
		}
		const float segment = path[p].DistanceTo(path[p - 1]);
		const float t = segment > 1e-6f ? std::clamp((at - done) / segment, 0.0f, 1.0f) : 0.0f;
		even.push_back(path[p - 1] + (path[p] - path[p - 1]) * t);
	}
	return even;
}

// Points along the joints for lookups, extended straight on at both ends, with their position: 0 at the first joint,
// 1 at the next
struct ChainLine {
	std::vector<Vector3> points;
	std::vector<float> positions;

	explicit ChainLine(const std::vector<Vector3>& joints, int samplesPerLink = 12) {
		const int n = static_cast<int>(joints.size()) - 1;
		const Vector3 above = joints[0] + (joints[0] - joints[1]) * 2.0f;
		const Vector3 below = joints[n] + (joints[n] - joints[n - 1]) * 3.0f;
		const int count = (n + 5) * samplesPerLink;
		for (int i = 0; i < count; i++) {
			const float t = -2.0f + (n + 5.0f) * i / (count - 1);
			Vector3 p;
			if (t <= 0.0f)
				p = above + (joints[0] - above) * ((t + 2.0f) / 2.0f);
			else if (t >= n)
				p = joints[n] + (below - joints[n]) * ((t - n) / 3.0f);
			else {
				const int j = std::min(n - 1, static_cast<int>(t));
				p = joints[j] + (joints[j + 1] - joints[j]) * (t - j);
			}
			points.push_back(p);
			positions.push_back(t);
		}
	}

	// Position of a point along the chain, blended over the near ones so it changes smoothly where the chain bends
	float Position(const Vector3& p, float sideways) const {
		constexpr float Radius = 2.5f;
		float nearest = FLT_MAX;
		thread_local std::vector<float> distances;
		distances.resize(points.size());
		for (size_t i = 0; i < points.size(); i++) {
			const Vector3 d = p - points[i];
			distances[i] = sideways * (d.x * d.x + d.y * d.y) + d.z * d.z;
			nearest = std::min(nearest, distances[i]);
		}
		double sum = 0.0;
		double total = 0.0;
		for (size_t i = 0; i < points.size(); i++) {
			const double w = std::exp(-(distances[i] - nearest) / (2.0f * Radius * Radius));
			sum += w * positions[i];
			total += w;
		}
		return static_cast<float>(sum / total);
	}
};

// How far the strands at a position along the chain are moved, from the moves of its joints: rounded at the joints,
// nothing above the first one
Vector3 MoveAt(const std::vector<Vector3>& moves, float position) {
	const float n = static_cast<float>(moves.size() - 1);
	auto at = [&](float t) {
		t = std::clamp(t, 0.0f, n);
		const size_t j = std::min(moves.size() - 2, static_cast<size_t>(t));
		return moves[j] + (moves[j + 1] - moves[j]) * (t - j);
	};
	const float t = std::clamp(position, 0.0f, n);
	return (at(t - 0.4f) + at(t) * 2.0f + at(t + 0.4f)) * 0.25f * SmoothStep(position + 0.5f);
}

// Weights with one column per bone, the head first
using Columns = std::vector<std::vector<std::pair<int, float>>>;

// Takes steps out of the weights: they change by at most a share of the distance along an edge, and not at all across a
// split seam. Then keeps the largest of each vertex.
void EvenOut(Columns& weights, const Mesh& mesh, const std::vector<int>& vertices, int maxInfluences) {
	constexpr float ChangePerUnit = 0.2f;
	constexpr float SmallestChange = 0.03f;
	constexpr float LargestChange = 0.45f;
	constexpr int Iterations = 400;

	// Only the columns that are used, and only the edges of the vertices, by their place in the list
	int columns = 0;
	for (int v : vertices)
		for (auto& w : weights[v])
			columns = std::max(columns, w.first + 1);
	std::vector<int> compact(columns, -1);
	std::vector<int> used;
	for (int v : vertices)
		for (auto& w : weights[v])
			if (compact[w.first] < 0) {
				compact[w.first] = static_cast<int>(used.size());
				used.push_back(w.first);
			}
	const size_t width = used.size();
	std::vector<int> place(mesh.verts.size(), -1);
	for (size_t i = 0; i < vertices.size(); i++)
		place[vertices[i]] = static_cast<int>(i);
	std::vector<float> x(vertices.size() * width, 0.0f);
	for (size_t i = 0; i < vertices.size(); i++)
		for (auto& w : weights[vertices[i]])
			x[i * width + compact[w.first]] += w.second;

	struct Edge {
		int a, b;
		float limit;
	};
	std::vector<Edge> edges;
	std::vector<float> degree(vertices.size(), 0.0f);
	for (auto& e : mesh.edges) {
		const int a = place[e.first];
		const int b = place[e.second];
		if (a < 0 || b < 0)
			continue;
		const float length = mesh.verts[e.first].DistanceTo(mesh.verts[e.second]);
		edges.push_back({a, b, length < 0.01f ? 0.0f : std::clamp(length * ChangePerUnit, SmallestChange, LargestChange)});
		degree[a] += 1.0f;
		degree[b] += 1.0f;
	}

	std::vector<float> change(x.size());
	std::vector<float> corrections(vertices.size());
	for (int iteration = 0; iteration < Iterations; iteration++) {
		std::fill(change.begin(), change.end(), 0.0f);
		std::fill(corrections.begin(), corrections.end(), 0.0f);
		bool any = false;
		for (auto& e : edges) {
			const float* a = &x[e.a * width];
			const float* b = &x[e.b * width];
			float difference = 0.0f;
			for (size_t c = 0; c < width; c++)
				difference += std::fabs(a[c] - b[c]);
			difference *= 0.5f;
			if (difference <= e.limit * 1.02f + 1e-4f)
				continue;
			any = true;
			const float part = 0.5f * (1.0f - e.limit / difference);
			for (size_t c = 0; c < width; c++) {
				const float d = (a[c] - b[c]) * part;
				change[e.a * width + c] -= d;
				change[e.b * width + c] += d;
			}
			corrections[e.a] += 1.0f;
			corrections[e.b] += 1.0f;
		}
		if (!any)
			break;
		for (size_t i = 0; i < vertices.size(); i++)
			if (corrections[i] > 0.0f)
				for (size_t c = 0; c < width; c++)
					x[i * width + c] += change[i * width + c] / corrections[i];
	}

	std::vector<float> row(width);
	for (size_t i = 0; i < vertices.size(); i++) {
		row.assign(x.begin() + i * width, x.begin() + (i + 1) * width);
		MeshAnalysis::LimitWeights(row, maxInfluences, 0.01f);
		auto& out = weights[vertices[i]];
		out.clear();
		for (size_t c = 0; c < width; c++)
			if (row[c] > 0.0f)
				out.emplace_back(used[c], row[c]);
	}
}

} // namespace

Mesh FindStrands(const std::vector<Vector3>& verts, const std::vector<std::pair<int, int>>& edges, const std::vector<float>& headDistance, float cut) {
	Mesh mesh;
	mesh.verts = verts;
	mesh.edges = edges;
	for (auto& group : MeshAnalysis::CoincidentGroups(verts, 0.005f))
		for (size_t i = 1; i < group.size(); i++)
			mesh.edges.emplace_back(group[0], group[i]);

	// Pieces are numbered like the strands made from them, largest first
	int groups = 0;
	const std::vector<int> group = Connected(verts.size(), mesh.edges, nullptr, groups);
	mesh.strands = MakeStrands(verts, group, groups);
	mesh.piece.assign(verts.size(), -1);
	for (size_t s = 0; s < mesh.strands.size(); s++)
		for (int v : mesh.strands[s].vertices)
			mesh.piece[v] = static_cast<int>(s);

	const bool hasHead = headDistance.size() == verts.size();
	auto measure = [&](Strand& strand) {
		if (!hasHead)
			return;
		std::vector<float> heights;
		double sum = 0.0;
		for (int v : strand.vertices) {
			sum += std::min(headDistance[v], 100.0f);
			heights.push_back(verts[v].z);
		}
		strand.headDistance = static_cast<float>(sum / strand.vertices.size());
		const float third = Percentile(heights, 33.0f);
		sum = 0.0;
		size_t count = 0;
		for (int v : strand.vertices)
			if (verts[v].z <= third) {
				sum += std::min(headDistance[v], 100.0f);
				count++;
			}
		strand.tipHeadDistance = count ? static_cast<float>(sum / count) : strand.headDistance;
	};
	for (size_t s = 0; s < mesh.strands.size(); s++) {
		Strand& strand = mesh.strands[s];
		strand.piece = static_cast<int>(s);
		std::vector<float> heights;
		for (int v : strand.vertices)
			heights.push_back(verts[v].z);
		strand.top = Percentile(heights, 98.0f);
		if (hasHead)
			for (int v : strand.vertices)
				if (verts[v].z >= strand.top - 1.5f && headDistance[v] < AttachDistance)
					strand.attached = true;
		measure(strand);
	}

	std::vector<bool> below(verts.size());
	for (size_t v = 0; v < verts.size(); v++)
		below[v] = verts[v].z < cut;
	const std::vector<int> part = Connected(verts.size(), mesh.edges, &below, groups);
	mesh.hanging = MakeStrands(verts, part, groups);
	for (Strand& h : mesh.hanging) {
		h.piece = mesh.piece[h.vertices[0]];
		h.top = mesh.strands[h.piece].top;
		h.attached = mesh.strands[h.piece].attached;
		measure(h);
	}
	return mesh;
}

Rig MakeRig(const Mesh& mesh, std::vector<Chain> chains, const BodyDistance& body, int maxInfluences) {
	const size_t count = mesh.verts.size();
	Rig rig;
	rig.chains.resize(chains.size());
	rig.chain.assign(count, -1);
	rig.weights.resize(count);
	rig.offsets.assign(count, Vector3());

	// The strands of each chain, whole pieces first
	std::vector<bool> whole(count, false);
	for (const bool pieces : {true, false}) {
		auto& from = pieces ? mesh.strands : mesh.hanging;
		for (size_t c = 0; c < chains.size(); c++)
			for (int s : pieces ? chains[c].strands : chains[c].hanging) {
				if (s < 0 || s >= static_cast<int>(from.size()) || rig.chain[from[s].vertices[0]] >= 0)
					continue;
				for (int v : from[s].vertices) {
					rig.chain[v] = static_cast<int>(c);
					whole[v] = pieces;
				}
				rig.chains[c].vertexCount += from[s].vertices.size();
			}
	}

	// Where the joints are
	for (size_t c = 0; c < chains.size(); c++) {
		Chain& chain = chains[c];
		RiggedChain& out = rig.chains[c];
		std::vector<Vector3> points;
		std::vector<float> heights;
		for (size_t v = 0; v < count; v++)
			if (rig.chain[v] == static_cast<int>(c)) {
				points.push_back(mesh.verts[v]);
				heights.push_back(mesh.verts[v].z);
			}
		if (points.size() < MinChainVertices)
			continue;
		const float tip = Percentile(heights, 3.0f);
		std::vector<Vector3> path = chain.path;
		for (auto& p : Slices(points, path.empty() ? chain.start : path.back().z - 1.5f, tip, chain.median))
			path.push_back(p);
		if (path.size() < 2)
			continue;
		SmoothPath(path, 3);
		out.length = PathLength(path);
		if (chain.joints <= 0)
			chain.joints = std::clamp(static_cast<int>(std::lround(out.length / std::max(0.5f, chain.jointSpacing))), 2, 8);
		out.joints = EvenPath(path, chain.joints);
	}
	for (size_t v = 0; v < count; v++)
		if (rig.chain[v] >= 0 && rig.chains[rig.chain[v]].joints.empty())
			rig.chain[v] = -1;

	// The upper part of a piece goes with what hangs from it, but not on into other parts that hang from it
	{
		std::vector<bool> hangs(count, false);
		for (auto& part : mesh.hanging)
			for (int v : part.vertices)
				hangs[v] = true;
		std::vector<std::vector<int>> neighbors(count);
		for (auto& e : mesh.edges) {
			neighbors[e.first].push_back(e.second);
			neighbors[e.second].push_back(e.first);
		}
		std::vector<int> front;
		for (size_t v = 0; v < count; v++)
			if (rig.chain[v] >= 0 && !whole[v])
				front.push_back(static_cast<int>(v));
		while (!front.empty()) {
			std::vector<int> next;
			for (int v : front)
				for (int n : neighbors[v])
					if (rig.chain[n] < 0 && !hangs[n]) {
						rig.chain[n] = rig.chain[v];
						next.push_back(n);
					}
			front = std::move(next);
		}
	}

	// How far down its chain each vertex is, and how much it follows it
	std::vector<float> position(count, -9.0f);
	std::vector<float> share(count, 0.0f);
	std::vector<ChainLine> lines;
	std::vector<int> lineOf(chains.size(), -1);
	for (size_t c = 0; c < chains.size(); c++)
		if (!rig.chains[c].joints.empty()) {
			lineOf[c] = static_cast<int>(lines.size());
			lines.emplace_back(rig.chains[c].joints);
		}
	auto place = [&](size_t v) {
		const int c = rig.chain[v];
		if (c < 0)
			return;
		const Chain& chain = chains[c];
		const ChainLine& line = lines[lineOf[c]];
		const Vector3& p = mesh.verts[v];
		const Strand& piece = mesh.strands[mesh.piece[v]];
		position[v] = line.Position(p, chain.sideways);
		float s = SmoothStep((position[v] + chain.blendAbove) / std::max(0.01f, chain.blendAbove + chain.blendBelow));
		const float rootLength = whole[v] ? chain.strandRootLength : chain.rootLength;
		if (rootLength > 0.0f && piece.attached)
			s *= SmoothStep((piece.top - p.z + 0.5f) / rootLength);
		if (chain.fadeOuter > 0.0f && piece.top >= chain.fadeTop) {
			float nearest = FLT_MAX;
			for (size_t i = 0; i < line.points.size() && line.positions[i] <= rig.chains[c].joints.size() - 1.0f; i++)
				nearest = std::min(nearest, p.DistanceTo(line.points[i]));
			s *= 1.0f - SmoothStep((nearest - chain.fadeInner) / std::max(0.01f, chain.fadeOuter - chain.fadeInner));
		}
		if (chain.holdOuter > 0.0f)
			s *= SmoothStep((p.DistanceTo(chain.holdCenter) - chain.holdInner) / std::max(0.01f, chain.holdOuter - chain.holdInner));
		share[v] = s;
	};
	constexpr size_t MinPerWorker = 512;
	ParallelFor(count, MinPerWorker, [&](size_t start, size_t end) {
		for (size_t v = start; v < end; v++)
			place(v);
	});

	// Whole slices of a chain's strands move off the body, so the strands keep their shape
	for (size_t c = 0; c < chains.size(); c++) {
		const Chain& chain = chains[c];
		RiggedChain& out = rig.chains[c];
		if (out.joints.empty())
			continue;
		std::vector<Vector3> moves(out.joints.size());
		if (body && chain.clearance > 0.0f) {
			constexpr size_t MaxPoints = 4000;
			std::vector<int> moving;
			for (size_t v = 0; v < count; v++)
				if (rig.chain[v] == static_cast<int>(c) && share[v] > 0.35f)
					moving.push_back(static_cast<int>(v));
			if (moving.size() > MaxPoints) {
				const size_t every = moving.size() / MaxPoints;
				size_t kept = 0;
				for (size_t i = 0; i < moving.size(); i += every)
					moving[kept++] = moving[i];
				moving.resize(kept);
			}
			for (int iteration = 0; iteration < 4 && !moving.empty(); iteration++) {
				std::vector<Vector3> points;
				for (int v : moving)
					points.push_back(mesh.verts[v] + MoveAt(moves, position[v]));
				std::vector<float> distances;
				std::vector<Vector3> outward;
				body(points, distances, outward);
				for (size_t j = 1; j < moves.size(); j++) {
					std::vector<float> slice;
					Vector3 direction;
					size_t close = 0;
					for (size_t i = 0; i < moving.size(); i++) {
						if (std::fabs(position[moving[i]] - j) >= 0.75f)
							continue;
						slice.push_back(distances[i]);
						if (distances[i] < chain.clearance) {
							direction += outward[i];
							close++;
						}
					}
					if (slice.size() < 8 || !close)
						continue;
					const float needed = chain.clearance - Percentile(slice, 7.0f);
					if (needed <= 0.0f)
						continue;
					direction = direction / static_cast<float>(close);
					direction.z = 0.0f;
					const float length = direction.length();
					if (length < 0.15f)
						continue;
					moves[j] += direction / length * (needed * std::min(1.0f, length * 1.5f) * 0.8f);
				}
				for (auto& m : moves)
					if (m.length() > chain.maxPush)
						m = m * (chain.maxPush / m.length());
				SmoothPath(moves, 1);
				moves[0] = Vector3();
				SmoothPath(moves, 1);
				moves[0] = Vector3();
				if (moves.size() > 3) {
					const size_t last = moves.size() - 1;
					moves[last] = moves[last - 1] + (moves[last - 1] - moves[last - 2]) * 0.5f;
					if (moves[last].length() > chain.maxPush)
						moves[last] = moves[last] * (chain.maxPush / moves[last].length());
				}
			}
			for (size_t v = 0; v < count; v++)
				if (rig.chain[v] == static_cast<int>(c))
					rig.offsets[v] = MoveAt(moves, position[v]) * std::min(1.0f, share[v] * 1.5f);
		}

		std::vector<Vector3> joints = out.joints;
		for (size_t j = 0; j < joints.size(); j++) {
			joints[j] += moves[j];
			out.moved = std::max(out.moved, moves[j].length());
		}
		out.bones.push_back(joints[0] - (joints[1] - joints[0]) * 0.25f);
		out.bones.insert(out.bones.end(), joints.begin(), joints.end());
	}

	int bones = 1;
	for (RiggedChain& chain : rig.chains) {
		chain.firstBone = bones - 1;
		bones += static_cast<int>(chain.bones.size());
	}

	// Each link of a chain turns with the joint at its upper end, blended between the middles of the links
	Columns weights(count);
	std::vector<bool> chained(mesh.strands.size(), false);
	for (size_t v = 0; v < count; v++) {
		const int c = rig.chain[v];
		if (c < 0 || share[v] <= 0.004f)
			continue;
		chained[mesh.piece[v]] = true;
		const int links = static_cast<int>(rig.chains[c].joints.size()) - 1;
		// A little weight on the tip, or the bone wouldn't be saved
		const float u = std::clamp(position[v] + 0.5f, 1.0f, links + 0.1f);
		const int upper = static_cast<int>(u);
		const float f = u - upper;
		const int first = rig.chains[c].firstBone + 1;
		weights[v].emplace_back(first + upper, share[v] * (1.0f - f));
		if (f > 0.0f)
			weights[v].emplace_back(first + upper + 1, share[v] * f);
	}
	std::vector<int> vertices;
	for (size_t v = 0; v < count; v++) {
		if (!chained[mesh.piece[v]])
			continue;
		vertices.push_back(static_cast<int>(v));
		float chainShare = 0.0f;
		for (auto& w : weights[v])
			chainShare += w.second;
		if (chainShare < 1.0f)
			weights[v].emplace_back(0, 1.0f - chainShare);
	}
	if (!vertices.empty())
		EvenOut(weights, mesh, vertices, maxInfluences);
	for (int v : vertices) {
		VertexWeights& out = rig.weights[v];
		out.keep = 0.0f;
		for (auto& w : weights[v]) {
			if (w.first == 0)
				out.keep = w.second;
			else
				out.bones.emplace_back(w.first - 1, w.second);
		}
	}
	return rig;
}

std::vector<Chain> PlanLooseHair(const Mesh& mesh, const std::vector<float>& headDistance, const Vector3& origin, float start, float minTip) {
	// Strands hanging behind this don't come over the shoulder
	constexpr float BackOffset = -1.45f;
	constexpr size_t MinVertices = 60;

	struct Place {
		const char* name;
		float start;
		std::vector<int> hanging;
		std::vector<float> heights;
	};
	Place places[] = {{"FrontL", start, {}, {}}, {"FrontR", start, {}, {}}, {"Back", start + 1.0f, {}, {}}};
	for (size_t h = 0; h < mesh.hanging.size(); h++) {
		const Strand& s = mesh.hanging[h];
		Place& place = s.tip.y <= origin.y + BackOffset ? places[2] : s.tip.x < origin.x ? places[0] : places[1];
		place.hanging.push_back(static_cast<int>(h));
		for (int v : s.vertices)
			place.heights.push_back(mesh.verts[v].z);
	}

	// Strands that grow low on the neck keep their roots there. Holding the roots of all others would only pull the
	// layers of the hair apart.
	std::vector<float> roots;
	if (headDistance.size() == mesh.verts.size())
		for (const Strand& s : mesh.strands)
			if (s.attached)
				for (int v : s.vertices)
					if (s.top - mesh.verts[v].z < 1.5f && headDistance[v] < 1.2f)
						roots.push_back(mesh.verts[v].z);
	const bool lowRoots = !roots.empty() && Percentile(roots, 5.0f) < start - 1.5f;

	std::vector<Chain> chains;
	for (Place& place : places) {
		if (place.heights.size() < MinVertices)
			continue;
		const float tip = Percentile(place.heights, 3.0f);
		if (tip > minTip)
			continue; // Short hair at the head stays with it
		Chain chain;
		chain.name = place.name;
		chain.hanging = std::move(place.hanging);
		chain.start = place.start;
		chain.joints = std::clamp(static_cast<int>(std::lround((place.start - tip) / chain.jointSpacing)), 2, 8);
		chain.rootLength = lowRoots ? 4.0f : 0.0f;
		chains.push_back(std::move(chain));
	}
	return chains;
}

std::vector<int> StrandsLeftBehind(const Mesh& mesh, const std::vector<float>& movingShare, float below) {
	constexpr size_t MinVertices = 8;
	std::vector<int> left;
	for (size_t s = 0; s < mesh.strands.size(); s++) {
		const Strand& strand = mesh.strands[s];
		if (strand.vertices.size() < MinVertices || strand.mean.z >= below)
			continue;
		double moving = 0.0;
		for (int v : strand.vertices)
			moving += movingShare[v];
		if (moving < 0.5 * strand.vertices.size())
			left.push_back(static_cast<int>(s));
	}
	return left;
}

Settings SuggestSettings(float length, int joints) {
	constexpr float Long = 18.0f;
	constexpr float VeryLong = 30.0f;
	constexpr float ShortHair = 10.0f;
	constexpr float WholeTurn = 2.4f; // All joints of a chain together, in radians

	const float t = std::clamp((length - Long) / (VeryLong - Long), 0.0f, 1.0f);
	auto mix = [t](float a, float b) { return a + (b - a) * t; };
	auto damping = [t](float a, float b) { return 1.0f - std::pow(1.0f - a, 1.0f - t) * std::pow(1.0f - b, t); };

	Settings s;
	const bool isShort = length <= ShortHair;
	s.mass = mix(isShort ? 0.2f : 0.3f, 0.6f);
	s.inertia = mix(isShort ? 5.0f : 10.0f, 30.0f);
	s.linearDamping = damping(isShort ? 0.3f : 0.4f, 0.7f);
	s.angularDamping = damping(isShort ? 0.4f : 0.6f, 0.97f);
	const float limit = (joints <= 4 ? 0.45f : std::clamp(WholeTurn / std::max(1, joints), 0.3f, 0.6f)) * (1.0f - 0.4f * t);
	s.swingX = limit;
	s.swingY = limit * 0.88f;
	s.twist = limit * 0.3f;
	return s;
}

} // namespace PhysicsStrands
