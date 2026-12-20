/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "LibraryDialog.h"
#include "ActorScene.h"
#include "BodyPhysicsApp.h"
#include "utils/PlatformUtil.h"

#include <wx/dir.h>
#include <wx/filename.h>
#include <wx/listctrl.h>
#include <wx/progdlg.h>

#include <algorithm>
#include <fstream>
#include <map>
#include <sstream>

namespace {
const char* const cacheName = "BodyPhysicsLibrary.txt";
// Changed when what a scan finds changes, so an older cache is scanned again
const char* const cacheVersion = "BodyPhysicsLibrary 2";

std::vector<LibraryEntry> cached;
bool cacheRead = false;

std::string Lower(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return s;
}

std::string CachePath() {
	return wxGetApp().GetAppDir() + "\\" + cacheName;
}

// The profile's mod list: the mods enabled (+) and disabled (-)
std::map<std::string, int> ReadModList() {
	std::map<std::string, int> mods;
	const wxString instance = wxGetApp().FindMo2Instance();
	if (instance.empty())
		return mods;

	std::string profile;
	std::string profilesDir;
	std::string baseDir;
	std::ifstream ini(wxFileName(instance, "ModOrganizer.ini").GetFullPath().fn_str());
	std::string line;
	while (std::getline(ini, line)) {
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		auto value = [&line](const char* key) {
			std::string v = line.substr(std::string(key).size());
			const std::string byteArray = "@ByteArray(";
			if (v.compare(0, byteArray.size(), byteArray) == 0 && !v.empty() && v.back() == ')')
				v = v.substr(byteArray.size(), v.size() - byteArray.size() - 1);
			return v;
		};
		if (line.rfind("selected_profile=", 0) == 0)
			profile = value("selected_profile=");
		else if (line.rfind("profiles_directory=", 0) == 0)
			profilesDir = value("profiles_directory=");
		else if (line.rfind("base_directory=", 0) == 0)
			baseDir = value("base_directory=");
	}
	if (profile.empty())
		return mods;

	// base_directory= moves the instance's folders, and %BASE_DIR% stands for it
	const wxString base = baseDir.empty() ? instance : wxString::FromUTF8(baseDir);
	wxString folder = profilesDir.empty() ? base + "\\profiles" : wxString::FromUTF8(profilesDir);
	folder.Replace("%BASE_DIR%", base);
	folder.Replace("/", "\\");
	std::ifstream list(wxFileName(folder + "\\" + wxString::FromUTF8(profile), "modlist.txt").GetFullPath().fn_str());
	while (std::getline(list, line)) {
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		if (line.size() < 2 || (line[0] != '+' && line[0] != '-'))
			continue;
		mods[Lower(line.substr(1))] = line[0] == '+' ? 1 : 0;
	}
	return mods;
}

// Body physics, not hair or an outfit's: an XML whose bones are a body's
bool IsBodyXml(const std::string& fileName) {
	const std::string name = Lower(wxFileName(wxString::FromUTF8(fileName)).GetFullName().ToUTF8().data());
	if (name.find("hair") != std::string::npos)
		return false;

	std::fstream file;
	PlatformUtil::OpenFileStream(file, fileName, std::ios::in | std::ios::binary);
	if (!file.is_open())
		return false;
	std::string head(65536, '\0');
	file.read(head.data(), static_cast<std::streamsize>(head.size()));
	head.resize(static_cast<size_t>(file.gcount()));
	head = Lower(head);
	if (head.find("<system") == std::string::npos)
		return false;

	for (const char* bone : {"breast", "butt", "belly", "thigh", "vagina", "genital", "labia", "soft_", "pelvis", "clit"})
		if (head.find(bone) != std::string::npos)
			return true;
	return false;
}

void ScanXmls(const wxString& folder, const wxString& modFolder, LibraryEntry& entry) {
	if (!wxDirExists(folder))
		return;
	wxArrayString files;
	wxDir::GetAllFiles(folder, &files, "*.xml", wxDIR_FILES | wxDIR_DIRS);
	for (auto& file : files) {
		const std::string path = file.ToUTF8().data();
		if (!IsBodyXml(path))
			continue;
		entry.smpXmls++;
		// Cut as wide text: a folder's name has more bytes than letters when it isn't plain ASCII
		const std::string below = file.Mid(modFolder.length() + 1).ToUTF8().data();
		entry.xmls.push_back(below);
		if (Lower(below).find("softbody") != std::string::npos)
			entry.softbody = true;
	}
}
}

/* PresetLibrary */

