
NRFSmartPlant.ino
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
