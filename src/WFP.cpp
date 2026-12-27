#include "WFP.h"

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
              server.send(200, F("text/json"), body); });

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
