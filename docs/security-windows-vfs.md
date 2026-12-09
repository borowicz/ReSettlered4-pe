# Windows VFS reparse-point confinement

## Scope and current gap

The POSIX user-data VFS resolves each path component relative to a pinned directory descriptor and rejects symlinks. Before PR #11, the _WIN32 implementation constructed host path strings and used CRT/path-based operations such as _open, stat, mkdir, remove, fopen and rename. A junction, symbolic link or other reparse point inside the writable user-data tree could redirect those operations outside the configured tree. PR #11 replaces that user-data path with handle-relative traversal; Windows CI validation remains pending.

This page documents the Windows implementation proposed in PR #11 and its acceptance criteria. The changes are not considered validated until the Windows-specific test target passes in GitHub Actions and the supported Windows build succeeds.

## Required security model

- The opened user-data root directory handle is the trust anchor for each VFS operation.
- Resolve guest paths lexically with guest_rel() before touching the host filesystem.
- Walk one component at a time. Never reopen an inspected ancestor using a reconstructed absolute path.
- Open each child relative to the already-open parent directory handle. Keep the parent handle alive until the child handle has been checked.
- Open a reparse point itself rather than transparently traversing it; inspect the returned handle and reject any object carrying FILE_ATTRIBUTE_REPARSE_POINT.
- Reject non-directory intermediate components, cross-volume descendants and regular files whose link count is not exactly one.
- Perform reads, writes, metadata, deletion, directory creation, enumeration and copy-up from validated handles, not reconstructed user-data paths.
- Fail closed when handle-relative operations or the required metadata query are unavailable. Do not silently fall back to the current path-based implementation.

The root path comes from host configuration through opt.user_dir, not from a guest path. Its initial acquisition is a separate trust boundary: open the final root component with FILE_OPEN_REPARSE_POINT and reject a reparse-point root. The parent path used to acquire this host-configured root is trusted configuration; component-by-component confinement starts once the root handle exists. Do not claim that the initial absolute path is protected against redirects in its earlier components.

## Win32 / NT implementation strategy

### Root and child handles

1. Convert the host-provided opt.user_dir UTF-8 path to UTF-16.
2. Open the configured root with NtCreateFile using a fully qualified NT path, a null RootDirectory, and FILE_OPEN_REPARSE_POINT. Do not combine FILE_OPEN_REPARSE_POINT with FILE_DIRECTORY_FILE; validate the returned handle with GetFileInformationByHandleEx(FileAttributeTagInfo) and reject a root that is not a directory or has FILE_ATTRIBUTE_REPARSE_POINT. This also supplies a directory handle from NtCreateFile, matching the documented RootDirectory prerequisite for subsequent relative opens. The final root component is protected; the host-configured parent path remains a trusted input boundary.
3. Resolve each guest child name as a single component relative to the current directory handle through NtCreateFile, with OBJECT_ATTRIBUTES.RootDirectory set to that handle.
4. For existing children, use FILE_OPEN_REPARSE_POINT so the final component is opened as the reparse-point object itself. Query the returned handle with GetFileInformationByHandleEx(FileAttributeTagInfo) and reject FILE_ATTRIBUTE_REPARSE_POINT. Also verify the expected object type.
5. Keep the root volume identity and reject descendants on another volume. For regular files, also require a link count of one to prevent an outside hard-link alias from being accessed through the user tree.
6. Retain the parent handle for the duration of all child operations. Do not convert a validated child back into a path and reopen it.

Microsoft documents that a non-null OBJECT_ATTRIBUTES.RootDirectory makes ObjectName relative to that directory handle, and that the handle is expected to come from a preceding NtCreateFile call. FILE_OPEN_REPARSE_POINT bypasses normal reparse processing for the final file object. GetFileInformationByHandleEx supports FileAttributeTagInfo as a handle-based metadata query.

References:
- https://learn.microsoft.com/en-us/windows/win32/api/winternl/nf-winternl-ntcreatefile
- https://learn.microsoft.com/en-us/windows/win32/api/ntdef/ns-ntdef-_object_attributes
- https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilew
- https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-getfileinformationbyhandleex

### OBJ_DONT_REPARSE is defense in depth, not the sole control

The general OBJECT_ATTRIBUTES documentation describes OBJ_DONT_REPARSE as failing name parsing when a reparse point is encountered. The Win32 NtCreateFile page describes its Attributes parameter more narrowly (zero or OBJ_CASE_INSENSITIVE). Therefore, do not rely solely on OBJ_DONT_REPARSE without testing the exact Windows SDK declarations and supported Windows versions used by this project.

The primary invariant remains component-by-component handle-relative resolution, FILE_OPEN_REPARSE_POINT for existing leaves, and an attribute/tag check on every returned handle. Add OBJ_DONT_REPARSE only as defense in depth after the supported runtime behavior is demonstrated by Windows tests.

### Mapping to the existing VFS interface

Keep the public API in runtime/rt.h unchanged.

