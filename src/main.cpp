#include <Arduino.h>  //source venv/bin/activate
#include <WiFi.h>
#include <WebServer.h>
#include <WebSocketsServer.h>

const char* ssid = "POCO PHONE"; 
const char* password = "Salilisa1";

// --- Create Host Access Point Settings ---
const char* ap_ssid = "ESP32_Distance_Sensor"; // The name of the hotspot the ESP32 will create
const char* ap_password = "password123";       // Password for the ESP32's hotspot (min 8 chars)

WebServer server(80);
WebSocketsServer webSocket = WebSocketsServer(81);

// ----- Pins -----
#define TRIG1 5
#define ECHO1 18

#define TRIG2 17
#define ECHO2 4

float currentDistance1 = 0;
float rawDistance1 = 0;
bool hasEcho1 = false;

float currentDistance2 = 0;
float rawDistance2 = 0;
bool hasEcho2 = false;
long lastDuration1 = 0;
long lastDuration2 = 0;

// --- Noise Reduction Filters ---
#define FILTER_WINDOW 5

struct FilterState {
  float medianBuffer[FILTER_WINDOW];
  int medianIndex = 0;
  int medianCount = 0;

  float avgBuffer[FILTER_WINDOW];
  int avgIndex = 0;
  int avgCount = 0;
  float avgSum = 0.0;
};

FilterState sensor1Filter;
FilterState sensor2Filter;

// Helper: Sort array for median calculation
void sortArray(float* arr, int n) {
  for (int i = 0; i < n - 1; i++) {
    for (int j = 0; j < n - i - 1; j++) {
      if (arr[j] > arr[j + 1]) {
        float temp = arr[j];
        arr[j] = arr[j + 1];
        arr[j + 1] = temp;
      }
    }
  }
}

float applyMedian(FilterState& state, float newValue) {
  // Store new value in circular buffer
  state.medianBuffer[state.medianIndex] = newValue;
  state.medianIndex = (state.medianIndex + 1) % FILTER_WINDOW;
  if (state.medianCount < FILTER_WINDOW) state.medianCount++;

  // Copy to temp array for sorting
  float temp[FILTER_WINDOW];
  for (int i = 0; i < state.medianCount; i++) {
    temp[i] = state.medianBuffer[i];
  }
  
  // Sort temp array & return middle value
  sortArray(temp, state.medianCount);
  return temp[state.medianCount / 2];
}

float applyMovingAverage(FilterState& state, float newValue) {
  // Subtract oldest value if buffer is full
  if (state.avgCount == FILTER_WINDOW) {
    state.avgSum -= state.avgBuffer[state.avgIndex];
  } else {
    state.avgCount++;
  }
  
  // Add new value to buffer and running sum
  state.avgBuffer[state.avgIndex] = newValue;
  state.avgSum += newValue;
  state.avgIndex = (state.avgIndex + 1) % FILTER_WINDOW;
  
  // Return the smoothed average
  return state.avgSum / state.avgCount;
}

String numberOrNull(bool hasEcho, float value) {
  if (!hasEcho) {
    return "null";
  }
  return String(value);
}

// ----- Function to measure distance -----
bool readDistanceCM(int trigPin, int echoPin, float& distanceCmOut, long& durationOut) {
  digitalWrite(trigPin, LOW);
  delayMicroseconds(2);

  digitalWrite(trigPin, HIGH);
  delayMicroseconds(10);
  digitalWrite(trigPin, LOW);

  durationOut = pulseIn(echoPin, HIGH, 30000);
  if (durationOut <= 0) {
    return false;
  }

  distanceCmOut = durationOut * 0.034f / 2.0f;
  return true;
}

bool readSingleSensor(int trigPin, int echoPin, FilterState& state, float& rawOut, float& filteredOut, long& durationOut) {
  float distance_cm = 0.0f;
  if (!readDistanceCM(trigPin, echoPin, distance_cm, durationOut)) {
    return false;
  }

  // HY-SRF05 practical range guard to reject false tiny pulses and outliers.
  if (distance_cm < 2.0 || distance_cm > 450.0) {
    return false;
  }

  float median_val = applyMedian(state, distance_cm);
  float filtered_distance = applyMovingAverage(state, median_val);

  rawOut = distance_cm;
  filteredOut = filtered_distance;
  return true;
}

