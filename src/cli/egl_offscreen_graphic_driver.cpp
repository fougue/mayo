/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#include "egl_offscreen_graphic_driver.h"

#include "../base/global.h"
#include "../base/occ_handle.h"

#include <Aspect_DisplayConnection.hxx>
#include <Aspect_GraphicDeviceDefinitionError.hxx>

#include <EGL/egl.h>
#include <EGL/eglext.h>

#include <fmt/format.h>
#include <mutex>
#include <string>
#include <string_view>

#ifndef EGL_PLATFORM_SURFACELESS_MESA
#  define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#endif

namespace Mayo {

namespace {

const char* eglErrorName(EGLint code)
{
    switch (code) {
    case EGL_SUCCESS: return "EGL_SUCCESS";
    case EGL_NOT_INITIALIZED: return "EGL_NOT_INITIALIZED";
    case EGL_BAD_ACCESS: return "EGL_BAD_ACCESS";
    case EGL_BAD_ALLOC: return "EGL_BAD_ALLOC";
    case EGL_BAD_ATTRIBUTE: return "EGL_BAD_ATTRIBUTE";
    case EGL_BAD_CONFIG: return "EGL_BAD_CONFIG";
    case EGL_BAD_CONTEXT: return "EGL_BAD_CONTEXT";
    case EGL_BAD_CURRENT_SURFACE: return "EGL_BAD_CURRENT_SURFACE";
    case EGL_BAD_DISPLAY: return "EGL_BAD_DISPLAY";
    case EGL_BAD_MATCH: return "EGL_BAD_MATCH";
    case EGL_BAD_NATIVE_PIXMAP: return "EGL_BAD_NATIVE_PIXMAP";
    case EGL_BAD_NATIVE_WINDOW: return "EGL_BAD_NATIVE_WINDOW";
    case EGL_BAD_PARAMETER: return "EGL_BAD_PARAMETER";
    case EGL_BAD_SURFACE: return "EGL_BAD_SURFACE";
    case EGL_CONTEXT_LOST: return "EGL_CONTEXT_LOST";
    default: return "unknown";
    }
}

// Builds "EglOffscreenGraphicDriver: <what> (EGL error EGL_BAD_ALLOC, 0x3003)"
// Must be called right after the failing EGL call, before any other EGL call, because eglGetError()
// returns (and resets) the last error of the calling thread
// The suffix is omitted when no EGL error is pending: some failures, like zero matching configs
// from eglChooseConfig(), are not reported as EGL errors
std::string eglFailure(const char* what)
{
    const EGLint code = eglGetError();
    if (code == EGL_SUCCESS)
        return fmt::format("EglOffscreenGraphicDriver: {}", what);

    return fmt::format(
        "EglOffscreenGraphicDriver: {} (EGL error {}, 0x{:04X})",
        what, eglErrorName(code), static_cast<unsigned>(code)
    );
}

struct EglFunctionResult {
    bool success = true;
    std::string errorMessage;
};

bool hasExtension(const char* extensions, std::string_view extension)
{
    if (!extensions || extension.empty())
        return false;

    std::string_view list{extensions};
    std::size_t begin = list.find_first_not_of(' ');

    while (begin != std::string_view::npos) {
        const std::size_t end = list.find(' ', begin);
        if (list.substr(begin, end - begin) == extension)
            return true;

        begin = end == std::string_view::npos ? end : list.find_first_not_of(' ', end);
    }

    return false;
}

class EglDisplay {
public:
    EglFunctionResult acquire(EGLDisplay& display)
    {
        std::lock_guard lock(m_mutex);
        if (m_display == EGL_NO_DISPLAY) {
            // Clear any error left by an unrelated EGL call on this thread
            eglGetError();
            const char* clientExts = eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
            if (!hasExtension(clientExts, "EGL_MESA_platform_surfaceless"))
                return { false, eglFailure("EGL_MESA_platform_surfaceless is not available") };

            auto getPlatformDisplay = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
                eglGetProcAddress("eglGetPlatformDisplayEXT")
            );
            if (!getPlatformDisplay)
                return { false, eglFailure("eglGetPlatformDisplayEXT is not available") };

            EGLDisplay eglDisplay = getPlatformDisplay(
                EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr
            );
            if (eglDisplay == EGL_NO_DISPLAY)
                return { false, eglFailure("no EGL surfaceless display") };

            if (!eglInitialize(eglDisplay, nullptr, nullptr))
                return { false, eglFailure("eglInitialize() failed on surfaceless platform") };

            m_display = eglDisplay;
        }

        ++m_userCount;
        display = m_display;
        return {};
    }

    void release(EGLDisplay display)
    {
        std::lock_guard lock(m_mutex);
        if (display != m_display || m_userCount <= 0)
            return;

        --m_userCount;
        if (m_userCount <= 0) {
            eglTerminate(m_display);
            m_display = EGL_NO_DISPLAY;
        }
    }

