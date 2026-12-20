/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "BodyPhysicsFrame.h"
#include "ActorPanel.h"
#include "ActorScene.h"
#include "BodyPhysicsApp.h"
#include "BodyPhysicsMcp.h"
#include "CbpcPanel.h"
#include "FsmpPanel.h"
#include "IntroDialog.h"
#include "GenitalPanel.h"
#include "OutfitPanel.h"
#include "LibraryDialog.h"
#include "PhysicsSourceDialog.h"
#include "SaveDialog.h"
#include "SceneView.h"
#include "SmpPanel.h"
#include "SoftbodyPanel.h"

#include <functional>
#include <vector>

#include <wx/aboutdlg.h>
#include <wx/dirdlg.h>
#include <wx/display.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/notebook.h>
#include <wx/simplebook.h>
#include <wx/spinctrl.h>
#include <wx/splitter.h>
#include <wx/tglbtn.h>

using namespace BodyPhysics;

// Pages on one tab, switched by a row of buttons above them
class SubPages : public wxPanel {
public:
	SubPages(wxWindow* parent, const std::string& inConfigKey)
		: wxPanel(parent)
		, configKey(inConfigKey) {
		buttonRow = new wxBoxSizer(wxHORIZONTAL);
		book = new wxSimplebook(this);
		wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);
		sizer->Add(buttonRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(4));
		sizer->Add(book, 1, wxEXPAND);
		SetSizer(sizer);
	}

	// The pages are made with Book() as their parent
	wxWindow* Book() const { return book; }

	void AddPage(wxWindow* page, const wxString& label, const wxString& tip) {
		wxToggleButton* button = new wxToggleButton(this, wxID_ANY, label);
		button->SetToolTip(tip);
		const size_t index = buttons.size();
		button->Bind(wxEVT_TOGGLEBUTTON, [this, index](wxCommandEvent&) { SetSelection(index); });
		buttons.push_back(button);
		buttonRow->Add(button, 1);
		book->AddPage(page, label);
		if (buttons.size() == 1)
			button->SetValue(true);
	}

	// The page picked last time, once all are added
	void RestoreSelection() {
		const int saved = BodyPhysicsConfig.GetIntValue(configKey, 0);
		if (saved >= 0 && static_cast<size_t>(saved) < buttons.size())
			SetSelection(static_cast<size_t>(saved));
	}

	void SetSelection(size_t index) {
		for (size_t i = 0; i < buttons.size(); i++)
			buttons[i]->SetValue(i == index);
		if (static_cast<int>(index) == book->GetSelection())
			return;
		book->ChangeSelection(index);
		BodyPhysicsConfig.SetValue(configKey, static_cast<int>(index));
		if (onChanged)
			onChanged(book->GetPage(index));
	}

	// Shows or hides a page's button. A hidden page that was picked gives way to the first one.
	void SetPageShown(const wxWindow* page, bool shown) {
		const int index = book->FindPage(page);
		if (index == wxNOT_FOUND || buttons[static_cast<size_t>(index)]->IsShown() == shown)
			return;
		buttons[static_cast<size_t>(index)]->Show(shown);
		Layout();
		if (!shown && book->GetSelection() == index)
			SetSelection(0);
	}

	// The index of a page, or -1
	int FindPage(const wxWindow* page) const { return book->FindPage(page); }
	wxWindow* GetCurrentPage() const { return book->GetCurrentPage(); }

	std::function<void(wxWindow* page)> onChanged;

private:
	std::string configKey;
	wxBoxSizer* buttonRow = nullptr;
	wxSimplebook* book = nullptr;
	std::vector<wxToggleButton*> buttons;
};

