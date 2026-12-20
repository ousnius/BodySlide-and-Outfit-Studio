/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "BodyPhysicsApp.h"
#include "BodyPhysicsFrame.h"
#include "FSEngine/FSManager.h"
#include "files/wxDDSImage.h"
#include "ui/AppSetup.h"
#include "ui/SettingsDialogShared.h"
#include "utils/GameUtil.h"
#include "utils/TargetGame.h"

#include <fstream>
#include <string>

#include <wx/dir.h>
#include <wx/dirdlg.h>
#include <wx/filename.h>
#include <wx/msgdlg.h>
#include <wx/stdpaths.h>

// The settings the shared code reads. Filled from BodySlide's Config.xml, which is never written back.
ConfigurationManager Config;
ConfigurationManager BodyPhysicsConfig;

wxIMPLEMENT_APP(BodyPhysicsApp);

BodyPhysicsApp::~BodyPhysicsApp() {
	delete locale;
	locale = nullptr;

	FSManager::del();
}

bool BodyPhysicsApp::OnInit() {
	if (!wxApp::OnInit())
		return false;

	appDir = wxFileName(wxStandardPaths::Get().GetExecutablePath()).GetPath().ToUTF8().data();

	BodyPhysicsConfig.LoadConfig(appDir + "/BodyPhysics.xml", "BodyPhysicsConfig");

	logger.Initialize(BodyPhysicsConfig.GetIntValue("LogLevel", 3), appDir + "/Log_BP.txt");
	wxLogMessage("Initializing BodyPhysics...");
	wxLogMessage("Executable directory: %s", wxString::FromUTF8(appDir));

#ifdef NDEBUG
	wxHandleFatalExceptions();
#endif

	wxInitAllImageHandlers();
	wxImage::AddHandler(new wxDDSHandler);

	if (!FindBodySlide())
		return false;

	InitConfig();

#ifdef __WXMSW__
	SetAppearance(SettingsDialogShared::GetConfiguredAppearance(Config));
#endif

	// The textures of the meshes are often kept in the game's archives
	GameUtil::InitArchives();

	frame = new BodyPhysicsFrame();
	frame->Show();
	SetTopWindow(frame);

	wxLogMessage("BodyPhysics initialized.");
	return true;
}

int BodyPhysicsApp::OnExit() {
	return wxApp::OnExit();
}

std::string BodyPhysicsApp::GetGameDataPath() const {
	return Config["GameDataPath"];
}

void BodyPhysicsApp::SaveSettings() {
	BodyPhysicsConfig.SaveConfig(appDir + "/BodyPhysics.xml", "BodyPhysicsConfig");
}

bool BodyPhysicsApp::IsBodySlideFolder(const wxString& path) {
	if (path.empty())
		return false;

	wxFileName config(path, "Config.xml");
	return config.FileExists() || wxFileName::DirExists(path + wxFILE_SEP_PATH + "SliderSets");
}

