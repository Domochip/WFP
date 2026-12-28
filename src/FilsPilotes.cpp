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
static constexpr uint32_t MCP23017_CHECK_MS = 10000;
static constexpr uint32_t MCP23017_RETRY_MS = 1000;

// timings of the professional recommendation for "fil pilote" systems (LCIE 103-16, annex 4)
static constexpr uint32_t CONFORT_PERIOD_MS = 300000;
static constexpr uint32_t CONFORT1_SIGNAL_MS = 3000;
static constexpr uint32_t CONFORT2_SIGNAL_MS = 7000;
static constexpr uint32_t TRANSITION_MS = 1000; // more than 0.5s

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

// Reads a pair of registers (port A then port B)
bool FilsPilotes::readMCP23017(uint8_t reg, uint16_t &value)
{
  Wire.beginTransmission(MCP23017_ADDRESS);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(MCP23017_ADDRESS, (uint8_t)2) != 2)
    return false;
  value = Wire.read();
  value |= Wire.read() << 8;
  return true;
}

//------------------------------------------
// Optocouplers are ON when their pin is LOW
uint16_t FilsPilotes::getMcpOutputs() const
{
  uint16_t value = 0xFFFF;
  for (uint8_t i = 0; i < MAX_COUNT * 2; i++)
    if (bitRead(_signals, i))
      bitClear(value, WFP8_PINS[i]);
  return value;
}

//------------------------------------------
// After a reset of the MCP23017 alone, all its pins are inputs: no signal is sent anymore
// (its RESET pin and 3.3V are shared with the ESP8266: a reset button press or a power cut restarts both)
void FilsPilotes::checkMcp()
{
  _mcpMillis = millis();

  uint16_t directions, outputs;
  if (!readMCP23017(MCP23017_IODIRA, directions) || !readMCP23017(MCP23017_OLATA, outputs))
  {
    setMcpFailed(true);
    return;
  }
  if (directions == 0 && outputs == getMcpOutputs())
    return;

  _mcpResetCount++;
  LOG_SERIAL_PRINTLN(F("MCP23017 has been reset"));
  writeOutputs(true);
}

//------------------------------------------
void FilsPilotes::setMcpFailed(bool failed)
{
  if (failed)
    _mcpMillis = millis();
  if (failed != _mcpFailed)
    LOG_SERIAL_PRINTLN(failed ? F("MCP23017 not responding") : F("MCP23017 responding again"));
  _mcpFailed = failed;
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
    setStep(i, isCyclic(getMode(_orders[i])) ? Step::Transition : Step::Steady);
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
    setStep(i, isCyclic(getMode(_orders[i])) ? Step::Transition : Step::Steady);
  for (uint8_t i = _count; i < oldCount; i++)
  {
    _steps[i] = Step::Steady;
    setSignals(i, false, false);
  }
  writeOutputs();
}

//------------------------------------------
bool FilsPilotes::setOrder(uint8_t fp, uint8_t order)
{
  if (fp >= _count || order > MAX_ORDER || order == _orders[fp])
    return false;

  Mode mode = getMode(order);
  Mode oldMode = getMode(_orders[fp]);
  _orders[fp] = order;

  // a new order of the same mode doesn't restart the Confort-1/-2 period
  if (mode != oldMode)
  {
    // without Arrêt from and to Confort-1/-2, a radiator needs up to 5 minutes more to recognize the new order
    // (Eco is a full signal too, and the absence of signal is a part of Confort-1/-2)
    setStep(fp, isCyclic(mode) || isCyclic(oldMode) ? Step::Transition : Step::Steady);
    writeOutputs();
  }
  return true;
}

//------------------------------------------
// Starts a step (writeOutputs to be called next)
void FilsPilotes::setStep(uint8_t fp, Step step)
{
  _steps[fp] = step;
  _stepMillis[fp] = millis();

  Mode mode = getMode(_orders[fp]);
  if (step == Step::Transition)
    mode = Mode::Arret;
  else if (step == Step::Signal)
    mode = Mode::Eco; // full signal

  // Arrêt: positive only, Hors Gel: negative only, Eco: both, others: none
  setSignals(fp, mode == Mode::Arret || mode == Mode::Eco, mode == Mode::HorsGel || mode == Mode::Eco);
}

//------------------------------------------
// Starts the next step of each output when the current one is over
void FilsPilotes::runSteps()
{
  bool changed = false;
  for (uint8_t i = 0; i < _count; i++)
  {
    Step step = _steps[i];
    if (step == Step::Steady)
      continue;

    Mode mode = getMode(_orders[i]);
    uint32_t signalMs = mode == Mode::Confort1 ? CONFORT1_SIGNAL_MS : CONFORT2_SIGNAL_MS;
    uint32_t stepMs = step == Step::Transition ? TRANSITION_MS : (step == Step::Signal ? signalMs : CONFORT_PERIOD_MS - signalMs);
    if (millis() - _stepMillis[i] < stepMs)
      continue;

    if (!isCyclic(mode))
      setStep(i, Step::Steady);
    else
      setStep(i, step == Step::Signal ? Step::Pause : Step::Signal);
    changed = true;
  }

  if (changed)
    writeOutputs();
}

//------------------------------------------
bool FilsPilotes::isConfortSignalActive() const
{
  for (uint8_t i = 0; i < _count; i++)
    if (_steps[i] == Step::Signal)
      return true;
  return false;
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

  if (init)
    Wire.status(); // frees the bus if a transfer was interrupted

  setMcpFailed(!writeMCP23017(MCP23017_OLATA, getMcpOutputs()) || (init && !writeMCP23017(MCP23017_IODIRA, 0)));
}

//------------------------------------------
void FilsPilotes::run()
{
  runSteps();

  if (_wfp1)
    return;

  if (_mcpFailed)
  {
    if (millis() - _mcpMillis >= MCP23017_RETRY_MS)
      writeOutputs(true);
  }
  else if (millis() - _mcpMillis >= MCP23017_CHECK_MS)
    checkMcp();
}
