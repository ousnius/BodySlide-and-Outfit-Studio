/*
BodySlide and Outfit Studio
See the included LICENSE file
*/
#include "GLPanel.h"
#include "OutfitStudioFrame.h"
#include "ShapeTreeItems.h"
#include "ShrinkwrapInteraction.h"
#include "components/TweakBrush.h"
#include "project/ProjectOperations.h"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <optional>
#include <wx/artprov.h>
#include <wx/display.h>
#include <wx/file.h>
#include <wx/generic/statbmpg.h>
#include <wx/scrolwin.h>
#include <wx/wx.h>

namespace {
using namespace AdaptiveShrinkwrap;
using Spin = wxSpinCtrlDouble;

class ShrinkwrapDialog final : public wxDialog {
	wxGLPanel& editorView;
	std::vector<std::string> names;
	wxGLCanvas* canvas;
	std::unique_ptr<wxGLContext> context;
	GLSurface view;
	Mesh* target = nullptr;
	ProjectionBatch& batch;
	std::vector<Mesh*> previews;
	OutfitProject& project;
	const UndoStateProject& edit;
	const Mesh& sourceMesh;
	wxBoxSizer *latticeControls, *sectionControls, *attachmentControls, *vectorRow;
	wxChoice* tool;
	ToolMode ModeSelected() const { return static_cast<ToolMode>(tool->GetSelection()); }
	bool Direct() const { return ModeSelected() == ToolMode::Projection; }
	bool CageMode() const { return ModeSelected() == ToolMode::Lattice || ModeSelected() == ToolMode::Sections; }
	bool CageVisible() const { return CageMode() && showCage->IsChecked(); }
	void ConfigureMode();
	void ShowSurfaces();
	void UpdateRegion();
	// Direct vertex groups use the captured garment, not cage indices.
	std::optional<VertexPattern> pattern;
	VertexGroups groups;
	VertexGroup vertices;
	wxBoxSizer *groupControls, *pickControls;
	wxCheckBox* pickVertices;
	wxChoice* group;
	wxButton* removeGroup;
	bool GroupMode() const { return Direct() && preserve->IsChecked() && batch.Size() == 1; }
	bool Picking() const { return GroupMode() && pickVertices->IsChecked(); }
	bool AttachmentControls() const { return !Direct() || GroupMode(); }
	VertexGroup& SelectionPoints() { return Picking() ? vertices : selected; }
	void VertexSelectionChanged();
	void AddGroup(bool repeat);
	void RefreshGroups(int active);
	void ChooseGroup();
	void DrawGroups();
	wxChoice* projectionDirection;
	wxCheckBox* preserve;
	wxSizer* castRow;
	Direction DirectionMode() const {
		if (!Direct())
			return ModeSelected() == ToolMode::Sections ? static_cast<Direction>(direction->GetSelection()) : Direction::None;
		if (preserve->IsChecked())
			return Direction::Nearest;
		const Direction modes[] = {Direction::Nearest, Direction::Model, Direction::SourceNormal, Direction::ReferenceNormal};
		int index = projectionDirection->GetSelection();
		return index == wxNOT_FOUND ? Direction::None : modes[index];
	}
	void CastGuide();
	wxCheckBox *showSurface, *transparent, *wireframe, *showReference, *useMask, *includeAttachments;
	Session session;
	const Faces& faces;
	const std::vector<float> noMask;
	std::vector<size_t> masked, selected;
	CageHistory history;
	bool selecting = false, boxing = false, boxTool = false;
	bool addSelection = false, subtractSelection = false;
	wxPoint anchor;
	int pressed = -1;
	std::vector<size_t> BoxSelection();
	std::vector<ScreenControl> ScreenPoints();
	void BoxOutline();
	void SelectAll(Selection mode);
	void EndSelection(bool cancel);
	void SetBoxTool(bool active);
	void SavePreset();
	void LoadPreset();
	int GroupAt(wxPoint pos, bool cycle) const;
	int ReferenceIndex(const std::string& name) const;
	bool BindSet(const std::vector<RegionSettings>& settings, std::vector<Region>& result);
	void RefreshRegions(int active);
	enum class BindAction { Unmasked, Masked, Cage, First, Last, Selected, Remaining, Update, Rebind };
	void DetachGroup();
	wxBoxSizer* gridControls;
	wxCheckBox* gridSettings;
	ProjectionSurface projection;
	int prepared = -1, displayed = -1, displayedReference = -1;
	wxChoice *operation, *layer, *reference, *region, *behavior, *along, *contact, *body, *direction, *cast, *side;
	wxCheckBox *showCage, *localAxes, *showRegions, *showSections;
	wxStaticText *message, *selectionLabel;
	bool fitted = true, validSections = false;
	int navigation = wxMOUSE_BTN_NONE;
	int emphasis = 0;
	void Frame();
	void Guides();
	void Segments(const std::string& name, const Points& ends, Vector3 color);
	void NavigationEnd();
	wxDialog* helpWindow = nullptr;
	void ShowHelp();
	void Key(wxKeyEvent& e);
	wxButton *apply, *removeRegion, *rebind, *detachGroup;
	wxButton *addSelected, *addRemaining, *addCage, *addMasked;
	wxBoxSizer* addSections;
	Spin* projectionInfluence;
	Spin *center[3], *angles[3], *size[3], *resolution[3], *axis[3], *falloff, *strength, *influence, *reach, *rows, *distance, *offset;
	wxScrolledWindow* panel;
	wxBoxSizer* controls;
	bool editing = false;
	int hover = -1;
	int handleType = -1;
	bool localHandles = false;
	wxPoint last;
	Mesh handles;
	TB_XForm brush;
	UndoStateProject stroke;
	TweakPickInfo pick;
	Points before;
	float handleSize = 1;
	bool dragging = false;
	Vector3 pivot;
	GizmoFrame frame;
	wxBoxSizer* Row(const wxString& label);
	wxChoice* Choice(const wxString& label, const wxArrayString& items, int initial = 0);
	Spin* Number(wxBoxSizer* row, double value, double min, double max, double step = .1);
	wxCheckBox* Check(const wxString& label, bool on);
	template<class F>
	wxButton* Button(wxBoxSizer* row, const wxString& label, F action) {
		auto button = new wxButton(panel, wxID_ANY, label, wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
		row->Add(button, 1, wxALL, 2);
		button->Bind(wxEVT_BUTTON, [action](wxCommandEvent&) { action(); });
		return button;
	}
	void Place(const Points& rest);
	void Heading(const wxString& label) {
		auto text = new wxStaticText(panel, wxID_ANY, label);
		text->SetFont(text->GetFont().Bold());
		controls->Add(text, 0, wxLEFT | wxTOP, 5);
	}
	void SelectLayer();
	void BindRegions(BindAction action);
	void InspectRegion();
	void ShowSelection() {
		ShowSurfaces();
		Draw();
	}
	void Slice(bool initial = false);
	void PreviewResult();
	void UpdatePreview(size_t i, const Points& points) {
		auto m = previews[i];
		std::copy(points.begin(), points.end(), m->verts.get());
		m->QueueUpdate(Mesh::UpdateType::Position);
		m->FacetNormals();
	}
	void ErrorText(const wxString& reason) {
		message->SetLabel(reason);
		message->SetToolTip(reason);
		apply->Disable();
	}
	Mesh* Solid(const std::string& name, const Points& vertices, const Faces& triangles, Vector3 color);
	void PointsOverlay(const std::string& name, const Points& points, Vector3 color, int level);
	void Draw();
	void Gizmo();
	void Paint(wxPaintEvent&);
	void Down(wxMouseEvent&);
	void Motion(wxMouseEvent&);
	void Finish(bool cancel);
	int Hit(wxPoint pos, int after = -1);
	Vector3 World(Vector3 p) const { return session.grid.center + session.grid.rotation * p; }

public:
	ShrinkwrapDialog(wxWindow* parent, wxGLPanel& source, const std::vector<Mesh*>& meshes, ProjectionBatch& snapshots, Mesh* base,
					 OutfitProject& owner, const UndoStateProject& state);
	~ShrinkwrapDialog() override {
		if (canvas->HasCapture())
			canvas->ReleaseMouse();
		if (target)
			view.Cleanup();
		editorView.gls.SetContext();
	}
	void EndModal(int code) override {
		// GTK requires the canvas to remain shown while its GL resources are freed.
		if (canvas->HasCapture())
			canvas->ReleaseMouse();
		if (target) {
			view.Cleanup();
			target = nullptr;
		}
		wxDialog::EndModal(code);
	}
	bool Changes(const std::vector<Mesh*>& meshes, std::vector<UndoStateShape>& changes);
};

wxBoxSizer* ShrinkwrapDialog::Row(const wxString& label) {
	auto row = new wxBoxSizer(wxHORIZONTAL);
	controls->Add(row, 0, wxEXPAND | wxLEFT | wxRIGHT, 5);
	if (!label.empty())
		row->Add(new wxStaticText(panel, wxID_ANY, label), 0, wxALIGN_CENTER_VERTICAL | wxALL, 4);
	return row;
}
wxChoice* ShrinkwrapDialog::Choice(const wxString& label, const wxArrayString& items, int initial) {
	auto choice = new wxChoice(panel, wxID_ANY, wxDefaultPosition, wxDefaultSize, items);
	choice->SetSelection(initial);
	choice->SetMinSize(FromDIP(wxSize(135, -1)));
	Row(label)->Add(choice, 1, wxALL, 2);
	return choice;
}
Spin* ShrinkwrapDialog::Number(wxBoxSizer* row, double value, double min, double max, double step) {
	auto spin = new Spin(panel, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(90, -1)), wxSP_ARROW_KEYS, min, max, value, step);
	spin->SetDigits(step == 1 ? 0 : 4);
	spin->SetValue(value);
	row->Add(spin, 1, wxALL, 2);
	return spin;
}
wxCheckBox* ShrinkwrapDialog::Check(const wxString& label, bool on) {
	auto check = new wxCheckBox(panel, wxID_ANY, label);
	check->SetValue(on);
	Row({})->Add(check, 0, wxALL, 4);
	return check;
}

ShrinkwrapDialog::ShrinkwrapDialog(wxWindow* parent,
								   wxGLPanel& source,
								   const std::vector<Mesh*>& meshes,
								   ProjectionBatch& snapshots,
								   Mesh* base,
								   OutfitProject& owner,
								   const UndoStateProject& state)
	: wxDialog(parent, wxID_ANY, _("Shrinkwrap"), wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
	, editorView(source)
	, batch(snapshots)
	, project(owner)
	, edit(state)
	, sourceMesh(*meshes.front())
	, faces(batch.Source(0).faces) {
	auto title = meshes.size() == 1 ? wxString::FromUTF8(meshes.front()->shapeName) : wxString::Format(_("%zu shapes"), meshes.size());
	SetTitle(GetTitle() + " - " + title);
	auto main = new wxBoxSizer(wxHORIZONTAL);
	auto left = new wxBoxSizer(wxVERTICAL);
	main->Add(left, 1, wxEXPAND | wxALL, 5);
	canvas = new wxGLCanvas(this, GLSurface::GetGLAttribs());
	context = std::make_unique<wxGLContext>(canvas, nullptr, &GLSurface::GetGLContextAttribs());
	left->Add(canvas, 1, wxEXPAND);
	canvas->SetMinSize(wxSize(1, 1));
	selectionLabel = new wxStaticText(this, wxID_ANY, _("Selected: 0"));
	message = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
	message->SetMinSize(wxSize(1, -1));
	left->Add(message, 0, wxEXPAND | wxALL, 3);
	auto buttons = new wxBoxSizer(wxHORIZONTAL);
	auto fit = new wxButton(this, wxID_ANY, _("Frame target"));
	buttons->Add(fit);
	const wxSize iconSize(16, 16);
	auto helpIcon = wxBitmapBundle::FromSVGFile(wxString::FromUTF8(Config["AppDir"]) + "/res/images/ShrinkwrapHelp.svg", iconSize);
	if (!helpIcon.IsOk())
		helpIcon = wxArtProvider::GetBitmapBundle(wxART_QUESTION, wxART_BUTTON, iconSize);
	auto help = new wxBitmapButton(this, wxID_HELP, helpIcon);
	help->SetName(_("Shrinkwrap help"));
	help->SetToolTip(_("Shrinkwrap help (F1)"));
	help->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ShowHelp(); });
	buttons->Add(help, 0, wxLEFT | wxEXPAND, 4);
	buttons->Add(selectionLabel, 1, wxALIGN_CENTER_VERTICAL | wxLEFT, 6);
	apply = new wxButton(this, wxID_APPLY, _("Apply"));
	apply->Disable();
	buttons->Add(apply);
	auto cancel = new wxButton(this, wxID_CANCEL, _("Cancel"));
	buttons->Add(cancel);
	SetEscapeId(wxID_NONE);
	cancel->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
	Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent&) { EndModal(wxID_CANCEL); });
	left->Add(buttons, 0, wxEXPAND);
	panel = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxHSCROLL);
	panel->SetScrollRate(FromDIP(15), FromDIP(15));
	controls = new wxBoxSizer(wxVERTICAL);
	panel->SetSizer(controls);
	main->Add(panel, 0, wxEXPAND | wxALL, 5);
	auto& mesh = *meshes.front();
	const auto& original = batch.Source(0);
	wxArrayString choices;
	choices.Add(_("(None)"));
	int initial = 0;
	for (auto m : source.gls.GetMeshesFiltered()) {
		if (std::find(meshes.begin(), meshes.end(), m) != meshes.end() || m->nTris <= 0)
			continue;
		names.push_back(m->shapeName);
		choices.Add(wxString::FromUTF8(m->shapeName));
		if (m == base)
			initial = int(names.size());
	}
	tool = Choice(_("Mode"), {_("Projection"), _("Attachments"), _("Lattice"), _("Section path")});
	tool->GetContainingSizer()->ShowItems(meshes.size() == 1);
	body = Choice(_("Surface"), choices, names.size() == 1 ? 1 : initial);
	showSurface = Check(_("Show surface"), false);
	transparent = new wxCheckBox(panel, wxID_ANY, _("50% opacity"));
	showSurface->GetContainingSizer()->Add(transparent, 0, wxALL, 4);
	transparent->SetToolTip(_("Show the projection surface at half opacity."));
	wireframe = Check(_("Wireframe"), false);
	wireframe->SetToolTip(_("Show edges over the target faces (W)."));
	projectionDirection = Choice(_("Direction"), {_("Nearest surface"), _("Model XYZ"), _("Source normal"), _("Reference normal")});
	direction = Choice(_("Direction"), {_("Off"), _("Model XYZ"), _("Cage UVW"), _("Source normal"), _("Reference normal"), _("Nearest surface")});
	direction->GetContainingSizer()->ShowItems(false);
	vectorRow = Row(_("Vector"));
	for (int k = 0; k < 3; ++k)
		axis[k] = Number(vectorRow, k == 2 ? -1 : 0, -10000, 10000);
	cast = Choice(_("Cast"), {_("Positive"), _("Negative"), _("Both")}, 2);
	vectorRow->ShowItems(false);
	castRow = cast->GetContainingSizer();
	castRow->ShowItems(false);
	side = Choice(_("Faces"), {_("Both"), _("Front"), _("Back")});
	distance = Number(Row(_("Max distance")), 10, .0001, 100000);
	offset = Number(Row(_("Offset")), 0, -100000, 100000, .01);
	projectionInfluence = Number(Row(_("Influence")), 1, 0, 1, .05);
	projectionInfluence->SetToolTip(_("Blend with the original shape. Full projection can flatten thick details."));
	preserve = Check(_("Preserve Shape"), true);
	preserve->SetToolTip(_("Keep each group rigid. A fully masked vertex protects the whole group."));
	auto root = controls;
	groupControls = controls = new wxBoxSizer(wxVERTICAL);
	root->Add(controls, 0, wxEXPAND);
	auto presets = Row({});
	Button(presets, _("Load preset..."), [this] { LoadPreset(); });
	Button(presets, _("Save preset..."), [this] { SavePreset(); });
	group = Choice(_("Vertex group"), {_("(New)")});
	group->SetToolTip(_("Click a group in the preview to select it. Alt-click cycles overlapping groups."));
	pickVertices = Check(_("Select vertices"), false);
	pickVertices->SetToolTip(_("Select on the original mesh. Turn off to preview the fit."));
	pickControls = controls = new wxBoxSizer(wxVERTICAL);
	groupControls->Add(controls, 0, wxEXPAND);
	auto pickRow = Row({});
	Button(pickRow, _("Select linked"), [this] {
		vertices = pattern->Linked(vertices);
		VertexSelectionChanged();
		Draw();
	});
	Button(pickRow, _("Clear selection"), [this] {
		group->SetSelection(0);
		ChooseGroup();
		Draw();
	});
	pickRow = Row({});
	Button(pickRow, _("Add group"), [this] { AddGroup(false); });
	Button(pickRow, _("Repeat"), [this] { AddGroup(true); })->SetToolTip(_("Select one complete row or one linked piece to find matching groups."));
	controls = groupControls;
	auto actions = Row({});
	removeGroup = Button(actions, _("Remove group"), [this] {
		int i = group->GetSelection();
		if (i > 0) {
			groups.erase(groups.begin() + i - 1);
			RefreshGroups(0);
		}
	});
	removeGroup->Disable();
	Button(actions, _("Clear groups"), [this] {
		groups.clear();
		RefreshGroups(0);
	});
	groupControls->ShowItems(false);
	controls = root;
	for (int i = 0; i < mesh.nVerts; ++i)
		if (mesh.mask && mesh.mask[i] > 0)
			masked.push_back(i);
	Vector3 low = original.vertices.front(), high = low;
	for (auto p : original.vertices)
		for (int k = 0; k < 3; k++) {
			low[k] = std::min(low[k], p[k]);
			high[k] = std::max(high[k], p[k]);
		}
	useMask = Check(_("Respect vertex mask"), true);
	useMask->SetToolTip(_("Protect masked vertices during lattice and attachment edits."));
	includeAttachments = Check(_("Use attachments"), true);
	latticeControls = controls = new wxBoxSizer(wxVERTICAL);
	root->Add(controls, 0, wxEXPAND);
	showCage = Check(_("Show cage"), true);
	operation = Choice(_("Transform"), {_("Move"), _("Rotate"), _("Scale")});
	localAxes = Check(_("Use lattice axes"), true);
	const wxArrayString axes{_("U"), _("V"), _("W")};
	auto legend = Row(_("Local axes"));
	for (int k = 0; k < 3; ++k) {
		auto label = new wxStaticText(panel, wxID_ANY, axes[k]);
		label->SetForegroundColour(wxColour(k == 0 ? 255 : 85, k == 1 ? 210 : 90, k == 2 ? 255 : 80));
		label->SetFont(label->GetFont().Bold());
		legend->Add(label, 1, wxALIGN_CENTER_VERTICAL | wxALL, 4);
	}
	layer = Choice(_("Layer axis"), axes);
	layer->SetToolTip(_("Select layer uses the last selected point and this axis."));
	auto row = Row({});
	Button(row, _("Select all"), [this] { SelectAll(Selection::Replace); });
	Button(row, _("Select layer"), [this] { SelectLayer(); });
	Button(row, _("Clear selection"), [this] {
		selected.clear();
		Draw();
	});
	row = Row({});
	Button(row, _("Undo edit"), [this] {
		if (history.Step(session.cage, false))
			PreviewResult();
	});
	Button(row, _("Redo edit"), [this] {
		if (history.Step(session.cage, true))
			PreviewResult();
	});
	Button(row, _("Reset edits"), [this] {
		auto old = session.cage.Controls();
		session.cage.ResetEdits();
		history.Record(old, session.cage.Controls());
		PreviewResult();
	});
	strength = Number(Row(_("Strength")), 1, 0, 1, .05);

	gridSettings = Check(_("Cage settings"), false);
	gridControls = controls = new wxBoxSizer(wxVERTICAL);
	latticeControls->Add(controls, 0, wxEXPAND);
	auto position = Row(_("Center XYZ"));
	auto rotation = Row(_("Degrees XYZ"));

	auto dimensions = Row(_("Size UVW"));
	auto counts = Row(_("Count UVW"));
	int longest = 0, shortest = 0;
	for (int k = 0; k < 3; k++) {
		center[k] = Number(position, (high[k] + low[k]) * .5, -100000, 100000);
		angles[k] = Number(rotation, 0, -360, 360, 1);
		size[k] = Number(dimensions, std::max(.01f, (high[k] - low[k]) * 1.05f), .0001, 100000);
		resolution[k] = Number(counts, 3, 2, 16, 1);
		if (size[k]->GetValue() > size[longest]->GetValue())
			longest = k;
		if (size[k]->GetValue() < size[shortest]->GetValue())
			shortest = k;
	}
	falloff = Number(Row(_("Exterior falloff")), 1, .0001, 100000);
	Button(Row({}), _("Rebuild cage (reset edits)"), [this] { Place(session.cage.Rest()); });
	attachmentControls = controls = new wxBoxSizer(wxVERTICAL);
	root->Add(controls, 0, wxEXPAND);
	Heading(_("Attachments"));
	region = Choice(_("Attachment"), {_("(New)")});
	reference = Choice(_("Attach to"), choices, body->GetSelection());
	reference->SetToolTip(_("Changes the selected attachment. Choose (New) to set another reference before adding."));
	showReference = Check(_("Show attachment reference"), true);
	behavior = Choice(_("Behavior"), {_("Follow"), _("Snap"), _("Rigid")}, state.sliderName.empty() ? 1 : 0);
	behavior->SetToolTip(_("Snap moves vertices onto the reference. Follow and Rigid transfer its active slider movement or pin the region during cage edits."));
	influence = Number(Row(_("Influence")), 1, 0, 1, .05);
	reach = Number(Row(_("Bind distance")), 10, .0001, 100000);
	reach->SetToolTip(_("Maximum search distance when binding. Increasing it keeps the same nearest hit."));
	Heading(_("Add attachment"));
	row = Row({});
	addSelected = Button(row, _("Selected vertices"), [this] { BindRegions(BindAction::Selected); });
	addRemaining = Button(row, _("Remaining groups"), [this] { BindRegions(BindAction::Remaining); });
	addRemaining->SetToolTip(_("Create a new attachment for unassigned groups. With an attachment selected, use the projection surface."));
	row = Row({});
	Button(row, _("Unmasked vertices"), [this] { BindRegions(BindAction::Unmasked); });
	addMasked = Button(row, _("Masked vertices"), [this] { BindRegions(BindAction::Masked); });
	addCage = Button(Row({}), _("Selected cage points"), [this] { BindRegions(BindAction::Cage); });
	addSections = Row({});
	Button(addSections, _("First section"), [this] { BindRegions(BindAction::First); });
	Button(addSections, _("Last section"), [this] { BindRegions(BindAction::Last); });
	row = Row({});
	detachGroup = Button(row, _("Detach group"), [this] { DetachGroup(); });
	detachGroup->SetToolTip(_("Remove the selected vertex group from this attachment. Keep the group and its shape."));
	rebind = Button(row, _("Rebind all"), [this] { BindRegions(BindAction::Rebind); });
	rebind->SetToolTip(_("Recalculate each attachment on its own reference. The preview may stay the same."));
	removeRegion = Button(row, _("Remove attachment"), [this] {
		int i = region->GetSelection();
		if (i > 0) {
			session.regions.erase(session.regions.begin() + i - 1);
			RefreshRegions(0);
			PreviewResult();
		}
	});
	showRegions = Check(_("Highlight attachment"), true);
	sectionControls = controls = new wxBoxSizer(wxVERTICAL);
	root->Add(controls, 0, wxEXPAND);
	along = Choice(_("Length axis"), axes, longest);
	contact = Choice(_("Contact side"), {_("-U"), _("+U"), _("-V"), _("+V"), _("-W"), _("+W")}, 2 * (shortest == longest ? (longest + 1) % 3 : shortest));
	rows = Number(Row(_("Cross-sections")), 8, 2, 2048, 1);
	showSections = Check(_("Show sections"), true);
	showSections->SetToolTip(_("Green crossbars, yellow contact path. White marks the start and pink the end."));
	along->SetToolTip(_("Cage axis from the first section to the last."));
	contact->SetToolTip(_("Choose the cage direction facing the surface. The yellow arrow shows this side."));
	controls = root;
	latticeControls->ShowItems(false);
	attachmentControls->ShowItems(false);
	sectionControls->ShowItems(false);
	includeAttachments->Hide();
	useMask->Hide();
	selectionLabel->Hide();
	SetSizer(main);
	// Match Slider Transfer's monitor and viewport in screen coordinates.
	wxRect viewport = source.GetScreenRect();
	viewport.Intersect(wxDisplay(&source).GetClientArea());
	auto resizePanel = [this, buttons] {
		int width = GetClientSize().x;
		int available = width - buttons->GetMinSize().x - 20;
		panel->SetMinSize(wxSize(std::max(1, std::min({FromDIP(410), width / 2, available})), 1));
	};
	Bind(wxEVT_SIZE, [resizePanel](wxSizeEvent& e) {
		resizePanel();
		e.Skip();
	});
	// Clamp the control pane on small displays and retain horizontal scrolling.
	SetSize(viewport);
	resizePanel();
	Layout();
	panel->FitInside();

	canvas->Bind(wxEVT_PAINT, &ShrinkwrapDialog::Paint, this);
	canvas->Bind(wxEVT_SIZE, [this](wxSizeEvent& e) {
		if (target && e.GetSize().x > 0 && e.GetSize().y > 0) {
			if (fitted && !dragging)
				Frame();
			else
				view.SetSize(e.GetSize().x, e.GetSize().y);
			canvas->Refresh(false);
		}
		e.Skip();
	});
	canvas->Bind(wxEVT_LEFT_DOWN, &ShrinkwrapDialog::Down, this);
	canvas->Bind(wxEVT_LEFT_DCLICK, &ShrinkwrapDialog::Down, this);
	canvas->Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) {
		if (hover >= 0 && !dragging) {
			hover = -1;
			Draw();
		}
	});
	canvas->Bind(wxEVT_MOTION, &ShrinkwrapDialog::Motion, this);
	canvas->Bind(wxEVT_LEFT_UP, [this](wxMouseEvent& e) {
		if (selecting) {
			last = e.GetPosition();
			boxing |= std::max(std::abs(last.x - anchor.x), std::abs(last.y - anchor.y)) >= FromDIP(4);
			EndSelection(false);
		}
		else
			Finish(false);
	});
	canvas->Bind(wxEVT_MOUSE_CAPTURE_LOST, [this](wxMouseCaptureLostEvent&) {
		navigation = wxMOUSE_BTN_NONE;
		EndSelection(true);
		Finish(true);
	});
	canvas->Bind(wxEVT_MOUSEWHEEL, [this](wxMouseEvent& e) {
		if (target && !dragging && !selecting) {
			fitted = false;
			ZoomTarget(view, e.GetWheelRotation(), e.ShiftDown());
			hover = -1;
			Draw();
		}
	});
	for (auto event : {wxEVT_MIDDLE_DOWN, wxEVT_RIGHT_DOWN})
		canvas->Bind(event, [this](wxMouseEvent& e) {
			if (!target || dragging || selecting || navigation != wxMOUSE_BTN_NONE)
				return;
			canvas->SetFocus();
			last = e.GetPosition();
			navigation = e.GetButton();
			canvas->CaptureMouse();
		});
	for (auto event : {wxEVT_MIDDLE_UP, wxEVT_RIGHT_UP})
		canvas->Bind(event, [this](wxMouseEvent& e) {
			if (navigation == e.GetButton())
				NavigationEnd();
		});
	Bind(wxEVT_CHAR_HOOK, &ShrinkwrapDialog::Key, this);
	// wx suppresses CHAR_HOOK during capture. The focused canvas still gets KEY_DOWN.
	canvas->Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& e) {
		if (canvas->HasCapture() && e.GetKeyCode() == WXK_ESCAPE)
			Key(e);
		else
			e.Skip();
	});
	fit->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
		if (target && !dragging && !selecting) {
			Frame();
			Draw();
		}
	});
	apply->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
		if (!dragging && !selecting && apply->IsEnabled())
			EndModal(wxID_OK);
	});
	panel->Bind(wxEVT_CHOICE, [this](wxCommandEvent& e) {
		auto source = e.GetEventObject();
		if (source == group || source == region) {
			if (source == group)
				ChooseGroup();
			else
				InspectRegion();
			return ShowSelection();
		}
		if (source == tool) {
			pickVertices->SetValue(false);
			panel->Scroll(0, 0);
			return ConfigureMode();
		}
		if (source == along || source == contact) {
			emphasis = source == along ? 1 : 2;
			if (contact->GetSelection() / 2 == along->GetSelection()) {
				int other = (along->GetSelection() + 1) % 3;
				if (source == along)
					contact->SetSelection(2 * other + contact->GetSelection() % 2);
				else
					along->SetSelection(other);
			}
			Slice();
			return;
		}
		if (source == layer)
			emphasis = 0;
		if (source == operation || source == layer) {
			Draw();
			return;
		}
		if ((source == reference || source == behavior) && region->GetSelection() > 0)
			return BindRegions(BindAction::Update);
		if (source == body && session.regions.empty())
			reference->SetSelection(body->GetSelection());
		PreviewResult();
	});
	auto updateCount = [this](wxCommandEvent&) {
		if (!editing && (!validSections || int(rows->GetValue()) != int(session.sections.size())))
			Slice();
	};
	rows->Bind(wxEVT_TEXT, updateCount);
	rows->Bind(wxEVT_SPINCTRLDOUBLE, updateCount);
	panel->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& e) {
		auto source = e.GetEventObject();
		if (source == preserve)
			pickVertices->SetValue(false);
		if (source == preserve || source == pickVertices || source == gridSettings)
			return ConfigureMode();
		if (source == showSurface || source == transparent || source == showReference)
			return ShowSelection();
		if (source == showCage) {
			SetBoxTool(false);
			hover = -1;
			return Draw();
		}
		if (source != includeAttachments && source != useMask)
			return Draw();
		PreviewResult();
	});
	for (auto field : {strength, influence, projectionInfluence, distance, offset, axis[0], axis[1], axis[2]}) {
		auto update = [this](wxCommandEvent&) { PreviewResult(); };
		field->Bind(wxEVT_TEXT, update);
		field->Bind(wxEVT_SPINCTRLDOUBLE, update);
	}
	ConfigureMode();
}

