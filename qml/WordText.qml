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
    signal textHoverChanged(bool inside)

    function pointInText(pos) {
        const w = Math.min(contentWidth, width)
        const h = Math.min(contentHeight, height)
        let x0 = 0
        if (horizontalAlignment === Text.AlignHCenter)
            x0 = Math.max(0, (width - w) / 2)
        else if (horizontalAlignment === Text.AlignRight)
            x0 = Math.max(0, width - w)
        const y0 = Math.max(0, (height - h) / 2)
        return pos.x >= x0 && pos.x <= x0 + w && pos.y >= y0 && pos.y <= y0 + h
    }

    function updateTextHover() {
        const on = hover.hovered && pointInText(hover.point.position)
        if (on !== overText) {
            overText = on
            textHoverChanged(on)
        }
    }

    property bool overText: false

    textFormat: Text.RichText
    text: session ? session.wordHtml(source, hoveredWord, color) : ""
    wrapMode: Text.Wrap

    onSourceChanged: {
        hoveredWord = -1
        if (overText) {
            overText = false
            textHoverChanged(false)
        }
    }
    onLinkHovered: link => hoveredWord = link.length > 0 ? parseInt(link) : -1
    onLinkActivated: link => {
        const word = session.wordAt(source, parseInt(link))
        const p = root.mapToItem(null, hover.point.position.x, hover.point.position.y)
        root.wordClicked(word, Qt.point(p.x, p.y))
    }

    HoverHandler {
        id: hover
        cursorShape: root.hoveredLink.length > 0 ? Qt.PointingHandCursor : Qt.ArrowCursor
        onHoveredChanged: root.updateTextHover()
        onPointChanged: root.updateTextHover()
    }
}
