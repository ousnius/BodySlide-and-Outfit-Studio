/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include <functional>
#include <string>

#include <wx/timer.h>
#include <wx/wx.h>

// Where the physics comes from: what the program starts with, and what the File menu's Open items set
struct PhysicsChoice {
	enum class Kind { LoadOrder, Preset, Last, None };
	Kind kind = Kind::LoadOrder;
	// For a preset: the folder or the file
	std::string path;
};

// The paths last loaded, kept in the settings: CBPC's preset (a folder or a CBPConfig file), its collision file, SMP's
struct LastPhysics {
	std::string cbpc;
	std::string collision;
	std::string smp;
	bool none = false;

	static LastPhysics Read();
	void Write() const;
	bool IsLoadOrder() const { return !none && cbpc.empty() && collision.empty() && smp.empty(); }
	std::string Describe() const;
};

// Asked when the program starts, before the actor loads: the meshes always load, the physics as chosen
class PhysicsSourceDialog : public wxDialog {
public:
	PhysicsSourceDialog(wxWindow* parent, const std::string& dataFolder);

	PhysicsChoice GetChoice() const;
	bool GetAskAgain() const { return askCheck->GetValue(); }

	// Opens the library of the presets installed in Mod Organizer and returns the one picked, empty for none
	std::function<std::string(wxWindow*)> pickFromLibrary;

private:
	wxRadioButton* loadOrderRadio = nullptr;
	wxRadioButton* presetRadio = nullptr;
	wxRadioButton* lastRadio = nullptr;
	wxRadioButton* noneRadio = nullptr;
	wxTextCtrl* pathText = nullptr;
	wxStaticText* contentsText = nullptr;
	wxCheckBox* askCheck = nullptr;
	wxButton* libraryButton = nullptr;
	wxTimer describeTimer;

	void Browse(bool folder);
	void DescribePath();
};
