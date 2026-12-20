/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "FsmpConfig.h"

#include <charconv>
#include <cmath>
#include <cstdio>

namespace BodyPhysics {

namespace {
class JsonReader {
public:
	explicit JsonReader(const std::string& inText)
		: text(inText) {}

	bool Read(FsmpJson& out, std::string& error) {
		SkipSpace();
		if (!ReadValue(out, error))
			return false;
		SkipSpace();
		if (pos != text.size()) {
			error = "Unexpected text after the end at offset " + std::to_string(pos) + ".";
			return false;
		}
		return true;
	}

private:
	const std::string& text;
	size_t pos = 0;

	void SkipSpace() {
		while (pos < text.size()) {
			const char c = text[pos];
			if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
				pos++;
			}
			// Comments aren't JSON, but tolerate them like lenient readers do
			else if (c == '/' && pos + 1 < text.size() && text[pos + 1] == '/') {
				while (pos < text.size() && text[pos] != '\n')
					pos++;
			}
			else {
				break;
			}
		}
	}

	bool Fail(std::string& error, const std::string& what) {
		error = what + " at offset " + std::to_string(pos) + ".";
		return false;
	}

	bool ReadValue(FsmpJson& out, std::string& error) {
		SkipSpace();
		if (pos >= text.size())
			return Fail(error, "The text ends early");

		const char c = text[pos];
		if (c == '{')
			return ReadObject(out, error);
		if (c == '[')
			return ReadArray(out, error);
		if (c == '"') {
			out.type = FsmpJson::Type::String;
			return ReadString(out.text, error);
		}
		if (text.compare(pos, 4, "true") == 0) {
			out.type = FsmpJson::Type::Bool;
			out.boolean = true;
			pos += 4;
			return true;
		}
		if (text.compare(pos, 5, "false") == 0) {
			out.type = FsmpJson::Type::Bool;
			out.boolean = false;
			pos += 5;
			return true;
		}
		if (text.compare(pos, 4, "null") == 0) {
			out.type = FsmpJson::Type::Null;
			pos += 4;
			return true;
		}
		return ReadNumber(out, error);
	}

	bool ReadNumber(FsmpJson& out, std::string& error) {
		const size_t start = pos;
		if (pos < text.size() && (text[pos] == '-' || text[pos] == '+'))
			pos++;
		bool fraction = false;
		while (pos < text.size()) {
			const char c = text[pos];
			if ((c >= '0' && c <= '9'))
				pos++;
			else if (c == '.' || c == 'e' || c == 'E' || ((c == '-' || c == '+') && (text[pos - 1] == 'e' || text[pos - 1] == 'E'))) {
				fraction = true;
				pos++;
			}
			else
				break;
		}

		if (pos == start)
			return Fail(error, "Expected a value");

		std::string number = text.substr(start, pos - start);
		if (!number.empty() && number[0] == '+')
			number.erase(0, 1);

		double value = 0.0;
		auto result = std::from_chars(number.data(), number.data() + number.size(), value);
		if (result.ec != std::errc())
			return Fail(error, "Expected a number");

		out.type = FsmpJson::Type::Number;
		out.number = value;
		out.integer = !fraction;
		return true;
	}

	bool ReadString(std::string& out, std::string& error) {
		pos++; // the quote
		out.clear();
		while (pos < text.size()) {
			const char c = text[pos++];
			if (c == '"')
				return true;
			if (c != '\\') {
				out += c;
				continue;
			}

			if (pos >= text.size())
				break;

			const char e = text[pos++];
			switch (e) {
				case '"': out += '"'; break;
				case '\\': out += '\\'; break;
				case '/': out += '/'; break;
				case 'b': out += '\b'; break;
				case 'f': out += '\f'; break;
				case 'n': out += '\n'; break;
				case 'r': out += '\r'; break;
				case 't': out += '\t'; break;
				case 'u': {
					if (pos + 4 > text.size())
						return Fail(error, "A \\u escape is cut short");
					unsigned int code = 0;
					std::from_chars(text.data() + pos, text.data() + pos + 4, code, 16);
					pos += 4;
					// UTF-8 of the code point; FSMP's files are plain ASCII
					if (code < 0x80) {
						out += static_cast<char>(code);
					}
					else if (code < 0x800) {
						out += static_cast<char>(0xC0 | (code >> 6));
						out += static_cast<char>(0x80 | (code & 0x3F));
					}
					else {
						out += static_cast<char>(0xE0 | (code >> 12));
						out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
						out += static_cast<char>(0x80 | (code & 0x3F));
					}
					break;
				}
				default: out += e; break;
			}
		}
		return Fail(error, "A string isn't closed");
	}

