# AquaControl - Sistema IoT de Monitoreo de Nivel de Estanque

## 1. Datos del proyecto

|  |  | 
| ----- | ----- | 
| Integrantes | Leandro Reyes · Damian Portiño | 
| Sección | IoT | 
| Problema que resuelve | Los estanques pequeños o contenedores de agua sin monitoreo suelen rebalsarse o vaciarse sin aviso, obligando a revisar el nivel de forma manual y constante. AquaControl automatiza la medición y genera alertas locales y remotas en tiempo real. | 
| Qué hace el sistema | Mide la distancia al nivel del agua mediante un sensor ultrasónico, activa alertas visuales progresivas (LED indicador y tira RGB), guarda lecturas locales ante cortes de conexión y permite monitorear y controlar el sistema desde una aplicación Android vía Bluetooth. | 
| Placa | ESP32 DevKit V1 (ESP-WROOM-32) | 
| Sensores | Sensor ultrasónico HC-SR04 | 
| Actuadores | LED azul indicador (5 mm) y tira RGB SK6812 de 4 LEDs | 
| Enlace | Bluetooth Clásico (SPP / RFCOMM) | 
| Quién hizo qué | Leandro Reyes: Firmware ESP32, filtrado del sensor, LittleFS y protocolo JSON · \[Nombre 2\]: Aplicación Android, SQLite, reconexión automática e interfaz | 

## 2. Esquema de conexiones

El diagrama de conexión del prototipo se encuentra en `Wokwi+Esquema/Esquema.png`.

![Esquema de conexiones de AquaControl](Wokwi%2BEsquema/Esquema.png)

| Pin ESP32 | Componente | Observación | 
| ----- | ----- | ----- | 
| `VIN (5V)` | HC-SR04 (`VCC`) y Tira RGB SK6812 (`5V`) | Alimentación de 5 V tomada desde el bus USB/fuente del ESP32 | 
| `GND` | HC-SR04 (`GND`), Tira RGB (`GND`), LED azul (`-`) | Tierra común para todos los componentes | 
| `GPIO 5` | HC-SR04 (`TRIG`) | Conexión directa para disparo ultrasónico | 
| `GPIO 18` | HC-SR04 (`ECHO`) | Divisor de voltaje con resistencia de $1\text{ k}\Omega$ en serie y $2\text{ k}\Omega$ a `GND` para bajar la señal de 5 V a 3,3 V | 
| `GPIO 2` | LED azul (Ánodo `+`) | Resistencia limitadora de $220\ \Omega$ en serie | 
| `GPIO 4` | Tira RGB SK6812 (`DIN`) | Resistencia de $330\ \Omega$ en serie para protección de la línea de datos | 

## 3. Protocolo de comunicación

**Formato de trama:** JSON-Lines (un objeto JSON por línea terminado en `\n`).

**Largo máximo:** 256 bytes por trama.

**Qué pasa con una trama incompleta o corrupta:** Si supera 256 bytes se descarta hasta el próximo salto de línea y el ESP32 responde `ERR` con código `BUFFER_OVERFLOW`. Si pasan más de 2000 ms sin recibir `\n`, se limpia el buffer y responde `FRAME_TIMEOUT`. Si no inicia con `{` y termina con `}` responde `INVALID_FRAMING`, y si falla el parseo responde `CORRUPT_JSON`.