void ShrinkwrapDialog::SavePreset() {
	int id = body->GetSelection();
	if (id <= 0) {
		wxMessageBox(_("Choose a projection surface first."), GetTitle(), wxOK, this);
		return;
	}
	wxFileDialog file(this, _("Save Shrinkwrap preset"), "", "", _("Shrinkwrap presets (*.json)|*.json"), wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
	if (file.ShowModal() != wxID_OK)
		return;
	ShrinkwrapPreset preset;
	preset.surface = names[id - 1];
	preset.distance = distance->GetValue();
	preset.offset = offset->GetValue();
	preset.groups = groups;
	preset.useAttachments = includeAttachments->IsChecked();
	for (const auto& r : session.regions)
		preset.attachments.push_back(r);
	std::string data;
	try {
		data = preset.Encode(sourceMesh.shapeName, batch.Source(0));
	}
	catch (const std::exception&) {
		wxMessageBox(_("Cannot encode the preset."), GetTitle(), wxOK, this);
		return;
	}
	wxTempFile out(file.GetPath());
	if (data.size() > ShrinkwrapPreset::MaxFileSize || !out.IsOpened() || !out.Write(data.data(), data.size()) || !out.Commit())
		wxMessageBox(_("Cannot save the preset."), GetTitle(), wxOK, this);
}

void ShrinkwrapDialog::LoadPreset() {
	wxFileDialog file(this, _("Load Shrinkwrap preset"), "", "", _("Shrinkwrap presets (*.json)|*.json"), wxFD_OPEN | wxFD_FILE_MUST_EXIST);
	if (file.ShowModal() != wxID_OK)
		return;
	wxFile input(file.GetPath());
	auto size = input.IsOpened() ? input.Length() : -1;
	if (size <= 0 || size > wxFileOffset(ShrinkwrapPreset::MaxFileSize)) {
		wxMessageBox(_("Cannot read the preset."), GetTitle(), wxOK, this);
		return;
	}
	std::string data(size_t(size), 0);
	if (input.Read(data.data(), data.size()) != size) {
		wxMessageBox(_("Incomplete preset file."), GetTitle(), wxOK, this);
		return;
	}
	auto preset = ShrinkwrapPreset::Decode(data, sourceMesh.shapeName, batch.Source(0));
	if (!preset) {
		wxMessageBox(_("Invalid preset or different target shape or topology."), GetTitle(), wxOK, this);
		return;
	}
	int id = ReferenceIndex(preset->surface);
	ProjectionSurface next;
	auto mesh = id ? editorView.GetMesh(preset->surface) : nullptr;
	if (!mesh || !next.Reset(ReadReference(*mesh, id))) {
		wxMessageBox(_("Missing or invalid surface: ") + wxString::FromUTF8(preset->surface), GetTitle(), wxOK, this);
		return;
	}
	Session staged;
	if (!BindSet(preset->attachments, staged.regions)) {
		wxMessageBox(_("Cannot bind the preset. Check the reference shapes and bind distances."), GetTitle(), wxOK, this);
		return;
	}
	PathOptions options;
	options.direction = Direction::Nearest;
	options.ray.maxDistance = preset->distance;
	options.offset = preset->offset;
	bool attach = preset->useAttachments && !staged.regions.empty();
	auto status = !preset->groups.empty() || attach ? batch.ProjectGroups(next, options, preset->groups, staged, {}, attach)
												  : batch.Project(next, options, 1, true);
	if (!status) {
		wxMessageBox(_("Cannot project the preset in this pose. Settings unchanged."), GetTitle(), wxOK, this);
		return;
	}
	editing = true;
	projection = std::move(next);
	prepared = id;
	body->SetSelection(id);
	reference->SetSelection(id);
	distance->SetValue(preset->distance);
	offset->SetValue(preset->offset);
	includeAttachments->SetValue(preset->useAttachments);
	session.regions.swap(staged.regions);
	groups.swap(preset->groups);
	editing = false;
	RefreshRegions(0);
	RefreshGroups(0);
}

void ShrinkwrapDialog::VertexSelectionChanged() {
	group->SetSelection(0);
	removeGroup->Disable();
	region->SetSelection(0);
	UpdateRegion();
}

void ShrinkwrapDialog::ChooseGroup() {
	int index = group->GetSelection();
	vertices.clear();
	int match = 0;
	if (index > 0) {
		const auto& members = groups[index - 1];
		for (auto i : members)
			if (pattern->Primary(i))
				vertices.push_back(i);
		for (size_t i = 0; i < session.regions.size(); ++i) {
			if (GroupAttached(members, session.regions[i].indices)) {
				match = int(i + 1);
				break;
			}
		}
	}
	region->SetSelection(match);
	removeGroup->Enable(index > 0);
	InspectRegion();
}

void ShrinkwrapDialog::RefreshGroups(int active) {
	hover = -1;
	group->Clear();
	group->Append(_("(New)"));
	for (size_t i = 0; i < groups.size(); ++i) {
		size_t count = std::count_if(groups[i].begin(), groups[i].end(), [&](auto j) { return pattern->Primary(j); });
		group->Append(wxString::Format(_("Group %zu (%zu)"), i + 1, count));
	}
	group->SetSelection(active);
	ChooseGroup();
	pickVertices->SetValue(false);
	ConfigureMode();
}

void ShrinkwrapDialog::AddGroup(bool repeat) {
	size_t start = groups.size();
	if (!pattern->Add(batch.Source(0), vertices, repeat, groups)) {
		ErrorText(_("Select at least two vertices outside existing groups."));
		return;
	}
	RefreshGroups(int(start + 1));
}

void ShrinkwrapDialog::DrawGroups() {
	Points points, assigned, active, highlight;
	const auto pending = boxing ? BoxSelection() : VertexGroup{};
	const auto& selection = boxing ? pending : vertices;
	if (Picking()) {
		for (size_t i = 0; i < batch.Source(0).vertices.size(); ++i)
			if (pattern->Primary(i))
				points.push_back(target->verts[i]);
		for (const auto& members : groups)
			for (auto i : members)
				if (pattern->Primary(i))
					assigned.push_back(target->verts[i]);
		if (hover >= 0)
			highlight.push_back(target->verts[hover]);
	}
	else if (hover >= 0 && hover != group->GetSelection() - 1 && size_t(hover) < groups.size()) {
		for (auto i : groups[hover])
			if (pattern->Primary(i))
				highlight.push_back(target->verts[i]);
	}
	for (auto i : selection)
		active.push_back(target->verts[i]);
	PointsOverlay("vertices", points, {0, 1, 1}, 5);
	PointsOverlay("grouped", assigned, {.1f, .9f, .3f}, 6);
	PointsOverlay("active", active, {1, .32f, .05f}, 7);
	PointsOverlay("hover", highlight, {1, 1, 1}, 8);
	auto label = wxString::Format(_("Groups: %zu   Selected: %zu"), groups.size(), selection.size());
	if (selectionLabel->GetLabel() != label)
		selectionLabel->SetLabel(label);
	BoxOutline();
}

void ShrinkwrapDialog::ConfigureMode() {
	if (GroupMode() && !pattern)
		pattern.emplace(batch.Source(0));
	groupControls->ShowItems(GroupMode());
	pickControls->ShowItems(Picking());
	bool sections = ModeSelected() == ToolMode::Sections;
	bool keep = Direct() && preserve->IsChecked();
	projectionDirection->GetContainingSizer()->ShowItems(Direct() && !keep);
	projectionInfluence->GetContainingSizer()->ShowItems(Direct() && !keep);
	preserve->Show(Direct());
	direction->GetContainingSizer()->ShowItems(sections);
	side->GetContainingSizer()->ShowItems((Direct() && !keep) || sections);
	distance->GetContainingSizer()->ShowItems(Direct() || sections);
	offset->GetContainingSizer()->ShowItems(Direct() || sections);
	latticeControls->ShowItems(CageMode());
	gridControls->ShowItems(CageMode() && gridSettings->IsChecked());
	attachmentControls->ShowItems(AttachmentControls());
	sectionControls->ShowItems(sections);
	useMask->Show(!Direct() && !masked.empty());
	selectionLabel->Show(CageMode() || GroupMode());
	SetBoxTool(false);
	if (Picking() || CageMode())
		canvas->SetFocus();
	if (target)
		view.ClearOverlays();
	handleType = hover = -1;
	UpdateRegion();
	Layout();
	if (!Direct() && session.cage.Rest().empty())
		return Place(batch.Source(0).vertices);
	PreviewResult();
}

void ShrinkwrapDialog::UpdateRegion() {
	int active = region->GetSelection();
	int index = group->GetSelection();
	bool visible = AttachmentControls();
	bool attached = active > 0 && index > 0 && GroupAttached(groups[index - 1], session.regions[active - 1].indices);
	addSelected->GetContainingSizer()->ShowItems(visible && (GroupMode() || !groups.empty() || !vertices.empty()));
	addSelected->Enable(!vertices.empty() && !attached);
	addRemaining->Enable(!groups.empty() && !RemainingGroups(groups, session.regions, batch.Source(0).vertices.size()).empty());
	addMasked->Enable(!masked.empty());
	addCage->Show(visible && (CageMode() || !selected.empty()));
	addCage->Enable(!selected.empty());
	addSections->ShowItems(visible && (ModeSelected() == ToolMode::Sections || (ModeSelected() == ToolMode::Attachments && validSections)));
	detachGroup->Show(GroupMode());
	detachGroup->Enable(attached);
	removeRegion->Enable(active > 0);
	rebind->Enable(!session.regions.empty());
	includeAttachments->Show((ModeSelected() == ToolMode::Lattice || GroupMode()) && !session.regions.empty());
	panel->Layout();
	panel->FitInside();
}

// Reference display is independent of the active evaluator and its last result.
void ShrinkwrapDialog::ShowSurfaces() {
	if (!target)
		return;
	int id = body->GetSelection(), ref = AttachmentControls() ? reference->GetSelection() : 0;
	bool separate = ref > 0 && ref != id;
	if (showReference->IsShown() != separate) {
		showReference->Show(separate);
		panel->Layout();
		panel->FitInside();
	}
	showSurface->Enable(id > 0);
	transparent->Enable(id > 0 && showSurface->IsChecked());
	auto visible = VisibleSurfaces(id, ref, showSurface->IsChecked(), showReference->IsChecked());
	auto display = [&](const char* name, int index, bool show, int& cached, Vector3 color, float opacity) {
		auto m = view.GetMesh(name);
		if (m)
			m->bVisible = false;
		if (!show)
			return;
		if (!m || cached != index) {
			auto mesh = editorView.GetMesh(names[index - 1]);
			if (!mesh)
				return;
			auto s = ReadReference(*mesh, index);
			if (s.faces.empty() || std::any_of(s.faces.begin(), s.faces.end(), [&](auto face) { return std::max({face.p1, face.p2, face.p3}) >= s.vertices.size(); }))
				return;
			m = Solid(name, s.vertices, s.faces, color);
			cached = index;
		}
		m->prop.alpha = opacity;
		m->bVisible = true;
	};
	display("projection", id, visible.projection, displayed, {.49f, .52f, .55f}, transparent->IsChecked() ? .5f : 1.f);
	display("attachment", ref, visible.attachment, displayedReference, {.46f, .55f, .69f}, 1.f);
}

void ShrinkwrapDialog::Frame() {
	auto sz = canvas->GetClientSize();
	if (sz.x <= 0 || sz.y <= 0)
		return;
	view.SetSize(sz.x, sz.y);
	Points points;
	for (auto m : previews)
		points.insert(points.end(), m->verts.get(), m->verts.get() + m->nVerts);
	if (CageVisible())
		for (auto p : session.cage.Controls())
			points.push_back(World(p));
	FrameTarget(view, points, sz.x, sz.y);
	fitted = true;
}

void ShrinkwrapDialog::NavigationEnd() {
	navigation = wxMOUSE_BTN_NONE;
	if (canvas->HasCapture())
		canvas->ReleaseMouse();
}

void ShrinkwrapDialog::ShowHelp() {
	if (!helpWindow) {
		// Use the dialog's effective appearance, including System mode.
		const bool dark = GetBackgroundColour().GetLuminance() < 0.5;
		const wxString dir = wxString::FromUTF8(Config["AppDir"].c_str()) + "/res/help/";
		wxBitmap guide(dir + (dark ? "Shrinkwrap-dark.png" : "Shrinkwrap-light.png"), wxBITMAP_TYPE_PNG);
		if (!guide.IsOk()) {
			wxMessageBox(_("Could not load the Shrinkwrap guide."), GetTitle(), wxOK | wxICON_ERROR, this);
			return;
		}

		helpWindow = new wxDialog(this, wxID_ANY, _("Shrinkwrap help"), wxDefaultPosition, wxDefaultSize,
								  wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxMAXIMIZE_BOX);
		auto page = new wxScrolledWindow(helpWindow);
		page->SetMinSize(wxSize(1, 1));
		auto windowLayout = new wxBoxSizer(wxVERTICAL);
		windowLayout->Add(page, 1, wxEXPAND);
		helpWindow->SetSizer(windowLayout);
		page->SetScrollRate(FromDIP(20), FromDIP(20));
		auto image = new wxGenericStaticBitmap(page, wxID_ANY, guide);
		image->SetScaleMode(wxStaticBitmap::Scale_AspectFit);
		image->SetMinSize(FromDIP(wxSize(1080, 840)));
		auto layout = new wxBoxSizer(wxVERTICAL);
		layout->Add(image, 1, wxEXPAND);
		page->SetSizer(layout);

		helpWindow->SetClientSize(FromDIP(wxSize(1296, 1008)));
		wxSize size = helpWindow->GetSize();
		size.DecTo(wxDisplay(this).GetClientArea().GetSize());
		helpWindow->SetSize(size);
		helpWindow->CentreOnParent();
		helpWindow->Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent&) {
			helpWindow->Hide();
			canvas->SetFocus();
		});
		helpWindow->Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& e) {
			if (e.GetKeyCode() == WXK_ESCAPE)
				helpWindow->Close();
			else
				e.DoAllowNextEvent();
		});
	}
	helpWindow->Show();
	helpWindow->Raise();
}

