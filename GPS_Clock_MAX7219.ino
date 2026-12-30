/*
  GPS Clock v4.2
  (c)saigon 2020-2022
  Written: Sep 26 2020.
  Last Updated: Dec 26 2026 with Google AI

  ==============================================================================
  GPS Clock v4.2 (32x8 MAX7219 LED Matrix)
  ==============================================================================
  Часы с синхронизацией времени по спутникам GPS/ГЛОНАСС, модулем RTC DS3231,
  анимацией смены цифр, автояркостью и сохранением настроек в EEPROM.

  ОСНОВНОЙ ФУНКЦИОНАЛ И АВТОМАТИКА:
  - Синхронизация по GPS: при подаче питания и в начале каждого часа (XX:00:00).
    Пока синхронизация не выполнена, двоеточие мигает двойной тревожной вспышкой.
    После захвата времени двоеточие переходит в спокойный режим.
  - Ночной режим (22:00 - 07:00): принудительная яркость = 1 (независимо от
    фоторезистора), отключаются автопоказ даты и часовая световая волна.
  - Автопоказ даты: днём на 45-й секунде каждой минуты экран даты плавно
    наезжает сверху вниз на 4 секунды (отключается в меню).
  - Эффект начала часа ("Кукушка"): в XX:00:00 (днём) по экрану пробегает волна.
  - Память настроек: все параметры сохраняются в EEPROM при выходе из меню.

  УПРАВЛЕНИЕ ОДНОЙ КНОПКОЙ (ПИН D2):
  - Одиночный клик (в обычном режиме):
      Переключение экранов по кругу (наезд сверху вниз):
      Время -> Дата -> Температура корпуса (+24°C) -> Время.
      (Автовозврат на время через 4 секунды).
  - Двойной клик (в обычном режиме):
      Показ времени последней синхронизации с GPS (17:00 или --:--) на 4 секунды.
  - Долгое удержание (~0.7 сек):
      Вход в меню настроек / переход к следующему пункту меню.

  МЕНЮ НАСТРОЕК (активный пункт мигает; автовыход и сохранение через 10 сек):
  1. Вид часов (1..6):
       1 - Крупные 6x8 (ЧЧ:ММ)
       2 - Средние 5x8 (ЧЧ:ММ)
       3 - Средние 4x8 + секунды 3x7
       4 - Тонкие 3x7 + секунды 3x7
       5 - Мелкие 3x6 + секунды 3x6
       6 - Встроенный шрифт 5x7 (ЧЧ:ММ)
  2. Вид даты (1..3):
       1 - Со слэшем (26/12/26)
       2 - С точкой (26.12.26)
       3 - День недели + число + месяц (СБ 26 ДЕК)
  3. Стиль анимации смены цифр:
       AN 0  - Без анимации (мгновенная смена)
       AN 1  - Барабан (прокрутка сверху вниз)
       AN 2  - Перекидные часы (схлопывание к центру)
       AN 3  - Растворение ("Матрица")
       A:RND - Случайная смена стиля анимации каждый час
  4. Автопоказ даты раз в минуту:
       DT:ON - Включён (на 45-й секунде)
       DT:OF - Отключён
  5. Автояркость по фоторезистору:
       A:ON  - Плавная регулировка от MIN до MAX
       A:OFF - Фиксированная яркость MIN (пункт 7 скрывается)
  6. Минимальная яркость: MIN01 .. MIN15
  7. Максимальная яркость: MAX01 .. MAX15 (доступен при A:ON)

  РАСПАЙКА МОДУЛЕЙ (Arduino Nano):
  - MAX7219 (Матрица 32x8): VCC -> +5V, GND -> GND, DIN -> D11, CS -> D8, CLK -> D13
  - DS3231  (RTC):          VCC -> +5V, GND -> GND, SDA -> A4,  SCL -> A5
  - NEO-6M  (GPS):          VCC -> +5V, GND -> GND, TX -> D9,   RX -> D7
  - TTP223  (Кнопка):       VCC -> +3.3V, GND -> GND, I/O -> D2
  - LDR     (Фоторезистор): делитель +5V - [LDR] - A3 - [10 кОм] - GND
  ==============================================================================
*/

