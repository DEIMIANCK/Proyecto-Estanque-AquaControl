// #define WOKWI_SIM  // Descomenta esta linea SOLO si vas a simular en Wokwi

#include <Arduino.h>
#ifndef WOKWI_SIM
  #include <BluetoothSerial.h>
#endif
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <Adafruit_NeoPixel.h>
#include <math.h>

#if __has_include("secrets.h")
  #include "secrets.h"
#else
  #define AQUACONTROL_BT_NAME "AquaControl-Estanque"
  #ifdef WOKWI_SIM
    #define AQUACONTROL_AUTH_TOKEN "1234"
  #else
    #define AQUACONTROL_AUTH_TOKEN ""
  #endif
#endif

const uint8_t PIN_TRIG = 5;
const uint8_t PIN_ECHO = 18;
const uint8_t PIN_LED = 2;
const uint8_t PIN_RGB = 4;
const uint8_t NUM_LEDS = 4;

const float ALTURA_ESTANQUE_CM = 12.0f;
const float DISTANCIA_MIN_CM = 2.0f;
const float DISTANCIA_MAX_CM = 14.0f;
const float HISTERESIS_CM = 0.3f;
const float UMBRAL_LED_DEFAULT_CM = 10.0f;
const float UMBRAL_RGB_DEFAULT_CM = 5.0f;

const uint32_t TELEMETRY_INTERVAL_MS = 300;
const uint32_t SENSOR_INTERVAL_CONNECTED_MS = 120;
const uint32_t SENSOR_INTERVAL_IDLE_MS = 600;
const uint32_t OFFLINE_SAVE_INTERVAL_MS = 3000;
const uint32_t RGB_STEP_INTERVAL_MS = 25;
const uint32_t ACK_TIMEOUT_MS = 4000;
const uint32_t FRAME_TIMEOUT_MS = 2000;

const size_t MAX_FRAME_LENGTH = 256;

const uint16_t MAX_RECORDS = 100;
const uint16_t MAX_FILE_LINES = 150;
const char *HISTORY_FILE = "/offline.jsonl";
const char *TMP_FILE = "/rewrite.tmp";

const uint8_t MAX_AUTH_FAILS = 5;
const uint32_t LOCKOUT_MS = 30000;

const long EPOCH_MIN = 1700000000L;
const long EPOCH_MAX = 2100000000L;

#ifndef WOKWI_SIM
BluetoothSerial SerialBT;
#else
bool btSimuladoConectado = true;
#endif

Adafruit_NeoPixel strip(NUM_LEDS, PIN_RGB, NEO_GRB + NEO_KHZ800);
Preferences preferences;

String btBuffer;
String usbBuffer;
bool descartandoBt = false;
bool descartandoUsb = false;

float distanciaActualCm = ALTURA_ESTANQUE_CM;
float distanciaFiltradaCm = -1.0f;
float umbralLedCm = UMBRAL_LED_DEFAULT_CM;
float umbralRgbCm = UMBRAL_RGB_DEFAULT_CM;
uint8_t brilloRgb = 90;

bool modoManual = false;
bool ledManual = false;
bool alertaLed = false;
bool alertaRgb = false;
bool objetoDetectado = false;
bool fsDisponible = false;
bool esperandoAckHistorial = false;
bool conectadoAntes = false;
bool parpadeoEncendido = false;
uint8_t estadoRgb = 255;

uint32_t secuencia = 0;
uint32_t bootId = 0;
uint32_t ultimaLecturaSensor = 0;
uint32_t ultimaTelemetria = 0;
uint32_t ultimaGuardadaOffline = 0;
uint32_t ultimoPasoRgb = 0;
uint32_t ultimoEnvioHistorial = 0;
uint32_t ultimoByteBt = 0;
uint32_t ultimoByteUsb = 0;
String registroEnviado;
uint32_t bootEnviado = 0;
uint32_t seqEnviado = 0;

uint16_t lineasArchivo = 0;
uint16_t lineasConfirmadas = 0;
uint32_t registrosPerdidos = 0;

uint8_t fallosAuth = 0;
bool bloqueado = false;
uint32_t inicioBloqueo = 0;