void ShrinkwrapDialog::Key(wxKeyEvent& e) {
	const int key = e.GetKeyCode();
	const int mods = e.GetModifiers();
	if (key == WXK_F1 && mods == wxMOD_NONE) {
		if (!canvas->HasCapture() && !e.IsAutoRepeat())
			ShowHelp();
		return;
	}
	if (key == WXK_ESCAPE) {
		// Holding Escape after dismissing help or a drag must not cancel the entire tool.
		if (e.IsAutoRepeat())
			return;
		if (selecting)
			EndSelection(true);
		else if (dragging)
			Finish(true);
		else if (navigation != wxMOUSE_BTN_NONE)
			NavigationEnd();
		else if (boxTool)
			SetBoxTool(false);
		else if (Picking()) {
			pickVertices->SetValue(false);
			ConfigureMode();
		}
		else
			EndModal(wxID_CANCEL);
		return;
	}
	// Let controls process their normal key events without forwarding the hook to the application.
	if (!target || !canvas->HasFocus() || selecting || dragging || navigation != wxMOUSE_BTN_NONE)
		return e.DoAllowNextEvent();
	if (key == 'W' && mods == wxMOD_NONE) {
		wireframe->SetValue(!wireframe->IsChecked());
		Draw();
	}
	else if ((key == WXK_NUMPAD5 && mods == wxMOD_NONE)
			 || ((key == WXK_NUMPAD1 || key == WXK_NUMPAD3 || key == WXK_NUMPAD7) && (mods == wxMOD_NONE || mods == wxMOD_CONTROL))) {
		if (key == WXK_NUMPAD5)
			view.SetPerspective(!view.perspective);
		else {
			bool reverse = e.ControlDown();
			if (key == WXK_NUMPAD1)
				view.SetViewPreset(reverse ? "back" : "front");
			else if (key == WXK_NUMPAD3)
				view.SetViewPreset(reverse ? "left" : "right");
			else
				view.SetViewPreset(reverse ? "bottom" : "top");
			view.SetPerspective(false);
		}
		hover = -1;
		Frame();
		Draw();
	}
	else if (Picking()) {
		if (key == 'L' && (mods == wxMOD_NONE || mods == wxMOD_SHIFT) && hover >= 0) {
			auto linked = pattern->Linked({size_t(hover)});
			vertices = SelectControls(vertices, linked, e.ShiftDown() ? Selection::Subtract : Selection::Add, batch.Source(0).vertices.size());
		}
		else if (key == 'A' && (mods == wxMOD_NONE || mods == wxMOD_ALT)) {
			vertices.clear();
			if (!e.AltDown())
				for (size_t i = 0; i < batch.Source(0).vertices.size(); ++i)
					if (pattern->Primary(i))
						vertices.push_back(i);
		}
		else
			return e.DoAllowNextEvent();
		VertexSelectionChanged();
		Draw();
	}
	else if (!CageVisible())
		e.DoAllowNextEvent();
	else if (key == WXK_TAB && mods == wxMOD_NONE && !selected.empty()) {
		auto points = ScreenPoints();
		for (auto& point : points)
			if (point.index == selected.back()) {
				int hit = PickControl(points, std::lround(point.x), std::lround(point.y), FromDIP(9), int(point.index));
				SelectControl(selected, hit, false, false);
				hover = -1;
				Draw();
				break;
			}
	}
	else if (key == 'A' && (mods == wxMOD_NONE || mods == wxMOD_ALT)) {
		if (e.AltDown()) {
			selected.clear();
			Draw();
		}
		else
			SelectAll(Selection::Replace);
	}
	else if (key == 'I' && mods == wxMOD_CONTROL)
		SelectAll(Selection::Invert);
	else if ((key == WXK_NUMPAD_ADD || key == WXK_NUMPAD_SUBTRACT) && mods == wxMOD_CONTROL) {
		SelectRing(selected, session.cage, session.grid, key == WXK_NUMPAD_ADD);
		Draw();
	}
	else if (key == 'B' && mods == wxMOD_NONE && !e.IsAutoRepeat())
		SetBoxTool(!boxTool);
	else if (((key == 'Z' || key == 'Y') && mods == wxMOD_CONTROL) || (key == 'Z' && mods == (wxMOD_CONTROL | wxMOD_SHIFT))) {
		if (history.Step(session.cage, key == 'Y' || e.ShiftDown()))
			PreviewResult();
	}
	else
		e.DoAllowNextEvent();
}

