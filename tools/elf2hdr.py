import sys
import os

src = sys.argv[1]
dst = sys.argv[2]
name = sys.argv[3] if len(sys.argv) > 3 else 'hello_elf'

with open(src, 'rb') as f:
    data = f.read()

with open(dst, 'w') as f:
    f.write(f'// Auto-generated from {src}\n')
    f.write(f'#ifndef {name.upper()}_H\n#define {name.upper()}_H\n')
    f.write(f'static const unsigned char {name}_bin[] = {{\n')
    for i in range(0, len(data), 16):
        chunk = data[i:i+16]
        hexvals = ', '.join(f'0x{b:02x}' for b in chunk)
        f.write(f'    {hexvals},\n')
    f.write('};\n')
    f.write(f'static const unsigned int {name}_len = {len(data)};\n')
    f.write('#endif\n')
