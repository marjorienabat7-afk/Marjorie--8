
#define ENABLE_USER_AUTH
#define ENABLE_DATABASE
#define ENABLE_SMTP
#define ENABLE_DEBUG

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <FirebaseClient.h>
#include <DHT.h>
#include <LittleFS.h>
#include <WebServer.h>
#include <Preferences.h>
#include <time.h>
#include <esp_sntp.h>
#include <ReadyMail.h>

// ============================================================
// MARJORIE FIREBASE SETTINGS
// ============================================================

#define API_KEY "AIzaSyCN5MFTQ5fsVjnLY79kNe3YkDRPrbIoH5Y"

// Gumawa ng Firebase Authentication Email/Password user sa MARJORIE project.
#define FIREBASE_USER_EMAIL "marjorienabat7@gmail.com"
#define FIREBASE_USER_PASSWORD "Marjorienabat123***"

// Gmail account na gagamitin bilang sender ng email alerts.
#define SMTP_USER_EMAIL "marjorienabat7@gmail.com"

#define DATABASE_URL \
  "https://marjoriee-f48ef-default-rtdb.firebaseio.com"

// SMTP sender: use a Gmail address and a newly generated Google App Password.
// Do not use your normal Gmail password.
#define SMTP_APP_PASSWORD "olprgsbpeeieemew"
#define SMTP_HOST "smtp.gmail.com"
#define SMTP_PORT 465

// ============================================================
// WIFI PORTAL SETTINGS
// ============================================================

const char* AP_SSID = "Marjorie ESP";

// ============================================================
// HARDWARE PINS
// ============================================================

#define DHT_PIN 4
#define DHT_TYPE DHT11

#define PIR_PIN 27

#define LED1_PIN 25
#define LED2_PIN 26

#define LED_ON HIGH
#define LED_OFF LOW

#define PIR_ACTIVE HIGH

// ============================================================
// TIMING
// ============================================================

const unsigned long SAMPLE_INTERVAL_MS = 10000;
const unsigned long CONTROL_SYNC_INTERVAL_MS = 1000;

const uint32_t NTP_SYNC_INTERVAL_MS = 15000;

const long GMT_OFFSET_SEC = 8L * 60L * 60L;
const int DAYLIGHT_OFFSET_SEC = 0;

// ============================================================
// OBJECTS
// ============================================================

DHT dht(DHT_PIN, DHT_TYPE);

WebServer server(80);

Preferences preferences;

WiFiClientSecure ssl_client;
WiFiClientSecure smtp_ssl_client;
SMTPClient smtp(smtp_ssl_client);

using AsyncClient = AsyncClientClass;
AsyncClient aClient(ssl_client);

UserAuth user_auth(
  API_KEY,
  FIREBASE_USER_EMAIL,
  FIREBASE_USER_PASSWORD
);

FirebaseApp app;

RealtimeDatabase Database;

// ============================================================
// VARIABLES
// ============================================================

bool manualLed1 = false;
bool manualLed2 = false;

bool motionDetected = false;

bool led1State = false;
bool led2State = false;

bool led1StatusPublished = false;
bool led2StatusPublished = false;
bool motionStatusPublished = false;

bool lastPublishedLed1 = false;
bool lastPublishedLed2 = false;
bool lastPublishedMotion = false;

unsigned long lastSampleMs = 0;
unsigned long lastControlSyncMs = 0;

// Activity 8 settings (defaults)
float temperatureLow = 18.0f;
float temperatureHigh = 35.0f;
float humidityLow = 30.0f;
float humidityHigh = 80.0f;
String alertRecipient = "";
bool emailNotificationsEnabled = true;
bool motionEmailEnabled = true;
unsigned long lastSettingsSyncMs = 0;
int temperatureAlertState = 0; // -1 low, 0 normal, 1 high
int humidityAlertState = 0;    // -1 low, 0 normal, 1 high
bool motionEmailSentForCurrentEvent = false;

// ============================================================
// TIME FUNCTIONS
// ============================================================

bool isValidEpoch(time_t epoch) {
  return epoch >= 1704067200;
}

String dateFromEpoch(time_t epoch) {
  struct tm timeinfo;
  localtime_r(&epoch, &timeinfo);

  char buffer[16];
  strftime(buffer, sizeof(buffer), "%Y-%m-%d", &timeinfo);

  return String(buffer);
}

