# Firmware handoff — Capacitive Soil Moisture Sensor V2.0.0

Use the team's existing A4 analog read and 12-bit ADC setting. Confirm board pin mapping and voltage compatibility before connecting. The printed sensor version does not establish exact endpoints or output voltage. No factory calibration is assumed.

## Measure each sensor
1. Use the same potting mix, packing and insertion depth as the intended demonstration. Keep the connector and exposed electronics above soil.
2. Collect stable readings from relatively dry soil, and then evenly moist (not flooded) soil. Average 10 or more stable measurements in each condition.
3. Set a distinct dry and wet endpoint in each node's firmware. Repeat if separation is small relative to noise. Do not copy the simulation values as physical measurements.
4. Check that readings increase in relative percentage when water is added; if not, investigate calibration or wiring. Use observed relative percentages to select the threshold and verify with LEDs before enabling pumps.

## Arduino conversion snippet (not full firmware)
```cpp
// Replace -1 with measured endpoints for THIS sensor, not example values.
const int DRY_RAW = -1;
const int WET_RAW = -1;

bool validCalibration() {
  return DRY_RAW >= 0 && DRY_RAW <= 4095 &&
         WET_RAW >= 0 && WET_RAW <= 4095 && DRY_RAW != WET_RAW;
}

float relativeMoisture(int raw) {
  if (!validCalibration() || raw < 0 || raw > 4095) return -1.0f;
  return constrain(100.0f * (raw - DRY_RAW) / (WET_RAW - DRY_RAW), 0.0f, 100.0f);
}
// In setup: analogReadResolution(12);
// In loop: read analogRead(A4), calculate relativeMoisture(raw).
// If calibration invalid or sensor fault detected, force pump OFF.
// Only use valid calibrated readings for automatic watering.
```

Range checking alone cannot detect all sensor faults: check for disconnected, implausible, or stuck readings as appropriate to the hardware. Use safe defaults, bounded pump pulses, cooldown, cumulative watering limits and manual stop. The website does not enforce physical pump safety. The two pumps require suitable drivers and correctly rated supplies, not direct GPIO drive. Test with LEDs before real pumps.

Report `raw_moisture`, `dry_raw`, `wet_raw`, `moisture_pct`, `threshold_pct`, `mode`, `pump_on` and `last_command_id` to the gateway. If calibration is invalid, report missing/invalid calibration and no valid moisture percentage, and inhibit automatic watering. The IoT rule in API.md must preserve calibration fields. A threshold of 35% is an example; choose it from real testing. The percentage is a relative index rather than measured volumetric water content.
