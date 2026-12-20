#include "backends/gl/gl_internal.h"

#include <cstring>
#include <string>
#include <vector>

#include "rhi_status_bridge.h"

#if defined(__linux__)
#include <dlfcn.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace rookie::rhi::gl {

thread_local GlFunctions* g_active_gl = nullptr;

namespace {
thread_local GlContext* t_current_context = nullptr;
}

struct GlContext::Platform {
#if defined(__linux__)
    EGLDisplay display{EGL_NO_DISPLAY};
    EGLContext context{EGL_NO_CONTEXT};
    EGLSurface surface{EGL_NO_SURFACE};
#elif defined(_WIN32)
    HWND hwnd{nullptr};
    HDC hdc{nullptr};
    HGLRC context{nullptr};
    HMODULE opengl32{nullptr};
#endif
};

namespace {

#if defined(_WIN32)
#ifndef WGL_CONTEXT_MAJOR_VERSION_ARB
#define WGL_CONTEXT_MAJOR_VERSION_ARB 0x2091
#define WGL_CONTEXT_MINOR_VERSION_ARB 0x2092
#define WGL_CONTEXT_PROFILE_MASK_ARB 0x9126
#define WGL_CONTEXT_CORE_PROFILE_BIT_ARB 0x00000001
#endif
using WglCreateContextAttribsProc = HGLRC(WINAPI*)(HDC, HGLRC, const int*);
#endif

base::Status gl_context_error(const std::string& what) {
    return make_status(RHI_ERR_BACKEND, "gl: " + what);
}

#if defined(_WIN32)
LRESULT CALLBACK hidden_window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}
#endif

}  // namespace

GlContext::GlContext() : platform_(std::make_unique<Platform>()) {}

