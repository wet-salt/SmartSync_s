# ESP32-P4 第三阶段完善与检查报告

日期：2026-07-30  
范围：仅修改 ESP32-P4 固件；未修改、部署或假设任何后端代码。  
结论：第三阶段中不依赖真实后端和硬件的代码已完成并通过完整编译。当前可进入“后端接口联调 + 实机验证”，但不能标记为生产验收完成。

## 1. 本阶段已优化内容

### 1.1 远程配置扩展与校验

- 终端配置增加 `heartbeatIntervalSec`、`volume`、功能开关和 `minimumFirmwareVersion`。
- 配置以完整 NVS 快照保存，远程配置先校验再替换本地最后有效版本。
- 心跳周期只接受 10–3600 秒，音量只接受 0–100，关键身份字段限制长度。
- 心跳响应的 `configVersion` 高于本地版本时，设备自动重新拉取 `/api/terminal/config`。
- 后端只返回版本提示，不会让设备把尚未下载、验证的地图或固件版本误记为已生效。

相关代码：

- `src/network/device_config_manager.h/.cpp`
- `src/network/backend_client.cpp`

### 1.2 终端健康心跳

新增健康快照并按远程配置周期发送，包含：

- `terminalCode`、`nodeCode`
- IP、MAC、Wi-Fi RSSI
- 固件版本、启动时长、复位原因
- 当前/最低空闲堆、PSRAM 总量与空闲量
- LittleFS 总量与已用量
- NFC、麦克风、扬声器就绪状态
- 导航状态、当前 `navigationSessionId`
- 配置版本、地图版本
- 导航事件、SOS、故障待发送数量

心跳只上报最新状态，不进入离线历史队列，避免长时间断网耗尽文件系统。后端用 `lastSeenAt` 和时间窗口判断离线。

相关代码：

- `src/diagnostics/device_health.h/.cpp`
- `src/network/backend_client.h/.cpp`
- `src/main.cpp`

### 1.3 结构化故障与离线补报

- 新增 LittleFS 故障队列，最大 64 条、最大文件 48 KiB。
- 使用临时文件、正式文件和备份文件进行可恢复替换。
- 故障具有稳定 `eventId`，重发时后端可幂等去重。
- 相同 `module + code` 的未发送故障会合并并增加 `occurrenceCount`，避免异常设备刷爆存储和后端。
- 字段长度受限：级别 16、模块 32、错误码 64、消息 160、会话 ID 64 字符。
- 已接入配置、存储、扬声器、NFC、麦克风初始化失败。
- 联网后独立重传，失败采用 5–60 秒指数退避。
- SOS 队列仍在导航事件之前处理，保持最高业务优先级。

相关代码：

- `src/diagnostics/fault_manager.h/.cpp`
- `src/network/backend_client.h/.cpp`
- `src/main.cpp`

### 1.4 业务固件 OTA 安全前置框架

新增业务固件身份和清单模型，已能检查：

- 固件版本与硬件型号
- 仅允许 HTTPS 下载地址
- 固件大小必须为 1–8 MiB
- SHA-256 必须为 64 位十六进制
- 数字签名字段必须存在
- OTA 公钥必须已配置
- 版本号比较和是否需要升级

当前策略为“安全关闭”：没有公钥、签名、合法哈希或硬件型号不匹配时拒绝继续。它与 ESP-Hosted C6 固件更新是两个独立流程。

相关代码：

- `src/diagnostics/runtime_identity.h`
- `src/ota/firmware_update_manager.h/.cpp`
- `src/private_config.example.h`

注意：目前只完成清单解析和升级前置检查，尚未实现签名的密码学验证、镜像下载、双分区写入、首启确认与自动回滚。缺少后端清单、公钥、签名算法和实机时，继续实现或启用刷写不安全。

## 2. 检查结果

### 2.1 完整编译

执行：

```text
PlatformIO: pio run
Environment: esp32-p4
Framework: Arduino ESP32 3.3.8
```

