## Introduction
This is a timer using a 7-seg I2C-based display, a rotary encoder, a buzzer, and a DS18B20 temp-sensor.<br>
The MCU used is an ATtiny84 @ 8 Mhz.<br>
The timer is setup using the rotary encoder with push button. If timer is not running, the temperature is displayed.<br>
During countdown, timer beeps indicate the remaining five minutes.<br>
When button is pressed during power-on, the oscillator calibration mode is started. On the buzzer output pin, a 1 KHz signal is output, which can be calibrated with rotary encoder (internally setting the OSCCAL-value) using a scope or frequency counter. The selected value is stored in EEPROM and used during startup.<br>
Compiled with TinyCore (MCUDude) in Arduino IDE.
