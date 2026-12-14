#ifndef _H_LOGIC_H__
#define _H_LOGIC_H__
#include <stdint.h>
void home_logic_init(void);
/** 页面创建后重放缓存快照；不读取服务，沿用自检和活动页门控。 */
void global_refresh_home(void);
void global_refresh_mileage(void);
void global_refresh_unit(uint8_t unit);
#endif
