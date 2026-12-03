import os
from flask import Flask, render_template, request, Response, send_file, jsonify
from flask_socketio import SocketIO
import paho.mqtt.client as mqtt
import sqlite3
import json
import csv
import io
from datetime import datetime, timedelta

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

from reportlab.lib import colors
from reportlab.lib.pagesizes import A4, landscape
from reportlab.lib.styles import getSampleStyleSheet, ParagraphStyle
from reportlab.lib.units import mm
from reportlab.platypus import (
    SimpleDocTemplate, Paragraph, Spacer, Image, Table, TableStyle
)

# =====================================================
# CONFIGURACOES
# =====================================================

MQTT_BROKER = os.getenv("MQTT_BROKER", "127.0.0.1")
MQTT_PORT = int(os.getenv("MQTT_PORT", "1883"))
MQTT_USER = os.getenv("MQTT_USER", "medidor")
MQTT_PASSWORD = os.getenv("MQTT_PASSWORD", "4498")
MQTT_TOPIC = os.getenv("MQTT_TOPIC", "medidor/esp32/telemetria")

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
BANCO = os.path.join(BASE_DIR, "historico.db")

app = Flask(__name__)
socketio = SocketIO(app, cors_allowed_origins="*")

# Cada sensor possui dois canais: umidade e temperatura.
TIPOS = ("umidade", "temperatura")
SENSORES = (1, 2, 3)

# =====================================================
# BANCO DE DADOS E MIGRACAO
# =====================================================

COLUNAS = {}
for sensor in SENSORES:
    COLUNAS.update({
        f"sensor{sensor}_rh": "REAL",
        f"sensor{sensor}_temp": "REAL",
        f"sensor{sensor}_rh_tensao": "REAL",
        f"sensor{sensor}_rh_corrente": "REAL",
        f"sensor{sensor}_temp_tensao": "REAL",
        f"sensor{sensor}_temp_corrente": "REAL",
    })


def conectar_banco():
    conexao = sqlite3.connect(BANCO, timeout=30)
    conexao.row_factory = sqlite3.Row
    return conexao


def inicializar_banco():
    with conectar_banco() as conexao:
        conexao.execute("""
            CREATE TABLE IF NOT EXISTS medicoes (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                horario TEXT NOT NULL
            )
        """)
        existentes = {
            coluna["name"]
            for coluna in conexao.execute("PRAGMA table_info(medicoes)").fetchall()
        }
        for nome, tipo in COLUNAS.items():
            if nome not in existentes:
                conexao.execute(f"ALTER TABLE medicoes ADD COLUMN {nome} {tipo}")
        conexao.execute("""
            CREATE INDEX IF NOT EXISTS idx_medicoes_horario
            ON medicoes(horario)
        """)


# =====================================================
# TRATAMENTO DOS DADOS MQTT
# =====================================================

def valor_numerico(valor):
    if valor is None or valor == "":
        return None
    try:
        numero = float(valor)
        return numero if numero == numero and abs(numero) != float("inf") else None
    except (ValueError, TypeError):
        return None


def temperatura_por_corrente(corrente):
    if corrente is None:
        return None
    temperatura = -40.0 + ((corrente - 4.0) * 140.0 / 16.0)
    return max(-40.0, min(100.0, temperatura))


def extrair_canal(sensor, tipo):
    if not isinstance(sensor, dict):
        sensor = {}
    canal = sensor.get(tipo, {})
    if not isinstance(canal, dict):
        canal = {}

    corrente = valor_numerico(canal.get("corrente_ma"))
    tensao = valor_numerico(canal.get("tensao_v"))

    if tipo == "umidade":
        medida = valor_numerico(canal.get("porcentagem"))
        if medida is None:
            medida = valor_numerico(sensor.get("porcentagem"))
        if tensao is None:
            tensao = valor_numerico(sensor.get("tensao_v"))
        if corrente is None:
            corrente = valor_numerico(sensor.get("corrente_ma"))
    else:
        medida = valor_numerico(canal.get("temperatura_c"))
        if medida is None:
            medida = temperatura_por_corrente(corrente)

    return medida, tensao, corrente


def salvar_medicao(dados):
    horario = datetime.now().strftime("%Y-%m-%dT%H:%M:%S")
    campos = ["horario"]
    valores = [horario]

    for sensor_num in SENSORES:
        sensor = dados.get(f"sensor{sensor_num}", {})
        rh = extrair_canal(sensor, "umidade")
        temp = extrair_canal(sensor, "temperatura")

        campos.extend([
            f"sensor{sensor_num}_rh",
            f"sensor{sensor_num}_temp",
            f"sensor{sensor_num}_rh_tensao",
            f"sensor{sensor_num}_rh_corrente",
            f"sensor{sensor_num}_temp_tensao",
            f"sensor{sensor_num}_temp_corrente",
        ])
        valores.extend([
            rh[0], temp[0], rh[1], rh[2], temp[1], temp[2]
        ])

    placeholders = ", ".join(["?"] * len(valores))
    sql = f"INSERT INTO medicoes ({', '.join(campos)}) VALUES ({placeholders})"
    with conectar_banco() as conexao:
        conexao.execute(sql, valores)


