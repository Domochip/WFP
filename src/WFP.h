#ifndef WFP_h
#define WFP_h

#include "Main.h"
#include "base/MQTTMan.h"
#include "base/SSEServer.h"
#include "base/Application.h"
#include "FilsPilotes.h"
#include "DS18B20Bus.h"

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
    Generic = 0,           // /order1, /command1, /<romcode>
    GenericJson = 1,       // /order (JSON of all orders), /command1, /temperature (JSON of all sensors)
    GenericCategorized = 2 // /1/order, /1/command, /<romcode>/temperature
  };

  // -------------------- Configuration --------------------

  uint8_t _fpCount; // WFP8: 4 (without the extension) or 8
  char _fpNames[FilsPilotes::MAX_COUNT][24 + 1];

  struct
  {
    HaProtocol protocol;
    char hostname[64 + 1];
    uint16_t uploadPeriod; // module status and temperatures, in seconds

    struct
    {
      HaMqttType type;
      uint16_t port;
      char username[32 + 1];
      char password[64 + 1];
      char baseTopic[64 + 1];
      bool hassDiscoveryEnabled;
      char hassDiscoveryPrefix[32 + 1];
    } mqtt;
  } _ha;

  // -------------------- Run variables --------------------

  FilsPilotes _filsPilotes;
  bool _ordersChanged = false; // orders to be saved
  unsigned long _ordersChangedMillis = 0; // first change not saved yet
  // last MCP23017 state sent to the web pages and MQTT
  bool _mcpFailedSent = false;
  uint16_t _mcpResetCountSent = 0;

  // WFP1 only
  DS18B20Bus _ds18b20Bus{ONEWIRE_BUS_PIN};
  bool _converting = false;
  unsigned long _convertMillis = 0; // start of the last temperature conversion

  enum class LedState : uint8_t
  {
    Error,
    Warning,
    Good
  };
  LedState _ledState = LedState::Error;

  MqttUpdate _mqttUpdate;
  MqttHassDiscovery _mqttHassDiscovery;
  bool _hassCleanup = false; // fewer outputs: the unused ones must be removed from Home Assistant
  bool _needPublish = false; // module status
  unsigned long _lastPublishMillis = 0;

  MQTTMan _mqttMan;
  SSEServer _sse;

  void loadOrders(uint8_t (&orders)[FilsPilotes::MAX_COUNT]);
  void saveOrders();
  void runSaveOrders();
  void setOrder(uint8_t fp, uint8_t order);

  void startConvert();
  void runTemperatures();
  void setStatusLed(LedState state);
  void runStatusLed();

  static constexpr size_t topicSize = MQTTMan::baseTopicSize + 30; // longest: "/<16 characters romcode>/temperature"
  void getOrderTopic(char (&topic)[topicSize], uint8_t fp, bool command);
  void fillOrdersJSON(JsonObject json);
  void publishOrder(uint8_t fp);
  void getTemperatureTopic(char (&topic)[topicSize], const char *romCode);
  void publishTemperatures();
  void runMqtt();
  void mqttConnectedCallback();
  void mqttMessageCallback(char *topic, uint8_t *payload, unsigned int length);
  bool mqttPublishHassDiscovery();
  void mqttAddHassEntities(HassDevice &hassDevice) override;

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
