#include <Arduino.h>
#include <WiFi.h>
#include <BLEDevice.h>
#include <BLEScan.h>
#include <stdio.h>
#include <string.h>

// ========================================
// Wi-Fi Configuration
// ========================================

const char* WIFI_SSID = "iPhone";
const char* WIFI_PASSWORD = "Fr!j@lito05";

bool wifiConnected = false;

unsigned long lastWiFiCheck = 0;
const unsigned long wifiCheckInterval = 30000;


// ========================================
// Bluetooth Configuration
// ========================================

const BLEUUID SERVICE_UUID(
  "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
);

const BLEUUID TX_UUID(
  "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"
);

const BLEUUID RX_UUID(
  "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
);

const char* EXPECTED_NODE_NAME = "PlantController";

BLEClient* client = nullptr;
BLERemoteCharacteristic* rx = nullptr;

bool previouslyConnected = false;

String command = "";

int soilMoisture = 0;


// ========================================
// Initialize Wi-Fi
// ========================================

void setupWiFi() {

  WiFi.persistent(false);

  WiFi.mode(WIFI_STA);

  WiFi.setAutoReconnect(true);

  Serial.print("Connecting to hotspot: ");
  Serial.println(WIFI_SSID);

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  lastWiFiCheck = millis();
}


// ========================================
// Check Wi-Fi Connection
// ========================================

void checkWiFi() {

  if (WiFi.status() == WL_CONNECTED) {

    if (!wifiConnected) {

      wifiConnected = true;

      Serial.println();
      Serial.println("==============================");
      Serial.println("Wi-Fi connected!");

      Serial.print("Network: ");
      Serial.println(WiFi.SSID());

      Serial.print("IP address: ");
      Serial.println(WiFi.localIP());

      Serial.print("Signal strength: ");
      Serial.print(WiFi.RSSI());
      Serial.println(" dBm");

      Serial.println("==============================");
      Serial.println();
    }

    return;
  }

  if (wifiConnected) {

    wifiConnected = false;

    Serial.println("Wi-Fi disconnected.");
  }

  unsigned long currentMillis = millis();

  if (currentMillis - lastWiFiCheck >= wifiCheckInterval) {

    lastWiFiCheck = currentMillis;

    Serial.print("Wi-Fi status: ");
    Serial.println(WiFi.status());

    Serial.println("Waiting for hotspot connection...");

    // Wi-Fi automatic reconnection is enabled.
    // Avoid interrupting ongoing connection attempts.
  }
}


// ========================================
// Receive Soil Moisture Data
// ========================================

void onReading(
  BLERemoteCharacteristic* characteristic,
  uint8_t* data,
  size_t length,
  bool isNotify
) {

  char packet[32];

  if (length == 0 || length >= sizeof(packet)) {

    return;
  }

  memcpy(packet, data, length);

  packet[length] = '\0';

  int receivedMoisture;

  if (sscanf(packet, "%d", &receivedMoisture) != 1) {

    Serial.print("Unexpected BLE data: ");
    Serial.println(packet);

    return;
  }

  soilMoisture = receivedMoisture;

  Serial.print("Soil moisture: ");
  Serial.println(soilMoisture);
}


// ========================================
// Send Command to nRF52840
// ========================================

void sendCommand(String cmd) {

  cmd.trim();
  cmd.toUpperCase();

  if (cmd.length() == 0) {

    return;
  }

  if (client == nullptr || !client->isConnected()) {

    Serial.println("nRF52840 not connected.");

    return;
  }

  if (rx == nullptr) {

    Serial.println("RX characteristic unavailable.");

    return;
  }

  String packet = cmd + "\n";

  // Prefer write WITHOUT response
  if (rx->canWriteNoResponse()) {

    rx->writeValue(
      (uint8_t*)packet.c_str(),
      packet.length(),
      false
    );
  }

  // Fall back to write WITH response
  else if (rx->canWrite()) {

    rx->writeValue(
      (uint8_t*)packet.c_str(),
      packet.length(),
      true
    );
  }

  else {

    Serial.println("RX characteristic is not writable.");

    return;
  }

  Serial.print("Sent command: ");
  Serial.println(cmd);
}


