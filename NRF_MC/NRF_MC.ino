
#include <Adafruit_TinyUSB.h>
#include <bluefruit.h>
#include <nrf_gpio.h>

// ==================================================
// PIN CONFIGURATION
// ==================================================

const uint8_t SOIL_PIN = A4;
const uint32_t PUMP_PIN = NRF_GPIO_PIN_MAP(0, 17);

BLEUart bleuart;

// ==================================================
// SOIL MOISTURE CONFIGURATION
// ==================================================

int soilMoisture = 0;
float moisturePercent = 0;

const int WET_SOIL = 1500;
const int DRY_SOIL = 2200;
const int WATER_THRESHOLD = 1900;
const int SENSOR_REMOVED = 2800;

unsigned long previousMillis = 0;
const unsigned long interval = 2000;

// ==================================================
// PUMP CONFIGURATION
// ==================================================

const unsigned long pulseOnTime = 500;
const unsigned long pulseOffTime = 2000;
const int totalPulses = 4;

bool pumpRunning = false;
bool wateringActive = false;

// Tracks how the watering sequence was started
bool manualWatering = false;

int pulseCount = 0;
unsigned long pulseStartMillis = 0;

// ==================================================
// AUTOMATIC WATERING CONFIGURATION
// ==================================================

bool automaticMode = false;
bool hasWatered = false;

unsigned long lastWateringMillis = 0;
const unsigned long wateringCooldown = 60000;

int wateringCycles = 0;
const int maxWateringCycles = 3;

// ==================================================
// COMMAND CONFIGURATION
// ==================================================

String command = "";
bool discardCommand = false;

// ==================================================
// BLE DIAGNOSTICS
// ==================================================

unsigned long lastPumpOn = 0;
unsigned long lastPumpOff = 0;

bool pumpHasStarted = false;
bool pumpHasStopped = false;

void printTimestamp() {
  Serial.print("[");
  Serial.print(millis());
  Serial.print(" ms] ");
}

// ==================================================
// BLUETOOTH CALLBACKS
// ==================================================

void connectCallback(uint16_t conn_handle) {
  Serial.println();

  printTimestamp();
  Serial.println("=== BLE CONNECTED ===");

  Serial.print("Connection handle: ");
  Serial.println(conn_handle);

  Serial.println();
}

void disconnectCallback(uint16_t conn_handle,
                        uint8_t reason) {

  unsigned long disconnectTime = millis();

  Serial.println();
  Serial.println("================================");

  printTimestamp();
  Serial.println("!!! BLE DISCONNECTED !!!");

  Serial.print("Connection handle: ");
  Serial.println(conn_handle);

  Serial.print("Disconnection reason: 0x");

  if (reason < 16) {
    Serial.print("0");
  }

  Serial.println(reason, HEX);

  switch (reason) {
    case 0x08:
      Serial.println("Connection supervision timeout");
      break;

    case 0x13:
      Serial.println("Remote user terminated connection");
      break;

    case 0x14:
      Serial.println("Remote device low resources");
      break;

    case 0x15:
      Serial.println("Remote device power off");
      break;

    case 0x16:
      Serial.println("Local host terminated connection");
      break;

    case 0x22:
      Serial.println("Link layer response timeout");
      break;

    case 0x3E:
      Serial.println("Connection failed to establish");
      break;

    default:
      Serial.println("Other BLE disconnection reason");
      break;
  }

  if (pumpHasStarted) {
    Serial.print("Time since last pump ON: ");
    Serial.print(disconnectTime - lastPumpOn);
    Serial.println(" ms");
  }

  if (pumpHasStopped) {
    Serial.print("Time since last pump OFF: ");
    Serial.print(disconnectTime - lastPumpOff);
    Serial.println(" ms");
  }

  Serial.print("Pump state: ");
  Serial.println(pumpRunning ? "ON" : "OFF");

  Serial.print("Watering sequence: ");
  Serial.println(wateringActive ? "ACTIVE" : "INACTIVE");

  if (wateringActive) {
    Serial.print("Watering type: ");
    Serial.println(manualWatering ? "MANUAL" : "AUTOMATIC");

    Serial.print("Current pulse: ");
    Serial.print(pulseCount);
    Serial.print("/");
    Serial.println(totalPulses);
  }

  Serial.println("================================");
  Serial.println();
}

// ==================================================
// BLUETOOTH SETUP
// ==================================================

