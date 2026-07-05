#include <SPI.h>
#include <PCA9557.h>
#include <lvgl.h>
#include <LovyanGFX.hpp>
#include <lgfx/v1/platforms/esp32s3/Panel_RGB.hpp>
#include <lgfx/v1/platforms/esp32s3/Bus_RGB.hpp>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include "time.h"


class LGFX : public lgfx::LGFX_Device
{
public:

  lgfx::Bus_RGB     _bus_instance;
  lgfx::Panel_RGB   _panel_instance;

  LGFX(void)
  {
    {
      auto cfg = _bus_instance.config();
      cfg.panel = &_panel_instance;

      cfg.pin_d0  = GPIO_NUM_15; // B0
      cfg.pin_d1  = GPIO_NUM_7;  // B1
      cfg.pin_d2  = GPIO_NUM_6;  // B2
      cfg.pin_d3  = GPIO_NUM_5;  // B3
      cfg.pin_d4  = GPIO_NUM_4;  // B4

      cfg.pin_d5  = GPIO_NUM_9;  // G0
      cfg.pin_d6  = GPIO_NUM_46; // G1
      cfg.pin_d7  = GPIO_NUM_3;  // G2
      cfg.pin_d8  = GPIO_NUM_8;  // G3
      cfg.pin_d9  = GPIO_NUM_16; // G4
      cfg.pin_d10 = GPIO_NUM_1;  // G5

      cfg.pin_d11 = GPIO_NUM_14; // R0
      cfg.pin_d12 = GPIO_NUM_21; // R1
      cfg.pin_d13 = GPIO_NUM_47; // R2
      cfg.pin_d14 = GPIO_NUM_48; // R3
      cfg.pin_d15 = GPIO_NUM_45; // R4

      cfg.pin_henable = GPIO_NUM_41;
      cfg.pin_vsync   = GPIO_NUM_40;
      cfg.pin_hsync   = GPIO_NUM_39;
      cfg.pin_pclk    = GPIO_NUM_0;
      cfg.freq_write  = 15000000;

      cfg.hsync_polarity    = 0;
      cfg.hsync_front_porch = 40;
      cfg.hsync_pulse_width = 48;
      cfg.hsync_back_porch  = 40;

      cfg.vsync_polarity    = 0;
      cfg.vsync_front_porch = 1;
      cfg.vsync_pulse_width = 31;
      cfg.vsync_back_porch  = 13;

      cfg.pclk_active_neg   = 1;
      cfg.de_idle_high      = 0;
      cfg.pclk_idle_high    = 0;

      _bus_instance.config(cfg);
    }
    {
      auto cfg = _panel_instance.config();
      cfg.memory_width  = 800;
      cfg.memory_height = 480;
      cfg.panel_width  = 800;
      cfg.panel_height = 480;
      cfg.offset_x = 0;
      cfg.offset_y = 0;
      _panel_instance.config(cfg);
    }
    _panel_instance.setBus(&_bus_instance);
    setPanel(&_panel_instance);
  }
};

LGFX lcd;

#define TFT_BL 2
SPIClass& spi = SPI;   // NOTE: try removing — keep if touch.h fails to compile without it
#include "touch.h"

// --- Display / LVGL ---
static uint32_t screenWidth;
static uint32_t screenHeight;
static lv_disp_draw_buf_t draw_buf;
static lv_color_t disp_draw_buf[800 * 480 / 15];
static lv_disp_drv_t disp_drv;
lv_obj_t *timeLabel;
bool showingError = false;

#include "secrets.h"

const char* ssid = SECRET_SSID;
const char* password = SECRET_PASSWORD;

const float LATITUDE = SECRET_LATITUDE;
const float LONGITUDE = SECRET_LONGITUDE;

// --- Backlight / Fade ---
const int BACKLIGHT_PWM_CHANNEL = 0;
const int MAX_BRIGHTNESS = 25;
int currentBrightness = MAX_BRIGHTNESS;
unsigned long lastFadeStep = 0;

const unsigned long FADE_UP_INTERVAL = 2;   // ms between brightness steps (wake - quick)
const int FADE_UP_STEP = 5;

const unsigned long FADE_DOWN_INTERVAL = 8; // ms between brightness steps (sleep - gradual)
const int FADE_DOWN_STEP = 1;

