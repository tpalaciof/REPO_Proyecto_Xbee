#include "respaldo.h"
#include "../configuracion.h"
#include <Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <esp_partition.h>
#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include <dirent.h>
#include <errno.h>
#include <ctype.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

static uint32_t arranque, secuencia;
static char rutaEnvio[96] = "";
static long siguiente = 0;
static int64_t referenciaEnvio = 0;

// Se prepara automáticamente solo una partición que está completamente borrada.
static bool particionVacia()
{
  const esp_partition_t *part = esp_partition_find_first(
      ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "spiffs");
  if (!part) return false;
  uint8_t bloque[512];
  for (size_t i = 0; i < part->size; i += sizeof(bloque))
  {
    const size_t n = min(sizeof(bloque), size_t(part->size - i));
    if (esp_partition_read(part, i, bloque, n) != ESP_OK) return false;
    for (size_t j = 0; j < n; ++j)
      if (bloque[j] != 0xff) return false;
  }
  return true;
}

bool iniciarRespaldo()
{
  if (!LittleFS.begin(false) && !(particionVacia() && LittleFS.begin(true))) return false;
  if (mkdir(DIRECTORIO, 0755) != 0 && errno != EEXIST) return false;
  Preferences memoria;
  if (!memoria.begin("xbee-tiempo", false)) return false;
  // Una instalación nueva empieza en un número aleatorio. Los reinicios lo incrementan.
  uint32_t anterior = memoria.isKey("arranque") ? memoria.getUInt("arranque")
                                                : (esp_random() & 0x7fffffffU);
  arranque = anterior + 1;
  return arranque && memoria.putUInt("arranque", arranque) == sizeof(arranque);
}

bool guardarReferencia(int64_t desfase)
{
  char ruta[96], temporal[96];
  snprintf(ruta, sizeof(ruta), "%s/%08" PRIX32 ".hora", DIRECTORIO, arranque);
  snprintf(temporal, sizeof(temporal), "%s/referencia.tmp", DIRECTORIO);
  FILE *f = fopen(temporal, "w");
  if (!f) return false;
  bool ok = fprintf(f, "%" PRId64 "\n", desfase) > 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
  if (fclose(f) != 0) ok = false;
  return ok && rename(temporal, ruta) == 0;
}

bool respaldarMedicion(const char *campo, double valor, const char *codigo, int64_t tiempo, char id[18])
{
  char ruta[96], linea[160];
  // Reserva espacio para poder guardar la primera hora y vaciar un respaldo lleno.
  static bool espacio = true;
  if (!espacio || secuencia % 32 == 0)
    espacio = LittleFS.totalBytes() > LittleFS.usedBytes() + RESERVA_RESPALDO_BYTES;
  if (!espacio) return false;
  const uint32_t numero = ++secuencia;
  // En cortes largos se guardan grupos de hasta 128 lecturas.
  snprintf(ruta, sizeof(ruta), "%s/%08" PRIX32 "-%08" PRIX32 ".csv",
           DIRECTORIO, arranque, (numero - 1) / 128);
  int n = snprintf(linea, sizeof(linea), "%" PRIu32 ",%" PRId64 ",%s,%.10g,%s\n",
                   numero, tiempo, campo, valor, codigo);
  if (n <= 0 || size_t(n) >= sizeof(linea)) return false;
  // LittleFS publica el nuevo contenido al sincronizar o cerrar el archivo.
  int fd = open(ruta, O_WRONLY | O_CREAT | O_APPEND, 0644);
  if (fd < 0) return false;
  off_t fin = lseek(fd, 0, SEEK_END);
  bool ok = fin >= 0 && write(fd, linea, n) == n && fsync(fd) == 0;
  if (!ok && fin >= 0) ftruncate(fd, fin);
  if (close(fd) != 0) ok = false;
  if (ok) snprintf(id, 18, "%08" PRIX32 "-%08" PRIX32, arranque, numero);
  return ok;
}

static bool buscarArchivo()
{
  DIR *dir = opendir(DIRECTORIO);
  if (!dir) return false;
  char primero[22] = "";
  dirent *entrada;
  while ((entrada = readdir(dir)))
  {
    const char *nombre = entrada->d_name;
    if (strlen(nombre) != 21 || strcmp(nombre + 17, ".csv") != 0) continue;
    if (primero[0] && strcmp(nombre, primero) >= 0) continue;
    char ruta[96];
    snprintf(ruta, sizeof(ruta), "%s/%.8s.hora", DIRECTORIO, nombre);
    FILE *ref = fopen(ruta, "r");
    if (!ref) continue;  // Un arranque sin referencia conserva su CSV local.
    int64_t desfase;
    bool valido = fscanf(ref, "%" SCNd64, &desfase) == 1;
    fclose(ref);
    if (!valido) continue;
    strcpy(primero, nombre);
    referenciaEnvio = desfase;
  }
  closedir(dir);
  if (!primero[0]) return false;
  snprintf(rutaEnvio, sizeof(rutaEnvio), "%s/%s", DIRECTORIO, primero);
  return true;
}

