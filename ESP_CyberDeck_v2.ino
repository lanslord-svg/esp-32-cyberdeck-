// =============================================================
//  ESP CyberDeck — Full Firmware  v2.0  (Redesigned UI)
//  Hardware : ESP32-C3 Super Mini V1601
//  Display  : SSD1306 128×64 OLED (I2C)
//  Sensors  : DHT22, DS1307 RTC
//  Buttons  : NEXT (GPIO 4), PREV (GPIO 5), SLEEP (GPIO 6)
//  Battery  : ADC on GPIO 1 via 100kΩ+100kΩ divider
//  Pages    : Clock · Temp/Hum · System · Calendar · Wi-Fi · OTA
// =============================================================

// ── Libraries ────────────────────────────────────────────────
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <DHT.h>
#include <RTClib.h>
#include <WiFi.h>
#include <ArduinoOTA.h>
#include <WebServer.h>
#include <time.h>

// ── Wi-Fi credentials ─────────────────────────────────────────
#define WIFI_SSID   "Sm"
#define WIFI_PASS   "ssd13006"

// ── OTA hostname ──────────────────────────────────────────────
#define OTA_HOSTNAME  "ESP-CyberDeck"
// #define OTA_PASSWORD "cyberdeck"

// ── Pin definitions ───────────────────────────────────────────
#define PIN_BTN_NEXT    4
#define PIN_BTN_PREV    5
#define PIN_BTN_SLEEP   6
#define PIN_DHT         3
#define PIN_BATT_ADC    1

// ── Display ───────────────────────────────────────────────────
#define SCREEN_WIDTH   128
#define SCREEN_HEIGHT   64
#define OLED_RESET      -1
#define OLED_I2C_ADDR  0x3C

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// ── DHT22 ─────────────────────────────────────────────────────
#define DHT_TYPE DHT22
DHT dht(PIN_DHT, DHT_TYPE);

// ── RTC ───────────────────────────────────────────────────────
RTC_DS1307 rtc;

// ── Web Server ────────────────────────────────────────────────
WebServer server(80);

// ── Pages ─────────────────────────────────────────────────────
enum Page {
  PAGE_CLOCK = 0,
  PAGE_TEMP,
  PAGE_SYSTEM,
  PAGE_CALENDAR,
  PAGE_WIFI,
  PAGE_OTA,
  PAGE_COUNT
};
int  currentPage   = PAGE_CLOCK;
bool displayAsleep = false;

// ── Button debounce ───────────────────────────────────────────
#define DEBOUNCE_MS 200
unsigned long lastBtnNext  = 0;
unsigned long lastBtnPrev  = 0;
unsigned long lastBtnSleep = 0;

// ── DHT cache ─────────────────────────────────────────────────
float dhtTemp  = 0.0;
float dhtHumid = 0.0;
unsigned long lastDHTRead = 0;

// ── Battery ───────────────────────────────────────────────────
#define BATT_FULL_V   4.20f
#define BATT_EMPTY_V  3.00f
#define ADC_MAX       4095.0f
#define ADC_VREF      3.1f
#define DIVIDER_RATIO 0.5f

// ── Lookup tables ─────────────────────────────────────────────
const char* dayNames[]   = {"SUN","MON","TUE","WED","THU","FRI","SAT"};
const char* monthNames[] = {"JAN","FEB","MAR","APR","MAY","JUN",
                             "JUL","AUG","SEP","OCT","NOV","DEC"};
const char* dayFull[]    = {"Sunday","Monday","Tuesday","Wednesday",
                             "Thursday","Friday","Saturday"};
const char* monthFull[]  = {"January","February","March","April","May","June",
                             "July","August","September","October","November","December"};

// ── Forward declarations ──────────────────────────────────────
void showWelcome();
void drawClock();
void drawTempHum();
void drawSystem();
void drawCalendar();
void drawWiFi();
void drawOTA();
void drawPage(int page);
void drawHeader(const char* title, int pageNum);
void drawPageDots(int current, int total);
void handleRoot();
float readBattVoltage();
int   battPercent(float v);
float readESPTemp();
bool  isLeapYear(int y);
int   daysInMonth(int m, int y);
int   dayOfWeek(int y, int m, int d);

// =============================================================
//  UI CONSTANTS  (128×64 grid)
//  Header bar  : y=0..13  (14px tall, inverted)
//  Content area: y=15..57 (43px tall)
//  Footer dots : y=59..63 (5px tall)
// =============================================================
#define HDR_H    14
#define HDR_TY    3
#define CONT_Y   16
#define FOOT_Y   59
#define COL1      2
#define COL2     66