uint32_t epochBase = 0;
uint32_t millisBase = 0;

bool btConectado() {
#ifdef WOKWI_SIM
  return btSimuladoConectado;
#else
  return SerialBT.hasClient();
#endif
}

uint32_t epochActual() {
  if (epochBase == 0) return 0;
  return epochBase + (millis() - millisBase) / 1000UL;
}

uint16_t pendientes() {
  return (lineasArchivo > lineasConfirmadas) ? (lineasArchivo - lineasConfirmadas) : 0;
}

void enviarJson(JsonDocument &doc) {
  String salida;
  serializeJson(doc, salida);
#ifndef WOKWI_SIM
  if (SerialBT.hasClient()) SerialBT.println(salida);
#endif
  Serial.println(salida);
}

void enviarAck(const char *cmd, long valor, long id) {
  JsonDocument doc;
  doc["type"] = "ACK";
  doc["cmd"] = cmd;
  doc["val"] = valor;
  if (id >= 0) doc["id"] = id;
  doc["ts"] = epochActual();
  doc["uptime_ms"] = millis();
  enviarJson(doc);
}

void enviarError(const char *codigo, long id = -1) {
  JsonDocument doc;
  doc["type"] = "ERR";
  doc["code"] = codigo;
  if (id >= 0) doc["id"] = id;
  doc["ts"] = epochActual();
  doc["uptime_ms"] = millis();
  enviarJson(doc);
}

bool esEntero(JsonVariantConst valor) {
  return valor.is<int>() || valor.is<long>() || valor.is<unsigned long>();
}

bool tokenValido(const char *recibido) {
  const char *esperado = AQUACONTROL_AUTH_TOKEN;
  size_t b = strlen(esperado);
  if (b == 0) return false;

  size_t a = strlen(recibido);
  uint8_t diferencia = (a != b) ? 1 : 0;
  for (size_t i = 0; i < b; i++) {
    char c = (i < a) ? recibido[i] : 0;
    diferencia |= (uint8_t)(c ^ esperado[i]);
  }
  return diferencia == 0;
}

float medirDistanciaCm() {
  const uint8_t MUESTRAS = 5;
  float valores[MUESTRAS];
  uint8_t cantidad = 0;

  for (uint8_t i = 0; i < MUESTRAS; i++) {
    digitalWrite(PIN_TRIG, LOW);
    delayMicroseconds(4);
    digitalWrite(PIN_TRIG, HIGH);
    delayMicroseconds(10);
    digitalWrite(PIN_TRIG, LOW);

    unsigned long duracion = pulseIn(PIN_ECHO, HIGH, 4500UL);
    if (duracion > 0) {
      float cm = (duracion * 0.0343f) / 2.0f;
      if (cm >= 1.5f && cm <= DISTANCIA_MAX_CM) {
        valores[cantidad++] = constrain(cm, DISTANCIA_MIN_CM, ALTURA_ESTANQUE_CM);
      }
    }
    if (i + 1 < MUESTRAS) delay(12);
  }

  if (cantidad == 0) return -1.0f;

  for (uint8_t i = 0; i < cantidad; i++) {
    for (uint8_t j = i + 1; j < cantidad; j++) {
      if (valores[j] < valores[i]) {
        float aux = valores[i];
        valores[i] = valores[j];
        valores[j] = aux;
      }
    }
  }
  return valores[cantidad / 2];
}

void actualizarAlertas() {
  if (!objetoDetectado) {
    alertaLed = false;
    alertaRgb = false;
    return;
  }

  if (!alertaLed && distanciaActualCm <= umbralLedCm) {
    alertaLed = true;
  } else if (alertaLed && distanciaActualCm > umbralLedCm + HISTERESIS_CM) {
    alertaLed = false;
  }

  if (!alertaRgb && distanciaActualCm <= umbralRgbCm) {
    alertaRgb = true;
  } else if (alertaRgb && distanciaActualCm > umbralRgbCm + HISTERESIS_CM) {
    alertaRgb = false;
  }
}