void setupBluetooth() {

  Bluefruit.begin();

  Bluefruit.setName("PlantController");

  Bluefruit.Periph.setConnectCallback(connectCallback);
  Bluefruit.Periph.setDisconnectCallback(disconnectCallback);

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

// ==================================================
// SOIL MOISTURE READING
// ==================================================

void readSoilMoisture() {

  soilMoisture = analogRead(SOIL_PIN);

  moisturePercent =
    (float)(DRY_SOIL - soilMoisture) /
    (DRY_SOIL - WET_SOIL) * 100.0;

  moisturePercent = constrain(
    moisturePercent, 0.0, 100.0
  );

  printTimestamp();

  Serial.print("Soil moisture: ");
  Serial.println(soilMoisture);

  Serial.print("Moisture percentage: ");
  Serial.print(moisturePercent);
  Serial.println("%");
}

// ==================================================
// TRANSMIT SOIL MOISTURE
// ==================================================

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

// ==================================================
// START INDIVIDUAL PUMP PULSE
// ==================================================

void startPulse() {

  nrf_gpio_pin_set(PUMP_PIN);

  pumpRunning = true;

  pulseStartMillis = millis();

  lastPumpOn = pulseStartMillis;
  pumpHasStarted = true;

  pulseCount++;

  printTimestamp();

  Serial.print("Pump ON - Pulse ");
  Serial.print(pulseCount);
  Serial.print("/");
  Serial.println(totalPulses);
}

// ==================================================
// START WATERING SEQUENCE
// ==================================================

void startPump(bool isManual) {

  // Do not start another sequence while one is active
  if (wateringActive) {
    Serial.println("Watering already active");
    return;
  }

  // A connection is required to start a new sequence
  if (!Bluefruit.connected()) {
    Serial.println("Cannot start: BLE disconnected");
    return;
  }

  wateringActive = true;

  // Remember what initiated this watering sequence
  manualWatering = isManual;

  pulseCount = 0;

  printTimestamp();

  if (manualWatering) {
    Serial.println("Starting MANUAL watering sequence");
  } else {
    Serial.println("Starting AUTOMATIC watering sequence");
  }

  startPulse();
}

// ==================================================
// STOP WATERING SEQUENCE
// ==================================================

void stopPump() {

  nrf_gpio_pin_clear(PUMP_PIN);

  if (pumpRunning) {
    lastPumpOff = millis();
    pumpHasStopped = true;
  }

  if (wateringActive) {

    lastWateringMillis = millis();
    hasWatered = true;

    printTimestamp();
    Serial.println("Watering sequence stopped");
  }

  pumpRunning = false;
  wateringActive = false;
  manualWatering = false;

  pulseCount = 0;
}

// ==================================================
// CHECK PUMP STATE
// ==================================================

void checkPump() {

  // Handle Bluetooth disconnection
  if (!Bluefruit.connected()) {

    // Disable automatic watering
    if (automaticMode) {

      automaticMode = false;

      Serial.println(
        "Automatic mode disabled: BLE disconnected"
      );
    }

    // Stop an AUTOMATIC watering sequence
    if (wateringActive && !manualWatering) {

      stopPump();

      printTimestamp();

      Serial.println(
        "Automatic watering stopped: BLE disconnected"
      );
    }

    // Manual watering is allowed to continue.
    // Do not return here.
  }

  // Nothing to do if watering is inactive
  if (!wateringActive) {
    return;
  }

  unsigned long currentMillis = millis();

  // ----------------------------------------------
  // PUMP CURRENTLY ON
  // ----------------------------------------------

  if (pumpRunning) {

    if (currentMillis - pulseStartMillis >= pulseOnTime) {

      nrf_gpio_pin_clear(PUMP_PIN);

      pumpRunning = false;

      pulseStartMillis = millis();

      lastPumpOff = pulseStartMillis;
      pumpHasStopped = true;

      printTimestamp();

      Serial.print("Pump OFF - Pulse ");
      Serial.print(pulseCount);
      Serial.println(" completed");

      // All four pulses have finished
      if (pulseCount >= totalPulses) {

        wateringActive = false;
        manualWatering = false;

        lastWateringMillis = millis();
        hasWatered = true;

        printTimestamp();

        Serial.println("Watering sequence completed");

        return;
      }

      Serial.println("Waiting between pulses");
    }
  }

  // ----------------------------------------------
  // PUMP CURRENTLY OFF BETWEEN PULSES
  // ----------------------------------------------

  else {

    if (currentMillis - pulseStartMillis >= pulseOffTime) {

      startPulse();
    }
  }
}

// ==================================================
// AUTOMATIC WATERING
// ==================================================

void checkAutomaticWatering() {

  if (!automaticMode) {
    return;
  }

  if (!Bluefruit.connected()) {
    return;
  }

  // Check whether the sensor has been removed
  if (soilMoisture >= SENSOR_REMOVED) {

    // Do not interrupt an active manual sequence
    if (!manualWatering) {
      stopPump();
    }

    automaticMode = false;

    Serial.println("WARNING: Sensor possibly removed");
    Serial.println("Automatic watering disabled");

    return;
  }

  if (wateringActive) {
    return;
  }

  // Enforce cooldown between watering cycles
  if (hasWatered &&
      millis() - lastWateringMillis < wateringCooldown) {

    return;
  }

  // Prevent excessive automatic watering
  if (wateringCycles >= maxWateringCycles) {

    automaticMode = false;

    Serial.println("Maximum watering cycles reached");
    Serial.println("Automatic watering disabled");

    return;
  }

  // Check if the soil needs water
  if (soilMoisture >= WATER_THRESHOLD) {

    Serial.println("Dry soil detected");
    Serial.println("Automatic watering started");

    // FALSE = automatic watering
    startPump(false);

    if (wateringActive) {

      wateringCycles++;

      Serial.print("Watering cycle: ");
      Serial.print(wateringCycles);
      Serial.print("/");
      Serial.println(maxWateringCycles);
    }
  }
}

// ==================================================
// PROCESS RECEIVED COMMAND
// ==================================================

void processCommand(String cmd) {

  cmd.trim();
  cmd.toUpperCase();

  printTimestamp();

  Serial.print("Received command: ");
  Serial.println(cmd);

  // ----------------------------------------------
  // MANUAL WATERING
  // ----------------------------------------------

  if (cmd == "WATER") {

    Serial.println("Manual watering requested");

    // TRUE = manual watering
    startPump(true);
  }

  // ----------------------------------------------
  // STOP WATERING
  // ----------------------------------------------

  else if (cmd == "STOP") {

    stopPump();

    automaticMode = false;

    Serial.println("Watering stopped");
    Serial.println("Automatic mode disabled");
  }

  // ----------------------------------------------
  // ENABLE AUTOMATIC MODE
  // ----------------------------------------------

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

  // ----------------------------------------------
  // ENABLE MANUAL MODE
  // ----------------------------------------------

  else if (cmd == "MANUAL") {

    automaticMode = false;

    stopPump();

    Serial.println("Manual mode enabled");
  }

  // ----------------------------------------------
  // REPORT STATUS
  // ----------------------------------------------

  else if (cmd == "STATUS") {

    readSoilMoisture();

    transmitData();

    Serial.print("Operating mode: ");
    Serial.println(automaticMode ? "AUTO" : "MANUAL");

    Serial.print("Pump status: ");
    Serial.println(pumpRunning ? "ON" : "OFF");

    Serial.print("Watering sequence: ");

    if (wateringActive) {

      Serial.println("ACTIVE");

      Serial.print("Watering type: ");
      Serial.println(
        manualWatering ? "MANUAL" : "AUTOMATIC"
      );

      Serial.print("Current pulse: ");
      Serial.print(pulseCount);
      Serial.print("/");
      Serial.println(totalPulses);

    } else {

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

// ==================================================
// RECEIVE BLUETOOTH COMMANDS
// ==================================================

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

      } else {

        command = "";
        discardCommand = true;
      }
    }
  }
}

// ==================================================
// SETUP
// ==================================================

void setup() {

  Serial.begin(115200);

  // Initialize pump safely in the OFF state
  nrf_gpio_pin_clear(PUMP_PIN);
  nrf_gpio_cfg_output(PUMP_PIN);

  pinMode(SOIL_PIN, INPUT);

  analogReadResolution(12);

  setupBluetooth();

  Serial.println();
  Serial.println("Plant controller initialized");
  Serial.println("Pump initialized: OFF");
  Serial.println("Operating mode: MANUAL");
  Serial.println("Pulse watering enabled");

  Serial.println(
    "Manual watering continues during BLE disconnect"
  );

  Serial.println(
    "Automatic watering stops during BLE disconnect"
  );

  Serial.print("Pulse ON time: ");
  Serial.println(pulseOnTime);

  Serial.print("Pulse OFF time: ");
  Serial.println(pulseOffTime);

  Serial.print("Total pulses: ");
  Serial.println(totalPulses);
}

// ==================================================
// MAIN LOOP
// ==================================================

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
