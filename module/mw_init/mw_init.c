#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "mw_log.h"
#include "mw_init.h"     
#include "mw_version.h"  
#include "mw_common.h"  
#include "set_param.h"

int mw_init(void) {
    if (mw_common_init() != 0) {
        mw_log_error("mw_common_init failed!\n");
        goto error;
    }

    printf("[mw] mw_init OK\n");
    printf("[mw] mw Version: %s\n", MW_VERSION);
    return 0;

error:
    return -1;
}
