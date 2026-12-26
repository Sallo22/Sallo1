#!/usr/bin/env python3
"""Integrate the module into a local app and sign with a valid development profile.

No downloads, decryption, signature-validation bypass, or privileged entitlements.
The input app is never modified. The output requires normal iOS provisioning.
"""
import argparse
import json
from pathlib import Path
import plistlib
import shutil
import struct
import subprocess
import sys
import tempfile
import uuid
import zipfile

ROOT=Path(__file__).resolve().parents[1]


def header(data):
    if len(data)<32 or struct.unpack_from('<II',data)!=(0xFEEDFACF,0x100000C):
        raise ValueError('Expected a thin ARM64 Mach-O')
    count,total=struct.unpack_from('<II',data,16)
    offset=32
    commands=[]
    for _ in range(count):
        if offset+8>32+total or offset+8>len(data):
            raise ValueError('Invalid load-command range')
        command,size=struct.unpack_from('<II',data,offset)
        if size<8 or offset+size>32+total or offset+size>len(data):
            raise ValueError('Invalid load command')
        if command in (0x21,0x2C) and struct.unpack_from('<I',data,offset+16)[0]:
            raise ValueError('Encrypted code is not supported; no input changes were made')
        commands.append((offset,command,size))
        offset+=size
    if offset!=32+total:
        raise ValueError('Load-command length mismatch')
    return count,total,commands


def image_uuid(data):
    _,_,commands=header(data)
    for offset,command,size in commands:
        if command==0x1B and size>=24:
            return str(uuid.UUID(bytes=data[offset+8:offset+24]))
    raise ValueError('Mach-O UUID is missing')


def add_library(data,library='@executable_path/Frameworks/AeroSO2.dylib'):
    count,total,commands=header(data)
    first_section=len(data)
    for offset,command,size in commands:
        if command in (0xC,0x80000018,0x8000001F,0x80000023):
            name_offset=struct.unpack_from('<I',data,offset+8)[0]
            name=data[offset+name_offset:offset+size].split(b'\0',1)[0].decode('utf-8')
            if name==library:
                raise ValueError('This app already loads AeroSO2')
        if command==0x19:
            sections=struct.unpack_from('<I',data,offset+64)[0]
            if size<72+80*sections:
                raise ValueError('Malformed section table')
            for index in range(sections):
                section=offset+72+80*index
                file_offset=struct.unpack_from('<I',data,section+48)[0]
                if file_offset:
                    first_section=min(first_section,file_offset)
    name=library.encode('utf-8')+b'\0'
    size=(24+len(name)+7)&~7
    command=struct.pack('<6I',0xC,size,24,0,0,0)+name
    command+=b'\0'*(size-len(command))
    position=32+total
    if position+size>first_section or position+size>len(data) or any(data[position:position+size]):
        raise ValueError('Insufficient zero header padding; no segment relocation is attempted')
    output=bytearray(data)
    changes=[]
    for offset,replacement in [(16,struct.pack('<I',count+1)),(20,struct.pack('<I',total+size)),(position,command)]:
        changes.append({'file_offset':offset,'original_hex':data[offset:offset+len(replacement)].hex(),'replacement_hex':replacement.hex()})
        output[offset:offset+len(replacement)]=replacement
    return bytes(output),changes


def run(command,**kwargs):
    return subprocess.run(command,check=True,**kwargs)