void actualizarIndicadores() {
  bool led = modoManual ? ledManual : (objetoDetectado && alertaLed);
  digitalWrite(PIN_LED, led ? HIGH : LOW);

  if (modoManual) {
    uint8_t deseado = ledManual ? 2 : 0;
    if (estadoRgb != deseado) {
      for (uint8_t i = 0; i < NUM_LEDS; i++) {
        strip.setPixelColor(i, ledManual ? strip.Color(255, 0, 0) : 0);
      }
      strip.show();
      estadoRgb = deseado;
    }
    return;
  }

  if (objetoDetectado && alertaRgb) {
    if (millis() - ultimoPasoRgb >= RGB_STEP_INTERVAL_MS) {
      ultimoPasoRgb = millis();
      parpadeoEncendido = !parpadeoEncendido;
      if (parpadeoEncendido) {
        for (uint8_t i = 0; i < NUM_LEDS; i++) {
          strip.setPixelColor(i, strip.Color(255, 0, 0));
        }
      } else {
        strip.clear();
      }
      strip.show();
      estadoRgb = 1;
    }
  } else if (estadoRgb != 0) {
    strip.clear();
    strip.show();
    parpadeoEncendido = false;
    estadoRgb = 0;
  }
}

uint16_t contarLineasArchivo() {
  if (!fsDisponible || !LittleFS.exists(HISTORY_FILE)) return 0;
  File f = LittleFS.open(HISTORY_FILE, "r");
  if (!f) return 0;
  uint16_t total = 0;
  while (f.available()) {
    String linea = f.readStringUntil('\n');
    if (linea.length() > 2) total++;
  }
  f.close();
  return total;
}

bool compactarArchivo() {
  File entrada = LittleFS.open(HISTORY_FILE, "r");
  if (!entrada) return false;
  File temporal = LittleFS.open(TMP_FILE, "w");
  if (!temporal) {
    entrada.close();
    return false;
  }

  uint16_t indice = 0;
  uint16_t copiadas = 0;
  while (entrada.available()) {
    String linea = entrada.readStringUntil('\n');
    linea.trim();
    if (linea.isEmpty()) continue;
    if (indice++ < lineasConfirmadas) continue;
    temporal.println(linea);
    copiadas++;
  }
  entrada.close();
  temporal.close();
  LittleFS.remove(HISTORY_FILE);
  if (!LittleFS.rename(TMP_FILE, HISTORY_FILE)) return false;
  lineasArchivo = copiadas;
  lineasConfirmadas = 0;
  return true;
}

bool guardarRegistro(const String &linea) {
  if (!fsDisponible) return false;

  if (pendientes() >= MAX_RECORDS) {
    lineasConfirmadas++;
    registrosPerdidos++;
  }
  if (lineasArchivo >= MAX_FILE_LINES && !compactarArchivo()) return false;

  File f = LittleFS.open(HISTORY_FILE, "a");
  if (!f) return false;
  size_t escritos = f.println(linea);
  f.close();
  if (escritos == 0) return false;
  lineasArchivo++;
  return true;
}

bool obtenerPrimerPendiente(String &linea) {
  if (!fsDisponible || pendientes() == 0 || !LittleFS.exists(HISTORY_FILE)) return false;
  File f = LittleFS.open(HISTORY_FILE, "r");
  if (!f) return false;
  uint16_t indice = 0;
  while (f.available()) {
    String actual = f.readStringUntil('\n');
    actual.trim();
    if (actual.isEmpty()) continue;
    if (indice++ < lineasConfirmadas) continue;
    linea = actual;
    f.close();
    return true;
  }
  f.close();
  return false;
}

void confirmarPrimerPendiente() {
  lineasConfirmadas++;
  if (lineasConfirmadas >= lineasArchivo) {
    LittleFS.remove(HISTORY_FILE);
    lineasArchivo = 0;
    lineasConfirmadas = 0;
  }
}

