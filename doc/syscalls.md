# Panuti Syscalls

All system calls are invoked via the `SYSENTER`/`SYSEXIT` fast syscall mechanism on i386.

The raw syscall interface is:

```c
int32_t panuti_syscall(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4);
```

Syscall numbers are defined in `libc/include/panuti/syscall/syscallno.h`.
Convenience wrappers are declared in `libc/include/panuti/syscall/syscallsf.h`.

## Error Codes

Errors are returned with bit 31 set (i.e. negative when interpreted as signed):

```c
#define PANUTIERRORCODE(code)  ((code) + 0x80000000)
```

| Name | Value | Description |
|---|---|---|
| `PANUTIERRNO_PLAINSUCCESS` | `0x00000000` | Success |
| `PANUTIERRNO_PLAINERR` | `0x80000000` | Generic error |
| `PANUTIERRNO_INVALIDSYSCALL` | `0x80000001` | Invalid syscall number |
| `PANUTIERRNO_UNSUPPORTEDOP` | `0x80000002` | Operation not supported |
| `PANUTIERRNO_NOTFOUND` | `0x80000003` | Path or entry not found |
| `PANUTIERRNO_NOFDS` | `0x80000004` | No free file descriptors (per-task limit reached) |
| `PANUTIERRNO_BADFD` | `0x80000005` | Bad or closed file descriptor |
| `PANUTIERRNO_INVALIDADDR` | `0x80000006` | Invalid userspace address |
| `PANUTIERRNO_NOTSUPPORTED` | `0x80000007` | Filesystem type not supported |
| `PANUTIERRNO_EXISTS` | `0x80000008` | Name already exists |
| `PANUTIERRNO_BUSY` | `0x80000009` | Resource is busy, or (for `WAITP`) no listed process has exited yet |
| `PANUTIERRNO_NOMEM` | `0x8000000A` | Out of memory |
| `PANUTIERRNO_INVALIDARG` | `0x8000000B` | Invalid argument |
| `PANUTIERRNO_TIMEDOUT` | `0x8000000C` | Deadline expired (returned by `HWAIT`) |

All user pointers are validated to lie within `0x08048000`--`0xC0000000`.
The lower bound is inclusive and the upper bound is exclusive, so `0xC0000000`
itself is rejected. A *range* whose end lands exactly on `0xC0000000` is accepted.
A zero-length range bypasses the bounds check entirely and is always accepted.

### Non-errno return values

**Assume any return value may be a negative number outside the table above.**
Several syscalls delegate to a filesystem or driver op that signals failure with
a plain `-1` rather than a `PANUTIERRNO_*` code, and the kernel forwards it
untouched. Testing only against the codes in the table is therefore unsound;
treat *any* negative result as an error.

The syscalls that can return an out-of-table value, and what they return:

| # | Syscall | Out-of-table value | Cause |
|---|---|---|---|
| 0 | `WRITE` | `-1` | writing to a directory, a pipe's read end, or any IsoFS file |
| 3 | `READ` | `-1` | reading a directory, a pipe's write end, or on IsoFS I/O failure |
| 4 | `ACTIVATE` | `-1` | a pipe, directory, mounted-filesystem file, or block device (points either fire successfully or return an errno) |
| 6 | `MKDIR` | `-1` | every registry-side failure mode (see below); a create-capable mount returns its own result instead |
| 15 | `MOUNT` | `-1`, `-2` | IsoFS volume scan hits an invalid block or an I/O error |
| 19 | `STREAM_READ` | `-1` | the bound stream is a directory, pipe, or IsoFS file |
| 20 | `STREAM_WRITE` | `-1` | likewise |
| 23 | `READDIR` | `-1` | an IsoFS directory record could not be read |
| 29 | `MKFILE` | `-1` | the parent is not on a create-capable mount (any registry-tree path, or an isofs/fatfs mount); a create-capable mount returns its own result instead |

`MOUNT` is the one syscall that can return a value other than `-1`: the
IsoFS mount path returns the block layer's `BLOCK_ERR_IO` (`-2`) on an I/O
error. This is reachable in practice -- mounting a small RAM block device as
IsoFS walks the PVD scan off the end of the device and returns `-1`.

**Note:** errors are reported *in the return value*, not through a global
`errno`. `libc` does define an `int errno`, but nothing ever assigns to it.

---

## Return value conventions

Return values are not uniform across the API. Check the shape before comparing:

| Shape | Syscalls | Test |
|---|---|---|
| Byte count | `WRITE` (0), `READ` (3), `STREAM_READ` (19), `STREAM_WRITE` (20) | `> 0` is a count; `<= 0` is an error or EOF -- see below |
| Status `0` | `CLOSE` (5), `MKDIR` (6), `GETCWD` (11), `PIPE_CREATE` (17), `RESIZE` (28), `MKFILE` (29) | `== 0` is success |
| File descriptor | `OPEN` (2), `MKPIPE` (36), `MKPOINT` (38) | `>= 0` is a descriptor; negative = error |
| Opaque value | `GETPID` (9) | cannot fail; no error case |
| PID | `PROCREATE` (21) | `>= 0` is a PID; `< 0` is an error |
| Reap result | `WAIT` (22), `WAITP` (34) | `0` = a process was reaped; `PANUTIERRNO_BUSY` = still running (`WAITP` only); negative = error |
| Multi-valued | `READDIR` (23) | `0` = entry, `1` = end of directory, negative = error |
| Readiness | `HWAIT` (37) | `0` = a handle is ready (`which` written); `PANUTIERRNO_TIMEDOUT` = no handle became ready; negative = error |
| Unobservable | `NSTREAM` (18) | the wrapper is `void`; see its entry |

**Caveats on the byte-count shape:**

- `0` is genuinely ambiguous. For a pipe it means EOF; for IsoFS it also means
  EOF; but for a **block device** it means the read or write *failed* -- the
  block ops return `0` on allocation and I/O errors, so a failed transfer is
  indistinguishable from an empty one.
- Because a failed op may surface as `-1` rather than a `PANUTIERRNO_*` code,
  test `< 0` for errors rather than comparing against a specific code.

---

## Syscall Reference

### 0 -- WRITE

```c
int32_t panutisysf_write(int handle, const void* data, size_t size);
```

Write data to an open file descriptor.

**Parameters:**
- `handle` -- file descriptor index (0--31)
- `data` -- pointer to data in userspace
- `size` -- number of bytes to write

**Returns:** number of bytes written, or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `data` is not a valid userspace pointer
- `PANUTIERRNO_BADFD` -- `handle` is out of range or empty
- `-1` -- the target rejected the write: it is a directory, the read end of a
  pipe, or a file on a mounted filesystem. Raw `-1`, not an errno code.