String timeFromEpoch(time_t epoch) {
  struct tm timeinfo;
  localtime_r(&epoch, &timeinfo);

  char buffer[16];
  strftime(buffer, sizeof(buffer), "%H:%M:%S", &timeinfo);

  return String(buffer);
}

void initializeTime() {
  Serial.println();
  Serial.println("[NTP] Initializing time synchronization...");

  configTime(
    GMT_OFFSET_SEC,
    DAYLIGHT_OFFSET_SEC,
    "pool.ntp.org",
    "time.google.com"
  );

  sntp_set_sync_interval(NTP_SYNC_INTERVAL_MS);
  sntp_restart();

  Serial.println("[NTP] Philippine Time UTC+8 configured.");

  struct tm timeinfo;

  if (getLocalTime(&timeinfo, 15000)) {
    time_t now = time(nullptr);

    Serial.println("[NTP] Time synchronized.");
    Serial.println(
      dateFromEpoch(now) + " " + timeFromEpoch(now)
    );
  } else {
    Serial.println("[NTP WARNING] Initial synchronization failed.");
    Serial.println("[NTP] ESP32 will continue running.");
  }
}

// ============================================================
// WEBSITE FILE HANDLER
// ============================================================

void handleFile(String path, String contentType) {
  if (!LittleFS.exists(path)) {
    server.send(
      404,
      "text/plain",
      "File not found: " + path
    );

    Serial.println("[FILE ERROR] Missing: " + path);
    return;
  }

  File file = LittleFS.open(path, "r");

  server.streamFile(file, contentType);

  file.close();
}

// ============================================================
// WIFI PORTAL
// ============================================================

void startWiFiPortal() {
  Serial.println();
  Serial.println("====================================");
  Serial.println("[Wi-Fi] STARTING MARJORIE WIFI PORTAL");
  Serial.println("====================================");

  WiFi.disconnect(true);
  WiFi.mode(WIFI_AP);

  bool apStarted = WiFi.softAP(AP_SSID);

  if (!apStarted) {
    Serial.println("[Wi-Fi ERROR] Failed to start access point.");

    delay(3000);
    ESP.restart();
    return;
  }

  Serial.println("[Wi-Fi] Access Point Started.");
  Serial.print("[Wi-Fi] Name: ");
  Serial.println(AP_SSID);

  Serial.print("[Wi-Fi] Open browser: http://");
  Serial.println(WiFi.softAPIP());

  server.on("/", HTTP_GET, []() {
    handleFile("/wifi.html", "text/html");
  });

  server.on("/save", HTTP_POST, []() {
    String ssid = server.arg("ssid");
    String password = server.arg("pass");

    ssid.trim();

    if (ssid.length() == 0) {
      server.send(
        400,
        "text/plain",
        "WiFi network name is required."
      );
      return;
    }

    if (password.length() > 0 && password.length() < 8) {
      server.send(
        400,
        "text/plain",
        "WiFi password must be at least 8 characters."
      );
      return;
    }

    Serial.println("[Wi-Fi] Saving credentials...");

    preferences.begin("wifi", false);
    preferences.putString("ssid", ssid);
    preferences.putString("password", password);
    preferences.end();

    server.send(
      200,
      "text/html",
      "<!DOCTYPE html>"
      "<html><head>"
      "<meta name='viewport' content='width=device-width, initial-scale=1'>"
      "<title>WiFi Saved</title>"
      "</head>"
      "<body style='font-family:Arial;text-align:center;padding:40px;"
      "background:#100812;color:#ff8ac7;'>"
      "<h2>Marjorie WiFi Settings Saved!</h2>"
      "<p>ESP32 is restarting.</p>"
      "<p>Please wait while it connects to your WiFi.</p>"
      "</body></html>"
    );

    Serial.println("[Wi-Fi] Credentials saved.");
    Serial.println("[Wi-Fi] Restarting...");

    delay(2000);
    ESP.restart();
  });

  server.onNotFound([]() {
    server.sendHeader(
      "Location",
      "http://192.168.4.1/",
      true
    );

    server.send(302, "text/plain", "");
  });

  server.begin();

  Serial.println("[WEB SERVER] WiFi portal ready.");

  while (true) {
    server.handleClient();
    delay(2);
  }
}

// ============================================================
// WIFI INITIALIZATION
// ============================================================

