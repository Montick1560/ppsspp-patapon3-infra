# Montick Infra r8

Independent PPSSPP 2.0 client for Windows x64, Linux x64 and Android, modified 2026-12-24. See [changes](CHANGES.md). Based on https://github.com/hrydgard/ppsspp at 6b88fce24 (v2.0.2 plus eleven commits). The client subset under client/ is from runtime 32f6f9f65e7f3cc92cd6f0e182033688cd7a4f46. See [GPL v2 and notices](../LICENSE.TXT), [runtime license](client/LICENSE) and the individual third-party notices. Retain these notices on redistribution.

The HLE adapter sends room operations to the Montick service. It stages callbacks for the emulated CPU. The network username identifies the player. The public lobby may display class, level, mission and VS status. The VS privacy option requests hiding class and level from the listing. The server still receives them. With the Windows and Android restart fix, restarting the game ends the previous session and clears pending callbacks. On earlier builds, close PPSSPP between sessions. Avoid loading save states online.

The updater reads a signed revision and two package digests. The included modulus is public verification data. No server, signing credentials, user data or game files are required to build. Independent builds should use their own app ID, update channel and verification data or disable updates to avoid replacing local modifications. A locally signed APK cannot update a differently signed install.

## Infrastructure chat

Enable Network chat in Networking > Chat and open the chat button after starting infrastructure in Patapon 3. The Windows portable profile enables the button by default. The first open connects to the same server under the game profile. Global is public. Sala becomes available when the server sees a room membership. Chat stays connected until game shutdown. The server accepts up to 120 characters per message. Review the destination again after switching rooms.

From the Windows build directory containing Lab/MontickInfra.dll, run python -B Montick/tests/chat.py PATH_TO_INFRA_SERVER_PY with the native server module. The test uses loopback port 9998 and a temporary profile.

## Build from the repository root on Windows

Use a short path. For a Git clone run git submodule update --init --recursive first. The source ZIP includes the build dependencies and omits the upstream frametests and pspautotests test suites. The packaging script excludes Git metadata. See SUBMODULES.txt for direct dependencies. Use Python 3, Git, PowerShell 7, Visual Studio 2022 C++ Build Tools with Windows SDK, .NET Framework 4 and LLVM-MinGW clang/clang++ on PATH.

~~~powershell
$rt = (Resolve-Path Montick/client/runtime).Path.Replace('\','/')
Copy-Item Montick/version.cpp.in git-version.cpp
Copy-Item Montick/win-version.h.in Windows/win-version.h
python Montick/setup.py $rt
python Montick/build.py $rt
pwsh -File Montick/update/build.ps1
$env:_CL_ = "/experimental:deterministic /pathmap:$PWD=."   # no local folder names in the program
& 'C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/MSBuild/Current/Bin/amd64/MSBuild.exe' Windows/PPSSPP.sln /t:PPSSPPWindows /p:Configuration=Release /p:Platform=x64 /m:3
python Montick/portable.py PPSSPP-Montick-x64.zip
~~~

Extract the complete ZIP into a writable directory. Keep the DLL and updater beside PPSSPPWindows64.exe.

## Linux

Use clang, CMake, Ninja, Python 3, the SDL 3.4 source and the development headers of OpenSSL 3, libcurl, X11, Wayland, OpenGL, udev, ALSA and PulseAudio.

~~~sh
bash Montick/linux.sh /path/to/SDL
~~~

Output is Lab/linux/PPSSPP-Montick-Infra-R8-Linux-x64.tar.gz. It needs a Linux at least as new as the one that built it.

## Android

Use JDK 21, CMake, Ninja, Android SDK platform 37, Build Tools 36.0.0 and NDK 30.0.16248370. Set ANDROID_HOME to your SDK. Use a separate clean checkout without the Windows version override. The script stages JNI dependencies before Gradle. Debug signing uses the builder's local Android development profile.

~~~powershell
$rt = (Resolve-Path Montick/client/runtime).Path.Replace('\','/')
pwsh -File Montick/build-android.ps1 -Runtime $rt -Sdk $env:ANDROID_HOME -Ndk "$env:ANDROID_HOME/ndk/30.0.16248370"
~~~

Output is android/build/outputs/apk/normal/debug/android-normal-debug.apk. Use a test device with no conflicting package. Keep your own signing profile for subsequent builds.

