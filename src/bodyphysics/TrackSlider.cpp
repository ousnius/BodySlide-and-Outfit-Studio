/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "TrackSlider.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <memory>

#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/settings.h>

namespace {
wxColour Blend(const wxColour& a, const wxColour& b, double t) {
	auto mix = [t](unsigned char x, unsigned char y) { return static_cast<unsigned char>(std::lround(x + (y - x) * t)); };
	return wxColour(mix(a.Red(), b.Red()), mix(a.Green(), b.Green()), mix(a.Blue(), b.Blue()));
}
}

TrackSlider::TrackSlider(wxWindow* parent, int thumbCount)
	: wxControl(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE | wxWANTS_CHARS | wxFULL_REPAINT_ON_RESIZE) {
	SetBackgroundStyle(wxBG_STYLE_PAINT);
	SetBackgroundColour(parent->GetBackgroundColour());
	values.assign(std::max(1, thumbCount), 0);
	SetMinSize(wxSize(FromDIP(60), FromDIP(24)));

	Bind(wxEVT_PAINT, &TrackSlider::OnPaint, this);
	Bind(wxEVT_LEFT_DOWN, &TrackSlider::OnMouse, this);
	Bind(wxEVT_LEFT_DCLICK, &TrackSlider::OnMouse, this);
	Bind(wxEVT_LEFT_UP, &TrackSlider::OnMouse, this);
	Bind(wxEVT_MOTION, &TrackSlider::OnMouse, this);
	Bind(wxEVT_ENTER_WINDOW, &TrackSlider::OnMouse, this);
	Bind(wxEVT_LEAVE_WINDOW, &TrackSlider::OnMouse, this);
	Bind(wxEVT_MOUSE_CAPTURE_LOST, &TrackSlider::OnCaptureLost, this);
	Bind(wxEVT_KEY_DOWN, &TrackSlider::OnKey, this);
	Bind(wxEVT_SET_FOCUS, [this](wxFocusEvent& event) {
		Refresh();
		event.Skip();
	});
	Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent& event) {
		Refresh();
		event.Skip();
	});
}

wxSize TrackSlider::DoGetBestClientSize() const {
	return wxSize(FromDIP(120), FromDIP(24));
}

void TrackSlider::SetRange(int min, int max) {
	if (max < min)
		std::swap(min, max);
	if (min == minValue && max == maxValue)
		return;

	minValue = min;
	maxValue = max;
	for (auto& value : values)
		value = std::clamp(value, minValue, maxValue);
	Refresh();
}

void TrackSlider::SetThumbCount(int count) {
	count = std::max(1, count);
	if (count == GetThumbCount())
		return;

	values.resize(count, values.empty() ? minValue : values.back());
	keyThumb = std::min(keyThumb, count - 1);
	Refresh();
}

void TrackSlider::SetValue(int thumb, int value) {
	if (thumb < 0 || thumb >= GetThumbCount())
		return;

	value = std::clamp(value, minValue, maxValue);
	if (values[thumb] == value)
		return;
	values[thumb] = value;
	Refresh();
}

int TrackSlider::GetValue(int thumb) const {
	return thumb >= 0 && thumb < GetThumbCount() ? values[thumb] : minValue;
}

void TrackSlider::SetGhosts(const std::vector<int>& positions) {
	if (positions == ghosts)
		return;
	ghosts = positions;
	Refresh();
}

void TrackSlider::SetOriginals(const std::vector<int>& positions) {
	if (positions == originals)
		return;
	originals = positions;
	Refresh();
}

void TrackSlider::SetHighlight(bool on) {
	if (on == highlight)
		return;
	highlight = on;
	Refresh();
}

int TrackSlider::Radius() const {
	return FromDIP(6);
}

int TrackSlider::TrackLeft() const {
	return Radius() + FromDIP(3);
}

int TrackSlider::TrackRight() const {
	return std::max(TrackLeft() + 1, GetClientSize().x - Radius() - FromDIP(3));
}

int TrackSlider::ToX(int value) const {
	value = std::clamp(value, minValue, maxValue);
	if (maxValue == minValue)
		return TrackLeft();
	const double t = static_cast<double>(value - minValue) / (maxValue - minValue);
	return TrackLeft() + static_cast<int>(std::lround(t * (TrackRight() - TrackLeft())));
}

int TrackSlider::ToValue(int x) const {
	const int width = TrackRight() - TrackLeft();
	if (width <= 0)
		return minValue;
	const double t = std::clamp(static_cast<double>(x - TrackLeft()) / width, 0.0, 1.0);
	return minValue + static_cast<int>(std::lround(t * (maxValue - minValue)));
}

