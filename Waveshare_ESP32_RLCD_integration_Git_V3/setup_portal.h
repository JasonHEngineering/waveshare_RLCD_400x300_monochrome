// ============================================================================
//  WiFi + settings setup by QR code  (included from the .ino)
//
//  Start it from the System screen (hold KEY for 2 s). It also starts by itself
//  at boot when no WiFi network can be joined.
//
//    1. The clock opens its own WiFi hotspot "RLCD-Setup-XXXX" with a random
//       password, and shows a QR code for it: scan it with the phone camera
//       to join (Android and iPhone both understand WiFi QR codes).
//    2. A second QR code opens the setup page (http://192.168.4.1, the PIN is
//       in the link). Most phones also pop the page up by themselves.
//    3. Pick your home network from the list, type its password, add the API
//       keys if you like, press Save. The clock joins the network right away
//       and shows the result. If it can't connect, setup opens again.
//
//  If the clock is already on your WiFi, the same page is also reachable at
//  its IP address on your network (shown on screen; PIN needed).
//  Settings are kept in flash and override config.txt on the SD card, until
//  "Forget phone settings" is pressed on the page.
//  A press on KEY closes setup; it also closes after 15 minutes without use.
// ============================================================================
#pragma once
#include <WebServer.h>
#include <DNSServer.h>
#include "qrcode.h"                  // ESP-IDF QR code generator (part of the ESP32 core)

static const unsigned long SETUP_TIMEOUT_MS = 15UL * 60UL * 1000UL;

WebServer *setupWeb = nullptr;
DNSServer *setupDns = nullptr;
bool setupMode = false;
char setupPin[5] = "0000";
char setupApName[24] = "";
char setupApPass[12] = "";
char setupStatus[80] = "";
unsigned long setupLastReq = 0;
int setupBadPins = 0;
unsigned long setupLockUntil = 0;
bool setupNeedRedraw = true;
bool setupReconnect = false;         // WiFi settings changed: try them after the reply is sent
unsigned long setupReconnectAt = 0;
String setupScanJson = "[]";         // networks seen (JSON array)
bool setupScanning = false;

void setupStop(bool reconnect);