namespace {
enum MenuId {
	ID_ResetCamera = wxID_HIGHEST + 1,
	ID_ToggleTextures,
	ID_ToggleWireframe,
	ID_ToggleLighting,
	ID_CbpcPhysics,
	ID_ResetPhysics,
	ID_ReloadCbpc,
	ID_PauseSmp,
	ID_PlayPause,
	ID_LoadPresetFolder,
	ID_UnloadPresetFolder,
	ID_ResetBody,
	ID_FrameTimes,
	ID_AddCollisionPresets,
	ID_AddPhysicsPresets,
	ID_RemovePresets,
	ID_LoadCollision,
	ID_LoadActorsCollision,
	ID_SaveCbpcPhysics,
	ID_SaveCollision,
	ID_SaveSmp,
	ID_SaveFsmp,
	ID_SaveAll,
	ID_SaveAsCbpcPhysics,
	ID_SaveAsCollision,
	ID_SaveAsSmp,
	ID_ExportCbpcPhysics,
	ID_ExportCollision,
	ID_ExportSmp,
	ID_ExportFsmp,
	ID_ExportAll,
	ID_RevertSmp,
	ID_PhysicsSource,
	ID_Library,
	ID_CbpcOpenFile,
	ID_CbpcOpenFolder,
	ID_CbpcLoadOrder,
	ID_SmpOpenFile,
	ID_SmpOpenFolder,
	ID_SmpLoadOrder,
	ID_SmpImport,
	ID_SoftbodyOpenFile,
	ID_SoftbodyOpenFolder,
	ID_SoftbodySave,
	ID_SoftbodySaveAs,
	ID_SoftbodyImport,
	ID_SoftbodyExport,
	ID_McpServer,
	ID_ImportPresetFolder,
	ID_Intro,
};

namespace {
const char* const mouseHelp = "Right drag: turn   Left drag: move   Wheel: zoom   Click a shape to select it (Ctrl: more)   Right click: add, delete, "
							  "hide";
}

// The groups a save or an export takes
enum Group { GroupCbpcPhysics, GroupCollision, GroupSmp, GroupFsmp, GroupAll };
}
BodyPhysicsFrame::BodyPhysicsFrame()
	: wxFrame(nullptr, wxID_ANY, "BodyPhysics") {
#ifdef __WXMSW__
	SetIcon(wxIcon("BODYPHYSICS", wxBITMAP_TYPE_ICO_RESOURCE));
#endif
	SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_3DFACE));

	CreateMenus();
	CreateStatusBar();
	SetStatusText(wxGetTranslation(mouseHelp));
	noteTimer.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { SetStatusText(wxGetTranslation(mouseHelp)); });

	splitter = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE | wxSP_3DSASH);
	splitter->SetMinimumPaneSize(FromDIP(280));
	splitter->SetSashGravity(0.0);

	wxPanel* leftPanel = new wxPanel(splitter);
	notebook = new wxNotebook(leftPanel, wxID_ANY);

	view = new SceneView(splitter);
	scene = std::make_unique<ActorScene>(view);
	view->SetScene(scene.get());
	mcp = std::make_unique<BodyPhysicsMcp>(*scene, *view, *this);

	// Actor: the body and what it wears
	actorPages = new SubPages(notebook, "Window/ActorPage");
	actorPanel = new ActorPanel(actorPages->Book(), scene.get(), view);
	outfitPanel = new OutfitPanel(actorPages->Book(), scene.get());
	actorPages->AddPage(actorPanel, _("Body"), _("The actor: sex, body, skeleton and the physics mode of the body."));
	actorPages->AddPage(outfitPanel, _("Outfits"), _("Outfits, hair and other meshes on the actor, with their own physics."));
	actorPages->RestoreSelection();


	// Physics: the three kinds a body's physics can be, each with its settings
	physicsPages = new SubPages(notebook, "Window/PhysicsPage");
	cbpcPanel = new CbpcPanel(physicsPages->Book(), scene.get(), view);
	smpPanel = new SmpPanel(physicsPages->Book(), scene.get());
	softbodyPage = new SmpPanel(physicsPages->Book(), scene.get(), SmpPanel::Kind::Softbody);
	softbodyPanel = new SoftbodyPanel(softbodyPage, scene.get());
	softbodyPage->SetHeader(softbodyPanel);
	physicsPages->AddPage(cbpcPanel, _("CBPC"), _("CBPC's bounce and collisions: the settings of the bones, the collision shapes, the presets mixed in."));
	physicsPages->AddPage(smpPanel, _("SMP"), _("HDT-SMP's physics XMLs: the bones and the joints between them."));
	physicsPages->AddPage(softbodyPage, _("Softbody"), _("GT Softbody's bodies, whose own XML is the body's physics: its bones and joints."));
	physicsPages->RestoreSelection();
	// The Physics overlay shows the nodes of the page picked here
	auto physicsFocus = [this]() {
		PhysicsFocus focus = PhysicsFocus::All;
		if (notebook && notebook->GetCurrentPage() == physicsPages) {
			const wxWindow* page = physicsPages->GetCurrentPage();
			focus = page == cbpcPanel ? PhysicsFocus::Cbpc
				: page == smpPanel ? PhysicsFocus::Smp
				: page == softbodyPage ? PhysicsFocus::Softbody
				: PhysicsFocus::All;
		}
		scene->SetPhysicsFocus(focus);
	};
	// The page picked is also the physics the body runs: CBPC on its page, SMP on the SMP and Softbody pages
	smpPanel->pageMode = [this]() {
		if (!notebook || notebook->GetCurrentPage() != physicsPages)
			return -1;
		const wxWindow* page = physicsPages->GetCurrentPage();
		return page == cbpcPanel ? 0 : page == smpPanel || page == softbodyPage ? 1 : -1;
	};
	auto physicsMode = [this]() {
		const int mode = smpPanel->pageMode();
		if (mode < 0 || !scene->GetPart(PartKind::Body))
			return;
		const bool wasSmp = scene->GetBodyMode() == BodyMode::Smp;
		ApplyPageBody();
		smpPanel->SetBodyMode(mode == 1);
		// Coming from SMP, CBPC takes over the body: it simulates, like SMP does on its pages
		if (mode == 0 && wasSmp && !scene->IsCbpcRunning())
			cbpcPanel->SetPhysics(true);
	};
	// The SMP controls of the page shown, which weren't kept up while it was hidden
	auto syncShownPage = [this]() {
		if (notebook->GetCurrentPage() != physicsPages)
			return;
		const wxWindow* page = physicsPages->GetCurrentPage();
		if (page == smpPanel)
			smpPanel->SyncSmp();
		else if (page == softbodyPage) {
			softbodyPanel->Sync();
			softbodyPage->SyncSmp();
		}
	};
	physicsPages->onChanged = [physicsFocus, physicsMode, syncShownPage](wxWindow*) {
		physicsFocus();
		physicsMode();
		syncShownPage();
	};

	// Engine: what the physics engines do for every body, the game's frame rate for CBPC and FSMP's settings
	enginePage = new wxPanel(notebook);
	fsmpPanel = new FsmpPanel(enginePage, scene.get());
	wxBoxSizer* engineSizer = new wxBoxSizer(wxVERTICAL);
	engineSizer->Add(CreateEngineTiming(enginePage), 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));
	engineSizer->Add(fsmpPanel, 1, wxEXPAND);
	enginePage->SetSizer(engineSizer);

	notebook->AddPage(actorPages, _("Actor"));
	notebook->AddPage(physicsPages, _("Physics"));
	notebook->AddPage(enginePage, _("Engine"));
	notebook->Bind(wxEVT_NOTEBOOK_PAGE_CHANGED, [this, physicsFocus, physicsMode, syncShownPage](wxBookCtrlEvent& event) {
		event.Skip();
		BodyPhysicsConfig.SetValue("Window/MainTab", event.GetSelection());
		physicsFocus();
		physicsMode();
		// Once the tab is on screen
		CallAfter(syncShownPage);
		if (notebook->GetPage(static_cast<size_t>(event.GetSelection())) == enginePage) {
			fsmpPanel->Sync();
			SyncGameFps();
		}
	});
	const int savedTab = BodyPhysicsConfig.GetIntValue("Window/MainTab", 0);
	if (savedTab > 0 && static_cast<size_t>(savedTab) < notebook->GetPageCount())
		notebook->ChangeSelection(static_cast<size_t>(savedTab));
	physicsFocus();

	titleTimer.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { UpdateTitle(); });
	titleTimer.Start(1000);

	wxBoxSizer* leftSizer = new wxBoxSizer(wxVERTICAL);
	leftSizer->Add(notebook, 1, wxEXPAND | wxALL, 4);
	leftPanel->SetSizer(leftSizer);

	const int sash = BodyPhysicsConfig.GetIntValue("Window.sash", FromDIP(470));
	splitter->SplitVertically(leftPanel, view, sash);

	wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);
	sizer->Add(splitter, 1, wxEXPAND);
	SetSizer(sizer);

	scene->onCollisionChanged = [this]() { cbpcPanel->SyncCollision(); };
	scene->onPhysicsChanged = [this]() {
		cbpcPanel->SyncPhysics();
		smpPanel->SyncSmp();
		softbodyPage->SyncSmp();
		actorPanel->SyncSmp();
		softbodyPanel->Sync();
		UpdatePhysicsPages();
		view->SyncPhysicsBar();
		view->SetGameFps(scene->GetCbpcGameFps());
		if (gameFpsSpin && gameFpsSpin->GetValue() != scene->GetCbpcGameFps())
			gameFpsSpin->SetValue(scene->GetCbpcGameFps());
	};
	// The view's Physics row switches what the pages keep
	SceneView::PhysicsHandlers physicsHandlers;
	physicsHandlers.cbpc = [this](bool on) { cbpcPanel->SetPhysics(on); };
	physicsHandlers.smp = [this](bool on) { smpPanel->SetSimulate(on); };
	physicsHandlers.collisions = [this](bool on) { scene->SetCbpcCollisionsEnabled(on); };
	physicsHandlers.reset = [this]() { scene->ResetPhysics(); };
	physicsHandlers.gameFps = [this](int fps) {
		scene->SetCbpcGameFps(fps);
		SyncGameFps();
	};
	view->SetPhysicsHandlers(std::move(physicsHandlers));
	softbodyPanel->onPresetChosen = [this](const std::string& path) {
		if (smpPanel->SaveOrDiscard())
			SetSmpSource(path);
	};
	// The other sex has other CBPC files: the changes are saved while the actor is still the one they were made for
	actorPanel->onSexChanging = [this]() {
		if (!cbpcPanel->SaveOrDiscard())
			return false;
		cbpcPanel->changesHandled = true;
		return true;
	};
	actorPanel->onSexChanged = [this]() {
		outfitPanel->LoadSavedOutfits();
		GenitalPanel::LoadSaved(scene.get());
		// The body's physics before CBPC starts, which it doesn't in SMP mode
		smpPanel->LoadSaved();
		cbpcPanel->LoadActorCollisionFile();
		// The walk and run of the sex
		view->RefreshPoseControls();
	};
	scene->onPoseChanged = []() { GenitalPanel::SyncAll(); };
	scene->onBodyTransformChanged = [this]() { view->SyncBodyRotation(); };
	scene->onPresetsChanged = [this]() { cbpcPanel->SyncPresets(); };
	// A man's body changes with his SMP mode
	scene->onBodyChanged = [this]() {
		actorPanel->SyncBody();
		smpPanel->SyncSmp();
		softbodyPage->SyncSmp();
		softbodyPanel->Sync();
	};
	// A bone clicked in the view opens its page
	scene->onCbpcBonePicked = [this]() {
		ShowPanel(cbpcPanel);
		cbpcPanel->SyncCollision();
	};
	scene->onSmpBonePicked = [this]() {
		// On the Softbody page its own controls take the bone
		if (physicsPages->GetCurrentPage() == softbodyPage) {
			ShowPanel(softbodyPage);
			softbodyPage->SyncSmp();
		}
		else {
			ShowPanel(smpPanel);
			smpPanel->SyncSmp();
			softbodyPage->SyncSmp();
		}
	};
	scene->onUndoChanged = [this]() { SyncUndoMenu(); };
	mcp->onChanged = [this]() {
		SyncPhysicsPanels();
		SyncUndoMenu();
	};
	mcp->setPhysicsSource = [this](bool smp, const std::string& path) -> std::string {
		// No prompts in the middle of a tool call: changes not saved stop it
		if (smp && !scene->GetModifiedSmpXmls().empty())
			return "The SMP XMLs have changes not saved yet; the user has to save them (File > SMP > Save XMLs) or undo them first.";
		if (!smp && (scene->IsCbpcPhysicsModified() || scene->IsCollisionModified()))
			return "The CBPC physics or collisions have changes not saved yet; the user has to save or undo them first.";
		const bool wasHeld = scene->IsPhysicsHeld();
		scene->SetPhysicsHeld(false);
		std::string error;
		const bool ok = smp ? scene->SetSmpPreset(path, &error) : scene->SetCbpcPresetFolder(path, &error);
		if (!smp || wasHeld)
			cbpcPanel->LoadActorCollisionFile();
		if (wasHeld)
			smpPanel->LoadSaved();
		RememberPhysics();
		return ok ? std::string() : error;
	};
	scene->onFrameStats = [this](const std::string& text) {
		if (GetStatusBar() && GetStatusBar()->GetFieldsCount() > 1)
			SetStatusText(wxString::FromUTF8(text), 1);
	};
	if (BodyPhysicsConfig.GetBoolValue("View/FrameTimes")) {
		GetMenuBar()->Check(ID_FrameTimes, true);
		ShowFrameTimes(true);
	}

	// The meshes can only be added once OpenGL is set up, which happens the first time the view is painted
	view->SetOnReady([this]() { CallAfter([this]() { OnViewReady(); }); });
	view->SetOnNote([this](const wxString& note) { ShowNote(note); });

	const wxSize defaultSize = FromDIP(wxSize(1400, 900));
	SetSize(BodyPhysicsConfig.GetIntValue("Window.width", defaultSize.GetWidth()), BodyPhysicsConfig.GetIntValue("Window.height", defaultSize.GetHeight()));
	// Where it was, unless that's on a screen that isn't there any more
	const wxPoint savedPos(BodyPhysicsConfig.GetIntValue("Window.x"), BodyPhysicsConfig.GetIntValue("Window.y"));
	if (BodyPhysicsConfig.Exists("Window.x") && wxDisplay::GetFromPoint(savedPos + wxPoint(GetSize().GetWidth() / 2, FromDIP(20))) != wxNOT_FOUND)
		SetPosition(savedPos);
	else
		Centre();
	if (BodyPhysicsConfig.GetBoolValue("Window.maximized"))
		Maximize();

	Bind(wxEVT_CLOSE_WINDOW, &BodyPhysicsFrame::OnClose, this);
}

