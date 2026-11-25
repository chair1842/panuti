# Pint

**Panuti Init**

Pint is panuti's init system.

## What it does rn

1. mkdir /dkr
2. try each root candidate in order (/dvc/pata/0p1, /dvc/pata/0, then /dvc/cdrom/0), mounting it at /dkr
3. accept a root only if /dkr/pda/pint/targets exists
4. launch pur and restart it if it exits
5. if no root works, power off after 30 seconds