void syncRTCwithNTP() {
  configTime(19800, 0, "pool.ntp.org", "time.google.com");  // 19800 = IST (+5:30) in seconds
  // For other timezones: GMT offset in seconds, e.g. 0 for UTC, -18000 for EST

  Serial.println("Syncing time with NTP...");
  struct tm timeinfo;
  int retry = 0;
  while (!getLocalTime(&timeinfo) && retry < 10) {
    delay(500);
    Serial.print(".");
    retry++;
  }

  if (retry < 10) {
    rtc.adjust(DateTime(
      timeinfo.tm_year + 1900, timeinfo.tm_mon + 1, timeinfo.tm_mday,
      timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec
    ));
    Serial.println("\nRTC synced with NTP!");
  } else {
    Serial.println("\nNTP sync failed - using existing RTC time");
  }
}
// =============================================================
//  SETUP
// =============================================================
void setup() {
  Serial.begin(115200);

  pinMode(PIN_BTN_NEXT,  INPUT_PULLUP);
  pinMode(PIN_BTN_PREV,  INPUT_PULLUP);
  pinMode(PIN_BTN_SLEEP, INPUT_PULLUP);

  analogSetAttenuation(ADC_11db);

  Wire.begin();
  if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_I2C_ADDR)) {
    Serial.println("SSD1306 fail"); while (true) delay(100);
  }
  display.clearDisplay();
  display.display();

  dht.begin();

  if (!rtc.begin())     Serial.println("DS1307 not found");
  if (!rtc.isrunning()) Serial.println("RTC not running");
  // rtc.adjust(DateTime(F(__DATE__), F(__TIME__)));  // set once then comment

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  unsigned long wStart = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - wStart < 10000) delay(300);

  if (WiFi.status() == WL_CONNECTED) {
  Serial.print("IP: ");
  Serial.println(WiFi.localIP());
  syncRTCwithNTP();   // ← add this line
}

  // ── OTA ───────────────────────────────────────────────────
  ArduinoOTA.setHostname(OTA_HOSTNAME);

  ArduinoOTA.onStart([]() {
    display.clearDisplay();
    display.fillRect(0, 0, 128, 14, SSD1306_WHITE);
    display.setTextColor(SSD1306_BLACK);
    display.setTextSize(1);
    display.setCursor(28, HDR_TY);
    display.print("[ OTA UPDATE ]");
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(30, 28);
    display.print("Receiving...");
    display.display();
  });

  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    int pct = progress / (total / 100);
    display.clearDisplay();
    display.fillRect(0, 0, 128, 14, SSD1306_WHITE);
    display.setTextColor(SSD1306_BLACK);
    display.setTextSize(1);
    display.setCursor(28, HDR_TY);
    display.print("[ OTA UPDATE ]");
    display.setTextColor(SSD1306_WHITE);
    display.drawRect(4, 22, 120, 10, SSD1306_WHITE);
    display.fillRect(5, 23, (118 * pct) / 100, 8, SSD1306_WHITE);
    char buf[6]; snprintf(buf, sizeof(buf), "%d%%", pct);
    display.setCursor(54, 36);
    display.print(buf);
    display.drawFastHLine(0,  20, 8,  SSD1306_WHITE);
    display.drawFastHLine(120,20, 8,  SSD1306_WHITE);
    display.drawFastVLine(0,  20, 4,  SSD1306_WHITE);
    display.drawFastVLine(127,20, 4,  SSD1306_WHITE);
    display.display();
  });

  ArduinoOTA.onEnd([]() {
    display.clearDisplay();
    display.fillRect(0, 0, 128, 14, SSD1306_WHITE);
    display.setTextColor(SSD1306_BLACK);
    display.setTextSize(1);
    display.setCursor(28, HDR_TY);
    display.print("[ OTA UPDATE ]");
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(22, 28);
    display.print("DONE! Rebooting..");
    display.display();
    delay(1000);
  });

  ArduinoOTA.onError([](ota_error_t err) {
    display.clearDisplay();
    display.fillRect(0, 0, 128, 14, SSD1306_WHITE);
    display.setTextColor(SSD1306_BLACK);
    display.setTextSize(1);
    display.setCursor(34, HDR_TY);
    display.print("OTA ERROR");
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(10, 28);
    display.print("Code: ");
    display.print(err);
    display.display();
    delay(2000);
  });

  ArduinoOTA.begin();
  Serial.println("OTA ready");

  // ── Web Server ────────────────────────────────────────────
  server.on("/", handleRoot);
  server.begin();
  Serial.println("Web server started");

  dhtTemp  = dht.readTemperature();
  dhtHumid = dht.readHumidity();
  lastDHTRead = millis();

  showWelcome();
}

