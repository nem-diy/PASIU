#!/usr/bin/env python3
import argparse
import hashlib
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[2]
VERSION = re.search(r"project\(pasiu VERSION ([\d.]+)", (ROOT / "CMakeLists.txt").read_text()).group(1)


def run(*args, **kwargs):
    return subprocess.run([str(x) for x in args], check=True, **kwargs)


def archive_source(destination):
    with tarfile.open(destination, "w:gz") as archive:
        for entry in ("CMakeLists.txt", "README.md", "build-all", "flake.nix", "flake.lock",
                      "src", "tests", "translations", "packaging", "assets"):
            archive.add(ROOT / entry, f"pasiu-{VERSION}/{entry}",
                        filter=lambda item: None if "__pycache__" in Path(item.name).parts else item)


def build_and_test(work, jobs):
    build = work / "build"
    run("cmake", "-S", ROOT, "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_INSTALL_PREFIX=/usr", "-DBUILD_TESTING=ON")
    run("cmake", "--build", build, "--parallel", jobs)
    run("ctest", "--test-dir", build, "--output-on-failure")
    return build


def debian(target, work, stage, jobs, os_info):
    build = build_and_test(work, jobs)
    package = stage / "root"
    run("cmake", "--install", build, "--strip", env=dict(os.environ, DESTDIR=str(package)))
    run("desktop-file-validate", package / "usr/share/applications/pasiu.desktop")
    metadata = stage / "debian"
    metadata.mkdir()
    (metadata / "control").write_text("Source: pasiu\nSection: graphics\nPriority: optional\nMaintainer: PASIU contributors <pasiu@localhost>\n\nPackage: pasiu\nArchitecture: any\nDescription: Photo layout and scanning\n")
    binary = package / "usr/bin/pasiu"
    arch = run("dpkg", "--print-architecture", capture_output=True, text=True).stdout.strip()
    deps = run("dpkg-shlibdeps", "-O", binary, cwd=stage, capture_output=True, text=True).stdout
    needed = next(line.removeprefix("shlibs:Depends=") for line in deps.splitlines() if line.startswith("shlibs:Depends="))
    svg_owner = run("dpkg-query", "-S", "*/qt6/plugins/iconengines/libqsvgicon.so", capture_output=True, text=True).stdout.split(":", 1)[0]
    control = package / "DEBIAN"
    control.mkdir()
    version = f"{VERSION}-1~{target}{os_info['VERSION_ID']}"
    (control / "control").write_text(
        f"Package: pasiu\nVersion: {version}\nArchitecture: {arch}\nSection: graphics\nPriority: optional\n"
        "Maintainer: PASIU contributors <pasiu@localhost>\n"
        f"Depends: {needed}, qt6-qpa-plugins, {svg_owner}, qt6-image-formats-plugins\n"
        "Recommends: sane-utils, qt6-translations-l10n, qt6-wayland\n"
        "Description: Photo layout editor for printing and scanning\n"
        " Scale photos to physical dimensions, create collages and import scans.\n")
    doc = package / "usr/share/doc/pasiu"
    doc.mkdir(parents=True)
    shutil.copyfile(ROOT / "assets/breeze-icons/COPYING-ICONS", doc / "copyright")
    result = stage / f"pasiu_{version}_{arch}.deb"
    run("dpkg-deb", "--root-owner-group", "--build", package, result)
    run("dpkg-deb", "--info", result)
    return [result]


def rpm(target, work, stage, jobs):
    top = work / "rpmbuild"
    for folder in ("BUILD", "BUILDROOT", "RPMS", "SOURCES", "SPECS", "SRPMS", "tmp"):
        (top / folder).mkdir(parents=True, exist_ok=True)
    archive_source(top / f"SOURCES/pasiu-{VERSION}.tar.gz")
    args = ["rpmbuild", "-bb", "--define", f"_topdir {top}", "--define", f"_tmppath {top}/tmp",
            "--define", f"_smp_build_ncpus {jobs}", "--define", "debug_package %{nil}"]
    if target == "opensuse":
        args += ["--define", "dist .tw"]
    elif target == "leap":
        args += ["--define", "dist .leap16.0"]
    spec = top / "SPECS/pasiu.spec"
    template = (ROOT / "packaging/pasiu.spec.in").read_text()
    spec.write_text(template.replace("@VERSION@", VERSION))
    run(*args, spec)
    candidates = sorted((top / "RPMS").glob(f"*/pasiu-{VERSION}-*.rpm"))
    if len(candidates) != 1:
        raise RuntimeError(f"Expected one PASIU RPM in {top}/RPMS, found {candidates}")
    run("rpm", "-K", candidates[0])
    result = stage / candidates[0].name
    shutil.copy2(candidates[0], result)
    return [result]


