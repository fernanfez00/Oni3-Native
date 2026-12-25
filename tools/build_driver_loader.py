"""Build only the loader for the player's own Vulkan driver: libadrenotools, its hooks and the
NDK's libc++_shared.so, from the revision pinned in dependencies.json. No Mesa driver is built.

    python -X utf8 tools/build_driver_loader.py

Needs ANDROID_NDK, git, cmake and ninja. Output: build/driver-loader/, which
tools/build_game_apk.py --driver-loader packages.
"""
import json
import os
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / "build/driver-loader-src"
OUT = ROOT / "build/driver-loader"
LIBRARIES = ("libadrenotools.so", "libhook_impl.so", "libmain_hook.so",
             "libfile_redirect_hook.so", "libgsl_alloc_hook.so")


def run(*args):
    subprocess.run([str(a) for a in args], check=True)


def main():
    pin = json.loads((ROOT / "dependencies.json").read_text(encoding="utf-8"))["adrenotools"]
    ndk = Path(os.environ["ANDROID_NDK"])
    for folder in (WORK, OUT):
        if folder.exists():
            shutil.rmtree(folder)
    source, build = WORK / "source", WORK / "build"
    run("git", "clone", "--quiet", pin["url"], source)
    run("git", "-C", source, "checkout", "--quiet", pin["revision"])
    run("git", "-C", source, "submodule", "update", "--init", "--quiet")
    bypass = subprocess.run(["git", "-C", str(source / "lib/linkernsbypass"), "rev-parse", "HEAD"],
                            check=True, capture_output=True, text=True).stdout.strip()
    if bypass != pin["linkernsbypass_revision"]:
        raise SystemExit(f"linkernsbypass is at {bypass}, not the pinned {pin['linkernsbypass_revision']}")
    run("cmake", "-S", source, "-B", build, "-G", "Ninja",
        f"-DCMAKE_TOOLCHAIN_FILE={ndk / 'build/cmake/android.toolchain.cmake'}",
        "-DANDROID_ABI=arm64-v8a", "-DANDROID_PLATFORM=android-30", "-DANDROID_STL=c++_shared",
        "-DCMAKE_BUILD_TYPE=Release", "-DBUILD_SHARED_LIBS=ON",
        "-DCMAKE_SHARED_LINKER_FLAGS=-Wl,-z,max-page-size=16384")
    run("cmake", "--build", build)
    OUT.mkdir(parents=True)
    for name in LIBRARIES:
        found = list(build.rglob(name))
        if len(found) != 1:
            raise SystemExit(f"{name}: expected one build output, found {len(found)}")
        shutil.copy2(found[0], OUT / name)
    stl = list(ndk.glob("toolchains/llvm/prebuilt/*/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so"))
    if not stl:
        raise SystemExit("libc++_shared.so was not found in the NDK")
    shutil.copy2(stl[0], OUT / "libc++_shared.so")
    shutil.copy2(source / "LICENSE", OUT / "adrenotools.txt")
    shutil.copy2(source / "lib/linkernsbypass/LICENSE", OUT / "linkernsbypass.txt")
    print(f"driver loader staged in {OUT}")


if __name__ == "__main__":
    main()
