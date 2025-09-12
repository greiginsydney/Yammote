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
*/
/*****************************************************************************/

//Libraries.
//#include <Wire.h>                   // Already baked into the ADXL345_WE library
#include <WiFi.h>
#include <HTTPClient.h>
#include <SparkFun_ADXL345.h>         // SparkFun ADXL345 Library - the accelerometer
#include <ArduinoJson.h>              // To decode the responses from the Yamaha

ADXL345 adxl = ADXL345();             // USE FOR I2C COMMUNICATION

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
const char* SSID = "SSID HERE";                               // Your wifi SSID
const char* PASSWORD = "PASSWORD HERE";                       // Your wifi password
const char* HOSTNAME = "yammote";                                // Your device hostname  (for the WiFi to pass to DHCP)

// Server values
// These will be glued together as required at run-time 
const char* SERVERNAME = "http://10.10.16.12/YamahaExtendedControl/v1/main/"; // Alt= "main" / "zone2"
const char* getStatus  = "getStatus";
const char* muteOn     = "setMute?enable=true";
const char* muteOff    = "setMute?enable=false";
const char* volumeUp   = "setVolume?volume=up&step=";
const char* volumeDown = "setVolume?volume=down&step=";
const char* volumeStep = "2";

const unsigned long buttonDebounceThreshold = 50;    // Wait this many milliseconds before deciding if the button is pressed or released
const unsigned long delaySleep = 20000;              // Wait this many milliseconds after the accelerometer goes to sleep before disconnecting WiFi and sleeping the ESP32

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
          Serial.println("Button " + String{i} + " pressed = True");
          buttonPressed[i] = true;
        }
        else
        {
          Serial.println("Button " + String{i} + " pressed = False");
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

  WiFi.setHostname(HOSTNAME);
  WiFi.mode(WIFI_STA);
  WiFi.begin(SSID, PASSWORD);
  WiFi.setTxPower(WIFI_POWER_5dBm);
  // WiFi.config(staticIP, gateway, subnet); // Un-comment for static IP

  // If not connected in 1 second, restart
  while(WiFi.status() != WL_CONNECTED)
  {
    Serial.println("\nWiFi connection attempt failed (" + String(wifiFails) + ")");
    wifiFails++;
    if (wifiFails >= 10)
    {
      WiFi.disconnect();
      WiFi.mode(WIFI_OFF);
      //digitalWrite(PCB_LED, LED_OFF);
      delay(1000);
      // Failed 10 attempts to connect to WiFi? Go back to bed!
      //esp_sleep_enable_ext0_wakeup(WAKEUP_GPIO, 1);
      //esp_deep_sleep_start();  
    }
    delay(100);
  }
  Serial.print("\nWiFi connected");
  //digitalWrite(PCB_LED, LED_ON);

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

  Serial.println("\nActioned button " + String(button));

  char ZONE[8] = "main/"; // ZONE defaults to 'main'
  // make that 'zone2' if the switch is in the down position:
  if (digitalRead(ZONE_SWITCH) == true)
  {
    strcpy(ZONE, "zone2/");
  }
  
  // STEP 1: Query
  char QUERY[100];  // "http://nn.nn.nn.nn/YamahaExtendedControl/v1/main/setMute?enable=false" = 62 chars
  strcpy(QUERY, SERVERNAME);
  strcat(QUERY, ZONE);
  strcat(QUERY, getStatus);
  http.begin(QUERY);
  httpResponseCode = http.GET();
  if (httpResponseCode == 200 )
  {
    Serial.print("HTTP Response code: ");
    Serial.println(httpResponseCode);
    String response = http.getString();
    Serial.println("HTTP response text: " + response);
    DeserializationError error = deserializeJson(json, response);
    if (error)
    {
      Serial.println("Failed to parse JSON");
      return;
    }
    muteStatus = (bool)json["mute"];
    volume = (String)json["volume"];
    Serial.println("Mute is " + String(muteStatus) + ", volume is " + volume);
  }
  else
  {
    Serial.print("Error code: ");
    Serial.println(httpResponseCode);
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

    //Serial.println("ECHO Mute is " + String(muteStatus) + ", volume is " + volume);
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

  Serial.print("I'm going to send: ");
  Serial.println(QUERY);
  

  //STEP 3: send it!
  http.begin(QUERY);
  httpResponseCode = http.GET();
  if (httpResponseCode == 200 )
  {
    Serial.print("HTTP Response code: ");
    Serial.println(httpResponseCode);
    String response = http.getString();
    Serial.println(response);
  }
  else
  {
    Serial.print("Error code: ");
    Serial.println(httpResponseCode);
    return;
  }
 
  // Free resources
  http.end();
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
  // Use the Serial monitor to view time/date output
  // LEAVE ALL THE SERIAL LINES COMMENTED-OUT IN PRODUCTION.
  // They're left here for short-term debugging use ONLY
  Serial.begin(9600);
  Serial.println( F(""));
  Serial.println( F("Hello. I've just booted"));

  pinMode(LED_BUILTIN, OUTPUT); // The on-board User LED
  pinMode(PCB_LED,  OUTPUT);    // The status LED above the buttons
  pinMode(BUTTON_UP,   INPUT_PULLDOWN);
  pinMode(BUTTON_MUTE, INPUT_PULLDOWN);
  pinMode(BUTTON_DOWN, INPUT_PULLDOWN);
  pinMode(ZONE_SWITCH, INPUT_PULLDOWN);
  pinMode(INTERRUPT_PIN, INPUT);

  // Flash LED on wakeup
  digitalWrite(PCB_LED, LED_ON);
  msPause(40);
  digitalWrite(PCB_LED, LED_OFF);
  
  esp_sleep_wakeup_cause_t wakeup_reason;
  wakeup_reason = esp_sleep_get_wakeup_cause();

  switch (wakeup_reason) {
    case ESP_SLEEP_WAKEUP_EXT0:     Serial.println("Wakeup caused by external signal using RTC_IO"); break;
    case ESP_SLEEP_WAKEUP_EXT1:     Serial.println("Wakeup caused by external signal using RTC_CNTL"); break;
    case ESP_SLEEP_WAKEUP_TIMER:    Serial.println("Wakeup caused by timer"); break;
    case ESP_SLEEP_WAKEUP_TOUCHPAD: Serial.println("Wakeup caused by touchpad"); break;
    case ESP_SLEEP_WAKEUP_ULP:      Serial.println("Wakeup caused by ULP program"); break;
    default:                        Serial.printf("Wakeup was not caused by deep sleep: %d\n", wakeup_reason); break;
  }
  
  if (wakeup_reason == 0)
  {
    // This is a power-On "wakeup", as distinct from a wake from sleep.
    // The accelerometer needs to be initialised.
    Serial.println( F("This is a power-On scenario"));
    /* --------------------------------------------------------------*/
    // Setup the accelerometer. This is straight from the examples:
    adxl.powerOn();                     // Power on the ADXL345

    adxl.setRangeSetting(16);            // Give the range settings
                                        // Accepted values are 2g, 4g, 8g or 16g
                                        // Higher Values = Wider Measurement Range
                                        // Lower Values = Greater Sensitivity
  
    adxl.setActivityXYZ(1, 1, 1);       // Set to activate movement detection in the axes "adxl.setActivityXYZ(X, Y, Z);" (1 == ON, 0 == OFF)
    adxl.setActivityThreshold(75);      // 62.5mg per increment   // Set activity   // Inactivity thresholds (0-255)
  
    adxl.setInactivityXYZ(0, 0, 0);     // Set to detect inactivity in all the axes "adxl.setInactivityXYZ(X, Y, Z);" (1 == ON, 0 == OFF)
    adxl.setInactivityThreshold(75);    // 62.5mg per increment   // Set inactivity // Inactivity thresholds (0-255)
    adxl.setTimeInactivity(10);         // How many seconds of no activity is inactive?

    adxl.setTapDetectionOnXYZ(0, 0, 0); // Detect taps in the directions turned ON "adxl.setTapDetectionOnX(X, Y, Z);" (1 == ON, 0 == OFF)
  
    // Set values for what is considered a TAP and what is a DOUBLE TAP (0-255)
    adxl.setTapThreshold(50);           // 62.5 mg per increment. ("A Value of 0 May Result in Undesirable Behavior")
    adxl.setTapDuration(0);             // 0 disables tap
    adxl.setDoubleTapLatency(0);        // 0 disables double tap
    adxl.setDoubleTapWindow(0);         // 0 disables double tap
  
    // Set values for what is considered FREE FALL (0-255)
    adxl.setFreeFallThreshold(9);       // (5 - 9) recommended - 62.5mg per increment
    adxl.setFreeFallDuration(30);       // (20 - 70) recommended - 5ms per increment
  
    // Set ACTIVITY & INACTIVITY to use INT1, and tap/freefall (unused) to INT2 (also unused)
    adxl.setImportantInterruptMapping(2, 2, 2, 1, 2);     // Sets "adxl.setEveryInterruptMapping(single tap, double tap, free fall, activity, inactivity);" 
                                                          // Accepts only 1 or 2 values for pins INT1 and INT2. This chooses the pin on the ADXL345 to use for Interrupts.
                                                          // This library may have a problem using INT2 pin. Default to INT1 pin.
    
    // Turn on Interrupts for each mode (1 == ON, 0 == OFF)
    adxl.InactivityINT(0);  // We don't monitor inactivity - we simply wait for a timer to count up a period of no more reports of 'activity'
                            // This comment highlights that InactivityINT will WAKE the host from sleep: https://github.com/sparkfun/SparkFun_ADXL345_Arduino_Library/issues/19#issuecomment-1044310335
    adxl.ActivityINT(1);
    adxl.FreeFallINT(0);
    adxl.doubleTapINT(0);
    adxl.singleTapINT(0);
    
    adxl.setRate(100);     // 50uA consumption in Low Power Mode. (Table 8)
    adxl.setLowPower(1);   // This is setting the AUTO_SLEEP bit
  }
  else
  {
    //Serial.printf("Woken up from deep sleep. Reasoncode: %d\n",wakeup_reason);
    Serial.printf("Skipping accelerometer initialisation");
  }

  // Connect to WiFi.
  connectWiFi();

  startSleep = millis();    // Start/reset the sleep timer
}


void loop()
{
  // loop runs:
  // - on power-up
  // - when the accelerometer triggers an interrupt (waking the ESP32) and then stays looping until a period of inactivity causes it to sleep
  
  static bool buttonActioned[3] = {false, false, false}; // Set when this code actions a new press of the button, reset when the button is released
  static uint8_t i;                                // Used when I loop through all three buttons
  
  byte interrupts = adxl.getInterruptSource();
  if(adxl.triggered(interrupts, ADXL345_DATA_READY))
  {
    // "The DATA_READY bit is set when new data is available and is cleared when no new data is available."
    if(adxl.triggered(interrupts, ADXL345_ACTIVITY))
    {
      startSleep = millis();    // Start/reset the sleep timer
      Serial.println( F("WHO MOVED ME?"));
    }
  }

  readButtons(); // Read the buttons
  for (i = 0; i < 3; i++)
  {
    if (buttonPressed[i] == true)
    {
      if (buttonActioned[i] == false)
      {
        actionButton(i);
        buttonActioned[i] = true;
        startSleep = millis();    // This shouldn't be needed here!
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
      WiFi.disconnect();
      WiFi.mode(WIFI_OFF);
    }
    digitalWrite(PCB_LED, LED_OFF);
    Serial.println( F("Going to sleep now. Ni ni."));
    delay(4000);
    esp_sleep_enable_ext0_wakeup(WAKEUP_GPIO, 1);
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
    digitalWrite(PCB_LED, LED_ON);
    //Serial.println( F("!"));
  }
}