void initializeWiFi() {
  Serial.println();
  Serial.println("[Wi-Fi] Checking saved credentials...");

  preferences.begin("wifi", true);

  String savedSSID = preferences.getString("ssid", "");
  String savedPassword = preferences.getString("password", "");

  preferences.end();

  if (savedSSID.length() == 0) {
    Serial.println("[Wi-Fi] No saved credentials.");
    startWiFiPortal();
    return;
  }

  WiFi.mode(WIFI_STA);

  Serial.print("[Wi-Fi] Connecting to: ");
  Serial.println(savedSSID);

  WiFi.begin(
    savedSSID.c_str(),
    savedPassword.c_str()
  );

  unsigned long startTime = millis();

  while (
    WiFi.status() != WL_CONNECTED &&
    millis() - startTime < 20000
  ) {
    delay(500);
    Serial.print(".");
  }

  Serial.println();

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[Wi-Fi ERROR] Connection failed.");
    Serial.println("[Wi-Fi] Opening setup portal.");

    startWiFiPortal();
    return;
  }

  Serial.println("[Wi-Fi] Connected successfully!");

  Serial.print("[Wi-Fi] IP Address: ");
  Serial.println(WiFi.localIP());
}

// ============================================================
// FIREBASE INITIALIZATION
// ============================================================

void initializeFirebase() {
  Serial.println("[Firebase] Initializing Marjorie Firebase...");

  ssl_client.setInsecure();

  initializeApp(
    aClient,
    app,
    getAuth(user_auth)
  );

  app.getApp<RealtimeDatabase>(Database);

  Database.url(DATABASE_URL);

  Serial.println("[Firebase] Initialization started.");
}

// ============================================================
// ACTIVITY 8 - GMAIL SMTP EMAIL NOTIFICATIONS
// ============================================================
void smtpStatusCallback(SMTPStatus status) {
  Serial.printf("[SMTP] %s\n", status.text.c_str());
}

bool sendAlertEmail(const String &subject, const String &body) {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[SMTP] No WiFi connection; email skipped.");
    return false;
  }
  if (String(SMTP_APP_PASSWORD).length() < 10 ||
      String(SMTP_APP_PASSWORD) == "YOUR_NEW_GMAIL_APP_PASSWORD") {
    Serial.println("[SMTP] Set SMTP_APP_PASSWORD in the sketch first.");
    return false;
  }
  if (alertRecipient.length() < 5) {
    Serial.println("[SMTP] Recipient email is empty; set it in dashboard.");
    return false;
  }
  if (!isValidEpoch(time(nullptr))) {
    Serial.println("[SMTP] Waiting for NTP time.");
    return false;
  }

  smtp_ssl_client.setInsecure(); // For initial testing; use root CA for production.
  smtp.connect(SMTP_HOST, SMTP_PORT, smtpStatusCallback);
  if (!smtp.isConnected()) {
    Serial.println("[SMTP] Connection failed.");
    return false;
  }
  smtp.authenticate(SMTP_USER_EMAIL, SMTP_APP_PASSWORD, readymail_auth_password);
  if (!smtp.isAuthenticated()) {
    Serial.println("[SMTP] Gmail authentication failed. Check App Password.");
    return false;
  }

  SMTPMessage msg;
  msg.headers.add(rfc822_from, "Marjorie Monitor <" + String(SMTP_USER_EMAIL) + ">");
  msg.headers.add(rfc822_to, alertRecipient);
  msg.headers.add(rfc822_subject, subject);
  msg.text.body(body);
  msg.timestamp = time(nullptr);

  smtp.send(msg);

  Serial.println("[SMTP] Email send request submitted.");
  return true;
}

