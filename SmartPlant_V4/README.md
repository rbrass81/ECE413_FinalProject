# SmartPlant V4 — ECE 413 lecture-aligned website

## Local demo (no AWS, no packages needed)
Run `node server.js` and visit http://localhost:3000. The dashboard opens immediately; no login or registration required. Both demo nodes are preconfigured. Simulation data resets on restart. Local server binds to 127.0.0.1 and must not be exposed to the public internet or connected to real pumps. Live AWS mode retains login, registration and authorization because the final assignment requires them for BOTH ECE 413 and ECE 513.

## Moisture sensor calibration (V2.0.0)
The pictured capacitive analog sensor is read on A4 with `analogReadResolution(12)` in the team's existing sketch, so the ADC code spans 0–4095. The sensor does not directly output a moisture percentage. The exact sensor response is not known from its label alone. Measure dry and wet soil readings independently for each sensor, at the same insertion depth and with the same supply/ADC configuration intended for deployment. Average multiple samples after readings settle. Keep electronics and connector above soil/water; do not submerge the sensor circuitry. Confirm the sensor's output voltage is compatible with the board's analog input.

Relative moisture = clamp(100 * (raw - dry_raw) / (wet_raw - dry_raw), 0, 100). This works for either direction of the sensor response. Equal endpoints are invalid; use well-separated stable endpoints. The 3200/1400 defaults in the simulation are illustrative ONLY, not measured or factory settings. An indicated 35% is a relative threshold, not volumetric water content or a plant-specific recommended setting. For example, with dry=3200 and wet=1400, raw=2600 corresponds to 33.33%; 35% corresponds to raw 2570. Calibrate each physical sensor and choose thresholds empirically.

On each demo card, expand **Sensor calibration & raw reading test**, enter dry/wet counts, apply the demo calibration, then enter a raw reading. Calibration switches that demo pot to manual and resets its history; no physical hardware is affected. The raw count, relative percentage and equivalent raw threshold are displayed. Automatic mode and threshold controls in live mode require reported valid calibration endpoints. The live firmware must own the calibration and calculate moisture; the website only displays the reported state. See CALIBRATION.md for the firmware handoff. The local demo controls are not a way to program physical calibration.

## Live AWS setup (not deployed or tested against AWS)
Follow Team Activity 15, November 30 lecture. Use the same AWS Region throughout.
1. Create DynamoDB tables: SmartPlantReadings (node String partition key, recorded_at Number sort key); SmartPlantUsers (email String PK); SmartPlantDevices (node String PK); SmartPlantSessions (jti String PK, optional TTL attribute expires in seconds).
2. Create IoT rule and DynamoDBv2 action exactly as described in API.md. Give rule role dynamodb:PutItem on readings table. Gateway certificates/policy must permit only required topics. Follow November 23 lecture; do not commit secrets.h.
3. In aws/ run `npm install --omit=dev`, then `zip -r ../lambda.zip index.mjs package.json node_modules` from that directory. Create Node.js Lambda (use a runtime supported in your console), upload lambda.zip, handler index.handler. This implementation consolidates the lecture's readings and commands functions into one handler to share authorization checks. Set environment variables TABLE_NAME=SmartPlantReadings, USERS_TABLE=SmartPlantUsers, DEVICES_TABLE=SmartPlantDevices, SESSIONS_TABLE=SmartPlantSessions, AWS_IOT_DATA_ENDPOINT=your Data-ATS hostname without https://, JWT_SECRET=strong random secret (e.g. openssl rand -hex 32), CLAIM_CODE_01 and CLAIM_CODE_02=distinct random codes given privately to authorized testers. Never commit them.
4. Lambda role: basic logs; dynamodb:Query on readings; dynamodb:GetItem/PutItem on users/devices/sessions; dynamodb:DeleteItem on sessions; iot:Publish on the two smartplant/<node>/command topic ARNs. Scope resources to your own account and tables. No broad admin role needed.
5. Create API Gateway HTTP API, $default stage, attach Lambda to all seven method/path combinations in API.md. Configure CORS for your actual website origin, GET/POST/OPTIONS, Authorization and Content-Type headers. Lambda validates JWT signature, expiration, active session and ownership itself. Do not use a public unauthenticated command Lambda from the class exercise.
6. Edit public/config.js: apiBase = your HTTPS API invoke URL (no trailing slash), demo=false. Host static files on EC2 with `npm install` then `npm run host` (Express). Put behind an HTTPS reverse proxy with valid certificate; use your actual HTTPS origin in CORS. Do not expose simulation server. Restrict inbound ports and add API throttling before public deployment. Browser token is sessionStorage (not immune to XSS); no passwords stored there. Use dedicated non-production demo account and coordinate private claim codes. A claimed device belongs to one account; administrative reset via DynamoDB if required.
7. Create account, login, add both devices with claim codes, confirm data appears. Test commands with LEDs first and observe node reports. Record evidence and verify final team contributions. Keep server available through assignment deadline requirements.

## Lecture mapping
Oct 28 JSON HTTP requests (Fetch rather than jQuery Ajax, equivalent pattern); Nov 2 bcryptjs + jwt-simple live auth, sessionStorage; Nov 4 CSS responsive design; Nov 18/23 BLE and MQTT/TLS gateway contract; Nov 30 readings/commands API and DynamoDB schema; Dec 2 historical charts (native SVG rather than ECharts). AI extra credit not implemented. Course slides refer to separate Program Code downloads not provided here; firmware implementation still required.

## Our team

| Member | Primary responsibility |
|---|---|
| Rodrigo Perez | Sensor nodes and pump control |
| Jesus Garcia Jimenez | Gateway and AWS |
| Ryan Brass | Web application |

All three members contributed to system integration.

## V4 changes
Team names and shared integration contributions are now shown on the home page. Source files have been reformatted and commented for the code explanation; the V3 API contract and behavior are retained.

## Files
public/ frontend, config.js API selection; server.js local simulation; host.js EC2 Express host; aws/index.mjs live Lambda; API.md shared contract. AI assistance: initial and revised website/backend drafts created using ChatGPT; review and test before submission.

## References and AI use
Separate References navigation/page removed at team request. A compact home-page disclosure remains. The assignment specifically requires a references page for both course levels; restore a dedicated page before final submission unless the instructor approves the home section/README alternative. Likewise, keep login enabled in live deployment.
- [AWS IoT Core](https://docs.aws.amazon.com/iot/)
- [AWS Lambda](https://docs.aws.amazon.com/lambda/)
- [DynamoDB](https://docs.aws.amazon.com/dynamodb/)
- [API Gateway](https://docs.aws.amazon.com/apigateway/)
- [Arduino documentation](https://docs.arduino.cc/)
- [Express](https://expressjs.com/)
- [bcryptjs](https://github.com/dcodeIO/bcrypt.js)
- [jwt-simple](https://github.com/hokaccha/node-jwt-simple)
- [AWS SDK for JavaScript](https://docs.aws.amazon.com/AWSJavaScriptSDK/v3/latest/)
- [Node.js](https://nodejs.org/docs/latest/api/)
- ECE 413/513 lecture notes, Oct 28, Nov 2, 4, 18, 23, 30 and Dec 2, 2026.
- ChatGPT: generated and revised frontend, local simulation, draft AWS handler, calibration formula and integration documentation. Team must verify, understand and document final changes and add actual firmware libraries and other external resources.
