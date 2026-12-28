#ifndef DS18B20Bus_h
#define DS18B20Bus_h

#include "Main.h"
#include <OneWire.h>
#include <vector>

// Temperature sensors (DS18B20, DS1822 and DS18S20) of a 1-Wire bus
class DS18B20Bus
{
public:
  struct Sensor
  {
    uint8_t romCode[8];
    float temperature; // NaN when the reading failed

    void getRomCodeString(char (&str)[17]) const;
  };

  static constexpr uint16_t CONVERT_MS = 800;

  DS18B20Bus(uint8_t pin) : _ow(pin) {}

  void setupSensors(); // set sensors to 12 bits resolution
  void startConvert(); // temperatures can be read CONVERT_MS later
  bool readTemperatures(); // true if a sensor was not there at the previous reading

  const std::vector<Sensor> &getSensors() const { return _sensors; }
  const Sensor *findSensor(const char *romCode) const; // nullptr if unknown

private:
  OneWire _ow;
  std::vector<Sensor> _sensors;

  bool readScratchPad(const uint8_t *romCode, uint8_t (&data)[9]);
};

#endif
