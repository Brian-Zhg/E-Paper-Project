#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Arduino_JSON.h>
#include "EPD.h"
#include "pic.h"
#include "secrets.h"
#include "cert.h"
#include <vector>
#include <time.h>

// ---------------------------------------------------------------------------
// Forward declarations (explicit, because Arduino's auto-prototypes can choke
// on functions that return std::vector)
// ---------------------------------------------------------------------------
std::vector<String> calendarGetAll();
bool calendarGet();
bool refreshAccessToken();
void js_analysis();
void Update_Display();
String httpGETRequest(const char* serverName);
String urlEncode(const String& s);
bool ensureWifi();
bool syncTime(uint32_t timeoutMs);
void clearTime();
void borders();
void clear_all();

// ---------------------------------------------------------------------------
// Config
// ---------------------------------------------------------------------------
#define TZ_INFO "EST5EDT,M3.2.0/2,M11.1.0/2"   // US Eastern, handles DST automatically
#define TZ_NAME "America/New_York"             // Same zone, in Google's format
#define NTP_SERVER "pool.ntp.org"

#define pic_temp_X 216
#define pic_temp_Y 64
#define pic_humi_X 192
#define pic_humi_Y 88
#define pic_event_X 168
#define pic_event_Y 48
#define pic_freedom_X 240
#define pic_freedom_Y 240

uint8_t ImageBW[27200];

unsigned long lastAnalysisTime = 0;
unsigned long lastCalendarListFetch = 0;

String city = "Brooklyn";
String countryCode = "5108815";

String accessToken;
time_t tokenExpiresAt = 0;

String jsonBuffer;
int httpResponseCode = 0;
JSONVar myObject;

String temperature = "--";
String humidity = "--";
String city_js;

String currentEvent = "FREEDOM !";
String endTime;   // "3:30 PM" (display)
String rawTime;   // "2026-12-15T15:30:00-05:00" (for math)
String timeLeft;

std::vector<String> calendarIds;

String serverPath = "http://api.openweathermap.org/data/2.5/weather?q=" + city + "," + countryCode + "&APPID=" + OPENWEATHER_API_KEY + "&units=imperial";

// ---------------------------------------------------------------------------
void setup() {
  Serial.begin(9600);

  pinMode(7, OUTPUT);
  digitalWrite(7, HIGH);

  EPD_GPIOInit();
  Paint_NewImage(ImageBW, EPD_W, EPD_H, Rotation, WHITE);
  Paint_Clear(WHITE);
  borders();

  ensureWifi();

  // Wait until NTP has really set the clock instead of a blind delay
  if (!syncTime(20000)) {
    Serial.println("NTP sync failed, will keep trying in loop");
  }

  clear_all();
  EPD_Clear_R26A6H();  // Write the first frame into the 26h register to avoid flicker

  js_analysis();
  lastAnalysisTime = millis();

  Update_Display();
}

void loop() {
  unsigned long nowMs = millis();

  ensureWifi();

  // Make sure the clock is valid (e.g. after a long WiFi outage)
  struct tm t;
  if (!getLocalTime(&t, 1000) || t.tm_year < 124) {
    syncTime(10000);
  }

  // Weather every 30 minutes
  if (nowMs - lastAnalysisTime >= 30UL * 60000UL) {
    js_analysis();
    lastAnalysisTime = nowMs;
  }

  Update_Display();  // refreshes the calendar, then redraws the screen

  // Sleep until the start of the next minute so the clock stays accurate.
  // (Light delay, not deep sleep: deep sleep reboots the chip, which would
  // re-run setup() and fully clear the e-paper every minute.)
  if (getLocalTime(&t, 1000)) {
    uint32_t waitMs = (60 - t.tm_sec) * 1000UL;
    delay(waitMs);
  } else {
    delay(60000);
  }
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
bool ensureWifi() {
  if (WiFi.status() == WL_CONNECTED) return true;

  Serial.println("Connecting to WiFi...");
  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    delay(500);
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("WiFi connected. IP: ");
    Serial.println(WiFi.localIP());
    return true;
  }
  Serial.println("WiFi connection failed");
  return false;
}

