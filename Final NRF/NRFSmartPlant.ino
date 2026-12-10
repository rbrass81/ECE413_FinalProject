#include <Adafruit_TinyUSB.h>
#include <bluefruit.h>
#include <nrf_gpio.h>

// ==================================================
// PIN CONFIGURATION
// ==================================================

const uint8_t SOIL_PIN = A4;
const uint32_t PUMP_PIN = NRF_GPIO_PIN_MAP(0, 17);

BLEUart bleuart;
#ifndef POT_NODE_ID
#define POT_NODE_ID 1  // 1 for soil-01; 2 for soil-02.
#endif
constexpr uint8_t NODE_ID = POT_NODE_ID;
static_assert(NODE_ID == 1 || NODE_ID == 2, "Select soil-01 or soil-02");
constexpr int SENSOR_POWER_ENABLE = 25;  // P0.13 on the Feather board profile.
char lastAck[9] = "00000000";

// ==================================================
// SOIL MOISTURE CONFIGURATION
// ==================================================

int soilMoisture = 0;
float moisturePercent = 0;

const int WET_SOIL = NODE_ID == 1 ? 0 : 1500;  // Replace first 0 with soil-01 wet ADC.
const int DRY_SOIL = NODE_ID == 1 ? 0 : 2200;  // Replace first 0 with soil-01 dry ADC.
uint8_t moistureThreshold = 43;  // 43% corresponds to about 1900 ADC.
const int SENSOR_REMOVED = 2800;

unsigned long previousMillis = 0;
const unsigned long interval = 2000;

// ==================================================
// PUMP CONFIGURATION
// ==================================================

const unsigned long pulseOnTime = 500;
const unsigned long manualPulseOnTime = 1000;
const unsigned long pulseOffTime = 2000;
const int totalPulses = 4;

bool pumpRunning = false;
bool wateringActive = false;
bool manualWatering = false;

int pulseCount = 0;

unsigned long pulseStartMillis = 0;
unsigned long remainingPulseTime = pulseOnTime;

// ==================================================
// PAUSED WATERING CONFIGURATION
// ==================================================

bool wateringPaused = false;
bool interruptedPulse = false;
bool waitingToResume = false;

unsigned long reconnectMillis = 0;

const unsigned long reconnectDelay = 2000;

// ==================================================
// AUTOMATIC WATERING CONFIGURATION
// ==================================================

bool automaticMode = false;
bool automaticPaused = false;
bool hasWatered = false;

unsigned long lastWateringMillis = 0;
const unsigned long wateringCooldown = 60000;

int wateringCycles = 0;
const int maxWateringCycles = 3;

// 30-minute lockout

const unsigned long cycleResetTime = 1800000UL;

bool cycleLockout = false;
unsigned long lockoutStartMillis = 0;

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

volatile bool disconnectPending = false;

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

  disconnectPending = true;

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

  Bluefruit.setName(NODE_ID == 1 ? "T04-POT-1" : "T04-POT-2");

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
// READ SOIL MOISTURE
// ==================================================

