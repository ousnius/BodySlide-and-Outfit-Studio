/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "RangeSliders.h"
#include "TrackSlider.h"

#include <algorithm>
#include <charconv>
#include <cmath>

#include <wx/dcbuffer.h>

namespace {
bool ReadNumber(std::string s, float& value) {
	s.erase(0, s.find_first_not_of(" \t"));
	s.erase(s.find_last_not_of(" \t") + 1);
	std::replace(s.begin(), s.end(), ',', '.');
	if (!s.empty() && s[0] == '+')
		s.erase(0, 1);
	if (s.empty())
		return false;
	auto result = std::from_chars(s.data(), s.data() + s.size(), value);
	return result.ec == std::errc() && result.ptr == s.data() + s.size();
}

// Kept within the range, or where the value already was past it
float Clamped(float value, float base, const BodyPhysics::ValueRange& range) {
	const float lo = std::min(range.min, base);
	const float hi = std::max(range.max, base);
	return std::clamp(value, lo, hi);
}

// Six significant digits, so a value worked out doesn't come out as 0.041100003
float Tidy(float value) {
	if (value == 0.0f || !std::isfinite(value))
		return value;
	const double digits = 6.0 - std::ceil(std::log10(std::fabs(static_cast<double>(value))));
	const double scale = std::pow(10.0, digits);
	return static_cast<float>(std::round(static_cast<double>(value) * scale) / scale);
}

bool Same(float a, float b) {
	return std::fabs(a - b) <= 1e-6f * std::max(1.0f, std::max(std::fabs(a), std::fabs(b)));
}

const char* const revertGlyph = "\xE2\x86\xBA";	 // ↺

// Counts a report of a change under way, so the rows aren't destroyed under it
class Reporting {
public:
	Reporting(int& inDepth, const std::function<void()>& inDone)
		: depth(inDepth)
		, done(inDone) {
		depth++;
	}
	~Reporting() {
		if (--depth == 0 && done)
			done();
	}

private:
	int& depth;
	const std::function<void()>& done;
};
}

RangeSliders::RangeSliders(wxWindow* inPanel)
	: panel(inPanel)
	, alive(std::make_shared<bool>(true)) {
	panel->SetSizer(new wxBoxSizer(wxVERTICAL));
}

RangeSliders::~RangeSliders() = default;

wxString RangeSliders::Format(float value) {
	// Six significant digits: a float like 20.64 is 20.6399994 and would show as such with six decimals
	int decimals = 6;
	if (value != 0.0f && std::isfinite(value))
		decimals = std::clamp(6 - static_cast<int>(std::ceil(std::log10(std::fabs(static_cast<double>(value))))), 0, 9);
	wxString text = wxString::FromCDouble(static_cast<double>(Tidy(value)), decimals);
	if (text.Contains(".")) {
		while (text.EndsWith("0"))
			text.RemoveLast();
		if (text.EndsWith("."))
			text.RemoveLast();
	}
	return text == "-0" ? wxString("0") : text;
}

std::string RangeSliders::GroupKey(const wxString& group) {
	std::string key;
	for (char c : std::string(group.ToUTF8().data()))
		if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
			key += c;
	return key.empty() || (key[0] >= '0' && key[0] <= '9') ? "G" + key : key;
}

void RangeSliders::SetRows(std::vector<Row> newRows) {
	// A row telling about a change can't be destroyed: the rows are built once it's done
	if (reporting > 0) {
		pendingRows = std::move(newRows);
		hasPending = true;
		return;
	}

	hasPending = false;
	pendingRows.clear();
	Build(std::move(newRows));
}

