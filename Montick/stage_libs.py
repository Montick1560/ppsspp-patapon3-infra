"""Stage only the private client and its runtime for Gradle, arm64 or 32-bit ARM."""
from pathlib import Path
import subprocess as sp
import sys
import re

root = Path(__file__).resolve().parents[1]
build, ndk = map(Path, sys.argv[1:])
llvm = ndk / "toolchains/llvm/prebuilt/windows-x86_64"
lib = build / "libppsspp_jni.so"
def readelf(*args):
    return sp.check_output([llvm/"bin/llvm-readelf.exe", *args, lib], text=True)
machine = re.search(r"Machine:\s+(\S+)", readelf("-h"))[1]
if machine not in ("AArch64", "ARM"):
    raise SystemExit("Incorrect ABI")
abi, triple = ("arm64-v8a", "aarch64-linux-android") if machine == "AArch64" else ("armeabi-v7a", "arm-linux-androideabi")
dest = root / "android/infraLibs" / abi
dest.mkdir(parents=True, exist_ok=True)
symbols = sp.check_output([llvm/"bin/llvm-nm.exe", "--defined-only", lib], text=True)
for name in ["MontickProfile", "MontickStart", "MontickInvoke", "MontickPoll", "MontickChat", "JNI_OnLoad"]:
    if not re.search(r" [Tt] " + name + r"$", symbols, re.M):
        raise SystemExit("Missing native function: " + name)
if b"tlsBridge" not in lib.read_bytes():
    raise SystemExit("Missing Android WebSocket TLS bridge")
deps = set(re.findall(r"Shared library: \[(.+?)\]", readelf("-d")))
system = set("libandroid.so liblog.so libGLESv2.so libGLESv3.so libEGL.so libm.so libdl.so libc.so libz.so libOpenSLES.so libvulkan.so libaaudio.so libmediandk.so libjnigraphics.so".split())
other = deps - system - {"libc++_shared.so"}
if other:
    raise SystemExit("Check additional dependencies: " + str(other))
for src in [lib, llvm/"sysroot/usr/lib"/triple/"libc++_shared.so"]:
    sp.run([llvm/"bin/llvm-strip.exe", "--strip-unneeded", "-o", dest/src.name, src], check=True)
print("Native private client verified:", sorted(deps))
