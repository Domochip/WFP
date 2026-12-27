#include "WFP.h"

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
// Used to initialize configuration properties to default values
void WFP::setConfigDefaultValues()
{
}

//------------------------------------------
// Parse JSON object into configuration properties
bool WFP::parseConfigJSON(JsonVariant json, bool fromWebPage /* = false */)
{
  return true;
}

//------------------------------------------
// Generate JSON from configuration properties
void WFP::fillConfigJSON(JsonVariant json, bool forSaveFile /* = false */)
{
}

//------------------------------------------
// Generate JSON of application status
void WFP::fillStatusJSON(JsonVariant json)
{
}

//------------------------------------------
// code to execute during initialization and reinitialization of the app
bool WFP::appInit(bool reInit /* = false */)
{
  if (!reInit)
  {
    STATUS_LED_SETUP
    STATUS_LED_ERROR
  }

  return true;
}

//------------------------------------------
// code to register web request answer to the web server
void WFP::appInitWebServer(WebServer &server)
{
}

//------------------------------------------
void WFP::appRun()
{
  runStatusLed();
}

//------------------------------------------
// Constructor
WFP::WFP() : Application(CustomApp) {}

//------------------------------------------
// Custom Application object, used by Main.cpp only through Application
static WFP custom;
Application &customApp = custom;
