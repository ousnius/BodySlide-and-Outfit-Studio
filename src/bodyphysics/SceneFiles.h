/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "utils/PlatformUtil.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <string>

#include <wx/filename.h>
#include <wx/log.h>

// The file helpers the scene's sources share
namespace BodyPhysics::SceneFiles {

inline std::string Lower(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return s;
}

inline bool ReadTextFile(const std::string& fileName, std::string& text) {
	std::fstream file;
	PlatformUtil::OpenFileStream(file, fileName, std::ios::in | std::ios::binary);
	if (!file.is_open())
		return false;

	std::ostringstream content;
	content << file.rdbuf();
	text = content.str();
	return true;
}

inline bool WriteTextFile(const std::string& fileName, const std::string& text, std::string& errorOut) {
	const wxFileName name(wxString::FromUTF8(fileName));
	if (!wxFileName::DirExists(name.GetPath()) && !wxFileName::Mkdir(name.GetPath(), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL)) {
		errorOut = "The folder couldn't be made: " + std::string(name.GetPath().ToUTF8().data());
		return false;
	}

	std::fstream file;
	PlatformUtil::OpenFileStream(file, fileName, std::ios::out | std::ios::binary | std::ios::trunc);
	if (!file.is_open()) {
		errorOut = "The file couldn't be written: " + fileName;
		return false;
	}

	file.write(text.data(), static_cast<std::streamsize>(text.size()));
	file.close();
	if (file.fail()) {
		errorOut = "The file couldn't be written: " + fileName;
		return false;
	}

	wxLogMessage("Saved '%s'.", wxString::FromUTF8(fileName));
	return true;
}

inline std::string FileNameOf(const std::string& path) {
	return wxFileName(wxString::FromUTF8(path)).GetFullName().ToUTF8().data();
}

inline std::string WithSeparator(std::string folder) {
	if (!folder.empty() && folder.back() != '\\' && folder.back() != '/')
		folder += '\\';
	return folder;
}

// A path a NIF links (an SMP XML) as one below the game's Data folder: the links in the wild have forward slashes, a
// leading slash, or "Data\" in front, which the game accepts
inline std::string DataRelativePath(std::string path) {
	std::replace(path.begin(), path.end(), '/', '\\');
	while (!path.empty() && path.front() == '\\')
		path.erase(0, 1);
	if (Lower(path).rfind("data\\", 0) == 0)
		path.erase(0, 5);
	return path;
}

inline bool IsSamePath(const std::string& a, const std::string& b) {
	if (a.empty() || b.empty())
		return false;
	return wxFileName(wxString::FromUTF8(a)).SameAs(wxFileName(wxString::FromUTF8(b)));
}

// Whether the file is in the folder or below it
inline bool IsInFolder(const std::string& fileName, const std::string& folder) {
	if (folder.empty())
		return false;

	wxFileName file(wxString::FromUTF8(fileName));
	file.Normalize(wxPATH_NORM_DOTS | wxPATH_NORM_ABSOLUTE | wxPATH_NORM_CASE);
	wxFileName dir = wxFileName::DirName(wxString::FromUTF8(folder));
	dir.Normalize(wxPATH_NORM_DOTS | wxPATH_NORM_ABSOLUTE | wxPATH_NORM_CASE);
	return file.GetFullPath().StartsWith(dir.GetFullPath());
}

// The file's path below the folder, like SKSE\Plugins\X.txt; empty if it isn't in it
inline std::string PathBelow(const std::string& fileName, const std::string& folder) {
	if (!IsInFolder(fileName, folder))
		return {};

	wxFileName file(wxString::FromUTF8(fileName));
	file.Normalize(wxPATH_NORM_DOTS | wxPATH_NORM_ABSOLUTE);
	wxFileName dir = wxFileName::DirName(wxString::FromUTF8(folder));
	dir.Normalize(wxPATH_NORM_DOTS | wxPATH_NORM_ABSOLUTE);
	const wxString full = file.GetFullPath();
	const wxString base = dir.GetFullPath();
	return std::string(full.Mid(base.length()).ToUTF8().data());
}

} // namespace BodyPhysics::SceneFiles