# =====================================================
# CONSULTA DO HISTORICO
# =====================================================

def obter_periodo():
    inicio = request.args.get("inicio")
    fim = request.args.get("fim")
    agora = datetime.now()

    inicio_dt = datetime.fromisoformat(inicio) if inicio else agora - timedelta(hours=24)
    fim_dt = datetime.fromisoformat(fim) if fim else agora

    if fim and len(fim) == 16:
        fim_dt = fim_dt.replace(second=59)
    return inicio_dt, fim_dt


def buscar_medicoes(inicio, fim):
    inicio_sql = inicio.strftime("%Y-%m-%dT%H:%M:%S")
    fim_sql = fim.strftime("%Y-%m-%dT%H:%M:%S")
    with conectar_banco() as conexao:
        return conexao.execute("""
            SELECT * FROM medicoes
            WHERE horario BETWEEN ? AND ?
            ORDER BY horario ASC
        """, (inicio_sql, fim_sql)).fetchall()


def registro_json(registro):
    resultado = {"horario": registro["horario"]}
    for sensor_num in SENSORES:
        resultado[f"sensor{sensor_num}"] = {
            "umidade": {
                "porcentagem": registro[f"sensor{sensor_num}_rh"],
                "tensao_v": registro[f"sensor{sensor_num}_rh_tensao"],
                "corrente_ma": registro[f"sensor{sensor_num}_rh_corrente"],
            },
            "temperatura": {
                "temperatura_c": registro[f"sensor{sensor_num}_temp"],
                "tensao_v": registro[f"sensor{sensor_num}_temp_tensao"],
                "corrente_ma": registro[f"sensor{sensor_num}_temp_corrente"],
            },
        }
    return resultado


@app.route("/")
def index():
    return render_template("index.html")


@app.route("/api/historico")
def api_historico():
    try:
        inicio, fim = obter_periodo()
        registros = buscar_medicoes(inicio, fim)
        return jsonify([registro_json(r) for r in registros])
    except Exception as erro:
        app.logger.exception("Erro no historico")
        return jsonify({"erro": str(erro)}), 500


# =====================================================
# EXPORTACAO CSV
# =====================================================

def colunas_csv():
    cabecalho = ["Data/Hora"]
    for n in SENSORES:
        cabecalho.extend([
            f"Sensor {n} Umidade (%)",
            f"Sensor {n} Temperatura (°C)",
            f"Sensor {n} Umidade Tensao (V)",
            f"Sensor {n} Umidade Corrente (mA)",
            f"Sensor {n} Temperatura Tensao (V)",
            f"Sensor {n} Temperatura Corrente (mA)",
        ])
    return cabecalho


def valores_csv(registro):
    linha = [registro["horario"]]
    for n in SENSORES:
        linha.extend([
            registro[f"sensor{n}_rh"],
            registro[f"sensor{n}_temp"],
            registro[f"sensor{n}_rh_tensao"],
            registro[f"sensor{n}_rh_corrente"],
            registro[f"sensor{n}_temp_tensao"],
            registro[f"sensor{n}_temp_corrente"],
        ])
    return linha


@app.route("/exportar")
def exportar_csv():
    try:
        inicio, fim = obter_periodo()
        registros = buscar_medicoes(inicio, fim)
        saida = io.StringIO()
        escritor = csv.writer(saida, delimiter=";")
        escritor.writerow(colunas_csv())
        for registro in registros:
            escritor.writerow(valores_csv(registro))
        return Response(
            "\ufeff" + saida.getvalue(),
            mimetype="text/csv; charset=utf-8",
            headers={"Content-Disposition": "attachment; filename=historico_CLIP_IND_6_canais.csv"},
        )
    except Exception as erro:
        app.logger.exception("Erro CSV")
        return "Erro ao exportar CSV: " + str(erro), 500


# =====================================================
# FUNCOES DO PDF
# =====================================================

def fmt(valor, casas=2):
    if valor is None:
        return "--"
    return f"{float(valor):.{casas}f}".replace(".", ",")


def estatisticas(registros, campo):
    valores = [float(r[campo]) for r in registros if r[campo] is not None]
    if not valores:
        return "--", "--", "--"
    return fmt(min(valores)), fmt(max(valores)), fmt(sum(valores) / len(valores))


