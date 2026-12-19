/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "ValueRanges.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <wx/wx.h>

class TrackSlider;

// Rows of a value's name, a slider over the value's range, a box with the value and a button that puts it back, under
// headings that fold. A row can change several targets at once (the bones or sections selected, and the other side's
// mirrored ones):
// - Value mode: the slider sits where the first target's value is. One target takes the value; several move by as much
//   as the first one does (a mirrored one the mirrored way), so they keep their differences.
// - % mode: the slider goes from -100% to +100% of what each target had when it was grabbed, and back to 0 when let go.
// Both stop at the range's ends. A value typed in the box goes to every target as it is (mirrored to the mirrored ones),
// out of the range too; one typed with % (like +20%) changes each by that much, up to the range's ends.
// A row can also be a low..high pair on one slider with two thumbs (in % mode one thumb scales both), or an on/off box.
// A changed row (a target no longer has its original value) shows its name in bold, a mark where the value was, and
// the button that puts the original values back (so does double-clicking the thumb).
class RangeSliders {
public:
	enum class Mode { Value, Percent };
	enum class Kind { Slider, Check };

	struct Target {
		std::function<bool(float& value)> get;
		std::function<void(float value)> set;
		// The other side's value, changed with a selected one: not shown, and changed the way begin says when a change
		// starts (1 the same way, -1 the opposite)
		bool mirrored = false;
		std::function<float()> begin;
		// The value before the changes made here, for showing the row changed and putting it back
		std::function<bool(float& value)> original;
	};

	struct Row {
		std::string key;
		wxString label;
		wxString tip;
		BodyPhysics::ValueRange range;
		std::vector<Target> targets;
		// What the box shows while it isn't typed in; without it the selected targets' value, or their lowest and highest
		std::function<wxString()> display;
		// Faint rings on the slider, like the other weight's value
		std::function<std::vector<float>()> ghosts;
		// The heading it's under; a group's rows follow each other
		wxString group;
		// On (above 0.5) or off, as a check box
		Kind kind = Kind::Slider;
		// A low..high pair on one slider: the high value's key, targets, box and rings. The row's own are the low one's.
		std::string highKey;
		std::vector<Target> highTargets;
		std::function<wxString()> highDisplay;
		std::function<std::vector<float>()> highGhosts;
	};

	explicit RangeSliders(wxWindow* panel);
	~RangeSliders();

	// Builds the rows anew, the panel's children with them. While one of the rows is telling about a change, after it.
	void SetRows(std::vector<Row> rows);
	size_t RowCount() const { return rows.size(); }
	void SetMode(Mode newMode);
	Mode GetMode() const { return mode; }
	// The sliders and the boxes as the targets have them now, except a slider being moved
	void Sync();
	bool IsChanging() const;

	// A change starts and ends, for one undo step; and after values changed
	std::function<void(const std::string& key)> onBegin;
	std::function<void()> onEnd;
	std::function<void()> onChanged;
	// Whether a heading is open (all are without it), and when one is opened or closed
	std::function<bool(const wxString& group)> isGroupOpen;
	std::function<void(const wxString& group, bool open)> onGroupToggled;
	// The rows' height changed (a heading opened or closed), for the window they scroll in
	std::function<void()> onResized;

	static wxString Format(float value);
	// A heading's name as a part of a settings key: letters and digits only, as the settings file's element names need
	static std::string GroupKey(const wxString& group);

private:
	// One value of a row: the low or the high one of a pair, or the row's only one
	struct Channel {
		std::string key;
		std::vector<Target> targets;
		std::function<wxString()> display;
		std::function<std::vector<float>()> ghosts;
		wxTextCtrl* text = nullptr;
		std::vector<float> bases;
		std::vector<float> signs;
	};

	struct Group;

	struct Live {
		wxString label;
		wxString tip;
		BodyPhysics::ValueRange range;
		Kind kind = Kind::Slider;
		std::vector<Channel> channels;
		Group* group = nullptr;

		wxStaticText* labelText = nullptr;
		TrackSlider* slider = nullptr;
		wxCheckBox* check = nullptr;
		wxStaticText* revert = nullptr;

		// A change is under way, and whether onBegin was told (only once something changes)
		bool active = false;
		bool begun = false;
		bool changed = false;
	};

	struct Group {
		wxString name;
		// Painted: an arrow, the name in bold, a rule and how many rows are changed
		wxPanel* header = nullptr;
		size_t changedCount = 0;
		wxPanel* body = nullptr;
		bool open = true;
		std::vector<Live*> rows;
	};

	static constexpr int valueSteps = 1000;

	wxWindow* panel = nullptr;
	std::vector<std::unique_ptr<Live>> rows;
	std::vector<std::unique_ptr<Group>> groups;
	Mode mode = Mode::Value;
	// While the rows are destroyed, a box losing the focus changes nothing
	bool rebuilding = false;
	// Inside a row's report of a change, when the rows can't be destroyed; rows set then wait for it to end
	int reporting = 0;
	bool hasPending = false;
	std::vector<Row> pendingRows;
	std::shared_ptr<bool> alive;

	void Build(std::vector<Row> newRows);
	void BuildRow(Live& row, Group& group, wxFlexGridSizer* grid, int labelWidth, int textWidth);
	void BuildHeader(Group& group);
	void PaintHeader(Group& group);
	void SetGroupOpen(Group& group, bool open);
	void UpdateHeader(Group& group);

	void Begin(Live& row, int thumb);
	void Change(Live& row, int thumb, int position);
	void End(Live& row);
	void TellBegin(Live& row, const std::string& key);
	void OnText(Live& row, size_t channel);
	void OnCheck(Live& row);
	void Revert(Live& row);
	// The targets' values and which way each changes, as they are now
	void Snapshot(Channel& channel);
	int ToPosition(const Live& row, float value) const;
	float ToValue(const Live& row, int position) const;
	void SetSliderRange(Live& row);
	void SyncRow(Live& row);
	// The marks of a changed value, the name in bold, the button, the heading's count
	void UpdateChanged(Live& row);
	wxString Shown(const Channel& channel) const;
	bool IsChanged(const Live& row) const;
};
