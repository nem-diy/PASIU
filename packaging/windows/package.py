import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


SYSTEM_LIBRARIES = set("""
advapi32 authz bcrypt cabinet cfgmgr32 comctl32 comdlg32 crypt32 cryptbase
d2d1 d3d9 d3d11 d3d12 d3dcompiler_47 dcomp dnsapi dwmapi dwrite dxgi gdi32
gdiplus imm32 iphlpapi kernel32 kernelbase mpr mscms msvcrt msimg32 ncrypt
netapi32 normaliz ntdll ole32 oleacc oleaut32 opengl32 powrprof propsys
rpcrt4 secur32 setupapi shcore shell32 shlwapi ucrtbase user32 userenv usp10
uxtheme version winhttp winmm winscard winspool.drv wintrust ws2_32 wtsapi32
""".split())


def check_binary(binary, inspector):
    dumpbin = Path(inspector).stem.lower() == "dumpbin"
    command = [inspector, "/nologo", "/headers", "/dependents"] if dumpbin else [inspector, "-p"]
    headers = subprocess.check_output([*command, str(binary)], encoding="utf-8", errors="replace")
    with binary.open("rb") as handle:
        if handle.read(2) != b"MZ":
            raise ValueError("Expected a Windows executable")
        handle.seek(0x3c)
        header = int.from_bytes(handle.read(4), "little")
        handle.seek(header)
        if handle.read(6) != b"PE\0\0\x64\x86":
            raise ValueError("Expected a Windows x64 executable")
    if dumpbin:
        matches = re.findall(r"^\s+([\w.-]+\.(?:dll|drv))\s*$", headers, re.M | re.I)
    else:
        matches = re.findall(r"DLL Name:\s*([^\s]+)", headers, re.I)
    if not matches:
        raise ValueError("The import table could not be read")
    external = {name for name in matches if not name.lower().startswith(("api-ms-win-", "ext-ms-win-"))
                and name.lower().removesuffix(".dll") not in SYSTEM_LIBRARIES}
    if external:
        raise ValueError("The portable executable needs external libraries: " + ", ".join(sorted(external)))


def main():
    parser = argparse.ArgumentParser(description="Package a standalone x64 PASIU executable")
    parser.add_argument("binary", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--makensis", default="makensis")
    parser.add_argument("--inspector", default=shutil.which("dumpbin") or "objdump")
    options = parser.parse_args()
    binary = options.binary.resolve(strict=True)
    packaging = Path(__file__).resolve().parent
    project = (packaging.parent.parent / "CMakeLists.txt").read_text(encoding="utf-8")
    version = re.search(r"project\(pasiu VERSION ([\d.]+)", project).group(1)
    stem = f"PASIU-{version}-Windows-x64"
    check_binary(binary, options.inspector)
    options.output.mkdir(parents=True, exist_ok=True)
    output = options.output.resolve()
    with tempfile.TemporaryDirectory(dir=output) as directory:
        staging = Path(directory)
        portable = staging / f"{stem}.exe"
        installer = staging / f"{stem}-Setup.exe"
        shutil.copy2(binary, portable)
        flag = "/" if os.name == "nt" else "-"
        subprocess.run([options.makensis, f"{flag}V2", f"{flag}DPASIU_VERSION={version}",
                        f"{flag}DPASIU_BINARY={portable}", f"{flag}DPASIU_SETUP={installer}",
                        str(packaging / "setup.nsi")], cwd=packaging, check=True)
        if not installer.is_file():
            raise ValueError("The installer was not created")
        for artifact in (portable, installer):
            if os.name != "nt":
                artifact.chmod(0o755)
            artifact.replace(output / artifact.name)
            print(output / artifact.name)


if __name__ == "__main__":
    main()
