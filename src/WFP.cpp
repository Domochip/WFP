#include "WFP.h"
#include "base/WifiMan.h"

// status LED: red and green, lit when LOW
static constexpr uint8_t LED_RED_PIN = 14;
static constexpr uint8_t LED_GREEN_PIN = 12;

static constexpr uint16_t DEFAULT_CONVERT_PERIOD = 30; // seconds, without MQTT

static constexpr uint32_t SAVE_ORDERS_DELAY_MS = 2000;
static const char ORDERS_FILE[] = "/FPState.bin";

//------------------------------------------
// Orders are kept after a restart
void WFP::loadOrders(uint8_t (&orders)[FilsPilotes::MAX_COUNT])
{
  File file = LittleFS.open(ORDERS_FILE, "r");
  if (!file || file.size() != sizeof(orders) || file.read(orders, sizeof(orders)) != (int)sizeof(orders))
    memset(orders, FilsPilotes::DEFAULT_ORDER, sizeof(orders));
  if (file)
    file.close();
}

void WFP::saveOrders()
{
  File file = LittleFS.open(ORDERS_FILE, "w");
  if (!file)
  {
    LOG_SERIAL_PRINTLN(F("Failed to save orders"));
    return;
  }
  file.write(_filsPilotes.getOrders(), FilsPilotes::MAX_COUNT);
  file.close();
}

// Changes made within 2s are saved together: less flash wear
void WFP::runSaveOrders()
{
  if (!_ordersChanged || millis() - _ordersChangedMillis < SAVE_ORDERS_DELAY_MS)
    return;

  _ordersChanged = false;
  saveOrders();
}

//------------------------------------------
// fp is zero based
void WFP::setOrder(uint8_t fp, uint8_t order)
{
  if (!_filsPilotes.setOrder(fp, order))
    return;

  if (!_ordersChanged)
  {
    _ordersChanged = true;
    _ordersChangedMillis = millis();
  }

  publishOrder(fp);
  broadcastStatus();
}

//------------------------------------------
void WFP::startConvert()
{
  _ds18b20Bus.startConvert();
  _convertMillis = millis();
  _converting = true;
}

// Reads the temperatures once converted, then starts the next conversion when the period is over
void WFP::runTemperatures()
{
  uint32_t elapsed = millis() - _convertMillis;

  if (_converting)
  {
    if (elapsed < DS18B20Bus::CONVERT_MS)
      return;
    _converting = false;
    // sensors are known after the first reading only, usually after the first discovery publish
    if (_ds18b20Bus.readTemperatures())
      _mqttHassDiscovery.request();
    publishTemperatures();
    broadcastStatus();
    return;
  }

  uint16_t period = _ha.protocol == HaProtocol::Disabled ? DEFAULT_CONVERT_PERIOD : _ha.uploadPeriod;
  if (elapsed >= period * 1000UL)
    startConvert();
}

//------------------------------------------
void WFP::setStatusLed(LedState state)
{
  _ledState = state;
  digitalWrite(LED_RED_PIN, state == LedState::Good ? HIGH : LOW);
  digitalWrite(LED_GREEN_PIN, state == LedState::Error ? HIGH : LOW);
}

// Red at startup, orange when the WiFi network is lost, green when connected (or Access Point only)
void WFP::runStatusLed()
{
  LedState state = (WiFi.isConnected() || WiFi.getMode() == WIFI_AP) ? LedState::Good : LedState::Warning;
  if (state != _ledState)
    setStatusLed(state);
}

//------------------------------------------
void WFP::getOrderTopic(char (&topic)[topicSize], uint8_t fp, bool command)
{
  const char *name = command ? "command" : "order";
  if (_ha.mqtt.type == HaMqttType::GenericCategorized)
    snprintf_P(topic, sizeof(topic), PSTR("%s/%d/%s"), _mqttMan.getBaseTopic(), fp + 1, name);
  else if (_ha.mqtt.type == HaMqttType::GenericJson && !command)
    snprintf_P(topic, sizeof(topic), PSTR("%s/%s"), _mqttMan.getBaseTopic(), name); // same topic for all orders
  else
    snprintf_P(topic, sizeof(topic), PSTR("%s/%s%d"), _mqttMan.getBaseTopic(), name, fp + 1);
}

// {"FP1":51,"FP2":21,...}
void WFP::fillOrdersJSON(JsonObject json)
{
  char key[4] = "FP1";
  for (uint8_t i = 0; i < _filsPilotes.getCount(); i++)
  {
    key[2] = '1' + i;
    json[key] = _filsPilotes.getOrder(i);
  }
}