bool syncTime(uint32_t timeoutMs) {
  configTzTime(TZ_INFO, NTP_SERVER);
  struct tm t;
  unsigned long start = millis();
  while (millis() - start < timeoutMs) {
    if (getLocalTime(&t, 1000) && t.tm_year >= 124) {  // year >= 2024 means it's really set
      Serial.println(&t, "Time synced: %A %B %d %H:%M:%S %Z");
      return true;
    }
  }
  return false;
}

String urlEncode(const String& s) {
  String out;
  const char* hex = "0123456789ABCDEF";
  for (unsigned int i = 0; i < s.length(); i++) {
    char c = s[i];
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out += c;
    } else {
      out += '%';
      out += hex[(c >> 4) & 0xF];
      out += hex[c & 0xF];
    }
  }
  return out;
}

void clear_all() {
  EPD_FastMode1Init();
  EPD_Display_Clear();
  EPD_Update();
}

// ---------------------------------------------------------------------------
// Display
// ---------------------------------------------------------------------------
void Update_Display() {
  time_t t;
  time(&t);
  struct tm* timeinfo = localtime(&t);
  if (timeinfo == NULL || timeinfo->tm_year < 124) {
    Serial.println("Failed to get time");
    return;
  }

  Serial.println("----------The screen time display is about to refresh----------");

  // Refresh calendar data (token is refreshed inside if needed)
  if (WiFi.status() == WL_CONNECTED) {
    calendarGet();
  }

  static char buff1[20];  // Date
  static char buff2[20];  // Time
  char buffer[40];
  char title[40];

  if (timeinfo->tm_hour > 20 || timeinfo->tm_hour < 7) {
    Paint_Clear(WHITE);
    EPD_ShowPicture(396 - (pic_freedom_X / 2), 135 - (pic_freedom_Y / 2), pic_freedom_X, pic_freedom_Y, gImage_freedom, WHITE);
  } else {
    Paint_Clear(WHITE);
    borders();

    sprintf(buff1, "%02d/%02d/%02d", timeinfo->tm_mon + 1, timeinfo->tm_mday, (timeinfo->tm_year + 1900) % 100);

    // 12-hour clock: 0 -> 12 AM, 12 -> 12 PM, 13 -> 1 PM
    int hour = timeinfo->tm_hour % 12;
    if (hour == 0) hour = 12;
    const char* timeOfDay = (timeinfo->tm_hour >= 12) ? "PM" : "AM";
    sprintf(buff2, "%02d:%02d %s", hour, timeinfo->tm_min, timeOfDay);

    snprintf(title, sizeof(title), "%.32s", currentEvent.c_str());

    const char* daysOfWeek[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
    const char* dayOfWeek = daysOfWeek[timeinfo->tm_wday];

    EPD_ShowString(54, 120, buff1, 24, BLACK);
    EPD_ShowString(0, 10, buff2, 96, BLACK);
    EPD_DrawRectangle(214, 120, 398, 144, WHITE, true);
    EPD_ShowString(306 - (strlen(dayOfWeek) * 6), 120, dayOfWeek, 24, BLACK);

    // Temperature (String must go through .c_str() when used with %s)
    memset(buffer, 0, sizeof(buffer));
    snprintf(buffer, sizeof(buffer), "%s F", temperature.c_str());
    EPD_ShowString(110, 220, buffer, 24, BLACK);

    // Humidity ("%%" prints a literal percent sign)
    memset(buffer, 0, sizeof(buffer));
    snprintf(buffer, sizeof(buffer), "%s %%", humidity.c_str());
    EPD_ShowString(310, 220, buffer, 24, BLACK);

    // Calendar
    bool isFree = (currentEvent == "FREEDOM !");

    EPD_DrawRectangle(410, 60, 790, 140, WHITE, true);
    EPD_ShowString(600 - (6 * strlen(title)), 88, title, 24, BLACK);
    Serial.print("Title: ");
    Serial.println(title);

    if (isFree) {
      clearTime();
    }

    EPD_ShowString(456, 160, "Time End", 24, WHITE);
    EPD_ShowString(642, 160, "Time Left", 24, WHITE);

    if (endTime != "") {
      EPD_ShowString(456, 219, endTime.c_str(), 24, BLACK);
    } else {
      EPD_DrawRectangle(456, 207, 552, 243, WHITE, true);
    }

    // Time left: build real timestamps so it's right across midnight and DST changes
    timeLeft = "";
    if (!isFree && rawTime.length() >= 16) {
      struct tm endTm = {};
      endTm.tm_year = rawTime.substring(0, 4).toInt() - 1900;
      endTm.tm_mon = rawTime.substring(5, 7).toInt() - 1;
      endTm.tm_mday = rawTime.substring(8, 10).toInt();
      endTm.tm_hour = rawTime.substring(11, 13).toInt();
      endTm.tm_min = rawTime.substring(14, 16).toInt();
      endTm.tm_isdst = -1;  // let the TZ rules decide
      time_t endEpoch = mktime(&endTm);

      long minsLeft = (long)((endEpoch - t) / 60);
      if (minsLeft >= 60) {
        timeLeft += String(minsLeft / 60) + " hr ";
      }
      if (minsLeft >= 1) {
        long m = minsLeft % 60;
        if (m > 0 || minsLeft < 60) {
          timeLeft += String(m) + " mins";
        }
      }
    }

    EPD_DrawRectangle(605, 200, 761, 260, WHITE, true);
    EPD_ShowString(695 - (timeLeft.length() * 6), 219, timeLeft.c_str(), 24, BLACK);

    Serial.println("* * * * * * The screen has been refreshed * * * * * *");
  }

  EPD_Display(ImageBW);
  EPD_PartUpdate();
}

// ---------------------------------------------------------------------------
// Weather
// ---------------------------------------------------------------------------
void js_analysis() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi Disconnected");
    return;
  }

  // Try up to 3 times instead of looping forever on a bad response
  bool ok = false;
  for (int attempt = 0; attempt < 3 && !ok; attempt++) {
    jsonBuffer = httpGETRequest(serverPath.c_str());
    Serial.println(jsonBuffer);

    if (httpResponseCode == 200) {
      myObject = JSON.parse(jsonBuffer);
      if (JSON.typeof(myObject) != "undefined") {
        ok = true;
        break;
      }
      Serial.println("Parsing input failed!");
    }
    delay(2000);
  }

  if (!ok) {
    Serial.println("Weather update failed, keeping old values");
    return;
  }

  double temp = (double)myObject["main"]["temp"];
  temperature = String((int)round(temp));
  humidity = String((int)myObject["main"]["humidity"]);
  city_js = (const char*)myObject["name"];

  Serial.print("Obtained temperature: ");
  Serial.println(temperature);
  Serial.print("Obtained humidity: ");
  Serial.println(humidity);
  Serial.print("Obtained city_js: ");
  Serial.println(city_js);
}

