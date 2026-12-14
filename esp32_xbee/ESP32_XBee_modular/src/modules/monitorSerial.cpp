#include "monitorSerial.h"
#include "respaldo.h"
#include "xbee.h"
#include "../configuracion.h"
#include <Arduino.h>
#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include <dirent.h>

// Monitor USB: muestra la misma lectura guardada, incluso si aún no hay hora válida.
void imprimirMedicionUSB(const char *etiqueta, const char *campo, const char *valor,
                         const char *codigo, const char *id, int64_t tiempo,
                         bool referenciaValida, int64_t referencia)
{
  if (tiempo >= 0 || referenciaValida)
  {
    int64_t ts = tiempo < 0 ? referencia - tiempo - 1 : tiempo;
    Serial.printf("%s {\"%s\":%s,\"codigo\":\"%s\",\"id\":\"%s\",\"ts\":%" PRId64 "}\n",
                  etiqueta, campo, valor, codigo, id, ts);
  }
  else
  {
    Serial.printf("%s {\"%s\":%s,\"codigo\":\"%s\",\"id\":\"%s\",\"ts\":null,\"contador_ms\":%" PRId64 "}\n",
                  etiqueta, campo, valor, codigo, id, -(tiempo + 1));
  }
}

// Consulta de respaldos por USB. Solo lee los archivos; no confirma ni elimina datos.
// Se imprime una fila por vuelta del loop para seguir atendiendo sensores y XBee.
static DIR *consultaDir = nullptr;
static FILE *consultaArchivo = nullptr;
static char consultaArranque[9];
static int64_t consultaReferencia = 0;
static bool consultaHoraValida = false;
static unsigned long consultaTotal = 0;

static void iniciarConsulta()
{
  if (consultaDir)
  {
    Serial.println("[VER] Consulta en curso.");
    return;
  }
  consultaDir = opendir(DIRECTORIO);
  if (!consultaDir)
  {
    Serial.println("[VER] No se pudo abrir el directorio de respaldo.");
    return;
  }
  consultaTotal = 0;
  Serial.println("[VER] Mediciones pendientes:");
}

static void mostrarSiguientePendiente()
{
  if (!consultaDir) return;

  if (!consultaArchivo)
  {
    dirent *entrada;
    while ((entrada = readdir(consultaDir)))
    {
      const char *nombre = entrada->d_name;
      if (strlen(nombre) != 21 || strcmp(nombre + 17, ".csv") != 0) continue;

      char ruta[96];
      snprintf(ruta, sizeof(ruta), "%s/%.21s", DIRECTORIO, nombre);
      consultaArchivo = fopen(ruta, "r");
      if (!consultaArchivo) continue;

      snprintf(consultaArranque, sizeof(consultaArranque), "%.8s", nombre);
      snprintf(ruta, sizeof(ruta), "%s/%.8s.hora", DIRECTORIO, nombre);
      FILE *ref = fopen(ruta, "r");
      consultaHoraValida = ref && fscanf(ref, "%" SCNd64, &consultaReferencia) == 1;
      if (ref) fclose(ref);
      break;
    }
    if (!consultaArchivo)
    {
      closedir(consultaDir);
      consultaDir = nullptr;
      Serial.printf("[VER] Total de mediciones mostradas: %lu\n", consultaTotal);
      return;
    }
  }

  char linea[160], campo[16], valor[32], codigo[64], id[18];
  uint32_t numero;
  int64_t tiempo;
  if (!fgets(linea, sizeof(linea), consultaArchivo))
  {
    if (ferror(consultaArchivo))
      Serial.println("[VER] Error leyendo un archivo de respaldo.");
    fclose(consultaArchivo);
    consultaArchivo = nullptr;
    return;
  }
  if (!strchr(linea, '\n') || sscanf(linea, "%" SCNu32 ",%" SCNd64 ",%15[^,],%31[^,],%63s",
                                      &numero, &tiempo, campo, valor, codigo) != 5)
  {
    Serial.println("[VER] Fila de respaldo incompleta o inválida.");
    return;
  }
  snprintf(id, sizeof(id), "%s-%08" PRIX32, consultaArranque, numero);
  imprimirMedicionUSB("[PENDIENTE]", campo, valor, codigo, id, tiempo,
                      consultaHoraValida, consultaReferencia);
  consultaTotal++;
}

