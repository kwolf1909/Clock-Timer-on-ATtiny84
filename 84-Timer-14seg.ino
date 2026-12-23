// ATtiny84 @ 1 Mhz based clock timer, uses a 14-seg display, a rotary encoder and a buzzer
// For temperature measurement, a DS18B20 sensor is used

#include <Wire.h>
#include <EEPROM.h>
#include "OneWire.h"
#include "RotaryEncoder.h"
#include "DateTime.h"
#define SEG14
#include "AlphaDisplay.h"

#if defined (__AVR_ATtiny84__)
#define ROTARY_A        0   // PB0
#define ROTARY_B        1   // PB1
#define SERIALTX_PIN    1   // PA1
#define ONEWIRE_PIN     3   // PA3
#define BUZZER_PIN      5   // PA5
#define BUTTON_PIN      7   // PA7
#else
#error "Wrong board selected!"
#endif

// ----------------------------- globals ----------------------------------------------

#define DEBUGSERIAL

#define TEMP_DELAY          10000
#define TEMP_REQDELAY       750
#define FLASH1_DELAY        250
#define FLASH2_DELAY        150
#define BUZZER_DELAY        200
#define CALMODE_DELAY       3000
#define BEEP_COUNT          80
#define TIMER_TICK          500
#define DISPLAY_BRIGHTNESS  4
#define DISPLAY_DIGITS      4
#define DISPLAY_ADDRESS     0x70

bool buzzer, buzzerCal, calStart;
uint8_t timerHours, timerMinutes, timerSeconds, timerState, timerMode, buzzerState, beepCount, oscVal, buzzerCount;
int16_t temp;
uint16_t buzzerDuration;
uint32_t lastTempTime, lastTempReqTime, lastFlashTime, lastTimer;

enum { STATE_INIT = 1, STATE_REQTEMP, STATE_REQTEMPWAIT, STATE_SHOWTEMP, STATE_WAITTEMP,
       STATE_SELHOUR, STATE_SELMIN, STATE_SELSEC, STATE_INITOSC, STATE_SELOSC, STATE_RUNTIMER, STATE_TIMEREND
     };
enum { BUZZER_IDLE = 1, BUZZER_START, BUZZER_ON, BUZZER_WAIT, BUZZER_CALSTART, BUZZER_CAL };
enum { TIMERMODE_MINUTES = 1, TIMERMODE_HOURS, TIMERMODE_TEMP, TIMERMODE_CAL };

RotaryEncoder *rotary = nullptr;
AlphaDisplay alpha;
OneWire ow;
DateTime dt(2026, 1, 1, 0, 0, 0);

// ------------------------------- Setup ------------------------------------

void setup() {
  uint8_t i, y;
  uint16_t raw[DISPLAY_DIGITS];
  uint8_t cal = EEPROM.read(E2END);

  if (cal < 0xff) OSCCAL = cal;

  delay(100);
#ifdef DEBUGSERIAL
  Serial.begin(9600);
  Serial.println("Init...");
#endif

  Wire.begin();

  // Adafruit 4-digit alphanumeric display
  alpha.init(DISPLAY_ADDRESS, DISPLAY_DIGITS, DISPLAY_BRIGHTNESS);

  for (y = 0; y < 40; y++) {
    for (i = 0; i < DISPLAY_DIGITS; i++) {
      raw[i] = 1 << random(0, 14);
      raw[i] |= 1 << random(0, 14);
    }
    delay(50);
    alpha.printraw(raw);
  }
  alpha.clear();

  rotary = new RotaryEncoder(RotaryEncoder::LatchMode::FOUR3);

  // setup input pins with pullups
  DDRA &= ~(1 << BUTTON_PIN);
  PORTA |= (1 << BUTTON_PIN);
  DDRB &= ~(1 << ROTARY_A | 1 << ROTARY_B);
  PORTB |= (1 << ROTARY_A | 1 << ROTARY_B);

  // init rotary decoder PCINTs
  PCMSK1 = (1 << ROTARY_A | 1 << ROTARY_B);
  GIMSK = 1 << PCIE1;
  GIFR = 1 << PCIF1;

  timerHours = 0;
  timerMinutes = 0;
  timerSeconds = 0;
  temp = TEMP_ERROR;
  buzzer = false;
  buzzerCal = false;
  timerState = STATE_INIT;
  buzzerState = BUZZER_IDLE;
  timerMode = TIMERMODE_TEMP;

  // Initialize Timer1 for 1000 Hz generation
  setupTimer1();
  triggerBuzzer(50, 2);

  ow.setup(ONEWIRE_PIN);
  if (!ow.reset()) ow.setResolution(11);

  // enter oscillator calibration mode when button pressed
  if (PINA & (1 << BUTTON_PIN))
    calStart = false;
  else {
    calStart = true;
    timerMode = TIMERMODE_CAL;
  }

#ifdef DEBUGSERIAL
  // Read Vcc
  uint16_t volt = readVCC();
  Serial.print("Voltage: ");
  Serial.println(volt, DEC);
#endif
}

