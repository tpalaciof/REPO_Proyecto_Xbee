#include <Arduino.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// Configuración del nodo.
const char CODIGO_ESTACION[] = "667";
const bool LEVEL = false;
const bool RAIN = true;
const unsigned long FRECUENCIA_ENVIO_MS = 5000; // 5 segundos.
const unsigned long ESPERA_RG15_MS = 1000;

// MB7388 analógico en AN0 (IN_AN1_V) de la GW rev. 1.2.
const int PIN_NIVEL = 15;
const unsigned int REFERENCIA_NIVEL_MV = 3300;
const unsigned int ADC_MIN_MV = 150;
const unsigned int ADC_MAX_MV = 2450;

// XBee del nodo en modo transparente (AP=0), con destino a la Raspberry.
const int PIN_RX_XBEE = 16;
const int PIN_TX_XBEE = 17;
const int PIN_XBEE_SLEEP = 23;
const int PIN_XBEE_RESET_KEY = 32;
const int PIN_EN_BOOST = 14;
HardwareSerial puertoXBee(2);

// RG-15 en el conector de lluvia de la GW.
const int PIN_RX_SENSOR_LLUV = 19;
const int PIN_TX_SENSOR_LLUV = 18;
HardwareSerial puertoSensor_lluv(1);

unsigned long tiempoAnteriorEnvio = 0;
unsigned long inicioConsultaLluvia = 0;
String bufferRG15 = "";
bool esperandoLluvia = false;

void enviarMedicion(const char *variable, double valor)
{
  char trama[128];
  snprintf(trama, sizeof(trama), "{\"%s\":%.10g,\"codigo\":\"%s\"}\n",
           variable, valor, CODIGO_ESTACION);

  puertoXBee.print(trama);
  Serial.print(trama); // Copia del JSON en el monitor USB.
}

double leerNivelMm()
{
  const unsigned int mv = analogReadMilliVolts(PIN_NIVEL);
  if (mv < ADC_MIN_MV || mv > ADC_MAX_MV)
    return -888.8;

  // MB7388 de 10 m: Vcc/1024 por 10 mm (ajustado a la entrada AN0).
  const long distancia = lround(1024.0 * mv / REFERENCIA_NIVEL_MV) * 10;
  return distancia >= 500 && distancia <= 9998 ? distancia : -888.8;
}

void enviarComandoRG15(const char *comando)
{
  puertoSensor_lluv.print(comando);
  puertoSensor_lluv.print('\n');
}

void recibirRG15()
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

void setup()
{
  Serial.begin(115200);

  pinMode(PIN_EN_BOOST, OUTPUT);
  digitalWrite(PIN_EN_BOOST, LOW); // Deshabilita el boost del módem en la UART compartida.
  pinMode(PIN_XBEE_RESET_KEY, INPUT); // Línea compartida en alta impedancia.
  pinMode(PIN_XBEE_SLEEP, OUTPUT);
  digitalWrite(PIN_XBEE_SLEEP, LOW); // Mantiene despierto el XBee.
  delay(250);
  puertoXBee.begin(9600, SERIAL_8N1, PIN_RX_XBEE, PIN_TX_XBEE);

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

  tiempoAnteriorEnvio = millis();
}

void loop()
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

  delay(1);
}

