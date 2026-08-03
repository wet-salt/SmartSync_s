# SmartSync ESP32-P4 全阶段修改与检查总报告

报告日期：2026-07-30  
项目目录：`C:\Users\AA\Desktop\SmartSync\SmartSync`  
实施范围：第一、第二、第三阶段 ESP32-P4 固件  
未实施范围：后端程序、数据库、后台管理页面、服务器部署  

## 1. 总体结论

ESP32-P4 固件已经从带固定身份、固定路线和本地演示逻辑的版本，完善为具备以下能力的可联调版本：

1. 使用真实终端身份，通过 HTTPS 登录并获取远程配置。
2. 使用真实 NFC UID 或讯飞 ASR 文本发起导航。
3. 接收统一导航会话、完整步骤和动态路线点。
4. 根据后续 NFC 刷卡推进步骤并上报导航事件。
5. 下载、校验、缓存并异步播放符合要求的 WAV 导航语音。
6. SOS 生成稳定请求 ID，断网持久化，恢复后补发。
7. 导航事件、SOS 和结构化故障具有离线队列。
8. 周期上报终端健康状态，并根据版本提示刷新配置。
9. 具备业务固件 OTA 清单的安全前置检查框架。

ESP32-P4 当前状态应定义为：

> 固件代码层闭环基本完成，完整编译通过，已经具备后端联调条件；由于没有硬件和真实后端，尚不能认定为生产验收完成。

本次没有修改后端代码，也没有创建提交或覆盖工作区内与 ESP32-P4 无关的既有内容。

## 2. 修改前的主要问题

原有实现主要存在以下风险：

- 终端编号、子站编号、节点、用户和部分路线为固定演示数据。
- 存在测试 NFC UID 和本地关键词模拟导航。
- 设备业务逻辑、UI 和网络 JSON 处理边界不清晰。
- 导航只使用部分步骤，缺少唯一会话和完整状态机。
- SOS 缺少可靠受理编号、幂等 ID 和断网补发。
- 没有导航事件持久队列、健康心跳和结构化故障。
- 音频资源缺少大小、哈希、缓存和格式约束。
- 缺少业务固件 OTA 的型号、哈希和签名安全约束。

全阶段修改围绕四个闭环展开：

```text
终端身份与配置
        ↓
导航会话与资源
        ↓
SOS、事件和故障可靠上报
        ↓
健康、版本、安全和运维
```

## 3. 第一阶段：核心业务真实联通改造

### 3.1 终端身份和配置统一

新增 `DeviceConfigManager`，统一管理：

- `terminalId`
- `terminalCode`
- `stationNo`
- `nodeCode`
- `mapId`
- `mapVersion`
- `configVersion`
- 后端地址、HTTPS 根证书和引导密钥

设备启动时：

1. 从私有引导配置和 NVS 读取最小登录配置。
2. 强制检查后端地址必须为 HTTPS。
3. 强制要求配置后端根 CA。
4. 登录成功后接收正式终端身份。
5. 调用 `/api/terminal/config` 获取完整配置。
6. 将最后有效配置作为完整 NVS 快照保存。
7. 后端暂时不可用时继续保留最后有效配置。

真实密钥不再放在普通跟踪源码中。本地开发使用被 Git 忽略的 `src/private_config.h`，仓库只保留无真实值模板。

相关文件：

- `src/network/device_config_manager.h`
- `src/network/device_config_manager.cpp`
- `src/private_config.example.h`

### 3.2 HTTPS 和后端访问层

新增统一 HTTP 请求层，完成：

- HTTPS 和 CA 证书校验
- 5 秒连接超时
- 10 秒请求超时
- 8 秒响应数据等待超时
- 最大 64 KiB JSON 响应
- Bearer Token
- 401 后重新登录并只重试一次
- 408、429、5xx 和传输失败最多三次有限退避
- 关闭自动重定向，避免凭据或请求被重定向到未知主机
- API 错误和传输错误统一转换为结构化 `BackendError`
- 使用随机 UUID v4 生成 `requestId` 和事件 ID

