import QtQuick 2.6
Canvas {
    id: icon
    property string name: "more"
    property color ink: "white"
    property bool crossed: false
    onNameChanged: requestPaint()
    onInkChanged: requestPaint()
    onCrossedChanged: requestPaint()
    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()
    onPaint: {
        var c = getContext("2d")
        c.reset()
        c.scale(width / 24, height / 24)
        c.strokeStyle = ink; c.fillStyle = ink; c.lineWidth = 1.7
        c.lineCap = "round"; c.lineJoin = "round"
        function line(x,y,a,b) { c.beginPath(); c.moveTo(x,y); c.lineTo(a,b); c.stroke() }
        function circle(x,y,r) { c.beginPath(); c.arc(x,y,r,0,2*Math.PI); c.stroke() }
        function box(x,y,w,h) { c.beginPath(); c.rect(x,y,w,h); c.stroke() }
        if (name === "mic") {
            c.beginPath(); c.moveTo(9,11); c.lineTo(9,5); c.arc(12,5,3,Math.PI,0); c.lineTo(15,11); c.arc(12,11,3,0,Math.PI); c.stroke()
            c.beginPath(); c.moveTo(6,10); c.lineTo(6,11); c.arc(12,11,6,Math.PI,0,true); c.lineTo(18,10); c.stroke()
            line(12,17,12,21); line(9,21,15,21)
        } else if (name === "camera") {
            box(3,6,12,12); c.beginPath(); c.moveTo(15,9); c.lineTo(21,6); c.lineTo(21,18); c.lineTo(15,15); c.stroke()
        } else if (name === "chat") {
            c.beginPath(); c.moveTo(4,4); c.lineTo(20,4); c.lineTo(20,16); c.lineTo(11,16); c.lineTo(6,21); c.lineTo(6,16); c.lineTo(4,16); c.closePath(); c.stroke()
            line(8,8,16,8); line(8,12,14,12)
        } else if (name === "people") {
            circle(9,7,3); circle(18,8,2.5)
            c.beginPath(); c.moveTo(3,19); c.bezierCurveTo(3,11,15,11,15,19); c.stroke()
            c.beginPath(); c.moveTo(16,13); c.bezierCurveTo(20,12,23,15,22,19); c.stroke()
        } else if (name === "leave") {
            c.beginPath(); c.moveTo(3,15); c.bezierCurveTo(6,7,18,7,21,15); c.lineTo(17,17); c.lineTo(16,13); c.lineTo(8,13); c.lineTo(7,17); c.closePath(); c.stroke()
        } else if (name === "hand") {
            c.beginPath(); c.moveTo(7,13); c.lineTo(7,5); c.bezierCurveTo(7,3,10,3,10,5); c.lineTo(10,12); c.moveTo(10,5); c.lineTo(10,3); c.bezierCurveTo(10,1,13,1,13,3); c.lineTo(13,12); c.moveTo(13,5); c.bezierCurveTo(13,3,16,3,16,5); c.lineTo(16,12); c.moveTo(16,8); c.bezierCurveTo(16,6,19,6,19,8); c.lineTo(19,15); c.bezierCurveTo(19,24,10,24,7,19); c.lineTo(3,13); c.bezierCurveTo(2,10,5,10,7,13); c.stroke()
        } else if (name === "send") {
            c.beginPath(); c.moveTo(3,3); c.lineTo(22,12); c.lineTo(3,21); c.lineTo(7,12); c.closePath(); c.stroke(); line(7,12,15,12)
        } else if (name === "close") {
            line(6,6,18,18); line(18,6,6,18)
        } else if (name === "settings") {
            circle(12,12,6); circle(12,12,2)
            for (var i=0;i<8;i++) { var a=i*Math.PI/4; line(12+6*Math.cos(a),12+6*Math.sin(a),12+9*Math.cos(a),12+9*Math.sin(a)) }
        } else if (name === "screen") {
            box(2,4,20,14); line(12,18,12,22); line(8,22,16,22)
        } else if (name === "smile") {
            circle(12,12,9); circle(9,9,0.6); circle(15,9,0.6)
            c.beginPath(); c.arc(12,12,5,0.2,Math.PI-0.2); c.stroke()
        } else {
            circle(5,12,1.2); circle(12,12,1.2); circle(19,12,1.2)
        }
        if (crossed) { c.strokeStyle = "#15171b"; c.lineWidth=4; line(3,21,21,3); c.strokeStyle=ink; c.lineWidth=1.7; line(3,21,21,3) }
    }
}