void WFP::publishOrder(uint8_t fp)
{
  if (!_mqttMan.connected())
    return;

  char topic[topicSize];
  getOrderTopic(topic, fp, false);

  if (_ha.mqtt.type == HaMqttType::GenericJson)
  {
    JsonDocument json;
    fillOrdersJSON(json.to<JsonObject>());
    _mqttMan.publish(topic, json, true);
    return;
  }

  char payload[4];
  snprintf_P(payload, sizeof(payload), PSTR("%u"), _filsPilotes.getOrder(fp));
  _mqttMan.publish(topic, payload, true);
}

void WFP::getTemperatureTopic(char (&topic)[topicSize], const char *romCode)
{
  if (_ha.mqtt.type == HaMqttType::GenericCategorized)
    snprintf_P(topic, sizeof(topic), PSTR("%s/%s/temperature"), _mqttMan.getBaseTopic(), romCode);
  else if (_ha.mqtt.type == HaMqttType::GenericJson)
    snprintf_P(topic, sizeof(topic), PSTR("%s/temperature"), _mqttMan.getBaseTopic()); // same topic for all sensors
  else
    snprintf_P(topic, sizeof(topic), PSTR("%s/%s"), _mqttMan.getBaseTopic(), romCode);
}

void WFP::publishTemperatures()
{
  if (!_mqttMan.connected())
    return;

  char topic[topicSize];
  char romCode[17];
  char payload[10];
  JsonDocument json; // JSON type only: {"28ff0123456789ab":21.50,...}
  for (const DS18B20Bus::Sensor &sensor : _ds18b20Bus.getSensors())
  {
    if (isnan(sensor.temperature))
      continue;
    sensor.getRomCodeString(romCode);
    dtostrf(sensor.temperature, 1, 2, payload);

    if (_ha.mqtt.type == HaMqttType::GenericJson)
    {
      json[romCode] = serialized(String(payload));
      continue;
    }

    getTemperatureTopic(topic, romCode);
    _mqttMan.publish(topic, payload);
  }

  if (json.size())
  {
    getTemperatureTopic(topic, romCode);
    _mqttMan.publish(topic, json);
  }
}

//------------------------------------------
void WFP::mqttConnectedCallback()
{
  char topic[topicSize];
  for (uint8_t i = 0; i < _filsPilotes.getCount(); i++)
  {
    getOrderTopic(topic, i, true);
    _mqttMan.subscribe(topic);
    // JSON: all orders are in the first publish
    if (i == 0 || _ha.mqtt.type != HaMqttType::GenericJson)
      publishOrder(i);
  }

  // subscribe to update/install topic
  _mqttUpdate.subscribe(_mqttMan);

  // subscribe to Home Assistant status topic and request discovery publish
  _mqttHassDiscovery.subscribe(_mqttMan, _ha.mqtt.hassDiscoveryEnabled, _ha.mqtt.hassDiscoveryPrefix);

  _needPublish = true;
  broadcastStatus();
}

//------------------------------------------
void WFP::mqttMessageCallback(char *topic, uint8_t *payload, unsigned int length)
{
  // Home Assistant restarted: republish discovery then states
  if (_mqttHassDiscovery.handleMessage(topic, payload, length))
    return;

  // online firmware update requested on update/install
  if (_mqttUpdate.handleMessage(_mqttMan, topic, payload, length))
    return;

  // payload is an order: 0 to 99
  if (length < 1 || length > 2)
    return;
  uint8_t order = 0;
  for (unsigned int i = 0; i < length; i++)
  {
    if (payload[i] < '0' || payload[i] > '9')
      return;
    order = order * 10 + payload[i] - '0';
  }

  char commandTopic[topicSize];
  for (uint8_t i = 0; i < _filsPilotes.getCount(); i++)
  {
    getOrderTopic(commandTopic, i, true);
    if (!strcmp(topic, commandTopic))
    {
      setOrder(i, order); // publishes the new order
      return;             // topic and payload are overwritten by the publish
    }
  }
}

