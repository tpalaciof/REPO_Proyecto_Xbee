#include <Arduino.h>
#include "modules/respaldo.h"
#include "modules/xbee.h"
#include "modules/sensores.h"
#include "modules/monitorSerial.h"

void setup()
{
  Serial.begin(115200);
  iniciarXBee();

  while (!iniciarRespaldo())
  {
    Serial.println("Respaldo XBee no disponible. Revise la partición de datos.");
    delay(5000);
  }

  iniciarSensores();

  Serial.println("Monitor USB: escriba VER y pulse Enter para consultar las mediciones pendientes.");
  atenderXBee();
  iniciarIntervaloSensores();
}

void loop()
{
  atenderXBee();
  atenderMonitorSerial();
  atenderSensores();
  delay(1);
}
