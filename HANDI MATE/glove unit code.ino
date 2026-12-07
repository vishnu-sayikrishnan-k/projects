/*
 * ESP32 Dual-Mode Smart Controller with AP Mode
 * 
 * Features:
 * - DUAL CONTROL: Choose between Flex Sensor OR IMU (Shake Detection)
 * - Flex Sensor Mode: Flex hand to turn ON/OFF
 * - IMU Shake Mode: Shake hand to toggle ON/OFF
 * - Mode Button: Switch between MOVEMENT, LIGHT, FAN modes
 * - Web UI: Modern interface with control mode selection
 * - AP Mode: Creates WiFi hotspot for device control
 * 
 * Hardware:
 * - Flex Sensor: 3.3V ---- Flex ---- GPIO33 ---- 10k ---- GND
 * - MPU6050 IMU: SDA=GPIO21, SCL=GPIO22, VCC=3.3V, GND=GND
 * - Mode Button: GPIO23 ---- Button ---- GND (with internal pullup)
 * - LED: GPIO2 (built-in)
 * 
 * Control Modes:
 * 1. MOVEMENT Mode: 
 *    - Flex: Emergency Stop
 *    - IMU: Tilt for Forward/Back/Left/Right
 * 2. LIGHT Mode:
 *    - Flex: Flex to turn ON/OFF
 *    - IMU: Shake to toggle ON/OFF
 * 3. FAN Mode:
 *    - Flex: Flex to turn ON/OFF
 *    - IMU: Shake to toggle ON/OFF
 */

#include <WiFi.h>
#include <WebServer.h>
#include <Wire.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>

// ============ PIN DEFINITIONS ============
const int FLEX_PIN = 33;
const int LED_PIN = 2;
const int BUTTON_PIN = 23;
const int SDA_PIN = 21;
const int SCL_PIN = 22;

// ============ WIFI AP SETTINGS ============
const char* ssid = "SmartControl_AP";
const char* password = "12345678";
IPAddress local_IP(192, 168, 4, 1);
IPAddress gateway(192, 168, 4, 1);
IPAddress subnet(255, 255, 255, 0);

WebServer server(80);

// ============ SYSTEM MODES ============
enum DeviceMode {
  MODE_MOVEMENT,
  MODE_LIGHT,
  MODE_FAN
};

enum ControlMode {
  CONTROL_FLEX,
  CONTROL_IMU
};

DeviceMode currentDeviceMode = MODE_MOVEMENT;
ControlMode currentControlMode = CONTROL_FLEX;  // Default to Flex

const char* deviceModeNames[] = {"MOVEMENT", "LIGHT", "FAN"};
const char* controlModeNames[] = {"FLEX", "IMU"};

// ============ FLEX SENSOR ============
int currentFlexValue = 0;
int restingFlexValue = 0;
const int FLEX_ON_THRESHOLD = 10;
const int FLEX_SAMPLE_COUNT = 5;
bool flexActive = false;
bool previousFlexState = false;

int flexMinValue = 4095;
int flexMaxValue = 0;

unsigned long lastFlexStateChange = 0;
const unsigned long FLEX_DEBOUNCE_TIME = 200;

// ============ IMU VARIABLES ============
Adafruit_MPU6050 mpu;

// For MOVEMENT mode
enum Direction {
  DIR_NONE,
  DIR_FORWARD,
  DIR_BACK,
  DIR_LEFT,
  DIR_RIGHT
};
Direction currentDirection = DIR_NONE;
const char* dirNames[] = {"NONE", "FORWARD", "BACK", "LEFT", "RIGHT"};

const float TILT_THRESHOLD = 3.5;
const float TILT_DEADZONE = 2.5;
const float TILT_MAX = 8.0;
int movementSpeed = 50;

// For SHAKE detection (LIGHT/FAN modes)
const float SHAKE_THRESHOLD = 15.0;  // Acceleration threshold for shake
unsigned long lastShakeTime = 0;
const unsigned long SHAKE_COOLDOWN = 500;  // 500ms between shakes
bool imuActive = false;  // ON/OFF state for IMU mode

// ============ BUTTON ============
unsigned long lastButtonPress = 0;
const unsigned long DEBOUNCE_TIME = 300;
bool lastButtonState = HIGH;

