#pragma once
#include <Arduino.h>

// Grundgeruest der Statusseite. Den Inhalt holt sie alle 4 Sekunden von /inhalt und
// ersetzt ihn nur, wenn er vollstaendig angekommen ist.
static const char SEITE[] PROGMEM = R"=====(<!DOCTYPE html><html lang=de><meta charset=utf-8>
<meta name=viewport content="width=device-width"><title>Polaron</title>
<style>body{font:17px sans-serif;max-width:32em;margin:2em auto;padding:0 1em}
button{font:inherit;padding:.5em 1em;margin:.3em 0}#f{color:#b00;font-weight:bold}small{color:#555}</style>
<h1>Polaron</h1><p id=f></p><div id=i>Lade ...</div>
<script>
const f=document.getElementById('f'),i=document.getElementById('i');let ok=Date.now();
async function lade(){
  const a=new AbortController(),t=setTimeout(()=>a.abort(),6000);
  try{
    const h=await(await fetch('/inhalt',{signal:a.signal,cache:'no-store'})).text();
    if(!h.endsWith('<!--ende-->'))throw 0;
    i.innerHTML=h;ok=Date.now();f.textContent='';
  }catch(e){
    f.textContent='Keine Verbindung zum D1 Mini seit '+Math.round((Date.now()-ok)/1000)+' Sekunden. Die Anzeige ist veraltet.';
  }
  clearTimeout(t);setTimeout(lade,4000);
}
lade();
</script></html>)=====";
