"""Android toolchain locations (Windows or Linux), shared by builders and native checks."""
import os
import platform
from pathlib import Path

_WIN = platform.system() == "Windows"
_HOST_TAG = "windows-x86_64" if _WIN else "linux-x86_64"
_EXE = ".exe" if _WIN else ""
_DEFAULT_SDK = Path.home() / ("AppData/Local/Android/Sdk" if _WIN else "Android/Sdk")

SDK = Path(os.environ.get("ANDROID_SDK") or os.environ.get("ANDROID_HOME") or
           os.environ.get("ANDROID_SDK_ROOT") or _DEFAULT_SDK)
NDK = Path(os.environ.get("ANDROID_NDK") or SDK / "ndk/30.0.16248370")
TOOLCHAIN = NDK / ("toolchains/llvm/prebuilt/" + _HOST_TAG)
CLANG = TOOLCHAIN / ("bin/clang" + _EXE)
TOOLS = SDK / "build-tools/37.0.0"
ANDROID_JAR = SDK / "platforms/android-37.2/android.jar"
JAVA_HOME = Path(os.environ.get("JAVA_HOME", ""))
ADB = SDK / ("platform-tools/adb" + _EXE)
# Build-tools launchers differ by host: aapt2.exe / d8.bat / zipalign.exe / apksigner.bat on Windows,
# aapt2 / d8 / zipalign / apksigner (scripts or binaries) on Linux; the JDK's javac likewise.
_BAT = ".bat" if _WIN else ""
AAPT2 = TOOLS / ("aapt2" + _EXE)
D8 = TOOLS / ("d8" + _BAT)
ZIPALIGN = TOOLS / ("zipalign" + _EXE)
APKSIGNER = TOOLS / ("apksigner" + _BAT)
JAVAC = JAVA_HOME / ("bin/javac" + _EXE)