def integrate(args):
    if sys.platform!='darwin':
        raise ValueError('IPA integration and signing require macOS with Apple codesign/security tools')
    for tool in ['codesign','security']:
        if not shutil.which(tool):
            raise ValueError(f'Missing Apple tool: {tool}')
    if args.identity=='-':
        raise ValueError('Ad-hoc signing does not provision a stock iPhone; supply a development identity')
    if args.output.exists():
        raise ValueError('Output already exists; choose a fresh path')
    app=args.app.resolve()
    if not app.is_dir() or app.suffix!='.app':
        raise ValueError('Input must be an existing local .app directory')
    if any(p.is_symlink() for p in app.rglob('*')):
        raise ValueError('Symlinked app contents are not supported')
    if list(app.rglob('*.appex')):
        raise ValueError('Apps with extensions require separate extension provisioning profiles')
    config=json.loads((ROOT/'targets/0.27.2.json').read_text())
    info=plistlib.loads((app/'Info.plist').read_bytes())
    expected={'CFBundleIdentifier':config['bundle_id'],'CFBundleVersion':config['build'],'CFBundleShortVersionString':config['version']}
    if any(str(info.get(k))!=v for k,v in expected.items()):
        raise ValueError('Input app is not the configured Standoff 2 reference build')
    executable=info['CFBundleExecutable']
    if not executable or Path(executable).name!=executable:
        raise ValueError('Invalid executable path')
    unity=app/'Frameworks/UnityFramework.framework/UnityFramework'
    if image_uuid(unity.read_bytes())!=config['unity_uuid']:
        raise ValueError('Input UnityFramework UUID does not match the reference')
    module=args.module.read_bytes()
    header(module)
    if struct.unpack_from('<I',module,12)[0]!=6:
        raise ValueError('Module is not an ARM64 dynamic library')
    patched,changes=add_library((app/executable).read_bytes())
    profile=run(['security','cms','-D','-i',str(args.profile.resolve())],capture_output=True).stdout
    provisioning=plistlib.loads(profile)
    entitlements=provisioning.get('Entitlements',{})
    bundle_id=args.bundle_id or config['bundle_id']
    app_identifier=entitlements.get('application-identifier','')
    if '*' in app_identifier or not app_identifier.endswith('.'+bundle_id):
        raise ValueError('Provisioning profile must explicitly cover the selected bundle identifier')
    if not provisioning.get('ProvisionedDevices') and not provisioning.get('ProvisionsAllDevices'):
        raise ValueError('Profile does not authorize direct installation on a development device')
    args.output.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='aero-sign-',dir=args.output.parent) as temp:
        temp=Path(temp);copy=temp/'Payload'/app.name
        shutil.copytree(app,copy)
        (copy/executable).write_bytes(patched)
        (copy/'Frameworks/AeroSO2.dylib').write_bytes(module)
        shutil.copy2(args.profile,copy/'embedded.mobileprovision')
        if bundle_id!=config['bundle_id']:
            info['AeroReferenceBundleIdentifier']=config['bundle_id']
            info['CFBundleIdentifier']=bundle_id
            (copy/'Info.plist').write_bytes(plistlib.dumps(info))
        keychain=entitlements.get('keychain-access-groups',[])
        entitlements=dict(entitlements)
        entitlements['keychain-access-groups']=[x.replace('*',bundle_id) for x in keychain]
        entitlements_path=temp/'entitlements.plist'
        entitlements_path.write_bytes(plistlib.dumps(entitlements))
        nested=sorted([p for p in copy.rglob('*') if p.suffix in ('.framework','.dylib')],key=lambda p:len(p.parts),reverse=True)
        for item in nested:
            run(['codesign','--force','--sign',args.identity,'--timestamp=none',str(item)])
        run(['codesign','--force','--sign',args.identity,'--timestamp=none','--generate-entitlement-der',
             '--entitlements',str(entitlements_path),str(copy)])
        run(['codesign','--verify','--deep','--strict',str(copy)])
        result=temp/'signed.ipa'
        with zipfile.ZipFile(result,'w',zipfile.ZIP_DEFLATED) as archive:
            for path in sorted(copy.rglob('*')):
                if path.is_file():
                    archive.write(path,path.relative_to(temp).as_posix())
        shutil.move(result,args.output)
    report={'target':config['version'],'build':config['build'],'bundle_identifier':bundle_id,
            'changes':changes,'address_kind':'file-relative offsets in CFBundleExecutable',
            'rollback':'Reinstall the untouched original signed application; the input directory was not modified',
            'device_execution':'unverified; successful codesign verification is not a device launch test'}
    args.output.with_suffix('.patch.json').write_text(json.dumps(report,indent=2)+'\n')


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app',type=Path,required=True)
    parser.add_argument('--module',type=Path,required=True)
    parser.add_argument('--profile',type=Path,required=True)
    parser.add_argument('--identity',required=True)
    parser.add_argument('--bundle-id')
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args()
    try:
        integrate(args)
    except (ValueError,OSError,subprocess.CalledProcessError) as error:
        raise SystemExit(f'ERROR: {error}')