BodyPhysicsFrame::~BodyPhysicsFrame() {
	titleTimer.Stop();
	noteTimer.Stop();

	// The server's calls use the scene
	mcp.reset();

	// The view outlives the scene, so it mustn't call on it anymore
	if (view)
		view->SetScene(nullptr);

	scene.reset();
}

void BodyPhysicsFrame::CreateMenus() {
	wxMenuBar* menuBar = new wxMenuBar();

	wxMenu* fileMenu = new wxMenu();
	fileMenu->Append(ID_PhysicsSource, _("&Physics to Load...\tCtrl+O"), _("Where the CBPC, SMP and Softbody physics come from: the load order, a preset folder or file, or what was loaded last time."));
	fileMenu->Append(ID_Library, _("Preset &Library..."), _("The body physics presets of the mods installed in Mod Organizer, enabled or not, to open one."));
	fileMenu->AppendSeparator();

	// CBPC: its preset (a folder or a file over the load order), its saves and the presets mixed in
	wxMenu* cbpcMenu = new wxMenu();
	cbpcMenu->Append(ID_CbpcOpenFile, _("Open &File..."), _("One CBPConfig (bounce physics) or CBPCollisionConfig (collisions) file, read over the load order's. It's what gets edited and saved."));
	cbpcMenu->Append(ID_CbpcOpenFolder, _("Open F&older..."), _("A folder of CBPC files (a CBPC preset mod), read over the load order's like installing it last in Mod Organizer."));
	cbpcMenu->Append(ID_CbpcLoadOrder, _("Use the Load &Order"), _("No CBPC preset: only the files the load order has count."));
	cbpcMenu->Append(ID_LoadActorsCollision, _("Load the Actor's &Collision File"), _("Load the file CBPC gives this actor: the preset's, else the specific config whose conditions match it with the highest priority, else the general one."));
	cbpcMenu->Append(ID_ReloadCbpc, _("Re&load\tF5"), _("Read the CBPC configs and the collision file again from the disk. Unsaved changes made here are thrown away."));
	cbpcMenu->AppendSeparator();
	cbpcMenu->Append(ID_SaveCbpcPhysics, _("&Save Physics"), _("Each changed setting into the file it came from, a preset's own files with a preset (asks: in place or into the overwrite folder)."));
	cbpcMenu->Append(ID_SaveCollision, _("Save &Collisions"), _("The collision file (asks: in place or into the overwrite folder)."));
	cbpcMenu->Append(ID_SaveAsCbpcPhysics, _("Save Physics &As..."), _("All of the actor's body physics, in one CBPConfig file of your choice."));
	cbpcMenu->Append(ID_SaveAsCollision, _("Save Collisions A&s..."), _("The collision file under a name of your choice."));
	cbpcMenu->AppendSeparator();
	wxMenu* importMenu = new wxMenu();
	importMenu->Append(ID_ImportPresetFolder, _("A &Whole Preset..."), _("A CBPC preset mod's folder: its collisions for the actor and its bounce, to take body regions of into the mix."));
	importMenu->Append(ID_AddCollisionPresets, _("&Collisions of Other Presets..."), _("CBPCollisionConfig files of other presets, to take some of their body regions' shapes into the mix."));
	importMenu->Append(ID_AddPhysicsPresets, _("&Physics of Other Presets..."), _("CBPConfig files of other presets, to take some of their body regions' bounce into the mix."));
	importMenu->AppendSeparator();
	importMenu->Append(ID_RemovePresets, _("&Remove Imported Presets"), _("Take the imported presets out of the mix again."));
	cbpcMenu->AppendSubMenu(importMenu, _("&Import"));
	cbpcMenu->Append(ID_ExportCbpcPhysics, _("&Export Physics..."), _("The CBPConfig files the actor's physics comes from, with the changes, into a folder at SKSE\\Plugins."));
	cbpcMenu->Append(ID_ExportCollision, _("E&xport Collisions..."), _("The collision file into a folder at SKSE\\Plugins."));
	fileMenu->AppendSubMenu(cbpcMenu, _("&CBPC"));

	// SMP: physics XMLs of the body, the SMP object, hair and outfits
	wxMenu* smpMenu = new wxMenu();
	smpMenu->Append(ID_SmpOpenFile, _("Open &File..."), _("One physics XML instead of the load order's of its name; one no mesh links goes on the body. It's what gets edited and saved."));
	smpMenu->Append(ID_SmpOpenFolder, _("Open F&older..."), _("A folder of physics XMLs (a mod's, at their paths in Data, or loose), read instead of the load order's of the same paths or names."));
	smpMenu->Append(ID_SmpLoadOrder, _("Use the Load &Order"), _("No SMP preset: the XMLs the load order has."));
	smpMenu->AppendSeparator();
	smpMenu->Append(ID_SaveSmp, _("&Save XMLs"), _("The changed physics XMLs (asks: in place or into the overwrite folder)."));
	smpMenu->Append(ID_SaveAsSmp, _("Save Selected XML &As..."), _("The XML of the SMP bone picked, under a name of your choice."));
	smpMenu->Append(ID_RevertSmp, _("&Revert Selected XML"), _("Throw away the changes to the XML of the SMP bone picked."));
	smpMenu->AppendSeparator();
	smpMenu->Append(ID_SmpImport, _("&Import XML into Selected..."), _("Another XML's physics in place of the selected XML's, as a change to save into the selected one."));
	smpMenu->Append(ID_ExportSmp, _("&Export XMLs..."), _("The physics XMLs of the meshes shown into a folder, at the paths the meshes link them by."));
	fileMenu->AppendSubMenu(smpMenu, _("&SMP"));

	// Softbody: GT Softbody's bodies, whose own XML is the body's physics
	wxMenu* softbodyMenu = new wxMenu();
	softbodyMenu->Append(ID_SoftbodyOpenFile, _("Open &File..."), _("A Softbody XML (like softbodyUFix.xml or softbody2.xml) as the Softbody body's physics."));
	softbodyMenu->Append(ID_SoftbodyOpenFolder, _("Open F&older..."), _("The SOFTBODY mod's folder or a folder of its XMLs, read instead of the load order's."));
	softbodyMenu->AppendSeparator();
	softbodyMenu->Append(ID_SoftbodySave, _("&Save"), _("The changed Softbody XML (asks: in place or into the overwrite folder)."));
	softbodyMenu->Append(ID_SoftbodySaveAs, _("Save &As..."), _("The Softbody body's XML under a name of your choice, like a new preset."));
	softbodyMenu->Append(ID_SoftbodyImport, _("&Import..."), _("Another Softbody XML's physics in place of the body's, as a change to save."));
	softbodyMenu->Append(ID_SoftbodyExport, _("&Export..."), _("The Softbody XMLs in use into a folder, at the paths the meshes link them by."));
	fileMenu->AppendSubMenu(softbodyMenu, _("Soft&body"));

	wxMenu* fsmpMenu = new wxMenu();
	fsmpMenu->Append(ID_SaveFsmp, _("&Save Settings"), _("FSMP's configs.json (asks: in place or into the overwrite folder)."));
	fsmpMenu->Append(ID_ExportFsmp, _("&Export Settings..."), _("FSMP's configs.json into a folder at SKSE\\Plugins\\hdtSkinnedMeshConfigs."));
	fileMenu->AppendSubMenu(fsmpMenu, _("&FSMP"));

	fileMenu->Append(ID_SaveAll, _("Save &All Changes\tCtrl+S"), _("Everything changed, asking once where to."));
	fileMenu->Append(ID_ExportAll, _("Export &Everything..."), _("All of the physics in use into one folder, like a mod of them."));
	fileMenu->AppendSeparator();
	fileMenu->AppendCheckItem(ID_McpServer, _("&MCP Server"), _("Lets Claude (or another MCP client) read and change the physics while you watch, at http://127.0.0.1:47824/mcp. Nothing is saved without you."));
	fileMenu->AppendSeparator();
	fileMenu->Append(wxID_EXIT, _("E&xit"));
	menuBar->Append(fileMenu, _("&File"));
	wxMenu* editMenu = new wxMenu();
	undoItem = editMenu->Append(wxID_UNDO, _("&Undo\tCtrl+Z"));
	redoItem = editMenu->Append(wxID_REDO, _("&Redo\tCtrl+Y"));
	menuBar->Append(editMenu, _("&Edit"));

	wxMenu* viewMenu = new wxMenu();
	viewMenu->Append(ID_ResetCamera, _("&Reset Camera\tHome"));
	viewMenu->Append(ID_ResetBody, _("Reset &Body and Camera\tCtrl+Home"), _("Put the turned or moved body back, and the camera."));
	viewMenu->AppendSeparator();
	viewMenu->Append(ID_ToggleTextures, _("&Textures (T in the view)"));
	viewMenu->Append(ID_ToggleWireframe, _("&Wireframe (W in the view)"));
	viewMenu->Append(ID_ToggleLighting, _("&Lighting (L in the view)"));
	viewMenu->AppendSeparator();
	viewMenu->AppendCheckItem(ID_FrameTimes, _("&Frame Times"), _("Show the frame rate and how long each part of a frame takes, in the status bar."));
	menuBar->Append(viewMenu, _("&View"));

	wxMenu* physicsMenu = new wxMenu();
	physicsMenu->Append(ID_CbpcPhysics, _("CBPC &Physics On/Off\tCtrl+P"));
	physicsMenu->Append(ID_ResetPhysics, _("&Reset Physics\tCtrl+R"), _("Put the simulated nodes back on the pose at rest."));
	physicsMenu->Append(ID_PauseSmp, _("Pause/Go On &SMP\tCtrl+Shift+P"));
	physicsMenu->AppendSeparator();
	physicsMenu->Append(ID_PlayPause, _("Play/Pause &Animation\tCtrl+Space"));
	menuBar->Append(physicsMenu, _("&Physics"));

	wxMenu* helpMenu = new wxMenu();
	helpMenu->Append(ID_Intro, _("&Introduction..."), _("A few pages on what BodyPhysics does and its main parts."));
	helpMenu->Append(wxID_ABOUT, _("&About BodyPhysics"));
	menuBar->Append(helpMenu, _("&Help"));

	SetMenuBar(menuBar);

	Bind(wxEVT_MENU, [this](wxCommandEvent&) { Close(); }, wxID_EXIT);
	Bind(wxEVT_MENU, &BodyPhysicsFrame::OnAbout, this, wxID_ABOUT);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { ShowIntro(); }, ID_Intro);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { cbpcPanel->ImportPresetFolder(); }, ID_ImportPresetFolder);
	Bind(wxEVT_MENU, [this](wxCommandEvent& event) { SetMcpServer(event.IsChecked()); }, ID_McpServer);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { cbpcPanel->AddCollisionPresets(); }, ID_AddCollisionPresets);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { cbpcPanel->AddPhysicsPresets(); }, ID_AddPhysicsPresets);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { cbpcPanel->RemoveAddedPresets(); }, ID_RemovePresets);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { cbpcPanel->LoadActorsFile(); }, ID_LoadActorsCollision);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { OpenPhysicsSource(); }, ID_PhysicsSource);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) {
		const std::string picked = PickFromLibrary(this);
		if (!picked.empty() && SaveOrDiscardPhysics()) {
			PhysicsChoice choice;
			choice.kind = PhysicsChoice::Kind::Preset;
			choice.path = picked;
			ApplyPhysicsChoice(choice);
		}
	}, ID_Library);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { OpenCbpc(false); }, ID_CbpcOpenFile);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { OpenCbpc(true); }, ID_CbpcOpenFolder);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) {
		if (cbpcPanel->SaveOrDiscard())
			SetCbpcSource({});
	}, ID_CbpcLoadOrder);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { OpenSmp(false, false); }, ID_SmpOpenFile);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { OpenSmp(true, false); }, ID_SmpOpenFolder);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) {
		if (smpPanel->SaveOrDiscard())
			SetSmpSource({});
	}, ID_SmpLoadOrder);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { ImportSmpXml(); }, ID_SmpImport);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { OpenSmp(false, true); }, ID_SoftbodyOpenFile);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { OpenSmp(true, true); }, ID_SoftbodyOpenFolder);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { smpPanel->SaveXmls(); }, ID_SoftbodySave);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) {
		scene->SelectSoftbodyXml();
		smpPanel->SaveSelectedXmlAs();
	}, ID_SoftbodySaveAs);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) {
		scene->SelectSoftbodyXml();
		ImportSmpXml();
	}, ID_SoftbodyImport);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { ExportGroup(GroupSmp); }, ID_SoftbodyExport);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { cbpcPanel->ReloadCbpc(); }, ID_ReloadCbpc);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { cbpcPanel->SavePhysics(); }, ID_SaveCbpcPhysics);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { cbpcPanel->SaveCollision(); }, ID_SaveCollision);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { smpPanel->SaveXmls(); }, ID_SaveSmp);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { fsmpPanel->SaveSettings(); }, ID_SaveFsmp);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { SaveAll(); }, ID_SaveAll);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { cbpcPanel->SavePhysicsAs(); }, ID_SaveAsCbpcPhysics);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { cbpcPanel->SaveCollisionAs(); }, ID_SaveAsCollision);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { smpPanel->SaveSelectedXmlAs(); }, ID_SaveAsSmp);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { ExportGroup(GroupCbpcPhysics); }, ID_ExportCbpcPhysics);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { ExportGroup(GroupCollision); }, ID_ExportCollision);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { ExportGroup(GroupSmp); }, ID_ExportSmp);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { ExportGroup(GroupFsmp); }, ID_ExportFsmp);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { ExportGroup(GroupAll); }, ID_ExportAll);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { smpPanel->RevertSelectedXml(); }, ID_RevertSmp);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { OnUndo(false); }, wxID_UNDO);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { OnUndo(true); }, wxID_REDO);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { view->ResetBodyAndCamera(); }, ID_ResetBody);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { view->ResetCamera(); }, ID_ResetCamera);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { view->ToggleTextures(); }, ID_ToggleTextures);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { view->ToggleWireframe(); }, ID_ToggleWireframe);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { view->ToggleLighting(); }, ID_ToggleLighting);
	Bind(wxEVT_MENU, [this](wxCommandEvent& event) { ShowFrameTimes(event.IsChecked()); }, ID_FrameTimes);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { cbpcPanel->TogglePhysics(); }, ID_CbpcPhysics);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { cbpcPanel->ResetPhysics(); }, ID_ResetPhysics);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) { smpPanel->TogglePause(); }, ID_PauseSmp);
	Bind(wxEVT_MENU, [this](wxCommandEvent&) {
		scene->SetAnimationPlaying(!scene->IsAnimationPlaying());
		view->SyncAnimationControls();
	}, ID_PlayPause);

	// What can be done with what's loaded and changed
	Bind(wxEVT_MENU_OPEN, [this](wxMenuEvent& event) {
		event.Skip();
		wxMenuBar* bar = GetMenuBar();
		const bool hasCollision = scene->GetCollisionFile() != nullptr;
		bar->Enable(ID_AddCollisionPresets, hasCollision);
		bar->Enable(ID_RemovePresets, scene->HasAddedPresets());
		bar->Enable(ID_CbpcLoadOrder, !scene->GetCbpcPresetFolder().empty() || !scene->GetCbpcCollisionPreset().empty());
		bar->Enable(ID_SmpLoadOrder, !scene->GetSmpPreset().empty());
		bar->Enable(ID_SmpImport, !scene->GetSelectedSmpXml().empty());
		const bool softbody = scene->HasSoftbody();
		bar->Enable(ID_SoftbodySave, softbody && !scene->GetModifiedSmpXmls().empty());
		bar->Enable(ID_SoftbodySaveAs, softbody);
		bar->Enable(ID_SoftbodyImport, softbody);
		bar->Enable(ID_SoftbodyExport, softbody);
		bar->Enable(ID_SaveCbpcPhysics, scene->IsCbpcPhysicsModified() || !scene->GetCbpcPresetFolder().empty());
		bar->Enable(ID_SaveCollision, hasCollision && scene->IsCollisionModified());
		bar->Enable(ID_SaveSmp, !scene->GetModifiedSmpXmls().empty());
		bar->Enable(ID_SaveFsmp, scene->IsFsmpModified());
		bar->Enable(ID_SaveAsCollision, hasCollision);
		bar->Enable(ID_SaveAsSmp, !scene->GetSelectedSmpXml().empty());
		bar->Enable(ID_ExportCollision, hasCollision);
		bar->Enable(ID_RevertSmp, !scene->GetSelectedSmpXml().empty() && scene->IsSmpXmlModified(scene->GetSelectedSmpXml()));
	});
}

