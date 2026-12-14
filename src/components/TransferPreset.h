/*
BodySlide and Outfit Studio
See the included LICENSE file
*/
#pragma once

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>

namespace MeshAnalysis {
struct TransferPreset {
    std::string source;
    bool reference = false;
    int mode = 0;
    bool replace = false;
    std::set<std::string> sliders;
    std::string anchors; // Same topology and vertex checks as legacy ST1 files.

    bool allowScale = false;

    std::string Encode() const {
        return "ST2 " + nlohmann::json{{"source", source}, {"reference", reference}, {"mode", mode},
            {"replace", replace}, {"allowScale", allowScale}, {"sliders", sliders}, {"anchors", anchors}}.dump();
    }

    static bool Save(const std::filesystem::path& destination, const std::string& data) {
        if (!Decode(data))
            return false;

        // Exclusive creation protects other writers. Never remove the destination
        // before replacement, including when Windows denies access to a locked file.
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

    static std::optional<TransferPreset> Decode(const std::string& data) {
        TransferPreset p;
        if (data.size() > 1024 * 1024)
            return {};
        if (data.rfind("ST1 ", 0) == 0 && data.size() <= 128) {
            p.anchors = data;
            return p;
        }
        if (data.rfind("ST2 ", 0) != 0)
            return {};
        auto j = nlohmann::json::parse(data.begin() + 4, data.end(), nullptr, false);
        if (!j.is_object() || !j["source"].is_string() || !j["reference"].is_boolean()
            || !j["mode"].is_number_integer() || j["mode"] < 0 || j["mode"] > 2
            || !j["replace"].is_boolean() || !j["sliders"].is_array() || !j["anchors"].is_string())
            return {};
        j["source"].get_to(p.source);
        j["reference"].get_to(p.reference);
        j["mode"].get_to(p.mode);
        j["replace"].get_to(p.replace);
        if (j.contains("allowScale")) {
            if (!j["allowScale"].is_boolean())
                return {};
            p.allowScale = p.mode != 0 && j["allowScale"].get<bool>();
        }
        j["anchors"].get_to(p.anchors);
        if (p.source.empty() || (!p.reference && p.mode > 1) || p.anchors.size() > 128)
            return {};
        for (const auto& name : j["sliders"]) {
            if (!name.is_string())
                return {};
            p.sliders.insert(name.get<std::string>());
        }
        return p;
    }
};
}