void syncActivity8Settings() {
  if (!app.ready() || WiFi.status() != WL_CONNECTED) return;

  float tLow = Database.get<float>(aClient, "/Activity8_Settings/temperatureLow");
  if (aClient.lastError().code() == 0) temperatureLow = tLow;

  float tHigh = Database.get<float>(aClient, "/Activity8_Settings/temperatureHigh");
  if (aClient.lastError().code() == 0) temperatureHigh = tHigh;

  float hLow = Database.get<float>(aClient, "/Activity8_Settings/humidityLow");
  if (aClient.lastError().code() == 0) humidityLow = hLow;

  float hHigh = Database.get<float>(aClient, "/Activity8_Settings/humidityHigh");
  if (aClient.lastError().code() == 0) humidityHigh = hHigh;

  String recipient = Database.get<String>(aClient, "/Activity8_Settings/recipientEmail");
  if (aClient.lastError().code() == 0) alertRecipient = recipient;

  bool emailEnabled = Database.get<bool>(aClient, "/Activity8_Settings/emailEnabled");
  if (aClient.lastError().code() == 0) emailNotificationsEnabled = emailEnabled;

  bool motionEnabled = Database.get<bool>(aClient, "/Activity8_Settings/motionEmailEnabled");
  if (aClient.lastError().code() == 0) motionEmailEnabled = motionEnabled;

  Serial.printf("[ACTIVITY 8] T %.1f-%.1f C | H %.1f-%.1f %% | Email: %s\n",
    temperatureLow, temperatureHigh, humidityLow, humidityHigh,
    emailNotificationsEnabled ? "ON" : "OFF");
}

int getAlertState(float value, float low, float high) {
  if (value < low) return -1;
  if (value > high) return 1;
  return 0;
}

void processSensorEmailAlerts(float temperature, float humidity) {
  int newTemperatureState = getAlertState(temperature, temperatureLow, temperatureHigh);
  int newHumidityState = getAlertState(humidity, humidityLow, humidityHigh);

  if (newTemperatureState != temperatureAlertState) {
    temperatureAlertState = newTemperatureState;
    if (temperatureAlertState != 0 && emailNotificationsEnabled) {
      String condition = temperatureAlertState < 0 ? "LOW" : "HIGH";
      String subject = "Marjorie Alert: Temperature " + condition;
      String body = "Marjorie Environment Monitor detected a " + condition +
        " temperature.\r\nCurrent temperature: " + String(temperature, 1) +
        " C\r\nAllowed range: " + String(temperatureLow, 1) + " to " +
        String(temperatureHigh, 1) + " C.\r\nPlease check the monitored environment.";
      sendAlertEmail(subject, body);
    }
  }

  if (newHumidityState != humidityAlertState) {
    humidityAlertState = newHumidityState;
    if (humidityAlertState != 0 && emailNotificationsEnabled) {
      String condition = humidityAlertState < 0 ? "LOW" : "HIGH";
      String subject = "Marjorie Alert: Humidity " + condition;
      String body = "Marjorie Environment Monitor detected " + condition +
        " humidity.\r\nCurrent humidity: " + String(humidity, 1) +
        " %\r\nAllowed range: " + String(humidityLow, 1) + " to " +
        String(humidityHigh, 1) + " %.\r\nPlease check the monitored environment.";
      sendAlertEmail(subject, body);
    }
  }
}

void processMotionEmailAlert() {
  if (!motionDetected) {
    motionEmailSentForCurrentEvent = false;
    return;
  }
  if (motionEmailSentForCurrentEvent) return;
  motionEmailSentForCurrentEvent = true;
  if (!emailNotificationsEnabled || !motionEmailEnabled) return;

  String body = "Marjorie Environment Monitor detected motion from the PIR sensor.\r\n";
  body += "Date: " + dateFromEpoch(time(nullptr)) + "\r\n";
  body += "Time: " + timeFromEpoch(time(nullptr)) + " (Philippine Time)\r\n";
  body += "Both LEDs were activated by the motion detection system.";
  sendAlertEmail("Marjorie Alert: Motion Detected", body);
}

// ============================================================
// FIREBASE SENSOR UPLOAD
// ============================================================

bool uploadReading(float temperature, float humidity) {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[Firebase] No WiFi connection.");
    return false;
  }

  if (!app.ready()) {
    Serial.println("[Firebase] Authentication not ready.");
    return false;
  }

  time_t now = time(nullptr);

  if (!isValidEpoch(now)) {
    Serial.println("[TIME ERROR] Invalid timestamp.");
    return false;
  }

  String path =
    "/ESP32_Data/" +
    dateFromEpoch(now) +
    "/" +
    timeFromEpoch(now);

  String json =
    "{\"temperature\":" +
    String(temperature, 2) +
    ",\"humidity\":" +
    String(humidity, 2) +
    "}";

  bool success = Database.set<object_t>(
    aClient,
    path,
    object_t(json)
  );

  if (success) {
    Serial.println("[Firebase] Sensor upload successful.");
    Serial.println("[Firebase] Path: " + path);
    return true;
  }

  Serial.printf(
    "[Firebase ERROR] Code: %d | %s\n",
    aClient.lastError().code(),
    aClient.lastError().message().c_str()
  );

  return false;
}