| Dirección | Comando / Trama | Parámetros | Rango válido | Respuesta | 
| ----- | ----- | ----- | ----- | ----- | 
| App -> ESP32 | `SET_LED` | `token`, `cmd`, `val`, `id` | `val`: `0` (apagado) o `1` (encendido) | `ACK` con `cmd`, `val`, `id`, `ts`, `uptime_ms` o `ERR` | 
| App -> ESP32 | `SET_AUTO` | `token`, `cmd`, `val`, `id` | `val`: `1` | `ACK` o `ERR` | 
| App -> ESP32 | `SET_UMBRAL` | `token`, `cmd`, `val`, `id` | `val`: entero de `2` a `12` (cm) | `ACK` o `ERR` | 
| App -> ESP32 | `SET_BRIGHTNESS` | `token`, `cmd`, `val`, `id` | `val`: entero de `0` a `255` | `ACK` o `ERR` | 
| App -> ESP32 | `SET_TIME` | `token`, `cmd`, `val`, `id` | `val`: epoch entre `1700000000` y `2100000000` | `ACK` o `ERR` | 
| App -> ESP32 | `PING` | `token`, `cmd`, `id` | Sin parámetros adicionales | `ACK` con `val: 1` | 
| App -> ESP32 | `SYNC_ACK` | `token`, `cmd`, `val`, `boot`, `seq`, `id` | `val: 1`, `boot` y `seq` coincidentes con el `HIST` enviado | `ACK` con `val: seq` o `ERR:SYNC_ACK_MISMATCH` | 
| ESP32 -> App | `DATA` | `dev`, `boot`, `seq`, `ts`, `uptime_ms`, `dist`, `umbral`, `umbral_led`, `alerta50`, `alerta80`, `led`, `rgb`, `modo`, `pend` | Enviada cada 300 ms mientras hay cliente BT | La app actualiza la UI (nivel, porcentaje, alertas) y guarda el registro en SQLite | 
| ESP32 -> App | `HIST` | `dev`, `boot`, `seq`, `ts`, `uptime_ms`, `dist`, `umbral`, `umbral_led`, `alerta50`, `alerta80`, `led`, `rgb`, `modo` (omite `pend`) | Registros guardados en LittleFS durante desconexión | La app inserta de forma idempotente en SQLite y responde `SYNC_ACK` | 

**Códigos de error:** `INVALID_FRAMING`, `CORRUPT_JSON`, `LOCKED`, `UNAUTHORIZED`, `MISSING_CMD`, `INVALID_TYPE`, `OUT_OF_RANGE`, `INVALID_SYNC_ACK`, `SYNC_ACK_MISMATCH`, `UNKNOWN_CMD`, `BUFFER_OVERFLOW`, `FRAME_TIMEOUT`.

## 4. Seguridad

| \# | Control | Cómo está aplicado (archivo/línea) | Cómo lo comprobaron | 
| ----- | ----- | ----- | ----- | 
| 1 | Autenticación por token en tiempo constante (*fail-closed*) | `AquaControl_ESP32.ino` (`tokenValido()` y `procesarMensaje()`) | Se enviaron comandos con token vacío y con token incorrecto por Serial/BT; el ESP32 rechazó todos con `ERR:UNAUTHORIZED` sin modificar actuadores. | 
| 2 | Bloqueo ante fuerza bruta | `AquaControl_ESP32.ino` (`MAX_AUTH_FAILS = 5`, `LOCKOUT_MS = 30000`) | Se enviaron 5 tramas seguidas con token inválido; al sexto intento (incluso con token correcto) el ESP32 respondió `ERR:LOCKED` durante 30 segundos. | 
| 3 | Validación estricta de entrada y deshabilitación de respaldos | `AquaControl_ESP32.ino` (`esEntero()`, límites de rango y `MAX_FRAME_LENGTH = 256`) y `AndroidManifest.xml` (`android:allowBackup="false"`) | Se probaron valores fuera de rango (`SET_UMBRAL` con `20`), tipos inválidos (texto en lugar de entero) y tramas > 256 bytes; todos fueron descartados con su código `ERR`. | 

**Qué quedaría expuesto sin estos controles:** Cualquier dispositivo cercano con Bluetooth clásico podría conectarse al perfil SPP del ESP32, encender o apagar los actuadores de forma manual, alterar los umbrales de alerta para ocultar un rebalse o saturar la memoria enviando tramas malformadas.

**Manejo de credenciales:** El token compartido y el nombre/PIN Bluetooth no se suben al repositorio. En el firmware se cargan desde `secrets.h` (ignorado en `.gitignore`), incluyendo `secrets.h.example` con valores ficticios. En la app Android el token se lee desde `local.properties` (ignorado en `.gitignore`) al compilar, incluyendo `local.properties.example` como plantilla.

