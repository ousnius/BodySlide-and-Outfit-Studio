/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "utils/AABBTree.h"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <random>

namespace {
using namespace nifly;
using Options = AABBTree::RayOptions;
using Hit = AABBTree::RayHit;
using Side = AABBTree::RaySide;
using Direction = AABBTree::RayDirection;
using Points = std::vector<Vector3>;
using Faces = std::vector<Triangle>;

// Independent plane intersection, then signed subareas in the triangle's dominant plane.
std::optional<Hit> Exhaustive(const Points& vertices, const Faces& faces, Vector3 o, Vector3 d, Options opts) {
	using V = std::array<long double, 3>;
	std::optional<Hit> result;
	long double closest = opts.maxDistance;
	const long double length = std::sqrt((long double)d.x * d.x + (long double)d.y * d.y + (long double)d.z * d.z);
	for (uint32_t f = 0; f < faces.size(); ++f) {
		V p[3], n{}, q{};
		for (int i = 0; i < 3; i++)
			for (int j = 0; j < 3; j++)
				p[i][j] = vertices[faces[f][i]][j];
		long double num = 0, den = 0;
		int axis = 0;
		for (int i = 0; i < 3; i++) {
			int j = (i + 1) % 3, k = (i + 2) % 3;
			n[i] = (p[1][j] - p[0][j]) * (p[2][k] - p[0][k]) - (p[1][k] - p[0][k]) * (p[2][j] - p[0][j]);
			if (std::abs(n[i]) > std::abs(n[axis]))
				axis = i;
			num += n[i] * (p[0][i] - o[i]);
			den += n[i] * d[i];
		}
		if (den == 0)
			continue;
		auto t = num / den;
		auto travel = std::abs(t) * length;
		if (travel < opts.minDistance || travel > closest)
			continue;
		for (int i = 0; i < 3; i++)
			q[i] = o[i] + t * d[i];
		int x = (axis + 1) % 3, y = (axis + 2) % 3;
		V bary{};
		for (int i = 0; i < 3; i++) {
			auto& a = p[(i + 1) % 3];
			auto& b = p[(i + 2) % 3];
			bary[i] = ((a[x] - q[x]) * (b[y] - q[y]) - (a[y] - q[y]) * (b[x] - q[x])) / n[axis];
		}
		if (*std::min_element(bary.begin(), bary.end()) < 0)
			continue;
		for (int sign : {1, -1}) {
			if (sign * t < 0 || (sign < 0 && opts.direction == Direction::Positive) || (sign > 0 && opts.direction == Direction::Negative))
				continue;
			if ((opts.side == Side::Front && sign * den >= 0) || (opts.side == Side::Back && sign * den <= 0))
				continue;
			if (result && travel == closest && sign <= result->sign)
				continue;
			Hit h{f, sign, double(travel), {}, {}, {}};
			for (int i = 0; i < 3; i++) {
				h.point[i] = float(q[i]);
				h.bary[i] = double(bary[i]);
				h.normal[i] = float(n[i] / std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]));
			}
			result = h;
			closest = travel;
		}
	}
	return result;
}

void Compare(const std::optional<Hit>& h, const std::optional<Hit>& ref) {
	REQUIRE(h.has_value() == ref.has_value());
	if (!h)
		return;
	REQUIRE(h->facet == ref->facet);
	REQUIRE(h->sign == ref->sign);
	REQUIRE(std::abs(h->distance - ref->distance) <= 1e-8 * std::max(1., ref->distance));
	REQUIRE(h->point.DistanceTo(ref->point) <= 1e-5f);
	REQUIRE(h->normal.DistanceTo(ref->normal) <= 1e-6f);
	for (int i = 0; i < 3; i++)
		REQUIRE(std::abs(h->bary[i] - ref->bary[i]) <= 1e-7);
}
} // namespace

