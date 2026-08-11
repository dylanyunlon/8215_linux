#define _GNU_SOURCE   /* pthread_setname_np 需 _GNU_SOURCE */
#include <string.h>
#include "mw_log.h"
#include "mw_pthread.h"

int mw_pthread_create(const char *pthread_name, pthread_t *tid,
                      mw_thread_fun fun) {
    pthread_t t;
    int ret;

    MW_ASSERT_WITH_VALUE(pthread_name != NULL, -1);
    if (strlen(pthread_name) > 16) {
        mw_log_error("Pthread_name too long!\n");
        return -1;
    }

    ret = pthread_create(&t, NULL, fun, NULL);
    if (ret != 0) {
        mw_log_error("Create pthread failed!\n");
        return -1;
    }

    pthread_setname_np(t, pthread_name);

    /* 回传线程 ID（调用者需要时）*/
    if (tid != NULL) {
        *tid = t;
    }

    /* 线程分离：失败只告警不返回错误（线程已成功创建并在运行）*/
    if (pthread_detach(t) != 0) {
        mw_log_error("pthread_detach failed!\n");
    }

    return 0;
}
