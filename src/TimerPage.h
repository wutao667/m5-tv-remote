#pragma once

#include <Arduino.h>

const char timerPage[] PROGMEM = R"HTML(<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>电视红外定时器</title>
<style>
:root{color-scheme:light;--ink:#142a2a;--muted:#516764;--sea:#17645a;--line:#d8e4df;--paper:#fff;--bg:#eef4f1}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--ink);font:16px/1.5 system-ui,"Microsoft YaHei",sans-serif}
main{width:min(960px,100% - 40px);margin:40px auto 64px}h1,h2,p{margin:0}h1{font-size:clamp(1.8rem,4vw,2.7rem);letter-spacing:-.04em}h2{font-size:1.15rem}
header{display:flex;justify-content:space-between;align-items:end;gap:12px;margin-bottom:22px}small,.muted{color:var(--muted)}
.overview{display:grid;grid-template-columns:1fr 1fr 1fr;background:#153b35;color:#f5fffa;border-radius:16px;padding:20px 24px;gap:18px;margin-bottom:20px}
.overview small{display:block;color:#b8dcd2}.reading{font-size:1.38rem;font-weight:650;font-variant-numeric:tabular-nums;overflow-wrap:anywhere}.clock{font-size:1.8rem}
section{background:var(--paper);border:1px solid var(--line);border-radius:14px;padding:20px 22px;margin:14px 0}section h2{margin-bottom:12px}
form{display:grid;grid-template-columns:repeat(4,minmax(0,1fr)) auto;align-items:end;gap:12px}#network-form{grid-template-columns:1fr 1fr auto}
label{display:grid;gap:5px;font-size:.9rem;color:var(--muted)}input,select,button{font:inherit;min-height:42px;border-radius:8px;padding:8px 10px}
input,select{width:100%;min-width:0;border:1px solid #bdcec8;background:white;color:var(--ink)}button{border:1px solid var(--line);background:white;color:var(--ink);white-space:nowrap;cursor:pointer}
button.primary{background:var(--sea);border-color:var(--sea);color:white}button:disabled{opacity:.55;cursor:wait}button:focus-visible,input:focus-visible,select:focus-visible{outline:3px solid #74bcaa;outline-offset:2px}
table{width:100%;border-collapse:collapse;text-align:left;table-layout:auto;font-variant-numeric:tabular-nums}th{font-size:.84rem;color:var(--muted);font-weight:550}td,th{padding:10px 8px;border-bottom:1px solid var(--line)}tbody tr:last-child td{border:0}.tools{text-align:right;white-space:nowrap}.tools button{margin-left:6px}.danger{color:#963c36}
.form-actions{display:flex;gap:6px}#message{min-height:1.6em;margin-top:9px;color:var(--sea)}#message.error{color:#963c36}#connection{font-size:.9rem;text-align:right}#network-info{margin:8px 0;color:var(--muted)}[hidden]{display:none!important}
@media(max-width:620px){main{width:calc(100% - 24px);margin-top:20px}header{align-items:start;flex-direction:column}.overview{grid-template-columns:1fr 1fr;padding:15px;gap:9px}.overview>div:last-child{grid-column:1/-1}.reading{font-size:1.06rem}.clock{font-size:1.4rem}section{padding:14px}form,#network-form{grid-template-columns:1fr 1fr}.form-actions{grid-column:1/-1}.tools button{margin:2px;padding:3px 6px;min-height:34px}.tools{white-space:normal}td,th{padding:7px 3px}td{font-size:.86rem}}
</style>
</head>
<body><main>
<header><h1>电视红外定时器</h1><p id="connection" class="muted">正在连接设备</p></header>
<div class="overview">
  <div><small>当前时间</small><p class="reading clock" id="now">—</p></div>
  <div><small>下次按键</small><p class="reading" id="next">—</p></div>
  <div><small>最近动作</small><p class="reading" id="last">—</p></div>
</div>
<section id="network" hidden>
  <h2>连接 Wi‑Fi</h2>
  <button type="button" id="scan">显示 Wi-Fi 列表</button> <select id="networks" aria-label="附近的 Wi-Fi" hidden></select><span id="scan-info" role="status"></span>
  <form id="network-form"><label>2.4 GHz Wi‑Fi 名称<input name="ssid" maxlength="32" required></label><label>密码<input type="password" name="password" maxlength="64"></label><button class="primary">连接</button></form>
  <p id="network-info" aria-live="polite"></p>
</section>
<section id="clock-help" hidden><p class="muted">设备尚未校时。联网后自动校时，也可以使用当前手机或电脑的时间。</p><button id="sync" type="button">用本机校时</button></section>
<section>
  <h2 id="form-title">新增每日任务</h2>
  <form id="task-form">
    <label>时间<input type="time" name="time" step="1" value="08:30:00" required></label>
    <label>按键<select name="key" required></select></label>
    <label>次数<input type="number" name="count" min="1" max="99" value="1" required></label>
    <label>间隔（秒）<input type="number" name="gap" min="1" max="3600" value="1" required></label>
    <div class="form-actions"><button id="save" class="primary" disabled>添加</button><button id="cancel" type="button" hidden>取消</button></div>
  </form>
  <p id="message" role="status"></p>
</section>
<section>
  <h2>每日任务</h2>
  <table><thead><tr><th>时间</th><th>按键</th><th>次数</th><th>间隔</th><th class="tools">操作</th></tr></thead><tbody id="rows"></tbody></table><p id="empty" class="muted" hidden>暂无任务</p>
</section>
<section><h2>固件升级</h2><p>当前版本 <strong id="version">—</strong></p>
<form id="upgrade"><label>StickS3 电视定时器固件（.bin）<input type="file" accept=".bin" required id="image"></label><button class="primary" id="install">升级固件</button></form>
<p id="upgrade-status" role="status"></p></section>
<footer>联系人：吴涛</footer>
</main>
<script>
const byId = id => document.getElementById(id);
const form = byId('task-form');
const time = new Intl.DateTimeFormat('zh-CN', {timeZone:'Asia/Shanghai', hour:'2-digit', minute:'2-digit', second:'2-digit', hourCycle:'h23'});
const hms = value => [Math.floor(value/3600),Math.floor(value/60)%60,value%60].map(part=>String(part).padStart(2,'0')).join(':');
let state = null;
let editId = null;
let editRevision = null;
let busy = false;
const note = (text, error=false) => { byId('message').textContent=text; byId('message').classList.toggle('error',error); };
function resetEditor() {
  editId=null; editRevision=null; form.reset();
  byId('form-title').textContent='新增每日任务'; byId('save').textContent='添加'; byId('cancel').hidden=true;
}
function edit(task) {
  editId=task.id; editRevision=state.revision;
  form.elements.time.value=hms(task.at); form.elements.key.value=task.key;
  form.elements.count.value=task.count; form.elements.gap.value=task.gap;
  byId('form-title').textContent='编辑每日任务'; byId('save').textContent='保存'; byId('cancel').hidden=false;
  form.elements.time.focus();
}
async function post(url, params) {
  const response=await fetch(url,{method:'POST',headers:{'X-StickS3':'1'},body:new URLSearchParams(params)});
  const data=await response.json();
  if(!response.ok) throw new Error(data.error || '操作失败');
  return data;
}
function renderTasks() {
  const rows=byId('rows'); rows.replaceChildren();
  const ordered=[...state.tasks].sort((a,b)=>a.at-b.at || a.id-b.id);
  for (const task of ordered) {
    const row=rows.insertRow();
    for(const text of [hms(task.at),state.keys[task.key],task.count,task.gap+' 秒']) row.insertCell().textContent=text;
    const tools=row.insertCell(); tools.className='tools';
    const change=document.createElement('button'); change.textContent='编辑'; change.onclick=()=>edit(task);
    const remove=document.createElement('button'); remove.textContent='删除'; remove.className='danger';
    remove.onclick=async()=>{
      if(busy || !confirm('删除每天 '+hms(task.at)+' 的'+state.keys[task.key]+'任务？')) return;
      busy=true;
      try { await post('/api/delete',{id:task.id,revision:state.revision}); if(editId===task.id) resetEditor(); await refresh(); note('已删除'); }
      catch(error){ note(error.message,true); await refresh(); }
      finally { busy=false; }
    };
    tools.append(change,remove);
  }
  byId('empty').hidden=ordered.length>0;
}
async function refresh() {
  try {
    const response=await fetch('/api/state',{cache:'no-store'});
    if(!response.ok) throw new Error();
    const next=await response.json();
    const listChanged=!state || state.revision!==next.revision;
    if(!state) form.elements.key.replaceChildren(...next.keys.map((key,id)=>new Option(key,id)));
    state=next;
    byId('save').disabled=busy;
    if(listChanged) renderTasks();
    byId('now').textContent=state.now ? time.format(state.now*1000) : '等待校时';
    byId('next').textContent=state.next ? time.format(state.next*1000)+' '+state.keys[state.nextKey]+' ×'+state.nextCount : '—';
    byId('last').textContent=state.last;
    byId('connection').textContent=state.connected ? '局域网 · '+state.ip : (state.connecting ? '正在连接 Wi‑Fi' : '设备热点');
    byId('network').hidden=!state.setup;
    byId('clock-help').hidden=Boolean(state.now);
    byId('network-info').textContent=state.connected ? '已连接，请切回原 Wi‑Fi 后访问 http://'+state.ip
      : state.wifiFailed ? '连接超时，请核对 Wi‑Fi 名称和密码后重试。' : (state.connecting ? '正在连接，请稍等。' : '');
  } catch (_) { byId('connection').textContent='设备连接中断'; }
}
form.onsubmit=async event=>{
  event.preventDefault(); if(busy || !state) return;
  const input=new FormData(form);
  const [hours,minutes,seconds=0]=input.get('time').split(':').map(Number);
  const params={id:editId??24,revision:editRevision??state.revision,at:hours*3600+minutes*60+seconds,key:input.get('key'),count:input.get('count'),gap:input.get('gap')};
  busy=true; byId('save').disabled=true;
  try{ await post('/api/task',params); resetEditor(); await refresh(); note('已保存'); }
  catch(error){ if(state.revision!==editRevision && editId!==null) resetEditor(); note(error.message,true); await refresh(); }
  finally{ busy=false; byId('save').disabled=false; }
};
byId('cancel').onclick=()=>resetEditor();
byId('scan').onclick=async()=>{
  const button=byId('scan'), list=byId('networks'), info=byId('scan-info');
  button.disabled=true; list.hidden=true; info.textContent='正在搜索…';
  try {
    for(let attempt=0; attempt<25; attempt++) {
      const response=await fetch('/api/scan'+(attempt===0?'?start=1':''),{cache:'no-store'});
      if(response.status===202){await new Promise(resolve=>setTimeout(resolve,600)); continue;}
      if(!response.ok) throw new Error();
      const names=(await response.json()).map(hex=>new TextDecoder().decode(Uint8Array.from(hex.match(/../g),byte=>parseInt(byte,16))));
      list.replaceChildren(new Option('请选择 Wi-Fi',''), ...Array.from(new Set(names),name=>new Option(name,name)));
      list.hidden=!names.length; info.textContent=names.length?'':'未找到网络，可手动输入名称。';
      return;
    }
    throw new Error();
  } catch(_){info.textContent='搜索失败，可重试或手动输入名称。';}
  finally{button.disabled=false;}
};
byId('networks').onchange=event=>{
  byId('network-form').elements.ssid.value=event.target.value;
};
byId('network-form').onsubmit=async event=>{
  event.preventDefault();
  try { await post('/api/wifi',Object.fromEntries(new FormData(event.target))); await refresh(); }
  catch(error){ note(error.message,true); }
};
byId('sync').onclick=async()=>{
  try{await post('/api/clock',{epoch:Math.floor(Date.now()/1000)}); await refresh();}
  catch(error){note(error.message,true);}
};
const otaInfo=async()=>{
  const r=await fetch('/api/ota',{cache:'no-store'});
  if(!r.ok) throw new Error('无法读取固件信息');
  const info=await r.json();
  byId('version').textContent=info.version;
  return info;
};
otaInfo().catch(()=>{byId('version').textContent='读取失败';});
byId('upgrade').onsubmit=async event=>{
  event.preventDefault();
  const button=byId('install'), status=byId('upgrade-status'), file=byId('image').files[0];
  button.disabled=true;
  try {
    const arm=await fetch('/api/ota/arm',{method:'POST',headers:{'X-StickS3':'1'}});
    if(!arm.ok) throw new Error('当前无法启动升级，请稍后重试。');
    const token=await arm.text();
    status.textContent='请在 60 秒内短按设备 B 键确认升级。';
    const deadline=Date.now()+60000;
    while(!(await otaInfo()).armed){
      if(Date.now()>deadline) throw new Error('确认超时，请重新升级。');
      await new Promise(resolve=>setTimeout(resolve,700));
    }
    const body=new FormData(); body.append('firmware',file);
    await new Promise((resolve,reject)=>{
      const req=new XMLHttpRequest(); req.open('POST','/api/ota/upload');
      req.setRequestHeader('X-StickS3','1'); req.setRequestHeader('X-Ota-Token',token);
      req.upload.onprogress=e=>{if(e.lengthComputable)status.textContent='上传中 '+Math.round(e.loaded*100/e.total)+'%';};
      req.onload=()=>req.status===200?resolve():reject(new Error('升级失败：'+req.responseText));
      req.onerror=()=>reject(new Error('上传连接中断，请检查设备状态。'));
      req.send(body);
    });
    status.textContent='固件已校验，设备正在重启。';
    for(let i=0;i<30;i++){
      await new Promise(resolve=>setTimeout(resolve,1500));
      try{await otaInfo();location.reload();return;}catch(_){}
    }
    status.textContent='请重新打开设备管理页，查看当前版本。';
  }catch(error){status.textContent=error.message;}finally{button.disabled=false;}
};
async function poll(){ await refresh(); setTimeout(poll,1500); }
poll();
</script></body></html>)HTML";
