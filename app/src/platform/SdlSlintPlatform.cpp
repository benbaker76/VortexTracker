#include "platform/SdlSlintPlatform.h"

#include <cstring>
#include <string>
#include <string_view>

namespace platform {

namespace kc = slint::platform::key_codes;

namespace {

slint::SharedString Key(std::u8string_view code)
{
    return slint::SharedString(std::string_view(reinterpret_cast<const char*>(code.data()), code.size()));
}

// The keys that have no text of their own, in Slint's spelling.
std::optional<slint::SharedString> SpecialKey(SDL_Keycode key)
{
    switch (key) {
    case SDLK_BACKSPACE: return Key(kc::Backspace);
    case SDLK_TAB: return Key(kc::Tab);
    case SDLK_RETURN:
    case SDLK_KP_ENTER: return Key(kc::Return);
    case SDLK_ESCAPE: return Key(kc::Escape);
    case SDLK_DELETE: return Key(kc::Delete);
    case SDLK_LSHIFT: return Key(kc::Shift);
    case SDLK_RSHIFT: return Key(kc::ShiftR);
    case SDLK_LCTRL: return Key(kc::Control);
    case SDLK_RCTRL: return Key(kc::ControlR);
    case SDLK_LALT: return Key(kc::Alt);
    case SDLK_RALT: return Key(kc::AltGr);
    case SDLK_LGUI: return Key(kc::Meta);
    case SDLK_RGUI: return Key(kc::MetaR);
    case SDLK_CAPSLOCK: return Key(kc::CapsLock);
    case SDLK_UP: return Key(kc::UpArrow);
    case SDLK_DOWN: return Key(kc::DownArrow);
    case SDLK_LEFT: return Key(kc::LeftArrow);
    case SDLK_RIGHT: return Key(kc::RightArrow);
    case SDLK_INSERT: return Key(kc::Insert);
    case SDLK_HOME: return Key(kc::Home);
    case SDLK_END: return Key(kc::End);
    case SDLK_PAGEUP: return Key(kc::PageUp);
    case SDLK_PAGEDOWN: return Key(kc::PageDown);
    case SDLK_F1: return Key(kc::F1);
    case SDLK_F2: return Key(kc::F2);
    case SDLK_F3: return Key(kc::F3);
    case SDLK_F4: return Key(kc::F4);
    case SDLK_F5: return Key(kc::F5);
    case SDLK_F6: return Key(kc::F6);
    case SDLK_F7: return Key(kc::F7);
    case SDLK_F8: return Key(kc::F8);
    case SDLK_F9: return Key(kc::F9);
    case SDLK_F10: return Key(kc::F10);
    case SDLK_F11: return Key(kc::F11);
    case SDLK_F12: return Key(kc::F12);
    default: return std::nullopt;
    }
}

// What a printable key types, unshifted: for shortcuts (Ctrl+C) and for the
// key releases the pattern editor's keyboard piano needs. SDL's keycode for
// a printable key is its character in the current layout.
std::optional<slint::SharedString> PrintableKey(SDL_Keycode key)
{
    if (key >= 0x20 && key < 0x7F) {
        char c = static_cast<char>(key);
        return slint::SharedString(std::string_view(&c, 1));
    }
    if (key >= SDLK_KP_0 && key <= SDLK_KP_9) {
        char c = static_cast<char>('0' + (key == SDLK_KP_0 ? 0 : key - SDLK_KP_1 + 1));
        return slint::SharedString(std::string_view(&c, 1));
    }
    return std::nullopt;
}

const char* CompositeVertex = R"(
out vec2 v_uv;
void main() {
    // one triangle over the whole viewport, no buffers
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    // the texture's first row is the window's top
    v_uv = vec2(p.x, 1.0 - p.y);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

// Nearest sampling at one texel a pixel, so the key compares exactly.
const char* CompositeFragment = R"(
in vec2 v_uv;
out vec4 o_color;
uniform sampler2D u_slint;
uniform vec3 u_key;
void main() {
    vec3 c = texture(u_slint, v_uv).rgb;
    if (all(lessThan(abs(c - u_key), vec3(0.5 / 255.0))))
        discard;
    o_color = vec4(c, 1.0);
}
)";

} // namespace

// ---------------------------------------------------------------------------

SdlSlintPlatform::SdlSlintPlatform(SDL_Window* window)
    : window_(window), wakeEvent_(SDL_RegisterEvents(1))
{
}

std::unique_ptr<slint::platform::WindowAdapter> SdlSlintPlatform::create_window_adapter()
{
    // One window: a second component gets the same SDL window, which Slint
    // would then fight over. Dialogs are in-window components instead.
    auto adapter = std::make_unique<SdlWindowAdapter>(window_);
    adapter_ = adapter.get();
    return adapter;
}

void SdlSlintPlatform::set_clipboard_text(const slint::SharedString& text, Clipboard clipboard)
{
    if (clipboard == Clipboard::DefaultClipboard)
        SDL_SetClipboardText(text.data());
    else
        SDL_SetPrimarySelectionText(text.data());
}

std::optional<slint::SharedString> SdlSlintPlatform::clipboard_text(Clipboard clipboard)
{
    char* text = clipboard == Clipboard::DefaultClipboard ? SDL_GetClipboardText() : SDL_GetPrimarySelectionText();
    if (!text)
        return std::nullopt;
    slint::SharedString result(text);
    SDL_free(text);
    return result;
}

void SdlSlintPlatform::run_event_loop()
{
    // The app runs its own loop (main.cpp), which drives Slint; this is only
    // reached if something calls slint::run_event_loop(), e.g. a component's
    // run(). Nothing in the app does.
    SDL_Log("slint::run_event_loop is not used; the SDL loop in main drives Slint");
}

void SdlSlintPlatform::quit_event_loop()
{
    quit_ = true;
    SDL_Event e{};
    e.type = wakeEvent_;
    SDL_PushEvent(&e);
}

void SdlSlintPlatform::run_in_event_loop(Task task)
{
    {
        std::lock_guard lock(tasksMutex_);
        tasks_.push_back(std::move(task));
    }
    SDL_Event e{};
    e.type = wakeEvent_;
    SDL_PushEvent(&e);
}

void SdlSlintPlatform::RunPendingTasks()
{
    std::deque<Task> tasks;
    {
        std::lock_guard lock(tasksMutex_);
        tasks.swap(tasks_);
    }
    for (Task& t : tasks)
        std::move(t).run();
}

bool SdlSlintPlatform::HandleEvent(const SDL_Event& event)
{
    if (!adapter_)
        return false;
    slint::Window& w = adapter_->window();
    const float scale = adapter_->ScaleFactor();
    // SDL gives window coordinates in points; Slint wants logical pixels.
    // The two are the same unit unless the window is high-DPI with SDL's
    // pixel density differing from Slint's scale factor, which SyncGeometry
    // keeps equal.
    auto pos = [&](float x, float y) { return slint::LogicalPosition({x, y}); };
    (void)scale;

    switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION:
        w.dispatch_pointer_move_event(pos(event.motion.x, event.motion.y));
        return true;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        slint::PointerEventButton button = slint::PointerEventButton::Other;
        switch (event.button.button) {
        case SDL_BUTTON_LEFT: button = slint::PointerEventButton::Left; break;
        case SDL_BUTTON_RIGHT: button = slint::PointerEventButton::Right; break;
        case SDL_BUTTON_MIDDLE: button = slint::PointerEventButton::Middle; break;
        case SDL_BUTTON_X1: button = slint::PointerEventButton::Back; break;
        case SDL_BUTTON_X2: button = slint::PointerEventButton::Forward; break;
        }
        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
            w.dispatch_pointer_press_event(pos(event.button.x, event.button.y), button);
        else
            w.dispatch_pointer_release_event(pos(event.button.x, event.button.y), button);
        return true;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
        // a notch is about three lines of text
        constexpr float Notch = 40.0f;
        float dx = event.wheel.x * Notch, dy = event.wheel.y * Notch;
        if (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) {
            dx = -dx;
            dy = -dy;
        }
        w.dispatch_pointer_scroll_event(pos(event.wheel.mouse_x, event.wheel.mouse_y), dx, dy);
        return true;
    }
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        w.dispatch_pointer_exit_event();
        return true;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        const bool down = event.type == SDL_EVENT_KEY_DOWN;
        std::optional<slint::SharedString> text = SpecialKey(event.key.key);
        if (!text) {
            // A printable key types through SDL_EVENT_TEXT_INPUT, which knows
            // the layout and the dead keys. Only with a command modifier held
            // (no text comes then) is it sent from here, as a shortcut, and
            // its release always is, for the keyboard piano.
            const bool command = (event.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) != 0;
            if (down && !command)
                return true;
            text = PrintableKey(event.key.key);
            if (!text)
                return false;
        }
        if (down) {
            if (event.key.repeat)
                w.dispatch_key_press_repeat_event(*text);
            else
                w.dispatch_key_press_event(*text);
        } else {
            w.dispatch_key_release_event(*text);
        }
        return true;
    }
    case SDL_EVENT_TEXT_INPUT: {
        slint::SharedString text(event.text.text);
        w.dispatch_key_press_event(text);
        return true;
    }
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
        adapter_->SyncGeometry();
        return true;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        w.dispatch_window_active_changed_event(true);
        return true;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        w.dispatch_window_active_changed_event(false);
        return true;
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        w.dispatch_close_requested_event();
        return true;
    case SDL_EVENT_WINDOW_EXPOSED:
        adapter_->request_redraw();
        return true;
    default:
        return false;
    }
}