String httpGETRequest(const char* serverName) {
  WiFiClient client;
  HTTPClient http;

  http.begin(client, serverName);
  httpResponseCode = http.GET();

  String payload = "{}";

  if (httpResponseCode > 0) {
    Serial.print("HTTP Response code: ");
    Serial.println(httpResponseCode);
    payload = http.getString();
  } else {
    Serial.print("Error code: ");
    Serial.println(httpResponseCode);
  }
  http.end();

  return payload;
}

// ---------------------------------------------------------------------------
// Google auth + calendar
// ---------------------------------------------------------------------------
bool refreshAccessToken() {
  WiFiClientSecure client;
  HTTPClient http;

  client.setCACert(root_ca);
  http.begin(client, "https://oauth2.googleapis.com/token");
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");

  String body = "client_id=" + String(GOOGLE_CLIENT_ID)
                + "&client_secret=" + String(GOOGLE_CLIENT_SECRET)
                + "&refresh_token=" + String(GOOGLE_REFRESH_TOKEN)
                + "&grant_type=refresh_token";

  int code = http.POST(body);
  Serial.print("Token HTTP Status Code: ");
  Serial.println(code);

  if (code < 0) {
    Serial.println(http.errorToString(code));
    http.end();
    return false;
  }

  String response = http.getString();
  http.end();

  JSONVar doc = JSON.parse(response);
  if (JSON.typeof(doc) == "undefined" || JSON.typeof(doc["access_token"]) == "undefined") {
    Serial.println("Token response had no access_token");
    return false;
  }

  accessToken = (const char*)doc["access_token"];
  int expiresIn = JSON.typeof(doc["expires_in"]) == "undefined" ? 3600 : (int)doc["expires_in"];
  tokenExpiresAt = time(NULL) + expiresIn - 120;  // refresh 2 minutes early
  return true;
}