//------------------------------------------
bool WFP::mqttPublishHassDiscovery()
{
  // Home Assistant keeps the outputs missing from a new discovery message: first remove the ones no longer used
  // (entities with only their platform; the entities not listed are left as they are)
  if (_hassCleanup)
  {
    String deviceId(F(CUSTOM_APP_MODEL "_"));
    deviceId += WifiMan::getMacAddress();
    deviceId.replace(":", "");

    JsonDocument json;
    json[F("dev")][F("ids")] = deviceId;
    json[F("o")][F("name")] = F(CUSTOM_APP_MODEL);
    char fpKey[4] = "FP1";
    for (uint8_t i = _filsPilotes.getCount(); i < FilsPilotes::MAX_COUNT; i++)
    {
      fpKey[2] = '1' + i;
      json[F("cmps")][fpKey][F("p")] = F("select");
    }

    String topic(_ha.mqtt.hassDiscoveryPrefix);
    topic += F("/device/");
    topic += deviceId;
    topic += F("/config");
    // not retained: the complete message follows
    if (!_mqttMan.publish(topic.c_str(), json))
      return false;
    _hassCleanup = false;
  }

  // main device only (Core, WiFi and WFP entities)
  String uniqueIdPrefix;
  return mqttPublishHassMainDevice(_mqttMan, _ha.mqtt.hassDiscoveryPrefix, uniqueIdPrefix);
}

//------------------------------------------
// Unique id suffixes are in RAM: FPSTR is only a cast, and flash functions also read RAM
void WFP::mqttAddHassEntities(HassDevice &hassDevice)
{
  JsonDocument json;
  char topic[topicSize];

  // order of each output (same names and orders as the Overview page)
  char fpKey[4] = "FP1";
  for (uint8_t i = 0; i < _filsPilotes.getCount(); i++)
  {
    fpKey[2] = '1' + i;
    deserializeJson(json, F("{"
                            "\"command_template\":\"{{ {'Confort':51,'Confort-1':41,'Confort-2':31,'Eco':21,'Hors Gel':11,'Arrêt':1}[value] }}\","
                            "\"icon\":\"mdi:radiator\","
                            "\"options\":[\"Confort\",\"Confort-1\",\"Confort-2\",\"Eco\",\"Hors Gel\",\"Arrêt\"]"
                            "}"));
    json[F("default_entity_id")] = String(F("select." CUSTOM_APP_MODEL "_")) + fpKey;
    json[F("object_id")] = String(F(CUSTOM_APP_MODEL "_")) + fpKey;
    json[F("name")] = _fpNames[i][0] ? _fpNames[i] : fpKey;
    getOrderTopic(topic, i, true);
    json[F("command_topic")] = topic;
    getOrderTopic(topic, i, false);
    json[F("state_topic")] = topic;

    String valueTemplate(F("{% set o = "));
    if (_ha.mqtt.type == HaMqttType::GenericJson)
      valueTemplate += F("value_json.");
    valueTemplate += _ha.mqtt.type == HaMqttType::GenericJson ? fpKey : "value";
    valueTemplate += F(" | int %}{{ 'Arrêt' if o <= 10 else 'Hors Gel' if o <= 20 else 'Eco' if o <= 30"
                       " else 'Confort-2' if o <= 40 else 'Confort-1' if o <= 50 else 'Confort' }}");
    json[F("value_template")] = valueTemplate;
    hassDevice.addEntity(json, F("select"), FPSTR(fpKey));
  }

  // MCP23017 (only on a WFP8): the values are in the status only when there is something to report
  if (!_filsPilotes.isWFP1())
  {
    deserializeJson(json, F("{"
                            "\"default_entity_id\":\"binary_sensor." CUSTOM_APP_MODEL "_mcp_problem\","
                            "\"device_class\":\"problem\","
                            "\"entity_category\":\"diagnostic\","
                            "\"name\":\"MCP23017 Problem\","
                            "\"object_id\":\"" CUSTOM_APP_MODEL "_mcp_problem\","
                            "\"state_topic\":\"~/App\","
                            "\"value_template\":\"{{ iif(value_json.mcpfailed | default(false), 'ON', 'OFF') }}\""
                            "}"));
    hassDevice.addEntity(json, F("binary_sensor"), F("McpProblem"));

    deserializeJson(json, F("{"
                            "\"default_entity_id\":\"sensor." CUSTOM_APP_MODEL "_mcp_resets\","
                            "\"entity_category\":\"diagnostic\","
                            "\"icon\":\"mdi:restart-alert\","
                            "\"name\":\"MCP23017 Resets\","
                            "\"object_id\":\"" CUSTOM_APP_MODEL "_mcp_resets\","
                            "\"state_topic\":\"~/App\","
                            "\"value_template\":\"{{ value_json.mcpresets | default(0) }}\""
                            "}"));
    hassDevice.addEntity(json, F("sensor"), F("McpResets"));
  }

  // temperature sensors (none on a WFP8)
  char romCode[17];
  for (const DS18B20Bus::Sensor &sensor : _ds18b20Bus.getSensors())
  {
    sensor.getRomCodeString(romCode);
    deserializeJson(json, F("{"
                            "\"device_class\":\"temperature\","
                            "\"state_class\":\"measurement\","
                            "\"suggested_display_precision\":1,"
                            "\"unit_of_measurement\":\"°C\""
                            "}"));
    json[F("default_entity_id")] = String(F("sensor." CUSTOM_APP_MODEL "_")) + romCode;
    json[F("object_id")] = String(F(CUSTOM_APP_MODEL "_")) + romCode;
    json[F("name")] = String(F("Temperature ")) + romCode;
    // failed readings are not published: unavailable after 3 of them
    json[F("expire_after")] = _ha.uploadPeriod * 3 + 10;
    getTemperatureTopic(topic, romCode);
    json[F("state_topic")] = topic;
    // always sent: Home Assistant keeps using the previous template when it is no longer sent (MQTT type changed)
    json[F("value_template")] = F("{{ value }}");
    if (_ha.mqtt.type == HaMqttType::GenericJson)
      json[F("value_template")] = String(F("{{ value_json['")) + romCode + F("'] | default('None') }}"); // failed reading: unknown
    hassDevice.addEntity(json, F("sensor"), FPSTR(romCode));
  }
}

