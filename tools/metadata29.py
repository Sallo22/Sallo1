"""Bounded reader for the metadata-29 tables used by the reference build."""
from pathlib import Path
import struct


class Metadata:
    def __init__(self, path):
        self.data = Path(path).read_bytes()
        if struct.unpack_from("<II", self.data) != (0xFAB11BAF, 29):
            raise ValueError("Expected IL2CPP metadata version 29")
        self.tables = [struct.unpack_from("<II", self.data, 8 + i * 8) for i in range(22)]
        for offset, size in self.tables:
            if offset + size > len(self.data):
                raise ValueError("Metadata table exceeds file bounds")
        self.types = [self.type_at(i) for i in range(self.tables[19][1] // 88)]
        self.type_names = {x["byval"]: x["full_name"] for x in self.types}

    def string(self, index):
        offset, size = self.tables[2]
        if not 0 <= index < size:
            raise ValueError("Invalid metadata string index")
        start = offset + index
        end = self.data.find(b"\0", start, offset + size)
        if end < 0:
            raise ValueError("Unterminated metadata string")
        return self.data[start:end].decode("utf-8")

    def type_at(self, index):
        o = self.tables[19][0] + index * 88
        values = struct.unpack_from("<16i8HII", self.data, o)
        ns, name = self.string(values[1]), self.string(values[0])
        return {"index": index, "namespace": ns, "name": name,
                "full_name": ns + "." + name if ns else name,
                "byval": values[2], "parent": values[4], "flags": values[7],
                "field_start": values[8], "method_start": values[9],
                "method_count": values[16], "field_count": values[18]}

    def fields(self, type_definition):
        offset, size = self.tables[11]
        result = []
        for i in range(type_definition["field_start"], type_definition["field_start"] + type_definition["field_count"]):
            if not 0 <= i < size // 12:
                raise ValueError("Invalid field table index")
            name, type_index, token = struct.unpack_from("<IiI", self.data, offset + i * 12)
            result.append({"name": self.string(name), "type_index": type_index,
                           "type": self.type_names.get(type_index), "token": token})
        return result

    def methods(self, type_definition):
        offset, size = self.tables[5]
        result = []
        for i in range(type_definition["method_start"], type_definition["method_start"] + type_definition["method_count"]):
            if not 0 <= i < size // 32:
                raise ValueError("Invalid method table index")
            name, declaring, ret, start, generic, token, flags, iflags, slot, count = struct.unpack_from("<IiiiiI4H", self.data, offset + i * 32)
            parameters = []
            for p in range(start, start + count):
                if not 0 <= p < self.tables[10][1] // 12:
                    raise ValueError("Invalid parameter table index")
                pn, _, pt = struct.unpack_from("<IIi", self.data, self.tables[10][0] + p * 12)
                parameters.append({"name": self.string(pn), "type_index": pt, "type": self.type_names.get(pt)})
            result.append({"name": self.string(name), "count": count,
                           "return": self.type_names.get(ret), "return_type_index": ret,
                           "parameters": parameters, "flags": flags, "token": token})
        return result

    def describe(self, names):
        return [{"type": x, "fields": self.fields(x), "methods": self.methods(x)}
                for x in self.types if x["name"] in names or x["full_name"] in names]
