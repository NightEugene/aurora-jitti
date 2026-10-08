import QtQuick 2.6
import QtGraphicalEffects 1.0
Rectangle {
    id: avatar
    property string name: ""
    property string imageSource: ""
    property string initials: {
        var clean = name.replace(/\([^)]*\)/g, " ").replace(/\[[^\]]*\]/g, " ").trim()
        var parts = clean.split(/\s+/)
        return parts.length > 1 ? (parts[0].charAt(0) + parts[1].charAt(0)).toUpperCase()
                                : clean.charAt(0).toUpperCase()
    }
    property color avatarColor: {
        var colors = ["#7045a0", "#316a9c", "#b75b4d", "#278578", "#8b5a94", "#ad7737"]
        var hash = 0
        for (var i=0; i<name.length; i++) hash = (hash + name.charCodeAt(i)) % colors.length
        return colors[hash]
    }
    radius: width / 2; color: avatarColor
    Image {
        id: photo; anchors.fill: parent; source: avatar.imageSource
        asynchronous: true; sourceSize.width: 256; sourceSize.height: 256
        fillMode: Image.PreserveAspectCrop; visible: false
    }
    Rectangle { id: mask; anchors.fill: parent; radius: width/2; visible: false }
    OpacityMask { anchors.fill: parent; source: photo; maskSource: mask; visible: photo.status === Image.Ready }
    Text { visible: photo.status !== Image.Ready; anchors.centerIn: parent; text: avatar.initials || "?"; color: "white"; font.pixelSize: parent.width * 0.37; font.weight: Font.Medium }
}
