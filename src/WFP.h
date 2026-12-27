#ifndef WFP_h
#define WFP_h

#include "Main.h"
#include "base/Application.h"

class WFP : public Application
{
private:
  // -------------------- Run variables --------------------

  enum class LedState : uint8_t
  {
    Error,
    Warning,
    Good
  };
  LedState _ledState = LedState::Error;

  void runStatusLed();

  void setConfigDefaultValues() override;
  bool parseConfigJSON(JsonVariant json, bool fromWebPage = false) override;
  void fillConfigJSON(JsonVariant json, bool forSaveFile = false) override;
  void fillStatusJSON(JsonVariant json) override;
  bool appInit(bool reInit = false) override;
  void appInitWebServer(WebServer &server) override;
  void appRun() override;

public:
  WFP();
};

#endif