String crearLectura(const char *tipo) {
  JsonDocument doc;
  doc["type"] = tipo;
  doc["dev"] = AQUACONTROL_BT_NAME;
  doc["boot"] = bootId;
  doc["seq"] = ++secuencia;
  doc["ts"] = epochActual();
  doc["uptime_ms"] = millis();
  doc["dist"] = distanciaActualCm;
  doc["umbral"] = umbralRgbCm;
  doc["umbral_led"] = umbralLedCm;
  doc["alerta50"] = (objetoDetectado && alertaLed) ? 1 : 0;
  doc["alerta80"] = (objetoDetectado && alertaRgb) ? 1 : 0;
  doc["led"] = (modoManual ? ledManual : (objetoDetectado && alertaLed)) ? 1 : 0;
  doc["rgb"] = (modoManual ? ledManual : (objetoDetectado && alertaRgb)) ? 1 : 0;
  doc["modo"] = modoManual ? "MANUAL" : "AUTO";
  if (strcmp(tipo, "DATA") == 0) doc["pend"] = pendientes();

  String salida;
  serializeJson(doc, salida);
  return salida;
}

void enviarTelemetria() {
  if (!btConectado()) return;
  String linea = crearLectura("DATA");
#ifndef WOKWI_SIM
  SerialBT.println(linea);
#endif
  Serial.println(linea);
}

void intentarEnviarHistorial() {
  if (!btConectado() || esperandoAckHistorial) return;
  String linea;
  if (!obtenerPrimerPendiente(linea)) return;

  JsonDocument histDoc;
  if (deserializeJson(histDoc, linea) != DeserializationError::Ok) {
    confirmarPrimerPendiente();
    return;
  }

  bootEnviado = histDoc["boot"] | 0UL;
  seqEnviado = histDoc["seq"] | 0UL;
  registroEnviado = linea;
  esperandoAckHistorial = true;
  ultimoEnvioHistorial = millis();

#ifndef WOKWI_SIM
  SerialBT.println(linea);
#else
  Serial.println(linea);
#endif
  Serial.printf("[HIST enviado boot=%u seq=%u]\n", (unsigned)bootEnviado, (unsigned)seqEnviado);
}