// =============================================================
//  LOOP
// =============================================================
void loop() {
  ArduinoOTA.handle();
  server.handleClient();

  if (digitalRead(PIN_BTN_NEXT) == LOW && millis() - lastBtnNext > DEBOUNCE_MS) {
    lastBtnNext = millis();
    if (displayAsleep) { displayAsleep = false; display.ssd1306_command(SSD1306_DISPLAYON); }
    else currentPage = (currentPage + 1) % PAGE_COUNT;
  }

  if (digitalRead(PIN_BTN_PREV) == LOW && millis() - lastBtnPrev > DEBOUNCE_MS) {
    lastBtnPrev = millis();
    if (displayAsleep) { displayAsleep = false; display.ssd1306_command(SSD1306_DISPLAYON); }
    else currentPage = (currentPage - 1 + PAGE_COUNT) % PAGE_COUNT;
  }

  if (digitalRead(PIN_BTN_SLEEP) == LOW && millis() - lastBtnSleep > DEBOUNCE_MS) {
    lastBtnSleep = millis();
    displayAsleep = !displayAsleep;
    display.ssd1306_command(displayAsleep ? SSD1306_DISPLAYOFF : SSD1306_DISPLAYON);
  }

  if (millis() - lastDHTRead >= 2000) {
    float t = dht.readTemperature();
    float h = dht.readHumidity();
    if (!isnan(t)) dhtTemp  = t;
    if (!isnan(h)) dhtHumid = h;
    lastDHTRead = millis();
  }

  // Redraw OLED only once per second — frees up loop() for the web server
  static unsigned long lastDraw = 0;
  if (!displayAsleep && millis() - lastDraw >= 1000) {
    drawPage(currentPage);
    lastDraw = millis();
  }
  // No delay() — keeps loop() fast so server.handleClient() runs frequently
}

// =============================================================
//  SHARED UI PRIMITIVES
// =============================================================
void drawHeader(const char* title, int pageNum) {
  display.fillRect(0, 0, SCREEN_WIDTH, HDR_H, SSD1306_WHITE);
  display.setTextColor(SSD1306_BLACK);
  display.setTextSize(1);
  int tw = strlen(title) * 6;
  display.setCursor((SCREEN_WIDTH - tw) / 2, HDR_TY);
  display.print(title);
  display.setTextColor(SSD1306_WHITE);
}

void drawPageDots(int current, int total) {
  int dotW   = 5;
  int gap    = 3;
  int totalW = total * dotW + (total - 1) * gap;
  int startX = (SCREEN_WIDTH - totalW) / 2;
  for (int i = 0; i < total; i++) {
    int x = startX + i * (dotW + gap);
    if (i == current)
      display.fillRect(x, FOOT_Y, dotW, 4, SSD1306_WHITE);
    else
      display.drawRect(x, FOOT_Y, dotW, 4, SSD1306_WHITE);
  }
}

void drawFrame() {
  display.drawRect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, SSD1306_WHITE);
}

void drawCorners() {
  display.drawFastHLine(1,   1,  5, SSD1306_WHITE);
  display.drawFastVLine(1,   1,  4, SSD1306_WHITE);
  display.drawFastHLine(122, 1,  5, SSD1306_WHITE);
  display.drawFastVLine(126, 1,  4, SSD1306_WHITE);
  display.drawFastHLine(1,  62,  5, SSD1306_WHITE);
  display.drawFastVLine(1,  59,  4, SSD1306_WHITE);
  display.drawFastHLine(122,62,  5, SSD1306_WHITE);
  display.drawFastVLine(126,59,  4, SSD1306_WHITE);
}

