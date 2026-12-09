# Security re-audit — 2026-12-09

## Scope and evidence

This is a second-pass source and workflow review of the ReSettlered4 fork after remediation work merged into dev through PR #10 and subsequent proposals in PRs #11–#15.

- Repository: borowicz/ReSettlered4-pe
- Reviewed dev baseline: 084f9d62fee73f3fcd7a54537684f163aa8f7f39
- Prior upstream baseline recorded by the first review: 513ff52a20412465a9a4c9a75b1f14ae6e5d1855 (v1.0.3)
- Review date: 2026-12-09
- Review type: static source review, targeted PR diff review and GitHub Actions workflow/status inspection.

This is not a penetration test or release certification. No release binary was executed or disassembled, no network capture was taken, and the proposed Windows code and new test targets were not compiled or executed in this authoring environment. GitHub Actions was queried for the current PR head commits; no workflow runs were returned for PRs #11–#15. The Build workflow itself was confirmed active and its definition includes a pull_request trigger, but a configured trigger is not evidence that a job passed.

## Executive status

| Finding | Current disposition | Evidence / next gate |
|---|---|---|
| F-01 Updater authenticity | **Partial** | PR #7 verifies the asset digest from GitHub Release metadata. Independent publisher signature remains open. |
| F-02 Discord Rich Presence | **Source fix merged** | PR #5 makes Rich Presence opt-in/default OFF. Clean-install and disable behavior still need platform verification. |
| F-03 macOS signing | **Open** | Release packaging still uses ad-hoc signing; Developer ID, Hardened Runtime and notarization are not implemented. |
| F-04 Writable VFS confinement | **POSIX fix merged; Windows proposed** | PR #4 is merged. Windows handle-relative implementation/tests are in Draft PR #11; no Windows build or test result exists. |
| F-05 JSON parser | **Parser fix merged; fuzzing proposed** | PR #3 is merged. Draft PR #12 adds a no-write LibFuzzer + ASan/UBSan smoke target; it has not run. |
| F-06 Inno Setup parser/extraction | **Parser hardening merged; path guard proposed; output race open** | PR #10 is merged. Draft PR #15 adds Windows archive-name validation. Actual extraction still writes using path-based SDL APIs. |
| F-07 RecompLauncher filesystem TOCTOU | **Open** | is_link() and later path-based copy/delete/enumeration are separate operations. Handle-relative implementation and adversarial race tests are missing. |
| F-08 CI/release supply chain | **Partial; provenance proposed** | PR #6 pins Actions and selected downloads. Draft PR #13 adds SBOM/checksum/attestation generation. Package-manager inputs remain rolling. |
| F-09 VFS copy-up I/O | **Core fix and tests merged; execution unverified** | PRs #2 and #8. Draft PR #14 adds macOS execution of the security regression suite; no workflow result exists. |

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

Draft PR #11 replaces the Windows writable user-data pathname flow with component-by-component NtCreateFile opens relative to validated directory handles. It rejects reparse points, cross-volume descendants and regular files with multiple hard links; it adds a mandatory NTFS junction fixture and optional symlink fixtures. The branch also changes first-use NtCreateFile lookup to INIT_ONCE and adds a concurrent initialization test. It also makes directory enumeration fall back to the game layer only on a genuine ENOENT, with regression cases proving that a rejected symlink/junction directory does not expose a same-path game listing.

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
**Status:** Parser hardening merged; fuzzing proposed.

PR #3 adds a length-aware parser, caps input/document size, decoded strings, node count and nesting depth; validates JSON grammar, UTF-8 and Unicode escapes; rejects malformed surrogate pairs and trailing root data; and adds regression tests.

Draft PR #12 adds a no-I/O LibFuzzer harness for the production json_parse_n() parser and a Linux x86_64 ASan/UBSan smoke run with valid and malformed seeds. The harness frees parsed trees and does not access the filesystem.

**Remaining work**
- Obtain a passing Linux CI smoke run and inspect sanitizer output.
- Run a sustained fuzz campaign rather than treating a 20-second smoke as comprehensive.
- Check in minimized regression cases for every discovered crash, hang or excessive allocation.

### F-06 — Inno Setup parser and extraction output

**Severity:** High attack surface; exploitability not established  
**Status:** Parser hardening merged; Windows path-component guard proposed; extraction filesystem race remains open.

PR #10 adds checked bounds/arithmetic for PE resources and installer structures, caps resource/decompression sizes and counts, validates UTF-16/GOG metadata, and adds a no-write libFuzzer harness with ASan/UBSan, dictionary and synthetic positive/negative corpus.

Draft PR #15 strengthens the Windows archive path-component validator. It rejects DOS device aliases (including COM/LPT superscript 1, 2 and 3), Win32-invalid/control characters, trailing dots/spaces, and preserves rejection of absolute paths, dot segments, colon and oversized paths. It wires deterministic tests into make test and the Windows workflow.

