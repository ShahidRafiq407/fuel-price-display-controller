#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <EEPROM.h>

/**
 * ==============================================================================
 * Project: PSO Industrial Smart Fuel Price Controller
 * Hardware: Wemos D1 Mini (ESP8266) + 74HC245N + CD4094BE + ULN2003AN
 * Features:
 *   - Local Responsive Mobile Dashboard (Captive Web Portal)
 *   - Dual Independent Panels (Petrol & Diesel)
 *   - EEPROM Flash Storage (Retains last set prices across power outages)
 *   - Dynamic Mode Switch: 4 Digits (Bypass D1) <--> 5 Digits (Full Panel)
 *   - Offline Self-Contained Web UI (No Internet or CDN Required)
 * ==============================================================================
 */

// Hardware Pin Definitions
#define DATA_PIN        D7  // GPIO 13 -> 74HC245 Pin 2 (A1) -> Pin 18 (B1) -> Panel DATA
#define CLK_PIN         D5  // GPIO 14 -> 74HC245 Pin 3 (A2) -> Pin 17 (B2) -> Panel CLK
#define STR_PETROL_PIN  D1  // GPIO 5  -> 74HC245 Pin 4 (A3) -> Pin 16 (B3) -> Petrol STR
#define STR_DIESEL_PIN  D2  // GPIO 4  -> 74HC245 Pin 5 (A4) -> Pin 15 (B4) -> Diesel STR

// Calibrated 7-Segment Bit Masks
#define SEG_G  0b00000001 // Bit 0 -> Middle horizontal
#define SEG_F  0b00000010 // Bit 1 -> Top-left vertical
#define SEG_E  0b00000100 // Bit 2 -> Bottom-left vertical
#define SEG_D  0b00001000 // Bit 3 -> Bottom horizontal
#define SEG_A  0b00010000 // Bit 4 -> Top horizontal
#define SEG_B  0b00100000 // Bit 5 -> Top-right vertical
#define SEG_C  0b01000000 // Bit 6 -> Bottom-right vertical
#define SEG_DP 0b10000000 // Bit 7 -> Decimal Point

// 0-9 Patterns (Note: '1' is left-aligned with SEG_F | SEG_E as calibrated)
const uint8_t digitPatterns[10] = {
    SEG_A | SEG_B | SEG_C | SEG_D | SEG_E | SEG_F,         // 0
    SEG_F | SEG_E,                                         // 1 (Left vertical bar)
    SEG_A | SEG_B | SEG_G | SEG_E | SEG_D,                 // 2
    SEG_A | SEG_B | SEG_G | SEG_C | SEG_D,                 // 3
    SEG_F | SEG_G | SEG_B | SEG_C,                         // 4
    SEG_A | SEG_F | SEG_G | SEG_C | SEG_D,                 // 5
    SEG_A | SEG_F | SEG_E | SEG_D | SEG_C | SEG_G,         // 6
    SEG_A | SEG_B | SEG_C,                                 // 7
    SEG_A | SEG_B | SEG_C | SEG_D | SEG_E | SEG_F | SEG_G, // 8
    SEG_A | SEG_B | SEG_C | SEG_D | SEG_F | SEG_G          // 9
};

#define PATTERN_BLANK 0b00000000
#define PATTERN_ALL   0b11111111

// EEPROM Data Structure
struct StorageData {
    uint16_t magic;      // 0xABCD to verify validity
    char petrol[10];     // e.g. "275.60"
    char diesel[10];     // e.g. "284.50"
    uint8_t digitMode;   // 4 (current test mode) or 5 (full panel)
};

StorageData configData;

// Web Server on standard HTTP Port 80
ESP8266WebServer server(80);

// Low-level CD4094 byte shift
void sendByteCD4094(uint8_t byteVal) {
    shiftOut(DATA_PIN, CLK_PIN, MSBFIRST, byteVal);
}

// Strobe pulse (Active HIGH)
void pulseStrobe(uint8_t strobePin) {
    delayMicroseconds(5);
    digitalWrite(strobePin, HIGH);
    delayMicroseconds(35);
    digitalWrite(strobePin, LOW);
    delayMicroseconds(5);
}

// Push raw bytes to panel (handles both 4-digit and 5-digit cascading)
void pushRawToPanel(const uint8_t *bytes, uint8_t count, uint8_t strobePin) {
    digitalWrite(strobePin, LOW);
    // Shift out from rightmost digit to leftmost digit
    for (int8_t i = count - 1; i >= 0; i--) {
        sendByteCD4094(bytes[i]);
    }
    pulseStrobe(strobePin);
}

