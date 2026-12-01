#include "polymer-app-base/glfw-app.hpp"

#include "polymer-core/util/util.hpp"
#include "polymer-core/util/timestamp.hpp"
#include "polymer-core/math/math-spatial.hpp"
#include "polymer-gfx-gl/gl-api.hpp"
#include "polymer-gfx-gl/gl-debug.hpp"

#include "stb/stb_image_write.h"

using namespace polymer;

// The main window's back buffer as an RGB PNG at framebuffer size. Read before the swap (after it the back
// buffer is undefined); a multisampled default framebuffer resolves on read.
inline void write_back_buffer_png(GLFWwindow * window, const std::string & path)
{
    glfwMakeContextCurrent(window);   // on_draw may leave a secondary window's context current (editor tool windows)
    int width = 0, height = 0;
    glfwGetFramebufferSize(window, &width, &height);
    if (width <= 0 || height <= 0) throw std::runtime_error("[capture] framebuffer is " + std::to_string(width) + "x" + std::to_string(height));
    GLint previous_read = 0, previous_pack = 0, previous_alignment = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous_read);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &previous_pack);
    glGetIntegerv(GL_PACK_ALIGNMENT, &previous_alignment);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glNamedFramebufferReadBuffer(0, GL_BACK);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    std::vector<uint8_t> pixels(size_t(width) * size_t(height) * 3);
    glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());   // RGB: default-framebuffer alpha means nothing
    glPixelStorei(GL_PACK_ALIGNMENT, previous_alignment);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, previous_pack);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, previous_read);
    const size_t row = size_t(width) * 3;
    std::vector<uint8_t> flipped(pixels.size());
    for (int y = 0; y < height; ++y) memcpy(flipped.data() + y * row, pixels.data() + (height - 1 - y) * row, row);
    if (!stbi_write_png(path.c_str(), width, height, 3, flipped.data(), int(row))) throw std::runtime_error("[capture] could not write " + path);
    printf("[capture] %s %dx%d\n", path.c_str(), width, height);
    fflush(stdout);
}

static app_input_event generate_input_event(GLFWwindow * window, app_input_event::Type type, const float2 & cursor, int action)
{
    app_input_event e;
    e.window = window;
    e.type = type;
    e.cursor = cursor;
    e.action = action;
    e.mods = 0;

    glfwGetWindowSize(window, &e.windowSize.x, &e.windowSize.y);

    if (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) | glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT)) e.mods |= GLFW_MOD_SHIFT;
    if (glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) | glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL)) e.mods |= GLFW_MOD_CONTROL;
    if (glfwGetKey(window, GLFW_KEY_LEFT_ALT) | glfwGetKey(window, GLFW_KEY_RIGHT_ALT)) e.mods |= GLFW_MOD_ALT;
    if (glfwGetKey(window, GLFW_KEY_LEFT_SUPER) | glfwGetKey(window, GLFW_KEY_RIGHT_SUPER)) e.mods |= GLFW_MOD_SUPER;

    return e;
}

float2 get_cursor_position(GLFWwindow * win)
{
    double xpos, ypos;
    glfwGetCursorPos(win, &xpos, &ypos);
    return { (float)xpos, (float)ypos };
}

////////////////////
//   gl_context   //
////////////////////

gl_context::gl_context()
{
    if (!glfwInit()) throw std::runtime_error("could not initialize glfw...");

    glfwWindowHint(GLFW_VISIBLE, 0);
    hidden_window = glfwCreateWindow(1, 1, "hidden-window", nullptr, nullptr);
    if (!hidden_window) throw std::runtime_error("glfwCreateWindow(...) failed");
    glfwMakeContextCurrent(hidden_window);

    if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(glfwGetProcAddress))) throw std::runtime_error("gladLoadGLLoader(...) failed");

    POLYMER_INFO("GL_VERSION     = " << (char *)glGetString(GL_VERSION));
    POLYMER_INFO("GL_SHADING_VER = " << (char *)glGetString(GL_SHADING_LANGUAGE_VERSION));
    POLYMER_INFO("GL_VENDOR      = " << (char *)glGetString(GL_VENDOR));
    POLYMER_INFO("GL_RENDERER    = " << (char *)glGetString(GL_RENDERER));
    POLYMER_INFO("GLFW_VERSION   = " << glfwGetVersionString());

    std::vector<std::pair<std::string, bool>> extensions{
        { "GL_EXT_direct_state_access", false },
        { "GL_KHR_debug", false },
        { "GL_EXT_blend_equation_separate", false },
    };
    has_gl_extension(extensions);

    std::ostringstream ss;
    ss << "Unsupported extensions: ";

    bool anyUnsupported = false;
    for (auto & e : extensions)
    {
        if (!e.second)
        {
            ss << ' ' << e.first;
            anyUnsupported = true;
        }
    }
    if (anyUnsupported) { throw std::runtime_error(ss.str()); }
}

