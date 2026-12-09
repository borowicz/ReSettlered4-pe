# Security re-audit — 2026-12-09

## Scope and evidence

This is a second-pass source and workflow review of the ReSettlered4 fork after remediation work merged into `dev` through PR #15.

- Repository: borowicz/ReSettlered4-pe
- Reviewed dev baseline: db5e54fc7b2daf57cfd5752e676b8c735444632d
- Prior upstream baseline recorded by the first review: 513ff52a20412465a9a4c9a75b1f14ae6e5d1855 (v1.0.3)
- Review date: 2026-12-09
- Review type: static source review, targeted PR diff review and GitHub Actions workflow/status inspection.

This is not a penetration test or release certification. No release binary was executed or disassembled, no network capture was taken, and the Windows implementation and new test targets were not compiled or executed in this authoring environment. The repository's `.github/workflows/build.yml` now has `on: {}`: it defines no automatic or manual event triggers. The GitHub Actions API still reports the workflow object as `active`, and the repository's Actions run list returned zero runs at review time. No successful workflow, platform build, sanitizer run or fuzz run is claimed.

## Executive status

| Finding | Current disposition | Evidence / next gate |
|---|---|---|
| F-01 Updater authenticity | **Partial** | PR #7 verifies the asset digest from GitHub Release metadata. Independent publisher signature remains open. |
| F-02 Discord Rich Presence | **Source fix merged** | PR #5 makes Rich Presence opt-in/default OFF. Clean-install and disable behavior still need platform verification. |
| F-03 macOS signing | **Open** | Release packaging still uses ad-hoc signing; Developer ID, Hardened Runtime and notarization are not implemented. |
| F-04 Writable VFS confinement | **POSIX and Windows source fixes merged; validation pending** | PRs #4 and #11 are merged. Windows compile/test and POSIX platform runs have not been performed. |
| F-05 JSON parser | **Parser fix and fuzz harness merged; fuzzing pending** | PRs #3 and #12 are merged. The LibFuzzer + ASan/UBSan target has not been executed. |
| F-06 Inno Setup parser/extraction | **Parser hardening and path guard merged; output race open** | PRs #10 and #15 are merged. Actual extraction still writes using path-based SDL APIs; the staging-root TOCTOU boundary remains open. |
| F-07 RecompLauncher filesystem TOCTOU | **Open** | is_link() and later path-based copy/delete/enumeration are separate operations. Handle-relative implementation and adversarial race tests are missing. |
| F-08 CI/release supply chain | **Partial; SBOM/provenance workflow code merged, not executed** | PRs #6 and #13 are merged. No SBOM or attestation has been generated or verified; package-manager inputs remain rolling. |
| F-09 VFS copy-up I/O | **Core fix and tests merged; execution unverified** | PRs #2, #8 and #14 are merged. `make test` is wired into the macOS workflow, but all workflow triggers are disabled and no platform test result exists. |

## Finding details

### F-01 — Update artifact authenticity

**Severity:** High  
**Status:** Partial remediation.

PR #7 makes the updater require a single matching release asset and verifies its streamed SHA-256 against the digest returned by GitHub Release metadata. This detects corrupted or mismatched bytes and prevents installing an asset whose bytes do not match the advertised digest.

The digest and asset are still obtained from the same GitHub release control plane. If the repository owner/release account or release metadata is compromised, an attacker able to replace both can supply a matching malicious artifact and digest. HTTPS does not independently authenticate the publisher.

**Remaining work**
- Publish a release manifest binding artifact name, platform, version, SHA-256, source commit and provenance.
- Sign the manifest with Ed25519 using a key unavailable to ordinary build jobs.
- Embed the trusted public key in the application and verify the signature before install/extract.
- Add negative tests for altered bytes, wrong platform/version/commit, stale manifest and invalid signature.
- Protect release tags and document key rotation/revocation.

### F-02 — Discord Rich Presence privacy

**Severity:** Medium  
**Status:** Source-level remediation merged in PR #5.

Fresh installations default to OFF; users must explicitly opt in. When enabled, activity can include game state, map filename and elapsed time and is sent through local Discord IPC.

**Remaining verification**
- Confirm clean-install default OFF on Windows, Linux and macOS.
- Confirm disabling clears an existing activity and prevents reconnect/republication.
- Keep the setting and privacy documentation explicit about the data Discord receives.

### F-03 — macOS code signing and notarization

**Severity:** Medium  
**Status:** Open.

The packaging scripts still ad-hoc sign the macOS application and bundled code. An ad-hoc signature does not establish a Developer ID publisher identity or notarization status. The README's Gatekeeper bypass instruction is not an equivalent security control.

**Remaining work**
- Sign release bundles with Developer ID Application and Hardened Runtime.
- Add only required entitlements.
- Notarize DMG/ZIP and staple tickets where applicable.
- Verify nested signatures, Gatekeeper assessment and notarization in CI.
- Keep local development/ad-hoc builds separate from release artifacts.

This requires the project's Apple Developer signing identity and notarization credentials; no such credentials were available to this review.

### F-04 — Writable VFS path confinement

