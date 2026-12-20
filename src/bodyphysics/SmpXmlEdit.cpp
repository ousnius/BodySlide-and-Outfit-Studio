/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "SmpXmlEdit.h"

#include <cctype>
#include <cstdio>
#include <map>
#include <utility>
#include <vector>

namespace BodyPhysics::SmpXmlEdit {

namespace {
constexpr size_t npos = std::string::npos;

bool IsSpace(char c) {
	return std::isspace(static_cast<unsigned char>(c)) != 0;
}

std::string FormatValue(float value) {
	// Six significant digits: four decimals made 0.00625 into 0.0063, and a small mass into 0
	char buffer[48];
	std::snprintf(buffer, sizeof(buffer), "%.6g", value);
	std::string text = buffer;
	if (text.find_first_of("eE") != std::string::npos) {
		std::snprintf(buffer, sizeof(buffer), "%.10f", value);
		text = buffer;
	}
	if (text.find('.') != std::string::npos)
		text.erase(text.find_last_not_of('0') + 1);
	if (!text.empty() && text.back() == '.')
		text.pop_back();
	if (text == "-0")
		text = "0";
	return text;
}

struct Tag {
	// The '<' and one past the '>'
	size_t start = 0;
	size_t end = 0;
	std::string name;
	bool closing = false;
	bool selfClosing = false;
	// Attribute name -> where its value is in the text: start and length
	std::map<std::string, std::pair<size_t, size_t>> attributes;
};

// The next element tag from pos on, past comments, declarations and text. False at the end of the text.
bool NextTag(const std::string& text, size_t& pos, Tag& tag) {
	while (true) {
		const size_t lt = text.find('<', pos);
		if (lt == npos)
			return false;

		if (text.compare(lt, 4, "<!--") == 0) {
			const size_t end = text.find("-->", lt + 4);
			if (end == npos)
				return false;
			pos = end + 3;
			continue;
		}

		if (text.compare(lt, 2, "<?") == 0 || text.compare(lt, 2, "<!") == 0) {
			const size_t end = text.find('>', lt);
			if (end == npos)
				return false;
			pos = end + 1;
			continue;
		}

		tag = Tag();
		tag.start = lt;

		size_t i = lt + 1;
		if (i < text.size() && text[i] == '/') {
			tag.closing = true;
			i++;
		}

		const size_t nameStart = i;
		while (i < text.size() && !IsSpace(text[i]) && text[i] != '>' && text[i] != '/')
			i++;
		tag.name = text.substr(nameStart, i - nameStart);

		while (true) {
			while (i < text.size() && IsSpace(text[i]))
				i++;
			if (i >= text.size())
				return false;

			if (text[i] == '>') {
				tag.end = i + 1;
				break;
			}

			if (text[i] == '/' && i + 1 < text.size() && text[i + 1] == '>') {
				tag.selfClosing = true;
				tag.end = i + 2;
				break;
			}

			const size_t attrStart = i;
			while (i < text.size() && text[i] != '=' && !IsSpace(text[i]) && text[i] != '>' && text[i] != '/')
				i++;
			const std::string attr = text.substr(attrStart, i - attrStart);

			while (i < text.size() && IsSpace(text[i]))
				i++;

			if (i < text.size() && text[i] == '=') {
				i++;
				while (i < text.size() && IsSpace(text[i]))
					i++;
				if (i < text.size() && (text[i] == '"' || text[i] == '\'')) {
					const char quote = text[i];
					const size_t valueStart = i + 1;
					const size_t valueEnd = text.find(quote, valueStart);
					if (valueEnd == npos)
						return false;
					tag.attributes[attr] = {valueStart, valueEnd - valueStart};
					i = valueEnd + 1;
				}
			}
			else if (attr.empty()) {
				// Something that isn't an attribute; step over it
				i++;
			}
		}

		pos = tag.end;
		return true;
	}
}

std::string AttributeValue(const std::string& text, const Tag& tag, const std::string& name) {
	auto it = tag.attributes.find(name);
	return it == tag.attributes.end() ? std::string() : text.substr(it->second.first, it->second.second);
}

// The first element of the name with the attribute values, from pos on: its opening tag, and its closing tag's
// start and end (npos for a self-closing one)
bool FindElement(const std::string& text,
				 size_t from,
				 size_t to,
				 const std::string& name,
				 const std::vector<std::pair<std::string, std::string>>& attributes,
				 Tag& open,
				 size_t& closeStart,
				 size_t& closeEnd) {
	size_t pos = from;
	Tag tag;
	while (NextTag(text, pos, tag) && tag.start < to) {
		if (tag.closing || tag.name != name)
			continue;

		bool match = true;
		for (auto& [attr, value] : attributes)
			if (AttributeValue(text, tag, attr) != value)
				match = false;
		if (!match)
			continue;

		open = tag;
		if (tag.selfClosing) {
			closeStart = npos;
			closeEnd = npos;
			return true;
		}

		int depth = 1;
		size_t inner = tag.end;
		Tag innerTag;
		while (NextTag(text, inner, innerTag)) {
			if (innerTag.name != name)
				continue;

			if (innerTag.closing) {
				if (--depth == 0) {
					closeStart = innerTag.start;
					closeEnd = innerTag.end;
					return true;
				}
			}
			else if (!innerTag.selfClosing) {
				depth++;
			}
		}
		return false;
	}
	return false;
}

std::string LineIndent(const std::string& text, size_t pos) {
	const size_t lineStart = pos == 0 ? 0 : text.rfind('\n', pos - 1);
	const size_t start = lineStart == npos ? 0 : (pos == 0 ? 0 : lineStart + 1);
	size_t end = start;
	while (end < text.size() && (text[end] == ' ' || text[end] == '\t'))
		end++;
	return text.substr(start, end - start);
}

std::string Newline(const std::string& text) {
	return text.find("\r\n") != npos ? "\r\n" : "\n";
}

// Puts the element text into the parent: before its closing tag, on a line of its own like the parent's other children
void AddChild(std::string& text, const Tag& parent, size_t closeStart, const std::string& element) {
	const std::string nl = Newline(text);
	const std::string parentIndent = LineIndent(text, parent.start);

	// The indentation of the parent's first child, or the parent's and a tab
	std::string childIndent = parentIndent + "\t";
	if (closeStart != npos) {
		size_t pos = parent.end;
		Tag child;
		if (NextTag(text, pos, child) && child.start < closeStart)
			childIndent = LineIndent(text, child.start);
	}

	if (closeStart == npos) {
		// <bone name="X"/> becomes <bone name="X"> ... </bone>
		const size_t slash = parent.end - 2;
		text.replace(slash, 2, ">" + nl + childIndent + element + nl + parentIndent + "</" + parent.name + ">");
		return;
	}

	const size_t lineStart = closeStart == 0 ? 0 : text.rfind('\n', closeStart - 1) + 1;
	bool onlySpace = true;
	for (size_t i = lineStart; i < closeStart; i++)
		if (!IsSpace(text[i]))
			onlySpace = false;

	if (onlySpace && lineStart > parent.end)
		text.insert(lineStart, childIndent + element + nl);
	else
		text.insert(closeStart, nl + childIndent + element + nl + parentIndent);
}

// Writes the value of one key into the element between its tags: a scalar <key>value</key>, or one axis of a vector
// <key x="" y="" z=""/>, adding the child element if it's missing
void SetValue(std::string& text, const Tag& parent, size_t closeStart, const std::string& key, const std::string& scalar, const float* vector, char axis) {
	Tag child;
	size_t childClose = npos;
	size_t childCloseEnd = npos;
	const size_t searchEnd = closeStart == npos ? parent.end : closeStart;
	const std::string name = vector ? key.substr(0, key.size() - 2) : key;
	const bool found = closeStart != npos && FindElement(text, parent.end, searchEnd, name, {}, child, childClose, childCloseEnd);

	if (!vector) {
		if (!found) {
			AddChild(text, parent, closeStart, "<" + name + ">" + scalar + "</" + name + ">");
		}
		else if (childClose == npos) {
			text.replace(child.start, child.end - child.start, "<" + name + ">" + scalar + "</" + name + ">");
		}
		else {
			text.replace(child.end, childClose - child.end, scalar);
		}
		return;
	}

	const std::string axisName(1, axis);
	if (!found) {
		AddChild(text,
				 parent,
				 closeStart,
				 "<" + name + " x=\"" + FormatValue(vector[0]) + "\" y=\"" + FormatValue(vector[1]) + "\" z=\"" + FormatValue(vector[2]) + "\"/>");
		return;
	}

	const float value = vector[axis - 'x'];
	auto attr = child.attributes.find(axisName);
	if (attr != child.attributes.end()) {
		text.replace(attr->second.first, attr->second.second, FormatValue(value));
	}
	else {
		const size_t insertAt = child.selfClosing ? child.end - 2 : child.end - 1;
		text.insert(insertAt, " " + axisName + "=\"" + FormatValue(value) + "\"");
	}
}

bool IsVectorKey(const std::string& key, char& axis) {
	if (key.size() > 2 && key[key.size() - 2] == '.' && (key.back() == 'x' || key.back() == 'y' || key.back() == 'z')) {
		axis = key.back();
		return true;
	}
	return false;
}
}

bool SetBoneValue(std::string& text, const std::string& bone, const std::string& key, const Physics::SmpBoneValues& values) {
	Tag open;
	size_t closeStart = npos;
	size_t closeEnd = npos;
	if (!FindElement(text, 0, text.size(), "bone", {{"name", bone}}, open, closeStart, closeEnd))
		return false;

	const float* value = values.Find(key);
	if (!value)
		return false;

	char axis = 0;
	if (IsVectorKey(key, axis)) {
		const float vector[3] = {values.inertia.x, values.inertia.y, values.inertia.z};
		SetValue(text, open, closeStart, key, std::string(), vector, axis);
	}
	else {
		SetValue(text, open, closeStart, key, FormatValue(*value), nullptr, 0);
	}
	return true;
}

bool SetJointValue(std::string& text, const std::string& bodyA, const std::string& bodyB, const std::string& key, const Physics::SmpJointValues& values) {
	Tag open;
	size_t closeStart = npos;
	size_t closeEnd = npos;
	if (!FindElement(text, 0, text.size(), "generic-constraint", {{"bodyA", bodyA}, {"bodyB", bodyB}}, open, closeStart, closeEnd))
		return false;

	char axis = 0;
	if (!IsVectorKey(key, axis))
		return false;

	const std::string name = key.substr(0, key.size() - 2);
	const float* x = values.Find(name + ".x");
	const float* y = values.Find(name + ".y");
	const float* z = values.Find(name + ".z");
	if (!x || !y || !z)
		return false;

	const float vector[3] = {*x, *y, *z};
	SetValue(text, open, closeStart, key, std::string(), vector, axis);
	return true;
}

} // namespace BodyPhysics::SmpXmlEdit
