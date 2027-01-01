/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "PluginHeadParts.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace {
constexpr size_t HeaderSize = 24; // Of records and groups
constexpr uint32_t CompressedFlag = 0x00040000;

uint32_t ReadU32(const char* data) {
	uint32_t value = 0;
	std::memcpy(&value, data, sizeof(value));
	return value;
}

uint16_t ReadU16(const char* data) {
	uint16_t value = 0;
	std::memcpy(&value, data, sizeof(value));
	return value;
}

bool IsType(const char* data, const char* type) {
	return std::memcmp(data, type, 4) == 0;
}

std::string ReadText(const char* data, size_t size) {
	return std::string(data, std::find(data, data + size, '\0'));
}

std::string ModelKey(std::string path) {
	std::transform(path.begin(), path.end(), path.begin(), [](unsigned char c) { return c == '/' ? '\\' : static_cast<char>(std::tolower(c)); });
	for (const std::string folder : {"data\\", "meshes\\"})
		if (path.compare(0, folder.size(), folder) == 0)
			path.erase(0, folder.size());
	return path;
}
} // namespace

bool PluginHeadParts::Load(std::istream& stream) {
	parts.clear();
	compressed = 0;

	// The file's own record, then one group per type of record
	char header[HeaderSize];
	if (!stream.read(header, HeaderSize) || !IsType(header, "TES4"))
		return false;
	stream.seekg(ReadU32(header + 4), std::ios::cur);

	while (stream.read(header, HeaderSize)) {
		const uint32_t size = ReadU32(header + 4);
		if (!IsType(header, "GRUP") || size < HeaderSize)
			return false;
		if (!IsType(header + 8, "HDPT")) {
			stream.seekg(size - HeaderSize, std::ios::cur);
			continue;
		}

		std::string group(size - HeaderSize, '\0');
		if (!stream.read(group.data(), static_cast<std::streamsize>(group.size())))
			return false;
		for (size_t at = 0; at + HeaderSize <= group.size();) {
			const char* record = group.data() + at;
			const size_t dataSize = ReadU32(record + 4);
			if (dataSize > group.size() - at - HeaderSize)
				return false;
			at += HeaderSize + dataSize;
			if (!IsType(record, "HDPT"))
				continue;
			if (ReadU32(record + 8) & CompressedFlag) {
				compressed++;
				continue;
			}

			Part part;
			part.formId = ReadU32(record + 12);
			const char* data = record + HeaderSize;
			size_t longSize = 0; // XXXX holds the size of the next field when it doesn't fit into 16 bits
			for (size_t field = 0; field + 6 <= dataSize;) {
				const char* type = data + field;
				const size_t fieldSize = longSize ? longSize : ReadU16(type + 4);
				longSize = 0;
				field += 6;
				if (fieldSize > dataSize - field)
					return false;
				const char* value = data + field;
				field += fieldSize;
				if (IsType(type, "XXXX") && fieldSize >= 4)
					longSize = ReadU32(value);
				else if (IsType(type, "EDID"))
					part.editorId = ReadText(value, fieldSize);
				else if (IsType(type, "MODL"))
					part.model = ReadText(value, fieldSize);
				else if (IsType(type, "HNAM") && fieldSize >= 4)
					part.extraParts.push_back(ReadU32(value));
			}
			parts.push_back(std::move(part));
		}
	}
	return stream.eof();
}

const PluginHeadParts::Part* PluginHeadParts::Find(uint32_t formId) const {
	auto it = std::find_if(parts.begin(), parts.end(), [formId](const Part& p) { return p.formId == formId; });
	return it != parts.end() ? &*it : nullptr;
}

std::vector<const PluginHeadParts::Part*> PluginHeadParts::WithModel(const std::string& model) const {
	const std::string key = ModelKey(model);
	std::vector<const Part*> found;
	for (auto& part : parts)
		if (!part.model.empty() && ModelKey(part.model) == key)
			found.push_back(&part);
	return found;
}