**Remaining filesystem boundary**
- The actual extraction path still assembles a host output pathname and calls SDL_CreateDirectory() and SDL_IOFromFile(..., "wb").
- Lexical rejection of .. and Windows device names does not prevent a concurrent process from replacing the staging root or a child directory between checks and writes.
- The no-write fuzzer deliberately does not exercise extraction output. It does not validate filesystem confinement.

**Remaining work**
- Validate PR #15 on Linux and Windows CI.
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
**Status:** Partial remediation; SBOM/provenance proposed.

PR #6 pins GitHub Actions to full commit SHAs, disables persisted checkout credentials in relevant jobs, restricts default workflow token permissions, and pins/checksums selected downloaded build tools.

Draft PR #13 adds SPDX SBOM generation, SHA256SUMS and GitHub/Sigstore attestations for packages, SBOM and checksums, using full-SHA-pinned actions and granting attestation permissions only to the release job. It also adds a non-publishing workflow_dispatch validation path so the metadata/attestation steps can be tested without creating a GitHub Release.

**Remaining work**
- Run the non-publishing validate_release workflow_dispatch path, verify SBOM/checksum artifacts and attestations, then verify the normal tag-based release path before enabling production publication.
- Pin or lock Homebrew, MSYS2 and apt packages to reviewed versions or immutable snapshots.
- Protect release tags and separate any signing keys from ordinary build/test jobs.
- Track toolchain/dependency updates deliberately; an SBOM is inventory, not proof that dependencies are safe.

### F-09 — VFS copy-up partial I/O failures

**Severity:** Medium  
**Status:** Core fix and tests merged; runtime verification pending.

PR #2 changes copy-up to a checked temporary-file flow and publishes only after successful copy completion. PR #8 adds deterministic failure injection for short writes, read errors, ENOSPC, fsync failure and delayed close failure.

Draft PR #14 adds make test to both macOS architecture jobs. The Linux workflow already runs the regression suite. No current Actions run was returned for the relevant PR heads, so test execution is not confirmed.

**Remaining work**
- Obtain passing Linux and macOS test runs.
- Keep Windows copy-up/reparse handling covered by PR #11's Windows tests and add failure injection where possible.
- Verify preservation of an existing override on every injected failure.

## Current remediation PRs

All PRs below are open Drafts; none is considered validated or merged as part of this re-audit.

| PR | Scope | Validation state |
|---|---|---|
| [#11 Windows VFS handle-relative confinement](https://github.com/borowicz/ReSettlered4-pe/pull/11) | Windows no-reparse user-data VFS and regression tests | No Windows workflow run; uncompiled here |
| [#12 JSON LibFuzzer + ASan/UBSan](https://github.com/borowicz/ReSettlered4-pe/pull/12) | Parser fuzz harness and Linux smoke target | No workflow run |
| [#13 SBOM + release provenance](https://github.com/borowicz/ReSettlered4-pe/pull/13) | SPDX inventory, checksums and Sigstore attestations | No release workflow run |
| [#14 macOS security regression tests](https://github.com/borowicz/ReSettlered4-pe/pull/14) | Execute make test on macOS ARM64 and Intel | No workflow run |
| [#15 Windows Inno archive path validation](https://github.com/borowicz/ReSettlered4-pe/pull/15) | Reserved path/device-name rejection and deterministic tests | No Linux/Windows workflow run |

The Build workflow was observed as active and defines a pull_request trigger. Nevertheless, the GitHub Actions query returned zero workflow runs for the PR head commits checked on 2026-12-09. Until the workflow is started and reports results, the test status remains **not run**, not PASS and not FAIL.

## Prioritized closure plan

1. **Run and fix CI first.** Obtain Windows VFS tests/build, Linux/macOS make test, JSON and Inno fuzz smoke, and macOS architecture test results. Resolve every compile/test failure before merging the respective PR.
2. **Close filesystem race boundaries.** Implement handle-relative RecompLauncher copy/delete/lock operations and handle-relative Inno extraction; add deterministic race and recovery tests. These are the most important unresolved filesystem issues.
3. **Authenticate updates independently.** Add a signed Ed25519 manifest and application-side verification; protect signing keys outside normal CI.
4. **Complete Apple distribution trust.** Implement Developer ID, Hardened Runtime and notarization using project-controlled Apple credentials.
5. **Lock build inputs and run sustained fuzzing.** Make Homebrew/MSYS2/apt dependencies reproducible; keep longer fuzz campaigns and minimized regressions in the security maintenance process.

## Conclusion

The original work produced meaningful source-level remediations, but it did not close every finding. The POSIX VFS path and copy-up logic, JSON parser bounds/Unicode validation, Inno parser bounds hardening, Rich Presence default and selected supply-chain controls are implemented in merged PRs. Windows VFS, JSON fuzzing, release attestations, macOS regression execution and Windows archive-path validation now have dedicated Draft PRs. They must not be treated as completed until their respective CI or platform validation succeeds.

F-01 publisher authenticity, F-03 macOS Developer ID/notarization, F-06 handle-relative installer extraction and F-07 RecompLauncher TOCTOU remain open.
