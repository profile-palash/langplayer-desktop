#include "windowblur.h"

#include <QGuiApplication>
#include <QWindow>

#if defined(Q_OS_WIN)
#include <windows.h>
#elif defined(Q_OS_MACOS)
#include <objc/message.h>
#include <objc/runtime.h>
#elif defined(Q_OS_LINUX)
#include <dlfcn.h>
#endif

WindowBlur::WindowBlur(QObject *parent)
    : QObject(parent)
{}

#if defined(Q_OS_WIN)
namespace {
// Undocumented but long-stable user32 accent policy: acrylic blur
// behind the window (Windows 10 1803+), plain blur on older builds.
struct AccentPolicy {
    int accentState;
    int accentFlags;
    DWORD gradientColor;
    int animationId;
};
struct WindowCompositionAttributeData {
    int attribute;
    void *data;
    SIZE_T sizeOfData;
};
enum { WCA_ACCENT_POLICY = 19 };
enum { ACCENT_DISABLED = 0, ACCENT_ENABLE_BLURBEHIND = 3, ACCENT_ENABLE_ACRYLICBLURBEHIND = 4 };

using SetWindowCompositionAttributeFn = BOOL(WINAPI *)(HWND, WindowCompositionAttributeData *);
} // namespace
#endif

bool WindowBlur::setBlurBehind(QWindow *window, bool enabled, const QColor &tint)
{
    if (!window)
        return false;
    // A native handle is required on every platform; creating it early
    // is harmless for the already-visible main window.
    const WId id = window->winId();
    if (!id)
        return false;

#if defined(Q_OS_WIN)
    const auto setAttribute = reinterpret_cast<SetWindowCompositionAttributeFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
    if (!setAttribute)
        return false;
    AccentPolicy policy{};
    policy.accentState = enabled ? ACCENT_ENABLE_ACRYLICBLURBEHIND : ACCENT_DISABLED;
    // ABGR tint; acrylic needs a real alpha or it renders near-opaque.
    policy.gradientColor =
        (DWORD(0x99) << 24) | (DWORD(tint.blue()) << 16) | (DWORD(tint.green()) << 8) | DWORD(tint.red());
    WindowCompositionAttributeData data{WCA_ACCENT_POLICY, &policy, sizeof(policy)};
    return setAttribute(reinterpret_cast<HWND>(id), &data) != FALSE;
#elif defined(Q_OS_MACOS)
    // Offscreen/minimal test platforms hand back a placeholder winId
    // (1), not an NSWindow; never cast that to Objective-C objects.
    if (QGuiApplication::platformName() != QStringLiteral("cocoa"))
        return false;
    // NSVisualEffectView with behind-window blending is the system
    // vibrancy/blur. Reached through the Objective-C runtime so this
    // file stays plain C++ in the shared core library.
    using Id = void *;
    const auto msg = reinterpret_cast<Id (*)(Id, SEL)>(objc_msgSend);
    const auto msgBool = reinterpret_cast<void (*)(Id, SEL, BOOL)>(objc_msgSend);
    const auto msgLong = reinterpret_cast<void (*)(Id, SEL, long)>(objc_msgSend);
    Id nsWindow = reinterpret_cast<Id>(id);
    Id contentView = msg(nsWindow, sel_registerName("contentView"));
    if (!contentView)
        return false;
    static Id effectView = nullptr;
    if (!enabled) {
        if (effectView) {
            msg(effectView, sel_registerName("removeFromSuperview"));
            msg(effectView, sel_registerName("release"));
            effectView = nullptr;
        }
        msgBool(nsWindow, sel_registerName("setOpaque"), YES);
        return true;
    }
    msgBool(nsWindow, sel_registerName("setOpaque"), NO);
    const auto clearColor = msg(reinterpret_cast<Id>(objc_getClass("NSColor")), sel_registerName("clearColor"));
    reinterpret_cast<void (*)(Id, SEL, Id)>(objc_msgSend)(nsWindow, sel_registerName("setBackgroundColor:"),
                                                          clearColor);
    if (!effectView) {
        Id allocated = msg(reinterpret_cast<Id>(objc_getClass("NSVisualEffectView")), sel_registerName("alloc"));
        effectView = msg(allocated, sel_registerName("init"));
        // NSVisualEffectMaterialUnderWindowBackground, blending behind
        // the window, always active so it does not grey out unfocused.
        msgLong(effectView, sel_registerName("setMaterial:"), 12);
        msgLong(effectView, sel_registerName("setBlendingMode:"), 0);
        msgLong(effectView, sel_registerName("setState:"), 1);
        msgLong(effectView, sel_registerName("setAutoresizingMask:"), 18); // width + height sizable
    }
    Id superview = msg(contentView, sel_registerName("superview"));
    if (!superview)
        return false;
    // Frame = content bounds, inserted below the Qt content view.
    struct NSRect {
        double x, y, width, height;
    };
    const NSRect bounds = reinterpret_cast<NSRect (*)(Id, SEL)>(objc_msgSend)(contentView, sel_registerName("bounds"));
    reinterpret_cast<void (*)(Id, SEL, NSRect)>(objc_msgSend)(effectView, sel_registerName("setFrame:"), bounds);
    reinterpret_cast<void (*)(Id, SEL, Id, long, Id)>(objc_msgSend)(
        superview, sel_registerName("addSubview:positioned:relativeTo:"), effectView, -1 /* NSWindowBelow */,
        contentView);
    Q_UNUSED(tint)
    return true;
#elif defined(Q_OS_LINUX)
    // KDE (X11) honours _KDE_NET_WM_BLUR_BEHIND_REGION; an empty region
    // blurs the whole window. Other X11 compositors ignore it, and on
    // Wayland there is no cross-compositor blur request Qt exposes --
    // the translucent tint is the fallback there (a compositor rule,
    // e.g. Hyprland/KWin, can still blur the window). libX11 is loaded
    // at runtime so non-X11 builds gain no new link dependency.
    if (QGuiApplication::platformName() != QStringLiteral("xcb"))
        return false;
    using Display = void;
    using Atom = unsigned long;
    static void *lib = dlopen("libX11.so.6", RTLD_LAZY);
    if (!lib)
        return false;
    const auto openDisplay = reinterpret_cast<Display *(*)(const char *)>(dlsym(lib, "XOpenDisplay"));
    const auto internAtom = reinterpret_cast<Atom (*)(Display *, const char *, int)>(dlsym(lib, "XInternAtom"));
    const auto changeProperty =
        reinterpret_cast<int (*)(Display *, unsigned long, Atom, Atom, int, int, const unsigned char *, int)>(
            dlsym(lib, "XChangeProperty"));
    const auto deleteProperty =
        reinterpret_cast<int (*)(Display *, unsigned long, Atom)>(dlsym(lib, "XDeleteProperty"));
    const auto flush = reinterpret_cast<int (*)(Display *)>(dlsym(lib, "XFlush"));
    if (!openDisplay || !internAtom || !changeProperty || !deleteProperty || !flush)
        return false;
    static Display *display = openDisplay(nullptr);
    if (!display)
        return false;
    const Atom blurAtom = internAtom(display, "_KDE_NET_WM_BLUR_BEHIND_REGION", 0);
    const Atom cardinal = internAtom(display, "CARDINAL", 0);
    if (enabled) {
        // One zero-sized region entry = blur everything behind.
        const unsigned int region[4] = {0, 0, 0, 0};
        changeProperty(display, id, blurAtom, cardinal, 32, 0 /* PropModeReplace */,
                       reinterpret_cast<const unsigned char *>(region), 4);
    } else {
        deleteProperty(display, id, blurAtom);
    }
    flush(display);
    Q_UNUSED(tint)
    return true;
#else
    Q_UNUSED(enabled)
    Q_UNUSED(tint)
    return false;
#endif
}
