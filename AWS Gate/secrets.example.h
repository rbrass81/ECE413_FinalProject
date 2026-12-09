#pragma once
#define WIFI_NAME "YOUR_2_4_GHZ_SSID"
#define WIFI_PASS "YOUR_WIFI_PASSWORD"
#define IOT_HOST "YOUR_ENDPOINT-ats.iot.us-east-2.amazonaws.com"
static const char ROOT_CA[] = R"PEM(PASTE_COMPLETE_AMAZON_ROOT_CA_1_HERE)PEM";
static const char CERT[] = R"PEM(PASTE_COMPLETE_DEVICE_CERTIFICATE_HERE)PEM";
static const char KEY[] = R"PEM(PASTE_COMPLETE_PRIVATE_KEY_HERE)PEM";