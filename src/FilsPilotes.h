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
  bool isWriteFailed() const { return _writeFailed; } // WFP8: MCP23017 not responding, orders not applied

  // number of Fils Pilotes used: always 1 on a WFP1, unused outputs send no signal
  void setCount(uint8_t count);
  uint8_t getCount() const { return _count; }

  // fp is zero based, returns true if the order changed
  bool setOrder(uint8_t fp, uint8_t order);
  uint8_t getOrder(uint8_t fp) const { return _orders[fp]; }
  const uint8_t *getOrders() const { return _orders; }

  void run(); // Confort-1/-2 signals, retries a failed MCP23017 write
  // a Confort-1/-2 signal is in progress: the loop must not be blocked (its length is the order)
  bool isConfortSignalActive() const { return _confortSignalActive; }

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

  bool _wfp1 = false;
  uint8_t _count = 0;
  uint8_t _orders[MAX_COUNT];
  uint16_t _signals = 0; // half-waves sent: bit fp*2 is the positive one, bit fp*2+1 the negative one
  bool _writeFailed = false;
  unsigned long _writeFailedMillis = 0;
  unsigned long _periodMillis[MAX_COUNT]; // Confort-1/-2: start of the current 5 minutes period
  uint8_t _confortSignalActive = 0;       // Confort-1/-2: signal in progress (one bit per Fil Pilote)

  static Mode getMode(uint8_t order);
  static bool detectWFP8();
  static bool writeMCP23017(uint8_t reg, uint16_t value);

  void applyOrder(uint8_t fp);
  void runSignals();
  void setSignals(uint8_t fp, bool positive, bool negative);
  void writeOutputs(bool init = false);
};

#endif
