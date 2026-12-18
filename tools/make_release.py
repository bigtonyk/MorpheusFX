"""Build the files a release publishes, all of them derived from one tag.

Run after the Release build, so the plug-in and the standalone in the package are the
binaries CI just made from that tag:

    python tools/make_release.py --tag v0.1.0 \
        --artefacts build/adapter/MorphFX_artefacts/Release --out build/dist

The tag names the commit, and every file that states a commit or a hash is written from
it: the source archive is `git archive` of the tag, the offer names the tag's commit and
the archive's digest, and the notes carry both digests. Nothing is typed by hand, which is
what stops the download, the offer and the notes describing different trees.

The Mac package is built on a Mac, where ditto keeps the bundles' symlinks and executable
bits: `--platform macos` stages MorphFX.vst3, MorphFX.clap, MorphFX.app and the docs and zips
them. The Windows zip carries MorphFX.vst3, MorphFX.clap and MorphFX.exe. The source archive
holds the same tracked tree either way, though its compressed bytes can
differ between runners, so `--source-archive` offers an existing archive and names its
digest. `--from-assets DIR` writes the notes from files already on a release, naming the
Windows zip and installer, the macOS zip and package, and the source archive that is
actually uploaded.
"""

import argparse
import datetime
import hashlib
import io
import pathlib
import shutil
import subprocess
import sys
import tarfile
import zipfile

DOCS = ("LICENSE-AGPL-3.0.txt", "Distribution-Credits.txt", "User-Guide.md")
SUMMARY_DOC = pathlib.Path("docs") / "release-page" / "README.MD"


def default_summary(version):
    return ("# MorphFX " + version + "\n\n"
            "A delay that morphs: one patch holds two complete settings - the A end and the B end -\n"
            "and the Morph Position control moves the sound between them, taking delay times,\n"
            "feedback, both filters, the modulation and the Modern modules with it.\n\n"
            "## Licence\n\n"
            "AGPLv3. The source is offered in this same release; the notice in the download "
            "says where\nand for how long.\n")


def summary_text(path, tag):
    text = path.read_text(encoding="utf-8").replace("\r\n", "\n").strip() + "\n"
    if tag is not None:
        text = text.replace("/blob/master/", f"/blob/{tag}/")
    return text


def release_summary(root, version, tag=None):
    path = root / SUMMARY_DOC
    if path.is_file():
        return summary_text(path, tag)
    return default_summary(version)


def tutorial_pdf_name(version):
    return f"MorphFX-{version}-tutorials.pdf"


def build_tutorial_pdfs(root, out, version):
    source = root / "docs" / "tutorials"
    if not source.is_dir() or not any(source.glob("*.md")):
        return None
    tools_dir = str(pathlib.Path(__file__).resolve().parent)
    if tools_dir not in sys.path:
        sys.path.insert(0, tools_dir)
    import make_tutorial_pdf
    make_tutorial_pdf.convert_all(source, out / "tutorials")
    return make_tutorial_pdf.combine(source, out / tutorial_pdf_name(version))


def git(*args, cwd):
    # safe.directory is set per call: a checkout owned by another account (a Windows
    # build machine, say) is refused by git otherwise, and this must not need a global
    # setting to run.
    return subprocess.run(["git", "-c", f"safe.directory={cwd}", *args], cwd=cwd,
                          capture_output=True, text=True, check=True).stdout.strip()


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def declares_clap(root):
    """Whether this tag's adapter CMakeLists has the CLAP target."""
    return "clap_juce_extensions_plugin" in (root / "adapter" / "CMakeLists.txt").read_text(
        encoding="utf-8")


def without_clap(text):
    return "\n".join(line for line in text.splitlines() if "CLAP" not in line)


