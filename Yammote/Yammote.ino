/******************************************************************************
This program is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License
as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied
warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License along with this program.  If not, see
<http://www.gnu.org/licenses/>.

This script is part of the Yammote project, a Wi-Fi remote control for Yamaha surround-sound processors.
https://github.com/greiginsydney/yammote
https://greiginsydney.com/yammote
https://yammote.com

The Yammote started as a completely hand-coded project, but the power-on code (that checks and powers up your selected zone if it's 
not already turned on) was added by Claude.ai.

References:
Wolfgang Ewold's "ADXL345_WE" Accelerometer library: https://github.com/wollewald/ADXL345_WE
https://www.analog.com/media/en/technical-documentation/data-sheets/ADXL345.pdf
https://randomnerdtutorials.com/esp32-deep-sleep-arduino-ide-wake-up-sources/
Suppressing println when deployed: https://forum.arduino.cc/t/why-the-code-using-serial-println-compiles-without-serial-begin/413929/9
YamahaExtendedControl Protocol: https://github.com/honnel/yamaha-commands
*/
/*****************************************************************************/

// #define DEBUGMODE        // Comment-out in production - if it's present it will SERIOUSLY slow every wake-up

#ifdef DEBUGMODE
  #define DEBUG_PRINTLN(x) Serial.println(x)  //HWCDCSerial.println(x)
  #define DEBUG_PRINTLN_XY(x, y) Serial.println(x, y)  //HWCDCSerial.println(x)
#else
  #define DEBUG_PRINTLN(x)
  #define DEBUG_PRINTLN_XY(x, y)
#endif

//Libraries.
//#include <Wire.h> Already included in the ADXL345_WE library
#include <WiFi.h>
#include <HTTPClient.h>
#include <ADXL345_WE.h>
#include <ArduinoJson.h>     // To decode the responses from the Yamaha
#include "driver/rtc_io.h"   // Used for sleep/wakeup: woken by the accelerometer


// Un-comment these and where they appear in connectWiFi for static IP:
// IPAddress staticIP(10,10,10,10);        // Static IP address (comma delimited)
// IPAddress gateway(10,10,10,1);          // Gateway address (comma delimited)
// IPAddress subnet(255,255,255,0);        // Netmask address (comma delimited)


//////////////////////////////////
//        Pin Definitions       //
//////////////////////////////////
#define BUTTON_UP     1 // D0  = GPIO1
#define BUTTON_MUTE   2 // D1  = GPIO2
#define BUTTON_DOWN   3 // D2  = GPIO3
#define INTERRUPT_PIN 4 // D3  = GPIO4 - wired to INT1 on the ADXL345
//      SDA           5 // D4  = GPIO5 - mapped in software, no need to declare here.
//      SCL           6 // D5  = GPIO6 -  "
#define UNUSED_D6    43 // D6  = GPIO43 - saved for later
#define UNUSED_D7    44 // D7  = GPIO44 -  "
#define ZONE_SWITCH   7 // D8  = GPIO7
#define BATTERY_SENSE 8 // D9  = GPIO10
#define PCB_LED       9 // D10 = GPIO9

#define LED_ON  LOW     // Makes the code more legible, as the PCB_LED is on when the pin is 'OFF'
#define LED_OFF HIGH    //
#define WAKEUP_GPIO GPIO_NUM_4     // The ESP32 needs the 'wake on interrupt' pin defined and specified like this
#define ADXL345_I2CADDR 0x53       // 0x53 if SDO = LOW, 0x1D if SDO = HIGH


//////////////////////////////////
//    CONSTANTS  DECLARATION    //
//////////////////////////////////
// My Wi-Fi settings.
const char* SSID = "TODO";                           // Your Wi-Fi SSID
const char* PASSWORD = "TODO";                       // Your Wi-Fi password
const char* HOSTNAME = "yammote";                    // Your device hostname  (for the Wi-Fi to pass to DHCP)

// Server values
// These will be glued together as required at run-time
const char* SERVERNAME = "http://TODO/YamahaExtendedControl/v1/"; // Zone will be added later. Syntax = ../v1/main/.. or ../v1/zone2/.."
const char* getStatus  = "getStatus";
const char* powerOn    = "setPower?power=on";
const char* muteOn     = "setMute?enable=true";
const char* muteOff    = "setMute?enable=false";
const char* volumeUp   = "setVolume?volume=up&step=";
const char* volumeDown = "setVolume?volume=down&step=";
const char* volumeStep = "2";

