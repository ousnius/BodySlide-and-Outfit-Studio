/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "CBPCPhysics.h"

#include "files/CBPCollisionFile.h"
#include "utils/PlatformUtil.h"
#include "utils/StringStuff.h"

#include "NifFile.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace nifly;

namespace CBPC {
namespace {
	// String handling as CBPC's (CBPC/Utility.hpp), so the files read the same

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

	std::vector<std::string> Split(const std::string& s, char delimiter) {
		std::vector<std::string> tokens;
		const std::string str = Trim(s);
		if (str.empty())
			return tokens;

		std::istringstream stream(str);
		std::string token;
		while (std::getline(stream, token, delimiter))
			tokens.push_back(Trim(token));

		return tokens;
	}

	std::vector<std::string> SplitNonEmpty(const std::string& s, char delimiter) {
		std::vector<std::string> tokens;
		for (auto& token : Split(s, delimiter))
			if (!token.empty())
				tokens.push_back(token);
		return tokens;
	}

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

	void SkipComments(std::string& s) {
		const size_t pos = s.find('#');
		if (pos != std::string::npos)
			s.erase(pos);
	}

	// atof without the locale: as much of a number as there is, 0 for none
	float ReadFloat(const std::string& text) {
		size_t start = 0;
		while (start < text.size() && IsSpace(text[start]))
			++start;
		if (start < text.size() && text[start] == '+')
			++start;

		float value = 0.0f;
		auto result = std::from_chars(text.data() + start, text.data() + text.size(), value);
		return result.ec == std::errc() ? value : 0.0f;
	}

	int ReadInt(const std::string& text) {
		int value = 0;
		const std::string t = Trim(text);
		auto result = std::from_chars(t.data(), t.data() + t.size(), value);
		return result.ec == std::errc() ? value : 0;
	}

	bool StartsWithLower(const std::string& s, const std::string& prefix) {
		return ToLower(s).rfind(prefix, 0) == 0;
	}

	bool EndsWithLower(const std::string& s, const std::string& suffix) {
		const std::string lower = ToLower(s);
		return lower.size() >= suffix.size() && lower.compare(lower.size() - suffix.size(), suffix.size(), suffix) == 0;
	}

	bool ContainsNoCase(const std::string& s, const std::string& part) {
		return ToLower(s).find(ToLower(part)) != std::string::npos;
	}

	// "name = value" or "name = value = value2", as CBPC's GetConfigSettings*Value
	std::string SettingValue(const std::string& line, std::string& name, std::string* value2 = nullptr) {
		const auto parts = Split(line, '=');
		name = parts.size() > 0 ? parts[0] : std::string();
		if (value2 && parts.size() > 2)
			*value2 = parts[2];
		return parts.size() > 1 ? parts[1] : std::string();
	}

	float Percentage(float number1, float number2, float percent) {
		if (percent == 100.0f)
			return number2;
		if (percent == 0.0f)
			return number1;
		return number1 + ((number2 - number1) * (percent * 0.01f));
	}

	Vector3 PointFromPercentage(const Vector3& low, const Vector3& high, float weight) {
		return ((high - low) * (weight * 0.01f)) + low;
	}

	float Clamp(float value, float min, float max) {
		if (value < min)
			return min;
		if (value > max)
			return max;
		return value;
	}

	float Sign(float value) {
		return static_cast<float>((0.0f < value) - (value < 0.0f));
	}

	float Remap(float value, float start1, float stop1, float start2, float stop2) {
		if (std::fabs(stop1 - start1) < 0.000001f)
			return value;
		return start2 + (stop2 - start2) * ((value - start1) / (stop1 - start1));
	}

	float DistanceSquared(const Vector3& a, const Vector3& b) {
		const Vector3 d = a - b;
		return d.x * d.x + d.y * d.y + d.z * d.z;
	}

	// The point of the segment closest to the point. weight is where it lies, 0 at the start to 100 at the end, as
	// CBPC 1.8 blends a capsule's radius by.
	Vector3 ClosestPointOnLineSegment(const Vector3& lineStart, const Vector3& lineEnd, const Vector3& point, float* weight = nullptr) {
		const Vector3 v = lineEnd - lineStart;
		const float lengthSquared = v.dot(v);
		if (lengthSquared < 0.000001f) {
			if (weight)
				*weight = 0.0f;
			return lineStart;
		}

		float t = (point - lineStart).dot(v) / lengthSquared;
		t = std::max(t, 0.0f);
		t = std::min(t, 1.0f);
		if (weight)
			*weight = t * 100.0f;
		return lineStart + v * t;
	}

	// The closest points of two segments and where they lie on them (0-100), CBPC 1.8's
	// Collision::ClosestPointsOnLineSegments, in double precision as there
	void ClosestPointsOnLineSegments(const Vector3& a1, const Vector3& a2, const Vector3& b1, const Vector3& b2, Vector3& pointA, Vector3& pointB, float& weightA, float& weightB) {
		const Vector3 u = a2 - a1;
		const Vector3 v = b2 - b1;
		const Vector3 w = a1 - b1;
		auto dot = [](const Vector3& x, const Vector3& y) { return double(x.x) * y.x + double(x.y) * y.y + double(x.z) * y.z; };
		auto clamp01 = [](double value) { return std::max(0.0, std::min(1.0, value)); };
		const double a = dot(u, u);
		const double e = dot(v, v);
		const double f = dot(v, w);
		double s = 0.0;
		double t = 0.0;

		if (a < 0.000001) {
			if (e >= 0.000001)
				t = clamp01(f / e);
		}
		else {
			const double c = dot(u, w);
			if (e < 0.000001) {
				s = clamp01(-c / a);
			}
			else {
				const double b = dot(u, v);
				const double denom = a * e - b * b;
				if (denom > 0.0)
					s = clamp01((b * f - c * e) / denom);

				t = (b * s + f) / e;
				if (t < 0.0) {
					t = 0.0;
					s = clamp01(-c / a);
				}
				else if (t > 1.0) {
					t = 1.0;
					s = clamp01((b - c) / a);
				}
			}
		}

		pointA = a1 + u * static_cast<float>(s);
		pointB = b1 + v * static_cast<float>(t);
		weightA = static_cast<float>(s * 100.0);
		weightB = static_cast<float>(t * 100.0);
	}

	// CBPC's push direction, which leans towards the affected node's center for deep overlaps
	Vector3 VectorFromCollisionStable(const Vector3& col, const Vector3& thing, const Vector3& affectedNodeCenter, float scalar, float currentDistance, float limitDistance) {
		const float deepStart = 0.35f * limitDistance;
		if (currentDistance >= deepStart)
			return (thing - col) / currentDistance * scalar;

		const Vector3 nodeDir = affectedNodeCenter - col;
		const float nodeLength = std::sqrt(nodeDir.dot(nodeDir));
		if (nodeLength < 0.0001f) {
			if (currentDistance > 0.0001f)
				return (thing - col) / currentDistance * scalar;

			return Vector3(0.0f, 0.0f, scalar);
		}

		const Vector3 nodeDirNorm = nodeDir / nodeLength;
		if (currentDistance < 0.0001f)
			return nodeDirNorm * scalar;

		const float w = (deepStart - currentDistance) / deepStart;
		const Vector3 dir = (((thing - col) / currentDistance) * (1.0f - w)) + (nodeDirNorm * w);
		const float dirLength = std::sqrt(dir.dot(dir));
		if (dirLength < 0.0001f)
			return nodeDirNorm * scalar;

		return dir / dirLength * scalar;
	}

	// NiMatrix33::SetEulerAngles of SKSE
	Matrix3 EulerAngles(float heading, float attitude, float bank) {
		const double ch = std::cos(heading);
		const double sh = std::sin(heading);
		const double ca = std::cos(attitude);
		const double sa = std::sin(attitude);
		const double cb = std::cos(bank);
		const double sb = std::sin(bank);

		Matrix3 m;
		m[0][0] = static_cast<float>(ch * ca);
		m[0][1] = static_cast<float>(sh * sb - ch * sa * cb);
		m[0][2] = static_cast<float>(ch * sa * sb + sh * cb);
		m[1][0] = static_cast<float>(sa);
		m[1][1] = static_cast<float>(ca * cb);
		m[1][2] = static_cast<float>(-ca * sb);
		m[2][0] = static_cast<float>(-sh * ca);
		m[2][1] = static_cast<float>(sh * sa * cb + ch * sb);
		m[2][2] = static_cast<float>(-sh * sa * sb + ch * cb);
		return m;
	}

	// NiTransform composition: child in the parent's space
	MatTransform Compose(const MatTransform& parent, const MatTransform& local) {
		MatTransform world;
		world.translation = parent.translation + parent.rotation * (local.translation * parent.scale);
		world.rotation = parent.rotation * local.rotation;
		world.scale = parent.scale * local.scale;
		return world;
	}

	// CBPC's default settings of a section (config.cpp, loadConfig)
	const std::pair<const char*, float> defaultSettings[] = {
		{"stiffness", 0.0f},
		{"stiffnessX", 0.0f},
		{"stiffnessY", 0.0f},
		{"stiffnessZ", 0.0f},
		{"stiffnessXRot", 0.0f},
		{"stiffnessYRot", 0.0f},
		{"stiffnessZRot", 0.0f},
		{"stiffness2", 0.0f},
		{"stiffness2X", 0.0f},
		{"stiffness2Y", 0.0f},
		{"stiffness2Z", 0.0f},
		{"stiffness2XRot", 0.0f},
		{"stiffness2YRot", 0.0f},
		{"stiffness2ZRot", 0.0f},
		{"damping", 0.0f},
		{"dampingX", 0.0f},
		{"dampingY", 0.0f},
		{"dampingZ", 0.0f},
		{"dampingXRot", 0.0f},
		{"dampingYRot", 0.0f},
		{"dampingZRot", 0.0f},
		{"maxoffset", 0.0f},
		{"Xmaxoffset", 5.0f},
		{"Xminoffset", -5.0f},
		{"Ymaxoffset", 5.0f},
		{"Yminoffset", -5.0f},
		{"Zmaxoffset", 5.0f},
		{"Zminoffset", -5.0f},
		{"XmaxoffsetRot", 0.0f},
		{"XminoffsetRot", 0.0f},
		{"YmaxoffsetRot", 0.0f},
		{"YminoffsetRot", 0.0f},
		{"ZmaxoffsetRot", 0.0f},
		{"ZminoffsetRot", 0.0f},
		{"Xdefaultoffset", 0.0f},
		{"Ydefaultoffset", 0.0f},
		{"Zdefaultoffset", 0.0f},
		{"cogOffset", 0.0f},
		{"gravityBias", 0.0f},
		{"gravityCorrection", 0.0f},
		{"timetick", 4.0f},
		{"timetickRot", 0.0f},
		{"linearX", 0.0f},
		{"linearY", 0.0f},
		{"linearZ", 0.0f},
		{"rotationalX", 0.0f},
		{"rotationalY", 0.0f},
		{"rotationalZ", 0.0f},
		{"linearXrotationX", 0.0f},
		{"linearXrotationY", 1.0f},
		{"linearXrotationZ", 0.0f},
		{"linearYrotationX", 0.0f},
		{"linearYrotationY", 0.0f},
		{"linearYrotationZ", 1.0f},
		{"linearZrotationX", 1.0f},
		{"linearZrotationY", 0.0f},
		{"linearZrotationZ", 0.0f},
		{"timeStep", 1.0f},
		{"timeStepRot", 0.0f},
		{"linearXspreadforceY", 0.0f},
		{"linearXspreadforceZ", 0.0f},
		{"linearYspreadforceX", 0.0f},
		{"linearYspreadforceZ", 0.0f},
		{"linearZspreadforceX", 0.0f},
		{"linearZspreadforceY", 0.0f},
		{"rotationXspreadforceY", 0.0f},
		{"rotationXspreadforceZ", 0.0f},
		{"rotationYspreadforceX", 0.0f},
		{"rotationYspreadforceZ", 0.0f},
		{"rotationZspreadforceX", 0.0f},
		{"rotationZspreadforceY", 0.0f},
		{"forceMultipler", 1.0f},
		{"gravityInvertedCorrection", 0.0f},
		{"gravityInvertedCorrectionStart", 0.0f},
		{"gravityInvertedCorrectionEnd", 0.0f},
		{"breastClothedPushup", 0.0f},
		{"breastLightArmoredPushup", 0.0f},
		{"breastHeavyArmoredPushup", 0.0f},
		{"breastClothedAmplitude", 1.0f},
		{"breastLightArmoredAmplitude", 1.0f},
		{"breastHeavyArmoredAmplitude", 1.0f},
		{"collisionFriction", 0.8f},
		{"collisionPenetration", 0.0f},
		{"collisionMultipler", 1.0f},
		{"collisionMultiplerRot", 1.0f},
		{"collisionElastic", 1.0f},
		{"collisionElasticConstraints", 1.0f},
		{"collisionXmaxoffset", 100.0f},
		{"collisionXminoffset", -100.0f},
		{"collisionYmaxoffset", 100.0f},
		{"collisionYminoffset", -100.0f},
		{"collisionZmaxoffset", 100.0f},
		{"collisionZminoffset", -100.0f},
		{"amplitude", 1.0f},
	};

