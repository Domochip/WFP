#include "FilsPilotes.h"
#include <Wire.h>

// WFP1: GPIO of the positive then negative half-wave optocouplers (also the I2C pins of the WFP8: SCL then SDA)
static constexpr uint8_t WFP1_PINS[2] = {5, 4};

// WFP8: 10K pull-up (Rescue header), not connected on the WFP1
static constexpr uint8_t WFP8_DETECT_PIN = 16;

// WFP8: MCP23017 pins, positive then negative half-wave of each Fil Pilote (5 to 8 are on the extension)
static constexpr uint8_t WFP8_PINS[FilsPilotes::MAX_COUNT * 2] = {0, 1, 2, 3, 4, 5, 6, 7, 15, 14, 13, 12, 11, 10, 9, 8};

static constexpr uint8_t MCP23017_ADDRESS = 0x20;
static constexpr uint8_t MCP23017_IODIRA = 0x00;
static constexpr uint8_t MCP23017_OLATA = 0x14;

static constexpr uint32_t CONFORT_PERIOD_MS = 300000;
static constexpr uint32_t CONFORT1_SIGNAL_MS = 3000;
static constexpr uint32_t CONFORT2_SIGNAL_MS = 7000;

FilsPilotes::Mode FilsPilotes::getMode(uint8_t order)
{
  if (order <= 10)
    return Mode::Arret;
  if (order <= 20)
    return Mode::HorsGel;
  if (order <= 30)
    return Mode::Eco;
  if (order <= 40)
    return Mode::Confort2;
  if (order <= 50)
    return Mode::Confort1;
  return Mode::Confort;
}

//------------------------------------------
// Only the WFP8 has a pull-up on this pin (Rescue jumper must not be fitted: the pin would be LOW like on a WFP1)
bool FilsPilotes::detectWFP8()
{
  pinMode(WFP8_DETECT_PIN, INPUT_PULLDOWN_16);
  delay(10);
  bool pullUp = digitalRead(WFP8_DETECT_PIN) == HIGH;
  pinMode(WFP8_DETECT_PIN, INPUT);
  return pullUp;
}

//------------------------------------------
// Writes a pair of registers (port A then port B)
bool FilsPilotes::writeMCP23017(uint8_t reg, uint16_t value)
{
  Wire.beginTransmission(MCP23017_ADDRESS);
  Wire.write(reg);
  Wire.write((uint8_t)(value & 0xFF));
  Wire.write((uint8_t)(value >> 8));
  return Wire.endTransmission() == 0;
}

//------------------------------------------
void FilsPilotes::begin(const uint8_t *orders, uint8_t count)
{
  _wfp1 = !detectWFP8();
  LOG_SERIAL_PRINT(_wfp1 ? F("WFP1 board ") : F("WFP8 board "));
  if (!_wfp1)
    Wire.begin();

  _count = _wfp1 ? 1 : count;
  for (uint8_t i = 0; i < MAX_COUNT; i++)
    _orders[i] = orders[i] <= MAX_ORDER ? orders[i] : DEFAULT_ORDER;

  // values are set before the pins become outputs: no wrong signal at startup
  for (uint8_t i = 0; i < _count; i++)
    applyOrder(i);
  writeOutputs(true);
}

//------------------------------------------
void FilsPilotes::setCount(uint8_t count)
{
  if (_wfp1 || count == _count)
    return;

  uint8_t oldCount = _count;
  _count = count;
  for (uint8_t i = oldCount; i < _count; i++)
    applyOrder(i);
  for (uint8_t i = _count; i < oldCount; i++)
  {
    stopTickers(i);
    setSignals(i, false, false);
  }
  writeOutputs();
}

//------------------------------------------
bool FilsPilotes::setOrder(uint8_t fp, uint8_t order)
{
  if (fp >= _count || order > MAX_ORDER || order == _orders[fp])
    return false;

  bool sameMode = getMode(order) == getMode(_orders[fp]);
  _orders[fp] = order;

  // a new order of the same mode doesn't restart the Confort-1/-2 period
  if (!sameMode)
  {
    applyOrder(fp);
    writeOutputs();
  }
  return true;
}

//------------------------------------------
// Prepares the signal of the current order (writeOutputs to be called next)
void FilsPilotes::applyOrder(uint8_t fp)
{
  stopTickers(fp);

  Mode mode = getMode(_orders[fp]);
  // Arrêt: positive only, Hors Gel: negative only, Eco: both, others: none
  setSignals(fp, mode == Mode::Arret || mode == Mode::Eco, mode == Mode::HorsGel || mode == Mode::Eco);

  // Tickers are "scheduled accurate": called from the main context (I2C allowed) at the next yield(),
  // so the length of the signal stays right even if the loop is blocked by a network access
  if (mode == Mode::Confort1 || mode == Mode::Confort2)
    _periodTickers[fp].attach_ms_scheduled_accurate(CONFORT_PERIOD_MS, [this, fp]()
                                                    { startSignal(fp); });
}

void FilsPilotes::stopTickers(uint8_t fp)
{
  _periodTickers[fp].detach();
  _signalTickers[fp].detach();
}

//------------------------------------------
// Confort-1/-2: full signal during 3s/7s
void FilsPilotes::startSignal(uint8_t fp)
{
  Mode mode = getMode(_orders[fp]);
  // already scheduled when the order or the count changed
  if (fp >= _count || (mode != Mode::Confort1 && mode != Mode::Confort2))
    return;

  setSignals(fp, true, true);
  writeOutputs();
  // stopped by its first call (no "once" version of this kind of Ticker)
  _signalTickers[fp].attach_ms_scheduled_accurate(mode == Mode::Confort1 ? CONFORT1_SIGNAL_MS : CONFORT2_SIGNAL_MS, [this, fp]()
                                                  { endSignal(fp); });
}

void FilsPilotes::endSignal(uint8_t fp)
{
  _signalTickers[fp].detach();

  Mode mode = getMode(_orders[fp]);
  if (fp >= _count || (mode != Mode::Confort1 && mode != Mode::Confort2))
    return;

  setSignals(fp, false, false);
  writeOutputs();
}

//------------------------------------------
void FilsPilotes::setSignals(uint8_t fp, bool positive, bool negative)
{
  bitWrite(_signals, fp * 2, positive);
  bitWrite(_signals, fp * 2 + 1, negative);
}

//------------------------------------------
// Optocouplers are ON when their pin is LOW. init: also configures the pins as outputs
void FilsPilotes::writeOutputs(bool init /* = false */)
{
  if (_wfp1)
  {
    for (uint8_t i = 0; i < 2; i++)
    {
      digitalWrite(WFP1_PINS[i], bitRead(_signals, i) ? LOW : HIGH);
      if (init)
        pinMode(WFP1_PINS[i], OUTPUT);
    }
    return;
  }

  uint16_t value = 0xFFFF;
  for (uint8_t i = 0; i < MAX_COUNT * 2; i++)
    if (bitRead(_signals, i))
      bitClear(value, WFP8_PINS[i]);

  if (init)
    Wire.status(); // frees the bus if a transfer was interrupted

  bool failed = !writeMCP23017(MCP23017_OLATA, value) || (init && !writeMCP23017(MCP23017_IODIRA, 0));
  if (failed)
    _writeFailedMillis = millis();
  if (failed != _writeFailed)
    LOG_SERIAL_PRINTLN(failed ? F("MCP23017 not responding") : F("MCP23017 responding again"));
  _writeFailed = failed;
}

//------------------------------------------
void FilsPilotes::run()
{
  if (_writeFailed && millis() - _writeFailedMillis >= 1000)
    writeOutputs(true);
}
