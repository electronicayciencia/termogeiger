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

* **Differential Thermal Sampling:** Reads object (`0x07`) and ambient (`0x06`) temperatures every **100 ms** to compute ΔT = T_obj − T_amb. Ambient equilibrium stays anchored at **30 CPM**. A gentle negative slope down to `-6 °C` prevents false drops if your hand warms the sensor housing.
* **Optical 1/r² Falloff:** Combines the MLX90614's 90° field of view with a sensitive low-ΔT curve. Warm sources trigger sparse clicks from a distance and ramp up smoothly as range closes.
* **Poisson Event Engine:** A **200 µs** hardware ISR (`ESP_TIMER_ISR`, 300,000 rolls/min) draws a 16-bit number from a fast `xorshift32` PRNG. It fires a pulse whenever the roll falls below the active ΔT threshold (*aperture*).
* **Paralyzable Dead Time (400 µs):** Each click starts a 2-tick (**400 µs**) blind window. Any new hit during this window—even mid-pulse—silently resets the timer. As a result, real count rates peak around ~65,000 CPM and choke toward zero under extreme heat.
* **Biphasic Piezo Snap:** Drives `GPIO 5` and `GPIO 6` in anti-phase (`200 µs + 200 µs = 400 µs` at 2.5 kHz, **6.6 Vpp**, resting `LOW`). This produces a crisp mechanical click.
* **LED Pulse Stretcher:** Stretches each trigger on `GPIO 8` to **20 ms** (100 ISR ticks). Individual flashes remain clearly visible to the human eye.



## Calibration Table (LUT)

Simulates differential heat (ΔT = T_obj − T_amb) as ionizing radiation using piecewise linear interpolation (anchored at **0 °C = 30 CPM**):

| Delta T (ΔT) | Target Rate | Simulated Hazard Level |
| :--- | :--- | :--- |
| **-20.0 °C** | 3 CPM | Freezing / ice (minimal background) |
| **-6.0 °C** | 22 CPM | Mild negative delta (slight background drop) |
| **0.0 °C** | 30 CPM | Ambient equilibrium (normal background) |
| **+0.5 °C** | 120 CPM | Slight positive delta (early sparse clicks) |
| **+2.0 °C** | 350 CPM | Low delta (light clicking) |
| **+5.0 °C** | 900 CPM | Moderate delta (steady clicking) |
| **+13.0 °C** | 2,500 CPM | Body-contact range (brisk clicking) |
| **+25.0 °C** | 15,000 CPM | Elevated heat (intense crackle) |
| **+45.0 °C** | 110,000 CPM | High heat (peak continuous screech |
| **+70.0 °C** | 200,000 CPM | Severe heat (tube choking onset |
| **+155.0 °C** | 300,000 CPM | Extreme heat (near-total GM tube paralysis) |

## Build & Flash

```bash
cd firmware-esp32
idf.py set-target esp32c3
idf.py build flash monitor
```

### Serial Debug Output

Every **1 second**, the firmware logs the object temperature (`Obj`), ambient temperature (`Amb`), temperature differential (`dT`), theoretical target CPM (`Theo`), and actual measured CPM (`Meas`) over a **10-second sliding window**.