// ========================================
// Receive Serial Monitor Commands
// ========================================

void receiveSerialCommands() {

  while (Serial.available()) {

    char received = Serial.read();

    if (received == '\n') {

      sendCommand(command);

      command = "";
    }

    else if (received != '\r') {

      command += received;
    }
  }
}


// ========================================
// Connect to nRF52840
// ========================================

bool connectToNode(BLEAdvertisedDevice& node) {

  rx = nullptr;

  if (client == nullptr) {

    client = BLEDevice::createClient();
  }

  if (client == nullptr || !client->connect(&node)) {

    Serial.println("BLE connection failed.");

    return false;
  }

  BLERemoteService* service =
    client->getService(SERVICE_UUID);

  if (service == nullptr) {

    Serial.println("BLE UART service not found.");

    client->disconnect();

    return false;
  }

  Serial.println("BLE UART service found.");

  BLERemoteCharacteristic* tx =
    service->getCharacteristic(TX_UUID);

  if (tx == nullptr) {

    Serial.println("TX characteristic not found.");

    client->disconnect();

    return false;
  }

  if (!tx->canNotify()) {

    Serial.println("TX does not support notifications.");

    client->disconnect();

    return false;
  }

  // Discover descriptors before registering notifications
  Serial.print("Number of descriptors: ");
  Serial.println(tx->getDescriptors()->size());

  Serial.println("Registering for notifications...");

  tx->registerForNotify(onReading);

  Serial.println("Notification registration finished.");

  // Find command characteristic
  rx = service->getCharacteristic(RX_UUID);

  if (rx == nullptr) {

    Serial.println("RX characteristic not found.");
    Serial.println("Soil moisture reception still available.");
  }

  else {

    Serial.println("RX characteristic found.");
  }

  previouslyConnected = true;

  Serial.println();
  Serial.println("Connected to the nRF52840.");

  Serial.println("Available commands:");
  Serial.println("STATUS");
  Serial.println("WATER");
  Serial.println("STOP");
  Serial.println("AUTO");
  Serial.println("MANUAL");

  return true;
}


// ========================================
// Initialize Bluetooth
// ========================================

void setupBluetooth() {

  BLEDevice::init("ESP32-S3-receiver");

  BLEDevice::getScan()->setActiveScan(true);

  Serial.println("Bluetooth initialized.");
}


// ========================================
// Setup
// ========================================

void setup() {

  Serial.begin(115200);

  Serial.println();
  Serial.println("ESP32-S3 Plant Gateway Started");
  Serial.println("------------------------------");

  setupWiFi();

  setupBluetooth();
}


// ========================================
// Main Loop
// ========================================

void loop() {

  // Check Wi-Fi without waiting for a connection
  checkWiFi();

  // If Bluetooth is connected
  if (client != nullptr && client->isConnected()) {

    previouslyConnected = true;

    receiveSerialCommands();

    delay(20);

    return;
  }

  // Detect Bluetooth disconnection
  if (previouslyConnected) {

    Serial.println("Bluetooth disconnected.");

    previouslyConnected = false;
  }

  rx = nullptr;

  Serial.println("Scanning for the nRF52840...");

  BLEScan* scan = BLEDevice::getScan();

  BLEScanResults* results = scan->start(5, false);

  if (results == nullptr) {

    Serial.println("BLE scan failed.");

    delay(1000);

    return;
  }

  bool connected = false;

  for (int i = 0; i < results->getCount(); i++) {

    BLEAdvertisedDevice node = results->getDevice(i);

    if (node.haveServiceUUID() &&
        node.isAdvertisingService(SERVICE_UUID) &&
        node.haveName() &&
        node.getName() == EXPECTED_NODE_NAME) {

      Serial.println("Found the nRF52840.");

      connected = connectToNode(node);

      break;
    }
  }

  scan->clearResults();

  if (!connected) {

    delay(1000);
  }
}