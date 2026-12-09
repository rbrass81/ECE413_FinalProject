#include <Arduino.h>
#include <WiFi.h>
#include <BLEDevice.h>
#include <BLEScan.h>
#include <mqtt_client.h>
#include <time.h>
#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"  // Allows a compile check before provisioning.
#endif

const char *peerNames[] = {"T04-POT-1", "T04-POT-2"};
const char *nodes[] = {"soil-01", "soil-02"};
const char *serviceId = "6e400001-b5a3-f393-e0a9-e50e24dcca9e";
const char *writeId = "6e400002-b5a3-f393-e0a9-e50e24dcca9e";
const char *notifyId = "6e400003-b5a3-f393-e0a9-e50e24dcca9e";
BLEClient *clients[2] = {};
BLERemoteCharacteristic *writers[2] = {};
esp_mqtt_client_handle_t mqtt = nullptr;
EventGroupHandle_t network;
constexpr int MQTT_READY = 1;
struct Report { uint8_t bytes[17]; };
struct Command { uint8_t slot; char frame[14]; uint32_t received; };
QueueHandle_t reports, commands;
uint32_t lastScan, lastWifi;

String topic(int slot, const char *kind) {
  return String("pot/") + nodes[slot] + "/" + kind;
}

// MQTT runs in a different task. Queue a fresh command for the BLE loop;
// never execute a retained/replayed message when a gateway comes online.
void mqttEvent(void*, esp_event_base_t, int32_t event, void* eventData) {
  auto e = (esp_mqtt_event_handle_t)eventData;
  if (event == MQTT_EVENT_CONNECTED) {
    Serial.println("MQTT connected");
    for (int i=0; i<2; ++i) esp_mqtt_client_subscribe(mqtt, topic(i,"cmd").c_str(), 1);
    xEventGroupSetBits(network, MQTT_READY);
  } else if (event == MQTT_EVENT_DISCONNECTED) {
    xEventGroupClearBits(network, MQTT_READY);
  } else if (event == MQTT_EVENT_DATA && !e->retain && e->data_len == 12 && e->total_data_len == 12) {
    for (int i=0; i<2; ++i) {
      String expected = topic(i,"cmd");
      if (e->topic_len != expected.length() || memcmp(e->topic,expected.c_str(),e->topic_len)) continue;
      if (e->data[0] != '1'+i) continue;
      Command c{}; c.slot=i; c.received=millis(); memcpy(c.frame,e->data,12); c.frame[12]='\n';
      xQueueSend(commands,&c,0);
    }
  }
}

// Separate callbacks bind a notification to its actual BLE connection.
void receive(int slot,uint8_t *data,size_t len) {
  if (len != 17 || data[0] != 1 || data[1] != slot+1) return;
  Report r; memcpy(r.bytes,data,len); xQueueSend(reports,&r,0);
}
void fromFirst(BLERemoteCharacteristic*,uint8_t* p,size_t n,bool) { receive(0,p,n); }
void fromSecond(BLERemoteCharacteristic*,uint8_t* p,size_t n,bool) { receive(1,p,n); }

void discover() {
  if (clients[0]->isConnected() && clients[1]->isConnected()) return;
  BLEScan *scan = BLEDevice::getScan();
  BLEScanResults *found = scan->start(1,false);
  if (!found) return;
  for (int j=0;j<found->getCount();++j) {
    BLEAdvertisedDevice peer = found->getDevice(j);
    for (int i=0;i<2;++i) {
      if (clients[i]->isConnected() || peer.getName()!=peerNames[i]) continue;
      writers[i]=nullptr;
      if (!clients[i]->connect(peer.getAddress(),peer.getAddressType(),3000)) continue;
      auto service=clients[i]->getService(serviceId);
      auto tx=service ? service->getCharacteristic(notifyId) : nullptr;
      auto rx=service ? service->getCharacteristic(writeId) : nullptr;
      if (!tx || !rx || !tx->canNotify() || !rx->canWrite()) { clients[i]->disconnect(); continue; }
      writers[i]=rx;
      tx->registerForNotify(i==0 ? fromFirst : fromSecond);
      Serial.printf("BLE connected: %s\n", nodes[i]);
    }
  }
  scan->clearResults();
}

void startCloud() {
  // esp-mqtt is included with the Espressif core and reconnects automatically.
  esp_mqtt_client_config_t cfg{};
  cfg.broker.address.hostname=IOT_HOST;
  cfg.broker.address.port=8883;
  cfg.broker.address.transport=MQTT_TRANSPORT_OVER_SSL;
  cfg.broker.verification.certificate=ROOT_CA;
  cfg.credentials.client_id="pot-gateway";
  cfg.credentials.authentication.certificate=CERT;
  cfg.credentials.authentication.key=KEY;
  mqtt=esp_mqtt_client_init(&cfg);
  if (mqtt) {
    esp_mqtt_client_register_event(mqtt,MQTT_EVENT_ANY,mqttEvent,nullptr);
    esp_mqtt_client_start(mqtt);
  }
}

void publish(const Report &r) {
  const auto *p=r.bytes;
  int slot=p[1]-1;
  uint16_t raw=p[2] | (uint16_t(p[3])<<8);
  char ack[9]={}; memcpy(ack,p+9,8);
  Serial.printf("%s ADC=%u moisture=%u mode=%s output=%u valid=%u\n",
                nodes[slot],raw,p[4],p[5]?"auto":"manual",p[6],p[8]);
  if (!(xEventGroupGetBits(network)&MQTT_READY)) return;
  char json[220];
  snprintf(json,sizeof(json),
    "{\"deviceId\":\"%s\",\"raw\":%u,\"moisture\":%u,\"mode\":\"%s\",\"output\":%s,\"threshold\":%u,\"valid\":%s,\"ack\":\"%s\"}",
    nodes[slot],raw,p[4],p[5]?"auto":"manual",p[6]?"true":"false",p[7],p[8]?"true":"false",ack);
  esp_mqtt_client_publish(mqtt,topic(slot,"state").c_str(),json,0,1,0);
}
void setup() {
  Serial.begin(115200);
  reports=xQueueCreate(24,sizeof(Report)); commands=xQueueCreate(8,sizeof(Command));
  network=xEventGroupCreate(); BLEDevice::init("PotGateway");
  for (auto &client: clients) client=BLEDevice::createClient();
  BLEDevice::getScan()->setActiveScan(true);
  WiFi.mode(WIFI_STA); WiFi.setAutoReconnect(true); WiFi.begin(WIFI_NAME,WIFI_PASS);
  configTime(0,0,"pool.ntp.org","time.google.com"); lastScan=millis()-4000;
}
void loop() {
  if (WiFi.status()!=WL_CONNECTED && millis()-lastWifi>15000) { lastWifi=millis(); WiFi.reconnect(); }
  if (!mqtt && WiFi.status()==WL_CONNECTED && time(nullptr)>1700000000) startCloud();
  if (millis()-lastScan>=4000) { lastScan=millis(); discover(); }
  Command c;
  while (xQueueReceive(commands,&c,0)==pdTRUE) {
    if (millis()-c.received<5000 && clients[c.slot]->isConnected() && writers[c.slot])
      writers[c.slot]->writeValue((uint8_t*)c.frame,13,true);
  }
  Report r;
  while (xQueueReceive(reports,&r,0)==pdTRUE) publish(r);
  delay(5);
}
