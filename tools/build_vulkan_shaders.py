"""Compile the shared WGSL sources once and embed validated SPIR-V in the backend."""
from pathlib import Path
import re
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory


def normalize_vulkan_layout(binary):
    """Remove Naga 27 decorations that do not apply to implicit workgroup layout."""
    words = list(struct.unpack(f"<{len(binary) // 4}I", binary))
    constants = {}
    atomics = []
    instructions = []
    workgroup_types = set()
    buffer_types = set()
    members = {}
    offset = 5
    while offset < len(words):
        length, opcode = divmod(words[offset], 1 << 16)
        if not length or offset + length > len(words):
            raise ValueError("Malformed SPIR-V instruction")
        if opcode == 43 and length == 4:  # OpConstant, 32-bit literal
            type_id, constant_id, value = words[offset + 1:offset + 4]
            constants[constant_id] = (type_id, value)
        # OpAtomicLoad, OpAtomicStore, OpAtomicIAdd, OpAtomicOr.
        if opcode in (227, 228, 234, 241):
            atomics.append(offset + (3 if opcode == 228 else 5))
        if opcode == 32:  # OpTypePointer
            storage, target = words[offset + 2:offset + 4]
            if storage == 4:  # Workgroup
                workgroup_types.add(target)
            elif storage in (2, 12):  # Uniform, StorageBuffer
                buffer_types.add(target)
        if opcode in (28, 29):  # OpTypeArray, OpTypeRuntimeArray
            members[words[offset + 1]] = [words[offset + 2]]
        if opcode == 30:  # OpTypeStruct
            members[words[offset + 1]] = words[offset + 2:offset + length]
        instructions.append((offset, length, opcode))
        offset += length
    zero_by_type = {type_id: constant_id for constant_id, (type_id, value) in constants.items() if value == 0}
    for operand in atomics:
        semantics = constants.get(words[operand])
        if semantics and semantics[1] in (0x40, 0x100):
            words[operand] = zero_by_type[semantics[0]]
    def expand(types):
        for type_id in list(types):
            children = set(members.get(type_id, ())) - types
            expand(children)
            types.update(children)
    expand(workgroup_types)
    expand(buffer_types)
    result = words[:5]
    for offset, length, opcode in instructions:
        # OpDecorate ArrayStride is valid for buffers, not implicit Workgroup arrays.
        if ((opcode == 71 and words[offset + 2] == 6) or
            (opcode == 72 and words[offset + 3] == 35)) and words[offset + 1] in workgroup_types:
            if words[offset + 1] in buffer_types:
                raise ValueError("Workgroup type is shared with a buffer layout")
            continue
        result.extend(words[offset:offset + length])
    return struct.pack(f"<{len(result)}I", *result)


def main():
    naga, validator, core, samples, output = sys.argv[1:]
    version = subprocess.check_output([naga, "--version"], text=True).strip()
    if version.rsplit(" ", 1)[-1] != "27.0.0":
        raise RuntimeError(f"Expected naga-cli 27.0.0, found {version}")
    output = Path(output)
    declarations = [
        "#pragma once",
        '#include "GpuShaders.hpp"',
        "#include <cstdint>",
        "#include <span>",
        "#include <string_view>",
        "namespace hrender::shaders {",
    ]
    entries = []
    with TemporaryDirectory(dir=output.parent) as directory:
        for source in (core, samples):
            for name, wgsl in re.findall(r'char (\w+)\[\] = R"wgsl\((.*?)\)wgsl";', Path(source).read_text(), re.S):
                wgsl_file = Path(directory) / f"{name}.wgsl"
                spirv_file = wgsl_file.with_suffix(".spv")
                wgsl_file.write_text(wgsl, encoding="utf-8")
                subprocess.run([naga, "--keep-coordinate-space", str(wgsl_file), str(spirv_file)], check=True)
                binary = normalize_vulkan_layout(spirv_file.read_bytes())
                spirv_file.write_bytes(binary)
                subprocess.run([validator, "--target-env", "vulkan1.2", str(spirv_file)], check=True)
                words = [f"0x{word:08x}" for (word,) in struct.iter_unpack("<I", binary)]
                declarations.append(f"inline constexpr uint32_t {name}Spirv[] = {{")
                declarations.extend("    " + ", ".join(words[start:start + 8]) + "," for start in range(0, len(words), 8))
                declarations.append("};")
                if source == samples:
                    declarations.append(f'inline constexpr char {name}[] = R"wgsl({wgsl})wgsl";')
                entries.append(f"    if (source == {name}) return {name}Spirv;")
    declarations += ["inline std::span<const uint32_t> vulkanSpirv(std::string_view source) {",
                     *entries, "    return {};", "}", "} // namespace hrender::shaders"]
    output.write_text("\n".join(declarations) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