日志不会输出 Token、引导密钥或 Wi-Fi 密码；NFC UID 只输出末四位。

相关文件：

- `src/network/http_client.h`
- `src/network/http_client.cpp`
- `src/network/backend_client.h`
- `src/network/backend_client.cpp`

### 3.3 真实 NFC 导航

- 删除测试 NFC 强制覆盖。
- RC522 读取真实 UID。
- UID 统一规范化后传给 `/api/map/nfc-navigate`。
- 日志只显示掩码 UID。
- 导航过程中后续刷卡不再只作为新的导航入口，而会优先用于推进当前步骤。

相关文件：

- `src/network/nfc_reader.h`
- `src/network/nfc_reader.cpp`
- `src/main.cpp`

### 3.4 文本/语音导航

讯飞 ASR 识别完成后：

```text
录音
→ 讯飞 ASR
→ 获得识别文本
→ POST /api/map/text-navigate
→ 解析 NavigationSession
→ 进入统一 NavigationManager
```

已经删除本地“去洗手间”等关键词判断和模拟路线。NFC 导航与文本导航只有请求入口不同，后续会话、UI、步骤、音频和事件流程共用。

### 3.5 SOS 真实上报

SOS 流程已经修改为：

1. 生成稳定 `requestId`。
2. 先写入 LittleFS SOS 队列。
3. 调用 `/api/emergency/report`。
4. 成功后显示后端 `reportId` 并删除本地队列项。
5. 网络失败时保留队列和请求 ID，恢复联网后继续补发。
6. 请求进行中阻止重复触发。

SOS 可携带当前导航会话和最后刷到的 NFC UID。后端必须使用 `requestId` 去重。

### 3.6 第一阶段结果

第一阶段解决了“界面看起来已联通，但实际仍使用固定演示身份和模拟路线”的问题，使固件具备真实核心业务接口的接入条件。

## 4. 第二阶段：导航业务闭环

### 4.1 导航数据模型

新增统一导航模型：

- `NavigationSession`
- `NavigationStep`
- `NavigationAudio`
- `RoutePoint`
- `NavigationEvent`

会话保存：

- `requestId`
- `navigationSessionId`
- 脱敏用户名称
- 地图 ID 和版本
- 起点、终点及目的地名称
- 总距离
- 坐标空间
- 完整 `polyline`
- 完整 `steps`
- 每步到达 NFC UID
- 每步音频资源信息

设备拒绝缺少 `navigationSessionId` 或没有步骤的后端响应，防止将不完整结果当作正式导航。

### 4.2 导航状态机

实现状态：

```text
IDLE
→ REQUESTING
→ NAVIGATING
→ ARRIVED
→ COMPLETED

异常状态：
REQUEST_FAILED
CANCELLED
EXPIRED
FAILED
```

`NavigationManager` 负责：

- 保存当前完整会话
- 保存当前步骤索引
- 保存当前节点
- 处理节点或 NFC 到达
- 拒绝重复节点
- 识别未知节点
- 推进步骤和完成导航
- 取消、过期和失败状态切换

### 4.3 动态路线渲染

后端路线可以提供：

- `coordinateWidth`
- `coordinateHeight`
- 最多 256 个 `polyline` 点

设备校验坐标空间和每个点的边界，再按终端显示区域进行缩放绘制。

当前已经完成的是：

> 静态底图上的后端动态路线覆盖层。

尚未完成：

> 根据 `mapId + mapVersion` 下载、校验、缓存并切换真实动态底图。

这是因为目前没有地图资源接口、底图格式和版本回滚约定。

### 4.4 NFC 步骤推进

导航进行中刷卡时，设备会比较当前或后续步骤的 `arrivalNfcUid`：

- 未匹配：保持当前步骤。
- 重复刷卡：不重复推进。
- 匹配当前步骤：推进并刷新 UI。
- 匹配最后一步：进入到达和完成状态。

