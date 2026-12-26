# Termogeiger

Infrared thermal radiation simulator that behaves and sounds like a real Geiger-Müller counter, built on an **ESP32-C3 Super Mini** with **ESP-IDF 6.1.1**.

Based on the *Electrónica y Ciencia* post [Un contador radiactivo de mentira](https://www.electronicayciencia.com/2019/07/un-contador-radiactivo-de-mentira.html).

## Repository Structure

* **`firmware-esp32/`**: Main ESP32-C3 Super Mini firmware using a non-contact IR temperature sensor and a passive piezo disc (ESP-IDF 6.1.1).
* **`firmware-pic/`**: Original legacy PIC12F683 implementation (NTC thermistor, inductive buzzer, and analog/LCD counter support).

## Hardware & Pinout

Designed for direct pin-header connection without external resistors or voltage regulators:

* **MCU:** ESP32-C3 Super Mini (console output via built-in USB Serial/JTAG)
* **IR Sensor:** GY-906 / MLX90614 (`BAA` 3.3V version, 90° FOV, I2C address `0x5A` at 100 kHz) connected to 4 consecutive pins:
  * `GPIO 0`: VCC (digital `HIGH`, 150 ms startup delay before I2C init)
  * `GPIO 1`: GND (digital `LOW`)
  * `GPIO 2`: SCL
  * `GPIO 3`: SDA
* **Audio:** Passive piezo disc connected to 2 consecutive pins:
  * `GPIO 5` & `GPIO 6`: Differential push-pull drive
* **Visual:** Onboard blue LED (`GPIO 8`, active `LOW`)

## How It Works

* **Absolute Thermal Sampling:** Reads object temperature (`0x07`, `T_obj`) every **100 ms**. Ambient temperature (`0x06`) is read only for serial logs, keeping readings immune to sensor housing self-heating.
* **Optical 1/r² Falloff:** Pairs the MLX90614's 90° field of view with a progressive temperature curve. Click rates ramp up naturally as the sensor approaches a warm source.
* **Poisson Event Engine:** A **200 µs** hardware ISR (`ESP_TIMER_ISR`, 300,000 rolls/min) draws a 16-bit number from a `xorshift32` PRNG and fires a pulse when the roll falls below the active threshold (*aperture*).
* **Paralyzable Dead Time (400 µs):** Each pulse starts a 2-tick (**400 µs**) blind window that resets on any incoming hit. Output peaks at **~44,444 CPM** (~741 clicks/sec at 100 °C) before choking toward zero at extreme temperatures.
* **Biphasic Piezo Drive:** Toggles `GPIO 5` and `GPIO 6` in anti-phase (`200 µs + 200 µs = 400 µs` at 2.5 kHz, **6.6 Vpp**, resting `LOW`) for a crisp mechanical snap.
* **LED Pulse Stretcher:** Holds `GPIO 8` active for **20 ms** (100 ISR ticks) per trigger so individual flashes remain visible.

## Calibration Table (LUT)

Maps absolute object temperature (`T_obj`) to ionizing radiation count rates using piecewise linear interpolation (anchored at **20 °C = 30 CPM**). Real measured output reflects the 400 µs paralyzable dead-time curve:

| Object Temp (`T_obj`) | Target Rate | Real Output (w/ Dead Time) | Simulated Hazard Level |
| :--- | :--- | :--- | :--- |
| **-5.0 °C** | 8 CPM | ~8 CPM | Freezing / ice (minimal background) |
| **12.0 °C** | 18 CPM | ~18 CPM | Cold room (low natural background) |
| **20.0 °C** | 30 CPM | ~30 CPM | Normal room temp (reference baseline) |
| **28.0 °C** | 65 CPM | ~65 CPM | Warm room (medium-high background) |
| **36.0 °C** | 400 CPM | ~399 CPM (~6.6/s) | Body temp (uranium glassware / thoriated lens) |
| **48.0 °C** | 1,200 CPM | ~1,190 CPM (~20/s) | Warm object (brisk clicking) |
| **60.0 °C** | 3,000 CPM | ~2,940 CPM (~49/s) | Hot beverage (medium activity) |
| **80.0 °C** | 15,000 CPM | ~13,538 CPM (~226/s) | Very hot (brisk high activity) |
| **90.0 °C** | 45,000 CPM | ~32,513 CPM (~542/s) | Near boiling (intense crackle) |
| **100.0 °C** | 100,000 CPM | ~44,450 CPM (~741/s) | Boiling point (**PEAK** acoustic rate) |
| **180.0 °C** | 160,000 CPM | ~34,800 CPM (~580/s) | High heat (paralysis onset / dropping rate) |
| **260.0 °C** | 240,000 CPM | ~9,600 CPM (~160/s) | Severe heat (heavy saturation / sputtering) |
| **380.0 °C** | 295,000 CPM | ~80 CPM (~1.3/s) | MLX90614 max ceiling (complete GM tube paralysis) |

## Build & Flash

```bash
cd firmware-esp32
idf.py set-target esp32c3
idf.py build flash monitor
```

### Serial Debug Output

Every **1 second**, the firmware logs the object temperature (`Obj`), ambient temperature (`Amb`), theoretical target CPM (`Theo`), and actual measured CPM (`Meas`) over a **10-second sliding window**.
