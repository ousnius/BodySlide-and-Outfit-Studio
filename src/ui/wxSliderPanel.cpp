/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "wxSliderPanel.h"

IMPLEMENT_DYNAMIC_CLASS(wxSliderPanel, wxWindow)

BEGIN_EVENT_TABLE(wxSliderPanel, wxWindow)
END_EVENT_TABLE()

wxSliderPanel::wxSliderPanel()
	: wxWindow() {}

wxSliderPanel::wxSliderPanel(wxWindow* parent, const wxString& name, int sliderMin, int sliderMax, const wxBitmap& bmpEdit, const wxBitmap& bmpSettings)
	: wxWindow() {
	Create(parent, name, sliderMin, sliderMax, bmpEdit, bmpSettings);
}

bool wxSliderPanel::Create(wxWindow* parent, const wxString& name, int sliderMin, int sliderMax, const wxBitmap& bmpEdit, const wxBitmap& bmpSettings) {
	if (isCreated) {
		btnSliderEdit->SetName(name + "|btn");
		btnSliderProp->SetName(name + "|btnSliderProp");
		btnMinus->SetName(name + "|btnMinus");
		btnPlus->SetName(name + "|btnPlus");
        btnTransfer->SetName(name + "|btnTransfer");
		sliderCheck->SetName(name + "|check");
		sliderName->SetName(name + "|lbl");
		slider->SetName(name + "|slider");
		sliderReadout->SetName(name + "|readout");

		sliderName->SetLabel(name);

		sliderCheck->Enable(true);
		slider->SetMin(sliderMin);
		slider->SetMax(sliderMax);
		slider->SetValue(0);
		sliderReadout->ChangeValue("0%");
		sliderCheck->Set3StateValue(wxCheckBoxState::wxCHK_CHECKED);

		btnSliderProp->Hide();
		btnMinus->Hide();
		btnPlus->Hide();
        btnTransfer->Hide();

		editing = false;
		SetBackgroundColour(wxColour(64, 64, 64));

		Show();
		return true;
	}

	if (!wxWindow::Create(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSIMPLE_BORDER | wxTAB_TRAVERSAL))
		return false;

	Hide();

	SetBackgroundColour(wxColour(64, 64, 64));
	SetMinSize(FromDIP(wxSize(-1, 25)));
	SetMaxSize(FromDIP(wxSize(-1, 25)));

	sizer = new wxBoxSizer(wxHORIZONTAL);

	btnSliderEdit = new wxBitmapButton();
	btnSliderEdit->Create(this, wxID_ANY, bmpEdit, wxDefaultPosition, FromDIP(wxSize(22, 22)), wxBU_AUTODRAW, wxDefaultValidator, name + "|btn");
	btnSliderEdit->SetToolTip(_("Turn on edit mode for this slider."));
	sizer->Add(btnSliderEdit, 0, wxALIGN_CENTER_VERTICAL | wxALL);

	btnSliderProp = new wxBitmapButton();
	btnSliderProp->Hide();
	btnSliderProp->Create(this, wxID_ANY, bmpSettings, wxDefaultPosition, FromDIP(wxSize(22, 22)), wxBU_AUTODRAW, wxDefaultValidator, name + "|btnSliderProp");
	btnSliderProp->SetToolTip(_("Display and edit the active slider's properties."));
	sizer->Add(btnSliderProp, 0, wxALIGN_CENTER_VERTICAL | wxALL);

	btnMinus = new wxButton();
	btnMinus->Hide();
	btnMinus->Create(this, wxID_ANY, "-", wxDefaultPosition, FromDIP(wxSize(18, 18)), 0, wxDefaultValidator, name + "|btnMinus");
	btnMinus->SetToolTip(_("Weaken slider data by 1%."));
	btnMinus->SetForegroundColour(wxTransparentColour);
	sizer->Add(btnMinus, 0, wxALIGN_CENTER_VERTICAL | wxALL);

	btnPlus = new wxButton();
	btnPlus->Hide();
	btnPlus->Create(this, wxID_ANY, "+", wxDefaultPosition, FromDIP(wxSize(18, 18)), 0, wxDefaultValidator, name + "|btnPlus");
	btnPlus->SetToolTip(_("Strengthen slider data by 1%."));
	btnPlus->SetForegroundColour(wxTransparentColour);
	sizer->Add(btnPlus, 0, wxALIGN_CENTER_VERTICAL | wxALL);
    // Shared by the pooled rows. Keep a light outline for dark themes.
    static const auto wand = wxBitmapBundle::FromSVG(R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16" viewBox="0 0 16 16">
        <path d="M1 13L10 4L12 6L3 15Z" fill="#3d3d3d" stroke="#ffffff" stroke-width="1"/>
        <path d="M8 6L10 4L12 6L10 8Z" fill="#6de3ff"/>
        <path d="M5 0L6 3L9 4L6 5L5 8L4 5L1 4L4 3Z M13 0L14 2L16 3L14 4L13 6L12 4L10 3L12 2Z M13 8L14 10L16 11L14 12L13 14L12 12L10 11L12 10Z" fill="#ffca45" stroke="#654815" stroke-width=".5"/>
    </svg>)svg", wxSize(16, 16));
    btnTransfer = new wxBitmapButton();
    btnTransfer->Hide();
    btnTransfer->Create(this, wxID_ANY, wand, wxDefaultPosition, FromDIP(wxSize(22, 22)), wxBU_AUTODRAW, wxDefaultValidator, name + "|btnTransfer");
    btnTransfer->SetToolTip(_("Slider Transfer: copy movement from a reference or master shape."));
    sizer->Add(btnTransfer, 0, wxALIGN_CENTER_VERTICAL);


	sliderCheck = new wxCheckBox();
	sliderCheck->Create(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator, name + "|check");
	sliderCheck->SetForegroundColour(wxColour(255, 255, 255));
	sizer->Add(sliderCheck, 0, wxALIGN_CENTER_VERTICAL | wxALL, 5);

	sliderName = new wxStaticText();
	sliderName->Create(this, wxID_ANY, name, wxDefaultPosition, wxDefaultSize, 0, name + "|lbl");
	sliderName->SetForegroundColour(wxColour(255, 255, 255));
	sizer->Add(sliderName, 0, wxALIGN_CENTER_VERTICAL | wxALL);

	slider = new wxSlider();
	slider->Create(this, wxID_ANY, 0, sliderMin, sliderMax, wxDefaultPosition, wxSize(-1, -1), wxSL_HORIZONTAL, wxDefaultValidator, name + "|slider");
	slider->SetMinSize(FromDIP(wxSize(-1, 20)));
	slider->SetMaxSize(FromDIP(wxSize(-1, 20)));

	sizer->Add(slider, 1, wxLEFT | wxRIGHT | wxEXPAND, 5);

	sliderReadout = new wxTextCtrl();
	sliderReadout->Create(this, wxID_ANY, "0%", wxDefaultPosition, FromDIP(wxSize(40, -1)), wxTE_RIGHT | wxTE_PROCESS_ENTER | wxSIMPLE_BORDER, wxDefaultValidator, name + "|readout");
	sliderReadout->SetMaxLength(0);
	sliderReadout->SetForegroundColour(wxColour(255, 255, 255));
	sliderReadout->SetBackgroundColour(wxColour(48, 48, 48));
	sliderReadout->SetMinSize(FromDIP(wxSize(40, 20)));
	sliderReadout->SetMaxSize(FromDIP(wxSize(40, 20)));

	sizer->Add(sliderReadout, 0, wxALIGN_CENTER_VERTICAL | wxALL, 2);

	SetSizer(sizer);
	sizer->Fit(this);

	isCreated = true;
	return true;
}