// --- Sleep / touch ---
unsigned long lastTouchTime = 0;
const unsigned long SLEEP_TIMEOUT = 3000;

// --- WiFi / Time ---
const char* ntpServer = "pool.ntp.org";
const char* timezone = "PST8PDT,M3.2.0,M11.1.0,3600";

unsigned long lastTimeSync = 0;
const unsigned long TIME_SYNC_INTERVAL = 24UL * 60 * 60 * 1000; // 24 hours

// --- Morning ---
const int MORNING_START_HOUR = 7;
const int MORNING_END_HOUR = 10;

const unsigned long TAP_OVERRIDE_DURATION = 5000;

bool showingTimeOverride = false;
unsigned long overrideStartTime = 0;

// --- Weather ---
float currentTempF = 0;
float dailyHighF = 0;
int currentWeatherCode = 0;
int precipChance = 0;
bool weatherDataValid = false;

unsigned long lastWeatherFetch = 0;
int lastWeatherFetchDay = -1;

unsigned long lastWeatherAttempt = -10UL * 60 * 1000;
const unsigned long WEATHER_RETRY_INTERVAL = 10UL * 60 * 1000; // retry every 10 min if failed

// #define DEBUG_TIME_OVERRIDE  // comment out this line to use real time

bool getEffectiveTime(struct tm &timeinfo) {
#ifdef DEBUG_TIME_OVERRIDE
  const int debugStartHour = 7;
  const int debugStartMinute = 59;

  unsigned long elapsedSeconds = millis() / 1000;
  int totalMinutes = debugStartHour * 60 + debugStartMinute + (elapsedSeconds / 60);

  timeinfo.tm_hour = (totalMinutes / 60) % 24;
  timeinfo.tm_min = totalMinutes % 60;
  return true;
#else
  return getLocalTime(&timeinfo);
#endif
}


/* Display flushing */
void my_disp_flush(lv_disp_drv_t *disp, const lv_area_t *area, lv_color_t *color_p)
{
  uint32_t w = (area->x2 - area->x1 + 1);
  uint32_t h = (area->y2 - area->y1 + 1);

#if (LV_COLOR_16_SWAP != 0)
  lcd.pushImageDMA(area->x1, area->y1, w, h, (lgfx::rgb565_t*)&color_p->full);
#else
  lcd.pushImageDMA(area->x1, area->y1, w, h, (lgfx::rgb565_t*)&color_p->full);
#endif

  lv_disp_flush_ready(disp);
}

void my_touchpad_read(lv_indev_drv_t *indev_driver, lv_indev_data_t *data)
{
  if (touch_has_signal() && touch_touched())
  {
    lastTouchTime = millis();
    showingTimeOverride = true;
    overrideStartTime = millis();
  }
}

void initDisplay() {
  lcd.begin();
  lcd.setRotation(2);
  lcd.fillScreen(TFT_BLACK);
  delay(200);

  lv_init();
  touch_init();

  screenWidth = lcd.width();
  screenHeight = lcd.height();

  lv_disp_draw_buf_init(&draw_buf, disp_draw_buf, NULL, screenWidth * screenHeight / 15);

  lv_disp_drv_init(&disp_drv);
  disp_drv.hor_res = screenWidth;
  disp_drv.ver_res = screenHeight;
  disp_drv.flush_cb = my_disp_flush;
  disp_drv.draw_buf = &draw_buf;
  lv_disp_drv_register(&disp_drv);

  static lv_indev_drv_t indev_drv;
  lv_indev_drv_init(&indev_drv);
  indev_drv.type = LV_INDEV_TYPE_POINTER;
  indev_drv.read_cb = my_touchpad_read;
  lv_indev_drv_register(&indev_drv);
}

void setBacklight(int level) {
  ledcWrite(BACKLIGHT_PWM_CHANNEL, level);
}

void initBacklight() {
  #ifdef TFT_BL
  ledcSetup(BACKLIGHT_PWM_CHANNEL, 300, 8);
  ledcAttachPin(TFT_BL, BACKLIGHT_PWM_CHANNEL);
  setBacklight(MAX_BRIGHTNESS);
  #endif
}