void readSoilMoisture() {

  soilMoisture = analogRead(SOIL_PIN);

  const int span = DRY_SOIL - WET_SOIL;
  moisturePercent = abs(span) >= 100
    ? 100.0f * (DRY_SOIL - soilMoisture) / span
    : 0.0f;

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

bool sensorValid() {
  const int span = abs(DRY_SOIL - WET_SOIL);
  if (span < 100 || soilMoisture <= 8 || soilMoisture >= 4087) return false;
  if (NODE_ID == 2) return soilMoisture < SENSOR_REMOVED;

  // Use soil-01's measured range, plus a margin for normal variation.
  return soilMoisture >= min(DRY_SOIL, WET_SOIL) - span / 4 &&
         soilMoisture <= max(DRY_SOIL, WET_SOIL) + span / 4;
}

void transmitData() {
  if (!Bluefruit.connected() || !bleuart.notifyEnabled()) return;

  // SmartPlant expects a complete snapshot in one Nordic UART notification.
  const uint8_t packetMoisture = sensorValid() ? uint8_t(moisturePercent + 0.5f) : 0;
  uint8_t packet[17] = {
    1, NODE_ID, uint8_t(soilMoisture), uint8_t(soilMoisture >> 8),
    packetMoisture, uint8_t(automaticMode), uint8_t(pumpRunning),
    moistureThreshold, uint8_t(sensorValid())
  };
  memcpy(packet + 9, lastAck, 8);
  bleuart.write(packet, sizeof(packet));
}

// ==================================================
// START 30-MINUTE LOCKOUT
// ==================================================

void startCycleLockout() {

  if (cycleLockout) {
    return;
  }

  cycleLockout = true;
  lockoutStartMillis = millis();

  printTimestamp();

  Serial.println("Maximum automatic watering cycles reached");
  Serial.println("Starting 30-minute watering lockout");
  Serial.println("Automatic mode remains enabled");
}

// ==================================================
// CHECK 30-MINUTE LOCKOUT
// ==================================================

void checkCycleLockout() {

  if (!cycleLockout) {
    return;
  }

  if (millis() - lockoutStartMillis >= cycleResetTime) {

    cycleLockout = false;
    wateringCycles = 0;

    printTimestamp();

    Serial.println("30-minute lockout completed");
    Serial.println("Automatic watering cycle counter reset");
    Serial.println("Watering cycles: 0/3");
  }
}

// ==================================================
// FINISH WATERING SEQUENCE
// ==================================================

void finishWatering(bool completed) {

  bool wasAutomatic = wateringActive && !manualWatering;

  nrf_gpio_pin_clear(PUMP_PIN);

  if (pumpRunning) {

    lastPumpOff = millis();
    pumpHasStopped = true;
  }

  if (wateringActive) {

    lastWateringMillis = millis();
    hasWatered = true;

    printTimestamp();

    if (completed) {

      Serial.println("Watering sequence completed");

    } else {

      Serial.println("Watering sequence canceled");
    }
  }

  pumpRunning = false;
  wateringActive = false;
  manualWatering = false;

  wateringPaused = false;
  waitingToResume = false;
  interruptedPulse = false;

  pulseCount = 0;
  remainingPulseTime = pulseOnTime;

  if (wasAutomatic &&
      wateringCycles >= maxWateringCycles) {

    startCycleLockout();
  }
}

// ==================================================
// STOP WATERING SEQUENCE
// ==================================================

void stopPump() {

  finishWatering(false);
}

// ==================================================
// START NEW MOTOR PULSE
// ==================================================

void startPulse() {

  if (!manualWatering &&
      (!Bluefruit.connected() || disconnectPending)) {

    return;
  }

  remainingPulseTime = manualWatering ? manualPulseOnTime : pulseOnTime;

  pulseCount++;

  nrf_gpio_pin_set(PUMP_PIN);

  pumpRunning = true;

  pulseStartMillis = millis();

  lastPumpOn = pulseStartMillis;
  pumpHasStarted = true;

  printTimestamp();

  Serial.print("Pump ON - Pulse ");
  Serial.print(pulseCount);
  Serial.print("/");
  Serial.println(totalPulses);
}

// ==================================================
// RESUME INTERRUPTED MOTOR PULSE
// ==================================================

void resumePulse() {

  if (!Bluefruit.connected() || disconnectPending) {
    return;
  }

  // Do not increment pulseCount because this
  // is the remainder of an existing pulse.

  nrf_gpio_pin_set(PUMP_PIN);

  pumpRunning = true;

  pulseStartMillis = millis();

  lastPumpOn = pulseStartMillis;
  pumpHasStarted = true;

  interruptedPulse = false;

  printTimestamp();

  Serial.print("Resuming pulse ");
  Serial.print(pulseCount);
  Serial.print("/");
  Serial.println(totalPulses);

  Serial.print("Remaining ON time: ");
  Serial.print(remainingPulseTime);
  Serial.println(" ms");
}

// ==================================================
// START WATERING SEQUENCE
// ==================================================

void startPump(bool isManual) {

  if (wateringActive) {

    Serial.println("Watering already active");
    return;
  }

  if (!Bluefruit.connected() || disconnectPending) {

    Serial.println("Cannot start: BLE disconnected");
    return;
  }

  wateringActive = true;
  manualWatering = isManual;

  wateringPaused = false;
  waitingToResume = false;
  interruptedPulse = false;

  pulseCount = 0;
  remainingPulseTime = pulseOnTime;

  // If the connection drops before the first
  // pulse starts, this allows a later retry.

  pulseStartMillis = millis() - pulseOffTime;

  printTimestamp();

  if (manualWatering) {

    Serial.println("Starting MANUAL watering sequence");

  } else {

    Serial.println("Starting AUTOMATIC watering sequence");
  }

  startPulse();
}

// ==================================================
// PAUSE AUTOMATIC WATERING
// ==================================================

void pauseAutomaticWatering() {

  if (!wateringActive || manualWatering) {
    return;
  }

  waitingToResume = false;

  if (wateringPaused) {
    return;
  }

  unsigned long currentMillis = millis();

  // Save the remaining ON time if the motor
  // was running when Bluetooth disconnected.

  if (pumpRunning) {

    nrf_gpio_pin_clear(PUMP_PIN);

    unsigned long elapsed =
      currentMillis - pulseStartMillis;

    pumpRunning = false;

    lastPumpOff = currentMillis;
    pumpHasStopped = true;

    if (elapsed >= remainingPulseTime) {

      remainingPulseTime = 0;
      interruptedPulse = false;

      // The pulse already completed.

      if (pulseCount >= totalPulses) {

        finishWatering(true);
        return;
      }

    } else {

      remainingPulseTime -= elapsed;

      interruptedPulse = true;
    }
  }

  wateringPaused = true;

  printTimestamp();

  Serial.println("Automatic watering sequence PAUSED");
  Serial.println("Motor OFF");
  Serial.println("Watering progress saved");

  Serial.print("Current pulse: ");
  Serial.print(pulseCount);
  Serial.print("/");
  Serial.println(totalPulses);

  if (interruptedPulse) {

    Serial.print("Remaining pulse time: ");
    Serial.print(remainingPulseTime);
    Serial.println(" ms");
  }
}

// ==================================================
// CHECK BLUETOOTH WATERING BEHAVIOR
// ==================================================

void checkBluetoothWatering() {

  bool disconnectedEvent = disconnectPending;

  if (disconnectedEvent) {

    disconnectPending = false;

    command = "";
    discardCommand = false;
  }

  if (disconnectedEvent || !Bluefruit.connected()) {

    // Manual watering is unaffected.

    if (wateringActive && !manualWatering) {

      pauseAutomaticWatering();
    }

    if (automaticMode && !automaticPaused) {

      automaticPaused = true;

      printTimestamp();

      Serial.println("Automatic mode PAUSED");
      Serial.println("Automatic mode remains enabled");
    }

    waitingToResume = false;

    return;
  }

  // Bluetooth has reconnected.

  if (automaticMode && automaticPaused) {

    automaticPaused = false;

    printTimestamp();

    Serial.println("Automatic mode RESUMED");
  }

  // If a watering sequence was interrupted,
  // wait two seconds before restarting the motor.

  if (wateringActive &&
      wateringPaused &&
      !manualWatering &&
      !waitingToResume) {

    waitingToResume = true;
    reconnectMillis = millis();

    printTimestamp();

    Serial.println("Bluetooth reconnected");
    Serial.println("Waiting 2 seconds before resuming pump");
  }
}

// ==================================================
// CHECK PAUSED WATERING SEQUENCE
// ==================================================

void checkPausedWatering() {

  if (!wateringPaused || !waitingToResume) {
    return;
  }

  if (!Bluefruit.connected() || disconnectPending) {

    waitingToResume = false;

    return;
  }

  if (millis() - reconnectMillis < reconnectDelay) {
    return;
  }

  // Check sensor before restarting the motor.

  readSoilMoisture();

  if (!sensorValid()) {

    stopPump();

    automaticMode = false;
    automaticPaused = false;

    Serial.println("WARNING: Sensor possibly removed");
    Serial.println("Automatic watering disabled");

    return;
  }

  // Do not resume if another disconnect
  // occurred during the sensor reading.

  if (!Bluefruit.connected() || disconnectPending) {

    waitingToResume = false;

    return;
  }

  wateringPaused = false;
  waitingToResume = false;

  printTimestamp();

  Serial.println("Resuming unfinished watering sequence");

  if (interruptedPulse) {

    // Finish only the remaining ON time.

    resumePulse();

    // If a disconnect prevented the restart,
    // preserve the interrupted pulse.

    if (!pumpRunning) {
      wateringPaused = true;
    }

  } else {

    // Previous pulse finished, so start
    // the next pulse in the sequence.

    pulseStartMillis = millis() - pulseOffTime;

    startPulse();

    if (!pumpRunning) {
      wateringPaused = true;
    }
  }
}

// ==================================================
// CHECK PUMP STATE
// ==================================================

void checkPump() {

  checkBluetoothWatering();

  if (!wateringActive) {
    return;
  }

  // Handle paused automatic watering.

  if (wateringPaused) {

    checkPausedWatering();

    return;
  }

  unsigned long currentMillis = millis();

  // ----------------------------------------------
  // MOTOR CURRENTLY ON
  // ----------------------------------------------

  if (pumpRunning) {

    if (currentMillis - pulseStartMillis >=
        remainingPulseTime) {

      nrf_gpio_pin_clear(PUMP_PIN);

      pumpRunning = false;
      interruptedPulse = false;

      remainingPulseTime = 0;

      pulseStartMillis = millis();

      lastPumpOff = pulseStartMillis;
      pumpHasStopped = true;

      printTimestamp();

      Serial.print("Pump OFF - Pulse ");
      Serial.print(pulseCount);
      Serial.println(" completed");

      if (pulseCount >= totalPulses) {

        finishWatering(true);

        return;
      }

      Serial.println("Waiting between pulses");
    }
  }

  // ----------------------------------------------
  // MOTOR CURRENTLY OFF BETWEEN PULSES
  // ----------------------------------------------

  else {

    if (currentMillis - pulseStartMillis >=
        pulseOffTime) {

      if (!manualWatering &&
          (!Bluefruit.connected() || disconnectPending)) {

        checkBluetoothWatering();

        return;
      }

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

  // Sensor removal protection remains active
  // even when Bluetooth is disconnected.

  if (!sensorValid()) {

    if (!manualWatering) {
      stopPump();
    }

    automaticMode = false;
    automaticPaused = false;

    Serial.println("WARNING: Sensor possibly removed");
    Serial.println("Automatic watering disabled");

    return;
  }

  checkCycleLockout();

  if (cycleLockout) {
    return;
  }

  if (!Bluefruit.connected() ||
      automaticPaused ||
      disconnectPending) {

    return;
  }

  // A paused watering sequence is still active.
  // Do not start a new watering cycle.

  if (wateringActive) {
    return;
  }

  // Enforce 60-second cooldown between cycles.

  if (hasWatered &&
      millis() - lastWateringMillis < wateringCooldown) {

    return;
  }

  // Reset consecutive cycles if soil is moist.

  if (moisturePercent > moistureThreshold) {

    if (wateringCycles > 0) {

      wateringCycles = 0;

      printTimestamp();

      Serial.println("Soil sufficiently moist");
      Serial.println("Watering cycle counter reset");
    }

    return;
  }

  if (wateringCycles >= maxWateringCycles) {

    startCycleLockout();

    return;
  }

  // Start a new automatic watering cycle.

  if (moisturePercent <= moistureThreshold) {

    Serial.println("Dry soil detected");
    Serial.println("Automatic watering started");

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

    readSoilMoisture();
    if (sensorValid()) {
      automaticMode = false;
      automaticPaused = false;
      startPump(true);
    }
  }

  // ----------------------------------------------
  // STOP WATERING
  // ----------------------------------------------

  else if (cmd == "STOP") {

    stopPump();

    automaticMode = false;
    automaticPaused = false;

    Serial.println("Watering stopped");
    Serial.println("Automatic mode disabled");
  }

  // ----------------------------------------------
  // ENABLE AUTOMATIC MODE
  // ----------------------------------------------

  else if (cmd == "AUTO") {

    if (automaticMode) {

      Serial.println("Automatic mode already enabled");

      return;
    }

    stopPump();

    readSoilMoisture();

    if (!sensorValid()) {

      automaticMode = false;
      automaticPaused = false;

      Serial.println("Cannot enable automatic mode");
      Serial.println("Check soil moisture sensor");

      return;
    }

    automaticMode = true;
    automaticPaused = false;

    checkCycleLockout();

    Serial.println("Automatic mode enabled");

    if (cycleLockout) {

      Serial.println("30-minute lockout remains active");
    }
  }

  // ----------------------------------------------
  // ENABLE MANUAL MODE
  // ----------------------------------------------

  else if (cmd == "MANUAL") {

    automaticMode = false;
    automaticPaused = false;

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

    if (automaticMode) {

      if (automaticPaused) {

        Serial.println("AUTO (BLE PAUSED)");

      } else if (cycleLockout) {

        Serial.println("AUTO (30-MINUTE LOCKOUT)");

      } else if (wateringPaused) {

        Serial.println("AUTO (WAITING TO RESUME)");

      } else {

        Serial.println("AUTO (ACTIVE)");
      }

    } else {

      Serial.println("MANUAL");
    }

    Serial.print("Pump status: ");
    Serial.println(pumpRunning ? "ON" : "OFF");

    Serial.print("Watering sequence: ");

    if (wateringActive) {

      if (wateringPaused) {

        Serial.println("PAUSED");

      } else {

        Serial.println("ACTIVE");
      }

      Serial.print("Watering type: ");
      Serial.println(
        manualWatering ? "MANUAL" : "AUTOMATIC"
      );

      Serial.print("Current pulse: ");
      Serial.print(pulseCount);
      Serial.print("/");
      Serial.println(totalPulses);

      if (interruptedPulse) {

        Serial.print("Remaining pulse time: ");
        Serial.print(remainingPulseTime);
        Serial.println(" ms");
      }

    } else {

      Serial.println("INACTIVE");
    }

    Serial.print("Automatic watering cycles: ");
    Serial.print(wateringCycles);
    Serial.print("/");
    Serial.println(maxWateringCycles);

    // --------------------------------------------
    // REMAINING COOLDOWN
    // --------------------------------------------

    unsigned long elapsed = millis() - lastWateringMillis;

    if (wateringActive) {

      Serial.println("Cooldown begins after watering ends");

    } else if (hasWatered &&
               elapsed < wateringCooldown) {

      unsigned long remaining =
        wateringCooldown - elapsed;

      Serial.print("Cooldown remaining: ");
      Serial.print((remaining + 999) / 1000);
      Serial.println(" seconds");

    } else {

      Serial.println("Cooldown remaining: 0 seconds");
    }

    // --------------------------------------------
    // REMAINING LOCKOUT
    // --------------------------------------------

    if (cycleLockout) {

      unsigned long lockoutElapsed =
        millis() - lockoutStartMillis;

      unsigned long remaining = 0;

      if (lockoutElapsed < cycleResetTime) {

        remaining = cycleResetTime - lockoutElapsed;
      }

      unsigned long remainingSeconds =
        (remaining + 999) / 1000;

      Serial.print("Lockout remaining: ");
      Serial.print(remainingSeconds / 60);
      Serial.print(" minutes, ");
      Serial.print(remainingSeconds % 60);
      Serial.println(" seconds");

    } else {

      Serial.println("30-minute lockout: INACTIVE");
    }
  }

  else {

    Serial.println("Unknown command");
  }
}

// ==================================================
// RECEIVE BLUETOOTH COMMANDS
// ==================================================

void handleGatewayCommand(const String &frame) {
  // Node number, operation, two decimal digits, eight acknowledgement digits.
  if (frame.length() != 12 || frame[0] != '0' + NODE_ID ||
      !isDigit(frame[2]) || !isDigit(frame[3])) return;

  for (int index = 4; index < 12; ++index) {
    if (!isxdigit(frame[index])) return;
  }
  const char *ack = frame.c_str() + 4;
  if (strcmp(ack, lastAck) == 0) {
    transmitData();
    return;
  }

  const int value = (frame[2] - '0') * 10 + frame[3] - '0';
  switch (frame[1]) {
    case 'A':
      processCommand("AUTO");
      if (!automaticMode) return;
      break;
    case 'F':
      processCommand("STOP");
      break;
    case 'N':
      if (wateringActive) return;
      processCommand("WATER");
      if (!wateringActive) return;
      break;
    case 'T':
      if (value < 5 || value > 90) return;
      moistureThreshold = value;
      break;
    default:
      return;
  }
  memcpy(lastAck, ack, 8);
  transmitData();
}

void receiveCommands() {

  if (!Bluefruit.connected() || disconnectPending) {

    command = "";
    discardCommand = false;

    return;
  }

  while (bleuart.available()) {

    if (!Bluefruit.connected() || disconnectPending) {
      break;
    }

    char received = bleuart.read();

    if (received == '\n') {

      if (!discardCommand && command.length() > 0) {

        if (command[0] == '0' + NODE_ID) handleGatewayCommand(command);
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

  nrf_gpio_pin_clear(PUMP_PIN);
  nrf_gpio_cfg_output(PUMP_PIN);

  pinMode(SENSOR_POWER_ENABLE, OUTPUT);
  digitalWrite(SENSOR_POWER_ENABLE, HIGH);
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
    "Automatic watering pauses during BLE disconnect"
  );

  Serial.println(
    "Interrupted automatic pulses resume after reconnect"
  );

  Serial.print("Automatic pulse ON time: ");
  Serial.println(pulseOnTime);
  Serial.print("Manual pulse ON time: ");
  Serial.println(manualPulseOnTime);

  Serial.print("Pulse OFF time: ");
  Serial.println(pulseOffTime);

  Serial.print("Total pulses: ");
  Serial.println(totalPulses);

  Serial.print("Reconnect delay: ");
  Serial.println(reconnectDelay);

  Serial.print("Automatic watering cooldown: ");
  Serial.print(wateringCooldown / 1000);
  Serial.println(" seconds");

  Serial.print("Maximum consecutive cycles: ");
  Serial.println(maxWateringCycles);

  Serial.print("Cycle reset time: ");
  Serial.print(cycleResetTime / 60000);
  Serial.println(" minutes");
}

// ==================================================
// MAIN LOOP
// ==================================================

void loop() {

  checkPump();

  checkCycleLockout();

  receiveCommands();

  checkPump();

  unsigned long currentMillis = millis();

  if (currentMillis - previousMillis >= interval) {

    previousMillis = currentMillis;

    readSoilMoisture();
    if (wateringActive && !sensorValid()) stopPump();

    checkPump();

    checkAutomaticWatering();

    transmitData();

    checkPump();
  }
}
