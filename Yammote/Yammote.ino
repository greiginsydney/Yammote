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
TODO
*/
// Last updated/changed in version 1.0.0:
char version[6] = "1.0.0";
/*****************************************************************************/

//Libraries.
#include <WiFi.h>
#include <HTTPClient.h>




IPAddress staticIP(10,10,10,10);                                         // Static IP address (comma delimited)
IPAddress gateway(10,10,10,1);                                            // Gateway address (comma delimited)
IPAddress subnet(255,255,255,0);                                          // Netmask address (comma delimited)




//////////////////////////////////
//        Pin Definitions       //
//////////////////////////////////


//////////////////////////////////
//   EEPROM memory allocations  //
//////////////////////////////////


//////////////////////////////////
//          I2C SETUP           //
//////////////////////////////////
#define SLAVE_ADDRESS 0x04


//////////////////////////////////
//    CONSTANTS  DECLARATION    //
//////////////////////////////////
// WiFi settings.
const char* ssid = "SSID HERE";                                    // Your wifi SSID
const char* password = "PASSWORD HERE";                                // Your wifi password
const char* hostname = "yammote";																// Your device hostname
// Server.
const char* serverName = "http://10.10.10.22:80";    // Your Yammy

//////////////////////////////////
//    VARIABLE DECLARATION      //
//////////////////////////////////
volatile bool   SLEEP = false;  //
volatile bool   ALARM = false;  //

// Counter for wifi connect timer
int wifiCount = 0;
int httpCount = 0;

// Non volatile  data
RTC_DATA_ATTR int wifiFails = 0;
RTC_DATA_ATTR int wifiWorks = -1;
RTC_DATA_ATTR int http204 = 0;
RTC_DATA_ATTR int http11 = 0;
RTC_DATA_ATTR int http1 = 0;
RTC_DATA_ATTR int totalUptime = 0;
RTC_DATA_ATTR int prevUptime = 0;


//////////////////////////////////
//            SETUP             //
//////////////////////////////////

void setup()
{
  // Use the Serial monitor to view time/date output
  // LEAVE ALL THE SERIAL LINES COMMENTED-OUT IN PRODUCTION.
  // They're left here for short-term debugging use ONLY
  //Serial.begin(9600);
  //Serial.println( F(""));
  //Serial.println( F("Hello. I've just booted"));

// Set up Blue LED
  pinMode(LED_BUILTIN, OUTPUT); 

// Connect to Wifi.
  connectWifi();

// Go to sleep 
  esp_sleep_enable_timer_wakeup(TIME_TO_SLEEP * 1000000);
  esp_deep_sleep_start();  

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
  digitalWrite(LED_BUILTIN,HIGH);
  WiFi.mode(WIFI_STA);
	WiFi.config(INADDR_NONE, INADDR_NONE, INADDR_NONE, INADDR_NONE);		// hostname
	WiFi.setHostname(hostname);																					// hostname
  WiFi.begin(ssid, password);
  WiFi.setTxPower(WIFI_POWER_5dBm);
  WiFi.config(staticIP, gateway, subnet);
  digitalWrite(LED_BUILTIN,LOW);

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
  ++wifiWorks;

}


void postData()
{
  // Data payload
  String payload  = "&yamValue=" + String(yamValue)
  
  // Print posted URL
  // Serial.print("\nPOST URL: \t" + String(serverName + payload));
 
  // POST data
      WiFiClient client;
      HTTPClient http;
      http.begin(client, serverName);
      String httpRequestData = String(payload);  
      int httpResponseCode = http.POST(httpRequestData);
      http.end();

  // Check response
      // Serial.print("\nResponse:\t" + String(httpResponseCode));

      // Increment test counters
      if (httpResponseCode == 204){
        ++http204;
        }
      if (httpResponseCode == -1){
        ++http1;
        }
      if (httpResponseCode == -11){
        ++http11;
        }
 }


void softReset()
{
  asm volatile ("  jmp 0");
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


void loop()
{
  // loop runs:
}
