// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

/**
 * @file fileio.c
 * @brief File handling of the zxc command line tool: path validation, inputs,
 * outputs replaced atomically, attributes carried over, and the cleanup of a
 * partial output on a fatal signal.
 */

#include "cli.h"

/**
 * @brief Resolves an input path given by the user and checks that it names a
 * regular file. The path is not confined to any directory: "../x" is valid.
 *
 * @param[in] path The raw input path from command line.
 * @param[out] resolved_buffer Buffer to store resolved path (needs sufficient size).
 * @param[in] buffer_size Size of the resolved_buffer.
 * @return 0 on success, -1 on error.
 *
 * Security note (CWE-23): paths come from the CLI at the user's own privileges,
 * not from archive content, so traversal is intended (suppressed in .snyk).
 * True only while the format stores no path; an archive mode restoring embedded paths
 * would be a real zip slip risk: re-evaluate the ignore then.
 */
int zxc_validate_input_path(const char* path, char* resolved_buffer, size_t buffer_size) {
#ifdef _WIN32
    if (!_fullpath(resolved_buffer, path, buffer_size)) {
        return -1;
    }
    DWORD attr = GetFileAttributesA(resolved_buffer);
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY)) {
        // Not a valid file or is a directory
        errno = (attr == INVALID_FILE_ATTRIBUTES) ? ENOENT : EISDIR;
        return -1;
    }
    return 0;
#else
    char* const res = realpath(path, NULL);
    if (!res) {
        // realpath failed (e.g. file does not exist)
        return -1;
    }
    struct stat st;
    if (stat(res, &st) != 0) {
        free(res);
        return -1;
    }
    if (!S_ISREG(st.st_mode)) {
        free(res);
        errno = EISDIR;  // Generic error for non-regular file
        return -1;
    }

    const size_t len = strlen(res);
    if (len >= buffer_size) {
        free(res);
        errno = ENAMETOOLONG;
        return -1;
    }

    memcpy(resolved_buffer, res, len + 1);
    free(res);
    return 0;
#endif
}

/**
 * @brief Validates and resolves the output file path.
 *
 * @param[in] path The raw output path.
 * @param[out] resolved_buffer Buffer to store resolved path.
 * @param[in] buffer_size Size of the resolved_buffer.
 * @return 0 on success, -1 on error.
 */
int zxc_validate_output_path(const char* path, char* resolved_buffer, size_t buffer_size) {
#ifdef _WIN32
    if (!_fullpath(resolved_buffer, path, buffer_size)) return -1;
    DWORD attr = GetFileAttributesA(resolved_buffer);
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
        errno = EISDIR;
        return -1;
    }
    return 0;
#else
    // POSIX output path validation
    char* const temp_path = strdup(path);
    if (!temp_path) return -1;

    char* const temp_path2 = strdup(path);
    if (!temp_path2) {
        free(temp_path);
        return -1;
    }

    // Split into dir and base
    char* const dir = dirname(temp_path);  // Note: dirname may modify string or return static
    const char* const base = basename(temp_path2);

    char* const resolved_dir = realpath(dir, NULL);
    if (!resolved_dir) {
        // Parent directory must exist
        free(temp_path);
        free(temp_path2);
        return -1;
    }

    struct stat st;
    if (stat(resolved_dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
        free(resolved_dir);
        free(temp_path);
        free(temp_path2);
        errno = EISDIR;
        return -1;
    }

    // Reconstruct valid path: resolved_dir / base
    // Ensure we don't overflow buffer
    const int written = snprintf(resolved_buffer, buffer_size, "%s/%s", resolved_dir, base);
    free(resolved_dir);
    free(temp_path);
    free(temp_path2);

    if (written < 0 || (size_t)written >= buffer_size) {
        errno = ENAMETOOLONG;
        return -1;
    }
    return 0;
#endif
}

// OS-specific helpers for directory checks
#ifdef _WIN32
int zxc_is_directory(const char* path) {
    DWORD attr = GetFileAttributesA(path);
    return (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY));
}

// A link itself, as the walk sees its children; a trailing separator names the target.
int zxc_is_link(const char* path) {
    const DWORD attr = GetFileAttributesA(path);
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_REPARSE_POINT)) return 0;
    WIN32_FIND_DATAA fd;
    const HANDLE h = FindFirstFileA(path, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    FindClose(h);
    return fd.dwReserved0 == IO_REPARSE_TAG_SYMLINK || fd.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT;
}
#else
int zxc_is_directory(const char* path) {
    struct stat st;
    if (stat(path, &st) == 0) {
        return S_ISDIR(st.st_mode);
    }
    return 0;
}

