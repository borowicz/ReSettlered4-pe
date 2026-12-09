# Security and privacy review

## Remediation progress

- **F-01 (updater integrity):** SHA-256 verification against GitHub release asset metadata merged in PR #7; an independently signed manifest remains open.
- **F-02 (Discord Rich Presence):** default OFF with explicit opt-in merged in PR #5.
- **F-03 (macOS code signing):** Developer ID signing and notarization remain open.
- **F-04 (VFS confinement):** POSIX user-data operations merged in PR #4; Windows handle-relative remediation design is recorded in PR #9, with implementation and Windows tests still open.
- **F-05 (JSON parser):** bounded parsing and Unicode/grammar validation merged in PR #3; fuzzing remains recommended.
- **F-06 (Inno Setup parser):** parser bounds hardening and a no-write ASan/UBSan libFuzzer harness merged in PR #10; Draft PR #15 adds deterministic Windows archive-path validation. No successful CI run, extraction filesystem race validation or sustained fuzz campaign is verified.
- **F-07 (RecompLauncher filesystem operations):** path-based TOCTOU review and adversarial tests remain open.
- **F-08 (CI supply chain):** Action pinning, token least privilege and build-tool hashes merged in PR #6; package-manager locking and provenance remain open.
- **F-09 (VFS copy-up I/O):** checked temporary-file copy-up merged in PR #2.

**Review date:** 2026-12-09  
**Reviewed upstream revision:** `513ff52a20412465a9a4c9a75b1f14ae6e5d1855` (v1.0.3)  
**Method:** static source and workflow review, followed by scoped remediation PRs. No full packaged application build, complete integration test run, fuzzing campaign or release-binary analysis has been completed.

This document is a working audit. Findings are not security advisories and should not be treated as proof of exploitability until reproduced with tests.

## Executive summary