wxString BodyPhysicsApp::FindMo2Instance() const {
	// Installed as a Mod Organizer mod, the program is in <instance>\mods\<mod>\CalienteTools\BodyPhysics, or seen in
	// the game's Data folder, which may be inside the instance too
	wxFileName folder = wxFileName::DirName(wxString::FromUTF8(appDir));
	for (int up = 0; up < 6 && folder.GetDirCount() > 0; up++) {
		folder.RemoveLastDir();
		if (wxFileName(folder.GetPath(), "ModOrganizer.ini").FileExists())
			return folder.GetPath();
	}

	// Set by hand for a copy run from elsewhere
	const wxString saved = wxString::FromUTF8(BodyPhysicsConfig["Saves/Mo2Instance"]);
	if (!saved.empty() && wxFileName(saved, "ModOrganizer.ini").FileExists())
		return saved;

	// A global instance keeps its ModOrganizer.ini in %LOCALAPPDATA%\ModOrganizer\<name>: the one whose game is the
	// one in use. Looked for once.
	static bool looked = false;
	static wxString global;
	if (!looked && !Config["GameDataPath"].empty()) {
		looked = true;
		wxFileName game = wxFileName::DirName(wxString::FromUTF8(Config["GameDataPath"]));
		if (game.GetDirCount() > 0)
			game.RemoveLastDir();
		const wxString gameFolder = game.GetPath();
		const wxString root = wxStandardPaths::Get().GetUserLocalDataDir().BeforeLast('\\') + "\\ModOrganizer";
		wxDir dir(root);
		wxString name;
		for (bool more = !gameFolder.empty() && wxDirExists(root) && dir.IsOpened() && dir.GetFirst(&name, wxEmptyString, wxDIR_DIRS); more && global.empty(); more = dir.GetNext(&name)) {
			std::ifstream file(wxFileName(root + "\\" + name, "ModOrganizer.ini").GetFullPath().fn_str());
			std::string line;
			std::string base;
			std::string mods;
			bool sameGame = false;
			while (std::getline(file, line)) {
				if (!line.empty() && line.back() == '\r')
					line.pop_back();
				if (line.compare(0, 15, "base_directory=") == 0)
					base = line.substr(15);
				else if (line.compare(0, 14, "mod_directory=") == 0)
					mods = line.substr(14);
				if (line.compare(0, 9, "gamePath=") != 0)
					continue;
				// gamePath=@ByteArray(D:\\Games\\Skyrim) or a plain path
				wxString path = wxString::FromUTF8(line.substr(9));
				path.Trim();
				if (path.StartsWith("@ByteArray(") && path.EndsWith(")"))
					path = path.Mid(11, path.length() - 12);
				path.Replace("\\\\", "\\");
				path.Replace("/", "\\");
				sameGame = wxFileName::DirName(path).SameAs(wxFileName::DirName(gameFolder));
			}

			// Only the instance BodyPhysics is installed in: one left on the disk for the same game, with the
			// tools installed another way, isn't where the game reads from
			if (!sameGame)
				continue;
			if (base.empty())
				base = (root + "\\" + name).ToUTF8().data();
			if (mods.empty())
				mods = base + "\\mods";
			const size_t at = mods.find("%BASE_DIR%");
			if (at != std::string::npos)
				mods.replace(at, 10, base);
			wxString modsFolder = wxString::FromUTF8(mods);
			modsFolder.Replace("/", "\\");
			modsFolder.Replace("\\\\", "\\");
			if (!modsFolder.EndsWith("\\"))
				modsFolder += "\\";
			if (wxString::FromUTF8(appDir).Lower().StartsWith(modsFolder.Lower()))
				global = root + "\\" + name;
		}
		if (!global.empty())
			wxLogMessage("Mod Organizer instance (global): %s", global);
	}
	return global;
}

wxString BodyPhysicsApp::FindMo2ModsFolder() const {
	const wxString instance = FindMo2Instance();
	if (instance.empty())
		return {};

	// mod_directory=D:/Games/X/mods, when it isn't the instance's mods folder
	std::ifstream file(wxFileName(instance, "ModOrganizer.ini").GetFullPath().fn_str());
	std::string line;
	std::string mods;
	std::string base;
	while (std::getline(file, line)) {
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		const std::string key = "mod_directory=";
		const std::string baseKey = "base_directory=";
		if (line.compare(0, key.size(), key) == 0) {
			mods = line.substr(key.size());
		}
		else if (line.compare(0, baseKey.size(), baseKey) == 0) {
			base = line.substr(baseKey.size());
		}
	}

	// base_directory= moves the instance's folders, and %BASE_DIR% stands for it
	if (base.empty())
		base = instance.ToUTF8().data();
	if (mods.empty())
		mods = base + "\\mods";
	const std::string token = "%BASE_DIR%";
	const size_t at = mods.find(token);
	if (at != std::string::npos)
		mods.replace(at, token.size(), base);

	wxString path = wxString::FromUTF8(mods);
	path.Replace("/", "\\");
	// Written by Qt, a backslash may be doubled
	path.Replace("\\\\", "\\");
	return path;
}