const std::vector<LibraryEntry>& PresetLibrary::Get(wxWindow* parent, bool rescan) {
	if (!cacheRead) {
		cacheRead = true;
		if (!rescan && ReadCache(cached))
			return cached;
		rescan = true;
	}
	if (rescan) {
		bool aborted = false;
		std::vector<LibraryEntry> found = Scan(parent, &aborted);
		if (aborted) {
			// A scan cut short isn't the library: what was known stays, and the next time scans again
			cacheRead = false;
			if (cached.empty())
				cached = std::move(found);
			return cached;
		}
		cached = std::move(found);
		WriteCache(cached);
	}
	return cached;
}

std::vector<LibraryEntry> PresetLibrary::Scan(wxWindow* parent, bool* aborted) {
	std::vector<LibraryEntry> entries;
	const wxString modsFolder = wxGetApp().FindMo2ModsFolder();
	if (modsFolder.empty() || !wxDirExists(modsFolder))
		return entries;

	const auto modList = ReadModList();

	wxArrayString mods;
	wxDir dir(modsFolder);
	wxString name;
	for (bool more = dir.GetFirst(&name, wxEmptyString, wxDIR_DIRS); more; more = dir.GetNext(&name))
		mods.Add(name);
	mods.Sort();

	wxProgressDialog progress(_("Preset Library"), _("Looking through the installed mods for body physics..."), static_cast<int>(mods.size()), parent, wxPD_APP_MODAL | wxPD_AUTO_HIDE | wxPD_CAN_ABORT | wxPD_ELAPSED_TIME);
	for (size_t i = 0; i < mods.size(); i++) {
		if (!progress.Update(static_cast<int>(i), mods[i])) {
			if (aborted)
				*aborted = true;
			break;
		}

		const wxString folder = modsFolder + "\\" + mods[i];
		LibraryEntry entry;
		entry.mod = mods[i].ToUTF8().data();
		entry.folder = folder.ToUTF8().data();
		auto listed = modList.find(Lower(entry.mod));
		entry.enabled = listed == modList.end() ? -1 : listed->second;

		// CBPC's files, in SKSE\Plugins
		wxArrayString cbpc;
		if (wxDirExists(folder + "\\SKSE\\Plugins"))
			wxDir::GetAllFiles(folder + "\\SKSE\\Plugins", &cbpc, "CBP*.*", wxDIR_FILES);
		for (auto& file : cbpc) {
			const std::string lower = Lower(wxFileName(file).GetFullName().ToUTF8().data());
			const bool config = lower.size() > 4 && (lower.compare(lower.size() - 4, 4, ".txt") == 0 || lower.compare(lower.size() - 4, 4, ".ini") == 0);
			if (!config)
				continue;
			if (lower.rfind("cbpcollisionconfig", 0) == 0)
				entry.cbpcCollisions++;
			else if (lower.rfind("cbpconfig", 0) == 0 || lower.rfind("cbpcmasterconfig", 0) == 0)
				entry.cbpcPhysics++;
		}

		// Body XMLs: FSMP's folder, and the character assets where bodies link theirs
		ScanXmls(folder + "\\SKSE\\Plugins\\hdtSkinnedMeshConfigs", folder, entry);
		ScanXmls(folder + "\\meshes\\actors\\character\\character assets", folder, entry);
		ScanXmls(folder + "\\meshes\\actors\\character\\Character Assets Female", folder, entry);

		if (entry.cbpcPhysics + entry.cbpcCollisions + entry.smpXmls > 0)
			entries.push_back(std::move(entry));
	}
	wxLogMessage("Preset library: %zu of %zu mods have body physics.", entries.size(), mods.size());
	return entries;
}

bool PresetLibrary::ReadCache(std::vector<LibraryEntry>& entries) {
	std::ifstream file(wxString::FromUTF8(CachePath()).fn_str());
	std::string line;
	if (!std::getline(file, line) || line != cacheVersion)
		return false;

	entries.clear();
	while (std::getline(file, line)) {
		if (line.empty())
			continue;
		std::vector<std::string> fields;
		std::stringstream stream(line);
		std::string field;
		while (std::getline(stream, field, '\t'))
			fields.push_back(field);
		if (fields.size() < 7)
			continue;

		LibraryEntry entry;
		entry.mod = fields[0];
		entry.folder = fields[1];
		entry.enabled = std::atoi(fields[2].c_str());
		entry.cbpcPhysics = std::atoi(fields[3].c_str());
		entry.cbpcCollisions = std::atoi(fields[4].c_str());
		entry.smpXmls = std::atoi(fields[5].c_str());
		entry.softbody = fields[6] == "1";
		for (size_t f = 7; f < fields.size(); f++)
			entry.xmls.push_back(fields[f]);
		entries.push_back(std::move(entry));
	}

	// Enabled or not changes without a scan
	const auto modList = ReadModList();
	for (auto& entry : entries) {
		auto listed = modList.find(Lower(entry.mod));
		entry.enabled = listed == modList.end() ? -1 : listed->second;
	}
	return true;
}

