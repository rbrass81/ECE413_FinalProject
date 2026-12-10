
#include <Arduino.h>
#include <WiFi.h>
#include <BLEDevice.h>
#include <BLEScan.h>
#include <mqtt_client.h>
#include <time.h>
#include <stdio.h>
#include <string.h>

#include "secrets.h"

// ==================================================
// WIFI CONFIGURATION
// ==================================================

bool wifiConnected = false;

unsigned long lastWiFiCheck = 0;
const unsigned long wifiCheckInterval = 30000;

// ==================================================
// AWS MQTT CONFIGURATION
// ==================================================

const char* DEVICE_ID = "soil-02";
const char* MQTT_CLIENT_ID = "pot-gateway";

const char* MQTT_STATE_TOPIC = "pot/soil-02/state";
const char* MQTT_COMMAND_TOPIC = "pot/soil-02/cmd";

esp_mqtt_client_handle_t mqtt = nullptr;

EventGroupHandle_t network;

constexpr int MQTT_READY = 1;

// ==================================================
// MQTT COMMAND QUEUE
// ==================================================

struct CloudCommand {

  char text[16];
  unsigned long received;
};

QueueHandle_t cloudCommands;

// ==================================================
// BLE CONFIGURATION
// ==================================================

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

// ==================================================
// JSON CONFIGURATION
// ==================================================

constexpr size_t JSON_CAPACITY = 220;

struct MoistureReport {

  char json[JSON_CAPACITY];
};

QueueHandle_t moistureReports;

char jsonBuffer[JSON_CAPACITY];

size_t jsonLength = 0;

bool collectingJson = false;

portMUX_TYPE jsonMux = portMUX_INITIALIZER_UNLOCKED;

String command = "";

// ==================================================
// RESET JSON RECEIVER
// ==================================================

void resetJsonReceiver() {

  portENTER_CRITICAL(&jsonMux);

  jsonLength = 0;
  collectingJson = false;

  portEXIT_CRITICAL(&jsonMux);
}

// ==================================================
// WIFI SETUP
// ==================================================

void setupWiFi() {

  WiFi.persistent(false);

  WiFi.mode(WIFI_STA);

  WiFi.setAutoReconnect(true);

  Serial.print("Connecting to Wi-Fi: ");
  Serial.println(WIFI_NAME);

  WiFi.begin(WIFI_NAME, WIFI_PASS);

  // Synchronize clock for AWS TLS authentication.

  configTime(
    0,
    0,
    "pool.ntp.org",
    "time.google.com"
  );

  lastWiFiCheck = millis();
}

// ==================================================
// CHECK WIFI CONNECTION
// ==================================================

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

  if (currentMillis - lastWiFiCheck >=
      wifiCheckInterval) {

    lastWiFiCheck = currentMillis;

    Serial.print("Wi-Fi status: ");
    Serial.println(WiFi.status());

    Serial.println("Waiting for Wi-Fi connection...");
  }
}

// ==================================================
// MQTT EVENT HANDLER
// ==================================================

void mqttEvent(void* handlerArgs,
               esp_event_base_t base,
               int32_t event,
               void* eventData) {

  auto e = (esp_mqtt_event_handle_t)eventData;

  // ----------------------------------------------
  // AWS CONNECTED
  // ----------------------------------------------

  if (event == MQTT_EVENT_CONNECTED) {

    Serial.println();
    Serial.println("==============================");
    Serial.println("AWS MQTT connected!");

    int subscriptionId = esp_mqtt_client_subscribe(
      mqtt,
      MQTT_COMMAND_TOPIC,
      1
    );

    Serial.print("Subscribing to: ");
    Serial.println(MQTT_COMMAND_TOPIC);

    Serial.print("Subscription message ID: ");
    Serial.println(subscriptionId);

    Serial.println("==============================");
    Serial.println();

    xEventGroupSetBits(network, MQTT_READY);
  }

  // ----------------------------------------------
  // AWS DISCONNECTED
  // ----------------------------------------------

  else if (event == MQTT_EVENT_DISCONNECTED) {

    xEventGroupClearBits(network, MQTT_READY);

    Serial.println("AWS MQTT disconnected.");
  }

  // ----------------------------------------------
  // MQTT SUBSCRIPTION CONFIRMED
  // ----------------------------------------------

  else if (event == MQTT_EVENT_SUBSCRIBED) {

    Serial.println("MQTT subscription acknowledged.");
  }

  // ----------------------------------------------
  // AWS COMMAND RECEIVED
  // ----------------------------------------------

  else if (event == MQTT_EVENT_DATA) {

    // Ignore retained commands.

    if (e->retain) {
      return;
    }

    // Verify the MQTT topic.

    if (e->topic_len != strlen(MQTT_COMMAND_TOPIC) ||
        memcmp(
          e->topic,
          MQTT_COMMAND_TOPIC,
          e->topic_len
        ) != 0) {

      return;
    }

    // Accept only complete, short messages.

    if (e->data_len <= 0 ||
        e->data_len >= 16 ||
        e->data_len != e->total_data_len ||
        e->current_data_offset != 0) {

      return;
    }

    CloudCommand c{};

    memcpy(c.text, e->data, e->data_len);

    c.text[e->data_len] = '\0';

    c.received = millis();

    String receivedCommand = String(c.text);

    receivedCommand.trim();
    receivedCommand.toUpperCase();

    // Only accept commands supported by our nRF.

    if (receivedCommand != "WATER" &&
        receivedCommand != "STOP" &&
        receivedCommand != "AUTO" &&
        receivedCommand != "MANUAL" &&
        receivedCommand != "STATUS") {

      Serial.println("Unsupported MQTT command.");

      return;
    }

    receivedCommand.toCharArray(
      c.text,
      sizeof(c.text)
    );

    if (xQueueSend(cloudCommands, &c, 0) != pdTRUE) {

      Serial.println("MQTT command queue full.");
    }
  }

  // ----------------------------------------------
  // MQTT ERROR
  // ----------------------------------------------

  else if (event == MQTT_EVENT_ERROR) {

    Serial.println("AWS MQTT connection error.");
  }
}

