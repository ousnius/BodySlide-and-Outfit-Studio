/*
BodySlide and Outfit Studio
See the included LICENSE file
*/
#pragma once

#include "MeshAnalysis.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace MeshAnalysis {
// Settings of a Slider Transfer, saved as a .stanchors JSON file. Anchors are vertex numbers of the
// source shape, so they are only reused when the source still has the same indexed topology.
struct TransferPreset {
	static constexpr int Version = 1;
	static constexpr size_t MaxFileSize = 1024 * 1024;

	std::string source;
	bool reference = false;
	int mode = 0;
	bool allowScale = false;
	bool replace = false;
	std::set<std::string> sliders;
	uint64_t topology = 0;
	std::vector<int> anchors;

	// Throws nlohmann::json::exception for names that aren't valid UTF-8.
	std::string Encode() const {
		nlohmann::json j{{"version", Version},
						 {"source", source},
						 {"reference", reference},
						 {"mode", mode},
						 {"allowScale", allowScale},
						 {"replace", replace},
						 {"sliders", sliders},
						 {"topology", std::to_string(topology)},
						 {"anchors", anchors}};
		return j.dump(1, '\t');
	}

	static std::optional<TransferPreset> Decode(const std::string& data) {
		if (data.size() > MaxFileSize)
			return {};
		auto j = nlohmann::json::parse(data, nullptr, false);
		if (!j.is_object())
			return {};

		auto value = [&](const char* key) -> const nlohmann::json& {
			static const nlohmann::json missing;
			auto it = j.find(key);
			return it != j.end() ? *it : missing;
		};
		const auto& version = value("version");
		const auto& source = value("source");
		const auto& reference = value("reference");
		const auto& mode = value("mode");
		const auto& allowScale = value("allowScale");
		const auto& replace = value("replace");
		const auto& sliders = value("sliders");
		const auto& topology = value("topology");
		const auto& anchors = value("anchors");
		if (!version.is_number_integer() || version.get<int>() != Version || !source.is_string() || !reference.is_boolean() || !mode.is_number_integer()
			|| !allowScale.is_boolean() || !replace.is_boolean() || !sliders.is_array() || !topology.is_string() || !anchors.is_array())
			return {};

		TransferPreset p;
		p.source = source.get<std::string>();
		p.reference = reference.get<bool>();
		p.mode = mode.get<int>();
		p.allowScale = p.mode != 0 && allowScale.get<bool>();
		p.replace = replace.get<bool>();
		// Masters only offer Move and Copy, references also the centroid fit.
		if (p.source.empty() || p.mode < 0 || p.mode > (p.reference ? 2 : 1))
			return {};

		const auto& digits = topology.get_ref<const std::string&>();
		if (digits.empty() || digits.size() > 20 || digits.find_first_not_of("0123456789") != std::string::npos)
			return {};
		try {
			p.topology = std::stoull(digits);
		}
		catch (const std::exception&) {
			return {};
		}

		for (const auto& name : sliders) {
			if (!name.is_string())
				return {};
			p.sliders.insert(name.get<std::string>());
		}

		if (anchors.empty() || anchors.size() > 2)
			return {};
		for (const auto& id : anchors) {
			if (!id.is_number_integer() || id.get<int64_t>() < 0 || id.get<int64_t>() > 0xFFFF)
				return {};
			p.anchors.push_back(id.get<int>());
		}
		if (p.anchors.size() == 2 && p.anchors[0] == p.anchors[1])
			return {};
		return p;
	}

	// The anchors if the shape still has the topology the preset was saved with, otherwise none.
	std::vector<int> AnchorsFor(size_t vertexCount, const std::vector<nifly::Triangle>& triangles) const {
		if (topology != TransferTopology(vertexCount, triangles))
			return {};
		for (int id : anchors)
			if (static_cast<size_t>(id) >= vertexCount)
				return {};
		return anchors;
	}

	// Writes through a temporary file, so a failed save never loses the previous preset.
	static bool Save(const std::filesystem::path& destination, const std::string& data) {
		if (!Decode(data))
			return false;

		auto temporary = destination;
		temporary += "." + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".tmp";
#ifdef _WIN32
		FILE* out = _wfopen(temporary.c_str(), L"wbx");
#else
		FILE* out = std::fopen(temporary.c_str(), "wbx");
#endif
		if (!out)
			return false;
		const bool written = std::fwrite(data.data(), 1, data.size(), out) == data.size();
		const bool closed = std::fclose(out) == 0;
		std::error_code error;
		if (written && closed) {
			std::filesystem::rename(temporary, destination, error);
			if (!error)
				return true;
		}
		std::filesystem::remove(temporary, error);
		return false;
	}
};
} // namespace MeshAnalysis
