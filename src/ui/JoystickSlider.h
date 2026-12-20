/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include <functional>
#include <utility>

#include <wx/wx.h>

// A slider that springs back to its middle when it's let go. While it's held away from the middle it
// stands for a speed instead of a value: nothing in the middle fifth, then faster the further out.
class JoystickSlider : public wxWindow {
public:
	// The share of the slider in its middle that does nothing
	static constexpr float deadZone = 0.2f;

	JoystickSlider(wxWindow* parent, wxWindowID id = wxID_ANY);

	// Where it's held, -1 at the left end to 1 at the right end, and 0 when let go
	float GetPosition() const { return position; }
	bool IsHeld() const { return held; }
	// -1 to 1: 0 in the dead zone, growing with the square of the distance past it, so the first bit
	// past it moves slowly
	float GetSpeedFactor() const;

	// Called when the slider is grabbed
	void SetOnGrab(std::function<void()> callback) { onGrab = std::move(callback); }

protected:
	wxSize DoGetBestSize() const override;

private:
	float position = 0.0f;
	bool held = false;
	std::function<void()> onGrab;

	void SetFromMouse(int x);
	void Release();

	void OnPaint(wxPaintEvent& event);
	void OnLeftDown(wxMouseEvent& event);
	void OnLeftUp(wxMouseEvent& event);
	void OnMotion(wxMouseEvent& event);
	void OnCaptureLost(wxMouseCaptureLostEvent& event);
	void OnSize(wxSizeEvent& event);
};