// ---------------------------------------------------------------------------

SdlWindowAdapter::SdlWindowAdapter(SDL_Window* window)
    : window_(window), renderer_(slint::platform::SoftwareRenderer::RepaintBufferType::ReusedBuffer)
{
}

SdlWindowAdapter::~SdlWindowAdapter()
{
    if (texture_)
        glDeleteTextures(1, &texture_);
    if (program_)
        glDeleteProgram(program_);
    if (vao_)
        glDeleteVertexArrays(1, &vao_);
}

slint::PhysicalSize SdlWindowAdapter::size()
{
    return slint::PhysicalSize({static_cast<uint32_t>(width_), static_cast<uint32_t>(height_)});
}

void SdlWindowAdapter::set_visible(bool visible)
{
    if (visible) {
        SDL_ShowWindow(window_);
        SyncGeometry();
    } else {
        SDL_HideWindow(window_);
    }
}

void SdlWindowAdapter::set_size(slint::PhysicalSize size)
{
#ifdef __EMSCRIPTEN__
    // the page sizes the canvas
    (void)size;
    SyncGeometry();
    return;
#endif
    SDL_SetWindowSize(window_, static_cast<int>(size.width / scale_), static_cast<int>(size.height / scale_));
    SyncGeometry();
}

void SdlWindowAdapter::update_window_properties(const WindowProperties& props)
{
    SDL_SetWindowTitle(window_, std::string(props.title()).c_str());
#ifndef __EMSCRIPTEN__  // the page sizes the canvas
    auto constraints = props.layout_constraints();
    if (constraints.min)
        SDL_SetWindowMinimumSize(window_, static_cast<int>(constraints.min->width),
                                 static_cast<int>(constraints.min->height));
#endif
    if (props.is_fullscreen() != ((SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) != 0))
        SDL_SetWindowFullscreen(window_, props.is_fullscreen());
}

