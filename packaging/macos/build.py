#!/usr/bin/env python3
import argparse
import gzip
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
import zipfile
sys.dont_write_bytecode = True
from verify import verify_adhoc

ROOT = Path(__file__).resolve().parents[2]
NATIVE = sys.platform == 'darwin'
ARCHES = ('arm64', 'x86_64')
APP_BINARY = Path('Contents/MacOS/PASIU')
PLUGINS = ('platforms/libqcocoa', 'styles/libqmacstyle', 'iconengines/libqsvgicon',
           'imageformats/libqjpeg', 'imageformats/libqtiff', 'imageformats/libqwebp',
           'imageformats/libqsvg', 'imageformats/libqmacheif', 'imageformats/libqmacjp2',
           'networkinformation/libqapplenetworkinformation', 'tls/libqsecuretransportbackend')


def run(*args, **kwargs):
    return subprocess.run([str(x) for x in args], check=True, **kwargs)


def output(*args):
    return run(*args, capture_output=True, text=True).stdout


def checked_tool(name):
    path = shutil.which(name)
    if not path:
        raise ValueError(f'The macOS builder needs {name} on PATH')
    return path


def compile_app(build, qt, architectures, jobs, flags):
    run('cmake', '-S', ROOT, '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
        '-DBUILD_TESTING=ON', f'-DCMAKE_PREFIX_PATH={qt}', '-DCMAKE_OSX_DEPLOYMENT_TARGET=13.0',
        f'-DCMAKE_OSX_ARCHITECTURES={architectures}', *flags)
    run('cmake', '--build', build, '--parallel', jobs)
    return build / 'PASIU.app'


def make_app(work, bundle, qt, jobs, settings):
    flags = list(settings.get('cmake_args', []))
    if NATIVE:
        build = work / 'universal'
        app = compile_app(build, qt, ';'.join(ARCHES), jobs, flags)
        run('ctest', '--test-dir', build, '--output-on-failure')
        shutil.copytree(app, bundle, symlinks=True)
        run(qt / 'bin/macdeployqt', bundle, '-always-overwrite', '-no-strip')
        return
    sdk = settings.get('sdk') or os.environ.get('PASIU_MAC_SDK')
    if not sdk or not (Path(sdk) / 'SDKSettings.plist').is_file():
        raise ValueError('Set macos.sdk or PASIU_MAC_SDK to an Apple macOS SDK directory')
    clang = checked_tool('clang')
    os.environ.update(PASIU_MAC_SDK=str(sdk), PASIU_MAC_QT=str(qt), PASIU_LLVM=str(Path(clang).parent),
                      PASIU_CLANG_RESOURCES=settings.get('clang_resources') or output(clang, '-print-resource-dir').strip())
    flags += [f'-DCMAKE_OSX_SYSROOT={sdk}', f'-DCMAKE_TOOLCHAIN_FILE={ROOT}/packaging/macos/cross.cmake',
              f"-DQT_HOST_PATH={settings.get('host_qt') or os.environ.get('PASIU_MAC_HOST_QT', '/usr')}",
              '-DPASIU_MAC_BUNDLED=ON']
    apps = [compile_app(work / arch, qt, arch, jobs, flags) for arch in ARCHES]
    shutil.copytree(apps[0], bundle, symlinks=True)
    run('llvm-lipo', '-create', *(app / APP_BINARY for app in apps), '-output', bundle / APP_BINARY)
    deploy_qt(bundle, qt)


def copy_framework(qt, destination, name):
    source = qt / 'lib' / (name + '.framework') / 'Versions/A'
    framework = destination / (name + '.framework')
    version = framework / 'Versions/A'
    version.mkdir(parents=True)
    shutil.copy2(source / name, version / name)
    shutil.copytree(source / 'Resources', version / 'Resources', symlinks=True, ignore=shutil.ignore_patterns('*.prl'))
    (framework / 'Versions/Current').symlink_to('A')
    for link in (name, 'Resources'):
        (framework / link).symlink_to('Versions/Current/' + link)
    return version / name


