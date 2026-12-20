/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "Object3d.hpp"

#include <cstddef>
#include <cstdint>
#include <istream>
#include <string>
#include <utility>
#include <vector>

// Collision spheres and capsules of CBPC (Collision Based Physics Custom), read from its
// CBPCollisionConfig.txt or CBPCollisionConfig_<name>.txt files in SKSE\Plugins.
//
// A shape belongs to the node of the section it's listed in, and CBPC places it at
//   node world position + node world rotation * offset
// with the offset and radius blended between the weight 0 and weight 100 values by the actor's
// weight. The parsing follows CBPC's own (CBPC/config.cpp), quirks included, so the preview shows
// what the game would use.
namespace CBPC {

// One sphere, or one end of a capsule, at weight 0 and at weight 100
struct ShapePoint {
	nifly::Vector3 offset[2];
	float radius[2] = {0.0f, 0.0f};

	// weight goes from 0 to 100, like the actor weight CBPC blends by
	nifly::Vector3 OffsetAt(float weight) const;
	float RadiusAt(float weight) const;
};

struct CollisionShape {
	bool capsule = false;
	// The sphere, or the two ends of the capsule
	ShapePoint points[2];
	// The line of the file it was read from
	size_t line = 0;
	// The line gave weight 100 values after a '|', instead of one set for both weights
	bool hasHighWeight = false;
	// Changed since it was read, so saving writes its line anew
	bool edited = false;
};

enum NodeRole : uint8_t {
	RoleNone = 0,
	// Listed under [AffectedNodes]: moved away by colliders
	RoleAffected = 1,
	// Listed under [ColliderNodes]: pushes affected nodes away
	RoleCollider = 2,
	// Listed under [PlayerNodes]: the VR hands
	RolePlayer = 4,
};

struct CollisionNode {
	// The node name, as the section header names it without the brackets
	std::string name;
	// NodeRole bits. A section of a node that isn't listed in any node list is read but has no
	// role, and CBPC doesn't use its shapes.
	uint8_t roles = RoleNone;
	// How much the node's scale shrinks or grows the shapes, 0 to 1. CBPC keeps the value of the
	// last section header that gave one with ':', so a header without it inherits it.
	float scaleWeight = 1.0f;
	// The header lines of the node's sections
	std::vector<size_t> headerLines;
	std::vector<CollisionShape> shapes;

	// From the node's [AffectedNodes] line "Node (Collider, @Own collider, @)": colliders of any actor
	// it doesn't collide with, colliders of its own actor it doesn't collide with, and whether it
	// ignores all of its own actor's colliders
	std::vector<std::string> ignoredColliders;
	std::vector<std::string> ignoredSelfColliders;
	bool ignoreAllSelfColliders = false;
};

class CollisionFile {
public:
	// CBPCollisionConfig.txt is the general file. The CBPCollisionConfig_<name>.txt files apply
	// by their [Options] conditions, and start from a scale weight of 0 instead of 1.
	enum class Kind { General, Specific };

	// Picks the kind from the file name
	static Kind KindFromFileName(const std::string& fileName);

	bool Load(const std::string& fileName, std::string* errorOut = nullptr);
	void Parse(std::istream& in, Kind kind);
	void Clear();

	// Writes the file as it was read, with the lines of edited shapes written anew. Their comments
	// and indentation stay. Afterwards the file counts as unchanged and has the new name.
	bool Save(const std::string& fileName, std::string* errorOut = nullptr);
	// The file's text with the edited shapes written in
	std::string ToText() const;
	// The values of a shape as CBPC reads them back: "x,y,z,r" for a sphere, "x,y,z,r & x,y,z,r" for
	// a capsule, followed by " | " and the weight 100 values when they differ or the shape had them
	static std::string FormatShape(const CollisionShape& shape);
	static std::string FormatNumber(float value);

	// Some shape was edited, added or removed since the file was read or saved
	bool IsModified() const { return modified; }
	void SetModified() { modified = true; }
	// Modified again only if some shape is still edited or shapes were added or removed, e.g. after one was put back
	void RefreshModified();

	// Adds a shape to the node, as a new line after the node's last one. The node is listed under [AffectedNodes] and
	// [ColliderNodes] for the roles it's given (RoleAffected, RoleCollider) and doesn't have yet. A node the file has
	// no section for gets one at the end of the file, with the scale weight. affectedEntry is the [AffectedNodes] line
	// to list it with, like "Node (Collider, @)", for the colliders it ignores. The file is read again from its new
	// text, so node and shape indices may change. Returns the new shape's index in its node, -1 if it failed.
	int AddShape(const std::string& nodeName, const CollisionShape& shape, uint8_t roles, float scaleWeight = 1.0f, const std::string& affectedEntry = {});
	// Takes the lines of the shapes out of the file, given as (node index, shape index), and reads it again
	bool RemoveShapes(const std::vector<std::pair<size_t, size_t>>& shapes);
	bool RemoveShape(size_t nodeIndex, size_t shapeIndex) { return RemoveShapes({{nodeIndex, shapeIndex}}); }

	const std::string& GetFileName() const { return fileName; }
	Kind GetKind() const { return kind; }

	const std::vector<CollisionNode>& GetNodes() const { return nodes; }
	std::vector<CollisionNode>& GetNodes() { return nodes; }
	CollisionNode* FindNode(const std::string& name);
	const CollisionNode* FindNode(const std::string& name) const;

	// The node lists, in the order the file gives them
	const std::vector<std::string>& GetAffectedNodeNames() const { return affectedNodeNames; }
	const std::vector<std::string>& GetColliderNodeNames() const { return colliderNodeNames; }

	// The file as it was read, line by line, so it can be written back with only the changed
	// shapes rewritten
	const std::vector<std::string>& GetLines() const { return lines; }

	// Lines CBPC would skip or misread, for the log
	const std::vector<std::string>& GetWarnings() const { return warnings; }

	// [ExtraOptions] BellyBulge, 2 when the file doesn't set it. At 0 or less CBPC doesn't bulge the belly.
	float GetBellyBulge() const { return bellyBulge; }

	size_t CountShapes(bool usedOnly) const;

private:
	std::string fileName;
	Kind kind = Kind::General;
	std::vector<std::string> lines;
	// How the file ended its lines, kept when it's written back
	bool crlf = false;
	bool finalNewline = true;
	bool modified = false;
	// Shapes were added or removed since the file was read or saved
	bool structureChanged = false;

public:
	// Shapes were added or deleted since the file was read or saved: its lines were written anew from the shapes
	bool IsStructureChanged() const { return structureChanged; }

private:
	std::vector<CollisionNode> nodes;
	std::vector<std::string> affectedNodeNames;
	std::vector<std::string> colliderNodeNames;
	std::vector<std::string> playerNodeNames;
	std::vector<std::string> warnings;
	float bellyBulge = 2.0f;

	CollisionNode& GetOrAddNode(const std::string& name);
	bool ParseShape(const std::string& text, size_t lineIndex, CollisionShape& outShape);
	// The file's lines with the edited shapes written in
	std::vector<std::string> CurrentLines() const;
	// Reads the file again from changed lines, keeping its name and kind, as changed
	void Reparse(const std::vector<std::string>& newLines);
};

} // namespace CBPC