// ==================================================
// START AWS CONNECTION
// ==================================================

void startCloud() {

  Serial.println("Connecting to AWS IoT Core...");

  esp_mqtt_client_config_t cfg{};

  cfg.broker.address.hostname = IOT_HOST;

  cfg.broker.address.port = 8883;

  cfg.broker.address.transport =
    MQTT_TRANSPORT_OVER_SSL;

  cfg.broker.verification.certificate = ROOT_CA;

  cfg.credentials.client_id = MQTT_CLIENT_ID;

  cfg.credentials.authentication.certificate = CERT;

  cfg.credentials.authentication.key = KEY;

  mqtt = esp_mqtt_client_init(&cfg);

  if (mqtt == nullptr) {

    Serial.println("MQTT initialization failed.");

    return;
  }

  esp_err_t result = esp_mqtt_client_register_event(
    mqtt,
    MQTT_EVENT_ANY,
    mqttEvent,
    nullptr
  );

  if (result != ESP_OK) {

    Serial.println("MQTT event registration failed.");

    esp_mqtt_client_destroy(mqtt);

    mqtt = nullptr;

    return;
  }

  result = esp_mqtt_client_start(mqtt);

  if (result != ESP_OK) {

    Serial.println("MQTT startup failed.");

    esp_mqtt_client_destroy(mqtt);

    mqtt = nullptr;
  }
}

// ==================================================
// CHECK AWS CONNECTION
// ==================================================

void checkCloud() {

  static unsigned long lastAttempt = 0;
  static bool attempted = false;

  if (mqtt != nullptr) {
    return;
  }

  if (WiFi.status() != WL_CONNECTED) {
    return;
  }

  // Wait until the clock has synchronized.

  if (time(nullptr) <= 1700000000) {
    return;
  }

  if (attempted &&
      millis() - lastAttempt < 5000) {

    return;
  }

  attempted = true;
  lastAttempt = millis();

  startCloud();
}

// ==================================================
// RECEIVE JSON FROM NRF52840
// ==================================================

void onReading(
  BLERemoteCharacteristic* characteristic,
  uint8_t* data,
  size_t length,
  bool isNotify
) {

  // JSON may arrive in multiple BLE notifications.
  // Collect the characters until a newline arrives.

  for (size_t i = 0; i < length; i++) {

    char c = (char)data[i];

    MoistureReport report{};

    bool complete = false;

    portENTER_CRITICAL(&jsonMux);

    // Beginning of a new JSON message.

    if (c == '{') {

      jsonLength = 0;
      collectingJson = true;
    }

    if (collectingJson) {

      // Newline indicates the end of the message.

      if (c == '\n') {

        if (jsonLength > 0 &&
            jsonBuffer[jsonLength - 1] == '}') {

          memcpy(
            report.json,
            jsonBuffer,
            jsonLength
          );

          report.json[jsonLength] = '\0';

          complete = true;
        }

        collectingJson = false;
        jsonLength = 0;

      } else if (c != '\r') {

        // Add character to the JSON buffer.

        if (jsonLength < JSON_CAPACITY - 1) {

          jsonBuffer[jsonLength++] = c;

        } else {

          // Discard messages that exceed the buffer.

          collectingJson = false;
          jsonLength = 0;
        }
      }
    }

    portEXIT_CRITICAL(&jsonMux);

    // Queue the completed JSON for the main loop.

    if (complete) {

      xQueueOverwrite(moistureReports, &report);
    }
  }
}

// ==================================================
// PUBLISH JSON TO AWS
// ==================================================

void publishMoisture(const char* json) {

  if (mqtt == nullptr) {
    return;
  }

  if (!(xEventGroupGetBits(network) & MQTT_READY)) {

    return;
  }

  // Forward the JSON directly to AWS.
  // No additional calculations are necessary.

  int messageId = esp_mqtt_client_enqueue(
    mqtt,
    MQTT_STATE_TOPIC,
    json,
    0,
    1,
    0,
    false
  );

  if (messageId >= 0) {

    Serial.print("Queued for AWS: ");
    Serial.println(json);

  } else {

    Serial.println("AWS publish queue failed.");
  }
}

