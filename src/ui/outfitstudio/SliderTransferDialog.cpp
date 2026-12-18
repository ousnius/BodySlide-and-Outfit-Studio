/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "SliderTransferDialog.h"

#include "components/TransferPreset.h"
#include "project/OutfitProject.h"

#include <algorithm>
#include <cmath>
#include <numeric>

#include <wx/checkbox.h>
#include <wx/checklst.h>
#include <wx/choice.h>
#include <wx/file.h>
#include <wx/filedlg.h>
#include <wx/msgdlg.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/utils.h>
#include <wx/wupdlock.h>
#include <wx/xrc/xmlres.h>

using namespace nifly;
using namespace MeshAnalysis;

SliderTransferDialog::SliderTransferDialog(wxWindow* parent, OutfitProject* project, ProjectOperations& ops, const SliderTransferSetup& setup)
	: project(project)
	, ops(ops)
	, setup(setup) {
	if (!wxXmlResource::Get()->LoadDialog(this, parent, "dlgSliderTransfer"))
		return;

	sourceChoice = XRCCTRL(*this, "sourceChoice", wxChoice);
	modeChoice = XRCCTRL(*this, "modeChoice", wxChoice);
	targetsLabel = XRCCTRL(*this, "targetsLabel", wxStaticText);
	anchorLabel = XRCCTRL(*this, "anchorLabel", wxStaticText);
	btnAutoOne = XRCCTRL(*this, "btnAutoOne", wxButton);
	btnAutoPair = XRCCTRL(*this, "btnAutoPair", wxButton);
	btnLoadPreset = XRCCTRL(*this, "btnLoadPreset", wxButton);
	btnSavePreset = XRCCTRL(*this, "btnSavePreset", wxButton);
	sliderList = XRCCTRL(*this, "sliderList", wxCheckListBox);
	btnActiveOnly = XRCCTRL(*this, "btnActiveOnly", wxButton);
	cbAllowScaling = XRCCTRL(*this, "cbAllowScaling", wxCheckBox);
	cbReplace = XRCCTRL(*this, "cbReplace", wxCheckBox);
	report = XRCCTRL(*this, "report", wxTextCtrl);
	btnAnalyze = XRCCTRL(*this, "btnAnalyze", wxButton);
	btnApply = wxDynamicCast(FindWindow(wxID_OK), wxButton);

	reference = project->GetBaseShape();
	if (reference)
		sources.push_back(reference);
	for (auto* shape : project->GetWorkNif()->GetShapes())
		if (shape && shape != reference)
			sources.push_back(shape);
	for (auto* shape : sources)
		sourceChoice->Append((shape == reference ? _("Reference: ") : _("Master: ")) + wxString::FromUTF8(shape->name.get()));
	// Without a reference, don't start with the only receiver as its own master.
	const bool receiverFirst = !reference && !setup.receivers.empty() && !sources.empty() && setup.receivers.front() == sources.front();
	sourceChoice->SetSelection(receiverFirst && sources.size() > 1 ? 1 : 0);

	for (size_t i = 0; i < project->SliderCount(); i++) {
		if (project->SliderZap(i) || project->SliderUV(i) || project->SliderClamp(i) || project->SliderToggle(i))
			continue;
		names.push_back(project->GetSliderName(i));
		sliderList->Append(wxString::FromUTF8(names.back()));
	}
	// Analysis, presets and undo keep the project order. Only the checklist moves flagged sliders up.
	rowFor.resize(names.size());
	std::iota(rowFor.begin(), rowFor.end(), 0);
	btnActiveOnly->Enable(!setup.activeSlider.empty() && std::find(names.begin(), names.end(), setup.activeSlider) != names.end());

	sourceChoice->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { UpdateSource(); });
	modeChoice->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
		UpdateScaling();
		Invalidate();
	});
	cbAllowScaling->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) { Invalidate(); });
	cbReplace->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) { Invalidate(); });
	// Keep the rows in place while several flagged sliders are unchecked.
	sliderList->Bind(wxEVT_CHECKLISTBOX, [this](wxCommandEvent&) { Invalidate(true); });
	btnActiveOnly->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { SelectSliders(SliderPick::Active); });
	XRCCTRL(*this, "btnUseChecked", wxButton)->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { SelectSliders(SliderPick::Checked); });
	XRCCTRL(*this, "btnSelectAll", wxButton)->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { SelectSliders(SliderPick::All); });
	XRCCTRL(*this, "btnClearSelection", wxButton)->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { SelectSliders(SliderPick::None); });
	btnAutoOne->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { AutoAnchors(false); });
	btnAutoPair->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { AutoAnchors(true); });
	btnSavePreset->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { SavePreset(); });
	btnLoadPreset->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { LoadPreset(); });
	btnAnalyze->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Analyze(); });

	UpdateSource();
	if (setup.activeSlider.empty())
		SelectSliders(SliderPick::Checked);
	else
		SelectSliders(btnActiveOnly->IsEnabled() ? SliderPick::Active : SliderPick::None);

	GetSizer()->SetSizeHints(this);
}

