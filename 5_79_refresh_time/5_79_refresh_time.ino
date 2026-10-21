#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Arduino_JSON.h>
#include "EPD.h"
#include "pic.h"
#include "secrets.h"
#include "cert.h"
#include <vector>

std::vector<String> calendarGetAll();

#include <time.h>

#define pic_temp_X 216   //The width of the resolution of the temperature icon
#define pic_temp_Y 64    //The height of the resolution of the temperature icon
#define pic_humi_X 192   //The width c of the resolution of the humidity icon
#define pic_humi_Y 88    //The height c of the resolution of the humidity icon
#define pic_event_X 168  //The width c of the resolution of the calendar icon
#define pic_event_Y 48   //The width c of the resolution of the calendar icon


//Define a black and white image array as a buffer for electronic paper display
uint8_t ImageBW[27200];  //Define the buffer size based on the resolution of the electronic paper display screen

unsigned long lastUpdateTime = 0;     // The timestamp of the last update time
unsigned long lastAnalysisTime = 0;   // Last analysis timestamp
unsigned long lastCalendarCheck = 0;  //checks last time called google calendar api
//****************************************************************************************

// Replace with actual city and country codes
String city = "Brooklyn";        // City Name
String countryCode = "5108815";  // The country code of the city
String accessToken;

// Define variables related to JSON data
String jsonBuffer;
int httpResponseCode;
JSONVar myObject;

// Define variables related to weather information
String temperature;
String humidity;
String city_js;

//Defines variables related to Google calendar calls
String currentEvent;
String endTime;
String rawTime;
String timeLeft;

// Build URL for OpenWeatherMap API request
String serverPath = "http://api.openweathermap.org/data/2.5/weather?q=" + city + "," + countryCode + "&APPID=" + OPENWEATHER_API_KEY + "&units=imperial";

//****************************************************************************************
void setup() {
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  ;  //  Connect to WIFI

  Serial.begin(9600);
  while (WiFi.status() != WL_CONNECTED) {
    Serial.println("Connecting...");
    delay(3000);  //  Waiting - Connect to WIFI
  }
  Serial.println("WiFi is connected.");
  Serial.print("IP address: ");
  Serial.println(WiFi.localIP());

  pinMode(7, OUTPUT);
  digitalWrite(7, HIGH);

  EPD_GPIOInit();
  Paint_NewImage(ImageBW, EPD_W, EPD_H, Rotation, WHITE);
  Paint_Clear(WHITE);

  // Draw partition lines
  EPD_DrawLine(0, 150, 792, 150, BLACK);               // Draw a horizontal line
  EPD_DrawLine(0, 113, 408, 113, BLACK);               // Draw a horizontal line below time
  EPD_DrawLine(204, 113, 204, 150, BLACK);             // Draw a vertical line dividing day and DOTW
  EPD_DrawLine(408, 0, 408, 270, BLACK);               // Draw a vertical line (next to time)
  EPD_DrawRectangle(408, 150, 790, 194, BLACK, true);  // Makes dark square
  EPD_DrawRectangle(408, 0, 790, 48, BLACK, true);     // Makes dark square for event image
  EPD_DrawLine(600, 150, 600, 194, WHITE);             // Makes white line seperating time end and time remain
  EPD_DrawLine(600, 195, 600, 270, BLACK);             // Makes black line seperating time end and time remain

  EPD_ShowPicture(0, 160, pic_temp_X, pic_temp_Y, gImage_pic_temp, WHITE);        //  Display temperature icon
  EPD_ShowPicture(200, 152, pic_humi_X, pic_humi_Y, gImage_pic_humi, WHITE);      //  Display humidity icon
  EPD_ShowPicture(515, 0, pic_event_X, pic_event_Y, gImage_currentEvent, WHITE);  //  Display event icon
  EPD_DrawRectangle(675, 0, 790, 48, BLACK, true);                                // Makes dark square

  const char* ntpServer = "pool.ntp.org";  //The name of the server
  configTime(-4 * 3600, 0, ntpServer);     // time zone
  delay(3000);                             //  Waiting - Update Time

  clear_all();
  EPD_Clear_R26A6H();  // Write the first frame into the 26h register to ensure that the screen does not flicker during refresh
  js_analysis();
  Update_Display();
  //test
  WiFiClientSecure testClient;
  struct tm timeinfo;

  if (getLocalTime(&timeinfo)) {
    Serial.println(&timeinfo, "%Y-%m-%d %H:%M:%S");
  } else {
    Serial.println("Time not synchronized");
  }
  testClient.setCACert(root_ca);

  if (testClient.connect("oauth2.googleapis.com", 443)) {
    Serial.println("Google HTTPS connection succeeded");
    testClient.stop();
  } else {
    Serial.println("Google HTTPS connection failed");

    char errorBuffer[200];
    int errorCode = testClient.lastError(errorBuffer, sizeof(errorBuffer));

    Serial.printf("TLS error code: %d\n", errorCode);
    Serial.println(errorBuffer);
  }
}

