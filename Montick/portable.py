"""Build the portable Windows ZIP from a clean allowlist, without user data."""
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
import sys

root = Path(__file__).resolve().parents[1]
with ZipFile(sys.argv[1], "x", ZIP_DEFLATED) as z:
    for name in ["PPSSPPWindows64.exe", "Lab/MontickInfra.dll", "Lab/update/MontickUpdate.exe", "LICENSE.TXT"]:
        z.write(root / name, Path(name).name)
    for f in sorted((root / "assets").rglob("*")):
        if f.is_file() and ".git" not in f.parts:
            z.write(f, f.relative_to(root).as_posix())
    z.writestr("memstick/PSP/SYSTEM/ppsspp.ini", """[General]
MontickCheckForUpdates = True
[Network]
EnableWlan = True
EnableNetworkChat = True
InfrastructureAutoDNS = False
[SystemParam]
Language = 3
""")
    z.writestr("LEEME.txt", """PPSSPP 2.0 · Montick Infra para Windows x64
Edición independiente de Montick basada en PPSSPP v2.0.2.
El equipo oficial de PPSSPP no publica ni mantiene esta edición.

1. Extrae el ZIP completo en una carpeta propia con permiso de escritura.
2. Abre PPSSPPWindows64.exe. En Juego en red > Infrastructure, elige un usuario
   de 3 a 16 caracteres (letras A-Z, números, guion o guion bajo). Es tu ID online.
3. Carga tu copia de Patapon 3 DxD 1.1.5b. En la Heropuerta elige Infraestructura. El servidor de Montick ya está configurado.

4. Abre el chat tras entrar en Infraestructura. Global es público. Sala requiere una sala activa.

Las salas públicas pueden mostrar tu ID, clase, nivel, misión y actividad.
Activa «Ocultar héroe en VS» antes de iniciar el juego para ocultar clase y nivel
en el listado de VS. Reinicia PPSSPP si cambias los ajustes durante una sesión.

MontickUpdate.exe busca versiones firmadas al iniciar. Si aceptas, cierra PPSSPP
cuando hayas guardado tu partida. La actualización se aplica al cerrar.
Para buscar manualmente, abre MontickUpdate.exe con PPSSPP cerrado.
Conserva MontickInfra.dll y MontickUpdate.exe junto al ejecutable.
Evita cargar estados rápidos durante la partida en línea.
La carpeta memstick guarda tus datos. Para compartir usa el ZIP original.

Proyecto original: https://www.ppsspp.org/
Licencia y atribución: LICENSE.TXT
""".replace("\n", "\r\n").encode("utf-8-sig"))
