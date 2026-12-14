#include "xbee.h"
#include "respaldo.h"
#include "monitorSerial.h"
#include "../configuracion.h"
#include <Arduino.h>
#include <esp_timer.h>
#include <stdio.h>
#include <string.h>
#include <inttypes.h>

static HardwareSerial puertoXBee(2);

// El contador continúa aunque el enlace esté caído. El desfase lo convierte a Unix ms.
static bool horaValida = false;
static int64_t desfaseMs = 0;
static char idEnviado[18] = "";
static char tramaEnviada[192];
static char respuesta[96];
static size_t recibidos = 0;
static int64_t proximoEnvio = 0;

static int64_t contadorMs()
{
  return esp_timer_get_time() / 1000;
}

void iniciarXBee()
{
  pinMode(PIN_EN_BOOST, OUTPUT);
  digitalWrite(PIN_EN_BOOST, LOW); // Deshabilita el boost del módem en la UART compartida.
  pinMode(PIN_XBEE_RESET_KEY, INPUT); // Línea compartida en alta impedancia.
  pinMode(PIN_XBEE_SLEEP, OUTPUT);
  digitalWrite(PIN_XBEE_SLEEP, LOW); // Mantiene despierto el XBee.
  delay(250);
  puertoXBee.begin(9600, SERIAL_8N1, PIN_RX_XBEE, PIN_TX_XBEE);
}

void enviarMedicion(const char *variable, double valor)
{
  const int64_t contador = contadorMs();
  const int64_t marca = horaValida ? desfaseMs + contador : -(contador + 1);
  char id[18];
  if (!respaldarMedicion(variable, valor, CODIGO_ESTACION, marca, id))
    Serial.println("No se pudo guardar la medición XBee. Revise el espacio disponible.");
  else
  {
    char valorTexto[32];
    snprintf(valorTexto, sizeof(valorTexto), "%.10g", valor);
    imprimirMedicionUSB("[GUARDADA]", variable, valorTexto, CODIGO_ESTACION,
                        id, marca, horaValida, desfaseMs);
  }
}

// Después de un borrado manual no se debe retransmitir una trama eliminada.
void reiniciarEnvioPendiente()
{
  idEnviado[0] = '\0';
  tramaEnviada[0] = '\0';
  proximoEnvio = 0;
}

void atenderXBee()
{
  while (puertoXBee.available())
  {
    char c = puertoXBee.read();
    if (c != '\n')
    {
      if (recibidos < sizeof(respuesta) - 1) respuesta[recibidos++] = c;
      continue;
    }
    respuesta[recibidos] = '\0';
    recibidos = 0;
    int64_t hora;
    int fin = 0;
    char id[18];
    if (!horaValida && sscanf(respuesta, "{\"hora\":%" SCNd64 "}%n", &hora, &fin) == 1
        && fin && !respuesta[fin] && hora > 0)
    {
      const int64_t desfase = hora - contadorMs();
      if (guardarReferencia(desfase))
      {
        desfaseMs = desfase;
        horaValida = true;
        proximoEnvio = 0;
      }
    }
    else if (horaValida && sscanf(respuesta, "{\"ack\":\"%17[0-9A-F-]\",\"hora\":%" SCNd64 "}%n",
                                   id, &hora, &fin) == 2 && fin && !respuesta[fin] && hora > 0
             && strcmp(id, idEnviado) == 0)
    {
      desfaseMs = hora - contadorMs();
      if (confirmarPendiente())
      {
        idEnviado[0] = '\0';
        proximoEnvio = 0;
      }
      else
        Serial.println("No se pudo eliminar la medición confirmada del respaldo.");

    }
  }

  int64_t ahora = contadorMs();
  if (ahora < proximoEnvio) return;
  proximoEnvio = ahora + 3000;
  if (!horaValida)
    puertoXBee.print("{\"pedir\":\"hora\"}\n");
  else
  {
    if (!idEnviado[0] && !leerPendiente(tramaEnviada, sizeof(tramaEnviada), idEnviado))
    {
      idEnviado[0] = '\0';
      proximoEnvio = ahora + 200;
      return;
    }
    puertoXBee.print(tramaEnviada);
    Serial.print("[XBEE] ");
    Serial.print(tramaEnviada); // Copia del JSON en el monitor USB.
  }
}
