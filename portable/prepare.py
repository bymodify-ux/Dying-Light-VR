"""Extract only the verified embedded resources without running the release."""
from pathlib import Path
import hashlib, sys, zipfile
base = Path(__file__).resolve().parents[1]
out = base / "b/portable24"
out.mkdir(parents=True, exist_ok=True)
raw = Path(sys.argv[1]).read_bytes()
if hashlib.sha256(raw).hexdigest() != "dbbd8c789ce08ccab6159436bf0873d4c46a9f1304ffa12544d8d0ae51dcb004":
    raise SystemExit("Expected the original portable v2.4 EXE")
payload = raw[10024684:10024684 + 121887155]
digest = hashlib.sha256(payload).hexdigest()
if digest != "323ed341eab8dfbcc8b262520f8dbb1ba27bb5aeaa92accd5b21ea48a17ebd40":
    raise SystemExit("Payload checksum mismatch")
(out / "payload.zip").write_bytes(payload)
with zipfile.ZipFile(out / "payload.zip") as z:
    if z.testzip() is not None:
        raise SystemExit("Invalid payload")
(out / "Hash.cs").write_text('static class Seal { public const int Count=152; public const string Hash="'+digest+'"; }')