def archlinux(work, stage, jobs):
    build = work / "makepkg"
    build.mkdir(exist_ok=True)
    archive = build / f"pasiu-{VERSION}.tar.gz"
    archive_source(archive)
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    template = (ROOT / "packaging/linux/PKGBUILD.in").read_text()
    (build / "PKGBUILD").write_text(template.replace("@VERSION@", VERSION).replace("@SHA256@", digest))
    run("makepkg", "--cleanbuild", "--force", "--noconfirm", cwd=build,
        env=dict(os.environ, PKGDEST=str(stage), CMAKE_BUILD_PARALLEL_LEVEL=str(jobs), MAKEFLAGS=f"-j{jobs}"))
    packages = list(stage.glob(f"pasiu-{VERSION}-*.pkg.tar.zst"))
    if len(packages) != 1:
        raise RuntimeError("makepkg did not produce the PASIU package")
    run("pacman", "-Qip", packages[0])
    return packages


def release_filename(filename, version):
    prefix = rf"pasiu-{re.escape(version)}"
    rpm = re.fullmatch(prefix + r"-[0-9]+\.(.+)\.([^.]+)\.rpm", filename)
    if rpm:
        distro, arch = rpm.groups()
        return f"PASIU.{version}.{distro}.{arch}.rpm"
    deb = re.fullmatch(rf"pasiu_{re.escape(version)}-[0-9]+~([^_]+)_([^_]+)\.deb", filename)
    if deb:
        distro, arch = deb.groups()
        return f"PASIU.{version}.{distro}.{arch}.deb"
    return re.sub(rf"^{prefix}-[0-9]+-(?=[^.]+\.pkg\.tar\.zst$)", f"PASIU.{version}.", filename)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("target", choices=["debian", "ubuntu", "fedora", "opensuse", "leap", "arch", "appimage"])
    parser.add_argument("--work", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--jobs", default=str(min(8, os.cpu_count() or 1)))
    args = parser.parse_args()
    work, output = args.work.resolve(), args.output.resolve()
    work.mkdir(parents=True, exist_ok=True)
    output.mkdir(parents=True, exist_ok=True)
    info = dict(line.rstrip().split("=", 1) for line in Path("/etc/os-release").read_text().splitlines() if "=" in line) if Path("/etc/os-release").exists() else {}
    info = {k: v.strip('"') for k, v in info.items()}
    systems = {"debian": "debian", "ubuntu": "ubuntu", "arch": "arch", "fedora": "fedora", "opensuse": "opensuse-tumbleweed", "leap": "opensuse-leap"}
    if args.target in systems and info.get("ID") != systems[args.target]:
        parser.error(f"{args.target} must be built in a {systems[args.target]} environment")
    if args.target == "leap" and info.get("VERSION_ID") != "16.0":
        parser.error("leap requires openSUSE Leap 16.0")
    with tempfile.TemporaryDirectory(dir=output) as directory:
        stage = Path(directory)
        if args.target in ("debian", "ubuntu"):
            artifacts = debian(args.target, work, stage, args.jobs, info)
        elif args.target in ("fedora", "opensuse", "leap"):
            artifacts = rpm(args.target, work, stage, args.jobs)
        elif args.target == "arch":
            artifacts = archlinux(work, stage, args.jobs)
        else:
            build = build_and_test(work, args.jobs)
            app = stage / f"PASIU.{VERSION}.{platform.machine()}.AppImage"
            run(ROOT / "packaging/build-appimage.sh", build, app)
            run(app, "--version", env=dict(os.environ, APPIMAGE_EXTRACT_AND_RUN="1", QT_QPA_PLATFORM="offscreen"))
            artifacts = [app]
        for artifact in artifacts:
            destination = output / release_filename(artifact.name, VERSION)
            artifact.replace(destination)
            print(destination)


if __name__ == "__main__":
    main()
