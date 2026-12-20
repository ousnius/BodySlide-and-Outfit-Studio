/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "JoystickSlider.h"

#include <algorithm>
#include <cmath>

#include <wx/dcbuffer.h>

JoystickSlider::JoystickSlider(wxWindow* parent, wxWindowID id)
	: wxWindow(parent, id, wxDefaultPosition, wxDefaultSize, wxFULL_REPAINT_ON_RESIZE | wxWANTS_CHARS) {
	SetBackgroundStyle(wxBG_STYLE_PAINT);

	Bind(wxEVT_PAINT, &JoystickSlider::OnPaint, this);
	Bind(wxEVT_LEFT_DOWN, &JoystickSlider::OnLeftDown, this);
	Bind(wxEVT_LEFT_DCLICK, &JoystickSlider::OnLeftDown, this);
	Bind(wxEVT_LEFT_UP, &JoystickSlider::OnLeftUp, this);
	Bind(wxEVT_MOTION, &JoystickSlider::OnMotion, this);
	Bind(wxEVT_MOUSE_CAPTURE_LOST, &JoystickSlider::OnCaptureLost, this);
	Bind(wxEVT_SIZE, &JoystickSlider::OnSize, this);
}

wxSize JoystickSlider::DoGetBestSize() const {
	return FromDIP(wxSize(110, 22));
}

float JoystickSlider::GetSpeedFactor() const {
	const float distance = std::fabs(position);
	if (distance <= deadZone)
		return 0.0f;

	const float past = std::min((distance - deadZone) / (1.0f - deadZone), 1.0f);
	return std::copysign(past * past, position);
}

void JoystickSlider::SetFromMouse(int x) {
	const int width = GetClientSize().GetWidth();
	const int margin = FromDIP(8);
	const float half = std::max((width - 2 * margin) / 2.0f, 1.0f);
	position = std::clamp((x - width / 2.0f) / half, -1.0f, 1.0f);
	Refresh();
}

void JoystickSlider::Release() {
	held = false;
	position = 0.0f;
	Refresh();
}

void JoystickSlider::OnLeftDown(wxMouseEvent& event) {
	held = true;
	if (!HasCapture())
		CaptureMouse();

	SetFromMouse(event.GetX());

	if (onGrab)
		onGrab();
}

void JoystickSlider::OnLeftUp(wxMouseEvent& WXUNUSED(event)) {
	if (HasCapture())
		ReleaseMouse();

	Release();
}

void JoystickSlider::OnMotion(wxMouseEvent& event) {
	if (held && event.LeftIsDown())
		SetFromMouse(event.GetX());
}

void JoystickSlider::OnCaptureLost(wxMouseCaptureLostEvent& WXUNUSED(event)) {
	Release();
}

void JoystickSlider::OnSize(wxSizeEvent& event) {
	Refresh();
	event.Skip();
}

void JoystickSlider::OnPaint(wxPaintEvent& WXUNUSED(event)) {
	wxAutoBufferedPaintDC dc(this);

	const wxSize size = GetClientSize();
	const wxColour background = GetParent()->GetBackgroundColour();
	const wxColour track = wxSystemSettings::GetColour(wxSYS_COLOUR_BTNSHADOW);
	const wxColour zone = wxSystemSettings::GetColour(wxSYS_COLOUR_3DLIGHT);
	const wxColour thumb = held ? wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHT) : wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT);

	dc.SetBackground(wxBrush(background));
	dc.Clear();

	const int margin = FromDIP(8);
	const int centerX = size.GetWidth() / 2;
	const int centerY = size.GetHeight() / 2;
	const int half = std::max((size.GetWidth() - 2 * margin) / 2, 1);
	const int trackHeight = FromDIP(6);

	// The track, with the dead zone in the middle set off
	dc.SetPen(wxPen(track));
	dc.SetBrush(wxBrush(track));
	dc.DrawRoundedRectangle(margin, centerY - trackHeight / 2, 2 * half, trackHeight, trackHeight / 2.0);

	const int zoneHalf = static_cast<int>(half * deadZone);
	dc.SetPen(wxPen(zone));
	dc.SetBrush(wxBrush(zone));
	dc.DrawRectangle(centerX - zoneHalf, centerY - trackHeight / 2, 2 * zoneHalf, trackHeight);

	// Arrows at the ends say which way is more
	dc.SetPen(wxPen(track));
	dc.SetBrush(wxBrush(track));
	const int arrow = FromDIP(4);
	wxPoint left[3] = {{margin - arrow, centerY}, {margin, centerY - arrow}, {margin, centerY + arrow}};
	wxPoint right[3] = {{margin + 2 * half + arrow, centerY}, {margin + 2 * half, centerY - arrow}, {margin + 2 * half, centerY + arrow}};
	dc.DrawPolygon(3, left);
	dc.DrawPolygon(3, right);

	// The thumb
	const int thumbX = centerX + static_cast<int>(position * half);
	const int thumbRadius = FromDIP(7);
	dc.SetPen(wxPen(thumb));
	dc.SetBrush(wxBrush(held ? thumb : background));
	dc.DrawCircle(thumbX, centerY, thumbRadius);
}