// =============================================================
//  WELCOME SCREENS
// =============================================================
void showWelcome() {
  // Screen 1
  display.clearDisplay();
  display.drawRect(0, 0, 128, 64, SSD1306_WHITE);
  display.drawRect(2, 2, 124, 60, SSD1306_WHITE);
  display.setTextSize(2);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(8, 15);
  display.print("ESP");
  display.setTextSize(2);
  display.setCursor(8, 37);
  display.print("CyberDeck");
  drawCorners();
  display.display();
  delay(2200);

  // Screen 2
  display.clearDisplay();
  display.drawRect(0, 0, 128, 64, SSD1306_WHITE);
  display.fillRect(0, 0, 128, 14, SSD1306_WHITE);
  display.setTextColor(SSD1306_BLACK);
  display.setTextSize(1);
  display.setCursor(34, HDR_TY);
  display.print("WELCOME");
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(12, 24);
  display.print("Mr. Subhranil");
  display.setCursor(10, 42);
  display.print("Portable Monitor");
  display.drawFastHLine(10, 55, 108, SSD1306_WHITE);
  display.display();
  delay(2200);
}

// =============================================================
//  PAGE DISPATCHER
// =============================================================
void drawPage(int page) {
  switch (page) {
    case PAGE_CLOCK:    drawClock();    break;
    case PAGE_TEMP:     drawTempHum();  break;
    case PAGE_SYSTEM:   drawSystem();   break;
    case PAGE_CALENDAR: drawCalendar(); break;
    case PAGE_WIFI:     drawWiFi();     break;
    case PAGE_OTA:      drawOTA();      break;
  }
}

// =============================================================
//  PAGE 1 — CLOCK
// =============================================================
void drawClock() {
  DateTime now = rtc.now();

  int  h12  = now.hour() % 12; if (h12 == 0) h12 = 12;
  bool isPM = now.hour() >= 12;

  display.clearDisplay();
  drawHeader(" CLOCK ", 0);

  char hmBuf[6];
  snprintf(hmBuf, sizeof(hmBuf), "%02d:%02d", h12, now.minute());
  display.setTextSize(2);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(COL1, 17);
  display.print(hmBuf);

  char secBuf[4];
  snprintf(secBuf, sizeof(secBuf), ":%02d", now.second());
  display.setTextSize(1);
  display.setCursor(COL1 + 60, 23);
  display.print(secBuf);

  display.fillRect(100, 17, 26, 11, SSD1306_WHITE);
  display.setTextColor(SSD1306_BLACK);
  display.setCursor(103, 19);
  display.print(isPM ? " PM" : " AM");
  display.setTextColor(SSD1306_WHITE);

  display.drawFastHLine(COL1, 35, 124, SSD1306_WHITE);

  display.setTextSize(1);
  display.setCursor(COL1, 39);
  display.print(dayFull[now.dayOfTheWeek()]);

  char dateBuf[14];
  snprintf(dateBuf, sizeof(dateBuf), "%d %s %d",
           now.day(), monthNames[now.month()-1], now.year());
  int dw = strlen(dateBuf) * 6;
  display.setCursor(SCREEN_WIDTH - dw - 2, 39);
  display.print(dateBuf);

  display.drawFastHLine(COL1, 56, 124, SSD1306_WHITE);
  drawPageDots(PAGE_CLOCK, PAGE_COUNT);
  display.display();
}

// =============================================================
//  PAGE 2 — TEMP & HUMIDITY
// =============================================================
void drawTempHum() {
  float tempF = dhtTemp * 9.0f / 5.0f + 32.0f;

  display.clearDisplay();
  drawHeader("WEATHER", 1);

  display.drawFastVLine(63, CONT_Y, 38, SSD1306_WHITE);

  display.setTextSize(2);
  char cBuf[7];
  snprintf(cBuf, sizeof(cBuf), "%.1f", dhtTemp);
  display.setCursor(COL1, 20);
  display.print(cBuf);
  display.setTextSize(1);
  int cx = COL1 + strlen(cBuf) * 12;
  display.drawCircle(cx + 2, 27, 2, SSD1306_WHITE);
  display.setCursor(cx + 6, 30);
  display.print("C");

  display.setTextSize(1);
  char fBuf[9];
  snprintf(fBuf, sizeof(fBuf), "%.1f F", tempF);
  display.setCursor(COL1, 44);
  display.print(fBuf);

  display.setTextSize(2);
  char hBuf[5];
  snprintf(hBuf, sizeof(hBuf), "%.0f", dhtHumid);
  display.setCursor(COL2 + 3, 23);
  display.print(hBuf);
  display.setTextSize(1);
  display.setCursor(COL2 + 2 + strlen(hBuf) * 12, 26);
  display.print("%");

  display.setTextSize(1);
  display.setCursor(COL2 + 2, 44);
  display.print("RH");

  display.drawFastHLine(COL1, 56, 124, SSD1306_WHITE);
  drawPageDots(PAGE_TEMP, PAGE_COUNT);
  display.display();
}