void webSocketEvent(uint8_t num, WStype_t type, uint8_t * payload, size_t length) {
  if (type == WStype_CONNECTED) {
    Serial.printf("[%u] Client connected to Websocket\n", num);
  } else if (type == WStype_DISCONNECTED) {
    Serial.printf("[%u] Client disconnected\n", num);
  }
}

void handleData() {
  String json = "{";
  json += "\"sensor1\":{\"raw\":" + numberOrNull(hasEcho1, rawDistance1) + ",\"filtered\":" + numberOrNull(hasEcho1, currentDistance1) + ",\"has_echo\":" + String(hasEcho1 ? "true" : "false") + "},";
  json += "\"sensor2\":{\"raw\":" + numberOrNull(hasEcho2, rawDistance2) + ",\"filtered\":" + numberOrNull(hasEcho2, currentDistance2) + ",\"has_echo\":" + String(hasEcho2 ? "true" : "false") + "}";
  json += "}";
  server.send(200, "application/json", json);
}

void handleRoot() {
  String html = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>ESP32 Dual Sensor</title>
  <style>
    body { font-family: Arial, sans-serif; text-align: center; margin: 20px; background: #f7fbff; }
    h1 { color: #1d3557; margin-bottom: 5px; }
    .subtitle { color: #4b5563; margin-bottom: 20px; }
    .grid { display: flex; gap: 14px; justify-content: center; flex-wrap: wrap; }
    .card { background: #ffffff; border: 1px solid #dbeafe; border-radius: 12px; padding: 16px; width: 280px; box-shadow: 0 3px 10px rgba(30, 64, 175, 0.08); }
    .title { font-size: 18px; color: #1f2937; font-weight: bold; margin-bottom: 8px; }
    .val { font-size: 34px; color: #0b5ed7; font-weight: bold; display: block; margin-bottom: 6px; }
    .raw { font-size: 18px; color: #6b7280; font-weight: bold; }
    .error { font-size: 24px; color: #b91c1c; font-weight: bold; }
    #debugInfo { color: #6b7280; font-size: 14px; margin-top: 20px; }
  </style>
</head>
<body>
  <h1>Ultrasonic Distance Dashboard</h1>
  <div class="subtitle">Live filtered and raw values for two sensors</div>

  <div class="grid">
    <div class="card">
      <div class="title">Sensor 1</div>
      <span id="distanceValue1" class="val">Connecting...</span>
      <div>Raw: <span id="rawValue1" class="raw">--</span></div>
    </div>
    <div class="card">
      <div class="title">Sensor 2</div>
      <span id="distanceValue2" class="val">Connecting...</span>
      <div>Raw: <span id="rawValue2" class="raw">--</span></div>
    </div>
  </div>

  <p id="debugInfo">Initializing connection...</p>

  <script>
    var host = window.location.hostname;
    var wsUrl = 'ws://' + host + ':81/';
    
    var ws = new WebSocket(wsUrl);
    
    ws.onopen = function() {
    };

    function updateSensorUi(sensorData, distId, rawId) {
      var distSpan = document.getElementById(distId);
      var rawSpan = document.getElementById(rawId);

      if (!sensorData || sensorData.filtered === null || sensorData.filtered === undefined) {
        distSpan.className = "error";
        distSpan.innerText = "No echo";
        rawSpan.innerText = "--";
        return;
      }

      distSpan.className = "val";
      distSpan.innerText = sensorData.filtered.toFixed(1) + " cm";
      rawSpan.innerText = (sensorData.raw !== null && sensorData.raw !== undefined)
        ? sensorData.raw.toFixed(1) + " cm"
        : "--";
    }

    function updateUI(data) {
      var sensor1 = data.sensor1 ? data.sensor1 : data;
      var sensor2 = data.sensor2 ? data.sensor2 : null;

      updateSensorUi(sensor1, "distanceValue1", "rawValue1");
      updateSensorUi(sensor2, "distanceValue2", "rawValue2");
    }

    ws.onmessage = function(event) {
      updateUI(JSON.parse(event.data));
    };

    ws.onerror = function(e) {
      document.getElementById("debugInfo").innerText = "Network blocked Websockets. Using Fallback HTTP sync...";
      
      // Use sequential fetching instead of setInterval to prevent flooding the ESP32
      function fetchNext() {
        fetch('/data')
          .then(res => res.json())
          .then(data => {
            updateUI(data);
            setTimeout(fetchNext, 120); // Extremely fast sequential fallback
          }).catch(err => {
            document.getElementById("distanceValue1").innerText = "Connection lost";
            document.getElementById("distanceValue2").innerText = "Connection lost";
            setTimeout(fetchNext, 500); // Wait longer if error occurs
          });
      }
      fetchNext(); // Start the loop
    };
  </script>
</body>
</html>
)rawliteral";
  server.send(200, "text/html", html);
}

void setup() {
  Serial.begin(115200);
  pinMode(TRIG1, OUTPUT);
  pinMode(ECHO1, INPUT);
  pinMode(TRIG2, OUTPUT);
  pinMode(ECHO2, INPUT);

  Serial.println();
  Serial.println("--- Starting Wi-Fi Connection ---");

  WiFi.mode(WIFI_STA); // Start by trying to act as a client
  Serial.print("Attempting to connect to External Wi-Fi: ");
  Serial.println(ssid);
  WiFi.begin(ssid, password);

  // Wait for connection to external WiFi but don't block forever if it's missing (timeout after 10 seconds)
  int attempts = 0;
  while(WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500);
    Serial.print(".");
    attempts++;
  }

  if(WiFi.status() == WL_CONNECTED) {
    Serial.println("\nSuccess! Connected to External Wi-Fi.");
    Serial.print("Web UI Link: http://");
    Serial.println(WiFi.localIP());
  } else {
    // IF WIFI FAILS: Switch to Hotspot Mode
    Serial.println("\nFailed to connect to External Wi-Fi.");
    Serial.println("Starting ESP32 Hotspot...");
    
    WiFi.disconnect();
    WiFi.mode(WIFI_AP); // Switch to Access Point only mode
    WiFi.softAP(ap_ssid, ap_password);
    
    Serial.println("\n=== HOTSPOT ACTIVE ===");
    Serial.print("1) Connect your phone/PC to Wi-Fi network: ");
    Serial.println(ap_ssid);
    Serial.print("2) Open browser to this IP: http://");
    Serial.println(WiFi.softAPIP());
  }

  // CRITICAL: Disable WiFi power saving to fix extreme latency and slow HTTP requests on mobile devices
  WiFi.setSleep(false);

  // Setup Routes
  server.on("/", handleRoot);
  server.on("/data", handleData);
  server.begin();
  
  webSocket.begin();
  webSocket.onEvent(webSocketEvent);

  digitalWrite(TRIG1, LOW);
  digitalWrite(TRIG2, LOW);
  delay(1000);
}

unsigned long lastReadTime = 0;

void loop() {
  server.handleClient(); 
  webSocket.loop();

  if (millis() - lastReadTime >= 100) {
    lastReadTime = millis();

    String payload;
    hasEcho1 = readSingleSensor(TRIG1, ECHO1, sensor1Filter, rawDistance1, currentDistance1, lastDuration1);

    // Short gap so the second read starts with a fresh pulse window.
    delay(5);

    hasEcho2 = readSingleSensor(TRIG2, ECHO2, sensor2Filter, rawDistance2, currentDistance2, lastDuration2);

    Serial.print("S1 Raw: ");
    Serial.print(hasEcho1 ? String(rawDistance1) : String("--(dur=" + String(lastDuration1) + "us)"));
    Serial.print(" cm | S1 Filtered: ");
    Serial.print(hasEcho1 ? String(currentDistance1) : String("--"));
    Serial.print(" cm || S2 Raw: ");
    Serial.print(hasEcho2 ? String(rawDistance2) : String("--(dur=" + String(lastDuration2) + "us)"));
    Serial.print(" cm | S2 Filtered: ");
    Serial.print(hasEcho2 ? String(currentDistance2) : String("--"));
    Serial.println(" cm");

    payload = "{";
    payload += "\"sensor1\":{\"raw\":" + numberOrNull(hasEcho1, rawDistance1) + ",\"filtered\":" + numberOrNull(hasEcho1, currentDistance1) + ",\"has_echo\":" + String(hasEcho1 ? "true" : "false") + "},";
    payload += "\"sensor2\":{\"raw\":" + numberOrNull(hasEcho2, rawDistance2) + ",\"filtered\":" + numberOrNull(hasEcho2, currentDistance2) + ",\"has_echo\":" + String(hasEcho2 ? "true" : "false") + "}";
    payload += "}";

    webSocket.broadcastTXT(payload);
  }
}