// ============ COMMAND STATE ============
struct CommandState {
  String deviceMode;
  String controlMode;
  bool active;
  String direction;
  int intensity;
} currentCommand;

// ============================================
// SETUP
// ============================================
void setup() {
  Serial.begin(115200);
  delay(1000);
  
  pinMode(LED_PIN, OUTPUT);
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  digitalWrite(LED_PIN, LOW);
  
  // Setup ADC
  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);
  
  // Calibrate flex sensor
  Serial.println("\n================================");
  Serial.println("Calibrating Flex Sensor...");
  long sum = 0;
  for(int i = 0; i < FLEX_SAMPLE_COUNT; i++) {
    sum += analogRead(FLEX_PIN);
    delay(50);
  }
  restingFlexValue = sum / FLEX_SAMPLE_COUNT;
  flexMinValue = restingFlexValue;
  flexMaxValue = restingFlexValue;
  
  Serial.print("✓ Resting Value: ");
  Serial.println(restingFlexValue);
  
  // Setup I2C for MPU6050
  Wire.begin(SDA_PIN, SCL_PIN);
  
  Serial.println("\n================================");
  Serial.println("Initializing MPU6050...");
  if (!mpu.begin()) {
    Serial.println("❌ Failed to find MPU6050");
    while (1) delay(10);
  }
  Serial.println("✓ MPU6050 Found!");
  
  mpu.setAccelerometerRange(MPU6050_RANGE_8_G);  // Higher range for shake
  mpu.setGyroRange(MPU6050_RANGE_250_DEG);
  mpu.setFilterBandwidth(MPU6050_BAND_21_HZ);
  delay(100);
  
  // Setup WiFi AP
  Serial.println("\n================================");
  Serial.println("Setting up WiFi Access Point...");
  WiFi.softAPConfig(local_IP, gateway, subnet);
  WiFi.softAP(ssid, password);
  
  IPAddress IP = WiFi.softAPIP();
  Serial.print("✓ AP IP: ");
  Serial.println(IP);
  Serial.print("SSID: ");
  Serial.println(ssid);
  
  // Setup web server
  server.on("/", handleRoot);
  server.on("/status", handleStatus);
  server.on("/setmode", handleSetMode);
  server.begin();
  Serial.println("✓ HTTP server started");
  
  Serial.println("\n================================");
  Serial.println("🎮 DUAL-MODE CONTROLLER READY");
  Serial.println("================================");
  printCurrentStatus();
}

// ============================================
// MAIN LOOP
// ============================================
void loop() {
  server.handleClient();
  
  checkButton();
  
  // MOVEMENT mode ALWAYS uses IMU for tilt control
  if (currentDeviceMode == MODE_MOVEMENT) {
    checkIMUMovement();
  } 
  // LIGHT and FAN modes can toggle between Flex and IMU
  else {
    if (currentControlMode == CONTROL_FLEX) {
      checkFlexSensor();
    } else {
      checkIMUShake();
    }
  }
  
  updateCommand();
  delay(50);
}

// ============================================
// BUTTON HANDLING
// ============================================
void checkButton() {
  bool buttonState = digitalRead(BUTTON_PIN);
  unsigned long currentTime = millis();
  
  if (buttonState == LOW && lastButtonState == HIGH) {
    if (currentTime - lastButtonPress > DEBOUNCE_TIME) {
      // Cycle device modes
      currentDeviceMode = (DeviceMode)((currentDeviceMode + 1) % 3);
      
      // Reset states
      flexActive = false;
      imuActive = false;
      previousFlexState = false;
      currentDirection = DIR_NONE;
      
      // Blink LED
      int blinks = (currentDeviceMode == MODE_MOVEMENT) ? 3 : 
                   (currentDeviceMode == MODE_LIGHT) ? 1 : 2;
      blinkLED(blinks);
      
      printCurrentStatus();
      lastButtonPress = currentTime;
    }
  }
  
  lastButtonState = buttonState;
}

// ============================================
// FLEX SENSOR
// ============================================
int readFlexSensor() {
  long sum = 0;
  for(int i = 0; i < FLEX_SAMPLE_COUNT; i++) {
    sum += analogRead(FLEX_PIN);
    delay(5);
  }
  return sum / FLEX_SAMPLE_COUNT;
}