void RangeSliders::Build(std::vector<Row> newRows) {
	panel->Freeze();
	rebuilding = true;
	panel->GetSizer()->Clear(true);
	panel->DestroyChildren();
	rows.clear();
	groups.clear();
	rebuilding = false;

	for (auto& spec : newRows) {
		auto live = std::make_unique<Live>();
		live->label = spec.label;
		live->tip = spec.tip;
		live->range = spec.range;
		live->kind = spec.kind;

		Channel low;
		low.key = spec.key;
		low.targets = std::move(spec.targets);
		low.display = std::move(spec.display);
		low.ghosts = std::move(spec.ghosts);
		live->channels.push_back(std::move(low));

		if (!spec.highKey.empty() && live->kind == Kind::Slider) {
			Channel high;
			high.key = spec.highKey;
			high.targets = std::move(spec.highTargets);
			high.display = std::move(spec.highDisplay);
			high.ghosts = std::move(spec.highGhosts);
			live->channels.push_back(std::move(high));
		}

		// A value past the range takes the slider a quarter of the range beyond it, so its thumb can still be dragged out
		const float span = live->range.max - live->range.min;
		float lowest = live->range.min;
		float highest = live->range.max;
		for (auto& channel : live->channels) {
			for (auto& target : channel.targets) {
				float value = 0.0f;
				if (target.get && target.get(value) && std::isfinite(value)) {
					lowest = std::min(lowest, value);
					highest = std::max(highest, value);
				}
			}
		}
		if (lowest < live->range.min)
			live->range.min = Tidy(lowest - 0.25f * span);
		if (highest > live->range.max)
			live->range.max = Tidy(highest + 0.25f * span);

		auto group = std::find_if(groups.begin(), groups.end(), [&spec](const std::unique_ptr<Group>& g) { return g->name == spec.group; });
		if (group == groups.end()) {
			groups.push_back(std::make_unique<Group>());
			groups.back()->name = spec.group;
			group = groups.end() - 1;
		}
		live->group = group->get();
		(*group)->rows.push_back(live.get());
		rows.push_back(std::move(live));
	}

	// The columns line up from heading to heading: the names as wide as the widest, in bold as a changed one shows
	const wxFont bold = panel->GetFont().Bold();
	int labelWidth = 0;
	for (auto& row : rows) {
		int width = 0;
		int height = 0;
		panel->GetTextExtent(row->label, &width, &height, nullptr, nullptr, &bold);
		labelWidth = std::max(labelWidth, width);
	}
	labelWidth += panel->FromDIP(4);
	const int textWidth = panel->FromDIP(112);

	wxSizer* sizer = panel->GetSizer();
	for (auto& group : groups) {
		const bool named = !group->name.empty();
		if (named) {
			BuildHeader(*group);
			sizer->Add(group->header, 0, wxEXPAND | wxTOP, panel->FromDIP(3));
		}

		group->body = new wxPanel(panel);
		wxFlexGridSizer* grid = new wxFlexGridSizer(4, panel->FromDIP(2), panel->FromDIP(6));
		grid->AddGrowableCol(1);
		group->body->SetSizer(grid);
		for (Live* row : group->rows)
			BuildRow(*row, *group, grid, labelWidth, textWidth);
		sizer->Add(group->body, 0, wxEXPAND | wxLEFT | wxBOTTOM, panel->FromDIP(named ? 10 : 0));

		group->open = !named || !isGroupOpen || isGroupOpen(group->name);
		group->body->Show(group->open);
	}

	Sync();
	panel->Layout();
	panel->Thaw();
}

void RangeSliders::BuildHeader(Group& group) {
	group.header = new wxPanel(panel, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxFULL_REPAINT_ON_RESIZE);
	group.header->SetBackgroundStyle(wxBG_STYLE_PAINT);
	const wxFont bold = panel->GetFont().Bold();
	int textWidth = 0;
	int textHeight = 0;
	panel->GetTextExtent(group.name, &textWidth, &textHeight, nullptr, nullptr, &bold);
	group.header->SetMinSize(wxSize(panel->FromDIP(60), textHeight + panel->FromDIP(8)));

	Group* g = &group;
	group.header->Bind(wxEVT_PAINT, [this, g](wxPaintEvent&) { PaintHeader(*g); });
	auto toggle = [this, g](wxMouseEvent&) { SetGroupOpen(*g, !g->open); };
	auto menu = [this](wxMouseEvent&) {
		wxMenu choices;
		choices.Append(1, _("Open All Headings"));
		choices.Append(2, _("Close All Headings"));
		const int choice = panel->GetPopupMenuSelectionFromUser(choices);
		if (choice != 1 && choice != 2)
			return;
		for (auto& other : groups)
			if (!other->name.empty())
				SetGroupOpen(*other, choice == 1);
	};

	const wxString tip = _("Click to fold or unfold. Right click to open or close all of them. They stay the way you leave them.");
	group.header->SetCursor(wxCursor(wxCURSOR_HAND));
	group.header->SetToolTip(tip);
	group.header->Bind(wxEVT_LEFT_DOWN, toggle);
	group.header->Bind(wxEVT_LEFT_DCLICK, toggle);
	group.header->Bind(wxEVT_RIGHT_DOWN, menu);
}

