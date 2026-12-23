param(
    [Parameter(Mandatory=$true)] [string]$Runtime,
    [Parameter(Mandatory=$true)] [string]$Sdk,
    [Parameter(Mandatory=$true)] [string]$Ndk,
    [string]$Build = "$PSScriptRoot/../Lab/arm64",
    [string]$Cache = "$PSScriptRoot/../Lab/gradle",
    [int]$Jobs = 5
)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
Set-Location (Split-Path $PSScriptRoot)
$env:GRADLE_USER_HOME = [IO.Path]::GetFullPath($Cache)
$env:ANDROID_HOME = $Sdk
$env:ANDROID_SDK_ROOT = $Sdk
$env:ANDROID_USER_HOME = "$Cache/user"
$cm = (Get-Command cmake -All | Where-Object Source -NotMatch 'msys' | Select-Object -First 1).Source
python Montick/setup.py $Runtime
python Montick/android.py $Runtime
& $cm -S . -B $Build -G Ninja "-DCMAKE_TOOLCHAIN_FILE=$Ndk/build/cmake/android.toolchain.cmake" "-DCMAKE_MAKE_PROGRAM=$((Get-Command ninja).Source)" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 -DANDROID_STL=c++_shared -DANDROID=true "-DMONTICK_RUNTIME=$Runtime" -DCMAKE_BUILD_TYPE=Release '-DCMAKE_POLICY_VERSION_MINIMUM=3.5'
Copy-Item Montick/version.cpp.in "$Build/git-version.cpp"
ninja -C $Build -j $Jobs ppsspp_jni
python Montick/stage_libs.py $Build $Ndk
./gradlew.bat '-Pandroid.builder.sdkDownload=false' --max-workers 2 :android:assembleNormalDebug
& "$Sdk/build-tools/36.0.0/apksigner.bat" verify --verbose android/build/outputs/apk/normal/debug/android-normal-debug.apk
