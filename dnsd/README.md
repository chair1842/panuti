# DNSD

**Panuti DNS Resolver**

it resolves dns lol

to override the dns server, put this in `/dkr/pda/dnsd_resv`:

```
nameserver X.X.X.X
```

to use libdnsd  
link with `-ldnsd` and include `<dnsd/dnsd.h>`:

```c
#include <dnsd/dnsd.h>

char ip[DNSD_IP_MAX];
int rc = dnsd_resolve("example.com", ip);
if (rc != DNSD_OK) {
	printf("%s\n", dnsd_strerror(rc));
}
```
