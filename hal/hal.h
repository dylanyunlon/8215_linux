#ifndef __HAL_H__
#define __HAL_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>

typedef struct tag_device {
    char version[10];  ///< 版本号
    char name[30];   ///< 设备名称
    int (*open)(void);  ///< 打开设备
    int (*close)(void);  ///< 关闭设备  
} tag_device, *p_tag_device;

#ifdef __cplusplus
}
#endif //__cplusplus

#endif // __HAL_H__