void ShrinkwrapDialog::Place(const Points& rest) {
	Grid grid;
	for (int k = 0; k < 3; k++) {
		grid.center[k] = center[k]->GetValue();
		grid.dimensions[k] = size[k]->GetValue();
		grid.count[k] = int(resolution[k]->GetValue());
		Vector3 angle;
		angle[k] = angles[k]->GetValue() * .01745329252;
		grid.rotation = nifly::RotVecToMat(angle) * grid.rotation;
	}
	grid.falloff = falloff->GetValue();
	if (!session.Place(grid, rest))
		return ErrorText(_("Invalid cage or target geometry."));
	history = {};
	selected.clear();
	hover = -1;
	if (target)
		view.ClearOverlays();
	handleType = -1;
	Slice(true);
	if (target && fitted) {
		Frame();
		Draw();
	}
}
void ShrinkwrapDialog::SelectLayer() {
	if (selected.empty())
		return;
	int k = layer->GetSelection();
	auto index = [&](size_t i) { return ControlUVW(i, session.grid)[k]; };
	auto active = index(selected.back());
	selected.clear();
	for (size_t i = 0; i < session.cage.Controls().size(); ++i)
		if (index(i) == active)
			selected.push_back(i);
	Draw();
}
int ShrinkwrapDialog::GroupAt(wxPoint pos, bool cycle) const {
	if (groups.empty())
		return -1;
	std::vector<ScreenControl> points(target->nVerts);
	for (int i = 0; i < target->nVerts; ++i) {
		auto& p = points[i];
		p.index = SIZE_MAX;
		if (!view.ProjectPointToViewport(target->verts[i], p.x, p.y, &p.depth))
			p.depth = 2;
	}
	for (size_t g = 0; g < groups.size(); ++g)
		for (auto i : groups[g])
			points[i].index = g;
	return PickVertexGroup(points, faces, groups.size(), pos.x, pos.y, FromDIP(9), cycle ? group->GetSelection() - 1 : -1);
}

