#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#include "esp_log.h"
#include "esp_err.h"

#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"

#include "adc.h"
#include "calibracao_adc.h"

/*
 * MAPEAMENTO PARA ESP32-WROOM-32E / DEVKIT V1:
 * GPIO34 = ADC1_CHANNEL_6 = Sensor 01 - Umidade
 * GPIO32 = ADC1_CHANNEL_4 = Sensor 01 - Temperatura
 * GPIO35 = ADC1_CHANNEL_7 = Sensor 02 - Umidade
 * GPIO33 = ADC1_CHANNEL_5 = Sensor 02 - Temperatura
 * GPIO36 = ADC1_CHANNEL_0 = Sensor 03 - Umidade
 * GPIO39 = ADC1_CHANNEL_3 = Sensor 03 - Temperatura
 *
 * GPIO36 e GPIO39 sao entradas ADC1 (somente entrada).
 * Confirme que estao livres e que a placa e ESP32 classico.
 */

#define ADC_UNIT                ADC_UNIT_1
#define ADC_ATENUACAO           ADC_ATTEN_DB_12
#define ADC_RESOLUCAO           ADC_BITWIDTH_12

#define ADC_CANAL_S1_UMIDADE    ADC_CHANNEL_6
#define ADC_CANAL_S1_TEMP       ADC_CHANNEL_4
#define ADC_CANAL_S2_UMIDADE    ADC_CHANNEL_7
#define ADC_CANAL_S2_TEMP       ADC_CHANNEL_5
#define ADC_CANAL_S3_UMIDADE    ADC_CHANNEL_0
#define ADC_CANAL_S3_TEMP       ADC_CHANNEL_3

/*
 * Valores provisórios dos shunts.
 * O código antigo usava 120 ohms nos dois canais.
 * Ajuste cada macro para o valor REAL instalado em cada entrada.
 */
#define SHUNT_S1_UMIDADE_OHM    120.0f
#define SHUNT_S1_TEMP_OHM       120.0f
#define SHUNT_S2_UMIDADE_OHM    120.0f
#define SHUNT_S2_TEMP_OHM       120.0f
#define SHUNT_S3_UMIDADE_OHM    120.0f
#define SHUNT_S3_TEMP_OHM       120.0f

/*
 * FILTRO REFORCADO:
 * 7 blocos x 64 leituras por canal.
 * A mediana dos blocos elimina picos isolados.
 * O EMA adaptativo suaviza variacoes pequenas sem atrasar tanto
 * quando a corrente realmente muda.
 */
#define NUM_AMOSTRAS            64
#define NUM_MEDIANA             7
#define ZONA_MORTA_RAW          1.5f
#define EMA_ALPHA_SUAVE         0.06f
#define EMA_ALPHA_MEDIO         0.12f
#define EMA_ALPHA_RAPIDO        0.30f
#define EMA_LIMIAR_MEDIO_RAW    8.0f
#define EMA_LIMIAR_RAPIDO_RAW   30.0f

#define CORRENTE_MIN_MA         4.0f
#define CORRENTE_MAX_MA         20.0f
#define TEMP_MIN_C              (-40.0f)

/* Faixa de temperatura individual por sensor. */
#define TEMP_MAX_SENSOR1_C      100.0f
#define TEMP_MAX_SENSOR2_C      100.0f
#define TEMP_MAX_SENSOR3_C      125.0f

static const char *TAG = "ADC";

static adc_oneshot_unit_handle_t adc_handle;
static adc_cali_handle_t calibracao_handle;
static bool calibracao_ativa = false;

/* Um filtro e um estado independentes para cada canal. */
static float filtro_raw[6] = {0};
static bool filtro_iniciado[6] = {false};

static void adc_calibracao_inicializar(void)
{
    adc_cali_line_fitting_config_t configuracao = {
        .unit_id = ADC_UNIT,
        .atten = ADC_ATENUACAO,
        .bitwidth = ADC_RESOLUCAO
    };

    esp_err_t resultado = adc_cali_create_scheme_line_fitting(
        &configuracao,
        &calibracao_handle
    );

    if (resultado == ESP_OK) {
        calibracao_ativa = true;
        ESP_LOGI(TAG, "Calibracao ADC ativada.");
    } else {
        calibracao_ativa = false;
        ESP_LOGW(TAG, "Calibracao ADC indisponivel; usando conversao aproximada.");
    }
}

