#ifndef HCN_HAL_AUDIO_H
#define HCN_HAL_AUDIO_H


#ifdef __cplusplus
extern "C" {
#endif

int hal_audio_set_decoder_gain(unsigned int gain);
int hal_audio_reset_decoder_gain(void);
int hal_audio_output_start(void);
int hal_audio_output_stop(void);
int hal_audio_linein_start(void);
int hal_audio_linein_stop(void);
int hal_audio_linein_set_mute(int muted);
/** 系统音量来源通知；在来源线程持有音量锁时调用，只允许提交事件。
 *  禁止回调重入音量 API、阻塞或注册/注销自己；context 为借用指针。 */
typedef void (*hal_audio_volume_changed_cb_t)(void *context);
/** 消费线程注册单个音量观察者；NULL 注销并等待在途回调完成。
 *  注册不读取硬件、不补发初值；context 须存活至注销返回。
 *  成功的底层音量写入触发通知，不依赖任何页面或 VS。 */
void hal_audio_set_volume_changed_callback(hal_audio_volume_changed_cb_t callback, void *context);
int hal_audio_set_volume(int volume);
int hal_audio_get_volume(int *volume);

#ifdef __cplusplus
}
#endif

#endif