结果：成功。

- RAM：94,136 / 327,680 字节，28.7%
- 程序分区：2,181,110 / 6,553,600 字节，33.3%
- `firmware.bin`：2,233,824 字节
- `firmware.factory.bin`：2,299,360 字节
- 生成位置：`C:\Users\AA\SmartSync_build\esp32-p4`

唯一编译警告来自 Arduino ESP32 框架内部 `esp32-hal-spi.c` 的 `volatile` 限定，不来自项目代码。

### 2.2 静态与安全检查

- `git diff --check`：通过；只有 Windows 下 LF/CRLF 提示，无空白错误。
- 未发现测试 NFC `TEST-CONSOLE-NFC-01`、固定终端 `T001`、固定 `no.12`、固定用户或本地“去洗手间”模拟路由。
- NFC 日志仅显示末 4 位；未发现 Token、终端密钥或 Wi-Fi 密码的串口输出。
- ESP32-P4 后端请求层强制 HTTPS、CA 校验、响应大小限制、超时、有限重试和 401 后单次重新登录。
- 业务固件 OTA 在缺少公钥时拒绝执行。

已知安全缺口：讯飞 ASR WebSocket 仍调用 `setInsecure()`。这不是本项目后端链路，但正式部署前必须配置讯飞服务对应的可信 CA/证书链，不能保留跳过证书校验。

### 2.3 存储容量检查

当前 `default_16MB.csv` 分区：

- app0：6.25 MiB
- app1：6.25 MiB
- LittleFS/SPIFFS 数据区：3.375 MiB

当前单个音频缓存上限为 2 MiB；导航事件文件上限 64 KiB；故障文件上限 48 KiB；SOS 文件上限 16 KiB。静态上限不会占满 3.375 MiB 数据区，但仍需实机执行断电恢复、满队列和音频缓存并发测试。

### 2.4 无硬件时无法完成的检查

- 屏幕、触摸、RC522、PDM 麦克风、ES8311/功放与扬声器实际工作状态
- ESP-Hosted C6 更新、Wi-Fi 重连及弱网下主循环响应时间
- LittleFS 突然断电恢复和闪存寿命
- 音频音质、WAV 兼容性、播放中断和 2 MiB 文件下载
- NFC 连续刷卡推进步骤、SOS 防重复点击
- 双 OTA 分区启动确认与回滚
- 真实 CA、NTP、Token 过期和后端幂等行为

## 3. 仍需补全的 ESP32-P4 内容

### P0：后端与硬件到位后必须完成

1. 实现并验证地图资源清单、HTTPS 下载、SHA-256 校验、原子切换和旧版本回滚。目前 UI 是静态底图上的动态 `polyline`。
2. 完成业务 OTA：清单接口、签名算法和公钥确定后，实现签名验证、流式下载、SHA-256、`esp_ota` 双分区写入、首启健康确认、回滚和结果上报。
3. 把讯飞 ASR 的 `setInsecure()` 替换为可信 CA 校验。
4. 用真机跑完整启动、自检、刷卡/语音导航、步骤推进、SOS、断网补报和重启恢复。

### P1：联调后建议完善

1. 将音频下载和较慢后端请求移到独立 FreeRTOS 工作任务，避免弱网时短暂影响 NFC/ASR 轮询。
2. 增加可靠 MP3 解码器；目前正式播放仅支持 WAV（PCM 16 kHz、16 bit、单/双声道），MP3 会降级提示。
3. 根据 UI 字符范围补齐动态中文字体，避免后端返回未收录汉字。
4. 让远程 `features` 和 `volume` 真正控制 UI 可用性及播放器增益；目前已缓存和校验，但 UI 尚无完整的禁用/音量接口。
5. 增加故障批量上报和速率窗口；当前是逐条上报并对相同故障合并。
6. 如后端支持，配置接口加入 `ETag/If-None-Match`，减少未变化配置的传输。

## 4. 必须与后端对齐的接口

统一响应外壳建议：