// ==================================================
// PROCESS JSON REPORTS
// ==================================================

void processMoistureReports() {

  MoistureReport report;

  if (xQueueReceive(
        moistureReports,
        &report,
        0
      ) == pdTRUE) {

    Serial.print("Received JSON: ");
    Serial.println(report.json);

    publishMoisture(report.json);
  }
}

// ==================================================
// SEND BLE COMMAND
// ==================================================

void sendCommand(String cmd) {

  cmd.trim();
  cmd.toUpperCase();

  if (cmd.length() == 0) {
    return;
  }

  if (client == nullptr ||
      !client->isConnected()) {

    Serial.println("nRF52840 not connected.");

    return;
  }

  if (rx == nullptr) {

    Serial.println("RX characteristic unavailable.");

    return;
  }

  String packet = cmd + "\n";

  if (rx->canWriteNoResponse()) {

    rx->writeValue(
      (uint8_t*)packet.c_str(),
      packet.length(),
      false
    );

  } else if (rx->canWrite()) {

    rx->writeValue(
      (uint8_t*)packet.c_str(),
      packet.length(),
      true
    );

  } else {

    Serial.println("RX characteristic is not writable.");

    return;
  }

  Serial.print("Sent command: ");
  Serial.println(cmd);
}

// ==================================================
// PROCESS AWS COMMANDS
// ==================================================

void processCloudCommands() {

  CloudCommand c;

  while (xQueueReceive(
           cloudCommands,
           &c,
           0
         ) == pdTRUE) {

    // Discard commands that have been waiting
    // in the queue for more than five seconds.

    if (millis() - c.received >= 5000) {

      Serial.println("Expired MQTT command discarded.");

      continue;
    }

    if (client == nullptr ||
        !client->isConnected() ||
        rx == nullptr) {

      Serial.println(
        "MQTT command discarded: BLE disconnected."
      );

      continue;
    }

    Serial.print("Command received from AWS: ");
    Serial.println(c.text);

    sendCommand(String(c.text));
  }
}

// ==================================================
// RECEIVE SERIAL COMMANDS
// ==================================================

void receiveSerialCommands() {

  while (Serial.available()) {

    char received = Serial.read();

    if (received == '\n') {

      sendCommand(command);

      command = "";

    } else if (received != '\r') {

      command += received;
    }
  }
}

// ==================================================
// CONNECT TO NRF52840
// ==================================================

bool connectToNode(BLEAdvertisedDevice& node) {

  rx = nullptr;

  if (client == nullptr) {

    client = BLEDevice::createClient();
  }

  if (client == nullptr ||
      !client->connect(&node)) {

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

  Serial.print("Number of descriptors: ");
  Serial.println(tx->getDescriptors()->size());

  Serial.println("Registering for notifications...");

  // Clear any incomplete JSON from a previous connection.

  resetJsonReceiver();

  tx->registerForNotify(onReading);

  Serial.println("Notification registration finished.");

  rx = service->getCharacteristic(RX_UUID);

  if (rx == nullptr) {

    Serial.println("RX characteristic not found.");

    Serial.println(
      "Soil moisture reception still available."
    );

  } else {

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

// ==================================================
// BLUETOOTH SETUP
// ==================================================

void setupBluetooth() {

  BLEDevice::init("ESP32-S3-receiver");

  BLEDevice::getScan()->setActiveScan(true);

  Serial.println("Bluetooth initialized.");
}

// ==================================================
// SETUP
// ==================================================

void setup() {

  Serial.begin(115200);

  Serial.println();
  Serial.println("ESP32-S3 Plant Gateway Started");
  Serial.println("------------------------------");

  network = xEventGroupCreate();

  cloudCommands = xQueueCreate(
    8,
    sizeof(CloudCommand)
  );

  moistureReports = xQueueCreate(
    1,
    sizeof(MoistureReport)
  );

  if (network == nullptr ||
      cloudCommands == nullptr ||
      moistureReports == nullptr) {

    Serial.println("Failed to allocate queues.");

    while (true) {
      delay(1000);
    }
  }

  setupWiFi();

  setupBluetooth();
}

// ==================================================
// MAIN LOOP
// ==================================================

void loop() {

  checkWiFi();

  checkCloud();

  processCloudCommands();

  processMoistureReports();

  // ----------------------------------------------
  // NRF52840 CONNECTED
  // ----------------------------------------------

  if (client != nullptr &&
      client->isConnected()) {

    previouslyConnected = true;

    receiveSerialCommands();

    delay(20);

    return;
  }

  // ----------------------------------------------
  // NRF52840 DISCONNECTED
  // ----------------------------------------------

  if (previouslyConnected) {

    resetJsonReceiver();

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

    BLEAdvertisedDevice node =
      results->getDevice(i);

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