void BodyPhysicsFrame::SaveAll() {
	// The groups with changes, and their files, in one list
	std::vector<SaveFile> files;
	const bool physics = scene->IsCbpcPhysicsModified();
	const bool collisions = scene->IsCollisionModified();
	const bool smp = !scene->GetModifiedSmpXmls().empty();
	const bool fsmp = scene->IsFsmpModified();
	if (physics)
		for (auto& file : scene->GetCbpcPhysicsSaveFiles())
			files.push_back(file);
	if (collisions)
		for (auto& file : scene->GetCollisionSaveFiles())
			files.push_back(file);
	if (smp)
		for (auto& file : scene->GetSmpSaveFiles())
			files.push_back(file);
	if (fsmp)
		for (auto& file : scene->GetFsmpSaveFiles())
			files.push_back(file);

	if (files.empty()) {
		wxMessageBox(_("Nothing has changed since the last save."), _("Save All Changes"), wxOK | wxICON_INFORMATION, this);
		return;
	}

	SaveTarget target = SaveTarget::Overwrite;
	if (!AskSaveTarget(this, _("Save All Changes"), files, scene->GetOverwriteFolder(), target))
		return;

	wxBusyCursor busy;
	std::string error;
	bool ok = true;
	if (ok && physics)
		ok = scene->SaveCbpcPhysics(target, error);
	if (ok && collisions)
		ok = scene->SaveCollision(target, error);
	if (ok && smp)
		ok = scene->SaveSmpXmls(target, error);
	if (ok && fsmp)
		ok = scene->SaveFsmp(target, error);

	if (!ok)
		wxMessageBox(wxString::FromUTF8(error), _("Save All Changes"), wxOK | wxICON_ERROR, this);

	if (const CBPC::CollisionFile* file = scene->GetCollisionFile())
		BodyPhysicsConfig.SetValue(std::string("CBPC/") + (scene->IsFemale() ? "Female" : "Male") + "/CollisionFile", file->GetFileName());

	cbpcPanel->SyncCollision();
	cbpcPanel->SyncPhysics();
	smpPanel->SyncSmp();
	softbodyPage->SyncSmp();
	fsmpPanel->Sync();
}

