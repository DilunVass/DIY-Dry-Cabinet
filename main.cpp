#include <Wire.h>
#include <Adafruit_AM2320.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <ESPmDNS.h>

// ---------- WiFi ----------
const char* WIFI_SSID = "YOUR_WIFI_NAME";
const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";

// ---------- Pins ----------
#define SIGNAL_PIN  25
#define SDA_PIN     21
#define SCL_PIN     22
#define ACTIVE_LOW  false

// ---------- Settings (changed via WiFi, saved in flash) ----------
float targetRH = 10.0;     // %
float dryWork  = 3.0;      // minutes ON while humidity is above target (DRY mode)
float dryRest  = 1.0;      // minutes OFF in DRY mode
float holdWork = 2.0;      // minutes ON once target reached (HOLD mode)
float holdRest = 1.0;      // minutes OFF in HOLD mode

const float RH_MIN = 1.0,   RH_MAX = 90.0;
const float WORK_MIN = 0.5, WORK_MAX = 120.0;   // minutes
const float REST_MIN = 0.0, REST_MAX = 60.0;    // 0 = run continuously
const float HYST = 2.0;
const unsigned long SAMPLE_MS = 3000;

Adafruit_AM2320 am2320;
WebServer server(80);
Preferences prefs;

bool working = false;
bool reached = false;
unsigned long phaseStart = 0;
unsigned long phaseLen   = 0;
unsigned long lastSample = 0;
unsigned long lastWifiTry = 0;
int failCount = 0;
float rh = NAN, t = NAN;
bool mdnsStarted = false;

// ---------- Web page ----------
const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Dry Cabinet</title>
<style>
 body{font-family:sans-serif;max-width:440px;margin:20px auto;padding:0 12px}
 .box{border:1px solid #888;border-radius:8px;padding:12px;margin-bottom:12px}
 .big{font-size:2em;font-weight:bold}
 table{width:100%;border-collapse:collapse}
 td,th{padding:4px;text-align:left}
 input{font-size:1.1em;width:80px;padding:4px}
 button{font-size:1.1em;padding:6px 14px;margin-top:8px}
</style></head><body>
<h2>Dry Cabinet</h2>
<div class="box">
 <div>Humidity</div><div class="big"><span id="rh">--</span> %</div>
 <div>Temp: <span id="t">--</span> &deg;C</div>
</div>
<div class="box">
 <div>Mode: <b id="mode">--</b></div>
 <div>Peltier: <b id="pel">--</b> (<span id="left">--</span> s left)</div>
 <div>Sensor: <b id="sens">--</b></div>
</div>
<div class="box">
 <b>Settings</b>
 <table>
  <tr><td>Target RH (%)</td><td><input id="rhv" type="number" step="0.5"></td><td></td></tr>
  <tr><th></th><th>Run (min)</th><th>Rest (min)</th></tr>
  <tr><td>DRY mode</td><td><input id="dw" type="number" step="0.5"></td><td><input id="dr" type="number" step="0.5"></td></tr>
  <tr><td>HOLD mode</td><td><input id="hw" type="number" step="0.5"></td><td><input id="hr" type="number" step="0.5"></td></tr>
 </table>
 <button onclick="save()">Save</button>
 <div id="msg"></div>
 <small>DRY = humidity above target. HOLD = target reached. Rest 0 = run non-stop.</small>
</div>
<script>
var filled=false;
function upd(){
 fetch('/status').then(r=>r.json()).then(d=>{
  rh.textContent=d.rh===null?'--':d.rh.toFixed(1);
  t.textContent=d.t===null?'--':d.t.toFixed(1);
  mode.textContent=d.reached?'HOLD':'DRY';
  pel.textContent=d.working?'WORK':'REST';
  left.textContent=d.left;
  sens.textContent=d.sensorOk?'OK':'FAILED';
  if(!filled){rhv.value=d.target;dw.value=d.dw;dr.value=d.dr;hw.value=d.hw;hr.value=d.hr;filled=true;}
 }).catch(()=>{});
}
function save(){
 var b='rh='+rhv.value+'&dw='+dw.value+'&dr='+dr.value+'&hw='+hw.value+'&hr='+hr.value;
 fetch('/set',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:b})
 .then(r=>r.text()).then(x=>{msg.textContent=x;upd();});
}
upd();setInterval(upd,3000);
</script></body></html>
)rawliteral";

// ---------- Helpers ----------
void drive(bool on) {
  digitalWrite(SIGNAL_PIN, (on != ACTIVE_LOW) ? HIGH : LOW);
}

unsigned long lenFor(bool isWork) {
  float m = isWork ? (reached ? holdWork : dryWork)
                   : (reached ? holdRest : dryRest);
  return (unsigned long)(m * 60000.0f);
}

void startWork() {
  working = true;
  phaseStart = millis();
  phaseLen = lenFor(true);
  drive(true);
}

void startRest() {
  working = false;
  phaseStart = millis();
  phaseLen = lenFor(false);
  drive(false);
}

unsigned long secondsLeft() {
  unsigned long elapsed = millis() - phaseStart;
  return (elapsed >= phaseLen) ? 0 : (phaseLen - elapsed) / 1000;
}

bool inRange(float v, float lo, float hi) { return v >= lo && v <= hi; }

// ---------- Web handlers ----------
void handleRoot() { server.send_P(200, "text/html", PAGE); }