bool leerPendiente(char *json, unsigned capacidad, char *id)
{
  if (!rutaEnvio[0] && !buscarArchivo()) return false;
  FILE *f = fopen(rutaEnvio, "r");
  if (!f) return false;
  char linea[160], campo[16], valor[32], codigo[64];
  uint32_t numero;
  int64_t tiempo;
  if (!fgets(linea, sizeof(linea), f))
  {
    bool vacio = feof(f) && !ferror(f);
    fclose(f);
    if (vacio && unlink(rutaEnvio) == 0) rutaEnvio[0] = '\0';
    return false;
  }
  bool ok = strchr(linea, '\n') && sscanf(linea, "%" SCNu32 ",%" SCNd64 ",%15[^,],%31[^,],%63s",
                                             &numero, &tiempo, campo, valor, codigo) == 5;
  siguiente = ftell(f);
  fclose(f);
  if (!ok) { Serial.println("No se pudo leer la fila pendiente XBee."); return false; }
  const char *nombre = strrchr(rutaEnvio, '/') + 1;
  snprintf(id, 18, "%.8s-%08" PRIX32, nombre, numero);
  // Antes de la primera sincronización se guardó -(contador_ms + 1).
  int64_t ts = tiempo < 0 ? referenciaEnvio - tiempo - 1 : tiempo;
  int n = snprintf(json, capacidad, "{\"%s\":%s,\"codigo\":\"%s\",\"id\":\"%s\",\"ts\":%" PRId64 "}\n",
                   campo, valor, codigo, id, ts);
  return n > 0 && unsigned(n) < capacidad;
}

bool confirmarPendiente()
{
  // El ACK confirma el guardado en el CSV de la Raspberry Pi.
  // Elimina esa fila del respaldo local, conservando las siguientes si las hay.
  struct stat info;
  if (stat(rutaEnvio, &info) != 0 || siguiente <= 0 || siguiente > info.st_size)
    return false;
  if (siguiente == info.st_size)
  {
    if (unlink(rutaEnvio) != 0) return false;
    rutaEnvio[0] = '\0';
    return true;
  }

  char temporal[96];
  snprintf(temporal, sizeof(temporal), "%s/confirmado.tmp", DIRECTORIO);
  FILE *origen = fopen(rutaEnvio, "r");
  if (!origen) return false;
  FILE *destino = fopen(temporal, "w");
  if (!destino) { fclose(origen); return false; }

  bool ok = fseek(origen, siguiente, SEEK_SET) == 0;
  char bloque[512];
  while (ok)
  {
    size_t n = fread(bloque, 1, sizeof(bloque), origen);
    if (!n) { ok = !ferror(origen); break; }
    ok = fwrite(bloque, 1, n, destino) == n;
  }
  if (fclose(origen) != 0) ok = false;
  if (fflush(destino) != 0 || fsync(fileno(destino)) != 0) ok = false;
  if (fclose(destino) != 0) ok = false;

  // Reemplazo atómico: una interrupción previa conserva el respaldo original.
  if (ok && rename(temporal, rutaEnvio) == 0) return true;
  unlink(temporal);
  return false;
}

void consultarMemoria(size_t &total, size_t &usado)
{
  total = LittleFS.totalBytes();
  usado = LittleFS.usedBytes();
}

// Solo reconoce los nombres generados por respaldarMedicion: XXXXXXXX-XXXXXXXX.csv.
static bool nombreRespaldo(const char *nombre)
{
  if (strlen(nombre) != 21 || nombre[8] != '-' || strcmp(nombre + 17, ".csv") != 0)
    return false;
  for (int i = 0; i < 17; ++i)
    if (i != 8 && !isxdigit((unsigned char)nombre[i])) return false;
  return true;
}

bool borrarRespaldos(unsigned long &eliminados, unsigned long &fallidos)
{
  eliminados = 0;
  fallidos = 0;
  // Invalida la posición de lectura, pero conserva el arranque, la secuencia y la hora.
  rutaEnvio[0] = '\0';
  siguiente = 0;
  referenciaEnvio = 0;

  // Repite el recorrido si hubo eliminaciones, por si el directorio cambió al borrar.
  // La última vuelta comprueba que no queden archivos pendientes o informa los fallos.
  while (true)
  {
    DIR *dir = opendir(DIRECTORIO);
    if (!dir) return false;

    unsigned long eliminadosVuelta = 0;
    fallidos = 0;
    bool recorridoCompleto = true;
    while (true)
    {
      errno = 0;
      dirent *entrada = readdir(dir);
      if (!entrada)
      {
        recorridoCompleto = errno == 0;
        break;
      }
      const char *nombre = entrada->d_name;
      if (!nombreRespaldo(nombre)) continue;
      char ruta[96];
      snprintf(ruta, sizeof(ruta), "%s/%.21s", DIRECTORIO, nombre);
      struct stat info;
      if (stat(ruta, &info) != 0 || !S_ISREG(info.st_mode) || unlink(ruta) != 0)
        ++fallidos;
      else
      {
        ++eliminados;
        ++eliminadosVuelta;
      }
      delay(1);
    }
    if (closedir(dir) != 0 || !recorridoCompleto) return false;
    if (!eliminadosVuelta) return true;
  }
}