void BodyPhysicsFrame::ExportGroup(int group) {
	wxString start = wxString::FromUTF8(BodyPhysicsConfig["Saves/ExportFolder"]);
	if (start.empty())
		start = wxGetApp().FindMo2ModsFolder();

	wxDirDialog dlg(this, _("Choose the folder to export to (like a new mod's folder): the files go in at their paths in the game's Data folder"), start, wxDD_DEFAULT_STYLE);
	if (dlg.ShowModal() != wxID_OK)
		return;

	const std::string folder = dlg.GetPath().ToUTF8().data();
	BodyPhysicsConfig.SetValue("Saves/ExportFolder", folder);

	wxBusyCursor busy;
	std::string error;
	bool ok = true;
	if (ok && (group == GroupCbpcPhysics || group == GroupAll))
		ok = scene->ExportCbpcPhysics(folder, error);
	if (ok && (group == GroupCollision || (group == GroupAll && scene->GetCollisionFile())))
		ok = scene->ExportCollision(folder, error);
	if (ok && (group == GroupSmp || (group == GroupAll && (scene->IsSmpRunning() || !scene->GetModifiedSmpXmls().empty()))))
		ok = scene->ExportSmpXmls(folder, error);
	if (ok && (group == GroupFsmp || group == GroupAll))
		ok = scene->ExportFsmp(folder, error);

	if (!ok)
		wxMessageBox(wxString::FromUTF8(error), _("Export"), wxOK | wxICON_ERROR, this);
	else
		wxMessageBox(wxString::Format(_("Exported into:\n%s"), dlg.GetPath()), _("Export"), wxOK | wxICON_INFORMATION, this);
}
void BodyPhysicsFrame::SyncUndoMenu() {
	if (!undoItem || !redoItem)
		return;

	const std::string undo = scene->GetUndoLabel();
	const std::string redo = scene->GetRedoLabel();
	undoItem->SetItemLabel((undo.empty() ? _("&Undo") : wxString::Format(_("&Undo %s"), wxString::FromUTF8(undo))) + "\tCtrl+Z");
	redoItem->SetItemLabel((redo.empty() ? _("&Redo") : wxString::Format(_("&Redo %s"), wxString::FromUTF8(redo))) + "\tCtrl+Y");
}

