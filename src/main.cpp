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

#define TRIG_PIN 4
#define ECHO_PIN 2

float currentDistance = 0;
float rawDistance = 0;
bool hasEcho = false;

// --- Noise Reduction Filters ---
#define FILTER_WINDOW 5

// Median Filter Buffer
float medianBuffer[FILTER_WINDOW];
int medianIndex = 0;
int medianCount = 0;

// Moving Average Buffer
float avgBuffer[FILTER_WINDOW];
int avgIndex = 0;
int avgCount = 0;
float avgSum = 0.0;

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

float applyMedian(float newValue) {
  // Store new value in circular buffer
  medianBuffer[medianIndex] = newValue;
  medianIndex = (medianIndex + 1) % FILTER_WINDOW;
  if (medianCount < FILTER_WINDOW) medianCount++;

  // Copy to temp array for sorting
  float temp[FILTER_WINDOW];
  for (int i = 0; i < medianCount; i++) {
    temp[i] = medianBuffer[i];
  }
  
  // Sort temp array & return middle value
  sortArray(temp, medianCount);
  return temp[medianCount / 2];
}

float applyMovingAverage(float newValue) {
  // Subtract oldest value if buffer is full
  if (avgCount == FILTER_WINDOW) {
    avgSum -= avgBuffer[avgIndex];
  } else {
    avgCount++;
  }
  
  // Add new value to buffer and running sum
  avgBuffer[avgIndex] = newValue;
  avgSum += newValue;
  avgIndex = (avgIndex + 1) % FILTER_WINDOW;
  
  // Return the smoothed average
  return avgSum / avgCount;
}

void webSocketEvent(uint8_t num, WStype_t type, uint8_t * payload, size_t length) {
  if (type == WStype_CONNECTED) {
    Serial.printf("[%u] Client connected to Websocket\n", num);
  } else if (type == WStype_DISCONNECTED) {
    Serial.printf("[%u] Client disconnected\n", num);
  }
}

void handleData() {
  String json = hasEcho ? "{\"raw\": " + String(rawDistance) + ", \"filtered\": " + String(currentDistance) + "}" : "{\"error\": \"No echo\"}";
  server.send(200, "application/json", json);
}

void handleRoot() {
  String html = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>ESP32 Sensor</title>
  <style>
    body { font-family: Arial, sans-serif; text-align: center; margin-top: 30px; }
    h1 { color: #333; margin-bottom: 5px; }
    .val-box { background: #f0f8ff; border-radius: 10px; padding: 20px; display: inline-block; margin-bottom: 20px;}
    .raw-box { background: #f9f9f9; border-radius: 8px; padding: 10px; display: inline-block; color: #666; width: 250px;}
    .val { font-size: 38px; color: #0056b3; font-weight: bold; display: block; margin-top: 10px;}
    .raw-val { font-size: 20px; color: #777; font-weight: bold;}
    .error { font-size: 24px; color: red; font-weight: bold; }
    #debugInfo { color: gray; font-size: 14px; margin-top: 30px;}
  </style>
</head>
<body>
  <h1>Ultrasonic Distance</h1>
  <div style="color: #666; margin-bottom: 20px;">Noise-Reduced Output</div>
  
  <div class="val-box">
    <div style="font-size: 18px; color: #333; font-weight:bold;">Filtered Response:</div>
    <span id="distanceValue" class="val">Connecting...</span>
  </div>
  <br>
  
  <div class="raw-box">
    Raw Sensor Input: <br>
    <span id="rawValue" class="raw-val">--</span>
  </div>

  <p id="debugInfo">Initializing connection...</p>

  <script>
    var host = window.location.hostname;
    var wsUrl = 'ws://' + host + ':81/';
    
    var ws = new WebSocket(wsUrl);
    
    ws.onopen = function() {
      document.getElementById("debugInfo").innerText = "Syncing perfectly via WebSockets";
    };

    function updateUI(data) {
      var distSpan = document.getElementById("distanceValue");
      var rawSpan = document.getElementById("rawValue");
      
      if (data.error) {
        distSpan.className = "error";
        distSpan.innerText = "No echo detecteds";
        rawSpan.innerText = "--";
      } else {
        distSpan.className = "val";
        distSpan.innerText = data.filtered.toFixed(1) + " cm";
        rawSpan.innerText = data.raw.toFixed(1) + " cm";
      }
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
            document.getElementById("distanceValue").innerText = "Connection lost";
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
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);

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

  digitalWrite(TRIG_PIN, LOW);
  delay(1000);
}

unsigned long lastReadTime = 0;

void loop() {
  server.handleClient(); 
  webSocket.loop();

  if (millis() - lastReadTime >= 100) {
    lastReadTime = millis();
    
    long duration;
    float distance_cm;

    digitalWrite(TRIG_PIN, LOW);
    delayMicroseconds(2);

    digitalWrite(TRIG_PIN, HIGH);
    delayMicroseconds(10);
    digitalWrite(TRIG_PIN, LOW);

    duration = pulseIn(ECHO_PIN, HIGH, 30000);

    String payload;
    if (duration > 0) {
      distance_cm = duration * 0.0343 / 2.0;
      
      // --- Apply Noise Reduction Pipeline ---
      // 1. Median Filter (removes sudden spikes like 300cm instantly)
      float median_val = applyMedian(distance_cm);
      
      // 2. Moving Average Filter (smooths the overall signal jitter)
      float filtered_distance = applyMovingAverage(median_val);
      
      currentDistance = filtered_distance; // Ensure our global variable is the clean one
      rawDistance = distance_cm;
      hasEcho = true;

      // Print debug values to Serial Monitor so you can see the raw vs filtered
      Serial.print("Raw: "); Serial.print(rawDistance);
      Serial.print(" cm | Filtered: "); Serial.print(currentDistance);
      Serial.println(" cm");
      
      payload = "{\"raw\": " + String(rawDistance) + ", \"filtered\": " + String(currentDistance) + "}";
    } else {
      hasEcho = false;
      Serial.println("No echo");
      payload = "{\"error\": \"No echo\"}";
    }

    webSocket.broadcastTXT(payload);
  }
}
