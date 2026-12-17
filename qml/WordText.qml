import QtQuick
import LangPlayer

// Subtitle text where every word is a link: hover highlights it, a click asks for its meaning.
// It is one rich-text layout, so shaping, bidirectional text and line wrapping stay correct in
// every script (Arabic, Devanagari, CJK, …).
Text {
    id: root

    property Session session
    property string source
    property int hoveredWord: -1

    signal wordClicked(string word, point scenePos)

    textFormat: Text.RichText
    text: session ? session.wordHtml(source, hoveredWord, color) : ""
    wrapMode: Text.Wrap

    onSourceChanged: hoveredWord = -1
    onLinkHovered: link => hoveredWord = link.length > 0 ? parseInt(link) : -1
    onLinkActivated: link => {
        const word = session.wordAt(source, parseInt(link))
        const p = root.mapToItem(null, hover.point.position.x, hover.point.position.y)
        root.wordClicked(word, Qt.point(p.x, p.y))
    }

    HoverHandler {
        id: hover
        cursorShape: root.hoveredLink.length > 0 ? Qt.PointingHandCursor : Qt.ArrowCursor
    }
}
