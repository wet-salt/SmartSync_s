# SmartSync 智环引诊项目 — 经验与教训（agents 备忘）

> 本文档记录本项目开发/配置过程中踩过的坑与解决方案，供未来 agent 参考，避免重复犯错。
> 适用于：ESP32-P4 + PlatformIO（pioarduino 分支）+ LVGL 9 + Arduino 框架。

---

## 0. 项目结构（极易混淆！）

- 本工作区根目录 = `d:\智环引诊\SmartSync_s-main`，**项目文件（`platformio.ini`、`src/`、`.pio/`）直接位于根目录**。
- ⚠️ 曾存在一个**嵌套旧目录** `d:\智环引诊\SmartSync_s-main\SmartSync_s-main\`（项目移动前的残留），现只剩空 `src/`。**不要在其中创建/修改任何文件**，也不要在工具里把它当项目根。
- `agents.md` 位于工作区根目录。
- 项目移动后，PlatformIO 扩展的会话状态可能仍缓存旧项目路径（见 §4.5），这是"头文件打不开"反复出现的根源。

## 1. IntelliSense / c_cpp_properties.json（"头文件无法打开"）

- cpptools 只读取**工作区根目录** `.vscode/c_cpp_properties.json`。
- 该文件由 PlatformIO 扩展**自动生成**，手动改完会被再次覆盖。要修就从**根源**修（§4.5），不要和扩展抢着改文件。
- 常见症状：`main.cpp` 里 `#include "xxx.h"` 报 `无法打开 源 文件`，或整文件报 `#include errors detected`。
- **权威生成方式**：
  - 命令：`pio project metadata --json-output` → 解析 `includes`（分组 build/compatlib/toolchain）、`defines`、`cxx_path`，据此生成 `c_cpp_properties.json`。
  - 本机典型规模：约 380 个 include 路径；编译器 = `~/.platformio/packages/toolchain-riscv32-esp/bin/riscv32-esp-elf-g++.exe`。
  - 过滤掉不存在的路径（`Test-Path`），避免 cpptools 报 `无法找到`。
- **备选**：直接运行 VS Code 命令 `platformio-ide.rebuildProjectIndex`，让扩展重新识别项目根并重新生成配置。
- **排查顺序**：
  1. 看磁盘上 `.vscode/c_cpp_properties.json` 实际内容（是否被扩展覆盖成旧路径）。
  2. 磁盘正确但编辑器仍报错 = **语言服务器缓存** → 重载窗口（命令 `Developer: Reload Window`）清缓存。
  3. 若报错只出现在 c_cpp_properties.json 自身行上，多半是残留缓存，磁盘内容通常是对的。

## 2. PlatformIO CLI 要点

- `pio` / `platformio` **不在 PATH**，必须用完整路径：
  `$env:USERPROFILE\.platformio\penv\Scripts\platformio.exe`
- 常用命令：
  - `...platformio.exe pkg install` —— 安装 `platformio.ini` 声明的平台/框架/工具链/库
  - `...platformio.exe run` —— 编译
  - `...platformio.exe run -t upload` —— 烧录（upload_port=COM3）
  - `...platformio.exe run -v` —— 编译时可能不打印完整命令，抓 `-I` 请改用 `project metadata`
  - `...platformio.exe project metadata --json-output` —— 导出 IntelliSense 元数据
    ⚠️ 项目刚移动后此命令可能因 LDF 扫描卡住（>5 分钟），此时改走 `rebuildProjectIndex`。

## 3. 网络 / 代理（本机 VPN 环境）

- GitHub 直连不可达，需开 VPN；VPN = **系统代理 `127.0.0.1:7890`**。
- **PowerShell `Invoke-WebRequest` 走系统代理可用**；**`curl.exe` 不走系统代理，必须显式 `--proxy http://127.0.0.1:7890`**。
- 无需 VPN 也可达：Gitee、`api.registry.platformio.org`（PlatformIO 库仓库——即使 GitHub 被墙，`lib_deps` 也能装）。
- 判断连通性：`Invoke-WebRequest -Uri https://github.com -TimeoutSec 10`，200 即可。

## 4. PlatformIO 平台安装（ESP32-P4）踩坑清单

### 4.1 Windows 长路径（MAX_PATH 260）→ 解压失败
- 现象：`pkg install` 报 `FileNotFoundError: ...\connectedhomeip\...\camera-av-settings-user-level-management-server.h`（`esp32-core-3.3.11-libs.tar.xz` 内部路径 >260 字符）。
- 根因：本机 `HKLM\...\FileSystem\LongPathsEnabled = 0`（改它需管理员+重启），PlatformIO 自带 Python tarfile 不支持长路径。
- **解决**：用 Windows 自带 `tar.exe`（=bsdtar，支持长路径）手动解压：
  `tar -xf <libs.tar.xz> -C <dest>`
