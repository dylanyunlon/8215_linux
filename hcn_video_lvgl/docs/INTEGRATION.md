# 接入 Gerrit 应用工程

## 一次性暂存

在应用工程（`gerrit_application` 分支的克隆）根目录执行，需要先在 8215_linux 克隆里做过 `deploy_video.sh pull`，这样 `adapters/media/sdk/video/lib/libvideoplayer.so` 才存在：

```
git config user.name  "<Gerrit 注册名>"
git config user.email "<Gerrit 注册邮箱>"
bash <8215_linux>/tools/dev/stage_video_application_commits.sh <8215_linux>/hcn_video_lvgl <8215_linux>/hcn_video_lvgl/integration.patch video_app
```

生成三个提交：适配层（`adapters/media/include/media_video.h`、`adapters/media/video`、`sdk/video`）、界面（`screens/ui_Video*`、`video_app*`、`fonts/video_font_*`）、接入补丁（四个文件、42 行，全部在 `HCN_APP_VIDEO` 开关后面）。

## 打开

`hcn_app_config.cmake` 里把 `HCN_APP_CFG_VIDEO` 改成 `ON`。默认 `OFF`，不影响现有构建。`HCN_APP_CFG_VIDEO_USE_SDK` 为 `ON` 时运行时 `dlopen("libvideoplayer.so")`，为 `OFF` 时是桩。

## 入口

页面用 `displayfocusmanager_register_app` 注册为 `APP_VIDEO`。桌面（launcher）上的图标是设计工具生成的 `assets/layout/launcher.uib` 里的控件，需要在设计工具里加一个按钮，点击打开 `APP_VIDEO`。

开发时不加图标也能试：启动应用前设置环境变量 `HCN_VIDEO_AUTOSTART=1`，应用启动 5 秒后自动打开视频页。

## 字体

固定文案用 `video_font_20`、`video_font_32`，只含界面里出现的 79 个汉字和 ASCII，加起来比音乐字体小一个数量级。改了 `ui_Video.c` 里的中文字符串之后重新生成：

```
sh hcn_video_lvgl/tools/gen_video_fonts.sh
```

文件名、文件夹名是用户内容，缺字时回退到 `ui_font_chinese_16_get()`（应用自带的 16 px 宽字符集字体）。

## 音频焦点

视频复用本地音乐的焦点 `VS_AUDIO_FOCUS_LOCAL_MUSIC`。守护进程只有一个播放器，`ui_template.c` 里进入视频前调用 `media_music_select(false)` 释放音乐。

## 没有验证的部分

`ui_template.c` 的改动（一个 include、一个静态函数、一次注册调用）没有在整个应用里编译过；应用整体需要板级 `lv_conf.h` 和 `LVGL_DIR`，沙箱里没有。其余新增文件都用应用自己的包含路径编译通过。