// =============================================================
//  PAGE 3 — SYSTEM
// =============================================================
void drawSystem() {
  float voltage = readBattVoltage();
  int   pct     = battPercent(voltage);
  float espTemp = readESPTemp();

  display.clearDisplay();
  drawHeader("SYSTEM", 2);

  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  display.setCursor(COL1, CONT_Y);
  display.print("BAT");

  char pBuf[6]; snprintf(pBuf, sizeof(pBuf), "%3d%%", pct);
  display.setCursor(102, CONT_Y);
  display.print(pBuf);

  display.drawRect(COL1, 26, 94, 10, SSD1306_WHITE);
  display.drawRect(COL1 + 94, 28, 4, 6, SSD1306_WHITE);
  int fillW = (92 * pct) / 100;
  display.fillRect(COL1 + 1, 27, fillW, 8, SSD1306_WHITE);

  if (pct <= 20) {
    display.setTextColor(SSD1306_BLACK);
    display.setCursor(28, 28);
    display.print("LOW BATTERY");
    display.setTextColor(SSD1306_WHITE);
  }

  display.drawFastHLine(COL1, 39, 124, SSD1306_WHITE);

  display.setCursor(COL1, 42);
  display.print("VOLT:");
  char vBuf[7]; snprintf(vBuf, sizeof(vBuf), "%.2fV", voltage);
  display.setCursor(COL1, 52);
  display.print(vBuf);

  display.setCursor(COL2 + 4, 42);
  display.print("CHIP TEMP:");
  display.setCursor(COL2 + 4, 52);
  if (espTemp < 0) {
    display.print("N/A");
  } else {
    char tBuf[7]; snprintf(tBuf, sizeof(tBuf), "%.0f C", espTemp);
    display.print(tBuf);
  }

  display.drawFastVLine(63, 39, 18, SSD1306_WHITE);
  display.display();
}

// =============================================================
//  PAGE 4 — CALENDAR  (full screen, no header, no dots)
// =============================================================
void drawCalendar() {
  DateTime now     = rtc.now();
  int year         = now.year();
  int month        = now.month();
  int today        = now.day();
  int dim          = daysInMonth(month, year);
  int startDow     = dayOfWeek(year, month, 1);

  display.clearDisplay();
  display.setTextSize(1);

  display.fillRect(0, 0, SCREEN_WIDTH, 10, SSD1306_WHITE);
  char mhdr[12];
  snprintf(mhdr, sizeof(mhdr), "%s %d", monthNames[month - 1], year);
  for (char* p = mhdr; *p; ++p) *p = toupper(*p);
  int mw = strlen(mhdr) * 6;
  display.setTextColor(SSD1306_BLACK);
  display.setCursor((SCREEN_WIDTH - mw) / 2, 2);
  display.print(mhdr);
  display.setTextColor(SSD1306_WHITE);

  const char* dols[] = {"Su","Mo","Tu","We","Th","Fr","Sa"};
  for (int i = 0; i < 7; i++) {
    display.setCursor(1 + i * 18, 12);
    display.print(dols[i]);
  }

  display.drawFastHLine(0, 21, SCREEN_WIDTH, SSD1306_WHITE);

  int col = startDow;
  int row = 0;
  for (int d = 1; d <= dim; d++) {
    int x = 1 + col * 18;
    int y = 23 + row * 7;

    if (y > 62) break;

    if (d == today) {
      display.fillRect(x - 1, y - 1, 15, 8, SSD1306_WHITE);
      display.setTextColor(SSD1306_BLACK);
    } else {
      display.setTextColor(SSD1306_WHITE);
    }

    display.setCursor((d < 10) ? x + 4 : x, y);
    display.print(d);
    display.setTextColor(SSD1306_WHITE);

    col++;
    if (col == 7) { col = 0; row++; }
  }

  display.display();
}