因此后端每一步必须提供可靠的 `arrivalNfcUid`，或者另行提供 UID 到地图节点的查询接口。

### 4.5 导航事件可靠上报

支持事件：

- `STARTED`
- `STEP_REACHED`
- `ARRIVED`
- `COMPLETED`
- `CANCELLED`

事件在发送前进入 LittleFS 队列：

- 最大 128 条
- 文件上限 64 KiB
- 使用稳定 `eventId`
- 临时文件写入后原子替换
- 保留备份用于异常恢复
- 后端失败时指数退避
- 后端必须按 `eventId` 幂等

### 4.6 音频下载、校验与缓存

音频资源支持字段：

- `url`
- `sha256`
- `size`
- `format`
- `expiresAt`

设备侧约束：

- 只允许 HTTPS。
- 使用后端配置的可信 CA。
- 单个音频最大 512 KiB。
- 音频缓存总上限 2 MiB。
- 下载到临时文件后检查实际大小和 SHA-256。
- 校验成功后才原子改名为正式缓存文件。
- 缓存超限时清理旧资源。

播放器已经支持异步 WAV 播放：

- PCM
- 16 kHz
- 16 bit
- 单声道或双声道

播放失败会回退到提示音，不会让导航状态机失控。

当前不支持正式 MP3 解码。MP3 可以下载和校验，但会降级提示；后续需要选择适用于 ESP32-P4 的稳定解码器。

### 4.7 第二阶段结果

第二阶段已形成：

```text
真实 NFC / ASR 文本
→ 后端创建会话
→ 保存完整路线
→ 动态绘制 polyline
→ 播放当前步骤音频
→ 后续 NFC 推进步骤
→ 持久化并上报事件
→ 到达、完成或取消
```

闭环仍受真实底图资源、MP3 解码、后端接口和实机验证限制。

## 5. 第三阶段：可运维闭环

### 5.1 配置扩展和校验

远程配置新增：

- `heartbeatIntervalSec`，允许 10–3600 秒
- `volume`，允许 0–100
- `features.voiceNavigation`
- `features.sos`
- `features.audioPrompt`
- `minimumFirmwareVersion`

配置先校验再保存，不合法配置不会替换本地最后有效版本。

当前功能开关和音量已经完成缓存与校验，但 UI 尚缺少完整的禁用接口，播放器也尚缺少可验证的数字增益控制。这部分仍需继续完善。

### 5.2 健康心跳

按配置周期发送健康快照：

- 终端编号和当前节点
- IP、MAC 和 Wi-Fi RSSI
- 固件版本和运行时间
- 当前及最低空闲堆
- PSRAM 总量和空闲量
- LittleFS 总量和已用量
- NFC、麦克风和扬声器状态
- 当前导航状态和会话 ID
- 配置版本和地图版本
- 导航事件、SOS、故障待发送数量
- 上次复位原因

心跳只发送当前最新状态，不缓存历史心跳。断网期间不会持续写入心跳文件，避免耗尽闪存。

心跳返回较高 `configVersion` 时设备自动刷新配置；较高地图或固件版本只记录为提示，不会在资源尚未验证时更新本地生效版本。

### 5.3 结构化故障

新增故障模型：

- `eventId`
- `level`
- `module`
- `code`
- `message`
- `firmwareVersion`
- `deviceTime`
- `uptimeMs`
- `navigationSessionId`
- `occurrenceCount`

故障队列：

- 最大 64 条
- 文件上限 48 KiB
- LittleFS 持久化
- 临时文件、正式文件和备份文件切换
- 相同 `module + code` 的待发故障合并计数
- 联网后逐条补发
- 5–60 秒指数退避

已接入的初始化故障：

- 终端引导配置无效
- 持久存储初始化失败
- 扬声器初始化失败
- NFC 初始化失败
- 麦克风初始化失败

### 5.4 业务固件 OTA 安全框架

业务固件与 ESP-Hosted C6 固件更新分开管理。