**Severity:** High  
**Status:** POSIX implementation merged; Windows implementation proposed but unvalidated.

PR #4 moves POSIX user-data operations to descriptor-relative traversal with no-follow semantics. PR #8 adds deterministic copy-up fault-injection cases.

PR #11 replaces the Windows writable user-data pathname flow with component-by-component NtCreateFile opens relative to validated directory handles. It rejects reparse points, cross-volume descendants and regular files with multiple hard links; it adds a mandatory NTFS junction fixture and optional symlink fixtures. The branch also changes first-use NtCreateFile lookup to INIT_ONCE and adds a concurrent initialization test. It also makes directory enumeration fall back to the game layer only on a genuine ENOENT, with regression cases proving that a rejected symlink/junction directory does not expose a same-path game listing.

Important boundaries:
- The configured Windows user-data root's parent path remains a trusted host-configuration boundary; the final configured root component is checked for reparse status.
- The process-lifetime directory cache is bounded at 1,024 entries and fails closed at capacity. This is a deliberate security/availability trade-off that needs real application validation.
- Windows symbolic-link test fixtures may report an explicit SKIP if runner policy forbids creation; the NTFS junction test must pass and must not be skipped.
- The proposed code and test target have not been compiled or run on Windows. Static review is not sufficient to close F-04.

**Acceptance gate**
- Run the Windows reparse test and the normal Windows build successfully.
- Run POSIX VFS regressions on Linux and macOS.
- Add Windows concurrent child-replacement stress and copy-up failure injection.
- Verify normal game behavior with a populated user directory and enough nested paths to exercise the directory cache.

### F-05 — JSON parser robustness

**Severity:** Medium  
**Status:** Parser hardening and fuzz harness merged; execution and sustained fuzzing pending.

PR #3 adds a length-aware parser, caps input/document size, decoded strings, node count and nesting depth; validates JSON grammar, UTF-8 and Unicode escapes; rejects malformed surrogate pairs and trailing root data; and adds regression tests.

PR #12 adds a no-I/O LibFuzzer harness for the production json_parse_n() parser and a Linux x86_64 ASan/UBSan smoke run with valid and malformed seeds. The harness frees parsed trees and does not access the filesystem.

**Remaining work**
- Run `make json-fuzz-smoke` locally with Clang + ASan/UBSan and inspect sanitizer output.
- Run a sustained fuzz campaign rather than treating a 20-second smoke as comprehensive.
- Check in minimized regression cases for every discovered crash, hang or excessive allocation.

### F-06 — Inno Setup parser and extraction output

**Severity:** High attack surface; exploitability not established  
**Status:** Parser hardening and Windows path-component guard merged; extraction filesystem race remains open.

PR #10 adds checked bounds/arithmetic for PE resources and installer structures, caps resource/decompression sizes and counts, validates UTF-16/GOG metadata, and adds a no-write libFuzzer harness with ASan/UBSan, dictionary and synthetic positive/negative corpus.

PR #15 strengthens the Windows archive path-component validator. It rejects DOS device aliases (including COM/LPT superscript 1, 2 and 3), Win32-invalid/control characters, trailing dots/spaces, and preserves rejection of absolute paths, dot segments, colon and oversized paths. It wires deterministic tests into make test and the Windows workflow.

**Remaining filesystem boundary**
- The actual extraction path still assembles a host output pathname and calls SDL_CreateDirectory() and SDL_IOFromFile(..., "wb").
- Lexical rejection of .. and Windows device names does not prevent a concurrent process from replacing the staging root or a child directory between checks and writes.
- The no-write fuzzer deliberately does not exercise extraction output. It does not validate filesystem confinement.

**Remaining work**
- Run `make test-inno-paths` locally on Linux and Windows.
- Replace extraction writes with handle-relative, no-follow directory traversal rooted at a validated staging handle on each supported platform.
- Add symlink/junction replacement, partial-write, disk-full and interrupted-extraction tests.
- Run the fuzzer in CI and sustain a longer campaign using a locally supplied known-good installer corpus; do not commit proprietary installer binaries.

### F-07 — RecompLauncher copy, cleanup and setup-lock TOCTOU

**Severity:** Medium  
**Status:** Open; confirmed race window in the reviewed source structure.

In runtime/recomplauncher.c, is_link(path) checks a path and later code independently reopens/enumerates/removes/copies by pathname using SDL operations such as SDL_GetPathInfo, SDL_EnumerateDirectory, SDL_CopyFile and SDL_RemovePath. A concurrent replacement between check and use can invalidate the earlier link check.

The setup lock is also opened by path: POSIX uses open(O_CREAT) without O_NOFOLLOW/post-open regular-file validation; Windows uses CreateFileW without FILE_FLAG_OPEN_REPARSE_POINT. These operations need their own protected-root and object-type checks.

**Required remediation**
- Open and validate the data/cache roots, then keep directory handles open for the operation.
- Implement recursive copy, enumeration, deletion and rename relative to validated directory handles; never check a path and reopen it by name.
- Use no-follow semantics for the lock file and verify it is a regular file before locking.
- Set restrictive permissions on staging/lock directories.
- Test deterministic symlink/junction replacement, hard links, failure rollback and interrupted transitions among game, game.new and game.previous.
- Ensure partial setup cannot be marked complete and failed rollback never deletes the last valid copy.

