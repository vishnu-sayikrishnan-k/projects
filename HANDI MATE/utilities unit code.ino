/*
 * ESP32 Smart Light & Fan Client - Updated
 * 
 * Connects to FlexControl_AP and receives commands
 * Controls lights and fan based on device mode and control mode
 * Based on main controller structure with matching communication protocol
 * 
 * Hardware:
 * - 2x Relay Module (active HIGH or active LOW - configure below)
 * - Light Relay: GPIO21
 * - Fan Relay: GPIO22
 * - Status LED: GPIO2 (built-in)
 * 
 * Modes:
 * - LIGHT Mode: Flex/Shake to turn ON/OFF
 * - FAN Mode: Flex/Shake to turn ON/OFF
 * - MOVEMENT Mode: Both devices turn OFF
 * 
 * JSON Format from Controller:
 * {deviceMode, controlMode, active, direction, intensity}
 */

#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

// ============ WIFI SETTINGS ============
const char* ssid = "FlexControl_AP";
const char* password = "12345678";
const char* serverURL = "http://192.168.4.1/status";

// ============ DEVICE PINS ============
const int LIGHT_RELAY = 21;    // Light relay control
const int FAN_RELAY = 22;      // Fan relay control
const int LED_PIN = 2;         // Status indicator (built-in)

// ============ RELAY CONFIGURATION ============
// Set to true if your relay module is ACTIVE LOW (relay ON when pin is LOW)
// Set to false if your relay module is ACTIVE HIGH (relay ON when pin is HIGH)
const bool RELAY_ACTIVE_LOW = false;  // Change this based on your relay module

// ============ SYSTEM STATE ============
bool isConnected = false;
unsigned long lastUpdate = 0;
const unsigned long UPDATE_INTERVAL = 200;  // Check every 200ms
unsigned long lastConnectionAttempt = 0;
const unsigned long RECONNECT_INTERVAL = 5000;

// Current states
bool lightOn = false;
bool fanOn = false;

String lastDeviceMode = "";
String lastControlMode = "";

// ============================================
// SETUP
// ============================================
void setup() {
  Serial.begin(115200);
  delay(1000);
  
  // Setup pins
  pinMode(LIGHT_RELAY, OUTPUT);
  pinMode(FAN_RELAY, OUTPUT);
  pinMode(LED_PIN, OUTPUT);
  
  // Turn everything off
  turnOffAll();
  
  Serial.println("\n================================");
  Serial.println("💡🌀 LIGHT & FAN CONTROLLER");
  Serial.println("================================");
  Serial.print("Relay Mode: ");
  Serial.println(RELAY_ACTIVE_LOW ? "ACTIVE LOW" : "ACTIVE HIGH");
  
  // Connect to WiFi
  connectToAP();
  
  Serial.println("\n✓ Light & Fan Controller Ready!");
  Serial.println("Waiting for commands...\n");
}

// ============================================
// MAIN LOOP
// ============================================
void loop() {
  unsigned long currentTime = millis();
  
  // Check WiFi connection
  if (WiFi.status() != WL_CONNECTED) {
    if (isConnected) {
      isConnected = false;
      digitalWrite(LED_PIN, LOW);
      
      if (currentTime - lastConnectionAttempt > RECONNECT_INTERVAL) {
        Serial.println("⚠️  WiFi disconnected. Reconnecting...");
        connectToAP();
        lastConnectionAttempt = currentTime;
      }
    }
    turnOffAll();  // Safety: turn off when disconnected
    delay(100);
    return;
  }
  
  isConnected = true;
  
  // Blink status LED slowly when connected
  static unsigned long lastBlink = 0;
  if (currentTime - lastBlink > 1000) {
    digitalWrite(LED_PIN, !digitalRead(LED_PIN));
    lastBlink = currentTime;
  }
  
  // Fetch commands at regular intervals
  if (currentTime - lastUpdate > UPDATE_INTERVAL) {
    fetchAndExecuteCommand();
    lastUpdate = currentTime;
  }
}

