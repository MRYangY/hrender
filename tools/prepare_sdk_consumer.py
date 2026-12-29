"""Stage the independent consumer with the exact SDK tarball; npm install runs in the staged folder."""
import argparse
import json
from pathlib import Path
import shutil

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser()
parser.add_argument("tarball", type=Path)
parser.add_argument("--out", type=Path, default=root / "build/sdk-consumer")
args = parser.parse_args()
args.out.mkdir(parents=True, exist_ok=True)
for name in ("package.json", "tsconfig.json", "index.html", "main.ts"):
    shutil.copy2(root / "samples/web-sdk-consumer" / name, args.out / name)
package = json.loads((args.out / "package.json").read_text())
dependency = package["dependencies"]["@haimiandev/hrender"]
shutil.copy2(args.tarball, args.out / Path(dependency.removeprefix("file:")).name)
print(args.out.resolve())