void checkFlexSensor() {
  unsigned long currentTime = millis();
  
  currentFlexValue = readFlexSensor();
  
  if (currentFlexValue < flexMinValue) flexMinValue = currentFlexValue;
  if (currentFlexValue > flexMaxValue) flexMaxValue = currentFlexValue;
  
  bool newState = (currentFlexValue > FLEX_ON_THRESHOLD);
  
  if (newState != previousFlexState && (currentTime - lastFlexStateChange > FLEX_DEBOUNCE_TIME)) {
    flexActive = newState;
    previousFlexState = newState;
    lastFlexStateChange = currentTime;
    
    Serial.println("\n╔════════════════════════════╗");
    Serial.println("║   FLEX SENSOR TRIGGERED    ║");
    Serial.println("╚════════════════════════════╝");
    Serial.print("Value: ");
    Serial.print(currentFlexValue);
    Serial.print(" | State: ");
    Serial.println(flexActive ? "ON" : "OFF");
    
    handleStateChange();
  }
}

// ============================================
// IMU HANDLING
// ============================================
// For MOVEMENT mode - always active
void checkIMUMovement() {
  sensors_event_t a, g, temp;
  mpu.getEvent(&a, &g, &temp);
  
  Direction newDirection = DIR_NONE;
  float tiltValue = 0;
  
  if (a.acceleration.y < -TILT_THRESHOLD) {
    newDirection = DIR_FORWARD;
    tiltValue = abs(a.acceleration.y);
  } 
  else if (a.acceleration.y > TILT_THRESHOLD) {
    newDirection = DIR_BACK;
    tiltValue = a.acceleration.y;
  }
  else if (a.acceleration.x < -TILT_THRESHOLD) {
    newDirection = DIR_LEFT;
    tiltValue = abs(a.acceleration.x);
  }
  else if (a.acceleration.x > TILT_THRESHOLD) {
    newDirection = DIR_RIGHT;
    tiltValue = a.acceleration.x;
  }
  else if (abs(a.acceleration.x) < TILT_DEADZONE && 
           abs(a.acceleration.y) < TILT_DEADZONE) {
    newDirection = DIR_NONE;
    tiltValue = 0;
  }
  
  if (newDirection != DIR_NONE) {
    movementSpeed = map(constrain(tiltValue, TILT_THRESHOLD, TILT_MAX), 
                        TILT_THRESHOLD, TILT_MAX, 40, 100);
  } else {
    movementSpeed = 0;
  }
  
  if (newDirection != currentDirection) {
    currentDirection = newDirection;
    
    if (currentDirection != DIR_NONE) {
      Serial.print("♿ Direction: ");
      Serial.print(dirNames[currentDirection]);
      Serial.print(" | Speed: ");
      Serial.print(movementSpeed);
      Serial.println("%");
    }
  }
}

// For LIGHT/FAN modes - shake to toggle
void checkIMUShake() {
  sensors_event_t a, g, temp;
  mpu.getEvent(&a, &g, &temp);
  
  unsigned long currentTime = millis();
  
  // Calculate total acceleration magnitude
  float totalAccel = sqrt(a.acceleration.x * a.acceleration.x + 
                         a.acceleration.y * a.acceleration.y + 
                         a.acceleration.z * a.acceleration.z);
  
  // Detect shake (significant acceleration)
  if (totalAccel > SHAKE_THRESHOLD && (currentTime - lastShakeTime > SHAKE_COOLDOWN)) {
    // Toggle state
    imuActive = !imuActive;
    lastShakeTime = currentTime;
    
    Serial.println("\n╔════════════════════════════╗");
    Serial.println("║     SHAKE DETECTED!        ║");
    Serial.println("╚════════════════════════════╝");
    Serial.print("Acceleration: ");
    Serial.print(totalAccel);
    Serial.print(" | State: ");
    Serial.println(imuActive ? "ON" : "OFF");
    
    handleStateChange();
  }
}