已经实现的业务固件清单前置检查：

- 固件版本
- 硬件型号
- 最低版本
- HTTPS 下载 URL
- 1–8 MiB 固件大小范围
- 64 位十六进制 SHA-256
- 数字签名字段
- 强制/可选升级标记
- 设备 OTA 公钥是否已配置
- 版本号比较

当前为安全关闭策略：

- 缺少公钥：拒绝
- 缺少签名：拒绝
- 非 HTTPS：拒绝
- SHA-256 格式错误：拒绝
- 型号不匹配：拒绝
- 大小异常：拒绝

尚未实现：

- 签名密码学验证
- 镜像流式下载
- 下载过程 SHA-256
- `esp_ota` 双分区写入
- 首次启动确认
- 自动回滚
- 升级结果上报

没有后端清单、签名算法、公钥和硬件时，不应继续启用刷写。

## 6. 当前完整运行流程

### 6.1 启动流程

```text
屏幕/LVGL
→ 配置和 NVS
→ LittleFS 队列与音频缓存
→ 扬声器
→ Wi-Fi/ESP-Hosted
→ HTTPS 登录和配置
→ NFC
→ 麦克风/ASR
→ 心跳、队列补报和主循环
```

单个非关键模块初始化失败不会直接阻止其他模块运行，同时会写入结构化故障队列。

### 6.2 导航流程

```text
真实 NFC 或 ASR 文本
→ HTTPS 导航请求
→ 校验会话、步骤和路线
→ UI 显示脱敏用户和动态路线
→ 下载/校验当前步骤音频
→ 播放 WAV 或降级提示
→ 后续 NFC 推进
→ 上报 STARTED / STEP_REACHED
→ ARRIVED / COMPLETED
```

### 6.3 离线恢复顺序

当前主循环中：

1. SOS 优先补发。
2. 导航事件补发。
3. 结构化故障独立补发。
4. 心跳只发送最新状态。

所有业务事件均使用稳定 ID，要求后端实现幂等。

## 7. 安全与可靠性现状

### 已完成

- ESP32-P4 后端接口强制 HTTPS。
- 使用明确根 CA，不使用后端链路 `setInsecure()`。
- 禁止 HTTP 重定向。
- Token、密钥和 Wi-Fi 密码不进入业务日志。
- NFC UID 日志脱敏。
- API 响应最大 64 KiB。
- 路线最多 256 点、128 步。
- 单个音频最大 512 KiB，缓存最大 2 MiB。
- 导航、SOS 和故障队列均有限额。
- 配置先校验再替换最后有效快照。
- OTA 缺少安全条件时关闭。

### 已知安全缺口

讯飞 ASR WebSocket 当前仍使用：

```cpp
client.setInsecure();
```

该链路不是本项目后端，但正式部署前仍必须补充讯飞服务可信 CA 或可靠证书链校验。

### 生产环境还应启用

- Flash Encryption
- Secure Boot
- NVS Encryption
- 每台终端独立密钥
- 引导密钥轮换和吊销
- OTA 公钥安全写入与轮换
- 后端登录限流和审计

## 8. 已完成的检查

### 8.1 完整编译

环境：

- PlatformIO
- `esp32-p4`
- Arduino ESP32 3.3.8
- 16 MiB Flash 双 OTA 分区

最终结果：成功。

| 项目 | 结果 |
|---|---:|
| RAM | 94,136 / 327,680 字节，28.7% |
| 程序分区 | 2,181,110 / 6,553,600 字节，33.3% |
| `firmware.bin` | 2,233,824 字节 |
| `firmware.factory.bin` | 2,299,360 字节 |

唯一编译警告来自 Arduino ESP32 框架内部 `esp32-hal-spi.c` 的 `volatile` 限定，不是项目代码警告。

生成物：

- `C:\Users\AA\SmartSync_build\esp32-p4\firmware.bin`
- `C:\Users\AA\SmartSync_build\esp32-p4\firmware.factory.bin`
- `C:\Users\AA\SmartSync_build\esp32-p4\firmware.elf`