const unsigned long buttonDebounceThreshold = 50;    // Wait this many milliseconds before deciding if the button is pressed or released
const unsigned int delaySleep = 20;                  // Wait for this many seconds of inactivity before disconnecting Wi-Fi and sleeping the ESP32
const float LOWBATTERY = 3.2;                        // The battery voltage below which the LED will flash a warning before the Yammote goes to sleep

//////////////////////////////////
//    VARIABLE DECLARATION      //
//////////////////////////////////

//There are three pushbuttons, so an array of 3 manages their values and debouncing:
uint8_t buttonPin[3] = {BUTTON_UP, BUTTON_MUTE, BUTTON_DOWN}; // #defines from above
unsigned long lastDebounceTime[3] = {0, 0, 0};                // The last time the button's input pin changed value
bool buttonState[3];                                          // The current reading from the button's input pin
bool lastButtonState[3] = {LOW, LOW, LOW};                    // The previous reading from the button's input pin
bool buttonPressed[3] = {false, false, false};                // Becomes true when a button press has been debounced

unsigned long zoneDebounceTime = 0;                           // The last time ZONE_SWITCH's raw reading changed
bool lastZoneReading;                                         // The previous reading from the ZONE_SWITCH
bool zoneState;                                               // The current debounced state of ZONE_SWITCH
bool zoneSwitchChanged = false;                               // Set true once a debounced change is confirmed; cleared by loop() after actioning it

// These are set on first run (in Setup() and when-ever the Zone switch is detected to have been changed
bool mainStandby = true;                                      // True if the Main zone is powered off (standby)
bool zone2Standby = true;                                     // True if Zone 2 is powered off (standby)

long startSleep;                                              // A timer (counter) that's set to 'now' each time the accelerometer reports inactivity
ADXL345_WE myAcc = ADXL345_WE(ADXL345_I2CADDR);


//////////////////////////////////
//         START FUNCTIONS      //
//////////////////////////////////

void readButtons()
{
  // Button debouncing:
  for (uint8_t i = 0; i < 3; i++)
  {
    bool reading = digitalRead(buttonPin[i]);
    // If the button changed, due to noise or pressing:
    if (reading != lastButtonState[i])
    {
      // reset the debouncing timer
      lastDebounceTime[i] = millis();
    }
    if ((millis() - lastDebounceTime[i]) > buttonDebounceThreshold)
    {
      // whatever the reading is, it's been there for longer than the debounce delay, so take it as the actual current state.

      // if the button state has changed:
      if (reading != buttonState[i])
      {
        buttonState[i] = reading;
        if (buttonState[i] == true)
        {
          DEBUG_PRINTLN("Button " + String{i} + " pressed = True");
          buttonPressed[i] = true;
        }
        else
        {
          DEBUG_PRINTLN("Button " + String{i} + " pressed = False");
          buttonPressed[i] = false;
        }
      }
    }
    // Save the reading. Next time through the loop, it'll be the lastButtonState:
    lastButtonState[i] = reading;
  }
}

void readZoneSwitch()
{
  // Same debounce logic as readButtons(), but here we act on ANY confirmed
  // change of state, not just a rising edge - the switch has no "released" state.
  bool reading = digitalRead(ZONE_SWITCH);
  if (reading != lastZoneReading)
  {
    zoneDebounceTime = millis();
  }
  if ((millis() - zoneDebounceTime) > buttonDebounceThreshold)
  {
    if (reading != zoneState)
    {
      zoneState = reading;
      zoneSwitchChanged = true;
      DEBUG_PRINTLN("Zone switch changed, now " + String(zoneState ? "zone2" : "main"));
    }
  }
  lastZoneReading = reading;
}

/*
 *  Available ESP32 RF power parameters:
    WIFI_POWER_19_5dBm    // 19.5dBm
    WIFI_POWER_19dBm      // 19dBm
    WIFI_POWER_18_5dBm    // 18.5dBm
    WIFI_POWER_17dBm      // 17dBm
    WIFI_POWER_15dBm      // 15dBm
    WIFI_POWER_13dBm      // 13dBm
    WIFI_POWER_11dBm      // 11dBm
    WIFI_POWER_8_5dBm     //  8dBm
    WIFI_POWER_7dBm       //  7dBm
    WIFI_POWER_5dBm       //  5dBm
    WIFI_POWER_2dBm       //  2dBm
    WIFI_POWER_MINUS_1dBm // -1dBm
*/

