#include <Adafruit_TinyUSB.h>
#include <bluefruit.h>
#include <nrf_gpio.h>

// Pin definitions
const uint8_t SOIL_PIN = A4;  // P0.02, pad 002
const uint32_t PUMP_PIN = NRF_GPIO_PIN_MAP(0, 17);

// Bluetooth UART service
BLEUart bleuart;

// Soil moisture variables
int soilMoisture = 0;

// Timing variables
unsigned long previousMillis = 0;
const unsigned long interval = 2000;

// Water pump variables
bool pumpRunning = false;
unsigned long pumpStartMillis = 0;
const unsigned long maxPumpTime = 2000;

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

// Read soil moisture sensor
void readSoilMoisture() {
  soilMoisture = analogRead(SOIL_PIN);

  Serial.print("Soil moisture: ");
  Serial.println(soilMoisture);
}

// Transmit soil moisture to ESP32
void transmitData() {
  Serial.print("Connected: ");
  Serial.println(Bluefruit.connected());

  Serial.print("Notifications enabled: ");
  Serial.println(bleuart.notifyEnabled());

  if (Bluefruit.connected() && bleuart.notifyEnabled()) {
    String packet = String(soilMoisture);

    size_t bytesSent = bleuart.write(
      (const uint8_t *)packet.c_str(),
      packet.length()
    );

    Serial.print("Bytes sent: ");
    Serial.println(bytesSent);
  }
}

// Turn on water pump
void startPump() {
  if (!pumpRunning) {
    nrf_gpio_pin_set(PUMP_PIN);

    pumpRunning = true;
    pumpStartMillis = millis();

    Serial.println("Pump ON");
  }
}

// Turn off water pump
void stopPump() {
  nrf_gpio_pin_clear(PUMP_PIN);

  pumpRunning = false;

  Serial.println("Pump OFF");
}

// Check maximum pump runtime
void checkPump() {
  if (pumpRunning) {

    // Stop pump if Bluetooth disconnects
    if (!Bluefruit.connected()) {
      stopPump();

      Serial.println("Pump stopped: BLE disconnected");
      return;
    }

    // Stop pump after maximum runtime
    if (millis() - pumpStartMillis >= maxPumpTime) {
      stopPump();

      Serial.println("Maximum pump runtime reached");
    }
  }
}

// Process commands received from ESP32
void processCommand(String cmd) {
  cmd.trim();

  Serial.print("Received command: ");
  Serial.println(cmd);

  if (cmd == "WATER") {
    Serial.println("Watering requested");

    startPump();
  }
  else if (cmd == "STOP") {
    Serial.println("Stop watering requested");

    stopPump();
  }
  else if (cmd == "AUTO") {
    Serial.println("Automatic mode requested");
    Serial.println("Automatic watering not implemented yet");

    stopPump();
  }
  else if (cmd == "MANUAL") {
    Serial.println("Manual mode requested");

    stopPump();
  }
  else if (cmd == "STATUS") {
    readSoilMoisture();
    transmitData();

    Serial.print("Pump status: ");

    if (pumpRunning) {
      Serial.println("ON");
    }
    else {
      Serial.println("OFF");
    }
  }
  else {
    Serial.println("Unknown command");
  }
}

// Receive Bluetooth commands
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

// Initialization
void setup() {
  Serial.begin(115200);

  // Configure pump GPIO and initialize it OFF
  nrf_gpio_pin_clear(PUMP_PIN);
  nrf_gpio_cfg_output(PUMP_PIN);

  // Configure soil moisture sensor
  pinMode(SOIL_PIN, INPUT);
  analogReadResolution(12);

  setupBluetooth();

  Serial.println("Plant controller initialized");
  Serial.println("Pump initialized: OFF");
}

// Main loop
void loop() {
  unsigned long currentMillis = millis();

  // Check pump runtime and Bluetooth connection
  checkPump();

  // Continuously listen for commands from ESP32
  receiveCommands();

  // Read and transmit soil moisture every 2 seconds
  if (currentMillis - previousMillis >= interval) {
    previousMillis = currentMillis;

    readSoilMoisture();
    transmitData();
  }
}