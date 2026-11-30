# Fuel Price Display Controller

An ESP8266 display-controller prototype with a local web dashboard for independently updating petrol and diesel panels. The last settings are stored in EEPROM.

**Stage** · Firmware prototype

## System overview

```mermaid
flowchart TD
    n0["Local dashboard"] --> n1["ESP8266 price and layout logic"]
    n1["ESP8266 price and layout logic"] --> n2["EEPROM settings"]
    n2["EEPROM settings"] --> n3["Petrol and diesel display panels"]
```

## Project notes

- The display driver supports four- and five-digit layouts.
- Its phone-friendly dashboard is served from the controller over a local Wi-Fi access point.

## Pin assignments

| Board | Signal | Pin | Notes |
| --- | --- | --- | --- |
| Wemos D1 Mini (ESP8266) | Shift-register serial data | D7 | DATA_PIN |
| Wemos D1 Mini (ESP8266) | Shift-register clock | D5 | CLK_PIN |
| Wemos D1 Mini (ESP8266) | Petrol display strobe | D1 | STR_PETROL_PIN |
| Wemos D1 Mini (ESP8266) | Diesel display strobe | D2 | STR_DIESEL_PIN |

## Setup and verification

1. Use display hardware on a low-voltage test bench. Test each panel separately with dummy values.
2. Check each display layout and verify that a restart restores saved test settings.

## Configuration notes

- The pin names use the D1 Mini board silk labels from the source. The project is a price display controller, with no documented dispenser connection.
