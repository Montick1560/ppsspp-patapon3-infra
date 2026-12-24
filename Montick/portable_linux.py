"""portable_linux.py <program> <out.tar.gz>: the portable Linux package from a clean allowlist, without user data."""
from pathlib import Path
import io, sys, tarfile

root = Path(__file__).resolve().parents[1]
top = "PPSSPP-Montick/"
INI = """[Network]
EnableWlan = True
EnableNetworkChat = True
InfrastructureAutoDNS = False
[SystemParam]
Language = 3
"""
README = """PPSSPP 2.0 · Montick Infra R%s para Linux x64
Edición independiente de Montick basada en PPSSPP v2.0.2.
El equipo oficial de PPSSPP no publica ni mantiene esta edición.

Necesitas Linux de 64 bits de 2024 o más nuevo (Ubuntu 24.04, Fedora 40, SteamOS 3.6 o equivalente),
OpenSSL 3, y OpenGL o Vulkan.

1. Extrae la carpeta completa donde puedas escribir:  tar xf PPSSPP-Montick-*.tar.gz
2. Abre PPSSPP-Montick. En Juego en red > Infrastructure, elige un usuario
   de 3 a 16 caracteres (letras A-Z, números, guion o guion bajo). Es tu ID online.
3. Carga tu copia de Patapon 3 DxD 1.1.5b. En la Heropuerta elige Infraestructura.
   El servidor de Montick ya está configurado.
4. Abre el chat tras entrar en Infraestructura. Global es público. Sala requiere una sala activa.

Las salas públicas pueden mostrar tu ID, clase, nivel, misión y actividad.
Activa «Ocultar héroe en VS» antes de iniciar el juego para ocultar clase y nivel en el listado de VS.
Evita cargar estados rápidos durante la partida en línea.

La carpeta memstick guarda tus datos, aparte de otro PPSSPP que tengas instalado. Esta versión no se
actualiza sola: para actualizar, copia tu carpeta memstick a la versión nueva.
Los juegos y las partidas no vienen incluidos.

Proyecto original: https://www.ppsspp.org/
Licencia y atribución: LICENSE.TXT
""" % "".join(c for c in (root / "Montick/update/revision.txt").read_text() if c.isdigit())


def clean(info):
    info.uid = info.gid = 0
    info.uname = info.gname = ""
    return info


with tarfile.open(sys.argv[2], "w:gz") as t:
    def text(name, data):
        info = tarfile.TarInfo(top + name)
        info.size, info.mtime = len(data), (root / "LICENSE.TXT").stat().st_mtime
        t.addfile(info, io.BytesIO(data))

    program = clean(t.gettarinfo(sys.argv[1], top + "PPSSPP-Montick"))
    program.mode = 0o755
    with open(sys.argv[1], "rb") as f:
        t.addfile(program, f)
    t.add(root / "LICENSE.TXT", top + "LICENSE.TXT", filter=clean)
    for f in sorted((root / "assets").rglob("*")):
        if f.is_file() and ".git" not in f.parts:
            t.add(f, top + f.relative_to(root).as_posix(), filter=clean)
    text("memstick/PSP/SYSTEM/ppsspp.ini", INI.encode())
    text("LEEME.txt", README.encode())