void PresetLibrary::WriteCache(const std::vector<LibraryEntry>& entries) {
	std::ofstream file(wxString::FromUTF8(CachePath()).fn_str(), std::ios::trunc);
	file << cacheVersion << "\n";
	for (auto& entry : entries) {
		file << entry.mod << '\t' << entry.folder << '\t' << entry.enabled << '\t' << entry.cbpcPhysics << '\t' << entry.cbpcCollisions << '\t'
			 << entry.smpXmls << '\t' << (entry.softbody ? "1" : "0");
		for (auto& xml : entry.xmls)
			file << '\t' << xml;
		file << "\n";
	}
}

/* LibraryDialog */

LibraryDialog::LibraryDialog(wxWindow* parent)
	: wxDialog(parent, wxID_ANY, _("Preset Library"), wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER) {
	wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);

	wxStaticText* intro = new wxStaticText(this,
										   wxID_ANY,
										   _("The mods installed in Mod Organizer with body physics, enabled or not: CBPC configs and collisions, body SMP XMLs "
											 "and Softbody XMLs. Opening one reads it over the load order, without enabling it."));
	intro->Wrap(FromDIP(640));
	sizer->Add(intro, 0, wxALL, 10);

	wxBoxSizer* filters = new wxBoxSizer(wxHORIZONTAL);
	filterText = new wxTextCtrl(this, wxID_ANY);
	filterText->SetHint(_("Filter by name"));
	disabledCheck = new wxCheckBox(this, wxID_ANY, _("Disabled mods"));
	disabledCheck->SetValue(true);
	cbpcCheck = new wxCheckBox(this, wxID_ANY, _("CBPC"));
	cbpcCheck->SetValue(true);
	smpCheck = new wxCheckBox(this, wxID_ANY, _("SMP / Softbody"));
	smpCheck->SetValue(true);
	wxButton* rescan = new wxButton(this, wxID_ANY, _("Rescan"));
	rescan->SetToolTip(_("Look through the mods folder again, for mods installed or changed since the last scan."));
	filters->Add(filterText, 1, wxALIGN_CENTER_VERTICAL);
	filters->Add(disabledCheck, 0, wxLEFT | wxALIGN_CENTER_VERTICAL, 10);
	filters->Add(cbpcCheck, 0, wxLEFT | wxALIGN_CENTER_VERTICAL, 10);
	filters->Add(smpCheck, 0, wxLEFT | wxALIGN_CENTER_VERTICAL, 10);
	filters->Add(rescan, 0, wxLEFT | wxALIGN_CENTER_VERTICAL, 10);
	sizer->Add(filters, 0, wxEXPAND | wxLEFT | wxRIGHT, 10);

	list = new wxListCtrl(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(720, 380)), wxLC_REPORT | wxLC_SINGLE_SEL);
	list->AppendColumn(_("Mod"), wxLIST_FORMAT_LEFT, FromDIP(330));
	list->AppendColumn(_("Enabled"), wxLIST_FORMAT_LEFT, FromDIP(70));
	list->AppendColumn(_("CBPC physics"), wxLIST_FORMAT_RIGHT, FromDIP(90));
	list->AppendColumn(_("Collisions"), wxLIST_FORMAT_RIGHT, FromDIP(75));
	list->AppendColumn(_("Body XMLs"), wxLIST_FORMAT_RIGHT, FromDIP(75));
	list->AppendColumn(_("Softbody"), wxLIST_FORMAT_LEFT, FromDIP(65));
	sizer->Add(list, 1, wxEXPAND | wxALL, 10);

	wxBoxSizer* openRow = new wxBoxSizer(wxHORIZONTAL);
	openRow->Add(new wxStaticText(this, wxID_ANY, _("Open")), 0, wxALIGN_CENTER_VERTICAL);
	xmlChoice = new wxChoice(this, wxID_ANY);
	xmlChoice->SetToolTip(_("The whole mod (its CBPC files and XMLs), or one of its body XMLs alone."));
	openRow->Add(xmlChoice, 1, wxLEFT | wxALIGN_CENTER_VERTICAL, 6);
	sizer->Add(openRow, 0, wxEXPAND | wxLEFT | wxRIGHT, 10);

	countText = new wxStaticText(this, wxID_ANY, wxEmptyString);
	countText->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
	sizer->Add(countText, 0, wxLEFT | wxRIGHT | wxTOP, 10);

	wxStdDialogButtonSizer* buttons = new wxStdDialogButtonSizer();
	wxButton* ok = new wxButton(this, wxID_OK, _("Open"));
	buttons->AddButton(ok);
	buttons->AddButton(new wxButton(this, wxID_CANCEL));
	buttons->Realize();
	sizer->Add(buttons, 0, wxEXPAND | wxALL, 10);
	SetSizerAndFit(sizer);

	filterText->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { Fill(); });
	for (wxCheckBox* check : {disabledCheck, cbpcCheck, smpCheck})
		check->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) { Fill(); });
	rescan->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
		PresetLibrary::Get(this, true);
		Fill();
	});
	list->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent&) { OnSelected(); });
	list->Bind(wxEVT_LIST_ITEM_ACTIVATED, [this](wxListEvent&) { Accept(); });
	ok->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Accept(); });

	Fill();
}