// Returns the cached calendar list, refetching at most once an hour
std::vector<String> calendarGetAll() {
  if (!calendarIds.empty() && millis() - lastCalendarListFetch < 60UL * 60000UL) {
    return calendarIds;
  }

  WiFiClientSecure client;
  HTTPClient http;
  client.setCACert(root_ca);

  http.begin(client, "https://www.googleapis.com/calendar/v3/users/me/calendarList");
  http.addHeader("Authorization", "Bearer " + accessToken);
  int httpCode = http.GET();

  if (httpCode == 401) {
    accessToken = "";  // force a token refresh next time
  }
  if (httpCode != 200) {
    Serial.print("CalendarList HTTP Status Code: ");
    Serial.println(httpCode);
    http.end();
    return calendarIds;  // keep whatever we had
  }

  String response = http.getString();
  http.end();

  JSONVar doc = JSON.parse(response);
  std::vector<String> fresh;
  for (int i = 0; i < doc["items"].length(); i++) {
    fresh.push_back((const char*)doc["items"][i]["id"]);
  }

  if (!fresh.empty()) {
    calendarIds = fresh;
    lastCalendarListFetch = millis();
  }
  return calendarIds;
}

// Looks for a timed event happening right now. Returns true if the lookup worked.
bool calendarGet() {
  if (accessToken == "" || time(NULL) > tokenExpiresAt) {
    if (!refreshAccessToken()) return false;
  }

  time_t now = time(NULL);
  time_t afterNow = now + 1;
  time_t beforeNow = now - 1;

  struct tm beforeInfo, afterInfo, nowInfo;
  localtime_r(&beforeNow, &beforeInfo);
  localtime_r(&afterNow, &afterInfo);
  localtime_r(&now, &nowInfo);

  char before[25], after[25], offset[8];
  strftime(before, sizeof(before), "%Y-%m-%dT%H:%M:%S", &beforeInfo);
  strftime(after, sizeof(after), "%Y-%m-%dT%H:%M:%S", &afterInfo);
  strftime(offset, sizeof(offset), "%z", &nowInfo);  // e.g. -0400 (EDT) or -0500 (EST)

  String off = String(offset);  // -0400 -> -04:00
  String formattedOffset = off.substring(0, 3) + ":" + off.substring(3);

  String timestampBefore = String(before) + formattedOffset;
  String timestampAfter = String(after) + formattedOffset;

  String newEvent = "";
  String newEndTime = "";
  String newRaw = "";
  bool allOk = true;

  std::vector<String> calendars = calendarGetAll();
  if (calendars.empty()) return false;

  for (size_t i = 0; i < calendars.size() && newEvent == ""; i++) {
    WiFiClientSecure client;
    HTTPClient http;
    client.setCACert(root_ca);

    // Calendar IDs contain characters like @ and # so they must be URL-encoded.
    // timeZone makes Google return every calendar's times in Eastern, DST included.
    String url = "https://www.googleapis.com/calendar/v3/calendars/" + urlEncode(calendars[i]) + "/events"
                 + "?timeMin=" + urlEncode(timestampBefore)
                 + "&timeMax=" + urlEncode(timestampAfter)
                 + "&timeZone=" + urlEncode(TZ_NAME)
                 + "&singleEvents=true"
                 + "&maxResults=4";

    if (!http.begin(client, url)) {
      Serial.println("Failed to initialize HTTP connection");
      allOk = false;
      continue;
    }

    http.addHeader("Authorization", "Bearer " + accessToken);
    int httpCode = http.GET();
    Serial.print("Calendar HTTP Status Code: ");
    Serial.println(httpCode);

    if (httpCode == 401) {
      accessToken = "";  // expired early, refresh on the next pass
      allOk = false;
      http.end();
      break;
    }
    if (httpCode != 200) {
      allOk = false;
      http.end();
      continue;
    }

    String response = http.getString();
    http.end();

    JSONVar doc = JSON.parse(response);

    for (int x = 0; x < doc["items"].length(); x++) {
      // All-day events have start.date and no start.dateTime; skip them
      if (JSON.typeof(doc["items"][x]["start"]["dateTime"]) == "undefined") continue;
      if (JSON.typeof(doc["items"][x]["end"]["dateTime"]) == "undefined") continue;

      String summary = "";
      if (JSON.typeof(doc["items"][x]["summary"]) != "undefined") {
        summary = (const char*)doc["items"][x]["summary"];
      }
      newEvent = summary == "" ? "(No title)" : summary;
      newRaw = (const char*)doc["items"][x]["end"]["dateTime"];
      break;
    }
  }

  // If any lookup failed and we found nothing, keep showing the previous state
  // instead of wrongly flipping to "FREEDOM !"
  if (newEvent == "" && !allOk) {
    return false;
  }

  if (newEvent == "") {
    currentEvent = "FREEDOM !";
    endTime = "";
    rawTime = "";
    return true;
  }

  // Build "3:30 PM" from the end time string
  int endHour = newRaw.substring(11, 13).toInt();
  String endMinute = newRaw.substring(14, 16);
  bool isAM = endHour < 12;
  endHour = endHour % 12;
  if (endHour == 0) endHour = 12;

  currentEvent = newEvent;
  rawTime = newRaw;
  endTime = String(endHour) + ":" + endMinute + (isAM ? " AM" : " PM");

  Serial.print("End time: ");
  Serial.println(endTime);
  return true;
}