TEST_CASE("Bounded rays inspect every facet and retain legacy picking", "[ray]") {
	Points v = {{-1, -1, 2}, {0, 1, 2}, {1, -1, 2}, {-1, -1, 1}, {0, 1, 1}, {1, -1, 1}};
	Faces f = {{0, 1, 2}, {3, 4, 5}};
	Vector3 o{}, d{0, 0, 1};
	AABBTree legacy(v.data(), f.data(), 2, 100, 2);
	std::vector<IntersectResult> old;
	REQUIRE(legacy.IntersectRay(o, d, &old));
	REQUIRE(old.size() == 1);
	REQUIRE(old[0].HitFacet == 0);
	for (int order = 0; order < 2; order++) {
		for (unsigned leaf : {1u, 2u}) {
			AABBTree tree(v.data(), f.data(), 2, 100, leaf);
			for (auto side : {Side::Front, Side::Back, Side::TwoSided}) {
				for (auto dir : {Direction::Positive, Direction::Negative, Direction::Both}) {
					for (float z : {0.f, 1.f, 1.25f, 1.5f, std::nextafter(1.f, 0.f), std::nextafter(1.f, 2.f)}) {
						for (double limit : {0., std::nextafter(1., 0.), 1., std::nextafter(1., 2.), 3.}) {
							Options opt{dir, side, 0, limit};
							Vector3 start{0, 0, z};
							Compare(tree.NearestRayHit(start, d, opt), Exhaustive(v, f, start, d, opt));
						}
					}
				}
			}
			for (double low : {0., 1e-12, 1., std::nextafter(1., 2.)}) {
				Options opt{Direction::Both, Side::TwoSided, low, 2};
				for (float z : {0.f, 1.f})
					Compare(tree.NearestRayHit({0, 0, z}, d, opt), Exhaustive(v, f, {0, 0, z}, d, opt));
			}
		}
		std::swap(f[0], f[1]);
	}
	std::swap(f[1].p1, f[1].p2);
	Faces duplicate = {{0, 0, 1}, {3, 4, 5}, {3, 4, 5}};
	for (auto* faces : {&f, &duplicate}) {
		AABBTree tree(v.data(), faces->data(), uint32_t(faces->size()), 100, 3);
		for (auto side : {Side::Front, Side::Back, Side::TwoSided}) {
			Options opt{Direction::Positive, side};
			Compare(tree.NearestRayHit(o, d, opt), Exhaustive(v, *faces, o, d, opt));
		}
	}
}

TEST_CASE("Closed edges, boundary starts and invalid rays", "[ray]") {
	Points v = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}};
	Faces f = {{0, 1, 2}, {0, 2, 3}};
	for (unsigned count : {1u, 2u}) {
		AABBTree tree(v.data(), f.data(), count, 100, 2);
		Faces subset(f.begin(), f.begin() + count);
		for (Vector3 o : Points{{0, 0, 1}, {1, 1, 1}, {.5f, .5f, 1}, {.5f, 0, 1}, {0, .5f, 1}, {.5f, .5f, 0}, {.5f, .5f, -1e-12f}, {.5f, .5f, 1e-12f}}) {
			for (Vector3 d : Points{{0, 0, -2}, {1, 0, 0}, {1, 1, -2}})
				Compare(tree.NearestRayHit(o, d, {}), Exhaustive(v, subset, o, d, {}));
		}
		Vector3 d{0, 0, 1};
		REQUIRE_FALSE(tree.NearestRayHit({}, {}, {}));
		for (float bad : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
			REQUIRE_FALSE(tree.NearestRayHit({bad, 0, 0}, d, {}));
			REQUIRE_FALSE(tree.NearestRayHit({}, {0, bad, 1}, {}));
			Options opt;
			opt.minDistance = bad;
			REQUIRE_FALSE(tree.NearestRayHit({}, d, opt));
			opt.minDistance = 0;
			opt.maxDistance = bad;
			REQUIRE_FALSE(tree.NearestRayHit({}, d, opt));
		}
		REQUIRE_FALSE(tree.NearestRayHit({}, d, {Direction::Both, Side::Front, 2, 1}));
		REQUIRE_FALSE(tree.NearestRayHit({}, d, {Direction::Positive, Side::Front, -1, 1}));
	}
}

TEST_CASE("Oblique ray on the closed diagonal survives FMA contraction", "[ray]") {
	Points v = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}};
	Faces f = {{0, 1, 2}};
	const float z = 1e-12f;
	Vector3 o{.5f, .5f, z}, d{1, 1, -2};
	for (unsigned leaf : {2u, 1u}) {
		CAPTURE(leaf);
		AABBTree tree(v.data(), f.data(), 1, 100, leaf);
		auto h = tree.NearestRayHit(o, d, {});
		Compare(h, Exhaustive(v, f, o, d, {}));
		REQUIRE(h);
		REQUIRE(h->bary[1] == 0);
		REQUIRE(std::abs(h->distance / (z * std::sqrt(6.) / 2) - 1) < 1e-15);
		REQUIRE_FALSE(tree.NearestRayHit({.5f, std::nextafter(.5f, 1.f), z}, d, {}));
		REQUIRE_FALSE(tree.NearestRayHit({.5f, .5f, -z}, d, {}));
	}
}