**Alineación con ISO 27000:** Se aplicó el principio de denegación por defecto (*fail-closed* si el token no está configurado), reducción de superficie de ataque (solo se procesan comandos explícitamente permitidos con tipos y rangos validados), prevención de respaldo no autorizado de la base de datos local (`allowBackup="false"`) y separación de secretos fuera del control de versiones.

## 5. Datos personales

El sistema **no recolecta ni procesa datos personales**. Únicamente mide variables físicas del estanque (distancia en centímetros, porcentaje estimado de llenado y estado binario de alertas y actuadores).

| Dato | ¿Viaja por el enlace? | ¿Se guarda? ¿Dónde? | Cómo se protege | 
| ----- | ----- | ----- | ----- | 
| Lecturas de distancia y estado de alertas (`DATA` / `HIST`) | Sí (Bluetooth SPP) | Sí (LittleFS en ESP32 y SQLite en Android) | Datos puramente técnicos sin asociación a personas; acceso a SQLite restringido al almacenamiento privado de la app con `allowBackup="false"`. | 
| Token de autenticación | Sí (en comandos de control) | En memoria de compilación (`secrets.h` y `local.properties`, fuera de Git) | Validación en tiempo constante y bloqueo por intentos fallidos; credenciales excluidas del repositorio. | 

## 6. Reconexión y plan de contingencia

**Reconexión automática en la app:** Espera inicial de 1 s, crece exponencialmente ($\times 2$: 1 s, 2 s, 4 s, 8 s, 16 s) hasta un tope de 30 s. Reinicia el contador a 1 s apenas logra reconectar.

**Estados visibles en la pantalla:** Conectado, Reconectando (indicando intento y tiempo de espera), Desconectado y Sin datos recientes (cuando transcurre el tiempo límite sin recibir tramas `DATA`).

**Plan de contingencia:**

| Falla | Qué detecta el sistema y cómo | Qué hace | Cómo se recupera | 
| ----- | ----- | ----- | ----- | 
| Se pierde el enlace app–ESP32 | El ESP32 detecta `!SerialBT.hasClient()` y la app captura `IOException` al leer el socket | El ESP32 mantiene las alertas locales en modo autónomo y empieza a guardar lecturas `HIST` en LittleFS cada 3 s. La app muestra estado "Reconectando" | La app reconecta automáticamente con *backoff* exponencial, sincroniza la hora (`SET_TIME`) y descarga el historial pendiente | 
| El ESP32 se apaga o reinicia | Al arrancar incrementa `bootId` en `Preferences` (NVS) y revisa `/offline.jsonl` en LittleFS | Restaura los LEDs a apagado (estado seguro) y vuelve a modo automático con los umbrales por defecto | La app detecta el corte, reconecta al volver el ESP32 y recibe los registros pendientes sin duplicarlos gracias a la clave `dev_boot_seq` | 
| La app se cierra o se cae | El ESP32 detecta el cierre del cliente Bluetooth | El ESP32 sigue operando localmente y almacena las lecturas en LittleFS | Al abrir la app nuevamente, se reconecta al dispositivo emparejado y sincroniza los registros pendientes en SQLite | 
| Sensor entrega datos inválidos | `medirDistanciaCm()` descarta lecturas con `duracion == 0` o fuera de $[1{,}5,\ 14{,}0]\text{ cm}$ usando mediana de 5 muestras | Marca `objetoDetectado = false`, apaga las alertas automáticas (estado seguro) y fija `distanciaActualCm = ALTURA_ESTANQUE_CM` (`12.0 cm`) | En cuanto el sensor vuelve a entregar ecos válidos dentro de rango, reactiva el filtro EMA y las alertas | 
| Archivo temporal interrumpido en flash | En `setup()` detecta si falta `/offline.jsonl` pero existe `/rewrite.tmp` | Renombra `/rewrite.tmp` a `/offline.jsonl` para evitar pérdida del historial | Continúa operando y sincronizando con normalidad | 

**Estado seguro del actuador:** En caso de reinicio, fallo del sensor o ausencia de objeto en rango, el sistema pasa a modo automático con el LED azul y la tira RGB apagados, evitando falsas alarmas permanentes.

