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
*/
// Last updated/changed in version 1.0.0:
char version[6] = "1.0.0";
/*****************************************************************************/

//Libraries.
#include <WiFi.h>
#include <HTTPClient.h>
#include <SparkFun_ADXL345.h>         // SparkFun ADXL345 Library

ADXL345 adxl = ADXL345();             // USE FOR I2C COMMUNICATION

IPAddress staticIP(10,10,10,10);        // Static IP address (comma delimited)
IPAddress gateway(10,10,10,1);          // Gateway address (comma delimited)
IPAddress subnet(255,255,255,0);        // Netmask address (comma delimited)


//////////////////////////////////
//        Pin Definitions       //
//////////////////////////////////
#define LED_STATUS  9
#define BUTTON_UP   8
#define BUTTON_MUTE 7
#define BUTTON_DOWN 6
#define INTERRUPT_PIN 2


//////////////////////////////////
//    CONSTANTS  DECLARATION    //
//////////////////////////////////
// My Wi-Fi settings.
const char* SSID = "SSID HERE";                               // Your wifi SSID
const char* PASSWORD = "PASSWORD HERE";                       // Your wifi password
const char* HOSTNAME = "yammote";															// Your device hostname
// Server.
const char* SERVERNAME = "http://10.10.10.22:80";             // Your Yammy


//////////////////////////////////
//    VARIABLE DECLARATION      //
//////////////////////////////////
volatile bool SLEEP        = false;  //
volatile bool activeFlag   = false;  //
volatile bool inactiveFlag = false;  //
volatile bool irqTriggered = false;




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
  pinMode(LED_STATUS,  OUTPUT); // The status LED above the buttons
  pinMode(BUTTON_UP,   INPUT_PULLDOWN);
  pinMode(BUTTON_MUTE, INPUT_PULLDOWN);
  pinMode(BUTTON_DOWN, INPUT_PULLDOWN);

  /* --------------------------------------------------------------*/
  // Setup the accelerometer. This is straight from the examples:
  adxl.powerOn();                     // Power on the ADXL345

  adxl.setRangeSetting(16);            // Give the range settings
                                      // Accepted values are 2g, 4g, 8g or 16g
                                      // Higher Values = Wider Measurement Range
                                      // Lower Values = Greater Sensitivity
 
  adxl.setActivityXYZ(1, 1, 1);       // Set to activate movement detection in the axes "adxl.setActivityXYZ(X, Y, Z);" (1 == ON, 0 == OFF)
  adxl.setActivityThreshold(75);      // 62.5mg per increment   // Set activity   // Inactivity thresholds (0-255)
 
  adxl.setInactivityXYZ(1, 1, 1);     // Set to detect inactivity in all the axes "adxl.setInactivityXYZ(X, Y, Z);" (1 == ON, 0 == OFF)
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
  adxl.setImportantInterruptMapping(2, 2, 2, 1, 1);     // Sets "adxl.setEveryInterruptMapping(single tap, double tap, free fall, activity, inactivity);" 
                                                        // Accepts only 1 or 2 values for pins INT1 and INT2. This chooses the pin on the ADXL345 to use for Interrupts.
                                                        // This library may have a problem using INT2 pin. Default to INT1 pin.
  
  // Turn on Interrupts for each mode (1 == ON, 0 == OFF)
  adxl.InactivityINT(1);
  adxl.ActivityINT(1);
  adxl.FreeFallINT(0);
  adxl.doubleTapINT(0);
  adxl.singleTapINT(0);
  
  //TODO: Set appropriate bandwidth/sample time settings 
  //TODO: Set appropriate bandwidth/sample time settings 
  adxl.setLowPower(1);
  
  // Connect to Wifi.
  //connectWifi();

  // Attach Interrupt
  attachInterrupt(INTERRUPT_PIN, ADXL_ISR, RISING);
  adxl.getInterruptSource(); // Clear any previously unhandled interrupts 

  // Power on "awake":
  SLEEP = false;
  activeFlag = true;
}

