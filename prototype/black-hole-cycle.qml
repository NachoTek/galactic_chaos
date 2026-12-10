// THROWAWAY VISUAL PROTOTYPE — variant C: Black hole endgame and Cycle restart.
import QtQuick
import QtQuick.Window
Window { id:win; width:960;height:640;visible:true;color:"#07111f";title:"Galactic Chaos prototype — C: endgame";property real tick:0
 Timer{interval:33;running:true;repeat:true;onTriggered:{win.tick+=.033;canvas.requestPaint()}}
 Canvas{id:canvas;anchors.fill:parent;onPaint:{var c=getContext("2d"),w=width,h=height,t=win.tick,phase=t%12,black=phase<8;c.reset();c.fillStyle="#07111f";c.fillRect(0,0,w,h);var cx=w*.5,cy=h*.5;if(phase>7&&phase<9){c.fillStyle="rgba(255,180,70,"+(1-Math.abs(phase-8))*.55+")";c.fillRect(0,0,w,h)}for(var i=0;i<54;i++){var a=i*2.399+t*(.25+i%5*.015),r=35+(i*17+Math.sin(t+i)*18)%180;if(black)r=Math.max(18,r-(phase/8)*110);var x=cx+Math.cos(a)*r,y=cy+Math.sin(a)*r*.7;c.beginPath();c.fillStyle=i%8===0?"#ffca76":"#90dfff";c.globalAlpha=.75;c.arc(x,y,1.6,0,6.28);c.fill()}c.globalAlpha=1;c.beginPath();c.fillStyle=black?"#03040a":"#fff0af";c.shadowColor=black?"#8b4cff":"#fff0af";c.shadowBlur=black?28:20;c.arc(cx,cy,black?16:32,0,6.28);c.fill();c.shadowBlur=0}}
 Rectangle{anchors.left:parent.left;anchors.top:parent.top;anchors.margins:16;color:"#99101d2c";radius:6;width:320;height:66;Text{anchors.fill:parent;anchors.margins:10;color:"#d9efff";font.pixelSize:14;text:"PROTOTYPE C · Black hole endgame\nStars: 54   Cosmic dust: 8%   Cycle: feeding → restart"}}
}
