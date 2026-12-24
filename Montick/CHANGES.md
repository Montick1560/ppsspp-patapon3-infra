# 2026-12-24 - Montick Infra r8

Merge the eleven commits of PPSSPP's master after v2.0.2, up to 6b88fce24: crash fixes for save data lists, game loading and Android audio, a God of War: Ghost of Sparta setting and the Dutch translation. Add a Linux x64 package with the network client linked in, as on Android (MONTICK_LINKED replaces MONTICK_ANDROID). It keeps its settings and saves in the memstick folder beside the program and has no updater, so the update option is hidden there. Its interface text comes from the font atlas (NO_SDL_TTF). Rename libkirk's AES functions that share a name with OpenSSL's. The PS4 package comes from the same sources plus the scripts in the source archive's ps4 folder.

- CMakeLists.txt
- Core/Config.cpp
- Core/HLE/HLE.cpp
- Montick/CMakeLists.txt, bridge.cpp, infra.inl, linux.sh, portable_linux.py
- SDL/SDLMain.cpp
- UI/Settings/GeneralPage.cpp
- ext/libkirk/AES.h

# 2026-12-22 - Montick Infra r7 local build

Add Global and Sala to the existing network chat UI on Windows x64 and Android arm64. A separate chat session receives history and live messages. Room drafts are bound to the selected membership. On Android the chat button starts at the top left, clear of the analog stick. A 32-bit ARM package can be built with -Abi armeabi-v7a. It does not check for updates, since the channel only carries arm64. Keep the existing Ad Hoc implementation outside an active Montick session.

# 2026-12-22 - Infra search crash on Nintendo Switch

Montick updated Montick/client/runtime/src/net/np2_structs.cpp, Montick/client/runtime/src/hle/psp_hle_np_matching2.cpp and Core/MemMap.cpp, and added Montick/tests/worlds.cpp. Patapon 3 indexes the world list by search purpose and by VS, eight entries in total, and the client returned one. The lookup gave a null pointer that Windows and Android skip and the Switch did not, which closed the emulator at the level question. The Switch build now also maps the null page and keeps the matching worker attached, since libnx cannot detach threads.

# 2026-12-20 - Montick Infra r5

Montick released the restart fix through the Windows and Android update channel. The revision advances from 4 to 5 even for installations of the interim hotfix. Windows users should keep the emulator and updater together. Android uses the same application ID and signing certificate.

# 2026-12-20 - Windows and Android r4 restart fix

Montick updated Montick/bridge.cpp, Montick/infra.inl and Montick/stage.py. End the previous session on game shutdown, discard queued callbacks and allocate the callback arena for the next boot.

# 2026-12-20 - Montick Infra r4

Modified by Montick relative to PPSSPP v2.0. Changes include HLE routing, Windows loading, Android JNI and packaging, lobby identity and privacy, localizations, build compatibility, and update checks.

- CMakeLists.txt
- Core/Config.cpp
- Core/Config.h
- Core/HLE/HLE.cpp
- Core/HW/Camera.cpp
- Core/Util/PathUtil.cpp
- UI/Settings/NetworkingPage.cpp
- Windows/main.cpp
- Windows/ppsspp.rc
- android/AndroidManifest.xml
- android/build.gradle.kts
- android/jni/app-android.cpp
- android/res/values/strings.xml
- android/src/org/ppsspp/ppsspp/PpssppActivity.java
- assets/lang/es_ES.ini
- assets/lang/es_LA.ini
- gradle.properties
- README.md
- .gitignore

Added Montick/, plus MontickUpdate.java and TlsBridge.java under android/src/org/ppsspp/ppsspp/. Omitted upstream signing containers. Client sources under Montick/client are a GPLv2 runtime subset with deployment references removed from comments. The Android build script takes local toolchain paths.

Revision 3 adds UCES01422 to the existing INFN00001 dispatch filter on Windows and Android.

Revision 4 displays download progress and verification status on Windows and Android. Users can cancel before installation. Android offers a retry on failed downloads.