// ----------------------------------------------------------------------------
//  The phone page (plain HTML + JS, no external files: works without internet)
// ----------------------------------------------------------------------------
static const char SETUP_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>RLCD clock setup</title>
<style>
body{font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;margin:0;background:#f4f4f1;color:#111}
main{max-width:560px;margin:auto;padding:12px 16px 60px}
h1{font-size:1.4em;margin:.6em 0}h2{font-size:1.05em;margin:1.6em 0 .5em;border-bottom:2px solid #111;padding-bottom:4px}
label{display:block;margin:.55em 0 .2em;color:#444;font-size:.92em}
input,select{width:100%;box-sizing:border-box;padding:10px;border-radius:8px;border:1px solid #999;background:#fff;color:#111;font-size:1em}
input[type=checkbox]{width:auto;transform:scale(1.3);margin-right:8px}
.chk{display:flex;align-items:center;margin:.5em 0}
.row{display:flex;gap:10px}.row>div{flex:1}
button{padding:11px 18px;border:0;border-radius:8px;background:#111;color:#fff;font-size:1em;margin:8px 6px 0 0}
button.grey{background:#777}button.red{background:#a33}
.note{color:#666;font-size:.85em;margin:.3em 0}
#msg{position:sticky;top:0;padding:9px 12px;border-radius:8px;margin:8px 0;display:none;z-index:2}
.ok{background:#cfe9d4}.err{background:#f3c9c9}
.nets{border:1px solid #bbb;border-radius:8px;background:#fff;max-height:240px;overflow:auto}
.net{display:flex;justify-content:space-between;padding:9px 10px;border-bottom:1px solid #eee;cursor:pointer}
.net:hover,.net.sel{background:#e8e8e2}.net small{color:#777}
</style></head><body><main>
<h1>RLCD clock setup</h1>
<div id="msg"></div>
<div id="login">
 <label>PIN shown on the clock</label>
 <input id="pin" inputmode="numeric" maxlength="4" autocomplete="off">
 <button onclick="login()">Open</button>
</div>
<div id="form" style="display:none">

<h2>WiFi</h2>
<p class="note">Tap a network to put it in <b>Network 1</b>. Passwords are never shown; leave one empty to keep it.</p>
<div class="nets" id="nets"><div class="net"><span>Scanning ...</span></div></div>
<button class="grey" onclick="scan()">Scan again</button>
<div class="row"><div><label>Network 1</label><input id="ssid1" autocomplete="off"></div>
<div><label>Password 1 <span id="pass1State" class="note"></span></label><input id="pass1" type="password" placeholder="(unchanged)" autocomplete="off"></div></div>
<div class="chk"><input type="checkbox" onchange="$('pass1').type=this.checked?'text':'password'">Show password</div>
<div class="row"><div><label>Network 2 (backup, optional)</label><input id="ssid2" autocomplete="off"></div>
<div><label>Password 2 <span id="pass2State" class="note"></span></label><input id="pass2" type="password" placeholder="(unchanged)" autocomplete="off"></div></div>

<h2>Ask AI (Claude and ChatGPT)</h2>
<p class="note">Keys are kept on the clock and never shown again here. Use a Claude Console workspace with a
<b>monthly spend limit</b>, and give the OpenAI project a budget, so a leaked key can't cost more than that.</p>
<label>Claude API key <span id="claudeKeyState" class="note"></span></label><input id="claudeKey" type="password" placeholder="(unchanged)" autocomplete="off">
<label>OpenAI API key (speech-to-text and ChatGPT) <span id="openaiKeyState" class="note"></span></label><input id="openaiKey" type="password" placeholder="(unchanged)" autocomplete="off">
<div class="row"><div><label>Claude model</label><select id="askModel">
 <option value="0">Claude Opus 5.5 (best)</option><option value="1">Claude Sonnet 5.5</option>
 <option value="2">Claude Haiku 5.5 (cheapest)</option></select></div>
<div><label>Claude effort</label><select id="askEffort">
 <option value="0">Low (fastest)</option><option value="1">Medium</option><option value="2">High</option></select></div></div>
<div class="row"><div><label>ChatGPT model (OpenAI)</label><input id="gptModel" list="gptModels" autocomplete="off">
<datalist id="gptModels"><option value="gpt-6-luna">fast, cheapest</option><option value="gpt-6.1-terra"></option>
<option value="gpt-6.2-sol">balanced</option><option value="gpt-6.2-astra">best, priciest</option>
</datalist></div>
<div><label>ChatGPT effort</label><select id="gptEffort">
 <option value="0">Low (fastest)</option><option value="1">Medium</option><option value="2">High</option></select></div></div>
<p class="note">Effort is sent to ChatGPT only for reasoning models (gpt-5 / gpt-6 / o-series). Prices per million tokens:
Opus 5.5 $4 in / $20 out, Sonnet 5.5 $2 / $10, Haiku 5.5 $0.10 / $0.50; gpt-6-luna $0.10 / $0.50, gpt-6.2-sol $2 / $10.</p>
<div class="row"><div><label>Tab shown first</label><select id="askProv"><option value="0">Claude</option><option value="1">ChatGPT</option></select></div>
<div><label>Questions per day (both tabs)</label><input id="askDaily" type="number" min="1" max="250"></div></div>
<div class="chk"><input type="checkbox" id="askVoice">Start recording when I speak (otherwise hold the button)</div>
<div class="chk"><input type="checkbox" id="askBeep">Beep when recording starts and stops</div>

<h2>Bus arrivals (LTA DataMall)</h2>
<label>DataMall AccountKey <span id="ltaKeyState" class="note"></span></label><input id="ltaKey" type="password" placeholder="(unchanged)" autocomplete="off">
<div class="row"><div><label>Stop 1 code</label><input id="bus1Code" inputmode="numeric"></div><div><label>Stop 1 name</label><input id="bus1Name"></div></div>
<div class="row"><div><label>Stop 2 code</label><input id="bus2Code" inputmode="numeric"></div><div><label>Stop 2 name</label><input id="bus2Name"></div></div>

<button onclick="save()">Save and connect</button>
<button class="grey" onclick="load()">Undo changes</button>
<button class="red" onclick="forget()">Forget phone settings</button>
<p class="note" id="src"></p>
</div>
</main>
<script>
let PIN='';
const $=id=>document.getElementById(id);
function msg(t,ok){const m=$('msg');m.textContent=t;m.className=ok?'ok':'err';m.style.display='block';}
async function api(path,opt={}){opt.headers=Object.assign({'X-PIN':PIN},opt.headers||{});
 const r=await fetch(path,opt);if(r.status==403)throw new Error('Wrong PIN (or locked for a minute)');
 if(!r.ok)throw new Error('Error '+r.status);return r.json();}
const FIELDS=['ssid1','ssid2','askModel','askEffort','gptModel','gptEffort','askProv','askDaily','bus1Code','bus1Name','bus2Code','bus2Name'];
const CHECKS=['askVoice','askBeep'];
const SECRETS=['pass1','pass2','claudeKey','openaiKey','ltaKey'];
function esc(s){return s.replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));}
async function login(){PIN=$('pin').value.trim();try{await load();$('login').style.display='none';$('form').style.display='block';msg('Connected to the clock',true);scan();}catch(e){msg(e.message,false);}}
async function load(){const s=await api('/api/settings');
 FIELDS.forEach(k=>{if(k in s)$(k).value=s[k];});CHECKS.forEach(k=>$(k).checked=!!s[k]);
 SECRETS.forEach(k=>{$(k).value='';const st=$(k+'State');if(st)st.textContent=s[k+'Set']?'(set)':'(not set)';});
 $('src').textContent=s.fromPhone?'Using settings saved from this page (they override config.txt on the SD card).':'Using config.txt from the SD card.';}
function bars(r){return r>=-55?'\u2582\u2584\u2586\u2588':r>=-67?'\u2582\u2584\u2586':r>=-78?'\u2582\u2584':'\u2582';}
async function scan(){try{let r=await api('/api/scan?start=1');
 for(let i=0;i<12&&r.scanning;i++){await new Promise(z=>setTimeout(z,1000));r=await api('/api/scan');}
 const L=$('nets');if(!r.nets.length){L.innerHTML='<div class="net"><span>No networks found</span></div>';return;}
 L.innerHTML=r.nets.map(n=>`<div class="net" data-s="${esc(n.s)}"><span>${esc(n.s)}${n.o?'':' &#128274;'}</span><small>${bars(n.r)} ${n.r} dBm</small></div>`).join('');
 L.querySelectorAll('.net').forEach(d=>d.onclick=()=>{L.querySelectorAll('.net').forEach(x=>x.classList.remove('sel'));d.classList.add('sel');
  if($('ssid1').value!=d.dataset.s){$('ssid1').value=d.dataset.s;$('pass1').value='';}$('pass1').focus();});
 }catch(e){msg(e.message,false);}}
async function save(){const s={};FIELDS.forEach(k=>s[k]=$(k).value.trim());CHECKS.forEach(k=>s[k]=$(k).checked);
 SECRETS.forEach(k=>{if($(k).value)s[k]=$(k).value;});
 if(!s.ssid1){msg('Choose a WiFi network first',false);return;}
 try{const r=await api('/api/settings',{method:'POST',body:JSON.stringify(s)});msg(r.msg||'Saved',true);
  if(!r.reconnect)load();}catch(e){msg(e.message,false);}}
async function forget(){if(!confirm('Forget everything saved from this page and go back to config.txt on the SD card?'))return;
 try{const r=await api('/api/reset',{method:'POST'});msg(r.msg,true);load();}catch(e){msg(e.message,false);}}
const qp=new URLSearchParams(location.search).get('pin');if(qp){$('pin').value=qp;login();}
</script></body></html>)HTML";

// ----------------------------------------------------------------------------
//  Web handlers
// ----------------------------------------------------------------------------
static bool setupPinOk()
{
  setupLastReq = millis();
  if (millis() < setupLockUntil) return false;
  if (setupWeb->header("X-PIN") == setupPin) { setupBadPins = 0; return true; }
  if (++setupBadPins >= 5) { setupLockUntil = millis() + 60000; setupBadPins = 0; }   // slow down guessing
  return false;
}

static bool setupAuth()
{
  if (setupPinOk()) return true;
  setupWeb->send(403, "application/json", "{\"error\":\"pin\"}");
  return false;
}

static void setupSendJson(JsonDocument &doc)
{
  String out;
  serializeJson(doc, out);
  setupWeb->send(200, "application/json", out);
}

static void setupCollectScan()
{
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) return;
  setupScanning = false;
  if (n < 0) return;
  JsonDocument d;
  JsonArray a = d.to<JsonArray>();
  for (int i = 0; i < n && a.size() < 25; i++) {
    String s = WiFi.SSID(i);
    if (!s.length()) continue;
    bool dup = false;                                    // the same name on several access points: keep the strongest
    for (JsonObject o : a) if (s == (const char *)o["s"]) { dup = true; if ((int)o["r"] < WiFi.RSSI(i)) o["r"] = WiFi.RSSI(i); }
    if (dup) continue;
    JsonObject o = a.add<JsonObject>();
    o["s"] = s; o["r"] = WiFi.RSSI(i); o["o"] = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
  }
  WiFi.scanDelete();
  setupScanJson = "";
  serializeJson(d, setupScanJson);
}

static void handleScan()
{
  if (!setupAuth()) return;
  if (setupWeb->hasArg("start") && !setupScanning) {
    if (WiFi.scanNetworks(true) == WIFI_SCAN_FAILED) Serial.println("[setup] scan failed to start");
    else setupScanning = true;
  }
  setupCollectScan();
  setupWeb->send(200, "application/json",
                 String("{\"scanning\":") + (setupScanning ? "true" : "false") + ",\"nets\":" + setupScanJson + "}");
}

static void handleGetSettings()
{
  if (!setupAuth()) return;
  JsonDocument d;
  d["ssid1"] = cfg.ssid1; d["ssid2"] = cfg.ssid2;
  d["pass1Set"] = cfg.pass1[0] != 0; d["pass2Set"] = cfg.pass2[0] != 0;            // never the secrets
  d["claudeKeySet"] = cfg.claudeKey[0] != 0; d["openaiKeySet"] = cfg.openaiKey[0] != 0; d["ltaKeySet"] = cfg.ltaKey[0] != 0;
  d["askModel"] = cfg.askModel; d["askEffort"] = cfg.askEffort;
  d["gptModel"] = cfg.gptModel; d["gptEffort"] = cfg.gptEffort;
  d["askProv"] = cfg.askProv;   d["askDaily"] = cfg.askDaily;
  d["askVoice"] = cfg.askVoice; d["askBeep"] = cfg.askBeep;
  d["bus1Code"] = cfg.bus1Code; d["bus1Name"] = cfg.bus1Name;
  d["bus2Code"] = cfg.bus2Code; d["bus2Name"] = cfg.bus2Name;
  d["fromPhone"] = cfgFromPhone;
  setupSendJson(d);
}

static void handlePostSettings()
{
  if (!setupAuth()) return;
  JsonDocument d;
  if (deserializeJson(d, setupWeb->arg("plain"))) { setupWeb->send(400, "application/json", "{\"error\":\"json\"}"); return; }
  String oldS1 = cfg.ssid1, oldP1 = cfg.pass1, oldS2 = cfg.ssid2, oldP2 = cfg.pass2;
  auto num = [&](const char *k, int lo, int hi, int cur) {
    if (!d[k].is<const char *>() && !d[k].is<int>()) return cur;
    int v = d[k].is<int>() ? d[k].as<int>() : atoi(d[k].as<const char *>());
    return constrain(v, lo, hi);
  };
  auto str = [&](const char *k, char *dst, size_t n) { if (d[k].is<const char *>()) copyStr(dst, n, d[k].as<const char *>()); };
  str("ssid1", cfg.ssid1, sizeof(cfg.ssid1));
  str("ssid2", cfg.ssid2, sizeof(cfg.ssid2));
  if (oldS1 != cfg.ssid1 && !d["pass1"].is<const char *>()) cfg.pass1[0] = 0;   // new network, no password typed: open network
  if (oldS2 != cfg.ssid2 && !d["pass2"].is<const char *>()) cfg.pass2[0] = 0;
  str("pass1", cfg.pass1, sizeof(cfg.pass1));            // secrets: only sent when typed in
  str("pass2", cfg.pass2, sizeof(cfg.pass2));
  str("claudeKey", cfg.claudeKey, sizeof(cfg.claudeKey));
  str("openaiKey", cfg.openaiKey, sizeof(cfg.openaiKey));
  str("ltaKey", cfg.ltaKey, sizeof(cfg.ltaKey));
  cfg.askModel = num("askModel", 0, 2, cfg.askModel);
  cfg.askEffort = num("askEffort", 0, 2, cfg.askEffort);
  cfg.gptEffort = num("gptEffort", 0, 2, cfg.gptEffort);
  cfg.askProv = num("askProv", 0, 1, cfg.askProv);
  cfg.askDaily = num("askDaily", 1, 250, cfg.askDaily);
  if (d["askVoice"].is<bool>()) cfg.askVoice = d["askVoice"];
  if (d["askBeep"].is<bool>()) cfg.askBeep = d["askBeep"];
  if (d["gptModel"].is<const char *>()) {                // OpenAI model ID: letters, digits, - . _ only
    String m = d["gptModel"].as<const char *>(); m.trim();
    bool okId = m.length() > 0 && m.length() < sizeof(cfg.gptModel);
    for (size_t i = 0; i < m.length() && okId; i++) { char c = m[i]; okId = isalnum(c) || c == '-' || c == '.' || c == '_'; }
    if (okId) copyStr(cfg.gptModel, sizeof(cfg.gptModel), m.c_str());
  }
  str("bus1Code", cfg.bus1Code, sizeof(cfg.bus1Code)); str("bus1Name", cfg.bus1Name, sizeof(cfg.bus1Name));
  str("bus2Code", cfg.bus2Code, sizeof(cfg.bus2Code)); str("bus2Name", cfg.bus2Name, sizeof(cfg.bus2Name));
  settingsSave();
  bool wifiChanged = oldS1 != cfg.ssid1 || oldP1 != cfg.pass1 || oldS2 != cfg.ssid2 || oldP2 != cfg.pass2 ||
                     WiFi.status() != WL_CONNECTED;
  setupNeedRedraw = true;
  if (wifiChanged) {
    snprintf(setupStatus, sizeof(setupStatus), "Saved - joining \"%s\" ...", cfg.ssid1);
    setupReconnect = true;
    setupReconnectAt = millis() + 1500;                  // let the reply reach the phone first
    setupWeb->send(200, "application/json",
                   String("{\"ok\":true,\"reconnect\":true,\"msg\":\"Saved. The clock is now joining ") + cfg.ssid1 +
                   " - this page will stop working; check the clock's screen. If it can't connect, setup opens again.\"}");
  } else {
    snprintf(setupStatus, sizeof(setupStatus), "Settings saved");
    setupWeb->send(200, "application/json", "{\"ok\":true,\"msg\":\"Saved. Press the clock's button to close setup.\"}");
  }
}

static void handleReset()
{
  if (!setupAuth()) return;
  settingsClearNvs();
  settingsLoadAll("/sdcard/config.txt");
  snprintf(setupStatus, sizeof(setupStatus), "Phone settings forgotten (config.txt)");
  setupNeedRedraw = true;
  setupWeb->send(200, "application/json", "{\"ok\":true,\"msg\":\"Back to config.txt on the SD card.\"}");
}

// Captive portal: any address the phone tries opens the setup page
static void handleCaptive()
{
  setupLastReq = millis();
  String host = setupWeb->hostHeader();
  if (host == WiFi.softAPIP().toString() || (WiFi.status() == WL_CONNECTED && host == WiFi.localIP().toString())) {
    setupWeb->send(404, "text/plain", "Not found");
    return;
  }
  setupWeb->sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/?pin=" + setupPin, true);
  setupWeb->send(302, "text/plain", "");
}

// ----------------------------------------------------------------------------
//  The setup screen on the clock (black = 1 on this canvas)
// ----------------------------------------------------------------------------
static int qrX = 0, qrY = 0, qrBox = 140;
static void qrDraw(esp_qrcode_handle_t q)
{
  int n = esp_qrcode_get_size(q);
  int scale = max(2, min(5, qrBox / (n + 2)));
  int px = (n + 2) * scale;                              // 1-module quiet zone (the screen around it is white too)
  int ox = qrX + (qrBox - px) / 2, oy = qrY;
  canvas.fillRect(ox, oy, px, px, 0);
  for (int y = 0; y < n; y++)
    for (int x = 0; x < n; x++)
      if (esp_qrcode_get_module(q, x, y))
        canvas.fillRect(ox + (x + 1) * scale, oy + (y + 1) * scale, scale, scale, 1);
}

static void setupQr(int x, int y, const String &text)
{
  qrX = x; qrY = y;
  esp_qrcode_config_t qc = ESP_QRCODE_CONFIG_DEFAULT();
  qc.display_func = qrDraw;
  qc.max_qrcode_version = 10;
  qc.qrcode_ecc_level = ESP_QRCODE_ECC_LOW;
  esp_qrcode_generate(&qc, text.c_str());
}

// WiFi QR text: \ ; , : " must be escaped
static String setupQrEsc(const char *s)
{
  String o;
  for (; *s; s++) { if (strchr("\\;,:\"", *s)) o += '\\'; o += *s; }
  return o;
}

static void setupPrintCentered(const char *s, int cx, int y)
{
  int16_t x1, y1; uint16_t w, h;
  canvas.getTextBounds(s, 0, 0, &x1, &y1, &w, &h);
  canvas.setCursor(cx - w / 2, y);
  canvas.print(s);
}

void drawSetupScreen()
{
  setupNeedRedraw = false;
  canvas.fillScreen(0);
  canvas.setTextWrap(false);
  canvas.setTextColor(1);
  canvas.setFont(&FreeSansBold12pt7b);
  setupPrintCentered("WiFi setup", W / 2, 20);

  // left: join the clock's hotspot; right: open the page
  String wifiQr = String("WIFI:T:WPA;S:") + setupQrEsc(setupApName) + ";P:" + setupQrEsc(setupApPass) + ";;";
  String urlQr = String("http://") + WiFi.softAPIP().toString() + "/?pin=" + setupPin;
  setupQr(14, 28, wifiQr);
  setupQr(W - 14 - qrBox, 28, urlQr);
  canvas.setFont(&FreeSansBold9pt7b);
  setupPrintCentered("1. Scan to join", 14 + qrBox / 2, 190);
  setupPrintCentered("2. Scan to set up", W - 14 - qrBox / 2, 190);
  canvas.setFont(&FreeSans9pt7b);
  setupPrintCentered(setupApName, 14 + qrBox / 2, 208);
  setupPrintCentered((String("pw ") + setupApPass).c_str(), 14 + qrBox / 2, 225);
  setupPrintCentered(WiFi.softAPIP().toString().c_str(), W - 14 - qrBox / 2, 208);
  setupPrintCentered((String("PIN ") + setupPin).c_str(), W - 14 - qrBox / 2, 225);
  // middle arrow
  canvas.fillTriangle(W / 2 - 8, 90, W / 2 - 8, 110, W / 2 + 6, 100, 1);

  canvas.drawFastHLine(0, 236, W, 1);
  if (WiFi.status() == WL_CONNECTED) {
    String s = "Also on " + WiFi.SSID().substring(0, 16) + ": http://" + WiFi.localIP().toString();
    setupPrintCentered(s.c_str(), W / 2, 254);
  } else {
    setupPrintCentered("Not connected to a WiFi network", W / 2, 254);
  }
  canvas.setFont(&FreeSansBold9pt7b);
  if (setupStatus[0]) setupPrintCentered(setupStatus, W / 2, 274);
  canvas.setFont(&FreeSans9pt7b);
  long left = (long)(SETUP_TIMEOUT_MS - (millis() - setupLastReq)) / 60000L;
  char b[64]; snprintf(b, sizeof(b), "Press the button to close (auto in %ld min)", max(1L, left + 1));
  setupPrintCentered(b, W / 2, 294);
  pushCanvasToRLCD(false);
}

// ----------------------------------------------------------------------------
//  Start / stop / loop
// ----------------------------------------------------------------------------
void setupStart(const char *why)
{
  if (setupMode) return;
  snprintf(setupPin, sizeof(setupPin), "%04u", (unsigned)(esp_random() % 10000));
  static const char AL[] = "abcdefghjkmnpqrstuvwxyz23456789";       // no look-alike characters
  for (int i = 0; i < 8; i++) setupApPass[i] = AL[esp_random() % (sizeof(AL) - 1)];
  setupApPass[8] = 0;
  uint8_t mac[6]; WiFi.macAddress(mac);
  snprintf(setupApName, sizeof(setupApName), "RLCD-Setup-%02X%02X", mac[4], mac[5]);
  copyStr(setupStatus, sizeof(setupStatus), why ? why : "");
  setupBadPins = 0; setupLockUntil = 0; setupReconnect = false;

  bool wasConnected = WiFi.status() == WL_CONNECTED;
  if (!wasConnected) { WiFi.disconnect(true); delay(100); }
  WiFi.mode(WIFI_AP_STA);
  // first scan before the hotspot starts (scanning later can briefly drop phones from it)
  int n = WiFi.scanNetworks(false);
  Serial.printf("[setup] %d networks found\n", n);
  setupScanning = false;
  setupCollectScan();
  WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1), IPAddress(255, 255, 255, 0));
  if (!WiFi.softAP(setupApName, setupApPass)) Serial.println("[setup] softAP failed");
  delay(200);

  setupDns = new DNSServer();
  setupDns->setErrorReplyCode(DNSReplyCode::NoError);
  setupDns->start(53, "*", WiFi.softAPIP());

  setupWeb = new WebServer(80);
  const char *hdrs[] = {"X-PIN"};
  setupWeb->collectHeaders(hdrs, 1);
  setupWeb->on("/", HTTP_GET, []() {
    setupLastReq = millis();
    String host = setupWeb->hostHeader();
    if (host.length() && host != WiFi.softAPIP().toString() && !(WiFi.status() == WL_CONNECTED && host == WiFi.localIP().toString())) {
      handleCaptive(); return;
    }
    setupWeb->send_P(200, "text/html", SETUP_HTML);
  });
  setupWeb->on("/api/settings", HTTP_GET, handleGetSettings);
  setupWeb->on("/api/settings", HTTP_POST, handlePostSettings);
  setupWeb->on("/api/scan", HTTP_GET, handleScan);
  setupWeb->on("/api/reset", HTTP_POST, handleReset);
  setupWeb->onNotFound(handleCaptive);                   // generate_204, hotspot-detect.html, connecttest.txt, ...
  setupWeb->begin();

  setupMode = true;
  setupLastReq = millis();
  setupNeedRedraw = true;
  Serial.printf("[setup] hotspot \"%s\" password %s, http://%s/?pin=%s\n", setupApName, setupApPass,
                WiFi.softAPIP().toString().c_str(), setupPin);
}

void setupStop(bool reconnect)
{
  if (!setupMode) return;
  if (setupWeb) { setupWeb->stop(); delete setupWeb; setupWeb = nullptr; }
  if (setupDns) { setupDns->stop(); delete setupDns; setupDns = nullptr; }
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  setupMode = false;
  Serial.println("[setup] closed");
  (void)reconnect;
}

// Called from loop() while setup mode is on. Returns true when setup has just
// ended (the caller redraws its screen).
bool setupLoop(bool buttonPressed)
{
  if (!setupMode) return false;
  if (setupDns) setupDns->processNextRequest();
  if (setupWeb) setupWeb->handleClient();
  if (setupScanning) setupCollectScan();

  if (setupReconnect && (long)(millis() - setupReconnectAt) >= 0) {
    setupReconnect = false;
    setupStop(true);
    WiFi.disconnect(true);
    delay(200);
    snprintf(setupStatus, sizeof(setupStatus), "Joining \"%s\" ...", cfg.ssid1);
    canvas.fillScreen(0);
    canvas.setTextColor(1);
    canvas.setFont(&FreeSansBold12pt7b);
    setupPrintCentered(setupStatus, W / 2, 150);
    pushCanvasToRLCD(false);
    if (connectWiFi()) {
      canvas.fillScreen(0);
      canvas.setFont(&FreeSansBold18pt7b);
      setupPrintCentered("Connected", W / 2, 130);
      canvas.setFont(&FreeSansBold12pt7b);
      setupPrintCentered(WiFi.SSID().c_str(), W / 2, 170);
      setupPrintCentered(WiFi.localIP().toString().c_str(), W / 2, 200);
      pushCanvasToRLCD(false);
      delay(2500);
      return true;
    }
    setupStart("Couldn't join - check the password");
    return false;
  }

  if (buttonPressed || millis() - setupLastReq >= SETUP_TIMEOUT_MS) {
    setupStop(false);
    return true;
  }
  static unsigned long lastMinute = 0;
  if (millis() - lastMinute >= 60000) { lastMinute = millis(); setupNeedRedraw = true; }   // countdown text
  if (setupNeedRedraw) drawSetupScreen();
  return false;
}