def offer(version, tag, commit, archive, digest, url, valid_until, standalone, has_clap):
    plug_ins = ("the VST3 plug-in in MorphFX.vst3, the CLAP plug-in in MorphFX.clap"
                if has_clap else "the VST3 plug-in in MorphFX.vst3")
    if has_clap:
        dependencies = (
            "The two dependencies the archive does not carry are JUCE 8.0.9 and\n"
            "clap-juce-extensions, which adapter/CMakeLists.txt fetches at configure time.\n"
            "Upstream is the source of those dependencies:\n\n"
            "    git clone --depth 1 --branch 8.0.9 https://github.com/juce-framework/JUCE.git\n"
            "    git clone https://github.com/free-audio/clap-juce-extensions.git\n"
            "    cd clap-juce-extensions\n"
            "    git checkout cacbc07d54a86f35c2c4430ab37cdb57b6b746da\n"
            "    git submodule update --init --recursive\n")
    else:
        dependencies = (
            "The one dependency the archive does not carry is JUCE 8.0.9, which\n"
            "adapter/CMakeLists.txt fetches at configure time. Upstream is the source of\n"
            "that dependency:\n\n"
            "    git clone --depth 1 --branch 8.0.9 https://github.com/juce-framework/JUCE.git\n")
    return f"""MorphFX {version} - source offer

This download conveys MorphFX {version} as object code: {plug_ins}
and the standalone application {standalone}. MorphFX is licensed under the GNU
Affero General Public License, version 3; the licence text is
LICENSE-AGPL-3.0.txt beside this file.

Complete corresponding source

    {archive}

    Version:  {version}, tag {tag}, commit {commit}
    Where:    {url}/{tag}/{archive}
    SHA-256:  {digest}

The archive is the tracked tree at the tag and holds the CMake files, src/,
adapter/, tools/, listening/, docs/ with both licence texts, and
.gitattributes. Extract it into an empty directory and configure the adapter
with CMake to build the same binaries.

This offer is valid for three years from the release date, that is until
{valid_until}.

{dependencies}
Third-party notices travel beside this file as Distribution-Credits.txt.
"""


def windows_downloads(has_tutorials=True):
    tutorials = ("- `Tutorials/` - the tutorial index and nine lessons as PDF files.\n"
                 if has_tutorials else "")
    return f"""- `MorphFX.vst3` - the VST3 plug-in. Copy the bundle into `C:\\Program Files\\Common
  Files\\VST3` (or your own VST3 folder) and rescan in your host.
- `MorphFX.clap` - the CLAP plug-in. Copy it into `C:\\Program Files\\Common\\CLAP`
  (or your own CLAP folder) and rescan in your host.
- `MorphFX.exe` - the standalone application.
- `User-Guide.md` - installing, every control and its range, programs and registers,
  presets, the matrix, and what to check when there is no sound.
{tutorials}- `LICENSE-AGPL-3.0.txt`, `Distribution-Credits.txt`, `Source-Offer.txt`."""


def macos_downloads(signed, has_tutorials=True):
    tutorials = ("- `Tutorials/` - the tutorial index and nine lessons as PDF files.\n"
                 if has_tutorials else "")
    return f"""- `MorphFX.vst3` - the VST3 plug-in. Copy the bundle into
  `/Library/Audio/Plug-Ins/VST3` (or `~/Library/Audio/Plug-Ins/VST3` for one user), then
  rescan in your host.
- `MorphFX.clap` - the CLAP plug-in. Copy the bundle into
  `/Library/Audio/Plug-Ins/CLAP` (or `~/Library/Audio/Plug-Ins/CLAP` for one user), then
  rescan in your host.
- `MorphFX.app` - the standalone application. Drag it into `Applications`.
- `User-Guide.md` - installing, every control and its range, programs and registers,
  presets, the matrix, and what to check when there is no sound.
{tutorials}- `LICENSE-AGPL-3.0.txt`, `Distribution-Credits.txt`, `Source-Offer.txt`.
{macos_signing(signed)}"""


def macos_pkg_note(signed, has_clap):
    clap = "the CLAP plug-in in\n`/Library/Audio/Plug-Ins/CLAP`, " if has_clap else ""
    opening = ("The macOS package: it places the VST3 plug-in in `/Library/Audio/Plug-Ins/VST3`, "
               + clap + "the app in `Applications`, "
               "and the docs in `/Library/Application Support/MorphFX`.")
    if signed:
        return (opening + " The plug-ins and app inside it are signed and\nnotarised, "
                "but the package file itself is not signed, so opening it asks for\n"
                "Control-click > Open, or System Settings > Privacy & Security > Open Anyway.")
    return opening + " It is unsigned, so\nthe same first-launch approval applies."


