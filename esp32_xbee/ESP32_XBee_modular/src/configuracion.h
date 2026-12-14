#pragma once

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

// RG-15 en el conector de lluvia de la GW.
const int PIN_RX_SENSOR_LLUV = 19;
const int PIN_TX_SENSOR_LLUV = 18;

// Respaldo de lecturas en la memoria flash del ESP32.
static const char DIRECTORIO[] = "/littlefs/xbee";
