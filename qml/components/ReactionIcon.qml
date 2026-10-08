import QtQuick 2.6

Item {
    id: root
    property string reactionKey: ""
    property bool animated: false

    Image {
        anchors.centerIn: parent
        width: parent.width * 0.90
        height: parent.height * 0.90
        source: root.reactionKey.length ? "qrc:/assets/reactions/" + root.reactionKey + ".png" : ""
        sourceSize.width: 128
        sourceSize.height: 128
        fillMode: Image.PreserveAspectFit
        smooth: true
        scale: root.animated ? 1.2 : 1
        Behavior on scale { NumberAnimation { duration: 100; easing.type: Easing.OutQuad } }
    }
}
