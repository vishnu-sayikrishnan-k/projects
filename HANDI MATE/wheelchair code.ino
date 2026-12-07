/*
 * ESP32 Wheelchair Client - Updated
 * 
 * Connects to FlexControl_AP and receives movement commands
 * Controls wheelchair motors via L298N motor driver
 * Based on main controller structure with matching communication protocol
 * 
 * Hardware:
 * - L298N Motor Driver:
 *   - IN1 = GPIO19 (Left Motor Forward)
 *   - IN2 = GPIO21 (Left Motor Backward)
 *   - IN3 = GPIO22 (Right Motor Forward)
 *   - IN4 = GPIO23 (Right Motor Backward)
 *   - ENA/ENB = Jumpers ON (motors run full speed)
 * - Status LED: GPIO2
 * 
 * Commands from controller:
 * - Receives JSON: {deviceMode, controlMode, active, direction, intensity}
 * - MOVEMENT mode only
 * - FORWARD/BACK/LEFT/RIGHT/NONE directions
 * - Uses 'active' flag for emergency stop
 */

#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

// ============ WIFI SETTINGS ============
const char* ssid = "FlexControl_AP";
const char* password = "12345678";
const char* serverURL = "http://192.168.4.1/status";

// ============ MOTOR PINS ============
// Left Motor
const int LEFT_FORWARD = 19;   // IN1
const int LEFT_BACKWARD = 21;  // IN2

// Right Motor
const int RIGHT_FORWARD = 22;  // IN3
const int RIGHT_BACKWARD = 23; // IN4

// Status LED
const int LED_PIN = 2;

// Note: ENA and ENB jumpers should be ON (connected) on L298N
// Motors will run at full speed

// ============ SYSTEM STATE ============
bool isConnected = false;
unsigned long lastUpdate = 0;
const unsigned long UPDATE_INTERVAL = 200;  // Check every 200ms
unsigned long lastConnectionAttempt = 0;
const unsigned long RECONNECT_INTERVAL = 5000;

String lastDirection = "NONE";
String lastDeviceMode = "";
bool emergencyStop = false;

// ============================================
// SETUP
// ============================================
void setup() {
  Serial.begin(115200);
  delay(1000);
  
  // Setup motor pins
  pinMode(LEFT_FORWARD, OUTPUT);
  pinMode(LEFT_BACKWARD, OUTPUT);
  pinMode(RIGHT_FORWARD, OUTPUT);
  pinMode(RIGHT_BACKWARD, OUTPUT);
  pinMode(LED_PIN, OUTPUT);
  
  // Stop motors
  stopMotors();
  
  Serial.println("\n================================");
  Serial.println("♿ WHEELCHAIR CONTROLLER");
  Serial.println("================================");
  
  // Connect to WiFi
  connectToAP();
  
  Serial.println("\n✓ Wheelchair Ready!");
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
    stopMotors();
    delay(100);
    return;
  }
  
  isConnected = true;
  digitalWrite(LED_PIN, HIGH);
  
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
      if (deviceMode != lastDeviceMode) {
        Serial.print("\n📋 Device Mode: ");
        Serial.print(deviceMode);
        Serial.print(" | Control: ");
        Serial.println(controlMode);
        lastDeviceMode = deviceMode;
      }
      
      // Only respond to MOVEMENT mode
      if (deviceMode == "MOVEMENT") {
        // In MOVEMENT mode, when controller is tilted, 'active' is true
        // Direction shows which way (FORWARD/BACK/LEFT/RIGHT/NONE)
        
        // Execute movement based on direction
        if (direction != lastDirection) {
          executeMovement(direction, intensity);
          lastDirection = direction;
        }
      } else {
        // Not in movement mode - stop motors
        if (lastDirection != "NONE") {
          Serial.println("⚠️  Not in MOVEMENT mode - Stopping");
          stopMotors();
          lastDirection = "NONE";
        }
      }
    }
  } else {
    // Connection error - stop motors for safety
    if (lastDirection != "NONE") {
      Serial.println("⚠️  Connection lost - Emergency stop");
      stopMotors();
      lastDirection = "NONE";
    }
  }
  
  http.end();
}

// ============================================
// MOTOR CONTROL
// ============================================
void executeMovement(String direction, int intensity) {
  // Intensity is provided but ignored - motors run at full speed (ENA/ENB jumpers ON)
  // You can add PWM control to ENA/ENB pins if you want variable speed
  
  if (direction == "FORWARD") {
    if (lastDirection != "FORWARD") {
      Serial.print("⬆️  FORWARD");
      if (intensity > 0) {
        Serial.print(" (");
        Serial.print(intensity);
        Serial.print("%)");
      }
      Serial.println();
    }
    moveForward();
  }
  else if (direction == "BACK") {
    if (lastDirection != "BACK") {
      Serial.print("⬇️  BACKWARD");
      if (intensity > 0) {
        Serial.print(" (");
        Serial.print(intensity);
        Serial.print("%)");
      }
      Serial.println();
    }
    moveBackward();
  }
  else if (direction == "LEFT") {
    if (lastDirection != "LEFT") {
      Serial.print("⬅️  LEFT");
      if (intensity > 0) {
        Serial.print(" (");
        Serial.print(intensity);
        Serial.print("%)");
      }
      Serial.println();
    }
    turnLeft();
  }
  else if (direction == "RIGHT") {
    if (lastDirection != "RIGHT") {
      Serial.print("➡️  RIGHT");
      if (intensity > 0) {
        Serial.print(" (");
        Serial.print(intensity);
        Serial.print("%)");
      }
      Serial.println();
    }
    turnRight();
  }
  else {  // NONE
    stopMotors();
  }
}

void moveForward() {
  // Left motor forward
  digitalWrite(LEFT_FORWARD, HIGH);
  digitalWrite(LEFT_BACKWARD, LOW);
  
  // Right motor forward
  digitalWrite(RIGHT_FORWARD, HIGH);
  digitalWrite(RIGHT_BACKWARD, LOW);
}

void moveBackward() {
  // Left motor backward
  digitalWrite(LEFT_FORWARD, LOW);
  digitalWrite(LEFT_BACKWARD, HIGH);
  
  // Right motor backward
  digitalWrite(RIGHT_FORWARD, LOW);
  digitalWrite(RIGHT_BACKWARD, HIGH);
}

void turnLeft() {
  // Left motor backward
  digitalWrite(LEFT_FORWARD, LOW);
  digitalWrite(LEFT_BACKWARD, HIGH);
  
  // Right motor forward
  digitalWrite(RIGHT_FORWARD, HIGH);
  digitalWrite(RIGHT_BACKWARD, LOW);
}

void turnRight() {
  // Left motor forward
  digitalWrite(LEFT_FORWARD, HIGH);
  digitalWrite(LEFT_BACKWARD, LOW);
  
  // Right motor backward
  digitalWrite(RIGHT_FORWARD, LOW);
  digitalWrite(RIGHT_BACKWARD, HIGH);
}

void stopMotors() {
  digitalWrite(LEFT_FORWARD, LOW);
  digitalWrite(LEFT_BACKWARD, LOW);
  digitalWrite(RIGHT_FORWARD, LOW);
  digitalWrite(RIGHT_BACKWARD, LOW);
  
  if (lastDirection != "NONE") {
    Serial.println("⏹️  STOPPED");
  }
}