gl_context::~gl_context()
{
    if (hidden_window) glfwDestroyWindow(hidden_window);
    glfwTerminate();
}

/////////////////////
//   glfw_window   //
/////////////////////

static glfw_window & get(GLFWwindow * window) { return *reinterpret_cast<glfw_window *>(glfwGetWindowUserPointer(window)); }

glfw_window::glfw_window(gl_context * context, int w, int h, const std::string title, int samples)
{
    gl_ctx = context;

    glfwWindowHint(GLFW_VISIBLE, 1);
    glfwWindowHint(GLFW_SAMPLES, samples);
    glfwWindowHint(GLFW_SRGB_CAPABLE, true);

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_FALSE);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

#ifdef _DEBUG
    const bool gl_debug = true;
#else
    const bool gl_debug = get_gl_debug_config().enabled;
#endif
    glfwWindowHint(GLFW_OPENGL_DEBUG_CONTEXT, gl_debug ? GL_TRUE : GL_FALSE);   // read at window creation; hints persist, so set both ways

    glfwSetErrorCallback([](int err, const char* desc) {
        printf("glfw error - %i, desc: %s\n", err, desc);
    });

    window = glfwCreateWindow(w, h, title.c_str(), nullptr, gl_ctx->hidden_window);
    if (!window) throw std::runtime_error("failed to open glfw window: " + title);

    glfwMakeContextCurrent(window);

    if (gl_debug) install_gl_debug_output();

    glfwSetWindowUserPointer(window, this);
    glfwSetWindowFocusCallback(window, [](GLFWwindow * window, int focused) { get(window).on_window_focus(!!focused); });
    glfwSetWindowSizeCallback(window, [](GLFWwindow * window, int width, int height) {get(window).on_window_resize({ width, height }); });
    glfwSetCharCallback(window, [](GLFWwindow * window, unsigned int codepoint) { get(window).consume_character(codepoint);  });
    glfwSetKeyCallback(window, [](GLFWwindow * window, int key, int, int action, int) { get(window).consume_key(key, action); });
    glfwSetMouseButtonCallback(window, [](GLFWwindow * window, int button, int action, int) { get(window).consume_mousebtn(button, action);  });
    glfwSetCursorPosCallback(window, [](GLFWwindow * window, double xpos, double ypos) { get(window).consume_cursor(xpos, ypos); });
    glfwSetScrollCallback(window, [](GLFWwindow * window, double deltaX, double deltaY) { get(window).consume_scroll(deltaX, deltaY); });
    glfwSetDropCallback(window, [](GLFWwindow * window, int count, const char * names[]) { get(window).on_drop({ names, names + count }); });
    glfwSetWindowCloseCallback(window, [](GLFWwindow * window)
    {
        if (get_app_harness_config().frames > 0) { printf("[capture] window closed by user\n"); fflush(stdout); }   // only a user close calls this
        get(window).on_window_close();
    });
}

glfw_window::~glfw_window()
{
    if (window) glfwDestroyWindow(window);
}

void glfw_window::preprocess_input(app_input_event & event)
{
    if (get_app_harness_config().frames > 0) return;   // the window opens under the cursor: a capture never sees input

    if (event.type == app_input_event::MOUSE)
    {
        if (event.is_down()) drag_count++;
        
        if (event.is_up()) drag_count = 0;
    }

    if (event.type == app_input_event::CURSOR)
    {
        if (drag_count >= 1) drag_count++;
    }

    event.drag = drag_count > 1 ? true : false;

    on_input(event);
}

void glfw_window::consume_character(uint32_t codepoint)
{
    auto e = generate_input_event(window, app_input_event::CHAR, get_cursor_position(window), 0);
    e.value[0] = codepoint;
    preprocess_input(e);
}