void connectWiFi()
{
  // Connect to Wi-Fi
  int wifiFails = 0;
  DEBUG_PRINTLN("--- CONNECTING TO Wi-Fi");
  // Hostname from here: https://docs.espressif.com/projects/arduino-esp32/en/latest/api/wifi.html
  WiFi.setHostname(HOSTNAME);	// hostname - must be the first command, before .begin() or .mode()
  WiFi.mode(WIFI_STA);
  WiFi.begin(SSID, PASSWORD);
  WiFi.setTxPower(WIFI_POWER_5dBm);
  // WiFi.config(staticIP, gateway, subnet); // Un-comment for static IP

  // If not connected in 1 second, restart
  while(WiFi.status() != WL_CONNECTED)
  {
    DEBUG_PRINTLN("\nWiFi connection attempt failed (" + String(wifiFails) + ")");
    wifiFails++;
    if (wifiFails >= 10)
    {
      // Failed 10 attempts to connect to Wi-Fi? Go back to bed!
      flashLed(4, 80);
      goToSleep();
    }
    msPause(400);
  }
  DEBUG_PRINTLN("\n---- Wi-Fi connected");
  digitalWrite(PCB_LED, LED_ON);
}

JsonDocument httpGet(const char* url)
{
  HTTPClient http;
  JsonDocument json;    // Decoded response value. Null if empty/err's
  int httpResponseCode;

  http.begin(url);
  httpResponseCode = http.GET();
  if (httpResponseCode == 200 )
  {
    DEBUG_PRINTLN("HTTP Response code: ");
    DEBUG_PRINTLN(httpResponseCode);
    String response = http.getString();
    DEBUG_PRINTLN("HTTP response text: " + response);
    DeserializationError error = deserializeJson(json, response);
    if (error)
    {
      DEBUG_PRINTLN("Failed to parse JSON");
    }
  }
  else
  {
    DEBUG_PRINTLN("Error code: ");
    DEBUG_PRINTLN(httpResponseCode);
  }
  http.end();
  return json;   // null unless we actually parsed a response successfully
}

void actionButton (uint8_t button)
{
  /*
  The Yammy won't let you simply toggle mute.
  You instead need to query the current status of the zone and then make the required change.
  For volume you can:
    - specify a new absolute volume value; or
    - specify volume= "up"/"down". The default step value will be applied.
    - specify volume= "up"/"down" followed by a step value. This is what we're doing here.

  button: 0 == UP, 1 == MUTE, 2 == DOWN

  These have been already declared up the top as Globals, just repeated here for reference:
  const char* SERVERNAME = "http://YourYammy/YamahaExtendedControl/v1/";
  const char* getStatus  = "getStatus";
  const char* muteOn     = "setMute?enable=true";
  const char* muteOff    = "setMute?enable=false";
  const char* volumeUp   = "setVolume?volume=up&step=";
  const char* volumeDown = "setVolume?volume=down&step=";
  const char* volumeStep = "2";
  */

  JsonDocument json;

  bool muteStatus;
  String volume;

  DEBUG_PRINTLN("\nActioning button " + String(button));

  char QUERY[100];  // e.g. "http://nn.nn.nn.nn/YamahaExtendedControl/v1/main/setMute?enable=false" = 62 chars, so 100 is plenty sufficient
  strcpy(QUERY, SERVERNAME);
  // It's 'zone2' if the switch is in the down position:
  strcat(QUERY, zoneState ? "zone2/" : "main/");

  if (zoneState ? zone2Standby : mainStandby)
  {
    // The currently-selected zone is in standby - turn it on
    strcat(QUERY, powerOn);
    json = httpGet(QUERY);
    (zoneState ? zone2Standby : mainStandby) = false;   // We've just turned it on - don't power-on again on the next press
    return; // Discard the button press and return because as the zone was off, whatever button was pressed is irrelevant
  }

  if (button == 1)
  {
    // MUTE: query current state first, since we can only set mute to an explicit true/false, not toggle
    strcat(QUERY, getStatus);
    json = httpGet(QUERY);
    if (json.isNull())
    {
      return;   // HTTP failed, or the response wasn't valid JSON
    }
    muteStatus = (bool)json["mute"];
    volume = (String)json["volume"];
    DEBUG_PRINTLN("Mute is " + String(muteStatus) + ", volume is " + volume);
    strcpy(QUERY, SERVERNAME);
    strcat(QUERY, zoneState ? "zone2/" : "main/");
    strcat(QUERY, muteStatus ? muteOff : muteOn);
  }
  else
  {
    // It must be UP or DOWN
    // "setVolume?volume=up&step="
    strcat(QUERY, button == 0 ? volumeUp : volumeDown);
    strcat(QUERY, volumeStep); // nn
  }

  DEBUG_PRINTLN("I'm going to send: ");
  DEBUG_PRINTLN(QUERY);

  //Send it!
  json = httpGet(QUERY);  // I don't care for whatever might have some back. If it failed, it's already been logged
  return;
}