void BodyPhysicsFrame::ShowPanel(wxWindow* panel) {
	for (SubPages* pages : {actorPages, physicsPages}) {
		const int index = pages->FindPage(panel);
		if (index == wxNOT_FOUND)
			continue;
		pages->SetSelection(static_cast<size_t>(index));
		notebook->SetSelection(static_cast<size_t>(notebook->FindPage(pages)));
		return;
	}

	const int tab = notebook->FindPage(panel == fsmpPanel ? enginePage : panel);
	if (tab != wxNOT_FOUND)
		notebook->SetSelection(static_cast<size_t>(tab));
}

wxSizer* BodyPhysicsFrame::CreateEngineTiming(wxWindow* parent) {
	wxStaticBoxSizer* box = new wxStaticBoxSizer(wxVERTICAL, parent, _("CBPC Timing"));
	wxWindow* boxParent = box->GetStaticBox();

	wxBoxSizer* row = new wxBoxSizer(wxHORIZONTAL);
	row->Add(new wxStaticText(boxParent, wxID_ANY, _("Game frame rate")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
	gameFpsSpin = new wxSpinCtrl(boxParent, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(70, -1)), wxSP_ARROW_KEYS | wxTE_PROCESS_ENTER, 10, 240, 60);
	gameFpsSpin->SetToolTip(_("The frames per second the game runs at. CBPC 1.8 moves the bones once a game frame and scales each step to 60 FPS, "
							  "so the same settings bounce a little differently at other frame rates. Set it to your frame limit (Display "
							  "Tweaks' FramerateLimit, or the monitor's refresh rate with VSync) to see what the game shows."));
	row->Add(gameFpsSpin, 0, wxALIGN_CENTER_VERTICAL);
	row->Add(new wxStaticText(boxParent, wxID_ANY, _("FPS")), 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(4));
	wxButton* findButton = new wxButton(boxParent, wxID_ANY, _("From the Game's Settings"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
	findButton->SetToolTip(_("Take the frame limit of SSE Display Tweaks (FramerateLimit in SSEDisplayTweaks.ini, as the load order has it), "
							 "or 60 without one."));
	row->Add(findButton, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(10));
	box->Add(row, 0, wxEXPAND | wxALL, FromDIP(4));

	gameFpsFound = new wxStaticText(boxParent, wxID_ANY, wxEmptyString);
	gameFpsFound->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
	box->Add(gameFpsFound, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(4));

	auto apply = [this]() {
		scene->SetCbpcGameFps(gameFpsSpin->GetValue());
		SyncGameFps();
	};
	gameFpsSpin->Bind(wxEVT_SPINCTRL, [apply](wxSpinEvent&) { apply(); });
	gameFpsSpin->Bind(wxEVT_TEXT_ENTER, [apply](wxCommandEvent&) { apply(); });
	findButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
		std::string file;
		const int found = scene->FindGameFpsLimit(&file);
		scene->SetCbpcGameFps(found > 0 ? found : 60);
		SyncGameFps();
	});

	return box;
}

void BodyPhysicsFrame::SyncGameFps() {
	if (!gameFpsSpin)
		return;

	const int fps = scene->GetCbpcGameFps();
	if (gameFpsSpin->GetValue() != fps)
		gameFpsSpin->SetValue(fps);
	view->SetGameFps(fps);

	std::string file;
	const int found = scene->FindGameFpsLimit(&file);
	const wxFileName where(wxString::FromUTF8(file));
	wxString note = found > 0 ? wxString::Format(_("The game's frame limit: %d FPS (FramerateLimit in %s)."), found, where.GetFullName())
							  : _("No frame limit found in SSEDisplayTweaks.ini: the game runs as fast as it can, or at the monitor's rate with VSync.");
	gameFpsFound->SetLabel(note);
	gameFpsFound->SetToolTip(found > 0 ? wxString::FromUTF8(file) : wxString());
	gameFpsFound->Wrap(-1);
	gameFpsFound->Wrap(FromDIP(330));
	enginePage->Layout();
}

void BodyPhysicsFrame::UpdateTitle() {
	if (!scene)
		return;

	wxArrayString changed;
	if (scene->IsCbpcPhysicsModified())
		changed.Add(_("CBPC physics"));
	if (scene->IsCollisionModified())
		changed.Add(_("collisions"));
	const size_t xmls = scene->GetModifiedSmpXmls().size();
	if (xmls == 1)
		changed.Add(_("1 SMP XML"));
	else if (xmls > 1)
		changed.Add(wxString::Format(_("%zu SMP XMLs"), xmls));
	if (scene->IsFsmpModified())
		changed.Add(_("FSMP settings"));

	wxString title = "BodyPhysics";
	for (size_t i = 0; i < changed.size(); i++)
		title += (i == 0 ? wxString::FromUTF8(" \xE2\x80\x94 ") + _("not saved: ") : wxString(", ")) + changed[i];
	if (GetTitle() != title)
		SetTitle(title);
}

void BodyPhysicsFrame::OnUndo(bool redo) {
	// A text box being typed in undoes its own typing
	if (auto text = dynamic_cast<wxTextCtrl*>(wxWindow::FindFocus())) {
		if (redo ? text->CanRedo() : text->CanUndo()) {
			if (redo)
				text->Redo();
			else
				text->Undo();
			return;
		}
	}

	wxBusyCursor busy;
	if (redo)
		scene->Redo();
	else
		scene->Undo();

	cbpcPanel->SyncCollision();
	cbpcPanel->SyncPhysics();
	smpPanel->SyncSmp();
	softbodyPage->SyncSmp();
	SyncUndoMenu();
}

void BodyPhysicsFrame::ShowFrameTimes(bool show) {
	BodyPhysicsConfig.SetBoolValue("View/FrameTimes", show);

	wxStatusBar* statusBar = GetStatusBar();
	if (statusBar) {
		if (show) {
			const int widths[] = {-2, -3};
			statusBar->SetFieldsCount(2, widths);
			SetStatusText(_("Frame times show while the view runs (physics or animation)."), 1);
		}
		else {
			statusBar->SetFieldsCount(1);
		}
	}

	scene->SetFrameStatsEnabled(show);
}

void BodyPhysicsFrame::OnViewReady() {
	wxBusyCursor busy;

	scene->ScanProjects();
	// The first start: what BodyPhysics is, before it asks for anything
	if (!BodyPhysicsConfig.GetBoolValue("Intro/Shown")) {
		ShowIntro();
		BodyPhysicsConfig.SetBoolValue("Intro/Shown", true);
		wxGetApp().SaveSettings();
	}
	// The physics is the user's choice; the meshes load as always
	ChoosePhysicsAtStart();
	actorPanel->LoadSavedActor();
	view->RefreshPoseControls();
	view->RestoreAnimation();
	fsmpPanel->Sync();
	SyncGameFps();
	softbodyPanel->Sync();
	// The body of the page the window opens on
	ApplyPageBody();
	view->SyncPhysicsBar();
	view->Render();

	if (BodyPhysicsConfig.GetBoolValue("Mcp/Enabled"))
		SetMcpServer(true);
}

void BodyPhysicsFrame::SaveWindowSettings() {
	BodyPhysicsConfig.SetBoolValue("Window.maximized", IsMaximized());
	if (!IsMaximized() && !IsIconized()) {
		BodyPhysicsConfig.SetValue("Window.width", GetSize().GetWidth());
		BodyPhysicsConfig.SetValue("Window.height", GetSize().GetHeight());
		BodyPhysicsConfig.SetValue("Window.x", GetPosition().x);
		BodyPhysicsConfig.SetValue("Window.y", GetPosition().y);
	}

	if (splitter->IsSplit())
		BodyPhysicsConfig.SetValue("Window.sash", splitter->GetSashPosition());

	BodyPhysicsConfig.SetValue("Actor/Weight", view->GetWeight());
	view->SaveAnimationState();
}

void BodyPhysicsFrame::OnClose(wxCloseEvent& event) {
	if ((!cbpcPanel->SaveOrDiscard() || !smpPanel->SaveOrDiscard() || !fsmpPanel->SaveOrDiscard()) && event.CanVeto()) {
		event.Veto();
		return;
	}

	SaveWindowSettings();
	RememberPhysics();
	if (mcp)
		mcp->Stop();
	wxGetApp().SaveSettings();
	Destroy();
}

void BodyPhysicsFrame::ShowIntro() {
	IntroDialog dialog(this);
	dialog.ShowModal();
}

void BodyPhysicsFrame::ShowNote(const wxString& note) {
	SetStatusText(note);
	noteTimer.StartOnce(6000);
}

void BodyPhysicsFrame::OnAbout(wxCommandEvent& WXUNUSED(event)) {
	wxAboutDialogInfo info;
	info.SetName("BodyPhysics");
	info.SetVersion("0.1.1");
	info.SetDescription(_("Previews a body with its head, hair and outfits and tunes its physics: CBPC collision shapes and bounce physics, HDT-SMP "
						  "with FSMP's settings. Built on BodySlide and Outfit Studio, whose bodies, presets and "
						  "settings it reads without changing them."));
	info.SetLicence(_("GNU General Public License, version 3 or later, like BodySlide and Outfit Studio."));
	wxAboutBox(info, this);
}

/* Where the physics comes from */

void BodyPhysicsFrame::ChoosePhysicsAtStart() {
	PhysicsChoice choice;
	choice.kind = PhysicsChoice::Kind::Last;
	if (BodyPhysicsConfig.GetBoolValue("Physics/AskAtStart", true)) {
		PhysicsSourceDialog dialog(this, Config["GameDataPath"]);
		dialog.pickFromLibrary = [this](wxWindow* parent) { return PickFromLibrary(parent); };
		if (dialog.ShowModal() == wxID_OK) {
			choice = dialog.GetChoice();
			BodyPhysicsConfig.SetBoolValue("Physics/AskAtStart", dialog.GetAskAgain());
		}
		else {
			choice.kind = PhysicsChoice::Kind::None;
		}
	}
	ApplyPhysicsChoice(choice);
}

void BodyPhysicsFrame::OpenPhysicsSource() {
	if (!SaveOrDiscardPhysics())
		return;

	PhysicsSourceDialog dialog(this, Config["GameDataPath"]);
	dialog.pickFromLibrary = [this](wxWindow* parent) { return PickFromLibrary(parent); };
	if (dialog.ShowModal() != wxID_OK)
		return;
	BodyPhysicsConfig.SetBoolValue("Physics/AskAtStart", dialog.GetAskAgain());
	ApplyPhysicsChoice(dialog.GetChoice());
}

void BodyPhysicsFrame::ApplyPhysicsChoice(const PhysicsChoice& choice) {
	wxBusyCursor busy;
	std::string cbpc;
	std::string collision;
	std::string smp;
	bool none = false;
	const char* kindName = "LoadOrder";
	switch (choice.kind) {
		case PhysicsChoice::Kind::LoadOrder: break;
		case PhysicsChoice::Kind::Preset: {
			const auto contents = ActorScene::DescribePreset(choice.path);
			cbpc = contents.cbpcPath;
			collision = contents.collisionFile;
			smp = contents.smpPath;
			BodyPhysicsConfig.SetValue("Physics/LastPresetPath", choice.path);
			kindName = "Preset";
			break;
		}
		case PhysicsChoice::Kind::Last: {
			const LastPhysics last = LastPhysics::Read();
			cbpc = last.cbpc;
			collision = last.collision;
			smp = last.smp;
			none = last.none;
			kindName = "Last";
			break;
		}
		case PhysicsChoice::Kind::None:
			none = true;
			kindName = "None";
			break;
	}
	BodyPhysicsConfig.SetValue("Physics/LastChoice", kindName);

	const bool wasHeld = scene->IsPhysicsHeld();
	scene->SetPhysicsHeld(none);

	wxArrayString problems;
	std::string error;
	if (!scene->SetCbpcPresetFolder(none ? std::string() : cbpc, &error))
		problems.Add(wxString::FromUTF8(error));
	error.clear();
	if (!none && !collision.empty() && !scene->SetCbpcPresetFolder(collision, &error))
		problems.Add(wxString::FromUTF8(error));
	error.clear();
	if (!scene->SetSmpPreset(none ? std::string() : smp, &error))
		problems.Add(wxString::FromUTF8(error));

	RememberPhysics();

	// Once the actor is there, it gets the physics now
	if (scene->GetPart(PartKind::Body)) {
		if (wasHeld && !none) {
			cbpcPanel->LoadActorCollisionFile();
			smpPanel->LoadSaved();
		}
		else if (none) {
			scene->StopCbpc();
			scene->RebuildSmpNow();
		}
		SyncPhysicsPanels();
	}

	if (!problems.empty()) {
		wxString text;
		for (auto& problem : problems)
			text += problem + "\n";
		wxMessageBox(_("Some of the physics couldn't be loaded; the load order's is used instead:\n\n") + text, _("Physics to Load"), wxOK | wxICON_WARNING, this);
	}
}

void BodyPhysicsFrame::OpenCbpc(bool folder) {
	if (!cbpcPanel->SaveOrDiscard())
		return;

	std::string start = scene->GetCbpcPresetDir();
	if (start.empty())
		start = wxGetApp().FindMo2ModsFolder();

	wxString chosen;
	if (folder) {
		wxDirDialog dlg(this, _("Choose a folder of CBPC files: a CBPC preset mod's folder, or its SKSE\\Plugins"), wxString::FromUTF8(start), wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
		if (dlg.ShowModal() != wxID_OK)
			return;
		chosen = dlg.GetPath();
	}
	else {
		wxFileDialog dlg(this,
						 _("Choose a CBPC file: a CBPConfig (bounce physics) or a CBPCollisionConfig (collisions)"),
						 wxString::FromUTF8(start),
						 wxEmptyString,
						 _("CBPC files (CBP*.txt;CBP*.ini)|CBP*.txt;CBP*.ini|All files (*.*)|*.*"),
						 wxFD_OPEN | wxFD_FILE_MUST_EXIST);
		if (dlg.ShowModal() != wxID_OK)
			return;
		chosen = dlg.GetPath();
	}
	SetCbpcSource(chosen.ToUTF8().data());
}

void BodyPhysicsFrame::SetCbpcSource(const std::string& path) {
	wxBusyCursor busy;
	const bool wasHeld = scene->IsPhysicsHeld();
	scene->SetPhysicsHeld(false);

	std::string error;
	if (!scene->SetCbpcPresetFolder(path, &error))
		wxMessageBox(wxString::FromUTF8(error), _("CBPC"), wxOK | wxICON_WARNING, this);

	// The actor's collision file, which may be the preset's now
	cbpcPanel->LoadActorCollisionFile();
	if (wasHeld)
		smpPanel->LoadSaved();
	RememberPhysics();
	SyncPhysicsPanels();
}

void BodyPhysicsFrame::OpenSmp(bool folder, bool softbody) {
	if (!smpPanel->SaveOrDiscard())
		return;

	std::string start = scene->GetSmpPreset();
	if (!start.empty() && !wxDirExists(wxString::FromUTF8(start)))
		start = wxFileName(wxString::FromUTF8(start)).GetPath().ToUTF8().data();
	if (start.empty())
		start = wxGetApp().FindMo2ModsFolder();

	wxString chosen;
	if (folder) {
		wxDirDialog dlg(this,
						softbody ? _("Choose the SOFTBODY mod's folder or a folder of Softbody XMLs") : _("Choose a folder of physics XMLs: a mod's folder, or one with the XMLs loose"),
						wxString::FromUTF8(start),
						wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
		if (dlg.ShowModal() != wxID_OK)
			return;
		chosen = dlg.GetPath();
	}
	else {
		wxFileDialog dlg(this,
						 softbody ? _("Choose a Softbody XML for the Softbody body (softbodyUFix.xml, softbody1.xml...)") : _("Choose a physics XML"),
						 wxString::FromUTF8(start),
						 wxEmptyString,
						 softbody ? _("Softbody XMLs (softbody*.xml)|softbody*.xml|Physics XMLs (*.xml)|*.xml") : _("Physics XMLs (*.xml)|*.xml"),
						 wxFD_OPEN | wxFD_FILE_MUST_EXIST);
		if (dlg.ShowModal() != wxID_OK)
			return;
		chosen = dlg.GetPath();
	}
	SetSmpSource(chosen.ToUTF8().data());
}

void BodyPhysicsFrame::SetSmpSource(const std::string& path) {
	wxBusyCursor busy;
	const bool wasHeld = scene->IsPhysicsHeld();
	scene->SetPhysicsHeld(false);

	std::string error;
	if (!scene->SetSmpPreset(path, &error))
		wxMessageBox(wxString::FromUTF8(error), _("SMP"), wxOK | wxICON_WARNING, this);
	if (wasHeld) {
		cbpcPanel->LoadActorCollisionFile();
		smpPanel->LoadSaved();
	}
	RememberPhysics();
	SyncPhysicsPanels();
}

void BodyPhysicsFrame::ImportSmpXml() {
	const std::string xml = scene->GetSelectedSmpXml();
	if (xml.empty()) {
		wxMessageBox(_("Pick an SMP bone first (show the SMP bones on the SMP page and click one): its XML is what the import goes into."), _("Import XML"), wxOK | wxICON_INFORMATION, this);
		return;
	}

	std::string start = scene->GetSmpXmlSource(xml);
	start = wxFileName(wxString::FromUTF8(start)).GetPath().ToUTF8().data();
	wxFileDialog dlg(this,
					 wxString::Format(_("Choose the XML whose physics goes into %s"), wxString::FromUTF8(xml)),
					 wxString::FromUTF8(start),
					 wxEmptyString,
					 _("Physics XMLs (*.xml)|*.xml"),
					 wxFD_OPEN | wxFD_FILE_MUST_EXIST);
	if (dlg.ShowModal() != wxID_OK)
		return;

	wxBusyCursor busy;
	std::string error;
	if (!scene->ImportSmpXml(xml, dlg.GetPath().ToUTF8().data(), error))
		wxMessageBox(wxString::FromUTF8(error), _("Import XML"), wxOK | wxICON_WARNING, this);
	SyncPhysicsPanels();
}

void BodyPhysicsFrame::RememberPhysics() {
	LastPhysics last;
	last.none = scene->IsPhysicsHeld();
	if (!last.none) {
		last.cbpc = scene->GetCbpcPresetFolder();
		last.collision = scene->GetCbpcCollisionPreset();
		last.smp = scene->GetSmpPreset();
	}
	last.Write();
}

bool BodyPhysicsFrame::SaveOrDiscardPhysics() {
	return cbpcPanel->SaveOrDiscard() && smpPanel->SaveOrDiscard();
}

void BodyPhysicsFrame::ApplyPageBody() {
	if (!scene->IsFemale() || !scene->GetPart(PartKind::Body) || notebook->GetCurrentPage() != physicsPages)
		return;

	const bool onSoftbodyPage = physicsPages->GetCurrentPage() == softbodyPage;
	const std::string body = scene->GetBodySet();
	const bool softbodyBody = ActorScene::IsSoftbodyBody(body);
	const std::string object = scene->GetSmpObject();
	const bool softbodyObject = !object.empty() && ActorScene::IsSoftbodyCollisionObject(object);

	std::string newBody;
	if (onSoftbodyPage && !softbodyBody) {
		// The Softbody body worn last, or the first there is
		const auto bodies = scene->GetSoftbodyBodies();
		if (!bodies.empty()) {
			plainBody = body;
			const std::string last = BodyPhysicsConfig["Softbody/Body"];
			newBody = std::find(bodies.begin(), bodies.end(), last) != bodies.end() ? last : bodies.front();
		}
	}
	else if (!onSoftbodyPage && softbodyBody) {
		BodyPhysicsConfig.SetValue("Softbody/Body", body);
		newBody = plainBody.empty() ? scene->GetDefaultBody(Sex::Female) : plainBody;
		if (ActorScene::IsSoftbodyBody(newBody))
			newBody.clear();
	}

	bool changed = false;
	wxBusyCursor busy;

	// 3BA's SMP object is the other kind's physics on the Softbody page, Softbody's collision object on the others
	if (onSoftbodyPage && (softbodyBody || !newBody.empty()) && !object.empty() && !softbodyObject) {
		plainObject = object;
		objectSwapped = true;
		const auto objects = scene->GetSoftbodyCollisionObjects();
		const std::string last = BodyPhysicsConfig["Softbody/Object"];
		scene->SetSmpObject(std::find(objects.begin(), objects.end(), last) != objects.end() ? last : std::string());
		changed = true;
	}
	else if (!onSoftbodyPage && (softbodyObject || (objectSwapped && object.empty()))) {
		BodyPhysicsConfig.SetValue("Softbody/Object", object);
		scene->SetSmpObject(objectSwapped ? plainObject : scene->GetDefaultSmpObject());
		objectSwapped = false;
		changed = true;
	}

	if (!newBody.empty() && newBody != body) {
		scene->LoadBody(newBody);
		changed = true;
	}

	if (changed && scene->onBodyChanged)
		scene->onBodyChanged();
}

void BodyPhysicsFrame::UpdatePhysicsPages() {
	const Part* body = scene->GetPart(PartKind::Body);
	if (!body)
		return;

	// SMP: a body with SMP physics is installed (3BA's SMP objects, HIMBO's SMP bodies, a body whose mesh links an XML like
	// BHUNP's), or something worn has SMP physics to edit
	const bool smp = !scene->GetSmpObjectChoices().empty() || body->hasSmpLinks || !scene->GetSmpBones().empty();
	// Softbody: its bodies are among BodySlide's projects, or its XMLs in the load order
	const bool softbody = scene->HasSoftbody() || (scene->IsFemale() && (!scene->GetSoftbodyBodies().empty() || !scene->FindSoftbodyXmls().empty()));

	physicsPages->SetPageShown(smpPanel, smp);
	physicsPages->SetPageShown(softbodyPage, softbody);
}

void BodyPhysicsFrame::SyncPhysicsPanels() {
	UpdatePhysicsPages();
	cbpcPanel->SyncCollision();
	cbpcPanel->SyncPhysics();
	cbpcPanel->SyncPresets();
	smpPanel->SyncSmp();
	softbodyPage->SyncSmp();
	actorPanel->SyncSmp();
	softbodyPanel->Sync();
	view->Render();
}

std::string BodyPhysicsFrame::PickFromLibrary(wxWindow* parent) {
	return LibraryDialog::Pick(parent ? parent : this, scene.get());
}
void BodyPhysicsFrame::SetMcpServer(bool on) {
	if (!mcp)
		return;

	if (on && !mcp->IsRunning()) {
		const int port = BodyPhysicsConfig.GetIntValue("Mcp/Port", BodyPhysicsMcp::DefaultPort);
		std::string error;
		if (!mcp->Start(port, error)) {
			wxMessageBox(wxString::Format(_("The MCP server couldn't start on port %d:\n%s"), port, wxString::FromUTF8(error)), _("MCP Server"), wxOK | wxICON_WARNING, this);
			on = false;
		}
	}
	else if (!on) {
		mcp->Stop();
	}

	BodyPhysicsConfig.SetBoolValue("Mcp/Enabled", on);
	GetMenuBar()->Check(ID_McpServer, on && mcp->IsRunning());
	ShowNote(on && mcp->IsRunning() ? wxString::Format(_("MCP server running at %s"), wxString::FromUTF8(mcp->GetUrl())) : _("MCP server stopped."));
}