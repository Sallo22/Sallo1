"""Read Mach-O symbols and IL2CPP registration data; performs no binary writes."""
from pathlib import Path
import struct


class Native:
    def __init__(self, path, metadata):
        self.data = Path(path).read_bytes()
        self.metadata = metadata
        if struct.unpack_from("<II", self.data) != (0xFEEDFACF, 0x100000C):
            raise ValueError("Expected a thin ARM64 Mach-O")
        self.segments = []
        self.symbols = {}
        self.uuid = None
        position = 32
        symtab = None
        for _ in range(struct.unpack_from("<I", self.data, 16)[0]):
            command, size = struct.unpack_from("<II", self.data, position)
            if size < 8 or position + size > len(self.data):
                raise ValueError("Malformed load command")
            if command == 0x19:
                self.segments.append(struct.unpack_from("<4Q", self.data, position + 24))
            if command == 2:
                symtab = struct.unpack_from("<4I", self.data, position + 8)
            if command == 0x1B:
                import uuid
                self.uuid = str(uuid.UUID(bytes=self.data[position + 8:position + 24]))
            if command in (0x21, 0x2C) and struct.unpack_from("<I", self.data, position + 16)[0]:
                raise ValueError("Encrypted executable is not supported")
            position += size
        if symtab:
            start, count, strings, string_size = symtab
            for i in range(count):
                name, kind, _, _, value = struct.unpack_from("<IBBHQ", self.data, start + i * 16)
                if name < string_size and kind & 1 and kind & 0x0E == 0x0E:
                    end = self.data.find(b"\0", strings + name, strings + string_size)
                    text = self.data[strings + name:end].decode("utf-8", "replace")
                    self.symbols[text] = value

    def offset(self, address):
        for virtual, _, file_offset, file_size in self.segments:
            if virtual <= address < virtual + file_size:
                return file_offset + address - virtual
        raise ValueError(f"Address outside file-backed segments: {address:#x}")

    def address(self, offset):
        for virtual, _, file_offset, file_size in self.segments:
            if file_offset <= offset < file_offset + file_size:
                return virtual + offset - file_offset
        raise ValueError("File offset outside segments")

    def native_types(self):
        expected = len(self.metadata.types)
        needle = struct.pack("<Q", expected)
        candidates = []
        position = 0
        while True:
            p = self.data.find(needle, position)
            if p < 0:
                break
            position = p + 1
            if p < 80 or p % 8 or p + 24 > len(self.data):
                continue
            if struct.unpack_from("<Q", self.data, p + 16)[0] != expected:
                continue
            count, pointer = struct.unpack_from("<QQ", self.data, p - 32)
            if not 1000 <= count <= 1000000:
                continue
            try:
                table = self.offset(pointer)
                for i in (0, 1, 100, count - 1):
                    self.offset(struct.unpack_from("<Q", self.data, table + i * 8)[0])
            except (ValueError, struct.error):
                continue
            candidates.append((count, table))
        if len(candidates) != 1:
            raise ValueError("Metadata registration is missing or ambiguous")
        count, table = candidates[0]
        names = []
        primitives = {1: "System.Void", 2: "System.Boolean", 3: "System.Char",
                      4: "System.SByte", 5: "System.Byte", 6: "System.Int16",
                      7: "System.UInt16", 8: "System.Int32", 9: "System.UInt32",
                      10: "System.Int64", 11: "System.UInt64", 12: "System.Single",
                      13: "System.Double", 14: "System.String", 28: "System.Object"}
        def name_at(pointer, depth=0):
            if depth > 16:
                raise ValueError("Recursive native type")
            value, bits = struct.unpack_from("<QI", self.data, self.offset(pointer))
            kind = (bits >> 16) & 255
            if kind in (0x11, 0x12) and value < expected:
                return self.metadata.types[value]["full_name"]
            if kind == 0x1D:
                return name_at(value, depth + 1) + "[]"
            if kind == 0x0F:
                return name_at(value, depth + 1) + "*"
            return primitives.get(kind, f"type-kind-{kind:x}")
        for i in range(count):
            pointer = struct.unpack_from("<Q", self.data, table + i * 8)[0]
            names.append(name_at(pointer))
        return names

    def method_table(self, image_name):
        offset, size = self.metadata.tables[20]
        images = [struct.unpack_from("<IiIiIIIIiI", self.metadata.data, offset + i * 40)
                  for i in range(size // 40)]
        image = next(x for x in images if self.metadata.string(x[0]) == image_name)
        type_start, type_count = image[2], image[3]
        methods = [method for t in self.metadata.types[type_start:type_start + type_count]
                   for method in self.metadata.methods(t)]
        count = max(x["token"] & 0xFFFFFF for x in methods)
        name_offset = self.data.find(image_name.encode() + b"\0")
        if name_offset < 0:
            raise ValueError("Code-generation module name is missing")
        needle = struct.pack("<Q", self.address(name_offset))
        position = 0
        candidates = []
        while True:
            p = self.data.find(needle, position)
            if p < 0:
                break
            position = p + 1
            if p % 8 or p + 24 > len(self.data):
                continue
            if struct.unpack_from("<I", self.data, p + 8)[0] != count:
                continue
            pointer = struct.unpack_from("<Q", self.data, p + 16)[0]
            try:
                table = self.offset(pointer)
                self.offset(struct.unpack_from("<Q", self.data, table)[0])
            except (ValueError, struct.error):
                continue
            candidates.append(table)
        if len(candidates) != 1:
            raise ValueError("Code-generation module is missing or ambiguous")
        table = candidates[0]
        return {x["token"]: struct.unpack_from("<Q", self.data, table + ((x["token"] & 0xFFFFFF) - 1) * 8)[0]
                for x in methods}
