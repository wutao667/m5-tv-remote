"""Embed the local management page in plain and gzip encodings."""
import gzip
import hashlib
from pathlib import Path

Import("env")
page = (Path(env.subst("$PROJECT_DIR")) / "web/index.html").read_bytes()
folder = Path(env.subst("$BUILD_DIR")) / "generated"
folder.mkdir(parents=True, exist_ok=True)
env.Append(CPPPATH=[str(folder)])
digest = hashlib.sha256(page).hexdigest()[:20]
header = f'constexpr char pageTag[] = R"(W/"{digest}")";\n'
for name, data in (("plainPage", page), ("gzipPage", gzip.compress(page, mtime=0))):
    rows = [",".join(map(str, data[i:i + 32])) for i in range(0, len(data), 32)]
    header += f"constexpr unsigned char {name}[] PROGMEM = {{\n" + ",\n".join(rows) + "\n};\n"
for name in ("history", "upgrade"):
    html = (Path(env.subst("$PROJECT_DIR")) / "web" / (name + ".html")).read_text(encoding="utf8")
    header += f'const char {name}Page[] PROGMEM = R"PAGE({html})PAGE";\n'
target = folder / "PackedPage.h"
if not target.exists() or target.read_text(encoding="utf8") != header:
    target.write_text(header, encoding="utf8")