#include <Wire.h>
#include <EEPROM.h>
#include <RTClib.h>
#include <TinyGPS++.h>
#include <EncButton2.h>
#include <Adafruit_GFX.h>
#include <Max72xxPanel.h>
#include <SoftwareSerial.h>
#include "MAX7219_Fonts.h"

// ---------------- ПИНЫ ----------------
#define CS_PIN       8
#define BUTTON_PIN   2
#define BRIGHT_PIN   A3
#define RXPIN        9
#define TXPIN        7

// ---------------- НАСТРОЙКИ ----------------
#define TIMEZONE           3      // Часовой пояс (UTC+3)
#define SHOW_DATE_TIME     4      // Время показа даты/температуры/синхронизации (сек)
#define SHOW_MENU_TIME     10     // Автовыход из меню (сек)
#define BRIGHT_THRESHOLD   150    // Порог темноты
#define ANIM_DURATION      200    // Длительность анимации цифр (мс)
#define SLIDE_DURATION     260    // Длительность наезда экранов сверху вниз (мс)
#define NIGHT_START_HOUR   22     // Начало ночного режима (22:00)
#define NIGHT_END_HOUR     7      // Конец ночного режима (07:00)
#define AUTO_DATE_SEC      45     // Секунда минуты для автопоказа даты
#define EEPROM_MAGIC       0x4A   // Метка валидности EEPROM

struct Settings {
  uint8_t magic;
  uint8_t timeScreen;     // 1..6 (6 - встроенный шрифт 5x7)
  uint8_t dateScreen;     // 1..3
  uint8_t animStyle;      // 0-выкл, 1-барабан, 2-перекидные, 3-растворение, 4-RANDOM каждый час
  bool autoBright;
  uint8_t brightMin;
  uint8_t brightMax;
  bool autoDate;          // Автопоказ даты раз в минуту
};

Settings cfg = {EEPROM_MAGIC, 1, 3, 4, false, 1, 9, true};

// ---------------- ОБЪЕКТЫ ----------------
Max72xxPanel matrix = Max72xxPanel(CS_PIN, 4, 1);
RTC_DS3231 rtc;
TinyGPSPlus gps;
SoftwareSerial ss(RXPIN, TXPIN);
EncButton2<EB_BTN> btn(INPUT, BUTTON_PIN);

// ---------------- РЕЖИМЫ ОТОБРАЖЕНИЯ ----------------
// 0 - часы, 1 - дата, 2 - температура, 3 - время последней синхронизации GPS
uint8_t viewMode = 0;
uint8_t menuStatus = 0; // 0-выкл, 1-шрифт, 2-дата, 3-анимация, 4-автодата, 5-автояркость, 6-MIN, 7-MAX
uint8_t activeAnim = 1; // Текущий активный стиль анимации (1..3)

uint32_t secStartMs = 0;
uint32_t modeTimer = 0;
uint32_t menuTimer = 0;

// Вертикальный наезд сверху вниз между экранами
bool isSliding = false;
uint8_t slideFromMode = 0;
uint8_t slideToMode = 0;
uint32_t slideStartMs = 0;

// Эффект "Кукушка" в начале часа
bool hourChimeActive = false;
uint32_t hourChimeStartMs = 0;
int lastChimeHour = -1;

// Цифры времени
uint8_t curDigits[6]  = {0, 0, 0, 0, 0, 0};
uint8_t prevDigits[6] = {0, 0, 0, 0, 0, 0};
uint32_t digitAnimStart[6] = {0, 0, 0, 0, 0, 0};

// Дата, температура, время синхронизации GPS
uint8_t d1, d0, mn, y1, y0, dw;
uint8_t lastSec = 255;
uint8_t curHour = 12;
int8_t rtcTemp = 24;

bool synchronizedTime = false;
int8_t lastSyncHour = -1;
int8_t lastSyncMin  = -1;
int filteredLight = 512;

