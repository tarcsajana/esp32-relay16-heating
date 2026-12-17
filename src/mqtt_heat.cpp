#include "mqtt_heat.h"
#include "mqtt_secrets.h"
#include "net.h"
#include "udp_heat.h"

#include <Arduino.h>
#include <PubSubClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <cstring>
#include <strings.h>

static WiFiClientSecure tls;
static PubSubClient mqtt(tls);

static char pending[320];
static bool dirty = false;
static uint32_t nextConnect = 0;

static const uint32_t RETRY_MS = 30000;
static const char *MODE_TOPIC = "heating/mode";
static const char *OTA_TOPIC = "heating/ota";
static bool otaPending = false;

static void onMqtt(char *topic, byte *payload, unsigned int length) {
  if (strcmp(topic, OTA_TOPIC) == 0) {
    char buf[16];
    unsigned n = length < sizeof(buf) - 1 ? length : sizeof(buf) - 1;
    memcpy(buf, payload, n);
    buf[n] = 0;
    if (strcasecmp(buf, "update") == 0 || strcasecmp(buf, "github") == 0) otaPending = true;
    else Serial.printf("MQTT ota ignored: %s\n", buf);
    return;
  }
  if (strcmp(topic, MODE_TOPIC) != 0) return;
  char buf[32];
  unsigned n = length < sizeof(buf) - 1 ? length : sizeof(buf) - 1;
  memcpy(buf, payload, n);
  buf[n] = 0;
  char *m = buf;
  while (*m == ' ' || *m == '\t' || *m == '\r' || *m == '\n') m++;
  if (strncasecmp(m, "MODE ", 5) == 0) m += 5;
  while (*m == ' ' || *m == '\t') m++;
  size_t len = strlen(m);
  while (len > 0) {
    char c = m[len - 1];
    if (c != ' ' && c != '\t' && c != '\r' && c != '\n') break;
    m[--len] = 0;
  }
  if (strcasecmp(m, "AUTO") == 0) heatSetRequest(HEAT_REQ_AUTO);
  else if (strcasecmp(m, "ELECTRIC") == 0) heatSetRequest(HEAT_REQ_ELECTRIC);
  else if (strcasecmp(m, "FIREPLACE") == 0) heatSetRequest(HEAT_REQ_FIREPLACE);
  else if (strcasecmp(m, "BOOST") == 0) heatSetRequest(HEAT_REQ_BOOST);
  else Serial.printf("MQTT mode ignored: %s\n", m);
}

void mqttHeatSetup() {
  tls.setInsecure();
  tls.setHandshakeTimeout(5);
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setBufferSize(512);
  mqtt.setSocketTimeout(5);
  mqtt.setKeepAlive(30);
  mqtt.setCallback(onMqtt);
  pending[0] = 0;
}

void mqttHeatStop() {
  if (mqtt.connected()) mqtt.disconnect();
}

void mqttHeatNote(const char *payload) {
  if (!payload) return;
  if (strcmp(pending, payload) != 0) {
    strncpy(pending, payload, sizeof(pending) - 1);
    pending[sizeof(pending) - 1] = 0;
    dirty = true;
  }
}

static bool connectBroker() {
  uint8_t mac[6];
  char id[20];
  WiFi.macAddress(mac);
  snprintf(id, sizeof(id), "heat%02x%02x%02x%02x%02x%02x",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  Serial.printf("MQTT connecting to %s:%d\n", MQTT_HOST, MQTT_PORT);
  if (!mqtt.connect(id, MQTT_USER, MQTT_PASS)) {
    Serial.printf("MQTT connect failed, state %d\n", mqtt.state());
    return false;
  }
  if (!mqtt.subscribe(MODE_TOPIC) || !mqtt.subscribe(OTA_TOPIC)) {
    Serial.println(F("MQTT subscribe failed"));
    mqtt.disconnect();
    return false;
  }
  Serial.printf("MQTT connected, status %s, mode %s, ota %s\n", MQTT_TOPIC, MODE_TOPIC, OTA_TOPIC);
  dirty = pending[0] != 0;
  return true;
}

void mqttHeatLoop() {
  if (WiFi.status() != WL_CONNECTED) {
    if (mqtt.connected()) mqtt.disconnect();
    return;
  }

  uint32_t now = millis();
  if (!mqtt.connected()) {
    if ((int32_t)(now - nextConnect) < 0) return;
    nextConnect = now + RETRY_MS;
    connectBroker();
    return;
  }

  mqtt.loop();
  if (otaPending) {
    otaPending = false;
    netRequestGithubOta();
    return;
  }
  if (!dirty || !pending[0]) return;
  if (!mqtt.publish(MQTT_TOPIC, pending, true)) {
    Serial.println(F("MQTT publish failed"));
    return;
  }
  dirty = false;
}