int ShrinkwrapDialog::ReferenceIndex(const std::string& name) const {
	auto it = std::find(names.begin(), names.end(), name);
	return it == names.end() ? 0 : int(it - names.begin()) + 1;
}

void ShrinkwrapDialog::RefreshRegions(int active) {
	region->Clear();
	region->Append(_("(New)"));
	for (size_t i = 0; i < session.regions.size(); ++i) {
		const auto& r = session.regions[i];
		region->Append(wxString::Format("%zu. ", i + 1) + wxString::FromUTF8(r.reference) + wxString::Format(" (%zu)", r.indices.size()));
	}
	region->SetSelection(active);
	InspectRegion();
}

void ShrinkwrapDialog::InspectRegion() {
	UpdateRegion();
	int n = region->GetSelection();
	if (n > 0) {
		auto& r = session.regions[n - 1];
		editing = true;
		reference->SetSelection(ReferenceIndex(r.reference));
		reach->SetValue(r.distance);
		influence->SetValue(r.weight);
		behavior->SetSelection(r.rigid ? 2 : r.mode == Mode::Snap ? 1 : 0);
		editing = false;
	}
}

bool ShrinkwrapDialog::BindSet(const std::vector<RegionSettings>& settings, std::vector<Region>& result) {
	return BindAttachments(settings, result, batch.Source(0).vertices, project, sourceMesh, edit, [&](const std::string& name) {
		int id = ReferenceIndex(name);
		return std::make_pair(id ? editorView.GetMesh(name) : nullptr, id);
	});
}

void ShrinkwrapDialog::DetachGroup() {
	int active = region->GetSelection(), index = group->GetSelection();
	if (active <= 0 || index <= 0)
		return;
	if (!DetachFromRegion(session.regions, active - 1, groups[index - 1])) {
		message->SetLabel(_("Cannot detach this group. Check the remaining attachment."));
		return;
	}
	RefreshRegions(0);
	ChooseGroup();
	PreviewResult();
}