// ------------------------------- loop ------------------------------

void loop () {

  // process state machines
  timerState = handleButton(timerState);
  timerState = handleTimerState(timerState);
  buzzerState = handleBuzzerState(buzzerState);

  delay(5);
}

//----------------------- helper function -----------------------------

uint8_t handleTimerState(uint8_t state) {
  bool newVal;
  int8_t rotaryDelta;
  int16_t tempSensor;
  uint32_t curTime = millis();
  DateTime dtShow;
  static bool dot = true, show = true;

  // handle rotary encoder
  newVal = false;
  rotaryDelta = 0;
  RotaryEncoder::Direction dir = rotary->getDirection();
  if (dir == RotaryEncoder::Direction::COUNTERCLOCKWISE) rotaryDelta = -1;
  if (dir == RotaryEncoder::Direction::CLOCKWISE) rotaryDelta = 1;

  switch (state) {
    case STATE_INIT:
      return STATE_REQTEMP;

    case STATE_REQTEMP:
      ow.startConversion();
      lastTempReqTime = curTime;
      dot = true;
      show = true;
      return STATE_REQTEMPWAIT;
      break;

    case STATE_REQTEMPWAIT:
      // check for conversion result
      if (curTime - lastTempReqTime > TEMP_REQDELAY) {
        // read and round to one decimal
        tempSensor = ow.readTemperature();
        if (tempSensor != TEMP_ERROR) {
          temp = tempSensor;
          return STATE_SHOWTEMP;
        }
        else return STATE_REQTEMP;
      }
      break;

    case STATE_SHOWTEMP:
#ifdef DEBUGSERIAL
      Serial.print("Temperature: ");
      Serial.println(temp, DEC);
#endif
      showDisplay(timerMode, 0, 0, temp, 0b1111, false);
      lastTempTime = curTime;
      return STATE_WAITTEMP;

    case STATE_WAITTEMP:
      if (curTime - lastTempTime > TEMP_DELAY) return STATE_REQTEMP;
      break;

    case STATE_SELHOUR:
      // grab new value
      if (rotaryDelta == 1) {
        if (timerHours == 99 && timerMinutes == 0) {
          timerMinutes = 59;
          newVal = true;
        }
        if (timerHours < 99) {
          timerHours++;
          newVal = true;
        }
      }
      if (rotaryDelta == -1 && timerHours) {
        timerHours--;
        newVal = true;
      }
      if (newVal) {
        triggerBuzzer(50, 1);
        show = true;
      }
      // flash minutes
      if (curTime - lastFlashTime > FLASH1_DELAY || newVal) {
        lastFlashTime = curTime;
        showDisplay(timerMode, timerHours, timerMinutes, 0, show ? 0b1111 : 0b0011, dot);
        show = !show;
      }
      if (timerMinutes == 99 && timerSeconds == 59) return STATE_SELMIN;
      break;

    case STATE_SELMIN:
      // grab new value
      if (rotaryDelta == 1) {
        if (timerMinutes == 59 && timerSeconds == 0) {
          timerSeconds = 59;
          newVal = true;
        }
        if (timerMinutes < 59) {
          timerMinutes++;
          newVal = true;
        }
      }
      if (rotaryDelta == -1 && timerMinutes) {
        timerMinutes--;
        newVal = true;
      }
      if (newVal) {
        triggerBuzzer(50, 1);
        show = true;
      }
      // flash selection
      if (curTime - lastFlashTime > FLASH1_DELAY || newVal) {
        lastFlashTime = curTime;
        if (timerMode == TIMERMODE_MINUTES) {
          showDisplay(timerMode, timerMinutes, timerSeconds, 0, show ? 0b1111 : 0b0011, dot);
          if (timerSeconds == 59) return STATE_SELSEC;
        }
        else
          showDisplay(timerMode, timerHours, timerMinutes, 0, show ? 0b1111 : 0b1100, dot);
        show = !show;
      }
      break;

    case STATE_SELSEC:
      // grab new value
      if (rotaryDelta == 1 && timerSeconds < 59) {
        timerSeconds++;
        newVal = true;
      }
      if (rotaryDelta == -1 && timerSeconds) {
        timerSeconds--;
        newVal = true;
      }
      if (newVal) {
        triggerBuzzer(50, 1);
        show = true;
      }
      // flash minutes
      if (curTime - lastFlashTime > FLASH1_DELAY || newVal) {
        lastFlashTime = curTime;
        showDisplay(timerMode, timerMinutes, timerSeconds, 0, show ? 0b1111 : 0b1100, dot);
        show = !show;
      }
      break;

    case STATE_INITOSC:
      buzzerCal = true;
      oscVal = OSCCAL;
      showDisplay (timerMode, oscVal, 0, 0, 0b0111, false);
      return STATE_SELOSC;

    case STATE_SELOSC:
      // grab new value
      if (rotaryDelta) {
        if (rotaryDelta == -1 && oscVal) oscVal--;
        if (rotaryDelta == 1 && oscVal < 255) oscVal++;
        OSCCAL = oscVal;
        showDisplay (timerMode, oscVal, 0, 0, 0b0111, false);
      }
      break;

    case STATE_RUNTIMER:
      // update every half second
      if (curTime > lastTimer) {
        lastTimer += TIMER_TICK;
#ifdef DEBUGSERIAL
        if (dot) {
          char timer[9];
          timer[0] = '0' + dt.hour() / 10;
          timer[1] = '0' + dt.hour() % 10;
          timer[2] = ':';
          timer[3] = '0' + dt.minute() / 10;
          timer[4] = '0' + dt.minute() % 10;
          timer[5] = ':';
          timer[6] = '0' + dt.second() / 10;
          timer[7] = '0' + dt.second() % 10;
          timer[8] = 0;
          Serial.print("Timer: ");
          Serial.println(timer);
        }
#endif
        // switch back to minutes:seconds when timer < 1h
        if (dt.hour() == 0) timerMode = TIMERMODE_MINUTES;

        if (timerMode == TIMERMODE_MINUTES) {
          // show minutes:seconds
          showDisplay(timerMode, dt.minute(), dt.second(), 0, 0b1111, dot);
          if (!dt.minute() && !dt.second()) {
            beepCount = BEEP_COUNT;
            lastFlashTime = curTime;
            return STATE_TIMEREND;
          }
        }
        else {
          // show hours:minutes + 1 minute
          dtShow = dt + (TimeSpan)59;
          showDisplay(timerMode, dtShow.hour(), dtShow.minute(), 0, 0b1111, dot);
          if (!dt.hour() && !dt.minute() && !dt.second()) {
            beepCount = BEEP_COUNT;
            lastFlashTime = curTime;
            return STATE_TIMEREND;
          }
        }
        if (dot) {
          // trigger minute beeps
          if (dt.hour() == 0 && dt.minute() <= 5 && dt.second() == 0) triggerBuzzer(100, dt.minute());
          // trigger seconds beeps
          if (dt.hour() == 0 && dt.minute() == 0 && dt.second() && dt.second() <= 10) triggerBuzzer(100, 1);
        }
        else
          dt = dt - (TimeSpan)1;
        dot = !dot;
      }
      break;

    case STATE_TIMEREND:
      if (curTime - lastFlashTime > FLASH2_DELAY) {
        lastFlashTime = curTime;
        showDisplay(timerMode, 0, 0, 0, show ? 0b1111 : 0, true);
        show = !show;
        triggerBuzzer(100, 1);

        // exit after number of beeps
        if (--beepCount == 0) {
          timerMode = TIMERMODE_TEMP;
          return STATE_REQTEMP;
        }
      }
      break;
  }
  return state;
}