void glfw_window::consume_key(int key, int action)
{
    auto e = generate_input_event(window, app_input_event::KEY, get_cursor_position(window), action);
    e.value[0] = key;
    preprocess_input(e);
}

void glfw_window::consume_mousebtn(int button, int action)
{
    auto e = generate_input_event(window, app_input_event::MOUSE, get_cursor_position(window), action);
    e.value[0] = button;
    preprocess_input(e);
}

void glfw_window::consume_cursor(double xpos, double ypos)
{
    auto e = generate_input_event(window, app_input_event::CURSOR, { (float)xpos, (float)ypos }, 0);
    preprocess_input(e);
}

void glfw_window::consume_scroll(double deltaX, double deltaY)
{
    auto e = generate_input_event(window, app_input_event::SCROLL, get_cursor_position(window), 0);
    e.value[0] = static_cast<int>(deltaX);
    e.value[1] = static_cast<int>(deltaY);
    preprocess_input(e);
}

int glfw_window::get_mods() const
{
    int mods = 0;
    if (glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) || glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL)) mods |= GLFW_MOD_CONTROL;
    if (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) || glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT)) mods |= GLFW_MOD_SHIFT;
    if (glfwGetKey(window, GLFW_KEY_LEFT_ALT) || glfwGetKey(window, GLFW_KEY_RIGHT_ALT)) mods |= GLFW_MOD_ALT;
    return mods;
}

/////////////////////
//   polymer_app   //
/////////////////////

/// @fixme - theoretically gl_context is leaky
polymer_app::polymer_app(int w, int h, const std::string title, int samples) : glfw_window(new gl_context(), w, h, title, samples) {}
polymer_app::~polymer_app() {}

void polymer_app::request_screenshot(const std::string & filename)
{
    screenshotPath = filename;
}

void polymer::parse_app_args(int argc, char * argv[])
{
    app_harness_config & harness = get_app_harness_config();
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--gl-debug") get_gl_debug_config().enabled = true;
        else if (arg == "--frames" && i + 1 < argc) harness.frames = uint32_t(std::stoul(argv[++i]));   // garbage throws: a non-zero exit
        else if (arg == "--capture" && i + 1 < argc) harness.capture_path = argv[++i];
    }
    if (!harness.capture_path.empty() && harness.frames == 0) harness.frames = 1;
}

void polymer_app::main_loop() 
{
    const app_harness_config harness = get_app_harness_config();
    uint32_t drawn_frames = 0;
    std::chrono::high_resolution_clock::time_point t0 = std::chrono::high_resolution_clock::now();
    
    while (!glfwWindowShouldClose(window)) 
    {
        glfwPollEvents();

        const std::chrono::high_resolution_clock::time_point t1 = std::chrono::high_resolution_clock::now();
        const float timestep = std::chrono::duration<float>(t1 - t0).count();
        t0 = t1;
        
        elapsedFrames++;
        fpsTime += timestep;

        if (fpsTime > 0.5f)
        {
            fps = elapsedFrames / fpsTime;
            elapsedFrames = 0;
            fpsTime = 0;
        }

        // A capture depends on the frame count, not on wall time
        app_update_event e;
        e.elapsed_s = harness.frames > 0 ? drawn_frames / 60.0 : glfwGetTime();
        e.timestep_ms = harness.frames > 0 ? 1.0f / 60.0f : timestep;
        e.framesPerSecond = static_cast<float>(fps);
        e.elapsedFrames = elapsedFrames;

        on_update(e);
        on_draw();
        ++drawn_frames;

        if (drawn_frames == harness.frames && !harness.capture_path.empty()) write_back_buffer_png(window, harness.capture_path);
        if (!screenshotPath.empty())
        {
            try { write_back_buffer_png(window, screenshotPath + "-" + make_timestamp() + ".png"); }
            catch (const std::exception & e) { printf("%s\n", e.what()); fflush(stdout); }   // an interactive screenshot never ends the session
            screenshotPath.clear();
        }

        glfwSwapBuffers(window);
        if (harness.frames > 0 && drawn_frames == harness.frames) glfwSetWindowShouldClose(window, 1);
    }

    if (drawn_frames < harness.frames) throw std::runtime_error("[capture] the window closed after " + std::to_string(drawn_frames) + " of " + std::to_string(harness.frames) + " frames");
}