### F-08 — CI and release supply chain

**Severity:** Medium  
**Status:** Partial remediation; SBOM/provenance workflow steps merged but not executed.

PR #6 pins GitHub Actions to full commit SHAs, disables persisted checkout credentials in relevant jobs, restricts default workflow token permissions, and pins/checksums selected downloaded build tools.

PR #13 adds SPDX SBOM generation, SHA256SUMS and GitHub/Sigstore attestations for packages, SBOM and checksums, using full-SHA-pinned actions and granting attestation permissions only to the release job. No workflow event triggers are configured in this fork, so neither generation nor verification has run.

**Remaining work**
- Execute the release workflow on a supported public-repository plan when Actions are deliberately re-enabled, then verify generated SBOM/checksums/attestations before production publication.
- Pin or lock Homebrew, MSYS2 and apt packages to reviewed versions or immutable snapshots.
- Protect release tags and separate any signing keys from ordinary build/test jobs.
- Track toolchain/dependency updates deliberately; an SBOM is inventory, not proof that dependencies are safe.

### F-09 — VFS copy-up partial I/O failures

**Severity:** Medium  
**Status:** Core fix and tests merged; runtime verification pending.

PR #2 changes copy-up to a checked temporary-file flow and publishes only after successful copy completion. PR #8 adds deterministic failure injection for short writes, read errors, ENOSPC, fsync failure and delayed close failure.

PR #14 adds make test to both macOS architecture jobs. The Linux workflow already runs the regression suite. No current Actions run was returned for the relevant PR heads, so test execution is not confirmed.

**Remaining work**
- Obtain passing Linux and macOS test runs.
- Keep Windows copy-up/reparse handling covered by PR #11's Windows tests and add failure injection where possible.
- Verify preservation of an existing override on every injected failure.

## Integrated remediation PRs

PRs #11–#15 have been merged into `dev` as code, test-target and workflow-definition changes. This table records integration status, not validation:

| PR | Scope | Validation state |
|---|---|---|
| [#11 Windows VFS handle-relative confinement](https://github.com/borowicz/ReSettlered4-pe/pull/11) | Windows no-reparse user-data VFS and regression tests | Merged; Windows build/test still pending |
| [#12 JSON LibFuzzer + ASan/UBSan](https://github.com/borowicz/ReSettlered4-pe/pull/12) | Parser fuzz harness and bounded smoke target | Merged; local fuzz run pending |
| [#13 SBOM + release provenance](https://github.com/borowicz/ReSettlered4-pe/pull/13) | SPDX inventory, checksums and Sigstore attestations | Merged; no SBOM or attestations generated |
| [#14 macOS security regression tests](https://github.com/borowicz/ReSettlered4-pe/pull/14) | Execute `make test` on macOS ARM64 and Intel | Merged; macOS test run pending |
| [#15 Windows Inno archive path validation](https://github.com/borowicz/ReSettlered4-pe/pull/15) | Reserved path/device-name rejection and deterministic tests | Merged; tests pending; extraction TOCTOU remains |

The Build workflow definition has `on: {}` and therefore no configured event triggers. The GitHub Actions workflow object still reports `state=active`; it was not switched to the separate Disabled state in Actions settings. The Actions runs API returned zero workflow runs at review time. No compilation, test, fuzz or provenance result is claimed.

## Prioritized closure plan

1. **Run local validation first.** On Windows run `make test-windows-vfs` (the NTFS junction case must pass) and a normal Windows build; on macOS run `make test` and both supported builds; on Linux run `make test`, `make json-fuzz-smoke` and `make inno-fuzz-smoke`. Capture exact toolchain, commands and results before marking findings validated.
2. **Close filesystem race boundaries.** Implement handle-relative RecompLauncher copy/delete/lock operations and handle-relative Inno extraction; add deterministic race and recovery tests. These remain the most important unresolved filesystem issues.
3. **Authenticate updates independently.** Add a signed Ed25519 manifest and application-side verification; protect signing keys outside normal CI.
4. **Complete Apple distribution trust.** Implement Developer ID, Hardened Runtime and notarization using project-controlled Apple credentials.
5. **Lock build inputs and run sustained fuzzing.** Make Homebrew/MSYS2/apt dependencies reproducible; keep longer fuzz campaigns and minimized regressions in the security maintenance process.

## Conclusion

The original work and PRs #11–#15 now provide merged source-level remediations for POSIX and Windows VFS confinement, JSON fuzz coverage, Inno path-component validation, macOS regression wiring, and release SBOM/provenance generation. These code changes are integrated into `dev`, but test/build/fuzz/attestation execution remains unverified because GitHub Actions has no configured event triggers and no local platform runs were performed during this review. Merging is not equivalent to validation or security certification.

F-01 publisher authenticity, F-03 macOS Developer ID/notarization, F-06 handle-relative installer extraction and F-07 RecompLauncher TOCTOU remain open.
