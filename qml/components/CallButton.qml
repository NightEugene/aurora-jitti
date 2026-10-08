import QtQuick 2.6
Rectangle {
    id: button
    property string icon: "more"
    property string label: ""
    property bool active: false
    property bool crossed: false
    property color accent: "#246bfe"
    property int badge: 0
    property real iconSize: 28
    property real badgeScale: 1
    property bool heldActivated: false
    signal clicked()
    signal held(string label)
    width: 58; height: 58; radius: 12
    color: !enabled ? "#202329" : active ? accent : "#30343c"
    opacity: enabled ? 1 : 0.45
    Accessible.role: Accessible.Button
    Accessible.name: label
    CallIcon { anchors.centerIn: parent; width: button.iconSize * 1.5; height: width; name: button.icon; crossed: button.crossed }
    Rectangle {
        visible: button.badge > 0
        anchors.right: parent.right; anchors.top: parent.top
        width: Math.max(height, count.implicitWidth + 14*button.badgeScale); height: 36*button.badgeScale; radius: height/2; color: "#246bfe"
        Text { id: count; anchors.centerIn: parent; text: button.badge > 99 ? "99+" : button.badge; color: "white"; font.pixelSize: 24*button.badgeScale; font.weight: Font.DemiBold }
    }
    MouseArea {
        anchors.fill: parent; enabled: button.enabled
        onClicked: if (!button.heldActivated) button.clicked()
        onPressAndHold: { button.heldActivated = true; button.held(button.label) }
        onPressed: { button.heldActivated = false; button.scale = 0.95 }
        onReleased: button.scale = 1
        onCanceled: button.scale = 1
    }
    Behavior on color { ColorAnimation { duration: 120 } }
}
