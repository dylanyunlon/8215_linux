#ifndef __MW_PTHREAD_H__
#define __MW_PTHREAD_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdio.h>
#include <stdint.h>
#include <pthread.h>

#define create_pthread_info()\
	do{\
		printf("Create Thread pid:%d \n", (int)pthread_self());\
	}while(0)

typedef void* (*mw_thread_fun)(void *);

 /**
   * @brief  创建分离线程（创建即 detach，资源自动回收，不可 join）
   * @param  pthread_name 线程名字，不超过16个字符，包含\0
   * @param  tid  输出参数，返回创建的线程 ID；不需要可传 NULL
   * @param  fun  线程处理函数
   * @return 0：创建成功  -1:创建失败
   * @note   线程已创建后，即使 detach 失败也按成功返回（线程已在运行）
   */
int mw_pthread_create(const char *pthread_name,
            pthread_t *tid, mw_thread_fun fun);

#ifdef __cplusplus
}
#endif
#endif /* __MW_PTHREAD_H__ */
