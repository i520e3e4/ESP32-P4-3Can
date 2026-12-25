// Run with node --test tests/ui-check.cjs. No network, browser or vehicle required.
const {test} = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const html = fs.readFileSync(path.join(__dirname, '../ui/dashboard.html'), 'utf8');
const [markup, js] = html.split(/<\/?script>/);
const ids = Array.from(markup.matchAll(/\bid="([^"]+)"/g), m => m[1]);
const response = (json, status = 200) => ({
  ok: status >= 200 && status < 300, status, json: async () => json
});

// A small DOM over actual page IDs, so a reference to a removed control fails.
function page(protocol='file:') {
  const nodes = new Map();
  for (const id of ids) {
    const classes = new Set();
    nodes.set(id, {
      id, style:{}, children:[], textContent:'', value:'', attrs:{}, addEventListener(){},
      setAttribute(k,v) { this.attrs[k] = String(v); },
      classList:{
        add: c => classes.add(c), remove: c => classes.delete(c),
        contains: c => classes.has(c),
        toggle: (c,on) => on ? classes.add(c) : classes.delete(c)
      }
    });
  }
  function el(id) {
    assert.ok(nodes.has(id), 'missing element #' + id);
    return nodes.get(id);
  }
  const calls = [];
  const uploads = [];
  class Xhr {
    constructor() { this.upload={}; this.headers={}; }
    open(method,url) { this.method=method; this.url=url; }
    setRequestHeader(k,v) { this.headers[k]=v; }
    send() { uploads.push(this); }
  }
  const sandbox = vm.createContext({
    location:{protocol, hash:''}, history:{pushState(){}}, window:{addEventListener(){}},
    document:{getElementById:el, querySelectorAll:() => []},
    TextEncoder, URLSearchParams, AbortController,
    setTimeout:()=>1, clearTimeout(){}, setInterval(){},
    FormData:class {append(){}}, XMLHttpRequest:Xhr,
    fetch(url, opts) { calls.push({url,opts}); return handler(url,opts); }
  });
  const run = code => vm.runInContext(code,sandbox);
  let handler = () => response(run('MOCK_STATE'));
  run(js);
  return {
    el, run, ui:sandbox, model:run('MOCK_STATE'), calls, uploads,
    respond:fn => {handler=fn;}
  };
}
const ready = () => new Promise(resolve => setImmediate(resolve));

test('page IDs, actions and quick button order', () => {
  assert.equal(new Set(ids).size, ids.length);
  const quick = Array.from(markup.matchAll(/class="q-lbl">([^<]+)/g), m=>m[1]);
  assert.deepEqual(quick, ['辅助增强','免接管','自动变道','电池预热']);
  assert.doesNotMatch(html, /2\+2|3\+3|handsAlert|laneAlert|brakeAlert|qClimate|admin|登录|仅提示/);
  assert.match(markup, /id="qNag"[^>]*disabled/);
  assert.match(markup, /id="qLane"[^>]*disabled/);
  const {ui} = page();
  for (const [,body] of markup.matchAll(/\bon(?:click|change|input|blur)="([^"]+)"/g)) {
    new vm.Script(body);
    const call = body.match(/^(\w+)\(/);
    if (call) assert.equal(typeof ui[call[1]], 'function', body);
  }
  for (const [,name] of markup.matchAll(/openView\('(\w+)'\)/g)) {
    assert.ok(ids.includes('view-'+name));
  }
});

test('assist keeps preferences and gates the controls on both screens', async () => {
  const {el,ui,model,calls} = page();
  assert.equal(await ui.setPedal(1),false);
  assert.equal(await ui.setBrakeMode(1),false);
  assert.equal(await ui.toggleBool('apChill','自动舒适'),false);
  assert.equal(await ui.toggleAssist(),true);
  assert.equal(el('qAssist').attrs['aria-pressed'],'true');
  assert.equal(await ui.toggleBool('apChill','自动舒适'),true);
  assert.equal(await ui.setPedal(0),true);
  assert.equal(await ui.setBrakeMode(1),true);
  await ui.toggleBattQuick();
  await ui.toggleAssist();
  assert.equal(model.cfg.bPre,1);
  assert.equal(model.cfg.pedal,0);
  assert.equal(model.cfg.apChill,1);
  assert.equal(model.cfg.brkMode,1);
  assert.match(el('driveLock').textContent,/已暂停.*舒适.*急刹/);
  for (const k of ['swAssistChill','swApChill']) {
    assert.equal(el(k).disabled,true);
    assert.equal(el(k).attrs['aria-checked'],'false');
  }
  await ui.toggleAssist();
  for (const k of ['swAssistChill','swApChill']) {
    assert.equal(el(k).disabled,false);
    assert.equal(el(k).attrs['aria-checked'],'true');
  }
  Object.assign(model,{apValid:0,serviceReady:0});
  ui.render(model);
  assert.match(el('stockStatus').textContent,/没有有效/);
  assert.match(el('subSvcMode').textContent,/未就绪/);
  ui.askServiceMode();
  assert.equal(el('modalMask').classList.contains('open'),false);
  assert.equal(calls.length,0);
});

