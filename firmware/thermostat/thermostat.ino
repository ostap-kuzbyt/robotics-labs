// Термостат: вентилятор (ШІМ) + реле нагрівача
// Плата Thermostat v1.0, ATmega328P-PU, 16 МГц (у Arduino IDE: плата "Arduino Uno")
// Кузбит О. І., гр. ІР-42
//
// Логіка:
//   T < Tзад - 1 °C  -> реле вмикає нагрівач, світить HEAT
//   T > Tзад + 1 °C  -> вентилятор, оберти ростуть разом з перегрівом, світить COOL
//   інакше           -> усе вимкнено, світить OK
//   T > 50 °C або датчик не підключений -> тривога: зумер, нагрівач вимкнено

#include <Wire.h>

#define USE_LCD 1               // 0, якщо дисплей LCD1602 I2C не встановлено
#if USE_LCD
#include <LiquidCrystal_I2C.h>  // бібліотека "LiquidCrystal I2C" (Frank de Brabander)
LiquidCrystal_I2C lcd(0x27, 16, 2);
#endif

// --- виводи (номери Arduino) ---
const uint8_t PIN_TEMP     = A0;  // PC0: LM35, 10 мВ/°C
const uint8_t PIN_SETPOINT = A1;  // PC1: потенціометр RV1
const uint8_t PIN_BTN      = 2;   // PD2: кнопка MODE (на землю)
const uint8_t PIN_LED_HEAT = 5;   // PD5
const uint8_t PIN_LED_OK   = 6;   // PD6
const uint8_t PIN_LED_COOL = 7;   // PD7
const uint8_t PIN_FAN      = 9;   // PB1 / OC1A: ШІМ 25 кГц
const uint8_t PIN_HEAT     = 10;  // PB2: реле нагрівача
const uint8_t PIN_BUZ      = 11;  // PB3: зумер

// --- параметри ---
const float T_MIN = 15.0, T_MAX = 40.0;   // межі заданої температури
const float HYST = 1.0;                   // гістерезис, °C
const float T_ALARM = 50.0;               // поріг перегріву
const float FAN_FULL = 5.0;               // на скільки градусів вище Tзад вентилятор виходить на 100 %
const uint16_t PWM_TOP = 639;             // 16 МГц / 25 кГц - 1

bool enabled = true;      // режим: авто / вимкнено
bool heating = false;
bool cooling = false;
bool muted = false;       // тривогу підтверджено кнопкою
bool alarmNow = false;    // зараз є тривога

float readTemp() {
  uint32_t sum = 0;
  for (uint8_t i = 0; i < 32; i++) sum += analogRead(PIN_TEMP);
  float adc = sum / 32.0;
  return adc * 500.0 / 1023.0;            // 5 В опора, 10 мВ на градус
}

float readSetpoint() {
  uint32_t sum = 0;
  for (uint8_t i = 0; i < 8; i++) sum += analogRead(PIN_SETPOINT);
  float x = sum / 8.0 / 1023.0;
  return T_MIN + x * (T_MAX - T_MIN);
}

uint8_t fanPercent = 0;

void setFan(float duty) {                 // duty 0...1
  if (duty <= 0.0) {                      // повністю вимкнути: відключаємо таймер від виводу
    TCCR1A &= ~_BV(COM1A1);
    digitalWrite(PIN_FAN, LOW);
    fanPercent = 0;
    return;
  }
  if (duty < 0.3) duty = 0.3;             // нижче 30 % вентилятор може не зрушити
  if (duty > 1.0) duty = 1.0;
  OCR1A = (uint16_t)(duty * PWM_TOP);
  TCCR1A |= _BV(COM1A1);
  fanPercent = (uint8_t)(duty * 100);
}

void setup() {
  pinMode(PIN_BTN, INPUT_PULLUP);
  pinMode(PIN_LED_HEAT, OUTPUT);
  pinMode(PIN_LED_OK, OUTPUT);
  pinMode(PIN_LED_COOL, OUTPUT);
  pinMode(PIN_HEAT, OUTPUT);
  pinMode(PIN_BUZ, OUTPUT);
  pinMode(PIN_FAN, OUTPUT);
  digitalWrite(PIN_HEAT, LOW);

  // Timer1: Fast PWM, TOP = ICR1, вихід тільки OC1A (D9), 25 кГц (не чутно)
  TCCR1A = _BV(WGM11);
  TCCR1B = _BV(WGM13) | _BV(WGM12) | _BV(CS10);
  ICR1 = PWM_TOP;
  OCR1A = 0;

  Serial.begin(9600);
#if USE_LCD
  lcd.init();
  lcd.backlight();
#endif
}

void loop() {
  static uint32_t tLast = 0;
  static bool btnPrev = HIGH;

  // кнопка MODE: при тривозі глушить зумер, інакше перемикає авто / вимкнено
  bool btn = digitalRead(PIN_BTN);
  if (btnPrev == HIGH && btn == LOW) {
    delay(30);                            // антибрязкіт
    if (digitalRead(PIN_BTN) == LOW) {
      if (alarmNow) muted = true;
      else enabled = !enabled;
    }
  }
  btnPrev = btn;

  if (millis() - tLast < 500) return;     // керування двічі на секунду
  tLast = millis();

  float t = readTemp();
  float sp = readSetpoint();
  bool sensorFault = (t < 1.0);           // R11 тягне вхід до 0 В, якщо датчик відпав
  bool alarm = sensorFault || (t > T_ALARM);
  alarmNow = alarm;
  if (!alarm) muted = false;

  if (alarm || !enabled) {
    heating = false;
    cooling = (t > T_ALARM);              // при перегріві вентилятор на повну
    setFan(cooling ? 1.0 : 0.0);
  } else {
    if (t < sp - HYST) heating = true;
    if (t >= sp) heating = false;
    if (t > sp + HYST) cooling = true;
    if (t <= sp) cooling = false;
    if (heating) cooling = false;
    setFan(cooling ? (t - sp) / FAN_FULL : 0.0);
  }
  digitalWrite(PIN_HEAT, heating);

  bool blink = (millis() / 500) % 2;
  digitalWrite(PIN_LED_HEAT, alarm ? blink : heating);
  digitalWrite(PIN_LED_COOL, alarm ? blink : cooling);
  digitalWrite(PIN_LED_OK, enabled && !alarm && !heating && !cooling);
  digitalWrite(PIN_BUZ, alarm && !muted && blink);

  Serial.print(F("T=")); Serial.print(t, 1);
  Serial.print(F(" Tset=")); Serial.print(sp, 1);
  Serial.print(F(" heat=")); Serial.print(heating);
  Serial.print(F(" fan=")); Serial.print(fanPercent);
  Serial.println(alarm ? F("% ALARM") : F("%"));

#if USE_LCD
  lcd.setCursor(0, 0);
  lcd.print(F("T=")); lcd.print(t, 1); lcd.print(F("C Set=")); lcd.print(sp, 0); lcd.print(F("  "));
  lcd.setCursor(0, 1);
  if (sensorFault)      lcd.print(F("NO SENSOR       "));
  else if (alarm)       lcd.print(F("OVERHEAT!       "));
  else if (!enabled)    lcd.print(F("OFF             "));
  else if (heating)     lcd.print(F("HEATING         "));
  else if (cooling)     lcd.print(F("COOLING         "));
  else                  lcd.print(F("OK              "));
#endif
}