    static EglDisplay& instance()
    {
        static EglDisplay obj;
        return obj;
    }

private:
    std::mutex m_mutex;
    EGLDisplay m_display{EGL_NO_DISPLAY};
    int m_userCount{0};
};

EglFunctionResult createEglContext(EGLDisplay display, EGLConfig& config, EGLContext& context)
{
    const EGLint configAttribs[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 0,
        EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 8,
        EGL_NONE
    };
    EGLint configCount = 0;
    if (!eglChooseConfig(display, configAttribs, &config, 1, &configCount) || configCount < 1)
        return { false, eglFailure("no EGL config with OpenGL + pbuffer support") };

    if (!eglBindAPI(EGL_OPENGL_API))
        return { false, eglFailure("EGL does not provide the OpenGL API") };

    context = eglCreateContext(display, config, EGL_NO_CONTEXT, nullptr);
    if (context == EGL_NO_CONTEXT)
        return { false, eglFailure("eglCreateContext() failed") };

    return {};
}

void destroyEglContext(EGLDisplay display, EGLContext context)
{
    if (context != EGL_NO_CONTEXT)
        eglDestroyContext(display, context);
}

} // namespace

struct EglOffscreenGraphicDriver::State {
    EGLDisplay display{EGL_NO_DISPLAY};
    EGLConfig config{nullptr};
    EGLContext context{EGL_NO_CONTEXT};
};

EglOffscreenGraphicDriver::EglOffscreenGraphicDriver()
    : OpenGl_GraphicDriver(makeOccHandle<Aspect_DisplayConnection>(), false/*dontInit*/)
    , m_state(std::make_unique<State>())
{
    auto& state = *m_state;

    EglFunctionResult result = EglDisplay::instance().acquire(state.display);
    if (!result.success)
        throw Aspect_GraphicDeviceDefinitionError(result.errorMessage.c_str());

    result = createEglContext(state.display, state.config, state.context);
    if (!result.success) {
        destroyEglContext(state.display, state.context);
        EglDisplay::instance().release(state.display);
        state = State{};
        throw Aspect_GraphicDeviceDefinitionError(result.errorMessage.c_str());
    }

    bool isInitialized = false;
    try {
        isInitialized = this->InitEglContext(state.display, state.context, state.config);
    }
    catch (...) {
        destroyEglContext(state.display, state.context);
        EglDisplay::instance().release(state.display);
        state = State{};
        throw;
    }

    if (!isInitialized) {
        destroyEglContext(state.display, state.context);
        EglDisplay::instance().release(state.display);
        state = State{};
        throw Aspect_GraphicDeviceDefinitionError("EglOffscreenGraphicDriver: InitEglContext() failed");
    }

    // OCCT couples context destruction and display termination under myIsOwnContext
    // Keep ownership here so each driver can destroy its context without terminating the shared display
    myIsOwnContext = false;
}

EglOffscreenGraphicDriver::~EglOffscreenGraphicDriver()
{
    if (!m_state || m_state->display == EGL_NO_DISPLAY)
        return;

    auto& state = *m_state;

    // eglBindAPI() is per-thread state. ReleaseContext() must run with OpenGL bound,
    // including when this driver is destroyed by a thread different from its creator
    const EGLenum previousApi = eglQueryAPI();
    const EGLDisplay previousDisplay = eglGetCurrentDisplay();
    const EGLContext previousContext = eglGetCurrentContext();
    const EGLSurface previousDrawSurface = eglGetCurrentSurface(EGL_DRAW);
    const EGLSurface previousReadSurface = eglGetCurrentSurface(EGL_READ);
    const bool isOpenGlApiBound = eglBindAPI(EGL_OPENGL_API) == EGL_TRUE;

    this->ReleaseContext();

    if (isOpenGlApiBound
        && eglGetCurrentDisplay() == state.display
        && eglGetCurrentContext() == state.context)
    {
        eglMakeCurrent(state.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    }

    if (isOpenGlApiBound && previousApi != EGL_OPENGL_API && previousApi != EGL_NONE)
        eglBindAPI(previousApi);

    // ReleaseContext() may have displaced a context that was current before cleanup. Restore it
    // under its original API, unless it was this driver's context, which is about to be destroyed
    if (previousContext != EGL_NO_CONTEXT && previousContext != state.context)
        eglMakeCurrent(previousDisplay, previousDrawSurface, previousReadSurface, previousContext);

    // The OpenGl_GraphicDriver base destructor calls ReleaseContext() again; clear its registries
    // after releasing resources so that second call does not touch the destroyed EGL context
    myMapOfView.Clear();
    myMapOfStructure.Clear();

    destroyEglContext(state.display, state.context);
    EglDisplay::instance().release(state.display);
}

} // namespace Mayo
