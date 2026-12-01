

#ifndef HCN_TAG_COMPILER_H
#define HCN_TAG_COMPILER_H

#include <stddef.h>

#if defined(__GNUC__)

#if __GNUC__ > 3
#undef offsetof
#define offsetof(type, member) __builtin_offsetof(type, member)
#endif

#define likely(x)	__builtin_expect(!!(x), 1)

#define unlikely(x)	__builtin_expect(!!(x), 0)

#ifndef UNUSED
#define UNUSED __attribute__((unused))
#endif

#else

#define likely(x)	(x)
#define unlikely(x)	(x)
#define UNUSED

#endif

#define HCN_TAG_NORETURN	__attribute__((__noreturn__))

#define HCN_TAG_FORMAT(fmt_idx, first_idx) __attribute__((format(printf, (fmt_idx), (first_idx))))

#if defined(__GNUC__) && (__GNUC__ >= 3)

#define HCN_TAG_MALLOC	__attribute__((__malloc__))

#else

#define HCN_TAG_MALLOC

#endif

#if defined(__GNUC__) && (__GNUC__ >= 8)

#define HCN_TAG_NONSTRING __attribute__((nonstring))

#else

#define HCN_TAG_NONSTRING

#endif


#define container_of_portable(ptr, type, member) \
	((type *)(void *)( (char *)(ptr) - offsetof(type,member)))
#undef container_of
#if defined(__GNUC__)
#define container_of(ptr, type, member) __extension__ ({		\
	const __typeof__( ((type *)0)->member) *_mptr = (ptr);	\
	container_of_portable(_mptr, type, member);})
#else
#define container_of(ptr, type, member) container_of_portable(ptr, type, member)
#endif

#endif
