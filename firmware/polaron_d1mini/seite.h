#pragma once
#include <Arduino.h>

// Grundgeruest der Statusseite. Den Inhalt holt sie alle 4 Sekunden von /inhalt und
// ersetzt ihn nur, wenn er vollstaendig angekommen ist. Kurven kommen von /kurve und
// werden nur bei neuen Messpunkten geladen. Gezeichnet wird alles im Browser.
static const char SEITE[] PROGMEM = R"=====(<!DOCTYPE html><html lang=de><meta charset=utf-8>
<meta name=viewport content="width=device-width"><title>Polaron-Monitor</title>
<style>
:root{color-scheme:light dark;--bg:#fff;--t:#191919;--g:#666;--l:#e7e7e7;--b:#c2c2c2;--s:#257de0;--e:#b00}
@media(prefers-color-scheme:dark){:root{--bg:#191919;--t:#efefef;--g:#9c9c9c;--l:#303030;--b:#474747;--s:#338ced;--e:#ff8a80}}
body{font:17px sans-serif;max-width:32em;margin:2em auto;padding:0 1em;background:var(--bg);color:var(--t)}
button{font:inherit;padding:.5em 1em;margin:.3em 0}
#f{color:var(--e);font-weight:bold}small,.g{color:var(--g)}h3{font-size:1em;margin:1em 0 .3em}
.r{display:grid;grid-template-columns:1.2em 1fr 4.2em 4.6em;gap:.5em;align-items:center;margin:.3em 0;font-size:15px}
.r span:nth-child(n+3){text-align:right;font-variant-numeric:tabular-nums}
.r i{display:block;height:12px;background:var(--l);border-radius:0 4px 4px 0}
.r i b{display:block;height:100%;background:var(--s);border-radius:0 4px 4px 0}
.z,.k{margin:.8em 0}.z p,.k p{margin:.3em 0;font-size:15px}
svg{display:block;width:100%;touch-action:pan-y}svg text{fill:var(--g);font-size:12px}
.k table{font-size:14px;border-spacing:1em 0;text-align:right}.k .w{max-height:15em;overflow:auto}
</style>
<h1>Polaron-Monitor</h1><p id=f></p><div id=i>Lade ...</div>
<script>
const f=document.getElementById('f'),i=document.getElementById('i'),kurven={};let ok=Date.now();
const de=(x,n)=>x.toFixed(n).replace('.',',');
const zeit=s=>Math.floor(s/60)+':'+String(Math.round(s)%60).padStart(2,'0');

function zellen(d){
  const z=d.dataset.z.split(',').map(Number),r=d.dataset.r.split(',').map(Number),a=+d.dataset.a;
  const da=z.filter(x=>x>0);
  let h='';
  if(da.length){
    const hi=Math.max(...da),lo=Math.min(...da),u=lo>=3000?3000:lo>=2000?2000:0,o=Math.max(4350,hi);
    h='<p><b>Zellen</b>'+(da.length>1?': Abweichung '+(hi-lo)+' mV':'')+'</p>';
    z.forEach((x,n)=>{if(x>0)h+='<div class=r><span>'+(n+1)+'</span><i><b style="width:'+Math.max(1,(x-u)/(o-u)*100)+
      '%"></b></i><span>'+de(x/1000,3)+' V</span><span class=g>'+(r[n]?de(r[n]/10,1)+' mΩ':'')+'</span></div>'});
    if(da.length>1&&hi>lo)h+='<p class=g>Höchste: Zelle '+(z.indexOf(hi)+1)+', niedrigste: Zelle '+(z.indexOf(lo)+1)+
      '. Balken von '+de(u/1000,1)+' bis '+de(o/1000,2)+' V.</p>';
  }
  if(a)h+='<p>Innenwiderstand Akku: '+de(a/10,1)+' mΩ</p>';
  d.innerHTML=h;
}

function stufe(x){const p=10**Math.floor(Math.log10(x)),m=x/p;return(m<=1?1:m<=2?2:m<=5?5:10)*p}
function zeichne(k,p,marken){
  const B=Math.max(260,k.clientWidth||320),L=46,R=8,H=110,T=38,G=30,tmax=Math.max(p[p.length-1][0],...marken),t0=p[0][0];
  const x=t=>L+(t-t0)/Math.max(1,tmax-t0)*(B-L-R),hoch=2*(H+T)+G;
  let s='',punkte=[];
  [['Spannung in V',1],['Strom in A',2]].forEach(([name,c],n)=>{
    const w=p.map(q=>q[c]/1000),oben=n*(H+T)+T;
    let a=Math.min(...w),b=Math.max(...w);
    if(c==2)a=Math.min(0,a);
    if(b-a<.05)b=a+.05;
    const st=stufe((b-a)/3),n0=st<.1?2:st<1?(st*10%1>.01?2:1):0;
    a=Math.floor(a/st+1e-6)*st;b=Math.ceil(b/st-1e-6)*st;
    const y=v=>oben+H-(v-a)/(b-a)*H;
    s+='<text x=0 y='+(oben-14)+' style="fill:var(--t)">'+name+'</text>';
    for(let v=a;v<=b+st/2;v+=st)s+='<path d="M'+L+' '+y(v)+'H'+(B-R)+'" stroke="var('+(v==a?'--b':'--l')+
      ')"/><text x='+(L-6)+' y='+(y(v)+4)+' text-anchor=end>'+de(v,n0)+'</text>';
    s+='<path fill=none stroke="var(--s)" stroke-width=2 stroke-linejoin=round d="M'+
      p.map((q,m)=>x(q[0]).toFixed(1)+' '+y(w[m]).toFixed(1)).join('L')+'"/>';
    punkte.push(m=>y(w[m]));
  });
  marken.forEach(m=>{const X=x(m);
    s+='<path stroke="var(--t)" stroke-dasharray="4 3" d="M'+X+' '+T+'V'+(T+H)+'M'+X+' '+(H+2*T)+'V'+(hoch-G)+'"/>'+
      '<text x='+X+' y='+(T-3)+' text-anchor='+(X>B-60?'end':X<L+40?'start':'middle')+' style="fill:var(--t)">Push '+zeit(m)+'</text>'});
  const min=(tmax-t0)/60,ts=Math.max(1,stufe(min/4));
  for(let m=Math.ceil(t0/60/ts)*ts;m*60<=tmax;m+=ts){
    const X=x(m*60);s+='<text x='+X+' y='+(hoch-12)+' text-anchor='+(X>B-30?'end':'middle')+'>'+m+'</text>'}
  s+='<text x=0 y='+(hoch-12)+'>Min.</text><g visibility=hidden><path stroke="var(--g)"/>'+
    '<circle r=4 fill="var(--s)" stroke="var(--bg)" stroke-width=2 /><circle r=4 fill="var(--s)" stroke="var(--bg)" stroke-width=2 /></g>';
  k.innerHTML='<p class=g></p><svg height='+hoch+' viewBox="0 0 '+B+' '+hoch+'" role=img aria-label="Verlauf von Spannung und Strom">'+s+
    '</svg><details><summary>Messpunkte als Tabelle</summary><div class=w><table><tr><th>Zeit<th>V<th>A'+
    p.map(q=>'<tr><td>'+zeit(q[0])+'<td>'+de(q[1]/1000,2)+'<td>'+de(q[2]/1000,2)).join('')+'</table></div></details>';
  const v=k.querySelector('svg'),g=v.querySelector('g'),info=k.querySelector('p');
  const text='Kurve antippen für einzelne Werte';info.textContent=text;
  const zeige=e=>{
    const r=v.getBoundingClientRect(),X=(e.clientX-r.left)/r.width*B;let m=0;
    p.forEach((q,n)=>{if(Math.abs(x(q[0])-X)<Math.abs(x(p[m][0])-X))m=n});
    const P=x(p[m][0]);
    g.setAttribute('visibility','visible');
    g.children[0].setAttribute('d','M'+P+' '+T+'V'+(hoch-G));
    [1,2].forEach(n=>{g.children[n].setAttribute('cx',P);g.children[n].setAttribute('cy',punkte[n-1](m))});
    info.textContent=zeit(p[m][0])+' min: '+de(p[m][1]/1000,2)+' V, '+de(p[m][2]/1000,2)+' A';
  };
  v.onpointermove=v.onpointerdown=zeige;
  v.onpointerleave=e=>{if(e.pointerType=='mouse'){g.setAttribute('visibility','hidden');info.textContent=text}};
}

async function hole(url){
  const a=new AbortController(),t=setTimeout(()=>a.abort(),6000);
  try{const r=await fetch(url,{signal:a.signal,cache:'no-store'});if(!r.ok)throw 0;return await r.text()}
  finally{clearTimeout(t)}
}

async function lade(){
  let neu=[];
  try{
    const h=await hole('/inhalt');
    if(!h.endsWith('<!--ende-->'))throw 0;
    i.innerHTML=h;ok=Date.now();f.textContent='';
    i.querySelectorAll('.z').forEach(zellen);
    i.querySelectorAll('.k').forEach(d=>{
      const a=d.dataset.a,n=d.dataset.n,k=kurven[a]||(kurven[a]={el:document.createElement('div'),n:'0'});
      if(n=='0'){k.n='0';k.el.innerHTML=''}
      d.append(k.el);
      if(n!=k.n)neu.push([a,n,k]);
    });
  }catch(e){
    f.textContent='Keine Verbindung zum D1 Mini seit '+Math.round((Date.now()-ok)/1000)+' Sekunden. Die Anzeige ist veraltet.';
  }
  for(const [a,n,k] of neu)try{
    const {p,m}=JSON.parse(await hole('/kurve?a='+a));
    if(p.length>1){
      const auf=k.el.querySelector('details[open]');
      zeichne(k.el,p,m);k.n=n;
      if(auf)k.el.querySelector('details').open=true;
    }
  }catch(e){}
  setTimeout(lade,4000);
}
lade();
</script></html>)=====";

// Update per WLAN. Prueft die Datei schon im Browser und wartet auf den Neustart.
static const char UPDATE_SEITE[] PROGMEM = R"=====(<!DOCTYPE html><html lang=de><meta charset=utf-8>
<meta name=viewport content="width=device-width"><title>Polaron-Monitor: Firmware</title>
<style>:root{color-scheme:light dark}body{font:17px sans-serif;max-width:32em;margin:2em auto;padding:0 1em}
button,input{font:inherit;margin:.3em 0;max-width:100%}button{padding:.5em 1em}progress{width:100%}</style>
<h1>Firmware aktualisieren</h1><p>Installiert: <b id=v>...</b></p>
<p>Datei mit der Endung .bin auswählen. In der Arduino IDE entsteht sie mit „Sketch“, „Kompilierte Binärdatei exportieren“.</p>
<input type=file id=d><p><button id=b disabled>Aktualisieren</button></p>
<progress id=p max=100 value=0 hidden></progress><p id=m role=status></p><p><a href=/einstellungen>Zurück zu den Einstellungen</a></p>
<script>
const $=x=>document.getElementById(x),sag=t=>$('m').textContent=t;let info,datei,laeuft=false;
async function version(ms){
  const a=new AbortController(),t=setTimeout(()=>a.abort(),ms);
  try{const r=await fetch('/version',{signal:a.signal,cache:'no-store'});if(!r.ok)throw 0;return await r.json()}
  finally{clearTimeout(t)}
}
async function start(){
  try{info=await version(6000);$('v').textContent='Version '+info.version;if(info.sperre)sag(info.sperre)}
  catch(e){sag('Keine Verbindung zum D1 Mini. Bitte die Seite neu laden.')}
}
$('d').onchange=async()=>{
  datei=null;$('b').disabled=true;const f=$('d').files[0];if(!f)return;
  if(!info)return sag('Keine Verbindung zum D1 Mini. Bitte die Seite neu laden.');
  if(f.size>info.platz)return sag('Die Datei ist zu groß für den freien Speicher.');
  const b=new Uint8Array(await f.arrayBuffer()),n=new TextDecoder('latin1').decode(b).match(/~POLARON-D1MINI~V([0-9.]+)~/);
  if(b[0]!=0xE9||!n)return sag('Das ist keine Firmware für den Polaron-Monitor (ab Version 11).');
  datei=f;$('b').disabled=false;sag('Die Datei enthält Version '+n[1]+'.');
};
$('b').onclick=()=>{
  if(!datei||laeuft)return;
  laeuft=true;$('b').disabled=$('d').disabled=true;$('p').hidden=false;sag('Wird übertragen. Lader und Seite bitte anlassen.');
  const x=new XMLHttpRequest(),f=new FormData();f.append('firmware',datei);
  x.open('POST','/update');x.setRequestHeader('X-Polaron','1');x.timeout=180000;
  x.upload.onprogress=e=>{if(e.lengthComputable)$('p').value=e.loaded/e.total*100};
  const fehler=t=>{laeuft=false;$('b').disabled=$('d').disabled=false;$('p').hidden=true;sag(t)};
  x.onerror=x.ontimeout=()=>fehler('Übertragung abgebrochen. Die bisherige Version bleibt installiert. Bitte noch einmal versuchen.');
  x.onload=()=>x.status==200?warte():fehler(x.responseText||'Fehler '+x.status);
  x.send(f);
};
async function warte(){
  sag('Übertragen. Der D1 Mini startet neu ...');
  const bis=Date.now()+90000;await new Promise(r=>setTimeout(r,4000));
  while(Date.now()<bis){
    try{const n=await version(4000);
      if(n.start!=info.start){$('v').textContent='Version '+n.version;$('p').hidden=true;return sag('Fertig. Version '+n.version+' läuft.')}
    }catch(e){}
    await new Promise(r=>setTimeout(r,2000));
  }
  sag('Der D1 Mini meldet sich nicht. Bitte den Lader aus- und wieder einschalten. Hilft das nicht, die Firmware per USB aufspielen.');
}
start();
</script></html>)=====";