uint8_t handleButton(uint8_t state) {

  bool button, buttonPressed;
  uint32_t curTime = millis();
  static bool stableState = false;
  static uint8_t confidenceCounter = 0;
  static uint8_t stableThreshold = 10;
  static uint32_t calmodeTime;

  // enter calibration mode
  if (calStart) {
    calStart = false;
    calmodeTime = curTime;
    return STATE_INITOSC;
  }
  // delay next button detection
  if (curTime - calmodeTime < CALMODE_DELAY) return state;

  // read low-active button state
  button = (PINA & (1 << BUTTON_PIN)) ? false : true;

  // debounce
  buttonPressed = false;
  if (button == stableState) confidenceCounter = 0;
  else {
    confidenceCounter++;
    if (confidenceCounter >= stableThreshold) {
      stableState = button;
      if (stableState == true) buttonPressed = true;
    }
  }

  if (buttonPressed) {
    switch (state) {
      case STATE_REQTEMP:
      case STATE_REQTEMPWAIT:
      case STATE_SHOWTEMP:
      case STATE_WAITTEMP:
        triggerBuzzer(50, 1);
        timerHours = 0;
        timerMinutes = 0;
        timerSeconds = 0;
        timerMode = TIMERMODE_MINUTES;
        return STATE_SELMIN;

      case STATE_SELHOUR:
        triggerBuzzer(50, 1);
        return STATE_SELMIN;
  
      case STATE_SELMIN:
        triggerBuzzer(50, 1);
        if (timerMode == TIMERMODE_MINUTES)
          return STATE_SELSEC;
        if (timerHours || timerMinutes) {
          // set timer start condition
          dt = DateTime(2026, 1, 1, timerHours, timerMinutes);
          lastTimer = curTime + TIMER_TICK;
          return STATE_RUNTIMER;
        }
        timerMode = TIMERMODE_TEMP;
        return STATE_REQTEMP;

      case STATE_SELSEC:
        triggerBuzzer(50, 1);
        if (timerMinutes || timerSeconds) {
          // set timer start condition
          dt = DateTime(2026, 1, 1, 0, timerMinutes, timerSeconds);
          lastTimer = curTime + TIMER_TICK;
          return STATE_RUNTIMER;
        }
        // switch mode to hours:minutes
        timerMode = TIMERMODE_HOURS;
        return STATE_SELHOUR;

      case STATE_SELOSC:
        buzzerCal = false;
        EEPROM.write(E2END, oscVal);
        timerMode = TIMERMODE_TEMP;
        return STATE_REQTEMP;

      case STATE_RUNTIMER:
        triggerBuzzer(50, 1);
        timerHours = 0;
        timerMinutes = 0;
        timerSeconds = 0;
        timerMode = TIMERMODE_TEMP;
        return STATE_REQTEMP;

      case STATE_TIMEREND:
        delay(100);
        timerMode = TIMERMODE_TEMP;
        return STATE_REQTEMP;
    }
  }
  return state;
}

