// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The calendars of a server, or an address to read, or the password of one again.
Sheet {
    id: sheet
    required property var app
    property string kind: "dav" // dav, ics, password
    property var account: ({})
    property string problem
    property bool busy: false
    glyph: kind === "ics" ? "rss-feed" : kind === "password" ? "key" : "cloud"
    title: kind === "ics" ? qsTr("Calendar from an address") : kind === "password" ? qsTr("Password of %1").arg(account.name) : qsTr("Account of a server")
    dismissable: !busy
    first: kind === "password" ? password.input : url.input
    onDismissed: { password.text = ""; app.rest(); }
    onAccepted: send(false)
    function show(kind, account) {
        sheet.kind = kind;
        sheet.account = account ?? {};
        url.text = user.text = password.text = name.text = problem = "";
        busy = false;
        open = true;
    }
    function done(out) {
        busy = false;
        const said = typeof out === "string" ? { problem: out } : out;
        if (said.kind === "plain")
            return app.ask(qsTr("Not encrypted"), said.problem, [{ name: qsTr("Connect all the same"), glyph: "warning", danger: true, act: () => send(true) }], "warning");
        problem = said.problem ?? "";
        if (problem)
            return;
        password.text = "";
        open = false;
        app.rest();
        app.toast(kind === "password" ? qsTr("Password kept") : qsTr("Connected"));
    }
    function send(plain) {
        if (busy)
            return;
        busy = true;
        problem = "";
        kind === "password" ? app.mirror.act("SetPassword", [account.id, password.text], done) : app.mirror.tell("AddAccount", { kind: kind, url: url.text.trim(), user: user.text.trim(), password: password.text, name: name.text.trim(), plain: plain }, done);
    }
    Connections { target: sheet.app.mirror; function onFailed() { sheet.busy = false; } }
    component Words: Text { width: parent.width; wrapMode: Text.Wrap; lineHeight: 1.12; color: Theme.dim; font.pixelSize: 12 }
    Words {
        text: sheet.kind === "ics" ? qsTr("The address of an .ics file, like the ones for holidays, for a team, or the “secret address in iCal format” of Google Calendar. It is read every hour and can't be changed from here.")
            : sheet.kind === "password" ? sheet.account.problem ?? ""
            : qsTr("Any server with CalDAV: Nextcloud, Fastmail, iCloud, Radicale and others. The address of the site is enough. With login in two steps, make a password for this app on the site. Google only lets registered apps in: use its secret address instead.")
    }
    TextBox { id: url; visible: sheet.kind !== "password"; width: parent.width; label: qsTr("Address"); hint: sheet.kind === "ics" ? "https://…/calendar.ics" : "https://cloud.example.org"; enabled: !sheet.busy }
    TextBox { id: user; visible: sheet.kind === "dav"; width: parent.width; label: qsTr("User"); enabled: !sheet.busy }
    TextBox { id: password; visible: sheet.kind !== "ics"; width: parent.width; label: qsTr("Password"); secret: true; enabled: !sheet.busy }
    TextBox { id: name; visible: sheet.kind !== "password"; width: parent.width; label: qsTr("Name"); hint: qsTr("Optional"); enabled: !sheet.busy }
    Words { visible: sheet.kind !== "ics"; text: qsTr("The password goes to the keyring of the system, and to this server only.") }
    Words { visible: text !== ""; text: sheet.problem; textFormat: Text.PlainText; color: Theme.danger }
    buttons: [
        PillButton { primary: true; enabled: !sheet.busy; text: sheet.busy ? qsTr("Connecting…") : sheet.kind === "password" ? qsTr("Save") : qsTr("Connect"); onClicked: sheet.send(false) },
        PillButton { enabled: !sheet.busy; text: qsTr("Cancel"); onClicked: sheet.dismiss() }
    ]
}
