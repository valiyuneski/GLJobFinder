#include <wx/wx.h>
#include "MainFrame.h"

class JobAgentApp : public wxApp {
public:
    bool OnInit() override {
        // Native macOS controls (checkbox, spin ctrl, buttons) paint their labels
        // with the system label colour. Keep them on dark so the text stays light.
#ifdef __WXOSX__
        SetAppearance(Appearance::Dark);
#endif
        (new MainFrame())->Show();
        return true;
    }
};
wxIMPLEMENT_APP(JobAgentApp);