def dependencies(binary, arch):
    listing = output('otool' if NATIVE else 'llvm-otool', '-arch', arch, '-L', binary)
    return {line.strip().split(' (compatibility version', 1)[0] for line in listing.splitlines() if line.startswith('\t')}


def deploy_qt(bundle, qt):
    contents = bundle / 'Contents'
    frameworks = contents / 'Frameworks'
    pending = [bundle / APP_BINARY]
    for plugin in PLUGINS:
        path = contents / 'PlugIns' / (plugin + '.dylib')
        path.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(qt / 'plugins' / (plugin + '.dylib'), path)
        pending.append(path)
    while pending:
        binary = pending.pop()
        for dependency in dependencies(binary, 'arm64'):
            match = re.fullmatch(r'@rpath/(Qt\w+)\.framework/Versions/A/\1', dependency)
            if match and not (frameworks / dependency.removeprefix('@rpath/')).exists():
                pending.append(copy_framework(qt, frameworks, match[1]))


def verify_dependencies(bundle):
    contents = bundle / 'Contents'
    binaries = [bundle / APP_BINARY, *(contents / 'PlugIns').rglob('*.dylib')]
    for framework in (contents / 'Frameworks').glob('*.framework'):
        binaries.append((framework / framework.stem).resolve(strict=True))
    for binary in binaries:
        lipo = 'lipo' if NATIVE else 'llvm-lipo'
        actual = set(output(lipo, '-archs', binary).split())
        if actual != set(ARCHES):
            raise ValueError(f'{binary.name} has unexpected architectures {actual}')
        for arch in ARCHES:
            for dep in dependencies(binary, arch):
                if dep.startswith(('/System/Library/', '/usr/lib/')):
                    continue
                if dep.startswith('@rpath/') and (contents / 'Frameworks' / dep.removeprefix('@rpath/')).is_file():
                    continue
                if dep.startswith('@executable_path/') and (contents / 'MacOS' / dep.removeprefix('@executable_path/')).is_file():
                    continue
                if dep.startswith('@loader_path/') and (binary.parent / dep.removeprefix('@loader_path/')).is_file():
                    continue
                raise ValueError(f'{binary.name} ({arch}) cannot resolve {dep} in PASIU.app')
    return binaries