- 备注：`7z` 未安装；`curl` 在此环境专用于代理下载。

### 4.2 大文件下载被截断（静默损坏）
- 现象：`Invoke-WebRequest` 下载 298.7MB 的文件只写到 272MB；尾部库文件损坏（`riscv32-esp-elf-ar t` 报 `malformed archive`）。
- 排查：`Invoke-WebRequest -Method Head` 拿 `Content-Length` 与本地文件对比。
- **解决**：断点续传补齐：
  `curl.exe --proxy http://127.0.0.1:7890 -L -C - -o <file> <url>`
- 经验：**下载大文件后务必校验大小**，不要只看"下载完成"。

### 4.3 手动放置包 → 需补清单文件
- 手动解压的包 PlatformIO 不识别，需在包根目录补：
  - `package.json`（含 `name` / `version`，如 3.3.11）
  - `.piopm`：`{"type":"tool","name":"framework-arduinoespressif32-libs","version":"3.3.11","spec":{"owner":"espressif","id":null,"name":"...","requirements":null,"uri":"<下载URL>"}}`
- 缺失时报：`MissingPackageManifestError: Could not find one of 'package.json' manifest files in the package`。

### 4.4 包目录结构（顶层前缀）
- libs 包解压后顶层是 `esp32-arduino-libs/`，**必须去掉这一层**：`esp32p4_es` 等需直接位于包根目录（构建脚本查找 `esp32p4_es\pioarduino-build.py`）。
- 否则构建报：`missing SConscript file '...esp32p4_es\pioarduino-build.py'`。
- 去掉前缀：`Get-ChildItem "$pkg\esp32-arduino-libs" | Move-Item -Destination $pkg -Force` 再删空目录。

### 4.5 ⭐ 项目移动后，扩展会用旧路径覆盖配置（最容易反复踩）
- **现象**：把项目移到工作区根后，PlatformIO 扩展重新生成 `c_cpp_properties.json` 时，项目路径仍写成旧嵌套位置（如 `.../SmartSync_s-main/SmartSync_s-main/src/...`），导致所有项目头文件又打不开。
- **根因**：扩展会话状态缓存了移动前的项目根。
- **正确修法**（顺序）：
  1. 先确认项目根 = 工作区根（`platformio.ini` 在根目录）。
  2. 运行 `platformio-ide.rebuildProjectIndex` 让扩展重新识别项目根。
  3. 若磁盘文件仍旧，再手动/脚本替换前缀并**重载窗口**清缓存。
- **不要**只手动改文件（扩展会再次覆盖）——必须让扩展自己重新生成。

## 5. 烧录与 UI（用户常问）

- PlatformIO 把 `src/` 下**全部**源文件 + 库链接成**单个** `firmware.bin`；烧录不是"只烧 main.cpp"，UI 代码都在固件里。
- 启动流程：`setup()` → `lvgl_sw_rotation()`（初始化 JD9365 MIPI-DSI 屏 + LVGL + 800×1280→1280×800 旋转）→ `ui_init()`（构建 UI 并 `lv_scr_load`）→ `ui_set_state_idle()`。**上电即显示待机 UI**。
- 编译产物：`.pio\build\esp32-p4\firmware.bin`；烧录：`pio run -t upload`。
- UI 不显示的排查：屏幕排线/引脚（`pins_config.h`）→ 背光 GPIO23 → 串口 `my_trace(...)` 日志定位。

## 6. 关键路径速查

| 项 | 路径 |
|---|---|
| 平台 | `~/.platformio/platforms/espressif32`（pioarduino 55.03.311，板卡 `esp32-p4.json`） |
| Arduino 框架 | `~/.platformio/packages/framework-arduinoespressif32`（3.3.11，含 `ESP_HostedOTA`、`cores/esp32` 共享 core、`variants/esp32p4`） |
| 预编译库 | `~/.platformio/packages/framework-arduinoespressif32-libs`（`esp32p4_es/include/...` 各组件头） |
| RISC-V 工具链 | `~/.platformio/packages/toolchain-riscv32-esp`（gcc = `bin/riscv32-esp-elf-g++.exe`） |
| 库依赖 | `.pio/libdeps/esp32-p4/{lvgl,MFRC522,ArduinoJson}` |

## 7. platformio.ini 注意事项

- **不要写机器特定绝对路径**（曾误留 `build_dir = C:/Users/AA/...`，指向另一台电脑）。
- `build_flags` 需覆盖全部 src 子目录：`-I . -I src -I src/include -I src/lcd -I src/touch -I src/network -I src/voice -I src/ui -I src/audio -I src/lvgl`。
- `build_src_filter = +<**/*.c> +<**/*.cpp>` 保证递归编译 src 下所有层级。
