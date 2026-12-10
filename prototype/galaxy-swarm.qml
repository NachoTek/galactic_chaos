// THROWAWAY VISUAL PROTOTYPE — variant A: one Galaxy around a Central mass.
import QtQuick
import QtQuick.Window

Window {
    id: win
    width: 960; height: 640; visible: true
    color: "#07111f"; title: "Galactic Chaos prototype — A: Galaxy swarm"
    property real tick: 0
    property int starCount: 96
    Timer { interval: 33; running: true; repeat: true; onTriggered: { win.tick += 0.033; canvas.requestPaint() } }
    Canvas {
        id: canvas; anchors.fill: parent
        onPaint: {
            var c = getContext("2d"), w = width, h = height
            c.reset(); c.fillStyle = "#07111f"; c.fillRect(0,0,w,h)
            var cx=w*.5, cy=h*.51, t=win.tick
            for (var i=0;i<win.starCount;i++) {
                var f=i/win.starCount, a=f*19.5+t*(.25+f*.4), r=15+f*Math.min(w,h)*.39
                var x=cx+Math.cos(a)*r, y=cy+Math.sin(a)*r*.57
                c.beginPath(); c.fillStyle=i%9===0?"#fff0b0":"#83d9ff"; c.globalAlpha=.5+(.5*Math.sin(t*3+i)); c.arc(x,y,i%9===0?2.2:1.35,0,Math.PI*2); c.fill()
            }
            c.globalAlpha=1; c.beginPath(); c.fillStyle="#ffd66b"; c.shadowColor="#ffb43b"; c.shadowBlur=25; c.arc(cx,cy,10,0,Math.PI*2); c.fill(); c.shadowBlur=0
        }
    }
    Rectangle { anchors.left: parent.left; anchors.top: parent.top; anchors.margins: 16; color:"#99101d2c"; radius:6; width:280; height:66
        Text { anchors.fill:parent; anchors.margins:10; color:"#d9efff"; font.pixelSize:14; text:"PROTOTYPE A · Galaxy swarm\nStars: 96   Cosmic dust: 72%   Cycle: formation" }
    }
}
