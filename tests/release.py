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
            'windows': ['Pasiu-{}-Windows-x64.exe', 'Pasiu-{}-Windows-x64-Setup.exe'],
            'macos': ['Pasiu-{}-macOS-universal.zip', 'Pasiu-{}-macOS-universal.pkg'],
            'arch': ['pasiu-{}-1-x86_64.pkg.tar.zst'], 'nix': ['pasiu-{}-x86_64-linux.nix-export.gz'],
            'fedora': ['pasiu-{}-1.fc44.x86_64.rpm'], 'opensuse': ['pasiu-{}-1.tw.x86_64.rpm'],
            'ubuntu': ['pasiu_{}-1~ubuntu24.04_amd64.deb'], 'debian': ['pasiu_{}-1~debian13_amd64.deb'],
            'appimage': ['Pasiu-{}-x86_64.AppImage'],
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
