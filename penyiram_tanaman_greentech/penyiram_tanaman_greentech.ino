/*
  Penyiram Tanaman Otomatis - ESP32 DevKit V1
  - Sensor soil moisture kapasitif : D34 (analog, ADC1)
  - Relay pompa (active HIGH)      : D32
  - WiFi AP + captive portal       : halaman kontrol muncul otomatis saat terhubung

  Untuk pot lain: cukup ubah POT_ID (dan kalibrasi DRY_RAW / WET_RAW sensornya).
*/

#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>

// ================== KONFIGURASI ==================
#define POT_ID 1                        // 1..6 -> SSID "Penyiram-Pot1", dst.
const char* AP_PASS = "tanaman01";

const int SENSOR_PIN = 34;
const int RELAY_PIN  = 32;
const int RELAY_ON   = LOW;            // modul relay active HIGH
const int RELAY_OFF  = HIGH;

// Kalibrasi: lihat nilai "raw" di Serial Monitor (115200)
const int DRY_RAW = 4095;               // sensor di udara (kering)
const int WET_RAW = 1000;               // sensor dicelup air (basah)

const int BATAS_KERING = 30;            // % -> mulai siram
const int BATAS_BASAH  = 60;            // % -> berhenti siram

const unsigned long POMPA_MAKS_MS   = 30000;  // otomatis: maks nyala sekali jalan
const unsigned long RESAP_MS        = 60000;  // otomatis: jeda agar air meresap
const unsigned long MANUAL_MAKS_MS  = 60000;  // manual: pengaman maks nyala
// =================================================

#define STR_(x) #x
#define STR(x) STR_(x)
const char* AP_SSID = "Penyiram-Pot" STR(POT_ID);

DNSServer dns;
WebServer server(80);

bool modeAuto = true;
bool pompaNyala = false;
bool perluAir = false;                  // status histeresis
unsigned long pompaMulai = 0;
unsigned long resapSampai = 0;
int rawTerakhir = 0;
int persenTerakhir = 0;

void setPompa(bool on) {
  if (on && !pompaNyala) pompaMulai = millis();
  pompaNyala = on;
  digitalWrite(RELAY_PIN, on ? RELAY_ON : RELAY_OFF);
}

int bacaRaw() {
  long total = 0;
  for (int i = 0; i < 16; i++) { total += analogRead(SENSOR_PIN); delay(2); }
  return total / 16;
}

int rawKePersen(int raw) {
  return constrain(map(raw, DRY_RAW, WET_RAW, 0, 100), 0, 100);
}

void logikaOtomatis() {
  if (persenTerakhir < BATAS_KERING) perluAir = true;
  if (persenTerakhir >= BATAS_BASAH) perluAir = false;

  if (pompaNyala) {
    if (!perluAir) setPompa(false);
    else if (millis() - pompaMulai >= POMPA_MAKS_MS) {
      setPompa(false);
      resapSampai = millis() + RESAP_MS;
    }
  } else if (perluAir && (long)(millis() - resapSampai) >= 0) {
    setPompa(true);
  }
}

