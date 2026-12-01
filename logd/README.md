# LogD

**Panuti System Logger**

Logd creates `/svc/log/in` and reads newline-terminated records from it. Records are timestamped and appended to `/dkr/pda/log/messages`; warnings and errors are also mirrored to `/dvc/console` in yellow and red with a bell character.

Each record has this form:

```
LEVEL tag message
```

`LEVEL` is `D`, `I`, `W`, or `E`. `tag` is a single word with no spaces. The rest of the line is the message. Lines longer than 512 bytes are dropped.

Clients can use the `liblogd.a` library with `<logd/logd.h>`:

```c
#include <logd/logd.h>

int fd = logd_open();
logd_infof(fd, "example", "started with %d users", count);
logd_close(fd);
```

`logd_open()` returns a handle or a negative error. Write calls return 0 on success and -1 on invalid input or write failure.