void ShrinkwrapDialog::BindRegions(BindAction action) {
	int active = region->GetSelection();
	bool adding = action != BindAction::Update && action != BindAction::Rebind;
	// A selected tip often follows a different mesh from the rest of the strap.
	int id = action == BindAction::Remaining && active > 0 ? body->GetSelection() : reference->GetSelection();
	auto reject = [&](const wxString& reason) {
		InspectRegion();
		message->SetLabel(reason);
		message->SetToolTip(reason);
	};
	if (id <= 0 && (action != BindAction::Rebind || active > 0))
		return reject(_("Choose an attachment reference."));
	RegionSettings added;
	if (adding) {
		switch (action) {
			case BindAction::Unmasked:
				for (size_t i = 0; i < batch.Source(0).vertices.size(); ++i)
					if (batch.Mask(0).empty() || batch.Mask(0)[i] < 1)
						added.indices.push_back(i);
				break;
			case BindAction::Masked:
				if (masked.empty())
					return reject(_("Mask vertices in Outfit Studio or choose another region."));
				added.indices = masked;
				break;
			case BindAction::Cage:
				if (selected.empty())
					return reject(_("Select points in Lattice mode first."));
				added.indices = session.cage.InfluencedVertices(selected);
				break;
			case BindAction::Remaining:
				if (groups.empty())
					return reject(_("Define vertex groups under Preserve Shape first."));
				added.indices = RemainingGroups(groups, session.regions, batch.Source(0).vertices.size());
				break;
			case BindAction::Selected:
				if (!pattern || vertices.empty())
					return reject(_("Select vertices under Preserve Shape first."));
				added.indices = pattern->Expand(vertices);
				break;
			case BindAction::First:
			case BindAction::Last:
				if (!validSections)
					return reject(_("Set up the sections in Section path first."));
				added.indices = (action == BindAction::First ? session.sections.front() : session.sections.back()).members;
				break;
			default:
				return;
		}
		if (added.indices.empty())
			return reject(_("No vertices in this region. Try a different selection."));
		if ((GroupMode() || useMask->IsChecked()) && !masked.empty() && std::all_of(added.indices.begin(), added.indices.end(), [&](auto i) { return batch.Mask(0)[i] == 1; }))
			return reject(GroupMode() ? _("Select unmasked vertices.") : _("This region is protected. Clear Respect vertex mask to move it."));
		std::sort(added.indices.begin(), added.indices.end());
		for (auto& old : session.regions)
			for (auto i : old.indices)
				if (std::binary_search(added.indices.begin(), added.indices.end(), i))
					return reject(_("Attachment regions must not overlap."));
	}

	auto configure = [&](RegionSettings& r) {
		r.reference = names[id - 1];
		r.distance = reach->GetValue();
		r.weight = influence->GetValue();
		r.rigid = behavior->GetSelection() == 2;
		r.mode = behavior->GetSelection() == 1 ? Mode::Snap : Mode::Follow;
	};
	std::vector<RegionSettings> settings;
	if (adding) {
		configure(added);
		settings.push_back(std::move(added));
	}
	else {
		for (size_t i = 0; i < session.regions.size(); ++i) {
			bool current = active == int(i + 1);
			if (action == BindAction::Update && !current)
				continue;
			settings.push_back(session.regions[i]);
			if (current)
				configure(settings.back());
		}
	}
	std::vector<Region> next;
	if (settings.empty() || !BindSet(settings, next))
		return reject(_("Cannot bind attachment. Check the reference, bind distance and behavior."));
	if (adding) {
		session.regions.push_back(std::move(next.front()));
		active = int(session.regions.size());
		includeAttachments->SetValue(true);
	}
	else if (action == BindAction::Update)
		session.regions[active - 1] = std::move(next.front());
	else
		session.regions.swap(next);
	RefreshRegions(active);
	if (Picking() && adding) {
		pickVertices->SetValue(false);
		return ConfigureMode();
	}
	Points previous;
	if (action == BindAction::Rebind && target && !Picking())
		previous.assign(target->verts.get(), target->verts.get() + target->nVerts);
	PreviewResult();
	if (action == BindAction::Rebind) {
		auto count = session.regions.size();
		auto status = wxString::Format(wxPLURAL("Rebound %zu attachment.", "Rebound %zu attachments.", count), count);
		if (!message->GetLabel().empty())
			status += " " + message->GetLabel();
		else if (!previous.empty() && std::equal(previous.begin(), previous.end(), target->verts.get()))
			status += " " + _("Preview unchanged.");
		message->SetLabel(status);
		message->SetToolTip(status);
	}
}

void ShrinkwrapDialog::Slice(bool initial) {
	int c = contact->GetSelection();
	int count = int(rows->GetValue());
	// Try fewer intervals for short bands on creation. Never override a manual count.
	while (true) {
		validSections = bool(session.Slice(faces, along->GetSelection(), c / 2, c % 2 ? 1 : -1, count));
		if (validSections || !initial || count <= 2)
			break;
		count = std::max(2, count / 2);
	}
	if (initial && validSections) {
		editing = true;
		rows->SetValue(count);
		editing = false;
	}
	PreviewResult();
}

void ShrinkwrapDialog::PreviewResult() {
	if (!target || editing)
		return;
	int i = region->GetSelection();
	if (AttachmentControls() && i > 0)
		session.regions[i - 1].weight = influence->GetValue();
	ShowSurfaces();
	auto mode = PreviewMode(ModeSelected(), includeAttachments->IsChecked());
	PathOptions options;
	options.direction = DirectionMode();
	options.ray.direction = static_cast<AABBTree::RayDirection>(cast->GetSelection());
	bool keep = Direct() && preserve->IsChecked();
	options.ray.side = keep ? AABBTree::RaySide::TwoSided : static_cast<AABBTree::RaySide>(side->GetSelection());
	options.ray.maxDistance = distance->GetValue();
	options.offset = offset->GetValue();
	bool projecting = Direct() || (mode == Preview::Sections && options.direction != Direction::None);
	for (int k = 0; k < 3; ++k)
		options.axis[k] = axis[k]->GetValue();
	bool vector = UsesVector(options.direction);
	bool ray = options.direction != Direction::Nearest && options.direction != Direction::None;
	if (axis[0]->IsShown() != vector || cast->IsShown() != ray) {
		vectorRow->ShowItems(vector);
		castRow->ShowItems(ray);
		panel->Layout();
		panel->FitInside();
	}
	cast->Enable(projecting && options.direction != Direction::Nearest);
	for (auto field : std::initializer_list<wxWindow*>{distance, side, offset})
		field->Enable(projecting);
	int id = body->GetSelection();
	auto fail = [&](const wxString& reason) {
		ErrorText(reason);
		for (size_t j = 0; j < previews.size(); ++j)
			UpdatePreview(j, batch.Source(j).vertices);
		Draw();
	};
	bool attach = GroupMode() && includeAttachments->IsChecked() && !session.regions.empty();
	if (Picking())
		return fail({});
	if (projecting && UsesVector(options.direction) && options.axis.IsZero())
		return fail(_("Enter a nonzero projection direction."));
	if (mode == Preview::Sections && !validSections)
		return fail(_("Choose a valid strap axis and section count first."));
	if (projecting && id <= 0)
		return fail(_("Choose a projection surface."));
	if (projecting && id != prepared) {
		auto mesh = editorView.GetMesh(names[id - 1]);
		if (!mesh)
			return fail(_("Projection reference is missing."));
		auto s = ReadReference(*mesh, id);
		prepared = -1;
		if (!projection.Reset(std::move(s)))
			return fail(_("Invalid projection surface."));
		prepared = id;
	}
	if (Direct()) {
		auto status = GroupMode() && (!groups.empty() || attach)
						  ? batch.ProjectGroups(projection, options, groups, session, {}, attach)
						  : batch.Project(projection, options, keep ? 1.f : float(projectionInfluence->GetValue()), keep);
		if (!status && keep) {
			if (status.error == Error::Topology)
				return fail(GroupMode() ? _("Select a row of vertices and use Add group or Repeat.") : _("Select one shape to define vertex groups."));
			if (status.error == Error::Miss)
				return fail(_("Increase Max distance to reach the whole selection."));
			return fail(_("Check the selected groups and attachments."));
		}
		if (!status)
			return fail(_("Check the projection direction and mesh normals."));
	}
	else if (!session.Evaluate(mode, CageMode() ? strength->GetValue() : 0, {}, &projection, options, useMask->IsChecked() ? batch.Mask(0) : noMask))
		return fail(mode == Preview::Sections ? _("Check the attachment and sections.") : _("Check the attachment reference and region."));

	bool moved = false;
	for (size_t j = 0; j < previews.size(); ++j) {
		const auto& result = Direct() ? batch.Result(j) : session.Result();
		UpdatePreview(j, result);
		moved |= result != batch.Source(j).vertices;
	}
	if (!moved) {
		if (mode == Preview::Attached && !session.regions.empty() && !masked.empty() && useMask->IsChecked())
			ErrorText(_("No vertices moved. Check the vertex mask and attachment behavior."));
		else
			ErrorText(Direct() || !session.regions.empty() ? _("No vertices moved.") : wxString{});
		return Draw();
	}
	message->SetLabel("");
	message->UnsetToolTip();
	apply->Enable();
	Draw();
}

Mesh* ShrinkwrapDialog::Solid(const std::string& name, const Points& vertices, const Faces& triangles, Vector3 color) {
	view.SetContext();
	auto m = new Mesh();
	m->shapeName = name;
	m->nVerts = int(vertices.size());
	m->nTris = int(triangles.size());
	m->verts = std::make_unique<Vector3[]>(m->nVerts);
	m->norms = std::make_unique<Vector3[]>(m->nVerts);
	m->tris = std::make_unique<nifly::Triangle[]>(m->nTris);
	std::copy(vertices.begin(), vertices.end(), m->verts.get());
	std::copy(triangles.begin(), triangles.end(), m->tris.get());
	m->FacetNormals();
	m->color = color;
	m->material = view.GetPrimitiveMaterial();
	m->bPrimitive = true;
	m->doublesided = true;
	m->rendermode = Mesh::RenderMode::LitSolid;
	m->CreateBuffers();
	view.AddMesh(m);
	return m;
}

void ShrinkwrapDialog::Paint(wxPaintEvent&) {
	wxPaintDC dc(canvas);
	if (!IsShownOnScreen() || canvas->GetClientSize().x <= 0 || canvas->GetClientSize().y <= 0)
		return;
	if (!target) {
		if (!context->IsOK() || !canvas->SetCurrent(*context))
			return ErrorText(_("Unable to start the OpenGL preview."));
		view.Initialize(canvas, context.get());
		auto sz = canvas->GetClientSize();
		view.SetStartingView({0, 0, -10}, {15, 0, 0}, sz.x, sz.y);
		view.SetBackgroundColor(editorView.gls.GetBackgroundColor());
		view.SetWireColor(editorView.gls.GetWireColor());
		for (size_t i = 0; i < batch.Size(); ++i) {
			const auto& s = batch.Source(i);
			auto preview = Solid("target" + std::to_string(i), s.vertices, s.faces, {.92f, .62f, .28f});
			preview->rendermode = Mesh::RenderMode::Normal;
			previews.push_back(preview);
		}
		target = previews.front();
		if (Direct() || !session.cage.Rest().empty())
			PreviewResult();
		else
			Place(batch.Source(0).vertices);
		Frame();
		Draw();
	}
	else
		Draw();
}

void ShrinkwrapDialog::PointsOverlay(const std::string& name, const Points& points, Vector3 color, int level) {
	auto m = view.GetOverlay(name);
	if (points.empty()) {
		if (m)
			m->bVisible = false;
		return;
	}
	if (!m || m->nVerts != int(points.size())) {
		m = new Mesh();
		m->shapeName = name;
		m->nVerts = int(points.size());
		m->verts = std::make_unique<Vector3[]>(m->nVerts);
		m->rendermode = Mesh::RenderMode::UnlitPoints;
		m->material = view.GetPrimitiveMaterial();
		m->bPrimitive = true;
		m->overlayLayer = level;
		view.AddOverlay(m);
	}
	m->bVisible = true;
	m->color = color;
	std::copy(points.begin(), points.end(), m->verts.get());
	if (!m->HasBuffers())
		m->CreateBuffers();
	else
		m->QueueUpdate(Mesh::UpdateType::Position);
}

// Each adjacent pair is one line. Reuse the edge buffer until the row count changes.
void ShrinkwrapDialog::Segments(const std::string& name, const Points& ends, Vector3 color) {
	auto m = view.GetOverlay(name);
	if (ends.empty()) {
		if (m)
			m->bVisible = false;
		return;
	}
	if (!m || m->nVerts != int(ends.size())) {
		Mesh temp;
		temp.nVerts = int(ends.size());
		temp.verts = std::make_unique<Vector3[]>(ends.size());
		std::vector<nifly::Edge> edges;
		for (size_t i = 0; i < ends.size(); i += 2)
			edges.emplace_back(uint16_t(i), uint16_t(i + 1));
		m = view.AddVisEdges(&temp, edges, name, color);
	}
	m->overlayLayer = 2;
	m->color = color;
	m->bVisible = true;
	std::copy(ends.begin(), ends.end(), m->verts.get());
	m->QueueUpdate(Mesh::UpdateType::Position);
}

