// SPDX-License-Identifier: GPL-3.0-or-later
import QtCore
import QtQuick
import QtQuick.Dialogs

// Signing in at Google, with the client of the person: the first time, or again for an account that is here.
Sheet {
    id: sheet
    required property var app
    property var account: ({})
    property string problem
    property string step // "", asking, waiting: for the browser
    property string link
    property bool byHand: false
    property bool other: false // the client that is kept isn't good
    readonly property bool again: !!account.id && !other
    readonly property var sign: app.state.signIn ?? ({})
    glyph: "calendar-month"
    title: account.id ? qsTr("Sign in again") : "Google Calendar"
    subtitle: account.user ?? ""
    first: byHand ? id_.input : null
    onAccepted: if (again) send({}); else if (byHand && id_.text) typed()
    onDismissed: { if (step) app.mirror.act("StopSignIn"); clear(); app.rest(); }
    onSignChanged: {
        if (step !== "waiting")
            return;
        if (sign.state === "failed") {
            step = "";
            problem = sign.problem;
        } else if (sign.state === "done") {
            clear();
            open = false;
            app.rest();
            app.toast(qsTr("Connected"));
        }
    }
    function clear() { step = link = problem = id_.text = secret.text = ""; }
    function show(account) {
        clear();
        sheet.account = account ?? {};
        byHand = other = false;
        open = true;
    }
    function typed(look) { send({ client: id_.text.trim(), secret: secret.text.trim() }, look); }
    property var last: ({})
    function send(fields, look) {
        if (step === "asking")
            return;
        last = fields;
        step = "asking";
        problem = "";
        app.mirror.tell("SignIn", Object.assign({ account: account.id ?? "", look: look === true }, fields), out => {
            problem = out.problem ?? "";
            step = problem || !open ? "" : "waiting";
            if (problem && again)
                other = true;
            if (step)
                app.mirror.visit(link = out.url);
        });
    }
    Connections { target: sheet.app.mirror; function onFailed() { if (sheet.step === "asking") sheet.step = ""; } }
    Loader {
        id: from
        active: false
        sourceComponent: FileDialog { currentFolder: StandardPaths.writableLocation(StandardPaths.DownloadLocation); title: qsTr("The file from Google"); nameFilters: ["JSON (*.json)", qsTr("All files (*)")]; onAccepted: sheet.send({ file: sheet.app.mirror.local(selectedFile) }) }
    }
    component Words: Text { width: parent.width; wrapMode: Text.Wrap; lineHeight: 1.12; color: Theme.dim; font.pixelSize: 12; linkColor: Theme.accent; onLinkActivated: link => sheet.app.mirror.visit(link); HoverHandler { enabled: parent.hoveredLink !== ""; cursorShape: Qt.PointingHandCursor } }
    Words {
        visible: sheet.step !== "waiting"
        text: sheet.again ? qsTr("Your browser opens, and Google asks if Vitro Calendar may see and change your calendars.")
            : qsTr("Google only lets in programs that are registered, and here the registration is yours: a client ID of the type “Desktop app”, free. If you have one, choose the file that Google gave you. If not, <a href=\"%1\">make one at Google</a>, enable the <a href=\"%2\">Google Calendar API</a> and the <a href=\"%3\">CalDAV API</a> in the same project, and download its file.")
                .arg("https://console.cloud.google.com/auth/overview/personal").arg("https://console.cloud.google.com/apis/library/calendar-json.googleapis.com").arg("https://console.cloud.google.com/apis/library/caldav.googleapis.com")
        textFormat: Text.StyledText
    }
    TextBox { id: id_; visible: sheet.byHand && !sheet.again && sheet.step !== "waiting"; width: parent.width; label: qsTr("Client ID"); hint: "….apps.googleusercontent.com" }
    TextBox { id: secret; visible: id_.visible; width: parent.width; label: qsTr("Client secret"); secret: true }
    Words { visible: sheet.step === "waiting"; text: qsTr("Your browser is open: choose the account there and allow it. This goes on by itself after that."); color: Theme.text; font.pixelSize: 13 }
    Words { visible: sheet.step === "waiting"; text: qsTr("Did Google refuse, because of the company of the account? Then it can be connected only to read: you see the events, and nothing is changed there.") }
    PillButton { visible: sheet.step === "waiting"; glyph: "lock"; text: qsTr("Only to read"); onClicked: sheet.send(sheet.last, true) }
    Words { visible: !sheet.step; text: qsTr("The sign-in goes to the keyring of the system, and to Google only.") }
    Words { visible: text !== ""; text: sheet.problem; textFormat: Text.PlainText; color: Theme.danger }
    buttons: [
        PillButton { visible: sheet.again && sheet.step !== "waiting"; primary: true; enabled: !sheet.step; text: qsTr("Open the browser"); onClicked: sheet.send({}) },
        PillButton { visible: !sheet.again && !sheet.byHand && sheet.step !== "waiting"; primary: true; enabled: !sheet.step; text: qsTr("Choose the file…"); onClicked: { from.active = true; from.item.open(); } },
        PillButton { visible: !sheet.again && sheet.byHand && sheet.step !== "waiting"; primary: true; enabled: !sheet.step && id_.text !== ""; text: qsTr("Connect"); onClicked: sheet.typed() },
        PillButton { visible: !sheet.again && !sheet.byHand && sheet.step !== "waiting"; enabled: !sheet.step; text: qsTr("Type it"); onClicked: { sheet.byHand = true; id_.input.forceActiveFocus(); } },
        PillButton { visible: sheet.step === "waiting"; primary: true; text: qsTr("Open the browser again"); onClicked: sheet.app.mirror.visit(sheet.link) },
        PillButton { text: qsTr("Cancel"); onClicked: sheet.dismiss() }
    ]
}
