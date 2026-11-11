E-Paper Calendar Display

A Wi-Fi-connected e-paper dashboard that shows what's on your Google Calendar right now, when it ends, plus the current time and weather. Written in C++ for ELECROW ESP32 E-Ink Display.

Features
Live current event pulled from every calendar on your Google account (personal, shared, and subscribed)
End time for the current event, converted to 12-hour AM/PM format
Free-time state: shows "FREEDOM !" when nothing is scheduled
Time and weather displayed alongside the schedule
OAuth 2.0 authentication to the Google Calendar API using Bearer tokens
Verified TLS: all HTTPS requests validate the server certificate against a pinned root CA (no setInsecure())
Low-power-friendly display: e-paper only redraws the regions that change
How It Works
ESP32 --Wi-Fi--> NTP server           (sync local time)
      --HTTPS--> Google Calendar API  (list calendars, query current events)
      --HTTPS--> [Weather API]        (current conditions)
      --SPI----> E-paper display      (draw event, end time, clock, weather)
On boot, the device connects to Wi-Fi and syncs time over NTP.
It calls users/me/calendarList to get every calendar ID on the account.
For each calendar, it queries events with a tiny timeMin/timeMax window around the current moment, so only events happening right now are returned.
All-day events are skipped. The first timed event found becomes the current event, and its end time is parsed and formatted.
The display is updated with the event, end time, clock, and weather.
Hardware
Part	Model
Microcontroller	[ESP32 dev board, e.g. ESP32-WROOM-32]
Display	[e-paper model, e.g. 7.5" 800x480]
Driver board	[driver HAT/board, if any]
Power	[USB / battery]
Wiring
Display pin	ESP32 pin
BUSY	[GPIO]
RST	[GPIO]
DC	[GPIO]
CS	[GPIO]
CLK	[GPIO]
DIN	[GPIO]
VCC / GND	3.3V / GND
Software Requirements
Arduino IDE or PlatformIO with ESP32 board support
Libraries:
WiFi, WiFiClientSecure, HTTPClient (included with ESP32 core)
Arduino_JSON
[e-paper driver library, e.g. the vendor's EPD library]
Setup
1. Google Calendar API credentials
Create a project in the Google Cloud Console.
Enable the Google Calendar API.
Configure the OAuth consent screen and create OAuth 2.0 credentials ([client type, e.g. Desktop app / TVs and Limited Input devices]).
Complete the OAuth flow once to obtain a refresh token with the read-only calendar scope: https://www.googleapis.com/auth/calendar.readonly

[Describe how your device obtains and refreshes the access token, e.g. exchanges the refresh token at https://oauth2.googleapis.com/token when the access token expires.]

2. Secrets file

Create secrets.h (this file is git-ignored):

cpp
#pragma once

#define WIFI_SSID        "your-wifi-name"
#define WIFI_PASSWORD    "your-wifi-password"

#define GOOGLE_CLIENT_ID      "your-client-id"
#define GOOGLE_CLIENT_SECRET  "your-client-secret"
#define GOOGLE_REFRESH_TOKEN  "your-refresh-token"

#define WEATHER_API_KEY  "your-weather-key"
#define WEATHER_LOCATION "[city or lat,lon]"

Never commit secrets.h. Add it to .gitignore before your first commit. If a token or secret is ever pushed, revoke it in the Google Cloud Console and generate a new one.

3. TLS certificate

The device verifies Google's servers with client.setCACert(rootCA). Google's APIs currently chain to the GTS Root R1 certificate. Place the PEM in certs.h as a string constant.

Root certificates expire and get rotated. If HTTPS requests suddenly start failing, check whether the pinned root CA needs updating.

4. Timezone

Set your timezone with configTzTime(), for example for US Eastern:

cpp
configTzTime("EST5EDT,M3.2.0,M11.1.0", "pool.ntp.org");

Without this, the time offset used in Calendar API queries will be wrong.

5. Flash
Select your board and port in the Arduino IDE.
Build and upload.
Open the Serial Monitor at 115200 baud to see connection status and the current event.

Design Notes
URL-encoding: calendar IDs contain characters like @ and # and timestamps contain + or :, so IDs and query parameters are percent-encoded before each request.
Multiple calendars: the device lists all calendars first and stops at the first one with a current timed event.
Error handling: non-200 responses are logged with the API's error body and that calendar is skipped rather than parsed.
Display refresh: only the regions that change are redrawn, reducing flicker and refresh time.
Troubleshooting
Symptom	Likely cause
400 Bad Request from Calendar API	Unencoded calendar ID or timestamp in the URL
401 Unauthorized	Access token expired or refresh token revoked
TLS handshake fails	Wrong or expired root CA, or device clock not synced
Time is off by hours	Timezone not set with configTzTime()
Shows "FREEDOM !" while an event is running	The event is all-day (skipped) or on a calendar the account can't read
Roadmap
 Deep sleep between refreshes for battery operation
 3D-printed enclosure
