# Continued security audit: filesystem boundaries and privacy disclosure

**Audit date:** 2026-12-09  
**Reviewed baseline:** `dev` at `691a58ffb2bfd2129f87589d93f6eaf29204b1ef`  
**Branch:** `audit/continued-filesystem-security-2026-12-09`  
**Purpose:** follow-up to `docs/security-re-audit-2026-12-09.md`, not a replacement for it.

## Evidence and limitations

This follow-up checks the current `dev` tree after upstream synchronization. The main security review was written against `db5e54fc7b2daf57cfd5752e676b8c735444632d`; `dev` subsequently incorporated PR #16's audit documentation and upstream `main`.

The following current source paths were inspected:
- `runtime/recomplauncher.c`
- `runtime/inno.c`
- `runtime/update.c`
- `runtime/vfs.c`
- `common/sha256.c`
- `recomp/json.c`
- `PRIVACY.md`
- `.github/workflows/build.yml`
- `Makefile`
- `docs/roadmap.md`, `docs/launcher.md`, `docs/development.md`
- `.claude/memory/*` project guidance

No checkout, local compiler, test runner, Windows host, macOS host, Linux host, release binary, network capture or live application session was available for this follow-up. No test or build is claimed as run. The unavailable project-specific antislop skills were not present in the installed skill catalog, so no antislop pass is claimed.

## Current findings

### F-06 — Inno extraction still writes through ambient pathnames

**Status: OPEN, confirmed in current source.**

`runtime/inno.c` still constructs `out` and `dir` from the destination path and the installer-provided relative path. It then calls `SDL_CreateDirectory(dir)` and `SDL_IOFromFile(out, "wb")`. Component validation in PR #15 blocks traversal and Windows device-name cases, but it does not pin the staging root or descendants while writing.

**Required implementation**
- Open and validate the staging root once, retaining a directory handle for the entire extraction.
- Walk each parent component relative to the retained handle, refusing symlinks/reparse points and cross-volume escapes.
- Create output files relative to the verified parent handle with exclusive/no-follow semantics.
- Write to a temporary file in the same verified directory, verify the expected size and MD5, flush/close, then publish by handle-relative rename.
- Ensure failure removes only the temporary entry and never follows a replaced path.
- Add deterministic POSIX symlink and Windows junction/reparse replacement tests, plus short-write, disk-full and interruption tests.

Do not reuse the existing no-write fuzz harness as evidence for extraction safety. It never writes to the filesystem.

### F-07 — RecompLauncher still has path-check/use races

**Status: OPEN, confirmed in current source.**

`runtime/recomplauncher.c` continues to use:
- `is_link(path)` followed by later pathname operations;
- recursive pathname-based `SDL_EnumerateDirectory`, `SDL_CopyFile` and `SDL_RemovePath`;
- pathname-based `SDL_CreateDirectory`, `SDL_RenamePath` and `SDL_SaveFile`;
- POSIX `open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0600)` for the setup lock, without `O_NOFOLLOW` and post-open type validation;
- Windows `CreateFileW` for the lock without `FILE_FLAG_OPEN_REPARSE_POINT`, followed by no explicit regular-file/reparse validation.

A pre-check does not bind the later operation to the object that was checked.

**Required implementation**
- Establish protected data/cache roots with platform-specific directory handles.
- Retain handles through setup, copy, cleanup, marker publication and rollback.
- Implement recursive copy and deletion relative to verified directory handles.
- Open the lock without following links/reparse points, verify its type and identity, and retain the handle for the lock lifetime.
- Make the `game`, `game.new`, `game.previous` transitions handle-relative where supported, with fail-safe rollback.
- Add deterministic link/junction replacement, hard-link, partial-copy and interrupted-rollback tests.
- Do not silently delete the last valid game copy on rollback failure.

### F-01 — Updater artifact authenticity remains partial

**Status: OPEN, confirmed by current implementation and existing audit.**

`runtime/update.c` validates the release asset URL, expected size and SHA-256 digest, but it obtains the asset and digest from the same GitHub Release metadata control plane. This detects transport corruption and mismatched bytes, but does not independently authenticate the publisher if the release metadata and artifact are both replaced by an attacker with release-account control.

**Required implementation**
- Define a signed manifest format binding asset name, platform, version, source commit, size and digest.
- Sign with Ed25519 using a key unavailable to ordinary build jobs.
- Embed a reviewed public key and verify the signature before install/extract.
- Add negative tests for altered bytes, wrong platform/version/commit, stale manifest and invalid signature.
- Document key rotation and revocation. Do not treat HTTPS or GitHub's asset digest as an independent publisher signature.

### F-03 — macOS release signing remains open

**Status: OPEN, unchanged.**

The packaging path remains ad-hoc signed. Developer ID, Hardened Runtime and notarization are still not demonstrated. This needs the owner's Apple Developer identity and notarization credentials; do not introduce placeholder secrets or claim a verified release path without credentials.

### F-08 — Workflow definitions exist, but no validation evidence exists

**Status: DEFINED, NOT EXECUTED.**

The current `.github/workflows/build.yml` contains `on: {}`. GitHub returned no workflow runs for the current `dev` commit. The tests and release metadata steps in the YAML are not evidence of execution. This follow-up did not change workflow triggers because the fork intentionally disables Actions.

**Required validation before closure**
- On Linux: `make test`, `make json-fuzz-smoke`, `make inno-fuzz-smoke`.
- On macOS: `make test` and supported architecture builds.
- On Windows: normal build, `make test-windows-vfs`, `make test-inno-paths`.
- Capture exact toolchain, command, exit status and tested commit SHA.
- For release metadata, generate and independently verify the SBOM, checksums and attestations from an actual controlled validation/release run.
- Keep results as PASS, FAIL, SKIP, NOT RUN or NOT VERIFIED; never infer PASS from target definitions.

### P-01 — Privacy policy may omit managed RecompLauncher transfers

**Status: NEEDS SOURCE TRACE; potential documentation mismatch, not yet a confirmed disclosure defect.**

`PRIVACY.md` currently says the program goes online only to GitHub. Its final section also states that RecompLauncher save sync and reporting features can use files from the managed data folder. The current `docs/launcher.md` describes those managed features. Before asserting that all network traffic is only GitHub or that no user files are transferred, inspect the complete save-sync and reporting implementation, destination services, request payloads, user initiation/opt-in, retention and deletion behavior.

**Required implementation/documentation work**
- Trace every network-capable call and external process used by save sync and reporting.
- Record precisely which files/metadata can leave the device, to which endpoint, and under which explicit user action or setting.
- Reconcile `PRIVACY.md` and `docs/launcher.md` with that trace. Do not make broad “no data collection” or “GitHub only” claims without evidence.
- Add a negative/opt-out check proving disabled features make no transfer.

## Prioritized next work

1. Implement handle-relative output confinement for Inno extraction (F-06) on both Windows and POSIX, with deterministic tests.
2. Implement handle-relative RecompLauncher setup/copy/cleanup/lock/rollback (F-07), with deterministic adversarial filesystem tests.
3. Independently authenticate updater manifests (F-01).
4. Trace managed sync/reporting end-to-end and correct the privacy disclosure if required (P-01).
5. Complete macOS Developer ID/Hardened Runtime/notarization (F-03) when owner credentials are available.
6. Run the existing regression and fuzz targets on supported operating systems and attach evidence to the exact SHA (F-08).

## Status discipline

This document records confirmed source observations and the work required. It does not mark any of F-01, F-03, F-06, F-07 or F-08 closed. No code change or test run is represented by this report.