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

idioma del código, comentarios y logs: inglés

Resultados calibración:
I (1071)   cal: Target_CPM | Win(s)| Pulses | Meas_CPM | Meas_CPS
I (61081)  cal:       10.0 |    60 |     13 |     13.0 |     0.22
I (121091) cal:       30.0 |    60 |     35 |     35.0 |     0.58
I (151101) cal:      100.0 |    30 |     58 |    116.0 |     1.93
I (181111) cal:      500.0 |    30 |    248 |    496.0 |     8.27
I (196121) cal:     2000.0 |    15 |    497 |   1988.0 |    33.13
I (206131) cal:    10000.0 |    10 |   1532 |   9192.0 |   153.20
I (216141) cal:    25000.0 |    10 |   3448 |  20688.0 |   344.80
I (226151) cal:    50000.0 |    10 |   5844 |  35064.0 |   584.40
I (236161) cal:    75000.0 |    10 |   7018 |  42108.0 |   701.80
I (246171) cal:   100000.0 |    10 |   7414 |  44484.0 |   741.40
I (256181) cal:   125000.0 |    10 |   7163 |  42978.0 |   716.30
I (266191) cal:   150000.0 |    10 |   6239 |  37434.0 |   623.90
I (276201) cal:   200000.0 |    10 |   3662 |  21972.0 |   366.20
I (286211) cal:   250000.0 |    10 |   1115 |   6690.0 |   111.50
I (296221) cal:   290000.0 |    10 |     54 |    324.0 |     5.40


temperatura ambiente frío: baja radiación de fondo
temperatura ambiente cálida: radiación de fondo media-alta
temperatura corporal: cristal toriado de baja actividad o uranium glassware
taza de te (60º) media actividad
ebullición (100C) alta actividad
180C comienza parálisis
380 (máximo del sensor) parálisis completa.



