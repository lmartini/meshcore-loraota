#!/usr/bin/env python3
"""Enable XIAO repeater OTA without replacing custom sensor settings."""
import argparse,re
from pathlib import Path

def configure(text):
    section=re.search(r'(?m)^\[env:Xiao_nrf52_repeater\][ \t]*\r?$',text)
    if not section: raise ValueError('Missing [env:Xiao_nrf52_repeater]')
    start=section.end();following=re.search(r'(?m)^\[',text[start:]);end=start+following.start() if following else len(text)
    body=text[start:end]
    def option(body,key,value,append=False):
        pattern=re.compile(r'(?m)^'+re.escape(key)+r'[ \t]*=[^\n]*(?:\n[ \t]+[^\n]*)*')
        match=pattern.search(body)
        if append:
            if not match: raise ValueError('Missing '+key+'; keep existing XIAO inheritance')
            if value in match.group(): return body
            new=match.group().rstrip()+'\n  '+value
        else: new=key+' = '+value
        if match:return body[:match.start()]+new+body[match.end():]
        return body.rstrip()+'\n'+new+'\n\n'
    body=option(body,'board_build.ldscript','boards/nrf52840_s140_v7_lora.ld')
    body=option(body,'board_upload.maximum_size','708608')
    body=option(body,'build_flags','-D MESHCORE_LORA_OTA=1',True)
    body=option(body,'build_src_filter','+<helpers/nrf52/LoraOTA.cpp>',True)
    return text[:start]+body+text[end:]

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('ini',nargs='?',type=Path,default=Path('variants/xiao_nrf52/platformio.ini'));a=p.parse_args()
    old=a.ini.read_text();new=configure(old)
    if new==old:print('XIAO repeater OTA already enabled');return
    backup=a.ini.with_suffix(a.ini.suffix+'.pre-xiao-ota')
    if not backup.exists():backup.write_text(old)
    a.ini.write_text(new);print(f'Enabled XIAO OTA in {a.ini}; backup: {backup}')
if __name__=='__main__':main()