wxString BodyPhysicsApp::FindMo2OverwriteFolder() const {
	const wxString instance = FindMo2Instance();
	if (instance.empty())
		return {};

	// overwrite_directory=%BASE_DIR%/overwrite, with base_directory= the instance's folder unless it says otherwise
	std::string base;
	std::string overwrite;
	std::ifstream file(wxFileName(instance, "ModOrganizer.ini").GetFullPath().fn_str());
	std::string line;
	while (std::getline(file, line)) {
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		const std::string baseKey = "base_directory=";
		const std::string overwriteKey = "overwrite_directory=";
		if (line.compare(0, baseKey.size(), baseKey) == 0)
			base = line.substr(baseKey.size());
		else if (line.compare(0, overwriteKey.size(), overwriteKey) == 0)
			overwrite = line.substr(overwriteKey.size());
	}

	if (base.empty())
		base = instance.ToUTF8().data();

	if (overwrite.empty())
		return wxString::FromUTF8(base) + "\\overwrite";

	const std::string token = "%BASE_DIR%";
	const size_t at = overwrite.find(token);
	if (at != std::string::npos)
		overwrite.replace(at, token.size(), base);

	wxString path = wxString::FromUTF8(overwrite);
	path.Replace("/", "\\");
	return path;
}

wxString BodyPhysicsApp::FindBodySlideThroughMo2() const {
	// Installed as a Mod Organizer mod, the program is in <instance>\mods\<mod>\CalienteTools\BodyPhysics. Mod Organizer
	// may start it from there rather than from the game's Data folder, whose BodySlide folder it then still shows.
	wxFileName folder = wxFileName::DirName(wxString::FromUTF8(appDir));
	for (int up = 0; up < 6 && folder.GetDirCount() > 0; up++) {
		folder.RemoveLastDir();

		wxFileName ini(folder.GetPath(), "ModOrganizer.ini");
		if (!ini.FileExists())
			continue;

		std::ifstream file(ini.GetFullPath().fn_str());
		std::string line;
		while (std::getline(file, line)) {
			// gamePath=@ByteArray(D:\\Games\\Skyrim Special Edition)
			const std::string key = "gamePath=";
			if (line.compare(0, key.size(), key) != 0)
				continue;

			std::string path = line.substr(key.size());
			const std::string byteArray = "@ByteArray(";
			if (path.compare(0, byteArray.size(), byteArray) == 0 && path.back() == ')')
				path = path.substr(byteArray.size(), path.size() - byteArray.size() - 1);

			for (size_t pos = path.find("\\\\"); pos != std::string::npos; pos = path.find("\\\\", pos + 1))
				path.erase(pos, 1);

			return wxString::FromUTF8(path) + "\\Data\\CalienteTools\\BodySlide";
		}
		break;
	}

	return {};
}