def make_installer(payload, bundle, package, info):
    identifier = info['CFBundleIdentifier']
    version = info['CFBundleShortVersionString']
    if NATIVE:
        run('pkgbuild', '--root', payload, '--ownership', 'recommended', '--identifier', identifier,
            '--version', version, '--install-location', '/Applications', package)
        return
    metadata = payload.parent / 'component'
    metadata.mkdir()
    run('mkbom', '-u', '0', '-g', '0', payload, metadata / 'Bom')
    entries = [Path('.'), *(p.relative_to(payload) for p in sorted(payload.rglob('*')))]
    wanted = {p.as_posix() for p in entries}
    listed = {Path(p).as_posix() for p in output('lsbom', '-s', metadata / 'Bom').splitlines()}
    if listed != wanted:
        raise ValueError('Installer bill of materials does not match the application files')
    names = b'\0'.join(os.fsencode(str(p)) for p in entries) + b'\0'
    archive = payload.parent / 'payload.cpio'
    with archive.open('wb') as stream:
        run('cpio', '--null', '--create', '--format=odc', '--owner=0:0', '--quiet', input=names, cwd=payload, stdout=stream)
    with archive.open('rb') as raw, gzip.open(metadata / 'Payload', 'wb', compresslevel=6) as compressed:
        shutil.copyfileobj(raw, compressed)
    size = sum((payload / p).lstat().st_size for p in entries if not stat.S_ISDIR((payload / p).lstat().st_mode))
    root = ET.Element('pkg-info', {'format-version': '2', 'identifier': identifier, 'version': version,
                                   'install-location': '/Applications', 'auth': 'root', 'relocatable': 'false'})
    ET.SubElement(root, 'payload', {'installKBytes': str((size + 1023) // 1024), 'numberOfFiles': str(len(entries))})
    ET.SubElement(ET.SubElement(root, 'bundle-version'), 'bundle', {'path': './' + bundle.name, 'id': identifier,
                  'CFBundleVersion': info['CFBundleVersion'], 'CFBundleShortVersionString': version})
    ET.ElementTree(root).write(metadata / 'PackageInfo', encoding='utf-8', xml_declaration=True)
    run('xar', '--compression', 'none', '-cf', package, 'Bom', 'PackageInfo', 'Payload', cwd=metadata)
    if set(output('xar', '-tf', package).splitlines()) != {'Bom', 'PackageInfo', 'Payload'}:
        raise ValueError('Incomplete macOS installer')


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--jobs', default='4')
    args = parser.parse_args()
    settings = json.loads(os.environ.get('PASIU_MAC_SETTINGS', '{}'))
    prefix = settings.get('qt') or os.environ.get('PASIU_MAC_QT')
    if not prefix and NATIVE:
        prefix = output('qtpaths', '--query', 'QT_INSTALL_PREFIX').strip()
    if not prefix or not (Path(prefix) / 'lib/QtCore.framework').is_dir():
        parser.error('Set macos.qt or PASIU_MAC_QT to a universal macOS Qt installation')
    qt = Path(prefix).resolve()
    work, dest = args.work.resolve(), args.output.resolve()
    work.mkdir(parents=True, exist_ok=True)
    dest.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=work) as directory:
        payload = Path(directory) / 'root'
        payload.mkdir()
        bundle = payload / 'PASIU.app'
        make_app(work, bundle, qt, args.jobs, settings)
        resources = bundle / 'Contents/Resources'
        (resources / 'qt.conf').write_text('[Paths]\nPlugins=PlugIns\nTranslations=Resources/translations\n')
        translations = resources / 'translations'
        translations.mkdir(exist_ok=True)
        shutil.copy2(qt / 'translations/qtbase_pl.qm', translations)
        shutil.copy2(ROOT / 'assets/breeze-icons/COPYING-ICONS', resources)
        shutil.copy2(ROOT / 'packaging/third-party.txt', resources / 'Qt-third-party-notices.txt')
        binaries = verify_dependencies(bundle)
        if NATIVE:
            run('codesign', '--force', '--deep', '--sign', '-', bundle)
            run('codesign', '--verify', '--deep', '--strict', bundle)
        else:
            run('rcodesign', 'sign', bundle)
            for binary in binaries:
                files = {}
                if binary == bundle / APP_BINARY:
                    files = {-1: bundle / 'Contents/Info.plist', -3: bundle / 'Contents/_CodeSignature/CodeResources'}
                elif binary.parent.parent.name == 'Versions':
                    files = {-1: binary.parent / 'Resources/Info.plist', -3: binary.parent / '_CodeSignature/CodeResources'}
                verify_adhoc(binary, ARCHES, files)
        info = plistlib.loads((bundle / 'Contents/Info.plist').read_bytes())
        stem = f"PASIU.{info['CFBundleShortVersionString']}.macOS.universal"
        portable = dest / (stem + '.zip')
        if NATIVE:
            run('ditto', '-c', '-k', '--sequesterRsrc', '--keepParent', bundle, portable)
        else:
            run('zip', '-q', '-r', '-y', portable, bundle.name, cwd=payload)
        with zipfile.ZipFile(portable) as contents:
            if contents.testzip() is not None:
                raise ValueError('Invalid standalone app archive')
        make_installer(payload, bundle, dest / (stem + '.pkg'), info)


if __name__ == '__main__':
    main()
