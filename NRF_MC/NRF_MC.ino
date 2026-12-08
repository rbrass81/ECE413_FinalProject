#include <Adafruit_TinyUSB.h>
#include <bluefruit.h>
#include <nrf_gpio.h>

// Pin definitions
const uint8_t SOIL_PIN = A4;
const uint32_t PUMP_PIN = NRF_GPIO_PIN_MAP(0, 17);

// Bluetooth
BLEUart bleuart;

// Soil moisture variables
int soilMoisture = 0;
float moisturePercent = 0;

// Soil moisture calibration
const int WET_SOIL = 1500;
const int DRY_SOIL = 2200;
const int WATER_THRESHOLD = 1900;
const int SENSOR_REMOVED = 2800;

// Sensor timing
unsigned long previousMillis = 0;
const unsigned long interval = 2000;

// Pump pulse settings
const unsigned long pulseOnTime = 500;
const unsigned long pulseOffTime = 2000;
const int totalPulses = 4;

// Pump state
bool pumpRunning = false;
bool wateringActive = false;

int pulseCount = 0;

unsigned long pulseStartMillis = 0;

// Automatic watering settings
bool automaticMode = false;
bool hasWatered = false;

unsigned long lastWateringMillis = 0;
const unsigned long wateringCooldown = 60000;

int wateringCycles = 0;
const int maxWateringCycles = 3;

// Command buffer
String command = "";
bool discardCommand = false;


// Initialize Bluetooth
void setupBluetooth() {

  Bluefruit.begin();
  Bluefruit.setName("PlantController");

  bleuart.begin();

  Bluefruit.Advertising.addFlags(
    BLE_GAP_ADV_FLAGS_LE_ONLY_GENERAL_DISC_MODE
  );

  Bluefruit.Advertising.addService(bleuart);
  Bluefruit.ScanResponse.addName();

  Bluefruit.Advertising.restartOnDisconnect(true);
  Bluefruit.Advertising.start(0);

  Serial.println("Bluetooth initialized");
}


// Read soil moisture
void readSoilMoisture() {

  soilMoisture = analogRead(SOIL_PIN);

  moisturePercent =
    (float)(DRY_SOIL - soilMoisture) /
    (DRY_SOIL - WET_SOIL) * 100.0;

  moisturePercent = constrain(
    moisturePercent, 0.0, 100.0
  );

  Serial.print("Soil moisture: ");
  Serial.println(soilMoisture);

  Serial.print("Moisture percentage: ");
  Serial.print(moisturePercent);
  Serial.println("%");
}


// Transmit soil moisture to ESP32
void transmitData() {

  if (Bluefruit.connected() &&
      bleuart.notifyEnabled()) {

    String packet = String(soilMoisture);

    size_t bytesSent = bleuart.write(
      (const uint8_t*)packet.c_str(),
      packet.length()
    );

    Serial.print("Bytes sent: ");
    Serial.println(bytesSent);
  }
}


// Start an individual pump pulse
void startPulse() {

  nrf_gpio_pin_set(PUMP_PIN);

  pumpRunning = true;
  pulseStartMillis = millis();

  pulseCount++;

  Serial.print("Pump ON - Pulse ");
  Serial.print(pulseCount);
  Serial.print("/");
  Serial.println(totalPulses);
}


// Start complete watering sequence
void startPump() {

  if (wateringActive || !Bluefruit.connected()) {
    return;
  }

  wateringActive = true;
  pulseCount = 0;

  Serial.println("Starting watering sequence");

  startPulse();
}


// Stop the entire watering sequence
void stopPump() {

  nrf_gpio_pin_clear(PUMP_PIN);

  if (wateringActive) {

    lastWateringMillis = millis();
    hasWatered = true;

    Serial.println("Watering sequence stopped");
  }

  pumpRunning = false;
  wateringActive = false;
  pulseCount = 0;
}


// Manage pump pulses
void checkPump() {

  // Safety: stop watering if BLE disconnects
  if (!Bluefruit.connected()) {

    if (wateringActive) {

      stopPump();

      Serial.println(
        "Pump stopped: BLE disconnected"
      );
    }

    if (automaticMode) {

      automaticMode = false;

      Serial.println("Automatic mode disabled");
    }

    return;
  }

  if (!wateringActive) {
    return;
  }

  unsigned long currentMillis = millis();

  // Pump is currently ON
  if (pumpRunning) {

    if (currentMillis - pulseStartMillis >= pulseOnTime) {

      nrf_gpio_pin_clear(PUMP_PIN);

      pumpRunning = false;
      pulseStartMillis = millis();

      Serial.print("Pump OFF - Pulse ");
      Serial.print(pulseCount);
      Serial.println(" completed");

      // All four pulses completed
      if (pulseCount >= totalPulses) {

        wateringActive = false;

        lastWateringMillis = millis();
        hasWatered = true;

        Serial.println("Watering sequence completed");

        return;
      }

      Serial.println("Waiting between pulses");
    }
  }

  // Pump is currently resting
  else {

    if (currentMillis - pulseStartMillis >= pulseOffTime) {

      startPulse();
    }
  }
}