	bool ReadArray(FsmpJson& out, std::string& error) {
		out.type = FsmpJson::Type::Array;
		pos++;
		SkipSpace();
		if (pos < text.size() && text[pos] == ']') {
			pos++;
			return true;
		}

		while (true) {
			FsmpJson item;
			if (!ReadValue(item, error))
				return false;
			out.items.push_back(std::move(item));

			SkipSpace();
			if (pos >= text.size())
				return Fail(error, "An array isn't closed");
			if (text[pos] == ',') {
				pos++;
				continue;
			}
			if (text[pos] == ']') {
				pos++;
				return true;
			}
			return Fail(error, "Expected ',' or ']'");
		}
	}

	bool ReadObject(FsmpJson& out, std::string& error) {
		out.type = FsmpJson::Type::Object;
		pos++;
		SkipSpace();
		if (pos < text.size() && text[pos] == '}') {
			pos++;
			return true;
		}

		while (true) {
			SkipSpace();
			if (pos >= text.size() || text[pos] != '"')
				return Fail(error, "Expected a key");

			std::string key;
			if (!ReadString(key, error))
				return false;

			SkipSpace();
			if (pos >= text.size() || text[pos] != ':')
				return Fail(error, "Expected ':'");
			pos++;

			FsmpJson value;
			if (!ReadValue(value, error))
				return false;
			out.members.emplace_back(std::move(key), std::move(value));

			SkipSpace();
			if (pos >= text.size())
				return Fail(error, "An object isn't closed");
			if (text[pos] == ',') {
				pos++;
				continue;
			}
			if (text[pos] == '}') {
				pos++;
				return true;
			}
			return Fail(error, "Expected ',' or '}'");
		}
	}
};

std::string Quote(const std::string& s) {
	std::string out = "\"";
	for (char c : s) {
		switch (c) {
			case '"': out += "\\\""; break;
			case '\\': out += "\\\\"; break;
			case '\n': out += "\\n"; break;
			case '\r': out += "\\r"; break;
			case '\t': out += "\\t"; break;
			default: out += c; break;
		}
	}
	return out + "\"";
}

std::string FormatNumber(double value, bool integer) {
	if (integer && std::fabs(value - std::round(value)) < 1e-9)
		return std::to_string(static_cast<long long>(std::llround(value)));

	char buffer[64];
	std::snprintf(buffer, sizeof(buffer), "%.6g", value);
	std::string text = buffer;
	// FSMP writes its decimal values with a point, like 10.0
	if (text.find_first_of(".eE") == std::string::npos)
		text += ".0";
	return text;
}
}

bool FsmpJson::Parse(const std::string& text, FsmpJson& out, std::string* errorOut) {
	out = FsmpJson();
	std::string error;
	// Editors on Windows put a byte order mark in front, which isn't JSON
	const bool bom = text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF && static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF;
	const std::string body = bom ? text.substr(3) : std::string();
	JsonReader reader(bom ? body : text);
	if (!reader.Read(out, error)) {
		if (errorOut)
			*errorOut = error;
		return false;
	}
	return true;
}

