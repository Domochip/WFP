#include "DS18B20Bus.h"

void DS18B20Bus::Sensor::getRomCodeString(char (&str)[17]) const
{
  for (uint8_t i = 0; i < 8; i++)
    snprintf_P(str + i * 2, 3, PSTR("%02x"), romCode[i]);
}

//------------------------------------------
bool DS18B20Bus::readScratchPad(const uint8_t *romCode, uint8_t (&data)[9])
{
  // try to read scratchpad 3 times
  for (uint8_t i = 0; i < 3; i++)
  {
    // no presence pulse: the bus is empty (data would be all 0 when shorted, with a valid CRC)
    if (!_ow.reset())
      continue;
    _ow.select(romCode);
    _ow.write(0xBE); // Read ScratchPad
    _ow.read_bytes(data, sizeof(data));

    if (OneWire::crc8(data, 8) == data[8])
      return true;
  }
  return false;
}

//------------------------------------------
void DS18B20Bus::setupSensors()
{
  uint8_t romCode[8];
  uint8_t data[9];

  _ow.reset_search();
  while (_ow.search(romCode))
  {
    // only DS1822 and DS18B20 have a configurable resolution
    if (OneWire::crc8(romCode, 7) != romCode[7] || (romCode[0] != 0x22 && romCode[0] != 0x28))
      continue;

    // already configured: Th=80°C, Tl=0°C, 12 bits resolution
    if (!readScratchPad(romCode, data) || (data[2] == 0x50 && data[3] == 0x00 && data[4] == 0x7F))
      continue;

    _ow.reset();
    _ow.select(romCode);
    _ow.write(0x4E); // Write ScratchPad
    _ow.write(0x50);
    _ow.write(0x00);
    _ow.write(0x7F);

    if (!readScratchPad(romCode, data))
      continue;

    _ow.reset();
    _ow.select(romCode);
    _ow.write(0x48); // Copy ScratchPad to the sensor EEPROM
    delay(10);
  }
}

//------------------------------------------
void DS18B20Bus::startConvert()
{
  _ow.reset();
  _ow.skip();
  _ow.write(0x44);
}

//------------------------------------------
// The bus is searched each time: sensors can be added or removed
bool DS18B20Bus::readTemperatures()
{
  std::vector<Sensor> previous;
  previous.swap(_sensors);
  bool newSensor = false;

  Sensor sensor;
  uint8_t data[9];

  _ow.reset_search();
  while (_ow.search(sensor.romCode))
  {
    if (OneWire::crc8(sensor.romCode, 7) != sensor.romCode[7] || (sensor.romCode[0] != 0x10 && sensor.romCode[0] != 0x22 && sensor.romCode[0] != 0x28))
      continue;
    _sensors.push_back(sensor);

    bool known = false;
    for (const Sensor &s : previous)
      known |= !memcmp(s.romCode, sensor.romCode, sizeof(sensor.romCode));
    newSensor |= !known;
  }

  for (Sensor &s : _sensors)
  {
    if (!readScratchPad(s.romCode, data))
    {
      s.temperature = NAN;
      continue;
    }

    int16_t raw = (data[1] << 8) | data[0];
    if (s.romCode[0] == 0x10) // DS18S20: 9 bits, "count remain" gives the 12 bits resolution
    {
      raw = raw << 3;
      if (data[7] == 0x10)
        raw = (raw & 0xFFF0) + 12 - data[6];
    }
    else // undefined low bits at lower resolutions
    {
      uint8_t cfg = data[4] & 0x60;
      if (cfg == 0x00)
        raw &= ~7;
      else if (cfg == 0x20)
        raw &= ~3;
      else if (cfg == 0x40)
        raw &= ~1;
    }
    s.temperature = raw / 16.0f;
  }
  return newSensor;
}

//------------------------------------------
const DS18B20Bus::Sensor *DS18B20Bus::findSensor(const char *romCode) const
{
  char str[17];
  for (const Sensor &s : _sensors)
  {
    s.getRomCodeString(str);
    if (!strcasecmp(str, romCode))
      return &s;
  }
  return nullptr;
}