test('ordinary AP, NOA, other active states and stale observations are distinct', async () => {
  const {el,ui,model,respond}=page('http:');
  await ready();
  for (const state of [3,5,4,6,2]) {
    Object.assign(model,{apRaw:state,apValid:1,ap:state>=3,basicAp:state===3});
    model.cfg.noa=state===5;
    ui.render(model);
    assert.equal(el('apStatus').textContent,state===3?'已激活':'未激活');
    assert.equal(el('noaStatus').textContent,state===5?'已激活':'未激活');
    assert.equal(el('stockStatus').textContent.includes('普通 AP 已激活'),state===3);
    assert.equal(el('stockStatus').textContent.includes('NOA 已激活'),state===5);
  }
  Object.assign(model,{apRaw:3,ap:1,basicAp:1});
  ui.render(model);
  respond(()=>response(null,503));
  await ui.fetchState();
  assert.equal(el('apStatus').textContent,'未知');
  assert.equal(el('noaStatus').textContent,'未知');
  assert.match(el('homeDriveTxt').textContent,/未知/);
  assert.equal(el('heroApLanes').attrs.opacity,'0');
});

test('preheat request, power demand and actual heat are independent', async () => {
  const {el,ui,model} = page();
  for (const temp of [{bValid:0},{bValid:1,bTemp:35}]) {
    Object.assign(model,temp);
    await ui.toggleBattQuick();
    assert.equal(model.cfg.bPre,0);
  }
  Object.assign(model,{bTemp:20,bMeasured:0,bRequested:1,bHeatValid:1,bHeat:0});
  ui.render(model);
  assert.equal(await ui.toggleBattQuick(),false);
  assert.match(el('toast').textContent,/等待电池实测均温/);
  assert.equal(model.cfg.bPre,0);
  assert.match(el('cardBatAvg').textContent,/≈/);
  assert.match(el('cardBatLabel').textContent,/估算.*0x312/);
  model.bMeasured=1;
  await ui.toggleBattQuick();
  assert.match(el('cardBatLabel').textContent,/实测.*0x332/);
  assert.equal(el('preRequest').textContent,'已请求');
  assert.equal(el('prePower').textContent,'有请求');
  assert.equal(el('preResponse').textContent,'未加热');
  Object.assign(model,{bValid:0,bMeasured:0,bHeatValid:0,bRequestValid:0});
  await ui.toggleBattQuick();
  assert.equal(model.cfg.bPre,0);
  for (const k of ['prePower','preResponse']) assert.equal(el(k).textContent,'未知');
});

test('estimated battery temperature blocks network start but leaves stop available', async () => {
  const {ui,model,calls,respond}=page('http:');
  await ready();
  model.bMeasured=0;
  assert.equal(await ui.toggleBattQuick(),false);
  assert.equal(calls.filter(x=>x.url==='/api/set').length,0);
  model.cfg.bPre=1;
  respond(url=>{
    if (url==='/api/state') return response(model);
    model.cfg.bPre=0;
    return response({ok:true});
  });
  assert.equal(await ui.toggleBattQuick(),true);
  assert.equal(calls.find(x=>x.url==='/api/set').opts.body,'bPre=0');
});

test('missing feedback, sensor selection, heater shutdown and profile mapping', async () => {
  const {el,ui,model}=page();
  Object.assign(model,{apValid:0,ap:1,parkReady:0,spdValid:0,wValid:0,wStkValid:0,wActValid:0});
  Object.assign(model.thm,{flowOk:0,ambOk:0,evapOk:0,apSource:0x499});
  ui.render(model);
  for (const k of ['apStatus','noaStatus','homeDriveTxt','cTxtWheel','cTxtS4','climPwmTag']) {
    assert.match(el(k).textContent,/未知/);
  }
  for (const k of ['svgBatFlw','svgPtFlw','svgAmbTxt','svgEvapTxt']) assert.match(el(k).textContent,/--/);
  assert.match(el('cardApSub').textContent,/摄像头.*499/);
  await ui.toggleBool('htOn','加热');
  ui.cycleSeat(4);
  ui.cycleWheelHeat();
  assert.equal(model.cfg.sHeat[4],1);
  assert.equal(model.cfg.wHeat,1);
  await ui.toggleBool('htOn','加热');
  assert.ok(model.cfg.sHeat.every(v=>v===-1));
  assert.equal(model.cfg.wHeat,-1);
  for (const profile of [0,1,2,3,0]) {
    ui.saveProfile(profile);
    assert.equal(model.bus[0].port,profile===3?2:1);
    assert.equal(model.bus[1].port,profile===3?1:2);
    assert.equal(model.bus[2].port,3);
    for (const bus of model.bus) if (bus.name!=='BODY') assert.equal(bus.tx,0);
  }
});