void RangeSliders::PaintHeader(Group& group) {
	wxAutoBufferedPaintDC dc(group.header);
	const wxColour bg = panel->GetBackgroundColour();
	const wxColour fg = panel->GetForegroundColour();
	dc.SetBackground(wxBrush(bg));
	dc.Clear();

	const wxSize size = group.header->GetClientSize();
	const int midY = size.y / 2;
	const int gap = panel->FromDIP(6);

	// The arrow: down when open, right when closed
	const int a = panel->FromDIP(4);
	const int ax = panel->FromDIP(2) + a;
	wxPoint arrow[3];
	if (group.open) {
		arrow[0] = wxPoint(ax - a, midY - a / 2);
		arrow[1] = wxPoint(ax + a, midY - a / 2);
		arrow[2] = wxPoint(ax, midY + a);
	}
	else {
		arrow[0] = wxPoint(ax - a / 2, midY - a);
		arrow[1] = wxPoint(ax - a / 2, midY + a);
		arrow[2] = wxPoint(ax + a, midY);
	}
	dc.SetPen(*wxTRANSPARENT_PEN);
	dc.SetBrush(wxBrush(fg));
	dc.DrawPolygon(3, arrow);

	// The name
	dc.SetFont(panel->GetFont().Bold());
	dc.SetTextForeground(fg);
	const wxSize nameSize = dc.GetTextExtent(group.name);
	const int nameX = ax + a + gap;
	dc.DrawText(group.name, nameX, midY - nameSize.y / 2);

	// How many are changed, at the right
	int right = size.x;
	if (group.changedCount > 0) {
		dc.SetFont(panel->GetFont());
		dc.SetTextForeground(wxSystemSettings::GetColour(wxSYS_COLOUR_HOTLIGHT));
		const wxString count = wxString::Format(_("%zu changed"), group.changedCount);
		const wxSize countSize = dc.GetTextExtent(count);
		right = size.x - countSize.x;
		dc.DrawText(count, right, midY - countSize.y / 2);
		right -= gap;
	}

	// The rule between them
	const int ruleLeft = nameX + nameSize.x + gap;
	if (right > ruleLeft) {
		const wxColour line((bg.Red() + fg.Red()) / 2, (bg.Green() + fg.Green()) / 2, (bg.Blue() + fg.Blue()) / 2);
		dc.SetPen(wxPen(line, 1));
		dc.DrawLine(ruleLeft, midY, right, midY);
	}
}

void RangeSliders::SetGroupOpen(Group& group, bool open) {
	if (group.open == open || group.name.empty())
		return;

	group.open = open;
	panel->Freeze();
	group.body->Show(open);
	UpdateHeader(group);
	panel->Layout();
	panel->Thaw();

	if (onGroupToggled)
		onGroupToggled(group.name, open);
	if (onResized)
		onResized();
}

void RangeSliders::UpdateHeader(Group& group) {
	if (!group.header)
		return;

	size_t changed = 0;
	for (Live* row : group.rows)
		if (row->changed)
			changed++;

	group.changedCount = changed;
	group.header->Refresh();
}

