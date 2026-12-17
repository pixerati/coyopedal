#pragma once

// The model manager page served by the maintenance captive portal
// (model_portal.cpp). One self-contained document: no external fonts,
// scripts or images, because the phone has no internet while it is joined
// to the pedal's own network.
static const char kModelPortalPage[] = R"HTML(<!doctype html>
<html lang="en"><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="color-scheme" content="dark">
<title>CoyoPedal</title>
<style>
:root{--bg:#0d0e10;--panel:#16181c;--line:#262a31;--text:#eceae6;--dim:#8d929b;--amber:#f2a541;--amber2:#ffcf87;--bad:#ff6b5e;--ok:#6fd39a;--r:16px}
*{box-sizing:border-box}
html,body{margin:0;background:radial-gradient(1200px 600px at 50% -200px,#2a2015 0,var(--bg) 60%) fixed;color:var(--text);font:15px/1.45 -apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif;-webkit-font-smoothing:antialiased}
main{max-width:560px;margin:0 auto;padding:28px 18px calc(40px + env(safe-area-inset-bottom))}
header{display:flex;align-items:center;gap:14px;margin-bottom:22px}
.logo{width:44px;height:44px;border-radius:13px;background:linear-gradient(145deg,var(--amber2),var(--amber) 55%,#b8681a);display:grid;place-items:center;box-shadow:0 8px 28px #f2a54133}
.logo svg{width:24px;height:24px}
h1{font-size:21px;font-weight:650;letter-spacing:-.01em;margin:0}
.sub{color:var(--dim);font-size:13px}
.card{background:linear-gradient(180deg,#1a1c21,var(--panel));border:1px solid var(--line);border-radius:var(--r);padding:18px;margin-bottom:16px}
.meter{display:flex;justify-content:space-between;align-items:baseline;margin-bottom:10px}
.meter b{font-size:15px}.meter span{color:var(--dim);font-size:13px}
.slots{display:flex;gap:5px}
.slot{flex:1;height:7px;border-radius:4px;background:#2a2e36;transition:background .3s}
.slot.on{background:linear-gradient(90deg,var(--amber),var(--amber2))}
#drop{display:block;border:1.5px dashed #3a3f48;border-radius:var(--r);padding:28px 18px;text-align:center;cursor:pointer;transition:border-color .2s,background .2s}
#drop:hover,#drop.over{border-color:var(--amber);background:#f2a5410d}
#drop strong{display:block;font-size:16px;margin:8px 0 2px}
#drop small{color:var(--dim)}
#drop svg{width:34px;height:34px;color:var(--amber)}
input[type=file]{display:none}
.job{margin-top:14px;display:none}
.job.show{display:block}
.jobname{display:flex;justify-content:space-between;font-size:13px;color:var(--dim);margin-bottom:7px}
.bar{height:6px;border-radius:3px;background:#2a2e36;overflow:hidden}
.bar i{display:block;height:100%;width:0;background:linear-gradient(90deg,var(--amber),var(--amber2));transition:width .2s}
.bar.busy i{width:35%!important;animation:slide 1.1s ease-in-out infinite}
@keyframes slide{0%{transform:translateX(-100%)}100%{transform:translateX(290%)}}
h2{font-size:13px;font-weight:600;color:var(--dim);text-transform:uppercase;letter-spacing:.08em;margin:24px 4px 10px}
ul{list-style:none;margin:0;padding:0}
li{display:flex;align-items:center;gap:12px;padding:13px 4px;border-top:1px solid var(--line)}
li:first-child{border-top:0}
.dot{width:34px;height:34px;flex:none;border-radius:10px;background:#23262c;display:grid;place-items:center;color:var(--amber);font-weight:700;font-size:13px}
.meta{flex:1;min-width:0}
.meta b{display:block;font-weight:560;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.meta small{color:var(--dim);font-size:12px;font-family:ui-monospace,Menlo,monospace}
button{font:inherit;border:0;cursor:pointer;border-radius:11px;padding:9px 14px;color:var(--text);background:#262a31;transition:background .15s,transform .1s}
button:active{transform:scale(.97)}
button.del{background:transparent;color:var(--dim);padding:8px 10px}
button.del:hover{color:var(--bad);background:#ff6b5e14}
button.del.confirm{color:#fff;background:var(--bad)}
.empty{color:var(--dim);text-align:center;padding:18px 0 8px}
.primary{width:100%;padding:14px;font-weight:600;color:#1b1206;background:linear-gradient(180deg,var(--amber2),var(--amber));box-shadow:0 8px 26px #f2a54126}
.note{color:var(--dim);font-size:12.5px;text-align:center;margin-top:10px}
#toast{position:fixed;left:50%;bottom:calc(22px + env(safe-area-inset-bottom));transform:translate(-50%,30px);opacity:0;background:#23262c;border:1px solid var(--line);padding:11px 16px;border-radius:12px;font-size:14px;transition:all .25s;max-width:90vw;box-shadow:0 10px 30px #0008}
#toast.show{opacity:1;transform:translate(-50%,0)}
#toast.bad{border-color:#ff6b5e66;color:#ffb3ab}#toast.ok{border-color:#6fd39a55}
.tabs{display:flex;background:var(--panel);border:1px solid var(--line);border-radius:14px;padding:4px;margin-bottom:16px;position:sticky;top:8px;z-index:2}
.tabs button{flex:1;background:transparent;color:var(--dim);font-weight:600;padding:11px 0}
.tabs button.on{background:var(--amber);color:#1b1206}
.tab{display:none}.tab.on{display:block}
.row{display:flex;align-items:center;gap:8px;padding:10px 4px;border-top:1px solid var(--line)}
.row:first-child{border-top:0}
.row .num{color:var(--dim);width:22px;text-align:right;flex:none;font-size:13px}
.row .grow{flex:1;min-width:0}
.row .name{display:block;font-weight:600;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;cursor:pointer}
.row .amp{color:var(--dim);font-size:12px}
.mv{background:transparent;color:var(--dim);padding:8px 7px;font-size:13px}
.mv:disabled{opacity:.25}
input[type=text],select,textarea{font:inherit;color:var(--text);background:#23262c;border:1px solid #30353d;border-radius:10px;padding:9px 10px;width:100%}
select{color:var(--amber2);padding:9px 6px}
textarea{min-height:90px;resize:vertical;font-size:14px}
.song{display:grid;grid-template-columns:22px 1fr;gap:8px;align-items:start;padding:10px 0;border-top:1px solid var(--line)}
.song .num{padding-top:10px}
.song:first-child{border-top:0}
.song .fields{display:flex;flex-direction:column;gap:6px}
.song .ctl{display:flex;align-items:center;gap:2px}
.song .ctl select{flex:1;min-width:0}
.switch{display:flex;justify-content:space-between;align-items:center}
.tog{width:50px;height:30px;border-radius:15px;background:#30353d;position:relative;padding:0;flex:none}
.tog:after{content:"";position:absolute;left:3px;top:3px;width:24px;height:24px;border-radius:50%;background:#fff;transition:left .2s}
.tog.on{background:var(--amber)}.tog.on:after{left:23px}
.add{width:100%;background:transparent;border:1.5px dashed #3a3f48;color:var(--amber);padding:12px;margin-top:10px}
.hint{color:var(--dim);font-size:12.5px;margin:0 0 10px}
.warn{color:var(--bad);font-size:12px}
</style></head><body><main>
<header>
 <div class="logo"><svg viewBox="0 0 24 24" fill="none" stroke="#1b1206" stroke-width="2.2" stroke-linecap="round"><path d="M3 12h3l2-6 4 12 3-9 2 3h4"/></svg></div>
 <div><h1>CoyoPedal</h1><div class="sub" id="dev">Model manager</div></div>
</header>

<nav class="tabs"><button data-tab="models" class="on">Models</button><button data-tab="presets">Presets</button><button data-tab="setlist">Setlist</button></nav>

<div class="tab on" id="tab-models">
<section class="card">
 <div class="meter"><b>Imported models</b><span id="count">&ndash;</span></div>
 <div class="slots" id="slots"></div>
</section>

<section class="card">
 <label id="drop" for="file">
  <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M12 16V4M7 9l5-5 5 5"/><path d="M4 16v3a1 1 0 0 0 1 1h14a1 1 0 0 0 1-1v-3"/></svg>
  <strong>Add NAM models</strong>
  <small>Tap to choose or drop .nam files. Standard (A2-Full) captures only.</small>
 </label>
 <input type="file" id="file" accept=".nam,.namb,application/json" multiple>
 <div class="job" id="job">
  <div class="jobname"><span id="jobname"></span><span id="jobstate"></span></div>
  <div class="bar" id="bar"><i id="fill"></i></div>
 </div>
</section>

<h2>On the pedal</h2>
<section class="card"><ul id="list"><li class="empty">Loading&hellip;</li></ul></section>
</div>

<div class="tab" id="tab-presets">
<p class="hint">Tap a name to rename it. Arrows reorder the list the pedal steps through. Changes save straight away.</p>
<section class="card" id="presets"><div class="empty">Loading&hellip;</div></section>
</div>

<div class="tab" id="tab-setlist">
<section class="card switch"><div><b>Use the setlist on stage</b><div class="sub">Right knob and stomp step through the songs</div></div><button class="tog" id="slon" aria-label="Setlist on"></button></section>
<section class="card" id="songs"></section>
<button class="add" id="addsong">+ Add song</button>
<h2>Paste a list</h2>
<section class="card"><p class="hint">One song per line, as <b>Song - Preset</b>. Replaces the songs above.</p><textarea id="paste" placeholder="Creep - Clean Strum&#10;Wonderwall - Clean Strum"></textarea><button id="usepaste" style="margin-top:8px">Use this list</button></section>
<button class="primary" id="savesl">Save setlist to the pedal</button>
<div class="note" id="slnote"></div>
</div>

<button class="primary" id="pedal">Done &mdash; back to the pedal</button>
<div class="note">New models, preset changes and the setlist take effect when the pedal restarts.</div>
</main>
<div id="toast"></div>
<script>
const $=s=>document.querySelector(s);let models=[],slots=9,busy=false;
function toast(t,k){const e=$('#toast');e.textContent=t;e.className='show '+(k||'');clearTimeout(e.t);e.t=setTimeout(()=>e.className='',3800)}
function esc(s){return s.replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]))}
function render(){
 $('#count').textContent=models.length+' of '+slots+' slots';
 $('#slots').innerHTML=Array.from({length:slots},(_,i)=>'<div class="slot'+(i<models.length?' on':'')+'"></div>').join('');
 $('#list').innerHTML=models.length?models.map(m=>'<li><div class="dot">'+esc(m.name.slice(0,2).toUpperCase())+'</div><div class="meta"><b>'+esc(m.name)+'</b><small>'+esc(m.id)+'</small></div><button class="del" data-id="'+esc(m.id)+'">Delete</button></li>').join(''):'<li class="empty">No imported models yet.</li>';
}
async function load(){try{const r=await fetch('/api/models');const j=await r.json();models=j.models;slots=j.slots||9;if(j.device)$('#dev').textContent=j.device;render()}catch(e){toast('Could not reach the pedal','bad')}}
function stem(n){return n.replace(/\.(nam|namb|json)$/i,'')}
function makeId(n){let b=stem(n).toLowerCase().replace(/[^a-z0-9_-]+/g,'-').replace(/^-+|-+$/g,'').slice(0,20)||'model';let id=b,k=2;const ids=new Set(models.map(m=>m.id));while(ids.has(id))id=b.slice(0,20-String(k).length)+'-'+k++;return id}
function makeName(n){return stem(n).replace(/[^\x20-\x7e]/g,'').trim().slice(0,31)||'Model'}
function upload(f){return new Promise(res=>{
 const id=makeId(f.name),x=new XMLHttpRequest();
 $('#job').classList.add('show');$('#jobname').textContent=makeName(f.name);$('#jobstate').textContent='Uploading';$('#bar').classList.remove('busy');$('#fill').style.width='0';
 x.open('POST','/api/models?id='+encodeURIComponent(id));x.setRequestHeader('X-Model-Name',makeName(f.name));
 x.upload.onprogress=e=>{if(e.lengthComputable)$('#fill').style.width=(100*e.loaded/e.total)+'%'};
 x.upload.onload=()=>{$('#jobstate').textContent='Tuning on the pedal';$('#bar').classList.add('busy')};
 x.onload=()=>{$('#bar').classList.remove('busy');if(x.status==200){$('#fill').style.width='100%';$('#jobstate').textContent='Saved';toast(makeName(f.name)+' saved','ok')}else{$('#jobstate').textContent='Failed';toast(x.responseText||('Error '+x.status),'bad')}res()};
 x.onerror=()=>{$('#jobstate').textContent='Failed';toast('Connection lost during upload','bad');res()};
 x.send(f)})}
async function addFiles(files){if(busy)return;busy=true;for(const f of files){if(models.length>=slots){toast('Storage is full. Delete a model first.','bad');break}await upload(f);await load()}busy=false;setTimeout(()=>$('#job').classList.remove('show'),2500)}
$('#file').onchange=e=>{addFiles([...e.target.files]);e.target.value=''};
const d=$('#drop');['dragenter','dragover'].forEach(t=>d.addEventListener(t,e=>{e.preventDefault();d.classList.add('over')}));
['dragleave','drop'].forEach(t=>d.addEventListener(t,e=>{e.preventDefault();d.classList.remove('over')}));
d.addEventListener('drop',e=>addFiles([...e.dataTransfer.files]));
$('#list').onclick=async e=>{const b=e.target.closest('.del');if(!b||busy)return;
 if(!b.classList.contains('confirm')){b.classList.add('confirm');b.textContent='Confirm';setTimeout(()=>{b.classList.remove('confirm');b.textContent='Delete'},3000);return}
 const r=await fetch('/api/models?id='+encodeURIComponent(b.dataset.id),{method:'DELETE'});toast(r.ok?'Deleted':'Delete failed',r.ok?'ok':'bad');load()};
$('#pedal').onclick=async()=>{if(busy)return;try{await fetch('/api/pedal',{method:'POST'})}catch(e){}$('#pedal').textContent='Restarting the pedal\u2026';$('#pedal').disabled=true;toast('The pedal is restarting. You can leave this network.','ok')};
load();

// ---- Tabs ----
document.querySelectorAll('.tabs button').forEach(b=>b.onclick=()=>{
 document.querySelectorAll('.tabs button').forEach(x=>x.classList.toggle('on',x===b));
 document.querySelectorAll('.tab').forEach(t=>t.classList.toggle('on',t.id==='tab-'+b.dataset.tab));
 if(b.dataset.tab!=='models')loadPresets();
 if(b.dataset.tab==='setlist'&&!songsLoaded)loadSetlist()});

// ---- Presets ----
let presets=[],active=0;
async function loadPresets(){try{const r=await fetch('/api/presets');if(!r.ok)throw await r.text();const j=await r.json();presets=j.presets;active=j.active;renderPresets();renderSongs()}catch(e){toast(typeof e==='string'?e:'Could not read the presets','bad')}}
function renderPresets(){$('#presets').innerHTML=presets.map((p,i)=>'<div class="row"><span class="num">'+(i+1)+'</span><div class="grow"><span class="name" data-i="'+i+'">'+esc(p.name)+'</span><span class="amp">'+esc(p.amp)+(i==active?' &middot; current':'')+'</span></div><button class="mv" data-op="up" data-i="'+i+'"'+(i?'':' disabled')+'>&#9650;</button><button class="mv" data-op="down" data-i="'+i+'"'+(i<presets.length-1?'':' disabled')+'>&#9660;</button><button class="del" data-op="delete" data-i="'+i+'">Delete</button></div>').join('')}
async function editPreset(q,body){const r=await fetch('/api/presets?'+q,{method:'POST',body:body||''});if(!r.ok){toast(await r.text(),'bad');return false}const j=await r.json();presets=j.presets;active=j.active;renderPresets();renderSongs();return true}
$('#presets').onclick=async e=>{const t=e.target.closest('[data-i]');if(!t)return;const i=+t.dataset.i,op=t.dataset.op;
 if(t.classList.contains('name')){const n=prompt('Rename preset',presets[i].name);if(n==null)return;const v=n.replace(/[^\x20-\x7e]/g,'').trim().slice(0,23);if(!v)return;const old=presets[i].name;if(await editPreset('op=rename&i='+i,v)){renameInSongs(old,v);toast('Renamed. Save the setlist to keep its songs pointing at it.','ok')}return}
 if(op==='up'||op==='down'){editPreset('op=move&i='+i+'&to='+(op==='up'?i-1:i+1));return}
 if(op==='delete'){if(!t.classList.contains('confirm')){t.classList.add('confirm');t.textContent='Confirm';setTimeout(()=>{t.classList.remove('confirm');t.textContent='Delete'},3000);return}
  if(await editPreset('op=delete&i='+i))toast('Deleted','ok')}};

// ---- Setlist ----
let songs=[],slOn=true,songsLoaded=false,maxSongs=60;
async function loadSetlist(){try{const j=await (await fetch('/api/setlist')).json();songs=j.songs;slOn=j.on;maxSongs=j.max||60;songsLoaded=true;renderSongs()}catch(e){toast('Could not read the setlist','bad')}}
function presetOptions(sel){const names=presets.map(p=>p.name);const all=sel&&!names.includes(sel)?[sel].concat(names):names;return '<option value="">Choose a preset</option>'+all.map(n=>'<option'+(n===sel?' selected':'')+' value="'+esc(n)+'">'+esc(n)+(names.includes(n)?'':' (missing)')+'</option>').join('')}
function renderSongs(){if(!songsLoaded)return;$('#slon').classList.toggle('on',slOn);
 $('#songs').innerHTML=songs.length?songs.map((s,i)=>'<div class="song"><span class="num">'+(i+1)+'</span><div class="fields"><input type="text" maxlength="31" data-k="song" data-i="'+i+'" value="'+esc(s.song)+'" placeholder="Song"><div class="ctl"><select data-k="preset" data-i="'+i+'">'+presetOptions(s.preset)+'</select><button class="mv" data-op="up" data-i="'+i+'"'+(i?'':' disabled')+'>&#9650;</button><button class="mv" data-op="down" data-i="'+i+'"'+(i<songs.length-1?'':' disabled')+'>&#9660;</button><button class="del" data-op="x" data-i="'+i+'">&#10005;</button></div></div></div>').join(''):'<div class="empty">No songs yet.</div>';
 $('#slnote').textContent=songs.length+' of '+maxSongs+' songs'}
function renameInSongs(a,b){songs.forEach(s=>{if(s.preset===a)s.preset=b});renderSongs()}
$('#songs').oninput=e=>{const t=e.target;if(t.dataset.i==null)return;songs[+t.dataset.i][t.dataset.k]=t.value};
$('#songs').onchange=$('#songs').oninput;
$('#songs').onclick=e=>{const t=e.target.closest('button[data-i]');if(!t)return;const i=+t.dataset.i,op=t.dataset.op;
 if(op==='x')songs.splice(i,1);else{const j=op==='up'?i-1:i+1;[songs[i],songs[j]]=[songs[j],songs[i]]}renderSongs()};
$('#addsong').onclick=()=>{if(songs.length>=maxSongs){toast('A setlist holds '+maxSongs+' songs','bad');return}songs.push({song:'',preset:presets[active]?presets[active].name:''});renderSongs();const f=document.querySelectorAll('#songs input');f[f.length-1].focus()};
$('#slon').onclick=()=>{slOn=!slOn;renderSongs()};
$('#usepaste').onclick=()=>{const lines=$('#paste').value.split(/\r?\n/).map(l=>l.trim()).filter(Boolean);if(!lines.length)return;
 const lower=presets.map(p=>p.name.toLowerCase());let missing=0;
 songs=lines.slice(0,maxSongs).map(l=>{const m=l.match(/^(.*?)\s+[-\u2013\u2014:|]\s+(.*)$/)||l.match(/^(.*?)\t(.*)$/);let song=m?m[1]:l,preset=m?m[2]:'';const k=lower.indexOf(preset.toLowerCase());if(k>=0)preset=presets[k].name;else if(preset)missing++;return{song:song.slice(0,31),preset:preset.slice(0,23)}});
 renderSongs();toast(songs.length+' songs'+(missing?', '+missing+' with a preset the pedal does not have':''),missing?'bad':'ok')};
$('#savesl').onclick=async()=>{const clean=s=>s.replace(/[\t\r\n]/g,' ').replace(/[^\x20-\x7e]/g,'').trim();
 const body=(slOn?'1':'0')+'\n'+songs.filter(s=>clean(s.song)).map(s=>clean(s.song).slice(0,31)+'\t'+clean(s.preset).slice(0,23)).join('\n');
 const r=await fetch('/api/setlist',{method:'POST',body});if(!r.ok){toast(await r.text(),'bad');return}const j=await r.json();songs=j.songs;slOn=j.on;renderSongs();toast('Setlist saved','ok')};
</script></body></html>)HTML";
