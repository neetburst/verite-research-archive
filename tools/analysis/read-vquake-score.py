from pathlib import Path
import re
import struct
import sys


disk = Path(sys.argv[1])
with disk.open("rb") as f:
    f.seek(-512, 2)
    footer = f.read(512)
    assert footer[:8] == b"conectix" and struct.unpack_from(">I", footer, 60)[0] == 3
    f.seek(struct.unpack_from(">Q", footer, 16)[0])
    header = f.read(1024)
    assert header[:8] == b"cxsparse"
    table, entries, block_size = struct.unpack_from(">Q4xII", header, 16)
    f.seek(table)
    bat = struct.unpack(f">{entries}I", f.read(entries * 4))
    bitmap_bytes = ((block_size // 512 + 4095) // 4096) * 512

    def read(offset, size):
        data = bytearray()
        while size:
            block, inner = divmod(offset, block_size)
            count = min(size, block_size - inner)
            if bat[block] == 0xffffffff:
                data.extend(bytes(count))
            else:
                f.seek(bat[block] * 512 + bitmap_bytes + inner)
                data.extend(f.read(count))
            offset += count
            size -= count
        return data

    mbr = read(0, 512)
    partition = struct.unpack_from("<I", mbr, 454)[0] * 512
    bpb = read(partition, 512)
    sector, sectors_per_cluster, reserved, fats = struct.unpack_from("<HBHB", bpb, 11)
    sectors_per_fat = struct.unpack_from("<I", bpb, 36)[0]
    root = struct.unpack_from("<I", bpb, 44)[0]
    fat = partition + reserved * sector
    data = fat + fats * sectors_per_fat * sector
    cluster_bytes = sectors_per_cluster * sector

    def contents(cluster):
        seen = set()
        while 2 <= cluster < 0x0ffffff8 and cluster not in seen:
            seen.add(cluster)
            yield read(data + (cluster - 2) * cluster_bytes, cluster_bytes)
            cluster = struct.unpack("<I", read(fat + cluster * 4, 4))[0] & 0x0fffffff

    def entry(cluster, name):
        for block in contents(cluster):
            for offset in range(0, len(block), 32):
                row = block[offset:offset+32]
                if row[:11] == name:
                    high, low = struct.unpack_from("<HH", row, 20)[0], struct.unpack_from("<H", row, 26)[0]
                    return (high << 16) | low, struct.unpack_from("<I", row, 28)[0]
        raise SystemExit(f"{disk.parent.name}: {name!r} absent")

    quake, _ = entry(root, b"VQUAKE     ")
    id1, _ = entry(quake, b"ID1        ")
    log, length = entry(id1, b"QCONSOLELOG")
    console = b"".join(contents(log))[:length].decode("cp437")
    (disk.parent / "qconsole.log").write_text(console, encoding="utf-8")
    print(f"{disk.parent.name}: {length} bytes")
    print("\n".join(console.splitlines()[-12:]))
    scores = re.findall(r"(?m)^[ \t]*(\d+) frames\s+([\d.]+) seconds\s+([\d.]+) fps", console)
    if scores:
        print(f"Score: {scores[-1]}")
