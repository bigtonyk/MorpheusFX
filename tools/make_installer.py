"""Build the Windows installer from a Release build.

Run after the Release build and the package, so the setup carries the binaries that build
made and the source offer that names its tag:

    python tools/make_installer.py \
        --artefacts build/adapter/MorphFX_artefacts/Release --out build/dist

The installer is Inno Setup's, which the Windows runner has: `installer/MorphFX.iss` places
MorphFX.vst3 in the common VST3 folder a host searches, MorphFX.clap in the common CLAP
folder, MorphFX.exe under Program Files, the guide, the tutorial PDFs and the licence texts
beside it, and writes an uninstaller. The version comes from
`adapter/CMakeLists.txt`, the number the version check holds against the tag, so the setup's
name and the build cannot disagree.

The script's values travel as environment variables, not as command-line defines: an
argument that starts with `/` is a path to the shell this runs under, and is rewritten
before the compiler sees it.
"""

import argparse
import hashlib
import os
import pathlib
import shutil
import subprocess
import sys

DOCS = ("User-Guide.md", "LICENSE-AGPL-3.0.txt", "Distribution-Credits.txt")


def project_version(root):
    """The version `adapter/CMakeLists.txt` declares: the number the release is filed under."""
    for line in (root / "adapter" / "CMakeLists.txt").read_text(encoding="utf-8").splitlines():
        if line.startswith("project(MorphFXAdapter VERSION "):
            # The line reads `VERSION 0.2.1 LANGUAGES C CXX`: the number is the first word
            # after VERSION, and the run that split on the bracket named the setup
            # `MorphFX-0.2.1 LANGUAGES C CXX-windows-x64-setup.exe`.
            return line.split("VERSION ", 1)[1].split()[0]
    sys.exit("adapter/CMakeLists.txt states no project version")


def compiler(explicit):
    """Inno Setup's compiler: the one named, or the one the runner installed."""
    if explicit:
        return explicit
    for name in ("iscc", "ISCC"):
        found = shutil.which(name)
        if found:
            return found
    for candidate in (r"C:\Program Files (x86)\Inno Setup 6\ISCC.exe",
                      r"C:\Program Files\Inno Setup 6\ISCC.exe"):
        if pathlib.Path(candidate).exists():
            return candidate
    sys.exit("iscc not found: install Inno Setup 6, or pass --iscc")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--artefacts", required=True, type=pathlib.Path,
                        help="the Release folder holding VST3/, CLAP/ and Standalone/")
    parser.add_argument("--out", required=True, type=pathlib.Path,
                        help="where the setup is written, beside the source offer")
    parser.add_argument("--docs", type=pathlib.Path, default=pathlib.Path("docs"))
    parser.add_argument("--iscc", help="the Inno Setup compiler to run")
    args = parser.parse_args()

    root = pathlib.Path.cwd()
    version = project_version(root)
    bundle = args.artefacts / "VST3" / "MorphFX.vst3"
    clap = args.artefacts / "CLAP" / "MorphFX.clap"
    standalone = args.artefacts / "Standalone" / "MorphFX.exe"
    offer = args.out / "Source-Offer.txt"
    for path in (bundle, clap, standalone, offer):
        if not path.exists():
            sys.exit(f"{path} is missing: build Release and package before the installer")

    missing = [name for name in DOCS if not (args.docs / name).exists()]
    if missing:
        sys.exit(f"docs/ lacks {', '.join(missing)}: they travel in the setup")
    tutorials = args.out / "tutorials"
    if (args.docs / "tutorials").is_dir():
        checked = subprocess.run(
            [sys.executable, str(root / "tools" / "check_tutorials.py"),
             "--docs", str(args.docs / "tutorials"), "--dir", str(tutorials)],
            check=False)
        if checked.returncode != 0:
            sys.exit(f"{tutorials} does not hold every tutorial PDF: run make_release.py first")

    args.out.mkdir(parents=True, exist_ok=True)
    environment = dict(os.environ,
                       MORPHFX_VERSION=version,
                       MORPHFX_ARTEFACTS=str(args.artefacts.resolve()),
                       MORPHFX_DOCS=str(args.docs.resolve()),
                       MORPHFX_OUTPUT=str(args.out.resolve()))
    script = root / "installer" / "MorphFX.iss"
    subprocess.run([compiler(args.iscc), str(script)], env=environment, check=True)

    setup = args.out / f"MorphFX-{version}-windows-x64-setup.exe"
    if not setup.exists():
        sys.exit(f"{setup} was not written")
    digest = hashlib.sha256(setup.read_bytes()).hexdigest()
    print(f"version  {version}")
    print(f"{setup.name}   {setup.stat().st_size}  {digest}")


if __name__ == "__main__":
    main()