TEST_CASE("Empty and tied centroid ranges terminate and refit", "[ray]") {
	Vector3 o{}, d{0, 0, 1};
	REQUIRE_FALSE(AABBTree().NearestRayHit(o, d, {}));
	for (unsigned count : {0u, 1u, 2u, 4096u})
		for (unsigned leaf : {0u, 1u, 8u})
			for (unsigned depth : {0u, 100u}) {
				CAPTURE(count, leaf, depth);
				Points v = {{-1, -1, 2}, {1, -1, 2}, {0, 1, 2}, {0, 1, 2}};
				Faces f(count, Triangle(0, 1, 2));
				if (count > 2) {
					v[3].x = 1e-6f;
					f.back().p3 = 3;
				}
				AABBTree tree(v.data(), f.data(), count, depth, leaf);
				for (float z : {2.f, 5.f, 1.f}) {
					if (z != 2) {
						for (auto& p : v)
							p.z = z;
						tree.Refit();
					}
					auto h = tree.NearestRayHit(o, d, {Direction::Positive, Side::TwoSided, z, z});
					REQUIRE(h.has_value() == (count != 0));
					if (h)
						REQUIRE(h->facet == 0);
					if (count && count >= leaf)
						REQUIRE(tree.Center().z == z);
					else
						REQUIRE_FALSE(tree.IntersectRay(o, d));
				}
			}
}

TEST_CASE("Nearly parallel rays and nonuniform baked geometry", "[ray]") {
	Faces f = {{0, 1, 2}};
	for (float s : {1e-15f, 1.f, 1e15f}) {
		Points v = {{0, 0, 0}, {4 * s, 0, 0}, {0, 2 * s, 0}};
		AABBTree tree(v.data(), f.data(), 1, 100, 1);
		auto h = tree.NearestRayHit({0, s / 2, s * 0x1p-30f}, {1, -0.f, -0x1p-30f}, {});
		REQUIRE(h);
		REQUIRE(h->normal.z == 1);
		REQUIRE(std::abs(h->distance / s - 1) < 1e-14);
		REQUIRE(h->bary[1] == .25);
		REQUIRE(h->bary[2] == .25);
	}
}

TEST_CASE("Equal hits across leaves use sign then original index", "[ray]") {
	Points v = {{-1, -1, -1}, {0, 1, -1}, {1, -1, -1}, {-1, -1, 1}, {0, 1, 1}, {1, -1, 1}};
	Faces f = {{0, 1, 2}, {3, 4, 5}, {3, 4, 5}};
	AABBTree tree(v.data(), f.data(), 3, 100, 1);
	Options opt{Direction::Both, Side::TwoSided, 1, 1};
	auto h = tree.NearestRayHit({}, {0, 0, 7}, opt);
	Compare(h, Exhaustive(v, f, {}, {0, 0, 7}, opt));
	REQUIRE(h);
	REQUIRE(h->facet == 1);
	REQUIRE(h->sign == 1);
	REQUIRE(h->distance == 1);
}

TEST_CASE("Model-space winding and scaled distances", "[ray]") {
	Faces f = {{0, 1, 2}};
	for (float scale : {.01f, 1.f, 100.f})
		for (float mirror : {-1.f, 1.f}) {
			auto model = [&](Vector3 p) { return Vector3{2 + scale * p.z, 3 + mirror * 2 * scale * p.x, 4 + scale * p.y / 2}; };
			Points v = {model({-1, -1, 1}), model({1, -1, 1}), model({0, 1, 1})};
			AABBTree tree(v.data(), f.data(), 1, 100, 1);
			auto o = model({});
			Vector3 d{scale, 0, 0};
			for (auto side : {Side::Front, Side::Back, Side::TwoSided}) {
				Options opt{Direction::Both, side};
				Compare(tree.NearestRayHit(o, d, opt), Exhaustive(v, f, o, d, opt));
			}
			auto h = tree.NearestRayHit(o, d, {});
			REQUIRE(h);
			REQUIRE(std::abs(h->distance - scale) < 1e-5);
			REQUIRE(h->normal.x == mirror);
		}
}

TEST_CASE("Seed 645 differential ray corpus", "[ray]") {
	std::mt19937 rng(645);
	auto point = [&]() {
		auto coord = [&]() { return (int(rng() % 65536) - 32768) / 8192.f; };
		return Vector3{coord(), coord(), coord()};
	};
	Points v;
	Faces f;
	for (uint16_t i = 0; i < 384; i += 3) {
		v.push_back(point());
		v.push_back(point());
		v.push_back(point());
		f.emplace_back(i, i + 1, i + 2);
	}
	AABBTree tree(v.data(), f.data(), uint32_t(f.size()), 100, 2);
	for (int i = 0; i < 10000; i++) {
		CAPTURE(i);
		auto o = point(), d = point();
		Options opt{static_cast<Direction>(i % 3), static_cast<Side>((i / 3) % 3), i % 2 ? .01 : 0., double(1 + i % 9)};
		auto h = tree.NearestRayHit(o, d, opt);
		auto ref = Exhaustive(v, f, o, d, opt);
		if (h) {
			REQUIRE(std::abs(h->normal.length2() - 1) < 1e-6f);
			const auto& tri = f[h->facet];
			for (int axis = 0; axis < 3; axis++) {
				double point = 0;
				for (int j = 0; j < 3; j++)
					point += h->bary[j] * v[tri[j]][axis];
				REQUIRE(std::abs(point - h->point[axis]) < 1e-6);
			}
		}
		Compare(h, ref);
	}
}