// ============================================
// STATE CHANGE HANDLER
// ============================================
void handleStateChange() {
  bool deviceState = (currentControlMode == CONTROL_FLEX) ? flexActive : imuActive;
  
  // Only for LIGHT and FAN modes (MOVEMENT doesn't use this)
  if (currentDeviceMode == MODE_LIGHT) {
    Serial.print("💡 Light: ");
    Serial.println(deviceState ? "ON" : "OFF");
  } else if (currentDeviceMode == MODE_FAN) {
    Serial.print("🌀 Fan: ");
    Serial.println(deviceState ? "ON" : "OFF");
  }
  
  // Visual feedback
  digitalWrite(LED_PIN, deviceState ? HIGH : LOW);
  delay(100);
  digitalWrite(LED_PIN, LOW);
}

// ============================================
// UPDATE COMMAND STATE
// ============================================
void updateCommand() {
  currentCommand.deviceMode = deviceModeNames[currentDeviceMode];
  
  // In MOVEMENT mode, control is always IMU
  if (currentDeviceMode == MODE_MOVEMENT) {
    currentCommand.controlMode = "IMU";
    currentCommand.active = (currentDirection != DIR_NONE);
    currentCommand.intensity = movementSpeed;
  } 
  // In LIGHT/FAN modes, can choose Flex or IMU
  else {
    currentCommand.controlMode = controlModeNames[currentControlMode];
    currentCommand.active = (currentControlMode == CONTROL_FLEX) ? flexActive : imuActive;
    currentCommand.intensity = currentCommand.active ? 100 : 0;
  }
  
  currentCommand.direction = dirNames[currentDirection];
}