**Note:** on a **block device** a return of `0` means the write *failed*
(allocation or I/O error), not that zero bytes were written. A zero-length
write is a no-op and also returns `0`.

---

### 1 -- EXIT

```c
void panutisysf_exit(uint32_t code);
```

Terminate the current process.

**Parameters:**
- `code` -- exit code, retrievable by any task that later calls `WAIT` or `WAITP` on this PID

**Returns:** does not return (process is terminated immediately).

**Errors:** none.

**Note:** `code` is stored in the task and delivered via the `ec_out` argument
of a later `WAIT` or `WAITP` on this PID. It is *not* discarded. Panuti has no
notion of a parent or of process ownership: `WAIT` performs no ownership check,
so any task may wait on -- and reap -- any PID except its own.

---

### 2 -- OPEN

```c
int32_t panutisysf_open(const char* path);
```

Open a file, device, block device, or directory by path and obtain a file descriptor.

**Parameters:**
- `path` -- null-terminated path string

**Returns:** non-negative file descriptor on success, or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `path` is not a valid userspace pointer
- `PANUTIERRNO_NOTFOUND` -- path does not resolve
- `PANUTIERRNO_NOFDS` -- all handle slots are in use (the per-task table grows on demand up to 1024 slots)
- `PANUTIERRNO_PLAINERR` -- open failed internally (e.g. could not allocate a directory handle)

**Note:** Opening a directory returns a *directory handle*: it does not support `READ`/`WRITE`, but it can be passed to `READDIR` to iterate its entries, and to `CLOSE` afterwards.

**Note:** Opening a named pipe created by `MKPIPE` (36) returns its **write** end; the task that called `MKPIPE` holds the read end. Opening a point created by `MKPOINT` (38) returns a point handle, which is used with `ACTIVATE` and `HWAIT` rather than `READ`/`WRITE`.

---

### 3 -- READ

```c
int32_t panutisysf_read(int handle, void* data, size_t size);
```

Read data from an open file descriptor.

**Parameters:**
- `handle` -- file descriptor index
- `data` -- userspace buffer to receive data
- `size` -- maximum number of bytes to read

**Returns:** number of bytes actually read (0 indicates EOF for pipes), or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `data` is not a valid userspace pointer
- `PANUTIERRNO_BADFD` -- `handle` is out of range or empty
- `-1` -- the target rejected the read: it is a directory, the write end of a
  pipe, or a file on a mounted filesystem whose block read failed. Raw `-1`,
  not an errno code.

**Note:** as with `WRITE`, a `0` return on a **block device** means the read
*failed*, not that end-of-file was reached. `0` means EOF only for pipes and
IsoFS files.

---

### 4 -- ACTIVATE

```c
int32_t panutisysf_activate(int handle);
```

Fire a point handle, or ask a device handle to perform its activation
operation.

A **point** is a named event object: activating it increments the point's
generation and wakes every task blocked in `HWAIT` on that point. A point is
user-activatable when it was created by `MKPOINT` (38); the built-in
`/dvc/pardetr` point is also user-activatable. Kernel-only points such as
`/sys/pid/<pid>/exit` and `/dvc/acpi/powerbtn` reject user activation.

**Parameters:**
- `handle` -- file descriptor index

**Returns:** `0` when a user-activatable point fires. Every other handle type
fails; the result depends on the type:

| Handle type | Result |
|---|---|
| user-activatable point (`MKPOINT`, `/dvc/pardetr`) | `0`, and the point fires |
| kernel-only point (`/sys/pid/<pid>/exit`, `/dvc/acpi/powerbtn`) | `PANUTIERRNO_UNSUPPORTEDOP` |
| `/dvc/fbcon/console`, `/dvc/kbd/line`, and other ordinary devices | `PANUTIERRNO_UNSUPPORTEDOP` |
| pipe, directory, mounted-FS file, block device | `-1` (raw, not an errno code) |

**Errors:**
- `PANUTIERRNO_BADFD` -- `handle` is out of range or empty
- `PANUTIERRNO_UNSUPPORTEDOP` -- the handle is not a user-activatable point, or the device does not implement activate
- `-1` -- the handle types listed in the table above

**Note:** the handle need not be the one passed to `HWAIT`; every handle opened
on the same point shares its generation, so activating one wakes waiters on all
of them. pint publishes `/svc/shutdown` and `/svc/restart` with `MKPOINT` and
fires them through this syscall.

libc wraps this as `int activate(int fd)` in `libc/panuti/handle/activate.c`.

---

### 5 -- CLOSE

```c
int32_t panutisysf_close(int handle);
```

Close an open file descriptor.

**Parameters:**
- `handle` -- file descriptor index

**Returns:** 0 on success, or error code.

**Errors:**
- `PANUTIERRNO_BADFD` -- `handle` is out of range or empty

**Side effects:** decrements the inode refcount; for pipes, signals EOF to readers.

---

### 6 -- MKDIR

```c
int32_t panutisysf_mkdir(const char* path);
```

Create a new directory -- either a registry node, or a directory on the
mounted filesystem the parent lives in.

**Parameters:**
- `path` -- path for the new directory

**Returns:** 0 on success, or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `path` is not a valid userspace pointer
- `-1` -- the directory could not be created; this is a **raw** `-1`, not a
  `PANUTIERRNO_*` code, and covers every failure before any filesystem is
  asked to act:
  - `path` is empty
  - `path` names the root directory or resolves to an empty name
  - the parent directory does not exist or is not a directory
  - the parent path prefix is 128 bytes or longer
  - the name already exists in the parent (name collision)
  - the name is 256 bytes or longer
  - the inode table is full (1024 inodes)
  - the directory entry table is full (2048 entries)
  - the parent is inside a mounted filesystem and the filesystem does not
    implement directory creation there. Only ext2 can create today (for both
    directories and files); on isofs and fatfs mounts this path always fails
    and returns `-1`.
- the filesystem's own result is returned unchanged for a mount that does
  implement creation. ext2 contributes `PANUTIERRNO_EXISTS` (name already
  in the directory), `PANUTIERRNO_PLAINERR` (no free inode or the block I/O
  failed), `PANUTIERRNO_NOTSUPPORTED` (read-only volume), and
  `PANUTIERRNO_INVALIDARG` / `PANUTIERRNO_UNSUPPORTEDOP` (malformed request
  or a name of `"."` / `".."`).

**Note:** one failure is not reported. If the directory entry table fills up
after the new entry itself has been linked, the `"."` and `".."` links fail
silently and `MKDIR` still returns `0`, leaving a half-initialised directory.

---

### 7 -- CHDIR

```c
int32_t panutisysf_chdir(const char* path);
```

Change the current working directory.

**Parameters:**
- `path` -- new working directory path