### 8.2 静态检查

- `git diff --check` 通过。
- 只有 Windows LF/CRLF 提示，无尾随空格或补丁格式错误。
- 未发现 `TEST-CONSOLE-NFC-01`。
- 未发现固定 `T001`、`no.12`、固定脱敏用户或“去洗手间”模拟路线。
- 未发现 Token、终端引导密钥或 Wi-Fi 密码串口输出。
- 后端 API JSON 只在网络层解析，UI 不直接解析后端响应。

### 8.3 存储容量检查

`default_16MB.csv` 当前分区：

| 分区 | 大小 |
|---|---:|
| app0 | 6.25 MiB |
| app1 | 6.25 MiB |
| LittleFS/SPIFFS | 3.375 MiB |
| coredump | 64 KiB |

主要存储限制：

| 内容 | 限制 |
|---|---:|
| 单个音频 | 512 KiB |
| 音频缓存总量 | 2 MiB |
| 导航事件 | 128 条 / 64 KiB |
| SOS | 32 条 / 16 KiB |
| 故障 | 64 条 / 48 KiB |

静态容量上限能够容纳当前缓存和队列设计，但文件系统磨损、断电原子性及满容量行为仍须实机验证。

## 9. 无硬件时无法完成的验证

以下内容不能通过编译或静态分析代替：

- 屏幕刷新、触摸坐标和长时间 LVGL 稳定性
- RC522 真实读卡距离、连续刷卡和防抖
- NFC 步骤推进与现场节点映射
- PDM 麦克风录音质量
- ES8311、功放、扬声器增益和 WAV 音质
- 播放过程中停止、重置和异常恢复
- ESP-Hosted C6 升级及 Wi-Fi 稳定性
- 弱网请求对 NFC/ASR 轮询的影响
- LittleFS 突然断电恢复
- 队列满载、长时间断网和闪存寿命
- SOS 连续点击和现场提示
- 双分区 OTA 首启确认与回滚
- Secure Boot、Flash/NVS Encryption

## 10. 需要继续补全的 ESP32-P4 内容

### P0：正式联调和上线前必须完成

1. 动态底图资源下载、哈希校验、原子切换与旧版本回滚。
2. 业务 OTA 签名验证、镜像下载、双分区写入、启动确认和回滚。
3. 替换讯飞 ASR 的 `setInsecure()`。
4. 让远程 `features` 真正禁用相应 UI/业务入口。
5. 让远程 `volume` 控制可验证的播放器增益。
6. 使用真实硬件完成启动、导航、SOS、断网、重启和长期运行测试。

### P1：建议完善

1. 将较慢的音频下载和后端请求迁移到独立 FreeRTOS 工作任务。
2. 增加可靠 MP3 解码器。
3. 根据医院名称、科室和指令字符集补齐动态中文字库。
4. 配置接口增加 `ETag/If-None-Match`。
5. 故障接口支持受限批量上报。
6. 增加地图和音频缓存的 LRU 元数据及存储水位保护。
7. 增加运行时看门狗、任务栈水位和崩溃摘要上报。

## 11. 与后端必须对齐的通用规则

### 11.1 响应格式

```json
{
  "code": "OK",
  "message": "",
  "data": {}
}
```

当前设备把以下情况视为 API 成功：

- HTTP 状态为 2xx
- `code` 为 `OK`、`200` 或空

业务失败必须返回稳定英文错误码。设备不能依赖中文错误信息做逻辑判断。

建议稳定错误码至少包括：

```text
TERMINAL_DISABLED
AUTH_FAILED
NFC_NOT_FOUND
NFC_DISABLED
DESTINATION_NOT_FOUND
ROUTE_NOT_FOUND
TERMINAL_NODE_MISMATCH
MAP_VERSION_UNSUPPORTED
RATE_LIMITED
```

### 11.2 幂等

