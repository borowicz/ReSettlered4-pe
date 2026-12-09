# Security and privacy review

## Remediation progress

- **F-02 (Discord Rich Presence):** default changed to opt-in in PR #5.
- **F-04 (VFS confinement):** POSIX user-data operations merged in PR #4; Windows reparse-point handling remains open.
- **F-05 (JSON parser):** hardened parser and regression suite merged to `dev` in PR #3.
- **F-08 (CI supply chain):** GitHub Actions pinning and token least-privilege are proposed in PR #6; external build inputs and provenance remain open.
- **F-09 (VFS copy-up I/O):** checked temporary-file copy-up and regression suite merged to `dev` in PR #2.

## Remediation progress

- **F-02 (Discord Rich Presence):** default changed to opt-in in PR #5; explicit saved user preferences remain respected.
- **F-04 (VFS confinement):** POSIX user-data operations merged in PR #4; Windows reparse-point handling remains open.
- **F-05 (JSON parser):** hardened parser and regression suite merged in PR #3.
- **F-09 (VFS copy-up I/O):** checked temporary-file copy-up and regression suite merged in PR #2.

## Remediation progress

- **F-05 (JSON parser):** hardened parser and regression suite merged to `dev` in PR #3. CI execution was not confirmed at merge time.
- **F-09 (VFS copy-up I/O):** checked temporary-file copy-up and regression suite merged to `dev` in PR #2. CI execution was not confirmed at merge time.
- **F-04 (VFS confinement):** POSIX descriptor-relative implementation is under review in PR #4; Windows reparse-point handling remains open.

**Review date:** 2026-12-09  
**Reviewed revision:** `513ff52a20412465a9a4c9a75b1f14ae6e5d1855` (v1.0.3)  
**Method:** static source and workflow review. No dynamic testing, fuzzing campaign or packaged-binary analysis has been performed.

This document is a working audit. Findings are not security advisories and should not be treated as proof of exploitability until reproduced with tests.

## Executive summary

The project has a privacy-minimal design: no first-party analytics or automatic crash upload were identified in the reviewed implementation. Network traffic documented by the project is limited to GitHub update checks/downloads and optional local Discord IPC (which can publish activity through Discord).

The highest-priority technical concerns are:

1. Updates are installed after a size check, without independent cryptographic verification of the release artifact.
2. The virtual filesystem performs path normalization, but ordinary host filesystem resolution follows symlinks inside the writable user-data tree. This can undermine the intended guest filesystem boundary if hostile symlinks are present.
3. The custom JSON and Inno Setup parsers accept complex/untrusted input and need strict bounds, malformed-input tests and fuzzing.
4. macOS distributions are ad-hoc signed rather than Developer ID signed and notarized.
5. The build workflow and externally downloaded build tools are not fully pinned or independently verified.

## Privacy and network inventory

| Surface | Observed behavior | Assessment |
|---|---|---|
| First-party analytics | None declared in `PRIVACY.md`; none identified in reviewed paths | No analytics identified |
| Crash reporting | Local log files; user chooses whether to attach them to a report | User-initiated diagnostics |
| Update check | GitHub API over HTTPS; User-Agent is `ReSettlered4` | Operational request; GitHub sees IP and User-Agent |
| Update download | GitHub release asset over HTTPS after user selects Update | User-initiated download |
| Discord Rich Presence | Local IPC to Discord; activity includes game state, optional map filename and elapsed time | Third-party activity sharing; default is ON |
| RecompLauncher data | Local managed data directory; game copy, cache, saves, config and logs | Local storage; backup/sync/reporting behavior needs separate feature-level review |

### Privacy recommendations

- Make Discord Rich Presence OFF for fresh installations. Keep an explicit opt-in and explain that Discord may publish the activity according to account settings.
- Keep diagnostic upload user-initiated. Before attaching logs, redact absolute paths, usernames, home-directory names and other environment details.
- Document the exact endpoints, triggers and fields sent by update requests.
- Verify that no shipped dependency silently adds crash reporting, analytics or network calls.