**Returns:** 0 on success, or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `path` is not a valid userspace pointer
- `PANUTIERRNO_NOTFOUND` -- path does not resolve
- `PANUTIERRNO_UNSUPPORTEDOP` -- resolved path is not a directory

---

### 8 -- UNLINK

```c
int32_t panutisysf_unlink(const char* path);
```

Remove a directory entry from its parent directory.

**Parameters:**
- `path` -- path of the entry to remove

**Returns:** 0 on success, or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `path` is not a valid userspace pointer
- `PANUTIERRNO_NOTFOUND` -- path does not resolve or name is empty

**Note:** The underlying inode is not destroyed if its refcount > 0 (e.g. still open via a handle). The directory entry is likewise not destroyed while something still references it, and its name is stored on the heap. The entry is released once it is no longer in its parent directory *and* no `READDIR` cursor is positioned on it, so removing an entry that is being streamed does not pull the name out from under the reader.

---

### 9 -- GETPID

```c
uint32_t panutisysf_getpid(void);
```

Get the process ID of the calling process.

**Parameters:** none.

**Returns:** PID (always succeeds).

---

### 10 -- SEEK

```c
int32_t panutisysf_seek(int fd, int64_t* offset, int whence);
```

Set the byte position of an open handle, so the next `READ`/`WRITE` on it
starts from there instead of continuing where the last one left off. The
position is computed from a *base* chosen by `whence` plus the signed `offset`
passed by pointer:

| `whence` | Base |
|---|---|
| `SEEK_SET` | the start of the file/device (offset 0) |
| `SEEK_CUR` | the handle's current position |
| `SEEK_END` | the end of the file/device |

The three `whence` values are defined in `libc/include/panuti/seek.h`
(`SEEK_SET 0`, `SEEK_CUR 1`, `SEEK_END 2`). Include `<panuti/seek.h>` yourself;
it is not pulled in by `<panuti/syscall/syscallsf.h>`.

**Parameters:**
- `fd` -- file descriptor index
- `offset` -- userspace pointer to an `int64_t` holding the signed distance in bytes from the base
- `whence` -- `SEEK_SET`, `SEEK_CUR`, or `SEEK_END`

**Returns:** 0 on success, or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `offset` is not a valid userspace pointer
- `PANUTIERRNO_INVALIDARG` -- `whence` is not one of `SEEK_SET`/`SEEK_CUR`/`SEEK_END`
- `PANUTIERRNO_BADFD` -- `fd` is out of range or empty
- `PANUTIERRNO_UNSUPPORTEDOP` -- the handle has no seek op. This is the answer
  for pipes, directories, the console/kbd devices, `/dvc/time/uptime`, and the
  registry device files that are not listed below.

**Note:** like `RESIZE`, the position is passed *by pointer*.

**Note:** the result is produced by whichever handle type's seek op the kernel
dispatches to. Today the real positional implementations are **files** on a
mounted filesystem and **block devices**. The computed position is clamped to
the file/device size, never going negative or past the end; a position at the
end makes the next `READ` return 0, and `SEEK_END` on a filesystem without a
size op fails with `PANUTIERRNO_UNSUPPORTEDOP`. The stateless
`/dvc/null`, `/dvc/zero`, and `/dvc/random` accept any seek as a no-op. Every
other handle type has no seek op and returns `PANUTIERRNO_UNSUPPORTEDOP`.

**History:** number `10` previously read the time since boot in centiseconds
(`TIMESB`). That syscall was removed and number `10` was reused for `SEEK`; the
kernel clock is now exposed as the `/dvc/time/uptime` device instead. Reading
`/dvc/time/uptime` returns the time since boot in centiseconds as a
newline-terminated decimal string (the PIT runs at 100 Hz, so each tick is
10 ms).

---

### 11 -- GETCWD

```c
int32_t panutisysf_getcwd(char* buf, size_t len);
```

Retrieve the absolute path of the current working directory.

**Parameters:**
- `buf` -- userspace buffer to receive the path
- `len` -- size of the buffer in bytes

**Returns:** 0 on success, or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- buffer is invalid, `len` is 0, or buffer too small

**Limits:** max 64 path components, max 1024 bytes total.

---

### 12 -- YIELD

```c
void panutisysf_yield(void);
```

Voluntarily give up the CPU so the scheduler can run another task.

**Parameters:** none.

**Returns:** no return value (always succeeds).

---

### 13 -- RENAME

```c
int32_t panutisysf_rename(const char* oldpath, const char* newpath);
```

Move a directory entry from one path to another (same inode, new name/location).
When `newpath` already names an entry, that entry is **replaced** rather than
rejected, POSIX-style, so a rename can take over an existing name without a
separate unlink.

**Parameters:**
- `oldpath` -- current path of the entry
- `newpath` -- desired new path

**Replace rules** (applied only when `newpath` already exists):
- destination is the same inode as the source (a hard link, or the same entry) -- success, no change
- both the source and the destination are non-directories -- the destination is replaced
- both are directories -- the destination is replaced only when it is empty
- a directory and a non-directory (either order) -- `PANUTIERRNO_UNSUPPORTEDOP`
- destination is a non-empty directory -- `PANUTIERRNO_BUSY`

**Returns:** 0 on success, or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- either pointer is not a valid userspace pointer
- `PANUTIERRNO_NOTFOUND` -- source or destination parent does not exist, or source entry not found
- `PANUTIERRNO_UNSUPPORTEDOP` -- source and destination are of different kinds (one a directory, the other not), or the backing filesystem does not implement rename
- `PANUTIERRNO_BUSY` -- destination is a non-empty directory

**Note:** self-rename (same path) is a no-op. A replace removes the destination
and then moves the source onto the name, so it is not a crash-atomic overwrite:
an interruption between the two steps can leave the name missing. A true
overwrite-in-place primitive is still pending.

---

### 14 -- LINK

```c
int32_t panutisysf_link(const char* target, const char* newpath);
```

Create a hard link -- a second directory entry pointing to the same inode.

**Parameters:**
- `target` -- path of the existing inode to link
- `newpath` -- path where the new link is created

**Returns:** 0 on success, or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- either pointer is not a valid userspace pointer
- `PANUTIERRNO_NOTFOUND` -- target does not exist, or newpath's parent does not exist
- `PANUTIERRNO_UNSUPPORTEDOP` -- target is a directory (hard links to directories are forbidden)
- `PANUTIERRNO_EXISTS` -- destination name already exists

---

### 15 -- MOUNT

```c
int32_t panutisysf_mount(const char* mountp, const char* fstype, const char* blkdev);
```

Mount a filesystem from a block device onto a mountpoint directory.

**Parameters:**
- `mountp` -- path to an existing directory to serve as mountpoint
- `fstype` -- filesystem type string (`"isofs"` or `"fatfs"`)
- `blkdev` -- path to a block device

