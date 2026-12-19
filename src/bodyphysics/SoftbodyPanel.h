/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "ActorScene.h"

#include <functional>
#include <string>
#include <vector>

#include <wx/wx.h>
#include <wx/scrolwin.h>

// The left panel's page for GT Softbody: its bodies, whose own XML is their SMP physics, the Softbody presets (the XMLs
// its spell menu swaps in the game), its collision objects, and the simulation. The bone values are edited on the SMP
// page, which the button opens on the Softbody XML.
class SoftbodyPanel : public wxScrolledWindow {
public:
	SoftbodyPanel(wxWindow* parent, BodyPhysics::ActorScene* scene);

	// Shows what the scene has
	void Sync();

	// Called to open the SMP page on the Softbody XML
	std::function<void()> onEditBones;
	// Called after a preset file was chosen, which is what the File menu's SMP preset is too
	std::function<void(const std::string& path)> onPresetChosen;

private:
	BodyPhysics::ActorScene* scene = nullptr;

	wxChoice* bodyChoice = nullptr;
	wxChoice* presetChoice = nullptr;
	wxChoice* objectChoice = nullptr;
	wxStaticText* statusText = nullptr;
	wxStaticText* noBodyText = nullptr;

	std::vector<std::string> bodies;
	std::vector<std::string> presets;
	std::vector<std::string> objects;
	bool syncing = false;

	void OnBody();
	void OnPreset();
	void OnObject();
};