## Findings

### F-01 — Update artifact authenticity is not independently verified

**Severity:** High  
**Status:** Confirmed in reviewed updater source

`runtime/update.c` fetches release metadata and the selected package using the system `curl`. It validates the release build marker, chooses an asset by platform-specific suffix, and compares the downloaded file size with the size in GitHub asset metadata.

No artifact SHA-256 comparison or signed release-manifest verification was identified. A matching size is not a cryptographic integrity check. HTTPS protects the transport but does not provide an independently verifiable release statement.

**Recommended remediation**
- Publish a manifest with artifact name, platform, version, SHA-256, source commit and build provenance.
- Sign the manifest using Ed25519; keep the private key outside ordinary build jobs.
- Embed the trusted public key in the application.
- Verify the manifest signature and artifact digest before launching an installer, mounting a DMG or extracting an archive.
- Reject missing, malformed, duplicate or unexpected manifest entries.
- Add negative tests for altered bytes, wrong platform, wrong version, wrong commit, stale manifest and invalid signature.

### F-02 — Discord Rich Presence is enabled by default

**Severity:** Medium (privacy)  
**Status:** Confirmed in privacy documentation and settings flow

The activity can contain the game mode, map filename and elapsed time. The application sends it through local IPC to Discord, which may display activity on the user's profile. The documented default is ON.

**Recommended remediation**
- Default OFF on clean installs.
- Preserve the user's explicit choice across upgrades.
- Make the setting label explain what is shared and with whom.
- Ensure disabling immediately clears the published activity and stops reconnect attempts.

### F-03 — macOS release package uses ad-hoc signing and requires Gatekeeper bypass

**Severity:** Medium (distribution trust)  
**Status:** Confirmed in packaging source and README

`tools/package.sh` signs the bundled SDL library and application with an ad-hoc signature (`codesign --sign -`). The README instructs users to use Open Anyway. This does not establish a trusted Developer ID publisher identity and the release is not documented as notarized.

**Recommended remediation**
- Sign release bundles with Developer ID Application.
- Enable Hardened Runtime and required entitlements only.
- Notarize release DMG/ZIP and staple the ticket where applicable.
- Verify nested code, signature, Gatekeeper assessment and notarization in CI.
- Keep local development/ad-hoc builds separate from release artifacts.

### F-04 — VFS path checks do not prevent symlink traversal in writable data

**Severity:** High (filesystem boundary; requires reproduction)  
**Status:** POSIX remediation proposed in PR #4; Windows reparse-point handling remains open.

The POSIX VFS refactor uses directory descriptors, `openat`/`fstatat` with no-follow semantics, and descriptor-relative create/delete/copy-up operations. It also rejects hard-linked user files and cross-device subdirectories. Regression cases cover symlinked parents/leaves, hard links, normal nested writes, copy-up and directory enumeration. This is source-level coverage only until the PR's test workflow completes. The Windows path-based fallback remains a separate remediation stage; this PR does not claim Windows reparse-point or junction confinement.

`runtime/vfs.c` lexically normalizes guest paths and constrains them to `GUEST_ROOT`. Writes are redirected to `opt.user_dir`, while the installed game directory is read-only. However, host path resolution uses `stat`, `opendir`, `fopen`, `mkdir` and path-based operations. These normally follow symlinks in existing path components.

If an attacker can place or replace a symlink inside the writable user-data directory, later guest file operations may resolve outside that directory. The guest-relative path check alone does not enforce a host filesystem boundary. The risk also includes time-of-check/time-of-use races between path lookup and open.

