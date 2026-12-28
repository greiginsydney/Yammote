# Yammote
A small, two zone, Wi-Fi remote control for the Yamaha surround sound processor family.

<p align="middle">
   <img src="https://github.com/user-attachments/assets/aed9215b-1e52-4389-abca-6d9918bf1c1e" width="60%">
</p>

## Features

 - Sleeps to conserve battery power when it’s left alone
  - Wakes and connects to Wi-Fi when moved
  - Registers to DHCP as “yammote” so you can easily find it
  - Three control buttons: volume up/down and Mute
  - A side-mounted slide switch to allow control of either Main or Zone 2
  - On each change of the Zone switch it checks the selected zone is switched on, and if not, turns it on
  - Returns to sleep after a pre-configured period of inactivity, disconnecting from the Wi-Fi before it does
  - Before sleeping it reads the battery voltage and flashes the LED to get your attention if a recharge is required
  - Recharge by plugging in a USB-C cable
  - The provided case design includes rear holes and guides that you can poke some filament in to press the ESP32’s Boot and Reset buttons

## Schematic 

There’s nothing much to it.

<img width="800" height="355" alt="yammote-schematic" src="https://github.com/user-attachments/assets/2ca6bda0-9b63-4277-a8a3-617e55cbc12b" />

## Read more...

It has a full page here at https://greiginsydney.com/yammote
