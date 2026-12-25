"""只提取上游已有表的 Java 输入三列。Bedrock 目标不进入运行时数据。"""
from pathlib import Path
import re
import zlib

root = Path(__file__).resolve().parents[2]
source = root / 'third_party/chunker/GeneratedChunkerMappings.inc'
packed = bytes(int(v, 16) for v in re.findall(rb'0x([0-9a-fA-F]{2})', source.read_bytes()))
rows = []
for line in zlib.decompress(packed).splitlines():
    if line and not line.startswith(b'#'):
        version, name, states, _, _ = line.split(b'\t')
        rows.append(b'\t'.join((version, name, states)))
dest = root / 'versions/java/states.tsv.z'
dest.parent.mkdir(parents=True, exist_ok=True)
dest.write_bytes(zlib.compress(b'\n'.join(rows) + b'\n', 9))