def notes(version, tag, commit, archive, archive_digest, windows=None, macos=None, has_clap=True,
          summary=None, readme_digest=None, tutorials_name=None, tutorials_digest=None):
    if summary is None:
        summary = default_summary(version)
    has_tutorials = tutorials_name is not None and tutorials_digest is not None
    downloads = []
    rows = []
    if windows is not None:
        if windows.get("zip_name") is not None:
            text = windows_downloads(has_tutorials)
            downloads.append(f"**`{windows['zip_name']}`**\n\n{text if has_clap else without_clap(text)}\n")
            rows.append(f"| `{windows['zip_name']}` | `{windows['zip_digest']}` |")
        if windows.get("setup_name") is not None:
            downloads.append(
                f"**`{windows['setup_name']}`**\n\n"
                "The Windows installer: it places the VST3 plug-in in\n"
                "`C:\\Program Files\\Common Files\\VST3`, the CLAP plug-in in\n"
                "`C:\\Program Files\\Common Files\\CLAP`, and the standalone under\n"
                "`Program Files`, with a Start menu entry and an uninstaller.\n")
            if not has_clap:
                cut = downloads[-1].find(", the CLAP plug-in in\n")
                end = downloads[-1].find("`, and the standalone", cut)
                if cut != -1 and end != -1:
                    downloads[-1] = (downloads[-1][:cut] + " and the standalone"
                                     + downloads[-1][end + len("`, and the standalone"):])
            rows.append(f"| `{windows['setup_name']}` | `{windows['setup_digest']}` |")
    if macos is not None:
        if macos.get("zip_name") is not None:
            text = macos_downloads(macos['signed'], has_tutorials)
            downloads.append(
                f"**`{macos['zip_name']}`**\n\n{text if has_clap else without_clap(text)}\n")
            rows.append(f"| `{macos['zip_name']}` | `{macos['zip_digest']}` |")
        if macos.get("pkg_name") is not None:
            downloads.append(
                f"**`{macos['pkg_name']}`**\n\n{macos_pkg_note(macos['signed'], has_clap)}\n")
            rows.append(f"| `{macos['pkg_name']}` | `{macos['pkg_digest']}` |")
    source_note = (
        "The complete corresponding source of this build, as AGPLv3 section 6 requires: the tracked\n"
        "tree at the tag. JUCE 8.0.9 and clap-juce-extensions are not vendored - they are\n"
        "fetched at configure time, and the source offer names the exact clone and commit.\n"
        if has_clap else
        "The complete corresponding source of this build, as AGPLv3 section 6 requires: the tracked\n"
        "tree at the tag. JUCE 8.0.9 is not vendored - it is fetched at configure time, and the\n"
        "source offer names the exact clone.\n")
    downloads.append(f"**`{archive}`**\n\n{source_note}")
    rows.append(f"| `{archive}` | `{archive_digest}` |")
    if readme_digest is not None:
        downloads.append("**`README.MD`**\n\nA summary of MorpheusFX, its main features and "
                         "links to the user guide and tutorials.\n")
        rows.append(f"| `README.MD` | `{readme_digest}` |")
    if tutorials_name is not None and tutorials_digest is not None:
        downloads.append(
            f"**`{tutorials_name}`**\n\nA single PDF with the tutorial index and all nine lessons.\n")
        rows.append(f"| `{tutorials_name}` | `{tutorials_digest}` |")
    download_text = "\n".join(downloads)
    row_text = "\n".join(rows)
    return f"""{summary}
Built from tag `{tag}` (`{commit}`).

## Downloads

{download_text}
## Checksums (SHA-256)

| File | SHA-256 |
| --- | --- |
{row_text}

Every asset is written from this tag, so the downloads, the offers and these hashes cannot
describe different commits.
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tag", required=True)
    parser.add_argument("--artefacts", type=pathlib.Path,
                        help="the Release build to package; required unless --from-assets is given")
    parser.add_argument("--out", required=True, type=pathlib.Path)
    parser.add_argument("--platform", choices=("windows", "macos"), default="windows",
                        help="which download to build; ignored with --from-assets")
    parser.add_argument("--signed", action="store_true",
                        help="the Mac download is signed and notarised, so the notes say so")
    parser.add_argument("--setup", type=pathlib.Path,
                        help="the Windows installer to name with its hash in the notes")
    parser.add_argument("--macos-zip", type=pathlib.Path,
                        help="an existing macOS zip to name in the notes")
    parser.add_argument("--macos-pkg", type=pathlib.Path,
                        help="an existing macOS package to name in the notes")
    parser.add_argument("--from-assets", type=pathlib.Path,
                        help="write the notes from an existing set of release assets in this directory")
    parser.add_argument("--source-archive", type=pathlib.Path,
                        help="a source archive to offer instead of making one with git archive")
    args = parser.parse_args()

    root = pathlib.Path.cwd()
    has_clap = declares_clap(root)
    tag = args.tag
    version = tag[1:] if tag.startswith("v") else tag
    commit = git("rev-list", "-n1", tag, cwd=root)
    head = git("rev-parse", "HEAD", cwd=root)
    if commit != head:
        sys.exit(f"tag {tag} is {commit}, the checkout is {head}: build what the tag names")
    date = datetime.date.fromisoformat(git("log", "-1", "--format=%cs", tag, cwd=root))
    try:
        until = date.replace(year=date.year + 3)
    except ValueError:
        # 29 February has no date three years later; the offer ends on 28 February.
        until = datetime.date(date.year + 3, 2, 28)
    valid_until = f"{until.day} {until.strftime('%B %Y')}"

    repository = git("remote", "get-url", "origin", cwd=root)
    slug = repository.removesuffix(".git").split("github.com")[-1].lstrip("/:")
    download = f"https://github.com/{slug}/releases/download"

    args.out.mkdir(parents=True, exist_ok=True)
    archive_name = f"MorphFX-{version}-source.tar.gz"

    # Notes-only mode: the assets already exist, so hash those bytes and build no archive or
    # download. The Mac job uses this after it attaches its files to the release, so the
    # notes describe every asset a player can download.
    if args.from_assets is not None:
        if args.artefacts is not None or args.setup is not None or args.source_archive is not None \
                or args.macos_zip is not None or args.macos_pkg is not None:
            sys.exit("--from-assets reads every file from its directory: do not give "
                     "--artefacts, --setup, --source-archive, --macos-zip or --macos-pkg")
        windows_zip_name = f"MorphFX-{version}-windows-x64.zip"
        setup_name = f"MorphFX-{version}-windows-x64-setup.exe"
        macos_zip_name = f"MorphFX-{version}-macos.zip"
        macos_pkg_name = f"MorphFX-{version}-macos.pkg"
        names = (archive_name, windows_zip_name, setup_name, macos_zip_name, macos_pkg_name)
        paths = {}
        for name in names:
            path = args.from_assets / name
            if not path.is_file():
                sys.exit(f"{path} is missing: --from-assets needs every release file")
            paths[name] = path
        archive_digest = sha256(paths[archive_name])
        windows = {
            "zip_name": windows_zip_name,
            "zip_digest": sha256(paths[windows_zip_name]),
            "setup_name": setup_name,
            "setup_digest": sha256(paths[setup_name]),
        }
        macos = {
            "zip_name": macos_zip_name,
            "zip_digest": sha256(paths[macos_zip_name]),
            "pkg_name": macos_pkg_name,
            "pkg_digest": sha256(paths[macos_pkg_name]),
            "signed": args.signed,
        }
        readme_path = args.from_assets / "README.MD"
        if readme_path.is_file():
            summary = summary_text(readme_path, tag)
            readme_digest = sha256(readme_path)
        else:
            summary = release_summary(root, version, tag)
            readme_digest = None
        tutorials_name = tutorial_pdf_name(version)
        tutorials_path = args.from_assets / tutorials_name
        if tutorials_path.is_file():
            tutorials_digest = sha256(tutorials_path)
        else:
            tutorials_name = None
            tutorials_digest = None
        (args.out / "RELEASE-NOTES.md").write_text(
            notes(version, tag, commit, archive_name, archive_digest, windows, macos,
                  has_clap=has_clap, summary=summary, readme_digest=readme_digest,
                  tutorials_name=tutorials_name, tutorials_digest=tutorials_digest),
            encoding="utf-8")
        print(f"tag      {tag} -> {commit}")
        for name in (windows_zip_name, setup_name, macos_zip_name, macos_pkg_name, archive_name):
            print(f"{name}  {paths[name].stat().st_size}  {sha256(paths[name])}")
        if readme_digest is not None:
            print(f"README.MD  {readme_path.stat().st_size}  {readme_digest}")
        if tutorials_digest is not None:
            print(f"{tutorials_name}  {tutorials_path.stat().st_size}  {tutorials_digest}")
        return

    if args.artefacts is None:
        sys.exit("--artefacts is required unless --from-assets is given")
    tutorials_combined = build_tutorial_pdfs(root, args.out, version)
    has_tutorials = tutorials_combined is not None
    clap = args.artefacts / "CLAP" / "MorphFX.clap"
    if has_clap and not clap.exists():
        sys.exit(f"{clap} is missing: build Release with MorphFX_CLAP before packaging")
    archive = args.out / archive_name
    if args.source_archive is not None:
        if not args.source_archive.is_file():
            sys.exit(f"{args.source_archive} is missing: pass the source archive to offer")
        archive_digest = sha256(args.source_archive)
        if args.source_archive.resolve() != archive.resolve():
            shutil.copyfile(args.source_archive, archive)
    else:
        archive.write_bytes(subprocess.run(
            ["git", "-c", f"safe.directory={root}", "archive", "--format=tar.gz",
             f"--prefix=MorphFX-{version}/", tag],
            cwd=root, capture_output=True, check=True).stdout)
        archive_digest = sha256(archive)

    standalone = "MorphFX.app" if args.platform == "macos" else "MorphFX.exe"
    offer_text = offer(version, tag, commit, archive_name, archive_digest, download,
                       valid_until, standalone, has_clap)
    if args.platform == "macos":
        zip_name = f"MorphFX-{version}-macos.zip"
    else:
        zip_name = f"MorphFX-{version}-windows-x64.zip"
    zip_path = args.out / zip_name

    # Fixed metadata, so the same tag and binaries give the same archive bytes.
    stamp = tuple(date.timetuple()[:6]) + (0, 0, 0)

    if args.platform == "macos":
        stage = args.out / f"MorphFX-{version}-macos"
        if stage.exists():
            shutil.rmtree(stage)
        stage.mkdir(parents=True)
        shutil.copytree(args.artefacts / "VST3" / "MorphFX.vst3",
                        stage / "MorphFX.vst3", symlinks=True)
        if has_clap:
            shutil.copytree(clap, stage / "MorphFX.clap", symlinks=True)
        shutil.copytree(args.artefacts / "Standalone" / "MorphFX.app",
                        stage / "MorphFX.app", symlinks=True)
        for name in DOCS:
            shutil.copy2(root / "docs" / name, stage / name)
        if has_tutorials:
            shutil.copytree(args.out / "tutorials", stage / "Tutorials")
        (stage / "Source-Offer.txt").write_text(offer_text.replace("\n", "\r\n"),
                                                encoding="utf-8")
        # ditto, not zipfile: a bundle is symlinks and executable bits, and an archive that
        # drops either is a bundle macOS refuses to load.
        subprocess.run(["ditto", "-c", "-k", "--sequesterRsrc", "--keepParent",
                        str(stage), str(zip_path)], check=True)
    else:
        staged = f"MorphFX-{version}-windows-x64"

        with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as bundle:
            def add(name, data, executable=False):
                info = zipfile.ZipInfo(f"{staged}/{name}", date_time=stamp)
                info.external_attr = (0o755 if executable else 0o644) << 16
                info.compress_type = zipfile.ZIP_DEFLATED
                bundle.writestr(info, data)

            for relative in sorted(_tree(args.artefacts / "VST3" / "MorphFX.vst3")):
                add(str(pathlib.PurePosixPath("MorphFX.vst3") / relative),
                    (args.artefacts / "VST3" / "MorphFX.vst3" / relative).read_bytes())
            if has_clap:
                add("MorphFX.clap", clap.read_bytes(), executable=True)
            add("MorphFX.exe", (args.artefacts / "Standalone" / "MorphFX.exe").read_bytes(),
                executable=True)
            for name in DOCS:
                add(name, (root / "docs" / name).read_bytes())
            if has_tutorials:
                for relative in sorted(_tree(args.out / "tutorials")):
                    add(f"Tutorials/{relative.as_posix()}",
                        (args.out / "tutorials" / relative).read_bytes())
            add("Source-Offer.txt", offer_text.replace("\n", "\r\n").encode("utf-8"))

    zip_digest = sha256(zip_path)

    # The installer is built after the offer it carries, so the notes name it in a second
    # run of this tool. A run without it writes the notes the first run wrote.
    setup_name = None
    setup_digest = None
    if args.setup is not None:
        if not args.setup.exists():
            sys.exit(f"{args.setup} is missing: build the installer before naming it")
        setup_name = args.setup.name
        setup_digest = sha256(args.setup)

    windows = None
    macos = None
    if args.platform == "macos":
        macos = {"zip_name": zip_name, "zip_digest": zip_digest, "signed": args.signed}
        if args.macos_zip is not None:
            sys.exit("--macos-zip is built by --platform macos: do not give it")
        if args.macos_pkg is not None:
            if not args.macos_pkg.is_file():
                sys.exit(f"{args.macos_pkg} is missing: build the package before naming it")
            macos["pkg_name"] = args.macos_pkg.name
            macos["pkg_digest"] = sha256(args.macos_pkg)
    else:
        windows = {"zip_name": zip_name, "zip_digest": zip_digest,
                   "setup_name": setup_name, "setup_digest": setup_digest}
        if (args.macos_zip is None) != (args.macos_pkg is None):
            sys.exit("name both --macos-zip and --macos-pkg, or neither")
        if args.macos_zip is not None:
            if not args.macos_zip.is_file() or not args.macos_pkg.is_file():
                sys.exit("the macOS zip and package must exist before the notes name them")
            macos = {
                "zip_name": args.macos_zip.name,
                "zip_digest": sha256(args.macos_zip),
                "pkg_name": args.macos_pkg.name,
                "pkg_digest": sha256(args.macos_pkg),
                "signed": args.signed,
            }

    summary = release_summary(root, version, tag)
    readme_path = args.out / "README.MD"
    readme_path.write_text(summary, encoding="utf-8")
    readme_digest = sha256(readme_path)
    tutorials_name = tutorial_pdf_name(version) if tutorials_combined is not None else None
    tutorials_digest = sha256(tutorials_combined) if tutorials_combined is not None else None
    (args.out / "RELEASE-NOTES.md").write_text(
        notes(version, tag, commit, archive_name, archive_digest, windows, macos,
              has_clap=has_clap, summary=summary, readme_digest=readme_digest,
              tutorials_name=tutorials_name, tutorials_digest=tutorials_digest),
        encoding="utf-8")
    (args.out / "Source-Offer.txt").write_text(offer_text, encoding="utf-8")

    print(f"tag      {tag} -> {commit}")
    print(f"README.MD   {readme_path.stat().st_size}  {readme_digest}")
    if tutorials_combined is not None:
        print(f"{tutorials_name}   {tutorials_combined.stat().st_size}  {tutorials_digest}")
    print(f"{zip_name}   {zip_path.stat().st_size}  {zip_digest}")
    print(f"{archive_name}  {archive.stat().st_size}  {archive_digest}")
    if setup_name is not None:
        print(f"{setup_name}   {args.setup.stat().st_size}  {setup_digest}")
    if macos is not None and macos.get("pkg_name") is not None:
        pkg = args.macos_pkg
        print(f"{macos['pkg_name']}   {pkg.stat().st_size}  {macos['pkg_digest']}")
    if macos is not None and args.platform == "windows" and macos.get("zip_name") is not None:
        zip_path = args.macos_zip
        print(f"{macos['zip_name']}   {zip_path.stat().st_size}  {macos['zip_digest']}")


def macos_signing(signed):
    """The notes line about the signature: what a player's first launch does."""
    if signed:
        return ("- This build is signed with a Developer ID certificate and notarised by\n"
                "  Apple, so it opens without a Gatekeeper warning.")
    return ("- This build is not signed or notarised, so the first launch is "
            "Control-click > Open, or\n  System Settings > Privacy & Security > "
            "Open Anyway.")


def _tree(root):
    return sorted(p.relative_to(root) for p in root.rglob("*") if p.is_file())


if __name__ == "__main__":
    main()
