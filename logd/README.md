# LogD

**Panuti System Logger**

Logd creates `/svc/log/in` and reads newline-terminated records from it. Records are timestamped and appended to `/dkr/pda/log/messages`; warnings and errors are also mirrored to `/dvc/console`.

Each record has this form:

```
LEVEL tag message
```

`LEVEL` is `D`, `I`, `W`, or `E`. `tag` is a single word with no spaces. The rest of the line is the message. Lines longer than 512 bytes are dropped.
