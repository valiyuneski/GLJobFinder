#pragma once
#include <wx/wx.h>
#include <wx/checklst.h>
#include <wx/display.h>
#include <wx/filedlg.h>
#include <wx/spinctrl.h>
#include <wx/utils.h>
#include <wx/webview.h>
#include <atomic>
#include <fstream>
#include <thread>
#include "Agent.h"
#include "Config.h"
#include "GlBanner.h"
#include "HtmlReport.h"

class MainFrame : public wxFrame {
public:
    static wxSize InitialSize() {
        wxSize size(1360, 860);
        const wxRect area = wxDisplay().GetClientArea();
        if (area.width > 0 && area.height > 0) {
            size.x = wxMin(size.x, area.width - 40);
            size.y = wxMin(size.y, area.height - 80);
        }
        return size;
    }

    MainFrame()
        : wxFrame(nullptr, wxID_ANY, "Job Agent", wxDefaultPosition, InitialSize(),
                  wxCAPTION | wxSYSTEM_MENU | wxMINIMIZE_BOX | wxMAXIMIZE_BOX |
                      wxCLOSE_BOX | wxRESIZE_BORDER | wxCLIP_CHILDREN) {
        sites_ = config::defaultSites();
        Build();
        Centre();
        RenderHtml();
    }
    ~MainFrame() override {
        cancel_ = true;
        if (worker_.joinable()) worker_.join();
    }

private:
    const wxColour BG{13, 16, 32}, PANEL{21, 26, 48}, FG{232, 234, 248}, MUTED{141, 149, 189}, FIELD{30, 36, 66};

    GlBanner* banner_;
    wxCheckListBox* siteList_;
    wxTextCtrl *must_, *exclude_, *plz_, *log_;
    wxTextCtrl *newName_, *newUrl_;
    wxButton* addSite_;
    wxSpinCtrl* km_;
    wxCheckBox *matchAll_, *verified_;
    wxButton *start_, *export_;
    wxGauge* gauge_;
    wxWebView* view_;

    std::vector<config::Site> sites_;
    std::vector<agent::Job> jobs_;
    std::thread worker_;
    std::atomic<bool> cancel_{false};
    bool running_ = false;

    wxTextCtrl* Field(wxWindow* p, const wxString& v) {
        auto* t = new wxTextCtrl(p, wxID_ANY, v);
        t->SetBackgroundColour(FIELD); t->SetForegroundColour(FG);
        return t;
    }

    // Dark background + light text for controls that would otherwise keep the
    // system (black) label colour.
    template <class W>
    W* Dark(W* w, const wxColour& bg, const wxColour& fg) {
        w->SetBackgroundColour(bg); w->SetForegroundColour(fg);
        return w;
    }