//////////////////////////////////
//         START FUNCTIONS      //
//////////////////////////////////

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

void connectWifi()
{
  // Connect to wifi
  WiFi.mode(WIFI_STA);
	WiFi.config(INADDR_NONE, INADDR_NONE, INADDR_NONE, INADDR_NONE);		// hostname
	WiFi.setHostname(HOSTNAME);																					// hostname
  WiFi.begin(SSID, PASSWORD;
  WiFi.setTxPower(WIFI_POWER_5dBm);
  WiFi.config(staticIP, gateway, subnet);

  // If not connected in 1 second, restart
  while(WiFi.status() != WL_CONNECTED)
  {
    ++wifiCount;
    if (wifiCount == 10)
      {
        // Serial.println("\nWifi failed. Rebooting.");
        ++wifiFails;
        WiFi.disconnect();
        WiFi.mode(WIFI_OFF);
        delay(1000);
        esp_sleep_enable_timer_wakeup(10 * 1000000);
        esp_deep_sleep_start();
      }
    // Print wifi timer count
    // Serial.print(".");
    delay(100);
  }
  // Serial.print("\nWifi connected");

}

void postData()
{
  // Data payload
  //String payload  = "&yamValue=" + String(yamValue)
  
  // Print posted URL
  // Serial.print("\nPOST URL: \t" + String(serverName + payload));
 
  // POST data
  WiFiClient client;
  HTTPClient http;
  http.begin(client, SERVERNAME);
  String httpRequestData = String(payload);  
  int httpResponseCode = http.POST(httpRequestData);
  http.end();

  // Check response
  // Serial.print("\nResponse:\t" + String(httpResponseCode));
  // Increment test counters
      /* if (httpResponseCode == 204){
        ++http204;
        }
      if (httpResponseCode == -1){
        ++http1;
        }
      if (httpResponseCode == -11){
        ++http11;
        } */
 }

//////////////////////////////////
//         END FUNCTIONS        //
//////////////////////////////////


//////////////////////////////////
//           START ISRs         //
//////////////////////////////////

void ADXL_ISR()
{
  irqTriggered = true;
}

//////////////////////////////////
//             END ISRs         //
//////////////////////////////////


void loop()
{
  // loop runs:
  // - on power-up
  // - when the accelerometer triggers an interrupt, and then stays looping until an 'INACTIVE' interrupt causes it to sleep
  // ... otherwise we go back to sleep at the end of the loop and wait for the next interrupt
  
  if (irqTriggered == true)
  {
    irqTriggered = false;
    byte interrupts = adxl.getInterruptSource();
    
    // Activity
    if(adxl.triggered(interrupts, ADXL345_ACTIVITY))
    {
      activeFlag = true;  //
      Serial.println( F("WHO MOVED ME?"));
    }

    // Inactivity
    if(adxl.triggered(interrupts, ADXL345_INACTIVITY))
    {
      inactiveFlag = true;  //
      Serial.println( F("Ahhh, that's better"));      
    }

  }

  if (activeFlag == true)
  {
    // WAKE UP!
    SLEEP = false;
    activeFlag = false;
    //Serial.println( F("WHO MOVED ME?"));
  }

  if (inactiveFlag == true)
  {
    // Bedtime
    SLEEP = true;
    inactiveFlag = false;
    //Serial.println( F("Ahhh, that's better"));
  }

  // TODO: read and debounce switches here
  // TODO: transmit relevant code(s) to the Yammy/destination

  if (SLEEP == true)
  {
    // ni ni!
    // TODO: back to sleep
    //esp_sleep_enable_timer_wakeup(TIME_TO_SLEEP * 1000000);
    //esp_deep_sleep_start();  
    digitalWrite(LED_BUILTIN, true); // LED Off
    //Serial.println( F("."));
  }
  else
  {
    digitalWrite(LED_BUILTIN, false); // LED On
    //Serial.println( F("!"));
  }

}
