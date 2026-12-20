/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include <wx/dialog.h>

#include <vector>

class wxButton;
class wxStaticText;

namespace BodyPhysics {

// A few pages on what BodyPhysics does and its main parts: shown on the first start, and again from Help > Introduction
class IntroDialog : public wxDialog {
public:
	explicit IntroDialog(wxWindow* parent);

private:
	struct Page {
		wxString title;
		wxString text;
	};

	void ShowPage(size_t index);

	std::vector<Page> pages;
	size_t current = 0;
	wxStaticText* titleText = nullptr;
	wxStaticText* bodyText = nullptr;
	wxStaticText* countText = nullptr;
	wxButton* backButton = nullptr;
	wxButton* nextButton = nullptr;
};

} // namespace BodyPhysics
