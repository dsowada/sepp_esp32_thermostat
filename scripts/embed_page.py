"""Generate both representations in the build directory, never in the source tree."""
import gzip
import hashlib
from pathlib import Path

Import("env")

page = Path(env.subst("$PROJECT_DIR"), "src", "web_page.html").read_bytes()
compressed = gzip.compress(page, compresslevel=9, mtime=0)
output = Path(env.subst("$BUILD_DIR"), "generated", "web_page.h")
output.parent.mkdir(parents=True, exist_ok=True)
env.Append(CPPPATH=[str(output.parent)])
assert b')SEPP"' not in page
etag = hashlib.sha256(page).hexdigest()[:20]
header = (b'#pragma once\n#include <Arduino.h>\n'
          + f'static const char PAGE_ETAG[] = R"(W/"{etag}")";\n'.encode()
          + b'static const char WEB_PAGE[] PROGMEM = R"SEPP(' + page + b')SEPP";\n'
          b'static const uint8_t WEB_GZIP[] PROGMEM = {\n')
for i in range(0, len(compressed), 24):
    header += (",".join(map(str, compressed[i:i + 24])) + ",\n").encode()
header += b"};\n"
if not output.exists() or output.read_bytes() != header:
    output.write_bytes(header)
