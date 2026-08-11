#ifndef __MW_LOCK_H__
#define __MW_LOCK_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <pthread.h>

/**
 * @brief  RAII 式自动互斥锁（header-only，基于 GCC __attribute__((cleanup))）
 *
 * 用法：在临界区所在 { } 首行写 MW_MUTEX_GUARD(&mutex)，出该作用域
 *       （含 return / break / goto / 正常结束）自动 pthread_mutex_unlock，
 *       绝不遗漏。lock 失败时 guard 变量为 NULL，cleanup 跳过 unlock。
 *
 *   static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
 *   void foo(void) {
 *       MW_MUTEX_GUARD(&s_lock);   // 加锁
 *       g_data = 1;
 *       if (err) return;            // return 也会自动解锁
 *       g_data2 = 2;
 *   }                               // 出块自动解锁
 *
 * 注意：
 *   - 依赖 GCC cleanup 扩展（项目 GCC 7.4.0 支持）；
 *   - 作用于原生 pthread_mutex_t，不引入新类型；
 *   - 多个 GUARD 在同一作用域按声明逆序解锁（与 C++ 析构一致）；
 *   - 非递归锁：同线程二次加锁会死锁（默认 PTHREAD_MUTEX 行为）。
 */

static inline void _mw_mutex_cleanup(pthread_mutex_t **pm) {
    if (pm != NULL && *pm != NULL) {
        pthread_mutex_unlock(*pm);
    }
}

/**
 * @brief  作用域自动锁
 * @param  m  pthread_mutex_t 指针（传 &mutex）
 * 说明：声明一个带 cleanup 属性的临时变量，其初始化表达式执行 lock；
 *       该变量出作用域时编译器自动调用 _mw_mutex_cleanup(&var) 执行 unlock。
 */
#define MW_MUTEX_GUARD(m) \
    __attribute__((cleanup(_mw_mutex_cleanup))) \
    pthread_mutex_t *_mw_g_##__COUNTER__ = \
        (pthread_mutex_lock(m) == 0 ? (m) : NULL)

#ifdef __cplusplus
}
#endif

#endif /* __MW_LOCK_H__ */
