"""Deploy the Windows x64 MSVC build and audit its app-local PE dependencies."""

import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[3]
TOOLS = ROOT / ".build-tools"
OUTPUT = TOOLS / "dist" / "aegisub-qt-portable"
AUDIT = TOOLS / "stage28b"
EXE = "aegisub-qt.exe"
CRT_DLL = re.compile(r"(?:concrt|msvcp|vccorlib|vcruntime|vcomp)\d.*\.dll")
WX_DLL = re.compile(r"(?:lib)?wx.*\.dll", re.IGNORECASE)
IMPORT = re.compile(r"^\s{4}([^\s/\\]+\.dll)\s*$", re.IGNORECASE | re.MULTILINE)
API_SET = re.compile(r"(?:api|ext)-ms-win-[a-z0-9-]+-l\d+-\d+-\d+\.dll")
# Explicit OS imports. A DLL found in System32 alone may be a globally installed
# redistributable, and must not satisfy an app-local import.
SYSTEM_DLLS = set("""
    advapi32 authz avrt bcrypt bcryptprimitives cfgmgr32 clbcatq comctl32 comdlg32
    crypt32 cryptbase d2d1 d3d9 d3d11 d3d12 d3dcompiler_47 dcomp dnsapi dsound
    dwmapi dwrite dxcore dxgi gdi32 gdi32full glu32 hid imagehlp imm32 iphlpapi kernel32
    kernelbase mmdevapi mpr mprapi msacm32 msvcrt mswsock ncrypt netapi32 ntdll
    ole32 oleacc oleaut32 opengl32 powrprof propsys psapi rpcrt4 secur32 setupapi
    shcore shell32 shlwapi user32 userenv ucrtbase usp10 uxtheme version win32u
    winhttp wininet winmm winspool wintrust wldap32 ws2_32 wtsapi32 xaudio2_9
""".split())


def native(command, env):
    return subprocess.run(command, env=env, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, errors="replace")


def run(command, env):
    result = native(command, env)
    if result.returncode:
        raise RuntimeError(f"{command[0]} exited {result.returncode}\n{result.stdout}")
    return result.stdout