**Returns:** 0 on success, or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- any pointer is not a valid userspace pointer
- `PANUTIERRNO_NOTSUPPORTED` -- `fstype` is not recognized
- `PANUTIERRNO_NOTFOUND` -- block device or mountpoint path does not resolve
- `-1` / `-2` -- the IsoFS volume scan read an invalid block (`-1`) or hit an
  I/O error (`-2`). These are raw block-layer codes, not `PANUTIERRNO_*` ones,
  and are returned unchanged. Reachable in practice: the scan reads 2 KiB per
  LBA and walks off the end of a small block device rather than reporting a
  filesystem error.

---

### 16 -- UNMOUNT

```c
int32_t panutisysf_unmount(const char* mountp);
```

Unmount a filesystem from a mountpoint.

**Parameters:**
- `mountp` -- path of the mountpoint to unmount

**Returns:** 0 on success, or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `mountp` is not a valid userspace pointer
- `PANUTIERRNO_NOTFOUND` -- path does not resolve or no filesystem mounted there

---

### 17 -- PIPE_CREATE

```c
int32_t panutisysf_pipe_create(const int* read_fd, const int* write_fd);
```

Create an anonymous pipe pair for inter-process communication.

**Parameters:**
- `read_fd` -- userspace pointer to `int` where the read-end fd is written
- `write_fd` -- userspace pointer to `int` where the write-end fd is written

**Returns:** 0 on success, or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- either pointer is not a valid userspace pointer
- `PANUTIERRNO_NOFDS` -- not enough free handle slots (needs 2)
- `PANUTIERRNO_PLAINERR` -- memory allocation failure

**Behavior:** Allocates a 4096-byte circular pipe buffer and two handles.
Pipe reads block if the buffer is empty and return 0 on EOF.
Pipe writes block if the buffer is full.
Closing the write end sends EOF to readers.

**Note:** this creates an *anonymous* pipe and returns both ends to the caller.
For a named pipe that other tasks can find by path, use `MKPIPE` (36).

---

### 18 -- NSTREAM

```c
void panutisysf_nstream(int out[2]);
```

Report the number of input and output streams attached to the calling task.

Every task carries a fixed set of stream slots in each direction; only the entries that were successfully bound at task creation count as valid streams.

**Parameters:**
- `out` -- userspace pointer to an array of 2 `int`s used to return the stream counts

**Returns:** nothing. The wrapper is declared `void` and discards the
handler's result, so a caller **cannot distinguish success from failure**: if
`out` is an invalid pointer, the buffer is simply left untouched and no error
is reported. Validate the pointer yourself, or call `panuti_syscall` directly
to observe the return value.

**Errors:** (reachable only via a direct `panuti_syscall` call)
- `PANUTIERRNO_INVALIDADDR` -- `out` is not a valid userspace pointer

**Note:** On success, `out[0]` receives the number of input streams and `out[1]` the number of output streams. At task creation the kernel attempts to bind output stream 0 to the console device (`/dvc/fbcon/console`) and input stream 0 to the keyboard line discipline (`/dvc/kbd/line`); a slot is only registered if the device is available.

---

### 19 -- STREAM_READ

```c
int32_t panutisysf_stream_read(int stream_no, void* buf, size_t len);
```

Read data from one of the calling task's input streams.

**Parameters:**
- `stream_no` -- input stream index (0 to N-1, where N is the input-stream count reported by `NSTREAM`)
- `buf` -- userspace buffer to receive the data
- `len` -- maximum number of bytes to read

**Returns:** number of bytes actually read, or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `buf`/`len` is not a valid userspace range
- `PANUTIERRNO_BADFD` -- `stream_no` is out of range for the task's input streams
- `PANUTIERRNO_UNSUPPORTEDOP` -- the underlying stream does not support reading
- `-1` -- the bound stream rejected the read (it is a directory, the write end
  of a pipe, or a file on a mounted filesystem). Raw `-1`, not an errno code.

**Note:** The result is produced by the underlying device's read operation, so its value is device-specific. The same caveat as `READ` applies: on a block device a `0` return signals a failed transfer, not EOF.

---

### 20 -- STREAM_WRITE

```c
int32_t panutisysf_stream_write(int stream_no, const void* buf, size_t len);
```

Write data to one of the calling task's output streams.

**Parameters:**
- `stream_no` -- output stream index (0 to N-1, where N is the output-stream count reported by `NSTREAM`)
- `buf` -- userspace buffer of data to write
- `len` -- number of bytes to write

**Returns:** number of bytes actually written, or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `buf`/`len` is not a valid userspace range
- `PANUTIERRNO_BADFD` -- `stream_no` is out of range for the task's output streams
- `PANUTIERRNO_UNSUPPORTEDOP` -- the underlying stream does not support writing
- `-1` -- the bound stream rejected the write (it is a directory, the read end
  of a pipe, or a file on a mounted filesystem). Raw `-1`, not an errno code.

**Note:** The result is produced by the underlying device's write operation, so its value is device-specific. As with `WRITE`, a `0` return on a **block device** means the transfer failed.

---

### 21 -- PROCREATE

```c
pid_t panutisysf_procreate(const procreate_args_t* args);
```

Create a new user process by loading an ELF executable.

**Parameters:**
- `args` -- pointer to a `procreate_args_t` struct (see below)

**Returns:** PID of the new process, or error code.

The `procreate_args_t` struct is defined in `libc/include/panuti/syscall/procreate.h`:

```c
typedef struct procreate_args {
    const char* path;       // path to ELF executable
    char** argv;            // argument string pointers
    int argc;               // number of arguments (max 32)
    int* in_streams;        // array of input stream handle indices
    int no_in_streams;      // number of input streams (max 16)
    int* out_streams;       // array of output stream handle indices
    int no_out_streams;     // number of output streams (max 16)
} procreate_args_t;
```

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `args` or any pointer inside the struct is not a valid userspace pointer
- `PANUTIERRNO_PLAINERR` -- `argc`, `no_in_streams`, or `no_out_streams` is out of range
- `PANUTIERRNO_NOTFOUND` -- `path` does not resolve to anything
- `PANUTIERRNO_UNSUPPORTEDOP` -- `path` is not a regular file (a directory, device, or pipe)
- `PANUTIERRNO_NOMEM` -- the task could not be created (out of memory or setup failure)

**Note:** the executable must be a regular file. Devices, block devices, pipes
and directories are refused before any bytes are read.

---

### 22 -- WAIT

```c
int32_t panutisysf_wait(const pid_t* pids, uint32_t count, int32_t* ec_out, pid_t* exit_pid);
```

Block until any one of a set of processes exits, then retrieve its exit code
and PID.