// Automatic watering
void checkAutomaticWatering() {

  if (!automaticMode) {
    return;
  }

  if (!Bluefruit.connected()) {
    return;
  }

  // Check whether sensor has been removed
  if (soilMoisture >= SENSOR_REMOVED) {

    stopPump();

    automaticMode = false;

    Serial.println("WARNING: Sensor possibly removed");
    Serial.println("Automatic watering disabled");

    return;
  }

  // Do not start another sequence
  // while the current sequence is active
  if (wateringActive) {
    return;
  }

  // Wait for watering cooldown
  if (hasWatered &&
      millis() - lastWateringMillis < wateringCooldown) {

    return;
  }

  // Maximum automatic watering cycles
  if (wateringCycles >= maxWateringCycles) {

    automaticMode = false;

    Serial.println("Maximum watering cycles reached");
    Serial.println("Automatic watering disabled");

    return;
  }

  // Check whether soil needs water
  if (soilMoisture >= WATER_THRESHOLD) {

    Serial.println("Dry soil detected");
    Serial.println("Automatic watering started");

    startPump();

    if (wateringActive) {

      wateringCycles++;

      Serial.print("Watering cycle: ");
      Serial.print(wateringCycles);
      Serial.print("/");
      Serial.println(maxWateringCycles);
    }
  }
}


// Process commands from ESP32
void processCommand(String cmd) {

  cmd.trim();
  cmd.toUpperCase();

  Serial.print("Received command: ");
  Serial.println(cmd);

  // Manual watering
  if (cmd == "WATER") {

    Serial.println("Manual watering requested");

    startPump();
  }

  // Stop watering
  else if (cmd == "STOP") {

    stopPump();

    automaticMode = false;

    Serial.println("Watering stopped");
    Serial.println("Automatic mode disabled");
  }

  // Enable automatic watering
  else if (cmd == "AUTO") {

    stopPump();

    readSoilMoisture();

    if (soilMoisture >= SENSOR_REMOVED) {

      automaticMode = false;

      Serial.println("Cannot enable automatic mode");
      Serial.println("Check soil moisture sensor");

      return;
    }

    automaticMode = true;
    wateringCycles = 0;

    Serial.println("Automatic mode enabled");
  }

  // Enable manual mode
  else if (cmd == "MANUAL") {

    automaticMode = false;

    stopPump();

    Serial.println("Manual mode enabled");
  }

  // Display system status
  else if (cmd == "STATUS") {

    readSoilMoisture();
    transmitData();

    Serial.print("Operating mode: ");

    if (automaticMode) {
      Serial.println("AUTO");
    }

    else {
      Serial.println("MANUAL");
    }

    Serial.print("Pump status: ");

    if (pumpRunning) {
      Serial.println("ON");
    }

    else {
      Serial.println("OFF");
    }

    Serial.print("Watering sequence: ");

    if (wateringActive) {

      Serial.println("ACTIVE");

      Serial.print("Current pulse: ");
      Serial.print(pulseCount);
      Serial.print("/");
      Serial.println(totalPulses);
    }

    else {

      Serial.println("INACTIVE");
    }

    Serial.print("Automatic watering cycles: ");
    Serial.print(wateringCycles);
    Serial.print("/");
    Serial.println(maxWateringCycles);
  }

  else {

    Serial.println("Unknown command");
  }
}


// Receive BLE commands
void receiveCommands() {

  if (!Bluefruit.connected()) {

    command = "";
    discardCommand = false;

    return;
  }

  while (bleuart.available()) {

    char received = bleuart.read();

    if (received == '\n') {

      if (!discardCommand && command.length() > 0) {

        processCommand(command);
      }

      command = "";
      discardCommand = false;
    }

    else if (received != '\r' && !discardCommand) {

      if (command.length() < 64) {

        command += received;
      }

      else {

        command = "";
        discardCommand = true;
      }
    }
  }
}


// Setup
void setup() {

  Serial.begin(115200);

  // Initialize pump OFF
  nrf_gpio_pin_clear(PUMP_PIN);
  nrf_gpio_cfg_output(PUMP_PIN);

  // Initialize soil moisture sensor
  pinMode(SOIL_PIN, INPUT);
  analogReadResolution(12);

  // Initialize Bluetooth
  setupBluetooth();

  Serial.println("Plant controller initialized");
  Serial.println("Pump initialized: OFF");
  Serial.println("Operating mode: MANUAL");
  Serial.println("Pulse watering enabled");
}


// Main loop
void loop() {

  checkPump();

  receiveCommands();

  unsigned long currentMillis = millis();

  if (currentMillis - previousMillis >= interval) {

    previousMillis = currentMillis;

    readSoilMoisture();

    transmitData();

    checkAutomaticWatering();
  }
}