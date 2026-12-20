/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include <functional>
#include <vector>

#include <wx/control.h>

// A slider drawn here rather than by the system, for what a settings row needs:
// - one thumb, or two for a low..high pair (a minimum and a maximum offset)
// - faint rings for related values, like the other weight's, and a mark under the track where a changed value was
// - a fill from 0 when the range goes past 0 on both sides, so the sign shows
// - begin and end of a change it reports itself (the system's slider doesn't reliably say when it's let go)
// - it leaves the mouse wheel to the panel it's on, so scrolling the panel past it doesn't change a value
// Keys: Left/Right a step, Page Up/Down ten, Home/End the ends.
class TrackSlider : public wxControl {
public:
	TrackSlider(wxWindow* parent, int thumbCount = 1);

	void SetRange(int min, int max);
	int GetMin() const { return minValue; }
	int GetMax() const { return maxValue; }

	void SetThumbCount(int count);
	int GetThumbCount() const { return static_cast<int>(values.size()); }
	// Shows a value without reporting a change
	void SetValue(int thumb, int value);
	int GetValue(int thumb) const;

	// Faint rings, like the other weight's value
	void SetGhosts(const std::vector<int>& positions);
	// Small marks under the track where the values were before they were changed; none when empty
	void SetOriginals(const std::vector<int>& positions);
	// The thumbs and fill in the accent colour, for a changed value
	void SetHighlight(bool on);

	bool IsDragging() const { return dragThumb >= 0; }

	// A change begins (the mouse goes down, a key is pressed), the thumb moves, and the change ends
	std::function<void(int thumb)> onBegin;
	std::function<void(int thumb, int value)> onChange;
	std::function<void(int thumb)> onEnd;
	// A thumb double-clicked
	std::function<void(int thumb)> onDoubleClick;

	bool AcceptsFocus() const override { return IsEnabled(); }

protected:
	wxSize DoGetBestClientSize() const override;

private:
	int minValue = 0;
	int maxValue = 1000;
	std::vector<int> values;
	std::vector<int> ghosts;
	std::vector<int> originals;
	bool highlight = false;
	bool hover = false;

	int dragThumb = -1;
	// The thumb the keys move: the one grabbed last
	int keyThumb = 0;
	// From where the mouse went down to the grabbed thumb's middle, so grabbing a thumb off its middle doesn't jump it
	int grabOffset = 0;

	int Radius() const;
	int TrackLeft() const;
	int TrackRight() const;
	int ToX(int value) const;
	int ToValue(int x) const;
	// The thumb a click at x takes: one under it, else the nearest
	int PickThumb(int x, bool& onThumb) const;
	void Change(int thumb, int value);
	void StartDrag(int x);
	void EndDrag();
	void KeyStep(int thumb, int value);

	void OnPaint(wxPaintEvent& event);
	void OnMouse(wxMouseEvent& event);
	void OnCaptureLost(wxMouseCaptureLostEvent& event);
	void OnKey(wxKeyEvent& event);
};
