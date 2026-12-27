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

  return true;
}

//------------------------------------------
void WFP::validateConfig()
{
  if (_fpCount != 4)
    _fpCount = FilsPilotes::MAX_COUNT;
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
}

//------------------------------------------
// Generate JSON of application status
void WFP::fillStatusJSON(JsonVariant json)
{
  JsonObject liveData = json[F("liveData")].to<JsonObject>();
  char key[4] = "FP1";
  for (uint8_t i = 0; i < _filsPilotes.getCount(); i++)
  {
    key[2] = '1' + i;
    liveData[key] = _filsPilotes.getOrder(i);
  }

  if (_filsPilotes.isWriteFailed())
    json[F("mcpfailed")] = true;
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
  {
    _filsPilotes.setCount(_fpCount);
    broadcastStatus();
  }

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
