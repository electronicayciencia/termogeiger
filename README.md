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

* **Thermal Sampling:** Reads object temperature (register `0x07`) every **100 ms**. Ambient temperature is ignored so readings below 20 °C drop below normal background counts.
* **Optical 1/r² Falloff:** Uses linear piecewise interpolation because the MLX90614's 90° field of view naturally decreases measured temperature with the square of the distance, mimicking a point radiation source.
* **Continuous Poisson Simulation:** A hardware ISR timer (`ESP_TIMER_ISR`) runs a non-blocking state machine every **200 µs** (300,000 rolls/min) using a fast `xorshift32` PRNG (seeded via hardware `esp_random()`) and triggers a click when a 16-bit roll falls below the current temperature threshold (*aperture*).
* **Paralyzable GM Tube Dead Time:** After the **400 µs** piezo pulse, enters a **200 µs** paralyzable recovery window (600 µs total cycle) where new threshold hits silently re-ionize the tube and extend blindness, causing real count rates to choke under extreme heat.
* **Biphasic Piezo Snap:** Drives `GPIO 5` and `GPIO 6` in anti-phase (`200 µs + 200 µs = 400 µs` at 2.5 kHz, **6.6 Vpp**, resting `LOW`) for a crisp mechanical click.
* **LED Pulse Stretcher:** Tick-based counter inside the 200 µs ISR keeps `GPIO 8` lit for **20 ms** (100 ticks) per event so brief clicks remain visible to the human eye.

## Calibration Table (LUT)

Simulates heat as ionizing radiation using linear interpolation between points (anchored at **20 °C = 30 CPM**):

| Object Temp | Target Rate | Simulated Hazard Level |
| :--- | :--- | :--- |
| **0 °C** | 2 CPM | Cold / shielded environment |
| **20 °C** | 30 CPM | Normal background radiation |
| **30 °C** | 150 CPM | Mild warmth |
| **37 °C** | 600 CPM | Body heat (moderate clicking) |
| **44 °C** | 2,200 CPM | Close contact warmth (brisk clicking) |
| **50 °C** | 5,500 CPM | Warm / hot object (elevated warning) |
| **60 °C** | 25,000 CPM | Hot surface (high warning) |
| **68 °C** | 75,000 CPM | Very hot (peak continuous screech) |
| **75 °C** | 165,000 CPM | Critical heat (tube saturation onset) |
| **82 °C** | 285,000 CPM | Extreme heat (GM tube paralysis) |

## Build & Flash

```bash
cd firmware-esp32
idf.py set-target esp32c3
idf.py build flash monitor
```

### Serial Debug Output

Every **1 second**, the firmware logs the theoretical target CPM alongside the actual measured CPM over a **10-second sliding window** (`Win` pulses in window, `Total` cumulative pulses).
