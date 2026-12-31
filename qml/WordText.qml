import QtQuick
import QtQuick.Controls
import LangPlayer

// Subtitle text where every word is a link: hover highlights it, a click asks for its meaning.
// It is one rich-text layout, so shaping, bidirectional text and line wrapping stay correct in
// every script (Arabic, Devanagari, CJK, …).
Text {
    id: root

    property Session session
    property string source
    property int hoveredWord: -1
    // Transcript words are hover-only; subtitle words keep hover + click.
    property bool clickEnabled: true

    signal wordClicked(string word, point scenePos)
    signal textHoverChanged(bool inside)

    // Only the word glyphs count, not the spaces between words or the empty parts of the
    // subtitle block: the pointer must be over one of the word links.
    // The word/link/languages the shown hover meaning belongs to. Mouse
    // movement inside one word must not look it up again (#176); moving
    // to another word, line or language does.
    property string hoverKey: ""
    function updateTextHover() {
        const link = hover.hovered ? root.linkAt(hover.point.position.x, hover.point.position.y) : ""
        const on = link.length > 0
        // Hovering a word shows its offline meaning (when a pack has one)
        // and pauses, together. Hovering out hides the meaning and resumes,
        // unless the dictionary popup is open (HoverPause handles that).
        // Clicking is separate and unchanged: it opens the dictionary.
        const key = on && session ? link + "|" + source + "|" + Settings.studyLang + "|" + Settings.nativeLang : ""
        if (key !== hoverKey) {
            hoverKey = key
            hoverMeaning = on && session ? DictionaryPacks.meaning(session.wordAt(source, parseInt(link)), Settings.studyLang, Settings.nativeLang) : ""
        }
        if (on !== overText) {
            overText = on
            textHoverChanged(on)
        }
    }
    ToolTip {
        id: hoverTip
        visible: root.hoverMeaning.length > 0
        text: root.hoverMeaning
        delay: 0
        timeout: -1
        padding: 10
        font.pixelSize: 15
        contentItem: Label {
            text: hoverTip.text
            color: Theme.tooltipText
            font: hoverTip.font
            wrapMode: Text.Wrap
            width: Math.min(implicitWidth, 340)
        }
        background: Rectangle {
            color: Theme.tooltipBg
            radius: 10
            border.width: 1
            border.color: Theme.tooltipText
        }
    }

    property bool overText: false
    property string hoverMeaning: ""

    textFormat: Text.RichText
    text: session ? session.wordHtml(source, hoveredWord, color) : ""
    wrapMode: Text.Wrap

    onSourceChanged: {
        hoveredWord = -1
        hoverKey = ""
        hoverMeaning = ""
        if (overText) {
            overText = false
            textHoverChanged(false)
        }
    }
    onLinkHovered: link => {
        hoveredWord = link.length > 0 ? parseInt(link) : -1
        root.updateTextHover()
    }
    onLinkActivated: link => {
        if (!clickEnabled)
            return
        const word = session.wordAt(source, parseInt(link))
        const p = root.mapToItem(null, hover.point.position.x, hover.point.position.y)
        root.wordClicked(word, Qt.point(p.x, p.y))
    }

    HoverHandler {
        id: hover
        cursorShape: root.clickEnabled && root.hoveredLink.length > 0 ? Qt.PointingHandCursor : Qt.ArrowCursor
        onHoveredChanged: root.updateTextHover()
        onPointChanged: root.updateTextHover()
    }
}