- vfs_open(): securely open a user-layer file and convert the validated native handle to a CRT descriptor using _open_osfhandle, preserving the existing descriptor ownership convention. A rejected reparse point must not fall through to the game layer.
- vfs_info(): obtain type, size and timestamps from the validated handle. Fall back to the read-only game layer only for a genuine user-layer ENOENT.
- vfs_mkdir(): create a single new directory relative to its validated parent, using exclusive creation; verify the returned handle is a directory and not a reparse point.
- vfs_delete(): open and validate the leaf with delete access, then request deletion by handle. Do not call remove() on a reconstructed path.
- vfs_copy_up(): read the trusted game-layer source, create a unique temporary sibling relative to the user parent handle, check every read/write/flush/close result, then publish by handle-relative rename without replacement. On failure, delete the temporary object by handle.
- vfs_find(): enumerate a validated directory handle with GetFileInformationByHandleEx directory-information classes. Skip reparse points and validate entries before exposing their names. Do not call opendir() on a reconstructed user path.

The immutable game directory can remain path-based only as a separate, explicit host-trust boundary. No guest-controlled write may be routed to it.

## Implementation status (PR #11)

The proposed Windows implementation resolves NtCreateFile through a thread-safe Windows INIT_ONCE callback before use, avoiding a first-call data race when guest threads enter the VFS concurrently. The standalone regression target starts concurrent initializers before filesystem operations. It replaces the _WIN32 path-based user-data operations with NtCreateFile opens relative to validated directory handles. It rejects reparse points, cross-volume descendants, non-regular file leaves and files with multiple hard links. Reads and metadata fall back to the immutable game layer only on a genuine ENOENT; a rejected reparse point does not trigger a fallback.

Guest path strings use the runtime's emulated ANSI code page 1252, not UTF-8: the emulated GetACP returns 1252 and the current MultiByteToWideChar implementation maps each input byte directly to the same Unicode code point. The Windows VFS therefore converts guest path bytes one-to-one to UTF-16 and returns representable directory-entry names in the same byte encoding. The host-configured opt.user_dir path remains UTF-8 and is converted separately. Names containing Unicode characters outside the guest's one-byte path repertoire are omitted from user-layer enumeration rather than returned as invalid guest paths.

A process-lifetime directory-handle cache retains the configured root and every opened descendant directory. Those handles are opened with FILE_SHARE_READ only, without FILE_SHARE_WRITE or FILE_SHARE_DELETE. This prevents another process from changing a cached directory into a reparse point or renaming it while the VFS continues to use its file descriptors. The cache is bounded at 1,024 directory handles; when full, new directory paths fail closed with EMFILE. Handles are released automatically by process termination. The test-only shutdown entry point is compiled only with S4R_VFS_TESTING.

The Windows-only target make test-windows-vfs covers:
- A reparse point at the configured root.
- A file symbolic link and a directory symbolic link (explicitly reported as SKIP when Windows policy does not allow creating them).
- NTFS junction traversal, which is mandatory and is not skipped.
- Hard links to files outside the user-data root.
- Normal nested writes, copy-up, delete and directory enumeration, including a non-ASCII code-page 1252 filename.
- Attempts to set a junction on or rename a cached directory, followed by a successful move after the test cache is shut down.

The Windows Actions job runs this target before its normal build. This branch has not been compiled or executed on Windows in the current authoring environment. PR #11 must remain unvalidated until Actions reports a passing Windows test and build result; static source review is not a substitute.

## Windows regression matrix

Add a standalone Windows-only test target and run it in the existing Windows GitHub Actions job. It must not require a game installation or SDL runtime.

| Fixture | Read / metadata | Write / create | Delete / copy-up / list |
|---|---|---|---|
| Normal nested directory and file | Succeeds | Succeeds | Succeeds |
| File symbolic link to an outside file | Rejected; outside bytes unchanged | Rejected; outside bytes unchanged | Delete and copy-up rejected; no outside mutation |
| Directory symbolic link as parent | Rejected; no fallback through the link | Create and mkdir rejected | No outside entry created or removed |
| NTFS junction as parent | Rejected | Rejected | Enumeration does not expose outside names |
| Hard link to an outside file | Reject when link count is greater than one | Reject before truncation | Reject delete and copy-up |
| Reparse point at the configured root itself | Root open fails closed | No write | No enumeration |
| Concurrent replacement of an inspected child | Operation remains anchored to open handles | No escape | No escape |
| Cross-volume mount point or reparse descendant | Rejected | Rejected | Rejected |

Where symbolic-link creation is unavailable due to runner policy, the test should report a clearly marked skip for that fixture; it must not skip the junction test. After every rejected operation, assert that the outside target content and relevant directory-entry counts remain unchanged.

## Acceptance criteria

- The _WIN32 VFS path no longer uses pathname-based operations for writable user data.
- No security decision depends on GetFileAttributesW(path) followed by a second pathname operation.
- Every successful child open is relative to an already validated directory handle.
- Tests cover file symlinks, directory symlinks, junctions, hard links, root reparse points, normal writes, copy-up, delete and enumeration, plus attempts to turn a cached directory into a reparse point or rename it.
- Copy-up failure injection and concurrent child-replacement stress remain open validation work.
- The Windows test target and normal Windows build both pass in CI. Static review or compile-only evidence is not sufficient to mark F-04 remediated.
- No production fallback to the legacy path implementation remains when a secure open fails.