static void mostrarMemoria()
{
  size_t total, usado;
  consultarMemoria(total, usado);
  size_t libre = total > usado ? total - usado : 0;
  size_t disponible = libre > RESERVA_RESPALDO_BYTES ? libre - RESERVA_RESPALDO_BYTES : 0;
  double ocupacion = total ? 100.0 * usado / total : 0.0;

  Serial.println("[MEMORIA] Particion LittleFS:");
  Serial.printf("  Total:       %lu bytes (%.2f KiB)\n", (unsigned long)total, total / 1024.0);
  Serial.printf("  Utilizado:   %lu bytes (%.2f KiB)\n", (unsigned long)usado, usado / 1024.0);
  Serial.printf("  Libre:       %lu bytes (%.2f KiB)\n", (unsigned long)libre, libre / 1024.0);
  Serial.printf("  Ocupacion:   %.1f%%\n", ocupacion);
  Serial.printf("  Reserva:     %lu bytes (%lu KiB)\n",
                (unsigned long)RESERVA_RESPALDO_BYTES,
                (unsigned long)(RESERVA_RESPALDO_BYTES / 1024));
  Serial.printf("  Disponible para nuevas lecturas: %lu bytes (%.2f KiB)\n",
                (unsigned long)disponible, disponible / 1024.0);
}

static void cerrarConsulta()
{
  if (consultaArchivo)
  {
    fclose(consultaArchivo);
    consultaArchivo = nullptr;
  }
  if (consultaDir)
  {
    closedir(consultaDir);
    consultaDir = nullptr;
  }
}

static void ejecutarComando(const char *comando, bool desbordado)
{
  static bool borradoSolicitado = false;
  static unsigned long instanteSolicitud = 0;

  if (!desbordado && strcmp(comando, "CONFIRMAR") == 0)
  {
    if (!borradoSolicitado || millis() - instanteSolicitud >= 30000UL)
    {
      borradoSolicitado = false;
      Serial.println("[BORRAR] No hay una solicitud de borrado vigente. Escriba BORRAR primero.");
      return;
    }
    borradoSolicitado = false;

    // Cierra VER e invalida el envio en curso antes de eliminar sus archivos.
    cerrarConsulta();
    reiniciarEnvioPendiente();
    unsigned long eliminados, fallidos;
    bool completo = borrarRespaldos(eliminados, fallidos);
    Serial.printf("[BORRAR] Archivos CSV eliminados: %lu\n", eliminados);
    if (!completo)
      Serial.println("[BORRAR] No se pudo comprobar todo el directorio; revise con VER.");
    else if (fallidos)
      Serial.printf("[BORRAR] Archivos que no se pudieron eliminar: %lu\n", fallidos);
    else
      Serial.println("[BORRAR] No quedan CSV pendientes.");
    mostrarMemoria();
    return;
  }

  // Cualquier comando distinto de CONFIRMAR invalida una solicitud anterior.
  borradoSolicitado = false;
  if (!desbordado && strcmp(comando, "VER") == 0)
    iniciarConsulta();
  else if (!desbordado && strcmp(comando, "MEMORIA") == 0)
    mostrarMemoria();
  else if (!desbordado && strcmp(comando, "BORRAR") == 0)
  {
    borradoSolicitado = true;
    instanteSolicitud = millis();
    Serial.println("[BORRAR] Se eliminaran todos los CSV pendientes, incluidos los no enviados.");
    Serial.println("[BORRAR] Escriba CONFIRMAR en los proximos 30 segundos para eliminarlos.");
  }
  else
    Serial.println("Comandos disponibles: VER, MEMORIA, BORRAR, CONFIRMAR");
}

void atenderMonitorSerial()
{
  static char comando[12];
  static size_t longitud = 0;
  static bool desbordado = false;

  while (Serial.available())
  {
    char c = Serial.read();
    if (c == '\n' || c == '\r')
    {
      if (longitud || desbordado)
      {
        comando[longitud] = '\0';
        ejecutarComando(comando, desbordado);
      }
      longitud = 0;
      desbordado = false;
    }
    else if (!desbordado)
    {
      if (longitud < sizeof(comando) - 1)
        comando[longitud++] = (c >= 'a' && c <= 'z') ? c - 'a' + 'A' : c;
      else
        desbordado = true;
    }
  }

  mostrarSiguientePendiente();
}