    void Build() {
        SetBackgroundColour(BG);
        auto* root = new wxBoxSizer(wxVERTICAL);
        banner_ = new GlBanner(this);
        root->Add(banner_, 0, wxEXPAND);

        auto* body = new wxBoxSizer(wxHORIZONTAL);
        auto* side = new wxPanel(this);
        side->SetBackgroundColour(PANEL); side->SetForegroundColour(FG);
        side->SetMinSize(wxSize(340, -1));
        auto* sv = new wxBoxSizer(wxVERTICAL);

        auto label = [&](const wxString& t) {
            auto* l = new wxStaticText(side, wxID_ANY, t);
            l->SetForegroundColour(MUTED);
            sv->Add(l, 0, wxLEFT | wxRIGHT | wxTOP, 12);
        };

        label("JOB SITES");
        siteList_ = new wxCheckListBox(side, wxID_ANY);
        siteList_->SetBackgroundColour(FIELD); siteList_->SetForegroundColour(FG);
        siteList_->SetMinSize(wxSize(-1, 340));
        for (size_t i = 0; i < sites_.size(); ++i) { siteList_->Append(sites_[i].name); siteList_->Check(unsigned(i), true); }
        sv->Add(siteList_, 1, wxEXPAND | wxALL, 12);

        label("ADD JOB SITE");
        newName_ = Field(side, "");
        newName_->SetHint("Name");
        newUrl_ = Field(side, "");
        newUrl_->SetHint("Search URL with {q} {plz} {km}");
        addSite_ = Dark(new wxButton(side, wxID_ANY, "+", wxDefaultPosition, wxSize(34, -1)), FIELD, FG);
        auto* addRow = new wxBoxSizer(wxHORIZONTAL);
        addRow->Add(newName_, 1, wxRIGHT, 6);
        addRow->Add(newUrl_, 2, wxRIGHT, 6);
        addRow->Add(addSite_, 0);
        sv->Add(addRow, 0, wxEXPAND | wxLEFT | wxRIGHT, 12);

        label("MANDATORY WORDS (comma separated)");
        must_ = Field(side, "Qt, C++, GUI");
        sv->Add(must_, 0, wxEXPAND | wxALL, 12);

        label("EXCLUDE WORDS");
        exclude_ = Field(side, "QML");
        sv->Add(exclude_, 0, wxEXPAND | wxALL, 12);

        label("POSTCODE / RADIUS (km)");
        auto* loc = new wxBoxSizer(wxHORIZONTAL);
        plz_ = Field(side, "86470");
        km_ = Dark(new wxSpinCtrl(side, wxID_ANY, "100", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 5, 300, 100), FIELD, FG);
        loc->Add(plz_, 1, wxRIGHT, 8); loc->Add(km_, 1);
        sv->Add(loc, 0, wxEXPAND | wxALL, 12);

        matchAll_ = Dark(new wxCheckBox(side, wxID_ANY, "All mandatory words must appear"), PANEL, FG);
        matchAll_->SetValue(true);
        verified_ = Dark(new wxCheckBox(side, wxID_ANY, "Only jobs found on company career page"), PANEL, FG);
        verified_->SetValue(true);
        sv->Add(matchAll_, 0, wxLEFT | wxRIGHT | wxTOP, 12);
        sv->Add(verified_, 0, wxLEFT | wxRIGHT | wxTOP, 12);

        start_ = Dark(new wxButton(side, wxID_ANY, "Start search"), FIELD, FG);
        export_ = Dark(new wxButton(side, wxID_ANY, "Export HTML..."), FIELD, FG);
        auto* btns = new wxBoxSizer(wxHORIZONTAL);
        btns->Add(start_, 2, wxRIGHT, 8); btns->Add(export_, 1);
        sv->Add(btns, 0, wxEXPAND | wxALL, 12);

        gauge_ = new wxGauge(side, wxID_ANY, 100);
        sv->Add(gauge_, 0, wxEXPAND | wxLEFT | wxRIGHT, 12);

        log_ = new wxTextCtrl(side, wxID_ANY, "", wxDefaultPosition, wxSize(-1, 64),
                              wxTE_MULTILINE | wxTE_READONLY | wxTE_DONTWRAP);
        log_->SetBackgroundColour(BG); log_->SetForegroundColour(MUTED);
        log_->SetFont(log_->GetFont().Scaled(0.8f));
        log_->SetMinSize(wxSize(-1, 64));
        sv->Add(log_, 0, wxEXPAND | wxALL, 8);
        side->SetSizer(sv);

        view_ = wxWebView::New(this, wxID_ANY);
        // clickable results: open job / company links in the system browser
        auto open = [](wxWebViewEvent& e) {
            wxString u = e.GetURL();
            if (u.StartsWith("http://") || u.StartsWith("https://")) { e.Veto(); wxLaunchDefaultBrowser(u); }
        };
        view_->Bind(wxEVT_WEBVIEW_NAVIGATING, open);
        view_->Bind(wxEVT_WEBVIEW_NEWWINDOW, open);

        body->Add(side, 0, wxEXPAND);
        body->Add(view_, 1, wxEXPAND);
        root->Add(body, 1, wxEXPAND);
        SetSizer(root);

        addSite_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { OnAddSite(); });
        // Keep the results header in step with the mandatory words.
        must_->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { RenderHtml(); });
        start_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { OnStart(); });
        export_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { OnExport(); });
    }

    void OnAddSite() {
        std::string name = txt::trim(std::string(newName_->GetValue().utf8_str()));
        std::string url  = txt::trim(std::string(newUrl_->GetValue().utf8_str()));
        if (name.empty() || url.empty()) {
            AppendLog("Add site: needs a name and a search URL.");
            return;
        }
        if (url.rfind("http", 0) != 0) url = "https://" + url;  // bare host is fine
        config::Site s;
        s.name = name; s.urlTemplate = url; s.host = txt::hostOf(url);
        if (s.host.empty()) { AppendLog("Add site: could not read the host from the URL."); return; }
        sites_.push_back(s);
        const int idx = int(sites_.size()) - 1;
        siteList_->Append(wxString::FromUTF8(name));
        siteList_->Check(unsigned(idx), true);
        siteList_->EnsureVisible(idx);
        siteList_->Refresh();
        newName_->Clear(); newUrl_->Clear();
        AppendLog("Added site " + name + " (" + s.host + ")" + (running_ ? " - used by the next search." : "."));
    }

    config::Settings Gather() {
        config::Settings st;
        st.sites = sites_;
        for (size_t i = 0; i < st.sites.size(); ++i) st.sites[i].enabled = siteList_->IsChecked(unsigned(i));
        st.must    = txt::splitList(std::string(must_->GetValue().utf8_str()));
        st.exclude = txt::splitList(std::string(exclude_->GetValue().utf8_str()));
        st.plz = std::string(plz_->GetValue().utf8_str());
        st.km = km_->GetValue();
        st.matchAll = matchAll_->GetValue();
        st.onlyVerified = verified_->GetValue();
        return st;
    }

    std::string CurrentHtml() {
        return report::build(jobs_, std::string(plz_->GetValue().utf8_str()), km_->GetValue(),
                             txt::splitList(std::string(must_->GetValue().utf8_str())));
    }
    void RenderHtml() { view_->SetPage(wxString::FromUTF8(CurrentHtml()), "about:blank"); }
    void AppendLog(const std::string& m) { log_->AppendText(wxString::FromUTF8(m) + "\n"); }

    void OnStart() {
        if (running_) { cancel_ = true; return; }
        if (worker_.joinable()) worker_.join();
        auto st = Gather();
        jobs_.clear(); RenderHtml(); log_->Clear(); gauge_->SetValue(0);
        running_ = true; cancel_ = false;
        start_->SetLabel("Stop"); banner_->SetBusy(true);

        worker_ = std::thread([this, st] {
            agent::Agent a;
            a.run(st, cancel_,
                  [this](const std::string& m) { CallAfter([this, m] { AppendLog(m); }); },
                  [this](int d, int t) { CallAfter([this, d, t] { gauge_->SetValue(t ? d * 100 / t : 100); }); },
                  [this](const agent::Job& j) { CallAfter([this, j] { jobs_.push_back(j); RenderHtml(); }); });
            CallAfter([this] { running_ = false; start_->SetLabel("Start search"); banner_->SetBusy(false); gauge_->SetValue(100); });
        });
    }

    void OnExport() {
        wxFileDialog dlg(this, "Save results", "", "jobs.html", "HTML (*.html)|*.html", wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
        if (dlg.ShowModal() != wxID_OK) return;
        std::ofstream(std::string(dlg.GetPath().utf8_str()), std::ios::binary) << CurrentHtml();
    }
};
