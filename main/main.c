
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "nvs_flash.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_wifi.h"
#include "mqtt_client.h"

#include "adc.h"

// =====================================================
// CONFIGURACOES
// =====================================================

#define WIFI_SSID           "CLIP-2.4GHZ"
#define WIFI_PASSWORD       "StEa#89lY@29AuT"

#define MQTT_BROKER_URI     "mqtt://172.16.1.55:1883"
#define MQTT_USER           "medidor"
#define MQTT_PASSWORD       "4498"

#define MQTT_TOPIC          "medidor/esp32/telemetria"

#define TEMPO_ENVIO_MS      1000

static const char *TAG = "MEDIDOR_WIFI";

// =====================================================
// VARIAVEIS GLOBAIS
// =====================================================

static esp_mqtt_client_handle_t cliente_mqtt = NULL;

static bool mqtt_iniciado = false;
static volatile bool mqtt_conectado = false;

// =====================================================
// EVENTOS MQTT
// =====================================================

static void mqtt_event_handler(
    void *handler_args,
    esp_event_base_t base,
    int32_t event_id,
    void *event_data
)
{
    switch ((esp_mqtt_event_id_t)event_id)
    {
        case MQTT_EVENT_CONNECTED:

            mqtt_conectado = true;

            ESP_LOGI(TAG, "MQTT conectado!");

            break;

        case MQTT_EVENT_DISCONNECTED:

            mqtt_conectado = false;

            ESP_LOGW(TAG, "MQTT desconectado!");

            break;

        case MQTT_EVENT_ERROR:

            ESP_LOGE(TAG, "Erro na comunicacao MQTT!");

            break;

        default:

            break;
    }
}

// =====================================================
// INICIALIZACAO MQTT
// =====================================================

static esp_err_t MQTT_Init(void)
{
    esp_mqtt_client_config_t configuracao = {
        .broker.address.uri = MQTT_BROKER_URI,

        .credentials.username = MQTT_USER,

        .credentials.authentication.password = MQTT_PASSWORD,

        .credentials.client_id = "ESP32_MEDIDOR"
    };

    cliente_mqtt = esp_mqtt_client_init(&configuracao);

    if (cliente_mqtt == NULL)
    {
        ESP_LOGE(TAG, "Falha ao criar cliente MQTT!");

        return ESP_FAIL;
    }

    ESP_ERROR_CHECK(
        esp_mqtt_client_register_event(
            cliente_mqtt,
            ESP_EVENT_ANY_ID,
            mqtt_event_handler,
            NULL
        )
    );

    esp_err_t resultado = esp_mqtt_client_start(cliente_mqtt);

    if (resultado == ESP_OK)
    {
        ESP_LOGI(TAG, "Cliente MQTT iniciado!");
    }

    return resultado;
}

// =====================================================
// PUBLICACAO MQTT - SEIS CANAIS
// =====================================================

static void MQTT_Publicar(
    medicao_t *sensor1_umidade,
    medicao_t *sensor1_temperatura,
    medicao_t *sensor2_umidade,
    medicao_t *sensor2_temperatura,
    medicao_t *sensor3_umidade,
    medicao_t *sensor3_temperatura
)
{
    if (cliente_mqtt == NULL || !mqtt_conectado) return;

    char mensagem[1800];

    snprintf(mensagem, sizeof(mensagem),
        "{"
          "\"sensor1\":{"
            "\"umidade\":{\"raw\":%d,\"tensao_v\":%.3f,\"corrente_ma\":%.3f,\"porcentagem\":%.2f},"
            "\"temperatura\":{\"raw\":%d,\"tensao_v\":%.3f,\"corrente_ma\":%.3f,\"temperatura_c\":%.2f}"
          "},"
          "\"sensor2\":{"
            "\"umidade\":{\"raw\":%d,\"tensao_v\":%.3f,\"corrente_ma\":%.3f,\"porcentagem\":%.2f},"
            "\"temperatura\":{\"raw\":%d,\"tensao_v\":%.3f,\"corrente_ma\":%.3f,\"temperatura_c\":%.2f}"
          "},"
          "\"sensor3\":{"
            "\"umidade\":{\"raw\":%d,\"tensao_v\":%.3f,\"corrente_ma\":%.3f,\"porcentagem\":%.2f},"
            "\"temperatura\":{\"raw\":%d,\"tensao_v\":%.3f,\"corrente_ma\":%.3f,\"temperatura_c\":%.2f}"
          "}"
        "}",
        sensor1_umidade->leitura_raw, sensor1_umidade->tensao_v,
        sensor1_umidade->corrente_ma, sensor1_umidade->porcentagem,
        sensor1_temperatura->leitura_raw, sensor1_temperatura->tensao_v,
        sensor1_temperatura->corrente_ma, sensor1_temperatura->temperatura_c,
        sensor2_umidade->leitura_raw, sensor2_umidade->tensao_v,
        sensor2_umidade->corrente_ma, sensor2_umidade->porcentagem,
        sensor2_temperatura->leitura_raw, sensor2_temperatura->tensao_v,
        sensor2_temperatura->corrente_ma, sensor2_temperatura->temperatura_c,
        sensor3_umidade->leitura_raw, sensor3_umidade->tensao_v,
        sensor3_umidade->corrente_ma, sensor3_umidade->porcentagem,
        sensor3_temperatura->leitura_raw, sensor3_temperatura->tensao_v,
        sensor3_temperatura->corrente_ma, sensor3_temperatura->temperatura_c
    );

    int resultado = esp_mqtt_client_publish(
        cliente_mqtt, MQTT_TOPIC, mensagem, 0, 1, 0
    );

    if (resultado >= 0)
        ESP_LOGI(TAG, "Seis medicoes publicadas via MQTT!");
    else
        ESP_LOGE(TAG, "Falha ao publicar MQTT!");
}

