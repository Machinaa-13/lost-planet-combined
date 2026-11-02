"""Minimal Ogg Vorbis info (Chorus): rate, channels, total samples (last granule), LoopStart/LoopEnd comments.
Python 3 stdlib only."""
import struct


def pages(d):
    p = 0
    while True:
        p = d.find(b"OggS", p)
        if p < 0 or p + 27 > len(d):
            return
        nseg = d[p + 26]
        segs = d[p + 27:p + 27 + nseg]
        body = p + 27 + nseg
        size = sum(segs)
        gran = struct.unpack_from("<q", d, p + 6)[0]
        yield p, gran, d[body:body + size]
        p = body + size


def info(d):
    """dict(rate, channels, samples, seconds, loop_start, loop_end) of Ogg Vorbis bytes."""
    if d[:4] != b"OggS":
        raise ValueError("not Ogg")
    rate = ch = None
    comments = {}
    last = 0
    first = True
    for i, (p, gran, body) in enumerate(pages(d)):
        if first:
            # identification header: 0x01 'vorbis' u32 version u8 channels u32 rate
            if body[:7] != b"\x01vorbis":
                raise ValueError("not Vorbis")
            ch = body[11]
            rate = struct.unpack_from("<I", body, 12)[0]
            first = False
        elif i == 1 and body[:7] == b"\x03vorbis":
            q = 7
            vl = struct.unpack_from("<I", body, q)[0]
            q += 4 + vl
            n = struct.unpack_from("<I", body, q)[0]
            q += 4
            for _ in range(n):
                ln = struct.unpack_from("<I", body, q)[0]
                q += 4
                s = body[q:q + ln].decode("utf-8", "replace")
                q += ln
                if "=" in s:
                    k, v = s.split("=", 1)
                    comments[k.upper()] = v
        if gran > 0:
            last = gran

    def num(k):
        try:
            return int(comments.get(k, ""))
        except ValueError:
            return -1
    return dict(rate=rate, channels=ch, samples=last, seconds=last / rate if rate else 0,
                loop_start=num("LOOPSTART"), loop_end=num("LOOPEND"))


if __name__ == "__main__":
    import sys
    for f in sys.argv[1:]:
        print(f, info(open(f, "rb").read()))
