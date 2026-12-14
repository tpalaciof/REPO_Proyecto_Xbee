#pragma once
#include <stdint.h>

void imprimirMedicionUSB(const char *etiqueta, const char *campo, const char *valor,
                         const char *codigo, const char *id, int64_t tiempo,
                         bool referenciaValida, int64_t referencia);
void atenderMonitorSerial();
