# CronD

**Panuti Cron**

Crond reads `/dkr/pda/crontab` and launches jobs when the wall clock crosses a minute boundary. It waits for the crontab to appear and reloads it when its timestamp changes.

Each non-comment line uses the standard five-field form:

```
minute hour day-of-month month day-of-week command
```

Fields accept `*`, comma-separated lists, ranges, steps, and month/day names. The command is passed directly to `pur -c`, so pipelines and redirections work as they do in the shell.
