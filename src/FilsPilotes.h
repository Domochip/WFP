#ifndef FilsPilotes_h
#define FilsPilotes_h

#include "Main.h"

/*
  Orders :
  - 0-10 : Arrêt
  - 11-20 : Hors Gel
  - 21-30 : Eco
  - 31-40 : Confort-2
  - 41-50 : Confort-1
  - 51-99 : Confort
*/

// Drives the outputs of the WFP1 (optocouplers on GPIO) and WFP8 (optocouplers on a MCP23017) boards
class FilsPilotes
{
public:
  static constexpr uint8_t MAX_COUNT = 8;
  static constexpr uint8_t MAX_ORDER = 99;
  static constexpr uint8_t DEFAULT_ORDER = 51; // Confort: no signal, like a disconnected output

  // detects the board, then applies orders (MAX_COUNT values)
  void begin(const uint8_t *orders, uint8_t count);
  bool isWFP1() const { return _wfp1; }
  // WFP8 only
  bool isMcpFailed() const { return _mcpFailed; }            // MCP23017 not responding, orders not applied
  uint16_t getMcpResetCount() const { return _mcpResetCount; } // MCP23017 resets found (and repaired) since startup

  // number of Fils Pilotes used: always 1 on a WFP1, unused outputs send no signal
  void setCount(uint8_t count);
  uint8_t getCount() const { return _count; }

  // fp is zero based, returns true if the order changed
  bool setOrder(uint8_t fp, uint8_t order);
  uint8_t getOrder(uint8_t fp) const { return _orders[fp]; }
  const uint8_t *getOrders() const { return _orders; }

  void run(); // Confort-1/-2 signals, MCP23017 check
  // a Confort-1/-2 signal is in progress: the loop must not be blocked (its length is the order)
  bool isConfortSignalActive() const;

private:
  enum class Mode : uint8_t
  {
    Arret,
    HorsGel,
    Eco,
    Confort2,
    Confort1,
    Confort
  };

  // what an output is sending
  enum class Step : uint8_t
  {
    Steady,     // the order (all except Confort-1/-2)
    Transition, // Arrêt, before the order
    Signal,     // Confort-1/-2: full signal
    Pause       // Confort-1/-2: no signal until the next one
  };

  bool _wfp1 = false;
  uint8_t _count = 0;
  uint8_t _orders[MAX_COUNT];
  uint16_t _signals = 0; // half-waves sent: bit fp*2 is the positive one, bit fp*2+1 the negative one
  bool _mcpFailed = false;
  unsigned long _mcpMillis = 0; // last check or failure of the MCP23017
  uint16_t _mcpResetCount = 0;
  Step _steps[MAX_COUNT] = {};
  unsigned long _stepMillis[MAX_COUNT]; // start of the step

  static Mode getMode(uint8_t order);
  static bool isCyclic(Mode mode) { return mode == Mode::Confort1 || mode == Mode::Confort2; }
  static bool detectWFP8();
  static bool writeMCP23017(uint8_t reg, uint16_t value);
  static bool readMCP23017(uint8_t reg, uint16_t &value);
  uint16_t getMcpOutputs() const;
  void checkMcp();
  void setMcpFailed(bool failed);

  void setStep(uint8_t fp, Step step);
  void runSteps();
  void setSignals(uint8_t fp, bool positive, bool negative);
  void writeOutputs(bool init = false);
};

#endif