int TrackSlider::PickThumb(int x, bool& onThumb) const {
	int best = 0;
	int bestDistance = INT_MAX;
	for (int i = 0; i < GetThumbCount(); i++) {
		const int distance = std::abs(x - ToX(values[i]));
		// Two thumbs on top of each other: the low one to the left of their middle, the high one to the right
		if (distance < bestDistance || (distance == bestDistance && x > ToX(values[i]))) {
			best = i;
			bestDistance = distance;
		}
	}
	onThumb = bestDistance <= Radius() + FromDIP(2);
	return best;
}

void TrackSlider::Change(int thumb, int value) {
	value = std::clamp(value, minValue, maxValue);
	if (values[thumb] == value)
		return;

	values[thumb] = value;
	Refresh();
	Update();
	if (onChange)
		onChange(thumb, value);
}

void TrackSlider::StartDrag(int x) {
	bool onThumb = false;
	const int thumb = PickThumb(x, onThumb);
	dragThumb = thumb;
	keyThumb = thumb;
	grabOffset = onThumb ? x - ToX(values[thumb]) : 0;
	if (!HasCapture())
		CaptureMouse();
	Refresh();

	if (onBegin)
		onBegin(thumb);
	// A click beside the thumbs takes the nearest there
	if (!onThumb)
		Change(thumb, ToValue(x));
}

void TrackSlider::EndDrag() {
	const int thumb = dragThumb;
	dragThumb = -1;
	if (HasCapture())
		ReleaseMouse();
	Refresh();

	// Last: what's told may rebuild the row this slider is on
	if (onEnd)
		onEnd(thumb);
}

void TrackSlider::KeyStep(int thumb, int value) {
	if (onBegin)
		onBegin(thumb);
	Change(thumb, value);
	if (onEnd)
		onEnd(thumb);
}

void TrackSlider::OnMouse(wxMouseEvent& event) {
	if (event.Entering() || event.Leaving()) {
		hover = event.Entering();
		Refresh();
		return;
	}

	if (!IsEnabled())
		return;

	if (event.LeftDown() || event.LeftDClick()) {
		SetFocus();
		bool onThumb = false;
		const int thumb = PickThumb(event.GetX(), onThumb);
		if (event.LeftDClick() && onThumb) {
			if (onDoubleClick)
				onDoubleClick(thumb);
			return;
		}
		StartDrag(event.GetX());
		return;
	}

	if (event.Dragging() && dragThumb >= 0) {
		Change(dragThumb, ToValue(event.GetX() - grabOffset));
		return;
	}

	if (event.LeftUp() && dragThumb >= 0)
		EndDrag();
}

void TrackSlider::OnCaptureLost(wxMouseCaptureLostEvent& WXUNUSED(event)) {
	if (dragThumb >= 0)
		EndDrag();
}

void TrackSlider::OnKey(wxKeyEvent& event) {
	if (event.GetKeyCode() == WXK_TAB) {
		Navigate(event.ShiftDown() ? wxNavigationKeyEvent::IsBackward : wxNavigationKeyEvent::IsForward);
		return;
	}

	if (!IsEnabled() || dragThumb >= 0) {
		event.Skip();
		return;
	}

	const int range = maxValue - minValue;
	const int step = std::max(1, range / 100);
	const int page = std::max(1, range / 10);
	const int thumb = std::clamp(keyThumb, 0, GetThumbCount() - 1);
	int value = values[thumb];

	switch (event.GetKeyCode()) {
		case WXK_LEFT:
		case WXK_NUMPAD_LEFT: value -= step; break;
		case WXK_RIGHT:
		case WXK_NUMPAD_RIGHT: value += step; break;
		case WXK_PAGEDOWN:
		case WXK_NUMPAD_PAGEDOWN: value -= page; break;
		case WXK_PAGEUP:
		case WXK_NUMPAD_PAGEUP: value += page; break;
		case WXK_HOME:
		case WXK_NUMPAD_HOME: value = minValue; break;
		case WXK_END:
		case WXK_NUMPAD_END: value = maxValue; break;
		default: event.Skip(); return;
	}

	KeyStep(thumb, value);
}