void msPause(int pauseFor)
{
  unsigned long entryTime = millis();
  unsigned long currentTime = millis();

  while (currentTime - entryTime < (long)pauseFor)
  {
    currentTime = millis();
  }
}

void flashLed(int flashes, int speed)
{
  for (int i = 1; i <= flashes; i++)
  {
    digitalWrite(PCB_LED, LED_ON); // LED ON
    msPause (speed);
    digitalWrite(PCB_LED, LED_OFF); // LED OFF
    msPause (speed);
  }
}

// Shamelessly lifted from here: https://wiki.seeedstudio.com/check_battery_voltage/
void batteryTest()
{
  uint32_t Vbatt = 0;
  for(int i = 0; i < 16; i++) {
    Vbatt = Vbatt + analogReadMilliVolts(BATTERY_SENSE); // ADC with correction
  }
  float Vbattf = (2.0 * Vbatt) / 16 / 1000.0;     // attenuation ratio 1/2, mV --> V
  DEBUG_PRINTLN_XY(Vbattf, 3);
  if (Vbattf < LOWBATTERY) { flashLed(8, 80);}
}

void goToSleep()
{
  if (WiFi.status() == WL_CONNECTED)
  {
    DEBUG_PRINTLN("Turning WiFi off");
    WiFi.disconnect();
  }
  WiFi.mode(WIFI_OFF);
  digitalWrite(PCB_LED, LED_OFF);
  myAcc.setAutoSleep(true, ADXL345_WUP_FQ_2);      // Wake up twice a second for a reading
  msPause(100);
  myAcc.readAndClearInterrupts();
  DEBUG_PRINTLN("Going to sleep now. Ni ni.");
  esp_deep_sleep_start();
}

// Runs on startup & each time the Zone switch is detected to have changed.
// Populates global var's for actionButton to know if the zone needs to be turned on
void checkStatus(bool whichZone)
{
  JsonDocument json;
  char QUERY[100];
  strcpy(QUERY, SERVERNAME);  // "http://YourYammy/YamahaExtendedControl/v1/"
  strcat(QUERY, whichZone ? "zone2/" : "main/");
  strcat(QUERY, getStatus); // "getStatus"
  json = httpGet(QUERY);
  if (json.isNull())
  {
    return;   // HTTP failed, or the response wasn't valid JSON
  }
  bool isInStandby = ((String)json["power"] == "standby");
  if (whichZone) { zone2Standby = isInStandby; } else { mainStandby = isInStandby; }
}

//////////////////////////////////
//         END FUNCTIONS        //
//////////////////////////////////


//////////////////////////////////
//           START ISRs         //
//////////////////////////////////


//////////////////////////////////
//             END ISRs         //
//////////////////////////////////


//////////////////////////////////
//            SETUP             //
//////////////////////////////////

