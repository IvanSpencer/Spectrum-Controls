#pragma once
const char BLE_COLOR_PAGE[] PROGMEM = R"HTML(
<!doctype html><html><head><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Bluetooth spectrum colors</title><style>
body{font:16px system-ui;background:#16191c;color:#eee;max-width:650px;margin:auto;padding:16px}
.band{display:flex;align-items:center;justify-content:space-between;background:#262b30;padding:10px 14px;margin:8px 0;border-radius:12px}
input[type=color]{width:58px;height:42px;border:0;background:none}button{padding:12px;border:0;border-radius:8px;margin:4px;font-size:16px}
small{color:#aab5bc}
</style></head><body><h1>Bluetooth spectrum colors</h1>
<button id="connect">Connect Bluetooth</button><button id="save" disabled>Save colors</button>
<button id="reset" disabled>Restore defaults</button><p id="status">Connect to Spectrum-BLE.</p>
<section>
<h2>Light outputs</h2>
<p><label><input type="checkbox" id="box" checked disabled> Box lights</label></p>
<p><label><input type="checkbox" id="string" checked disabled> String lights</label></p>
<small>Both outputs play the same 50-pixel pattern when enabled.</small>
</section>
<section>
<h2>Light response</h2>
<p><label>Attack <output id="attackValue">1.00</output><br>
<input id="attack" type="range" min="0" max="1" step="0.01" value="1" disabled></label></p>
<p><label>Release <output id="releaseValue">0.70</output><br>
<input id="release" type="range" min="0" max="1" step="0.01" value="0.7" disabled></label></p>
<small>Higher values brighten or fade faster. Save colors also saves these settings.</small>
</section>
<section>
<h2>Named presets</h2>
<input id="presetName" maxlength="40" placeholder="Preset name">
<button id="storePreset" disabled>Save preset</button><br>
<select id="presetList" aria-label="Saved presets"></select>
<button id="applyPreset" disabled>Apply</button><button id="deletePreset">Delete</button>
</section>
<div id="bands"></div><script>
const serviceId='793b1000-80e2-4c0f-8c2e-3cb44b1a9281';
const commandId='793b1001-80e2-4c0f-8c2e-3cb44b1a9281';
const readId='793b1002-80e2-4c0f-8c2e-3cb44b1a9281';
const responseId='793b1003-80e2-4c0f-8c2e-3cb44b1a9281';
let device,command,reader,responseReader,queue=Promise.resolve(),responseTimer;
const statusEl=document.getElementById('status');
function showResponse(a,r){
 for(const [name,value] of [['attack',a],['release',r]]){
  document.getElementById(name).value=value;
  document.getElementById(name+'Value').textContent=Number(value).toFixed(2);
 }
}
async function loadResponse(){
 const data=await responseReader.readValue();
 showResponse(data.getUint8(0)/255,data.getUint8(1)/255);
 const mask=data.getUint8(2);
 document.getElementById('box').checked=!!(mask&1);
 document.getElementById('string').checked=!!(mask&2);
}
function sendOutputs(){
 const mask=(document.getElementById('box').checked?1:0)|(document.getElementById('string').checked?2:0);
 return send([252,mask]);
}
for(const id of ['box','string'])document.getElementById(id).addEventListener('change',()=>sendOutputs());
for(const name of ['attack','release']){
 document.getElementById(name).addEventListener('input',()=>{
  document.getElementById(name+'Value').textContent=Number(document.getElementById(name).value).toFixed(2);
  clearTimeout(responseTimer);
  responseTimer=setTimeout(()=>{
   if(command)send([253,...['attack','release'].map(n=>Math.round(Number(document.getElementById(n).value)*255))]);
  },100);
 });
}
const presetKey='spectrum-presets-v1';
function presets(){
 try{return JSON.parse(localStorage.getItem(presetKey)||'{}')}catch(e){return {}}
}
function refreshPresets(){
 const list=document.getElementById('presetList');list.replaceChildren();
 Object.keys(presets()).sort().forEach(name=>{
  const opt=document.createElement('option');opt.value=name;opt.textContent=name;list.append(opt);
 });
 document.getElementById('deletePreset').disabled=!list.options.length;
 document.getElementById('applyPreset').disabled=!command||!list.options.length;
}
function storePresets(data){
 try{localStorage.setItem(presetKey,JSON.stringify(data));refreshPresets();return true}
 catch(e){statusEl.textContent='Browser storage unavailable.';return false}
}
document.getElementById('storePreset').onclick=()=>{
 const name=document.getElementById('presetName').value.trim();
 const colors=Array.from(document.querySelectorAll('#bands input[type=color]'),el=>el.value);
 if(!name||colors.length!==20){statusEl.textContent='Enter a name and connect first.';return}
 const data=presets();
 Object.defineProperty(data,name,{value:colors,enumerable:true,configurable:true,writable:true});
 if(storePresets(data))statusEl.textContent='Preset saved on this browser.';
};
document.getElementById('deletePreset').onclick=()=>{
 const data=presets(),name=document.getElementById('presetList').value;
 if(!name||!confirm('Delete preset "'+name+'"?'))return;
 delete data[name];if(storePresets(data))statusEl.textContent='Preset deleted.';
};
document.getElementById('applyPreset').onclick=async()=>{
 const colors=presets()[document.getElementById('presetList').value];
 if(!command||!Array.isArray(colors)||colors.length!==20||colors.some(c=>!/^#[0-9a-f]{6}$/i.test(c))){
  statusEl.textContent='Invalid preset or disconnected.';return;
 }
 const inputs=document.querySelectorAll('#bands input[type=color]');
 for(let i=0;i<20;i++){
  const v=parseInt(colors[i].slice(1),16);
  inputs[i].value=colors[i];inputs[i].previousElementSibling.textContent=colors[i].toUpperCase();
  await send([i,(v>>16)&255,(v>>8)&255,v&255]);
 }
 statusEl.textContent='Preset sent. Tap Save colors to keep it on the ESP32.';
};
refreshPresets();
function connected(on){
 document.getElementById('save').disabled=!on;
 document.getElementById('reset').disabled=!on;
 document.getElementById('connect').textContent=on?'Disconnect':'Connect Bluetooth';
 document.getElementById('storePreset').disabled=!on;
 for(const name of ['attack','release'])document.getElementById(name).disabled=!on;
 for(const name of ['box','string'])document.getElementById(name).disabled=!on;
 refreshPresets();
}
function send(bytes){
 queue=queue.then(()=>{if(!command)throw Error('Disconnected');return command.writeValue(new Uint8Array(bytes));})
 .catch(e=>{statusEl.textContent='Write failed: '+e.message});
 return queue;
}
async function load(){
 const data=await reader.readValue();
 if(data.byteLength!==60)throw Error('Unexpected palette size');
 const root=document.getElementById('bands');root.replaceChildren();
 for(let i=0;i<20;i++){
  const rgb=[data.getUint8(i*3),data.getUint8(i*3+1),data.getUint8(i*3+2)];
  const row=document.createElement('div');row.className='band';
  const label=document.createElement('span');
  const lo=Math.round(30*Math.pow(16000/30,i/20)),hi=Math.round(30*Math.pow(16000/30,(i+1)/20));
  label.textContent='Band '+(i+1)+' · '+lo+'–'+hi+' Hz';
  const hex=document.createElement('small');
  const input=document.createElement('input');input.type='color';
  input.value='#'+rgb.map(x=>x.toString(16).padStart(2,'0')).join('');
  hex.textContent=input.value.toUpperCase();
  input.addEventListener('change',()=>{
   hex.textContent=input.value.toUpperCase();
   const v=parseInt(input.value.slice(1),16);
   send([i,(v>>16)&255,(v>>8)&255,v&255]);
  });
  row.append(label,hex,input);root.append(row);
 }
}
document.getElementById('connect').onclick=async()=>{
 if(device&&device.gatt.connected){device.gatt.disconnect();return}
 try{
  if(!navigator.bluetooth)throw Error('Web Bluetooth unavailable on this page. Open in a Web Bluetooth capable secure context.');
  device=await navigator.bluetooth.requestDevice({filters:[{services:[serviceId]}]});
  device.addEventListener('gattserverdisconnected',()=>{command=null;reader=null;connected(false);statusEl.textContent='Disconnected.'});
  const server=await device.gatt.connect();
  const service=await server.getPrimaryService(serviceId);
  command=await service.getCharacteristic(commandId);
  reader=await service.getCharacteristic(readId);
  responseReader=await service.getCharacteristic(responseId);
  await load();await loadResponse();connected(true);statusEl.textContent='Connected.';
 }catch(e){if(device&&device.gatt.connected)device.gatt.disconnect();statusEl.textContent=e.message;}
};
document.getElementById('save').onclick=()=>{clearTimeout(responseTimer);send([253,...['attack','release'].map(n=>Math.round(Number(document.getElementById(n).value)*255))]);send([254]);queue.then(()=>{statusEl.textContent='Save requested.'})};
document.getElementById('reset').onclick=async()=>{clearTimeout(responseTimer);await send([255]);try{await load();await loadResponse();statusEl.textContent='Defaults restored. Save to keep them.'}catch(e){statusEl.textContent=e.message}};
</script></body></html>
)HTML";
