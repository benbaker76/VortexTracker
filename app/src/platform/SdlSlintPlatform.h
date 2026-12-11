// Slint inside an SDL3 window with an OpenGL context.
//
// Slint draws with its software renderer into an RGB buffer; only the
// regions it reports as changed are uploaded to a GL texture, so a still UI
// costs nothing. The texture is drawn over the whole window, and wherever it
// holds the KEY colour the GL scene drawn beneath it shows through instead:
// that is how the pattern editor, drawn with OpenGL, sits in a hole in the
// Slint layout while Slint's menus and popups still draw over it.
//
// Slint's software renderer writes opaque RGB (it has no alpha), so a colour
// key rather than blending is what's available. The key is one step of blue
// away from the pattern editor's ground, so the antialiased edge of a popup
// over the editor blends towards a colour that is practically the ground
// anyway, and no fringe shows.
//
// One window. Dialogs are Slint components shown inside it, which is also
// what the web build (one canvas) needs.
#pragma once

#include "gfx/Gl.h"

#include <slint-platform.h>

#include <SDL3/SDL.h>

#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace platform {

class SdlWindowAdapter;

class SdlSlintPlatform : public slint::platform::Platform {
public:
    explicit SdlSlintPlatform(SDL_Window* window);

    std::unique_ptr<slint::platform::WindowAdapter> create_window_adapter() override;
    void set_clipboard_text(const slint::SharedString& text, Clipboard clipboard) override;
    std::optional<slint::SharedString> clipboard_text(Clipboard clipboard) override;
    void run_event_loop() override;
    void quit_event_loop() override;
    void run_in_event_loop(Task task) override;

    // The adapter Slint created for the window (null before the first
    // component is made).
    SdlWindowAdapter* Adapter() const { return adapter_; }

    // Runs what other threads posted with slint::invoke_from_event_loop.
    void RunPendingTasks();
    // Translates one SDL event for Slint. false: not Slint's (the caller may
    // use it).
    bool HandleEvent(const SDL_Event& event);
    bool QuitRequested() const { return quit_; }

    // The SDL event type that wakes the loop for posted tasks.
    Uint32 WakeEventType() const { return wakeEvent_; }

private:
    friend class SdlWindowAdapter;
    SDL_Window* window_;
    SdlWindowAdapter* adapter_ = nullptr;
    std::mutex tasksMutex_;
    std::deque<Task> tasks_;
    Uint32 wakeEvent_;
    bool quit_ = false;
};

class SdlWindowAdapter : public slint::platform::WindowAdapter {
public:
    explicit SdlWindowAdapter(SDL_Window* window);
    ~SdlWindowAdapter() override;

    slint::platform::AbstractRenderer& renderer() override { return renderer_; }
    slint::PhysicalSize size() override;
    void set_visible(bool visible) override;
    void request_redraw() override { needsRedraw_ = true; }
    void set_size(slint::PhysicalSize size) override;
    void update_window_properties(const WindowProperties& props) override;

    // Re-reads the window's size and scale and tells Slint.
    void SyncGeometry();
    float ScaleFactor() const { return scale_; }

    // Lets Slint render what changed and uploads it. Call with the GL
    // context current, once per frame. true if anything changed.
    bool RenderIfNeeded();
    // Draws the Slint layer over the framebuffer, keyed (see the top).
    void Composite(int framebufferW, int framebufferH);
    bool NeedsRedraw() const { return needsRedraw_ || window().has_active_animations(); }

    // The key colour, as 0xRRGGBB; whatever Slint paints in it is a hole.
    void SetKeyColor(uint32_t rgb) { keyColor_ = rgb; }
    uint32_t KeyColor() const { return keyColor_; }

private:
    bool initGl();
    SDL_Window* window_;
    slint::platform::SoftwareRenderer renderer_;
    std::vector<slint::Rgb8Pixel> pixels_;
    int width_ = 0, height_ = 0;  // physical pixels
    float scale_ = 1.0f;
    bool needsRedraw_ = true;
    bool fullUpload_ = true;
    uint32_t keyColor_ = 0x010102;
    GLuint texture_ = 0, program_ = 0, vao_ = 0;
    GLint uKey_ = -1, uSlint_ = -1;
    int texW_ = 0, texH_ = 0;
};

} // namespace platform
