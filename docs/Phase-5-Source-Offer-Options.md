# Phase 5 source-offer options

Written 2026-12-03 and refreshed after `e7ca128`. This recorded the two ways a release could
meet the AGPLv3 source obligation in `docs/Distribution-Credits.txt`; both are now in use. The
repository is public, so the corresponding source is reachable at
https://github.com/bigtonyk/MorpheusFX, and the credits name that URL. Option A still ships
beside each release as a source archive with its own offer, made from the tag by
`tools/make_release.py`, so a download never depends on the repository staying reachable.

## 1. What the obligation is

AGPLv3 section 6 says that conveying an object-code copy - the installer, the VST3 and the
standalone binaries - carries the complete corresponding source of the version conveyed, or a
written offer to supply it. Section 13 adds that anyone interacting with the program over a
network is offered the same source. The VST3 SDK and JUCE bring their own notices but do not
change that: JUCE is AGPLv3 in this build, and the SDK's 3-clause BSD part asks only that its
notice travels (section 4 of `Phase-5-Preflight.md`).

Corresponding source means the tree that builds the binaries: the CMake files, `src/`,
`adapter/`, `tools/`, the licence texts, and the exact version of every dependency. This
project vendors nothing, so the single dependency to account for is JUCE 8.0.9, fetched at
configure time.

## 2. What the repository actually contains

- 148 tracked files. A tarball of `HEAD` is 2.25 MB, 675 KB gzipped: the four EPS logotypes
  left the tree at `e7ca128`, leaving the eight SVG and PNG files, so no print originals ship.
- History does not carry them either. The branch was rewritten and force-pushed on 2026-12-03
  to drop the four EPS blobs, after which a fresh clone is 1.3 MB with none of them in it.
- One author identity on every commit, `bigtonyk@gmail.com`.
- No `.env` file, and no common credential pattern (`sk-`, `ghp_`, `AKIA`, private keys) in the
  tracked tree. Three documents - Phase 0, 1 and 2 - name the build directory
  `C:\Development`; nothing names the machine.
- One tag, `v0.1.0`, on the release commit; `CMakeLists.txt` declares version 0.1.0.
- Two copies of the AGPLv3 text: `LICENSE` at the root, which is what GitHub reads to report
  the licence for the repository, and `docs/LICENSE-AGPL-3.0.txt`, which is the one the
  downloads carry. They are byte for byte the same file.

## 3. Option A: a source archive with each release

For a 0.1.0 release built from commit `X`:

1. Tag the commit and push the tag: `git tag -a v0.1.0 X -m "MorphFX 0.1.0"`.
2. Build the archive from the tag, never from the worktree:
   `git archive --format=tar.gz --prefix=MorphFX-0.1.0/ v0.1.0 > MorphFX-0.1.0-source.tar.gz`
3. Publish it beside the installer, and ship a `Source-Offer.txt` with the installer naming the
   archive, its version and commit, where to get it, and a three-year validity.
4. Record the archive's SHA-256 on the download page.

The archive holds exactly the tracked tree at the tag: `CMakeLists.txt`, `README.md`, `src/`,
`adapter/`, `tools/`, `listening/`, `docs/` with both licence texts, the credits and the phase
records, and `.gitattributes`. `build/` is ignored, so no objects, installer or local state
travel.

The gap is JUCE: the archive will not build offline, because `adapter/CMakeLists.txt` fetches
JUCE 8.0.9 (`f72bad64`) at configure time. Two ways to close it:

- add the pinned JUCE source tarball to the download, or
- ship the exact `git clone --depth 1 --branch 8.0.9` command and commit with the archive,
  treating upstream as the source of that dependency.

The second is the lighter convention and the common one; the first leaves nothing to argue
about. Either way, the archive has to be tested by extracting it into an empty directory and
building from it, since an archive that does not build is not corresponding source.

Cost: one archive per release, about 0.7 MB, a checksum, and a `Source-Offer.txt` kept in step
with each build. The repository itself does not change.

## 4. Option B: make the repository public

1. Add a root `LICENSE` holding the AGPLv3 text (a copy of `docs/LICENSE-AGPL-3.0.txt`), so the
   repository declares a licence GitHub can detect.
2. Tag the release commit as in Option A, so the public tree matching a build is unambiguous.
3. Change visibility with `gh repo edit bigtonyk/MorpheusFX --visibility public`, adding
   `--accept-visibility-change-consequences`, which this `gh` requires with `--visibility`.
4. Replace the generic sentence in the credits with the URL.

What becomes visible, per section 2: the whole history - every commit, the phase records with
their measurements and listening notes, the artwork, the author email on each commit - and the
code. No credential-like strings were found and no build output is tracked, but publication
cannot be undone for copies already cloned or forked.

Costs: the history is permanent once public, the phase records read as internal working notes,
and a public repository invites an issue tracker and its upkeep. Benefits: the source offer
becomes a link instead of an artefact, section 13's network offer is met by the repository
itself, and there is no second thing to produce, host and checksum per release.

## 5. Choosing

| | Option A: archive | Option B: public |
| --- | --- | --- |
| What ships | a tarball per release, ~0.7 MB | a URL |
| Repository visibility | stays private | public since `v0.1.0`, permanently |
| Extra work per release | tag, archive, checksum, offer text | tag only |
| Exposes history | no | yes, including this record |
| JUCE corresponding source | ship it or name the exact fetch | same, public upstream |
| Credits can name a URL | no, stays generic | yes, and now do |

Both need a tag at the release commit, and both need the licence texts that `docs/` already
carries. They are not exclusive: the archive can ship now and the repository be opened later
without redoing the tag.

## 6. What happened

Option B was taken: the repository is public and the source is at its URL, which is also what
the credits now say. Option A was taken as well, because the release carries its own copy: tag
`v0.1.0`, a source archive and `Source-Offer.txt` written from the tag, with the digests in the
release notes. `tools/make_release.py` and `.github/workflows/release.yml` do that per tag, so
the archive, the offer and the notes keep naming one commit.

The last gap is closed: a root `LICENSE` holds the AGPLv3 text, a copy of
`docs/LICENSE-AGPL-3.0.txt`, so the repository page states its licence instead of reporting
none. Nothing in the option record is outstanding.
