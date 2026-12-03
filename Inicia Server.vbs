
Set WshShell = CreateObject("WScript.Shell")

pasta = "C:\Users\Marcelo Junior\workspace\MedidorWifi"
python = "C:\Espressif\tools\python\v6.1\venv\Scripts\python.exe"

' Inicia o Flask oculto
comandoFlask = "cmd.exe /c cd /d """ & pasta & """ && """ & python & """ app.py >> flask.log 2>&1"

WshShell.Run comandoFlask, 0, False

' Aguarda o Flask iniciar
WScript.Sleep 5000

' Inicia o Cloudflare oculto
comandoCloudflare = "cmd.exe /c cloudflared tunnel --url http://127.0.0.1:5000 >> """ & pasta & "\cloudflared.log"" 2>&1"

WshShell.Run comandoCloudflare, 0, False
