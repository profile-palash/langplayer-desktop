#pragma once

#include <QColor>
#include <QObject>
#include <QtQml/qqmlregistration.h>
#include <QWindow>

// Blur behind the main window for a glass theme (#162): the window
// itself is translucent (Main.qml), and where the platform compositor
// offers blur-behind this asks for it so the colour of whatever is
// underneath is sensed, blurred, through the main background -- the
// macOS liquid-glass feel Palash asked for. Where blur-behind is not
// available the translucent tint alone still shows the underneath
// colour, just unblurred; text surfaces (panels, settings, dropdowns)
// stay near-opaque either way, so readability never depends on blur.
class WindowBlur : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(WindowBlur)
    QML_SINGLETON

public:
    explicit WindowBlur(QObject *parent = nullptr);

    // Turn blur-behind on or off for a window. tint colours the blur
    // where the platform takes one (Windows acrylic). Returns true
    // when a native blur was actually requested; false means the
    // translucent-tint fallback is in effect.
    Q_INVOKABLE bool setBlurBehind(QWindow *window, bool enabled, const QColor &tint);
};
