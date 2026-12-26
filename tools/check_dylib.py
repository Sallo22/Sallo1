#!/usr/bin/env python3
"""Verify the generated native artifact without executing it."""
from pathlib import Path
import struct
import sys

data=Path(sys.argv[1]).read_bytes()
magic,cpu,subtype,file_type,count,total,flags,reserved=struct.unpack_from('<8I',data)
if (magic,cpu,file_type)!=(0xFEEDFACF,0x100000C,6):
    raise SystemExit('Expected a thin ARM64 Mach-O dynamic library')
offset=32
symbols=None
for _ in range(count):
    command,size=struct.unpack_from('<II',data,offset)
    if size<8 or offset+size>32+total:
        raise SystemExit('Invalid load commands')
    if command==2:
        symbols=struct.unpack_from('<4I',data,offset+8)
    offset+=size
if not symbols:
    raise SystemExit('Symbol table is missing')
start,count,strings,string_size=symbols
exports=set()
for i in range(count):
    name,kind,section,descriptor,value=struct.unpack_from('<IBBHQ',data,start+i*16)
    if name<string_size and kind&1 and kind&0x0E==0x0E:
        end=data.find(b'\0',strings+name,strings+string_size)
        exports.add(data[strings+name:end].decode())
if not {'_AeroStart','_AeroStop'}<=exports:
    raise SystemExit('Public lifecycle entry points are missing')
print('PASS: ARM64 dynamic library; AeroStart and AeroStop exported')
