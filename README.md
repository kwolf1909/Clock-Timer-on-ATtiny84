## Introduction
This is a timer using a 14-seg I2C-based display (Adafruit), a rotary encoder, a buzzer, and a DS18B20 temp-sensor.<br>
The MCU used is an ATtiny84 @ 1 Mhz.<br>
The timer is setup using the rotary encoder with push button. If timer is not running, the temperature is displayed.<br>
Two modes are available: minutes:seconds or hours:minutes. Pushing the button until the right dot appears, the hours:minutes is set.
During countdown, timer beeps indicate the remaining five minutes.<br>
The serial port writes temperature, voltage or timer value with 9600 Bit/s (8N1).
When button is pressed during power-on, the oscillator calibration mode is started. On the buzzer output pin, a 1 KHz signal is output, which can be calibrated with rotary encoder (internally setting the OSCCAL-value) using a scope or frequency counter. The selected value is stored in EEPROM and used during startup.<br>
Compiled with TinyCore (MCUDude) in Arduino IDE.
