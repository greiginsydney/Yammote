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

References:
https://github.com/sparkfun/SparkFun_ADXL345_Arduino_Library
https://www.analog.com/media/en/technical-documentation/data-sheets/ADXL345.pdf
https://randomnerdtutorials.com/esp32-deep-sleep-arduino-ide-wake-up-sources/
Suppressing println when deployed: https://forum.arduino.cc/t/why-the-code-using-serial-println-compiles-without-serial-begin/413929/9
*/
/*****************************************************************************/

#define DEBUGMODE  // comment this line out to disable serial monitor output

#ifdef DEBUGMODE
  #define PRINT(x) Serial.print(x)
  #define PRINTLN(x) Serial.println(x)
  #define PRINTF(x,y) Serial.printf(x,y)
#else
  #define PRINT(x)    // Basically a NOOP
  #define PRINTLN(x)  //   "
  #define PRINTF(x,y) //   "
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
#define SDA           5 // D4  = GPIO4 - mapped in software, no need to declare here.
#define SCL           6 // D5  = GPIO6 -  "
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
const char* SSID = "TODO";                           // Your wifi SSID
const char* PASSWORD = "TODO";                       // Your wifi password
const char* HOSTNAME = "yammote";                    // Your device hostname  (for the WiFi to pass to DHCP)

// Server values
// These will be glued together as required at run-time 
const char* SERVERNAME = "http://10.10.16.12/YamahaExtendedControl/v1/"; // Zone will be added later. Syntax = ../v1/main/.. or ../v1/zone2/.."
const char* getStatus  = "getStatus";
const char* muteOn     = "setMute?enable=true";
const char* muteOff    = "setMute?enable=false";
const char* volumeUp   = "setVolume?volume=up&step=";
const char* volumeDown = "setVolume?volume=down&step=";
const char* volumeStep = "2";

const unsigned long buttonDebounceThreshold = 50;    // Wait this many milliseconds before deciding if the button is pressed or released
const unsigned long delaySleep = 10000;              // Wait this many milliseconds after the accelerometer goes to sleep before disconnecting WiFi and sleeping the ESP32


//////////////////////////////////
//    VARIABLE DECLARATION      //
//////////////////////////////////

//There are three pushbuttons, so an array of 3 manages their values and debouncing:
uint8_t buttonPin[3] = {BUTTON_UP, BUTTON_MUTE, BUTTON_DOWN}; // #defines from above
unsigned long lastDebounceTime[3] = {0, 0, 0};                // The last time the button's input pin changed value
bool buttonState[3];                                          // The current reading from the button's input pin
bool lastButtonState[3] = {LOW, LOW, LOW};                    // The previous reading from the button's input pin
bool buttonPressed[3] = {false, false, false};                // Becomes true when a button press has been debounced
long startSleep;                                              // A timer (counter) that's set to 'now' each time the accelerometer reports inactivity
bool in_activity = true;                                     // Needed? 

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
          PRINTLN("Button " + String{i} + " pressed = True");
          buttonPressed[i] = true;
        }
        else
        {
          PRINTLN("Button " + String{i} + " pressed = False");
          buttonPressed[i] = false;
        }
      }
    }
    // Save the reading. Next time through the loop, it'll be the lastButtonState:
    lastButtonState[i] = reading;
  }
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
  // Connect to wifi
  int wifiFails = 0;

  // Hostname from here: https://docs.espressif.com/projects/arduino-esp32/en/latest/api/wifi.html
  WiFi.setHostname(HOSTNAME);	// hostname - must be the first command, before .begin() or .mode()
  WiFi.mode(WIFI_STA);
  WiFi.begin(SSID, PASSWORD);
  WiFi.setTxPower(WIFI_POWER_5dBm);
  // WiFi.config(staticIP, gateway, subnet); // Un-comment for static IP

  // If not connected in 1 second, restart
  while(WiFi.status() != WL_CONNECTED)
  {
    PRINTLN("\nWiFi connection attempt failed (" + String(wifiFails) + ")");
    wifiFails++;
    if (wifiFails >= 10)
    {
      //WiFi.disconnect();
      //WiFi.mode(WIFI_OFF);
      digitalWrite(PCB_LED, LED_OFF);
      msPause(1000);
      // Failed 10 attempts to connect to WiFi? Go back to bed!
      //esp_sleep_enable_ext0_wakeup(WAKEUP_GPIO, 1);
      //esp_deep_sleep_start();  
    }
    msPause(100);
  }
  PRINTLN("\nWiFi connected");
  digitalWrite(PCB_LED, LED_ON);

}