	// The frame CBPC's settings were made for, which its timings scale against (IntervalTime60Tick)
	constexpr float frame60Seconds = 1.0f / 60.0f;
	// A larger pause is treated like CBPC treats a frame gap: the nodes stay put and stop
	constexpr float maxCatchUpSeconds = 0.2f;

	const char* const breastGravityReferenceBone = "NPC Spine2 [Spn2]";
	const char* const groundReferenceBone = "NPC Root [Root]";
	const char* const bellyNode = "HDT Belly";
	const char* const spine1Node = "NPC Spine1 [Spn1]";
	const char* const pelvisNode = "NPC Pelvis [Pelv]";
	const char* const analNode = "Anal";

	// The bones CBPC leaves out on male actors while MalePhysics is off, like its femaleSpecificBones list
	bool IsFemaleSpecificNode(const std::string& name) {
		static const char* const femaleSpecific[] = {"NPC L Breast", "NPC R Breast", "L Breast01", "L Breast02", "L Breast03", "R Breast01", "R Breast02",
													 "R Breast03",	 "NPC L Butt",	 "NPC R Butt", "HDT Belly",	 "NPC Belly",  "NPC Pelvis [Pelv]"};
		for (auto bone : femaleSpecific)
			if (name == bone)
				return true;

		return ContainsNoCase(name, "breast") || ContainsNoCase(name, "thigh") || ContainsNoCase(name, "calf");
	}
}

/* PhysicsConfig */

void PhysicsConfig::Clear() {
	*this = PhysicsConfig();
}

void PhysicsConfig::ParseMaster(std::istream& in, const std::string& name) {
	filesRead.push_back(name);

	std::string currentSetting;
	bool isChain = false;
	std::vector<std::string> chain;

	std::string line;
	while (std::getline(in, line)) {
		SkipComments(line);
		line = Trim(line);
		if (line.empty())
			continue;

		if (line[0] == '[') {
			currentSetting = line;
			continue;
		}

		if (currentSetting == "[Settings]") {
			std::string key;
			const std::string value = SettingValue(line, key);
			if (key == "MalePhysics")
				malePhysics = std::atoi(value.c_str()) != 0;
			else if (key == "TuningMode")
				tuningMode = std::max(std::atoi(value.c_str()), 0);
			continue;
		}

		if (currentSetting != "[ConfigMap]")
			continue;

		if (line[0] == '<') {
			isChain = true;
			continue;
		}

		if (line[0] == '>') {
			isChain = false;
			if (!chain.empty())
				nodeGroups.push_back(chain);
			chain.clear();
			continue;
		}

		std::string nodeName;
		std::string conditions;
		const std::string section = SettingValue(line, nodeName, &conditions);
		if (nodeName.empty())
			continue;

		bool listed = false;
		for (auto& group : nodeGroups)
			if (std::find(group.begin(), group.end(), nodeName) != group.end())
				listed = true;

		if (!listed) {
			chain.push_back(nodeName);
			if (!isChain) {
				nodeGroups.push_back(chain);
				chain.clear();
			}
		}

		if (!section.empty())
			configMap[nodeName] = section;
		if (!conditions.empty())
			nodeConditions[nodeName] = conditions;
	}

	// Like CBPC, the nodes of a '<' that's never closed are dropped
}

void PhysicsConfig::ApplyDefaults() {
	for (auto& [node, section] : configMap) {
		for (auto& [key, value] : defaultSettings) {
			config100[section][key] = value;
			config0[section][key] = value;
		}
	}
}

void PhysicsConfig::ParseBounce(std::istream& in, const std::string& name) {
	filesRead.push_back(name);

	bool withConditions = false;

	std::string line;
	while (std::getline(in, line)) {
		SkipComments(line);
		line = Trim(line);
		if (line.empty())
			continue;

		if (line.find('=') != std::string::npos) {
			std::string settingName;
			SettingValue(line, settingName);
			if (settingName == "Conditions") {
				// The rest of the file applies to some actors only, which the preview has no way of knowing
				withConditions = true;
				warnings.push_back(name + ": its settings have conditions and aren't used in the preview.");
			}
			continue;
		}

		if (withConditions)
			continue;

		// "Section.setting value100 value0"
		const auto mainParts = Split(line, '.');
		if (mainParts.size() < 2)
			continue;

		const std::string section = mainParts[0];
		std::string rest = line;
		rest.erase(0, section.length() + 1);

		const auto parts = SplitNonEmpty(rest, ' ');
		if (section.empty() || parts.size() < 2)
			continue;

		const float value = ReadFloat(parts[1]);
		config100[section][parts[0]] = value;
		config0[section][parts[0]] = value;
		if (parts.size() > 2)
			config0[section][parts[0]] = ReadFloat(parts[2]);

		valueSources[{section, parts[0]}] = name;
	}
}

int PhysicsConfig::GetTuningRate() const {
	auto section = config100.find("Tuning");
	if (section == config100.end())
		return 0;

	auto rate = section->second.find("rate");
	return rate == section->second.end() ? 0 : std::max(static_cast<int>(rate->second), 0);
}

std::string PhysicsConfig::FormatValue(float value) {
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

namespace {
// The section and setting a CBPConfig line sets, false for any other line
bool BounceLineSetting(const std::string& rawLine, std::string& section, std::string& key) {
	std::string line = rawLine;
	SkipComments(line);
	line = Trim(line);
	if (line.empty() || line.find('=') != std::string::npos)
		return false;

	const size_t dot = line.find('.');
	if (dot == std::string::npos || dot == 0)
		return false;

	section = line.substr(0, dot);
	const auto parts = SplitNonEmpty(line.substr(dot + 1), ' ');
	if (parts.size() < 2)
		return false;

	key = parts[0];
	return true;
}
}

std::set<std::string> PhysicsConfig::SectionsInBounceText(const std::string& text) {
	std::set<std::string> sections;
	std::istringstream in(text);
	std::string line;
	while (std::getline(in, line)) {
		std::string section;
		std::string key;
		if (BounceLineSetting(line, section, key))
			sections.insert(section);
	}
	return sections;
}

std::string PhysicsConfig::UpdateBounceText(const std::string& text, const std::map<std::pair<std::string, std::string>, std::pair<float, float>>& values) {
	const bool crlf = text.find("\r\n") != std::string::npos;

	std::vector<std::string> lines;
	{
		std::istringstream in(text);
		std::string line;
		while (std::getline(in, line)) {
			if (!line.empty() && line.back() == '\r')
				line.pop_back();
			lines.push_back(line);
		}
	}

	auto valueText = [](const std::pair<float, float>& value) { return FormatValue(value.first) + " " + FormatValue(value.second); };

	std::set<std::pair<std::string, std::string>> written;
	// The last line of each section, where its missing settings go
	std::map<std::string, size_t> sectionEnds;

	for (size_t i = 0; i < lines.size(); i++) {
		std::string section;
		std::string key;
		if (!BounceLineSetting(lines[i], section, key))
			continue;

		sectionEnds[section] = i;

		auto it = values.find({section, key});
		if (it == values.end())
			continue;

		// The indentation and the comment stay
		const std::string& raw = lines[i];
		const size_t indent = raw.find_first_not_of(" \t");
		const size_t commentPos = raw.find('#');
		std::string comment;
		if (commentPos != std::string::npos) {
			size_t gapStart = commentPos;
			while (gapStart > 0 && (raw[gapStart - 1] == ' ' || raw[gapStart - 1] == '\t'))
				--gapStart;
			comment = raw.substr(gapStart);
		}

		lines[i] = raw.substr(0, indent == std::string::npos ? 0 : indent) + section + "." + key + " " + valueText(it->second) + comment;
		written.insert({section, key});
	}

	// Settings the file doesn't have, after the last line of their section, or at the end
	std::map<size_t, std::vector<std::string>> insertAfter;
	std::vector<std::string> atEnd;
	for (auto& [setting, value] : values) {
		if (written.count(setting))
			continue;

		const std::string line = setting.first + "." + setting.second + " " + valueText(value);
		auto end = sectionEnds.find(setting.first);
		if (end != sectionEnds.end())
			insertAfter[end->second].push_back(line);
		else
			atEnd.push_back(line);
	}

	std::vector<std::string> out;
	for (size_t i = 0; i < lines.size(); i++) {
		out.push_back(lines[i]);
		auto it = insertAfter.find(i);
		if (it != insertAfter.end())
			out.insert(out.end(), it->second.begin(), it->second.end());
	}

	if (!atEnd.empty()) {
		if (!out.empty() && !Trim(out.back()).empty())
			out.push_back(std::string());
		out.insert(out.end(), atEnd.begin(), atEnd.end());
	}

	const char* newline = crlf ? "\r\n" : "\n";
	std::string result;
	for (auto& line : out)
		result += line + newline;
	return result;
}

bool PhysicsConfig::GetDefault(const std::string& key, float& value) {
	for (auto& [name, defaultValue] : defaultSettings) {
		if (key == name) {
			value = defaultValue;
			return true;
		}
	}
	return false;
}

std::string PhysicsConfig::ToBounceText(const std::vector<std::string>& sections, const std::set<std::pair<std::string, std::string>>& alwaysWrite) const {
	auto format = [](float value) { return FormatValue(value); };

	std::ostringstream out;
	out << "# CBPC body physics, merged from all CBPConfig files of the folder by BodyPhysics.\n"
		<< "# CBPC reads this file after the others, so its values win over theirs.\n"
		<< "# Settings no file sets, at CBPC's own default, are left out. Each line: Section.setting weight100 weight0\n";

	for (auto& section : sections) {
		auto c100 = config100.find(section);
		if (c100 == config100.end())
			continue;
		auto c0 = config0.find(section);

		out << "\n# " << section << "\n";
		for (auto& [key, value100] : c100->second) {
			float value0 = value100;
			if (c0 != config0.end()) {
				auto it = c0->second.find(key);
				if (it != c0->second.end())
					value0 = it->second;
			}

			// A setting some file sets is written even at the default, or that file's value would come back
			float defaultValue = 0.0f;
			const bool known = GetDefault(key, defaultValue);
			if (alwaysWrite.count({section, key}) || valueSources.count({section, key}) || !known || value100 != defaultValue || value0 != defaultValue)
				out << section << "." << key << " " << format(value100) << " " << format(value0) << "\n";
		}
	}

	return out.str();
}

void PhysicsConfig::ParseSystem(std::istream& in) {
	std::string line;
	while (std::getline(in, line)) {
		SkipComments(line);
		line = Trim(line);
		if (line.empty() || line[0] == '[')
			continue;

		std::string settingName;
		const std::string value = SettingValue(line, settingName);
		if (settingName == "FpsCorrection")
			fpsCorrection = ReadInt(value) != 0;
		else if (settingName == "SkipFrames")
			collisionSkipFrames = std::max(ReadInt(value), 0);
	}
}

bool PhysicsConfig::Load(const std::string& folder) {
	return Load(std::vector<std::string>{folder});
}

bool PhysicsConfig::Load(const std::vector<std::string>& folders) {
	Clear();

	namespace fs = std::filesystem;

	// Lower case name -> the file, the one of the last folder that has it
	std::map<std::string, fs::path> files;
	for (auto& folder : folders) {
		if (folder.empty())
			continue;

		std::error_code error;
		const fs::path folderPath = fs::u8path(folder);
		// A single file, like a preset of one config, goes over the folders' file of the same name
		if (fs::is_regular_file(folderPath, error)) {
			files[ToLower(folderPath.filename().u8string())] = folderPath;
			continue;
		}
		for (auto& entry : fs::directory_iterator(folderPath, error)) {
			if (entry.is_regular_file(error))
				files[ToLower(entry.path().filename().u8string())] = entry.path();
		}
	}

	// In the order the folder lists them, which is by name ignoring case
	std::vector<std::string> fileNames;
	for (auto& [lower, path] : files) {
		const std::string name = path.filename().u8string();
		fileNames.push_back(name);
		filePaths[name] = path.u8string();
	}

	auto open = [&](const std::string& fileName, std::fstream& file) {
		PlatformUtil::OpenFileStream(file, files[ToLower(fileName)].u8string(), std::ios::in | std::ios::binary);
		return file.is_open();
	};

	auto isConfigFile = [](const std::string& fileName, const char* prefix) {
		return StartsWithLower(fileName, prefix) && (EndsWithLower(fileName, ".txt") || EndsWithLower(fileName, ".ini"));
	};

	bool foundMaster = false;

	// The main master config first
	for (auto& fileName : fileNames) {
		if (ToLower(fileName) != "cbpcmasterconfig.txt")
			continue;

		std::fstream file;
		if (open(fileName, file)) {
			ParseMaster(file, fileName);
			foundMaster = true;
		}
	}

	for (auto& fileName : fileNames) {
		if (!isConfigFile(fileName, "cbpcmasterconfig") || fileName == "CBPCMasterConfig.txt" || ToLower(fileName) == "cbpcmasterconfig.txt")
			continue;

		std::fstream file;
		if (open(fileName, file)) {
			ParseMaster(file, fileName);
			foundMaster = true;
		}
	}

	ApplyDefaults();

	for (auto& fileName : fileNames) {
		if (!isConfigFile(fileName, "cbpconfig"))
			continue;

		std::fstream file;
		if (open(fileName, file))
			ParseBounce(file, fileName);
	}

	for (auto& fileName : fileNames) {
		if (ToLower(fileName) != "cbpcsystem.ini")
			continue;

		std::fstream file;
		if (open(fileName, file)) {
			ParseSystem(file);
			filesRead.push_back(fileName);
		}
	}

	return foundMaster;
}

bool EvaluateConditions(const std::string& conditions, bool female) {
	if (Trim(conditions).empty())
		return true;

	auto evaluateItem = [female](std::string item) {
		item = Trim(item);

		bool negate = false;
		if (StartsWithLower(item, "not ")) {
			negate = true;
			item = Trim(item.substr(3));
		}

		const std::string function = ToLower(Trim(item.substr(0, item.find('('))));
		const bool result = function == "isfemale" ? female : false;
		return negate ? !result : result;
	};

	// Split at AND first, then at OR, like CBPC (and the Creation Kit)
	for (auto& andItem : SplitString(conditions, "AND")) {
		bool any = false;
		if (andItem.find(" OR ") != std::string::npos) {
			for (auto& orItem : SplitString(andItem, "OR"))
				if (!orItem.empty() && evaluateItem(orItem))
					any = true;
		}
		else {
			any = evaluateItem(andItem);
		}

		if (!any)
			return false;
	}

	return true;
}

/* Simulation */

#define CBPC_PARAMS(X) \
	X(stiffnessX) \
	X(stiffnessY) \
	X(stiffnessZ) \
	X(stiffnessXRot) \
	X(stiffnessYRot) \
	X(stiffnessZRot) \
	X(stiffness2X) \
	X(stiffness2Y) \
	X(stiffness2Z) \
	X(stiffness2XRot) \
	X(stiffness2YRot) \
	X(stiffness2ZRot) \
	X(dampingX) \
	X(dampingY) \
	X(dampingZ) \
	X(dampingXRot) \
	X(dampingYRot) \
	X(dampingZRot) \
	X(XmaxOffset) \
	X(XminOffset) \
	X(YmaxOffset) \
	X(YminOffset) \
	X(ZmaxOffset) \
	X(ZminOffset) \
	X(XmaxOffsetRot) \
	X(XminOffsetRot) \
	X(YmaxOffsetRot) \
	X(YminOffsetRot) \
	X(ZmaxOffsetRot) \
	X(ZminOffsetRot) \
	X(XdefaultOffset) \
	X(YdefaultOffset) \
	X(ZdefaultOffset) \
	X(gravityBias) \
	X(gravityCorrection) \
	X(timeTick) \
	X(timeTickRot) \
	X(linearX) \
	X(linearY) \
	X(linearZ) \
	X(rotationalX) \
	X(rotationalY) \
	X(rotationalZ) \
	X(linearXrotationX) \
	X(linearXrotationY) \
	X(linearXrotationZ) \
	X(linearYrotationX) \
	X(linearYrotationY) \
	X(linearYrotationZ) \
	X(linearZrotationX) \
	X(linearZrotationY) \
	X(linearZrotationZ) \
	X(timeStep) \
	X(timeStepRot) \
	X(linearXspreadforceY) \
	X(linearXspreadforceZ) \
	X(linearYspreadforceX) \
	X(linearYspreadforceZ) \
	X(linearZspreadforceX) \
	X(linearZspreadforceY) \
	X(rotationXspreadforceY) \
	X(rotationXspreadforceZ) \
	X(rotationYspreadforceX) \
	X(rotationYspreadforceZ) \
	X(rotationZspreadforceX) \
	X(rotationZspreadforceY) \
	X(forceMultipler) \
	X(gravityInvertedCorrection) \
	X(gravityInvertedCorrectionStart) \
	X(gravityInvertedCorrectionEnd) \
	X(collisionFriction) \
	X(collisionPenetration) \
	X(collisionMultipler) \
	X(collisionMultiplerRot) \
	X(collisionElastic) \
	X(collisionElasticConstraints) \
	X(collisionXmaxOffset) \
	X(collisionXminOffset) \
	X(collisionYmaxOffset) \
	X(collisionYminOffset) \
	X(collisionZmaxOffset) \
	X(collisionZminOffset) \
	X(amplitude)

struct Simulation::Params {
#define CBPC_DECLARE(name) float name = 0.0f;
	CBPC_PARAMS(CBPC_DECLARE)
#undef CBPC_DECLARE
};

namespace {
	float Get(const ConfigEntry& entry, const char* key) {
		auto it = entry.find(key);
		return it != entry.end() ? it->second : 0.0f;
	}

	// Thing::updateConfig for one weight
	Simulation::Params ReadParams(const ConfigEntry& c, bool weight100) {
		Simulation::Params p;

		const float stiffness = Get(c, "stiffness");
		p.stiffnessX = Get(c, "stiffnessX");
		p.stiffnessY = Get(c, "stiffnessY");
		p.stiffnessZ = Get(c, "stiffnessZ");
		if (stiffness >= 0.001f && p.stiffnessX < 0.001f && p.stiffnessY < 0.001f && p.stiffnessZ < 0.001f)
			p.stiffnessX = p.stiffnessY = p.stiffnessZ = stiffness;

		p.stiffnessXRot = Get(c, "stiffnessXRot");
		p.stiffnessYRot = Get(c, "stiffnessYRot");
		p.stiffnessZRot = Get(c, "stiffnessZRot");
		if (stiffness >= 0.001f && p.stiffnessXRot < 0.001f && p.stiffnessYRot < 0.001f && p.stiffnessZRot < 0.001f)
			p.stiffnessXRot = p.stiffnessYRot = p.stiffnessZRot = stiffness;

		const float stiffness2 = Get(c, "stiffness2");
		p.stiffness2X = Get(c, "stiffness2X");
		p.stiffness2Y = Get(c, "stiffness2Y");
		p.stiffness2Z = Get(c, "stiffness2Z");
		if (stiffness2 >= 0.001f && p.stiffness2X < 0.001f && p.stiffness2Y < 0.001f && p.stiffness2Z < 0.001f)
			p.stiffness2X = p.stiffness2Y = p.stiffness2Z = stiffness2;

		p.stiffness2XRot = Get(c, "stiffness2XRot");
		p.stiffness2YRot = Get(c, "stiffness2YRot");
		p.stiffness2ZRot = Get(c, "stiffness2ZRot");
		if (stiffness2 >= 0.001f && p.stiffness2XRot < 0.001f && p.stiffness2YRot < 0.001f && p.stiffness2ZRot < 0.001f)
			p.stiffness2XRot = p.stiffness2YRot = p.stiffness2ZRot = stiffness2;

		const float damping = Get(c, "damping");
		p.dampingX = Get(c, "dampingX");
		p.dampingY = Get(c, "dampingY");
		p.dampingZ = Get(c, "dampingZ");
		if (damping >= 0.001f && p.dampingX < 0.001f && p.dampingY < 0.001f && p.dampingZ < 0.001f)
			p.dampingX = p.dampingY = p.dampingZ = damping;

		p.dampingXRot = Get(c, "dampingXRot");
		p.dampingYRot = Get(c, "dampingYRot");
		p.dampingZRot = Get(c, "dampingZRot");
		// Without its own, the turning takes the axis damping, at both weights since CBPC 1.8 (1.7 took the plain damping
		// at weight 0, so a file setting only dampingX/Y/Z had no turning damping at weight 0)
		if (p.dampingXRot < 0.001f && p.dampingYRot < 0.001f && p.dampingZRot < 0.001f) {
			p.dampingXRot = p.dampingX;
			p.dampingYRot = p.dampingY;
			p.dampingZRot = p.dampingZ;
		}

		const float maxOffset = Get(c, "maxoffset");
		if (maxOffset >= 0.01f) {
			p.XmaxOffset = p.YmaxOffset = p.ZmaxOffset = maxOffset;
			p.XminOffset = p.YminOffset = p.ZminOffset = -maxOffset;
			p.XmaxOffsetRot = p.YmaxOffsetRot = p.ZmaxOffsetRot = maxOffset;
			p.XminOffsetRot = p.YminOffsetRot = p.ZminOffsetRot = -maxOffset;
		}
		else {
			p.XmaxOffset = Get(c, "Xmaxoffset");
			p.XminOffset = Get(c, "Xminoffset");
			p.YmaxOffset = Get(c, "Ymaxoffset");
			p.YminOffset = Get(c, "Yminoffset");
			p.ZmaxOffset = Get(c, "Zmaxoffset");
			p.ZminOffset = Get(c, "Zminoffset");
			p.XmaxOffsetRot = Get(c, "XmaxoffsetRot");
			p.XminOffsetRot = Get(c, "XminoffsetRot");
			p.YmaxOffsetRot = Get(c, "YmaxoffsetRot");
			p.YminOffsetRot = Get(c, "YminoffsetRot");
			p.ZmaxOffsetRot = Get(c, "ZmaxoffsetRot");
			p.ZminOffsetRot = Get(c, "ZminoffsetRot");
			if (p.XmaxOffsetRot < 0.001f && p.XminOffsetRot < 0.001f && p.YmaxOffsetRot < 0.001f && p.YminOffsetRot < 0.001f && p.ZmaxOffsetRot < 0.001f
				&& p.ZminOffsetRot < 0.001f) {
				p.XmaxOffsetRot = p.ZmaxOffset;
				p.XminOffsetRot = p.ZminOffset;
				p.YmaxOffsetRot = p.XmaxOffset;
				p.YminOffsetRot = p.XminOffset;
				p.ZmaxOffsetRot = p.YmaxOffset;
				p.ZminOffsetRot = p.YminOffset;
			}
		}

		// CBPC reads these under names with the weight in them
		p.XdefaultOffset = Get(c, weight100 ? "Xdefaultoffset_100" : "Xdefaultoffset_0");
		p.YdefaultOffset = Get(c, weight100 ? "Ydefaultoffset_100" : "Ydefaultoffset_0");
		p.ZdefaultOffset = Get(c, weight100 ? "Zdefaultoffset_100" : "Zdefaultoffset_0");

		p.timeTick = Get(c, "timetick");
		if (p.timeTick <= 1.0f)
			p.timeTick = 1.0f;
		p.timeTickRot = Get(c, "timetickRot");
		if (p.timeTickRot < 1.0f)
			p.timeTickRot = p.timeTick;

		p.linearX = Get(c, "linearX");
		p.linearY = Get(c, "linearY");
		p.linearZ = Get(c, "linearZ");

		p.rotationalX = Get(c, "rotational");
		if (p.rotationalX < 0.0001f)
			p.rotationalX = Get(c, "rotationalX");
		p.rotationalY = Get(c, "rotationalY");
		p.rotationalZ = Get(c, "rotationalZ");

		p.linearXrotationX = Get(c, "linearXrotationX");
		p.linearXrotationY = Get(c, "linearXrotationY");
		p.linearXrotationZ = Get(c, "linearXrotationZ");
		p.linearYrotationX = Get(c, "linearYrotationX");
		p.linearYrotationY = Get(c, "linearYrotationY");
		p.linearYrotationZ = Get(c, "linearYrotationZ");
		p.linearZrotationX = Get(c, "linearZrotationX");
		p.linearZrotationY = Get(c, "linearZrotationY");
		p.linearZrotationZ = Get(c, "linearZrotationZ");

		p.timeStep = Get(c, "timeStep");
		p.timeStepRot = Get(c, "timeStepRot");
		if (p.timeStepRot < 0.001f)
			p.timeStepRot = p.timeStep;

		p.linearXspreadforceY = Get(c, "linearXspreadforceY");
		p.linearXspreadforceZ = Get(c, "linearXspreadforceZ");
		p.linearYspreadforceX = Get(c, "linearYspreadforceX");
		p.linearYspreadforceZ = Get(c, "linearYspreadforceZ");
		p.linearZspreadforceX = Get(c, "linearZspreadforceX");
		p.linearZspreadforceY = Get(c, "linearZspreadforceY");
		p.rotationXspreadforceY = Get(c, "rotationXspreadforceY");
		p.rotationXspreadforceZ = Get(c, "rotationXspreadforceZ");
		p.rotationYspreadforceX = Get(c, "rotationYspreadforceX");
		p.rotationYspreadforceZ = Get(c, "rotationYspreadforceZ");
		p.rotationZspreadforceX = Get(c, "rotationZspreadforceX");
		p.rotationZspreadforceY = Get(c, "rotationZspreadforceY");

		p.forceMultipler = Get(c, "forceMultipler");
		p.gravityBias = Get(c, "gravityBias");
		p.gravityCorrection = Get(c, "gravityCorrection");
		p.gravityInvertedCorrection = Get(c, "gravityInvertedCorrection");
		p.gravityInvertedCorrectionStart = Get(c, "gravityInvertedCorrectionStart");
		p.gravityInvertedCorrectionEnd = Get(c, "gravityInvertedCorrectionEnd");

		p.collisionFriction = Clamp(1.0f - Get(c, "collisionFriction"), 0.0f, 1.0f);
		p.collisionPenetration = Clamp(1.0f - Get(c, "collisionPenetration"), 0.0f, 1.0f);
		p.collisionMultipler = Get(c, "collisionMultipler");
		p.collisionMultiplerRot = Get(c, "collisionMultiplerRot");
		p.collisionElastic = Get(c, "collisionElastic");
		p.collisionElasticConstraints = Get(c, "collisionElasticConstraints");

		p.collisionXmaxOffset = Get(c, "collisionXmaxoffset");
		p.collisionXminOffset = Get(c, "collisionXminoffset");
		p.collisionYmaxOffset = Get(c, "collisionYmaxoffset");
		p.collisionYminOffset = Get(c, "collisionYminoffset");
		p.collisionZmaxOffset = Get(c, "collisionZmaxoffset");
		p.collisionZminOffset = Get(c, "collisionZminoffset");

		p.amplitude = Get(c, "amplitude");
		return p;
	}

	Simulation::Params BlendParams(const Simulation::Params& p0, const Simulation::Params& p100, float weight) {
		Simulation::Params p;
#define CBPC_BLEND(name) p.name = Percentage(p0.name, p100.name, weight);
		CBPC_PARAMS(CBPC_BLEND)
#undef CBPC_BLEND
		return p;
	}
}

// A sphere or capsule end of a node, at the actor weight, and where it is now
struct Simulation::Shape {
	bool capsule = false;
	Vector3 offset[2];
	float radius[2] = {0.0f, 0.0f};

	Vector3 worldPos[2];
	float worldRadius[2] = {0.0f, 0.0f};
};

struct Simulation::Collider {
	std::string nodeName;
	float scaleWeight = 1.0f;
	// The shapes as the collision file has them, and blended to the weight
	std::vector<CollisionShape> source;
	std::vector<Shape> shapes;
};

struct Simulation::Thing {
	std::string name;
	std::string section;
	std::string parent;
	MatTransform defaultLocal;
	bool isBreast = false;
	bool isBelly = false;

	Params params0;
	Params params100;
	Params p;

	// The node's current transform relative to its parent
	MatTransform local;

	// Collision shapes of the node, as an affected node of the collision file
	std::vector<CollisionShape> sourceShapes;
	std::vector<Shape> shapes;
	float scaleWeight = 1.0f;
	std::vector<std::string> ignoredColliders;
	std::vector<std::string> ignoredSelfColliders;
	bool ignoreAllSelfColliders = false;

	// State, as in CBPC's Thing
	bool seated = false;
	Vector3 oldWorldPos;
	Vector3 oldWorldPosRot;
	Vector3 velocity;
	Vector3 velocityRot;
	Vector3 oldLocalPos;
	Vector3 oldLocalPosRot;

	bool collisionOnLastFrame = false;
	int collisionOnLastFrame2 = 0;
	int skipFramesCount = 0;
	float frictionSmoothing[10] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
	int frictionCursor = 0;

	Vector3 collisionBuffer;
	Vector3 collisionInertia;
	Vector3 collisionInertiaRot;
	float multiplerInertia = 0.0f;
	float multiplerInertiaRot = 0.0f;
	Vector3 contactPoseEma;
	bool contactPoseActive = false;
	// How far the node's own collider shapes are moved, for a node that's both affected and a collider
	Vector3 collisionSync;

	void ResetState() {
		local = defaultLocal;
		seated = false;
		velocity = Vector3();
		velocityRot = Vector3();
		oldLocalPos = Vector3();
		oldLocalPosRot = Vector3();
		collisionOnLastFrame = false;
		collisionOnLastFrame2 = 0;
		skipFramesCount = 0;
		std::fill(std::begin(frictionSmoothing), std::end(frictionSmoothing), 1.0f);
		frictionCursor = 0;
		collisionBuffer = Vector3();
		collisionInertia = Vector3();
		collisionInertiaRot = Vector3();
		multiplerInertia = 0.0f;
		multiplerInertiaRot = 0.0f;
		contactPoseEma = Vector3();
		contactPoseActive = false;
		collisionSync = Vector3();
	}
};

namespace {
	// The shapes of a collision file node at the weight, like CBPC's CreateThingCollisionSpheres and
	// the Collision constructor
	std::vector<Simulation::Shape> BlendShapes(const std::vector<CollisionShape>& source, float weight) {
		std::vector<Simulation::Shape> shapes;
		for (auto& shape : source) {
			Simulation::Shape s;
			s.capsule = shape.capsule;
			for (int e = 0; e < (shape.capsule ? 2 : 1); e++) {
				s.offset[e] = PointFromPercentage(shape.points[e].offset[0], shape.points[e].offset[1], weight);
				s.radius[e] = Percentage(shape.points[e].radius[0], shape.points[e].radius[1], weight);
			}
			shapes.push_back(s);
		}
		return shapes;
	}

	struct CollisionConfigs {
		Vector3 maybePos;
		Matrix3 objRot;
		Matrix3 origRot;
		Matrix3 invRot;
		Vector3 collisionMaxOffset = Vector3(100.0f, 100.0f, 100.0f);
		Vector3 collisionMinOffset = Vector3(-100.0f, -100.0f, -100.0f);
	};

	void UpdateThingColliderPositions(Vector3& collisionDiff, std::vector<Simulation::Shape>& thingShapes, const CollisionConfigs& config) {
		Vector3 localDiff = config.invRot * collisionDiff;
		localDiff.x = Clamp(localDiff.x, config.collisionMinOffset.x, config.collisionMaxOffset.x);
		localDiff.y = Clamp(localDiff.y, config.collisionMinOffset.y, config.collisionMaxOffset.y);
		localDiff.z = Clamp(localDiff.z, config.collisionMinOffset.z, config.collisionMaxOffset.z);

		collisionDiff = config.origRot * localDiff;

		for (auto& shape : thingShapes)
			for (int e = 0; e < (shape.capsule ? 2 : 1); e++)
				shape.worldPos[e] = config.maybePos + (config.objRot * shape.offset[e]) + collisionDiff;
	}

	// Collision::IsItColliding, additive and moving the node's shapes along as CBPC calls it
	bool IsItColliding(Vector3& collisionDiff, std::vector<Simulation::Shape>& thingShapes, const std::vector<Simulation::Shape>& colliderShapes, const CollisionConfigs& config) {
		bool colliding = false;

		auto push = [&](const Vector3& colPoint, const Vector3& thingPoint, float limitDistance, float currentDistanceSquared) {
			const float currentDistance = std::sqrt(currentDistanceSquared);
			const float scalar = limitDistance - currentDistance;
			collisionDiff += VectorFromCollisionStable(colPoint, thingPoint, config.maybePos, scalar, currentDistance, limitDistance);
			UpdateThingColliderPositions(collisionDiff, thingShapes, config);
		};

		// Spheres of the node first, then its capsules, against spheres then capsules of the collider
		for (size_t j = 0; j < thingShapes.size(); j++) {
			if (thingShapes[j].capsule)
				continue;

			const Vector3 thingSpherePosition = thingShapes[j].worldPos[0];

			for (auto& col : colliderShapes) {
				if (col.capsule)
					continue;

				const float limitDistance = thingShapes[j].worldRadius[0] + col.worldRadius[0];
				const float currentDistanceSquared = DistanceSquared(thingSpherePosition, col.worldPos[0]);
				if (currentDistanceSquared < limitDistance * limitDistance) {
					colliding = true;
					push(col.worldPos[0], thingSpherePosition, limitDistance, currentDistanceSquared);
				}
			}

			for (auto& col : colliderShapes) {
				if (!col.capsule)
					continue;

				float pointWeight = 0.0f;
				const Vector3 bestPoint = ClosestPointOnLineSegment(col.worldPos[0], col.worldPos[1], thingShapes[j].worldPos[0], &pointWeight);
				const float limitDistance = Percentage(col.worldRadius[0], col.worldRadius[1], pointWeight) + thingShapes[j].worldRadius[0];
				const float currentDistanceSquared = DistanceSquared(thingShapes[j].worldPos[0], bestPoint);
				if (currentDistanceSquared < limitDistance * limitDistance) {
					colliding = true;
					push(bestPoint, thingShapes[j].worldPos[0], limitDistance, currentDistanceSquared);
				}
			}
		}

		for (size_t n = 0; n < thingShapes.size(); n++) {
			if (!thingShapes[n].capsule)
				continue;

			for (auto& col : colliderShapes) {
				if (col.capsule)
					continue;

				float pointWeight = 0.0f;
				const Vector3 bestPoint = ClosestPointOnLineSegment(thingShapes[n].worldPos[0], thingShapes[n].worldPos[1], col.worldPos[0], &pointWeight);
				const float limitDistance = Percentage(thingShapes[n].worldRadius[0], thingShapes[n].worldRadius[1], pointWeight) + col.worldRadius[0];
				const float currentDistanceSquared = DistanceSquared(bestPoint, col.worldPos[0]);
				if (currentDistanceSquared < limitDistance * limitDistance) {
					colliding = true;
					push(col.worldPos[0], bestPoint, limitDistance, currentDistanceSquared);
				}
			}

			for (auto& col : colliderShapes) {
				if (!col.capsule)
					continue;

				// The exact closest points of the two capsules' lines, as CBPC 1.8 finds them
				Vector3 bestPointA;
				Vector3 bestPointB;
				float pointAWeight = 0.0f;
				float pointBWeight = 0.0f;
				ClosestPointsOnLineSegments(thingShapes[n].worldPos[0], thingShapes[n].worldPos[1], col.worldPos[0], col.worldPos[1], bestPointA, bestPointB, pointAWeight, pointBWeight);

				const float limitDistance = Percentage(thingShapes[n].worldRadius[0], thingShapes[n].worldRadius[1], pointAWeight)
											+ Percentage(col.worldRadius[0], col.worldRadius[1], pointBWeight);
				const float currentDistanceSquared = DistanceSquared(bestPointA, bestPointB);
				if (currentDistanceSquared < limitDistance * limitDistance) {
					colliding = true;
					push(bestPointB, bestPointA, limitDistance, currentDistanceSquared);
				}
			}
		}

		return colliding;
	}
}

Simulation::Simulation() = default;
Simulation::~Simulation() = default;

void Simulation::SetSkeleton(const NifFile& skeleton) {
	hierarchy.clear();
	lowerNames.clear();

	for (auto node : skeleton.GetNodes()) {
		const std::string name = node->name.get();
		if (name.empty())
			continue;

		NodeInfo info;
		if (auto parent = skeleton.GetParentNode(node))
			info.parent = parent->name.get();

		info.local = node->GetTransformToParent();
		hierarchy[name] = info;
		lowerNames.emplace(ToLower(name), name);
	}
}

std::string Simulation::FindNodeName(const std::string& name) const {
	if (hierarchy.count(name))
		return name;

	auto it = lowerNames.find(ToLower(name));
	return it != lowerNames.end() ? it->second : std::string();
}

size_t Simulation::GetNodeCount() const {
	size_t count = 0;
	for (auto& group : groups)
		count += group.size();
	return count;
}

std::vector<std::string> Simulation::GetNodeNames() const {
	std::vector<std::string> names;
	for (auto& group : groups)
		for (auto& thing : group)
			names.push_back(thing.name);
	return names;
}

void Simulation::RefreshParams() {
	if (!config)
		return;

	static const ConfigEntry empty;
	for (auto& group : groups) {
		for (auto& thing : group) {
			auto c100 = config->config100.find(thing.section);
			auto c0 = config->config0.find(thing.section);
			thing.params100 = ReadParams(c100 != config->config100.end() ? c100->second : empty, true);
			thing.params0 = ReadParams(c0 != config->config0.end() ? c0->second : empty, false);
			ConfigureThing(thing);
		}
	}
}

void Simulation::Build(const PhysicsConfig& inConfig, const CollisionFile* collisions, bool inFemale, float inWeight) {
	config = &inConfig;
	female = inFemale;
	weight = std::clamp(inWeight, 0.0f, 100.0f);
	fpsCorrection = inConfig.fpsCorrection;
	collisionSkipFrames = inConfig.collisionSkipFrames;

	groups.clear();
	thingIndex.clear();
	movedNodes.clear();
	missingNodes.clear();
	overrides.clear();
	accumulator = 0.0f;

	for (auto& nodeGroup : inConfig.nodeGroups) {
		std::vector<Thing> group;

		for (auto& configName : nodeGroup) {
			// The openings of the pelvis and anus only open for other actors
			if (configName == pelvisNode || configName == analNode)
				continue;

			// Without male physics, a male actor keeps none of the bones only female bodies have
			if (!female && !inConfig.malePhysics && IsFemaleSpecificNode(configName))
				continue;

			auto conditions = inConfig.nodeConditions.find(configName);
			if (conditions != inConfig.nodeConditions.end() && !EvaluateConditions(conditions->second, female))
				continue;

			auto section = inConfig.configMap.find(configName);
			if (section == inConfig.configMap.end())
				continue;

			const std::string name = FindNodeName(configName);
			if (name.empty()) {
				missingNodes.push_back(configName);
				continue;
			}

			const NodeInfo& info = hierarchy.at(name);
			if (info.parent.empty())
				continue;

			// A node listed twice in a group is simulated once, as CBPC 1.8 does
			if (std::any_of(group.begin(), group.end(), [&name](const Thing& other) { return other.name == name; }))
				continue;

			Thing thing;
			thing.name = name;
			thing.section = section->second;
			thing.parent = info.parent;
			thing.defaultLocal = info.local;
			thing.isBreast = ContainsNoCase(name, "Breast");
			thing.isBelly = name == bellyNode;

			// The belly has no position of its own in CBPC
			if (thing.isBelly)
				thing.defaultLocal.translation = Vector3();

			auto c100 = inConfig.config100.find(thing.section);
			auto c0 = inConfig.config0.find(thing.section);
			static const ConfigEntry empty;
			thing.params100 = ReadParams(c100 != inConfig.config100.end() ? c100->second : empty, true);
			thing.params0 = ReadParams(c0 != inConfig.config0.end() ? c0->second : empty, false);

			thing.ResetState();
			group.push_back(std::move(thing));
		}

		if (!group.empty())
			groups.push_back(std::move(group));
	}

	for (size_t g = 0; g < groups.size(); g++)
		for (size_t t = 0; t < groups[g].size(); t++)
			thingIndex[groups[g][t].name] = {g, t};

	// The simulated nodes and everything below them move with the simulation
	for (auto& [name, info] : hierarchy) {
		std::string node = name;
		for (int depth = 0; depth < 256 && !node.empty(); depth++) {
			if (thingIndex.count(node)) {
				movedNodes.insert(name);
				break;
			}

			auto it = hierarchy.find(node);
			node = it != hierarchy.end() ? it->second.parent : std::string();
		}
	}

	SetCollisions(collisions);
	SetWeight(weight);
}

void Simulation::SetGameFps(float fps) {
	if (!(fps > 0.0f))
		fps = 60.0f;

	gameFps = std::clamp(fps, 10.0f, 240.0f);
	frameSeconds = 1.0f / gameFps;
	frameScale = frameSeconds / frame60Seconds;
}

void Simulation::ConfigureThing(Thing& thing) {
	thing.p = BlendParams(thing.params0, thing.params100, weight);
	thing.shapes = BlendShapes(thing.sourceShapes, weight);
}

void Simulation::SetWeight(float inWeight) {
	weight = std::clamp(inWeight, 0.0f, 100.0f);

	for (auto& group : groups)
		for (auto& thing : group)
			ConfigureThing(thing);

	for (auto& collider : colliders)
		collider.shapes = BlendShapes(collider.source, weight);
}

void Simulation::SetCollisions(const CollisionFile* collisions) {
	colliders.clear();
	bellyBulgeMultiplier = collisions ? collisions->GetBellyBulge() : 2.0f;

	for (auto& group : groups) {
		for (auto& thing : group) {
			thing.sourceShapes.clear();
			thing.ignoredColliders.clear();
			thing.ignoredSelfColliders.clear();
			thing.ignoreAllSelfColliders = false;
			thing.scaleWeight = 1.0f;

			if (!collisions)
				continue;

			// The belly collides with the shapes of the spine below it
			const std::string shapeNode = thing.isBelly ? spine1Node : thing.name;
			for (auto& node : collisions->GetNodes()) {
				if (!(node.roles & RoleAffected) || !StringsEqualInsens(node.name.c_str(), shapeNode.c_str()))
					continue;

				thing.sourceShapes = node.shapes;
				thing.scaleWeight = node.scaleWeight;
				thing.ignoredColliders = node.ignoredColliders;
				thing.ignoredSelfColliders = node.ignoredSelfColliders;
				thing.ignoreAllSelfColliders = node.ignoreAllSelfColliders;
				break;
			}
		}
	}

	if (collisions) {
		for (auto& node : collisions->GetNodes()) {
			if (!(node.roles & RoleCollider) || node.shapes.empty())
				continue;

			const std::string name = FindNodeName(node.name);
			if (name.empty())
				continue;

			Collider collider;
			collider.nodeName = name;
			collider.scaleWeight = node.scaleWeight;
			collider.source = node.shapes;
			colliders.push_back(std::move(collider));
		}
	}

	SetWeight(weight);
}

void Simulation::Reset() {
	for (auto& group : groups)
		for (auto& thing : group)
			thing.ResetState();

	accumulator = 0.0f;
	overrides.clear();
}

MatTransform Simulation::World(const std::string& name) {
	auto cached = worldCache.find(name);
	if (cached != worldCache.end())
		return cached->second;

	MatTransform world;

	auto info = hierarchy.find(name);
	if (info == hierarchy.end()) {
		// Not in the node tree: wherever the animated skeleton has it
		if (currentPose && *currentPose)
			(*currentPose)(name, world);
		worldCache[name] = world;
		return world;
	}

	auto thing = thingIndex.find(name);
	if (thing != thingIndex.end()) {
		world = Compose(World(info->second.parent), groups[thing->second.first][thing->second.second].local);
	}
	else if (!movedNodes.count(name) && currentPose && *currentPose && (*currentPose)(name, world)) {
		// Posed by the animation
	}
	else if (!info->second.parent.empty()) {
		world = Compose(World(info->second.parent), info->second.local);
	}
	else {
		world = info->second.local;
	}

	worldCache[name] = world;
	return world;
}

void Simulation::Step(float seconds, const PoseLookup& pose) {
	if (groups.empty())
		return;

	currentPose = &pose;

	// A long pause: one frame that keeps the nodes where they were and stops them, as CBPC does after a frame gap of
	// 0.2 s or more, instead of catching up
	if (seconds >= maxCatchUpSeconds) {
		frameGap = true;
		SubStep();
		frameGap = false;
		accumulator = 0.0f;
		seconds = 0.0f;
	}

	// One step per game frame
	accumulator += seconds;
	while (accumulator >= frameSeconds) {
		accumulator -= frameSeconds;
		SubStep();
	}

	// Where everything the simulation moves is now
	worldCache.clear();
	overrides.clear();
	for (auto& name : movedNodes)
		overrides[name] = World(name);

	worldCache.clear();
	currentPose = nullptr;
}

void Simulation::SubStep() {
	worldCache.clear();

	// The colliders are where their nodes are now, as CBPC's CollisionHub has them before the nodes move
	if (collisionsEnabled) {
		for (auto& collider : colliders) {
			const MatTransform world = World(collider.nodeName);
			const float nodeScale = 1.0f - ((1.0f - world.scale) * collider.scaleWeight);

			// A collider node that's simulated too, with a collision multiplier other than 1, moves its shapes by what
			// the collision pushed it last frame beyond what it moved the node (CBPC 1.8's VirtualOffset)
			Vector3 virtualOffset;
			auto thing = thingIndex.find(collider.nodeName);
			if (thing != thingIndex.end()) {
				const Thing& t = groups[thing->second.first][thing->second.second];
				if (t.p.collisionMultipler >= 1.01f || t.p.collisionMultipler <= 0.99f)
					virtualOffset = t.collisionSync;
			}

			for (auto& shape : collider.shapes) {
				for (int e = 0; e < (shape.capsule ? 2 : 1); e++) {
					shape.worldPos[e] = world.translation + (world.rotation * (shape.offset[e] * nodeScale)) + virtualOffset;
					shape.worldRadius[e] = shape.radius[e] * nodeScale;
				}
			}
		}
	}

	for (auto& group : groups) {
		for (auto& thing : group) {
			UpdateThing(thing);
			// It and everything below it moved
			worldCache.clear();
		}
	}
}

void Simulation::UpdateThing(Thing& t) {
	const Params& p = t.p;

	const MatTransform parent = World(t.parent);

	if (!t.seated) {
		// As a new Thing: starting at rest where the parent is
		t.local = t.defaultLocal;
		t.oldWorldPos = parent.translation;
		t.oldWorldPosRot = parent.translation;
		t.velocity = Vector3();
		t.velocityRot = Vector3();
		t.skipFramesCount = collisionSkipFrames;
		t.seated = true;
	}

	if (!collisionsEnabled) {
		t.collisionSync = Vector3();
		t.collisionBuffer = Vector3();
		t.contactPoseActive = false;
	}

	if (t.collisionOnLastFrame2 > 0) {
		t.collisionOnLastFrame = true;
		t.collisionOnLastFrame2--;
	}

	bool collisionsOn = true;
	float friction = t.collisionOnLastFrame ? p.collisionFriction : 1.0f;

	t.frictionSmoothing[t.frictionCursor] = friction;
	t.frictionCursor = (t.frictionCursor + 1) % 10;
	float smoothFriction = 0.0f;
	for (float f : t.frictionSmoothing)
		smoothFriction += f;
	friction = smoothFriction / 10.0f;

	if (t.skipFramesCount > 0) {
		t.skipFramesCount--;
		collisionsOn = false;
		if (t.collisionOnLastFrame)
			return;
	}
	else {
		t.skipFramesCount = collisionSkipFrames;
		t.collisionOnLastFrame = false;
	}

	// One game frame, in whole milliseconds as CBPC counts it: 16 at 60 fps, 12 at 82
	long deltaT = static_cast<long>(frameSeconds * 1000.0f);
	float fpsCorrectionFactor = 1.0f;
	if (fpsCorrection) {
		if (deltaT > 50) {
			deltaT = 50;
			fpsCorrectionFactor = 3.0f;
		}
		else if (deltaT < 1) {
			deltaT = 1;
			fpsCorrectionFactor = 0.06f;
		}
		else {
			fpsCorrectionFactor = frameScale;
		}
	}
	else {
		deltaT = std::clamp(deltaT, 8L, 64L);
	}

	const float nodeScale = parent.scale * t.defaultLocal.scale;
	float parentScale = parent.scale;
	if (parentScale < 0.0001f)
		parentScale = 1.0f;
	const float parentInvScale = 1.0f / parentScale;

	// After a frame gap CBPC keeps the node where it was relative to its parent and only stops it
	if (frameGap) {
		t.oldWorldPos = parent.translation + parent.rotation * t.oldLocalPos;
		t.oldWorldPosRot = parent.translation + parent.rotation * t.oldLocalPosRot;
		t.velocity = Vector3();
		t.velocityRot = Vector3();
		return;
	}

	Vector3 newPos = t.oldWorldPos;
	Vector3 newPosRot = t.oldWorldPosRot;

	bool maybeNot = false;
	const long originalDeltaT = deltaT;
	long deltaTRot = deltaT;
	Vector3 collisionVector;

	float varLinearX = p.linearX;
	float varLinearY = p.linearY;
	float varLinearZ = p.linearZ;
	float varRotationalX = p.rotationalX;
	float varRotationalY = p.rotationalY;
	float varRotationalZ = p.rotationalZ;

	Vector3 posDelta;
	Vector3 posDeltaRot;

	const Vector3 target = parent.translation;

	// How upright the reference is: 1 standing, 0 upside down
	float gravityRatio = 1.0f;
	if (t.isBreast) {
		const MatTransform reference = World(breastGravityReferenceBone);
		gravityRatio = (reference.rotation[2][2] + 1.0f) * 0.5f;
	}
	else {
		gravityRatio = (parent.rotation[2][2] + 1.0f) * 0.5f;
	}

	gravityRatio = Remap(gravityRatio, p.gravityInvertedCorrectionStart, p.gravityInvertedCorrectionEnd, 0.0f, 1.0f);
	gravityRatio = Clamp(gravityRatio, 0.0f, 1.0f);
	const float varGravityCorrection = (gravityRatio * p.gravityCorrection) + ((1.0f - gravityRatio) * p.gravityInvertedCorrection);

	// The body counts as naked
	const float forceAmplitude = 1.0f;

	Vector3 diff = (target - t.oldWorldPos) * p.forceMultipler;
	Vector3 diffRot = (target - t.oldWorldPosRot) * p.forceMultipler;

	if (!(std::fabs(diff.x) <= 250.0f) || !(std::fabs(diff.y) <= 250.0f) || !(std::fabs(diff.z) <= 250.0f)) {
		// Prevents shakes after a jump
		t.local = t.defaultLocal;
		t.oldWorldPos = parent.translation;
		t.oldWorldPosRot = parent.translation;
		t.velocity = Vector3();
		t.velocityRot = Vector3();
		t.collisionBuffer = Vector3();
		t.collisionSync = Vector3();
		t.contactPoseActive = false;
		return;
	}

	const Matrix3 invRot = parent.rotation.Transpose();
	const Vector3 forceGravityBias = invRot * (Vector3(0.0f, 0.0f, p.gravityBias) / fpsCorrectionFactor);
	const Vector3 lvarGravityCorrection = invRot * Vector3(0.0f, 0.0f, varGravityCorrection);

	Vector3 ldiff;
	Vector3 ldiffRot;
	Matrix3 newRot;

	// Linear
	{
		Vector3 inertiaMaxOffset;
		Vector3 inertiaMinOffset;
		if (t.multiplerInertia >= 0.001f) {
			if (t.collisionInertia.x > p.XmaxOffset)
				inertiaMaxOffset.x = t.collisionInertia.x - p.XmaxOffset;
			else if (t.collisionInertia.x < p.XminOffset)
				inertiaMinOffset.x = t.collisionInertia.x - p.XminOffset;
			if (t.collisionInertia.y > p.YmaxOffset)
				inertiaMaxOffset.y = t.collisionInertia.y - p.YmaxOffset;
			else if (t.collisionInertia.y < p.YminOffset)
				inertiaMinOffset.y = t.collisionInertia.y - p.YminOffset;
			if (t.collisionInertia.z > p.ZmaxOffset)
				inertiaMaxOffset.z = t.collisionInertia.z - p.ZmaxOffset;
			else if (t.collisionInertia.z < p.ZminOffset)
				inertiaMinOffset.z = t.collisionInertia.z - p.ZminOffset;

			t.multiplerInertia -= ((static_cast<float>(originalDeltaT) / p.timeTick) * 0.01f * p.timeStep);
			if (t.multiplerInertia < 0.001f)
				t.multiplerInertia = 0.0f;
			inertiaMaxOffset = inertiaMaxOffset * t.multiplerInertia;
			inertiaMinOffset = inertiaMinOffset * t.multiplerInertia;
		}

		const float timeMultiplier = p.timeTick / static_cast<float>(deltaT);
		diff = invRot * (diff * timeMultiplier);
		const Vector3 diff2(diff.x * diff.x * Sign(diff.x), diff.y * diff.y * Sign(diff.y), diff.z * diff.z * Sign(diff.z));
		const Vector3 force = Vector3((diff.x * p.stiffnessX) + (diff2.x * p.stiffness2X),
									  (diff.y * p.stiffnessY) + (diff2.y * p.stiffness2Y),
									  (diff.z * p.stiffnessZ) + (diff2.z * p.stiffness2Z))
							  - forceGravityBias;

		t.velocity = invRot * t.velocity;
		do {
			t.velocity = t.velocity * friction;
			t.velocity.x = (t.velocity.x + (force.x * p.timeStep)) - (t.velocity.x * (p.dampingX * p.timeStep));
			t.velocity.y = (t.velocity.y + (force.y * p.timeStep)) - (t.velocity.y * (p.dampingY * p.timeStep));
			t.velocity.z = (t.velocity.z + (force.z * p.timeStep)) - (t.velocity.z * (p.dampingZ * p.timeStep));

			posDelta += t.velocity * p.timeStep;

			// CBPC counts the time in whole milliseconds
			deltaT = static_cast<long>(static_cast<float>(deltaT) - p.timeTick);
		} while (static_cast<float>(deltaT) >= p.timeTick);

		t.velocity = parent.rotation * t.velocity;
		newPos = newPos + parent.rotation * (posDelta * fpsCorrectionFactor);

		const Vector3 newDiff = newPos - target;

		varLinearX = varLinearX * forceAmplitude * p.amplitude;
		varLinearY = varLinearY * forceAmplitude * p.amplitude;
		varLinearZ = varLinearZ * forceAmplitude * p.amplitude;

		ldiff = invRot * newDiff;
		Vector3 beforeLdiff = ldiff;

		ldiff.x = Clamp(ldiff.x, p.XminOffset + inertiaMinOffset.x, p.XmaxOffset + inertiaMaxOffset.x);
		ldiff.y = Clamp(ldiff.y, p.YminOffset + inertiaMinOffset.y, p.YmaxOffset + inertiaMaxOffset.y);
		ldiff.z = Clamp(ldiff.z, p.ZminOffset + inertiaMinOffset.z, p.ZmaxOffset + inertiaMaxOffset.z);

		// The force the offsets cut off can spread to the other directions
		beforeLdiff = beforeLdiff - ldiff;
		ldiff.x = ldiff.x + ((beforeLdiff.y * p.linearYspreadforceX) + (beforeLdiff.z * p.linearZspreadforceX));
		ldiff.y = ldiff.y + ((beforeLdiff.x * p.linearXspreadforceY) + (beforeLdiff.z * p.linearZspreadforceY));
		ldiff.z = ldiff.z + ((beforeLdiff.x * p.linearXspreadforceZ) + (beforeLdiff.y * p.linearYspreadforceZ));

		ldiff.x = Clamp(ldiff.x, p.XminOffset + inertiaMinOffset.x, p.XmaxOffset + inertiaMaxOffset.x);
		ldiff.y = Clamp(ldiff.y, p.YminOffset + inertiaMinOffset.y, p.YmaxOffset + inertiaMaxOffset.y);
		ldiff.z = Clamp(ldiff.z, p.ZminOffset + inertiaMinOffset.z, p.ZmaxOffset + inertiaMaxOffset.z);

		// Anti-windup
		if (std::fabs(beforeLdiff.x) > ((p.XmaxOffset - p.XminOffset) * 4.0f + 5.0f) || std::fabs(beforeLdiff.y) > ((p.YmaxOffset - p.YminOffset) * 4.0f + 5.0f)
			|| std::fabs(beforeLdiff.z) > ((p.ZmaxOffset - p.ZminOffset) * 4.0f + 5.0f))
			t.velocity = Vector3();

		ldiff = ldiff + lvarGravityCorrection;
	}

	// Rotation
	{
		Vector3 inertiaMaxOffsetRot;
		Vector3 inertiaMinOffsetRot;
		if (t.multiplerInertiaRot >= 0.001f) {
			if (t.collisionInertiaRot.x > p.XmaxOffsetRot)
				inertiaMaxOffsetRot.x = t.collisionInertiaRot.x - p.XmaxOffsetRot;
			else if (t.collisionInertiaRot.x < p.XminOffsetRot)
				inertiaMinOffsetRot.x = t.collisionInertiaRot.x - p.XminOffsetRot;
			if (t.collisionInertiaRot.y > p.YmaxOffsetRot)
				inertiaMaxOffsetRot.y = t.collisionInertiaRot.y - p.YmaxOffsetRot;
			else if (t.collisionInertiaRot.y < p.YminOffsetRot)
				inertiaMinOffsetRot.y = t.collisionInertiaRot.y - p.YminOffsetRot;
			if (t.collisionInertiaRot.z > p.ZmaxOffsetRot)
				inertiaMaxOffsetRot.z = t.collisionInertiaRot.z - p.ZmaxOffsetRot;
			else if (t.collisionInertiaRot.z < p.ZminOffsetRot)
				inertiaMinOffsetRot.z = t.collisionInertiaRot.z - p.ZminOffsetRot;

			t.multiplerInertiaRot -= ((static_cast<float>(originalDeltaT) / p.timeTickRot) * 0.01f * p.timeStepRot);
			if (t.multiplerInertiaRot < 0.001f)
				t.multiplerInertiaRot = 0.0f;
			inertiaMaxOffsetRot = inertiaMaxOffsetRot * t.multiplerInertiaRot;
			inertiaMinOffsetRot = inertiaMinOffsetRot * t.multiplerInertiaRot;
		}

		const float timeMultiplierRot = p.timeTickRot / static_cast<float>(deltaTRot);
		diffRot = invRot * (diffRot * timeMultiplierRot);

		// Linear X turns about Y, linear Y about Z, linear Z about X
		const Vector3 stiffnessRot(p.stiffnessYRot, p.stiffnessZRot, p.stiffnessXRot);
		const Vector3 stiffness2Rot(p.stiffness2YRot, p.stiffness2ZRot, p.stiffness2XRot);
		const Vector3 dampingRot(p.dampingYRot, p.dampingZRot, p.dampingXRot);
		const Vector3 diff2Rot(diffRot.x * diffRot.x * Sign(diffRot.x), diffRot.y * diffRot.y * Sign(diffRot.y), diffRot.z * diffRot.z * Sign(diffRot.z));
		const Vector3 forceRot = Vector3((diffRot.x * stiffnessRot.x) + (diff2Rot.x * stiffness2Rot.x),
										 (diffRot.y * stiffnessRot.y) + (diff2Rot.y * stiffness2Rot.y),
										 (diffRot.z * stiffnessRot.z) + (diff2Rot.z * stiffness2Rot.z))
								 - forceGravityBias;

		t.velocityRot = invRot * t.velocityRot;
		do {
			t.velocityRot = t.velocityRot * friction;
			t.velocityRot.x = (t.velocityRot.x + (forceRot.x * p.timeStepRot)) - (t.velocityRot.x * (dampingRot.x * p.timeStepRot));
			t.velocityRot.y = (t.velocityRot.y + (forceRot.y * p.timeStepRot)) - (t.velocityRot.y * (dampingRot.y * p.timeStepRot));
			t.velocityRot.z = (t.velocityRot.z + (forceRot.z * p.timeStepRot)) - (t.velocityRot.z * (dampingRot.z * p.timeStepRot));
			posDeltaRot += t.velocityRot * p.timeStepRot;
			deltaTRot = static_cast<long>(static_cast<float>(deltaTRot) - p.timeTickRot);
		} while (static_cast<float>(deltaTRot) >= p.timeTickRot);

		t.velocityRot = parent.rotation * t.velocityRot;
		newPosRot = newPosRot + parent.rotation * (posDeltaRot * fpsCorrectionFactor);
		const Vector3 newDiffRot = newPosRot - target;

		varRotationalX = varRotationalX * forceAmplitude * p.amplitude * p.amplitude;
		varRotationalY = varRotationalY * forceAmplitude * p.amplitude * p.amplitude;
		varRotationalZ = varRotationalZ * forceAmplitude * p.amplitude * p.amplitude;

		ldiffRot = invRot * newDiffRot;
		Vector3 beforeLdiffRot = ldiffRot;
		ldiffRot.x = Clamp(ldiffRot.x, p.YminOffsetRot + inertiaMinOffsetRot.x, p.YmaxOffsetRot + inertiaMaxOffsetRot.x);
		ldiffRot.y = Clamp(ldiffRot.y, p.ZminOffsetRot + inertiaMinOffsetRot.y, p.ZmaxOffsetRot + inertiaMaxOffsetRot.y);
		ldiffRot.z = Clamp(ldiffRot.z, p.XminOffsetRot + inertiaMinOffsetRot.z, p.XmaxOffsetRot + inertiaMaxOffsetRot.z);
		beforeLdiffRot = beforeLdiffRot - ldiffRot;
		ldiffRot.x = ldiffRot.x + ((beforeLdiffRot.z * p.rotationXspreadforceY) + (beforeLdiffRot.y * p.rotationZspreadforceY));
		ldiffRot.y = ldiffRot.y + ((beforeLdiffRot.z * p.rotationXspreadforceZ) + (beforeLdiffRot.x * p.rotationYspreadforceZ));
		ldiffRot.z = ldiffRot.z + ((beforeLdiffRot.x * p.rotationYspreadforceX) + (beforeLdiffRot.y * p.rotationZspreadforceX));
		ldiffRot.x = Clamp(ldiffRot.x, p.YminOffsetRot + inertiaMinOffsetRot.x, p.YmaxOffsetRot + inertiaMaxOffsetRot.x);
		ldiffRot.y = Clamp(ldiffRot.y, p.ZminOffsetRot + inertiaMinOffsetRot.y, p.ZmaxOffsetRot + inertiaMaxOffsetRot.y);
		ldiffRot.z = Clamp(ldiffRot.z, p.XminOffsetRot + inertiaMinOffsetRot.z, p.XmaxOffsetRot + inertiaMaxOffsetRot.z);

		if (std::fabs(beforeLdiffRot.x) > ((p.YmaxOffsetRot - p.YminOffsetRot) * 4.0f + 5.0f)
			|| std::fabs(beforeLdiffRot.y) > ((p.ZmaxOffsetRot - p.ZminOffsetRot) * 4.0f + 5.0f)
			|| std::fabs(beforeLdiffRot.z) > ((p.XmaxOffsetRot - p.XminOffsetRot) * 4.0f + 5.0f))
			t.velocityRot = Vector3();

		ldiffRot = ldiffRot + lvarGravityCorrection;

		Vector3 rdiffX = ldiffRot * varRotationalX;
		Vector3 rdiffY = ldiffRot * varRotationalY;
		Vector3 rdiffZ = ldiffRot * varRotationalZ;

		rdiffX.x *= p.linearXrotationX;
		rdiffX.y *= p.linearYrotationX;
		rdiffX.z *= p.linearZrotationX;

		rdiffY.x *= p.linearXrotationY;
		rdiffY.y *= p.linearYrotationY;
		rdiffY.z *= p.linearZrotationY;

		rdiffZ.x *= p.linearXrotationZ;
		rdiffZ.y *= p.linearYrotationZ;
		rdiffZ.z *= p.linearZrotationZ;

		newRot = EulerAngles(rdiffY.x + rdiffY.y + rdiffY.z, rdiffZ.x + rdiffZ.y + rdiffZ.z, rdiffX.x + rdiffX.y + rdiffX.z);
	}

	// Collisions with the body's own colliders
	Vector3 ldiffCol;
	Vector3 ldiffGroundCol;
	Vector3 maybeLdiffCol;

	if (collisionsOn && collisionsEnabled) {
		const Matrix3 objRotation = parent.rotation * t.defaultLocal.rotation * newRot;

		Vector3 maybeLdiff = ldiff;
		maybeLdiff.x *= varLinearX;
		maybeLdiff.y *= varLinearY;
		maybeLdiff.z *= varLinearZ;

		const Vector3 maybePos = target + (parent.rotation * (maybeLdiff + (t.defaultLocal.translation * nodeScale)));
		const float colliderNodeScale = 1.0f - ((1.0f - nodeScale) * t.scaleWeight);

		for (auto& shape : t.shapes) {
			for (int e = 0; e < (shape.capsule ? 2 : 1); e++) {
				shape.worldPos[e] = maybePos + (objRotation * (shape.offset[e] * colliderNodeScale));
				shape.worldRadius[e] = shape.radius[e] * colliderNodeScale;
			}
		}

		// UpdateThingColliderPositions works with the scaled offsets
		std::vector<Shape> scaledShapes = t.shapes;
		for (auto& shape : scaledShapes)
			for (int e = 0; e < 2; e++)
				shape.offset[e] = shape.offset[e] * colliderNodeScale;

		CollisionConfigs collisionConfig;
		collisionConfig.maybePos = maybePos;
		collisionConfig.origRot = parent.rotation;
		collisionConfig.objRot = objRotation;
		collisionConfig.invRot = invRot;

		const Vector3 currentLdiff = ldiff - lvarGravityCorrection;
		collisionConfig.collisionMaxOffset.x = std::max(p.collisionXmaxOffset - currentLdiff.x, 0.0f);
		collisionConfig.collisionMinOffset.x = std::min(p.collisionXminOffset - currentLdiff.x, 0.0f);
		collisionConfig.collisionMaxOffset.y = std::max(p.collisionYmaxOffset - currentLdiff.y, 0.0f);
		collisionConfig.collisionMinOffset.y = std::min(p.collisionYminOffset - currentLdiff.y, 0.0f);
		collisionConfig.collisionMaxOffset.z = std::max(p.collisionZmaxOffset - currentLdiff.z, 0.0f);
		collisionConfig.collisionMinOffset.z = std::min(p.collisionZminOffset - currentLdiff.z, 0.0f);

		if (!scaledShapes.empty()) {
			for (auto& collider : colliders) {
				// The actor's own colliders, as CBPC filters them
				if (t.ignoreAllSelfColliders)
					continue;
				if (std::find(t.ignoredSelfColliders.begin(), t.ignoredSelfColliders.end(), collider.nodeName) != t.ignoredSelfColliders.end())
					continue;
				if (std::find(t.ignoredColliders.begin(), t.ignoredColliders.end(), collider.nodeName) != t.ignoredColliders.end())
					continue;
				if (collider.nodeName.find("Genital") != std::string::npos)
					continue;
				if (collider.nodeName == t.name)
					continue;

				if (IsItColliding(collisionVector, scaledShapes, collider.shapes, collisionConfig))
					maybeNot = true;
			}
		}

		// The ground, at the root node
		Vector3 groundCollisionVector;
		if (hierarchy.count(groundReferenceBone) && !scaledShapes.empty()) {
			const float groundPos = World(groundReferenceBone).translation.z;
			float bottomPos = groundPos;
			float bottomRadius = 0.0f;

			for (auto& shape : scaledShapes) {
				if (!shape.capsule) {
					if (shape.worldPos[0].z - shape.worldRadius[0] < bottomPos - bottomRadius) {
						bottomPos = shape.worldPos[0].z;
						bottomRadius = shape.worldRadius[0];
					}
					continue;
				}

				const int lower = (shape.worldPos[0].z - shape.worldRadius[0] < shape.worldPos[1].z - shape.worldRadius[1]) ? 0 : 1;
				if (shape.worldPos[lower].z - shape.worldRadius[lower] < bottomPos - bottomRadius) {
					bottomPos = shape.worldPos[lower].z;
					bottomRadius = shape.worldRadius[lower];
				}
			}

			if (bottomPos - bottomRadius < groundPos) {
				maybeNot = true;
				float scalar = groundPos - (bottomPos - bottomRadius);
				if (scalar > bottomRadius)
					scalar = 0.0f;
				groundCollisionVector = Vector3(0.0f, 0.0f, scalar);
			}
		}

		// Keep the shapes where the collision put them, to show them there
		for (size_t i = 0; i < t.shapes.size() && i < scaledShapes.size(); i++) {
			t.shapes[i].worldPos[0] = scaledShapes[i].worldPos[0];
			t.shapes[i].worldPos[1] = scaledShapes[i].worldPos[1];
		}

		if (maybeNot) {
			t.collisionOnLastFrame2 = 10;

			ldiffCol = invRot * (collisionVector * p.collisionPenetration);
			ldiffGroundCol = invRot * (groundCollisionVector * p.collisionPenetration);

			maybeLdiffCol = ldiffCol + ldiffGroundCol;
			Vector3 maybeRdiffCol = maybeLdiffCol;

			// A buffer of one frame softens the push
			const Vector3 maybeLdiffColTmp = maybeLdiffCol;
			maybeLdiffCol = (maybeLdiffCol + t.collisionBuffer) * 0.5f * p.collisionMultipler;
			maybeRdiffCol = (maybeRdiffCol + t.collisionBuffer) * 0.5f * p.collisionMultiplerRot;
			t.collisionBuffer = maybeLdiffColTmp;

			// Saturation jitter fix
			{
				const float satEps = 0.01f;
				const Vector3 satMax = collisionConfig.collisionMaxOffset * p.collisionPenetration;
				const Vector3 satMin = collisionConfig.collisionMinOffset * p.collisionPenetration;

				if ((satMax.x > satEps && ldiffCol.x >= satMax.x - satEps) || (satMin.x < -satEps && ldiffCol.x <= satMin.x + satEps)) {
					maybeLdiffCol.x = maybeLdiffColTmp.x * p.collisionMultipler;
					maybeRdiffCol.x = maybeLdiffColTmp.x * p.collisionMultiplerRot;
				}
				if ((satMax.y > satEps && ldiffCol.y >= satMax.y - satEps) || (satMin.y < -satEps && ldiffCol.y <= satMin.y + satEps)) {
					maybeLdiffCol.y = maybeLdiffColTmp.y * p.collisionMultipler;
					maybeRdiffCol.y = maybeLdiffColTmp.y * p.collisionMultiplerRot;
				}
				if ((satMax.z > satEps && ldiffCol.z >= satMax.z - satEps) || (satMin.z < -satEps && ldiffCol.z <= satMin.z + satEps)) {
					maybeLdiffCol.z = maybeLdiffColTmp.z * p.collisionMultipler;
					maybeRdiffCol.z = maybeLdiffColTmp.z * p.collisionMultiplerRot;
				}
			}

			// Contact-pose smoothing for deep or long contact
			{
				// How fast it settles into the contact, per frame, so the same per second at any frame rate
				const float contactBlend = Clamp(0.4f * frameScale, 0.0f, 0.85f);

				Vector3 rawSum;
				rawSum.x = (ldiff.x * varLinearX) + ((ldiffCol.x + ldiffGroundCol.x) * p.collisionMultipler);
				rawSum.y = (ldiff.y * varLinearY) + ((ldiffCol.y + ldiffGroundCol.y) * p.collisionMultipler);
				rawSum.z = (ldiff.z * varLinearZ) + ((ldiffCol.z + ldiffGroundCol.z) * p.collisionMultipler);

				if (!t.contactPoseActive) {
					t.contactPoseEma.x = (ldiff.x * varLinearX) + maybeLdiffCol.x;
					t.contactPoseEma.y = (ldiff.y * varLinearY) + maybeLdiffCol.y;
					t.contactPoseEma.z = (ldiff.z * varLinearZ) + maybeLdiffCol.z;
					t.contactPoseActive = true;
				}
				else {
					t.contactPoseEma = t.contactPoseEma + ((rawSum - t.contactPoseEma) * contactBlend);
				}

				maybeLdiffCol.x = t.contactPoseEma.x - (ldiff.x * varLinearX);
				maybeLdiffCol.y = t.contactPoseEma.y - (ldiff.y * varLinearY);
				maybeLdiffCol.z = t.contactPoseEma.z - (ldiff.z * varLinearZ);
			}

			// For a node that's a collider too: its shapes as a collider are moved by how much the collision pushes it
			// beyond what it moves the node, so they stay where the push put it (CBPC 1.8)
			t.collisionSync = parent.rotation * (ldiffCol + ldiffGroundCol - maybeLdiffCol);

			Vector3 rcolX = maybeRdiffCol * varRotationalX;
			Vector3 rcolY = maybeRdiffCol * varRotationalY;
			Vector3 rcolZ = maybeRdiffCol * varRotationalZ;
			rcolX.x *= p.linearXrotationX;
			rcolX.y *= p.linearYrotationX;
			rcolX.z *= p.linearZrotationX;
			rcolY.x *= p.linearXrotationY;
			rcolY.y *= p.linearYrotationY;
			rcolY.z *= p.linearZrotationY;
			rcolZ.x *= p.linearXrotationZ;
			rcolZ.y *= p.linearYrotationZ;
			rcolZ.z *= p.linearZrotationZ;

			newRot = newRot * EulerAngles(rcolY.x + rcolY.y + rcolY.z, rcolZ.x + rcolZ.y + rcolZ.z, rcolX.x + rcolX.y + rcolX.z);
		}
		else {
			maybeLdiffCol = t.collisionBuffer * 0.5f * p.collisionMultipler;
			const Vector3 maybeRdiffCol = t.collisionBuffer * 0.5f * p.collisionMultiplerRot;
			t.collisionBuffer = Vector3();

			// Release blend of the contact-pose smoothing
			if (t.contactPoseActive) {
				const float releaseBlend = Clamp(0.35f * frameScale, 0.0f, 0.85f);

				Vector3 freeSum;
				freeSum.x = (ldiff.x * varLinearX) + maybeLdiffCol.x;
				freeSum.y = (ldiff.y * varLinearY) + maybeLdiffCol.y;
				freeSum.z = (ldiff.z * varLinearZ) + maybeLdiffCol.z;

				t.contactPoseEma = t.contactPoseEma + ((freeSum - t.contactPoseEma) * releaseBlend);

				maybeLdiffCol.x = t.contactPoseEma.x - (ldiff.x * varLinearX);
				maybeLdiffCol.y = t.contactPoseEma.y - (ldiff.y * varLinearY);
				maybeLdiffCol.z = t.contactPoseEma.z - (ldiff.z * varLinearZ);

				const Vector3 residual = t.contactPoseEma - freeSum;
				if (residual.dot(residual) < 0.000025f)
					t.contactPoseActive = false;
			}

			t.collisionSync = parent.rotation * (Vector3() - maybeLdiffCol);

			Vector3 rcolX = maybeRdiffCol * varRotationalX;
			Vector3 rcolY = maybeRdiffCol * varRotationalY;
			Vector3 rcolZ = maybeRdiffCol * varRotationalZ;
			rcolX.x *= p.linearXrotationX;
			rcolX.y *= p.linearYrotationX;
			rcolX.z *= p.linearZrotationX;
			rcolY.x *= p.linearXrotationY;
			rcolY.y *= p.linearYrotationY;
			rcolY.z *= p.linearZrotationY;
			rcolZ.x *= p.linearXrotationZ;
			rcolZ.y *= p.linearYrotationZ;
			rcolZ.z *= p.linearZrotationZ;

			newRot = newRot * EulerAngles(rcolY.x + rcolY.y + rcolY.z, rcolZ.x + rcolZ.y + rcolZ.z, rcolX.x + rcolX.y + rcolX.z);
		}
	}
	else {
		// No collisions this frame
		t.contactPoseActive = false;
		t.collisionSync = Vector3();
		t.collisionBuffer = Vector3();
	}

	// The next step starts from here. With elastic collisions, from where the collision pushed it.
	const bool elastic = p.collisionElastic > 0.5f;
	const bool bellyBulge = t.isBelly && collisionsEnabled && bellyBulgeMultiplier > 0.0f;
	if ((elastic || bellyBulge) && maybeNot) {
		t.oldWorldPos = (parent.rotation * (ldiff + ldiffCol + ldiffGroundCol)) + target - Vector3(0.0f, 0.0f, varGravityCorrection);
		t.oldWorldPosRot = (parent.rotation * (ldiffRot + (ldiffCol + ldiffGroundCol) * p.collisionMultiplerRot)) + target - Vector3(0.0f, 0.0f, varGravityCorrection);
		t.oldLocalPos = ldiff + ldiffCol + ldiffGroundCol - (invRot * Vector3(0.0f, 0.0f, varGravityCorrection));
		t.oldLocalPosRot = (ldiffRot + (ldiffCol + ldiffGroundCol) * p.collisionMultiplerRot) - (invRot * Vector3(0.0f, 0.0f, varGravityCorrection));

		if (p.collisionElasticConstraints > 0.5f) {
			t.collisionInertia = ldiff + (ldiffCol + ldiffGroundCol);
			t.collisionInertiaRot = ldiffRot + (ldiffCol + ldiffGroundCol) * p.collisionMultiplerRot;
			t.multiplerInertia = 1.0f;
			t.multiplerInertiaRot = 1.0f;
		}
	}
	else {
		t.oldWorldPos = (parent.rotation * ldiff) + target - Vector3(0.0f, 0.0f, varGravityCorrection);
		t.oldWorldPosRot = (parent.rotation * ldiffRot) + target - Vector3(0.0f, 0.0f, varGravityCorrection);
		t.oldLocalPos = ldiff - lvarGravityCorrection;
		t.oldLocalPosRot = ldiffRot - lvarGravityCorrection;
	}

	t.local.translation.x = t.defaultLocal.translation.x + p.XdefaultOffset + (((ldiff.x * varLinearX) + maybeLdiffCol.x) * parentInvScale);
	t.local.translation.y = t.defaultLocal.translation.y + p.YdefaultOffset + (((ldiff.y * varLinearY) + maybeLdiffCol.y) * parentInvScale);
	t.local.translation.z = t.defaultLocal.translation.z + p.ZdefaultOffset + (((ldiff.z * varLinearZ) + maybeLdiffCol.z) * parentInvScale);
	t.local.rotation = t.defaultLocal.rotation * newRot;
	t.local.scale = t.defaultLocal.scale;
}

} // namespace CBPC