**Recommended remediation**
- Resolve paths relative to an already-open root directory descriptor.
- Use `openat`/ `mkdirat` with `O_NOFOLLOW` (and appropriate flags) on POSIX; use handle-based reparse-point-safe operations on Windows.
- Reject symlinks/reparse points in every path component, not only the final leaf.
- Avoid check-then-open sequences; validate and open atomically.
- Add tests with symlinks in parent and leaf components, dangling links, link swaps during access, junctions/reparse points and case-insensitive path collisions.
- Verify that reads, writes, copy-up, delete and directory enumeration cannot escape the configured roots.

### F-05 — Custom JSON parser has incomplete input validation

**Severity:** Medium (robustness / parser attack surface)  
**Status:** Confirmed parser limitations; exploitability depends on input path

`recomp/json.c` is a small recursive parser used for project configuration and GitHub release metadata. The reviewed implementation:
- does not enforce complete consumption of the input after the root value;
- has no explicit input-size, nesting-depth, string-length or element-count limits;
- advances through `\\u` escapes without checking that four valid hexadecimal digits remain;
- does not correctly implement UTF-16 surrogate-pair handling for JSON Unicode escapes;
- accepts malformed number/literal prefixes more permissively than strict JSON.

This can result in accepting malformed documents, excessive recursion/allocation, or invalid text. The release API response is network input and should be treated as untrusted even when fetched over HTTPS.

**Recommended remediation**
- Prefer a maintained, tested JSON library already suitable for the project's license/build constraints, or harden the parser.
- Enforce maximum input bytes, nesting depth, string length and item count.
- Validate escape syntax, Unicode surrogate pairs, number grammar and trailing bytes.
- Add strict parser tests and fuzzing with ASan/UBSan.
- For release metadata, validate required field types and lengths before use.

### F-06 — Inno Setup parser is a large untrusted-input attack surface

**Severity:** High (attack surface; exploitability not established)  
**Status:** Bounds and path checks exist; systematic fuzzing not evidenced

`runtime/inno.c` parses PE resources, Inno Setup headers, LZMA blocks, chunk tables, script-call strings and archive paths. It includes meaningful defensive controls: bounded header sizes, a decompression cap, entry-count limits, reader bounds checks, CRC/MD5 checks, rejection of encrypted/unsupported chunks and relative-path validation.

Remaining concerns include arithmetic/bounds validation across PE RVA-to-file-offset mapping and offset additions, allocation/CPU pressure from adversarial but structurally valid metadata, malformed UTF-16 and output-path handling. These should be tested, not assumed exploitable.

**Recommended remediation**
- Fuzz PE/resource parsing, Inno headers, entry/string parsing, LZMA blocks, chunk arithmetic and path generation.
- Use ASan/UBSan and a checked-in regression corpus.
- Validate every range with overflow-safe `offset <= file_size` and `length <= file_size - offset` checks.
- Bound total expanded output, number of entries, aggregate memory and total processing time.
- Test truncated, overlapping, duplicate, oversized and malicious path entries.
- Assert no file can be written outside a private staging directory.

### F-07 — RecompLauncher copy/cleanup needs adversarial filesystem testing

**Severity:** Medium  
**Status:** Mitigations present; race resistance unverified

`runtime/recomplauncher.c` checks for symlinks/reparse points during copy and recursive cleanup, stages the imported game in `game.new`, and uses a backup directory for replacement. It also excludes game Save/Log paths during import. These are good safeguards.

The link check and later filesystem operation are separate path-based operations. A hostile concurrent change can potentially replace a checked path before it is opened or enumerated. Root paths, Windows junctions/reparse points and failure recovery also need targeted tests.

**Recommended remediation**
- Use directory handles and no-follow operations throughout recursive copy and cleanup.
- Ensure the data root and staging directories have restrictive permissions.
- Test symlink/junction replacement races and interrupted transitions among `game`, `game.new` and `game.previous`.
- Ensure partial setup cannot be marked complete and failed rollback never deletes the last valid copy.

### F-08 — Build and release supply chain is not fully pinned or attested

**Severity:** Medium  
**Status:** Partially remediated in PR #6; package-manager dependencies and artifact provenance remain open.