def gerar_grafico_pdf(registros, campo, titulo, unidade):
    imagem = io.BytesIO()
    horarios = [datetime.fromisoformat(r["horario"]) for r in registros]
    fig, ax = plt.subplots(figsize=(11, 3.2))

    cores = ["#249BD8", "#579BFF", "#E69A52"]
    for n, cor in zip(SENSORES, cores):
        valores = [
            r[f"sensor{n}_{campo}"] if r[f"sensor{n}_{campo}"] is not None else float("nan")
            for r in registros
        ]
        ax.plot(
            horarios, valores, color=cor, linewidth=1.4,
            marker=".", markersize=2.5, label=f"Sensor {n:02d}"
        )

    ax.set_title(titulo, fontsize=13, fontweight="bold")
    ax.set_ylabel(unidade)
    ax.set_xlabel("Data e horario")
    ax.grid(True, linestyle="--", alpha=0.3)
    ax.legend()
    fig.autofmt_xdate()
    fig.tight_layout()
    fig.savefig(imagem, format="png", dpi=160, bbox_inches="tight")
    plt.close(fig)
    imagem.seek(0)
    return imagem


@app.route("/exportar_pdf")
def exportar_pdf():
    try:
        inicio, fim = obter_periodo()
        registros = buscar_medicoes(inicio, fim)
        if not registros:
            return "Nao existem medicoes nesse periodo.", 404

        pdf = io.BytesIO()
        doc = SimpleDocTemplate(
            pdf, pagesize=landscape(A4),
            rightMargin=8 * mm, leftMargin=8 * mm,
            topMargin=8 * mm, bottomMargin=8 * mm
        )
        estilos = getSampleStyleSheet()
        titulo = ParagraphStyle(
            "TituloCLIP", parent=estilos["Title"], fontSize=20,
            textColor=colors.HexColor("#176B9B"), alignment=1
        )
        secao = ParagraphStyle(
            "SecaoCLIP", parent=estilos["Heading2"], fontSize=12,
            textColor=colors.HexColor("#176B9B"), spaceBefore=8, spaceAfter=6
        )

        elementos = [
            Paragraph("CLIP IND", titulo),
            Paragraph("RELATORIO DE MONITORAMENTO - 6 CANAIS",
                      ParagraphStyle("Sub", parent=estilos["Normal"], alignment=1)),
            Spacer(1, 5 * mm),
            Paragraph(
                f"<b>Periodo:</b> {inicio.strftime('%d/%m/%Y %H:%M:%S')} ate "
                f"{fim.strftime('%d/%m/%Y %H:%M:%S')}", estilos["Normal"]
            ),
            Paragraph(f"<b>Total de medicoes:</b> {len(registros)}", estilos["Normal"]),
            Spacer(1, 4 * mm),
        ]

        elementos.append(Paragraph("1. Historico de umidade", secao))
        elementos.append(Image(
            gerar_grafico_pdf(registros, "rh", "Umidade dos sensores", "%RH"),
            width=265 * mm, height=75 * mm
        ))
        elementos.append(Paragraph("2. Historico de temperatura", secao))
        elementos.append(Image(
            gerar_grafico_pdf(registros, "temp", "Temperatura dos sensores", "°C"),
            width=265 * mm, height=75 * mm
        ))

        doc.build(elementos)
        pdf.seek(0)
        nome = (f"relatorio_CLIP_IND_6_canais_"
                f"{inicio.strftime('%Y%m%d_%H%M')}_"
                f"{fim.strftime('%Y%m%d_%H%M')}.pdf")
        return send_file(pdf, mimetype="application/pdf",
                         as_attachment=True, download_name=nome)

    except Exception as erro:
        app.logger.exception("Erro PDF")
        return "Erro ao gerar PDF: " + str(erro), 500


# =====================================================
# MQTT
# =====================================================

def ao_conectar(client, userdata, flags, reason_code, properties):
    print("Conectado ao MQTT:", reason_code)
    if reason_code == 0:
        client.subscribe(MQTT_TOPIC)
        print("Inscrito no topico:", MQTT_TOPIC)


def ao_receber(client, userdata, mensagem):
    try:
        dados = json.loads(mensagem.payload.decode("utf-8"))
        if not all(f"sensor{n}" in dados for n in SENSORES):
            print("Mensagem ignorada: aguardando os tres sensores (seis canais).")
            return
        salvar_medicao(dados)
        socketio.emit("nova_medicao", dados)
    except Exception:
        app.logger.exception("Erro ao processar mensagem MQTT")


cliente_mqtt = mqtt.Client(
    callback_api_version=mqtt.CallbackAPIVersion.VERSION2,
    client_id="servidor_medidor_web"
)
cliente_mqtt.username_pw_set(MQTT_USER, MQTT_PASSWORD)
cliente_mqtt.on_connect = ao_conectar
cliente_mqtt.on_message = ao_receber


# =====================================================
# INICIALIZACAO
# =====================================================

if __name__ == "__main__":
    inicializar_banco()
    print("Conectando ao broker MQTT...")
    cliente_mqtt.connect(MQTT_BROKER, MQTT_PORT, 60)
    cliente_mqtt.loop_start()
    print("Servidor web iniciado em http://0.0.0.0:5000")
    socketio.run(app, host="0.0.0.0", port=5000, debug=False)