bool BodyPhysicsApp::FindBodySlide() {
	// BodyPhysics sits next to BodySlide in CalienteTools. Started from Mod Organizer, that folder shows the files of
	// every enabled mod, BodySlide's settings in the overwrite folder among them.
	wxFileName sibling = wxFileName::DirName(wxString::FromUTF8(appDir));
	sibling.RemoveLastDir();
	sibling.AppendDir("BodySlide");

	const wxString candidates[] = {wxString::FromUTF8(BodyPhysicsConfig["BodySlidePath"]), sibling.GetPath(), FindBodySlideThroughMo2()};
	for (auto& candidate : candidates) {
		if (IsBodySlideFolder(candidate)) {
			bodySlidePath = candidate.ToUTF8().data();
			wxLogMessage("BodySlide folder: %s", candidate);
			return true;
		}
	}

	wxMessageBox(_("BodyPhysics reads the bodies, presets and settings of BodySlide, but couldn't find BodySlide next to it.\n\n"
				   "Choose BodySlide's folder (CalienteTools\\BodySlide in the game's Data folder) next."),
				 _("BodyPhysics"),
				 wxOK | wxICON_INFORMATION);

	while (true) {
		wxDirDialog dlg(nullptr, _("Choose BodySlide's folder"), sibling.GetPath(), wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
		if (dlg.ShowModal() != wxID_OK)
			return false;

		if (IsBodySlideFolder(dlg.GetPath())) {
			bodySlidePath = dlg.GetPath().ToUTF8().data();
			BodyPhysicsConfig.SetValue("BodySlidePath", bodySlidePath);
			SaveSettings();
			wxLogMessage("BodySlide folder: %s", dlg.GetPath());
			return true;
		}

		wxMessageBox(_("That folder has neither a Config.xml nor a SliderSets folder of BodySlide."), _("BodyPhysics"), wxOK | wxICON_WARNING);
	}
}

void BodyPhysicsApp::InitConfig() {
	// BodySlide's settings, for the game data folder, the lights and the colors. Only read: none of the changes
	// below are ever written to BodySlide's Config.xml.
	if (Config.LoadConfig(bodySlidePath + "/Config.xml") != 0)
		wxLogWarning("BodySlide's Config.xml couldn't be read, so the defaults are used.");

	AppSetup::SetSharedConfigDefaults();
	AppSetup::SetGameRegistryDefaults();

	// The shared code finds the shaders and the reference skeletons under AppDir, and the projects under ProjectPath
	Config.SetValue("AppDir", appDir);
	Config.SetValue("ProjectPath", bodySlidePath);

	// CBPC is for Skyrim Special Edition
	Config.SetValue("TargetGame", static_cast<int>(SKYRIMSE));
	Config.SetValue("Anim/DefaultSkeletonReference", "res/skeleton_female_sse.nif");
	Config.SetValue("Anim/SkeletonRootName", "NPC Root [Root]");

	// The game data folder: BodyPhysics' own setting, BodySlide's, the Data folder that BodySlide's folder is in,
	// and the registry last
	// A folder that isn't there doesn't count: a setting left from a game that was moved would win over the right one
	auto existing = [](const std::string& path) { return !path.empty() && wxDirExists(wxString::FromUTF8(path)) ? path : std::string(); };

	std::string dataPath = existing(BodyPhysicsConfig["GameDataPath"]);
	if (dataPath.empty())
		dataPath = existing(Config["GameDataPaths/SkyrimSpecialEdition"]);
	if (dataPath.empty())
		dataPath = existing(Config["GameDataPath"]);
	if (dataPath.empty()) {
		wxFileName data = wxFileName::DirName(wxString::FromUTF8(bodySlidePath));
		data.RemoveLastDir();
		data.RemoveLastDir();
		if (data.GetDirCount() > 0 && data.GetDirs().Last().IsSameAs("Data", false))
			dataPath = existing(data.GetPath(wxPATH_GET_VOLUME | wxPATH_GET_SEPARATOR).ToUTF8().data());
	}
	if (dataPath.empty())
		dataPath = existing(GameUtil::GetRegistryDataPath(SKYRIMSE).ToUTF8().data());

	// Without it nothing loads and a save would have nowhere to go, so it's asked for and kept
	if (dataPath.empty()) {
		wxDirDialog dlg(nullptr,
						_("BodyPhysics couldn't find the game's Data folder. Choose it (the folder with Skyrim.esm):"),
						wxEmptyString,
						wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
		if (dlg.ShowModal() == wxID_OK) {
			dataPath = dlg.GetPath().ToUTF8().data();
			BodyPhysicsConfig.SetValue("GameDataPath", dataPath);
		}
	}

	if (!dataPath.empty() && dataPath.back() != '\\' && dataPath.back() != '/')
		dataPath += "\\";

	Config.SetValue("GameDataPath", dataPath);
	Config.SetValue("GameDataPaths/SkyrimSpecialEdition", dataPath);

	if (dataPath.empty())
		wxLogWarning("No game data folder was found.");
	else
		wxLogMessage("Game data folder: %s", wxString::FromUTF8(dataPath));
}
