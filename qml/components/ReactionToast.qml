import QtQuick 2.6

// Jitsi reaction trajectory: rise for 70%, pause to 75%, drift and fade to 100%.
// Source: jitsi-meet/css/_reactions-menu.scss (Apache-2.0).
Item {
    id: root
    signal started(string key)
    property real unit: 1
    property int serial: 0
    readonly property int activeCount: particles.count
    visible: activeCount > 0

    function show(name, key) {
        if (["like", "clap", "laugh", "surprised", "boo", "silence", "love"].indexOf(key) < 0) return
        if (particles.count >= 50) particles.remove(0)
        var first = serial % 21 === 0
        var apex = first ? 40 : Math.random() * 200 - 100
        particles.append({ key: key, born: Date.now(),
            startX: first ? 20 : Math.random() * 30,
            startY: first ? 0 : Math.random() * 50 - 40,
            apexX: apex, apexFraction: first ? 0.70 : 0.65 + Math.random() * 0.10,
            endX: first ? 140 : (apex < 0 ? -1 : 1) * (150 + Math.random() * 50),
            endFraction: first ? 0.50 : 0.40 + Math.random() * 0.10 })
        serial++
        started(key)
    }
    function clear() {
        particles.clear()
        serial = 0
    }

    ListModel { id: particles }
    // Remove only after animations have finished, avoiding destruction in their callbacks.
    Timer {
        interval: 100
        repeat: true
        running: root.activeCount > 0
        onTriggered: {
            var now = Date.now()
            for (var i = particles.count - 1; i >= 0; --i)
                if (now - particles.get(i).born >= 5100) particles.remove(i)
        }
    }
    Repeater {
        model: particles
        delegate: Item {
            id: particle
            property real travelX: 0
            property real travelY: 0
            // Travel distance follows the available conference area.
            property real flightHeight: root.height
            width: 36 * root.unit
            height: width
            x: root.width / 2 - width / 2 + model.startX * root.unit + travelX
            y: root.height - height + model.startY * root.unit + travelY
            scale: 0.6
            ReactionIcon { anchors.fill: parent; reactionKey: model.key }
            SequentialAnimation {
                running: true
                ParallelAnimation {
                    NumberAnimation { target: particle; property: "travelX"; to: model.apexX * root.unit; duration: 3500; easing.type: Easing.InOutQuad }
                    NumberAnimation { target: particle; property: "travelY"; to: -model.apexFraction * particle.flightHeight; duration: 3500; easing.type: Easing.InOutQuad }
                    NumberAnimation { target: particle; property: "scale"; to: 1.5; duration: 3500; easing.type: Easing.InOutQuad }
                }
                PauseAnimation { duration: 250 }
                ParallelAnimation {
                    NumberAnimation { target: particle; property: "travelX"; to: model.endX * root.unit; duration: 1250; easing.type: Easing.InOutQuad }
                    NumberAnimation { target: particle; property: "travelY"; to: -model.endFraction * particle.flightHeight; duration: 1250; easing.type: Easing.InOutQuad }
                    NumberAnimation { target: particle; property: "scale"; to: 1; duration: 1250; easing.type: Easing.InOutQuad }
                    NumberAnimation { target: particle; property: "opacity"; to: 0; duration: 1250; easing.type: Easing.InOutQuad }
                }
            }
        }
    }
}
