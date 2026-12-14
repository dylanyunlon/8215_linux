#ifndef HCN_CONNECTION_SERVICES_H
#define HCN_CONNECTION_SERVICES_H
/** UI 线程在页面创建前注册蓝牙、导航、投屏后端；返回 0 或负错误码。
 * 不阻塞等待蓝牙就绪；SDK 缺失的亿连视频能力不注册。 */
int hcn_connection_services_init(void);
/** 页面、焦点桥及媒体域销毁后解除装配；不销毁进程共享 CarPlay 实例。 */
void hcn_connection_services_deinit(void);
#endif