void RangeSliders::BuildRow(Live& row, Group& group, wxFlexGridSizer* grid, int labelWidth, int textWidth) {
	Live* r = &row;
	wxWindow* parent = group.body;
	auto done = [this]() {
		// Rows set while a row was telling about a change: built now that it's over, outside its events
		if (!hasPending)
			return;
		std::weak_ptr<bool> weak = alive;
		panel->CallAfter([this, weak]() {
			if (weak.expired() || !hasPending || reporting > 0)
				return;
			hasPending = false;
			Build(std::move(pendingRows));
			pendingRows.clear();
		});
	};
	// Every report from the row's controls goes through this
	auto report = [this, done](const std::function<void()>& what) {
		Reporting scope(reporting, done);
		what();
	};

	size_t selected = 0;
	size_t mirrored = 0;
	for (auto& channel : row.channels)
		for (auto& target : channel.targets)
			(target.mirrored ? mirrored : selected)++;

	row.labelText = new wxStaticText(parent, wxID_ANY, row.label);
	row.labelText->SetMinSize(wxSize(labelWidth, -1));
	wxString tip = row.tip;
	if (row.kind == Kind::Slider)
		tip += wxString::Format(_("\n\nSlider: %s to %s. A value typed in can be past it."), Format(row.range.min), Format(row.range.max));
	if (row.channels.size() > 1)
		tip += "\n" + _("The left thumb and box are the lowest it goes, the right ones the highest.");
	if (selected > row.channels.size() || mirrored > 0)
		tip += "\n" + wxString::Format(_("Changes %zu values at once, %zu of them the other side's."), selected + mirrored, mirrored);
	row.labelText->SetToolTip(tip);
	grid->Add(row.labelText, 0, wxALIGN_CENTER_VERTICAL);

	if (row.kind == Kind::Check) {
		row.check = new wxCheckBox(parent, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxCHK_3STATE);
		row.check->SetToolTip(_("On or off. CBPC takes it as on above 0.5, after blending the two weights."));
		row.check->Bind(wxEVT_CHECKBOX, [report, this, r](wxCommandEvent&) { report([this, r]() { OnCheck(*r); }); });
		grid->Add(row.check, 0, wxALIGN_CENTER_VERTICAL);
		grid->Add(textWidth, 1);
	}
	else {
		row.slider = new TrackSlider(parent, static_cast<int>(row.channels.size()));
		SetSliderRange(row);
		row.slider->onBegin = [report, this, r](int thumb) { report([this, r, thumb]() { Begin(*r, thumb); }); };
		row.slider->onChange = [report, this, r](int thumb, int position) { report([this, r, thumb, position]() { Change(*r, thumb, position); }); };
		row.slider->onEnd = [report, this, r](int) { report([this, r]() { End(*r); }); };
		row.slider->onDoubleClick = [report, this, r](int) { report([this, r]() { Revert(*r); }); };
		grid->Add(row.slider, 1, wxEXPAND);

		const wxString textTip = _("Type a value and press Enter: it goes to every selected one as it is (and mirrored to the other side), past the "
								   "slider's range too. With % (like +20% or -10%) each changes by that much of its own value, up to the slider's ends.");
		wxBoxSizer* boxes = new wxBoxSizer(wxHORIZONTAL);
		const int gap = panel->FromDIP(4);
		const int width = row.channels.size() > 1 ? (textWidth - gap) / 2 : textWidth;
		for (size_t c = 0; c < row.channels.size(); c++) {
			wxTextCtrl* text = new wxTextCtrl(parent, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(width, -1), wxTE_PROCESS_ENTER);
			text->SetToolTip(row.channels.size() > 1 ? (c == 0 ? _("The lowest it goes.") : _("The highest it goes.")) + "\n" + textTip : textTip);
			text->Bind(wxEVT_TEXT_ENTER, [report, this, r, c](wxCommandEvent&) { report([this, r, c]() { OnText(*r, c); }); });
			text->Bind(wxEVT_KILL_FOCUS, [report, this, r, c](wxFocusEvent& event) {
				report([this, r, c]() { OnText(*r, c); });
				event.Skip();
			});
			row.channels[c].text = text;
			boxes->Add(text, 0, wxALIGN_CENTER_VERTICAL | (c > 0 ? wxLEFT : 0), gap);
		}
		grid->Add(boxes, 0, wxALIGN_CENTER_VERTICAL);
	}

	row.revert = new wxStaticText(parent, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(panel->FromDIP(16), -1), wxALIGN_CENTRE_HORIZONTAL | wxST_NO_AUTORESIZE);
	row.revert->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_HOTLIGHT));
	row.revert->SetFont(row.revert->GetFont().Bold().Larger());
	row.revert->SetCursor(wxCursor(wxCURSOR_HAND));
	row.revert->SetToolTip(_("Put back the values the files have, for everything this row changes (double-clicking the thumb does it too)."));
	row.revert->Bind(wxEVT_LEFT_DOWN, [report, this, r](wxMouseEvent&) {
		if (r->changed)
			report([this, r]() { Revert(*r); });
	});
	grid->Add(row.revert, 0, wxALIGN_CENTER_VERTICAL);
}

