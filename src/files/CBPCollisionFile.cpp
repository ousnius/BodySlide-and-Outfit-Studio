/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "CBPCollisionFile.h"

#include "utils/PlatformUtil.h"
#include "utils/StringStuff.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iterator>
#include <locale>
#include <sstream>

using namespace nifly;

namespace CBPC {
namespace {
	// The helpers below do what CBPC's own (CBPC/Utility.hpp) do, so a line splits the same way here
	// as in the game.

	bool IsSpace(char c) {
		return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
	}

	std::string Trim(const std::string& s) {
		size_t start = 0;
		size_t end = s.size();
		while (start < end && IsSpace(s[start]))
			++start;
		while (end > start && IsSpace(s[end - 1]))
			--end;
		return s.substr(start, end - start);
	}

	// Always has the part after the last delimiter, even when it's empty
	std::vector<std::string> SplitString(const std::string& s, const std::string& delimiter) {
		std::vector<std::string> tokens;
		size_t start = 0;
		size_t end = 0;
		while ((end = s.find(delimiter, start)) != std::string::npos) {
			tokens.push_back(Trim(s.substr(start, end - start)));
			start = end + delimiter.size();
		}

		tokens.push_back(Trim(s.substr(start)));
		return tokens;
	}

	// Splits at any of the delimiters and drops empty tokens
	std::vector<std::string> SplitMultiNonEmpty(const std::string& s, const std::string& delimiters) {
		std::vector<std::string> tokens;
		const std::string str = Trim(s);

		size_t prev = 0;
		size_t pos = 0;
		while ((pos = str.find_first_of(delimiters, prev)) != std::string::npos) {
			if (pos > prev) {
				std::string token = Trim(str.substr(prev, pos - prev));
				if (!token.empty())
					tokens.push_back(std::move(token));
			}
			prev = pos + 1;
		}

		if (prev < str.size()) {
			std::string token = Trim(str.substr(prev));
			if (!token.empty())
				tokens.push_back(std::move(token));
		}

		return tokens;
	}

	void SkipComments(std::string& s) {
		const size_t pos = s.find('#');
		if (pos != std::string::npos)
			s.erase(pos);
	}

	// The node name of a section header: the header without its outer brackets
	std::string SectionNodeName(const std::string& section) {
		if (section.size() >= 2 && section.front() == '[' && section.back() == ']')
			return section.substr(1, section.size() - 2);

		return section;
	}

	// strtof, but independent of the locale the application runs in: CBPC reads the files with a
	// decimal point. Like strtof it reads as much of a number as there is, and gives 0 for none.
	float ReadFloat(const std::string& text) {
		size_t start = 0;
		while (start < text.size() && IsSpace(text[start]))
			++start;
		if (start < text.size() && text[start] == '+')
			++start;

		float value = 0.0f;
		auto result = std::from_chars(text.data() + start, text.data() + text.size(), value);
		if (result.ec != std::errc())
			return 0.0f;

		return value;
	}

