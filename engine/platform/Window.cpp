#include "platform/Window.hpp"

#include "core/Logger.hpp"

#include <algorithm>
#include <cstdint>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__linux__)
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#else
#error "Qorvexa Window currently supports Windows and Linux desktop builds. Android native window support is planned."
#endif

namespace Qorvexa {

#ifdef __linux__
struct Window::LinuxData {
    Display* display = nullptr;
    ::Window handle = 0;
    Atom close_message = 0;
    GC graphics_context = nullptr;
};
#endif

#ifdef _WIN32
namespace {

constexpr wchar_t WindowClassName[] = L"QorvexaNativeWindow";

LRESULT CALLBACK QorvexaWindowProcedure(
    HWND handle,
    UINT message,
    WPARAM wparam,
    LPARAM lparam)
{
    Window* window = reinterpret_cast<Window*>(
        GetWindowLongPtrW(handle, GWLP_USERDATA));

    if (message == WM_NCCREATE) {
        const auto* create_data =
            reinterpret_cast<const CREATESTRUCTW*>(lparam);
        window = static_cast<Window*>(create_data->lpCreateParams);
        SetWindowLongPtrW(
            handle,
            GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(window));
    }

    switch (message) {
        case WM_CLOSE:
            if (window != nullptr) {
                window->Destroy();
            }
            DestroyWindow(handle);
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;

        case WM_SIZE:
            if (window != nullptr) {
                // The dimensions are refreshed by the owning Window instance.
            }
            return 0;

        default:
            return DefWindowProcW(handle, message, wparam, lparam);
    }
}

}
#endif

Window::~Window()
{
    Destroy();
}

bool Window::Create(const WindowConfig& config)
{
    if (open_) {
        Logger::Warning("Window creation requested while a window is already open.");
        return false;
    }

    if (config.title.empty() || config.width == 0 || config.height == 0) {
        Logger::Error("Window title and dimensions must be valid.");
        return false;
    }

    title_ = config.title;
    width_ = config.width;
    height_ = config.height;

#ifdef __linux__
    linux_ = new LinuxData{};
    linux_->display = XOpenDisplay(nullptr);

    if (linux_->display == nullptr) {
        Logger::Error("Unable to connect to the X11 display. Check DISPLAY and X11 permissions.");
        delete linux_;
        linux_ = nullptr;
        return false;
    }

    const int screen = DefaultScreen(linux_->display);
    const unsigned long background = BlackPixel(linux_->display, screen);

    linux_->handle = XCreateSimpleWindow(
        linux_->display,
        RootWindow(linux_->display, screen),
        80,
        80,
        config.width,
        config.height,
        1,
        WhitePixel(linux_->display, screen),
        background);

    if (linux_->handle == 0) {
        Logger::Error("X11 failed to create the application window.");
        XCloseDisplay(linux_->display);
        delete linux_;
        linux_ = nullptr;
        return false;
    }

    XStoreName(linux_->display, linux_->handle, title_.c_str());
    XSelectInput(
        linux_->display,
        linux_->handle,
        ExposureMask | StructureNotifyMask | KeyPressMask);

    linux_->close_message = XInternAtom(
        linux_->display,
        "WM_DELETE_WINDOW",
        False);
    XSetWMProtocols(
        linux_->display,
        linux_->handle,
        &linux_->close_message,
        1);

    XSetWindowBackground(
        linux_->display,
        linux_->handle,
        BlackPixel(linux_->display, screen));

    linux_->graphics_context = XCreateGC(
        linux_->display,
        linux_->handle,
        0,
        nullptr);

    XMapWindow(linux_->display, linux_->handle);
    XFlush(linux_->display);

#elif defined(_WIN32)
    HINSTANCE instance = GetModuleHandleW(nullptr);
    instance_handle_ = instance;

    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.style = CS_HREDRAW | CS_VREDRAW;
    window_class.lpfnWndProc = QorvexaWindowProcedure;
    window_class.hInstance = instance;
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    window_class.lpszClassName = WindowClassName;

    if (RegisterClassExW(&window_class) == 0 &&
        GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        Logger::Error("Windows failed to register the Qorvexa window class.");
        return false;
    }

    const int screen_width = GetSystemMetrics(SM_CXSCREEN);
    const int screen_height = GetSystemMetrics(SM_CYSCREEN);
    const int x = std::max(0, (screen_width - static_cast<int>(config.width)) / 2);
    const int y = std::max(0, (screen_height - static_cast<int>(config.height)) / 2);

    HWND handle = CreateWindowExW(
        0,
        WindowClassName,
        L"Qorvexa Engine",
        WS_OVERLAPPEDWINDOW,
        x,
        y,
        static_cast<int>(config.width),
        static_cast<int>(config.height),
        nullptr,
        nullptr,
        instance,
        this);

    if (handle == nullptr) {
        Logger::Error("Windows failed to create the Qorvexa application window.");
        return false;
    }

    window_handle_ = handle;
    ShowWindow(handle, SW_SHOW);
    UpdateWindow(handle);
#endif

    open_ = true;
    Logger::Info("Native window created: " + title_);
    Logger::Info("Window size: " + std::to_string(width_) + "x" +
                 std::to_string(height_));
    return true;
}

void Window::PollEvents()
{
    if (!open_) {
        return;
    }

#ifdef __linux__
    XEvent event{};
    while (XPending(linux_->display) > 0) {
        XNextEvent(linux_->display, &event);

        if (event.type == ClientMessage &&
            static_cast<Atom>(event.xclient.data.l[0]) == linux_->close_message) {
            open_ = false;
        } else if (event.type == DestroyNotify) {
            open_ = false;
        } else if (event.type == ConfigureNotify) {
            width_ = static_cast<std::uint32_t>(
                std::max(0, event.xconfigure.width));
            height_ = static_cast<std::uint32_t>(
                std::max(0, event.xconfigure.height));
        } else if (event.type == KeyPress) {
            const KeySym key = XLookupKeysym(&event.xkey, 0);
            if (key == XK_q || key == XK_Q || key == XK_Escape) {
                open_ = false;
            }
        }
    }

#elif defined(_WIN32)
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        if (message.message == WM_QUIT) {
            open_ = false;
            continue;
        }

        if (message.message == WM_KEYDOWN &&
            (message.wParam == 'Q' || message.wParam == VK_ESCAPE)) {
            open_ = false;
        }

        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    if (window_handle_ != nullptr) {
        RECT client{};
        if (GetClientRect(static_cast<HWND>(window_handle_), &client)) {
            width_ = static_cast<std::uint32_t>(
                std::max<LONG>(0, client.right - client.left));
            height_ = static_cast<std::uint32_t>(
                std::max<LONG>(0, client.bottom - client.top));
        }
    }
#endif
}

void Window::Present()
{
    if (!open_) {
        return;
    }

#ifdef __linux__
    XClearWindow(linux_->display, linux_->handle);
    XFlush(linux_->display);
#elif defined(_WIN32)
    InvalidateRect(static_cast<HWND>(window_handle_), nullptr, TRUE);
    UpdateWindow(static_cast<HWND>(window_handle_));
#endif
}

void Window::Destroy()
{
#ifdef __linux__
    if (linux_ != nullptr) {
        if (linux_->display != nullptr) {
            if (linux_->graphics_context != nullptr) {
                XFreeGC(linux_->display, linux_->graphics_context);
            }
            if (linux_->handle != 0) {
                XDestroyWindow(linux_->display, linux_->handle);
            }
            XCloseDisplay(linux_->display);
        }
        delete linux_;
        linux_ = nullptr;
    }
#elif defined(_WIN32)
    if (window_handle_ != nullptr) {
        HWND handle = static_cast<HWND>(window_handle_);
        window_handle_ = nullptr;
        if (IsWindow(handle)) {
            DestroyWindow(handle);
        }
    }
#endif

    open_ = false;
}

bool Window::IsOpen() const noexcept
{
    return open_;
}

std::uint32_t Window::GetWidth() const noexcept
{
    return width_;
}

std::uint32_t Window::GetHeight() const noexcept
{
    return height_;
}

}
