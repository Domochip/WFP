#ifndef Main_h
#define Main_h

#include <Arduino.h>

// Helper macros to convert a define to a string
#define STRINGIFY(x) #x
#define TOSTRING(x) STRINGIFY(x)

// ----- Should be modified for your application -----
#define CUSTOM_APP_MANUFACTURER "Domochip" // also used as Github user for OTA
#define CUSTOM_APP_MODEL "WFP"             // also used as Github repository for OTA
#define VERSION_NUMBER "3.4.1"

#define DEFAULT_AP_SSID "WirelessFP" // Default Access Point SSID
#define DEFAULT_AP_PSK "PasswordFP"  // Default Access Point Password

/*
  FilsPilotes States :
  - 0-10 : Arrêt
  - 11-20 : Hors Gel
  - 21-30 : Eco
  - 31-40 : Confort-2
  - 41-50 : Confort-1
  - 51-99 : Confort
*/

// model is 1, 4 or 8
#define MODEL_WFP 8

// Status LED (no longer driven by the base: to be done by the application)
// red GPIO14 (LOW level light UP)
// green GPIO12 (LOW level light UP)
#define STATUS_LED_SETUP pinMode(14, OUTPUT);pinMode(12, OUTPUT);
#define STATUS_LED_OFF digitalWrite(14, HIGH);digitalWrite(12, HIGH);
#define STATUS_LED_ERROR digitalWrite(14, LOW);digitalWrite(12, HIGH);
#define STATUS_LED_WARNING digitalWrite(14, LOW);digitalWrite(12, LOW);
#define STATUS_LED_GOOD digitalWrite(14, HIGH);digitalWrite(12, LOW);

// Control SSEServer code (To be used by Application if Server-sent events are needed)
#define SSE_SERVER_ENABLED 1
#define SSE_SERVER_MAX_CLIENTS 2
#define SSE_SERVER_KEEPALIVE 1

// Enable developper mode
#define DEVELOPPER_MODE 0

// Log Serial Object
#define LOG_SERIAL Serial
// Choose Log Serial Speed
#define LOG_SERIAL_SPEED 115200

// Log Serial Macros
#ifdef LOG_SERIAL
#define LOG_SERIAL_PRINT(...) LOG_SERIAL.print(__VA_ARGS__)
#define LOG_SERIAL_PRINTLN(...) LOG_SERIAL.println(__VA_ARGS__)
#define LOG_SERIAL_PRINTF(...) LOG_SERIAL.printf(__VA_ARGS__)
#define LOG_SERIAL_PRINTF_P(...) LOG_SERIAL.printf_P(__VA_ARGS__)
#else
#define LOG_SERIAL_PRINT(...)
#define LOG_SERIAL_PRINTLN(...)
#define LOG_SERIAL_PRINTF(...)
#define LOG_SERIAL_PRINTF_P(...)
#endif

// Boot in Recovery Mode when reset is pressed COUNT times, each within WINDOW seconds (0 to disable)
// #define MULTI_RESET_COUNT 3
// #define MULTI_RESET_WINDOW 5

// construct Version text
#if DEVELOPPER_MODE
#define _DEV_SUFFIX "-DEV"
#else
#define _DEV_SUFFIX ""
#endif

#ifdef DEBUG
#define _DEBUG_SUFFIX "-DEBUG"
#else
#define _DEBUG_SUFFIX ""
#endif

#define VERSION VERSION_NUMBER _DEV_SUFFIX _DEBUG_SUFFIX

#endif