uint8_t handleBuzzerState(uint8_t state) {

  uint32_t curTime = millis();
  static uint32_t buzzerTime;

  switch (state) {
    case BUZZER_IDLE:
      if (buzzer) return BUZZER_START;
      if (buzzerCal) return BUZZER_CALSTART;
      break;

    case BUZZER_START:
      // Setup buzzer
      buzzerTime = curTime;
      DDRA |= 1 << BUZZER_PIN;
      return BUZZER_ON;

    case BUZZER_ON:
      if (curTime - buzzerTime > buzzerDuration) {
        DDRA &= ~(1 << BUZZER_PIN);
        buzzerTime = curTime;
        buzzerCount--;
        return BUZZER_WAIT;
      }
      break;

    case BUZZER_WAIT:
      if (buzzerCount == 0) {
        buzzer = false;
        return BUZZER_IDLE;
      }
      if (curTime - buzzerTime > BUZZER_DELAY) return BUZZER_START;
      break;

    case BUZZER_CALSTART:
      DDRA |= 1 << BUZZER_PIN;
      return BUZZER_CAL;

    case BUZZER_CAL:
      if (buzzerCal == false) {
        DDRA &= ~(1 << BUZZER_PIN);
        return BUZZER_IDLE;
      }
      break;
  }
  return state;
}