// ============================================================
// DHT11 SENSOR
// ============================================================

void sampleSensor() {
  float temperature = dht.readTemperature();
  float humidity = dht.readHumidity();

  if (isnan(temperature) || isnan(humidity)) {
    Serial.println(
      "[DHT11 ERROR] Failed to read sensor. Check wiring."
    );
    return;
  }

  Serial.println();
  Serial.println("========== MARJORIE SENSOR READING ==========");

  Serial.printf("Temperature: %.1f C\n", temperature);
  Serial.printf("Humidity: %.1f %%\n", humidity);

  if (!isValidEpoch(time(nullptr))) {
    Serial.println("[TIME ERROR] Waiting for valid NTP time.");
    return;
  }

  uploadReading(temperature, humidity);
  processSensorEmailAlerts(temperature, humidity);

  Serial.println("==========================================");
}

// ============================================================
// APPLY LED OUTPUTS
// ============================================================

void applyLedOutputs() {
  bool newLed1State = motionDetected || manualLed1;
  bool newLed2State = motionDetected || manualLed2;

  if (newLed1State != led1State) {
    led1State = newLed1State;

    digitalWrite(
      LED1_PIN,
      led1State ? LED_ON : LED_OFF
    );

    Serial.printf(
      "[LED 1] %s\n",
      led1State ? "ON" : "OFF"
    );
  }

  if (newLed2State != led2State) {
    led2State = newLed2State;

    digitalWrite(
      LED2_PIN,
      led2State ? LED_ON : LED_OFF
    );

    Serial.printf(
      "[LED 2] %s\n",
      led2State ? "ON" : "OFF"
    );
  }
}

// ============================================================
// PIR MOTION DETECTION
// ============================================================

void readPirSensor() {
  bool currentMotion =
    (digitalRead(PIR_PIN) == PIR_ACTIVE);

  if (currentMotion != motionDetected) {
    motionDetected = currentMotion;

    Serial.println();

    if (motionDetected) {
      Serial.println("[PIR] MOTION DETECTED!");
      Serial.println("[PIR] Both LEDs will turn ON.");
    } else {
      Serial.println("[PIR] NO MOTION.");
      Serial.println("[PIR] Returning to manual LED settings.");
    }

    applyLedOutputs();
    if (motionDetected) processMotionEmailAlert();
    else motionEmailSentForCurrentEvent = false;
  }
}

// ============================================================
// FIREBASE STATUS PUBLISHING
// ============================================================

void publishMotionStatus() {
  if (!app.ready()) return;

  if (
    !motionStatusPublished ||
    lastPublishedMotion != motionDetected
  ) {
    bool success = Database.set<bool>(
      aClient,
      "/Motion_Status/detected",
      motionDetected
    );

    if (success) {
      lastPublishedMotion = motionDetected;
      motionStatusPublished = true;

      Serial.println("[Firebase] Motion status updated.");
    } else {
      Serial.printf(
        "[Firebase ERROR] Motion status: %d | %s\n",
        aClient.lastError().code(),
        aClient.lastError().message().c_str()
      );
    }
  }
}

void publishLedStatuses() {
  if (!app.ready()) return;

  if (
    !led1StatusPublished ||
    lastPublishedLed1 != led1State
  ) {
    bool success = Database.set<bool>(
      aClient,
      "/LED_Status/LED1",
      led1State
    );

    if (success) {
      lastPublishedLed1 = led1State;
      led1StatusPublished = true;

      Serial.println("[Firebase] LED1 actual status updated.");
    } else {
      Serial.printf(
        "[Firebase ERROR] LED1 status: %d | %s\n",
        aClient.lastError().code(),
        aClient.lastError().message().c_str()
      );
    }
  }

  if (
    !led2StatusPublished ||
    lastPublishedLed2 != led2State
  ) {
    bool success = Database.set<bool>(
      aClient,
      "/LED_Status/LED2",
      led2State
    );

    if (success) {
      lastPublishedLed2 = led2State;
      led2StatusPublished = true;

      Serial.println("[Firebase] LED2 actual status updated.");
    } else {
      Serial.printf(
        "[Firebase ERROR] LED2 status: %d | %s\n",
        aClient.lastError().code(),
        aClient.lastError().message().c_str()
      );
    }
  }
}

