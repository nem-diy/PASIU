import json
import re
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BUILD = runpy.run_path(str(ROOT / 'build-all'))
VERSION = BUILD['VERSION']


class ReleaseTests(unittest.TestCase):
    def test_platform_files(self):
        expected = {
            'windows': ['PASIU-{}-Windows-x64.exe', 'PASIU-{}-Windows-x64-Setup.exe'],
            'macos': ['PASIU-{}-macOS-universal.zip', 'PASIU-{}-macOS-universal.pkg'],
            'arch': ['pasiu-{}-x86_64.pkg.tar.zst'], 'nix': ['pasiu-{}-x86_64-linux.nix-export.gz'],
            'fedora': ['pasiu-{}-fc44-x86_64.rpm'], 'opensuse': ['pasiu-{}-tw-x86_64.rpm'],
            'ubuntu': ['pasiu-{}-ubuntu24.04-amd64.deb'], 'debian': ['pasiu-{}-debian13-amd64.deb'],
            'leap': ['pasiu-{}-leap16.0-x86_64.rpm'],
            'appimage': ['PASIU-{}-x86_64.AppImage'],
        }
        self.assertEqual(set(expected), set(BUILD['TARGETS']))
        for target, patterns in expected.items():
            with self.subTest(target=target), tempfile.TemporaryDirectory() as folder:
                path = Path(folder)
                files = [path / name.format(VERSION) for name in patterns]
                for file in files:
                    file.write_bytes(b'package')
                self.assertEqual(BUILD['release_files'](path, target), sorted(files))
                files[0].write_bytes(b'')
                with self.assertRaises(RuntimeError):
                    BUILD['release_files'](path, target)
                files[0].unlink()
                with self.assertRaises(RuntimeError):
                    BUILD['release_files'](path, target)

    def test_download_names_use_hyphens_and_omit_the_package_revision(self):
        rename = runpy.run_path(str(ROOT / 'packaging/linux/build.py'))['release_filename']
        for original, expected in [
            ('pasiu-1.0-1.fc44.x86_64.rpm', 'pasiu-1.0-fc44-x86_64.rpm'),
            ('pasiu-1.0-1.leap16.0.x86_64.rpm', 'pasiu-1.0-leap16.0-x86_64.rpm'),
            ('pasiu-1.0-2.tw.x86_64.rpm', 'pasiu-1.0-tw-x86_64.rpm'),
            ('pasiu_1.0-1~debian13_amd64.deb', 'pasiu-1.0-debian13-amd64.deb'),
            ('pasiu_1.0-1~ubuntu24.04_amd64.deb', 'pasiu-1.0-ubuntu24.04-amd64.deb'),
            ('pasiu-1.0-1-aarch64.pkg.tar.zst', 'pasiu-1.0-aarch64.pkg.tar.zst'),
            ('PASIU-1.0-x86_64.AppImage', 'PASIU-1.0-x86_64.AppImage'),
        ]:
            with self.subTest(original=original):
                self.assertEqual(rename(original, '1.0'), expected)
                self.assertEqual(rename(expected, '1.0'), expected)

    def test_rpm_version_comes_from_project(self):
        template = (ROOT / 'packaging/pasiu.spec.in').read_text()
        version = re.search(r'^Version:\s+(\S+)$', template, re.MULTILINE)
        self.assertIsNotNone(version)
        self.assertEqual(version.group(1), '@VERSION@')

    def test_invalid_target_preserves_releases(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder)
            before = path / 'previous-package'
            before.write_bytes(b'previous')
            config = path / 'config.json'
            config.write_text(json.dumps({'work': str(path / 'cache')}))
            result = subprocess.run([sys.executable, str(ROOT / 'build-all'), '--config', str(config),
                                     '--output', str(path), 'fedora', 'unknown'], capture_output=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertEqual(before.read_bytes(), b'previous')
            self.assertFalse((path / 'cache').exists())


if __name__ == '__main__':
    unittest.main()