// =====================================================
// EVENTOS WIFI
// =====================================================

static void wifi_event_handler(
    void *arg,
    esp_event_base_t event_base,
    int32_t event_id,
    void *event_data
)
{
    if (event_base == WIFI_EVENT)
    {
        switch (event_id)
        {
            case WIFI_EVENT_STA_START:

                ESP_LOGI(TAG, "Conectando ao Wi-Fi...");

                esp_wifi_connect();

                break;

            case WIFI_EVENT_STA_DISCONNECTED:

                ESP_LOGW(TAG, "Wi-Fi desconectado!");

                mqtt_conectado = false;

                esp_wifi_connect();

                break;

            default:

                break;
        }
    }

    else if (
        event_base == IP_EVENT &&
        event_id == IP_EVENT_STA_GOT_IP
    )
    {
        ip_event_got_ip_t *evento =
            (ip_event_got_ip_t *)event_data;

        ESP_LOGI(
            TAG,
            "Wi-Fi conectado! IP: " IPSTR,
            IP2STR(&evento->ip_info.ip)
        );

        if (!mqtt_iniciado)
        {
            esp_err_t resultado = MQTT_Init();

            if (resultado == ESP_OK)
            {
                mqtt_iniciado = true;
            }
            else
            {
                ESP_LOGE(TAG, "Nao foi possivel iniciar MQTT!");
            }
        }
    }
}

// =====================================================
// INICIALIZACAO WIFI
// =====================================================

static esp_err_t WIFI_Init(void)
{
    ESP_ERROR_CHECK(esp_netif_init());

    ESP_ERROR_CHECK(esp_event_loop_create_default());

    esp_netif_create_default_wifi_sta();

    wifi_init_config_t configuracao_wifi =
        WIFI_INIT_CONFIG_DEFAULT();

    ESP_ERROR_CHECK(
        esp_wifi_init(&configuracao_wifi)
    );

    ESP_ERROR_CHECK(
        esp_event_handler_register(
            WIFI_EVENT,
            ESP_EVENT_ANY_ID,
            wifi_event_handler,
            NULL
        )
    );

    ESP_ERROR_CHECK(
        esp_event_handler_register(
            IP_EVENT,
            IP_EVENT_STA_GOT_IP,
            wifi_event_handler,
            NULL
        )
    );

    wifi_config_t configuracao = {
        .sta = {
            .threshold.authmode = WIFI_AUTH_WPA2_PSK
        }
    };

    snprintf(
        (char *)configuracao.sta.ssid,
        sizeof(configuracao.sta.ssid),
        "%s",
        WIFI_SSID
    );

    snprintf(
        (char *)configuracao.sta.password,
        sizeof(configuracao.sta.password),
        "%s",
        WIFI_PASSWORD
    );

    ESP_ERROR_CHECK(
        esp_wifi_set_mode(WIFI_MODE_STA)
    );

    ESP_ERROR_CHECK(
        esp_wifi_set_config(
            WIFI_IF_STA,
            &configuracao
        )
    );

    ESP_ERROR_CHECK(
        esp_wifi_start()
    );

    ESP_LOGI(TAG, "Wi-Fi inicializado!");

    return ESP_OK;
}

// =====================================================
// FUNCAO PRINCIPAL
// =====================================================

