import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

Dialog {
    id: dialog

    property string purpose: ""
    property string pendingKey: ""

    signal acceptedSignIn()

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(460, parent ? parent.width - 48 : 460)
    modal: true
    focus: true
    title: qsTr("Sign in with Google")
    standardButtons: Dialog.NoButton
    closePolicy: Popup.NoAutoClose
    Overlay.modal: ModalDim {}

    function ask(nextPurpose, key) {
        purpose = nextPurpose
        pendingKey = key || ""
        open()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 14

        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: dialog.purpose === "backup"
                  ? qsTr("You have to sign in with Google to back up to Drive. The same sign-in is used for Translation Free Channel 1 and Channel 2.")
                  : qsTr("You have to sign in with Google to use this feature.")
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.muted
            font.pixelSize: 12
            text: qsTr("LangPlayer asks for your email and private app storage in Drive. Nothing is added to your regular Drive files.")
        }
        Label {
            Layout.fillWidth: true
            visible: GoogleAuth.error.length > 0
            wrapMode: Text.Wrap
            color: Theme.red
            text: GoogleAuth.error
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: 8
            Button {
                text: qsTr("Cancel")
                flat: true
                focusPolicy: Qt.NoFocus
                onClicked: dialog.reject()
            }
            Button {
                text: GoogleAuth.busy ? qsTr("Waiting for the browser…") : qsTr("Sign in with Google")
                highlighted: true
                enabled: !GoogleAuth.busy
                focusPolicy: Qt.NoFocus
                onClicked: GoogleAuth.signIn()
            }
        }
    }

    Connections {
        target: GoogleAuth
        function onSignInFinished(ok) {
            if (!dialog.opened)
                return
            if (ok) {
                dialog.acceptedSignIn()
                dialog.close()
            }
        }
    }

    onRejected: GoogleAuth.cancel()
}