// A link itself, as the walk sees its children; a trailing slash names the target.
int zxc_is_link(const char* path) {
    struct stat st;
    return lstat(path, &st) == 0 && S_ISLNK(st.st_mode);
}
#endif

/** @brief The part of @p path after its last separator. */
const char* zxc_base_name(const char* path) {
    const char* slash = strrchr(path, '/');
#ifdef _WIN32
    const char* const bslash = strrchr(path, '\\');
    if (bslash && (!slash || bslash > slash)) slash = bslash;
#endif
    return slash ? slash + 1 : path;
}

#ifndef _WIN32
// Search permission is enough to pin a parent: a write-only one stays usable.
#if defined(O_SEARCH)
#define ZXC_O_DIR_SEARCH O_SEARCH
#elif defined(__O_PATH)  // glibc's O_PATH, hidden without _GNU_SOURCE
#define ZXC_O_DIR_SEARCH __O_PATH
#else
#define ZXC_O_DIR_SEARCH O_RDONLY
#endif

static char g_partial_path[sizeof(((zxc_output_t*)0)->tmp)];
static int g_partial_dir = AT_FDCWD;
static volatile sig_atomic_t g_partial_armed = 0;

static void zxc_fatal_signal(const int sig) {
    if (g_partial_armed) unlinkat(g_partial_dir, g_partial_path, 0);
    signal(sig, SIG_DFL);
    raise(sig);
}

// Signals inherited as ignored stay ignored.
void zxc_install_signal_cleanup(void) {
    static const int sigs[] = {SIGHUP, SIGINT, SIGQUIT, SIGTERM, SIGPIPE, SIGXCPU, SIGXFSZ};
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = zxc_fatal_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    for (size_t i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++) {
        struct sigaction old;
        if (sigaction(sigs[i], NULL, &old) == 0 && old.sa_handler != SIG_IGN)
            sigaction(sigs[i], &sa, NULL);
    }
}

// @p name, in @p o's directory, is removed on a fatal signal; NULL disarms.
static void zxc_set_partial_output(const zxc_output_t* o, const char* name) {
    g_partial_armed = 0;
    if (name) {
        snprintf(g_partial_path, sizeof(g_partial_path), "%s", name);
        g_partial_dir = o->dir;
        g_partial_armed = 1;
    }
}

static void zxc_output_close_dir(const zxc_output_t* o) {
    if (o->dir != AT_FDCWD) close(o->dir);
}

static void zxc_output_unlink(const zxc_output_t* o, const char* name) {
    unlinkat(o->dir, name, 0);
}
#else
// An open file cannot be removed on Windows.
void zxc_install_signal_cleanup(void) {}
static void zxc_set_partial_output(const zxc_output_t* o, const char* name) {
    (void)o;
    (void)name;
}
static void zxc_output_close_dir(const zxc_output_t* o) { (void)o; }
static void zxc_output_unlink(const zxc_output_t* o, const char* name) {
    (void)o;
    unlink(name);
}
#endif

static int zxc_output_fail(const zxc_output_t* o, const int err) {
    zxc_output_close_dir(o);
    errno = err;
    return -1;
}

static FILE* zxc_stream_from_fd(const int fd, const char* mode) {
    if (fd == -1) return NULL;
    FILE* const f = fdopen(fd, mode);
    if (!f) {
        const int err = errno;  // close() may clobber it
        close(fd);
        errno = err;
    }
    return f;
}

// O_EXCL: a link planted since is refused, not followed.
static FILE* zxc_open_new(const zxc_output_t* o, const char* name, const int owner_only) {
#ifdef _WIN32
    (void)owner_only;
    const int fd = _open(name, _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY, _S_IREAD | _S_IWRITE);
#else
    const int fd = openat(o->dir, name, O_CREAT | O_EXCL | O_WRONLY,
                          owner_only ? S_IRUSR | S_IWUSR : S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH);
#endif
    FILE* const f = zxc_stream_from_fd(fd, "wb");
    if (!f && fd != -1) {
        const int err = errno;  // unlink may clobber it
        zxc_output_unlink(o, name);
        errno = err;
    }
    return f;
}