GlContext::~GlContext() {
    if (!platform_) {
        return;
    }
#if defined(__linux__)
    if (platform_->display != EGL_NO_DISPLAY) {
        eglMakeCurrent(platform_->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (platform_->context != EGL_NO_CONTEXT) {
            eglDestroyContext(platform_->display, platform_->context);
        }
        if (platform_->surface != EGL_NO_SURFACE) {
            eglDestroySurface(platform_->display, platform_->surface);
        }
    }
#elif defined(_WIN32)
    if (platform_->context != nullptr) {
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(platform_->context);
    }
    if (platform_->hdc != nullptr && platform_->hwnd != nullptr) {
        ReleaseDC(platform_->hwnd, platform_->hdc);
    }
    if (platform_->hwnd != nullptr) {
        DestroyWindow(platform_->hwnd);
    }
    if (platform_->opengl32 != nullptr) {
        FreeLibrary(platform_->opengl32);
    }
#endif
    valid_ = false;
}

base::Status GlContext::init(bool /*debug*/) {
#if defined(__linux__)
    auto get_platform_display = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
        eglGetProcAddress("eglGetPlatformDisplayEXT"));
    if (get_platform_display != nullptr) {
        platform_->display = get_platform_display(EGL_PLATFORM_SURFACELESS_MESA,
                                                   EGL_DEFAULT_DISPLAY, nullptr);
    }
    if (platform_->display == EGL_NO_DISPLAY) {
        platform_->display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    }
    if (platform_->display == EGL_NO_DISPLAY) {
        return gl_context_error("eglGetDisplay failed");
    }
    EGLint egl_major = 0;
    EGLint egl_minor = 0;
    if (eglInitialize(platform_->display, &egl_major, &egl_minor) != EGL_TRUE) {
        return gl_context_error("eglInitialize failed");
    }
    if (eglBindAPI(EGL_OPENGL_API) != EGL_TRUE) {
        return gl_context_error("eglBindAPI(EGL_OPENGL_API) failed");
    }
    const EGLint config_attribs[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                                     EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
                                     EGL_RED_SIZE, 8,
                                     EGL_GREEN_SIZE, 8,
                                     EGL_BLUE_SIZE, 8,
                                     EGL_ALPHA_SIZE, 8,
                                     EGL_NONE};
    EGLConfig config = nullptr;
    EGLint config_count = 0;
    if (eglChooseConfig(platform_->display, config_attribs, &config, 1, &config_count) !=
            EGL_TRUE ||
        config_count == 0) {
        return gl_context_error("eglChooseConfig failed");
    }
    const EGLint context_attribs[] = {EGL_CONTEXT_MAJOR_VERSION,
                                      4,
                                      EGL_CONTEXT_MINOR_VERSION,
                                      5,
                                      EGL_CONTEXT_OPENGL_PROFILE_MASK,
                                      EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
                                      EGL_NONE};
    platform_->context = eglCreateContext(platform_->display, config, EGL_NO_CONTEXT,
                                          context_attribs);
    if (platform_->context == EGL_NO_CONTEXT) {
        return gl_context_error("eglCreateContext(OpenGL 4.5 core) failed");
    }
    const char* egl_extensions = eglQueryString(platform_->display, EGL_EXTENSIONS);
    const bool surfaceless =
        egl_extensions != nullptr &&
        std::strstr(egl_extensions, "EGL_KHR_surfaceless_context") != nullptr;
    if (surfaceless) {
        platform_->surface = EGL_NO_SURFACE;
    } else {
        const EGLint pbuffer_attribs[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
        platform_->surface = eglCreatePbufferSurface(platform_->display, config, pbuffer_attribs);
        if (platform_->surface == EGL_NO_SURFACE) {
            return gl_context_error("eglCreatePbufferSurface failed");
        }
    }
    if (eglMakeCurrent(platform_->display, platform_->surface, platform_->surface,
                       platform_->context) != EGL_TRUE) {
        return gl_context_error("eglMakeCurrent failed");
    }
    auto load_proc = [](const char* name) -> void* {
        void* proc = reinterpret_cast<void*>(eglGetProcAddress(name));
        if (proc == nullptr) {
            proc = dlsym(RTLD_DEFAULT, name);
        }
        return proc;
    };
#elif defined(_WIN32)
    platform_->opengl32 = LoadLibraryW(L"opengl32.dll");
    if (platform_->opengl32 == nullptr) {
        return gl_context_error("LoadLibrary(opengl32.dll) failed");
    }
    const wchar_t* class_name = L"RookieRhiGlHiddenWindow";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = hidden_window_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = class_name;
    if (RegisterClassExW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return gl_context_error("RegisterClassExW failed");
    }
    platform_->hwnd = CreateWindowExW(0, class_name, L"", WS_OVERLAPPEDWINDOW, 0, 0, 1, 1,
                                      nullptr, nullptr, wc.hInstance, nullptr);
    if (platform_->hwnd == nullptr) {
        return gl_context_error("CreateWindowExW failed");
    }
    platform_->hdc = GetDC(platform_->hwnd);
    if (platform_->hdc == nullptr) {
        return gl_context_error("GetDC failed");
    }
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;
    pfd.iLayerType = PFD_MAIN_PLANE;
    const int pixel_format = ChoosePixelFormat(platform_->hdc, &pfd);
    if (pixel_format == 0 || SetPixelFormat(platform_->hdc, pixel_format, &pfd) != TRUE) {
        return gl_context_error("SetPixelFormat failed");
    }
    HGLRC temp_context = wglCreateContext(platform_->hdc);
    if (temp_context == nullptr) {
        return gl_context_error("wglCreateContext(dummy) failed");
    }
    if (wglMakeCurrent(platform_->hdc, temp_context) != TRUE) {
        wglDeleteContext(temp_context);
        return gl_context_error("wglMakeCurrent(dummy) failed");
    }
    auto create_attribs = reinterpret_cast<WglCreateContextAttribsProc>(
        wglGetProcAddress("wglCreateContextAttribsARB"));
    if (create_attribs == nullptr) {
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(temp_context);
        return gl_context_error("wglCreateContextAttribsARB unavailable");
    }
    const int context_attribs[] = {WGL_CONTEXT_MAJOR_VERSION_ARB,
                                   4,
                                   WGL_CONTEXT_MINOR_VERSION_ARB,
                                   5,
                                   WGL_CONTEXT_PROFILE_MASK_ARB,
                                   WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
                                   0};
    platform_->context = create_attribs(platform_->hdc, nullptr, context_attribs);
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(temp_context);
    if (platform_->context == nullptr) {
        return gl_context_error("wglCreateContextAttribsARB(OpenGL 4.5 core) failed");
    }
    if (wglMakeCurrent(platform_->hdc, platform_->context) != TRUE) {
        return gl_context_error("wglMakeCurrent failed");
    }
    auto load_proc = [this](const char* name) -> void* {
        PROC proc = wglGetProcAddress(name);
        if (proc == nullptr && platform_->opengl32 != nullptr) {
            proc = GetProcAddress(platform_->opengl32, name);
        }
        void* out = nullptr;
        static_assert(sizeof(out) == sizeof(proc));
        std::memcpy(&out, &proc, sizeof(out));
        return out;
    };
#else
    return make_status(RHI_ERR_UNSUPPORTED, "gl: backend is only implemented on Linux/Windows");
#endif

    bool missing = false;
    std::string missing_name;
#define RHI_GL_LOAD_ONE(type, name)                                                                \
    {                                                                                              \
        const char* fn_name = #name;                                                               \
        if (fn_name[0] == 'p' && fn_name[1] == '_') {                                              \
            fn_name += 2;                                                                          \
        }                                                                                          \
        void* raw = load_proc(fn_name);                                                            \
        type fn = nullptr;                                                                         \
        static_assert(sizeof(fn) == sizeof(raw));                                                  \
        std::memcpy(&fn, &raw, sizeof(fn));                                                        \
        functions_.name = fn;                                                                      \
        if (functions_.name == nullptr && !missing) {                                              \
            missing = true;                                                                        \
            missing_name = fn_name;                                                                \
        }                                                                                          \
    }
    RHI_GL_FUNCTION_LIST(RHI_GL_LOAD_ONE)
#undef RHI_GL_LOAD_ONE

    if (missing) {
#if defined(__linux__)
        eglMakeCurrent(platform_->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
#elif defined(_WIN32)
        wglMakeCurrent(nullptr, nullptr);
#endif
        return gl_context_error("missing OpenGL function " + missing_name);
    }

    g_active_gl = &functions_;
    std::vector<std::string> extensions;
    GLint extension_count = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &extension_count);
    for (GLint i = 0; i < extension_count; ++i) {
        const GLubyte* extension = glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i));
        if (extension != nullptr) {
            extensions.emplace_back(reinterpret_cast<const char*>(extension));
        }
    }
    g_active_gl = nullptr;