void updateSleepState()
{
  unsigned long idleTime = millis() - lastTouchTime;
  int targetBrightness = (idleTime < SLEEP_TIMEOUT) ? MAX_BRIGHTNESS : 0;

  bool fadingUp = currentBrightness < targetBrightness;
  unsigned long interval = fadingUp ? FADE_UP_INTERVAL : FADE_DOWN_INTERVAL;
  int step = fadingUp ? FADE_UP_STEP : FADE_DOWN_STEP;

  if (currentBrightness != targetBrightness &&
      millis() - lastFadeStep >= interval) {

    lastFadeStep = millis();

    if (fadingUp) {
      currentBrightness += step;
      if (currentBrightness > targetBrightness) currentBrightness = targetBrightness;
    } else {
      currentBrightness -= step;
      if (currentBrightness < targetBrightness) currentBrightness = targetBrightness;
    }

    setBacklight(currentBrightness);
  }
}

void setStatusMessage(const char* msg) {
  showingError = true;
  lv_label_set_text(timeLabel, msg);
}

void clearStatusMessage() {
  showingError = false;
  // real time gets written back in on the next updateClockDisplay() call
}

bool connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return true;

  WiFi.begin(ssid, password);
  Serial.print("Connecting to WiFi");

  unsigned long startAttempt = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startAttempt < 15000) {
    delay(500);
    Serial.print(".");
  }

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println();
    Serial.print("WiFi FAILED to connect. Status code: ");
    Serial.println(WiFi.status());
    char errBuf[40];
    snprintf(errBuf, sizeof(errBuf), "WiFi not connected - %d", WiFi.status());
    setStatusMessage(errBuf);
    return false;
  }

  Serial.println(" connected");
  return true;
}

void syncTime() {
  if (!connectWiFi()) return;

  configTzTime(timezone, ntpServer);

  struct tm timeinfo;
  int attempts = 0;
  Serial.print("Obtaining time");
  while (!getLocalTime(&timeinfo) && attempts < 10) {
    Serial.print(".");
    attempts++;
    delay(1000 * attempts);
  }

  lastTimeSync = millis();

  if (attempts >= 10) {
    Serial.println("Failed to obtain time");
    setStatusMessage("Failed to obtain time");
    return;
  }

  Serial.println(&timeinfo, " Time synced: %H:%M:%S");
  clearStatusMessage();
}

void fetchWeather() {
  weatherDataValid = false;
  if (!connectWiFi()) {
    Serial.println("Can't fetch weather - WiFi unavailable.");
    return;
  }

  WiFiClientSecure client;
  client.setInsecure();  // skip certificate validation - simplest approach for a hobby project

  HTTPClient http;
  String url = "https://api.open-meteo.com/v1/forecast?latitude=" + String(LATITUDE, 4) +
             "&longitude=" + String(LONGITUDE, 4) +
             "&current=temperature_2m" +
             "&daily=temperature_2m_max,weathercode,precipitation_probability_max" +
             "&temperature_unit=fahrenheit&timezone=auto";

  http.begin(client, url);
  int httpCode = http.GET();

  if (httpCode != 200) {
    Serial.print("Weather fetch failed, HTTP code: ");
    Serial.println(httpCode);
    http.end();
    return;
  }

  String payload = http.getString();
  http.end();

  JsonDocument doc;  // ArduinoJson 7.x - auto-sized, no capacity math needed
  DeserializationError error = deserializeJson(doc, payload);

  if (error) {
    Serial.print("JSON parse failed: ");
    Serial.println(error.c_str());
    return;
  }

  currentTempF = doc["current"]["temperature_2m"];
  dailyHighF = doc["daily"]["temperature_2m_max"][0];
  currentWeatherCode = doc["daily"]["weathercode"][0];
  precipChance = doc["daily"]["precipitation_probability_max"][0];
  weatherDataValid = true;
}

const char* weatherCodeToText(int code) {
  if (code == 0) return "Sunny";
  if (code == 1) return "Mainly Sunny";
  if (code == 2) return "Partly Cloudy";
  if (code == 3) return "Cloudy";
  if (code == 45 || code == 48) return "Foggy";
  if (code == 51) return "Light Drizzle";
  if (code == 53) return "Drizzle";
  if (code == 55) return "Heavy Drizzle";
  if (code == 56) return "Light Freezing Drizzle";
  if (code == 57) return "Freezing Drizzle";
  if (code == 61) return "Light Rain";
  if (code == 63) return "Rain";
  if (code == 65) return "Heavy Rain";
  if (code == 66) return "Light Freezing Rain";
  if (code == 67) return "Freezing Rain";
  if (code == 71) return "Light Snow";
  if (code == 73) return "Snow";
  if (code == 80) return "Light Showers";
  if (code == 81) return "Showers";
  if (code == 82) return "Heavy Showers";
  if (code == 85) return "Light Snow Showers";
  if (code == 86) return "Snow Showers";
  if (code >= 95) return "Thunderstorm";
  return "Unknown";
}