// ================== WEB ==================
const char HALAMAN[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="id"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Pot %ID%</title>
<style>
body{font-family:sans-serif;background:#eef5ea;margin:0;padding:16px;color:#223}
.k{max-width:380px;margin:auto;background:#fff;border-radius:16px;padding:20px;box-shadow:0 2px 10px #0002;text-align:center}
h1{margin:0 0 4px;font-size:22px}.s{color:#667;font-size:13px}
.p{font-size:64px;font-weight:bold;margin:16px 0 4px}
.bar{height:16px;background:#ddd;border-radius:8px;overflow:hidden}
.bar div{height:100%;background:#3a9d4a;transition:width .5s}
.row{display:flex;gap:8px;margin-top:14px}
button{flex:1;padding:14px;font-size:16px;border:0;border-radius:10px;background:#ccd;cursor:pointer}
button.on{background:#3a9d4a;color:#fff}button:disabled{opacity:.4}
.st{margin-top:14px;font-size:15px}
.ek{background:#3a9d4a;color:#fff;font-weight:bold;font-size:14px;line-height:1.4;border-radius:10px;padding:10px;margin:-6px -6px 16px}
</style></head><body><div class="k">
<div class="ek">Green Tech<br>Fakultas Elektronika dan Komputer</div>
<h1>🌱 Pot %ID%</h1><div class="s">Penyiram Tanaman Otomatis</div>
<div class="p" id="p">--%</div><div class="bar"><div id="b" style="width:0"></div></div>
<div class="s" id="raw">raw: -</div>
<div class="row"><button id="mA" onclick="kirim('mode?m=auto')">AUTO</button>
<button id="mM" onclick="kirim('mode?m=manual')">MANUAL</button></div>
<div class="row"><button id="pOn" onclick="kirim('pompa?s=on')">POMPA ON</button>
<button id="pOff" onclick="kirim('pompa?s=off')">POMPA OFF</button></div>
<div class="st" id="st">Memuat...</div>
</div><script>
function tampil(d){
 p.textContent=d.persen+'%';b.style.width=d.persen+'%';raw.textContent='raw: '+d.raw;
 mA.className=d.auto?'on':'';mM.className=d.auto?'':'on';
 pOn.disabled=pOff.disabled=d.auto;pOn.className=d.pompa?'on':'';
 st.textContent='Pompa: '+(d.pompa?'MENYALA 💧':'mati')+(d.auto?' (otomatis)':' (manual)');
}
function muat(){fetch('/status').then(r=>r.json()).then(tampil).catch(()=>st.textContent='Terputus...')}
function kirim(u){fetch('/'+u).then(r=>r.json()).then(tampil)}
muat();setInterval(muat,1500);
</script></body></html>)HTML";

String statusJson() {
  return String("{\"persen\":") + persenTerakhir + ",\"raw\":" + rawTerakhir +
         ",\"pompa\":" + (pompaNyala ? "true" : "false") +
         ",\"auto\":" + (modeAuto ? "true" : "false") + "}";
}

void kirimStatus() { server.send(200, "application/json", statusJson()); }

void setupWeb() {
  server.on("/", []() {
    String h = FPSTR(HALAMAN);
    h.replace("%ID%", String(POT_ID));
    server.send(200, "text/html", h);
  });
  server.on("/status", kirimStatus);
  server.on("/mode", []() {
    modeAuto = server.arg("m") != "manual";
    setPompa(false);                    // ganti mode -> pompa mati dulu
    perluAir = false;
    resapSampai = millis();
    kirimStatus();
  });
  server.on("/pompa", []() {
    if (!modeAuto) setPompa(server.arg("s") == "on");
    kirimStatus();
  });
  // Semua URL lain (cek internet Android/iOS/Windows) -> arahkan ke halaman utama
  server.onNotFound([]() {
    server.sendHeader("Location", "http://192.168.4.1/", true);
    server.send(302, "text/plain", "");
  });
  server.begin();
}

// ================== MAIN ==================
void setup() {
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, RELAY_OFF);   // pastikan pompa mati sejak awal
  Serial.begin(115200);
  analogSetPinAttenuation(SENSOR_PIN, ADC_11db);

  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  dns.start(53, "*", WiFi.softAPIP());
  setupWeb();

  Serial.printf("\nWiFi: %s  pass: %s  IP: %s\n", AP_SSID, AP_PASS,
                WiFi.softAPIP().toString().c_str());
}

unsigned long terakhirBaca = 0;

void loop() {
  dns.processNextRequest();
  server.handleClient();

  if (millis() - terakhirBaca >= 1000) {
    terakhirBaca = millis();
    rawTerakhir = bacaRaw();
    persenTerakhir = rawKePersen(rawTerakhir);

    if (modeAuto) logikaOtomatis();
    else if (pompaNyala && millis() - pompaMulai >= MANUAL_MAKS_MS) setPompa(false);

    Serial.printf("raw=%d  lembab=%d%%  pompa=%s  mode=%s\n", rawTerakhir, persenTerakhir,
                  pompaNyala ? "ON" : "OFF", modeAuto ? "AUTO" : "MANUAL");
  }
}
