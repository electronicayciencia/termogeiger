esp-idf 6.1.1 (con CONFIG_ESP_TIMER_SUPPORTS_ISR_DISPATCH_METHOD=y en sdkconfig.defaults)
esp32c3 super mini
consola de salida por USB Serial/JTAG integrado

MLX90614 (versión BAA de 3.3V, dirección I2C 0x5A, bus a 100kHz) conectado a pines consecutivos de la placa:
- GPIO 0: VCC (salida digital HIGH)
- GPIO 1: GND (salida digital LOW)
- GPIO 2: SCL
- GPIO 3: SDA
(esperar 150ms tras alimentar el sensor antes de iniciar I2C)

el led integrado (GPIO 8, activo a nivel LOW) que se ilumine cuando haya clicks
piezo pasivo también conectado a pines consecutivos de la placa (GPIO 5, GPIO 6)

inspirado en https://www.electronicayciencia.com/2019/07/un-contador-radiactivo-de-mentira.html
muestrea la temperatura del objeto (registro 0x07) cada 100ms
simulación continua mediante interrupción hardware directa (ESP_TIMER_ISR) cada 200us (300.000 tiradas/min)
generador aleatorio rápido xorshift32 en la ISR (sembrado al arrancar con esp_random() por hardware) y disparo si cae por debajo del umbral («apertura») calculado para la temperatura actual
máquina de estados no bloqueante de 4 pasos (sin retardos activos):
- 2 ticks (400us) de pulso push-pull diferencial en el piezo (200us + 200us a 2.5kHz en oposición de fase = 6.6Vpp, reposo en LOW)
- 1 tick (200us) de tiempo muerto paralizable: si vuelve a saltar el umbral durante la recuperación, no suena clic pero reinicia la ceguera del tubo (ahogando el conteo real a temperaturas extremas)
no tengas en cuenta la temperatura ambiente.
toma como referencia 20ºC = 30CPM.
si la temp es inferior que salgan menos cuentas (hasta 2 CPM a 0ºC).

No apliques ley exponencial a la temperatura. MLX90614, óptica de 90º: la medida desciende con el cuadrado de la distancia, tal como lo haría una fuente radiactiva.

para depuración, imprime cada 1s por USB el CPM teórico frente al CPM estimado en una ventana deslizante de 10s (mostrando pulsos de la ventana y pulsos totales).

el led debe permanecer encendido 20ms por flash mediante contador de 100 ticks dentro de la propia ISR (estirador de pulso no bloqueante) para que sea visible por el ojo humano

incluye tabla de calibración (LUT) con interpolación lineal por tramos simulando que el calor es radiación (con margen amplio para contacto corporal hasta 44ºC, chirrido continuo en torno a 52ºC y parálisis progresiva hasta 72ºC):
- 0ºC -> 2 CPM (frío / blindado)
- 20ºC -> 30 CPM (fondo ambiente)
- 30ºC -> 180 CPM (calidez leve)
- 37ºC -> 800 CPM (temperatura corporal normal)
- 44ºC -> 4500 CPM (contacto cercano con el cuerpo / crepiteo rápido)
- 52ºC -> 75000 CPM (intensidad alta / pico de chirrido continuo ~42k CPM medidos)
- 62ºC -> 165000 CPM (zona crítica / inicio de saturación y caída ~26k CPM medidos)
- 72ºC -> 285000 CPM (intensidad extrema / parálisis del tubo GM ~6.5k CPM medidos)

idioma del código, comentarios y logs: inglés