bool SliderTransferDialog::ReplaceExisting() const {
	return cbReplace->GetValue();
}

void SliderTransferDialog::Invalidate(bool keepRows) {
	plan.clear();
	clearing = 0;
	if (!keepRows && !warnings.empty()) {
		warnings.clear();
		RebuildChecklist();
	}
	btnApply->Disable();
	report->ChangeValue(_("Analyze to review changes. One undo step per changed slider."));
}

void SliderTransferDialog::RebuildChecklist() {
	// Sliders with a high fit error go first, worst first, marked with a warning sign.
	wxWindowUpdateLocker lock(sliderList);
	std::vector<bool> checked(names.size()), flagged(names.size());
	for (size_t i = 0; i < names.size(); ++i)
		checked[i] = sliderList->IsChecked(rowFor[i]);

	sliderList->Clear();
	auto append = [&](size_t i) {
		wxString label = wxString::FromUTF8(names[i]);
		if (flagged[i])
			label += L"  \u26A0";
		rowFor[i] = static_cast<unsigned int>(sliderList->Append(label));
		sliderList->Check(rowFor[i], checked[i]);
	};
	for (const auto& warning : warnings) {
		flagged[warning.index] = true;
		append(warning.index);
	}
	for (size_t i = 0; i < names.size(); ++i)
		if (!flagged[i])
			append(i);

	if (!names.empty())
		sliderList->SetFirstItem(0);
}

void SliderTransferDialog::ShowAnchors() {
	Invalidate();

	wxString label = _("Source vertices:");
	for (int a : anchors)
		label += wxString::Format("  %d", a);
	if (anchors.empty())
		label = setup.pickedAnchors.empty() ? _("Pick pivot anchors before opening, use Auto, or load a preset.")
											: _("Transfer needs one or two vertices on the selected source. Use Auto or load a preset.");
	anchorLabel->SetLabel(label);

	btnSavePreset->Enable(!anchors.empty());
	btnAnalyze->Enable(!anchors.empty() && !targets.empty());
	Layout();
}

void SliderTransferDialog::UpdateScaling() {
	const bool enabled = modeChoice->GetSelection() > 0;
	cbAllowScaling->Enable(enabled);
	if (!enabled)
		cbAllowScaling->SetValue(false);
}

void SliderTransferDialog::UpdateSource() {
	origin = sources.empty() ? nullptr : sources[sourceChoice->GetSelection()];

	modeChoice->Clear();
	modeChoice->Append(_("Move only"));
	if (origin == reference) {
		modeChoice->Append(_("Move and rotate around anchor"));
		modeChoice->Append(_("Move and rotate using patch centroid"));
	}
	else
		modeChoice->Append(_("Copy movement and rotation"));
	modeChoice->SetSelection(0);
	UpdateScaling();

	targets.clear();
	wxString details;
	for (auto* shape : setup.receivers) {
		if (shape == origin)
			continue;

		SliderTransferTarget target;
		target.shape = shape;
		MatTransform targetToGlobal;
		if (!ops.GetTransferGeometry(shape, target.points, targetToGlobal)) {
			targets.clear();
			break;
		}
		target.toLocal = targetToGlobal.InverseTransform();
		details += wxString::FromUTF8(shape->name.get()) + "\n";
		targets.push_back(std::move(target));
	}

	if (targets.empty())
		targetsLabel->SetLabel(_("Select a target different from the source."));
	else
		targetsLabel->SetLabel(wxString::Format(_("Targets (%zu): "), targets.size()) + wxString::FromUTF8(targets.front().shape->name.get())
							   + (targets.size() > 1 ? _(" and others (hover for list)") : wxString()));
	targetsLabel->SetToolTip(details);

	surface.clear();
	body.clear();
	anchors.clear();
	if (origin) {
		origin->GetTriangles(surface);
		// Picked anchors count only when they all lie on this source.
		if (ops.GetTransferGeometry(origin, body, toGlobal) && setup.pickedAnchors.size() <= 2) {
			for (const auto& [shapeName, vertex] : setup.pickedAnchors) {
				if (shapeName != origin->name.get() || vertex < 0 || static_cast<size_t>(vertex) >= body.size()) {
					anchors.clear();
					break;
				}
				anchors.push_back(vertex);
			}
		}
	}

	btnAutoOne->Enable(!targets.empty() && !body.empty());
	btnAutoPair->Enable(btnAutoOne->IsEnabled());
	btnLoadPreset->Enable(!body.empty());
	ShowAnchors();
}