**Parameters:**
- `pids` -- userspace array of PIDs to wait on
- `count` -- number of entries in `pids`, from 1 to 64
- `ec_out` -- userspace pointer to `int32_t` where the exit code is written
- `exit_pid` -- userspace pointer to `pid_t` where the reaped PID is written

**Returns:** `0` after reaping one process, or a negative error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `pids`, `ec_out`, or `exit_pid` is not a valid userspace range
- `PANUTIERRNO_INVALIDARG` -- `count` is `0` or greater than 64
- `PANUTIERRNO_PLAINERR` -- `pids` contains the calling process's own PID, or the caller was killed while blocked
- `PANUTIERRNO_NOTFOUND` -- none of the listed PIDs exist (they already exited and were reaped)

**Note:** the caller blocks until one of the listed processes terminates. If one
is already terminated, it is reaped immediately. The reaped process is reported
through `ec_out` and `exit_pid`; the remaining entries are not waited on. The
`ec_out` value is the exit code passed to `EXIT` (1).

**Note:** `WAIT` is single-shot per PID. The successful waiter reaps the task and
its slot is recycled, so a later `WAIT` on the same PID returns
`PANUTIERRNO_NOTFOUND`. If several tasks wait on the same PID they are all woken
on exit, but exactly one receives the exit code; the rest see
`PANUTIERRNO_NOTFOUND`, or go back to waiting if their set contains another live
PID.

**Note:** PID values are recycled once a task is reaped. A stale PID retained
from an old `PROCREATE` may later refer to a different process, so do not reuse
PIDs after they have been waited on.

**Note:** `WAITP` (34) is the non-blocking form. Panuti has no signal mechanism:
`KILL` (33) requests termination, while `WAIT` and `WAITP` observe the resulting
exit. Applications that need to notice a child's death without consuming its
exit status must arrange their own notification, e.g. by holding a pipe's write
end and watching for EOF.

libc wraps this as `wait(pid_t, int*)` and
`wait_many(const pid_t*, uint32_t, int*, pid_t*)` in
`libc/panuti/process/wait.c` and `libc/panuti/process/wait_many.c`.

---

### 23 -- READDIR

```c
int32_t panutisysf_readdir(int fd, dirent_entry_t* dirent_out);
```

Read the next directory entry from an open directory handle.

Open a directory with `OPEN` first; each `READDIR` call returns one entry and advances the directory's internal cursor, so entries are streamed in order. The caller loops until `1` is returned, indicating end of directory.

**Parameters:**
- `fd` -- file descriptor of an open directory handle
- `dirent_out` -- userspace pointer to a `dirent_entry_t` that receives the entry

The `dirent_entry_t` struct is defined in `libc/include/panuti/dirent.h`:

```c
#define DIRENT_NAME_MAX 256

typedef struct {
    char name[DIRENT_NAME_MAX];  // entry name, NUL-terminated
    inode_type_t type;           // see the type discussion below
    size_t size;                 // see the note below
} dirent_entry_t;
```

`size` is the entry's length in bytes, and is only as good as the filesystem
that recorded it:

- **Native registry entries always report `0`**, from both `READDIR` and
  `STAT`. The registry records no lengths anywhere, so this is `0` even for
  entries that have real content.
- **IsoFS entries report a real length** from both. `READDIR` hands out the
  extent length recorded in the directory record; `STAT` returns the same value,
  for directories as well as files.

`dirent_out` is written **only on success**. A `READDIR` that returns `1` for
end of directory, or any error, leaves the struct untouched, so a caller that
reuses one `dirent_entry_t` across calls must not read it after a non-zero
return without zeroing it first.

`inode_type_t` values: `INODE_NONE = 0`, `INODE_DIR = 1`, `INODE_FILE = 2`,
`INODE_BLOCK = 3`, `INODE_PIPE = 4`, `INODE_DVC = 5`.

For **native (registry) directories** the reported type is the entry's inode
type verbatim, so a switch on it must handle `INODE_DIR`, `INODE_FILE`,
`INODE_BLOCK`, *and* `INODE_DVC` -- listing `/dvc`, for example, yields
`INODE_DVC` for character devices (console, kbd, null, zero, random, uptime)
and `INODE_BLOCK` for block devices (`/dvc/ram`, `/dvc/pata`, `/dvc/cdrom`).
`INODE_NONE` and `INODE_PIPE` are not reachable here: pipes exist only as handle
slots and are never registered as directory entries. Entries sourced from
**IsoFS** are always `INODE_DIR` or `INODE_FILE`.

**Returns:** 0 on success (entry written to `dirent_out`), 1 on end of directory (no entry written), or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `dirent_out` is not a valid userspace pointer
- `PANUTIERRNO_BADFD` -- `fd` is out of range or empty
- `PANUTIERRNO_UNSUPPORTEDOP` -- `fd` is not a directory handle
- `-1` -- an IsoFS-backed directory could not be read. This is a **raw** `-1`,
  not a `PANUTIERRNO_*` code, propagated unchanged from the filesystem. It
  occurs when the directory's extent is invalid or runs past the end of the
  volume, when the record buffer cannot be allocated, or when the underlying
  block read fails. Malformed or truncated records do *not* cause this -- they
  are silently skipped and iteration continues.

**Note:** Native (registry) directories stream their entries in dirent-list order and include the special entries `"."` and `".."`. Directories mounted from a filesystem are streamed by the filesystem itself; IsoFS emits the on-disk directory records (also including `"."` and `".."`). Closing the handle with `CLOSE` frees the directory cursor.

Entry names live on the heap, and the cursor holds a reference to the entry it is currently positioned on, so a name stays valid for as long as the cursor needs it. Closing the handle drops that reference. The practical guarantee is that **unlinking entries while a `READDIR` walk is in progress is safe**: the entry under the cursor is not torn down out from under the reader, its name is still delivered in full, and the walk continues to the following entries. See the "Traps when looping" note below for the caveat that comes with it.

**Traps when looping:**

- On an IsoFS `-1` the cursor is left unchanged, so a naive
  `while (panutisysf_readdir(fd, &e) == 0)` loop spins forever. Break on *any*
  non-zero return, not just on `1`.
- Only IsoFS implements the `readdir` filesystem op. Mounting a FAT filesystem
  and listing the mountpoint dereferences a null op pointer and panics, so
  `READDIR` is only usable on native and IsoFS directories.
- A walk is not a snapshot. An entry unlinked partway through is still reported
  by that walk, because the cursor keeps it alive until it is released; the
  unlink is not reflected in what the walk returns. Re-`OPEN` the directory to
  observe the post-unlink contents.

---

### 24 -- STAT

```c
int32_t panutisysf_stat(const char* path, dirent_entry_t* dirent_out);
```

Resolve a path and describe the entry it names, without opening it.

