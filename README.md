# SmartPlant

University of Arizona · ECE 413 · Fall 2026

SmartPlant monitors two pots and waters each independently. Each pot has a capacitive soil moisture probe, an nRF52840 controller and a pump. Users can check readings, adjust a moisture threshold or start a timed watering cycle from the dashboard.

[Open SmartPlant](https://jrrq6arvlh.execute-api.us-east-2.amazonaws.com/) · [Investor pitch](https://youtu.be/njUnqIhpJFw) · [Project demonstration](https://youtu.be/aFg2OCsBlTw) · [GitHub repository](https://github.com/rbrass81/ECE413_FinalProject)

## Grader access

Use the login credentials of - 
email: rbrass@arizona.edu
password: Ryan123!!!

This is a viewer only instance so switching between manual and automatic modes will not function. However, this user activity can be seen in the project demonstration video provided above.

## Using the dashboard

1. Choose **Sign in**. New users must create an account and verify their email with the Cognito code.
2. If the devices are already linked, open **Dashboard**. Otherwise, open **Devices**, choose each device ID, enter its private code and select **Link device**. The first account to link a device becomes its owner.
3. Compare the **Last reading** times for soil-01 and soil-02. Each card shows raw ADC counts, relative moisture, operating mode, threshold and reported pump state. An old timestamp means the reading may be stale.
4. On an owner card, choose **Water now** for a timed manual cycle. **Switch off** stops watering and leaves the selected node in manual mode.
5. Set a threshold from 5% to 90% and select **Automatic mode** to resume sensor control. The default is 43%. A valid reading at or below the threshold can trigger a watering cycle when the cooldown and lockout allow it.
6. Wait for the selected node to acknowledge the command. Check its reported state and verify the other node's settings stayed unchanged. Sign out when finished.

## How the system works

Each nRF samples its probe every two seconds and sends a 17-byte BLE UART report. The ESP32-S3 checks the node identity and publishes JSON over MQTT with TLS to AWS IoT Core. An IoT rule adds a receipt timestamp and stores the report in DynamoDB. The dashboard polls the HTTP API for each linked device.

For control, API Gateway validates the Cognito token. Lambda checks ownership and command parameters, then publishes to the selected topic. The gateway checks the node digit and forwards the command over that node's BLE connection. The dashboard matches the returned command ID to the acknowledgement in a subsequent report.

| Device | POT_NODE_ID | BLE name | State topic | Command topic |
|---|---|---|---|---|
| soil-01 | 1 | T04-POT-1 | pot/soil-01/state | pot/soil-01/cmd |
| soil-02 | 2 | T04-POT-2 | pot/soil-02/state | pot/soil-02/cmd |

## Building a separate deployment

The hosted dashboard requires no local installation. The following steps create AWS resources and can incur charges. Paths refer to the final submission archive. In the original repository, extract SmartPlant-Shared-Dashboard.zip to obtain cloud/ and use the sketches in Final NRF and AWS Gate.

1. In AWS CloudShell with deployment permissions, open the extracted project directory and run `AWS_REGION=us-east-2 bash cloud/deploy.sh`. Save the site URL and IoT policy name. Keep the two device codes in the private CloudShell file created by the script.
2. In AWS IoT Core, provision an active gateway certificate, attach the stack's gateway policy and obtain the private key, Amazon Root CA 1 and account's IoT data endpoint. Copy `Gateway/secrets.example.h` to `Gateway/secrets.h` locally and fill in these values and the 2.4 GHz Wi-Fi credentials. Keep this file out of Git and submission archives.
3. Install the Adafruit nRF52 and Espressif ESP32 board packages in Arduino IDE. For each Adafruit Feather nRF52840 Express, connect the probe output to A4 and the pump driver input to P0.17. See page 2 of ProjectDocumentation.pdf for the circuit. Disconnect pump power during calibration.
4. Open `NRFSmartPlant/NRFSmartPlant.ino`. Set POT_NODE_ID to 1 for the first board and 2 for the second. Measure wet and dry ADC counts for each probe, adjust WET_SOIL and DRY_SOIL, and upload separately. The supplied defaults are 1200/3000 for soil-01 and 1500/2200 for soil-02 (wet/dry). Moisture is relative to these endpoints.
5. Open `Gateway/Gateway.ino`, select ESP32S3 Dev Module and Huge APP, then upload. At 115200 baud, check for MQTT connected and BLE connections and ADC reports for both IDs. Verify fresh readings before enabling the pumps.
6. If readings stop, trace the affected ID from the gateway serial output to the IoT test client on `pot/+/state`, then DynamoDB and the dashboard. For missing confirmations, check owner access, sensor validity and the selected BLE connection.

## HTTP API

Use the dashboard origin as the base URL. Protected requests require `Authorization: Bearer <Cognito access token>`. Send JSON bodies with Content-Type application/json. Replace {id} with soil-01 or soil-02.

| Request | Access and input | Success |
|---|---|---|
| GET / or /assets/{file} | Public | 200 HTML or static asset |
| GET /config | Public | 200 client and region |
| GET /nodes | Signed in | 200 nodes and readOnly lists |
| POST /nodes | Signed in, deviceId and code | 200 deviceId and role |
| GET /nodes/{id}/readings | Owner or viewer | 200 items, up to 20 newest first |
| POST /nodes/{id}/commands | Owner, action and optional value | 202 commandId |

For example, send `{"action":"threshold","value":45}` to `POST /nodes/soil-01/commands`. For other actions send only the action field with `auto`, `on` or `off`. A 202 response confirms acceptance. Check the next reports for a matching ack and the actual output. Invalid input returns 400, missing or expired authentication returns 401 and denied access returns 403.

## Source guide

- `NRFSmartPlant/NRFSmartPlant.ino` reads the sensor, controls the pump and handles BLE commands.
- `Gateway/Gateway.ino` bridges two BLE connections to AWS IoT Core.
- `cloud/app/handler.py` serves the site, manages device access, queries readings and publishes commands.
- `cloud/app/web/` contains the HTML pages, responsive CSS and JavaScript dashboard.
- `cloud/template.json` defines AWS infrastructure. `cloud/deploy.sh` packages and deploys it.
- `ProjectDocumentation.pdf` includes circuit details, results, team contributions and references.

## Team and acknowledgements

| Member | Primary contribution |
|---|---|
| Jesus Garcia Jimenez | ESP32-S3 gateway and AWS integration |
| Rodrigo Perez | Sensor nodes and pump control |
| Ryan Brass | Web application |

All three members contributed to integration and the demonstration. We used ChatGPT and Codex to help draft and debug code and prepare documentation. See the site's [project references](https://jrrq6arvlh.execute-api.us-east-2.amazonaws.com/#references) and section 7 of the report for sources.
