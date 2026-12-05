import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile


def verify_slice(data, resources):
    if struct.unpack_from('<I', data)[0] != 0xfeedfacf:
        raise ValueError('Expected a 64-bit Mach-O executable')
    position = 32
    signature = None
    for _ in range(struct.unpack_from('<I', data, 16)[0]):
        command, length = struct.unpack_from('<II', data, position)
        if command == 0x1d:
            offset, size = struct.unpack_from('<II', data, position + 8)
            signature = memoryview(data)[offset:offset + size]
            break
        position += length
    if signature is None or struct.unpack_from('>I', signature)[0] != 0xfade0cc0:
        raise ValueError('Missing embedded Mach-O code signature')
    verified = 0
    for index in range(struct.unpack_from('>I', signature, 8)[0]):
        _, start = struct.unpack_from('>II', signature, 12 + index * 8)
        directory = signature[start:]
        if struct.unpack_from('>I', directory)[0] != 0xfade0c02:
            continue
        _, size, _, flags, hashes, _, special, slots, limit = struct.unpack_from('>9I', directory)
        width, kind, _, page_log = struct.unpack_from('4B', directory, 36)
        algorithm = {1: 'sha1', 2: 'sha256', 3: 'sha256', 4: 'sha384'}[kind]
        page = 1 << page_log if page_log else limit
        if not (flags & 2) or not page or not width or not 0 < limit <= len(data) or slots != (limit + page - 1) // page:
            raise ValueError('Invalid ad hoc code directory')
        if hashes - special * width < 0 or hashes + slots * width > size or size > len(directory):
            raise ValueError('Invalid code signature hash table')
        def check(slot, content):
            first = hashes + slot * width
            if hashlib.new(algorithm, content).digest()[:width] != directory[first:first + width]:
                raise ValueError(f'Code signature digest mismatch in slot {slot}')
        for slot in range(slots):
            check(slot, data[slot * page:min((slot + 1) * page, limit)])
        for slot, path in resources.items():
            if special < -slot:
                raise ValueError(f'Missing signed resource slot {slot}')
            check(slot, path.read_bytes())
        verified += 1
    if not verified:
        raise ValueError('No signed code directory')


def verify_adhoc(binary, arches, resources):
    with tempfile.TemporaryDirectory() as directory:
        for arch in arches:
            thin = Path(directory) / arch
            subprocess.run(['llvm-lipo', str(binary), '-thin', arch, '-output', str(thin)], check=True)
            try:
                verify_slice(thin.read_bytes(), resources)
            except (ValueError, KeyError, struct.error) as error:
                raise ValueError(f'{binary.name} ({arch}): {error}') from error