// ============================================
// WIFI CONNECTION
// ============================================
void connectToAP() {
  Serial.print("Connecting to ");
  Serial.print(ssid);
  Serial.print("...");
  
  WiFi.begin(ssid, password);
  
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500);
    Serial.print(".");
    attempts++;
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n✓ Connected!");
    Serial.print("IP: ");
    Serial.println(WiFi.localIP());
    isConnected = true;
    
    // Blink LED 3 times
    for(int i = 0; i < 3; i++) {
      digitalWrite(LED_PIN, HIGH);
      delay(100);
      digitalWrite(LED_PIN, LOW);
      delay(100);
    }
  } else {
    Serial.println("\n❌ Connection failed!");
    isConnected = false;
  }
}

// ============================================
// FETCH AND EXECUTE COMMANDS
// ============================================
void fetchAndExecuteCommand() {
  if (WiFi.status() != WL_CONNECTED) return;
  
  HTTPClient http;
  http.begin(serverURL);
  http.setTimeout(1000);
  
  int httpCode = http.GET();
  
  if (httpCode == HTTP_CODE_OK) {
    String payload = http.getString();
    
    // Parse JSON matching main controller format
    StaticJsonDocument<256> doc;
    DeserializationError error = deserializeJson(doc, payload);
    
    if (!error) {
      String deviceMode = doc["deviceMode"].as<String>();
      String controlMode = doc["controlMode"].as<String>();
      bool active = doc["active"].as<bool>();
      String direction = doc["direction"].as<String>();
      int intensity = doc["intensity"].as<int>();
      
      // Print mode change
      if (deviceMode != lastDeviceMode || controlMode != lastControlMode) {
        Serial.print("\n📋 Mode: ");
        Serial.print(deviceMode);
        Serial.print(" | Control: ");
        Serial.println(controlMode);
        lastDeviceMode = deviceMode;
        lastControlMode = controlMode;
      }
      
      // Execute based on device mode
      if (deviceMode == "LIGHT") {
        // In LIGHT mode, 'active' indicates if light should be ON
        controlLight(active);
        
        // Turn off fan when in LIGHT mode
        if (fanOn) {
          setFan(false);
        }
      }
      else if (deviceMode == "FAN") {
        // In FAN mode, 'active' indicates if fan should be ON
        controlFan(active);
        
        // Turn off light when in FAN mode
        if (lightOn) {
          setLight(false);
        }
      }
      else if (deviceMode == "MOVEMENT") {
        // Turn off both devices in MOVEMENT mode
        if (lightOn || fanOn) {
          Serial.println("⚠️  MOVEMENT mode - Turning off all devices");
          turnOffAll();
        }
      }
    }
  } else {
    // Connection error - turn off for safety
    if (lightOn || fanOn) {
      Serial.println("⚠️  Connection lost - Turning off devices");
      turnOffAll();
    }
  }
  
  http.end();
}

// ============================================
// LIGHT CONTROL
// ============================================
void controlLight(bool shouldBeOn) {
  if (shouldBeOn != lightOn) {
    setLight(shouldBeOn);
  }
}

void setLight(bool on) {
  lightOn = on;
  
  // Handle relay polarity
  bool relayState = RELAY_ACTIVE_LOW ? !on : on;
  
  digitalWrite(LIGHT_RELAY, relayState ? HIGH : LOW);
  
  Serial.print("💡 Light ");
  Serial.println(on ? "ON" : "OFF");
}

// ============================================
// FAN CONTROL
// ============================================
void controlFan(bool shouldBeOn) {
  if (shouldBeOn != fanOn) {
    setFan(shouldBeOn);
  }
}

void setFan(bool on) {
  fanOn = on;
  
  // Handle relay polarity
  bool relayState = RELAY_ACTIVE_LOW ? !on : on;
  
  digitalWrite(FAN_RELAY, relayState ? HIGH : LOW);
  
  Serial.print("🌀 Fan ");
  Serial.println(on ? "ON" : "OFF");
}

// ============================================
// UTILITY FUNCTIONS
// ============================================
void turnOffAll() {
  if (lightOn || fanOn) {
    lightOn = false;
    fanOn = false;
    
    // Handle relay polarity (OFF state)
    digitalWrite(LIGHT_RELAY, RELAY_ACTIVE_LOW ? HIGH : LOW);
    digitalWrite(FAN_RELAY, RELAY_ACTIVE_LOW ? HIGH : LOW);
    
    Serial.println("⏹️  All devices OFF");
  }
}