The project has a privacy-minimal design: no first-party analytics or automatic crash upload were identified in the reviewed implementation. Network traffic includes GitHub update checks/downloads and optional local Discord IPC. Discord Rich Presence is now opt-in (PR #5).

The highest-priority remaining concerns are:

1. The updater now checks an asset SHA-256 from GitHub release metadata (PR #7), but there is still no independently signed release manifest or publisher signature.
2. POSIX writable VFS operations now use directory-relative no-follow access (PR #4); the Windows reparse-point/junction path remains open.
3. The JSON parser has strict bounds and validation (PR #3), with additional fuzz coverage proposed in PR #12. Inno parser bounds hardening and no-write fuzz harness merged in PR #10; PR #15 adds Windows reserved-name/path-component validation, but CI execution, extraction output confinement and sustained fuzzing remain pending.
4. macOS packages remain ad-hoc signed rather than Developer ID signed and notarized.
5. CI action refs and selected downloaded tool inputs are pinned/verified (PR #6); rolling Homebrew/MSYS2 inputs, SBOM and provenance remain open.

## Privacy and network inventory

| Surface | Observed behavior | Assessment |
|---|---|---|
| First-party analytics | None declared in `PRIVACY.md`; none identified in reviewed paths | No analytics identified |
| Crash reporting | Local log files; user chooses whether to attach them to a report | User-initiated diagnostics |
| Update check | GitHub API over HTTPS; User-Agent is `ReSettlered4` | Operational request; GitHub sees IP and User-Agent |
| Update download | GitHub release asset over HTTPS after user selects Update | User-initiated download |
| Discord Rich Presence | Local IPC to Discord; activity includes game state, optional map filename and elapsed time | Explicit opt-in; default OFF since PR #5 |
| RecompLauncher data | Local managed data directory; game copy, cache, saves, config and logs | Local storage; backup/sync/reporting behavior needs separate feature-level review |

### Privacy recommendations

- [x] Make Discord Rich Presence OFF for fresh installations; retain an explicit opt-in and explain that Discord may publish activity according to account settings (PR #5).
- Keep diagnostic upload user-initiated. Before attaching logs, redact absolute paths, usernames, home-directory names and other environment details.
- Document the exact endpoints, triggers and fields sent by update requests.
- Verify that no shipped dependency silently adds crash reporting, analytics or network calls.

## Findings

### F-01 — Update artifact authenticity is not independently verified

**Severity:** High  
**Status:** Partially remediated in PR #7; independently signed publisher metadata remains open.

`runtime/update.c` (merged in PR #7) requires exactly one platform-matching release asset, validates its HTTPS URL, numeric size and GitHub `digest` field, then streams the downloaded file through SHA-256 before installation. It rejects missing/malformed digests, duplicate platform assets, size mismatches and byte-level digest mismatches. The shared `common/sha256.c` implementation now exposes incremental and file-hashing APIs with known-vector regression tests.

The digest is still obtained from the same GitHub release API as the asset. This detects download corruption, asset mix-ups and metadata/asset inconsistencies, but it does **not** independently authenticate the publisher if the upstream repository, release account or API metadata is compromised. HTTPS protects the transport; it is not a publisher signature.

**Recommended remediation**
- Publish a manifest with artifact name, platform, version, SHA-256, source commit and build provenance.
- Sign the manifest using Ed25519; keep the private key outside ordinary build jobs.
- Embed the trusted public key in the application.
- Verify the manifest signature and artifact digest before launching an installer, mounting a DMG or extracting an archive.
- Reject missing, malformed, duplicate or unexpected manifest entries.
- Add negative tests for altered bytes, wrong platform, wrong version, wrong commit, stale manifest and invalid signature.

### F-02 — Discord Rich Presence shares activity with Discord

**Severity:** Medium (privacy)  
**Status:** Remediated for fresh installs in PR #5; explicit opt-in remains.

The activity can contain the game mode, map filename and elapsed time. The application sends it through local IPC to Discord, which may display activity on the user's profile. New installations now default to OFF in both runtime initialization and the launcher. An explicit `settings.ini` value or `--set` override still takes precedence, and users can enable the feature from Settings.

**Remaining verification**
- Confirm the OFF default on clean installs on all supported platforms.
- Confirm disabling clears existing activity and prevents reconnect attempts.
- Keep the setting label and privacy documentation clear about the fields shared with Discord.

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

**Severity:** High (filesystem boundary)  
**Status:** POSIX user-data operations remediated in PR #4; Windows reparse points/junctions remain open. The handle-relative Win32/NT design and its validation requirements are documented in docs/security-windows-vfs.md; no Windows code fix is claimed.

On POSIX, the VFS now resolves writable user-data paths from a pinned root directory descriptor. Intermediate components are opened with `openat(..., O_NOFOLLOW)`; leaf metadata uses `fstatat(..., AT_SYMLINK_NOFOLLOW)`; file reads/writes, metadata, copy-up, mkdir, delete and user-layer enumeration use descriptor-relative operations. It rejects symlink components, case-folding ambiguities, hard-linked regular files and cross-device subdirectories. Win32 guest file handles store canonical guest paths and reopen through the VFS instead of retaining arbitrary host paths.

Regression cases were added for symlinked parents/leaves, hard links, normal nested writes, copy-up, enumeration and no-user-directory behavior. The tests are source-level coverage only; this repository has not reported an Actions run or verified CI result for the remediation.

The `_WIN32` VFS fallback remains path-based. This PR does **not** close the Windows reparse-point/junction risk. The installed read-only game layer also retains path-based lookup.

**Remaining remediation**
- Replace Windows pathname-based traversal with handle-relative operations rooted at an opened directory, rejecting reparse points at each component.
- Add Windows tests for junctions, symbolic links, reparse tags and concurrent replacement races.
- Run the POSIX regression suite on Linux and macOS with sanitizers where supported.
- Verify that reads, writes, copy-up, delete and directory enumeration cannot escape configured roots.

### F-05 — Custom JSON parser has incomplete input validation

**Severity:** Medium (robustness / parser attack surface)  
**Status:** Parser hardening merged in PR #3; fuzzing remains open.

`recomp/json.c` now has a length-aware `json_parse_n()` entry point. Production call sites pass actual buffer lengths. Parsing enforces an 8 MiB input cap, 1 MiB decoded-string cap, 100,000-value limit and 64-level nesting limit. It validates complete JSON number/literal grammar, rejects trailing root data, validates raw UTF-8 and Unicode escapes, combines UTF-16 surrogate pairs, and rejects malformed or unpaired surrogates. Object/array storage grows geometrically.

Regression tests cover valid values, malformed escapes and numbers, invalid UTF-8, trailing data and resource limits. The tests are present in `make test`, but no CI run or full project build has been verified. U+0000 is rejected because the existing public `Json` string representation is NUL-terminated.

**Remaining remediation**
- Run the parser suite under ASan/UBSan.
- Add a sustained fuzzing campaign with a checked-in regression corpus.
- Revisit embedded U+0000 support only if the `Json` string representation gains explicit lengths.

### F-06 — Inno Setup parser is a large untrusted-input attack surface

**Severity:** High (attack surface; exploitability not established)  
**Status:** Parser bounds hardening and no-write ASan/UBSan harness merged in PR #10. Draft PR #15 adds Windows-specific rejection of DOS device aliases, trailing dots/spaces, reserved characters and control characters with deterministic tests. No CI run is verified. Extraction still uses path-based `SDL_CreateDirectory` and `SDL_IOFromFile`; staging-directory replacement remains a separate race risk tracked with F-07.

`runtime/inno.c` parses PE resources, Inno Setup headers, LZMA blocks, chunk tables, GOG script-call strings, data entries and archive paths. PR #10 adds the following source-level protections:

- Every `read_at()` checks the open input size with overflow-safe `offset <= size` and `length <= size - offset` validation, and rejects offsets that cannot be represented by SDL's signed seek type.
- PE optional-header, section-table and Resource Data Directory ranges are checked using remaining-buffer arithmetic. RVA-to-raw-offset mapping rejects virtual-only tails, checks raw-section coverage and addition overflow; nested resource entries and the final data-entry record must remain within the declared resource directory size.
- Header block compression flags, stored sizes and CRCs are validated. LZMA dictionary allocation, per-block output, combined header output and total expanded game bytes are capped. Stalled/truncated streams and trailing bytes after the completed LZMA stream are rejected.
- UTF-16 strings reject odd byte lengths, embedded NUL, unpaired surrogates and oversized fields. GOG script arguments reject truncation; decimal sizes and MD5 fields require strict syntax. File-entry counts, game-file counts and output path lengths are bounded. `safe_path()` blocks absolute paths, dot segments, colon and oversized paths; Draft PR #15 adds deterministic Windows rejection for DOS device aliases, reserved/control characters and trailing dots/spaces.
- The parser's fuzz-only entry point uses `SDL_IOFromConstMem`, parses PE/resources/headers/GOG records, inflates selected data parts and verifies both per-part and whole-file MD5 without writing extracted files. This keeps fuzz inputs isolated from the host filesystem.

The new `make inno-fuzz-smoke` target builds with Clang libFuzzer, AddressSanitizer and UndefinedBehaviorSanitizer. It uses lower per-input allocation limits and a checked-in dictionary. The generated corpus contains malformed PE seeds, an empty Inno structure, and synthetic single-file GOG installers with both plain and LZMA-compressed setup headers, a valid zlib data part and matching part/file MD5. The Linux x86_64 workflow is configured to run a 20-second smoke session after SDL setup.

**Validation boundary:** the harness, dictionary and corpus are committed in the PR branch, but this environment could not build SDL-dependent code or execute the fuzzer. GitHub Actions has not yet supplied a result. The harness deliberately does not call `write_file()`. Draft PR #15 tests lexical archive path validation, but actual extraction still uses path-based `SDL_CreateDirectory` and `SDL_IOFromFile`; a concurrent replacement of the staging root or a child directory is not prevented by the parser's lexical checks and remains open under F-07. The synthetic positive seed is not a substitute for testing a real supported GOG installer.

**Remaining remediation**
- Obtain a successful Linux CI smoke run and inspect ASan/UBSan output.
- Obtain a successful Linux and Windows run of the deterministic path test introduced in Draft PR #15.
- Replace path-based extraction writes with handle-relative, no-follow directory traversal rooted at a validated staging handle; add symlink/junction replacement and partial-write tests.
- Run a longer fuzz campaign against a locally supplied, known-good GOG installer corpus without committing proprietary installer binaries.
- Add every discovered crash or hang as a minimized regression seed.
- Exercise extraction output separately with an isolated staging directory and adversarial filesystem fixtures.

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
**Status:** Core fix merged in PR #2; POSIX fault-injection coverage added in PR #8, execution pending.

`vfs_copy_up()` now writes to an exclusively created temporary file beside the destination, checks every read/write and stream error, checks flush/close results, and publishes only after a complete copy. Failed copies remove the temporary file and do not truncate an existing user-layer file. A later descriptor-relative POSIX implementation uses `openat`/no-follow operations and no-replace publication.

Regression cases cover binary copy, preservation of an existing override, missing source behavior and failed-copy cleanup. PR #8 adds a separate POSIX harness that injects short writes, `ENOSPC`, read errors, `fsync` failure and delayed output `close` failure. The harness is wired into `make test`; it has not been executed in this environment, and the repository still exposes no CI run.

**Remaining remediation**
- Run the new fault-injection target on Linux and macOS and capture the results.
- Keep Windows copy-up/reparse-point handling as a separate platform-specific remediation.

## Supply-chain and platform notes

- The macOS package bundles Homebrew-provided `clang` and `ld64.lld` and recursively copies linked libraries. The build records source/license information, but a pinned, verifiable toolchain and reproducible dependency set would improve confidence.
- The workflow now pins AppImageTool 1.9.1 and verifies platform-specific SHA-256 digests (PR #6).
- The project ships GCC/binutils or clang/LLD, SDL3, TinyCC, Capstone, LZMA and other third-party code; maintain a generated SBOM and a repeatable dependency inventory.
- Unsigned Git commits/releases are not, by themselves, a vulnerability, but they reduce verifiable provenance. Signed tags and signed release manifests are recommended.

## Review checklist

- [ ] Complete network-call inventory, including SDL and bundled compiler libraries.
- [x] Add POSIX VFS symlink/hardlink regression cases and descriptor-relative confinement (PR #4).
- [ ] Run POSIX VFS tests on Linux/macOS; implement and test Windows reparse-point/junction confinement.
- [x] Harden JSON grammar, bounds and Unicode validation; add parser regression tests (PR #3).
- [x] Add a no-write ASan/UBSan libFuzzer harness, format dictionary and positive/negative structural corpus for Inno parsing (PR #10; execution pending).
- [x] Add Windows archive path-component validation and deterministic regression tests (Draft PR #15; execution pending).
- [ ] Obtain a successful fuzz smoke run, then run a sustained campaign with a known-good GOG installer corpus and retain minimized regressions.
- [x] Add checked, temporary-file VFS copy-up and regression cases (PR #2).
- [x] Add deterministic short-write, disk-full, read, fsync and close-failure injection for POSIX copy-up (PR #8; execution pending).
- [x] Compare downloaded update SHA-256 with GitHub release asset digest before install (PR #7).
- [ ] Publish and verify an independently signed update manifest (Ed25519).
- [ ] Add Developer ID signing, Hardened Runtime and notarization for macOS releases.
- [x] Pin GitHub Actions, SDL and AppImageTool; restrict workflow token permissions (PR #6).
- [ ] Lock Homebrew/MSYS2 inputs; add SBOM and provenance attestation.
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

This is a source review with scoped remediation branches. No release binary was executed or disassembled and no network capture was taken. The Inno parser fuzz harness and corpus are present in PR #10, but no completed fuzz run, full project build or packaged-binary test is verified at the time of this update. Findings marked as risks require reproduction before being treated as confirmed exploitable vulnerabilities.
