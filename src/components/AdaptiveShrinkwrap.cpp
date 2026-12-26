/*
BodySlide and Outfit Studio
See the included LICENSE file
*/
#include "AdaptiveShrinkwrap.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace AdaptiveShrinkwrap {
namespace {
bool Finite(const Vector3& p) {
	return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

Status CheckPoints(const Points& p) {
	for (size_t i = 0; i < p.size(); ++i)
		if (!Finite(p[i]))
			return {Error::Nonfinite, i};
	return {};
}

Status CheckSurface(const Surface& s) {
	if (s.vertices.empty() || s.faces.empty())
		return {Error::MissingSurface};
	for (size_t i = 0; i < s.faces.size(); ++i) {
		auto t = s.faces[i];
		if (std::max({t.p1, t.p2, t.p3}) >= s.vertices.size())
			return {Error::Facet, i};
	}
	return CheckPoints(s.vertices);
}

// Rows convert model differences to a right-handed frame. Ordered winding
// determines the normal even after reflection. Scale only the barycentric base.
Error MakeFrame(const Surface& s, size_t facet, Matrix3& frame) {
	auto t = s.faces[facet];
	auto a = s.vertices[t.p1], p = s.vertices[t.p2], q = s.vertices[t.p3];
	auto x = p - a, y = q - a;
	if (!Finite(x) || !Finite(y))
		return Error::Nonfinite;
	// Rescale before squaring so length and cross products stay representable.
	float extent = std::max({std::abs(x.x), std::abs(x.y), std::abs(x.z), std::abs(y.x), std::abs(y.y), std::abs(y.z)});
	if (extent == 0)
		return Error::Degenerate;
	x = x / extent;
	y = y / extent;
	auto z = x.cross(y);
	float area = z.length();
	if (area <= 1e-6f * std::max({x.dot(x), y.dot(y), (x - y).dot(x - y)}))
		return Error::Degenerate;
	x = x / x.length();
	z = z / area;
	frame = Matrix3(x, z.cross(x), z);
	return Error::None;
}

Vector3 Base(const Surface& s, size_t facet, const Vector3& b) {
	auto t = s.faces[facet];
	return s.vertices[t.p1] * b.x + s.vertices[t.p2] * b.y + s.vertices[t.p3] * b.z;
}

// The fitted rotation must be an isolated minimum. For centered rotated
// samples and goals with cross moment M, the rotational curvature is
// trace(M) I - sym(M). Test positive definiteness above a relative floor.
// This permits planar samples and catches ambiguous reflected fits too.
bool Determined(const Points& samples, const Points& goals, const MeshAnalysis::SimilarityTransform& fit) {
	double mean[2][3] = {};
	for (size_t i = 0; i < samples.size(); ++i)
		for (int j = 0; j < 3; ++j) {
			mean[0][j] += samples[i][j];
			mean[1][j] += goals[i][j];
		}
	for (auto& row : mean)
		for (double& x : row)
			x /= samples.size();
	double m[3][3] = {}, source = 0, target = 0;
	for (size_t i = 0; i < samples.size(); ++i) {
		double p[3], q[3];
		for (int j = 0; j < 3; ++j) {
			p[j] = samples[i][j] - mean[0][j];
			q[j] = goals[i][j] - mean[1][j];
			source += p[j] * p[j];
			target += q[j] * q[j];
		}
		for (int j = 0; j < 3; ++j) {
			const auto& r = fit.rotation[j];
			double x = r[0] * p[0] + r[1] * p[1] + r[2] * p[2];
			for (int k = 0; k < 3; ++k)
				m[j][k] += x * q[k];
		}
	}
	double scale = std::sqrt(source * target);
	if (!(scale > 0))
		return false;
	for (auto& row : m)
		for (double& v : row)
			v /= scale;
	// Sylvester criterion for the normalized curvature minus 1e-10 I.
	double a = m[1][1] + m[2][2] - 1e-10, b = m[0][0] + m[2][2] - 1e-10, c = m[0][0] + m[1][1] - 1e-10;
	double d = (m[0][1] + m[1][0]) * .5, e = (m[0][2] + m[2][0]) * .5, f = (m[1][2] + m[2][1]) * .5;
	return a > 0 && a * b > d * d && a * b * c - a * f * f - b * e * e - c * d * d - 2 * d * e * f > 0;
}
} // namespace

Status Attachments::Bind(const Surface& s, const Points& target, const std::vector<MeshAnalysis::SurfacePoint>& hits) {
	if (auto status = CheckSurface(s); !status)
		return status;
	if (auto status = CheckPoints(target); !status)
		return status;
	return BindValidated(s, target, hits);
}

Status Attachments::BindValidated(const Surface& s, const Points& target, const std::vector<MeshAnalysis::SurfacePoint>& hits) {
	if (target.empty() || target.size() != hits.size())
		return {Error::Count};
	std::vector<Binding> next;
	std::vector<Frame> active;
	std::vector<size_t> lookup(s.faces.size(), s.faces.size());
	next.reserve(target.size());
	for (size_t i = 0; i < hits.size(); ++i) {
		const auto& h = hits[i];
		if (h.triangle < 0 || size_t(h.triangle) >= s.faces.size())
			return {Error::Facet, i};
		Vector3 bary(h.u, h.v, h.w);
		if (!Finite(bary))
			return {Error::Nonfinite, i};
		float sum = h.u + h.v + h.w;
		if (std::min({h.u, h.v, h.w}) < 0 || std::max({h.u, h.v, h.w}) > 1 || std::abs(sum - 1) > 1e-5f)
			return {Error::Barycentric, i};
		bary = bary / sum;
		size_t facet = h.triangle;
		auto& index = lookup[facet];
		if (index == s.faces.size()) {
			Matrix3 axes;
			auto error = MakeFrame(s, facet, axes);
			if (error != Error::None)
				return {error, i};
			index = active.size();
			active.push_back({facet, axes});
		}
		auto offset = active[index].axes * (target[i] - Base(s, facet, bary));
		if (!Finite(offset))
			return {Error::Nonfinite, i};
		next.push_back({index, bary, offset});
	}
	active.shrink_to_fit();
	key = s.key;
	vertexCount = s.vertices.size();
	topology = s.faces;
	samples = target;
	bindings = std::move(next);
	frames = std::move(active);
	return {};
}

Status Attachments::BindClosest(const Surface& s, const Points& target, float radius) {
	if (auto status = CheckSurface(s); !status)
		return status;
	if (auto status = CheckPoints(target); !status)
		return status;
	if (!std::isfinite(radius) || radius <= 0)
		return {Error::Configuration};
	// ClosestSurfacePoints uses a two-facet leaf minimum. A singleton
	// otherwise leaves the legacy root empty. Both entries identify facet 0.
	if (s.faces.size() == 1) {
		auto hits = MeshAnalysis::ClosestSurfacePoints(s.vertices, {s.faces.front(), s.faces.front()}, target, radius);
		for (auto& h : hits)
			if (h.triangle == 1)
				h.triangle = 0;
		return BindValidated(s, target, hits);
	}
	return BindValidated(s, target, MeshAnalysis::ClosestSurfacePoints(s.vertices, s.faces, target, radius));
}

Status Attachments::KeepSamples(const std::vector<bool>& keep) {
	if (keep.size() != bindings.size() || std::none_of(keep.begin(), keep.end(), [](bool b) { return b; }))
		return {Error::Count};

	// Drop unused frames too. A removed triangle must no longer affect Follow.
	std::vector<size_t> remap(frames.size(), SIZE_MAX);
	std::vector<Frame> active;
	size_t count = 0;
	for (size_t i = 0; i < keep.size(); ++i) {
		if (!keep[i])
			continue;
		auto binding = bindings[i];
		auto& frame = remap[binding.frame];
		if (frame == SIZE_MAX) {
			frame = active.size();
			active.push_back(frames[binding.frame]);
		}
		binding.frame = frame;
		bindings[count] = binding;
		samples[count++] = samples[i];
	}
	samples.resize(count);
	bindings.resize(count);
	frames.swap(active);
	return {};
}

Status Attachments::Reconstruct(const Surface& s, Mode mode) {
	if (bindings.empty())
		return {Error::Unbound};
	if (s.vertices.empty() || s.faces.empty())
		return {Error::MissingSurface};
	// Equal ordered faces and vertex count imply the index bounds checked at bind.
	if (s.key != key || s.vertices.size() != vertexCount || s.faces != topology)
		return {Error::Topology};
	if (auto status = CheckPoints(s.vertices); !status)
		return status;
	for (auto& frame : frames) {
		auto error = MakeFrame(s, frame.facet, frame.axes);
		if (error != Error::None)
			return {error, frame.facet};
		frame.axes = frame.axes.Transpose();
	}
	scratch.resize(bindings.size());
	for (size_t i = 0; i < bindings.size(); ++i) {
		const auto& b = bindings[i];
		const auto& frame = frames[b.frame];
		auto base = Base(s, frame.facet, b.bary);
		scratch[i] = mode == Mode::Snap ? base : base + frame.axes * b.offset;
		if (!Finite(scratch[i]))
			return {Error::Nonfinite, i};
	}
	return {};
}

Status Attachments::Follow(const Surface& s, Points& result, Mode mode) {
	if (&result == &s.vertices)
		return {Error::Configuration};
	if (auto status = Reconstruct(s, mode); !status)
		return status;
	result.swap(scratch);
	return {};
}

Status Attachments::Rigid(const Surface& current, MeshAnalysis::SimilarityTransform& transform) {
	if (auto status = Reconstruct(current, Mode::Follow); !status)
		return status;
	if (samples.size() < 3)
		return {Error::Count};
	auto fit = MeshAnalysis::BestFitTransform(samples, scratch, nullptr, false);
	if (!Determined(samples, scratch, fit))
		return {Error::Degenerate};
	for (size_t i = 0; i < samples.size(); ++i)
		if (!Finite(fit.Apply(samples[i])))
			return {Error::Nonfinite, i};
	transform = fit;
	return {};
}

Status Blend(Points& guide, const Points& goals, const std::vector<float>& weights) {
	if (guide.size() != goals.size() || guide.size() != weights.size())
		return {Error::Count};
	for (size_t i = 0; i < guide.size(); ++i) {
		float w = weights[i];
		if (!(w >= 0 && w <= 1))
			return {Error::Weight, i};
		if ((w < 1 && !Finite(guide[i])) || (w > 0 && !Finite(goals[i])))
			return {Error::Nonfinite, i};
	}
	if (&guide == &goals)
		return {};
	for (size_t i = 0; i < guide.size(); ++i) {
		float w = weights[i];
		if (w == 1)
			guide[i] = goals[i];
		else if (w > 0)
			for (int j = 0; j < 3; ++j)
				guide[i][j] = float(guide[i][j] * (1.0 - w) + double(goals[i][j]) * w);
	}
	return {};
}

Status Lattice::ResetGrid(const Grid& g, const Points& rest) {
	if (rest.size() > UINT32_MAX)
		return {Error::Count};
	if (!Finite(g.center) || !Finite(g.dimensions) || !std::isfinite(g.falloff) || g.falloff <= 0)
		return {Error::Configuration};
	if (auto status = CheckPoints(rest); !status)
		return status;
	size_t total = 1;
	auto n = g.count;
	Vector3 cells;
	for (int i = 0; i < 3; ++i) {
		if (n[i] < 2 || n[i] > 256 || g.dimensions[i] < 1e-12f)
			return {Error::Configuration};
		total *= n[i];
		cells[i] = float(n[i] - 1);
		for (int j = 0; j <= i; ++j)
			if (!(std::abs(g.rotation[i].dot(g.rotation[j]) - (i == j ? 1.f : 0.f)) < 1e-5f))
				return {Error::Configuration};
	}
	if (total > 1048576 || g.rotation.Determinant() < 0)
		return {Error::Configuration};
	Lattice next;
	next.grid = g;
	next.target = rest;
	next.original.reserve(total);
	auto half = g.dimensions * .5f;
	for (int w = 0; w < n[2]; ++w)
		for (int v = 0; v < n[1]; ++v)
			for (int u = 0; u < n[0]; ++u)
				next.original.push_back(Vector3(float(u), float(v), float(w)).ComponentDivide(cells).ComponentMultiply(g.dimensions) - half);
	next.controls = next.original;
	next.displacement.resize(total);
	for (int k = 0; k < 8; ++k)
		next.corners[k] = next.Offset(k & 1, (k >> 1) & 1, k >> 2);
	next.cache.reserve(rest.size());
	for (size_t vertex = 0; vertex < rest.size(); ++vertex) {
		const auto& point = rest[vertex];
		auto p = g.rotation.Transpose() * (point - g.center);
		if (!Finite(p))
			return {Error::Nonfinite, vertex};
		Vector3 boundary, f;
		int cell[3];
		for (int i = 0; i < 3; ++i) {
			boundary[i] = std::clamp(p[i], -half[i], half[i]);
			float t = std::clamp((boundary[i] / g.dimensions[i] + .5f) * cells[i], 0.f, cells[i]);
			cell[i] = std::min(int(t), n[i] - 2);
			f[i] = t - cell[i];
		}
		// Clamp the evaluation point to the box and fade by exterior Euclidean distance.
		auto d = p - boundary;
		float t = d.IsZero() ? 0 : std::hypot(d.x, d.y, d.z) / g.falloff;
		if (t >= 1)
			continue;
		float influence = (1 - t) * (1 - t) * (1 + 2 * t);
		Sample sample{uint32_t(next.Offset(cell[0], cell[1], cell[2])), uint32_t(vertex), {}};
		for (int k = 0; k < 8; ++k)
			sample.weights[k] = influence * ((k & 1) ? f.x : 1 - f.x) * ((k & 2) ? f.y : 1 - f.y) * ((k & 4) ? f.z : 1 - f.z);
		next.cache.push_back(sample);
	}
	if (next.cache.size() < rest.size() / 2)
		next.cache.shrink_to_fit();
	*this = std::move(next);
	return {};
}

size_t Lattice::Index(int u, int v, int w) const {
	if (u < 0 || v < 0 || w < 0 || u >= grid.count[0] || v >= grid.count[1] || w >= grid.count[2] || controls.empty())
		return controls.size();
	return Offset(u, v, w);
}

void Lattice::SetPoint(size_t i, const Vector3& point) {
	if (controls[i] == point)
		return;
	if (controls[i] != original[i])
		--changed;
	if (point != original[i])
		++changed;
	controls[i] = point;
	displacement[i] = point - original[i];
	diagnostics.reset();
}

void Lattice::ResetEdits() {
	if (changed)
		SetControls(original);
}

Status Lattice::SetControls(const Points& positions) {
	if (positions.size() != original.size() || positions.empty())
		return {Error::Count};
	if (auto status = CheckPoints(positions); !status)
		return status;
	for (size_t i = 0; i < positions.size(); ++i)
		SetPoint(i, positions[i]);
	return {};
}

Status Lattice::Edit(const std::vector<size_t>& selected, const Vector3& translation, const Matrix3& linear, const Vector3& pivot) {
	edits.clear();
	edits.reserve(selected.size());
	for (auto i : selected) {
		if (i >= controls.size())
			return {Error::Count, i};
		edits.push_back(pivot + linear * (controls[i] - pivot) + translation);
		if (!Finite(edits.back()))
			return {Error::Nonfinite, i};
	}
	for (size_t i = 0; i < selected.size(); ++i)
		SetPoint(selected[i], edits[i]);
	return {};
}

// Use the same trilinear support and exterior falloff as the deformation.
std::vector<size_t> Lattice::InfluencedVertices(const std::vector<size_t>& selected) const {
	std::vector<bool> active(controls.size());
	for (auto i : selected)
		if (i < active.size())
			active[i] = true;
	std::vector<size_t> vertices;
	for (const auto& s : cache)
		for (int k = 0; k < 8; ++k)
			if (s.weights[k] > 0 && active[s.first + corners[k]]) {
				vertices.push_back(s.vertex);
				break;
			}
	return vertices;
}

Status Lattice::Evaluate(Points& result, float strength) {
	if (original.empty() || !(strength >= 0 && strength <= 1))
		return {Error::Configuration};
	if (!changed || strength == 0 || cache.empty()) {
		result = target;
		return {};
	}
	if (cache.size() != target.size())
		scratch = target;
	else
		scratch.resize(target.size());
	for (const auto& s : cache) {
		Vector3 delta;
		for (int k = 0; k < 8; ++k)
			if (s.weights[k] > 0)
				delta += displacement[s.first + corners[k]] * s.weights[k];
		scratch[s.vertex] = target[s.vertex] + grid.rotation * (delta * strength);
		if (!Finite(scratch[s.vertex]))
			return {Error::Nonfinite, s.vertex};
	}
	result.swap(scratch);
	return {};
}

Diagnostics Lattice::Inspect() {
	if (diagnostics)
		return *diagnostics;
	Diagnostics report;
	if (original.empty())
		return report;
	auto n = grid.count;
	auto step = grid.dimensions.ComponentDivide(Vector3(float(n[0] - 1), float(n[1] - 1), float(n[2] - 1)));
	for (int w = 0; w < n[2] - 1; ++w)
		for (int v = 0; v < n[1] - 1; ++v)
			for (int u = 0; u < n[0] - 1; ++u) {
				size_t first = Offset(u, v, w);
				bool collapsed = false, inverted = false, extreme = false, nonfinite = false;
				// Reuse each edge derivative at its two endpoints and in the center average.
				Matrix3 jac[9];
				for (int axis = 0; axis < 3; ++axis) {
					int bit = 1 << axis;
					jac[8][axis] = {};
					for (int k = 0; k < 8; ++k) {
						if (k & bit)
							continue;
						auto edge = (controls[first + corners[k | bit]] - controls[first + corners[k]]) / step[axis];
						jac[k][axis] = jac[k | bit][axis] = edge;
						jac[8][axis] += edge * .25f;
					}
				}
				// Corner and center samples are warnings, not an injectivity certificate.
				for (const auto& j : jac) {
					float det = j.Determinant();
					if (!Finite(j[0]) || !Finite(j[1]) || !Finite(j[2]) || !std::isfinite(det)) {
						nonfinite = true;
						continue;
					}
					collapsed |= std::abs(det) <= 1e-6f;
					inverted |= det < 0;
					// The determinant alone can hide compression compensated by another axis.
					// The reciprocal Frobenius condition estimate uses the cofactor rows.
					float norm2 = 0, cofactor2 = 0;
					for (int i = 0; i < 3; ++i) {
						float len2 = j[i].dot(j[i]);
						extreme |= len2 > 100;
						norm2 += len2;
						auto row = j[(i + 1) % 3].cross(j[(i + 2) % 3]);
						cofactor2 += row.dot(row);
					}
					extreme |= double(det) * det < 1e-12 * norm2 * cofactor2;
				}
				report.collapsed += collapsed;
				report.inverted += inverted;
				report.extreme += extreme;
				report.nonfinite += nonfinite;
			}
	diagnostics = report;
	return report;
}
} // namespace AdaptiveShrinkwrap