void procesarMensaje(String trama) {
  trama.trim();
  if (trama.isEmpty()) return;

  if (!trama.startsWith("{") || !trama.endsWith("}")) {
    enviarError("INVALID_FRAMING");
    return;
  }

  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, trama);
  if (error) {
    enviarError("CORRUPT_JSON");
    return;
  }

  long id = doc["id"] | -1L;

  if (bloqueado) {
    if (millis() - inicioBloqueo < LOCKOUT_MS) {
      enviarError("LOCKED", id);
      return;
    }
    bloqueado = false;
    fallosAuth = 0;
  }

  const char *token = doc["token"] | "";
  if (!tokenValido(token)) {
    if (++fallosAuth >= MAX_AUTH_FAILS) {
      bloqueado = true;
      inicioBloqueo = millis();
    }
    enviarError("UNAUTHORIZED", id);
    return;
  }
  fallosAuth = 0;

  const char *cmd = doc["cmd"] | "";
  if (strlen(cmd) == 0) {
    enviarError("MISSING_CMD", id);
    return;
  }

  if (strcmp(cmd, "SET_LED") == 0) {
    if (!esEntero(doc["val"])) {
      enviarError("INVALID_TYPE", id);
      return;
    }
    int valor = doc["val"].as<int>();
    if (valor != 0 && valor != 1) {
      enviarError("OUT_OF_RANGE", id);
      return;
    }
    modoManual = true;
    ledManual = (valor == 1);
    estadoRgb = 255;
    actualizarIndicadores();
    enviarAck(cmd, valor, id);
  } else if (strcmp(cmd, "SET_AUTO") == 0) {
    modoManual = false;
    estadoRgb = 255;
    actualizarIndicadores();
    enviarAck(cmd, 1, id);
  } else if (strcmp(cmd, "SET_UMBRAL") == 0) {
    if (!esEntero(doc["val"])) {
      enviarError("INVALID_TYPE", id);
      return;
    }
    int valor = doc["val"].as<int>();
    if (valor < 2 || valor > 12) {
      enviarError("OUT_OF_RANGE", id);
      return;
    }
    umbralRgbCm = (float)valor;
    if (umbralLedCm <= umbralRgbCm) {
      umbralLedCm = min(12.0f, umbralRgbCm + 5.0f);
    }
    enviarAck(cmd, valor, id);
  } else if (strcmp(cmd, "SET_BRIGHTNESS") == 0) {
    if (!esEntero(doc["val"])) {
      enviarError("INVALID_TYPE", id);
      return;
    }
    int valor = doc["val"].as<int>();
    if (valor < 0 || valor > 255) {
      enviarError("OUT_OF_RANGE", id);
      return;
    }
    brilloRgb = (uint8_t)valor;
    strip.setBrightness(brilloRgb);
    estadoRgb = 255;
    actualizarIndicadores();
    enviarAck(cmd, valor, id);
  } else if (strcmp(cmd, "SET_TIME") == 0) {
    if (!esEntero(doc["val"])) {
      enviarError("INVALID_TYPE", id);
      return;
    }
    long valor = doc["val"].as<long>();
    if (valor < EPOCH_MIN || valor > EPOCH_MAX) {
      enviarError("OUT_OF_RANGE", id);
      return;
    }
    epochBase = (uint32_t)valor;
    millisBase = millis();
    enviarAck(cmd, valor, id);
  } else if (strcmp(cmd, "PING") == 0) {
    enviarAck(cmd, 1, id);
#ifdef WOKWI_SIM
  } else if (strcmp(cmd, "SIM_BT") == 0) {
    if (!esEntero(doc["val"])) {
      enviarError("INVALID_TYPE", id);
      return;
    }
    int valor = doc["val"].as<int>();
    btSimuladoConectado = (valor == 1);
    enviarAck(cmd, valor, id);
#endif
  } else if (strcmp(cmd, "SYNC_ACK") == 0) {
    if (!esEntero(doc["val"]) || doc["val"].as<int>() != 1 ||
        !esEntero(doc["boot"]) || !esEntero(doc["seq"])) {
      enviarError("INVALID_SYNC_ACK", id);
      return;
    }
    uint32_t ackBoot = doc["boot"].as<uint32_t>();
    uint32_t ackSeq = doc["seq"].as<uint32_t>();
    if (esperandoAckHistorial && ackBoot == bootEnviado && ackSeq == seqEnviado) {
      confirmarPrimerPendiente();
      esperandoAckHistorial = false;
      registroEnviado = "";
      bootEnviado = 0;
      seqEnviado = 0;
      enviarAck(cmd, (long)ackSeq, id);
    } else {
      enviarError("SYNC_ACK_MISMATCH", id);
    }
  } else {
    enviarError("UNKNOWN_CMD", id);
  }
}

void leerCanal(Stream &canal, String &buffer, uint32_t &ultimoByte, bool &descartando) {
  while (canal.available()) {
    char c = (char)canal.read();
    ultimoByte = millis();
    if (c == '\n') {
      if (descartando) {
        descartando = false;
        enviarError("BUFFER_OVERFLOW");
      } else if (!buffer.isEmpty()) {
        procesarMensaje(buffer);
      }
      buffer = "";
    } else if (c != '\r') {
      if (descartando) continue;
      if (buffer.length() < MAX_FRAME_LENGTH) {
        buffer += c;
      } else {
        buffer = "";
        descartando = true;
      }
    }
  }
  if ((!buffer.isEmpty() || descartando) && millis() - ultimoByte > FRAME_TIMEOUT_MS) {
    buffer = "";
    descartando = false;
    enviarError("FRAME_TIMEOUT");
  }
}

void setup() {
  Serial.begin(115200);
#ifndef WOKWI_SIM
  setCpuFrequencyMhz(80);
#endif
  btBuffer.reserve(MAX_FRAME_LENGTH);
  usbBuffer.reserve(MAX_FRAME_LENGTH);

  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, LOW);

  strip.begin();
  strip.setBrightness(brilloRgb);
  strip.clear();
  strip.show();

  for (uint8_t i = 0; i < NUM_LEDS; i++) {
    strip.clear();
    strip.setPixelColor(i, strip.Color(0, 0, 255));
    strip.show();
    delay(80);
  }
  strip.clear();
  strip.show();
  estadoRgb = 0;

  preferences.begin("aquacontrol", false);
  bootId = preferences.getUInt("boot", 0) + 1;
  preferences.putUInt("boot", bootId);
  secuencia = 0;

  fsDisponible = LittleFS.begin(false);
  if (!fsDisponible) {
    fsDisponible = LittleFS.begin(true);
  }
  if (fsDisponible) {
    if (!LittleFS.exists(HISTORY_FILE) && LittleFS.exists(TMP_FILE)) {
      LittleFS.rename(TMP_FILE, HISTORY_FILE);
    }
    lineasArchivo = contarLineasArchivo();
    lineasConfirmadas = 0;
  } else {
    Serial.println("Error LittleFS");
  }

  if (strlen(AQUACONTROL_AUTH_TOKEN) == 0) {
    Serial.println("Token no configurado");
  }