void RangeSliders::SetMode(Mode newMode) {
	if (newMode == mode)
		return;
	mode = newMode;
	for (auto& row : rows)
		SetSliderRange(*row);
	Sync();
}

void RangeSliders::SetSliderRange(Live& row) {
	if (!row.slider)
		return;

	if (mode == Mode::Percent) {
		row.slider->SetThumbCount(1);
		row.slider->SetRange(-100, 100);
		row.slider->SetToolTip(row.channels.size() > 1 ? _("Drag: the lowest and the highest change by up to 100% of what they had, more or less, so the "
															"span grows or shrinks, stopping at the slider's range. It goes back to the middle when let go.")
													  : _("Drag: each selected value changes by up to 100% of what it had, more or less, stopping at the "
														  "slider's range. It goes back to the middle when let go."));
	}
	else {
		row.slider->SetThumbCount(static_cast<int>(row.channels.size()));
		row.slider->SetRange(0, valueSteps);
		wxString tip = row.channels.size() > 1 ? _("Drag a thumb: the left one is the lowest it goes, the right one the highest.")
		: row.channels[0].targets.size() > 1   ? _("Drag: the first selected one takes the value, the others move by as much.")
											   : _("Drag: the value, within the slider's range.");
		tip += "\n" + _("Double-click a thumb to put back the files' values. A faint ring is the other weight's value; a small mark under the "
						"track, where a changed value was.");
		row.slider->SetToolTip(tip);
	}
}

bool RangeSliders::IsChanging() const {
	for (auto& row : rows)
		if (row->active)
			return true;
	return reporting > 0;
}

int RangeSliders::ToPosition(const Live& row, float value) const {
	const auto& r = row.range;
	if (r.max <= r.min)
		return 0;
	const float t = (value - r.min) / (r.max - r.min);
	return std::clamp(static_cast<int>(std::lround(t * valueSteps)), 0, valueSteps);
}

float RangeSliders::ToValue(const Live& row, int position) const {
	const auto& r = row.range;
	const double value = r.min + (static_cast<double>(r.max) - r.min) * position / valueSteps;

	// As many decimals as a slider step has, so the values stay round
	const double step = (static_cast<double>(r.max) - r.min) / valueSteps;
	const int decimals = step > 0.0 ? std::max(0, static_cast<int>(std::ceil(-std::log10(step)))) : 3;
	const double scale = std::pow(10.0, decimals);
	return static_cast<float>(std::round(value * scale) / scale);
}

void RangeSliders::Snapshot(Channel& channel) {
	channel.bases.clear();
	channel.signs.clear();
	for (auto& target : channel.targets) {
		channel.signs.push_back(target.begin ? target.begin() : 1.0f);
		float value = 0.0f;
		channel.bases.push_back(target.get && target.get(value) ? value : 0.0f);
	}
}

void RangeSliders::TellBegin(Live& row, const std::string& key) {
	if (row.begun)
		return;
	row.begun = true;
	if (onBegin)
		onBegin(key);
}

void RangeSliders::Begin(Live& row, int WXUNUSED(thumb)) {
	for (auto& channel : row.channels)
		Snapshot(channel);
	row.active = true;
	row.begun = false;
}