static FILE* zxc_open_special(const zxc_output_t* o, const char* name) {
#ifdef _WIN32
    (void)o;
    return fopen(name, "wb");
#else
    // No O_TRUNC: the link may have been swapped since, so recheck the fd
    const int fd = openat(o->dir, name, O_WRONLY);
    struct stat opened;
    if (fd != -1 && (fstat(fd, &opened) != 0 || S_ISREG(opened.st_mode))) {
        close(fd);
        errno = EEXIST;
        return NULL;
    }
    return zxc_stream_from_fd(fd, "wb");
#endif
}

FILE* zxc_open_input(const char* path) {
#ifdef _WIN32
    return fopen(path, "rb");
#else
    // O_NONBLOCK: a FIFO must not hang
    const int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY);
    struct stat opened;
    if (fd != -1 && (fstat(fd, &opened) != 0 || !S_ISREG(opened.st_mode))) {
        close(fd);
        errno = EINVAL;
        return NULL;
    }
    return zxc_stream_from_fd(fd, "rb");
#endif
}

/**
 * @brief Opens the output at @p path, which must outlive @p o.
 *
 * Anything there fails with EEXIST unless @p force replaces it, and only at
 * zxc_output_commit(). A device, FIFO or socket is written as is only if
 * @p named: a derived name may have been planted by whoever can write there.
 *
 * @param named 1 if the user gave @p path, 0 if it is derived from the input.
 * @param owner_only 1 for 0600, 0 for 0644 (ignored on Windows).
 * @return 0, or -1 with errno set.
 */
int zxc_output_open(zxc_output_t* o, const char* path, const int named, const int force,
                    const int owner_only) {
    o->tmp[0] = '\0';
    // Same directory for an atomic rename; short for names at the length limit.
    const int dir_len = (int)(zxc_base_name(path) - path);
#ifdef _WIN32
    o->dir = -1;
    o->name = path;
    const int tmp_dir_len = dir_len;  // opened by path, so tmp carries the directory
    struct _stati64 st = {0};         // MSVC C4701: it cannot tie stat_ok to the call
    const int exists = access(path, F_OK) == 0;
    const int stat_ok = exists && _stati64(path, &st) == 0;
    const int is_dir = stat_ok && (st.st_mode & _S_IFMT) == _S_IFDIR;
    o->special = named && exists && (!stat_ok || (st.st_mode & _S_IFMT) != _S_IFREG);
#else
    // Pinned: a link on the way retargeted later cannot redirect the rename or the cleanup
    o->dir = AT_FDCWD;
    o->name = path + dir_len;
    const int tmp_dir_len = 0;
    if (!*o->name) return zxc_output_fail(o, EISDIR);
    if (dir_len > 0) {
        char parent[sizeof(o->tmp)];
        snprintf(parent, sizeof(parent), "%.*s", dir_len, path);
        o->dir = open(parent, ZXC_O_DIR_SEARCH | O_DIRECTORY);
        if (o->dir == -1) {
            o->dir = AT_FDCWD;
            return -1;
        }
    }
    struct stat st;
    // Not followed: a dangling link exists, and is replaced
    const int exists = fstatat(o->dir, o->name, &st, AT_SYMLINK_NOFOLLOW) == 0;
    const int is_dir = exists && S_ISDIR(st.st_mode);
    o->special = named && exists && fstatat(o->dir, o->name, &st, 0) == 0 && !S_ISREG(st.st_mode);
#endif
    if (exists && !force) return zxc_output_fail(o, EEXIST);
    if (is_dir) return zxc_output_fail(o, EISDIR);  // refused before any work, not at the rename
    if (exists && !o->special) {
        // Next name past what a killed process left under this pid.
        for (unsigned i = 0; i < 100; i++) {
            snprintf(o->tmp, sizeof(o->tmp), "%.*s" ZXC_TEMP_PREFIX "%ld-%u" ZXC_TEMP_SUFFIX,
                     tmp_dir_len, path, (long)getpid(), i);
            o->f = zxc_open_new(o, o->tmp, owner_only);
            if (o->f || errno != EEXIST) break;
        }
    } else {
        o->f = o->special ? zxc_open_special(o, o->name) : zxc_open_new(o, o->name, owner_only);
    }
    if (!o->f) return zxc_output_fail(o, errno);
    if (!o->special) zxc_set_partial_output(o, o->tmp[0] ? o->tmp : o->name);
    return 0;
}

