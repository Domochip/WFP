#ifndef WFP_h
#define WFP_h

#include "Main.h"
#include "base/SSEServer.h"
#include "base/Application.h"
#include "FilsPilotes.h"

class WFP : public Application
{
private:
  // -------------------- Configuration --------------------

  uint8_t _fpCount; // WFP8: 4 (without the extension) or 8
  char _fpNames[FilsPilotes::MAX_COUNT][24 + 1];

  // -------------------- Run variables --------------------

  FilsPilotes _filsPilotes;
  bool _writeFailedSent = false; // last state sent to the web pages

  enum class LedState : uint8_t
  {
    Error,
    Warning,
    Good
  };
  LedState _ledState = LedState::Error;

  SSEServer _sse;

  void loadOrders(uint8_t (&orders)[FilsPilotes::MAX_COUNT]);
  void saveOrders();
  void setOrder(uint8_t fp, uint8_t order);

  void runStatusLed();

  void broadcastStatus();

  void setConfigDefaultValues() override;
  bool parseConfigJSON(JsonVariant json, bool fromWebPage = false) override;
  void validateConfig() override;
  void fillConfigJSON(JsonVariant json, bool forSaveFile = false) override;
  void fillStatusJSON(JsonVariant json) override;
  bool appInit(bool reInit = false) override;
  void appInitWebServer(WebServer &server) override;
  void appRun() override;

public:
  WFP();
};

#endif