void handleStatus() {
  String j = "{";
  j += "\"rh\":" + (isnan(rh) ? String("null") : String(rh, 1)) + ",";
  j += "\"t\":"  + (isnan(t)  ? String("null") : String(t, 1))  + ",";
  j += "\"target\":" + String(targetRH, 1) + ",";
  j += "\"dw\":" + String(dryWork, 1) + ",\"dr\":" + String(dryRest, 1) + ",";
  j += "\"hw\":" + String(holdWork, 1) + ",\"hr\":" + String(holdRest, 1) + ",";
  j += "\"reached\":" + String(reached ? "true" : "false") + ",";
  j += "\"working\":" + String(working ? "true" : "false") + ",";
  j += "\"left\":" + String(secondsLeft()) + ",";
  j += "\"sensorOk\":" + String(failCount < 5 ? "true" : "false");
  j += "}";
  server.send(200, "application/json", j);
}

void handleSet() {
  float nRH = targetRH, nDW = dryWork, nDR = dryRest, nHW = holdWork, nHR = holdRest;
  if (server.hasArg("rh")) nRH = server.arg("rh").toFloat();
  if (server.hasArg("dw")) nDW = server.arg("dw").toFloat();
  if (server.hasArg("dr")) nDR = server.arg("dr").toFloat();
  if (server.hasArg("hw")) nHW = server.arg("hw").toFloat();
  if (server.hasArg("hr")) nHR = server.arg("hr").toFloat();

  if (!inRange(nRH, RH_MIN, RH_MAX)) { server.send(400, "text/plain", "Target RH must be 1-90"); return; }
  if (!inRange(nDW, WORK_MIN, WORK_MAX) || !inRange(nHW, WORK_MIN, WORK_MAX)) {
    server.send(400, "text/plain", "Run time must be 0.5-120 min"); return;
  }
  if (!inRange(nDR, REST_MIN, REST_MAX) || !inRange(nHR, REST_MIN, REST_MAX)) {
    server.send(400, "text/plain", "Rest time must be 0-60 min"); return;
  }

  targetRH = nRH; dryWork = nDW; dryRest = nDR; holdWork = nHW; holdRest = nHR;
  prefs.putFloat("target", targetRH);
  prefs.putFloat("dw", dryWork);  prefs.putFloat("dr", dryRest);
  prefs.putFloat("hw", holdWork); prefs.putFloat("hr", holdRest);

  if (!isnan(rh)) {
    if (rh <= targetRH) reached = true;
    else if (rh > targetRH + HYST) reached = false;
  }
  phaseLen = lenFor(working);     // apply new times to the current phase now

  Serial.println("Settings updated");
  server.send(200, "text/plain", "Saved");
}

// ---------- Setup ----------
void setup() {
  Serial.begin(115200);
  digitalWrite(SIGNAL_PIN, ACTIVE_LOW ? HIGH : LOW);
  pinMode(SIGNAL_PIN, OUTPUT);

  prefs.begin("drycab", false);
  targetRH = prefs.getFloat("target", 10.0);
  dryWork  = prefs.getFloat("dw", 3.0);
  dryRest  = prefs.getFloat("dr", 1.0);
  holdWork = prefs.getFloat("hw", 2.0);
  holdRest = prefs.getFloat("hr", 1.0);

  Wire.begin(SDA_PIN, SCL_PIN);
  Wire.setClock(100000);
  am2320.begin();

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  server.on("/", handleRoot);
  server.on("/status", handleStatus);
  server.on("/set", HTTP_POST, handleSet);
  server.begin();

  Serial.println("Dry cabinet controller started");
  startRest();
}

// ---------- Loop ----------
void loop() {
  unsigned long now = millis();
  server.handleClient();

  if (WiFi.status() == WL_CONNECTED) {
    if (!mdnsStarted) {
      Serial.print("WiFi connected. Open http://");
      Serial.println(WiFi.localIP());
      if (MDNS.begin("drycab")) Serial.println("Also: http://drycab.local");
      mdnsStarted = true;
    }
  } else {
    mdnsStarted = false;
    if (now - lastWifiTry > 15000) {
      lastWifiTry = now;
      WiFi.disconnect();
      WiFi.begin(WIFI_SSID, WIFI_PASS);
    }
  }

  if (now - lastSample >= SAMPLE_MS) {
    lastSample = now;
    float h = am2320.readHumidity();
    float c = am2320.readTemperature();

    if (isnan(h) || isnan(c)) {
      failCount++;
      Serial.println("Sensor read failed");
    } else {
      failCount = 0;
      rh = h;
      t = c;
      if (rh <= targetRH) reached = true;
      else if (rh > targetRH + HYST) reached = false;
    }

    if (failCount >= 5 && working) startRest();   // fail safe

    Serial.print("RH: ");   Serial.print(rh, 1);
    Serial.print(" %  Target: "); Serial.print(targetRH, 1);
    Serial.print("  Temp: "); Serial.print(t, 1);
    Serial.print(" C  Mode: "); Serial.print(reached ? "HOLD" : "DRY");
    Serial.print("  Peltier: "); Serial.print(working ? "WORK" : "REST");
    Serial.print("  left: "); Serial.print(secondsLeft());
    Serial.println(" s");
  }

  // Phase switching
  if (now - phaseStart >= phaseLen) {
    if (working) {
      if (lenFor(false) == 0) startWork();   // rest = 0 -> keep running
      else startRest();
    }
    else if (failCount < 5) startWork();
    else phaseStart = now;
  }
}