// Parse price string (e.g. "275.60") and send to the selected panel
void updatePanelDisplay(const String &priceStr, uint8_t strobePin) {
    uint8_t activeCount = (configData.digitMode == 5) ? 5 : 4;
    uint8_t segmentBytes[5] = { PATTERN_BLANK, PATTERN_BLANK, PATTERN_BLANK, PATTERN_BLANK, PATTERN_BLANK };

    // Format the incoming price string
    // In 4-digit mode, if price has 5 digits (e.g. "275.60"), take the last 4 characters ("75.60")
    String targetStr = priceStr;
    targetStr.trim();

    if (configData.digitMode == 4) {
        // If 5 digits given (e.g. "275.60"), strip leading digit so it fits 4 digits
        int dotPos = targetStr.indexOf('.');
        if (dotPos > 2) {
            targetStr = targetStr.substring(dotPos - 2); // e.g. "275.60" -> "75.60"
        }
    }

    int byteIdx = 0;
    for (unsigned int i = 0; i < targetStr.length() && byteIdx < activeCount; i++) {
        char c = targetStr.charAt(i);
        if (c >= '0' && c <= '9') {
            segmentBytes[byteIdx] = digitPatterns[c - '0'];

            // Check if next char is decimal point
            if (i + 1 < targetStr.length() && targetStr.charAt(i + 1) == '.') {
                segmentBytes[byteIdx] |= SEG_DP;
                i++; // Skip decimal point
            }
            byteIdx++;
        }
    }

    pushRawToPanel(segmentBytes, activeCount, strobePin);
}

// Save configuration to EEPROM
void saveToEEPROM() {
    configData.magic = 0xABCD;
    EEPROM.put(0, configData);
    EEPROM.commit();
    Serial.println(F("[EEPROM] Prices & settings permanently saved to flash!"));
}

// Load configuration from EEPROM
void loadFromEEPROM() {
    EEPROM.get(0, configData);
    if (configData.magic != 0xABCD) {
        // First boot defaults
        Serial.println(F("[EEPROM] Initializing with default factory values..."));
        configData.magic = 0xABCD;
        strncpy(configData.petrol, "75.60", sizeof(configData.petrol));
        strncpy(configData.diesel, "82.40", sizeof(configData.diesel));
        configData.digitMode = 4; // Default to 4 digits for testing
        saveToEEPROM();
    } else {
        Serial.println(F("[EEPROM] Stored settings loaded successfully!"));
        Serial.print(F("  - Petrol: ")); Serial.println(configData.petrol);
        Serial.print(F("  - Diesel: ")); Serial.println(configData.diesel);
        Serial.print(F("  - Digit Mode: ")); Serial.println(configData.digitMode);
    }
}

// Apply current stored rates to both physical panels
void refreshBothPanels() {
    updatePanelDisplay(String(configData.petrol), STR_PETROL_PIN);
    delay(10);
    updatePanelDisplay(String(configData.diesel), STR_DIESEL_PIN);
}

