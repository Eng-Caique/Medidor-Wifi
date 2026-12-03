#ifndef ADC_H
#define ADC_H

#include "esp_err.h"

typedef struct {
    float corrente_ma;
    float porcentagem;
    float temperatura_c;
    float tensao_v;
    int leitura_raw;
} medicao_t;

esp_err_t adc_inicializar(void);

esp_err_t adc_ler_medicoes(
    medicao_t *sensor1_umidade,
    medicao_t *sensor1_temperatura,
    medicao_t *sensor2_umidade,
    medicao_t *sensor2_temperatura,
    medicao_t *sensor3_umidade,
    medicao_t *sensor3_temperatura
);

#endif
