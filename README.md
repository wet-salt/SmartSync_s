# SmartSync 智环引诊终端

> 虚拟身份演示的工作方式、局限和正式上线迁移方案见
> [`docs/virtual-identity-navigation.md`](docs/virtual-identity-navigation.md)。
>
> ESP32-S3 小子站的后端、配网、RC522、舵机与罗盘迁移规范见
> [`docs/small-substation-development-guide.md`](docs/small-substation-development-guide.md)。

SmartSync 是一个基于 ESP32-P4 的智能导诊终端项目，用于医院或体检中心场景下的刷卡识别、路线引导、语音咨询和紧急求助。

项目包含两部分：

- ESP32-P4 端固件：LVGL 界面、NFC 读卡、Wi-Fi 配网、语音识别、屏幕与触摸驱动。
- 电脑端预览页：用于在浏览器中快速查看 UI 效果和交互流程。

## 功能概览

- 2D 地图导诊界面
- NFC 刷卡识别用户
- 空白区域点击模拟 NFC，便于 NFC 模块不稳定时测试流程
- 识别用户后显示导航路线和目的地
- 语音咨询入口，支持录音、停止识别、重新录音状态切换
- 讯飞语音听写接口预留
- 紧急求助页面
- 复位按钮始终固定在页面中下部
- 紧急求助按钮始终固定在右下角
- 左上角北京时间显示，联网后通过 NTP 同步
- 中文 LVGL 字库已覆盖当前 UI 文案和常用医院导诊词

## 硬件与主要模块

目标硬件：

- ESP32-P4
- MIPI-DSI 屏幕
- GSL3680 触摸
- RC522 NFC 读卡器
- ES8311/ES7210 标准 I2S 音频输入输出

主要引脚配置：

| 模块 | 引脚 |
| --- | --- |
| RC522 RST | GPIO 28 |
| RC522 SS | GPIO 29 |
| RC522 SCK | GPIO 32 |
| RC522 MOSI | GPIO 33 |
| RC522 MISO | GPIO 34 |
| 音频 MCLK | GPIO 13 |
| 音频 BCLK/SCLK | GPIO 12 |
| 音频 LRCK/WS | GPIO 10 |
| 扬声器数据 DOUT（ES8311 DSDIN） | GPIO 9 |
| 麦克风数据 DIN（ASDOUT/ES7210 SDOUT） | GPIO 11 |
| 功放 PA_CTRL | GPIO 20 |

具体配置文件：

- `src/network/nfc_reader.h`
- `src/voice/voice_asr.h`
- `src/include/pins_config.h`

## 目录结构

```text
src/
  main.cpp                  主程序入口
  ui/                       LVGL UI 与中文字库
  network/                  Wi-Fi 配网与 NFC 读卡
  voice/                    语音识别模块
  lvgl/                     LVGL 移植与屏幕旋转适配
  lcd/                      JD9365 屏幕驱动
  touch/                    GSL3680 触摸驱动
preview/
  index.html                电脑端 UI 预览页
tools/
  preview.ps1               本地预览启动脚本
platformio.ini              PlatformIO 构建配置
preview.cmd                 Windows 双击预览入口
```

## 固件构建

项目使用 PlatformIO。

```powershell
pio run
```

如果使用当前配置，也可以直接调用 PlatformIO 虚拟环境：

```powershell
& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" run
```

## 上传固件

默认上传端口在 `platformio.ini` 中配置为 `COM3`：

```ini
upload_port = COM3
upload_speed = 115200
```

上传：

```powershell
pio run -t upload
```

如果端口不同，请先查看设备列表：

```powershell
pio device list
```

然后修改 `platformio.ini` 中的 `upload_port`。

## 串口监视器

```powershell
pio device monitor
```

当前串口波特率：

```ini
monitor_speed = 115200
```

## 电脑端 UI 预览

项目提供浏览器预览页面，方便不烧录硬件时查看 UI。

启动方式一：

```powershell
npm run preview
```

启动方式二：双击项目根目录下的：

```text
preview.cmd
```

然后打开：

```text
http://127.0.0.1:4173/
```

预览页支持：

- 点击空白区域模拟 NFC
- 导航页切换
- 语音咨询状态切换
- 紧急求助页面
- 复位返回主页

## Wi-Fi 配网

首次启动或没有保存 Wi-Fi 凭据时，设备会进入 AP 配网模式：

```text
热点名：SmartGuide_Config
密码：12345678
配网页：http://192.168.4.1/
```

手机连接该热点后访问配网页，填写目标 Wi-Fi 信息即可。

开发/出厂固件也可在本机私密配置中预置 Wi-Fi。首次配置时复制：

```text
src/config/smartsync_secrets.example.h
```

为：

```text
src/config/smartsync_secrets.h
```

后填写 Wi-Fi、后端终端和讯飞凭据。`smartsync_secrets.h` 已被 Git 忽略，不应提交。

## NFC 说明

项目使用 RC522 读卡器。当前逻辑：

- 成功检测卡片后回调到 UI
- 虚拟患者模式下，每次真实刷卡会随机分配本地用户和导航目的地，不要求后端已绑定该 UID
- 医院正式上线后，在 `src/network/backend_client.h` 中将 `SMARTSYNC_ENABLE_VIRTUAL_PATIENTS` 改为 `0`
- 屏幕点击模拟 NFC 在板端正式构建中默认关闭

如果读卡不稳定，请优先检查：

- RC522 是否使用 3.3V 供电
- SPI 引脚是否与 `src/network/nfc_reader.h` 一致
- GND 是否可靠连接
- 卡片类型是否为 RC522 支持的 13.56MHz ISO14443A / MIFARE 类卡

## 语音识别配置

语音识别私密配置在：

```text
src/config/smartsync_secrets.h
```

需要填写讯飞开放平台参数：

```cpp
#define SMARTSYNC_ASR_APPID       "your_xfyun_appid"
#define SMARTSYNC_ASR_API_KEY     "your_xfyun_api_key"
#define SMARTSYNC_ASR_API_SECRET  "your_xfyun_api_secret"
```

申请服务时选择讯飞开放平台的语音听写相关能力，并在控制台获取 AppID、APIKey、APISecret。

## 字库位置

LVGL 中文字库文件位于：

```text
src/ui/ui_font_source_han_20.c
src/ui/ui_font_source_han_32.c
src/ui/ui_font_source_han_40.c
```

当前字库已覆盖项目固定 UI 文案和常用医院导诊词。若后续增加新的中文文案，需要重新生成字库。

当前使用的原始字体源：

```text
.pio/libdeps/esp32-p4/lvgl/demos/multilang/assets/fonts/NotoSansSC-Medium.otf
```

## 注意事项

- 网页预览用于快速查看效果，最终显示以 ESP32-P4 实机为准。
- Web 端的连续波形动画在板端使用轻量状态提示替代，以降低 LVGL 刷新压力。
- ASR 返回文本是动态内容，如果出现非常用字或生僻字，仍可能需要继续扩充字库。
- 不要把真实 API 密钥提交到公开仓库。
