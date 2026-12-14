#include "sensores.h"
#include "xbee.h"
#include "../configuracion.h"
#include <Arduino.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static HardwareSerial puertoSensor_lluv(1);

static unsigned long tiempoAnteriorEnvio = 0;
static unsigned long inicioConsultaLluvia = 0;
static String bufferRG15 = "";
static bool esperandoLluvia = false;

static double leerNivelMm()
{
  const unsigned int mv = analogReadMilliVolts(PIN_NIVEL);
  if (mv < ADC_MIN_MV || mv > ADC_MAX_MV)
    return -888.8;

  // MB7388 de 10 m: Vcc/1024 por 10 mm (ajustado a la entrada AN0).
  const long distancia = lround(1024.0 * mv / REFERENCIA_NIVEL_MV) * 10;
  return distancia >= 500 && distancia <= 9998 ? distancia : -888.8;
}

static void enviarComandoRG15(const char *comando)
{
  puertoSensor_lluv.print(comando);
  puertoSensor_lluv.print('\n');
}

static void recibirRG15()
{
  while (puertoSensor_lluv.available())
  {
    char caracter = puertoSensor_lluv.read();

    if (caracter == '\n')
    {
      bufferRG15.trim();
      double lluvia;
      char unidad[5] = "";

      // Acc es la precipitación adicional desde el último mensaje, en mm.
      // No se envían EventAcc, TotalAcc ni RInt.
      if (esperandoLluvia &&
          sscanf(bufferRG15.c_str(), "Acc %lf %4s", &lluvia, unidad) == 2 &&
          (strcmp(unidad, "mm,") == 0 || strcmp(unidad, "mm") == 0) &&
          isfinite(lluvia) && lluvia >= 0)
      {
        enviarMedicion("precipitacion", lluvia);
        esperandoLluvia = false;
      }

      bufferRG15 = "";
    }
    else if (caracter != '\r')
    {
      if (bufferRG15.length() < 160)
      {
        bufferRG15 += caracter;
      }
      else
      {
        bufferRG15 = "";
      }
    }
  }
}

void iniciarSensores()
{
  if (LEVEL)
    analogSetPinAttenuation(PIN_NIVEL, ADC_11db);

  if (RAIN)
  {
    puertoSensor_lluv.begin(9600, SERIAL_8N1, PIN_RX_SENSOR_LLUV, PIN_TX_SENSOR_LLUV);
    delay(1000);
    enviarComandoRG15("M"); // Unidades métricas: mm.
    delay(200);
    enviarComandoRG15("H"); // Alta resolución.
    delay(200);
    enviarComandoRG15("P"); // Responder solamente cuando se solicita una lectura.
    delay(200);
    recibirRG15();
  }
}

void iniciarIntervaloSensores()
{
  tiempoAnteriorEnvio = millis();
}

void atenderSensores()
{
  if (RAIN)
  {
    recibirRG15();
  }

  unsigned long tiempoActual = millis();

  if (esperandoLluvia && tiempoActual - inicioConsultaLluvia >= ESPERA_RG15_MS)
  {
    // -999 indica que no se obtuvo una lectura de lluvia válida.
    enviarMedicion("precipitacion", -999);
    esperandoLluvia = false;
    bufferRG15 = "";
  }

  if (tiempoActual - tiempoAnteriorEnvio >= FRECUENCIA_ENVIO_MS)
  {
    tiempoAnteriorEnvio = tiempoActual;

    if (LEVEL)
      enviarMedicion("nivel", leerNivelMm());

    if (RAIN && !esperandoLluvia)
    {
      bufferRG15 = "";
      enviarComandoRG15("R");
      inicioConsultaLluvia = tiempoActual;
      esperandoLluvia = true;
    }
  }
}