// ============================================
// WEB SERVER HANDLERS
// ============================================
void handleRoot() {
  String html = "<!DOCTYPE html><html><head>";
  html += "<meta charset='UTF-8'>";
  html += "<meta name='viewport' content='width=device-width,initial-scale=1'>";
  html += "<title>Smart Controller</title>";
  html += "<style>";
  html += "*{margin:0;padding:0;box-sizing:border-box}";
  html += "body{font-family:'Segoe UI',Arial,sans-serif;background:linear-gradient(135deg,#667eea 0%,#764ba2 100%);min-height:100vh;padding:20px}";
  html += ".container{max-width:500px;margin:0 auto;background:white;border-radius:20px;box-shadow:0 20px 60px rgba(0,0,0,0.3);overflow:hidden}";
  html += ".header{background:linear-gradient(135deg,#667eea,#764ba2);color:white;padding:25px;text-align:center}";
  html += ".header h1{font-size:26px;margin-bottom:5px}";
  html += ".header p{font-size:13px;opacity:0.9}";
  html += ".content{padding:25px}";
  
  // Control Mode Selector
  html += ".mode-selector{background:#f8f9fa;padding:20px;border-radius:12px;margin-bottom:20px}";
  html += ".mode-selector h3{font-size:14px;color:#666;margin-bottom:12px;text-transform:uppercase;letter-spacing:1px}";
  html += ".mode-buttons{display:grid;grid-template-columns:1fr 1fr;gap:10px}";
  html += ".mode-btn{padding:15px;border:2px solid #e0e0e0;border-radius:10px;background:white;cursor:pointer;transition:all 0.3s;font-size:16px;font-weight:600}";
  html += ".mode-btn:hover{transform:translateY(-2px);box-shadow:0 4px 12px rgba(0,0,0,0.1)}";
  html += ".mode-btn.active{background:linear-gradient(135deg,#667eea,#764ba2);color:white;border-color:#667eea}";
  
  // Status Grid
  html += ".status-grid{display:grid;grid-template-columns:1fr 1fr;gap:15px;margin-bottom:20px}";
  html += ".status-card{background:#f8f9fa;padding:20px;border-radius:12px;border-left:4px solid #2196F3}";
  html += ".status-card.active{background:linear-gradient(135deg,#d4fc79,#96e6a1);border-left-color:#4CAF50}";
  html += ".status-card.alert{background:linear-gradient(135deg,#ffecd2,#fcb69f);border-left-color:#f44336}";
  html += ".card-label{font-size:11px;color:#666;text-transform:uppercase;font-weight:700;margin-bottom:8px;letter-spacing:1px}";
  html += ".card-value{font-size:24px;font-weight:bold;color:#333}";
  
  // Full width cards
  html += ".full-card{background:#f8f9fa;padding:20px;border-radius:12px;margin-bottom:15px;border-left:4px solid #FF9800}";
  
  // Status indicator
  html += ".status-dot{display:inline-block;width:12px;height:12px;border-radius:50%;margin-right:8px;animation:pulse 2s infinite}";
  html += ".dot-on{background:#4CAF50}";
  html += ".dot-off{background:#ccc}";
  html += "@keyframes pulse{0%,100%{opacity:1}50%{opacity:0.5}}";
  
  // Info box
  html += ".info-box{background:#fff3cd;padding:15px;border-radius:10px;border-left:4px solid #ffc107;margin:20px 0;font-size:13px;color:#856404}";
  html += ".info-box strong{display:block;margin-bottom:5px}";
  
  html += "</style>";
  
  html += "<script>";
  html += "function updateStatus(){";
  html += "fetch('/status').then(r=>r.json()).then(d=>{";
  html += "document.getElementById('device-mode').innerText=d.deviceMode;";
  html += "document.getElementById('control-mode').innerText=d.controlMode;";
  html += "document.getElementById('status').innerText=d.active?'ON':'OFF';";
  html += "document.getElementById('direction').innerText=d.direction;";
  html += "document.getElementById('intensity').innerText=d.intensity+'%';";
  
  // Show/hide control selector based on device mode
  html += "var selector=document.getElementById('mode-selector');";
  html += "var movementInfo=document.getElementById('movement-info');";
  html += "if(d.deviceMode=='MOVEMENT'){";
  html += "selector.style.display='none';";
  html += "movementInfo.style.display='block';";
  html += "}else{";
  html += "selector.style.display='block';";
  html += "movementInfo.style.display='none';";
  html += "}";
  
  // Update control mode buttons
  html += "document.getElementById('btn-flex').className=d.controlMode=='FLEX'?'mode-btn active':'mode-btn';";
  html += "document.getElementById('btn-imu').className=d.controlMode=='IMU'?'mode-btn active':'mode-btn';";
  
  // Update card colors
  html += "var statusCard=document.getElementById('status-card');";
  html += "statusCard.className=d.active?'status-card active':'status-card';";
  html += "var dirCard=document.getElementById('dir-card');";
  html += "dirCard.className=d.direction!='NONE'?'status-card alert':'status-card';";
  
  // Update status dot
  html += "document.getElementById('status-dot').className=d.active?'status-dot dot-on':'status-dot dot-off';";
  html += "}).catch(e=>console.error(e));";
  html += "}";
  
  html += "function setControlMode(mode){";
  html += "fetch('/setmode?control='+mode).then(()=>updateStatus());";
  html += "}";
  
  html += "setInterval(updateStatus,500);";
  html += "</script>";
  
  html += "</head><body onload='updateStatus()'>";
  html += "<div class='container'>";
  
  // Header
  html += "<div class='header'>";
  html += "<h1>&#9889; Smart Controller</h1>";
  html += "<p>Dual-Mode Control System</p>";
  html += "</div>";
  
  html += "<div class='content'>";
  
  // Movement Mode Info (shown only in MOVEMENT mode)
  html += "<div class='info-box' id='movement-info' style='display:none;background:#e3f2fd;border-left-color:#2196F3'>";
  html += "<strong>&#9881; MOVEMENT MODE</strong>";
  html += "<div style='margin-top:8px'>";
  html += "This mode uses IMU tilt control only. Tilt your hand to control wheelchair direction.";
  html += "</div>";
  html += "</div>";
  
  // Control Mode Selector (hidden in MOVEMENT mode)
  html += "<div class='mode-selector' id='mode-selector'>";
  html += "<h3>&#9881; Control Input</h3>";
  html += "<div class='mode-buttons'>";
  html += "<button id='btn-flex' class='mode-btn active' onclick='setControlMode(\"flex\")'>&#128400; Flex Sensor</button>";
  html += "<button id='btn-imu' class='mode-btn' onclick='setControlMode(\"imu\")'>&#128267; IMU Shake</button>";
  html += "</div>";
  html += "</div>";
  
  // Status Grid
  html += "<div class='status-grid'>";
  
  html += "<div class='status-card'>";
  html += "<div class='card-label'>Device Mode</div>";
  html += "<div class='card-value' style='color:#2196F3' id='device-mode'>-</div>";
  html += "</div>";
  
  html += "<div class='status-card' id='status-card'>";
  html += "<div class='card-label'>Device Status</div>";
  html += "<div class='card-value' style='color:#4CAF50'>";
  html += "<span class='status-dot dot-off' id='status-dot'></span>";
  html += "<span id='status'>-</span>";
  html += "</div>";
  html += "</div>";
  
  html += "</div>";
  
  // Full width cards
  html += "<div class='full-card'>";
  html += "<div class='card-label'>Active Control</div>";
  html += "<div class='card-value' style='color:#764ba2' id='control-mode'>-</div>";
  html += "</div>";
  
  html += "<div class='status-grid'>";
  
  html += "<div class='status-card' id='dir-card'>";
  html += "<div class='card-label'>Direction</div>";
  html += "<div class='card-value' style='color:#f44336' id='direction'>-</div>";
  html += "</div>";
  
  html += "<div class='status-card'>";
  html += "<div class='card-label'>Intensity</div>";
  html += "<div class='card-value' style='color:#FF9800' id='intensity'>-</div>";
  html += "</div>";
  
  html += "</div>";
  
  // Info box
  html += "<div class='info-box'>";
  html += "<strong>&#128161; How to Use:</strong>";
  html += "<div style='margin-top:8px'>";
  html += "&#8226; <strong>MOVEMENT Mode:</strong> Always uses IMU tilt control<br>";
  html += "&#8226; <strong>LIGHT/FAN Modes:</strong> Choose Flex or Shake control<br>";
  html += "&#8226; <strong>Flex Mode:</strong> Flex hand to turn ON/OFF<br>";
  html += "&#8226; <strong>Shake Mode:</strong> Shake hand to toggle ON/OFF";
  html += "</div>";
  html += "</div>";
  
  html += "</div></div></body></html>";
  
  server.send(200, "text/html", html);
}