**Parameters:**
- `path` -- path of the entry to describe
- `dirent_out` -- userspace pointer to a `dirent_entry_t` that receives the entry

`path` is resolved relative to the calling task's current working directory, by
exactly the same rules as `NEXIST` and every other path-taking syscall.

The reported `name` is the entry's **own** name, not the path it was reached
by, so `STAT` and `READDIR` describe the same file identically. The one
exception is a path with no final component to report, such as `"/"`, which
keeps the literal path the caller supplied.

`type` uses the same `inode_type_t` vocabulary described under `READDIR`.

`size` and the timestamps come from the mounted filesystem's `getattr` op when
it implements one. The native registry records no lengths or timestamps
anywhere, so **native entries always report `size == 0` and zero timestamps
even when they have real content**. IsoFS reports the same extent length that
`READDIR` hands out for the same entry, so `STAT` and `READDIR` agree on `size`.
Timestamps are in centiseconds since the Unix epoch. A filesystem only fills in
the fields whose `INODE_ATTR_*` bits it sets in `attr.valid`; the rest stay
zero. ext2 maintains these automatically: reading a file or directory advances
its atime, writing or resizing a file advances its mtime and ctime, and
creating, unlinking, renaming, or linking an entry advances the affected
directory's mtime and ctime.

**Returns:** 0 on success (entry written to `dirent_out`), or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `path` is not a valid NUL-terminated userspace pointer, or `dirent_out` is not a valid userspace range of `sizeof(dirent_entry_t)` bytes
- `PANUTIERRNO_NOTFOUND` -- `path` does not resolve
- `PANUTIERRNO_PLAINERR` -- the final name component is 256 bytes or longer and so does not fit `dirent_entry_t.name`

**Note:** `STAT` resolves and describes only; it does not open the entry, so it
costs no file descriptor and cannot fail with `PANUTIERRNO_NOFDS`. There is no
permission model, so no access check is performed and `STAT` succeeds on a
directory, a block device, or any other registered entry.

libc wraps this as `int stat(const char*, dirent_entry_t*)` in
`libc/panuti/stat/stat.c`.

---

### 25 -- NEXIST

```c
int32_t panutisysf_nexist(const char* path);
```

Test whether a path resolves to something, without describing or opening it.

**Parameters:**
- `path` -- path to test

**Returns:** **1 if the path resolves, 0 if it does not.** This is deliberately
*not* an error code: every `PANUTIERRNO_*` value lives at or above `0x80000000`,
which leaves `0` and `1` free to mean "no" and "yes". A caller that treats a
non-zero result as success is correct only because nothing else can return
`1`; a caller that compares against `1` exactly is correct regardless.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `path` is not a valid NUL-terminated userspace pointer

**Note:** Resolution is identical to `STAT`'s, so anything `STAT` can find,
`NEXIST` finds, and vice versa -- including entries inside a mounted
filesystem. "Exists" says nothing about kind; use `STAT` and check
`entry.type` for that.

libc wraps this as `bool nexist(const char*)` in
`libc/panuti/stat/nexist.c`, which returns true only on an exact `1`, so a
future in-band error would surface as "does not exist" rather than as true.

---

### 26 -- MMAPAN

```c
int32_t panutisysf_mmapan(size_t len, int prot, void* addr_hint);
```

Map `len` bytes of anonymous memory and return the base address.

The whole region is backed by physical frames and **zeroed before the call
returns** -- there is no demand paging, so every page is resident from the
start. Frames are committed in chunks of 64 with interrupts masked, which bounds
the irq-off window.

`prot` is a mask of `MMAPAN_PROT_*` from `libc/include/panuti/mmap.h`:

| Bit | Name | Effect |
|---|---|---|
| `0x0` | `MMAPAN_PROT_NONE` | pages are present but supervisor-only, so ring 3 cannot touch them at all |
| `0x1` | `MMAPAN_PROT_READ` | pages become user accessible |
| `0x2` | `MMAPAN_PROT_WRITE` | pages become user accessible and writable |
| `0x4` | `MMAPAN_PROT_EXEC` | accepted, but has **no effect** |

Two consequences worth knowing before you rely on the protection bits:

- `PROT_WRITE` implies `PROT_READ`. The x86 R/W bit gates supervisor access as
  well, so there is no way to express writable-but-not-readable here.
- `PROT_EXEC` cannot be honoured because a 32-bit page table entry carries no
  NX bit; text is executable either way.

`addr_hint` is a preference, not a contract. It is rounded down to a page and
used if it currently holds a free run that large; otherwise the kernel searches
the rest of user space. The address is chosen entirely kernel-side, so there is
no user pointer to validate.

**Returns:** the base address -- a userspace address, so non-negative -- on
success, or a negative `PANUTIERRNO_*` code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `prot` has bits set outside the three known flags (which means the caller was built against a different header, so it is refused rather than silently mapped with a protection nobody asked for), or `len` is `0`, or `len` exceeds `MMAPAN_MAX`
- `PANUTIERRNO_NOMEM` -- no free run of the requested size in user space, or physical frames ran out. **Failure is all-or-nothing:** frames committed by earlier chunks are released before returning, so a failed call leaves nothing mapped.

**Note:** the kernel keeps no per-task accounting, so `MMAPAN_MAX` (16 MiB)
bounds a single call and *not* a process's total footprint; a caller can map
repeatedly up to the physical memory and address space available.

**This is the syscall `malloc` is built on.** libc's allocator takes 1 MiB
arenas from here (`libc/stdlib/malloc_util.c`), so any program that calls
`malloc` issues `MMAPAN` even though it never names it.

---

### 27 -- MUNMAP

```c
int32_t panutisysf_munmap(void* addr, size_t len);
```

Release a range previously handed out by `MMAPAN`.

`addr` must be page aligned and `len` is rounded up to a whole number of pages.
Pages in the range that are already unmapped are skipped, so a single call may
legitimately span a hole; this is not an error.

**Returns:** 0 on success, or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `len` is `0`, or `addr` is not page aligned, or `addr`..`addr`+`len` is not wholly within the userspace range (which also rejects a `len` that would wrap the 32-bit address space)

**Note:** only `MMAPAN` hands out addresses, so a `addr` that is not page
aligned means the caller's own arithmetic went wrong rather than that it meant
to clip a neighbour. The kernel rejects it instead of rounding, so a
miscomputed range fails loudly instead of unmapping the wrong page.

---

### 28 -- RESIZE

```c
int32_t panutisysf_resize(int fd, uint64_t* new_size);
```

Resize the object behind an open file descriptor, truncating or extending it.

**Parameters:**
- `fd` -- file descriptor index
- `new_size` -- userspace pointer to a `uint64_t` holding the desired size in bytes