esp_err_t adc_inicializar(void)
{
    adc_oneshot_unit_init_cfg_t configuracao_unidade = {
        .unit_id = ADC_UNIT,
        .ulp_mode = ADC_ULP_MODE_DISABLE
    };

    esp_err_t resultado = adc_oneshot_new_unit(
        &configuracao_unidade,
        &adc_handle
    );

    if (resultado != ESP_OK) {
        ESP_LOGE(TAG, "Erro ao inicializar unidade ADC: %s",
                 esp_err_to_name(resultado));
        return resultado;
    }

    adc_oneshot_chan_cfg_t configuracao_canal = {
        .atten = ADC_ATENUACAO,
        .bitwidth = ADC_RESOLUCAO
    };

    const adc_channel_t canais[6] = {
        ADC_CANAL_S1_UMIDADE,
        ADC_CANAL_S1_TEMP,
        ADC_CANAL_S2_UMIDADE,
        ADC_CANAL_S2_TEMP,
        ADC_CANAL_S3_UMIDADE,
        ADC_CANAL_S3_TEMP
    };

    for (int i = 0; i < 6; i++) {
        resultado = adc_oneshot_config_channel(
            adc_handle,
            canais[i],
            &configuracao_canal
        );

        if (resultado != ESP_OK) {
            ESP_LOGE(TAG, "Erro configurando canal ADC %d: %s",
                     (int)canais[i], esp_err_to_name(resultado));
            return resultado;
        }
    }

    adc_calibracao_inicializar();

    ESP_LOGI(TAG,
             "ADC configurado para 6 canais. Filtro: mediana de 7 blocos x 64 amostras + EMA adaptativo.");
    ESP_LOGW(TAG,
             "O mapeamento atual ainda utiliza GPIO36 e GPIO39; confirme a disponibilidade fisica na placa.");

    return ESP_OK;
}

static void ordenar_amostras(int *valores, int quantidade)
{
    for (int i = 0; i < quantidade - 1; i++) {
        for (int j = i + 1; j < quantidade; j++) {
            if (valores[j] < valores[i]) {
                int temporario = valores[i];
                valores[i] = valores[j];
                valores[j] = temporario;
            }
        }
    }
}

