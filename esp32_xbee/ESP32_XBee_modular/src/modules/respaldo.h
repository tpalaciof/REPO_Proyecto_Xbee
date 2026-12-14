#pragma once
#include <stdint.h>
#include <stddef.h>

const size_t RESERVA_RESPALDO_BYTES = 32768;

bool iniciarRespaldo();
bool guardarReferencia(int64_t desfase);
bool respaldarMedicion(const char *campo, double valor, const char *codigo, int64_t tiempo, char id[18]);
bool leerPendiente(char *json, unsigned capacidad, char *id);
bool confirmarPendiente();

void consultarMemoria(size_t &total, size_t &usado);
bool borrarRespaldos(unsigned long &eliminados, unsigned long &fallidos);