**Returns:** 0 on success, or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `new_size` is not a valid userspace pointer
- `PANUTIERRNO_INVALIDARG` -- the size read from `*new_size` exceeds `INT64_MAX`
- `PANUTIERRNO_BADFD` -- `fd` is out of range or empty
- `PANUTIERRNO_UNSUPPORTEDOP` -- the handle has no resize op. This is the answer
  for pipes, directories, the console/kbd devices, block devices, the registry
  device files, and any mounted filesystem that does not implement resize.

**Note:** the size is passed *by pointer*, unlike every other scalar argument:
the wrapper takes `uint64_t*` and the kernel dereferences it in user space, so
a caller must keep it valid for the duration of the call.

**Note:** the result is produced by whichever handle type's resize op the kernel
dispatches to, so it is only as good as that op. Today only **ext2** implements
a working resize. On an ext2 file, shrinking to `N` frees the blocks past the
new end and updates the recorded size; extending grows the recorded size but
allocates **no new blocks**, so the newly exposed range reads as zeros until
written. The op is ext2-specific, so it adds its own failure codes on top of the
list above: `PANUTIERRNO_NOTSUPPORTED` on a read-only volume,
`PANUTIERRNO_INVALIDARG` for a size past the end of the volume,
`PANUTIERRNO_UNSUPPORTEDOP` if the file is not a regular file, and
`PANUTIERRNO_NOTFOUND`/`PANUTIERRNO_PLAINERR` if the inode cannot be read or the
block freeing fails.

---

### 29 -- MKFILE

```c
int32_t panutisysf_mkfile(const char* path);
```

Create a new, empty regular file inside a mounted filesystem.

**Parameters:**
- `path` -- path for the new file

**Returns:** 0 on success, or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `path` is not a valid userspace pointer
- `-1` -- the file could not be created; this is a **raw** `-1`, not a
  `PANUTIERRNO_*` code, and covers every failure before any filesystem is
  asked to act:
  - `path` is empty
  - `path` names the root directory or resolves to an empty name
  - the parent directory does not exist or is not a directory
  - the parent path prefix is 128 bytes or longer
  - the parent is **not on a mounted filesystem that implements creation**.
    The registry tree deliberately has no file backing, so any path whose
    parent lives in it fails here -- including an isofs or fatfs mount
    (neither implements `create`)
- the filesystem's own result is returned unchanged for a mount that does
  implement creation. ext2 contributes `PANUTIERRNO_EXISTS` (name already
  in the directory), `PANUTIERRNO_PLAINERR` (no free inode or the block I/O
  failed), `PANUTIERRNO_NOTSUPPORTED` (read-only volume),
  `PANUTIERRNO_INVALIDARG` / `PANUTIERRNO_UNSUPPORTEDOP` (malformed request
  or a name of `"."` / `".."`), and `PANUTIERRNO_PLAINERR` if the entry has
  no room in its directory block.

**Note:** unlike `MKDIR`, creation is a purely on-disk operation: no registry
node is allocated, no `"."`/`".."` links are added, and nothing is left
behind on a `-1`. A created file is a plain filesystem file and opens with the
filesystem's read/write ops, so `READ`/`WRITE` on it work as usual.

---

### 30 -- SLEEP

```c
int32_t panutisysf_sleep(int cs);
```

Block the calling task for `cs` centiseconds.

**Parameters:**
- `cs` -- duration in centiseconds

**Returns:** the number of centiseconds still left to sleep, or `0` if the
full duration elapsed.

libc wraps this as `int sleep(int cs)` in `libc/panuti/process/sleep.c`.

---

### 31 -- SETTMSP

```c
int32_t panutisysf_settmsp(const char* path, inode_timestamp_t* timestamp, uint32_t mask);
```

Set the timestamps of the entry named by `path`.

**Parameters:**
- `path` -- path of the entry to update
- `timestamp` -- userspace pointer to an `inode_timestamp_t` holding the new values
- `mask` -- which fields to change, a combination of `INODE_ATTR_ATIME`,
  `INODE_ATTR_MTIME`, `INODE_ATTR_CTIME`, and `INODE_ATTR_BTIME`

`path` is resolved relative to the calling task's current working directory.
The timestamps in `inode_timestamp_t` are in **centiseconds since the Unix
epoch**, matching `STAT` and the kernel wall clock. Only the fields selected by
`mask` are read and written; the others are ignored. As with any metadata
change, ext2 also advances ctime to the current time when atime or mtime is
changed, unless `INODE_ATTR_CTIME` is explicitly present in `mask`.

The request is handed to the mounted filesystem's `setattr` op. A filesystem
that does not implement it, or a native registry entry with no mounted
filesystem behind it, fails with `PANUTIERRNO_UNSUPPORTEDOP`. IsoFS is
read-only and rejects every change with `PANUTIERRNO_UNSUPPORTEDOP`. ext2
supports atime, mtime, and ctime; it rejects `INODE_ATTR_BTIME` with
`PANUTIERRNO_UNSUPPORTEDOP` because ext2 has no creation timestamp, and
rejects changes on a volume mounted read-only with `PANUTIERRNO_NOTSUPPORTED`.

`mask` may not contain `INODE_ATTR_SIZE`: this syscall only changes timestamps.
Use `RESIZE` for file length.

**Returns:** 0 on success, or error code.

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `path` is not a valid NUL-terminated userspace pointer, or `timestamp` is not a valid userspace range of `sizeof(inode_timestamp_t)` bytes
- `PANUTIERRNO_INVALIDARG` -- `mask` contains a bit other than the four timestamp bits
- `PANUTIERRNO_NOTFOUND` -- `path` does not resolve
- `PANUTIERRNO_UNSUPPORTEDOP` -- the filesystem has no `setattr` op, the entry is on the native registry, or the filesystem does not support one of the requested fields
- `PANUTIERRNO_NOTSUPPORTED` -- the filesystem is mounted read-only

libc wraps this as `int32_t settmsp(const char*, inode_timestamp_t*, uint32_t)`
in `libc/panuti/stat/settmsp.c`.

---

### 32 -- SYNC

```c
int32_t panutisysf_sync(void);
```

Flush every mounted filesystem's buffered metadata to its block device.

**Parameters:** none.

The kernel walks the mount table and calls each filesystem's `sync` op. Mounts
that do not implement one are skipped. A failure from one mount does not stop
the others from being synced; the first error encountered is returned after
every mount has been visited.

For ext2 this flushes pending block frees first, then writes any dirty block or
inode bitmaps, the group descriptor table, and the superblock. ext2 also syncs
on file close and after metadata-only operations such as create, unlink,
rename, link, and setattr.

**Returns:** 0 on success, or the first error reported by a filesystem.