void showDisplay(int8_t mode, uint8_t val1, uint8_t val2, int16_t temp, uint8_t digits, bool dot) {
  char disp[DISPLAY_DIGITS + 1];
  uint8_t i;
  uint16_t temp2;

  for (i = 0; i < DISPLAY_DIGITS; i++) disp[i] = ' ';

  // handle different show modes
  switch (mode) {
    case TIMERMODE_TEMP:
      if (temp < -990 || temp > 9999) {
        // temp reading error
        disp[0] = '-';
        disp[1] = '-' | DOT;
        disp[2] = '-';
        disp[3] = 'C';
        break;
      }
      temp2 = abs(temp);
      temp2 += 5;
      if (temp2 >= 1000) disp[0] = '0' + temp2 / 1000;
      if (temp < 0) disp[0] = '-';
      disp[1] = ('0' + ((temp2 / 100) % 10)) | DOT;
      disp[2] = '0' + (temp2 / 10) % 10;
      disp[3] = 'C';
      break;

    case TIMERMODE_MINUTES:
    case TIMERMODE_HOURS:
      disp[0] = (digits & 0b1000) ? '0' + val1 / 10 : ' ';
      disp[1] = (digits & 0b0100) ? (('0' + val1 % 10) | (dot ? DOT : 0)) : ' ';
      disp[2] = (digits & 0b0010) ? '0' + val2 / 10 : ' ';
      disp[3] = (digits & 0b0001) ? '0' + val2 % 10 : ' ';
      disp[3] |= (mode == TIMERMODE_HOURS ? DOT : 0);
      break;

    case TIMERMODE_CAL:
      disp[1] = '0' + val1 / 100;
      disp[2] = '0' + val1 / 10 % 10;
      disp[3] = '0' + val1 % 10;
      break;
  }
  disp[DISPLAY_DIGITS] = 0;
  alpha.print(disp);
}

void setupTimer1() {
  // create 1000 Hz by Timer 1 (CTC-mode), toggle output on OC1B
  TCCR1A = (1 << COM1B0);
  TCCR1B = (1 << WGM12) | (1 << CS10);
  OCR1A = 499;
  OCR1B = 499;
  // disable output OC1B
  DDRA &= ~(1 << BUZZER_PIN);
}

void triggerBuzzer(uint16_t duration, uint8_t count) {
  // setup buzzer cycle
  if (!buzzer && count) {
    buzzerDuration = duration;
    buzzerCount = count;
    buzzer = true;
  }
}

uint16_t readVCC(void) {
  uint8_t i;
  uint16_t adcSum = 0;
  
  ADMUX =  _BV(MUX5) | _BV(MUX0);
  ADCSRA = (1 << ADPS2) | (1 << ADPS1);
  delay(2);
  ADCSRA |= (1 << ADEN);
  delay(2);
  ADCSRA |= (1 << ADSC);
  while (ADCSRA & (1 << ADSC));

  for (i = 0; i < 16; i++) {
    ADCSRA |= (1 << ADSC);
    while (ADCSRA & (1 << ADSC));
    adcSum += ADC;
  }
  ADCSRA &= ~(1 << ADEN);
  if (adcSum == 0) return 0;
  
  // calculate Vcc (in mV); 1125300 = 1.1 * 1023 * 1000
  return (uint16_t)(1125300L / (adcSum / 16));
}

//-------------------------------- ISR rotary ----------------------------------

ISR(PCINT1_vect) {
  uint8_t pin = PINB;
  uint8_t a = (pin >> ROTARY_A) & 1;
  uint8_t b = (pin >> ROTARY_B) & 1;

  // handle rotary encoder changes
  rotary->tick(a, b);
}

// ------------------------------- End -----------------------------------------