test('HTTP failure, JSON rejection, timeout and stale readback never confirm a setting', async () => {
  const {ui,respond,model,el,calls}=page('http:');
  await ready();
  for (const [status,ok] of [[500,true],[200,false]]) {
    respond(()=>response({ok,msg:'保存被拒绝'},status));
    assert.equal(await ui.toggleAssist(),false);
    assert.equal(el('toast').textContent,'保存被拒绝');
    assert.equal(model.cfg.assist,0);
  }
  respond(()=>{throw Object.assign(new Error(),{name:'AbortError'});});
  assert.equal(await ui.toggleAssist(),false);
  assert.match(el('toast').textContent,/超时/);
  respond(url=>response(url==='/api/state' ? model : {ok:true}));
  assert.equal(await ui.toggleAssist(),false);
  assert.match(el('toast').textContent,/不一致/);
  for (const {opts} of calls.filter(x=>x.url==='/api/set')) {
    assert.equal(opts.headers['X-P4-Request'],'1');
    assert.equal(opts.body,'assist=1');
  }
  respond(()=>response(null,503));
  await ui.fetchState();
  assert.match(el('offline').textContent,/请检查连接/);
  assert.equal(el('qAssist').disabled,true);
  assert.equal(await ui.apiSet({assist:1}),false);
});

test('direct Wi-Fi access and hotspot password changes', async () => {
  const {ui,el,calls,respond}=page('http:');
  await ready();
  assert.match(markup,/连接设备 Wi-Fi 后可直接访问管理页面/);
  assert.match(markup,/USB 串口查看随机生成的热点密码/);
  assert.equal(markup.match(/type="password"/g).length,1);
  assert.equal(calls.length,1);
  assert.equal(calls[0].url,'/api/state');
  assert.equal(el('qAssist').disabled,false);
  el('passInp').value='TestWifi-42';
  respond(()=>response({ok:true,reboot:true}));
  ui.saveWifiConfig();
  assert.equal(el('modalDesc').textContent,'保存后网关将重启。请使用新密码重新连接热点。');
  el('modalOkBtn').onclick();
  await ready();
  assert.equal(calls.length,2);
  assert.equal(calls[1].url,'/api/sys');
  assert.equal(calls[1].opts.headers['X-P4-Request'],'1');
  assert.equal(new URLSearchParams(calls[1].opts.body).get('pass'),'TestWifi-42');
  assert.equal(el('passInp').value,'');
  assert.equal(el('offline').textContent,'网关重启中，请用新密码重新连接热点');
});

test('an old poll cannot revert a saved change, and restart pauses polling', async () => {
  const {ui,model,respond,el,calls}=page('http:');
  await ready();
  let resolveOld;
  respond(()=>new Promise(resolve=>{resolveOld=resolve;}));
  const pending=ui.fetchState();
  const current={...model,cfg:{...model.cfg,assist:1}};
  respond(url=>response(url==='/api/state'?current:{ok:true}));
  assert.equal(await ui.toggleAssist(),true);
  resolveOld(response(model));
  await pending;
  assert.equal(el('qAssist').attrs['aria-pressed'],'true');
  respond(()=>response({ok:true,reboot:true}));
  await ui.saveProfile(3);
  const count=calls.length;
  await ui.fetchState();
  assert.equal(calls.length,count);
  assert.equal(calls[count-1].url,'/api/sys');
  assert.equal(calls[count-1].opts.headers['X-P4-Request'],'1');
  assert.match(el('offline').textContent,/重启/);
});

test('OTA needs device confirmation, rejects errors and can retry', async () => {
  const {ui,el,uploads,run}=page('http:');
  await ready();
  function upload(name) {
    ui.uploadOta({files:[{name,size:1024}]});
    if (el('modalMask').classList.contains('open')) el('modalOkBtn').onclick();
  }
  upload('firmware.merged.bin');
  assert.equal(uploads.length,0);
  for (const [status,body] of [[500,'{"ok":true}'],[200,'{"ok":false}'],[200,'bad json'],[0,null],[200,'{"ok":true}']]) {
    upload('firmware.OTA.bin');
    const xhr=uploads.at(-1);
    assert.equal(xhr.headers['X-P4-Request'],'1');
    assert.equal(xhr.url,'/api/ota?wipe=0');
    xhr.upload.onprogress({lengthComputable:true,loaded:1024,total:1024});
    assert.match(el('otaStatus').textContent,/等待设备确认/);
    xhr.status=status;
    xhr.responseText=body;
    if (status===0) xhr.ontimeout();
    else xhr.onload();
    assert.equal(run('writing'),false);
    assert.equal(run('rebootPending'),status===200 && body==='{"ok":true}');
  }
});

test('failed OTA wipe can still cause a reboot and must keep the failure visible', async () => {
  const {ui,el,uploads,run}=page('http:');
  await ready();
  ui.setSw('swOtaWipe',true);
  ui.uploadOta({files:[{name:'firmware.OTA.bin',size:1024}]});
  el('modalOkBtn').onclick();
  const xhr=uploads.at(-1);
  assert.equal(xhr.url,'/api/ota?wipe=1');
  xhr.status=500;
  xhr.responseText=JSON.stringify({ok:false,msg:'清除设置失败，设备将重启',reboot:true});
  xhr.onload();
  assert.equal(run('rebootPending'),true);
  assert.match(el('offline').textContent,/清除设置失败/);
});
