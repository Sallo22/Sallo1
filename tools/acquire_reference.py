#!/usr/bin/env python3
"""Extract only the reference executable, IL2CPP metadata, and Info.plist.

Uses bounded HTTP ranges. It neither downloads game assets nor decrypts code.
"""
import argparse
import binascii
import io
import json
from pathlib import Path
import struct
import urllib.request
import zipfile
import zlib

REFERENCE_URL = "https://archive.org/download/ap-standoff-2-0.27.2/%5BAP%5D%20Standoff%202%20%280.27.2%29.ipa"
PACKAGE_SIZE = 2456484094
ENTRIES = {
    "Payload/Standoff2.app/Info.plist": "Info.plist",
    "Payload/Standoff2.app/Standoff2": "Standoff2",
    "Payload/Standoff2.app/Frameworks/UnityFramework.framework/UnityFramework": "UnityFramework",
    "Payload/Standoff2.app/Data/Managed/Metadata/global-metadata.dat": "global-metadata.dat",
}


class RangeFile(io.RawIOBase):
    def __init__(self, url, size):
        self.url, self.size, self.position = url, size, 0
        self.transferred = 0

    def seekable(self):
        return True

    def readable(self):
        return True

    def tell(self):
        return self.position

    def seek(self, offset, whence=0):
        self.position = (0, self.position, self.size)[whence] + offset
        if self.position < 0:
            raise ValueError("Negative seek")
        return self.position

    def read(self, size=-1):
        size = min(self.size - self.position, size if size >= 0 else self.size)
        if size <= 0:
            return b""
        if size > 8 * 1024 * 1024:
            raise ValueError("HTTP range exceeds 8 MiB")
        start, end = self.position, self.position + size - 1
        request = urllib.request.Request(self.url, headers={
            "User-Agent": "Aero-reference-inspection/1",
            "Accept-Encoding": "identity",
            "Range": f"bytes={start}-{end}",
        })
        with urllib.request.urlopen(request, timeout=30) as response:
            if response.status != 206 or response.headers.get("Content-Range") != f"bytes {start}-{end}/{self.size}":
                raise OSError("Server did not honor the exact bounded range")
            self.url = response.geturl()
            data = response.read(size + 1)
            if len(data) != size:
                raise OSError("Unexpected range length")
        self.position += size
        self.transferred += size
        return data


def acquire(destination, selection=None):
    destination.mkdir(parents=True, exist_ok=True)
    source = RangeFile(REFERENCE_URL, PACKAGE_SIZE)
    receipt = {"url": REFERENCE_URL, "package_size": PACKAGE_SIZE, "files": []}
    with zipfile.ZipFile(source) as archive:
        for path, output in ENTRIES.items():
            if selection and output not in selection:
                continue
            entry = archive.getinfo(path)
            if entry.flag_bits & 1:
                raise ValueError("Encrypted ZIP entry is not supported")
            if entry.compress_type not in (0, 8) or entry.file_size > 128 * 1024 * 1024:
                raise ValueError("Unsupported compression or excessive member size")
            source.seek(entry.header_offset)
            header = source.read(30)
            if header[:4] != b"PK\x03\x04":
                raise ValueError("Invalid local ZIP header")
            name_size, extra_size = struct.unpack_from("<HH", header, 26)
            source.seek(entry.header_offset + 30 + name_size + extra_size)
            decoder = zlib.decompressobj(-15) if entry.compress_type == 8 else None
            data = bytearray()
            remaining = entry.compress_size
            print(f"Reading {output}: {entry.compress_size} compressed bytes", flush=True)
            while remaining:
                chunk = source.read(min(remaining, 8 * 1024 * 1024))
                remaining -= len(chunk)
                data.extend(decoder.decompress(chunk) if decoder else chunk)
                if len(data) > entry.file_size:
                    raise ValueError("Decoded member exceeds declared size")
            if decoder:
                data.extend(decoder.flush())
                if not decoder.eof:
                    raise ValueError("Truncated deflate stream")
            if len(data) != entry.file_size or binascii.crc32(data) & 0xFFFFFFFF != entry.CRC:
                raise ValueError("ZIP member integrity check failed")
            (destination / output).write_bytes(data)
            receipt["files"].append({"path": path, "output": output, "size": len(data), "zip_crc32": f"{entry.CRC:08x}"})
    receipt["http_bytes_read"] = source.transferred
    receipt_name="acquisition-"+"-".join(selection)+".json" if selection else "acquisition.json"
    (destination / receipt_name).write_text(json.dumps(receipt, indent=2) + "\n")
    return receipt


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("destination", type=Path)
    parser.add_argument("--only", choices=list(ENTRIES.values()), nargs="+")
    args = parser.parse_args()
    print(json.dumps(acquire(args.destination, args.only), indent=2))