void app_main(void)
{
    ESP_LOGI(TAG, "==================================");
    ESP_LOGI(TAG, "       MEDIDOR 4-20 mA");
    ESP_LOGI(TAG, "       SEIS CANAIS");
    ESP_LOGI(TAG, "==================================");

    // -------------------------------------------------
    // INICIALIZA NVS
    // -------------------------------------------------

    esp_err_t resultado = nvs_flash_init();

    if (
        resultado == ESP_ERR_NVS_NO_FREE_PAGES ||
        resultado == ESP_ERR_NVS_NEW_VERSION_FOUND
    )
    {
        ESP_ERROR_CHECK(nvs_flash_erase());

        resultado = nvs_flash_init();
    }

    ESP_ERROR_CHECK(resultado);

    // -------------------------------------------------
    // INICIALIZA ADC
    // -------------------------------------------------

    ESP_LOGI(TAG, "Inicializando ADC...");

    ESP_ERROR_CHECK(adc_inicializar());

    ESP_LOGI(TAG, "ADC pronto!");

    // -------------------------------------------------
    // INICIALIZA WIFI
    // -------------------------------------------------

    ESP_LOGI(TAG, "Inicializando Wi-Fi...");

    ESP_ERROR_CHECK(WIFI_Init());

    // -------------------------------------------------
    // ESTRUTURAS DAS QUATRO MEDICOES
    // -------------------------------------------------

    medicao_t sensor1_umidade = {0};

    medicao_t sensor1_temperatura = {0};

    medicao_t sensor2_umidade = {0};

    medicao_t sensor2_temperatura = {0};

    medicao_t sensor3_umidade = {0};

    medicao_t sensor3_temperatura = {0};

    // -------------------------------------------------
    // LOOP PRINCIPAL
    // -------------------------------------------------

    while (1)
    {
        resultado = adc_ler_medicoes(
            &sensor1_umidade,
            &sensor1_temperatura,
            &sensor2_umidade,
            &sensor2_temperatura,
            &sensor3_umidade,
            &sensor3_temperatura
        );

        if (resultado == ESP_OK)
        {
            // =========================================
            // SENSOR 01 - UMIDADE
            // =========================================

            ESP_LOGI(TAG, "========== SENSOR 01 ==========");

            ESP_LOGI(
                TAG,
                "UMIDADE: %.2f %%",
                sensor1_umidade.porcentagem
            );

            ESP_LOGI(
                TAG,
                "Umidade - Tensao: %.3f V",
                sensor1_umidade.tensao_v
            );

            ESP_LOGI(
                TAG,
                "Umidade - Corrente: %.3f mA",
                sensor1_umidade.corrente_ma
            );

            // =========================================
            // SENSOR 01 - TEMPERATURA
            // =========================================

            ESP_LOGI(
                TAG,
                "TEMPERATURA: %.2f C",
                sensor1_temperatura.temperatura_c
            );

            ESP_LOGI(
                TAG,
                "Temperatura - Tensao: %.3f V",
                sensor1_temperatura.tensao_v
            );

            ESP_LOGI(
                TAG,
                "Temperatura - Corrente: %.3f mA",
                sensor1_temperatura.corrente_ma
            );

            // =========================================
            // SENSOR 02 - UMIDADE
            // =========================================

            ESP_LOGI(TAG, "========== SENSOR 02 ==========");

            ESP_LOGI(
                TAG,
                "UMIDADE: %.2f %%",
                sensor2_umidade.porcentagem
            );

            ESP_LOGI(
                TAG,
                "Umidade - Tensao: %.3f V",
                sensor2_umidade.tensao_v
            );

            ESP_LOGI(
                TAG,
                "Umidade - Corrente: %.3f mA",
                sensor2_umidade.corrente_ma
            );

            // =========================================
            // SENSOR 02 - TEMPERATURA
            // =========================================

            ESP_LOGI(
                TAG,
                "TEMPERATURA: %.2f C",
                sensor2_temperatura.temperatura_c
            );

            ESP_LOGI(
                TAG,
                "Temperatura - Tensao: %.3f V",
                sensor2_temperatura.tensao_v
            );

            ESP_LOGI(
                TAG,
                "Temperatura - Corrente: %.3f mA",
                sensor2_temperatura.corrente_ma
            );

            // =========================================
            // SENSOR 03 - UMIDADE E TEMPERATURA
            // =========================================
            ESP_LOGI(TAG, "========== SENSOR 03 ==========");
            ESP_LOGI(TAG, "UMIDADE: %.2f %% | %.3f V | %.3f mA",
                     sensor3_umidade.porcentagem,
                     sensor3_umidade.tensao_v,
                     sensor3_umidade.corrente_ma);
            ESP_LOGI(TAG, "TEMPERATURA: %.2f C | %.3f V | %.3f mA",
                     sensor3_temperatura.temperatura_c,
                     sensor3_temperatura.tensao_v,
                     sensor3_temperatura.corrente_ma);

            // =========================================
            // PUBLICACAO MQTT
            // =========================================

            MQTT_Publicar(
                &sensor1_umidade,
                &sensor1_temperatura,
                &sensor2_umidade,
                &sensor2_temperatura,
                &sensor3_umidade,
                &sensor3_temperatura
            );
        }
        else
        {
            ESP_LOGE(
                TAG,
                "Erro na leitura ADC: %s",
                esp_err_to_name(resultado)
            );
        }

        vTaskDelay(
            pdMS_TO_TICKS(TEMPO_ENVIO_MS)
        );
    }
}