## 7. Almacenamiento temporal sin conexión

**En la app (SQLite):** La clase `AppDatabase.kt` guarda cada lectura `DATA` e `HIST` en la tabla de registros con una clave única idempotente compuesta por `${dev}_${boot}_${seq}` e inserción `CONFLICT_IGNORE`. Cuando llega un registro `HIST`, la app primero confirma que se escribió en SQLite y recién entonces envía `SYNC_ACK` con `boot` y `seq` al ESP32, evitando pérdidas y duplicados. Los datos se almacenan localmente en el dispositivo Android (no se envían a nube externa).

**En el ESP32 (flash):**

| Dato | Valor | 
| ----- | ----- | 
| Mecanismo | LittleFS (`/offline.jsonl` + compactación atómica con `/rewrite.tmp`) y `Preferences` (NVS) para `bootId` | 
| Tamaño de cada lectura | \~175 bytes (línea JSON) | 
| Espacio asignado | Partición LittleFS estándar de la placa (\~1,4 MB disponibles; uso acotado a \~26 KB máx.) | 
| Lecturas que caben | 100 registros activos (`MAX_RECORDS = 100`, equivalente a 5 minutos continuos guardando cada 3 s) | 
| Qué pasa cuando se llena | Se descarta el registro pendiente más antiguo (cola FIFO) y se incrementa el contador `registrosPerdidos` | 
| Cómo se protege la flash del desgaste | Se guarda solo cuando no hay conexión BT, con intervalo de 3000 ms, y la compactación del archivo solo se ejecuta al alcanzar 150 líneas (`MAX_FILE_LINES = 150`) | 
| Cómo se vacía al reconectar | El ESP32 envía un registro `HIST` a la vez y espera `SYNC_ACK` validado por `boot` y `seq` (reintento cada 4 s); al confirmarse todos, elimina `/offline.jsonl` | 

## 8. Consumo de energía

**Alimentación del prototipo:** Powerbank USB de 5000 mAh a 5 V (en pruebas de escritorio también funciona conectado por USB).

| Componente | Estado | Corriente (mA) | Fuente del dato | % del tiempo en ese estado | Corriente promedio (mA) | 
| ----- | ----- | ----- | ----- | ----- | ----- | 
| ESP32 (CPU a 80 MHz) | Activo con Bluetooth Clásico TX/RX | 120 | Datasheet ESP32-WROOM-32, Sección 5.2 | 25% | 30,0 | 
| ESP32 (CPU a 80 MHz) | Activo en espera (BT conectado/idle) | 60 | Datasheet ESP32-WROOM-32, Sección 5.2 | 75% | 45,0 | 
| Sensor HC-SR04 | Midiendo (pulsos ultrasónicos cada 120–600 ms) | 15 | Datasheet HC-SR04 (ElecFreaks) | 100% | 15,0 | 
| Tira RGB SK6812 (4 LEDs, brillo 90/255) | Parpadeo rojo en alerta crítica | 28 | Datasheet SK6812 (20 mA/canal $\times$ 4 LEDs $\times$ 90/255) | 15% | 4,2 | 
| LED azul (GPIO 2 + $220\ \Omega$) | Encendido en alerta 50% | 8 | Ley de Ohm: $(3{,}3\text{ V} - 1{,}5\text{ V}) / 220\ \Omega$ | 30% | 2,4 | 
| **Total** |  |  |  |  | **96,6 mA** | 

$$
\text{Autonomía estimada} = \frac{5000\text{ mAh} \times 0{,}8}{96{,}6\text{ mA}} \approx \mathbf{41{,}4\text{ horas}}
$$

**Consumo de la app en el móvil:** La app mantiene un socket Bluetooth clásico abierto en un hilo de fondo mientras está activa y actualiza la interfaz cada 300 ms. Para reducir el consumo cuando no hay señal, implementa reconexión con *backoff* exponencial hasta 30 s en lugar de sondeos constantes, y no realiza escaneo activo de dispositivos (`BLUETOOTH_SCAN` innecesario).

