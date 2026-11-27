#pragma once
#include <wx/glcanvas.h>
#include <wx/timer.h>
#include <cmath>
#include <memory>
#include <random>
#include <vector>

// Animated OpenGL header: gradient + drifting particle network.
// Faster with a scanning beam while the agent is working.
class GlBanner : public wxGLCanvas {
public:
    explicit GlBanner(wxWindow* parent)
        : wxGLCanvas(parent, Attribs(), wxID_ANY, wxDefaultPosition, wxSize(-1, 96), wxFULL_REPAINT_ON_RESIZE),
          timer_(this) {
        std::mt19937 rng(7);
        std::uniform_real_distribution<float> u(0.f, 1.f), v(-1.f, 1.f);
        for (int i = 0; i < 70; ++i) pts_.push_back({u(rng), u(rng), v(rng) * .03f, v(rng) * .06f});
        SetMinSize(wxSize(-1, 96));
        Bind(wxEVT_PAINT, &GlBanner::OnPaint, this);
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Tick(); }, timer_.GetId());
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        timer_.Start(16);
    }
    void SetBusy(bool b) { busy_ = b; }

private:
    struct P { float x, y, vx, vy; };
    std::unique_ptr<wxGLContext> ctx_;
    wxTimer timer_;
    std::vector<P> pts_;
    float t_ = 0;
    bool busy_ = false;

    static wxGLAttributes Attribs() {
        wxGLAttributes a;
        a.PlatformDefaults().RGBA().DoubleBuffer().Depth(16).EndList();
        return a;
    }

    void Tick() {
        float dt = 0.016f * (busy_ ? 3.f : 1.f);
        t_ += dt;
        for (auto& p : pts_) {
            p.x += p.vx * dt; p.y += p.vy * dt;
            if (p.x < 0) p.x += 1; if (p.x > 1) p.x -= 1;
            if (p.y < 0) p.y += 1; if (p.y > 1) p.y -= 1;
        }
        Refresh(false);
    }

    void OnPaint(wxPaintEvent&) {
        wxPaintDC dc(this);
        if (!ctx_) ctx_ = std::make_unique<wxGLContext>(this);
        SetCurrent(*ctx_);
        const double sc = GetContentScaleFactor();
        const float w = float(GetClientSize().x * sc), h = float(GetClientSize().y * sc);
        if (w < 2 || h < 2) return;

        glViewport(0, 0, int(w), int(h));
        glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, w, h, 0, -1, 1);
        glMatrixMode(GL_MODELVIEW);  glLoadIdentity();
        glDisable(GL_BLEND);

        float a = 0.5f + 0.5f * std::sin(t_ * 0.4f);
        glBegin(GL_QUADS);
        glColor3f(0.05f, 0.06f + 0.03f * a, 0.16f + 0.10f * a); glVertex2f(0, 0);
        glColor3f(0.24f + 0.10f * a, 0.14f, 0.55f);             glVertex2f(w, 0);
        glColor3f(0.04f, 0.26f + 0.10f * (1 - a), 0.50f);       glVertex2f(w, h);
        glColor3f(0.07f, 0.07f, 0.20f);                         glVertex2f(0, h);
        glEnd();

        glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        glEnable(GL_LINE_SMOOTH); glEnable(GL_POINT_SMOOTH);

        const float reach = 130.f * float(sc);
        glLineWidth(float(sc));
        glBegin(GL_LINES);
        for (size_t i = 0; i < pts_.size(); ++i)
            for (size_t j = i + 1; j < pts_.size(); ++j) {
                float dx = (pts_[i].x - pts_[j].x) * w, dy = (pts_[i].y - pts_[j].y) * h;
                float d = std::sqrt(dx * dx + dy * dy);
                if (d < reach) {
                    glColor4f(0.6f, 0.75f, 1.f, (1.f - d / reach) * 0.35f);
                    glVertex2f(pts_[i].x * w, pts_[i].y * h); glVertex2f(pts_[j].x * w, pts_[j].y * h);
                }
            }
        glEnd();

        glPointSize(4.f * float(sc));
        glBegin(GL_POINTS);
        for (auto& p : pts_) { glColor4f(0.8f, 0.9f, 1.f, 0.9f); glVertex2f(p.x * w, p.y * h); }
        glEnd();

        if (busy_) {   // scanning beam
            float bw = 220.f * float(sc), x = std::fmod(t_ * 120.f * float(sc), w + 2 * bw) - bw;
            glBegin(GL_QUADS);
            glColor4f(0.5f, 0.8f, 1.f, 0.f);   glVertex2f(x, 0);        glVertex2f(x, h);
            glColor4f(0.5f, 0.8f, 1.f, 0.35f); glVertex2f(x + bw / 2, h); glVertex2f(x + bw / 2, 0);
            glColor4f(0.5f, 0.8f, 1.f, 0.35f); glVertex2f(x + bw / 2, 0); glVertex2f(x + bw / 2, h);
            glColor4f(0.5f, 0.8f, 1.f, 0.f);   glVertex2f(x + bw, h);   glVertex2f(x + bw, 0);
            glEnd();
        }
        glFlush();
        SwapBuffers();
    }
};