void SliderTransferDialog::SelectSliders(SliderPick pick) {
	Invalidate();
	for (size_t i = 0; i < names.size(); i++) {
		bool on = false;
		switch (pick) {
			case SliderPick::Active: on = names[i] == setup.activeSlider; break;
			case SliderPick::Checked: on = std::find(setup.checkedSliders.begin(), setup.checkedSliders.end(), names[i]) != setup.checkedSliders.end(); break;
			case SliderPick::All: on = true; break;
			case SliderPick::None: break;
		}
		sliderList->Check(rowFor[i], on);
		if (on && pick == SliderPick::Active)
			sliderList->SetFirstItem(rowFor[i]);
	}
}

void SliderTransferDialog::AutoAnchors(bool paired) {
	std::vector<Vector3> points;
	for (const auto& target : targets)
		points.insert(points.end(), target.points.begin(), target.points.end());

	anchors = DetectTransferAnchors(body, points, paired);
	ShowAnchors();
	report->ChangeValue(anchors.empty() ? _("No pair across X = 0. Try one anchor.")
										: _("Auto selected source vertices nearest the target centers. These anchors apply only to this transfer."));
}

void SliderTransferDialog::SavePreset() {
	// The source and settings are stored; the receiving shapes stay up to the user.
	wxFileDialog file(this, _("Save transfer preset"), "", "", _("Slider Transfer presets (*.stanchors)|*.stanchors"), wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
	if (file.ShowModal() != wxID_OK)
		return;

	TransferPreset preset;
	preset.source = origin->name.get();
	preset.reference = origin == reference;
	preset.mode = modeChoice->GetSelection();
	preset.allowScale = cbAllowScaling->GetValue();
	preset.replace = cbReplace->GetValue();
	preset.topology = TransferTopology(body.size(), surface);
	preset.anchors = anchors;
	for (size_t i = 0; i < names.size(); ++i)
		if (sliderList->IsChecked(rowFor[i]))
			preset.sliders.insert(names[i]);

	std::string data;
	try {
		data = preset.Encode();
	}
	catch (const nlohmann::json::exception&) {
		wxMessageBox(_("Could not encode preset names as UTF-8."), GetTitle(), wxOK, this);
		return;
	}
	if (!TransferPreset::Save(std::filesystem::u8path(file.GetPath().ToStdString(wxConvUTF8)), data)) {
		wxMessageBox(_("Could not save the preset."), GetTitle(), wxOK, this);
		return;
	}
	wxMessageBox(_("Saved transfer preset: ") + file.GetFilename() + "\n" + anchorLabel->GetLabel() + wxString::Format(_("\nSelected sliders: %zu"), preset.sliders.size()),
				 GetTitle(),
				 wxOK,
				 this);
}

void SliderTransferDialog::LoadPreset() {
	wxFileDialog file(this, _("Load transfer preset"), "", "", _("Slider Transfer presets (*.stanchors)|*.stanchors"), wxFD_OPEN | wxFD_FILE_MUST_EXIST);
	if (file.ShowModal() != wxID_OK)
		return;

	wxFile in(file.GetPath());
	const wxFileOffset length = in.IsOpened() ? in.Length() : -1;
	if (length <= 0 || static_cast<size_t>(length) > TransferPreset::MaxFileSize) {
		wxMessageBox(_("Cannot read preset, file empty or larger than 1 MB: ") + file.GetPath(), GetTitle(), wxOK, this);
		return;
	}
	std::string data(static_cast<size_t>(length), '\0');
	if (in.Read(data.data(), data.size()) != length) {
		wxMessageBox(_("Incomplete preset read: ") + file.GetPath(), GetTitle(), wxOK, this);
		return;
	}

	auto preset = TransferPreset::Decode(data);
	if (!preset) {
		wxMessageBox(_("Invalid transfer preset. Settings unchanged."), GetTitle(), wxOK, this);
		return;
	}

	auto match = std::find_if(sources.begin(), sources.end(), [&](NiShape* shape) {
		return shape->name.get() == preset->source && (shape == reference) == preset->reference;
	});
	if (match == sources.end()) {
		wxMessageBox(_("The preset's source shape isn't in the project. Settings unchanged.\n") + wxString::FromUTF8(preset->source), GetTitle(), wxOK, this);
		return;
	}

	std::vector<Triangle> tris;
	(*match)->GetTriangles(tris);
	std::vector<int> ids = preset->AnchorsFor((*match)->GetNumVertices(), tris);
	if (ids.empty()) {
		wxMessageBox(_("The preset's source shape has changed, so its anchors no longer apply. Settings unchanged.\n") + wxString::FromUTF8(preset->source),
					 GetTitle(),
					 wxOK,
					 this);
		return;
	}

	if (*match != origin) {
		if (setup.receivers.size() == 1 && setup.receivers.front() == *match) {
			wxMessageBox(_("Choose a receiving shape different from the preset source."), GetTitle(), wxOK, this);
			return;
		}
		sourceChoice->SetSelection(static_cast<int>(match - sources.begin()));
		UpdateSource();
	}

	modeChoice->SetSelection(preset->mode);
	cbReplace->SetValue(preset->replace);
	cbAllowScaling->SetValue(preset->allowScale);
	UpdateScaling();

	size_t restored = 0;
	for (size_t i = 0; i < names.size(); ++i) {
		const bool on = preset->sliders.count(names[i]) != 0;
		sliderList->Check(rowFor[i], on);
		restored += on;
	}

	anchors = std::move(ids);
	ShowAnchors();

	wxString status = _("Loaded: ") + file.GetFilename() + " - " + sourceChoice->GetStringSelection() + "\n";
	status += wxString::Format(_("Restored %zu of %zu sliders. "), restored, preset->sliders.size());
	status += preset->replace ? _("Replace existing morphs ON.\n") : _("Replace existing morphs OFF.\n");
	if (btnAnalyze->IsEnabled())
		Analyze();
	report->ChangeValue(status + report->GetValue());
	report->ShowPosition(0);
}

void SliderTransferDialog::Analyze() {
	Invalidate();
	wxBusyCursor busy;

	std::vector<Vector3> pivots;
	for (int id : anchors)
		pivots.push_back(body[id]);
	if (pivots.size() == 2 && (pivots[0] - pivots[1]).IsZero()) {
		report->ChangeValue(_("The anchors coincide. Choose two distinct positions or use one anchor."));
		return;
	}

	// Each target is split into whole pieces per anchor, counted over the whole selection.
	std::vector<size_t> coverage(pivots.size());
	wxString text;
	for (auto& target : targets) {
		std::vector<Triangle> triangles;
		target.shape->GetTriangles(triangles);
		if (!AssignTransferParts(target.points, triangles, pivots, target.groups, &coverage)) {
			report->ChangeValue(wxString::FromUTF8(target.shape->name.get()) + _(": invalid target or anchor geometry."));
			return;
		}
		text += wxString::FromUTF8(target.shape->name.get());
		for (size_t k = 0; k < anchors.size(); k++)
			text += wxString::Format(_("  Anchor %d: %zu vertices"), anchors[k], static_cast<size_t>(std::count(target.groups.begin(), target.groups.end(), k)));
		text += "\n";
	}
	if (std::find(coverage.begin(), coverage.end(), 0) != coverage.end()) {
		report->ChangeValue(_("Each anchor needs a piece somewhere in the selection. Select both sides or use one anchor."));
		return;
	}

	const bool master = origin != reference;
	const bool scaling = cbAllowScaling->GetValue();
	const bool replace = cbReplace->GetValue();
	TransferSource geometry(body, surface, anchors, master, scaling);
	// A master's second mode copies its movement and rotation, which its fit does for any mode but Move.
	const TransferMode fitMode = master && modeChoice->GetSelection() ? TransferMode::Centroid : static_cast<TransferMode>(modeChoice->GetSelection());

	size_t count = 0;
	size_t requested = 0;
	for (size_t i = 0; i < names.size(); i++) {
		if (!sliderList->IsChecked(rowFor[i]))
			continue;
		requested++;

		SliderTransferBatch batch;
		batch.name = names[i];
		const auto status = ops.PlanSliderTransfer(origin, geometry, toGlobal, fitMode, targets, replace, batch);
		if (status == TransferStatus::ReadError) {
			report->ChangeValue(wxString::FromUTF8(batch.name) + _(": could not read source morph."));
			plan.clear();
			return;
		}
		if (status == TransferStatus::Stationary)
			continue;
		if (status == TransferStatus::FitError) {
			text += wxString::FromUTF8(batch.name) + _(": could not fit source geometry.\n");
			continue;
		}

		text += wxString::FromUTF8(batch.name) + "\n";
		for (size_t k = 0; k < anchors.size(); k++) {
			const auto& fit = batch.motions[k].fit;
			text += wxString::Format(_("  Anchor %d: %zu samples, RMS %.5f, maximum %.5f\n"), anchors[k], fit.samples, fit.rms, fit.maximum);
			if (scaling)
				text += wxString::Format(_("    Uniform scale: %.2f%%\n"), 100.0 * batch.motions[k].turn.scale);
		}
		if (!batch.targets.empty() && batch.needsReview)
			text += _("  Check fit: RMS error exceeds 25% of source movement.\n");
		for (const auto& match : batch.targets) {
			const wxString targetName = wxString::FromUTF8(targets[match.index].shape->name.get());
			for (size_t group : match.clearedGroups) {
				++clearing;
				text += "  " + targetName + wxString::Format(_(" - anchor %d will clear existing movement.\n"), anchors[group]);
			}
			count++;
			text += "  " + targetName + wxString::Format(_("  RMS change %.5f NIF units\n"), match.rms);
		}

		if (batch.targets.empty())
			continue;
		if (batch.needsReview) {
			double worst = 0;
			for (const auto& motion : batch.motions)
				if (motion.fit.NeedsReview())
					worst = std::max(worst, motion.fit.motionRms > 0 ? motion.fit.rms / motion.fit.motionRms : HUGE_VAL);
			warnings.push_back({i, worst});
		}
		plan.push_back(std::move(batch));
	}

	auto validation = ops.ValidateTransferWrites(plan, targets);
	if (!validation.ok) {
		report->ChangeValue(wxString::FromUTF8(validation.error));
		plan.clear();
		warnings.clear();
		return;
	}

	wxString summary = wxString::Format(_("Changes: %zu across %zu sliders. Skipped: %zu.\n"), count, plan.size(), requested * targets.size() - count);
	if (clearing)
		summary += wxString::Format(_("Existing movement will be cleared in %zu stationary anchor groups.\n"), clearing);
	if (!warnings.empty())
		summary += wxString::Format(_("Review %zu sliders with high fitting error before applying.\n"), warnings.size());
	if (!requested)
		summary += _("Choose at least one position slider.\n");
	else if (!replace)
		summary += _("Existing and linked morphs are protected. Empty or unchanged transfers are skipped.\n");
	if (!plan.empty() && scaling)
		summary += _("Uniform scaling is on. Pieces may change size.\n");
	if (!plan.empty() && fitMode != TransferMode::Move)
		summary += _("Rotation preserves shape at 100%. Intermediate or combined sliders can distort rigid pieces.\n");
	if (plan.size() > 40)
		summary += _("Only the last 40 sliders can be undone. Save a copy first.\n");

	if (!warnings.empty()) {
		std::stable_sort(warnings.begin(), warnings.end(), [](const FitWarning& a, const FitWarning& b) { return a.ratio > b.ratio; });
		summary += _("\nHigh fitting error (worst anchor, RMS relative to source movement):\n");
		for (const auto& warning : warnings) {
			summary += "  " + wxString::FromUTF8(names[warning.index]);
			summary += std::isfinite(warning.ratio) ? wxString::Format("  %.2f%%\n", 100 * warning.ratio) : _("  No source movement\n");
		}
		summary += "\n";
		RebuildChecklist();
	}

	report->ChangeValue(summary + text);
	report->ShowPosition(0);
	btnApply->Enable(!plan.empty());
}