// ---------------- EEPROM ----------------
void loadSettings() {
  Settings tmp;
  EEPROM.get(0, tmp);
  if (tmp.magic == EEPROM_MAGIC && tmp.timeScreen >= 1 && tmp.timeScreen <= 6 && tmp.animStyle <= 4) {
    cfg = tmp;
  } else {
    EEPROM.put(0, cfg);
  }
  activeAnim = (cfg.animStyle == 4) ? random(1, 4) : cfg.animStyle;
}

void saveSettings() {
  EEPROM.put(0, cfg);
}

// ---------------- НОЧНОЙ РЕЖИМ И ЯРКОСТЬ ----------------
bool isNightTime() {
  if (NIGHT_START_HOUR > NIGHT_END_HOUR) {
    return (curHour >= NIGHT_START_HOUR || curHour < NIGHT_END_HOUR);
  }
  return (curHour >= NIGHT_START_HOUR && curHour < NIGHT_END_HOUR);
}

void updateBrightness() {
  if (isNightTime()) {
    matrix.setIntensity(0);
    return;
  }
  if (!cfg.autoBright) {
    matrix.setIntensity(cfg.brightMin);
    return;
  }
  int raw = analogRead(BRIGHT_PIN);
  filteredLight = (filteredLight * 3 + raw) / 4;
  uint8_t level = cfg.brightMin;
  if (filteredLight > BRIGHT_THRESHOLD) {
    level = map(filteredLight, BRIGHT_THRESHOLD, 1023, cfg.brightMin, cfg.brightMax);
  }
  matrix.setIntensity(constrain(level,0, 15));
}

// ---------------- ОТРИСОВКА СИМВОЛОВ И АНИМАЦИИ ----------------
void drawBuiltinDigit(uint8_t digit, int16_t col, int16_t row) {
  if (col < -5 || col >= 32 || row <= -8 || row >= 8) return;
  matrix.setCursor(col, row);
  matrix.print(digit);
}

void showChar(uint8_t ch, int16_t col, int16_t row, const uint8_t *data) {
  uint8_t arraySize  = pgm_read_byte(&data[0]);
  uint8_t symbolSize = pgm_read_byte(&data[1 + ch * arraySize]);
  uint8_t numCol     = symbolSize / 10;
  uint8_t numRow     = symbolSize % 10;

  for (uint8_t y = 0; y < numRow; y++) {
    int16_t py = row + y;
    if (py < 0 || py >= 8) continue;
    uint8_t line = pgm_read_byte(&data[2 + ch * arraySize + y]);
    for (uint8_t x = 0; x < numCol; x++) {
      if (line & (1 << x)) {
        matrix.drawPixel(col + x, py, HIGH);
      }
    }
  }
}