//------------------------------------------
void WFP::runMqtt()
{
  // connecting to the broker and requesting GitHub block the loop for a few seconds: not during a Confort-1/-2 signal
  bool confortSignalActive = _filsPilotes.isConfortSignalActive();
  if (confortSignalActive && !_mqttMan.connected())
    return;

  _mqttMan.loop();

  // publish Home Assistant discovery data when requested, then the states
  if (_mqttHassDiscovery.needPublish() && mqttPublishHassDiscovery())
  {
    _mqttHassDiscovery.published();
    _needPublish = true;
    publishTemperatures(); // not retained
  }

  // publish Core, WiFi and WFP status every upload period
  if (millis() - _lastPublishMillis >= _ha.uploadPeriod * 1000UL)
  {
    _lastPublishMillis += _ha.uploadPeriod * 1000UL;
    _needPublish = true;
  }

  if (_needPublish && _mqttMan.connected())
  {
    _needPublish = false;
    mqttPublishAllStatus(_mqttMan);
  }

  // publish update information when requested and once a day
  if (!confortSignalActive)
    _mqttUpdate.run(_mqttMan);
}

//------------------------------------------
// Sends the status to the opened web pages
void WFP::broadcastStatus()
{
  JsonDocument json;
  fillStatusJSON(json);
  _sse.broadcast(json);
}

//------------------------------------------
// Used to initialize configuration properties to default values
void WFP::setConfigDefaultValues()
{
  _fpCount = FilsPilotes::MAX_COUNT;
  for (char *name : _fpNames)
    name[0] = 0;

  _ha.protocol = HaProtocol::Disabled;
  _ha.hostname[0] = 0;
  _ha.uploadPeriod = 60;

  _ha.mqtt.type = HaMqttType::GenericCategorized;
  _ha.mqtt.port = 1883;
  _ha.mqtt.username[0] = 0;
  _ha.mqtt.password[0] = 0;
  strcpy_P(_ha.mqtt.baseTopic, PSTR("$model$"));
  _ha.mqtt.hassDiscoveryEnabled = true;
  strcpy_P(_ha.mqtt.hassDiscoveryPrefix, PSTR("homeassistant"));
}

//------------------------------------------
// Parse JSON object into configuration properties
bool WFP::parseConfigJSON(JsonVariant json, bool fromWebPage /* = false */)
{
  parseField(json[F("fpcount")], _fpCount);

  char key[5] = "fp1n";
  for (uint8_t i = 0; i < FilsPilotes::MAX_COUNT; i++)
  {
    key[2] = '1' + i;
    parseField(json[key], _fpNames[i]);
  }

  parseField(json[F("haproto")], _ha.protocol);
  parseField(json[F("hahost")], _ha.hostname);
  parseField(json[F("haupperiod")], _ha.uploadPeriod);

  parseField(json[F("hamtype")], _ha.mqtt.type);
  parseField(json[F("hamport")], _ha.mqtt.port);
  parseField(json[F("hamu")], _ha.mqtt.username);
  parseSecret(json[F("hamp")], _ha.mqtt.password, fromWebPage);
  parseField(json[F("hamgbt")], _ha.mqtt.baseTopic);
  parseField(json[F("hamhassde")], _ha.mqtt.hassDiscoveryEnabled);
  parseField(json[F("hamhassdp")], _ha.mqtt.hassDiscoveryPrefix);

  return true;
}