/** @brief Puts the finished output in place; 0, or -1 with errno set. */
int zxc_output_commit(const zxc_output_t* o) {
    // Armed until the rename: a signal then only finds the name gone.
    int rc = 0;
    if (o->tmp[0]) {
#ifdef _WIN32
        if (!MoveFileExA(o->tmp, o->name, MOVEFILE_REPLACE_EXISTING)) {
            errno = EACCES;
            rc = -1;
        }
#else
        rc = renameat(o->dir, o->tmp, o->dir, o->name);
#endif
    }
    if (rc == 0) {  // on failure, zxc_output_discard() still needs the directory
        zxc_set_partial_output(o, NULL);
        zxc_output_close_dir(o);
    }
    return rc;
}

/** @brief Removes what zxc_output_open() created. */
void zxc_output_discard(const zxc_output_t* o) {
    if (!o->special) zxc_output_unlink(o, o->tmp[0] ? o->tmp : o->name);
    zxc_set_partial_output(o, NULL);
    zxc_output_close_dir(o);
}

#ifdef _WIN32
/**
 * @brief 1 if @p h is the entry @p want, by identity: no query climbs the path, so a
 * share whose upper directories may not be read still works. An ID of 0 (a file
 * system without IDs, and so without junctions) is not checked.
 */
int zxc_handle_is(const HANDLE h, const zxc_walk_id_t* want) {
    BY_HANDLE_FILE_INFORMATION bh;
    if (!GetFileInformationByHandle(h, &bh)) return 0;
    const unsigned long long id = ((unsigned long long)bh.nFileIndexHigh << 32) | bh.nFileIndexLow;
    return bh.dwVolumeSerialNumber == want->volume && (want->id == 0 || id == want->id);
}

/** @brief A file's identity: volume serial and file ID, tagged by how it was read. */
typedef struct {
    int kind;  // 1: FileIdInfo, 2: file index
    ULONGLONG volume;
    BYTE id[16];
} zxc_file_id_t;

/**
 * @brief Reads the identity of the file open as @p h.
 *
 * The 128-bit FileIdInfo first: the 64-bit file index is not unique on ReFS.
 * Both names of one file are on one filesystem, so they get the same kind.
 */
static int zxc_get_file_id(HANDLE h, zxc_file_id_t* fid) {
    memset(fid, 0, sizeof(*fid));
#if _WIN32_WINNT >= 0x0602
    FILE_ID_INFO fi;
    if (GetFileInformationByHandleEx(h, FileIdInfo, &fi, sizeof(fi))) {
        fid->kind = 1;
        fid->volume = fi.VolumeSerialNumber;
        memcpy(fid->id, &fi.FileId, sizeof(fi.FileId));
        return 1;
    }
#endif
    BY_HANDLE_FILE_INFORMATION bi;
    if (!GetFileInformationByHandle(h, &bi)) return 0;
    fid->kind = 2;
    fid->volume = bi.dwVolumeSerialNumber;
    memcpy(fid->id, &bi.nFileIndexLow, sizeof(bi.nFileIndexLow));
    memcpy(fid->id + 4, &bi.nFileIndexHigh, sizeof(bi.nFileIndexHigh));
    return 1;
}
#endif

/**
 * @brief Whether @p path already names the file open as @p in, whatever its
 *        spelling (letter case, 8.3 short name, a link on Windows).
 *
 * On Windows opening the output truncates whatever it resolves to, so any
 * identity counts. On POSIX the output's name is unlinked first, which only
 * loses the input when that name is its sole one: a hard link or a symlink
 * to the input is safely replaced.
 */