	bool Contains(const std::vector<std::string>& names, const std::string& name) {
		return std::find(names.begin(), names.end(), name) != names.end();
	}
}

Vector3 ShapePoint::OffsetAt(float weight) const {
	return offset[0] + (offset[1] - offset[0]) * (weight * 0.01f);
}

float ShapePoint::RadiusAt(float weight) const {
	return radius[0] + (radius[1] - radius[0]) * (weight * 0.01f);
}

CollisionFile::Kind CollisionFile::KindFromFileName(const std::string& fileName) {
	const size_t sep = fileName.find_last_of("\\/");
	const std::string baseName = ToLower(sep == std::string::npos ? fileName : fileName.substr(sep + 1));
	return baseName == "cbpcollisionconfig.txt" ? Kind::General : Kind::Specific;
}

void CollisionFile::Clear() {
	fileName.clear();
	kind = Kind::General;
	lines.clear();
	crlf = false;
	finalNewline = true;
	modified = false;
	structureChanged = false;
	nodes.clear();
	affectedNodeNames.clear();
	colliderNodeNames.clear();
	playerNodeNames.clear();
	warnings.clear();
	bellyBulge = 2.0f;
}

bool CollisionFile::Load(const std::string& inFileName, std::string* errorOut) {
	std::fstream file;
	PlatformUtil::OpenFileStream(file, inFileName, std::ios::in | std::ios::binary);
	if (!file.is_open()) {
		if (errorOut)
			*errorOut = "The file could not be opened.";
		return false;
	}

	Parse(file, KindFromFileName(inFileName));
	fileName = inFileName;
	return true;
}

void CollisionFile::RefreshModified() {
	modified = structureChanged;
	for (auto& node : nodes)
		for (auto& shape : node.shapes)
			if (shape.edited)
				modified = true;
}

std::string CollisionFile::FormatNumber(float value) {
	// Three decimals are finer than anyone tunes a collision shape by, and keep the slider steps
	// from writing long fractions
	float rounded = std::round(value * 1000.0f) / 1000.0f;
	if (rounded == 0.0f)
		rounded = 0.0f; // no "-0"

	char buffer[32];
	auto result = std::to_chars(buffer, buffer + sizeof(buffer), rounded);
	return std::string(buffer, result.ptr);
}

std::string CollisionFile::FormatShape(const CollisionShape& shape) {
	auto formatPoint = [](const ShapePoint& point, int w) {
		return FormatNumber(point.offset[w].x) + "," + FormatNumber(point.offset[w].y) + "," + FormatNumber(point.offset[w].z) + ","
			   + FormatNumber(point.radius[w]);
	};

	auto formatWeight = [&](int w) {
		std::string text = formatPoint(shape.points[0], w);
		if (shape.capsule)
			text += " & " + formatPoint(shape.points[1], w);
		return text;
	};

	const std::string low = formatWeight(0);
	const std::string high = formatWeight(1);
	if (!shape.hasHighWeight && low == high)
		return low;

	return low + " | " + high;
}

std::string CollisionFile::ToText() const {
	std::vector<std::string> outLines = lines;

	for (auto& node : nodes) {
		for (auto& shape : node.shapes) {
			if (!shape.edited || shape.line >= outLines.size())
				continue;

			const std::string& raw = outLines[shape.line];

			// The indentation and comment of the line stay as they were
			size_t indent = 0;
			while (indent < raw.size() && IsSpace(raw[indent]))
				++indent;

			std::string comment;
			std::string gap;
			const size_t commentPos = raw.find('#');
			if (commentPos != std::string::npos) {
				comment = raw.substr(commentPos);

				size_t gapStart = commentPos;
				while (gapStart > indent && IsSpace(raw[gapStart - 1]))
					--gapStart;

				gap = raw.substr(gapStart, commentPos - gapStart);
				if (gap.empty())
					gap = " ";
			}

			outLines[shape.line] = raw.substr(0, indent) + FormatShape(shape) + gap + comment;
		}
	}

	const char* newline = crlf ? "\r\n" : "\n";

	std::string text;
	for (size_t i = 0; i < outLines.size(); i++) {
		text += outLines[i];
		if (i + 1 < outLines.size() || finalNewline)
			text += newline;
	}

	return text;
}

bool CollisionFile::Save(const std::string& outFileName, std::string* errorOut) {
	const std::string text = ToText();

	std::fstream file;
	PlatformUtil::OpenFileStream(file, outFileName, std::ios::out | std::ios::binary | std::ios::trunc);
	if (!file.is_open()) {
		if (errorOut)
			*errorOut = "The file could not be opened for writing.";
		return false;
	}

	file.write(text.data(), static_cast<std::streamsize>(text.size()));
	file.close();
	if (file.fail()) {
		if (errorOut)
			*errorOut = "The file could not be written.";
		return false;
	}

	// What was written is the file now
	for (auto& node : nodes) {
		for (auto& shape : node.shapes) {
			if (!shape.edited || shape.line >= lines.size())
				continue;

			shape.edited = false;
			shape.hasHighWeight = FormatShape(shape).find('|') != std::string::npos;
		}
	}

	std::istringstream written(text);
	std::string line;
	for (size_t i = 0; i < lines.size() && std::getline(written, line); i++) {
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		lines[i] = line;
	}

	fileName = outFileName;
	modified = false;
	structureChanged = false;
	return true;
}

std::vector<std::string> CollisionFile::CurrentLines() const {
	const std::string text = ToText();
	std::vector<std::string> result;
	size_t start = 0;
	while (start < text.size()) {
		size_t end = text.find('\n', start);
		if (end == std::string::npos)
			end = text.size();
		std::string line = text.substr(start, end - start);
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		result.push_back(std::move(line));
		start = end + 1;
	}
	return result;
}

void CollisionFile::Reparse(const std::vector<std::string>& newLines) {
	const std::string keepName = fileName;
	const Kind keepKind = kind;
	const bool keepCrlf = crlf;
	const bool keepFinalNewline = finalNewline;

	const char* newline = keepCrlf ? "\r\n" : "\n";
	std::string text;
	for (size_t i = 0; i < newLines.size(); i++) {
		text += newLines[i];
		if (i + 1 < newLines.size() || keepFinalNewline)
			text += newline;
	}

	std::istringstream in(text);
	Parse(in, keepKind);
	fileName = keepName;
	crlf = keepCrlf;
	structureChanged = true;
	modified = true;
}

namespace {
	// Where the sections of a collision file are, as CBPC reads its headers: the line of each header and the last line
	// in it with something on it
	struct SectionSpan {
		std::string name;
		size_t header = 0;
		size_t last = 0;
	};

