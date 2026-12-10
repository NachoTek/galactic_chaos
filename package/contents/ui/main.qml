import QtQuick
import org.kde.plasma.plasmoid

// Modest per-containment preview; this is not a shared World simulation.
WallpaperItem {
    id: root
    property real elapsed: 0
    Timer { interval: 33; running: true; repeat: true; onTriggered: { root.elapsed += 0.033; canvas.requestPaint() } }
    Canvas {
        id: canvas
        anchors.fill: parent
        onPaint: {
            var c=getContext("2d"),w=width,h=height,t=root.elapsed,cx=w*.5,cy=h*.51
            c.reset(); c.fillStyle="#07111f"; c.fillRect(0,0,w,h)
            for(var i=0;i<72;i++) {
                var f=i/72,a=f*19.5+t*(.25+f*.4),r=10+f*Math.min(w,h)*.39
                c.beginPath(); c.fillStyle=i%9===0?"#fff0b0":"#83d9ff"; c.globalAlpha=.5+.5*Math.sin(t*3+i)
                c.arc(cx+Math.cos(a)*r,cy+Math.sin(a)*r*.57,i%9===0?2:1.25,0,Math.PI*2); c.fill()
            }
            c.globalAlpha=1; c.beginPath(); c.fillStyle="#ffd66b"; c.shadowColor="#ffb43b"; c.shadowBlur=24
            c.arc(cx,cy,8,0,Math.PI*2); c.fill(); c.shadowBlur=0
        }
    }
}