// =============================================================
//  PAGE 5 — WI-FI
// =============================================================
void drawWiFi() {
  display.clearDisplay();
  drawHeader(" WI-FI ", 4);

  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  if (WiFi.status() == WL_CONNECTED) {
    display.setCursor(COL1, CONT_Y);
    display.print("SSID:");
    String ssid = WiFi.SSID();
    if (ssid.length() > 14) ssid = ssid.substring(0, 13) + "~";
    display.setCursor(38, CONT_Y);
    display.print(ssid);

    display.drawFastHLine(COL1, 26, 124, SSD1306_WHITE);

    int rssi = WiFi.RSSI();
    display.setCursor(COL1, 29);
    display.print("SIG:");
    char rBuf[10]; snprintf(rBuf, sizeof(rBuf), "%ddBm", rssi);
    display.setCursor(COL1, 39);
    display.print(rBuf);

    int bars = (rssi >= -55) ? 4 : (rssi >= -65) ? 3 : (rssi >= -75) ? 2 : 1;
    for (int i = 0; i < 4; i++) {
      int bh = 4 + i * 3;
      int bx = 88 + i * 8;
      int by = 44 - bh;
      if (i < bars) display.fillRect(bx, by, 6, bh, SSD1306_WHITE);
      else          display.drawRect(bx, by, 6, bh, SSD1306_WHITE);
    }

    display.drawFastHLine(COL1, 50, 124, SSD1306_WHITE);
    display.setCursor(COL1, 52);
    display.print(WiFi.localIP().toString());

  } else {
    display.setCursor(COL1, CONT_Y + 4);
    display.print("[ NOT CONNECTED ]");
    display.setCursor(COL1, CONT_Y + 18);
    display.print("Check SSID/Password");
    display.setCursor(COL1, CONT_Y + 30);
    display.print("and reboot device.");
  }

  display.display();
}

// =============================================================
//  PAGE 6 — OTA
// =============================================================
void drawOTA() {
  display.clearDisplay();
  drawHeader("OTA UPDATE ", 5);

  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  display.setCursor(COL1, CONT_Y);
  display.print("HOST:");
  display.setCursor(COL1, CONT_Y + 10);
  display.print(OTA_HOSTNAME);

  display.drawFastHLine(COL1, CONT_Y + 21, 124, SSD1306_WHITE);

  if (WiFi.status() == WL_CONNECTED) {
    display.setCursor(COL1, CONT_Y + 24);
    display.print("IP : " + WiFi.localIP().toString());
    display.setCursor(COL1 + 2, 52);
    display.print("> READY FOR OTA");
  } else {
    display.setCursor(COL1, CONT_Y + 24);
    display.print("WiFi not connected.");
    display.setCursor(COL1, CONT_Y + 36);
    display.print("OTA unavailable.");
  }

  display.display();
}

