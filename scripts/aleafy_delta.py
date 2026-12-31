"""Build OSD1 patches from final, signed artifacts. Never repackage the target."""
import argparse
from pathlib import Path
import re
import struct

# Content-defined boundaries resynchronize after insertions in compressed files.
ANCHOR = re.compile(rb'\x9f[\x14-\x1b]')
NAME = re.compile(r'Osmium-Aleafy-(Android-arm64|Android-x86_64|Windows-x64)-v[0-9.]+-(\d+)(\.apk|-Setup\.exe)')


def chunks(data):
    start = 0
    for match in ANCHOR.finditer(data):
        end = match.end()
        if end - start >= 1024:
            yield start, data[start:end]
            start = end
    if start < len(data):
        yield start, data[start:]


def encode(old, new):
    offsets = {chunk: pos for pos, chunk in chunks(old)}
    patch = bytearray(b'OSD1')
    for i, (_, chunk) in enumerate(chunks(new)):
        if i >= 100000:
            return new
        offset = offsets.get(chunk)
        if offset is None:
            patch.extend(struct.pack('>i', -len(chunk)))
            patch.extend(chunk)
        else:
            patch.extend(struct.pack('>ii', len(chunk), offset))
    return patch


def generate(previous, target):
    match = NAME.fullmatch(target.name)
    if not match:
        return
    for base in previous.iterdir():
        old = NAME.fullmatch(base.name)
        if not old or old[1] != match[1] or old[3] != match[3] or int(old[2]) >= int(match[2]):
            continue
        path = target.with_name(f'{target.name}.from-r{old[2]}.osd')
        data = target.read_bytes()
        patch = encode(base.read_bytes(), data)
        if len(patch) >= len(data) * 0.9:
            path.unlink(missing_ok=True)
            print('Skipping low savings:', path.name)
            continue
        path.write_bytes(patch)
        print(path.name, f'{len(patch):,} bytes, {1-len(patch)/len(data):.1%} saved')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('previous', type=Path)
    parser.add_argument('current', type=Path)
    args = parser.parse_args()
    for file in args.current.iterdir():
        generate(args.previous, file)