void handleStatus() {
  String json = "{";
  json += "\"deviceMode\":\"" + currentCommand.deviceMode + "\",";
  json += "\"controlMode\":\"" + currentCommand.controlMode + "\",";
  json += "\"active\":" + String(currentCommand.active ? "true" : "false") + ",";
  json += "\"direction\":\"" + currentCommand.direction + "\",";
  json += "\"intensity\":" + String(currentCommand.intensity);
  json += "}";
  
  server.send(200, "application/json", json);
}

void handleSetMode() {
  if (server.hasArg("control")) {
    String mode = server.arg("control");
    
    if (mode == "flex") {
      currentControlMode = CONTROL_FLEX;
      Serial.println("\n>>> Switched to FLEX SENSOR control");
    } else if (mode == "imu") {
      currentControlMode = CONTROL_IMU;
      Serial.println("\n>>> Switched to IMU SHAKE control");
    }
    
    // Reset states when switching
    flexActive = false;
    imuActive = false;
    previousFlexState = false;
    
    printCurrentStatus();
  }
  
  server.send(200, "text/plain", "OK");
}

// ============================================
// HELPER FUNCTIONS
// ============================================
void printCurrentStatus() {
  Serial.println("\n┌────────────────────────────────┐");
  Serial.print("│ DEVICE MODE: ");
  Serial.print(deviceModeNames[currentDeviceMode]);
  for(int i = 0; i < (17 - strlen(deviceModeNames[currentDeviceMode])); i++) Serial.print(" ");
  Serial.println("│");
  
  if (currentDeviceMode == MODE_MOVEMENT) {
    Serial.println("│ CONTROL: IMU (Tilt)           │");
  } else {
    Serial.print("│ CONTROL: ");
    Serial.print(controlModeNames[currentControlMode]);
    for(int i = 0; i < (21 - strlen(controlModeNames[currentControlMode])); i++) Serial.print(" ");
    Serial.println("│");
  }
  
  Serial.println("└────────────────────────────────┘");
  
  if (currentDeviceMode == MODE_MOVEMENT) {
    Serial.println("♿ Tilt hand for direction control");
  } else if (currentControlMode == CONTROL_FLEX) {
    Serial.println("📌 Flex to turn ON/OFF");
  } else {
    Serial.println("📌 Shake to toggle ON/OFF");
  }
  Serial.println();
}

void blinkLED(int times) {
  for(int i = 0; i < times; i++) {
    digitalWrite(LED_PIN, HIGH);
    delay(150);
    digitalWrite(LED_PIN, LOW);
    delay(150);
  }
}
