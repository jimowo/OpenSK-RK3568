"""Optional local ASTC 4x4 cache. Reads only converted OpenSK archives."""
import ctypes as c
from pathlib import Path
import mmap
import struct
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'local/astclib'))
import astc_encoder as ac


def levels(path):
    with path.open('rb') as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as buf:
        if buf[:4] != b'OSKP':
            return
        n, toc = struct.unpack_from('<I4xQ', buf, 8)
        if toc + n*32 > len(buf):
            raise ValueError(path)
        for i in range(n):
            pos, size, raw, kind = struct.unpack_from('<QIIH', buf, toc+32*i+8)
            if kind != 2 or size != raw or buf[pos:pos+4] != b'OSKT':
                continue
            flags, w, h, count, fmt, layout, group, offset = struct.unpack_from('<HHHBBBB4xI', buf, pos+6)
            if flags & 3 or fmt not in (1, 2, 3) or group in (1, 6, 7) or layout > 1:
                continue
            if max(w, h) < 64 or count > 16 or pos+size > len(buf):
                continue
            for j in range(count):
                x, y = max(1,w>>j), max(1,h>>j)
                if max(x,y) > 512:
                    continue
                start = offset + struct.unpack_from('<I',buf,pos+28+j*4)[0]
                length = ((x+3)//4)*((y+3)//4)*(8 if fmt == 1 else 16)
                if start + length > size:
                    raise ValueError(path)
                yield x,y,fmt,layout,buf[pos+start:pos+start+length]


def check(path, decode, rgba, context, swizzle):
    with path.open('rb') as data, mmap.mmap(data.fileno(), 0, access=mmap.ACCESS_READ) as buf:
        magic, n, toc = struct.unpack_from('<4sIQ',buf)
        if magic != b'BA01' or not n or toc + n*24 != len(buf):
            raise ValueError('Invalid header')
        entries = {}
        last = -1
        for key, off, size in struct.iter_unpack('<QQQ',buf[toc:]):
            if key <= last or off < 16 or off + size > toc or off%16 or not size or size%16:
                raise ValueError('Invalid index')
            entries[key] = (off,size)
            last = key
        error = total = samples = 0
        for i,(w,h,fmt,layout,src) in enumerate(levels(ROOT/'local/data/textures.osk')):
            if i%127 or min(w,h)<32:
                continue
            key = decode(rgba,src,len(src),w,h,fmt,layout)
            off,size = entries[key]
            image = ac.ASTCImage(ac.ASTCType.U8,w,h)
            restored = context.decompress(buf[off:off+size],image,swizzle).data
            if len(restored) != w*h*4:
                raise ValueError('Incomplete mip')
            error += sum(abs(x-y) for x,y in zip(rgba[:len(restored)],restored))
            total += len(restored)
            samples += 1
        if not samples:
            raise ValueError('No matching level')
        print(n, 'valid index entries,', samples, 'sampled levels, mean absolute RGBA error', round(error/total,3))


def main():
    decode = c.CDLL(str(ROOT/'build/banana/encode.dll')).decode_level
    decode.argtypes = [c.c_void_p,c.c_char_p,c.c_size_t] + [c.c_uint]*4
    decode.restype = c.c_uint64
    context = ac.ASTCContext(ac.ASTCConfig(ac.ASTCProfile.LDR,4,4,1,10.0))
    swizzle = ac.ASTCSwizzle()
    rgba = c.create_string_buffer(512*512*4)
    table = {}
    dest = ROOT/'local/world.astc'
    if sys.argv[1:] == ['--check']:
        return check(dest, decode, rgba, context, swizzle)
    if sys.argv[1:]:
        raise SystemExit('usage: astc.py [--check]')
    tmp = dest.with_suffix('.part')
    with tmp.open('wb') as out:
        out.write(bytes(16))
        for path in sorted((ROOT/'local/data').glob('*.osk'),key=lambda p:p.name!='textures.osk'):
            before = len(table)
            for w,h,fmt,layout,src in levels(path):
                key = decode(rgba,src,len(src),w,h,fmt,layout)
                if not key or key in table:
                    continue
                data = rgba[:w*h*4]
                image = ac.ASTCImage(ac.ASTCType.U8,w,h,1,data)
                encoded = context.compress(image,swizzle)
                if len(encoded) != 16*((w+3)//4)*((h+3)//4):
                    raise ValueError('Unexpected ASTC block count')
                table[key] = (out.tell(),len(encoded))
                out.write(encoded)
            if before != len(table):
                print(path.name, len(table)-before, 'new levels',out.tell(),flush=True)
        if not table:
            raise ValueError('No eligible textures')
        toc = out.tell()
        for k in sorted(table):
            out.write(struct.pack('<QQQ', k,*table[k]))
        out.seek(0)
        out.write(struct.pack('<4sIQ', b'BA01', len(table), toc))
    tmp.replace(dest)
    print('Private cache ready',len(table),dest.stat().st_size)


if __name__ == '__main__':
    main()
