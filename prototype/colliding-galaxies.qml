// THROWAWAY VISUAL PROTOTYPE — variant B: colliding Galaxies.
import QtQuick
import QtQuick.Window
Window { id: win; width:960; height:640; visible:true; color:"#07111f"; title:"Galactic Chaos prototype — B: collision"; property real tick:0
 Timer { interval:33; running:true; repeat:true; onTriggered:{win.tick+=.033; canvas.requestPaint()} }
 Canvas { id:canvas; anchors.fill:parent; onPaint:{var c=getContext("2d"),w=width,h=height,t=win.tick;c.reset();c.fillStyle="#07111f";c.fillRect(0,0,w,h);for(var g=0;g<2;g++){var gx=w*(g===0?.29:.71)+(g===0?1:-1)*Math.sin(t*.7)*w*.12,gy=h*.5;for(var i=0;i<68;i++){var f=i/68,a=f*16+t*(.2+f*.2)+(g?Math.PI:0),r=10+f*120;var x=gx+Math.cos(a)*r,y=gy+Math.sin(a)*r*.65;c.beginPath();c.fillStyle=i%7===0?"#ffc978":(g?"#d69cff":"#73d9ff");c.globalAlpha=.7;c.arc(x,y,1.5,0,6.28);c.fill()} } c.globalAlpha=1;var p=(t%5)/5;c.fillStyle="rgba(255,210,120,"+(1-p)*.5+")";c.beginPath();c.arc(w/2,h/2,18+p*65,0,6.28);c.fill()} }
 Rectangle {anchors.left:parent.left;anchors.top:parent.top;anchors.margins:16;color:"#99101d2c";radius:6;width:320;height:66;Text{anchors.fill:parent;anchors.margins:10;color:"#d9efff";font.pixelSize:14;text:"PROTOTYPE B · colliding Galaxies\nStars: 136   Cosmic dust: 54%   Cycle: scattering"}}
}
