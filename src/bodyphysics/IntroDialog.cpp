/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "IntroDialog.h"

#include <wx/arrstr.h>
#include <wx/button.h>
#include <wx/dcclient.h>
#include <wx/sizer.h>
#include <wx/statline.h>
#include <wx/stattext.h>

#include <algorithm>

namespace BodyPhysics {

IntroDialog::IntroDialog(wxWindow* parent)
	: wxDialog(parent, wxID_ANY, _("Welcome to BodyPhysics"), wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE) {
	pages = {
		{_("Welcome to BodyPhysics"),
		 _("BodyPhysics shows a character in a 3D preview, with her head, hair and outfits, and lets you tune her body physics while "
		   "it moves: CBPC, HDT-SMP with FSMP and GT Softbody.\n\n"
		   "It's built on BodySlide and Outfit Studio. It reads their bodies, presets and settings, and never changes them. Start it "
		   "from Mod Organizer, like BodySlide, so it sees the files of your whole load order.\n\n"
		   "These few pages show its main parts. Help > Introduction opens them again.")},
		{_("The preview"),
		 _("The character is on the right. Drag with the right mouse button to turn around her, with the left button to move the "
		   "view, and turn the wheel to zoom. With the mouse on Body instead of Camera, the drags move and turn her body.\n\n"
		   "Show picks what's drawn over her: the physics nodes of the page open on the Physics tab, the collision shapes, the "
		   "skeleton, all of them, or the mesh only. Next to it you pick which meshes show: body, head, hair, outfits.\n\n"
		   "Simulate runs CBPC and SMP (Collisions switches CBPC's collision shapes on and off; SMP's come from its XMLs), and "
		   "Reset Physics puts them back at rest. Animation plays an animation on her, so the physics has something to react to.")},
		{_("Actor"),
		 _("The Actor tab sets up the character: female or male, the BodySlide body and the preset it's shaped with, the head "
		   "RaceMenu saved, the hair and the outfits she wears, each with its own physics.\n\n"
		   "Above the preview you pick her weight, a pose or an animation, and how the body is turned.")},
		{_("Physics"),
		 _("The Physics tab has a page for each physics mod. With Show on Physics, the view draws the nodes of the page that's open:\n\n"
		   "CBPC: the bounce of each body part, and the collision spheres and capsules: click one in the view to pick it, then "
		   "move and size it with the sliders on the CBPC page.\n"
		   "SMP: HDT-SMP's physics XMLs, their bones and the joints between them. FSMP's own settings are on the Engine tab.\n"
		   "Softbody: GT Softbody's bodies.\n\n"
		   "Hover over any setting to read what it does.")},
		{_("Saving"),
		 _("Nothing is written until you save, from the menu or the page of each physics. Each save asks where to: over the files "
		   "it came from, or into Mod Organizer's overwrite folder, so the originals stay as they were. BodySlide's own files are "
		   "never changed.\n\n"
		   "File > Physics to Load picks where the physics comes from: the load order, a preset's folder or one file, or what was "
		   "loaded last time.\n\n"
		   "Have fun!")},
	};

	wxBoxSizer* top = new wxBoxSizer(wxVERTICAL);

	titleText = new wxStaticText(this, wxID_ANY, wxEmptyString);
	wxFont titleFont = titleText->GetFont();
	titleFont.MakeBold();
	titleFont.Scale(1.4f);
	titleText->SetFont(titleFont);
	top->Add(titleText, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(16));

	// The text area as tall as the longest page, its lines counted as the text wraps them, so the buttons stay put
	const int wrap = FromDIP(500);
	bodyText = new wxStaticText(this, wxID_ANY, wxEmptyString);
	int mostLines = 0;
	{
		wxClientDC dc(bodyText);
		dc.SetFont(bodyText->GetFont());
		const int space = dc.GetTextExtent(" ").GetWidth();
		for (auto& page : pages) {
			int lines = 0;
			for (const wxString& paragraph : wxSplit(page.text, '\n', '\0')) {
				lines++;
				int width = 0;
				for (const wxString& word : wxSplit(paragraph, ' ', '\0')) {
					const int w = dc.GetTextExtent(word).GetWidth();
					if (width > 0 && width + space + w > wrap) {
						lines++;
						width = w;
					}
					else {
						width += (width > 0 ? space : 0) + w;
					}
				}
			}
			mostLines = std::max(mostLines, lines);
		}
	}
	// A line to spare
	bodyText->SetMinSize(wxSize(wrap, (mostLines + 1) * bodyText->GetCharHeight()));
	top->Add(bodyText, 1, wxEXPAND | wxALL, FromDIP(16));

	top->Add(new wxStaticLine(this), 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(8));

	wxBoxSizer* buttons = new wxBoxSizer(wxHORIZONTAL);
	countText = new wxStaticText(this, wxID_ANY, wxEmptyString);
	buttons->Add(countText, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(8));
	buttons->AddStretchSpacer();
	wxButton* skipButton = new wxButton(this, wxID_CANCEL, _("Skip"));
	skipButton->SetToolTip(_("Close the introduction. Help > Introduction opens it again."));
	buttons->Add(skipButton, 0, wxRIGHT, FromDIP(8));
	backButton = new wxButton(this, wxID_ANY, _("< Back"));
	buttons->Add(backButton, 0, wxRIGHT, FromDIP(4));
	nextButton = new wxButton(this, wxID_ANY, _("Next >"));
	buttons->Add(nextButton, 0);
	top->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(10));

	backButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
		if (current > 0)
			ShowPage(current - 1);
	});
	nextButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
		if (current + 1 < pages.size())
			ShowPage(current + 1);
		else
			EndModal(wxID_OK);
	});

	SetSizerAndFit(top);
	SetEscapeId(wxID_CANCEL);
	ShowPage(0);
	CentreOnParent();
}

void IntroDialog::ShowPage(size_t index) {
	current = std::min(index, pages.size() - 1);
	titleText->SetLabel(pages[current].title);
	bodyText->SetLabel(pages[current].text);
	bodyText->Wrap(FromDIP(500));
	countText->SetLabel(wxString::Format(_("%zu of %zu"), current + 1, pages.size()));
	backButton->Enable(current > 0);
	nextButton->SetLabel(current + 1 < pages.size() ? _("Next >") : _("Start"));
	nextButton->SetDefault();
	nextButton->SetFocus();
	Layout();
}

} // namespace BodyPhysics