void actionButton (uint8_t button)
{
  /*
  The Yammy won't let you simply toggle mute, or step the volume up or down.
  You instead need to query the current status of the zone and then make the required change.
  For volume you can specify a new volume value or repeat the current volume and follow with 
  either a numeric step value, or "up"/"down". If the latter, the default step value will be applied.
  
  button: 0 == UP, 1 == MUTE, 2 == DOWN

  These have been already declared up the top as Globals, just repeated here for reference:
  const char* SERVERNAME = "http://10.10.16.12/YamahaExtendedControl/v1/"; 
  const char* muteOn  = "setMute?enable=true";
  const char* muteOff = "setMute?enable=false";
  const char* getStatus = "getStatus";
  const char* setVolume = "setVolume?volume=";
  const char* volumeUp = "&step=1";
  const char* volumeDown = "&step=-1";
  */

  HTTPClient http;
  DynamicJsonDocument json(1023);  // Should be heaps. Our RXV-7A responds with 633 char's for main, and only 400 for Zone2
  
  bool muteStatus;
  String volume;
  int httpResponseCode;
  
  PRINTLN("\nActioning button " + String(button));

  char ZONE[8] = "main/"; // ZONE defaults to 'main'
  // make that 'zone2' if the switch is in the down position:
  if (digitalRead(ZONE_SWITCH) == true)
  {
    strcpy(ZONE, "zone2/");
  }

  // STEP 1: Query
  char QUERY[100];  // e.g. "http://nn.nn.nn.nn/YamahaExtendedControl/v1/main/setMute?enable=false" = 62 chars, so 100 is plenty sufficient
  strcpy(QUERY, SERVERNAME);
  strcat(QUERY, ZONE);
  strcat(QUERY, getStatus);
  http.begin(QUERY);
  httpResponseCode = http.GET();
  if (httpResponseCode == 200 )
  {
    PRINT("HTTP Response code: ");
    PRINTLN(httpResponseCode);
    String response = http.getString();
    PRINTLN("HTTP response text: " + response);
    DeserializationError error = deserializeJson(json, response);
    if (error)
    {
      PRINTLN("Failed to parse JSON");
      return;
    }
    muteStatus = (bool)json["mute"];
    volume = (String)json["volume"];
    PRINTLN("Mute is " + String(muteStatus) + ", volume is " + volume);
  }
  else
  {
    PRINT("Error code: ");
    PRINTLN(httpResponseCode);
    return;
  }
  http.end();


  // STEP 2: prepare the action command
  strcpy(QUERY, SERVERNAME);
  strcat(QUERY, ZONE);
  if (button == 1)
  {
    // MUTE
    if ((bool)json["mute"])
    {
      strcat(QUERY, muteOff);
    }
    else
    {
      strcat(QUERY, muteOn);
    }
  }
  else
  {
    // It must be UP or DOWN

    //PRINTLN("ECHO Mute is " + String(muteStatus) + ", volume is " + volume);
    //strcat(QUERY, volume.c_str());   //  nn

    if (button == 0)
    {
      strcat(QUERY, volumeUp);   // "setVolume?volume=up&step="
    }
    else
    {
      strcat(QUERY, volumeDown); // "setVolume?volume=down&step="
    }
    strcat(QUERY, volumeStep); // nn
  }

  PRINT("I'm going to send: ");
  PRINTLN(QUERY);
  

  //STEP 3: send it!
  http.begin(QUERY);
  httpResponseCode = http.GET();
  if (httpResponseCode == 200 )
  {
    PRINT("HTTP Response code: ");
    PRINTLN(httpResponseCode);
    String response = http.getString();
    PRINTLN(response);
  }
  else
  {
    PRINT("Error code: ");
    PRINTLN(httpResponseCode);
    return;
  }
 
  // Free resources
  http.end();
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
    Serial.begin(9600);
    msPause(4000);                                   // IMPORTANT: remove this delay in production, otherwise it significantly slows every wake-up!
    Serial.println( F(""));
    Serial.println( F("Hello. I've just booted"));
  #endif

  
  pinMode(LED_BUILTIN, OUTPUT); // The on-board User LED
  pinMode(PCB_LED,  OUTPUT);    // The status LED above the buttons
  pinMode(BUTTON_UP,   INPUT_PULLDOWN);
  pinMode(BUTTON_MUTE, INPUT_PULLDOWN);
  pinMode(BUTTON_DOWN, INPUT_PULLDOWN);
  pinMode(INTERRUPT_PIN, INPUT);
  pinMode(ZONE_SWITCH, INPUT_PULLDOWN);

  // DEBUGMODE: flash LED on wakeup
  digitalWrite(PCB_LED, LED_ON);
  msPause(40);
  digitalWrite(PCB_LED, LED_OFF);

  digitalWrite(LED_BUILTIN, LED_OFF); // Disable to conserve battery
  
  esp_sleep_wakeup_cause_t wakeup_reason;
  wakeup_reason = esp_sleep_get_wakeup_cause();

  switch (wakeup_reason) {
    
    case ESP_SLEEP_WAKEUP_EXT0:     PRINTLN("Wakeup caused by external signal using RTC_IO"); break;
    case ESP_SLEEP_WAKEUP_EXT1:     PRINTLN("Wakeup caused by external signal using RTC_CNTL"); break;
    case ESP_SLEEP_WAKEUP_TIMER:    PRINTLN("Wakeup caused by timer"); break;
    case ESP_SLEEP_WAKEUP_TOUCHPAD: PRINTLN("Wakeup caused by touchpad"); break;
    case ESP_SLEEP_WAKEUP_ULP:      PRINTLN("Wakeup caused by ULP program"); break;
    default:                        PRINTF("Wakeup was not caused by deep sleep: %d\n", wakeup_reason); break;
  }

  if (wakeup_reason == ESP_SLEEP_WAKEUP_UNDEFINED)
  {
    // This is a power-On "wakeup"- it was was not caused by exit from deep sleep.
    // The accelerometer needs to be initialised.
    PRINTLN("This is a power-On scenario. Initialising the accelerometer");

    myAcc.init();
    myAcc.setLowPower(true);
    myAcc.setDataRate(ADXL345_DATA_RATE_50); // A slow data rate is fine for this application
    myAcc.setRange(ADXL345_RANGE_2G);
    myAcc.setActivityParameters(ADXL345_AC_MODE, ADXL345_XYZ, 0.8);
    myAcc.setInactivityParameters(ADXL345_AC_MODE, ADXL345_XYZ, 0.8, 10);
    myAcc.setInterrupt(ADXL345_ACTIVITY, INT_PIN_1); // Fire INT1 on activity
    myAcc.setInterrupt(ADXL345_INACTIVITY, INT_PIN_1); // Fire INT1 on activity
    myAcc.setAutoSleep(true, ADXL345_WUP_FQ_2);      // Wake up twice a second for a reading - disabled 8th Sept 2025 while debugging
    myAcc.readAndClearInterrupts();
  }
  else
  {
    //PRINTF("Woken up from deep sleep. Reasoncode: %d\n",wakeup_reason);
    PRINTLN("Skipping accelerometer initialisation");
  }

  // Connect to WiFi
  connectWiFi();

  // setup sleep for GPIO
  esp_sleep_enable_ext0_wakeup(WAKEUP_GPIO, 1);
  rtc_gpio_pullup_dis(WAKEUP_GPIO);
  rtc_gpio_pulldown_en(WAKEUP_GPIO);

  startSleep = millis();    // Start/reset the sleep timer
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
    PRINTLN("WHO MOVED ME?");
    if(!myAcc.isAsleep())
    {        //check the asleep bit
      PRINTLN("I am awake!");
    }
  }
     
  if(myAcc.checkInterrupt(intSource, ADXL345_INACTIVITY))
  {
    PRINTLN("Inactivity!");
    if(myAcc.isAsleep())
    {
      PRINTLN("I am sleeping...");
    }
  }
 
  readButtons(); // Read the buttons
  for (i = 0; i < 3; i++)
  {
    if (buttonPressed[i] == true)
    {
      if (buttonActioned[i] == false)
      {
        PRINTLN("Actioning button press");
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

  // Have it been long enough since the last reported activity?
  if (millis() - startSleep >= delaySleep)
  {
    // ni ni!
    if (WiFi.status() == WL_CONNECTED)
    {
      PRINTLN("Turning WiFi off");
      WiFi.disconnect();
      WiFi.mode(WIFI_OFF);
      digitalWrite(PCB_LED, LED_OFF);
    }
    //digitalWrite(PCB_LED, LED_OFF);
    PRINTLN("Going to sleep now. Ni ni.");
    msPause(1000);
    myAcc.readAndClearInterrupts();
    esp_deep_sleep_start();  
  }
  else
  {
    // We're awake. Maintain a WiFi connection
    if (WiFi.status() != WL_CONNECTED)
    {
      digitalWrite(PCB_LED, LED_OFF);
      connectWiFi();
    }
    //digitalWrite(LED_BUILTIN, false); // LED On - only enabled when debugging
    //PRINTLN("!");
  }
}