void RangeSliders::Change(Live& row, int thumb, int position) {
	if (!row.active)
		return;

	const auto& range = row.range;
	if (mode == Mode::Percent) {
		// Every value of the row, so a pair's span grows or shrinks
		TellBegin(row, row.channels[0].key);
		const float factor = 1.0f + static_cast<float>(position) / 100.0f;
		for (auto& channel : row.channels)
			for (size_t i = 0; i < channel.targets.size() && i < channel.bases.size(); i++)
				channel.targets[i].set(Tidy(Clamped(channel.bases[i] * factor, channel.bases[i], range)));
	}
	else {
		if (thumb < 0 || static_cast<size_t>(thumb) >= row.channels.size())
			return;
		Channel& channel = row.channels[thumb];
		if (channel.targets.empty() || channel.bases.size() != channel.targets.size())
			return;

		TellBegin(row, channel.key);
		const float value = ToValue(row, position);
		const float delta = value - channel.bases[0];
		for (size_t i = 0; i < channel.targets.size(); i++) {
			if (i == 0)
				channel.targets[i].set(value);
			else
				channel.targets[i].set(Tidy(Clamped(channel.bases[i] + delta * channel.signs[i], channel.bases[i], range)));
		}
	}

	for (auto& channel : row.channels)
		if (channel.text && !channel.text->HasFocus())
			channel.text->ChangeValue(Shown(channel));
	UpdateChanged(row);
	if (onChanged)
		onChanged();
}

void RangeSliders::End(Live& row) {
	if (!row.active)
		return;

	row.active = false;
	const bool begun = row.begun;
	row.begun = false;
	if (mode == Mode::Percent && row.slider)
		row.slider->SetValue(0, 0);
	SyncRow(row);

	if (begun && onEnd)
		onEnd();
}

void RangeSliders::OnText(Live& row, size_t channelIndex) {
	if (rebuilding || channelIndex >= row.channels.size())
		return;

	Channel& channel = row.channels[channelIndex];
	std::string text = channel.text->GetValue().ToUTF8().data();
	text.erase(0, text.find_first_not_of(" \t"));
	text.erase(text.find_last_not_of(" \t") + 1);
	const bool percent = !text.empty() && text.back() == '%';
	if (percent)
		text.pop_back();

	float number = 0.0f;
	auto& targets = channel.targets;
	if (targets.empty() || text.empty() || !ReadNumber(text, number) || (percent && number == 0.0f)) {
		SyncRow(row);
		return;
	}

	// The box shows the selected ones' value: the same value back changes nothing
	if (!percent) {
		bool allSame = true;
		for (auto& target : targets) {
			float current = 0.0f;
			if (!target.mirrored && target.get(current) && !Same(current, number) && Format(current) != Format(number))
				allSame = false;
		}
		if (allSame) {
			SyncRow(row);
			return;
		}
	}

	Snapshot(channel);
	if (onBegin)
		onBegin(channel.key);
	for (size_t i = 0; i < targets.size(); i++) {
		float current = 0.0f;
		if (!targets[i].get(current))
			continue;
		if (percent)
			targets[i].set(Tidy(Clamped(current * (1.0f + number / 100.0f), current, row.range)));
		else
			targets[i].set(targets[i].mirrored ? number * channel.signs[i] : number);
	}
	if (onEnd)
		onEnd();
	channel.text->ChangeValue(wxEmptyString);
	SyncRow(row);
	if (onChanged)
		onChanged();
}

void RangeSliders::OnCheck(Live& row) {
	if (row.channels.empty() || row.channels[0].targets.empty())
		return;

	// A box in between goes on
	const bool on = row.check->Get3StateValue() != wxCHK_UNCHECKED;
	Channel& channel = row.channels[0];
	if (onBegin)
		onBegin(channel.key);
	for (auto& target : channel.targets)
		target.set(on ? 1.0f : 0.0f);
	if (onEnd)
		onEnd();
	SyncRow(row);
	if (onChanged)
		onChanged();
}