| 业务 | 幂等字段 |
|---|---|
| 导航请求 | `requestId` |
| 导航事件 | `eventId` |
| SOS | `requestId` |
| 故障 | `eventId` |

重复请求应返回原处理结果或成功确认，不能产生重复会话、重复事件或重复报警。

### 11.3 HTTPS 和时间

- 所有业务接口和资源 URL 必须为 HTTPS。
- 后端证书链必须匹配设备内置根 CA。
- 不应要求设备跟随 HTTP 重定向。
- 后端应同时保存设备时间和服务器接收时间。
- 设备时间未同步时 `deviceTime` 可能为空，不能因此拒绝 SOS 或故障。

## 12. 后端接口契约

### 12.1 登录

`POST /api/auth/login`

请求：

```json
{
  "terminalCode": "T012",
  "secretKey": "provisioning-secret"
}
```

响应：

```json
{
  "code": "OK",
  "data": {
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
}
```

后端要求：

- 密钥哈希存储、轮换和吊销
- 终端启用/禁用状态
- 登录失败限流
- Token 有效期
- 终端只能访问自己的数据
- 登录审计

### 12.2 终端配置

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

后端要求：

- 根据 Token 自动识别终端
- `configVersion` 单调递增
- 发布、灰度、历史和回滚
- 修改审计
- 后续建议支持 ETag

### 12.3 NFC 导航

`POST /api/map/nfc-navigate`

```json
{
  "requestId": "uuid",
  "terminalCode": "T012",
  "currentNodeCode": "ENTRY",
  "nfcUid": "真实UID"
}
```

### 12.4 文本导航

`POST /api/map/text-navigate`

```json
{
  "requestId": "uuid",
  "terminalCode": "T012",
  "currentNodeCode": "ENTRY",
  "nfcUid": "可选",
  "text": "我想去一层洗手间"
}
```

### 12.5 两种导航的统一响应

```json
{
  "code": "OK",
  "data": {
    "navigationSessionId": "uuid",
    "user": {
      "maskedName": "张**"
    },
    "route": {
      "mapId": "HOSPITAL_A",
      "mapVersion": 7,
      "fromNodeCode": "ENTRY",
      "toNodeCode": "WC_01",
      "destinationName": "一层洗手间",
      "totalDistance": 36.5,
      "coordinateWidth": 600,
      "coordinateHeight": 600,
      "polyline": [
        {"x": 120, "y": 80},
        {"x": 180, "y": 80}
      ],
      "steps": [
        {
          "index": 0,
          "fromNodeCode": "ENTRY",
          "toNodeCode": "CORRIDOR_01",
          "nodeName": "一层走廊",
          "direction": "STRAIGHT",
          "instruction": "直行二十米",
          "distance": 20,
          "arrivalNfcUid": "下一节点卡UID",
          "audio": {
            "url": "https://...",
            "sha256": "64位十六进制",
            "size": 18342,
            "format": "wav",
            "expiresAt": "2026-07-30T11:00:00+08:00"
          }
        }
      ]
    }
  }
}
```

设备限制：

- `polyline` 最多 256 点
- `steps` 为 1–128 步
- 坐标不能超出坐标空间
- 必须返回 `navigationSessionId`
- 音频最大 512 KiB
- 当前正式播放请提供 WAV

### 12.6 导航事件

`POST /api/navigation/event`

```json
{
  "eventId": "uuid",
  "navigationSessionId": "uuid",
  "type": "STEP_REACHED",
  "stepIndex": 2,
  "nodeCode": "CORRIDOR_02",
  "deviceTime": "2026-07-30T10:00:00+08:00",
  "errorCode": ""
}
```

后端必须：

- 对 `eventId` 建唯一约束
- 支持 `STARTED/STEP_REACHED/ARRIVED/COMPLETED/CANCELLED/FAILED`
- 重复事件返回成功
- 保留原始事件审计
- 根据事件更新会话状态

### 12.7 SOS

`POST /api/emergency/report`

请求：

