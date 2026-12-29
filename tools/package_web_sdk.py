"""Package or verify the pinned HRender Web SDK with deterministic archive metadata."""
import argparse
import gzip
import hashlib
import io
import json
import os
from pathlib import Path
import subprocess
import tarfile

ROOT = Path(__file__).resolve().parents[1]
VERSION = "0.2.0"
NAME = f"hrender-web-{VERSION}"


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT, text=True).strip()


def digest(data):
    return hashlib.sha256(data).hexdigest()


def json_bytes(value):
    return (json.dumps(value, indent=2, sort_keys=True) + "\n").encode()


def publish(path, data, candidate):
    if path.exists() and not candidate and path.read_bytes() != data:
        raise RuntimeError(f"Refusing to replace existing release asset: {path}")
    path.write_bytes(data)


def pack(out, build, candidate):
    commit = git("rev-parse", "HEAD")
    dirty = bool(git("status", "--porcelain"))
    if not candidate and (dirty or git("rev-parse", f"v{VERSION}^{{commit}}") != commit):
        raise RuntimeError("Release package must be built from a clean matching source tag")
    cache = dict(line.split("=", 1) for line in (build / "CMakeCache.txt").read_text().splitlines()
                 if "=" in line and not line.startswith(("#", "//")))
    if cache.get("CMAKE_BUILD_TYPE:STRING") != "Release" or cache.get("HRENDER_BUILD_WEB_SDK:BOOL") != "ON":
        raise RuntimeError("Expected web-release SDK build")
    emsdk = Path(os.environ["EMSDK"]) / "upstream/emscripten"
    if json.loads((emsdk / "emscripten-version.txt").read_text()) != "4.0.20":
        raise RuntimeError("Expected pinned Emscripten 4.0.20")
    port = emsdk / "cache/ports/emdawnwebgpu/emdawnwebgpu_pkg"
    glm = Path(cache.get("FETCHCONTENT_SOURCE_DIR_GLM:PATH", "") or str(build / "_deps/glm-src"))
    source_package = json.loads((ROOT / "bindings/web/package.json").read_text())
    package = {key: value for key, value in source_package.items() if key not in {"devDependencies", "scripts"}}
    if package["version"] != VERSION:
        raise RuntimeError("SDK version mismatch")
    files = {"package.json": json_bytes(package)}
    sources = {
        "index.js": ROOT / "build/web-sdk-js/index.js", "index.d.ts": ROOT / "build/web-sdk-js/index.d.ts",
        "hrender-wasm.mjs": build / "sdk/hrender-wasm.mjs", "hrender-wasm.wasm": build / "sdk/hrender-wasm.wasm",
        "README.md": ROOT / "bindings/web/README.md", "LICENSE": ROOT / "LICENSE",
        "licenses/GLM.txt": glm / "copying.txt", "licenses/Emscripten.txt": emsdk / "LICENSE",
        "licenses/musl.txt": emsdk / "system/lib/libc/musl/COPYRIGHT",
        "licenses/Emdawnwebgpu.txt": port / "webgpu/src/LICENSE", "licenses/DawnCpp.txt": port / "webgpu_cpp/LICENSE",
        "licenses/LLVM.txt": ROOT / "third_party/licenses/LLVM.txt",
    }
    for name, source in sources.items():
        data = source.read_bytes()
        if not data:
            raise RuntimeError(f"Empty package input: {source}")
        files[name] = data
    manifest = {
        "name": package["name"], "version": VERSION, "gitCommit": commit, "sourceDirty": dirty,
        "candidate": candidate, "configuration": "Release", "backend": "WebGPU", "profile": "Gaussian GPU Compute",
        "shaderAbi": 2, "gpuTimestampQueries": False,
        "toolchains": {"emscripten": "4.0.20", "emdawnwebgpu": "v20251002.162335", "glm": "1.0.1", "typescript": "5.9.3",
                       "llvmCommit": "d163988dd2833f28fbca8c144265108d25ae7bd2"},
        "shaders": "WGSL kernels are embedded in the WASM module",
        "files": {name: {"sha256": digest(data), "bytes": len(data)} for name, data in sorted(files.items())},
    }
    files["manifest.json"] = json_bytes(manifest)
    archive = io.BytesIO()
    with gzip.GzipFile(fileobj=archive, mode="wb", filename="", mtime=0, compresslevel=9) as zipped:
        with tarfile.open(fileobj=zipped, mode="w", format=tarfile.USTAR_FORMAT) as tar:
            for name, data in sorted(files.items()):
                info = tarfile.TarInfo(f"package/{name}")
                info.size, info.mode, info.mtime = len(data), 0o644, 0
                tar.addfile(info, io.BytesIO(data))
    package_bytes = archive.getvalue()
    out.mkdir(parents=True, exist_ok=True)
    publish(out / f"{NAME}.tgz", package_bytes, candidate)
    publish(out / f"{NAME}.manifest.json", files["manifest.json"], candidate)
    publish(out / f"{NAME}.sha256", f"{digest(package_bytes)}  {NAME}.tgz\n{digest(files['manifest.json'])}  {NAME}.manifest.json\n".encode(), candidate)
    verify(out)


def verify(out):
    expected = dict(line.split()[::-1] for line in (out / f"{NAME}.sha256").read_text().splitlines())
    for name in (f"{NAME}.tgz", f"{NAME}.manifest.json"):
        if digest((out / name).read_bytes()) != expected.get(name):
            raise RuntimeError(f"Release checksum mismatch: {name}")
    manifest_bytes = (out / f"{NAME}.manifest.json").read_bytes()
    manifest = json.loads(manifest_bytes)
    with tarfile.open(out / f"{NAME}.tgz", "r:gz") as archive:
        names = [member.name for member in archive.getmembers()]
        if sorted(names) != sorted("package/" + name for name in [*manifest["files"], "manifest.json"]):
            raise RuntimeError("Unexpected archive members")
        if archive.extractfile("package/manifest.json").read() != manifest_bytes:
            raise RuntimeError("Embedded manifest differs")
        for name, info in manifest["files"].items():
            data = archive.extractfile("package/" + name).read()
            if len(data) != info["bytes"] or digest(data) != info["sha256"]:
                raise RuntimeError(f"Package member mismatch: {name}")
    print(f"PASS {NAME}: {expected[f'{NAME}.tgz']} ({manifest['gitCommit']})")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("action", choices=["pack", "verify"])
    parser.add_argument("--out", type=Path, default=ROOT / f"dist/v{VERSION}")
    parser.add_argument("--build", type=Path, default=ROOT / "build/web-release")
    parser.add_argument("--candidate", action="store_true")
    args = parser.parse_args()
    if args.action == "pack": pack(args.out.resolve(), args.build.resolve(), args.candidate)
    else: verify(args.out.resolve())
