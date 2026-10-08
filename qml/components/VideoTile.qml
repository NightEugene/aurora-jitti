import QtQuick 2.6
Rectangle {
    id: tile
    property string sourceKey: ""
    property string title: ""
    property string avatarUrl: ""
    property int sequence: 0
    property bool selected: false
    property bool mirrored: false
    property bool showCaption: true
    signal clicked()
    color: "#1c1f25"; radius: 10; clip: true
    border.width: selected ? 2 : 0; border.color: "#4b8cff"
    Avatar { anchors.centerIn: parent; width: Math.min(parent.width, parent.height)*0.55; height: width; name: tile.title; imageSource: tile.avatarUrl; visible: !video.visible }
    Image {
        id: video; anchors.fill: parent; anchors.margins: tile.border.width
        visible: tile.sourceKey.length > 0
        source: visible ? "image://jitsi-video/" + tile.sourceKey + "?seq=" + tile.sequence : ""
        cache: false; fillMode: Image.PreserveAspectFit; mirror: tile.mirrored
    }
    Rectangle {
        visible: tile.showCaption; anchors.bottom: parent.bottom; anchors.left: parent.left; anchors.right: parent.right
        height: caption.implicitHeight + 14; color: "#b0000000"
        Text { id: caption; anchors.centerIn: parent; width: parent.width-16; text: tile.title; color: "white"; font.pixelSize: Math.max(14, tile.width / 12); elide: Text.ElideRight }
    }
    MouseArea { anchors.fill: parent; onClicked: tile.clicked() }
}
