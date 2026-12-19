/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "ActorScene.h"

#include <string>
#include <vector>

#include <wx/wx.h>

// The genitals, a part of the body: the CBPC and the SMP pages each have one of these, showing the same choice, and
// their erection and angle like SOS and TNG pose them
class GenitalPanel : public wxPanel {
public:
	GenitalPanel(wxWindow* parent, BodyPhysics::ActorScene* scene);
	~GenitalPanel() override;

	// Shows the choices and what the scene wears
	void Sync();
	// Every panel there is
	static void SyncAll();
	// Wears what was worn last time for the actor's sex
	static void LoadSaved(BodyPhysics::ActorScene* scene);

private:
	BodyPhysics::ActorScene* scene = nullptr;
	wxChoice* choice = nullptr;
	wxBoxSizer* poseRow = nullptr;
	wxSlider* erectionSlider = nullptr;
	wxSlider* angleSlider = nullptr;
	wxStaticText* erectionText = nullptr;
	wxStaticText* angleText = nullptr;
	std::vector<std::string> ids;
	bool syncing = false;
};