```json
{
  "requestId": "uuid",
  "terminalCode": "T012",
  "nodeCode": "ENTRY",
  "type": "SOS_BUTTON",
  "deviceTime": "2026-07-30T10:00:00+08:00",
  "nfcUid": "可选",
  "navigationSessionId": "可选"
}
```

响应：

```json
{
  "code": "OK",
  "data": {
    "reportId": "SOS-20260730-0001",
    "status": "REPORTED"
  }
}
```

后端必须：

- 对 `requestId` 唯一去重
- 重复请求返回原 `reportId`
- 支持 `REPORTED → ACKNOWLEDGED → PROCESSING → RESOLVED`
- 通知工作人员失败不能导致 SOS 入库整体失败

### 12.8 心跳

`POST /api/terminal/heartbeat`

请求：

```json
{
  "terminalCode": "T012",
  "nodeCode": "ENTRY",
  "network": {
    "ip": "192.168.1.8",
    "mac": "AA:BB:CC:DD:EE:FF",
    "wifiRssi": -58
  },
  "firmwareVersion": "3.0.0",
  "uptimeMs": 123456,
  "memory": {
    "freeHeap": 220000,
    "minimumFreeHeap": 180000,
    "psramSize": 33554432,
    "freePsram": 30000000
  },
  "filesystem": {
    "total": 3538944,
    "used": 120000
  },
  "hardware": {
    "nfcReady": true,
    "microphoneReady": true,
    "speakerReady": true
  },
  "navigation": {
    "state": "NAVIGATING",
    "sessionId": "uuid-or-empty"
  },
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

响应：

```json
{
  "code": "OK",
  "data": {
    "serverTime": "2026-07-30T10:00:00+08:00",
    "configVersion": 9,
    "mapVersion": 8,
    "firmwareVersion": "3.1.0",
    "commandsPending": false
  }
}
```

后端应使用接收时间更新 `lastSeenAt`，建议超过 3–4 个心跳周期判定离线。

### 12.9 结构化故障

当前固件路径：

`POST /api/terminal/fault`

请求：

```json
{
  "eventId": "uuid",
  "level": "ERROR",
  "module": "NFC",
  "code": "NFC_READER_INIT_FAILED",
  "message": "",
  "firmwareVersion": "3.0.0",
  "deviceTime": "2026-07-30T10:00:00+08:00",
  "uptimeMs": 1234,
  "navigationSessionId": "",
  "occurrenceCount": 3
}
```

后端必须：

- 确认最终使用单数 `/fault` 还是复数 `/faults`
- 对 `eventId` 幂等
- 单终端限流
- 按 `module + code` 聚合
- 保存首次及最后出现时间
- 建立告警处理和保留周期

### 12.10 地图资源接口：待后端定义

建议：

`GET /api/resource/map/manifest?mapId=HOSPITAL_A&version=8`

至少返回：

```json
{
  "mapId": "HOSPITAL_A",
  "version": 8,
  "format": "png",
  "width": 600,
  "height": 600,
  "url": "https://...",
  "size": 123456,
  "sha256": "..."
}
```

双方必须确认：

- PNG/JPEG/矢量子集中的最终格式
- 屏幕分辨率和坐标系
- 最大文件大小
- URL 有效期
- 旧版本保留和回滚
- 地图与路线版本不一致时的处理

### 12.11 业务固件 OTA：待后端定义

建议：

`POST /api/firmware/check`

请求：

```json
{
  "terminalCode": "T012",
  "hardwareModel": "ESP32-P4-SMARTSYNC",
  "currentVersion": "3.0.0"
}
```

响应：

```json
{
  "code": "OK",
  "data": {
    "version": "3.1.0",
    "hardwareModel": "ESP32-P4-SMARTSYNC",
    "minimumVersion": "3.0.0",
    "url": "https://...",
    "size": 2233824,
    "sha256": "...",
    "signature": "...",
    "mandatory": false
  }
}
```

双方必须书面对齐：

1. 签名算法。
2. 签名编码。
3. 签名覆盖的确切字节。
4. 设备内置公钥和轮换方式。
5. 灰度范围和升级时间窗。
6. 强制升级及最低允许版本规则。
7. Range/断点续传。
8. 首启健康确认条件。
9. 回滚时限。
10. 升级结果上报接口。

这些内容确认之前，设备 OTA 必须保持关闭。

## 13. 后端最小联调顺序

建议按以下顺序联调：

1. HTTPS、CA、登录和 401 重登。
2. 终端身份和配置快照。
3. NFC 导航与文本导航统一响应。
4. 完整步骤、`arrivalNfcUid` 和动态路线。
5. WAV 音频 HTTPS 下载、大小和 SHA-256。
6. 导航事件幂等和会话状态。
7. SOS 受理编号、断网补报和去重。
8. 心跳在线/离线和版本提示。
9. 故障聚合、限流和告警。
10. 地图资源版本同步。
11. 最后进行签名完整的业务 OTA 灰度测试。

## 14. 实机验收清单

拿到硬件后至少执行：

### 启动

- 冷启动、软重启、掉电重启
- 配置缺失、CA 缺失、Wi-Fi 缺失
- 各硬件模块断开后的降级

### 导航

- 有效/无效 NFC
- ASR 成功、失败、空文本
- 单步、多步、最大步骤路线
- 重复刷卡、未知卡、跳步刷卡
- 音频下载失败、哈希错误、超大文件
- 导航取消、到达和重启恢复

### 网络

- Wi-Fi 断开和重连
- DNS、TLS、超时、500、429
- Token 过期和 401
- 长时间断网后队列补发

### SOS

- 连续点击
- 断网点击
- 重启后补发
- 后端重复请求返回同一编号

### 存储

- 队列满载
- 音频缓存满载
- 写入期间突然断电
- 临时文件和备份恢复

### OTA

- 错误型号
- 错误大小
- 错误哈希
- 错误签名
- 下载中断
- 新固件启动失败
- 自动回滚和结果上报

## 15. 最终交付物

核心代码：

- `src/main.cpp`
- `src/network/backend_models.h`
- `src/network/http_client.h/.cpp`
- `src/network/backend_client.h/.cpp`
- `src/network/device_config_manager.h/.cpp`
- `src/network/resource_downloader.h/.cpp`
- `src/navigation/navigation_manager.h/.cpp`
- `src/storage/persistent_event_queue.h/.cpp`
- `src/diagnostics/device_health.h/.cpp`
- `src/diagnostics/fault_manager.h/.cpp`
- `src/diagnostics/runtime_identity.h`
- `src/ota/firmware_update_manager.h/.cpp`
- `src/private_config.example.h`

报告：

- `docs/ESP32P4_FULL_PHASE_REPORT.md`
- `docs/ESP32P4_PHASE3_REPORT.md`

固件：

- `C:\Users\AA\SmartSync_build\esp32-p4\firmware.bin`
- `C:\Users\AA\SmartSync_build\esp32-p4\firmware.factory.bin`

## 16. 最终判定

| 项目 | 当前状态 |
|---|---|
| 第一阶段核心业务代码 | 已完成 |
| 第二阶段导航闭环代码 | 基本完成 |
| 第三阶段运维代码 | 可独立完成部分已完成 |
| ESP32-P4 完整编译 | 通过 |
| 后端联调 | 未执行 |
| 实机验证 | 未执行 |
| 动态底图 | 待接口和资源格式 |
| MP3 | 待解码器 |
| 业务 OTA | 安全前置框架完成，刷写闭环待补 |
| 生产验收 | 尚未达到 |

当前最准确的项目结论是：

> ESP32-P4 三阶段代码改造和无硬件条件下可执行的检查已经完成。下一步应先完成后端接口对齐和联调，再拿硬件按本报告的验收清单验证；动态底图、ASR 证书、远程开关/音量和完整签名 OTA 是上线前必须补齐的关键项。