void setup()
{
  Wire.begin(); // I2C for the accelerometer

  #ifdef DEBUGMODE
    Serial.begin(115200);
    msPause(1000);                                   // IMPORTANT: remove this delay in production, otherwise it significantly slows every wake-up!
    Serial.println("");
    Serial.println("Hello. I've just booted");
  #endif

  pinMode(LED_BUILTIN, OUTPUT); // The on-board User LED
  pinMode(PCB_LED,  OUTPUT);    // The status LED above the buttons
  pinMode(BUTTON_UP,   INPUT_PULLDOWN);
  pinMode(BUTTON_MUTE, INPUT_PULLDOWN);
  pinMode(BUTTON_DOWN, INPUT_PULLDOWN);
  pinMode(INTERRUPT_PIN, INPUT);
  pinMode(ZONE_SWITCH, INPUT_PULLDOWN);
  pinMode(BATTERY_SENSE, INPUT);

  lastZoneReading = digitalRead(ZONE_SWITCH);    // Initialise the current state of the Zone switch
  zoneState = lastZoneReading;

  // setup sleep for GPIO - done here, before the first connectWiFi() call below, so a
  // Wi-Fi failure on first boot can still safely deep-sleep with the wake pin configured
  // -----------------
  // Wake source: UP, MUTE, or the accelerometer's INT1 going HIGH will wake the ESP32.
  // BUTTON_DOWN (GPIO3) is deliberately left out - it's one of the S3's strapping pins
  // (JTAG source select), and holding it high across a deep-sleep wake/reset isn't
  // something to risk without checking the datasheet's strapping table first. Waking
  // via UP or MUTE is enough to recover from an accelerometer init failure.
  uint64_t wakeupMask = (1ULL << BUTTON_UP) | (1ULL << BUTTON_MUTE) | (1ULL << WAKEUP_GPIO);
  esp_sleep_enable_ext1_wakeup(wakeupMask, ESP_EXT1_WAKEUP_ANY_HIGH);

  rtc_gpio_pullup_dis(WAKEUP_GPIO);
  rtc_gpio_pulldown_en(WAKEUP_GPIO);
  rtc_gpio_pullup_dis((gpio_num_t)BUTTON_UP);
  rtc_gpio_pulldown_en((gpio_num_t)BUTTON_UP);
  rtc_gpio_pullup_dis((gpio_num_t)BUTTON_MUTE);
  rtc_gpio_pulldown_en((gpio_num_t)BUTTON_MUTE);

  // Flash LED on wakeup
  flashLed(1, 60);

  digitalWrite(LED_BUILTIN, LED_OFF); // Disable the on-board LED to conserve battery

  if (myAcc.init())
  {
    DEBUG_PRINTLN("ADXL345_WE initialised OK");
  }
  else
  {
    DEBUG_PRINTLN("ADXL345_WE initialise FAILED");
    flashLed(6, 80);
    goToSleep();
  }

  myAcc.setLowPower(true);
  myAcc.setDataRate(ADXL345_DATA_RATE_25); // A slow data rate is fine for this application
  myAcc.setRange(ADXL345_RANGE_4G);
  myAcc.setActivityParameters(ADXL345_AC_MODE, ADXL345_XYZ, 0.7);
  myAcc.setInactivityParameters(ADXL345_AC_MODE, ADXL345_XYZ, 0.7, 2);
  myAcc.setInterrupt(ADXL345_ACTIVITY, INT_PIN_1); // Fire INT1 on activity
  myAcc.setInterrupt(ADXL345_INACTIVITY, INT_PIN_2); // Fire INT2 on activity - needs to be set for AutoSleep, but we discard this IRQ, as it will WAKE the ESP32 regularly when there's no activity!
  myAcc.setAutoSleep(false);      // This will be enabled just before we put the ESP32 to sleep
  myAcc.setLinkBit(false);
  myAcc.readAndClearInterrupts();

  // Connect to Wi-Fi
  connectWiFi();

  // Check if the Yamaha is actually turned on. Both zones need to be tested separately
  checkStatus(false);  // This can be bool because there are only 2 zones
  checkStatus(true);  //

  startSleep = millis();    // Start/reset the sleep timer
  myAcc.readAndClearInterrupts();
}

void loop()
{
  // loop runs:
  // - on power-up
  // - when the accelerometer triggers an interrupt (waking the ESP32) and then stays looping until a period of inactivity causes it to sleep

  static bool buttonActioned[3] = {false, false, false}; // Set when this code actions a new press of the button, reset when the button is released
  static uint8_t i;                                // Used when I loop through all three buttons

  byte intSource = myAcc.readAndClearInterrupts();
  if(myAcc.checkInterrupt(intSource, ADXL345_ACTIVITY))
  {
    startSleep = millis();    // Start/reset the sleep timer
    DEBUG_PRINTLN("WHO MOVED ME?");
    if(!myAcc.isAsleep())
    {        //check the asleep bit
      DEBUG_PRINTLN("I am awake!");
    }
  }

  if(myAcc.checkInterrupt(intSource, ADXL345_INACTIVITY))
  {
    DEBUG_PRINTLN("Inactivity!");
    if(myAcc.isAsleep())
    {
      DEBUG_PRINTLN("I am sleeping...");
    }
  }

  readButtons(); // Read the buttons
  for (i = 0; i < 3; i++)
  {
    if (buttonPressed[i] == true)
    {
      if (buttonActioned[i] == false)
      {
        DEBUG_PRINTLN("Actioning button press");
        actionButton(i);
        buttonActioned[i] = true;
        startSleep = millis();    // Reset the sleep timer each time a button is pressed. Movement is assumed, but not guaranteed
      }
    }
    else
    {
      buttonActioned[i] = false;
    }
  }

  readZoneSwitch();
  if (zoneSwitchChanged)
  {
    checkStatus(zoneState);    // Update the relevant global var to reflect if the amp (zone) is powered on
    zoneSwitchChanged = false;
    startSleep = millis();    // Treat a zone change as activity, same as a button press
  }

  // Have it been long enough since the last reported activity?
  if (millis() - startSleep >= long(delaySleep * 1000))
  {
    batteryTest();
    goToSleep();
  }
  else
  {
    // We're awake. Maintain a Wi-Fi connection
    if (WiFi.status() != WL_CONNECTED)
    {
      digitalWrite(PCB_LED, LED_OFF);
      connectWiFi();
    }
  }
}
