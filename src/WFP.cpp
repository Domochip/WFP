#include "WFP.h"

static constexpr uint16_t DEFAULT_CONVERT_PERIOD = 30; // seconds, without MQTT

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

//------------------------------------------
// fp is zero based
void WFP::setOrder(uint8_t fp, uint8_t order)
{
  if (!_filsPilotes.setOrder(fp, order))
    return;

  publishOrder(fp);
  saveOrders();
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
    _ds18b20Bus.readTemperatures();
    publishTemperatures();
    broadcastStatus();
    return;
  }

  uint16_t period = _ha.protocol == HaProtocol::Disabled ? DEFAULT_CONVERT_PERIOD : _ha.uploadPeriod;
  if (elapsed >= period * 1000UL)
    startConvert();
}

//------------------------------------------
// Red at startup, orange when the WiFi network is lost, green when connected (or Access Point only)
void WFP::runStatusLed()
{
  LedState state = (WiFi.isConnected() || WiFi.getMode() == WIFI_AP) ? LedState::Good : LedState::Warning;
  if (state == _ledState)
    return;
  _ledState = state;

  if (state == LedState::Good)
  {
    STATUS_LED_GOOD
  }
  else
  {
    STATUS_LED_WARNING
  }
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

    if (_ha.mqtt.type == HaMqttType::GenericCategorized)
      snprintf_P(topic, sizeof(topic), PSTR("%s/%s/temperature"), _mqttMan.getBaseTopic(), romCode);
    else
      snprintf_P(topic, sizeof(topic), PSTR("%s/%s"), _mqttMan.getBaseTopic(), romCode);
    _mqttMan.publish(topic, payload);
  }

  if (json.size())
  {
    snprintf_P(topic, sizeof(topic), PSTR("%s/temperature"), _mqttMan.getBaseTopic());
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
  broadcastStatus();
}

//------------------------------------------
void WFP::mqttMessageCallback(char *topic, uint8_t *payload, unsigned int length)
{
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
}

//------------------------------------------
// Generate JSON of application status
void WFP::fillStatusJSON(JsonVariant json)
{
  fillOrdersJSON(json[F("liveData")].to<JsonObject>());

  if (_filsPilotes.isWriteFailed())
    json[F("mcpfailed")] = true;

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
    STATUS_LED_SETUP
    STATUS_LED_ERROR

    uint8_t orders[FilsPilotes::MAX_COUNT];
    loadOrders(orders);
    _filsPilotes.begin(orders, _fpCount);
  }
  else
    _filsPilotes.setCount(_fpCount);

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
              String body;
              serializeJson(json, body);
              server.sendHeader(F("Cache-Control"), F("no-cache"));
              server.send(200, F("application/json"), body); });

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
                String body;
                serializeJson(json, body);
                server.send(200, F("application/json"), body); });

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
    _mqttMan.loop();

  _filsPilotes.run();
  if (_filsPilotes.isWriteFailed() != _writeFailedSent)
  {
    _writeFailedSent = !_writeFailedSent;
    broadcastStatus();
  }

  if (_filsPilotes.isWFP1())
    runTemperatures();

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