void checkWeatherFetch() {
  struct tm timeinfo;
  if (!getEffectiveTime(timeinfo)) return;

  bool pastFetchTime = (timeinfo.tm_hour > 6) || (timeinfo.tm_hour == 6 && timeinfo.tm_min >= 30);
  bool alreadyFetchedToday = (timeinfo.tm_yday == lastWeatherFetchDay);

  if (pastFetchTime && !alreadyFetchedToday && millis() - lastWeatherAttempt  >= WEATHER_RETRY_INTERVAL) {
    fetchWeather();
    lastWeatherAttempt = millis();
    if (weatherDataValid) {
      lastWeatherFetchDay = timeinfo.tm_yday;
    }
    return;
  }
}

void createClockUI() {
  lv_obj_t *screen = lv_scr_act();
  lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);

  timeLabel = lv_label_create(screen);

  // Dark maroon: RGB roughly (100, 10, 20) - adjust to taste
  lv_obj_set_style_text_color(timeLabel, lv_color_make(100, 10, 20), 0);
  lv_obj_set_style_text_font(timeLabel, &lv_font_montserrat_48, 0);
  // lv_obj_set_style_transform_zoom(timeLabel, 400, 0);  // TODO: fix zoom/clipping for bigger text
  lv_obj_add_flag(timeLabel, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

  lv_label_set_text(timeLabel, "12:00");
  lv_obj_center(timeLabel);
}

void renderTime() {
  struct tm timeinfo;
  if (!getEffectiveTime(timeinfo)) return;
  // if (!getLocalTime(&timeinfo)) return;

  int hour12 = timeinfo.tm_hour % 12;
  if (hour12 == 0) hour12 = 12;

  char buf[6];
  snprintf(buf, sizeof(buf), "%d:%02d", hour12, timeinfo.tm_min);

  lv_label_set_text(timeLabel, buf);
}

void renderWeather() {
  // lv_obj_set_style_text_font(timeLabel, &lv_font_montserrat_28, 0);

  if (!weatherDataValid) {
    lv_label_set_text(timeLabel, "Weather unavailable");
    return;
  }

  char buf[80];
  snprintf(buf, sizeof(buf), "Now %.0f°F,  High %.0f°F\n%s\nRain %d%%",
           currentTempF, dailyHighF, weatherCodeToText(currentWeatherCode), precipChance);

  lv_label_set_text(timeLabel, buf);
}

bool isMorningWindow() {
  struct tm timeinfo;
  if (!getEffectiveTime(timeinfo)) return false;
  // if (!getLocalTime(&timeinfo)) return false;
  return timeinfo.tm_hour >= MORNING_START_HOUR && timeinfo.tm_hour < MORNING_END_HOUR;
}

void updateDisplay() {
  if (showingError) return;

  bool isMorning = isMorningWindow();

  if (isMorning) {
    setBacklight(MAX_BRIGHTNESS);
    currentBrightness = MAX_BRIGHTNESS;

    if (showingTimeOverride && millis() - overrideStartTime >= TAP_OVERRIDE_DURATION) {
      showingTimeOverride = false;
    }

    if (showingTimeOverride) {
      renderTime();
    } else {
      renderWeather();
    }
  } else {
    showingTimeOverride = false;
    renderTime();
  }
}

void setup()
{
  Serial.begin(115200);
  Wire.begin(19, 20);

  initDisplay();
  initBacklight();

  createClockUI();
  lastTouchTime = millis();
  lv_timer_handler();

  syncTime();
  checkWeatherFetch();
}

void loop()
{
  lv_timer_handler();

  if (!isMorningWindow()) {
    updateSleepState();
  }

  checkWeatherFetch();
  updateDisplay();

  if (millis() - lastTimeSync >= TIME_SYNC_INTERVAL) {
    syncTime();
  }

  delay(2);
}