wxSliderPanel* wxSliderPanelPool::Push() {
	if (pool.size() < MaxPoolSize) {
		auto entry = new wxSliderPanel();
		pool.push_back(entry);
		return entry;
	}

	return nullptr;
}

void wxSliderPanelPool::CreatePool(size_t poolSize, wxWindow* parent, const wxBitmap& bmpEdit, const wxBitmap& bmpSettings) {
	if (poolSize > MaxPoolSize)
		poolSize = MaxPoolSize;

	pool.resize(poolSize, nullptr);

	for (auto& p : pool) {
		if (!p)
			p = new wxSliderPanel();

		if (!p->IsCreated())
			p->Create(parent, "sliderPoolDummy", 0, 100, bmpEdit, bmpSettings);
	}
}

wxSliderPanel* wxSliderPanelPool::Get(size_t index) {
	if (pool.size() > index)
		return pool[index];

	return nullptr;
}

size_t wxSliderPanelPool::FindIndex(wxSliderPanel* sliderPanel) {
	auto poolIt = std::find(pool.begin(), pool.end(), sliderPanel);
	if (poolIt == pool.end())
		return static_cast<size_t>(-1);

	return std::distance(pool.begin(), poolIt);
}

wxSliderPanel* wxSliderPanelPool::GetNext() {
	for (size_t i = 0; i < pool.size(); ++i) {
		wxSliderPanel* sliderPanel = pool[i];

		// Index of a slider panel that is invisible can be reused
		if (sliderPanel && !sliderPanel->IsShown())
			return sliderPanel;
	}

	return Push();
}

void wxSliderPanelPool::Clear() {
	for (auto& p : pool)
		p->Destroy();

	pool.clear();
}
