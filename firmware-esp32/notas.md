esp-idf 6.1.1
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
haz una simulación continua usando temporizadores hardware de microsegundos (esp_timer)
lanza un dado aleatorio de 16 bits por hardware a ritmo fijo cada 200us (300.000 tiradas/min) y dispara un clic si cae por debajo del umbral («apertura») calculado para la temperatura actual (sin sesgos)
ignora nuevas tiradas mientras dura el pulso del piezo (400us) + el tiempo muerto del tubo GM (200us)
no tengas en cuenta la temperatura ambiente.
toma como referencia 20ºC = 30CPM.
si la temp es inferior que salgan menos cuentas (hasta 2 CPM a 0ºC).

No apliques ley exponencial a la temperatura. MLX90614, óptica de 90º: la medida desciende con el cuadrado de la distancia, tal como lo haría una fuente radiactiva.

para depuración, imprime cada 1s por USB el CPM teórico frente al CPM estimado en una ventana deslizante de 10s (mostrando pulsos de la ventana y pulsos totales).

aplica push-pull diferencial directo al piezo (200us + 200us = 400us a 2.5kHz en oposición de fase = 6.6Vpp, reposo en LOW)

el led debe permanecer encendido 20ms por flash (estirador de pulso no bloqueante) para que sea visible por el ojo humano

incluye tabla de calibración (LUT) con interpolación lineal por tramos simulando que el calor es radiación:
- 0ºC -> 2 CPM (frío / blindado)
- 20ºC -> 30 CPM (fondo ambiente)
- 26ºC -> 120 CPM (tibio)
- 34ºC -> 800 CPM (calor corporal / intensidad media)
- 42ºC -> 2500 CPM (umbral del dolor / alerta alta)
- 50ºC -> 9000 CPM (muy caliente / peligro severo)
- 60ºC -> 24000 CPM (quemadura / nivel crítico)

idioma del código, comentarios y logs: inglés
