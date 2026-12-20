# Pint

**Panuti Init**

Pint is panuti's init system.  
Pint uses a system of targets that depend on each other.  
At startup, Pint starts up the targets that have no dependencies and then after theyre done,
the dependents of those targets get to start up. The init ends when `default.target` is done starting up.

**There are 4 kinds of targets:**

- Group: these do nothing really
- Mount: Mounts are mounts
- Oneshot: startup only once then done
- Service: pint will supervise these. (special treatment ✨✨)

Shutdown/restart starts when `/svc/shutdown`, `/svc/restart`, or `/dvc/acpi/powerbtn` are activated.  
Targets are shut down in reverse dependency order. soooooo,,,,  
after all targets are shutdown, sync filesystems then unmount dkr then shutdown/restart.

## Control

Pint watches these entries under `/svc/pint`:

- `start`: write a target name; pint starts its unmet requires first, then the target
- `stop`: write a target name; pint stops running dependents first, then the target
- `restart`: write a service name; pint restarts only that service
- `reload`: activate to reread target files and rebuild the dependency graph

The `pintctl` utility talks to these control nodes:

```
pintctl start <target>
pintctl stop <target>
pintctl restart <service>
pintctl reload
```

## Target file format

ex.

```
kind=service
exec=/pda/usr/bin/mikud
restart=always
requires=teto neru
```

the parameters are as follows:

- kind: type of target
- requires: what the target needs (hard)
- wants: what the target wants first
- exec: path of what to start up
- args: arguments to pass
- restart: `no`, `on-failure`, `always`. if left out, default is `no`
- device: block device on mount
- fstype: filesystem type on mount
- where: mountpoint on mount