```json
{
  "code": "OK",
  "message": "",
  "data": {}
}
```

设备把 HTTP 2xx 且 `code` 为 `OK`、`200` 或空视为成功。业务失败必须返回稳定英文错误码，不能要求设备解析中文消息。

### 4.1 认证

`POST /api/auth/login`

请求：

```json
{
  "terminalCode": "T012",
  "secretKey": "provisioning-secret"
}
```

响应 `data`：

```json
{
  "accessToken": "...",
  "expiresIn": 3600,
  "serverTime": "2026-07-30T10:00:00+08:00",
  "terminal": {
    "terminalId": "12345",
    "terminalCode": "T012",
    "stationNo": 12,
    "nodeCode": "ENTRY",
    "configVersion": 9
  }
}
```

除登录外接口使用 `Authorization: Bearer <token>`。401 时设备会重新登录并仅重试一次。

### 4.2 终端配置

`GET /api/terminal/config`

响应 `data`：

```json
{
  "terminalId": "12345",
  "terminalCode": "T012",
  "stationNo": 12,
  "nodeCode": "ENTRY",
  "mapId": "HOSPITAL_A",
  "mapVersion": 7,
  "configVersion": 9,
  "heartbeatIntervalSec": 30,
  "volume": 70,
  "minimumFirmwareVersion": "3.0.0",
  "features": {
    "voiceNavigation": true,
    "sos": true,
    "audioPrompt": true
  }
}
```

后端需保证版本单调递增、只允许终端读取自己的配置，并明确灰度、发布、回滚和审计规则。

### 4.3 心跳

`POST /api/terminal/heartbeat`

请求：

```json
{
  "terminalCode": "T012",
  "nodeCode": "ENTRY",
  "network": {"ip": "192.168.1.8", "mac": "...", "wifiRssi": -58},
  "firmwareVersion": "3.0.0",
  "uptimeMs": 123456,
  "memory": {
    "freeHeap": 220000,
    "minimumFreeHeap": 180000,
    "psramSize": 33554432,
    "freePsram": 30000000
  },
  "filesystem": {"total": 3538944, "used": 120000},
  "hardware": {
    "nfcReady": true,
    "microphoneReady": true,
    "speakerReady": true
  },
  "navigation": {"state": "NAVIGATING", "sessionId": "uuid-or-empty"},
  "configVersion": 9,
  "mapVersion": 7,
  "queues": {
    "navigationEvents": 0,
    "emergencyEvents": 0,
    "faultEvents": 0
  },
  "resetReason": "POWER_ON"
}
```

响应 `data`：

```json
{
  "serverTime": "2026-07-30T10:00:00+08:00",
  "configVersion": 9,
  "mapVersion": 8,
  "firmwareVersion": "3.1.0",
  "commandsPending": false
}
```

后端用接收时间更新 `lastSeenAt`；建议超过 3–4 个心跳周期判离线。版本字段只作为提示，不能在心跳中返回大对象。

### 4.4 导航

- `POST /api/map/nfc-navigate`
- `POST /api/map/text-navigate`

共同字段：`requestId`、`terminalCode`、`currentNodeCode`。NFC 请求包含 `nfcUid`；文本请求包含 `text`，`nfcUid` 可选。

响应必须包含唯一 `navigationSessionId`，以及统一的 `route`：

- `mapId`、`mapVersion`
- `fromNodeCode`、`toNodeCode`、`destinationName`
- `totalDistance`
- `coordinateWidth`、`coordinateHeight`
- `polyline`，最多 256 点，坐标必须位于坐标空间内
- `steps`，1–128 步

每步建议包含：

```json
{
  "index": 0,
  "fromNodeCode": "ENTRY",
  "toNodeCode": "CORRIDOR_01",
  "nodeName": "一层走廊",
  "direction": "STRAIGHT",
  "instruction": "直行二十米",
  "distance": 20,
  "arrivalNfcUid": "用于步骤推进的卡 UID",
  "audio": {
    "url": "https://...",
    "sha256": "64位十六进制",
    "size": 18342,
    "format": "wav",
    "expiresAt": "..."
  }
}
```