// ============================================================
// FIREBASE MANUAL LED CONTROL SYNCHRONIZATION
// ============================================================

void syncManualLedControls() {
  if (WiFi.status() != WL_CONNECTED) return;
  if (!app.ready()) return;

  bool led1Command = Database.get<bool>(
    aClient,
    "/LED_Control/LED1"
  );

  if (aClient.lastError().code() != 0) {
    Serial.printf(
      "[Firebase ERROR] LED1 command read: %d | %s\n",
      aClient.lastError().code(),
      aClient.lastError().message().c_str()
    );
    return;
  }

  bool led2Command = Database.get<bool>(
    aClient,
    "/LED_Control/LED2"
  );

  if (aClient.lastError().code() != 0) {
    Serial.printf(
      "[Firebase ERROR] LED2 command read: %d | %s\n",
      aClient.lastError().code(),
      aClient.lastError().message().c_str()
    );
    return;
  }

  if (manualLed1 != led1Command) {
    manualLed1 = led1Command;

    Serial.printf(
      "[MANUAL CONTROL] LED1 setting: %s\n",
      manualLed1 ? "ON" : "OFF"
    );
  }

  if (manualLed2 != led2Command) {
    manualLed2 = led2Command;

    Serial.printf(
      "[MANUAL CONTROL] LED2 setting: %s\n",
      manualLed2 ? "ON" : "OFF"
    );
  }

  applyLedOutputs();

  Serial.println("[Firebase] Manual LED controls synchronized.");
}

// ============================================================
// LOCAL WEBSITE ROUTES
// ============================================================

void setupWebRoutes() {
  server.on("/", HTTP_GET, []() {
    handleFile("/index.html", "text/html");
  });

  server.on("/style.css", HTTP_GET, []() {
    handleFile("/style.css", "text/css");
  });

  server.on("/app.js", HTTP_GET, []() {
    handleFile("/app.js", "application/javascript");
  });

  server.on("/wifi.html", HTTP_GET, []() {
    handleFile("/wifi.html", "text/html");
  });

  server.on("/led-status", HTTP_GET, []() {
    String json = "{";

    json += "\"LED1\":";
    json += led1State ? "true" : "false";

    json += ",\"LED2\":";
    json += led2State ? "true" : "false";

    json += ",\"manualLED1\":";
    json += manualLed1 ? "true" : "false";

    json += ",\"manualLED2\":";
    json += manualLed2 ? "true" : "false";

    json += ",\"motion\":";
    json += motionDetected ? "true" : "false";

    json += "}";

    server.send(200, "application/json", json);
  });

  server.on("/led", HTTP_GET, []() {
    if (
      !server.hasArg("led") ||
      !server.hasArg("state")
    ) {
      server.send(
        400,
        "application/json",
        "{\"success\":false,\"message\":\"Missing parameters\"}"
      );
      return;
    }

    int ledNumber = server.arg("led").toInt();

    String state = server.arg("state");
    state.toLowerCase();

    if (ledNumber != 1 && ledNumber != 2) {
      server.send(
        400,
        "application/json",
        "{\"success\":false,\"message\":\"Invalid LED\"}"
      );
      return;
    }

    if (state != "on" && state != "off") {
      server.send(
        400,
        "application/json",
        "{\"success\":false,\"message\":\"Invalid state\"}"
      );
      return;
    }

    bool newManualState = (state == "on");

    String firebasePath =
      ledNumber == 1
        ? "/LED_Control/LED1"
        : "/LED_Control/LED2";

    if (ledNumber == 1) {
      manualLed1 = newManualState;
    } else {
      manualLed2 = newManualState;
    }

    applyLedOutputs();

    bool firebaseSaved = false;

    if (app.ready()) {
      firebaseSaved = Database.set<bool>(
        aClient,
        firebasePath,
        newManualState
      );
    }

    bool actualState =
      ledNumber == 1 ? led1State : led2State;

    String json = "{\"success\":true,";

    json += "\"led\":";
    json += String(ledNumber);

    json += ",\"manualState\":\"";
    json += state;
    json += "\"";

    json += ",\"actualState\":";
    json += actualState ? "true" : "false";

    json += ",\"firebaseSaved\":";
    json += firebaseSaved ? "true" : "false";

    json += "}";

    server.send(200, "application/json", json);
  });

  // ============================================================
  // NOT FOUND ROUTE
  // ============================================================

  server.onNotFound([]() {
    server.send(
      404,
      "text/plain",
      "404 - Page not found"
    );
  });

  server.begin();

  Serial.println("[WEB SERVER] Started.");
}