**Errors:**
- `PANUTIERRNO_PLAINERR` -- a filesystem could not write its metadata
- `PANUTIERRNO_INVALIDARG` -- a filesystem was handed an invalid mount state

---

### 33 -- KILL

```c
int32_t panutisysf_kill(pid_t pid);
```

Request that a process terminate.

**Parameters:**
- `pid` -- PID of the target process

The target is marked kill-pending and woken. It exits with `TASK_KILL_EXIT_CODE`
(`256`) at the next syscall boundary, timer tick, or blocking I/O wakeup. If the
target is the caller, the caller exits immediately.

**Returns:** `0` on success, or a negative error code.

**Errors:**
- `PANUTIERRNO_NOTFOUND` -- no live task has that PID
- `PANUTIERRNO_UNSUPPORTEDOP` -- the target is a kernel task and is not killable

**Note:** a target that has already terminated returns `0`; its exit code is
still collected by `WAIT`/`WAITP`. The libc wrapper is `int kill(pid_t pid)` in
`libc/panuti/process/kill.c`.

---

### 34 -- WAITP

```c
int32_t panutisysf_waitp(const pid_t* pids, uint32_t count, int32_t* ec_out, pid_t* exit_pid);
```

Poll a set of processes without blocking, reaping one if it has already exited.

**Parameters:** the same as `WAIT` (22):
- `pids` -- userspace array of PIDs to poll
- `count` -- number of entries in `pids`, from 1 to 64
- `ec_out` -- userspace pointer to `int32_t` where the exit code is written
- `exit_pid` -- userspace pointer to `pid_t` where the reaped PID is written

**Returns:**
- `0` -- a process was reaped; `ec_out` and `exit_pid` were written
- `PANUTIERRNO_BUSY` -- every listed process is still running
- `PANUTIERRNO_NOTFOUND` -- none of the listed PIDs exist
- any other negative value -- an error

**Errors:**
- `PANUTIERRNO_INVALIDADDR` -- `pids`, `ec_out`, or `exit_pid` is not a valid userspace range
- `PANUTIERRNO_INVALIDARG` -- `count` is `0` or greater than 64
- `PANUTIERRNO_PLAINERR` -- `pids` contains the calling process's own PID

**Note:** `PANUTIERRNO_BUSY` is a retry signal, not a permanent failure; the
output pointers are not written in that case. Each call is independent:
`WAITP` leaves no waiter registered, so the caller must poll again. `WAIT` (22)
is the blocking form.

libc wraps this as `waitp(pid_t, int*)` and
`waitp_many(const pid_t*, uint32_t, int*, pid_t*)` in
`libc/panuti/process/waitp.c` and `libc/panuti/process/waitp_many.c`.

---

### 35 -- PWEROP

```c
int32_t panutisysf_pwerop(uint32_t op, uint32_t magic);
```

Request a power operation (reboot or shutdown) through ACPI.

**Parameters:**
- `op` -- operation selector: `PANUTI_PWEROP_REBOOT` (`256`) or `PANUTI_PWEROP_SHUTDOWN` (`257`)
- `magic` -- magic cookie that must equal `PANUTI_PWEROP_MAGIC` (`0xAAAAFACC`) or the call is rejected

**Returns:** `PANUTIERRNO_PLAINERR` once the operation has been handed to the
ACPI layer -- the ACPI routines are not expected to return, but the handler
reports failure through this value if the sleep-state entry does not succeed.
An unrecognized `op` or a mismatched `magic` returns `PANUTIERRNO_INVALIDARG`.

**Errors:**
- `PANUTIERRNO_INVALIDARG` -- `magic` is not `PANUTI_PWEROP_MAGIC`, or `op` is
  neither `PANUTI_PWEROP_REBOOT` nor `PANUTI_PWEROP_SHUTDOWN`
- `PANUTIERRNO_NOTSUPPORTED` -- ACPI is not available

**Note:** reboot and shutdown are cold operations with no user-side preparation:
the kernel goes straight to the ACPI sleep-state entry (`acpi_reboot` /
`acpi_poweroff`), and if that fails falls back to a keyboard-controller reset,
chipset reset, and triple fault. If nothing works, the system halts. There is no
in-syscall "prepare" phase; the operation is dispatched immediately.

**Note:** libc wraps this as `pwerop_reboot()` and `pwerop_shutdown()` in
`libc/include/panuti/pwerop.h` and `libc/panuti/pwerop/`, sending
`PANUTI_PWEROP_REBOOT` / `PANUTI_PWEROP_SHUTDOWN` with `PANUTI_PWEROP_MAGIC`. The
libc entry points do no preparation of their own.

---

## Quick Reference

All 36 syscalls listed here are registered in the kernel dispatch table and
documented in detail above. Numbers are defined in
`libc/include/panuti/syscall/syscallno.h`.

The dispatch table has 256 slots. Any number at or above `256` returns
`PANUTIERRNO_INVALIDSYSCALL`, as does any number below `256` that is not
registered -- today that is `36` through `255`, so they are reserved rather
than permanently invalid.

| # | Name | # | Name |
|---|---|---|---|
| 0 | `WRITE` | 14 | `LINK` |
| 1 | `EXIT` | 15 | `MOUNT` |
| 2 | `OPEN` | 16 | `UNMOUNT` |
| 3 | `READ` | 17 | `PIPE_CREATE` |
| 4 | `ACTIVATE` | 18 | `NSTREAM` |
| 5 | `CLOSE` | 19 | `STREAM_READ` |
| 6 | `MKDIR` | 20 | `STREAM_WRITE` |
| 7 | `CHDIR` | 21 | `PROCREATE` |
| 8 | `UNLINK` | 22 | `WAIT` |
| 9 | `GETPID` | 23 | `READDIR` |
| 10 | `SEEK` | 24 | `STAT` |
| 11 | `GETCWD` | 25 | `NEXIST` |
| 12 | `YIELD` | 26 | `MMAPAN` |
| 13 | `RENAME` | 27 | `MUNMAP` |
| 28 | `RESIZE` | 29 | `MKFILE` |
| 30 | `SLEEP` | 31 | `SETTMSP` |
| 32 | `SYNC` | 33 | `KILL` |
| 34 | `WAITP` | 35 | `PWEROP` |

## Limits

| Limit | Value |
|---|---|
| File descriptors per task | 1024 (table grows on demand from 16) |
| Total inodes | 65536 |
| Total directory entries | 262144 |
| Max path component name | 255 bytes (256-byte buffer, NUL included) |
| Max getcwd nesting | 64 components |
| Max mounted filesystems | 64 |
| Pipe buffer size | 4096 bytes |
| Max input streams per task | 16 |
| Max output streams per task | 16 |
| Max procreate argv count | 32 |
| Max pids per WAIT/WAITP set | 64 |
| Max single anonymous mapping | 16 MiB |
