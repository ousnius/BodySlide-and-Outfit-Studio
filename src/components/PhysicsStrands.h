/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include <Object3d.hpp>

#include <functional>
#include <string>
#include <utility>
#include <vector>

// Bone chains for hair made of strands (locks and cards that are separate pieces of the mesh): each strand follows one
// chain, picked by where it hangs, and how far down the chain a vertex is depends only on where it is. So nothing is
// pulled apart sideways, and layers of hair at the same place move the same.
namespace PhysicsStrands {

// A connected piece of the mesh, or the part of one that hangs below a height
struct Strand {
	std::vector<int> vertices;
	int piece = -1;		  // The whole piece it belongs to
	nifly::Vector3 tip;	  // Middle of its lowest 30%
	nifly::Vector3 mean;
	nifly::Vector3 low;	  // Bounds
	nifly::Vector3 high;
	float top = 0.0f;	  // Height where its whole piece starts
	bool attached = false; // Its whole piece starts on the head
	// How far its vertices are from the head on average, and those of its lowest third. Hair combed over the head stays
	// close all the way, hair that hangs doesn't. Negative without a head.
	float headDistance = -1.0f;
	float tipHeadDistance = -1.0f;
};

struct Mesh {
	std::vector<nifly::Vector3> verts;
	// Edges of the triangles and links between copies of a vertex along split seams
	std::vector<std::pair<int, int>> edges;
	std::vector<int> piece; // Per vertex
	std::vector<Strand> strands; // Whole pieces, largest first
	std::vector<Strand> hanging; // What hangs below the cut, largest first
};

// Finds the strands. headDistance is the distance of each vertex to the surface of the head, FLT_MAX where it is far
// away, or empty without a head. Vertices below cut belong to the hanging parts.
Mesh FindStrands(const std::vector<nifly::Vector3>& verts, const std::vector<std::pair<int, int>>& edges, const std::vector<float>& headDistance, float cut);

struct Chain {
	std::string name;
	// Which strands follow the chain: whole pieces (ponytails, braids, buns) and hanging parts (loose hair, whose upper
	// part stays on the head), by index
	std::vector<int> strands;
	std::vector<int> hanging;
	// Height of the first joint that moves. The chain follows the vertices of its strands, so with hanging parts it starts
	// at most one slice (1.5) above the cut.
	float start = 0.0f;
	// Joints that move; 0 for one about every jointSpacing
	int joints = 0;
	float jointSpacing = 5.3f;
	// Where the chain runs at its start, e.g. from the tie of a ponytail over its bend. Below, it follows the middle of
	// its strands. Empty to follow them from the start height on.
	std::vector<nifly::Vector3> path;
	// How much the distance from the chain sideways counts when the nearest point of it is looked up, against the
	// height: near 0 for hair hanging down, up to 1 for a braid that lies around the head
	float sideways = 0.12f;
	// How the chain takes over from the head, in joint spacings: from blendAbove above the first joint to blendBelow
	// below it
	float blendAbove = 0.5f;
	float blendBelow = 1.5f;
	// Strands that start on the head keep their roots there, over this length. 0 for off. For hanging parts and whole
	// pieces.
	float rootLength = 4.0f;
	float strandRootLength = 0.0f;
	// Hair combed into a tail, among the whole pieces: pieces that start above fadeTop follow the chain up to fadeInner
	// away from it, and less and less up to fadeOuter. fadeOuter 0 for off.
	float fadeInner = 0.0f;
	float fadeOuter = 0.0f;
	float fadeTop = 0.0f;
	// The roots of a tail stay on the head inside its tie: no weight closer than holdInner to holdCenter, all of it from
	// holdOuter on. holdOuter 0 for off.
	nifly::Vector3 holdCenter;
	float holdInner = 0.0f;
	float holdOuter = 0.0f;
	// The chain runs along the median of its strands, so a few stray ones don't pull it aside, instead of their middle
	bool median = true;
	// Moves the strands away from the body until they are this far outside it, by at most maxPush. 0 for off.
	float clearance = 0.0f;
	float maxPush = 1.5f;
};

// Signed distances of points to the surface of the body, negative inside, and the direction out of it there
using BodyDistance = std::function<void(const std::vector<nifly::Vector3>& points, std::vector<float>& distances, std::vector<nifly::Vector3>& outward)>;

struct VertexWeights {
	// Share of the head, or what else the vertex had
	float keep = 1.0f;
	// Chain bone and weight
	std::vector<std::pair<int, float>> bones;
};

struct RiggedChain {
	// Positions of the bones: [0] hangs on the head and doesn't move, the others are the joints from the first to the
	// tip. The tip has little weight, it gives the last link its mass and direction.
	std::vector<nifly::Vector3> bones;
	// The joints before the strands were moved off the body
	std::vector<nifly::Vector3> joints;
	size_t vertexCount = 0;
	float length = 0.0f;
	float moved = 0.0f; // Most a joint was moved off the body
	// Number of its first bone in VertexWeights::bones
	int firstBone = 0;
};

struct Rig {
	// As many as the chains given. A chain whose strands have too few vertices has no bones.
	std::vector<RiggedChain> chains;
	std::vector<int> chain; // Per vertex: the chain of its strand, -1 for none
	std::vector<VertexWeights> weights;
	// Per vertex: how far it was moved off the body
	std::vector<nifly::Vector3> offsets;
};

// Makes the joints and weights of the chains. Each strand goes to the first chain that has it, whole pieces before
// hanging parts. Weights change gradually from vertex to vertex, with at most maxInfluences bones.
Rig MakeRig(const Mesh& mesh, std::vector<Chain> chains, const BodyDistance& body = {}, int maxInfluences = 4);

// Chains for loose hair: front left, front right and back, as far as hair hangs there. start is the height of the first
// joints (the back's is one unit higher), origin the head bone, which front and back are judged from. Hair that ends
// above minTip stays with the head.
std::vector<Chain> PlanLooseHair(const Mesh& mesh, const std::vector<float>& headDistance, const nifly::Vector3& origin, float start, float minTip);

// Whole strands that hang below a height, although their chain doesn't move them: movingShare is how much of each
// vertex's weight is on bones the physics moves. Returns their indices.
std::vector<int> StrandsLeftBehind(const Mesh& mesh, const std::vector<float>& movingShare, float below);

// Settings that suit a chain of the given length with this many moving joints, in the units of an SMP physics XML
struct Settings {
	float mass = 0.3f;
	float inertia = 10.0f;
	float linearDamping = 0.4f;
	float angularDamping = 0.6f;
	// Largest angles per joint in radians, both ways: swing around X and Y, twist around Z
	float swingX = 0.5f;
	float swingY = 0.44f;
	float twist = 0.15f;
};

// Long chains get more mass and damping and tighter joints, or they look too light and their ends flip over
Settings SuggestSettings(float length, int joints);

} // namespace PhysicsStrands
