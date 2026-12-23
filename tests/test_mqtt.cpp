/* Phase 5 / Layer 2 — MQTT AT command building, URC parsing, payloads. */
#include "doctest.h"
#include "net/mqtt_at.hpp"
#include "sensor/sensor_data.hpp"
#include <string>

TEST_CASE("command strings")
{
    char c[160];
    mqtt_build_usercfg(c, sizeof c, "openpane-1", "", "");
    CHECK(std::string(c) == "AT+MQTTUSERCFG=0,1,\"openpane-1\",\"\",\"\",0,0,\"\"");
    mqtt_build_usercfg(c, sizeof c, "id", "u,1", "p\"w");
    CHECK(std::string(c) == "AT+MQTTUSERCFG=0,1,\"id\",\"u\\,1\",\"p\\\"w\",0,0,\"\"");
    mqtt_build_conncfg(c, sizeof c, 60, "openpane/d/state", "offline");
    CHECK(std::string(c) == "AT+MQTTCONNCFG=0,60,0,\"openpane/d/state\",\"offline\",0,1");
    mqtt_build_conn(c, sizeof c, "192.168.1.10", 1883);
    CHECK(std::string(c) == "AT+MQTTCONN=0,\"192.168.1.10\",1883,0");
    mqtt_build_sub(c, sizeof c, "openpane/d/cmd", 1);
    CHECK(std::string(c) == "AT+MQTTSUB=0,\"openpane/d/cmd\",1");
    mqtt_build_pubraw(c, sizeof c, "openpane/d/sensor", 42, 0, false);
    CHECK(std::string(c) == "AT+MQTTPUBRAW=0,\"openpane/d/sensor\",42,0,0");
}

TEST_CASE("topics")
{
    char t[64];
    mqtt_topic(t, sizeof t, "dev1", "cmd");
    CHECK(std::string(t) == "openpane/dev1/cmd");
}

TEST_CASE("+MQTTSUBRECV with a plain payload")
{
    MqttMessage m;
    REQUIRE(mqtt_parse_subrecv("+MQTTSUBRECV:0,\"openpane/dev1/cmd\",7,refresh", &m));
    CHECK(std::string(m.topic) == "openpane/dev1/cmd");
    CHECK(std::string(m.payload) == "refresh");
    CHECK(m.payload_len == 7);
}

TEST_CASE("+MQTTSUBRECV payload containing commas and quotes uses <len>")
{
    MqttMessage m;
    REQUIRE(mqtt_parse_subrecv("+MQTTSUBRECV:0,\"a/b\",15,{\"x\":1,\"y\":2}", &m));
    CHECK(std::string(m.payload) == "{\"x\":1,\"y\":2}");
}

TEST_CASE("malformed URCs are rejected")
{
    MqttMessage m;
    CHECK_FALSE(mqtt_parse_subrecv("+MQTTSUBRECV:0,a/b,3,abc", &m));
    CHECK_FALSE(mqtt_parse_subrecv("+MQTTSUBRECV:0,\"a/b\",x,abc", &m));
    CHECK_FALSE(mqtt_parse_subrecv("+MQTTCONNECTED:0,1,\"h\",\"1883\",\"\",1", &m));
    CHECK(mqtt_is_disconnected_urc("+MQTTDISCONNECTED:0"));
}

TEST_CASE("sensor JSON payload")
{
    SensorData d{SensorSource::BME280, 2241, 42189 /* 41.2 % × 1024 */, 25767236, 0};
    char j[128];
    REQUIRE(sensor_to_json(j, sizeof j, d, 123));
    CHECK(std::string(j) == "{\"t\":22.41,\"h\":41.2,\"p\":1006.53,\"src\":\"bme280\",\"up\":123}");

    SensorData neg{SensorSource::INTERNAL, -305, 0, 0, 0};
    sensor_to_json(j, sizeof j, neg, 5);
    CHECK(std::string(j) == "{\"t\":-3.05,\"h\":0.0,\"p\":0.00,\"src\":\"internal\",\"up\":5}");
}
