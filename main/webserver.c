
#include <stdio.h>

#include "esp_http_server.h"
#include "esp_log.h"
#include "webserver.h"
#include "adc.h"

static const char *TAG = "WEBSERVER";

// ==========================================
// PAGINA PRINCIPAL
// ==========================================

static esp_err_t index_handler(httpd_req_t *req)
{
    const char *html =
        "<!DOCTYPE html>"
        "<html lang='pt-BR'>"
        "<head>"
        "<meta charset='UTF-8'>"
        "<meta name='viewport' content='width=device-width, initial-scale=1.0'>"
        "<title>Medidor Wi-Fi</title>"

        "<style>"

        "*{box-sizing:border-box;}"

        "body{"
        "font-family:Arial,sans-serif;"
        "text-align:center;"
        "background:#101827;"
        "color:white;"
        "padding:20px;"
        "margin:0;"
        "}"

        "h1{color:#38bdf8;}"

        ".container{"
        "display:flex;"
        "flex-wrap:wrap;"
        "justify-content:center;"
        "gap:20px;"
        "margin-top:30px;"
        "}"

        ".card{"
        "background:#1e293b;"
        "padding:25px;"
        "border-radius:15px;"
        "width:300px;"
        "max-width:100%;"
        "}"

        ".valor{"
        "font-size:38px;"
        "color:#22c55e;"
        "margin:10px;"
        "}"

        ".umidade{"
        "font-size:35px;"
        "color:#38bdf8;"
        "margin:10px;"
        "}"

        ".info{"
        "color:#94a3b8;"
        "font-size:14px;"
        "}"

        "</style>"
        "</head>"

        "<body>"

        "<h1>Medidor Wi-Fi</h1>"
        "<p class='info'>Monitoramento de umidade relativa</p>"

        "<div class='container'>"

        // SENSOR 1
        "<div class='card'>"
        "<h2>Transmitter 1</h2>"

        "<p class='info'>Corrente</p>"
        "<div class='valor'>"
        "<span id='corrente1'>--</span> mA"
        "</div>"

        "<p class='info'>Tensao</p>"
        "<p><span id='tensao1'>--</span> V</p>"

        "<p class='info'>Umidade relativa</p>"
        "<div class='umidade'>"
        "<span id='umidade1'>--</span>%"
        "</div>"

        "</div>"

        // SENSOR 2
        "<div class='card'>"
        "<h2>Transmitter 2 RPD</h2>"

        "<p class='info'>Corrente</p>"
        "<div class='valor'>"
        "<span id='corrente2'>--</span> mA"
        "</div>"

        "<p class='info'>Tensao</p>"
        "<p><span id='tensao2'>--</span> V</p>"

        "<p class='info'>Umidade relativa</p>"
        "<div class='umidade'>"
        "<span id='umidade2'>--</span>%"
        "</div>"

        "</div>"

        "</div>"

        "<p class='info'>Atualizacao automatica a cada 1 segundo</p>"

        "<script>"

        "async function atualizar(){"

        "try{"

        "const resposta = await fetch('/dados');"
        "const dados = await resposta.json();"

        "document.getElementById('corrente1').textContent = dados.corrente1.toFixed(2);"
        "document.getElementById('tensao1').textContent = dados.tensao1.toFixed(3);"
        "document.getElementById('umidade1').textContent = dados.umidade1.toFixed(1);"

        "document.getElementById('corrente2').textContent = dados.corrente2.toFixed(2);"
        "document.getElementById('tensao2').textContent = dados.tensao2.toFixed(3);"
        "document.getElementById('umidade2').textContent = dados.umidade2.toFixed(1);"

        "}catch(erro){"
        "console.log('Erro ao atualizar:',erro);"
        "}"

        "}"

        "atualizar();"
        "setInterval(atualizar,1000);"

        "</script>"

        "</body>"
        "</html>";

    httpd_resp_set_type(req, "text/html");

    return httpd_resp_send(
        req,
        html,
        HTTPD_RESP_USE_STRLEN
    );
}


// ==========================================
// LEITURA DOS DOIS SENSORES
// ==========================================

static esp_err_t dados_handler(httpd_req_t *req)
{
    // Tensao dos sensores
    float tensao1 = ADC_ReadVoltage();
    float tensao2 = ADC_ReadVoltage2();

    // Conversao para corrente
    float corrente1 =
        (tensao1 / 180.0f) * 1000.0f * 1.0842f;

		float corrente2 =
		(tensao2 / 180.0f) * 1000.0f * 1.10183f;

    // Conversao para umidade relativa
    float umidade1 =
        (corrente1 - 4.0f) * 100.0f / 16.0f;

    float umidade2 =
        (corrente2 - 4.0f) * 100.0f / 16.0f;

    // Limites de umidade
    if (umidade1 < 0.0f) umidade1 = 0.0f;
    if (umidade1 > 100.0f) umidade1 = 100.0f;

    if (umidade2 < 0.0f) umidade2 = 0.0f;
    if (umidade2 > 100.0f) umidade2 = 100.0f;

    // Montagem do JSON
    char json[250];

    snprintf(
        json,
        sizeof(json),
        "{"
        "\"tensao1\":%.3f,"
        "\"corrente1\":%.2f,"
        "\"umidade1\":%.1f,"
        "\"tensao2\":%.3f,"
        "\"corrente2\":%.2f,"
        "\"umidade2\":%.1f"
        "}",
        tensao1,
        corrente1,
        umidade1,
        tensao2,
        corrente2,
        umidade2
    );

    httpd_resp_set_type(req, "application/json");

    httpd_resp_set_hdr(
        req,
        "Cache-Control",
        "no-store"
    );

    return httpd_resp_send(
        req,
        json,
        HTTPD_RESP_USE_STRLEN
    );
}


// ==========================================
// INICIALIZACAO DO SERVIDOR
// ==========================================

esp_err_t WEBSERVER_Init(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();

    httpd_handle_t server = NULL;

    esp_err_t ret = httpd_start(&server, &config);

    if (ret == ESP_OK)
    {
        // Rota da pagina principal
        httpd_uri_t pagina = {
            .uri = "/",
            .method = HTTP_GET,
            .handler = index_handler,
            .user_ctx = NULL
        };

        // Rota dos dados dos sensores
        httpd_uri_t dados = {
            .uri = "/dados",
            .method = HTTP_GET,
            .handler = dados_handler,
            .user_ctx = NULL
        };

        httpd_register_uri_handler(server, &pagina);

        httpd_register_uri_handler(server, &dados);

        ESP_LOGI(TAG, "Servidor HTTP iniciado!");

        ESP_LOGI(TAG, "Pagina principal: /");

        ESP_LOGI(TAG, "Dados dos sensores: /dados");
    }
    else
    {
        ESP_LOGE(TAG, "Erro ao iniciar servidor HTTP");
    }

    return ret;
}
