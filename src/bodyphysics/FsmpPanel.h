/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "ActorScene.h"

#include <string>
#include <vector>

#include <wx/wx.h>
#include <wx/scrolwin.h>
#include <wx/spinctrl.h>
#include <wx/timer.h>

// The left panel's page for FSMP, the HDT-SMP the game runs: how much the simulation costs and how it steps, FSMP's
// presets, and the settings of its configs.json, which the preview's simulation uses as the game does
class FsmpPanel : public wxScrolledWindow {
public:
	FsmpPanel(wxWindow* parent, BodyPhysics::ActorScene* scene);
	~FsmpPanel() override;

	// Shows the settings as the scene has them
	void Sync();
	// Asks where to and saves FSMP's settings. False if cancelled or it failed.
	bool SaveSettings();
	// Asks whether to save changed settings. False if the user cancelled.
	bool SaveOrDiscard();

private:
	struct SettingRow {
		std::string key;
		wxCheckBox* check = nullptr;
		wxSpinCtrlDouble* spin = nullptr;
	};

	BodyPhysics::ActorScene* scene = nullptr;
	wxStaticText* sourceLabel = nullptr;
	wxChoice* presetChoice = nullptr;
	wxStaticText* loadText = nullptr;
	wxStaticText* stepText = nullptr;
	wxStaticText* sizeText = nullptr;
	std::vector<SettingRow> rows;
	std::vector<std::string> presetNames;
	wxTimer statsTimer;
	bool syncing = false;

	void FillPresets();
	void UpdateStats();
	void OnSetting(const SettingRow& row);
};