std::string FsmpJson::Write(int indent) const {
	const std::string pad(static_cast<size_t>(indent) * 2, ' ');
	const std::string innerPad(static_cast<size_t>(indent + 1) * 2, ' ');

	switch (type) {
		case Type::Null: return "null";
		case Type::Bool: return boolean ? "true" : "false";
		case Type::Number: return FormatNumber(number, integer);
		case Type::String: return Quote(text);
		case Type::Array: {
			if (items.empty())
				return "[]";
			std::string out = "[\n";
			for (size_t i = 0; i < items.size(); i++)
				out += innerPad + items[i].Write(indent + 1) + (i + 1 < items.size() ? ",\n" : "\n");
			return out + pad + "]";
		}
		case Type::Object: {
			if (members.empty())
				return "{}";
			std::string out = "{\n";
			for (size_t i = 0; i < members.size(); i++)
				out += innerPad + Quote(members[i].first) + ": " + members[i].second.Write(indent + 1) + (i + 1 < members.size() ? ",\n" : "\n");
			return out + pad + "}";
		}
	}
	return "null";
}

const FsmpJson* FsmpJson::Find(const std::string& key) const {
	for (auto& member : members)
		if (member.first == key)
			return &member.second;
	return nullptr;
}

FsmpJson* FsmpJson::Find(const std::string& key) {
	return const_cast<FsmpJson*>(static_cast<const FsmpJson*>(this)->Find(key));
}

FsmpJson& FsmpJson::Member(const std::string& key) {
	if (FsmpJson* found = Find(key))
		return *found;

	type = Type::Object;
	members.emplace_back(key, FsmpJson());
	return members.back().second;
}

const FsmpJson* FsmpJson::FindPath(const std::string& path) const {
	const size_t dot = path.find('.');
	if (dot == std::string::npos)
		return Find(path);

	const FsmpJson* section = Find(path.substr(0, dot));
	return section ? section->FindPath(path.substr(dot + 1)) : nullptr;
}

FsmpJson& FsmpJson::MemberPath(const std::string& path) {
	const size_t dot = path.find('.');
	if (dot == std::string::npos)
		return Member(path);

	FsmpJson& section = Member(path.substr(0, dot));
	section.type = Type::Object;
	return section.MemberPath(path.substr(dot + 1));
}

void FsmpJson::MergeFrom(const FsmpJson& other) {
	if (other.type != Type::Object || type != Type::Object) {
		*this = other;
		return;
	}

	for (auto& [key, value] : other.members) {
		FsmpJson& mine = Member(key);
		if (value.type == Type::Object && mine.type == Type::Object)
			mine.MergeFrom(value);
		else
			mine = value;
	}
}

