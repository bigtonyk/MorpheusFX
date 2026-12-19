"""Check that each Windows binary needs only DLLs Windows itself carries.

The setup and the zip ship the plug-ins and the standalone without a VC++
Redistributable. That holds while every import is a Windows system DLL: the MSVC runtime is
linked statically by adapter/CMakeLists.txt. This reads each file's PE import table and fails
when a file imports the MSVC runtime or a C runtime API set:

    python tools/check_windows_deps.py build/adapter/MorphFX_artefacts/Release/Standalone/MorphFX.exe

The Windows CI workflow runs it on the Debug VST3 and CLAP; the release workflow adds the
Release standalone.
"""

import argparse
import pathlib
import struct
import sys

RUNTIME_PREFIXES = ("msvcp140", "vcruntime140", "concrt140", "ucrtbase", "api-ms-win-crt-")


def imports(data, path):
    if len(data) < 0x40 or data[:2] != b"MZ":
        sys.exit(f"{path} is not a PE file")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        sys.exit(f"{path} is not a PE file")
    coff = pe + 4
    section_count = struct.unpack_from("<H", data, coff + 2)[0]
    optional_size = struct.unpack_from("<H", data, coff + 16)[0]
    optional = coff + 20
    magic = struct.unpack_from("<H", data, optional)[0]
    if magic == 0x20B:
        directory = optional + 112
    elif magic == 0x10B:
        directory = optional + 96
    else:
        sys.exit(f"{path} has an unknown PE format {magic:#x}")
    import_rva, import_size = struct.unpack_from("<II", data, directory + 8)
    if import_rva == 0 or import_size == 0:
        sys.exit(f"{path} has no import table")
    sections = []
    header = optional + optional_size
    for index in range(section_count):
        base = header + 40 * index
        virtual_size, virtual_address, raw_size, raw_pointer = struct.unpack_from(
            "<IIII", data, base + 8)
        sections.append((virtual_address, max(virtual_size, raw_size), raw_pointer))

    def offset(rva):
        for address, size, pointer in sections:
            if address <= rva < address + size:
                return pointer + (rva - address)
        sys.exit(f"{path} has an import outside every section")

    names = []
    base = offset(import_rva)
    while True:
        lookup, stamp, chain, name_rva, thunk = struct.unpack_from("<IIIII", data, base)
        if lookup == 0 and name_rva == 0 and thunk == 0:
            break
        start = offset(name_rva)
        end = data.index(b"\0", start)
        names.append(data[start:end].decode("ascii", errors="replace"))
        base += 20
    return names


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="+", type=pathlib.Path, help="PE files to check")
    args = parser.parse_args()
    for path in args.paths:
        if not path.is_file():
            sys.exit(f"{path} is missing")
        names = imports(path.read_bytes(), path)
        bad = [name for name in names
               if any(name.lower().startswith(prefix) for prefix in RUNTIME_PREFIXES)]
        if bad:
            sys.exit(f"{path} imports the MSVC runtime: {', '.join(bad)}")
        print(f"{path}: {len(names)} DLLs, no MSVC runtime dependency")
    print(f"{len(args.paths)} binaries need only system DLLs")


if __name__ == "__main__":
    main()
