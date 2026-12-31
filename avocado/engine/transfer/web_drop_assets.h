#pragma once

namespace avocado::web_drop {

#ifndef AVOCADO_TARGET_ESP32S31
inline constexpr const char* kDropHtml = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Avocado OS · Device Manager</title>
<style>
:root{--bg:#f4f3ee;--card:#fff;--ink:#141414;--muted:#5c5c5c;--line:#d4d2c8;--accent:#1f2e1f}
*{box-sizing:border-box}
body{font-family:-apple-system,BlinkMacSystemFont,Segoe UI,system-ui,sans-serif;max-width:680px;margin:0 auto;padding:18px 14px 48px;background:var(--bg);color:var(--ink)}
.top{display:flex;align-items:center;justify-content:space-between;gap:12px;margin-bottom:14px}
.brand{display:flex;align-items:center;gap:10px}
.brand h1{font-family:Georgia,serif;font-size:26px;margin:0;letter-spacing:-.5px}
.badge{font-size:12px;font-weight:600;padding:5px 10px;border:1.5px solid var(--ink);border-radius:99px;background:var(--card)}
.stats{display:grid;grid-template-columns:repeat(4,1fr);gap:8px;margin-bottom:14px}
.stat{background:var(--card);border:1.5px solid var(--ink);border-radius:10px;padding:10px 8px;text-align:center}
.stat b{display:block;font-size:16px}
.stat span{font-size:11px;color:var(--muted)}
.tabs{display:grid;grid-template-columns:repeat(5,1fr);gap:6px;margin-bottom:14px}
.tab{padding:10px 6px;border:1.5px solid var(--ink);border-radius:10px;background:var(--card);color:var(--ink);font-weight:600;font-size:13px;cursor:pointer;text-align:center}
.tab.on{background:var(--ink);color:#fff}
.pane{display:none}.pane.on{display:block}
.card{background:var(--card);border:1.5px solid var(--ink);border-radius:12px;padding:16px;margin-bottom:14px}
.card h3{margin:0 0 10px;font-size:16px}
.drop{border:2px dashed var(--ink);border-radius:12px;padding:24px 14px;text-align:center;background:#faf9f5;cursor:pointer;transition:.15s}
.drop.over{background:#e7ece5}
label{display:block;font-size:13px;font-weight:600;margin:10px 0 4px}
input,select{width:100%;padding:10px 12px;border:1.5px solid var(--ink);border-radius:8px;font-size:14px;background:#fff;color:var(--ink)}
.row2{display:grid;grid-template-columns:1fr 1fr;gap:10px}
.btn{width:100%;padding:12px;border:1.5px solid var(--ink);border-radius:10px;background:var(--ink);color:#fff;font-weight:600;font-size:14px;margin-top:12px;cursor:pointer}
.btn.sec{background:var(--card);color:var(--ink)}
.msg{margin-top:10px;font-size:13px;font-weight:600;white-space:pre-line}
.item{display:flex;justify-content:space-between;align-items:center;padding:8px 0;border-bottom:1px solid var(--line);font-size:13px}
.item:last-child{border-bottom:none}
.pill{font-size:11px;padding:2px 8px;border:1px solid var(--ink);border-radius:99px}
pre{background:#181818;color:#eee;padding:12px;border-radius:10px;font-size:12px;overflow:auto;max-height:220px}
@media(max-width:480px){.stats{grid-template-columns:repeat(2,1fr)}.row2{grid-template-columns:1fr}}
</style></head><body>
<div class="top">
  <div class="brand">
    <svg width="34" height="34" viewBox="0 0 64 64" fill="none"><path d="M32 6c-2 0-16 14-16 32 0 11 7 20 16 20s16-9 16-20C48 20 34 6 32 6z" fill="#141414"/><path d="M32 12c-1.5 0-11 11-11 26 0 8 5 14 11 14s11-6 11-14c0-15-9.5-26-11-26z" fill="#f4f3ee"/><circle cx="32" cy="40" r="7.5" fill="#141414"/><path d="M32 7l2-5M33 4c3-2 7-2 9 0-2 2-6 3-9 1z" stroke="#141414" stroke-width="2.5" fill="#141414"/></svg>
    <div><h1>Avocado OS</h1><div style="font-size:12px;color:var(--muted)">Metalio E-Ink 4 Plus · Phone Manager</div></div>
  </div>
  <span class="badge" id="st_mode">Connecting...</span>
</div>

<div class="stats">
  <div class="stat"><b id="st_bat">--%</b><span>Battery</span></div>
  <div class="stat"><b id="st_books">--</b><span>Books</span></div>
  <div class="stat"><b id="st_today">--m</b><span>Today · Streak</span></div>
  <div class="stat"><b id="st_cache">0</b><span>Cache Queue</span></div>
</div>

<div class="tabs">
  <button class="tab on" onclick="showTab(0,this)">Transfer</button>
  <button class="tab" onclick="showTab(1,this)">Files</button>
  <button class="tab" onclick="showTab(2,this)">Cloud &amp; Sync</button>
  <button class="tab" onclick="showTab(3,this)">Settings</button>
  <button class="tab" onclick="showTab(4,this)">Logs</button>
</div>

<div id="p0" class="pane on">
  <div class="card">
    <h3>Send Files &amp; Auto Pre-Cache</h3>
    <div class="row2">
      <div>
        <label>Destination</label>
        <select id="dest" onchange="loadSubdirOpts()">
          <option value="auto">Auto-Detect by File Type</option>
          <option value="books">Books (/books/)</option>
          <option value="audiobooks">Audiobooks (/audiobooks/)</option>
          <option value="fonts">Fonts (/fonts/)</option>
          <option value="wallpapers">Wallpapers (/wallpapers/)</option>
          <option value="dict">Dictionary (/dict/)</option>
        </select>
      </div>
      <div>
        <label>Subfolder (optional)</label>
        <select id="subdir"><option value="">/ (root)</option></select>
      </div>
    </div>
    <div class="drop" id="dz" onclick="document.getElementById('file').click()" style="margin-top:12px">
      <b>Tap to choose files or drag &amp; drop here</b>
      <div style="font-size:12px;color:var(--muted);margin-top:4px">Validates format compatibility &amp; pre-caches E-Ink covers automatically</div>
      <input type="file" id="file" multiple style="display:none">
    </div>
    <button class="btn" onclick="sendFiles()">Upload &amp; Pre-Cache on Device</button>
    <button class="btn sec" onclick="precacheAll()">Pre-Cache All Missing Covers Now</button>
    <div class="msg" id="msg"></div>
  </div>
</div>

<div id="p1" class="pane">
  <div class="card">
    <h3>File Manager</h3>
    <div id="fs_roots" style="display:flex;flex-wrap:wrap;gap:6px;margin-bottom:10px"></div>
    <div style="display:flex;flex-wrap:wrap;align-items:center;justify-content:space-between;gap:8px;margin-bottom:8px">
      <div id="fs_crumb" style="font-size:13px;font-weight:600">/books</div>
      <div style="display:flex;gap:6px">
        <button class="pill" style="cursor:pointer" onclick="fsUp()">&#8593; Up</button>
        <button class="pill" style="cursor:pointer;background:var(--ink);color:#fff;border-color:var(--ink)" onclick="fsMkdir()">+ New Folder</button>
      </div>
    </div>
    <div id="fs_count" style="font-size:12px;color:var(--muted);margin-bottom:8px"></div>
    <div id="fs_list" style="font-size:13px">Loading...</div>
    <div id="fs_move_box" style="display:none;margin-top:10px;padding:10px;border:1px solid var(--line);border-radius:8px;background:#fafaf8">
      <div id="fs_move_title" style="font-size:13px;font-weight:600;margin-bottom:6px"></div>
      <div style="display:flex;gap:6px;align-items:center">
        <select id="fs_move_dst" style="flex:1"></select>
        <button class="pill" style="cursor:pointer;background:var(--ink);color:#fff;border-color:var(--ink)" onclick="fsDoMove()">Move</button>
        <button class="pill" style="cursor:pointer" onclick="document.getElementById('fs_move_box').style.display='none'">Cancel</button>
      </div>
    </div>
    <div class="msg" id="fs_msg"></div>
  </div>
</div>

<div id="p2" class="pane">
  <div class="card">
    <h3>Google Drive Cloud Folders (Multiple Supported)</h3>
    <div class="row2">
      <div><label>Folder Label</label><input id="gd_name" placeholder="e.g. Sci-Fi Books"></div>
      <div><label>Shared Folder Link or ID</label><input id="gd_folder" placeholder="https://drive.google.com/drive/folders/..."></div>
    </div>
    <button class="btn" onclick="addDriveFolder()">+ Add Google Drive Folder</button>
    <label style="margin-top:14px">Google Drive API Key (for public shared folders)</label>
    <input id="gd_key" placeholder="AIza...">
    <button class="btn sec" onclick="saveDriveKey()">Save API Key</button>
    <div class="msg" id="gd_msg"></div>
  </div>
  <div class="card">
    <h3>KOReader Progress Sync</h3>
    <label>Sync Server URL</label>
    <input id="ko_url" placeholder="https://sync.koreader.rocks">
    <div class="row2">
      <div><label>Username</label><input id="ko_user" placeholder="username"></div>
      <div><label>Password</label><input id="ko_pass" type="password" placeholder="password"></div>
    </div>
    <label>Enable KOReader Sync</label>
    <select id="ko_en"><option value="">Keep unchanged</option><option value="1">ON</option><option value="0">OFF</option></select>
    <button class="btn" onclick="saveSync()">Save Sync Settings</button>
    <div class="msg" id="ko_msg"></div>
  </div>
</div>

<div id="p3" class="pane">
  <div class="card">
    <h3>Reading Goals &amp; Power Schedule</h3>
    <div class="row2">
      <div><label>Daily Goal (minutes)</label><input id="g_daily" type="number" min="5" max="240" placeholder="30"></div>
      <div><label>Yearly Books Goal</label><input id="g_yearly" type="number" min="1" max="365" placeholder="24"></div>
    </div>
    <div class="row2">
      <div><label>Auto-Sleep (minutes, 0=Never)</label><input id="p_sleep" type="number" min="0" max="60" placeholder="5"></div>
      <div><label>Auto Power-Off (minutes, 0=Never)</label><input id="p_off" type="number" min="0" max="480" placeholder="60"></div>
    </div>
    <label>Owner Name &amp; Lock Screen Contact / Message</label>
    <div class="row2">
      <div><input id="o_name" placeholder="Owner name"></div>
      <div><input id="o_contact" placeholder="Email or phone"></div>
    </div>
    <input id="o_msg" placeholder="Lock screen message (e.g. If found, please return)" style="margin-top:8px">
    <button class="btn" onclick="saveDevice()">Apply Settings to Avocado OS</button>
    <div class="msg" id="dev_msg"></div>
  </div>
  <div class="card">
    <h3>Firmware Update (OTA)</h3>
    <div style="font-size:13px;color:var(--muted);margin-bottom:8px">Push a signed ESP32-S31 <b>.bin</b> firmware build (up to 5 MB) to the inactive OTA slot with automatic rollback protection.</div>
    <input id="ota_file" type="file" accept=".bin">
    <button class="btn" onclick="pushOta()">Upload &amp; Install Firmware</button>
    <div class="msg" id="ota_msg"></div>
  </div>
</div>

<div id="p4" class="pane">
  <div class="card">
    <h3>Books on Device</h3>
    <div id="blist" style="color:var(--muted);font-size:13px">Loading...</div>
    <button class="btn sec" onclick="loadBooks()">Refresh Library List</button>
  </div>
  <div class="card">
    <h3>Crash &amp; Error Logs (for Debugging)</h3>
    <pre id="logs">Tap Refresh Logs to inspect crash_report.txt &amp; avocado.log</pre>
    <button class="btn sec" onclick="loadLogs()">Refresh Debug Logs</button>
  </div>
</div>

<script>
const FS_ROOTS=[
  ['books','Books'],['audiobooks','Audiobooks'],['wallpapers','Wallpapers'],
  ['fonts','Fonts'],['screenshots','Screenshots'],['clippings','Clippings']
];
let fsRoot='books', fsCurDir='', fsAllFolders=[], fsMoveSrc='';
function renderFsRoots(){
  const box=document.getElementById('fs_roots'); box.textContent='';
  for(const [id,lbl] of FS_ROOTS){
    const b=document.createElement('button');
    b.className='pill'; b.style.cursor='pointer';
    if(id===fsRoot){b.style.background='var(--ink)';b.style.color='#fff';b.style.borderColor='var(--ink)';}
    b.textContent=lbl;
    b.onclick=()=>{fsRoot=id;renderFsRoots();fsGo('');};
    box.appendChild(b);
  }
}
function renderCrumb(){
  const c=document.getElementById('fs_crumb'); c.textContent='';
  const rootBtn=document.createElement('a'); rootBtn.href='#'; rootBtn.style.color='var(--ink)'; rootBtn.style.textDecoration='none';
  rootBtn.textContent='/'+fsRoot; rootBtn.onclick=(e)=>{e.preventDefault();fsGo('');}; c.appendChild(rootBtn);
  if(!fsCurDir) return;
  let acc='';
  for(const part of fsCurDir.split('/')){
    acc=acc?acc+'/'+part:part;
    const sep=document.createElement('span'); sep.textContent=' / '; sep.style.color='var(--muted)'; c.appendChild(sep);
    const a=document.createElement('a'); a.href='#'; a.style.color='var(--ink)'; a.style.textDecoration='none';
    const tgt=acc; a.textContent=part; a.onclick=(e)=>{e.preventDefault();fsGo(tgt);}; c.appendChild(a);
  }
}
function showTab(i,btn){
  document.querySelectorAll('.pane').forEach((p,idx)=>p.classList.toggle('on',idx===i));
  document.querySelectorAll('.tab').forEach(t=>t.classList.remove('on'));
  btn.classList.add('on');
  if(i===1){renderFsRoots();fsGo(fsCurDir);}
  if(i===4){loadBooks();loadLogs();}
}
async function loadSubdirOpts(){
  const d=document.getElementById('dest').value, sel=document.getElementById('subdir');
  sel.innerHTML='<option value="">/ (root)</option>';
  if(d==='auto'||d==='dict') return;
  try{
    const r=await fetch('/api/fs/list?root='+encodeURIComponent(d)+'&dir=');
    if(!r.ok) return;
    const j=await r.json();
    for(const f of (j.all_folders||[])){
      const o=document.createElement('option'); o.value=f; o.textContent='/'+f; sel.appendChild(o);
    }
  }catch(e){}
}
function openMoveBox(rel,name){
  fsMoveSrc=rel;
  document.getElementById('fs_move_title').textContent='Move "'+name+'" to:';
  const sel=document.getElementById('fs_move_dst'); sel.textContent='';
  const rootOpt=document.createElement('option'); rootOpt.value=''; rootOpt.textContent='/'+fsRoot+' (root)'; sel.appendChild(rootOpt);
  for(const f of fsAllFolders){
    if(f===rel||f.startsWith(rel+'/')) continue;
    const o=document.createElement('option'); o.value=f; o.textContent='/'+fsRoot+'/'+f; sel.appendChild(o);
  }
  document.getElementById('fs_move_box').style.display='block';
}
async function fsDoMove(){
  if(!fsMoveSrc) return;
  const dstDir=document.getElementById('fs_move_dst').value;
  const fname=fsMoveSrc.split('/').pop();
  const dst=(dstDir?dstDir+'/':'')+fname;
  document.getElementById('fs_move_box').style.display='none';
  if(dst===fsMoveSrc) return;
  const res=await fetch('/api/fs/move?root='+encodeURIComponent(fsRoot)+'&src='+encodeURIComponent(fsMoveSrc)+'&dst='+encodeURIComponent(dst),{method:'POST'});
  document.getElementById('fs_msg').textContent=await res.text();
  fsMoveSrc=''; fsGo(fsCurDir);
}
async function fsGo(dir){
  fsCurDir=dir||'';
  document.getElementById('fs_move_box').style.display='none';
  renderCrumb();
  const el=document.getElementById('fs_list'); el.textContent='Loading...';
  const cnt=document.getElementById('fs_count'); cnt.textContent='';
  try{
    const r=await fetch('/api/fs/list?root='+encodeURIComponent(fsRoot)+'&dir='+encodeURIComponent(fsCurDir));
    if(!r.ok){el.textContent=await r.text();return;}
    const j=await r.json(); fsAllFolders=j.all_folders||[];
    const items=(j.items||[]).slice().sort((a,b)=>a.is_dir!==b.is_dir?(a.is_dir?-1:1):a.name.localeCompare(b.name));
    const nd=items.filter(x=>x.is_dir).length, nf=items.length-nd;
    cnt.textContent=nd+' folder'+(nd===1?'':'s')+' · '+nf+' file'+(nf===1?'':'s');
    el.textContent='';
    if(!items.length){el.textContent='Empty folder.';return;}
    for(const it of items){
      const row=document.createElement('div'); row.className='item'; row.style.gap='6px'; row.style.flexWrap='wrap';
      const rel=(fsCurDir?fsCurDir+'/':'')+it.name;
      const nm=document.createElement('span'); nm.style.flex='1'; nm.style.minWidth='140px';
      nm.textContent=(it.is_dir?'[Folder] ':'')+it.name;
      if(it.is_dir){nm.style.cursor='pointer'; nm.style.fontWeight='600'; nm.onclick=()=>fsGo(rel);}
      row.appendChild(nm);
      if(it.is_dir){
        const op=document.createElement('button'); op.className='pill'; op.style.cursor='pointer'; op.textContent='Open';
        op.onclick=()=>fsGo(rel); row.appendChild(op);
      }else{
        const sz=document.createElement('span'); sz.style.fontSize='12px'; sz.style.color='var(--muted)'; sz.textContent=(it.kb??0)+' KB'; row.appendChild(sz);
        const dl=document.createElement('a'); dl.className='pill'; dl.textContent='Download';
        dl.href='/api/fs/download?root='+encodeURIComponent(fsRoot)+'&path='+encodeURIComponent(rel);
        dl.style.textDecoration='none'; row.appendChild(dl);
      }
      if(fsRoot!=='clippings'){
        const ren=document.createElement('button'); ren.className='pill'; ren.style.cursor='pointer'; ren.textContent='Rename';
        ren.onclick=async()=>{
          const nn=prompt('New name:',it.name);
          if(!nn||nn.trim()===''||nn.trim()===it.name) return;
          const clean=nn.trim().replace(/[\/\\]/g,'');
          if(!clean) return;
          const dst=(fsCurDir?fsCurDir+'/':'')+clean;
          const res=await fetch('/api/fs/move?root='+encodeURIComponent(fsRoot)+'&src='+encodeURIComponent(rel)+'&dst='+encodeURIComponent(dst),{method:'POST'});
          document.getElementById('fs_msg').textContent=await res.text(); fsGo(fsCurDir);
        };
        row.appendChild(ren);
        const mv=document.createElement('button'); mv.className='pill'; mv.style.cursor='pointer'; mv.textContent='Move';
        mv.onclick=()=>openMoveBox(rel,it.name);
        row.appendChild(mv);
        const rm=document.createElement('button'); rm.className='pill'; rm.style.cursor='pointer'; rm.textContent='Delete';
        rm.onclick=async()=>{
          if(!confirm('Delete "'+it.name+'"?')) return;
          const res=await fetch('/api/fs/delete?root='+encodeURIComponent(fsRoot)+'&path='+encodeURIComponent(rel),{method:'POST'});
          document.getElementById('fs_msg').textContent=await res.text(); fsGo(fsCurDir);
        };
        row.appendChild(rm);
      }
      el.appendChild(row);
    }
  }catch(e){el.textContent='Error loading folder';}
}
function fsUp(){
  if(!fsCurDir) return;
  const p=fsCurDir.split('/'); p.pop(); fsGo(p.join('/'));
}
async function fsMkdir(){
  if(fsRoot==='clippings') return;
  const nm=prompt('New folder name in /'+fsRoot+(fsCurDir?'/'+fsCurDir:'')+':');
  if(!nm||!nm.trim()) return;
  const rel=(fsCurDir?fsCurDir+'/':'')+nm.trim().replace(/[\/\\]/g,'');
  const r=await fetch('/api/fs/mkdir?root='+encodeURIComponent(fsRoot)+'&dir='+encodeURIComponent(rel),{method:'POST'});
  document.getElementById('fs_msg').textContent=await r.text(); fsGo(fsCurDir);
}
const dz=document.getElementById('dz'),fi=document.getElementById('file');
['dragenter','dragover'].forEach(ev=>dz.addEventListener(ev,e=>{e.preventDefault();dz.classList.add('over');}));
['dragleave','drop'].forEach(ev=>dz.addEventListener(ev,e=>{e.preventDefault();dz.classList.remove('over');}));
dz.addEventListener('drop',e=>{fi.files=e.dataTransfer.files;document.getElementById('msg').textContent=fi.files.length+' file(s) ready to upload.';});
fi.addEventListener('change',()=>{document.getElementById('msg').textContent=fi.files.length+' file(s) selected.';});

async function pollStatus(){
  try{
    const r=await fetch('/api/status'); if(!r.ok) return;
    const s=await r.json();
    document.getElementById('st_mode').textContent=s.mode||'Full Mode';
    document.getElementById('st_bat').textContent=(s.battery??'--')+'%';
    document.getElementById('st_books').textContent=s.books??'--';
    document.getElementById('st_today').textContent=(s.today_min??0)+'m · '+(s.streak??0)+'d';
    document.getElementById('st_cache').textContent=s.cache_queue??0;
  }catch(e){}
}
async function sendFiles(){
  const dest=document.getElementById('dest').value,subdir=document.getElementById('subdir').value,msg=document.getElementById('msg');
  if(!fi.files.length){msg.textContent='Select or drop at least one file first.';return;}
  let log=[];
  for(const f of fi.files){
    msg.textContent='Checking & uploading '+f.name+'...';
    const r=await fetch('/upload?dest='+encodeURIComponent(dest)+'&subdir='+encodeURIComponent(subdir)+'&name='+encodeURIComponent(f.name),{method:'POST',body:f});
    const txt=await r.text();
    if(!r.ok){log.push('ERR '+f.name+': '+txt);}else{log.push('OK  '+f.name+': '+txt);}
  }
  msg.textContent=log.join('\n');
  pollStatus();
}
async function precacheAll(){
  const r=await fetch('/api/precache',{method:'POST'});
  document.getElementById('msg').textContent=await r.text();
  pollStatus();
}
async function postPairs(pairs,msgId){
  let n=0;
  for(const [k,id] of pairs){
    const v=document.getElementById(id).value.trim();
    if(v!==''){await fetch('/config?k='+encodeURIComponent(k)+'&v='+encodeURIComponent(v),{method:'POST'});n++;}
  }
  document.getElementById(msgId).textContent=n?('Saved '+n+' setting(s) to Avocado OS!'):'Enter at least one value first.';
  pollStatus();
}
async function addDriveFolder(){
  const nm=document.getElementById('gd_name').value.trim(), lnk=document.getElementById('gd_folder').value.trim(), m=document.getElementById('gd_msg');
  if(!lnk){m.textContent='Paste a Google Drive folder link or ID first.';return;}
  const r=await fetch('/config?k=gdrive_add_folder&v='+encodeURIComponent(nm+'|'+lnk),{method:'POST'});
  m.textContent=await r.text();
  document.getElementById('gd_name').value=''; document.getElementById('gd_folder').value='';
}
function saveDriveKey(){postPairs([['gdrive_api_key','gd_key']],'gd_msg');}
function saveSync(){postPairs([['kosync_url','ko_url'],['kosync_user','ko_user'],['kosync_pass','ko_pass'],['kosync_enabled','ko_en']],'ko_msg');}
function saveDevice(){postPairs([['daily_goal_min','g_daily'],['yearly_book_goal','g_yearly'],['standby_min','p_sleep'],['poweroff_min','p_off'],['owner_name','o_name'],['owner_contact','o_contact'],['owner_message','o_msg']],'dev_msg');}
async function pushOta(){
  const inp=document.getElementById('ota_file'), m=document.getElementById('ota_msg');
  if(!inp.files.length){m.textContent='Select an Avocado OS .bin firmware file first.';return;}
  const f=inp.files[0];
  let q='/api/ota?name='+encodeURIComponent(f.name);
  if(window.crypto&&window.crypto.subtle&&f.arrayBuffer){
    try{
      const buf=await f.arrayBuffer();
      const dig=await crypto.subtle.digest('SHA-256',buf);
      const hex=Array.from(new Uint8Array(dig)).map(b=>b.toString(16).padStart(2,'0')).join('');
      q+='&sha256='+hex;
    }catch(_){}
  }
  const xhr=new XMLHttpRequest();
  xhr.open('POST',q);
  xhr.upload.onprogress=e=>{if(e.lengthComputable){const p=Math.round((e.loaded*100)/e.total);m.textContent='Uploading firmware: '+p+'% ('+Math.round(e.loaded/1024)+' KB)...';}};
  xhr.onload=()=>{m.textContent=(xhr.status===200?'OK: ':'ERR: ')+xhr.responseText;};
  xhr.onerror=()=>{m.textContent='ERR: Connection lost during firmware upload.';};
  xhr.send(f);
}
async function loadBooks(){
  const r=await fetch('/api/books');
  if(!r.ok){document.getElementById('blist').textContent='Failed to load books ('+r.status+')';return;}
  const list=await r.json();
  const el=document.getElementById('blist');
  el.textContent='';
  if(!list.length){el.textContent='No books in /books/ yet.';return;}
  for(const b of list){
    const row=document.createElement('div'); row.className='item';
    const nm=document.createElement('span'); nm.textContent=b.name||'';
    const pill=document.createElement('span'); pill.className='pill'; pill.textContent=(b.kb??0)+' KB';
    row.appendChild(nm); row.appendChild(pill); el.appendChild(row);
  }
}
async function loadLogs(){
  const r=await fetch('/api/logs');
  document.getElementById('logs').textContent=r.ok?(await r.text()):('Failed to load logs ('+r.status+')');
}
pollStatus(); setInterval(pollStatus, 4000);
</script></body></html>)HTML";
#endif


inline constexpr const char* kLoginHtml = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Avocado OS · Pairing PIN</title>
<style>
body{font-family:-apple-system,BlinkMacSystemFont,Segoe UI,system-ui,sans-serif;max-width:420px;margin:64px auto;padding:20px;background:#f4f3ee;color:#141414}
.card{background:#fff;border:1.5px solid #141414;border-radius:12px;padding:24px;text-align:center}
h1{font-family:Georgia,serif;margin:0 0 8px}
p{font-size:13px;color:#555;margin:0 0 18px}
input{width:100%;box-sizing:border-box;padding:12px;border:1.5px solid #141414;border-radius:8px;font-size:20px;text-align:center;letter-spacing:4px}
button{width:100%;margin-top:12px;padding:12px;border:1.5px solid #141414;border-radius:10px;background:#141414;color:#fff;font-size:14px;font-weight:600;cursor:pointer}
</style></head><body><div class="card">
<h1>Avocado OS</h1>
<p>Scan the QR code on your E-Ink reader or enter the 6-digit pairing PIN shown on the Transfer screen.</p>
<form method="GET" action="/">
<input name="token" inputmode="numeric" maxlength="16" placeholder="000000" required autofocus>
<button type="submit">Connect</button>
</form></div></body></html>)HTML";

}  // namespace avocado::web_drop
