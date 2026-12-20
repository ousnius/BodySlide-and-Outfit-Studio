/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include <memory>
#include <string>

#include "PhysicsSourceDialog.h"

#include <wx/wx.h>

class wxNotebook;
class wxSplitterWindow;
class wxSpinCtrl;
class SubPages;
class ActorPanel;
class CbpcPanel;
class FsmpPanel;
class OutfitPanel;
class SmpPanel;
class SoftbodyPanel;
class SceneView;

namespace BodyPhysics {
class ActorScene;
}
class BodyPhysicsMcp;

// BodyPhysics' window: the tuning pages on the left, the actor on the right
class BodyPhysicsFrame : public wxFrame {
public:
	BodyPhysicsFrame();
	~BodyPhysicsFrame() override;

private:
	wxSplitterWindow* splitter = nullptr;
	// Three tabs: Actor (the body, its outfits), Physics (CBPC, SMP, Softbody) and Engine (the game's timing, FSMP)
	wxNotebook* notebook = nullptr;
	SubPages* actorPages = nullptr;
	SubPages* physicsPages = nullptr;
	wxPanel* enginePage = nullptr;
	wxSpinCtrl* gameFpsSpin = nullptr;
	wxStaticText* gameFpsFound = nullptr;
	wxTimer titleTimer;
	// Puts the mouse help back in the status bar after a note
	wxTimer noteTimer;
	SceneView* view = nullptr;
	ActorPanel* actorPanel = nullptr;
	OutfitPanel* outfitPanel = nullptr;
	SmpPanel* smpPanel = nullptr;
	CbpcPanel* cbpcPanel = nullptr;
	FsmpPanel* fsmpPanel = nullptr;
	SoftbodyPanel* softbodyPanel = nullptr;
	// The Softbody page: GT Softbody's choices above the SMP controls for its XML
	SmpPanel* softbodyPage = nullptr;
	// Shows the SMP and Softbody pages only while what they're for is installed
	void UpdatePhysicsPages();
	// The Softbody page wears a GT Softbody body and its collision object, the CBPC and SMP pages the body and SMP object
	// worn before: one kind of body physics at a time
	void ApplyPageBody();
	std::string plainBody;
	std::string plainObject;
	bool objectSwapped = false;
	std::unique_ptr<BodyPhysics::ActorScene> scene;
	std::unique_ptr<BodyPhysicsMcp> mcp;
	// Starts or stops the MCP server, and remembers it for the next start
	void SetMcpServer(bool on);
	wxMenuItem* undoItem = nullptr;
	wxMenuItem* redoItem = nullptr;

	void CreateMenus();
	// Saves every group with changes, asking once where to
	void SaveAll();
	// Writes a group's files as they are now into a folder of the user's choice
	void ExportGroup(int group);
	// Shows what Undo and Redo would do
	void SyncUndoMenu();
	// Undo and redo go to a text box being typed in, else to the scene
	void OnUndo(bool redo);
	// A second field in the status bar with the frame rate and the times of the parts of a frame
	void ShowFrameTimes(bool show);
	// Sets the actor up once the view can show it
	void OnViewReady();
	// Brings up the tab (and the page inside it) a panel is on
	void ShowPanel(wxWindow* panel);
	// The Engine tab's CBPC timing: the game's frame rate CBPC's steps are scaled by
	wxSizer* CreateEngineTiming(wxWindow* parent);
	void SyncGameFps();
	// "BodyPhysics", with what has changes not saved yet
	void UpdateTitle();

	/* Where the physics comes from */
	// Asks when the program starts (unless told not to), before the actor loads
	void ChoosePhysicsAtStart();
	// The dialog again, from the File menu
	void OpenPhysicsSource();
	void ApplyPhysicsChoice(const PhysicsChoice& choice);
	// CBPC's or SMP's preset alone: a folder or a file, or the load order with an empty path
	void OpenCbpc(bool folder);
	void SetCbpcSource(const std::string& path);
	void OpenSmp(bool folder, bool softbody);
	void SetSmpSource(const std::string& path);
	void ImportSmpXml();
	// Keeps what's loaded for "What was loaded last time"
	void RememberPhysics();
	// Asks to save what changed before other files are loaded; false to stay
	bool SaveOrDiscardPhysics();
	// The panels show what the scene has now
	void SyncPhysicsPanels();
	// The library of the presets installed in Mod Organizer: the path of the one picked, empty for none
	std::string PickFromLibrary(wxWindow* parent);
	void SaveWindowSettings();

	void OnClose(wxCloseEvent& event);
	void OnAbout(wxCommandEvent& event);
	// What BodyPhysics does and its main parts, a few pages
	void ShowIntro();
	// A note in the status bar for a few seconds, then the mouse help again
	void ShowNote(const wxString& note);
};