void showAnimDigit(uint8_t slot, int16_t col, int16_t row, const uint8_t *data) {
  uint32_t elapsed = millis() - digitAnimStart[slot];
  bool animating = (activeAnim > 0) && (elapsed < ANIM_DURATION) && (curDigits[slot] != prevDigits[slot]);

  if (!animating) {
    if (data) showChar(curDigits[slot], col, row, data);
    else      drawBuiltinDigit(curDigits[slot], col, row);
    return;
  }

  // 1: Барабан (прокрутка вниз)
  if (activeAnim == 1) {
    int8_t offset = (elapsed * 8) / ANIM_DURATION;
    if (data) {
      showChar(prevDigits[slot], col, row + offset, data);
      showChar(curDigits[slot],  col, row + offset - 8, data);
    } else {
      drawBuiltinDigit(prevDigits[slot], col, row + offset);
      drawBuiltinDigit(curDigits[slot],  col, row + offset - 8);
    }
    return;
  }

  uint8_t numCol = 5, numRow = 7;
  if (data) {
    uint8_t arraySize  = pgm_read_byte(&data[0]);
    uint8_t symbolSize = pgm_read_byte(&data[1 + curDigits[slot] * arraySize]);
    numCol = symbolSize / 10;
    numRow = symbolSize % 10;
  }

  // 2: Перекидные часы (схлопывание к центру и раскрытие)
  if (activeAnim == 2) {
    bool secondHalf = (elapsed >= ANIM_DURATION / 2);
    uint8_t activeDigit = secondHalf ? curDigits[slot] : prevDigits[slot];
    uint32_t halfTime = secondHalf ? (elapsed - ANIM_DURATION / 2) : (ANIM_DURATION / 2 - elapsed);
    uint8_t visibleRows = (halfTime * numRow) / (ANIM_DURATION / 2);
    if (visibleRows == 0) return;

    uint8_t startY = (numRow - visibleRows) / 2;
    for (uint8_t vy = 0; vy < visibleRows; vy++) {
      uint8_t srcY = (vy * numRow) / visibleRows;
      int16_t py = row + startY + vy;
      if (py < 0 || py >= 8) continue;

      if (data) {
        uint8_t arraySize = pgm_read_byte(&data[0]);
        uint8_t line = pgm_read_byte(&data[2 + activeDigit * arraySize + srcY]);
        for (uint8_t x = 0; x < numCol; x++) {
          if (line & (1 << x)) matrix.drawPixel(col + x, py, HIGH);
        }
      } else {
        drawBuiltinDigit(activeDigit, col, row);
      }
    }
    return;
  }

  // 3: Растворение / "Матрица"
  if (activeAnim == 3) {
    uint8_t threshold = (elapsed * 16) / ANIM_DURATION;
    if (data) {
      uint8_t arraySize = pgm_read_byte(&data[0]);
      for (uint8_t y = 0; y < numRow; y++) {
        int16_t py = row + y;
        if (py < 0 || py >= 8) continue;
        uint8_t oldLine = pgm_read_byte(&data[2 + prevDigits[slot] * arraySize + y]);
        uint8_t newLine = pgm_read_byte(&data[2 + curDigits[slot]  * arraySize + y]);
        for (uint8_t x = 0; x < numCol; x++) {
          uint8_t hash = ((x * 7 + y * 13 + slot * 5) & 0x0F);
          uint8_t line = (hash < threshold) ? newLine : oldLine;
          if (line & (1 << x)) matrix.drawPixel(col + x, py, HIGH);
        }
      }
    } else {
      drawBuiltinDigit((elapsed > ANIM_DURATION / 2) ? curDigits[slot] : prevDigits[slot], col, row);
    }
  }
}
// ---------------- ЭКРАНЫ ЧАСОВ, ДАТЫ, ТЕМПЕРАТУРЫ И СИНХРОНИЗАЦИИ ----------------
void drawClockScreen(uint8_t style, int16_t shiftY) {
  uint16_t secFr = millis() - secStartMs;
  switch (style) {
    case 1: // Большие 6x8
      showAnimDigit(0, 0,  shiftY, dig6x8);
      showAnimDigit(1, 7,  shiftY, dig6x8);
      if (synchronizedTime) {
        if (secFr <= 166) showChar(11, 14, shiftY, dig6x8);
        else if (secFr > 332 && secFr <= 498) showChar(12, 14, shiftY, dig6x8);
        else showChar(10, 14, shiftY, dig6x8);
      } else if ((secFr <= 100) || (secFr >= 200 && secFr <= 300)) {
        showChar(10, 14, shiftY, dig6x8);
      }
      showAnimDigit(2, 19, shiftY, dig6x8);
      showAnimDigit(3, 26, shiftY, dig6x8);
      break;
    case 2: // Средние 5x8
      showAnimDigit(0, 2,  shiftY, dig5x8);
      showAnimDigit(1, 8,  shiftY, dig5x8);
      if (synchronizedTime) {
        showChar((secFr <= 332) ? 10 : 11, 14, shiftY, dig5x8);
      } else if ((secFr <= 100) || (secFr >= 200 && secFr <= 300)) {
        showChar(11, 14, shiftY, dig5x8);
      }
      showAnimDigit(2, 18, shiftY, dig5x8);
      showAnimDigit(3, 24, shiftY, dig5x8);
      break;
    case 3: // Средние 4x8 + секунды 3x7
      showAnimDigit(0, 1,  shiftY, dig4x8);
      showAnimDigit(1, 6,  shiftY, dig4x8);
      if (synchronizedTime || (secFr <= 100) || (secFr >= 200 && secFr <= 300)) {
        showChar(10, 10, shiftY, dig4x8);
      }
      showAnimDigit(2, 13, shiftY, dig4x8);
      showAnimDigit(3, 18, shiftY, dig4x8);
      showAnimDigit(4, 24, shiftY + 1, dig3x7);
      showAnimDigit(5, 28, shiftY + 1, dig3x7);
      break;
    case 4: // Тонкие 3x7 + секунды
      showAnimDigit(0, 2,  shiftY + 1, dig3x7);
      showAnimDigit(1, 6,  shiftY + 1, dig3x7);
      if (synchronizedTime || (secFr <= 100) || (secFr >= 200 && secFr <= 300)) {
        showChar(10, 9,  shiftY + 1, dig3x7);
        showChar(10, 19, shiftY + 1, dig3x7);
      }
      showAnimDigit(2, 12, shiftY + 1, dig3x7);
      showAnimDigit(3, 16, shiftY + 1, dig3x7);
      showAnimDigit(4, 22, shiftY + 1, dig3x7);
      showAnimDigit(5, 26, shiftY + 1, dig3x7);
      break;
    case 5: // Мелкие 3x6 + секунды
      showAnimDigit(0, 2,  shiftY + 1, dig3x6);
      showAnimDigit(1, 6,  shiftY + 1, dig3x6);
      if (synchronizedTime || (secFr <= 100) || (secFr >= 200 && secFr <= 300)) {
        showChar(10, 9,  shiftY + 1, dig3x6);
        showChar(10, 19, shiftY + 1, dig3x6);
      }
      showAnimDigit(2, 12, shiftY + 1, dig3x6);
      showAnimDigit(3, 16, shiftY + 1, dig3x6);
      showAnimDigit(4, 22, shiftY + 1, dig3x6);
      showAnimDigit(5, 26, shiftY + 1, dig3x6);
      break;
    case 6: // Встроенный шрифт 5x7 (HH:MM)
      showAnimDigit(0, 2,  shiftY, nullptr);
      showAnimDigit(1, 8,  shiftY, nullptr);
      bool colonOn = synchronizedTime
                     ? (secFr < 500)
                     : ((secFr <= 100) || (secFr >= 200 && secFr <= 300));
      if (colonOn) {
        if (shiftY + 2 >= 0 && shiftY + 2 < 8) {
          matrix.drawPixel(15, shiftY + 2, HIGH);
          matrix.drawPixel(16, shiftY + 2, HIGH);
        }
        if (shiftY + 5 >= 0 && shiftY + 5 < 8) {
          matrix.drawPixel(15, shiftY + 5, HIGH);
          matrix.drawPixel(16, shiftY + 5, HIGH);
        }
      }
      showAnimDigit(2, 19, shiftY, nullptr);
      showAnimDigit(3, 25, shiftY, nullptr);
      break;
  }
}
void drawDateScreen(uint8_t style, int16_t shiftY) {
  switch (style) {
    case 1:
      showChar(d1,      1,  shiftY + 1, dig3x7);
      showChar(d0,      5,  shiftY + 1, dig3x7);
      showChar(11,      9,  shiftY + 1, dig3x7);
      showChar(mn / 10, 12, shiftY + 1, dig3x7);
      showChar(mn % 10, 16, shiftY + 1, dig3x7);
      showChar(11,      20, shiftY + 1, dig3x7);
      showChar(y1,      23, shiftY + 1, dig3x7);
      showChar(y0,      27, shiftY + 1, dig3x7);
      break;
    case 2:
      showChar(d1,      2,  shiftY + 1, dig3x7);
      showChar(d0,      6,  shiftY + 1, dig3x7);
      showChar(12,      9,  shiftY + 1, dig3x7);
      showChar(mn / 10, 12, shiftY + 1, dig3x7);
      showChar(mn % 10, 16, shiftY + 1, dig3x7);
      showChar(12,      19, shiftY + 1, dig3x7);
      showChar(y1,      22, shiftY + 1, dig3x7);
      showChar(y0,      26, shiftY + 1, dig3x7);
      break;
    case 3:
      showChar(dw, 0, shiftY + 2, daysOfTheWeek7x6);
      showChar(d1, 8, shiftY + 1, dig3x7);
      showChar(d0, 12, shiftY + 1, dig3x7);
      if (mn >= 1 && mn <= 12) {
        uint8_t idx = mn - 1;
        for (uint8_t i = 0; i < 3; i++) {
          uint8_t ch  = pgm_read_byte(&monthTable[idx][i * 2]);
          uint8_t pos = pgm_read_byte(&monthTable[idx][i * 2 + 1]);
          showChar(ch, pos, shiftY + 1, month4x7);
        }
      }
      break;
  }
}
void drawTempScreen(int16_t shiftY) {
  if (shiftY <= -8 || shiftY >= 8) return;
  matrix.setCursor(3, shiftY);
  if (rtcTemp > 0) matrix.print('+');
  matrix.print(rtcTemp);
  int16_t degX = (abs(rtcTemp) >= 10) ? 22 : 16;
  if (shiftY + 1 >= 0 && shiftY + 1 < 8) {
    matrix.drawPixel(degX,     shiftY + 1, HIGH);
    matrix.drawPixel(degX + 1, shiftY + 1, HIGH);
  }
  if (shiftY + 2 >= 0 && shiftY + 2 < 8) {
    matrix.drawPixel(degX,     shiftY + 2, HIGH);
    matrix.drawPixel(degX + 1, shiftY + 2, HIGH);
  }
  matrix.setCursor(degX + 3, shiftY);
  matrix.print('C');
}
void drawGpsScreen(int16_t shiftY) {
  showChar(14, 3, shiftY + 1, dig3x6); // Геометка слева

  if (lastSyncHour < 0) {
    showChar(13, 11, shiftY + 1, dig3x6);
    showChar(13, 15, shiftY + 1, dig3x6);
    showChar(10, 18, shiftY + 1, dig3x6);
    showChar(13, 21, shiftY + 1, dig3x6);
    showChar(13, 25, shiftY + 1, dig3x6);
  } else {
    showChar(lastSyncHour / 10, 11, shiftY + 1, dig3x6);
    showChar(lastSyncHour % 10, 15, shiftY + 1, dig3x6);
    showChar(10,                18, shiftY + 1, dig3x6);
    showChar(lastSyncMin / 10,  21, shiftY + 1, dig3x6);
    showChar(lastSyncMin % 10,  25, shiftY + 1, dig3x6);
  }
}
void drawModeContent(uint8_t mode, int16_t shiftY) {
  switch (mode) {
    case 0: drawClockScreen(cfg.timeScreen, shiftY); break;
    case 1: drawDateScreen(cfg.dateScreen, shiftY);  break;
    case 2: drawTempScreen(shiftY);                  break;
    case 3: drawGpsScreen(shiftY);                   break;
  }
}
// ---------------- МЕНЮ НА ВСТРОЕННОМ ШРИФТЕ ----------------
void drawBuiltinMenu() {
  matrix.setCursor(1, 0);
  switch (menuStatus) {
    case 3: // Стиль анимации (0..3, 4 = RND)
      if (cfg.animStyle == 4) matrix.print(F("A:RND"));
      else {
        matrix.print(F("AN "));
        matrix.print(cfg.animStyle);
      }
      break;
    case 4: // Автопоказ даты
      matrix.print(cfg.autoDate ? F("DT:ON") : F("DT:OF"));
      break;
    case 5: // Автояркость
      matrix.print(cfg.autoBright ? F("A:ON") : F("A:OFF"));
      break;
    case 6: // Мин. яркость
      matrix.print(F("MIN"));
      if (cfg.brightMin < 10) matrix.print('0');
      matrix.print(cfg.brightMin);
      break;
    case 7: // Макс. яркость
      matrix.print(F("MAX"));
      if (cfg.brightMax < 10) matrix.print('0');
      matrix.print(cfg.brightMax);
      break;
  }
}
// ---------------- УПРАВЛЕНИЕ ПЕРЕХОДАМИ И КНОПКОЙ ----------------
void switchViewMode(uint8_t targetMode) {
  if (viewMode == targetMode && !isSliding) return;
  isSliding = true;
  slideFromMode = viewMode;
  slideToMode = targetMode;
  slideStartMs = millis();
  viewMode = targetMode;
  if (targetMode != 0) modeTimer = millis();
}
void checkButton() {
  btn.tick();
  uint8_t maxMenu = cfg.autoBright ? 7 : 6;
  // Двойной клик — время последней синхронизации с GPS
  if (btn.hasClicks(2) && menuStatus == 0) {
    switchViewMode(3);
    return;
  }
  // Одиночный клик: Время (0) -> Дата (1) -> Температура (2) -> Время (0) с наездом сверху вниз
  if (btn.hasClicks(1)) {
    menuTimer = millis();
    switch (menuStatus) {
      case 0:
        if (viewMode == 0)      switchViewMode(1);
        else if (viewMode == 1) switchViewMode(2);
        else                    switchViewMode(0);
        break;
      case 1:
        if (++cfg.timeScreen > 6) cfg.timeScreen = 1;
        break;
      case 2:
        if (++cfg.dateScreen > 3) cfg.dateScreen = 1;
        break;
      case 3:
        if (++cfg.animStyle > 4) cfg.animStyle = 0;
        activeAnim = (cfg.animStyle == 4) ? random(1, 4) : cfg.animStyle;
        for (uint8_t i = 0; i < 6; i++) digitAnimStart[i] = millis();
        break;
      case 4:
        cfg.autoDate = !cfg.autoDate;
        break;
      case 5:
        cfg.autoBright = !cfg.autoBright;
        updateBrightness();
        break;
      case 6:
        if (++cfg.brightMin > 15) cfg.brightMin = 1;
        if (cfg.brightMax < cfg.brightMin) cfg.brightMax = cfg.brightMin;
        updateBrightness();
        break;
      case 7:
        if (++cfg.brightMax > 15) cfg.brightMax = cfg.brightMin;
        updateBrightness();
        break;
    }
  }
  // Удержание — вход и шаг по меню
  if (btn.held()) {
    menuTimer = millis();
    isSliding = false;
    viewMode = 0;
    if (++menuStatus > maxMenu) {
      menuStatus = 0;
      saveSettings();
    }
  }
}
// ---------------- СИНХРОНИЗАЦИЯ ПО GPS ----------------
void syncTimeGPS() {
  if (!gps.date.isValid() || !gps.time.isValid()) return;
  if (gps.date.age() > 500 || gps.time.age() > 500) return;
  if (gps.date.year() < 2024) return;
  DateTime utc(gps.date.year(), gps.date.month(), gps.date.day(),
               gps.time.hour(), gps.time.minute(), gps.time.second());
  DateTime local = utc + TimeSpan(0, TIMEZONE, 0, 0);
  rtc.adjust(local);
  synchronizedTime = true;
  lastSyncHour = local.hour();
  lastSyncMin  = local.minute();
}
// ---------------- SETUP & LOOP ----------------
void setup() {
  Serial.begin(9600);
  ss.begin(9600);
  randomSeed(analogRead(A0));
  loadSettings();
  btn.setButtonLevel(HIGH);
  if (!rtc.begin()) Serial.println(F("RTC error"));
  if (rtc.lostPower()) rtc.adjust(DateTime(F(__DATE__), F(__TIME__)));
  for (uint8_t i = 0; i < 4; i++) matrix.setRotation(i, 1);
  matrix.setTextWrap(false);
  matrix.setTextColor(HIGH);
  updateBrightness();
  matrix.fillScreen(LOW);
  matrix.write();
}
void loop() {
  checkButton();
  while (ss.available() > 0) {
    if (gps.encode(ss.read()) && !synchronizedTime) {
      syncTimeGPS();
    }
  }
  static uint32_t lastRtcPoll = 0;
  static DateTime now;
  if (millis() - lastRtcPoll >= 50 || lastSec == 255) {
    lastRtcPoll = millis();
    now = rtc.now();
  }
  // Начало нового часа: запрос GPS + "Кукушка" + смена рандомной анимации
  if (now.minute() == 0 && now.second() == 0) {
    if (now.hour() != lastSyncHour) synchronizedTime = false;
    if (now.hour() != lastChimeHour) {
      lastChimeHour = now.hour();
      if (cfg.animStyle == 4) {
        activeAnim = random(1, 4); // Новый случайный стиль анимации на каждый час
      }
      if (!isNightTime()) {
        hourChimeActive = true;
        hourChimeStartMs = millis();
      }
    }
  }
  if (now.second() != lastSec) {
    lastSec = now.second();
    secStartMs = millis();
    curHour = now.hour();
    uint8_t nextDigits[6] = {
      (uint8_t)(now.hour() / 10),   (uint8_t)(now.hour() % 10),
      (uint8_t)(now.minute() / 10), (uint8_t)(now.minute() % 10),
      (uint8_t)(now.second() / 10), (uint8_t)(now.second() % 10)
    };
    for (uint8_t i = 0; i < 6; i++) {
      if (nextDigits[i] != curDigits[i]) {
        prevDigits[i] = curDigits[i];
        curDigits[i] = nextDigits[i];
        digitAnimStart[i] = secStartMs;
      }
    }
    d1 = now.day() / 10;
    d0 = now.day() % 10;
    mn = now.month();
    dw = now.dayOfTheWeek();
    y1 = (now.year() - 2000) / 10;
    y0 = (now.year() - 2000) % 10;
    // Автопоказ даты раз в минуту на 45-й секунде (днём и вне меню)
    if (cfg.autoDate && menuStatus == 0 && viewMode == 0 && now.second() == AUTO_DATE_SEC && !isNightTime()) {
      switchViewMode(1);
    }
    if (now.second() % 5 == 0) {
      rtcTemp = (int8_t)round(rtc.getTemperature());
    }
    updateBrightness();
  }
  // Автовозврат с даты/температуры/синхронизации обратно на часы
  if (menuStatus == 0 && viewMode != 0 && !isSliding && (millis() - modeTimer > SHOW_DATE_TIME * 1000UL)) {
    switchViewMode(0);
  }
  // Автовыход из меню
  if (menuStatus > 0 && (millis() - menuTimer > SHOW_MENU_TIME * 1000UL)) {
    menuStatus = 0;
    saveSettings();
  }
  // Отрисовка кадра (40 FPS)
  static uint32_t lastFrameMs = 0;
  if (millis() - lastFrameMs >= 25) {
    lastFrameMs = millis();
    matrix.fillScreen(LOW);
    uint16_t ms = millis() - secStartMs;
    if (menuStatus > 0) {
      bool blinkOff = (ms <= 250) || (ms >= 500 && ms <= 750);
      if (!blinkOff) {
        if (menuStatus == 1)      drawClockScreen(cfg.timeScreen, 0);
        else if (menuStatus == 2) drawDateScreen(cfg.dateScreen, 0);
        else                      drawBuiltinMenu();
      }
    } else if (isSliding) {
      // Все переходы (Время -> Дата -> Температура -> Время) наезжают сверху вниз
      uint32_t el = millis() - slideStartMs;
      if (el >= SLIDE_DURATION) {
        isSliding = false;
        drawModeContent(viewMode, 0);
      } else {
        int8_t shiftY = (el * 8) / SLIDE_DURATION;
        drawModeContent(slideFromMode, shiftY);
        drawModeContent(slideToMode,   shiftY - 8);
      }
    } else {
      drawModeContent(viewMode, 0);
    }
    // Эффект "Кукушка" в начале часа (волна по экрану за 640 мс)
    if (hourChimeActive) {
      uint32_t chEl = millis() - hourChimeStartMs;
      if (chEl >= 640) {
        hourChimeActive = false;
      } else {
        int8_t waveX = (chEl * 34) / 640 - 1;
        for (uint8_t y = 0; y < 8; y++) {
          if (waveX >= 0 && waveX < 32)     matrix.drawPixel(waveX, y, HIGH);
          if (waveX - 1 >= 0 && waveX < 33) matrix.drawPixel(waveX - 1, y, HIGH);
        }
      }
    }
    matrix.write();
  }
}
