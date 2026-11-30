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