#ifndef WOKWI_SIM
  #ifdef AQUACONTROL_BT_PIN
    #if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
      SerialBT.setPin(AQUACONTROL_BT_PIN, strlen(AQUACONTROL_BT_PIN));
    #else
      SerialBT.setPin(AQUACONTROL_BT_PIN);
    #endif
  #endif
  if (!SerialBT.begin(AQUACONTROL_BT_NAME)) {
    Serial.println("Error Bluetooth");
  }
#endif

  Serial.printf("%s | boot=%u | FS=%s | pend=%u/%u\n",
                AQUACONTROL_BT_NAME, (unsigned)bootId, fsDisponible ? "OK" : "ERR",
                (unsigned)pendientes(), (unsigned)MAX_RECORDS);
}

void loop() {
#ifndef WOKWI_SIM
  leerCanal(SerialBT, btBuffer, ultimoByteBt, descartandoBt);
#endif
  leerCanal(Serial, usbBuffer, ultimoByteUsb, descartandoUsb);

  uint32_t ahora = millis();
  bool conectado = btConectado();

  if (conectado != conectadoAntes) {
    conectadoAntes = conectado;
    esperandoAckHistorial = false;
    registroEnviado = "";
    bootEnviado = 0;
    seqEnviado = 0;
    ultimaGuardadaOffline = ahora;
    Serial.println(conectado ? "BT conectado" : "BT desconectado");
  }

  uint32_t intervaloSensor = conectado ? SENSOR_INTERVAL_CONNECTED_MS : SENSOR_INTERVAL_IDLE_MS;
  if (ahora - ultimaLecturaSensor >= intervaloSensor) {
    ultimaLecturaSensor = ahora;
    float lectura = medirDistanciaCm();
    if (lectura >= 0.0f) {
      objetoDetectado = true;
      if (distanciaFiltradaCm < 0.0f) {
        distanciaFiltradaCm = lectura;
      } else {
        float alpha = fabsf(lectura - distanciaFiltradaCm) > 0.6f ? 0.55f : 0.28f;
        distanciaFiltradaCm = alpha * lectura + (1.0f - alpha) * distanciaFiltradaCm;
      }
      distanciaActualCm = roundf(distanciaFiltradaCm * 10.0f) / 10.0f;
    } else {
      objetoDetectado = false;
      distanciaFiltradaCm = -1.0f;
      distanciaActualCm = ALTURA_ESTANQUE_CM;
    }
    actualizarAlertas();
  }
  actualizarIndicadores();

  if (!conectado && distanciaFiltradaCm >= 0.0f && ahora - ultimaGuardadaOffline >= OFFLINE_SAVE_INTERVAL_MS) {
    ultimaGuardadaOffline = ahora;
    if (!guardarRegistro(crearLectura("HIST"))) {
      Serial.println("Error guardando offline");
    }
  }

  if (conectado) {
    if (esperandoAckHistorial && ahora - ultimoEnvioHistorial >= ACK_TIMEOUT_MS) {
#ifndef WOKWI_SIM
      SerialBT.println(registroEnviado);
#else
      Serial.println(registroEnviado);
#endif
      ultimoEnvioHistorial = ahora;
    }
    if (!esperandoAckHistorial) intentarEnviarHistorial();

    if (ahora - ultimaTelemetria >= TELEMETRY_INTERVAL_MS) {
      ultimaTelemetria = ahora;
      enviarTelemetria();
    }
  }

  delay(1);
}