void SdlWindowAdapter::SyncGeometry()
{
    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(window_, &pw, &ph);
    // Slint's logical pixel is SDL's window coordinate: pixels per point.
    float density = SDL_GetWindowPixelDensity(window_);
    if (density <= 0.0f)
        density = 1.0f;
    const bool scaleChanged = density != scale_;
    scale_ = density;
    if (scaleChanged)
        window().dispatch_scale_factor_change_event(scale_);
    if (pw != width_ || ph != height_ || scaleChanged) {
        width_ = pw;
        height_ = ph;
        pixels_.assign(static_cast<size_t>(width_) * height_, slint::Rgb8Pixel{0, 0, 0});
        fullUpload_ = true;
        window().dispatch_resize_event(slint::LogicalSize({width_ / scale_, height_ / scale_}));
    }
    needsRedraw_ = true;
}

bool SdlWindowAdapter::initGl()
{
    program_ = gl::MakeProgram(CompositeVertex, CompositeFragment);
    if (!program_)
        return false;
    uKey_ = glGetUniformLocation(program_, "u_key");
    uSlint_ = glGetUniformLocation(program_, "u_slint");
    glGenVertexArrays(1, &vao_);
    glGenTextures(1, &texture_);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return true;
}

bool SdlWindowAdapter::RenderIfNeeded()
{
    if (!program_ && !initGl())
        return false;
    if (width_ <= 0 || height_ <= 0)
        return false;
    slint::platform::update_timers_and_animations();
    if (!NeedsRedraw() && !fullUpload_)
        return false;
    needsRedraw_ = false;

    auto region = renderer_.render(std::span<slint::Rgb8Pixel>(pixels_), static_cast<size_t>(width_));

    glBindTexture(GL_TEXTURE_2D, texture_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (fullUpload_ || texW_ != width_ || texH_ != height_) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, width_, height_, 0, GL_RGB, GL_UNSIGNED_BYTE, pixels_.data());
        texW_ = width_;
        texH_ = height_;
        fullUpload_ = false;
        return true;
    }
    // Only the rows the dirty rectangles cover: GLES 3.0 has
    // GL_UNPACK_ROW_LENGTH, but uploading whole rows keeps this simple and
    // the rows are what costs, not their width.
    bool any = false;
    for (const auto& r : region.rectangles()) {
        int y0 = std::max(0, r.origin.y);
        int y1 = std::min(height_, r.origin.y + static_cast<int>(r.size.height));
        if (y1 <= y0)
            continue;
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, y0, width_, y1 - y0, GL_RGB, GL_UNSIGNED_BYTE,
                        pixels_.data() + static_cast<size_t>(y0) * width_);
        any = true;
    }
    return any;
}

void SdlWindowAdapter::Composite(int framebufferW, int framebufferH)
{
    if (!program_ || !texW_)
        return;
    glViewport(0, 0, framebufferW, framebufferH);
    glDisable(GL_BLEND);
    glUseProgram(program_);
    glUniform3f(uKey_, ((keyColor_ >> 16) & 0xFF) / 255.0f, ((keyColor_ >> 8) & 0xFF) / 255.0f,
                (keyColor_ & 0xFF) / 255.0f);
    glUniform1i(uSlint_, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
}

} // namespace platform
