#ifndef DVR_LOGIC_H__
#define DVR_LOGIC_H__
#include "mvvm/viewmodel/dvr_viewmodel.h"
/** UI 线程 View 适配器：提交几何输入、转发操作并渲染呈现快照。 */
void dvr_page_init(void);
void on_dvr_page_destory(void);
void dvr_logic_action(dvr_action_e action);
void dvr_logic_update_language(void);
void dvr_logic_click(dvr_click_e area, int index);
bool dvr_logic_back(void);
void dvr_logic_list_offset(int offset);
#endif