#if defined(__linux__)
    eglMakeCurrent(platform_->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
#elif defined(_WIN32)
    wglMakeCurrent(nullptr, nullptr);
#endif

    extensions_ = std::move(extensions);
    valid_ = true;
    return base::Status::success();
}

base::Status GlContext::make_current() {
    if (!valid_ || !platform_) {
        return gl_context_error("context is not initialized");
    }
#if defined(__linux__)
    if (eglMakeCurrent(platform_->display, platform_->surface, platform_->surface,
                       platform_->context) != EGL_TRUE) {
        return gl_context_error("eglMakeCurrent failed");
    }
#elif defined(_WIN32)
    if (wglMakeCurrent(platform_->hdc, platform_->context) != TRUE) {
        return gl_context_error("wglMakeCurrent failed");
    }
#endif
    return base::Status::success();
}

void GlContext::release_current() {
    if (!platform_) {
        return;
    }
#if defined(__linux__)
    if (platform_->display != EGL_NO_DISPLAY) {
        eglMakeCurrent(platform_->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    }
#elif defined(_WIN32)
    wglMakeCurrent(nullptr, nullptr);
#endif
}

bool GlContext::has_extension(const char* name) const {
    if (name == nullptr) {
        return false;
    }
    for (const std::string& extension : extensions_) {
        if (extension == name) {
            return true;
        }
    }
    return false;
}

bool GlContext::is_linux_egl() const {
#if defined(__linux__)
    return true;
#else
    return false;
#endif
}

bool GlContext::is_windows_wgl() const {
#if defined(_WIN32)
    return true;
#else
    return false;
#endif
}

GlContextScope::GlContextScope(GlContext* context) : context_(context) {
    if (context_ == nullptr) {
        return;
    }
    lock_ = std::unique_lock<std::recursive_mutex>(context_->mutex());
    if (t_current_context == context_) {
        ok_ = true;
        owns_current_ = false;
        return;
    }
    if (!context_->make_current().ok()) {
        return;
    }
    t_current_context = context_;
    g_active_gl = context_->functions_ptr();
    ok_ = true;
    owns_current_ = true;
}

GlContextScope::~GlContextScope() {
    if (ok_ && owns_current_) {
        g_active_gl = nullptr;
        t_current_context = nullptr;
        context_->release_current();
    }
}

}  // namespace rookie::rhi::gl
