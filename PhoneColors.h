#pragma once

#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include "BlePage.h"

// Local access point. Change the password here if desired (8+ characters).
constexpr const char* COLOR_WIFI_NAME = "Spectrum-Colors";
constexpr const char* COLOR_WIFI_PASSWORD = "spectrum20";
// Enable only when using the Wi-Fi fallback. BLE needs internal heap at startup.
constexpr bool ENABLE_WIFI_CONTROLS = false;
WebServer colorServer(80);
Preferences colorPrefs;

const char COLOR_PAGE[] PROGMEM = R"HTML(
<!doctype html><html><head><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Spectrum colors</title><style>
body{font:16px system-ui;background:#16191c;color:#eee;max-width:650px;margin:auto;padding:16px}
.band{display:flex;align-items:center;justify-content:space-between;background:#262b30;padding:10px 14px;margin:8px 0;border-radius:12px}
input[type=color]{width:58px;height:42px;border:0;background:none}
button{padding:12px 18px;border:0;border-radius:8px;font-size:16px;margin:4px}
small{color:#aab5bc} #status{min-height:1.4em}
</style></head><body><h1>Spectrum colors</h1>
<p>Choose a color for each frequency band. Changes preview on the lights when audio triggers them.</p>
<button onclick="save()">Save colors</button><button onclick="resetColors()">Restore defaults</button>
<p id="status"></p><div id="bands"></div>
<script>
let queue=Promise.resolve();
const statusEl=document.getElementById('status');
function request(url){return fetch(url).then(r=>{if(!r.ok)throw Error('Request failed');return r})}
function change(i,v,label){
 label.textContent=v.toUpperCase();
 queue=queue.then(()=>request('/set?band='+i+'&color='+v.slice(1))).then(()=>{statusEl.textContent='Preview updated. Save to keep changes.'}).catch(()=>{statusEl.textContent='Update failed. Try again.'});
}
async function load(){
 try{
 const data=await (await request('/colors')).json();
 const root=document.getElementById('bands');root.replaceChildren();
 data.forEach((b,i)=>{
 const row=document.createElement('div');row.className='band';
 const info=document.createElement('div');info.textContent='Band '+(i+1);
 const freq=document.createElement('small');freq.textContent=b.lo+'–'+b.hi+' Hz';
 info.append(document.createElement('br'),freq);
 const label=document.createElement('small');label.textContent=b.color.toUpperCase();
 const input=document.createElement('input');input.type='color';input.value=b.color;
 input.setAttribute('aria-label','Band '+(i+1)+' color');
 input.addEventListener('change',()=>change(i,input.value,label));
 row.append(info,label,input);root.append(row);
 });
 }catch(e){statusEl.textContent='Could not load colors.'}
}
async function save(){try{await queue;await request('/save');statusEl.textContent='Colors saved to the ESP32.'}catch(e){statusEl.textContent='Save failed.'}}
async function resetColors(){try{await queue;await request('/reset');await load();statusEl.textContent='Defaults restored. Save to keep them.'}catch(e){statusEl.textContent='Reset failed.'}}
load();
</script></body></html>
)HTML";

void startPhoneColors() {
  colorPrefs.begin("spectrum", false);
  attack = constrain(colorPrefs.getFloat("attack", DEFAULT_ATTACK), 0.0f, 1.0f);
  release = constrain(colorPrefs.getFloat("release", DEFAULT_RELEASE), 0.0f, 1.0f);
  outputMask = colorPrefs.getUChar("outputs", 3) & 3;
  for (int i = 0; i < NUM_BANDS; ++i) {
    char key[8];
    snprintf(key, sizeof(key), "c%d", i);
    bandColors[i] = colorPrefs.getUInt(key, DEFAULT_BAND_COLORS[i]) & 0xFFFFFF;
  }
  if (!ENABLE_WIFI_CONTROLS) return;
  WiFi.mode(WIFI_AP);
  WiFi.softAP(COLOR_WIFI_NAME, COLOR_WIFI_PASSWORD);
  Serial.print("Phone color controls: http://");
  Serial.println(WiFi.softAPIP());
  colorServer.on("/", HTTP_GET, []() {
    colorServer.send_P(200, "text/html", COLOR_PAGE);
  });
  colorServer.on("/ble", HTTP_GET, []() {
    colorServer.send_P(200, "text/html", BLE_COLOR_PAGE);
  });
  colorServer.on("/colors", HTTP_GET, []() {
    String json = "[";
    for (int i = 0; i < NUM_BANDS; ++i) {
      char item[100];
      int lo = roundf(MIN_HZ * powf(MAX_HZ / MIN_HZ, (float)i / NUM_BANDS));
      int hi = roundf(MIN_HZ * powf(MAX_HZ / MIN_HZ, (float)(i + 1) / NUM_BANDS));
      snprintf(item, sizeof(item), "%s{\"color\":\"#%06lX\",\"lo\":%d,\"hi\":%d}",
               i ? "," : "", (unsigned long)bandColors[i], lo, hi);
      json += item;
    }
    json += "]";
    colorServer.send(200, "application/json", json);
  });
  colorServer.on("/set", HTTP_GET, []() {
    String band = colorServer.arg("band"), color = colorServer.arg("color");
    if (!band.length() || band.length() > 2 || color.length() != 6) {
      colorServer.send(400, "text/plain", "Invalid color or band"); return;
    }
    for (unsigned i = 0; i < band.length(); ++i)
      if (!isDigit(band[i])) { colorServer.send(400, "text/plain", "Invalid band"); return; }
    for (unsigned i = 0; i < color.length(); ++i)
      if (!isHexadecimalDigit(color[i])) { colorServer.send(400, "text/plain", "Invalid color"); return; }
    int index = band.toInt();
    if (index >= NUM_BANDS) { colorServer.send(400, "text/plain", "Invalid band"); return; }
    bandColors[index] = strtoul(color.c_str(), nullptr, 16);
    colorServer.send(200, "text/plain", "OK");
  });
  colorServer.on("/save", HTTP_GET, []() {
    for (int i = 0; i < NUM_BANDS; ++i) {
      char key[8]; snprintf(key, sizeof(key), "c%d", i);
      colorPrefs.putUInt(key, bandColors[i]);
    }
    colorServer.send(200, "text/plain", "OK");
  });
  colorServer.on("/reset", HTTP_GET, []() {
    for (int i = 0; i < NUM_BANDS; ++i) bandColors[i] = DEFAULT_BAND_COLORS[i];
    colorServer.send(200, "text/plain", "OK");
  });
  colorServer.begin();
}
