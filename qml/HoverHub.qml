pragma Singleton
import QtQuick

// Shared hover state for hover-pause. The dictionary popup reports whether it is open, so
// moving the pointer off the subtitle word (toward the popup or anywhere else) does not
// resume playback while the dictionary is open.
QtObject {
    property bool popupOpen: false
}