//------------------------------------------
void WFP::validateConfig()
{
  if (_fpCount != 4)
    _fpCount = FilsPilotes::MAX_COUNT;

  if (_ha.uploadPeriod < 15)
    _ha.uploadPeriod = 15;

  if (_ha.mqtt.type > HaMqttType::GenericCategorized)
    _ha.mqtt.type = HaMqttType::GenericCategorized;

  if (!_ha.mqtt.port)
    _ha.mqtt.port = 1883;

  if (_ha.protocol != HaProtocol::Mqtt || !_ha.hostname[0] || !_ha.mqtt.baseTopic[0])
    _ha.protocol = HaProtocol::Disabled;
}

//------------------------------------------
// Generate JSON from configuration properties
void WFP::fillConfigJSON(JsonVariant json, bool forSaveFile /* = false */)
{
  // for the web page only: board detected
  if (!forSaveFile)
    json[F("wfp1")] = _filsPilotes.isWFP1();

  json[F("fpcount")] = _fpCount;

  char key[5] = "fp1n";
  for (uint8_t i = 0; i < FilsPilotes::MAX_COUNT; i++)
  {
    key[2] = '1' + i;
    json[key] = _fpNames[i];
  }

  json[F("haproto")] = static_cast<uint8_t>(_ha.protocol);
  json[F("hahost")] = _ha.hostname;
  json[F("haupperiod")] = _ha.uploadPeriod;

  json[F("hamtype")] = static_cast<uint8_t>(_ha.mqtt.type);
  json[F("hamport")] = _ha.mqtt.port;
  json[F("hamu")] = _ha.mqtt.username;
  fillSecret(json, F("hamp"), _ha.mqtt.password, forSaveFile);
  json[F("hamgbt")] = _ha.mqtt.baseTopic;
  json[F("hamhassde")] = _ha.mqtt.hassDiscoveryEnabled;
  json[F("hamhassdp")] = _ha.mqtt.hassDiscoveryPrefix;
}

//------------------------------------------
// Generate JSON of application status
void WFP::fillStatusJSON(JsonVariant json)
{
  fillOrdersJSON(json[F("liveData")].to<JsonObject>());

  if (_filsPilotes.isMcpFailed())
    json[F("mcpfailed")] = true;
  if (_filsPilotes.getMcpResetCount())
    json[F("mcpresets")] = _filsPilotes.getMcpResetCount();

  if (_filsPilotes.isWFP1())
  {
    JsonObject temperatures = json[F("at")].to<JsonObject>();
    char romCode[17];
    for (const DS18B20Bus::Sensor &sensor : _ds18b20Bus.getSensors())
    {
      sensor.getRomCodeString(romCode);
      if (isnan(sensor.temperature))
        temperatures[romCode] = F("NaN");
      else
        temperatures[romCode] = serialized(String(sensor.temperature, 2));
    }
  }

  if (_mqttMan.enabled())
  {
    json[F("hamqttstatus")] = _mqttMan.getStateString();
    _mqttMan.fillStatusJSON(json);
  }
}

//------------------------------------------
// code to execute during initialization and reinitialization of the app
bool WFP::appInit(bool reInit /* = false */)
{
  if (!reInit)
  {
    pinMode(LED_RED_PIN, OUTPUT);
    pinMode(LED_GREEN_PIN, OUTPUT);
    setStatusLed(LedState::Error);

    uint8_t orders[FilsPilotes::MAX_COUNT];
    loadOrders(orders);
    _filsPilotes.begin(orders, _fpCount);
  }
  else
  {
    uint8_t oldCount = _filsPilotes.getCount();
    _filsPilotes.setCount(_fpCount);
    if (_filsPilotes.getCount() != oldCount)
      _hassCleanup = _filsPilotes.getCount() < oldCount;
  }

  // on a WFP8, the 1-Wire pin is used by the Teleinfo input
  if (_filsPilotes.isWFP1())
  {
    _ds18b20Bus.setupSensors();
    startConvert();
  }

  _mqttMan.begin(_ha.protocol == HaProtocol::Mqtt, _ha.hostname, _ha.mqtt.port, _ha.mqtt.username, _ha.mqtt.password, _ha.mqtt.baseTopic, [this](bool)
                 { mqttConnectedCallback(); }, [this](char *topic, uint8_t *payload, unsigned int length)
                 { mqttMessageCallback(topic, payload, length); }, [this]()
                 { broadcastStatus(); });

  // restart the publish period
  _lastPublishMillis = millis();

  // publish update information (init and reinit) and restart the daily period
  _mqttUpdate.request();

  // opened pages: number of outputs or MQTT may have changed
  if (reInit)
    broadcastStatus();

  return true;
}

