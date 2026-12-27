#ifndef WFP_h
#define WFP_h

#include "Main.h"
#include "base/MQTTMan.h"
#include "base/SSEServer.h"
#include "base/Application.h"
#include "FilsPilotes.h"

class WFP : public Application
{
private:
  enum class HaProtocol : uint8_t
  {
    Disabled = 0,
    Mqtt = 1
  };

  // same types as WPalaControl
  enum class HaMqttType : uint8_t
  {
    Generic = 0,           // /order1, /command1
    GenericJson = 1,       // /order (JSON of all orders), /command1
    GenericCategorized = 2 // /1/order, /1/command
  };

  // -------------------- Configuration --------------------

  uint8_t _fpCount; // WFP8: 4 (without the extension) or 8
  char _fpNames[FilsPilotes::MAX_COUNT][24 + 1];

  struct
  {
    HaProtocol protocol;
    char hostname[64 + 1];

    struct
    {
      HaMqttType type;
      uint16_t port;
      char username[64 + 1];
      char password[64 + 1];
      char baseTopic[64 + 1];
    } mqtt;
  } _ha;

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

  MQTTMan _mqttMan;
  SSEServer _sse;

  void loadOrders(uint8_t (&orders)[FilsPilotes::MAX_COUNT]);
  void saveOrders();
  void setOrder(uint8_t fp, uint8_t order);

  void runStatusLed();

  static constexpr size_t topicSize = MQTTMan::baseTopicSize + 30; // longest: "/1/command"
  void getOrderTopic(char (&topic)[topicSize], uint8_t fp, bool command);
  void fillOrdersJSON(JsonObject json);
  void publishOrder(uint8_t fp);
  void mqttConnectedCallback();
  void mqttMessageCallback(char *topic, uint8_t *payload, unsigned int length);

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