// ============================================================
// LITTLEFS INITIALIZATION
// ============================================================

void initializeLittleFS() {
  Serial.println("[LittleFS] Mounting filesystem...");

  if (!LittleFS.begin(true)) {
    Serial.println("[LittleFS ERROR] Mount failed.");
    return;
  }

  Serial.println("[LittleFS] Mounted successfully.");

  Serial.println(
    LittleFS.exists("/index.html")
      ? "  index.html FOUND"
      : "  index.html MISSING"
  );

  Serial.println(
    LittleFS.exists("/style.css")
      ? "  style.css FOUND"
      : "  style.css MISSING"
  );

  Serial.println(
    LittleFS.exists("/app.js")
      ? "  app.js FOUND"
      : "  app.js MISSING"
  );

  Serial.println(
    LittleFS.exists("/wifi.html")
      ? "  wifi.html FOUND"
      : "  wifi.html MISSING"
  );
}

// ============================================================
// SETUP
// ============================================================

void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println();

  Serial.println("====================================");
  Serial.println("        MARJORIE ACTIVITY 8");
  Serial.println(" ESP32 + DHT11 + PIR + TWO LEDS + GMAIL SMTP");
  Serial.println("====================================");

  // LED PINS
  pinMode(LED1_PIN, OUTPUT);
  pinMode(LED2_PIN, OUTPUT);

  digitalWrite(LED1_PIN, LED_OFF);
  digitalWrite(LED2_PIN, LED_OFF);

  led1State = false;
  led2State = false;

  Serial.println("[LED] Both LEDs initialized OFF.");

  // PIR SENSOR
  pinMode(PIR_PIN, INPUT);

  motionDetected =
    (digitalRead(PIR_PIN) == PIR_ACTIVE);

  Serial.println("[PIR] Motion sensor initialized.");

  // DHT11
  dht.begin();

  Serial.println("[DHT11] Initialized.");

  // LITTLEFS
  initializeLittleFS();

  // WIFI
  initializeWiFi();

  // NTP
  initializeTime();

  // FIREBASE
  initializeFirebase();

  // WEBSITE
  setupWebRoutes();

  Serial.println();

  Serial.println("====================================");
  Serial.println("[SYSTEM] MARJORIE ACTIVITY 8 READY");

  Serial.print("[WEBSITE] http://");
  Serial.println(WiFi.localIP());

  Serial.println("[DHT11] GPIO 4");
  Serial.println("[PIR] GPIO 27");
  Serial.println("[LED 1] GPIO 25");
  Serial.println("[LED 2] GPIO 26");

  Serial.println("[NTP] Philippine Time UTC+8");
  Serial.println("[SENSOR] Upload interval: 10 seconds");
  Serial.println("[FIREBASE] Control sync: 1 second");

  Serial.println("[Firebase] Waiting for authentication...");

  Serial.println("====================================");
}

// ============================================================
// LOOP
// ============================================================

void loop() {
  // Firebase background processing
  app.loop();

  // Website requests
  server.handleClient();

  // PIR SENSOR
  readPirSensor();

  // FIREBASE STATUS UPDATE
  if (app.ready()) {
    publishMotionStatus();
    publishLedStatuses();
  }

  // MANUAL LED CONTROL SYNCHRONIZATION
  if (
    millis() - lastControlSyncMs >= CONTROL_SYNC_INTERVAL_MS
  ) {
    lastControlSyncMs = millis();

    syncManualLedControls();

    publishLedStatuses();
    publishMotionStatus();
  }

  // ACTIVITY 8 SETTINGS SYNC (every 15 seconds)
  if (
    app.ready() &&
    (
      lastSettingsSyncMs == 0 ||
      millis() - lastSettingsSyncMs >= 15000
    )
  ) {
    lastSettingsSyncMs = millis();
    syncActivity8Settings();
  }

  // DHT11 SENSOR READING
  if (
    millis() - lastSampleMs >= SAMPLE_INTERVAL_MS
  ) {
    lastSampleMs = millis();

    sampleSensor();
  }

  delay(2);
}
