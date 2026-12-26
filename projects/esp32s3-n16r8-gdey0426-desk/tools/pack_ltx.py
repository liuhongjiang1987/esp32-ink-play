# 模块：把兰亭序 C1B1 单字压成一块 ltx 分区镜像。
# 只收 LTX_*.bin，按文件号排序。缺号文件不存在，自然跳过，不重编号。
# 点阵用字节游程：纸是成片的 0xFF。与 main/ltx_rle.c 互为逆运算。
import pathlib
import struct
import sys

PIX = 800 * 800 // 8
HEADER = 12


def encode(data: bytes) -> bytes:
    out = bytearray()
    n = len(data)
    i = 0
    while i < n:
        if i + 2 < n and data[i] == data[i + 1] == data[i + 2]:
            run = 3
            while i + run < n and data[i + run] == data[i] and run < 128:
                run += 1
            out.append(0x80 | (run - 1))
            out.append(data[i])
            i += run
        else:
            start = i
            i += 1
            while i < n and (i - start) < 128:
                if i + 2 < n and data[i] == data[i + 1] == data[i + 2]:
                    break
                i += 1
            chunk = data[start:i]
            out.append(len(chunk) - 1)
            out.extend(chunk)
    return bytes(out)


def decode(blob: bytes, n: int) -> bytes:
    out = bytearray()
    i = 0
    while len(out) < n:
        ctrl = blob[i]
        i += 1
        if ctrl & 0x80:
            run = (ctrl & 0x7F) + 1
            out.extend([blob[i]] * run)
            i += 1
        else:
            ln = ctrl + 1
            out.extend(blob[i:i + ln])
            i += ln
    if len(out) != n:
        raise RuntimeError("decode length")
    return bytes(out)


def main() -> None:
    src = pathlib.Path(sys.argv[1])
    dst = pathlib.Path(sys.argv[2])
    files = sorted(src.glob("LTX_*.bin"), key=lambda p: int(p.stem.split("_")[1]))
    blobs = []
    numbers = []
    for path in files:
        raw = path.read_bytes()
        if len(raw) != HEADER + PIX or raw[:4] != b"C1B1":
            raise SystemExit(f"不是 800×800 C1B1：{path.name}")
        blob = encode(raw[HEADER:])
        if decode(blob, PIX) != raw[HEADER:]:
            raise SystemExit(f"回读不一致：{path.name}")
        numbers.append(int(path.stem.split("_")[1]))
        blobs.append(blob)

    entries = bytearray()
    payload = bytearray()
    base = 8 + 12 * len(blobs)
    for number, blob in zip(numbers, blobs):
        entries += struct.pack("<HHII", number, 0, base + len(payload), len(blob))
        payload += blob
    image = b"LTXR" + struct.pack("<HH", len(blobs), 0) + bytes(entries) + bytes(payload)
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(image)
    print(f"ltx pack {len(blobs)} glyphs, {len(image)} bytes -> {dst}")


if __name__ == "__main__":
    main()
