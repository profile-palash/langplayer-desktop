pragma Singleton
import QtQuick

// Shared hover state for hover-pause. The dictionary popup reports whether the pointer is on it,
// so moving from a subtitle word onto the popup keeps the video paused.
QtObject {
    property bool popupHovered: false
}
