#ifndef CALIBRACAO_ADC_H
#define CALIBRACAO_ADC_H

/*
 * Calibracao individual das seis entradas 4-20 mA.
 * Equipamento de referencia: ISOCAL MCS-10.
 *
 * Modelo aplicado:
 *   corrente_corrigida_mA = corrente_calculada_mA * ganho + offset_mA
 *
 * Coeficientes calculados por regressao linear usando os tres pontos
 * informados em cada canal: 4 mA, 12 mA e 20 mA.
 *
 * IMPORTANTE:
 * - Estes coeficientes corrigem a corrente e, por consequencia, %RH e °C.
 * - tensao_v continua mostrando a tensao medida/calibrada pelo ADC do ESP-IDF,
 *   antes da correcao de corrente.
 * - Os resistores SHUNT_*_OHM continuam configurados em 120 ohms, conforme
 *   o arquivo ADC usado como base. Se algum canal tiver outro resistor,
 *   a correcao empirica devera ser refeita.
 */

typedef struct {
    float ganho;
    float offset_ma;
} adc_calibracao_corrente_t;

typedef enum {
    ADC_CAL_S1_UMIDADE = 0,
    ADC_CAL_S1_TEMPERATURA,
    ADC_CAL_S2_UMIDADE,
    ADC_CAL_S2_TEMPERATURA,
    ADC_CAL_S3_UMIDADE,
    ADC_CAL_S3_TEMPERATURA,
    ADC_CAL_TOTAL
} adc_calibracao_indice_t;

static const adc_calibracao_corrente_t ADC_CALIBRACOES[ADC_CAL_TOTAL] = {
    /* Sensor 1 - Umidade (GPIO34): 3.73 / 11.68 / 19.48 mA */
   [ADC_CAL_S1_UMIDADE] = {1.0145656514f, 0.0174985440f},

    /* Sensor 1 - Temperatura (GPIO32): 3.80 / 11.85 / 19.82 mA */
    [ADC_CAL_S1_TEMPERATURA] = { 0.9968636450f, 0.0041440527f },

    /* Sensor 2 - Umidade (GPIO35): 3.54 / 11.45 / 19.25 mA */
    [ADC_CAL_S2_UMIDADE] = { 1.0197090643f, 0.0479976761f },

    /* Sensor 2 - Temperatura (GPIO33): 3.48 / 11.53 / 19.49 mA */
    [ADC_CAL_S2_TEMPERATURA] = { 1.0081864952f, 0.0359519845f },

    /* Sensor 3 - Umidade (GPIO36): nova verificacao apos primeira calibracao;
     * site indicou 4.32 / 12.39 / 20.28 mA para 4 / 12 / 20 mA do MCS-10.
     * Coeficientes combinados com a calibracao anterior (nao aplicar em cascata).
     */
    [ADC_CAL_S3_UMIDADE] = { 1.0074821877f, 0.0126180470f },

    /* Sensor 3 - Temperatura (GPIO39): recalibrado com o firmware anterior
     * ja aplicado. Leituras do site: 4.43 / 12.47 / 20.43 mA para
     * referencias de 4 / 12 / 20 mA. Coeficientes compostos para substituir
     * a calibracao anterior, sem aplicar a correcao em cascata.
     */
    [ADC_CAL_S3_TEMPERATURA] = { 1.0177763151f, -0.0120537539f }
};

#endif /* CALIBRACAO_ADC_H */