void polymer_app::exit()
{
    glfwMakeContextCurrent(window);
    glfwSetWindowShouldClose(window, 1);
}

// DEAD CODE (cleanup required): never called. IMPLEMENT_MAIN calls polymer::Main, the other apps define ::main,
// and the unqualified main(argc, argv) below would call itself.
namespace polymer
{
    int main(int argc, char * argv[]) 
    {
        int returnCode = EXIT_FAILURE;
        try { returnCode = main(argc, argv); }
        catch (const std::exception & e) { POLYMER_ERROR("[Fatal] Caught exception: \n" << e.what()); }
        return returnCode;
    }
}

int get_current_monitor(GLFWwindow * window)
{
    int numberOfMonitors;
    GLFWmonitor** monitors = glfwGetMonitors(&numberOfMonitors);
    
    int xW, yW;
    glfwGetWindowPos(window, &xW, &yW);
    
    for (int iC = 0; iC < numberOfMonitors; iC++)
    {
        int xM, yM;
        glfwGetMonitorPos(monitors[iC], &xM, &yM);
        const GLFWvidmode * desktopMode = glfwGetVideoMode(monitors[iC]);
        aabb_2d monitorRect {(float) xM, (float) yM, (float)xM + desktopMode->width, (float)yM + desktopMode->height};
        if (monitorRect.contains((float) xW, (float) yW))
            return iC;
    }
    return 0;
}

int2 get_screen_size(GLFWwindow * window)
{
    int numMonitors;
    GLFWmonitor** monitors = glfwGetMonitors(&numMonitors);
    if (numMonitors > 0)
    {
        int currentMonitor = get_current_monitor(window);
        const GLFWvidmode * desktopMode = glfwGetVideoMode(monitors[currentMonitor]);
        if (desktopMode)
            return {desktopMode->width, desktopMode->height};
        else
            return {0, 0};
    }
    return {0, 0};
}

#if defined (POLYMER_PLATFORM_WINDOWS)

#undef APIENTRY
#define GLFW_EXPOSE_NATIVE_WIN32
#define GLFW_EXPOSE_NATIVE_WGL
#include <GLFW/glfw3native.h>
#include <shellapi.h>

void polymer_app::enter_fullscreen(GLFWwindow * window, int2 & windowedSize, int2 & windowedPos)
{
    glfwGetWindowSize(window, &windowedSize.x, &windowedSize.y);
    glfwGetWindowPos(window, &windowedPos.x, &windowedPos.y);

    HWND hwnd = glfwGetWin32Window(window);
    SetWindowLong(hwnd, GWL_EXSTYLE, 0);
    SetWindowLong(hwnd, GWL_STYLE, WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS);
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);

    int32_t newScreenWidth = get_screen_size(window).x;
    int32_t newScreenHeight = get_screen_size(window).y;

    int monitorCount;
    GLFWmonitor** monitors = glfwGetMonitors(&monitorCount);
    int currentMonitor = get_current_monitor(window);
    int xpos, ypos;
    glfwGetMonitorPos(monitors[currentMonitor], &xpos, &ypos);

    SetWindowPos(hwnd, HWND_TOPMOST, xpos, ypos, (int) newScreenWidth, (int) newScreenHeight, SWP_SHOWWINDOW);
}

void polymer_app::exit_fullscreen(GLFWwindow * window, const int2 & windowedSize, const int2 & windowedPos)
{
    HWND hwnd = glfwGetWin32Window(window);
    DWORD EX_STYLE = WS_EX_OVERLAPPEDWINDOW;
    DWORD STYLE = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_CLIPCHILDREN | WS_CLIPSIBLINGS | WS_SIZEBOX;
        
    ChangeDisplaySettings(0, 0);
    SetWindowLong(hwnd, GWL_EXSTYLE, EX_STYLE);
    SetWindowLong(hwnd, GWL_STYLE, STYLE);
    SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);

    // glfw/os bug: window shrinks by 4 pixels in x and y
    glfwSetWindowPos(window, windowedPos.x - 2, windowedPos.y - 2);
    glfwSetWindowSize(window, windowedSize.x + 4, windowedSize.y + 4);
}

#endif // end platform specific