	std::vector<SectionSpan> ScanSections(const std::vector<std::string>& fileLines) {
		std::vector<SectionSpan> spans;
		for (size_t i = 0; i < fileLines.size(); i++) {
			std::string line = fileLines[i];
			SkipComments(line);
			line = Trim(line);
			if (line.empty())
				continue;

			if (line.front() == '[') {
				const auto parts = SplitString(line, ":");
				SectionSpan span;
				span.name = parts.size() > 1 ? parts[0] : line;
				span.header = i;
				span.last = i;
				spans.push_back(span);
			}
			else if (!spans.empty()) {
				spans.back().last = i;
			}
		}
		return spans;
	}
}

int CollisionFile::AddShape(const std::string& nodeName, const CollisionShape& shape, uint8_t roles, float scaleWeight, const std::string& affectedEntry) {
	if (nodeName.empty())
		return -1;

	std::vector<std::string> fileLines = CurrentLines();

	// The node lists first, so the shape below them counts
	auto listNode = [&](const char* listName, const std::vector<std::string>& listed, const std::string& entry) {
		if (Contains(listed, nodeName))
			return;

		const auto spans = ScanSections(fileLines);
		for (auto& span : spans) {
			if (span.name == listName) {
				fileLines.insert(fileLines.begin() + static_cast<std::ptrdiff_t>(span.last + 1), entry);
				return;
			}
		}

		// No such list yet: it goes before the first node's section, or at the end
		size_t at = fileLines.size();
		for (auto& span : spans) {
			if (span.name != "[Options]" && span.name != "[ExtraOptions]" && span.name != "[AffectedNodes]" && span.name != "[ColliderNodes]"
				&& span.name != "[PlayerNodes]") {
				at = span.header;
				break;
			}
		}
		fileLines.insert(fileLines.begin() + static_cast<std::ptrdiff_t>(at), {std::string(listName), entry, std::string()});
	};

	if (roles & RoleAffected)
		listNode("[AffectedNodes]", affectedNodeNames, affectedEntry.empty() ? nodeName : affectedEntry);
	if (roles & RoleCollider)
		listNode("[ColliderNodes]", colliderNodeNames, nodeName);

	const std::string shapeText = FormatShape(shape);
	const std::string header = "[" + nodeName + "]";

	bool inserted = false;
	const auto spans = ScanSections(fileLines);
	for (auto it = spans.rbegin(); it != spans.rend(); ++it) {
		if (it->name == header) {
			fileLines.insert(fileLines.begin() + static_cast<std::ptrdiff_t>(it->last + 1), shapeText);
			inserted = true;
			break;
		}
	}

	if (!inserted) {
		// A section of its own at the end, with its scale weight said, so the headers before it don't decide it
		while (!fileLines.empty() && Trim(fileLines.back()).empty())
			fileLines.pop_back();
		fileLines.push_back("");
		fileLines.push_back(header + " : " + FormatNumber(std::clamp(scaleWeight, 0.0f, 1.0f)));
		fileLines.push_back(shapeText);
	}

	Reparse(fileLines);

	const CollisionNode* node = FindNode(nodeName);
	if (!node || node->shapes.empty())
		return -1;
	return static_cast<int>(node->shapes.size()) - 1;
}

bool CollisionFile::RemoveShapes(const std::vector<std::pair<size_t, size_t>>& shapes) {
	std::vector<size_t> removeLines;
	for (auto& [nodeIndex, shapeIndex] : shapes) {
		if (nodeIndex >= nodes.size() || shapeIndex >= nodes[nodeIndex].shapes.size())
			continue;
		removeLines.push_back(nodes[nodeIndex].shapes[shapeIndex].line);
	}

	if (removeLines.empty())
		return false;

	std::vector<std::string> fileLines = CurrentLines();
	std::sort(removeLines.begin(), removeLines.end());
	removeLines.erase(std::unique(removeLines.begin(), removeLines.end()), removeLines.end());
	for (auto it = removeLines.rbegin(); it != removeLines.rend(); ++it)
		if (*it < fileLines.size())
			fileLines.erase(fileLines.begin() + static_cast<std::ptrdiff_t>(*it));

	Reparse(fileLines);
	return true;
}

CollisionNode& CollisionFile::GetOrAddNode(const std::string& name) {
	if (CollisionNode* node = FindNode(name))
		return *node;

	CollisionNode node;
	node.name = name;
	nodes.push_back(std::move(node));
	return nodes.back();
}

CollisionNode* CollisionFile::FindNode(const std::string& name) {
	auto it = std::find_if(nodes.begin(), nodes.end(), [&name](const CollisionNode& n) { return n.name == name; });
	return it != nodes.end() ? &*it : nullptr;
}

const CollisionNode* CollisionFile::FindNode(const std::string& name) const {
	auto it = std::find_if(nodes.begin(), nodes.end(), [&name](const CollisionNode& n) { return n.name == name; });
	return it != nodes.end() ? &*it : nullptr;
}

size_t CollisionFile::CountShapes(bool usedOnly) const {
	size_t count = 0;
	for (auto& node : nodes)
		if (!usedOnly || node.roles != RoleNone)
			count += node.shapes.size();

	return count;
}

namespace {
	// CBPC 1.8's ReadCollisionPoint: "x,y,z,r" read as C++ streams read numbers, the radius 0 or more
	bool ReadCollisionPoint(std::istringstream& stream, Vector3& offset, float& radius) {
		float values[4] = {};
		for (int i = 0; i < 4; i++) {
			if (i != 0) {
				char separator = 0;
				if (!(stream >> separator) || separator != ',')
					return false;
			}

			if (!(stream >> values[i]) || !std::isfinite(values[i]))
				return false;
		}

		offset = Vector3(values[0], values[1], values[2]);
		radius = values[3];
		return radius >= 0.0f;
	}
}

// CBPC 1.8's ParseCollisionShape: a line that isn't exactly a sphere or capsule, with or without its weight 100
// values, is left out (older CBPC read whatever numbers it found)
bool CollisionFile::ParseShape(const std::string& text, size_t lineIndex, CollisionShape& outShape) {
	outShape = CollisionShape();
	outShape.line = lineIndex;

	std::istringstream stream(text);
	stream.imbue(std::locale::classic());

	auto fail = [&]() {
		warnings.push_back("Line " + std::to_string(lineIndex + 1) + ": not a sphere 'x,y,z,r' or a capsule 'x,y,z,r & x,y,z,r' (each optionally "
						   "followed by '|' and the weight 100 values, radius 0 or more), so CBPC leaves the line out.");
		return false;
	};

	ShapePoint& p1 = outShape.points[0];
	ShapePoint& p2 = outShape.points[1];
	if (!ReadCollisionPoint(stream, p1.offset[0], p1.radius[0]))
		return fail();

	stream >> std::ws;
	outShape.capsule = stream.peek() == '&';
	if (outShape.capsule) {
		stream.get();
		if (!ReadCollisionPoint(stream, p2.offset[0], p2.radius[0]))
			return fail();
	}

	stream >> std::ws;
	if (stream.peek() == '|') {
		stream.get();
		outShape.hasHighWeight = true;
		if (!ReadCollisionPoint(stream, p1.offset[1], p1.radius[1]))
			return fail();

		if (outShape.capsule) {
			char separator = 0;
			if (!(stream >> separator) || separator != '&' || !ReadCollisionPoint(stream, p2.offset[1], p2.radius[1]))
				return fail();
		}
	}
	else {
		p1.offset[1] = p1.offset[0];
		p1.radius[1] = p1.radius[0];
		p2.offset[1] = p2.offset[0];
		p2.radius[1] = p2.radius[0];
	}

	stream >> std::ws;
	if (!stream.eof())
		return fail();

	return true;
}

void CollisionFile::Parse(std::istream& in, Kind inKind) {
	Clear();
	kind = inKind;

	// Like CBPC, a header without ':' keeps the scale weight of the header before it
	float scaleWeight = kind == Kind::General ? 1.0f : 0.0f;
	std::string currentSetting;
	std::vector<size_t> unlistedShapeLines;

	struct AffectedIgnores {
		std::vector<std::string> any;
		std::vector<std::string> self;
		bool all = false;
	};
	std::vector<std::pair<std::string, AffectedIgnores>> affectedIgnores;

	// Read whole, so the line endings can be written back the way they were
	const std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	finalNewline = content.empty() || content.back() == '\n';

	size_t start = 0;
	while (start < content.size()) {
		size_t end = content.find('\n', start);
		if (end == std::string::npos)
			end = content.size();

		std::string rawLine = content.substr(start, end - start);
		if (!rawLine.empty() && rawLine.back() == '\r') {
			rawLine.pop_back();
			crlf = true;
		}

		lines.push_back(std::move(rawLine));
		start = end + 1;
	}

	for (size_t lineIndex = 0; lineIndex < lines.size(); lineIndex++) {
		std::string line = lines[lineIndex];
		SkipComments(line);
		line = Trim(line);
		if (line.empty())
			continue;

		if (line.front() == '[') {
			const auto parts = SplitString(line, ":");
			if (parts.size() > 1) {
				currentSetting = parts[0];
				scaleWeight = std::clamp(ReadFloat(parts[1]), 0.0f, 1.0f);
			}
			else {
				currentSetting = line;
			}

			if (currentSetting != "[Options]" && currentSetting != "[ExtraOptions]" && currentSetting != "[AffectedNodes]"
				&& currentSetting != "[ColliderNodes]" && currentSetting != "[PlayerNodes]") {
				const std::string nodeName = SectionNodeName(currentSetting);
				if (!nodeName.empty())
					GetOrAddNode(nodeName).headerLines.push_back(lineIndex);
			}
			continue;
		}

		if (currentSetting == "[ExtraOptions]") {
			// "name = value" as CBPC reads it; the preview uses the belly bulge multiplier only to know whether it's off
			const auto parts = SplitString(line, "=");
			if (parts.size() > 1 && parts[0] == "BellyBulge")
				bellyBulge = ReadFloat(parts[1]);
			continue;
		}

		if (currentSetting.empty() || currentSetting == "[Options]")
			continue;

		if (currentSetting == "[AffectedNodes]") {
			// "Node name (collider, @self collider, ...)": the rest lists colliders the node ignores
			const auto parts = SplitMultiNonEmpty(line, ",()");
			if (!parts.empty() && !Contains(affectedNodeNames, parts[0])) {
				affectedNodeNames.push_back(parts[0]);

				// CBPC uses the first line of a node
				AffectedIgnores ignores;
				for (size_t p = 1; p < parts.size(); p++) {
					if (parts[p] == "@")
						ignores.all = true;
					else if (parts[p].front() == '@')
						ignores.self.push_back(parts[p].substr(1));
					else
						ignores.any.push_back(parts[p]);
				}
				affectedIgnores.emplace_back(parts[0], std::move(ignores));
			}
			continue;
		}

		if (currentSetting == "[ColliderNodes]") {
			if (!Contains(colliderNodeNames, line))
				colliderNodeNames.push_back(line);
			continue;
		}

		if (currentSetting == "[PlayerNodes]") {
			if (!Contains(playerNodeNames, line))
				playerNodeNames.push_back(line);
			continue;
		}

		const std::string nodeName = SectionNodeName(currentSetting);
		if (nodeName.empty())
			continue;

		CollisionShape shape;
		if (!ParseShape(line, lineIndex, shape))
			continue;

		CollisionNode& node = GetOrAddNode(nodeName);

		// CBPC only attaches a shape to a node that a node list names above it. The roles are worked
		// out from the complete lists below, so remember the shapes read too early to warn about them.
		if (!Contains(affectedNodeNames, nodeName) && !Contains(colliderNodeNames, nodeName) && !Contains(playerNodeNames, nodeName))
			unlistedShapeLines.push_back(lineIndex);

		node.scaleWeight = scaleWeight;
		node.shapes.push_back(shape);
	}

	for (auto& node : nodes) {
		for (auto& [name, ignores] : affectedIgnores) {
			if (name == node.name) {
				node.ignoredColliders = ignores.any;
				node.ignoredSelfColliders = ignores.self;
				node.ignoreAllSelfColliders = ignores.all;
				break;
			}
		}

		node.roles = RoleNone;
		if (Contains(affectedNodeNames, node.name))
			node.roles |= RoleAffected;
		if (Contains(colliderNodeNames, node.name))
			node.roles |= RoleCollider;
		if (Contains(playerNodeNames, node.name))
			node.roles |= RolePlayer;

		// A node listed only after some of its shapes: CBPC drops those
		if (node.roles == RoleNone)
			continue;

		for (auto& shape : node.shapes)
			if (std::find(unlistedShapeLines.begin(), unlistedShapeLines.end(), shape.line) != unlistedShapeLines.end())
				warnings.push_back("Line " + std::to_string(shape.line + 1) + ": '" + node.name
								   + "' is listed in a node list below this line, so CBPC ignores this shape.");
	}
}

} // namespace CBPC
