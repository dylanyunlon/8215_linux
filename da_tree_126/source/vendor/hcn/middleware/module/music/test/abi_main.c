#include <stdio.h>
#include <string.h>
#include "abi_table.h"

int main(void)
{
    int nm = 0, ne = 0, i, bad = 0;
    const abi_entry_t *m = abi_mw_table(&nm);
    const abi_entry_t *e = abi_engine_table(&ne);

    if (nm != ne) {
        printf("FAIL table length differs: mw=%d engine=%d\n", nm, ne);
        return 1;
    }
    for (i = 0; i < nm; i++) {
        if (strcmp(m[i].name, e[i].name) != 0 || m[i].value != e[i].value) {
            printf("DRIFT %-34s mw=%zu engine=%zu\n", m[i].name, m[i].value, e[i].value);
            bad++;
        }
    }
    printf("ABI CHECK %s (%d items compared against the engine C++ layout)\n", bad ? "FAILED" : "PASS", nm);
    return bad ? 1 : 0;
}
