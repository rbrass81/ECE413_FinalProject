#include <Adafruit_TinyUSB.h>
const int soilPin = A4;

void setup() {
  Serial.begin(115200);
  analogReadResolution(12);
}

void loop() {
  int moisture = analogRead(soilPin);

  Serial.println(moisture);

  delay(1000);
}