void clearTime() {
  EPD_DrawRectangle(418, 204, 590, 260, WHITE, true);
  EPD_DrawRectangle(610, 204, 790, 260, WHITE, true);
}

// ---------------------------------------------------------------------------
// Static borders and icons
// ---------------------------------------------------------------------------
void borders() {
  EPD_DrawLine(0, 150, 792, 150, BLACK);
  EPD_DrawLine(0, 113, 408, 113, BLACK);
  EPD_DrawLine(204, 113, 204, 150, BLACK);
  EPD_DrawLine(408, 0, 408, 270, BLACK);
  EPD_DrawRectangle(408, 150, 790, 194, BLACK, true);
  EPD_DrawRectangle(408, 0, 790, 48, BLACK, true);
  EPD_DrawLine(600, 150, 600, 194, WHITE);
  EPD_DrawLine(600, 195, 600, 270, BLACK);

  EPD_ShowPicture(0, 160, pic_temp_X, pic_temp_Y, gImage_pic_temp, WHITE);
  EPD_ShowPicture(200, 152, pic_humi_X, pic_humi_Y, gImage_pic_humi, WHITE);
  EPD_ShowPicture(515, 0, pic_event_X, pic_event_Y, gImage_currentEvent, WHITE);
  EPD_DrawRectangle(675, 0, 790, 48, BLACK, true);
}