int zxc_is_input_file(FILE* in, const char* path) {
#ifdef _WIN32
    zxc_file_id_t a, b;
    const HANDLE hin = (HANDLE)_get_osfhandle(_fileno(in));
    if (hin == INVALID_HANDLE_VALUE || !zxc_get_file_id(hin, &a)) return 0;
    const HANDLE h = CreateFileA(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;  // no output yet
    const int ok = zxc_get_file_id(h, &b);
    CloseHandle(h);
    return ok && memcmp(&a, &b, sizeof(a)) == 0;
#else
    struct stat a, b;
    return fstat(fileno(in), &a) == 0 && lstat(path, &b) == 0 && a.st_dev == b.st_dev &&
           a.st_ino == b.st_ino && b.st_nlink == 1;
#endif
}

/** @brief 1 if @p a and @p b are open on the same file. */
int zxc_same_file(FILE* a, FILE* b) {
#ifdef _WIN32
    zxc_file_id_t ia, ib;
    const HANDLE ha = (HANDLE)_get_osfhandle(_fileno(a));
    const HANDLE hb = (HANDLE)_get_osfhandle(_fileno(b));
    return ha != INVALID_HANDLE_VALUE && hb != INVALID_HANDLE_VALUE && zxc_get_file_id(ha, &ia) &&
           zxc_get_file_id(hb, &ib) && memcmp(&ia, &ib, sizeof(ia)) == 0;
#else
    struct stat sa, sb;
    return fstat(fileno(a), &sa) == 0 && fstat(fileno(b), &sb) == 0 && sa.st_dev == sb.st_dev &&
           sa.st_ino == sb.st_ino;
#endif
}

#ifdef __linux__
#define ZXC_ACL_XATTR "system.posix_acl_access"
#endif

/** @brief Records the attributes of @p f if it is a regular file. */
void zxc_get_file_attrs(FILE* f, zxc_file_attrs_t* a) {
#ifdef _WIN32
    const HANDLE h = (HANDLE)_get_osfhandle(_fileno(f));
    a->valid = h != INVALID_HANDLE_VALUE && GetFileType(h) == FILE_TYPE_DISK &&
               GetFileTime(h, NULL, &a->atime, &a->mtime);
#else
    a->valid = fstat(fileno(f), &a->st) == 0 && S_ISREG(a->st.st_mode);
#ifdef __linux__
    a->acl_size = fgetxattr(fileno(f), ZXC_ACL_XATTR, a->acl, sizeof(a->acl));
    if (a->acl_size < 0 && (errno == ENODATA || errno == ENOTSUP)) a->acl_size = 0;
#endif
#endif
}

/**
 * @brief Copies recorded attributes to @p f, a flushed output file zxc created.
 * @return 0, or -1 if the mode or times could not be set (the owner, group and
 *         ACL are best effort).
 */
int zxc_set_file_attrs(FILE* f, const zxc_file_attrs_t* a) {
#ifdef _WIN32
    // Times only: no mode bits on Windows
    const HANDLE h = (HANDLE)_get_osfhandle(_fileno(f));
    if (h == INVALID_HANDLE_VALUE || GetFileType(h) != FILE_TYPE_DISK) return 0;  // NUL
    return SetFileTime(h, NULL, &a->atime, &a->mtime) ? 0 : -1;
#else
    const int fd = fileno(f);
    mode_t mode = a->st.st_mode & 0777;  // no setuid, setgid, sticky
    // Owner needs root; a group not kept loses the group bits
    const int group_kept =
        fchown(fd, a->st.st_uid, a->st.st_gid) == 0 || fchown(fd, (uid_t)-1, a->st.st_gid) == 0;
    if (!group_kept) mode &= ~(mode_t)S_IRWXG;
#ifdef __linux__
    // With an ACL the group bits set its mask: the output takes the input's ACL,
    // or none, not its directory's; failing that, only the owner's bits
    int acl_ok, acl_set = 0;
    if (a->acl_size == 0)
        acl_ok = fremovexattr(fd, ZXC_ACL_XATTR) == 0 || errno == ENODATA || errno == ENOTSUP;
    else
        acl_ok = acl_set = group_kept && a->acl_size > 0 &&
                           fsetxattr(fd, ZXC_ACL_XATTR, a->acl, (size_t)a->acl_size, 0) == 0;
    if (!acl_ok) mode &= (mode_t)S_IRWXU;
#else
    const int acl_set = 0;
#endif
#ifdef __APPLE__
    const struct timespec times[2] = {a->st.st_atimespec, a->st.st_mtimespec};
#else
    const struct timespec times[2] = {a->st.st_atim, a->st.st_mtim};
#endif
    // A set ACL gave the mode its bits, from one read: st_mode, read before it, may be stale
    const int rc_mode = acl_set ? 0 : fchmod(fd, mode);
    const int rc_times = futimens(fd, times);
    return (rc_mode == 0 && rc_times == 0) ? 0 : -1;
#endif
}