void LibraryDialog::Fill() {
	const auto& entries = PresetLibrary::Get(this);
	const std::string filter = ::Lower(filterText->GetValue().ToUTF8().data());

	shown.clear();
	for (auto& entry : entries) {
		if (!filter.empty() && ::Lower(entry.mod).find(filter) == std::string::npos)
			continue;
		if (!disabledCheck->GetValue() && entry.enabled != 1)
			continue;
		const bool cbpc = entry.cbpcPhysics + entry.cbpcCollisions > 0;
		const bool smp = entry.smpXmls > 0;
		if (!((cbpc && cbpcCheck->GetValue()) || (smp && smpCheck->GetValue())))
			continue;
		shown.push_back(&entry);
	}

	list->Freeze();
	list->DeleteAllItems();
	for (size_t i = 0; i < shown.size(); i++) {
		const LibraryEntry& entry = *shown[i];
		const long row = list->InsertItem(static_cast<long>(i), wxString::FromUTF8(entry.mod));
		list->SetItem(row, 1, entry.enabled == 1 ? _("yes") : entry.enabled == 0 ? _("no") : _("?"));
		list->SetItem(row, 2, entry.cbpcPhysics ? wxString::Format("%d", entry.cbpcPhysics) : wxString());
		list->SetItem(row, 3, entry.cbpcCollisions ? wxString::Format("%d", entry.cbpcCollisions) : wxString());
		list->SetItem(row, 4, entry.smpXmls ? wxString::Format("%d", entry.smpXmls) : wxString());
		list->SetItem(row, 5, entry.softbody ? _("yes") : wxString());
		if (entry.enabled == 0)
			list->SetItemTextColour(row, wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
	}
	list->Thaw();

	countText->SetLabel(wxString::Format(_("%zu of %zu mods with body physics. Scanned once and kept; Rescan looks again."), shown.size(), entries.size()));
	OnSelected();
}

const LibraryEntry* LibraryDialog::Selected() const {
	const long row = list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
	return row >= 0 && static_cast<size_t>(row) < shown.size() ? shown[static_cast<size_t>(row)] : nullptr;
}

void LibraryDialog::OnSelected() {
	xmlChoice->Clear();
	const LibraryEntry* entry = Selected();
	FindWindow(wxID_OK)->Enable(entry != nullptr);
	if (!entry) {
		xmlChoice->Enable(false);
		return;
	}

	xmlChoice->Append(_("The whole mod"));
	for (auto& xml : entry->xmls)
		xmlChoice->Append(wxString::FromUTF8(xml));
	xmlChoice->SetSelection(0);
	xmlChoice->Enable(xmlChoice->GetCount() > 1);
}

void LibraryDialog::Accept() {
	const LibraryEntry* entry = Selected();
	if (!entry)
		return;

	const int choice = xmlChoice->GetSelection();
	if (choice > 0 && static_cast<size_t>(choice) <= entry->xmls.size())
		picked = entry->folder + "\\" + entry->xmls[static_cast<size_t>(choice) - 1];
	else
		picked = entry->folder;
	EndModal(wxID_OK);
}

std::string LibraryDialog::Pick(wxWindow* parent, BodyPhysics::ActorScene*) {
	if (wxGetApp().FindMo2ModsFolder().empty()) {
		wxMessageBox(_("The library needs Mod Organizer: BodyPhysics isn't running from a Mod Organizer instance's mods folder."), _("Preset Library"), wxOK | wxICON_INFORMATION, parent);
		return {};
	}

	LibraryDialog dialog(parent);
	return dialog.ShowModal() == wxID_OK ? dialog.GetPicked() : std::string();
}
