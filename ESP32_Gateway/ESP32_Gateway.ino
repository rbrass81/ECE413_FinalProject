#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEScan.h>
#include <stdio.h>
#include <string.h>

const BLEUUID SERVICE_UUID(
  "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
);

const BLEUUID TX_UUID(
  "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"
);

const char *EXPECTED_NODE_NAME = "PlantController";

BLEClient *client = nullptr;

void onReading(BLERemoteCharacteristic *characteristic,
               uint8_t *data,
               size_t length,
               bool isNotify) {

  Serial.println("Notification received!");

  char packet[32];

  if (length == 0 || length >= sizeof(packet))
    return;

  memcpy(packet, data, length);
  packet[length] = '\0';

  int soilMoisture;

  if (sscanf(packet, "%d", &soilMoisture) != 1) {
    Serial.print("Unexpected BLE data: ");
    Serial.println(packet);
    return;
  }

  Serial.print("Soil moisture: ");
  Serial.println(soilMoisture);
}

bool connectToNode(BLEAdvertisedDevice &node) {

  if (client == nullptr)
    client = BLEDevice::createClient();

  if (client == nullptr || !client->connect(&node)) {
    Serial.println("BLE connection failed; scanning again.");
    return false;
  }

  BLERemoteService *service =
    client->getService(SERVICE_UUID);

  if (service == nullptr) {
    Serial.println("BLE UART service not found.");
    client->disconnect();
    return false;
  }

  Serial.println("BLE UART service found.");

  BLERemoteCharacteristic *tx =
    service->getCharacteristic(TX_UUID);

  if (tx == nullptr) {
    Serial.println("TX characteristic not found.");
    client->disconnect();
    return false;
  }

  // BLE diagnostic information

  Serial.println("\n--- TX Diagnostics ---");

  Serial.print("TX UUID: ");
  Serial.println(tx->getUUID().toString().c_str());

  Serial.print("TX Handle: ");
  Serial.println(tx->getHandle());

  Serial.print("Can notify: ");
  Serial.println(tx->canNotify());

  Serial.print("Can indicate: ");
  Serial.println(tx->canIndicate());

  Serial.print("Can read: ");
  Serial.println(tx->canRead());

  if (!tx->canNotify()) {
    Serial.println("TX does not support notifications.");
    client->disconnect();
    return false;
  }

  Serial.print("Number of descriptors: ");
  Serial.println(tx->getDescriptors()->size());

  Serial.println("Registering for notifications...");

  tx->registerForNotify(onReading);

  Serial.println("Notification registration finished.");

  Serial.println("----------------------");

  Serial.println(
    "Connected to the nRF52840; waiting for readings."
  );

  return true;
}

void setup() {

  Serial.begin(115200);

  BLEDevice::init("ESP32-S3-receiver");

  BLEDevice::getScan()->setActiveScan(true);

  Serial.println("ESP32-S3 BLE receiver started.");
}

void loop() {

  if (client != nullptr && client->isConnected()) {
    delay(200);
    return;
  }

  Serial.println("Scanning for the nRF52840...");

  BLEScan *scan = BLEDevice::getScan();

  BLEScanResults *results = scan->start(5, false);

  if (results == nullptr) {
    Serial.println("BLE scan failed; retrying.");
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

      Serial.println("Found the nRF52840 BLE UART service.");

      connected = connectToNode(node);

      break;
    }
  }

  scan->clearResults();

  if (!connected)
    delay(1000);
}