**Decisiones para ahorrar energía:** En el ESP32 se redujo la frecuencia del CPU a 80 MHz (`setCpuFrequencyMhz(80)`), se adaptó el intervalo de muestreo del sensor (120 ms conectado vs. 600 ms desconectado) y se limitó el brillo por defecto de la tira RGB a `90/255` (\~35%).

## 9. Compatibilidad

|  |  | 
| ----- | ----- | 
| `minSdk` | 26 (Android 8.0) — configurado en `app/build.gradle.kts`; cubre la gran mayoría de dispositivos activos y soporta las APIs necesarias de Bluetooth clásico y SQLite | 
| `targetSdk` | 34 (Android 14) | 
| Arquitecturas / ABIs | `arm64-v8a`, `armeabi-v7a`, `x86_64` | 

| Dispositivo | Android | Arquitectura | Resultado | 
| ----- | ----- | ----- | ----- | 
| Samsung Galaxy Tab A9 | Android 14 (One UI 6) | `arm64-v8a` | Funciona correctamente (conexión BT, alertas e historial) | 
| Samsung Galaxy A36 5G | Android 15 (One UI 7) | `arm64-v8a` | Funciona correctamente (conexión BT, alertas e historial) | 

## 10. Cómo compilar y ejecutar

**Firmware:**

1. Abrir `AquaControl_ESP32/AquaControl_ESP32.ino` en Arduino IDE 2.3.x.

2. Seleccionar la placa **ESP32 Dev Module** (paquete `esp32` de Espressif 2.0.x o 3.0.x).

3. Instalar las librerías **ArduinoJson** (v7.x) y **Adafruit NeoPixel** (v1.12.x).

4. Copiar `secrets.h.example` como `secrets.h` y definir `AQUACONTROL_AUTH_TOKEN` con una clave privada.

5. Compilar y subir al ESP32; verificar en Monitor Serie (`115200` baudios) que imprima `FS=OK`.

**App:**

1. Abrir la carpeta `AquaControl_Android_ES3_Final` en Android Studio (Ladybug / Jellyfish o superior).

2. Dejar que Android Studio genere `local.properties` y agregar al final la línea `AQUACONTROL_AUTH_TOKEN=` con el mismo token configurado en el ESP32.

3. Compilar desde **Build > Build Bundle(s) / APK(s) > Build APK(s)** (el instalable queda en `app/build/outputs/apk/debug/app-debug.apk` y también se adjunta en la sección Releases del repositorio).

**Orden de arranque para la demostración:**

1. Alimentar el ESP32 y verificar el barrido inicial azul de los 4 LEDs RGB.

2. Emparejar el teléfono con `AquaControl-Estanque` desde los ajustes Bluetooth de Android.

3. Abrir la app AquaControl, otorgar los permisos solicitados y presionar **Conectar**.

4. Variar la distancia frente al HC-SR04 entre 2 cm y 14 cm para comprobar alertas, envío de comandos y sincronización offline.

## 11. Qué no funcionó y qué mejoraríamos

* **Persistencia de umbrales y brillo en el ESP32:** Actualmente `umbralRgbCm`, `umbralLedCm` y `brilloRgb` viven en RAM y vuelven a los valores por defecto al reiniciar el ESP32. Se mejoraría guardándolos en `Preferences` (NVS) al recibir `SET_UMBRAL` o `SET_BRIGHTNESS`.

* **Arquitectura de la app ante rotación de pantalla:** La lógica Bluetooth reside en `MainActivity`, por lo que rotar el teléfono recrea la actividad y fuerza una reconexión. Se mejoraría moviendo la gestión del socket a un `ViewModel` o `Service`.

* **Token en `BuildConfig`:** Aunque el token está fuera de Git, inyectarlo en `BuildConfig` lo deja visible al descompilar el APK. En una versión productiva se reemplazaría por ingreso manual del usuario almacenado en `EncryptedSharedPreferences`.

* **Ordenamiento de historial en SQLite:** La consulta actual ordena por `id DESC`, por lo que registros `HIST` sincronizados después de lecturas en vivo aparecen arriba. Se mejoraría ordenando por `boot DESC, seq DESC` o por timestamp `ts`.
