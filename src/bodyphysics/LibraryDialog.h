/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include <string>
#include <vector>

#include <wx/wx.h>

class wxListCtrl;

namespace BodyPhysics {
class ActorScene;
}

// A mod installed in Mod Organizer with body physics: CBPC configs and collisions, body SMP XMLs, Softbody XMLs
struct LibraryEntry {
	std::string mod;
	std::string folder;
	// In the profile's mod list: 1 enabled, 0 disabled, -1 not in it
	int enabled = -1;
	int cbpcPhysics = 0;
	int cbpcCollisions = 0;
	int smpXmls = 0;
	bool softbody = false;
	// The body XMLs found, below the mod's folder
	std::vector<std::string> xmls;
};

// The library is scanned the first time it's needed and kept in BodyPhysicsLibrary.txt next to the program, until
// Rescan
class PresetLibrary {
public:
	// The cached entries, scanning when there's no cache yet (with a progress dialog on the parent)
	static const std::vector<LibraryEntry>& Get(wxWindow* parent, bool rescan = false);

private:
	static std::vector<LibraryEntry> Scan(wxWindow* parent, bool* aborted = nullptr);
	static bool ReadCache(std::vector<LibraryEntry>& entries);
	static void WriteCache(const std::vector<LibraryEntry>& entries);
};

// Lists the library to open one of its presets: the mod's folder, or one of its XMLs
class LibraryDialog : public wxDialog {
public:
	LibraryDialog(wxWindow* parent);

	// The path of the preset picked, empty for none
	static std::string Pick(wxWindow* parent, BodyPhysics::ActorScene* scene);
	std::string GetPicked() const { return picked; }

private:
	wxTextCtrl* filterText = nullptr;
	wxCheckBox* disabledCheck = nullptr;
	wxCheckBox* cbpcCheck = nullptr;
	wxCheckBox* smpCheck = nullptr;
	wxListCtrl* list = nullptr;
	wxChoice* xmlChoice = nullptr;
	wxStaticText* countText = nullptr;
	std::vector<const LibraryEntry*> shown;
	std::string picked;

	void Fill();
	const LibraryEntry* Selected() const;
	void OnSelected();
	void Accept();
};