def visual_studio(env):
    vswhere = (Path(env["PROGRAMFILES(X86)"]) / "Microsoft Visual Studio"
               / "Installer" / "vswhere.exe")
    found = run([vswhere, "-latest", "-products", "*", "-requires",
                 "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                 "-property", "installationPath"], env).strip()
    if not found:
        raise RuntimeError("Visual Studio C++ tools not found; pass --dumpbin and --crt-dir.")
    return Path(found) / "VC"


def toolchain(args, env):
    vc = visual_studio(env) if not (args.dumpbin and args.crt_dir) else None
    if not args.dumpbin:
        version = (vc / "Auxiliary/Build/Microsoft.VCToolsVersion.default.txt").read_text().strip()
        args.dumpbin = vc / "Tools/MSVC" / version / "bin/Hostx64/x64/dumpbin.exe"
    if not args.crt_dir:
        release_dirs = []
        for path in (vc / "Redist/MSVC").iterdir():
            if re.fullmatch(r"\d+(?:\.\d+)+", path.name):
                release_dirs.extend(path.glob("x64/Microsoft.VC*.CRT"))
        args.crt_dir = max(release_dirs, key=lambda path: tuple(map(int, path.parents[1].name.split("."))),
                           default=None)
    if not args.dumpbin.is_file() or not args.crt_dir or not args.crt_dir.is_dir():
        raise RuntimeError("MSVC dumpbin or x64 app-local CRT not found; pass --dumpbin and --crt-dir.")


def copy(source, target):
    if not source.is_file():
        raise RuntimeError(f"Missing packaging input: {source}")
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, target)


def copy_data(build, package):
    for name in (EXE, "default_config.json", "default_config_platform.json"):
        copy(build / "src/qt_ui" / name, package / name)

    languages = (ROOT / "po/LINGUAS").read_text(encoding="utf-8").splitlines()
    for code in sorted(code for line in languages for code in line.partition("#")[0].split()):
        rel = Path("po") / code / "LC_MESSAGES/aegisub.mo"
        copy(build / rel, package / rel)
    if not (package / "po/zh_CN/LC_MESSAGES/aegisub.mo").is_file():
        raise RuntimeError("The Simplified Chinese catalog is required.")

    for directory in ("automation/autoload", "automation/include"):
        scripts = sorted(source for source in (ROOT / directory).rglob("*")
                         if source.is_file() and source.suffix in {".lua", ".moon"})
        if not scripts:
            raise RuntimeError(f"No Automation scripts found in {directory}")
        for source in scripts:
            copy(source, package / source.relative_to(ROOT))
    for dictionary in sorted((ROOT / "dictionaries").glob("*.dic")):
        affix = dictionary.with_suffix(".aff")
        if affix.is_file():
            for source in (dictionary, affix):
                copy(source, package / "dictionaries" / source.name)
    for source in sorted((ROOT / "dictionaries").glob("*")):
        if source.is_file() and source.name.upper().startswith(("COPYING", "LICENSE", "LICENCE", "NOTICE", "README")):
            copy(source, package / "dictionaries" / source.name)

    for name in ("COPYING", "LICENCE", "LICENSE"):
        if (ROOT / name).is_file():
            copy(ROOT / name, package / name)
    for name in ("LICENSE", "README.md"):
        copy(ROOT / "src/qt_ui/icons" / name, package / "licenses/Material-Symbols" / name)
    (package / "aegisub-qt.portable").touch()
    (package / "qt.conf").write_bytes(b"[Paths]\nPrefix=.\nPlugins=.\nQmlImports=qml\nTranslations=translations\n")


def deploy(qt, package, env):
    qt_bin = qt / "bin"
    deploy_env = dict(env, PATH=str(qt_bin) + os.pathsep + env["PATH"])
    command = [qt_bin / "windeployqt.exe", "--qtpaths", qt_bin / "qtpaths.exe",
               "--release", "--qmldir", ROOT / "src/qt_ui", "--qml-deploy-dir", package / "qml",
               "--skip-plugin-types", "generic,qmltooling",
               "--include-plugins", "qwindows,qsvg,qsvgicon,qwindowsvistastyle",
               "--no-compiler-runtime", package / EXE]
    result = native(command, deploy_env)
    (AUDIT / "windeployqt.log").write_text(result.stdout, encoding="utf-8", newline="\n")
    if result.returncode:
        raise RuntimeError(f"windeployqt failed. See {AUDIT / 'windeployqt.log'}")
    required = (
        "platforms/qwindows.dll", "imageformats/qsvg.dll", "iconengines/qsvgicon.dll",
        "styles/qwindowsvistastyle.dll", "qml/QtQuick/qmldir", "qml/QtQuick/Controls/qmldir",
        "qml/QtQuick/Controls/Material/qmldir", "qml/QtQuick/Layouts/qmldir",
        "qml/QtQuick/Dialogs/qmldir", "qml/QtQuick/Window/qmldir", "translations/qt_zh_CN.qm",
    )
    for name in required:
        if not (package / name).is_file():
            raise RuntimeError(f"windeployqt did not deploy {name}")


def audit_dependencies(args, package, env):
    system = Path(env["SYSTEMROOT"]) / "System32"
    search_dirs = [args.qt_dir / "bin", *args.dll_dir]
    pending = sorted(path for path in package.rglob("*") if path.suffix.lower() in {".dll", ".exe"})
    imports = {}
    missing = set()
    wx = set()
    raw_log = AUDIT / "dumpbin-dependents.log"
    with raw_log.open("w", encoding="utf-8", newline="\n") as raw:
        while pending:
            path = pending.pop(0)
            relative = path.relative_to(package).as_posix()
            if WX_DLL.fullmatch(path.name):
                wx.add(relative)
            output = run([args.dumpbin, "/nologo", "/dependents", path], env)
            if "Summary" not in output:
                raise RuntimeError(f"Unexpected dumpbin output for {relative}")
            raw.write(f"=== {relative} ===\n{output}\n")
            edges = {}
            for name in sorted({name.lower() for name in IMPORT.findall(output)}):
                if WX_DLL.fullmatch(name):
                    wx.add(f"{relative} -> {name}")
                adjacent = path.parent / name
                local = package / name
                if local.is_file():
                    edges[name] = local.relative_to(package).as_posix()
                elif adjacent.is_file():
                    edges[name] = adjacent.relative_to(package).as_posix()
                elif API_SET.fullmatch(name):
                    edges[name] = "Windows API set"
                elif name.removesuffix(".dll") in SYSTEM_DLLS and (system / name).is_file():
                    edges[name] = "Windows System32"
                else:
                    directories = [args.crt_dir] if CRT_DLL.fullmatch(name) else search_dirs
                    source = next((directory / name for directory in directories
                                   if (directory / name).is_file()), None)
                    if source and not WX_DLL.fullmatch(name):
                        copy(source, local)
                        pending.append(local)
                        edges[name] = name
                    else:
                        edges[name] = "MISSING"
                        missing.add(f"{relative} -> {name}")
            imports[relative] = edges
    dlls = sorted(path for path in imports if path.lower().endswith(".dll"))
    lines = [f"PE images scanned: {len(imports)}", f"Packaged DLLs: {len(dlls)}",
             f"Unresolved imports: {len(missing)}", f"wx DLLs/imports: {len(wx)}",
             "", "Packaged DLLs", *dlls, "", "Resolved imports"]
    for path, edges in sorted(imports.items()):
        lines.append(path)
        lines.extend(f"  {name} -> {target}" for name, target in edges.items())
    (AUDIT / "dll-audit.txt").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    if missing or wx:
        raise RuntimeError("Dependency audit failed:\n" + "\n".join(sorted(missing | wx)))
    return len(imports), len(dlls)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qt-dir", required=True, type=Path, help="matching Qt 6 x64 MSVC kit")
    parser.add_argument("--build-dir", default=ROOT / "build", type=Path)
    parser.add_argument("--dumpbin", type=Path)
    parser.add_argument("--crt-dir", type=Path, help="x64 Microsoft.VC*.CRT redistributable directory")
    parser.add_argument("--dll-dir", action="append", default=[], type=Path,
                        help="additional explicit third-party DLL directory")
    args = parser.parse_args()
    if sys.platform != "win32" or sys.maxsize <= 2**32:
        parser.error("Run with 64-bit Python on Windows.")
    args.qt_dir = args.qt_dir.resolve()
    args.build_dir = args.build_dir.resolve()
    args.dll_dir = [path.resolve() for path in args.dll_dir]
    if args.dumpbin:
        args.dumpbin = args.dumpbin.resolve()
    if args.crt_dir:
        args.crt_dir = args.crt_dir.resolve()
    AUDIT.mkdir(parents=True, exist_ok=True)
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    if OUTPUT.is_symlink() or OUTPUT.is_junction() or OUTPUT.parent.resolve() != OUTPUT.parent:
        raise RuntimeError("Refusing to replace a redirected output directory.")
    with tempfile.TemporaryDirectory(prefix="portable-", dir=OUTPUT.parent) as scratch:
        work = Path(scratch)
        env = dict(os.environ, TEMP=scratch, TMP=scratch, VSLANG="1033")
        toolchain(args, env)
        package = work / OUTPUT.name
        copy_data(args.build_dir, package)
        deploy(args.qt_dir, package, env)
        images, dlls = audit_dependencies(args, package, env)
        files = [path for path in package.rglob("*") if path.is_file()]
        size = sum(path.stat().st_size for path in files)
        previous = work / "previous"
        if OUTPUT.exists():
            OUTPUT.rename(previous)
        try:
            package.rename(OUTPUT)
        except OSError:
            if previous.exists():
                previous.rename(OUTPUT)
            raise
    summary = (f"{len(files)} files, {size} bytes ({size / 2**20:.2f} MiB)\n"
               f"{images} PE images, {dlls} DLLs, 0 unresolved imports, 0 wx DLLs/imports\n")
    (AUDIT / "package-summary.txt").write_text(summary, encoding="utf-8", newline="\n")
    print(f"{OUTPUT}\n{summary}", end="")


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError) as error:
        sys.exit(str(error))