void RangeSliders::Revert(Live& row) {
	if (!IsChanged(row))
		return;

	if (onBegin)
		onBegin(row.channels[0].key);
	for (auto& channel : row.channels) {
		for (auto& target : channel.targets) {
			float original = 0.0f;
			float current = 0.0f;
			if (target.original && target.original(original) && target.get(current) && !Same(current, original))
				target.set(original);
		}
	}
	if (onEnd)
		onEnd();
	SyncRow(row);
	if (onChanged)
		onChanged();
}

bool RangeSliders::IsChanged(const Live& row) const {
	for (auto& channel : row.channels) {
		for (auto& target : channel.targets) {
			float original = 0.0f;
			float current = 0.0f;
			if (target.original && target.original(original) && target.get(current) && !Same(current, original))
				return true;
		}
	}
	return false;
}

void RangeSliders::UpdateChanged(Live& row) {
	const bool changed = IsChanged(row);

	// Where the shown values were before they were changed, and the related values
	if (row.slider) {
		std::vector<int> originals;
		std::vector<int> ghosts;
		if (mode == Mode::Value) {
			for (auto& channel : row.channels) {
				float current = 0.0f;
				float original = 0.0f;
				if (!channel.targets.empty() && channel.targets[0].original && channel.targets[0].original(original) && channel.targets[0].get(current)
					&& !Same(current, original))
					originals.push_back(ToPosition(row, original));
				if (channel.ghosts)
					for (float value : channel.ghosts())
						ghosts.push_back(ToPosition(row, value));
			}
		}
		row.slider->SetOriginals(originals);
		row.slider->SetGhosts(ghosts);
		row.slider->SetHighlight(changed);
	}

	if (changed == row.changed)
		return;

	row.changed = changed;
	wxFont font = row.labelText->GetFont();
	font.SetWeight(changed ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL);
	row.labelText->SetFont(font);
	row.labelText->SetForegroundColour(changed ? wxSystemSettings::GetColour(wxSYS_COLOUR_HOTLIGHT) : wxNullColour);
	row.labelText->Refresh();
	row.revert->SetLabel(changed ? wxString::FromUTF8(revertGlyph) : wxString());
	if (row.group)
		UpdateHeader(*row.group);
}

wxString RangeSliders::Shown(const Channel& channel) const {
	if (channel.display)
		return channel.display();

	bool any = false;
	float lo = 0.0f;
	float hi = 0.0f;
	for (auto& target : channel.targets) {
		float value = 0.0f;
		if (target.mirrored || !target.get(value))
			continue;
		lo = any ? std::min(lo, value) : value;
		hi = any ? std::max(hi, value) : value;
		any = true;
	}
	if (!any)
		return wxString();
	return Same(lo, hi) ? Format(lo) : Format(lo) + wxString::FromUTF8(" \xE2\x80\xA6 ") + Format(hi);
}

void RangeSliders::SyncRow(Live& row) {
	if (row.channels.empty() || row.channels[0].targets.empty())
		return;

	if (row.check) {
		size_t on = 0;
		size_t shown = 0;
		for (auto& target : row.channels[0].targets) {
			float value = 0.0f;
			if (target.mirrored || !target.get(value))
				continue;
			shown++;
			if (value > 0.5f)
				on++;
		}
		row.check->Set3StateValue(on == 0 ? wxCHK_UNCHECKED : on == shown ? wxCHK_CHECKED : wxCHK_UNDETERMINED);
	}

	if (row.slider && !row.active) {
		if (mode == Mode::Percent) {
			row.slider->SetValue(0, 0);
		}
		else {
			for (size_t c = 0; c < row.channels.size(); c++) {
				float value = 0.0f;
				if (!row.channels[c].targets.empty() && row.channels[c].targets[0].get(value))
					row.slider->SetValue(static_cast<int>(c), ToPosition(row, value));
			}
		}
	}

	for (auto& channel : row.channels)
		if (channel.text && !channel.text->HasFocus())
			channel.text->ChangeValue(Shown(channel));

	UpdateChanged(row);
}

void RangeSliders::Sync() {
	for (auto& row : rows)
		SyncRow(*row);
	for (auto& group : groups)
		UpdateHeader(*group);
}
