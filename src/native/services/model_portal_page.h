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
<title>CoyoPedal Models</title>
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
</style></head><body><main>
<header>
 <div class="logo"><svg viewBox="0 0 24 24" fill="none" stroke="#1b1206" stroke-width="2.2" stroke-linecap="round"><path d="M3 12h3l2-6 4 12 3-9 2 3h4"/></svg></div>
 <div><h1>CoyoPedal</h1><div class="sub" id="dev">Model manager</div></div>
</header>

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

<button class="primary" id="pedal">Done &mdash; back to the pedal</button>
<div class="note">New models appear in the pedal's library after it restarts.</div>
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
</script></body></html>)HTML";