void TrackSlider::OnPaint(wxPaintEvent& WXUNUSED(event)) {
	wxAutoBufferedPaintDC dc(this);
	const wxColour bg = GetBackgroundColour();
	dc.SetBackground(wxBrush(bg));
	dc.Clear();

	std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
	if (!gc)
		return;

	const bool enabled = IsEnabled();
	const wxColour fg = GetForegroundColour();
	const wxColour accent = wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHT);
	const wxColour track = Blend(bg, fg, enabled ? 0.2 : 0.12);
	const wxColour fill = !enabled ? Blend(bg, fg, 0.25) : highlight ? accent : Blend(bg, fg, 0.5);
	const wxColour thumbFill = !enabled ? Blend(bg, fg, 0.3) : highlight ? accent : Blend(bg, fg, 0.62);
	const wxColour ghostColour = Blend(bg, fg, enabled ? 0.45 : 0.25);

	const double r = Radius();
	const double y = GetClientSize().y / 2.0 - FromDIP(1);
	const double thickness = FromDIP(4);
	const double left = TrackLeft();
	const double right = TrackRight();

	// The track
	gc->SetPen(*wxTRANSPARENT_PEN);
	gc->SetBrush(wxBrush(track));
	gc->DrawRoundedRectangle(left - thickness / 2, y - thickness / 2, right - left + thickness, thickness, thickness / 2);

	// 0 when the range goes past it on both sides
	const bool hasZero = minValue < 0 && maxValue > 0;
	if (hasZero) {
		const double zeroX = ToX(0);
		gc->SetBrush(wxBrush(Blend(bg, fg, 0.4)));
		gc->DrawRectangle(zeroX - FromDIP(1) / 2.0, y - r + FromDIP(1), FromDIP(1), 2 * r - FromDIP(2));
	}

	// The fill: between two thumbs, or from 0 (or the start) to one
	double fillFrom = 0.0;
	double fillTo = 0.0;
	if (GetThumbCount() >= 2) {
		fillFrom = ToX(std::min(values[0], values[1]));
		fillTo = ToX(std::max(values[0], values[1]));
	}
	else {
		fillFrom = hasZero ? ToX(0) : left;
		fillTo = ToX(values[0]);
		if (fillTo < fillFrom)
			std::swap(fillFrom, fillTo);
	}
	if (fillTo > fillFrom) {
		gc->SetBrush(wxBrush(fill));
		gc->DrawRoundedRectangle(fillFrom, y - thickness / 2, fillTo - fillFrom, thickness, thickness / 2);
	}

	// Where changed values were
	gc->SetBrush(wxBrush(enabled ? accent : ghostColour));
	for (int position : originals) {
		const double x = ToX(position);
		const double top = y + r + FromDIP(1);
		const double size = FromDIP(4);
		wxGraphicsPath path = gc->CreatePath();
		path.MoveToPoint(x, top);
		path.AddLineToPoint(x - size, top + size);
		path.AddLineToPoint(x + size, top + size);
		path.CloseSubpath();
		gc->FillPath(path);
	}

	// Related values, like the other weight's
	gc->SetBrush(*wxTRANSPARENT_BRUSH);
	gc->SetPen(wxPen(ghostColour, FromDIP(2)));
	for (int position : ghosts) {
		const double x = ToX(position);
		gc->DrawEllipse(x - r + FromDIP(1), y - r + FromDIP(1), 2 * r - FromDIP(2), 2 * r - FromDIP(2));
	}

	// The thumbs, the one the keys move ringed while focused
	const bool focused = HasFocus();
	for (int i = 0; i < GetThumbCount(); i++) {
		const double x = ToX(values[i]);
		const double grow = (dragThumb == i) ? FromDIP(1) : 0.0;
		gc->SetPen(wxPen(bg, FromDIP(2)));
		gc->SetBrush(wxBrush(thumbFill));
		gc->DrawEllipse(x - r - grow, y - r - grow, 2 * (r + grow), 2 * (r + grow));

		if (focused && i == keyThumb) {
			gc->SetBrush(*wxTRANSPARENT_BRUSH);
			gc->SetPen(wxPen(accent, FromDIP(1)));
			gc->DrawEllipse(x - r - FromDIP(3), y - r - FromDIP(3), 2 * r + FromDIP(6), 2 * r + FromDIP(6));
		}
		else if (hover && enabled && dragThumb < 0) {
			gc->SetBrush(*wxTRANSPARENT_BRUSH);
			gc->SetPen(wxPen(Blend(bg, fg, 0.3), FromDIP(1)));
			gc->DrawEllipse(x - r - FromDIP(2), y - r - FromDIP(2), 2 * r + FromDIP(4), 2 * r + FromDIP(4));
		}
	}
}