const std::vector<FsmpSettingInfo>& FsmpSettings() {
	using Kind = FsmpSettingInfo::Kind;
	static const std::vector<FsmpSettingInfo> settings{
		{"solver.numIterations", "Simulation quality", "Solver iterations",
		 "How many times each step works out the joints and contacts. More is stiffer and more exact, and costs more CPU.", Kind::Int, 4, 128, true, 16},
		{"solver.erp", "Simulation quality", "ERP",
		 "How hard each step pulls joints and contacts that drifted apart back into place (error reduction).", Kind::Float, 0.01, 1.0, true, 0.2},
		{"solver.min-fps", "Simulation frequency", "Simulation frequency (min-fps)",
		 "Steps per second: a step lasts at most 1/this. FSMP warns against going below 60. Higher is smoother and costs more.", Kind::Int, 1, 300, true, 60},
		{"solver.maxSubSteps", "Simulation frequency", "Max sub-steps",
		 "Steps a frame at most. Below (min-fps / this) frames per second the physics falls behind real time.", Kind::Int, 1, 60, true, 4},
		{"smp.useRealTime", "Simulation frequency", "Use real time",
		 "Follow the real clock instead of the game's (which slows down in slow time). The preview always follows the real clock.", Kind::Bool, 0, 1, false, 1},
		{"smp.clampRotations", "Rotation limits", "Limit rotation speed",
		 "Turn the physics slowly through big quick turns instead of all at once, against explosions. In the game only for the player with a weapon "
		 "out; the preview applies it to the camera's turn.",
		 Kind::Bool, 0, 1, true, 1},
		{"smp.rotationSpeedLimit", "Rotation limits", "Rotation speed limit (rad/s)", "The fastest turn while the rotation speed is limited, in radians a second.",
		 Kind::Float, 0, 100, true, 10},
		{"smp.unclampedResets", "Rotation limits", "Reset on big unlimited turns",
		 "Without the limit above: start the physics over on a big turn, instead of simulating the whole swing.", Kind::Bool, 0, 1, true, 1},
		{"smp.unclampedResetAngle", "Rotation limits", "Reset angle", "How big a turn starts the physics over, without the limit.", Kind::Float, 0, 360, true, 130},
		{"wind.enabled", "Wind", "FSMP wind", "FSMP's own wind on the physics. Off, the preview's wind does nothing either.", Kind::Bool, 0, 1, true, 1},
		{"wind.windStrength", "Wind", "Wind strength",
		 "The base wind strength (gravity is 9.8). The preview's wind slider stands for the weather's wind at the default 2.", Kind::Float, 0, 1000, true, 2},
		{"wind.distanceForNoWind", "Wind", "Distance for no wind", "How close to something that blocks the wind there is none. Game only.", Kind::Float, 0, 10000, false, 50},
		{"wind.distanceForMaxWind", "Wind", "Distance for full wind", "How far from something that blocks the wind it blows fully. Game only.", Kind::Float, 0, 10000, false, 2000},
		{"smp.budgetMs", "Performance (game)", "Frame time budget (ms)",
		 "How many ms a frame the physics may take before FSMP simulates fewer actors. The FSMP page measures the preview's actor against it.", Kind::Float, 0.1, 20, false, 3},
		{"smp.autoAdjustMaxSkeletons", "Performance (game)", "Auto-adjust the actors simulated", "Simulate fewer actors to stay within the budget above.",
		 Kind::Bool, 0, 1, false, 1},
		{"smp.maximumActiveSkeletons", "Performance (game)", "Most actors simulated", "How many actors get physics at the same time at most, the player included.",
		 Kind::Int, 0, 200, false, 5},
		{"smp.sampleSize", "Performance (game)", "Adjustment speed (samples)", "How many frames the auto-adjustment averages. More is smoother and slower to react.",
		 Kind::Int, 1, 50, false, 1},
		{"smp.minCullingDistance", "Performance (game)", "Always-on distance", "Actors closer than this always get physics, even off screen.", Kind::Float, 0, 10000, false, 500},
		{"smp.minScreenSizePercent", "Performance (game)", "Smallest on screen (%)", "Skip actors smaller than this part of the screen's height. 0: never.",
		 Kind::Float, 0, 100, false, 0},
		{"smp.disable1stPersonViewPhysics", "Performance (game)", "No physics in first person", "Skip the player's physics in first person view.", Kind::Bool, 0, 1, false, 1},
		{"smp.disableSMPHairWhenWigEquipped", "Performance (game)", "No hair physics under a wig", "Skip hair physics when an armor takes the hair slots.", Kind::Bool, 0, 1, false, 1},
		{"smp.hideSMPHairWhenInvisible", "Performance (game)", "Hide SMP hair when invisible", "Hide physics hair while the actor is invisible.", Kind::Bool, 0, 1, false, 0},
		{"smp.skipDeadActors", "Performance (game)", "Skip dead actors", "No physics for dead actors other than the player.", Kind::Bool, 0, 1, false, 0},
		{"smp.logLevel", "Performance (game)", "Log level", "0 fatal, 1 error, 2 warning, 3 message, 4 verbose, 5 debug.", Kind::Int, 0, 5, false, 0},
	};
	return settings;
}

const FsmpSettingInfo* FindFsmpSetting(const std::string& key) {
	for (auto& setting : FsmpSettings())
		if (key == setting.key)
			return &setting;
	return nullptr;
}

} // namespace BodyPhysics