//------------------------------------------
// code to register web request answer to the web server
void WFP::appInitWebServer(WebServer &server)
{
  server.on(F("/getFP"), HTTP_GET, [this, &server]()
            {
              SERVER_KEEPALIVE_FALSE()
              JsonDocument json;
              fillStatusJSON(json);
              server.sendHeader(F("Cache-Control"), F("no-cache"));
              server.setContentLength(measureJson(json));
              server.send(200, F("application/json"), "");
              { auto client = server.client(); serializeJson(json, client); } });

  // /setFP?FP1=51&FP2=21
  server.on(F("/setFP"), HTTP_GET, [this, &server]()
            {
              SERVER_KEEPALIVE_FALSE()
              bool found = false;
              char name[4] = "FP1";
              for (uint8_t i = 0; i < _filsPilotes.getCount(); i++)
              {
                name[2] = '1' + i;
                const String &value = server.arg(name);
                // 1 or 2 digits
                if (!value.length() || value.length() > 2 || !isDigit(value[0]) || (value.length() == 2 && !isDigit(value[1])))
                  continue;
                found = true;
                setOrder(i, value.toInt());
              }

              if (found)
                server.send(200);
              else
                server.send(400, F("text/html"), F("No valid order received")); });

  if (_filsPilotes.isWFP1())
  {
    // list of temperature sensors
    server.on(F("/getL"), HTTP_GET, [this, &server]()
              {
                SERVER_KEEPALIVE_FALSE()
                JsonDocument json;
                JsonArray list = json[F("TemperatureSensorList")].to<JsonArray>();
                char romCode[17];
                for (const DS18B20Bus::Sensor &sensor : _ds18b20Bus.getSensors())
                {
                  sensor.getRomCodeString(romCode);
                  list.add(romCode);
                }
                server.setContentLength(measureJson(json));
                server.send(200, F("application/json"), "");
                { auto client = server.client(); serializeJson(json, client); } });

    // temperature of a sensor: /getT?ROMCode=28ff0123456789ab
    server.on(F("/getT"), HTTP_GET, [this, &server]()
              {
                SERVER_KEEPALIVE_FALSE()
                const String &romCode = server.arg(F("ROMCode"));
                if (romCode.length() != 16)
                {
                  server.send(400, F("text/html"), F("No valid request received"));
                  return;
                }

                const DS18B20Bus::Sensor *sensor = _ds18b20Bus.findSensor(romCode.c_str());
                if (!sensor || isnan(sensor->temperature))
                {
                  server.send(500, F("text/html"), F("Read sensor failed"));
                  return;
                }

                String body(F("{\"Temperature\": "));
                body += String(sensor->temperature, 2);
                body += '}';
                server.send(200, F("application/json"), body); });
  }

  // this API is used by clients without authentication
  allowAnonymous(F("/getFP"));
  allowAnonymous(F("/setFP"));
  allowAnonymous(F("/getL"));
  allowAnonymous(F("/getT"));

  _sse.init(getAppIdChar(), server);
}

//------------------------------------------
void WFP::appRun()
{
  if (_mqttMan.enabled())
    runMqtt();

  _filsPilotes.run();
  if (_filsPilotes.isMcpFailed() != _mcpFailedSent || _filsPilotes.getMcpResetCount() != _mcpResetCountSent)
  {
    _mcpFailedSent = _filsPilotes.isMcpFailed();
    _mcpResetCountSent = _filsPilotes.getMcpResetCount();
    _needPublish = true;
    broadcastStatus();
  }

  if (_filsPilotes.isWFP1())
    runTemperatures();

  runSaveOrders();

  runStatusLed();

  _sse.loop();
}

//------------------------------------------
// Constructor
WFP::WFP() : Application(CustomApp) {}

//------------------------------------------
// Custom Application object, used by Main.cpp only through Application
static WFP custom;
Application &customApp = custom;