void ShrinkwrapDialog::Guides() {
	const auto& result = target->verts;
	Points bars, path, contacts;
	if (ModeSelected() == ToolMode::Sections && validSections && showSections->IsChecked()) {
		for (auto& row : session.sections) {
			bars.push_back(result[row.left]);
			bars.push_back(result[row.right]);
			if (!contacts.empty()) {
				path.push_back(contacts.back());
				path.push_back(result[row.contact]);
			}
			contacts.push_back(result[row.contact]);
		}
	}
	Segments("bars", bars, {.22f, .95f, .3f});
	Segments("path", path, {1, .75f, 0});
	PointsOverlay("contact", contacts, {1, .9f, 0}, 3);
	PointsOverlay("start", contacts.empty() ? Points{} : Points{contacts.front()}, {1, 1, 1}, 4);
	PointsOverlay("end", contacts.empty() ? Points{} : Points{contacts.back()}, {1, .15f, .55f}, 4);

	const auto& g = session.grid;
	const auto basis = g.rotation.Transpose();
	// Anchor the local compass in the viewport so zooming into one row
	// cannot push it off screen. Its arrows use the actual cage basis.
	auto sz = canvas->GetClientSize();
	if (sz.x <= 0 || sz.y <= 0)
		return;
	glm::mat4 projection, model;
	view.ComputeCameraMatrices(float(sz.x) / sz.y, projection, model);
	float length;
	auto origin = CompassOrigin(projection, model, std::abs(view.camPos.z), length);
	int sideId = contact->GetSelection();
	int focus = emphasis == 0 ? layer->GetSelection() : emphasis == 1 ? along->GetSelection() : sideId / 2;
	for (int k = 0; k < 3; k++) {
		Points arrow;
		if (showCage->IsChecked()) {
			auto d = basis[k] * (length * (k == focus ? 1.5f : 1.f));
			auto tip = origin + d;
			arrow = {origin, tip};
			for (int j : {1, 2})
				for (float sign : {-1.f, 1.f}) {
					arrow.push_back(tip);
					arrow.push_back(tip - d * .2f + basis[(k + j) % 3] * (sign * .08f * length));
				}
		}
		Vector3 color(.08f, .08f, .08f);
		color[k] = 1;
		Segments("local" + std::to_string(k), arrow, color);
	}
	Points toward;
	if (!contacts.empty()) {
		auto start = contacts[contacts.size() / 2];
		auto d = basis[sideId / 2] * (sideId % 2 ? length : -length);
		auto w = basis[along->GetSelection()] * (length * .1f);
		toward = {start, start + d, start + d, start + d * .75f + w, start + d, start + d * .75f - w};
	}
	Segments("toward", toward, {1, .75f, 0});
}

void ShrinkwrapDialog::CastGuide() {
	const auto origin = Direct() ? view.camRotOffset - view.camOffset : session.grid.center;
	float length = .08f * std::abs(view.camPos.z);
	Points rays;
	auto mode = DirectionMode();
	if (UsesVector(mode)) {
		Vector3 d;
		for (int k = 0; k < 3; ++k)
			d[k] = axis[k]->GetValue();
		if (mode == Direction::Lattice)
			d = session.grid.rotation * d;
		if (d.length() > 0) {
			d.Normalize();
			auto w = FrameFromNormal(d).x * (.10f * length);
			for (int sign : {1, -1}) {
				if ((sign == 1 && cast->GetSelection() == 1) || (sign == -1 && cast->GetSelection() == 0))
					continue;
				auto tip = origin + d * (length * sign);
				auto base = tip - d * (length * sign * .25f);
				rays.insert(rays.end(), {origin, tip, tip, base + w, tip, base - w});
			}
		}
	}
	Segments("cast", rays, {.8f, .2f, 1});
}

void ShrinkwrapDialog::Draw() {
	if (!target || canvas->GetClientSize().x <= 0 || canvas->GetClientSize().y <= 0 || !view.SetContext())
		return;
	view.SetWireframe(wireframe->IsChecked());
	CastGuide();
	if (GroupMode())
		DrawGroups();
	if (Direct() && !GroupMode()) {
		view.RenderOneFrame();
		return;
	}
	Points marks;
	if (showRegions->IsChecked() && region->GetSelection() > 0 && (!GroupMode() || includeAttachments->IsChecked()))
		for (auto i : session.regions[region->GetSelection() - 1].indices)
			marks.push_back(target->verts[i]);
	PointsOverlay("pins", marks, {1, .18f, .5f}, 1);
	if (!CageMode()) {
		view.RenderOneFrame();
		return;
	}
	Guides();
	auto wire = view.GetOverlay("wire");
	const auto& points = session.cage.Controls();
	if (!wire) {
		Mesh temp;
		temp.nVerts = int(points.size());
		temp.verts = std::make_unique<Vector3[]>(points.size());
		std::vector<nifly::Edge> edges;
		auto n = session.grid.count;
		for (int w = 0; w < n[2]; ++w)
			for (int v = 0; v < n[1]; ++v)
				for (int u = 0; u < n[0]; ++u) {
					auto i = session.cage.Index(u, v, w);
					for (auto j : {session.cage.Index(u + 1, v, w), session.cage.Index(u, v + 1, w), session.cage.Index(u, v, w + 1)})
						if (j < points.size())
							edges.emplace_back(uint16_t(i), uint16_t(j));
				}
		wire = view.AddVisEdges(&temp, edges, "wire", {.04f, .38f, .52f});
	}
	wire->bVisible = showCage->IsChecked();
	Points all, active, highlight;
	auto pending = boxing ? BoxSelection() : std::vector<size_t>{};
	const auto& selection = boxing ? pending : selected;
	if (wire->bVisible) {
		for (size_t i = 0; i < points.size(); ++i)
			all.push_back(wire->verts[i] = World(points[i]));
		wire->QueueUpdate(Mesh::UpdateType::Position);
		for (auto i : selection)
			active.push_back(all[i]);
		if (!selecting && hover >= 0)
			highlight.push_back(all[hover]);
	}
	PointsOverlay("points", all, {0, 1, 1}, 8);
	PointsOverlay("selected", active, {1, .35f, .03f}, 10);
	bool onSelection = hover >= 0 && std::find(selected.begin(), selected.end(), size_t(hover)) != selected.end();
	PointsOverlay("hover", highlight, onSelection ? Vector3(1, .65f, .1f) : Vector3(1, 1, 1), 9);
	auto label = wxString::Format(_("Selected: %d"), int(selection.size()));
	if (!selection.empty()) {
		auto uvw = ControlUVW(selection.back(), session.grid);
		label += wxString::Format("   U %d  V %d  W %d", int(uvw[0] + 1), int(uvw[1] + 1), int(uvw[2] + 1));
	}
	if (selectionLabel->GetLabel() != label)
		selectionLabel->SetLabel(label);
	addCage->Enable(!selected.empty());
	if (!dragging)
		Gizmo();
	BoxOutline();
	view.RenderOneFrame();
}

void ShrinkwrapDialog::Gizmo() {
	for (int k = 0; k < 3; ++k)
		if (auto m = view.GetOverlay("axis" + std::to_string(k)))
			m->bVisible = false;
	if (boxing || selected.empty() || !CageVisible())
		return;
	auto previous = pivot;
	pivot = {};
	for (auto i : selected)
		pivot += World(session.cage.Controls()[i]) / float(selected.size());
	auto basis = localAxes->IsChecked() ? session.grid.rotation.Transpose() : Matrix3{};
	auto oldSize = handleSize;
	frame = {basis[0], basis[1], basis[2]};
	handleSize = std::max(.00001f, std::abs(view.GetCamera().camPos.z) * .14f);
	int type = operation->GetSelection();
	bool reuse = handleType == type && localHandles == localAxes->IsChecked() && previous == pivot && oldSize == handleSize;
	localHandles = localAxes->IsChecked();
	for (int k = 0; k < 3; k++) {
		auto name = "axis" + std::to_string(k);
		auto m = view.GetOverlay(name);
		if (m && reuse) {
			m->bVisible = true;
			continue;
		}
		if (m && handleType != type)
			view.DeleteOverlay(m);
		Vector3 color;
		color[k] = 1;
		auto d = basis[k];
		if (type == 0)
			m = view.AddVis3dArrow(pivot, d, .025f * handleSize, .09f * handleSize, handleSize, color, name);
		else if (type == 1)
			m = view.AddVis3dRing(pivot, d, handleSize, .03f * handleSize, color, name);
		else
			m = view.AddVis3dCube(pivot + d * handleSize, d, .12f * handleSize, color, name);
		m->bVisible = true;
		m->prop.alpha = .6f;
		m->overlayLayer = 7;
		m->CreateBVH();
	}
	handleType = type;
}

std::vector<ScreenControl> ShrinkwrapDialog::ScreenPoints() {
	std::vector<ScreenControl> points;
	const auto& controls = Picking() ? batch.Source(0).vertices : session.cage.Controls();
	points.reserve(controls.size());
	for (size_t i = 0; i < controls.size(); ++i) {
		float x, y, z;
		if (Picking() && !pattern->Primary(i))
			continue;
		if (view.ProjectPointToViewport(Picking() ? controls[i] : World(controls[i]), x, y, &z) && z >= -1 && z <= 1)
			points.push_back({i, x, y, z});
	}
	return points;
}

int ShrinkwrapDialog::Hit(wxPoint pos, int after) {
	if (!Picking() && !CageVisible())
		return -1;
	return PickControl(ScreenPoints(), pos.x, pos.y, FromDIP(9), after);
}

void ShrinkwrapDialog::SetBoxTool(bool active) {
	boxTool = active;
	canvas->SetCursor(wxCursor(active ? wxCURSOR_CROSS : wxCURSOR_ARROW));
}

void ShrinkwrapDialog::SelectAll(Selection mode) {
	auto count = session.cage.Controls().size();
	std::vector<size_t> all(count);
	std::iota(all.begin(), all.end(), size_t(0));
	selected = SelectControls(selected, all, mode, count);
	Draw();
}

std::vector<size_t> ShrinkwrapDialog::BoxSelection() {
	auto hits = BoxHits(ScreenPoints(), anchor.x, anchor.y, last.x, last.y);
	auto count = Picking() ? batch.Source(0).vertices.size() : session.cage.Controls().size();
	return SelectControls(SelectionPoints(), hits, BoxMode(addSelection, subtractSelection), count);
}