目前若没有 `arrivalNfcUid` 或独立 UID→节点接口，设备无法用后续刷卡可靠推进导航步骤。音频正式联调请先提供 WAV；MP3 暂不能正式播放。

### 4.5 导航事件

`POST /api/navigation/event`

```json
{
  "eventId": "uuid",
  "navigationSessionId": "uuid",
  "type": "STARTED|STEP_REACHED|ARRIVED|COMPLETED|CANCELLED|FAILED",
  "stepIndex": 2,
  "nodeCode": "CORRIDOR_02",
  "deviceTime": "...",
  "errorCode": ""
}
```

后端必须对 `eventId` 建唯一约束；重复请求返回成功，不能重复推进状态。

### 4.6 SOS

`POST /api/emergency/report`

```json
{
  "requestId": "uuid",
  "terminalCode": "T012",
  "nodeCode": "ENTRY",
  "type": "SOS_BUTTON",
  "deviceTime": "...",
  "nfcUid": "可选",
  "navigationSessionId": "可选"
}
```

成功响应必须返回 `data.reportId` 和 `data.status`。后端对 `requestId` 唯一去重，重复上报返回原 `reportId`；通知工作人员失败不能让 SOS 接口整体失败。

### 4.7 结构化故障

`POST /api/terminal/fault`

```json
{
  "eventId": "uuid",
  "level": "ERROR",
  "module": "NFC",
  "code": "NFC_READER_INIT_FAILED",
  "message": "",
  "firmwareVersion": "3.0.0",
  "deviceTime": "...",
  "uptimeMs": 1234,
  "navigationSessionId": "",
  "occurrenceCount": 3
}
```

后端必须对 `eventId` 幂等，限制单终端速率，保存首次/末次出现时间并按 `module + code` 聚合告警。请确认最终路径；当前固件使用单数 `/api/terminal/fault`。

### 4.8 尚需定义的地图资源接口

建议新增：

- `GET /api/resource/map/manifest?mapId=...&version=...`
- 返回地图格式、终端分辨率、大小、SHA-256、HTTPS URL、版本和兼容范围
- 设备下载成功且校验通过后才原子切换本地地图版本
- 明确旧版本保留、失败回滚和缓存清理策略

底图格式必须先确定。建议使用适合终端分辨率的压缩栅格图或明确版本的矢量子集，不能直接把任意网页地图交给设备。

### 4.9 尚需定义的业务固件 OTA 接口

建议新增：

- `POST /api/firmware/check`
- 请求包含 `terminalCode`、`hardwareModel`、`currentVersion`
- 响应包含 `version`、`hardwareModel`、`minimumVersion`、`url`、`size`、`sha256`、`signature`、`mandatory`

双方还必须书面对齐：

1. 签名算法、编码格式和签名覆盖的确切字节。
2. 设备内置公钥及公钥轮换方式。
3. 灰度范围、强制升级时间窗和最低允许版本。
4. 下载是否支持 Range/断点续传。
5. 双分区首启成功条件、回滚时限和结果上报接口。
6. URL 有效期与设备时间不可信时的处理。

这些内容未确定前，ESP32-P4 固件应继续保持 OTA 安全关闭。

## 5. 联调验收建议

按以下顺序进行：

1. HTTPS 登录、CA、401 重登和终端身份。
2. 配置拉取、非法配置拒绝、重启后最后有效配置恢复。
3. 心跳在线/离线判断和版本提示。
4. NFC/文本导航统一响应、完整路线与每步 UID。
5. 导航事件断网缓存、重启恢复、重复事件幂等。
6. SOS 断网缓存、重复点击、恢复补发和原受理编号。
7. 初始化故障和重复故障聚合。
8. 地图资源下载与回滚。
9. 最后才启用签名完整的业务 OTA 灰度测试。