`.github/workflows/build.yml` now pins all referenced GitHub Actions to full commit SHAs, disables persisted checkout credentials in jobs that do not push, and sets the default workflow token permission to `contents: read`. Release and nightly jobs retain the explicit `contents: write` override needed to publish releases. The SDL 3.4.22 source archive and AppImageTool 1.9.1 binaries are pinned by SHA-256 and verified before use. Homebrew/MSYS2 package inputs remain rolling dependencies, and the workflow does not yet publish an SBOM or build provenance attestation.

**Remediation checklist**
- [x] Pin every GitHub Action to a full commit SHA.
- [x] Disable persisted checkout credentials in all jobs.
- [x] Default the workflow token to `contents: read`; retain write access only for release/nightly jobs.
- [x] Pin SDL 3.4.22 and AppImageTool 1.9.1 assets with SHA-256 checks.
- [ ] Lock Homebrew and MSYS2 package inputs to reviewed versions or immutable snapshots.
- [ ] Generate an SBOM for every platform package.
- [ ] Publish provenance/attestation bound to the source commit and workflow.
- [ ] Protect release tags and separate release signing credentials from build/test jobs.

### F-09 — VFS copy-up ignores partial I/O failures

**Severity:** Medium (data integrity)  
**Status:** Confirmed in reviewed implementation

`vfs_copy_up()` loops over `fread` and calls `fwrite`, but does not verify each write length, check `ferror(in)`, or make success conditional on successful close of both streams. A disk-full or I/O error can leave a truncated user-layer copy while the operation reports success.

**Recommended remediation**
- Check every read/write result and stream error.
- Write to a temporary file in the same directory, flush/close successfully, then atomically rename into place.
- On failure, remove the temporary file and preserve any previous valid user-layer file.
- Add disk-full, short-write and interrupted-write tests.

## Supply-chain and platform notes

- The macOS package bundles Homebrew-provided `clang` and `ld64.lld` and recursively copies linked libraries. The build records source/license information, but a pinned, verifiable toolchain and reproducible dependency set would improve confidence.
- The workflow downloads an AppImage tool from a moving `continuous` release URL. Pin its version and verify its digest.
- The project ships GCC/binutils or clang/LLD, SDL3, TinyCC, Capstone, LZMA and other third-party code; maintain a generated SBOM and a repeatable dependency inventory.
- Unsigned Git commits/releases are not, by themselves, a vulnerability, but they reduce verifiable provenance. Signed tags and signed release manifests are recommended.

## Review checklist

- [ ] Complete network-call inventory, including SDL and bundled compiler libraries.
- [ ] Reproduce/test VFS symlink escape scenarios on macOS/Linux and reparse points on Windows.
- [ ] Harden or replace JSON parser; add depth/size/Unicode/trailing-data tests.
- [ ] Fuzz PE/Inno/LZMA parsing with sanitizers.
- [ ] Harden VFS copy-up and add fault-injection tests.
- [ ] Add signed update manifest and artifact verification.
- [ ] Add Developer ID signing, Hardened Runtime and notarization for macOS releases.
- [ ] Pin Actions/tools, add SBOM and provenance attestation.
- [ ] Inspect release binaries and run dynamic tests on all supported platforms.

## Evidence and limits

Reviewed sources include:
- `PRIVACY.md`
- `docs/launcher.md`
- `runtime/update.c`
- `runtime/discord.c`
- `runtime/vfs.c`
- `runtime/recomplauncher.c`
- `runtime/inno.c`
- `recomp/json.c`
- `.github/workflows/build.yml`
- `tools/package.sh`
- `tools/clang-bundle.sh`
- `packaging/macos/Info.plist`

This is a static review of source on the reviewed revision. No release binary was executed or disassembled, no network capture was taken, no fuzzing was run, and no build was performed as part of this review. Findings marked as risks require reproduction before being treated as confirmed exploitable vulnerabilities.