void ShrinkwrapDialog::BoxOutline() {
	Points edges;
	if (boxing) {
		// Draw in the same GL overlay pass as the points. Unproject to a
		// constant depth to keep the rectangle fixed in viewport pixels.
		auto size = canvas->GetClientSize();
		glm::mat4 projection, model;
		view.ComputeCameraMatrices(float(size.x) / size.y, projection, model);
		auto inverse = glm::inverse(projection * model);
		auto corner = [&](int x, int y) {
			auto p = inverse * glm::vec4(2.f * x / size.x - 1, 1 - 2.f * y / size.y, .9f, 1.f);
			return Vector3(p.x, p.y, p.z) / p.w;
		};
		auto a = corner(anchor.x, anchor.y), b = corner(last.x, anchor.y);
		auto c = corner(last.x, last.y), d = corner(anchor.x, last.y);
		edges = {a, b, b, c, c, d, d, a};
	}
	Vector3 color = addSelection ? Vector3(.1f, .8f, .25f) : Vector3(1, 1, 1);
	Segments("box", edges, subtractSelection ? Vector3(1, .35f, .2f) : color);
	if (auto box = view.GetOverlay("box"))
		box->overlayLayer = 11;
}

void ShrinkwrapDialog::EndSelection(bool cancel) {
	if (!selecting)
		return;
	if (!cancel) {
		if (boxing)
			SelectionPoints() = BoxSelection();
		else
			SelectControl(SelectionPoints(), pressed, addSelection, subtractSelection);
		if (Picking())
			VertexSelectionChanged();
	}
	selecting = boxing = false;
	SetBoxTool(false);
	if (canvas->HasCapture())
		canvas->ReleaseMouse();
	Draw();
}

void ShrinkwrapDialog::Down(wxMouseEvent& e) {
	if (!target || dragging || selecting || navigation != wxMOUSE_BTN_NONE)
		return;
	canvas->SetFocus();
	if (GroupMode() && !Picking()) {
		int hit = GroupAt(e.GetPosition(), e.AltDown() || wxGetKeyState(WXK_ALT));
		hover = -1;
		group->SetSelection(hit + 1);
		ChooseGroup();
		return ShowSelection();
	}
	if (!Picking() && (!CageVisible() || session.cage.Controls().empty()))
		return;
	const bool ctrl = e.ControlDown() || wxGetKeyState(WXK_CONTROL);
	const bool shift = e.ShiftDown() || wxGetKeyState(WXK_SHIFT);
	const bool alt = e.AltDown() || wxGetKeyState(WXK_ALT);
	int after = alt && !SelectionPoints().empty() ? int(SelectionPoints().back()) : -1;
	int i = Hit(e.GetPosition(), after);
	Vector3 hit, normal;
	Mesh* m = nullptr;
	if (!Picking() && !boxTool && !alt && i < 0 && !selected.empty() && !shift && !ctrl
		&& view.CollideOverlay(e.GetX(), e.GetY(), hit, normal, &m) && m && m->shapeName.find("axis") == 0) {
		// Run the existing transform brush only on selected lattice controls.
		int k = m->shapeName.back() - '0';
		pick = {};
		pick.center = pivot;
		pick.view[k] = 1;
		auto d = frame.ToModel(pick.view);
		Vector3 ray, nearPoint;
		view.GetPickRay(e.GetX(), e.GetY(), nullptr, ray, nearPoint);
		int type = operation->GetSelection();
		pick.normal = type == 1 ? d : ray - d * ray.dot(d);
		if (pick.normal.length() < .0001f)
			return;
		pick.normal.Normalize();
		if (!view.CollidePlane(e.GetX(), e.GetY(), pick.origin, pick.normal, pivot.dot(pick.normal)))
			return;
		before = session.cage.Controls();
		handles.nVerts = int(selected.size());
		handles.verts = std::make_unique<Vector3[]>(handles.nVerts);
		for (size_t i = 0; i < selected.size(); ++i)
			handles.verts[i] = before[selected[i]];
		handles.SetXformMeshToModel({session.grid.center, session.grid.rotation, 1});
		brush.ConfigureManualPivot();
		brush.SetFrame(frame, true);
		brush.SetXFormType(type);
		brush.setStrength(1);
		stroke.usss.clear();
		stroke.usss.emplace_back();
		brush.strokeInit({&handles}, pick, stroke);
		dragging = true;
		canvas->CaptureMouse();
		return;
	}
	// Delay replacement until release. Escape and capture loss leave the
	// original selection intact, even if the drag began over a control.
	selecting = true;
	anchor = last = e.GetPosition();
	addSelection = shift;
	subtractSelection = ctrl;
	pressed = i;
	hover = -1;
	canvas->CaptureMouse();
}

void ShrinkwrapDialog::Motion(wxMouseEvent& e) {
	if (!target)
		return;
	auto pos = e.GetPosition(), delta = pos - last;
	last = pos;
	if (selecting) {
		if (!e.LeftIsDown())
			return EndSelection(true);
		if (boxing || std::max(std::abs(last.x - anchor.x), std::abs(last.y - anchor.y)) >= FromDIP(4)) {
			boxing = true;
			Draw();
		}
		return;
	}
	if (dragging) {
		auto current = pick;
		if (!view.CollidePlane(pos.x, pos.y, current.origin, pick.normal, pivot.dot(pick.normal)))
			return;
		// TB_XForm uses ten model units for a full scale increment.
		if (operation->GetSelection() == 2)
			current.origin = pick.origin + (current.origin - pick.origin) * (10.f / handleSize);
		brush.brushAction(&handles, current, nullptr, 0, stroke.usss.front());
		Points moved = before;
		for (size_t i = 0; i < selected.size(); ++i)
			moved[selected[i]] = handles.verts[i];
		if (session.cage.SetControls(moved))
			PreviewResult();
		else
			ErrorText(_("Invalid control position."));
		return;
	}
	if (navigation != wxMOUSE_BTN_NONE) {
		if ((navigation == wxMOUSE_BTN_RIGHT && !e.RightIsDown()) || (navigation == wxMOUSE_BTN_MIDDLE && !e.MiddleIsDown()))
			return NavigationEnd();
		fitted = false;
		hover = -1;
		if (navigation == wxMOUSE_BTN_RIGHT && !e.ShiftDown()) {
			view.TurnTableCamera(delta.x);
			view.PitchCamera(delta.y);
		}
		else if (navigation == wxMOUSE_BTN_MIDDLE && e.ShiftDown())
			ZoomTarget(view, delta.y, false);
		else
			view.PanCamera(delta.x, delta.y);
	}
	else {
		int i = GroupMode() && !Picking() ? GroupAt(pos, false) : Hit(pos);
		if (i == hover)
			return;
		hover = i;
	}
	Draw();
}

void ShrinkwrapDialog::Finish(bool cancel) {
	if (!dragging)
		return;
	dragging = false;
	if (canvas->HasCapture())
		canvas->ReleaseMouse();
	brush.strokeEnd(&handles, stroke.usss.front());
	if (cancel)
		session.cage.SetControls(before);
	else
		history.Record(before, session.cage.Controls());
	PreviewResult();
}

bool ShrinkwrapDialog::Changes(const std::vector<Mesh*>& meshes, std::vector<UndoStateShape>& changes) {
	if (Direct())
		return batch.Changes(meshes, changes);
	if (meshes.size() != 1 || !session.Changes(*meshes.front(), faces, changes.emplace_back()))
		return false;
	if (changes.back().pointStartState.empty())
		changes.clear();
	return true;
}
} // namespace

void OutfitStudioFrame::OnAdaptiveShrinkwrap(wxCommandEvent&) {
	CloseBrushSettings();
	if (!ShapeSelectionCheck() || !activeItem || !activeItem->GetShape())
		return;
	if (project->bPose || !GetBusyReason().empty()) {
		wxMessageBox(_("Finish playback and leave pose mode first."), _("Shrinkwrap"), wxOK, this);
		return;
	}
	if (!editor.bEditSlider && !CheckEditableState(true))
		return;

	std::vector<nifly::NiShape*> shapes{activeItem->GetShape()};
	for (auto item : selectedItems)
		if (item && item->GetShape() && std::find(shapes.begin(), shapes.end(), item->GetShape()) == shapes.end())
			shapes.push_back(item->GetShape());

	auto state = std::make_unique<UndoStateProject>();
	std::vector<Mesh*> meshes;
	std::vector<std::string> names;
	ProjectionBatch batch;
	for (auto shape : shapes) {
		auto mesh = glView->GetMesh(shape->name.get());
		if (!mesh || mesh->nVerts != int(shape->GetNumVertices()) || !batch.Add(*mesh)) {
			wxMessageBox(_("Select shapes with valid triangles."), _("Shrinkwrap"), wxOK, this);
			return;
		}
		if (editor.bEditSlider && !SliderTarget(*project, editor, shape, *state)) {
			wxMessageBox(_("Edit a visible, nonzero position slider on outfit shapes."), _("Shrinkwrap"), wxOK, this);
			return;
		}
		meshes.push_back(mesh);
		names.push_back(mesh->shapeName);
	}
	{
		auto base = project->GetBaseShape();
		ShrinkwrapDialog dialog(this, *glView, meshes, batch, base ? glView->GetMesh(base->name.get()) : nullptr, *project, *state);
		if (!state->sliderName.empty())
			dialog.SetTitle(dialog.GetTitle() + " - " + wxString::FromUTF8(state->sliderName));
		// Keep editor accelerators and main viewport shortcuts out of the modal event loop.
		wxEventBlocker blockCommands(this, wxEVT_MENU);
		wxEventBlocker blockKeys(glView, wxEVT_CHAR_HOOK);
		if (dialog.ShowModal() != wxID_OK)
			return;
		bool valid = !project->bPose && activeItem && activeItem->GetShape() == shapes.front();
		for (size_t i = 0; valid && i < shapes.size(); ++i) {
			UndoStateProject current;
			valid = glView->GetMesh(names[i]) == meshes[i] && project->GetWorkNif()->FindBlockByName<nifly::NiShape>(names[i]) == shapes[i];
			if (state->sliderName.empty())
				valid = valid && !editor.bEditSlider && project->AllSlidersZero();
			else
				valid = valid && SliderTarget(*project, editor, shapes[i], current) && current.sliderName == state->sliderName && current.sliderscale == state->sliderscale;
		}
		if (!valid || !dialog.Changes(meshes, state->usss)) {
			wxMessageBox(_("The selection changed or the result is invalid."), _("Shrinkwrap"), wxOK, this);
			return;
		}
	}
	if (state->usss.empty())
		return;
	if (!state->sliderName.empty()) {
		std::vector<nifly::NiShape*> changed;
		// Reject shared morph storage before localizing or writing any shape.
		SliderTransferBatch writes;
		writes.name = state->sliderName;
		std::vector<SliderTransferTarget> targets;
		for (auto& change : state->usss) {
			auto shape = project->GetWorkNif()->FindBlockByName<nifly::NiShape>(change.shapeName);
			changed.push_back(shape);
			writes.targets.push_back({targets.size(), 0, {}});
			targets.emplace_back().shape = shape;
		}
		if (!ProjectOperations(*project, editor).ValidateTransferWrites({writes}, targets).ok) {
			wxMessageBox(_("The selected shapes need separate slider data."), _("Shrinkwrap"), wxOK, this);
			return;
		}
		if (!ConfirmSliderDataLocalForEdit(changed, {state->sliderName}))
			return;
	}
	glView->ApplyUndoState(glView->GetUndoHistory()->PushState(std::move(state)), false);
	UpdateUndoTools();
	SetPendingChanges();
}
