/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "utils/ConfigurationManager.h"
#include "utils/Log.h"

#include <string>

#include <wx/app.h>
#include <wx/intl.h>
#include <wx/window.h>

class BodyPhysicsFrame;

// BodyPhysics' own settings, in BodyPhysics.xml next to the program. BodySlide's Config.xml is only read.
extern ConfigurationManager BodyPhysicsConfig;

// BodyPhysics previews a body with its head and hair and tunes its physics: for now the CBPC collision shapes
// and the CBPC bounce physics. It reads the bodies, presets and settings of the BodySlide installation next to it
// and never writes any of BodySlide's files.
class BodyPhysicsApp : public wxApp {
public:
	~BodyPhysicsApp() override;

	bool OnInit() override;
	int OnExit() override;

	// The folder with BodySlide's settings and projects (Config.xml, SliderSets, SliderPresets, ...)
	const std::string& GetBodySlidePath() const { return bodySlidePath; }
	const std::string& GetAppDir() const { return appDir; }
	// The game's data folder, as BodySlide has it
	std::string GetGameDataPath() const;

	void SaveSettings();

	// The folder of the Mod Organizer instance this runs in (where ModOrganizer.ini is), and its mods folder. Empty
	// without one.
	wxString FindMo2Instance() const;
	wxString FindMo2ModsFolder() const;
	// The instance's overwrite folder, where Mod Organizer puts files written to the game's Data folder. Empty without
	// an instance.
	wxString FindMo2OverwriteFolder() const;

private:
	BodyPhysicsFrame* frame = nullptr;
	Log logger;
	wxLocale* locale = nullptr;
	std::string appDir;
	std::string bodySlidePath;

	// Finds BodySlide's folder next to this one, at the saved place, or asks for it
	bool FindBodySlide();
	// BodySlide's folder in the game's Data folder of the Mod Organizer instance this is installed in, if it is
	wxString FindBodySlideThroughMo2() const;
	static bool IsBodySlideFolder(const wxString& path);
	// Puts BodySlide's settings into Config for this session, with what BodyPhysics needs set over them
	void InitConfig();
};

wxDECLARE_APP(BodyPhysicsApp);
