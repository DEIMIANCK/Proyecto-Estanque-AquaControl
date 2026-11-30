#pragma once

#define AQUACONTROL_BT_NAME "AquaControl-Estanque"
#define AQUACONTROL_AUTH_TOKEN "Si14-Au79-Al13-Cd48"
// #define AQUACONTROL_BT_PIN "000000"

constexpr unsigned aquaLargo(const char *s) {
  return *s ? 1u + aquaLargo(s + 1) : 0u;
}
constexpr bool aquaIguales(const char *a, const char *b) {
  return (*a == *b) && (*a == '\0' || aquaIguales(a + 1, b + 1));
}
constexpr bool aquaCaracterValido(char c) {
  return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
         c == '-' || c == '_' || c == '.';
}
constexpr bool aquaSoloCaracteresValidos(const char *s) {
  return *s == '\0' || (aquaCaracterValido(*s) && aquaSoloCaracteresValidos(s + 1));
}

static_assert(!aquaIguales(AQUACONTROL_AUTH_TOKEN, "PEGA_AQUI_TU_TOKEN_PRIVADO"),
              "secrets.h: cambia AQUACONTROL_AUTH_TOKEN, sigue el valor de la plantilla");
static_assert(aquaLargo(AQUACONTROL_AUTH_TOKEN) >= 16,
              "secrets.h: el token debe tener al menos 16 caracteres");
static_assert(aquaLargo(AQUACONTROL_AUTH_TOKEN) <= 64,
              "secrets.h: el token debe tener como maximo 64 caracteres (las tramas son de 256 bytes)");
static_assert(aquaSoloCaracteresValidos(AQUACONTROL_AUTH_TOKEN),
              "secrets.h: el token solo admite letras, numeros, guion, guion bajo y punto");
static_assert(aquaLargo(AQUACONTROL_BT_NAME) >= 1 && aquaLargo(AQUACONTROL_BT_NAME) <= 32,
              "secrets.h: el nombre Bluetooth debe tener entre 1 y 32 caracteres");
#ifdef AQUACONTROL_BT_PIN
static_assert(aquaLargo(AQUACONTROL_BT_PIN) >= 1 && aquaLargo(AQUACONTROL_BT_PIN) <= 16,
              "secrets.h: el PIN Bluetooth debe tener entre 1 y 16 caracteres");
#endif