// =============================================================
//  WEB DASHBOARD
// =============================================================
void handleRoot() {
  float tempF   = dhtTemp * 9.0f / 5.0f + 32.0f;
  float voltage = readBattVoltage();
  int   pct     = battPercent(voltage);
  float espTemp = readESPTemp();
  DateTime now  = rtc.now();

  int  h12  = now.hour() % 12; if (h12 == 0) h12 = 12;
  bool isPM = now.hour() >= 12;

  // uses global dayFull[] and monthFull[] — no local redeclarations
  const char* batColor = pct > 50 ? "#66BB6A" : pct > 20 ? "#FFA726" : "#EF5350";

  int rssi = WiFi.RSSI();
  int bars = rssi >= -55 ? 4 : rssi >= -65 ? 3 : rssi >= -75 ? 2 : 1;

  char buf[10], timeBuf[10], dateBuf[30], uptBuf[20];

  snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d:%02d", h12, now.minute(), now.second());
  snprintf(dateBuf, sizeof(dateBuf), "%s &middot; %d %s %d",
           dayFull[now.dayOfTheWeek()], now.day(),
           monthFull[now.month()-1], now.year());

  unsigned long upSec = millis() / 1000;
  int ud = upSec/86400, uh=(upSec%86400)/3600, um=(upSec%3600)/60, us=upSec%60;
  snprintf(uptBuf, sizeof(uptBuf), "%dd %02d:%02d:%02d", ud, uh, um, us);

  int tpct = constrain((int)((dhtTemp / 50.0) * 100), 0, 100);
  int hpct = constrain((int)dhtHumid, 0, 100);
  int epct = (espTemp < 0) ? 0 : constrain((int)((espTemp / 100.0) * 100), 0, 100);

  String html = R"rawhtml(
<!DOCTYPE html>
<html lang='en'>
<head>
<meta charset='UTF-8'>
<meta name='viewport' content='width=device-width,initial-scale=1'>
<meta http-equiv='refresh' content='5'>
<title>ESP CyberDeck</title>
<style>
  *{box-sizing:border-box;margin:0;padding:0}
  body{background:#080808;color:#ccc;font-family:monospace;padding:12px}
  .topbar{display:flex;align-items:center;justify-content:space-between;
          background:#0f0f0f;border:1px solid #222;border-radius:8px;
          padding:10px 16px;margin-bottom:12px;flex-wrap:wrap;gap:6px}
  .title{font-size:16px;color:#4FC3F7;letter-spacing:.08em;font-weight:bold}
  .dot{display:inline-block;width:8px;height:8px;border-radius:50%;
       background:#4CAF50;margin-right:6px;animation:blink 1.4s infinite}
  @keyframes blink{0%,100%{opacity:1}50%{opacity:.3}}
  .ip{font-size:11px;background:#1a1a1a;color:#4FC3F7;
      padding:3px 10px;border-radius:20px;border:1px solid #333}
  .grid4{display:grid;grid-template-columns:repeat(4,1fr);gap:10px;margin-bottom:12px}
  .grid2{display:grid;grid-template-columns:repeat(2,1fr);gap:10px;margin-bottom:12px}
  @media(max-width:600px){.grid4{grid-template-columns:repeat(2,1fr)}.grid2{grid-template-columns:1fr}}
  .card{background:#0f0f0f;border:1px solid #222;border-radius:10px;padding:14px}
  .lbl{font-size:11px;color:#555;letter-spacing:.1em;text-transform:uppercase;margin-bottom:6px}
  .val{font-size:26px;font-weight:bold;line-height:1.1}
  .unit{font-size:12px;color:#555;margin-top:3px}
  .bar-bg{background:#1a1a1a;border-radius:4px;height:8px;margin-top:8px;overflow:hidden}
  .bar-fill{height:100%;border-radius:4px}
  .row{display:flex;justify-content:space-between;align-items:center;
       padding:6px 0;border-bottom:1px solid #1a1a1a;font-size:13px}
  .row:last-child{border-bottom:none}
  .key{color:#555}
  .section{font-size:11px;color:#555;letter-spacing:.1em;text-transform:uppercase;
           margin-bottom:8px;padding-bottom:6px;border-bottom:1px solid #1a1a1a}
  .time-big{font-size:32px;color:#4FC3F7;letter-spacing:.06em;margin:6px 0 4px}
  .sig{display:inline-flex;align-items:flex-end;gap:2px;height:14px;vertical-align:middle}
  .sb{width:4px;border-radius:1px}
  .refresh{font-size:11px;color:#555}
</style>
</head>
<body>
)rawhtml";

  // Topbar
  html += "<div class='topbar'>";
  html += "<span class='title'>&#9889; ESP CyberDeck</span>";
  html += "<span><span class='dot'></span><span class='refresh'>live &middot; auto-refresh 5s</span></span>";
  html += "<span class='ip'>" + WiFi.localIP().toString() + "</span>";
  html += "</div>";

  // Row 1 — 4 sensor cards
  html += "<div class='grid4'>";

  // Temp C
  dtostrf(dhtTemp, 4, 1, buf);
  html += "<div class='card'><div class='lbl'>Temperature</div>";
  html += "<div class='val' style='color:#FF7043'>" + String(buf) + "</div>";
  html += "<div class='unit'>&deg; Celsius</div>";
  html += "<div class='bar-bg'><div class='bar-fill' style='width:" + String(tpct) + "%;background:#FF7043'></div></div></div>";

  // Temp F
  dtostrf(tempF, 4, 1, buf);
  html += "<div class='card'><div class='lbl'>Fahrenheit</div>";
  html += "<div class='val' style='color:#FFA726'>" + String(buf) + "</div>";
  html += "<div class='unit'>&deg; Fahrenheit</div>";
  html += "<div class='bar-bg'><div class='bar-fill' style='width:" + String(tpct) + "%;background:#FFA726'></div></div></div>";

  // Humidity
  html += "<div class='card'><div class='lbl'>Humidity</div>";
  html += "<div class='val' style='color:#29B6F6'>" + String((int)dhtHumid) + "</div>";
  html += "<div class='unit'>% RH</div>";
  html += "<div class='bar-bg'><div class='bar-fill' style='width:" + String(hpct) + "%;background:#29B6F6'></div></div></div>";

  // Chip temp
  html += "<div class='card'><div class='lbl'>Chip temp</div>";
  html += "<div class='val' style='color:#AB47BC'>" + String(espTemp < 0 ? "N/A" : String((int)espTemp).c_str()) + "</div>";
  html += "<div class='unit'>&deg;C internal</div>";
  html += "<div class='bar-bg'><div class='bar-fill' style='width:" + String(epct) + "%;background:#AB47BC'></div></div></div>";

  html += "</div>";

  // Row 2 — Battery + WiFi
  html += "<div class='grid2'>";

  // Battery
  dtostrf(voltage, 4, 2, buf);
  html += "<div class='card'><div class='section'>Battery</div>";
  html += "<div style='display:flex;justify-content:space-between;align-items:center;margin-bottom:8px'>";
  html += "<div><div class='val' style='color:" + String(batColor) + "'>" + String(pct) + "</div><div class='unit'>% charged</div></div>";
  html += "<div style='text-align:right'><div style='font-size:22px;font-weight:bold;color:" + String(batColor) + "'>" + String(buf) + "V</div><div class='unit'>voltage</div></div>";
  html += "</div>";
  html += "<div class='bar-bg'><div class='bar-fill' style='width:" + String(pct) + "%;background:" + String(batColor) + "'></div></div></div>";

  // WiFi
  html += "<div class='card'><div class='section'>Wi-Fi</div>";
  html += "<div class='row'><span class='key'>SSID</span><span style='color:#ccc'>" + WiFi.SSID() + "</span></div>";
  html += "<div class='row'><span class='key'>Signal</span><span style='color:#ccc'>" + String(rssi) + " dBm ";
  html += "<span class='sig'>";
  for (int i = 0; i < 4; i++) {
    int bh = 3 + i * 3;
    String bc = (i < bars) ? "#26C6DA" : "#333";
    html += "<span class='sb' style='height:" + String(bh) + "px;background:" + bc + "'></span>";
  }
  html += "</span></span></div>";
  html += "<div class='row'><span class='key'>IP</span><span style='color:#4FC3F7'>" + WiFi.localIP().toString() + "</span></div>";
  html += "<div class='row'><span class='key'>OTA</span><span style='color:#66BB6A'>&#9679; Ready</span></div>";
  html += "</div>";

  html += "</div>";

  // Row 3 — Clock + Device info
  html += "<div class='grid2'>";

  // Clock
  html += "<div class='card'><div class='lbl'>Real-time clock</div>";
  html += "<div class='time-big'>" + String(timeBuf);
  html += " <span style='font-size:14px;color:#555'>" + String(isPM ? "PM" : "AM") + "</span></div>";
  html += "<div style='font-size:13px;color:#555'>" + String(dateBuf) + "</div></div>";

  // Device info
  html += "<div class='card'><div class='section'>Device info</div>";
  html += "<div class='row'><span class='key'>Host</span><span style='color:#ccc'>ESP-CyberDeck</span></div>";
  html += "<div class='row'><span class='key'>Uptime</span><span style='font-family:monospace;color:#ccc'>" + String(uptBuf) + "</span></div>";
  html += "<div class='row'><span class='key'>Free heap</span><span style='color:#ccc'>" + String(ESP.getFreeHeap()) + " B</span></div>";
  html += "<div class='row'><span class='key'>DHT refresh</span><span style='color:#ccc'>every 2s</span></div>";
  html += "</div>";

  html += "</div>";
  html += "</body></html>";

  server.send(200, "text/html", html);
}

// =============================================================
//  HELPERS
// =============================================================
float readBattVoltage() {
  long sum = 0;
  for (int i = 0; i < 16; i++) { sum += analogRead(PIN_BATT_ADC); delayMicroseconds(100); }
  float adcV = (sum / 16.0f / ADC_MAX) * ADC_VREF;
  return adcV / DIVIDER_RATIO;
}

int battPercent(float v) {
  if (v >= BATT_FULL_V)  return 100;
  if (v <= BATT_EMPTY_V) return 0;
  return (int)(((v - BATT_EMPTY_V) / (BATT_FULL_V - BATT_EMPTY_V)) * 100.0f);
}

float readESPTemp() {
  float t = temperatureRead();
  if (t < 0) return 42.0f;   // Wokwi simulator returns -20
  return t;
}

bool isLeapYear(int y) {
  return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

int daysInMonth(int m, int y) {
  const int days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
  if (m == 2 && isLeapYear(y)) return 29;
  return days[m - 1];
}

int dayOfWeek(int y, int m, int d) {
  static const int t[] = {0,3,2,5,0,3,5,1,4,6,2,4};
  if (m < 3) y--;
  return (y + y/4 - y/100 + y/400 + t[m-1] + d) % 7;
}