void loop() {
  unsigned long currentTime = millis();

  if (currentTime - lastUpdateTime >= 60000) {  // Execute every minute
    Update_Display();                           //  Update time, temperature and humidity
    lastUpdateTime = currentTime;
  }
  // Check if it's been more than thirty minutes since the last analysis
  if (currentTime - lastAnalysisTime >= 30 * 60000) {  // Execute every 30 minutes
    jsonBuffer = httpGETRequest(serverPath.c_str());
    Serial.println(jsonBuffer);  // Print the obtained JSON data
    js_analysis();               // Analyze weather data to obtain temperature and humidity
    lastAnalysisTime = currentTime;
  }
  if (currentTime - lastCalendarCheck >= 10 * 60000) {  // Execute every 30 minutes
    calendarGet();
    lastCalendarCheck = currentTime;
  }
}

void clear_all() {
  EPD_FastMode1Init();
  EPD_Display_Clear();
  EPD_Update();
}

//  Update time and temperature/humidity
void Update_Display() {
  // Get current time information
  time_t t;
  time(&t);
  struct tm* timeinfo = localtime(&t);
  if (timeinfo == NULL) {
    Serial.println("Failed to get time");
    return;
  }
  Serial.println("----------The screen time display is about to refresh----------");
  refreshAccessToken();
  calendarGetAll();
  calendarGet();
  delay(1000);
  Serial.print("Current time: ");
  Serial.println(asctime(timeinfo));
  Serial.print("Temperature: ");
  Serial.println(temperature);

  //Update time
  static char buff1[20];  //Storage Year Month Day
  static char buff2[20];  //Storage hour minute
  char buffer[40];        // Used for storing temperature and humidity
  char title[40];         // Stores title of event

  sprintf(buff1, "%02d/%02d/%02d", timeinfo->tm_mon + 1, timeinfo->tm_mday, (timeinfo->tm_year + 1900) % 100);  //  Storage Year、Month and Day
  int hour;
  String timeOfDay;
  if (timeinfo->tm_hour > 12) {
    hour = (timeinfo->tm_hour) - 12;
    timeOfDay = "PM";
  } else if (timeinfo->tm_hour == 0) {
    hour = 12;
    timeOfDay = "AM";
  } else {
    hour = timeinfo->tm_hour;
    timeOfDay = "AM";
  }
  sprintf(buff2, "%02d:%02d %s", hour, timeinfo->tm_min, timeOfDay.c_str());  //Storage hour and minute
  sprintf(title, "%.32s", currentEvent.c_str());                              //stores current event
  //Obtain the day of the week
  const char* daysOfWeek[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
  const char* dayOfWeek = daysOfWeek[timeinfo->tm_wday];  //Store the day of the week (tmw_day represents Sunday from 0 to 6, Monday to Saturday)


  // Display new time
  EPD_ShowString(54, 120, buff1, 24, BLACK);                                 //  Print Year Month Day
  EPD_ShowString(0, 10, buff2, 96, BLACK);                                   //  Printing time
  EPD_DrawRectangle(214, 120, 398, 144, WHITE, true);                        //  Clears block before printing day
  EPD_ShowString(306 - (strlen(dayOfWeek) * 6), 120, dayOfWeek, 24, BLACK);  //  Print the day of the week
  //  Display temperature
  memset(buffer, 0, sizeof(buffer));
  snprintf(buffer, sizeof(buffer), "%s F", temperature);  // Format temperature as a string
  //start 110
  EPD_ShowString(110, 220, buffer, 24, BLACK);  //  Display temperature
  // Display humidity
  memset(buffer, 0, sizeof(buffer));
  snprintf(buffer, sizeof(buffer), "%s %", humidity);  // Format humidity as a string
  EPD_ShowString(310, 220, buffer, 24, BLACK);         // Display humidity
  Serial.println("* * * * * * The screen time display has been refreshed * * * * * *");
  //Display calendar information
  EPD_DrawRectangle(410, 60, 790, 140, WHITE, true);                // Clears area
  EPD_ShowString(600 - (6 * strlen(title)), 88, title, 24, BLACK);  // Dispalys summary
  Serial.println("Title:");
  Serial.print(title);
  Serial.println();
  if (strcmp(title, "FREEDOM !") == 0) {
    clearTime();
  }
  EPD_ShowString(456, 160, "Time End", 24, WHITE);   // Time end text
  EPD_ShowString(642, 160, "Time Left", 24, WHITE);  // Time left text
  if (endTime != "") {
    EPD_ShowString(456, 219, endTime.c_str(), 24, BLACK);  // Displays Time end
  } else {
    EPD_DrawRectangle(456, 207, 552, 243, WHITE, true);  // Clears area
  }
  //convert times to minutes
  if (strcmp(title, "FREEDOM !") != 0) {
    Serial.println("this is true?");
    int tempTime = ((atoi(rawTime.substring(11, 13).c_str()) * 60 + atoi(rawTime.substring(14, 16).c_str())) - ((timeinfo->tm_hour) * 60 + timeinfo->tm_min));
    timeLeft = "";
    if (tempTime >= 60) {
      timeLeft += String(tempTime / 60) + " hr ";
    }
    if (tempTime > 1) {
      timeLeft += String(tempTime % 60) + " mins";
    }
  } else {
    timeLeft = "";
  }


  EPD_DrawRectangle(605, 200, 761, 260, WHITE, true);
  EPD_ShowString(695 - (timeLeft.length() * 6), 219, timeLeft.c_str(), 24, BLACK);  // Displays Time left

  // Serial.println("Raw Hour: " + rawTime.substring(11, 13));
  // Serial.println("Raw Minute: " + rawTime.substring(14, 16));
  // Serial.println("Raw day:" + rawTime.substring(8, 10));
  // Serial.println("Current Hour: " + String(timeinfo->tm_hour));
  // Serial.println("Current Minute: " + String(timeinfo->tm_min));
  // Serial.println("Current Day: " + String(timeinfo->tm_mday));

  // update display
  EPD_Display(ImageBW);
  EPD_PartUpdate();
}

void js_analysis() {
  // Check if successfully connected to WiFi network
  if (WiFi.status() == WL_CONNECTED) {
    // // Build URL for OpenWeatherMap API request

    // Loop until a valid HTTP response code of 200 is obtained
    while (httpResponseCode != 200) {
      // Send HTTP GET request and retrieve response content
      jsonBuffer = httpGETRequest(serverPath.c_str());
      Serial.println(jsonBuffer);         // Print the obtained JSON data
      myObject = JSON.parse(jsonBuffer);  // Parse JSON data

      // Check if JSON parsing is successful
      if (JSON.typeof(myObject) == "undefined") {
        Serial.println("Parsing input failed!");  // Prompt message when parsing fails
        return;                                   // If parsing fails, exit the function
      }
      delay(2000);  //Wait for 2 seconds and retry
    }

    // Extract weather information from parsed JSON data
    float temp = (double)myObject["main"]["temp"];
    temp = round(temp);
    temperature = JSON.stringify(temp);                       // Extract temperature
    humidity = JSON.stringify(myObject["main"]["humidity"]);  // Extract humidity
    city_js = JSON.stringify(myObject["name"]);               // Extract  city

    // Print extracted weather information
    Serial.print("Obtained temperature: ");
    Serial.println(temperature);
    Serial.print("Obtained humidity: ");
    Serial.println(humidity);
    Serial.print("Obtained city_js: ");
    Serial.println(city_js);
  } else {
    //If WiFi is disconnected, print a prompt message
    Serial.println("WiFi Disconnected");
  }
}

//Define the function for HTTP GET requests
String httpGETRequest(const char* serverName) {
  WiFiClient client;
  HTTPClient http;

  //Initialize the HTTP client and specify the requested server URL
  http.begin(client, serverName);

  // Send HTTP GET request
  httpResponseCode = http.GET();

  // The response content returned by initialization
  String payload = "{}";

  //Check the response code and process the response content
  if (httpResponseCode > 0) {
    Serial.print("HTTP Response code: ");
    Serial.println(httpResponseCode);  // Print response code
    payload = http.getString();        // Obtain response content
  } else {
    Serial.print("Error code: ");
    Serial.println(httpResponseCode);  // Print error code
  }
  //Release HTTP client resources
  http.end();

  return payload;  // Return response content
}

// Gets temporary access token from google API playground
String refreshAccessToken() {
  WiFiClientSecure client;
  HTTPClient http;

  client.setCACert(root_ca);
  //client.setInsecure();
  Serial.println(WiFi.status());
  Serial.println(WiFi.localIP());
  http.begin(client, "https://oauth2.googleapis.com/token");
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  String body = "client_id=" + String(GOOGLE_CLIENT_ID)
                + "&client_secret=" + String(GOOGLE_CLIENT_SECRET)
                + "&refresh_token=" + String(GOOGLE_REFRESH_TOKEN)
                + "&grant_type=refresh_token";
  int httpResponseCode = http.POST(body);
  if (httpResponseCode < 0) {
    Serial.println(http.errorToString(httpResponseCode));
  }
  Serial.print("Token HTTP Status Code: ");
  Serial.println(httpResponseCode);

  String response = http.getString();

  JSONVar doc = JSON.parse(response);
  accessToken = (const char*)doc["access_token"];

  http.end();

  return response;
}


// Gets calendar information
String calendarGet() {
  WiFiClientSecure client;
  HTTPClient http;

  currentEvent = "";

  client.setCACert(root_ca);
  struct tm timeinfo;

  if (!getLocalTime(&timeinfo)) {
    Serial.println("Failed to obtain time");
    return "lol";
  }

  time_t now = mktime(&timeinfo);
  time_t afterNow = now + 1;
  time_t beforeNow = now - 1;

  struct tm beforeInfo;
  struct tm afterInfo;

  localtime_r(&beforeNow, &beforeInfo);
  localtime_r(&afterNow, &afterInfo);

  int endHour = 0;   //parsing through api time for hour
  String endMinute;  //parsing through api time for minutes
  bool tod;          //boolean for time of day true ? AM; false ? PM
  endTime = "";      // Resets time

  char before[25];
  char after[25];
  char offset[6];

  strftime(before, sizeof(before), "%Y-%m-%dT%H:%M:%S", &beforeInfo);
  strftime(after, sizeof(after), "%Y-%m-%dT%H:%M:%S", &afterInfo);
  strftime(offset, sizeof(offset), "%z", &timeinfo);

  // Format timezone offset: -0400 becomes -04:00
  String formattedOffset =
    String(offset).substring(0, 3) + ":" + String(offset).substring(3);

  String timestampBefore = String(before) + formattedOffset;
  String timestampAfter = String(after) + formattedOffset;

  String response;
  String summary;

  std::vector<String> calendars = calendarGetAll();
  for (int i = 0; i < calendars.size(); i++) {
    String url =
      "https://www.googleapis.com/calendar/v3/calendars/" + calendars[i] + "/events"
                                                                           "?timeMin="
      + timestampBefore + "&timeMax=" + timestampAfter + "&maxResults=4";

    if (!http.begin(client, url)) {
      Serial.println("Failed to initialize HTTP connection");
      return "";
    }

    http.addHeader("Authorization", "Bearer " + accessToken);

    int httpCode = http.GET();
    Serial.print("Calendar HTTP Status Code: ");
    Serial.println(httpCode);

    response = http.getString();

    JSONVar doc = JSON.parse(response);

    for (int x = 0; x < doc["items"].length(); x++) {
      if (doc["items"][x]["start"]["date"] == null) {
        currentEvent = (const char*)doc["items"][x]["summary"];
        summary = (const char*)doc["items"][x]["summary"];
        endTime = (const char*)doc["items"][x]["end"]["dateTime"];
        break;
      }
    }
    if (endTime != "") {
      Serial.print("Out time");
      Serial.println(endTime);
      endHour = atoi(endTime.substring(11, 13).c_str());
      endMinute = endTime.substring(14, 16);
      rawTime = endTime;
      if (endHour == 0) {
        endHour = 12;
        tod = true;
      } else if (endHour > 12) {
        endHour -= 12;
        tod = false;
      } else {
        tod = true;
      }
      endTime = String(endHour) + ":" + String(endMinute);
      if (tod) {
        endTime = endTime + " AM";
      } else {
        endTime = endTime + " PM";
      }
    }
    http.end();
    if (currentEvent != "") { break; }
  }

  if (currentEvent == "") {
    currentEvent = "FREEDOM !";
  }

  http.end();

  return response;
}

// Gets all the calendars
std::vector<String> calendarGetAll() {
  WiFiClientSecure client;
  HTTPClient http;
  std::vector<String> calendars;

  client.setInsecure();

  // Construct the URL with query parameters
  String url =
    "https://www.googleapis.com/calendar/v3/users/me/calendarList";

  http.begin(client, url);
  http.addHeader("Authorization", "Bearer " + accessToken);
  int httpCode = http.GET();
  String response = http.getString();

  JSONVar doc = JSON.parse(response);

  for (int i = 0; i < doc["items"].length(); i++) {
    calendars.push_back((const char*)doc["items"][i]["id"]);
  }

  http.end();
  return calendars;
}

void clearTime() {
  EPD_DrawRectangle(418, 204, 590, 260, WHITE, true);
  EPD_DrawRectangle(610, 204, 790, 260, WHITE, true);
}