static esp_err_t adc_ler_filtrado(adc_channel_t canal, float *resultado)
{
    if (resultado == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    int amostras[NUM_MEDIANA];
    int leitura = 0;
    int64_t soma = 0;

    /* Descarta algumas leituras após a troca de canal. */
    for (int i = 0; i < 5; i++) {
        esp_err_t erro = adc_oneshot_read(adc_handle, canal, &leitura);
        if (erro != ESP_OK) {
            return erro;
        }
    }

    /* Sete medias independentes de 64 amostras. */
    for (int bloco = 0; bloco < NUM_MEDIANA; bloco++) {
        soma = 0;

        for (int i = 0; i < NUM_AMOSTRAS; i++) {
            esp_err_t erro = adc_oneshot_read(adc_handle, canal, &leitura);
            if (erro != ESP_OK) {
                return erro;
            }
            soma += leitura;
        }

        amostras[bloco] =
            (int)((float)soma / (float)NUM_AMOSTRAS + 0.5f);
    }

    ordenar_amostras(amostras, NUM_MEDIANA);
    *resultado = (float)amostras[NUM_MEDIANA / 2];

    return ESP_OK;
}

static float aplicar_filtro_ema(
    float leitura,
    float *valor_filtrado,
    bool *iniciado
)
{
    if (!(*iniciado)) {
        *valor_filtrado = leitura;
        *iniciado = true;
        return *valor_filtrado;
    }

    float diferenca = leitura - *valor_filtrado;
    float modulo_diferenca = (diferenca >= 0.0f)
                           ? diferenca
                           : -diferenca;

    /* Ignora pequenas variacoes de aproximadamente 1 a 2 contagens ADC. */
    if (modulo_diferenca <= ZONA_MORTA_RAW) {
        return *valor_filtrado;
    }

    /* Filtragem forte para ruido pequeno e resposta rapida para mudancas reais. */
    float alpha;

    if (modulo_diferenca <= EMA_LIMIAR_MEDIO_RAW) {
        alpha = EMA_ALPHA_SUAVE;
    } else if (modulo_diferenca <= EMA_LIMIAR_RAPIDO_RAW) {
        alpha = EMA_ALPHA_MEDIO;
    } else {
        alpha = EMA_ALPHA_RAPIDO;
    }

    *valor_filtrado += alpha * diferenca;
    return *valor_filtrado;
}

static esp_err_t adc_raw_para_tensao_mv(int raw, int *tensao_mv)
{
    if (tensao_mv == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    if (calibracao_ativa) {
        return adc_cali_raw_to_voltage(
            calibracao_handle,
            raw,
            tensao_mv
        );
    }

    /* Aproximacao de reserva; a calibracao e preferivel. */
    *tensao_mv = (raw * 3300) / 4095;
    return ESP_OK;
}

static esp_err_t adc_converter_medicao(
    float raw_filtrado,
    float resistor_shunt_ohm,
    const adc_calibracao_corrente_t *calibracao_corrente,
    float temperatura_maxima_c,
    medicao_t *medicao
)
{
    if (medicao == NULL ||
        calibracao_corrente == NULL ||
        resistor_shunt_ohm <= 0.0f ||
        temperatura_maxima_c <= TEMP_MIN_C) {
        return ESP_ERR_INVALID_ARG;
    }

    int raw = (int)(raw_filtrado + 0.5f);
    int tensao_mv = 0;

    esp_err_t erro = adc_raw_para_tensao_mv(raw, &tensao_mv);
    if (erro != ESP_OK) {
        return erro;
    }

    /*
     * A tensao permanece como medida pelo ADC com a calibracao interna
     * do ESP-IDF. A corrente recebe a correcao individual obtida com o
     * ISOCAL MCS-10 (regressao linear de 4, 12 e 20 mA).
     */
    medicao->tensao_v = (float)tensao_mv / 1000.0f;

    float corrente_bruta_ma =
        (medicao->tensao_v * 1000.0f) / resistor_shunt_ohm;

    medicao->corrente_ma =
        (corrente_bruta_ma * calibracao_corrente->ganho) +
        calibracao_corrente->offset_ma;

    medicao->leitura_raw = raw;

    /* Preenche as duas grandezas; cada canal usa a que lhe corresponde. */
    float percentual =
        ((medicao->corrente_ma - CORRENTE_MIN_MA) /
         (CORRENTE_MAX_MA - CORRENTE_MIN_MA)) * 100.0f;

    if (percentual < 0.0f) percentual = 0.0f;
    if (percentual > 100.0f) percentual = 100.0f;
    medicao->porcentagem = percentual;

    medicao->temperatura_c =
        TEMP_MIN_C +
        ((medicao->corrente_ma - CORRENTE_MIN_MA) /
         (CORRENTE_MAX_MA - CORRENTE_MIN_MA)) *
        (temperatura_maxima_c - TEMP_MIN_C);

    if (medicao->temperatura_c < TEMP_MIN_C) {
        medicao->temperatura_c = TEMP_MIN_C;
    }
    if (medicao->temperatura_c > temperatura_maxima_c) {
        medicao->temperatura_c = temperatura_maxima_c;
    }

    return ESP_OK;
}

static esp_err_t adc_ler_um_canal(
    adc_channel_t canal,
    int indice_filtro,
    float shunt_ohm,
    const adc_calibracao_corrente_t *calibracao_corrente,
    float temperatura_maxima_c,
    medicao_t *medicao
)
{
    float raw = 0.0f;

    esp_err_t resultado = adc_ler_filtrado(canal, &raw);
    if (resultado != ESP_OK) {
        return resultado;
    }

    raw = aplicar_filtro_ema(
        raw,
        &filtro_raw[indice_filtro],
        &filtro_iniciado[indice_filtro]
    );

    return adc_converter_medicao(
        raw,
        shunt_ohm,
        calibracao_corrente,
        temperatura_maxima_c,
        medicao
    );
}

esp_err_t adc_ler_medicoes(
    medicao_t *sensor1_umidade,
    medicao_t *sensor1_temperatura,
    medicao_t *sensor2_umidade,
    medicao_t *sensor2_temperatura,
    medicao_t *sensor3_umidade,
    medicao_t *sensor3_temperatura
)
{
    if (sensor1_umidade == NULL ||
        sensor1_temperatura == NULL ||
        sensor2_umidade == NULL ||
        sensor2_temperatura == NULL ||
        sensor3_umidade == NULL ||
        sensor3_temperatura == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t resultado;

    resultado = adc_ler_um_canal(
        ADC_CANAL_S1_UMIDADE, 0, SHUNT_S1_UMIDADE_OHM,
        &ADC_CALIBRACOES[ADC_CAL_S1_UMIDADE],
        TEMP_MAX_SENSOR1_C, sensor1_umidade
    );
    if (resultado != ESP_OK) return resultado;

    resultado = adc_ler_um_canal(
        ADC_CANAL_S1_TEMP, 1, SHUNT_S1_TEMP_OHM,
        &ADC_CALIBRACOES[ADC_CAL_S1_TEMPERATURA],
        TEMP_MAX_SENSOR1_C, sensor1_temperatura
    );
    if (resultado != ESP_OK) return resultado;

    resultado = adc_ler_um_canal(
        ADC_CANAL_S2_UMIDADE, 2, SHUNT_S2_UMIDADE_OHM,
        &ADC_CALIBRACOES[ADC_CAL_S2_UMIDADE],
        TEMP_MAX_SENSOR2_C, sensor2_umidade
    );
    if (resultado != ESP_OK) return resultado;

    resultado = adc_ler_um_canal(
        ADC_CANAL_S2_TEMP, 3, SHUNT_S2_TEMP_OHM,
        &ADC_CALIBRACOES[ADC_CAL_S2_TEMPERATURA],
        TEMP_MAX_SENSOR2_C, sensor2_temperatura
    );
    if (resultado != ESP_OK) return resultado;

    resultado = adc_ler_um_canal(
        ADC_CANAL_S3_UMIDADE, 4, SHUNT_S3_UMIDADE_OHM,
        &ADC_CALIBRACOES[ADC_CAL_S3_UMIDADE],
        TEMP_MAX_SENSOR3_C, sensor3_umidade
    );
    if (resultado != ESP_OK) return resultado;

    resultado = adc_ler_um_canal(
        ADC_CANAL_S3_TEMP, 5, SHUNT_S3_TEMP_OHM,
        &ADC_CALIBRACOES[ADC_CAL_S3_TEMPERATURA],
        TEMP_MAX_SENSOR3_C, sensor3_temperatura
    );
    if (resultado != ESP_OK) return resultado;

    return ESP_OK;
}
