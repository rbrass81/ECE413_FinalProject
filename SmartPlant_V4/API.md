# SmartPlant API and firmware contract (lecture-aligned)
Local demo requires no credentials and is loopback-only. All live routes except register/login require Authorization: Bearer <JWT>. Use API Gateway HTTP API $default stage. JSON requests and responses. Device IDs plant-01 and plant-02.

| Method | Path | Request | Success response |
|---|---|---|---|
| POST | /auth/register | {email,password} | 201 {ok:true} |
| POST | /auth/login | {email,password} | 200 {token} |
| POST | /auth/logout | none | 200 {ok:true} |
| GET | /devices | none | 200 {devices:[{deviceId,name}]} |
| POST | /devices | {deviceId,claimCode} | 200 {ok:true} |
| GET | /readings/{node} | none | 200 {node,readings:[...]} newest first, max 60 |
| POST | /commands/{node} | command below | 202 {commandId,message} |

Errors return {error}; 401 invalid login/session; 403 unauthorized device; 409 conflict; 400 invalid command. A 202 is not hardware confirmation.

## MQTT
Gateway publishes to smartplant/plant-01/status and smartplant/plant-02/status; subscribes to smartplant/+/command. Route by node, reject topic/payload mismatches. Example telemetry:
```json
{"node":"plant-01","moisture_pct":24,"raw_moisture":2768,"dry_raw":3200,"wet_raw":1400,"threshold_pct":35,"mode":"auto","pump_on":false,"last_command_id":"last-applied-uuid"}
```
IoT rule adds recorded_at in milliseconds. Send last_command_id only after actually applying the command, keep reporting it until another command is applied. The pump state must reflect the output actually commanded by firmware (not measured flow unless a flow sensor is added).

IoT rule SQL (2016-03-23):
```sql
SELECT topic(2) AS node, moisture_pct, raw_moisture, dry_raw, wet_raw, threshold_pct, mode, pump_on, last_command_id, timestamp() AS recorded_at FROM 'smartplant/+/status'
```
DynamoDBv2 action -> SmartPlantReadings. PK node String, SK recorded_at Number.

Commands accepted by API:
```json
{"type":"setMode","mode":"manual"}
{"type":"setMode","mode":"auto"}
{"type":"setThreshold","threshold":35}
{"type":"water","durationSec":3}
{"type":"stop"}
```
Lambda adds node, command_id, expires_at (epoch milliseconds) to MQTT payload. Firmware/gateway must reject expired/duplicate commands, verify target, and report applied command ID. Use synchronized time at gateway. Stop switches to manual and stops pump. Manual means no automatic watering, with optional bounded remote pulse to satisfy rubric. Firmware must enforce local pulse/cooldown/cumulative limits, sensor failure and safe startup behavior. Three seconds is a proposed limit, not validated on hardware. Use LEDs until pump circuit is verified.

## V3 sensor calibration fields
`raw_moisture`, `dry_raw`, `wet_raw` are integer 12-bit ADC counts (0–4095). Dry and wet endpoints must differ and are separately measured for each node. `moisture_pct` is the firmware-calculated relative percentage using these endpoints, clamped to 0–100. `threshold_pct` and the `setThreshold` command remain integer percentages, not raw ADC counts. Do not treat example endpoints as real calibration. Firmware must inhibit automatic watering on invalid/unconfigured calibration or faulty sensor. The updated live API rejects automatic mode and threshold commands when valid endpoints are absent in the latest report. Update the IoT rule to preserve these fields. See CALIBRATION.md.

Local-only POST `/api/demo/{node}` accepts either `{ "rawMoisture": 2600 }` or `{ "dryRaw": 3200, "wetRaw": 1400 }`. Changing demo calibration stops that simulated pump, selects manual mode and clears its history. These endpoints are not part of the live API and cannot change physical calibration.