// HTML Dashboard (Embedded in Flash Memory, Fast & Mobile Optimized)
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0, user-scalable=no">
  <title>PSO Smart Fuel Controller</title>
  <style>
    :root {
      --bg: #0d1117;
      --card-bg: #161b22;
      --border: #30363d;
      --petrol: #00e676;
      --diesel: #ffb300;
      --text: #f0f6fc;
      --text-muted: #8b949e;
      --accent: #238636;
      --accent-hover: #2ea043;
    }
    * { box-sizing: border-box; margin: 0; padding: 0; font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif; }
    body { background: var(--bg); color: var(--text); padding: 16px; min-height: 100vh; }
    .container { max-width: 500px; margin: 0 auto; }
    
    header { text-align: center; margin-bottom: 20px; padding-bottom: 12px; border-bottom: 1px solid var(--border); }
    .brand { font-size: 22px; font-weight: 800; letter-spacing: 1px; color: #fff; display: flex; align-items: center; justify-content: center; gap: 8px; }
    .brand-pso { color: #00e676; }
    .status-badge { display: inline-flex; align-items: center; gap: 6px; font-size: 12px; padding: 4px 10px; border-radius: 20px; background: rgba(0,230,118,0.15); color: #00e676; margin-top: 8px; }
    .status-dot { width: 8px; height: 8px; border-radius: 50%; background: #00e676; box-shadow: 0 0 8px #00e676; }

    .card { background: var(--card-bg); border: 1px solid var(--border); border-radius: 14px; padding: 18px; margin-bottom: 16px; box-shadow: 0 4px 16px rgba(0,0,0,0.3); }
    .card-title { font-size: 13px; font-weight: 700; text-transform: uppercase; letter-spacing: 1px; color: var(--text-muted); margin-bottom: 12px; display: flex; justify-content: space-between; align-items: center; }
    
    .panel-display { display: flex; align-items: center; justify-content: space-between; padding: 14px; border-radius: 10px; background: #080b0e; border: 1px solid #21262d; margin-bottom: 12px; }
    .fuel-info { display: flex; flex-direction: column; }
    .fuel-name { font-size: 15px; font-weight: 700; }
    .petrol-text { color: var(--petrol); }
    .diesel-text { color: var(--diesel); }
    .fuel-unit { font-size: 11px; color: var(--text-muted); }
    
    .digital-price { font-family: "Courier New", monospace; font-size: 32px; font-weight: 900; letter-spacing: 2px; text-shadow: 0 0 10px rgba(0,0,0,0.5); }
    .price-petrol { color: var(--petrol); text-shadow: 0 0 12px rgba(0,230,118,0.4); }
    .price-diesel { color: var(--diesel); text-shadow: 0 0 12px rgba(255,179,0,0.4); }

    .selector-tabs { display: grid; grid-template-columns: 1fr 1fr; gap: 8px; margin-bottom: 16px; }
    .tab-btn { padding: 12px; border: 2px solid var(--border); background: #0d1117; color: var(--text-muted); border-radius: 10px; font-size: 14px; font-weight: 700; cursor: pointer; transition: 0.2s; }
    .tab-btn.active.petrol { border-color: var(--petrol); color: #fff; background: rgba(0,230,118,0.15); }
    .tab-btn.active.diesel { border-color: var(--diesel); color: #fff; background: rgba(255,179,0,0.15); }

    .input-group { margin-bottom: 16px; }
    label { display: block; font-size: 13px; font-weight: 600; margin-bottom: 6px; color: var(--text-muted); }
    .price-input { width: 100%; padding: 14px; font-size: 24px; font-weight: 800; text-align: center; background: #080b0e; border: 2px solid var(--border); border-radius: 10px; color: #fff; letter-spacing: 2px; }
    .price-input:focus { outline: none; border-color: #58a6ff; }

    .btn-update { width: 100%; padding: 16px; font-size: 16px; font-weight: 800; border: none; border-radius: 10px; background: var(--accent); color: #fff; cursor: pointer; transition: 0.2s; box-shadow: 0 4px 12px rgba(35,134,54,0.3); }
    .btn-update:active { transform: scale(0.98); background: var(--accent-hover); }

    .settings-grid { display: grid; grid-template-columns: 1fr 1fr; gap: 10px; margin-top: 10px; }
    .btn-secondary { padding: 10px; font-size: 12px; font-weight: 600; background: #21262d; border: 1px solid var(--border); color: #c9d1d9; border-radius: 8px; cursor: pointer; }
    .btn-secondary:active { background: #30363d; }
    
    .toast { display: none; position: fixed; bottom: 20px; left: 50%; transform: translateX(-50%); background: #238636; color: #fff; padding: 12px 24px; border-radius: 30px; font-size: 13px; font-weight: 700; box-shadow: 0 4px 20px rgba(0,0,0,0.5); z-index: 100; }
  </style>
</head>
<body>
  <div class="container">
    <header>
      <div class="brand"><span class="brand-pso">PSO</span> SMART FUEL CONTROLLER</div>
      <div class="status-badge"><span class="status-dot"></span> LIVE HARDWARE CONNECTED</div>
    </header>

    <!-- Live Prices Card -->
    <div class="card">
      <div class="card-title">CURRENT LIVE PANEL STATUS</div>
      
      <div class="panel-display">
        <div class="fuel-info">
          <span class="fuel-name petrol-text">PETROL (Altron)</span>
          <span class="fuel-unit">Rupees / Litre</span>
        </div>
        <div class="digital-price price-petrol" id="dispPetrol">00.00</div>
      </div>

      <div class="panel-display">
        <div class="fuel-info">
          <span class="fuel-name diesel-text">DIESEL (Euro 5)</span>
          <span class="fuel-unit">Rupees / Litre</span>
        </div>
        <div class="digital-price price-diesel" id="dispDiesel">00.00</div>
      </div>
    </div>

    <!-- Update Price Controls -->
    <div class="card">
      <div class="card-title">UPDATE PANEL PRICE</div>

      <div class="selector-tabs">
        <button class="tab-btn active petrol" id="tabPetrol" onclick="selectPanel('petrol')">PETROL PANEL</button>
        <button class="tab-btn diesel" id="tabDiesel" onclick="selectPanel('diesel')">DIESEL PANEL</button>
      </div>

      <div class="input-group">
        <label id="inputLabel">Enter New Rate for Petrol (PKR):</label>
        <input type="text" id="newPriceInput" class="price-input" placeholder="75.60" inputmode="decimal">
      </div>

      <button class="btn-update" onclick="submitPrice()">UPDATE & SAVE TO PANEL</button>
    </div>

    <!-- System Hardware Configuration -->
    <div class="card">
      <div class="card-title">HARDWARE CONFIGURATION</div>
      <div class="fuel-unit" style="margin-bottom:8px;">Panel Mode: <strong id="modeLabel">4 Digits (Test / Bypass D1)</strong></div>
      
      <div class="settings-grid">
        <button class="btn-secondary" onclick="toggleMode(4)">Mode: 4 Digits</button>
        <button class="btn-secondary" onclick="toggleMode(5)">Mode: 5 Digits</button>
        <button class="btn-secondary" onclick="runTest('8888')">Test Segments (8888)</button>
        <button class="btn-secondary" onclick="runTest('clear')">Blank Display</button>
      </div>
    </div>
  </div>

  <div id="toast" class="toast">Rate Updated & Saved to Flash Memory!</div>

  <script>
    let currentPanel = 'petrol';
    let currentMode = 4;

    function selectPanel(panel) {
      currentPanel = panel;
      const tabP = document.getElementById('tabPetrol');
      const tabD = document.getElementById('tabDiesel');
      const lbl = document.getElementById('inputLabel');
      const inp = document.getElementById('newPriceInput');

      if (panel === 'petrol') {
        tabP.className = 'tab-btn active petrol';
        tabD.className = 'tab-btn diesel';
        lbl.innerText = 'Enter New Rate for PETROL (PKR):';
        inp.placeholder = document.getElementById('dispPetrol').innerText;
      } else {
        tabP.className = 'tab-btn petrol';
        tabD.className = 'tab-btn active diesel';
        lbl.innerText = 'Enter New Rate for DIESEL (PKR):';
        inp.placeholder = document.getElementById('dispDiesel').innerText;
      }
      inp.value = '';
      inp.focus();
    }

    function showToast(msg) {
      const t = document.getElementById('toast');
      t.innerText = msg;
      t.style.display = 'block';
      setTimeout(() => { t.style.display = 'none'; }, 2500);
    }

    function fetchStatus() {
      fetch('/api/status')
        .then(res => res.json())
        .then(data => {
          document.getElementById('dispPetrol').innerText = data.petrol;
          document.getElementById('dispDiesel').innerText = data.diesel;
          currentMode = data.mode;
          document.getElementById('modeLabel').innerText = (data.mode === 5) ? '5 Digits (Full Panel)' : '4 Digits (Bypass D1)';
        })
        .catch(err => console.log(err));
    }

    function submitPrice() {
      const val = document.getElementById('newPriceInput').value.trim();
      if (!val) {
        alert('Please enter a valid price!');
        return;
      }

      fetch('/api/update', {
        method: 'POST',
        headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
        body: `panel=${currentPanel}&price=${encodeURIComponent(val)}`
      })
      .then(res => res.json())
      .then(data => {
        if (data.status === 'ok') {
          showToast(currentPanel.toUpperCase() + ' Price Updated & Saved to Memory!');
          document.getElementById('newPriceInput').value = '';
          fetchStatus();
        }
      });
    }

    function toggleMode(m) {
      fetch('/api/setmode', {
        method: 'POST',
        headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
        body: `mode=${m}`
      })
      .then(res => res.json())
      .then(data => {
        showToast('Panel Mode Set to ' + m + ' Digits!');
        fetchStatus();
      });
    }

    function runTest(cmd) {
      fetch('/api/test', {
        method: 'POST',
        headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
        body: `cmd=${cmd}`
      })
      .then(res => res.json())
      .then(data => {
        showToast('Test Triggered: ' + cmd);
      });
    }

    // Auto load on start
    fetchStatus();
    setInterval(fetchStatus, 3000);
  </script>
</body>
</html>
)rawliteral";

// API: Root page
void handleRoot() {
    server.send_P(200, "text/html", INDEX_HTML);
}

// API: Status
void handleApiStatus() {
    String json = "{";
    json += "\"petrol\":\"" + String(configData.petrol) + "\",";
    json += "\"diesel\":\"" + String(configData.diesel) + "\",";
    json += "\"mode\":" + String(configData.digitMode) + ",";
    json += "\"status\":\"connected\"";
    json += "}";
    server.send(200, "application/json", json);
}

// API: Update price
void handleApiUpdate() {
    if (server.hasArg("panel") && server.hasArg("price")) {
        String panel = server.arg("panel");
        String price = server.arg("price");
        price.trim();

        if (price.length() > 0) {
            if (panel == "petrol") {
                strncpy(configData.petrol, price.c_str(), sizeof(configData.petrol));
                updatePanelDisplay(String(configData.petrol), STR_PETROL_PIN);
                saveToEEPROM();
            } else if (panel == "diesel") {
                strncpy(configData.diesel, price.c_str(), sizeof(configData.diesel));
                updatePanelDisplay(String(configData.diesel), STR_DIESEL_PIN);
                saveToEEPROM();
            }
        }
        server.send(200, "application/json", "{\"status\":\"ok\"}");
    } else {
        server.send(400, "application/json", "{\"status\":\"error\"}");
    }
}

// API: Set Mode (4 or 5 digits)
void handleApiSetMode() {
    if (server.hasArg("mode")) {
        int m = server.arg("mode").toInt();
        if (m == 4 || m == 5) {
            configData.digitMode = m;
            saveToEEPROM();
            refreshBothPanels();
        }
        server.send(200, "application/json", "{\"status\":\"ok\"}");
    } else {
        server.send(400, "application/json", "{\"status\":\"error\"}");
    }
}

// API: Diagnostic Test
void handleApiTest() {
    if (server.hasArg("cmd")) {
        String cmd = server.arg("cmd");
        uint8_t count = (configData.digitMode == 5) ? 5 : 4;

        if (cmd == "8888") {
            uint8_t allOn[5] = { PATTERN_ALL, PATTERN_ALL, PATTERN_ALL, PATTERN_ALL, PATTERN_ALL };
            pushRawToPanel(allOn, count, STR_PETROL_PIN);
            pushRawToPanel(allOn, count, STR_DIESEL_PIN);
        } else if (cmd == "clear") {
            uint8_t blank[5] = { PATTERN_BLANK, PATTERN_BLANK, PATTERN_BLANK, PATTERN_BLANK, PATTERN_BLANK };
            pushRawToPanel(blank, count, STR_PETROL_PIN);
            pushRawToPanel(blank, count, STR_DIESEL_PIN);
        }
        server.send(200, "application/json", "{\"status\":\"ok\"}");
    } else {
        server.send(400, "application/json", "{\"status\":\"error\"}");
    }
}

bool localDashboardEnabled = false;

void setup() {
    Serial.begin(115200);
    delay(500);

    // Initialize EEPROM (512 bytes)
    EEPROM.begin(512);
    loadFromEEPROM();

    // Hardware Pin Configuration
    pinMode(DATA_PIN, OUTPUT);
    pinMode(CLK_PIN, OUTPUT);
    pinMode(STR_PETROL_PIN, OUTPUT);
    pinMode(STR_DIESEL_PIN, OUTPUT);

    digitalWrite(DATA_PIN, LOW);
    digitalWrite(CLK_PIN, LOW);
    digitalWrite(STR_PETROL_PIN, LOW);
    digitalWrite(STR_DIESEL_PIN, LOW);

    // Immediately restore last saved prices to physical panels on boot!
    Serial.println(F("[BOOT] Restoring last saved prices to panels..."));
    refreshBothPanels();

    // Leave both settings blank for display-only operation.
    constexpr char apSSID[] = "";
    constexpr char apPASS[] = "";
    if (apSSID[0] == '\0' || sizeof(apPASS) - 1 < 12) {
        Serial.println(F("Bench mode: local dashboard disabled."));
        return;
    }
    WiFi.mode(WIFI_AP);
    if (!WiFi.softAP(apSSID, apPASS)) {
        Serial.println(F("Local dashboard could not start."));
        return;
    }

    // Server Routes
    server.on("/", HTTP_GET, handleRoot);
    server.on("/api/status", HTTP_GET, handleApiStatus);
    server.on("/api/update", HTTP_POST, handleApiUpdate);
    server.on("/api/setmode", HTTP_POST, handleApiSetMode);
    server.on("/api/test", HTTP_POST, handleApiTest);

    server.begin();
    localDashboardEnabled = true;
    Serial.println(F("[HTTP] Web Server started successfully!"));
}

void loop() {
    if (localDashboardEnabled) server.handleClient();
}
