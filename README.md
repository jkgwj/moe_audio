# moe_audio

[![License: Apache-2.0](https://img.shields.io/badge/License-Apache_2.0-blue.svg)](LICENSE)
[![C++17](https://img.shields.io/badge/C%2B%2B-17-blue.svg)]()
[![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux%20%7C%20macOS-lightgrey.svg)]()

**moe_audio** 是一个基于 SDL3 多音频流模型与 miniaudio 解码器的 C++17 音频引擎，面向游戏、多媒体应用和需要多路并发音频的桌面程序。

它提供 32 路独立播放通道、流式预取、资源清单与懒加载、实时音效链、随机跳转、系统级挂起，以及一套纯 C 的跨语言门面接口。

## 目录

- [特性](#特性)
- [架构](#架构)
  - [分层](#分层)
  - [核心组件](#核心组件)
  - [数据流](#数据流)
- [线程模型](#线程模型)
- [构建](#构建)
  - [环境要求](#环境要求)
  - [获取源码](#获取源码)
  - [构建](#构建-1)
  - [CMake 选项](#cmake-选项)
  - [集成到你的项目](#集成到你的项目)
- [快速开始](#快速开始)
  - [C++](#c)
  - [C API](#c-api)
- [资源清单](#资源清单)
- [API 使用模型](#api-使用模型)
  - [key 与 channel](#key-与-channel)
  - [时间与进度](#时间与进度)
  - [音效](#音效)
  - [同步回调](#同步回调)
- [跨语言绑定与移植注意事项](#跨语言绑定与移植注意事项)
- [测试](#测试)
- [目录结构](#目录结构)
- [第三方依赖与致谢](#第三方依赖与致谢)
  - [直接依赖](#直接依赖)
  - [MoePack 的传递依赖](#moepack-的传递依赖)
  - [其他](#其他)
- [许可证](#许可证)

---

## 特性

- **32 路独立播放通道**：每路通道拥有独立的播放源、音效链、音量与播放状态，由 SDL3 统一混音输出。
- **多种数据源**：内存 PCM、文件流、封包流、网络流、程序化生成音频。
- **流式播放与预取**：长音频边解码边播放；解码/解密封装在独立的预取线程中，音频线程只做无锁取数。
- **实时音效**：回声、混响、低通、高通、淡入/淡出，支持单键、指定通道、全局混音后三级作用域，另提供混音后 DSP 回调。
- **资源清单**：JSON 清单批量注册资源，支持常驻、懒加载、手动管理三种模式，以及基于计时器的缓存淘汰。
- **资源热更新**：运行期替换资源清单；软更新保留设备/命令线程，硬更新重建设备与线程；支持坏清单零影响与常驻资源自动重载。
- **可插拔封包格式**：通过 `IPackProvider` / `IPackStreamReader` 接入自定义封包或加密容器，引擎核心不依赖具体格式。
- **随机跳转（seek）**：支持 Playing/Paused 通道跳转；`get_position_ms` 提供随 seek 跳变、随循环回绕的播放进度。
- **系统级挂起**：暂停整个音频设备而保留所有通道状态，适合宿主进入后台或丢失音频焦点时使用。
- **完整 C API**：`moe_audio_c.h` 为纯 C 头文件，可供 JNI、C#、Rust 等具备 C FFI 能力的语言绑定。
- **音频格式**：MP3、FLAC、WAV、Ogg Vorbis，以及通过封包层解出的音频数据；解码由 miniaudio 完成，输出格式为 F32。

---

## 架构

### 分层

```
┌──────────────────────────────────────────────────────────┐
│  门面层        C++: moe_audio.h / audio_api.h            │
│                C  : moe_audio_c.h                        │
├──────────────────────────────────────────────────────────┤
│  引擎层        AudioEngine                               │
│                32 × AudioChannel                         │
│                  ├─ IPlaybackSource                      │
│                  ├─ EffectChain                          │
│                  └─ SDL_AudioStream                      │
│                命令线程 / 设备状态机 / 全局音效 / PostMix │
├──────────────────────────────────────────────────────────┤
│  资源层        AudioDataManager                          │
│                清单解析 / 缓存 / 懒加载 / 淘汰 / 重采样   │
│                MOE_Decoder (miniaudio)                   │
├──────────────────────────────────────────────────────────┤
│  数据层        AudioBase                                 │
│                PCM / FileStream / PackagedStream         │
│                NetworkStream / Generated                 │
├──────────────────────────────────────────────────────────┤
│  封包层        PackRegistry / IPackProvider              │
│                内置 moepack 适配器（可编译裁剪）          │
└──────────────────────────────────────────────────────────┘
```

### 核心组件

| 组件 | 职责 |
|------|------|
| `MoeAudio` | 模块入口：加载清单、创建引擎与资源管理器、注册封包格式、统一释放 |
| `AudioEngine` | 32 路通道、异步命令、设备状态、全局音效与混音后回调 |
| `AudioChannel` | 单路播放源、音效链、音量、循环与播放状态 |
| `AudioDataManager` | 资源注册、缓存、懒加载、解码、重采样与过期淘汰 |
| `PackRegistry` | 封包格式注册表；`moe` 为内置格式，可替换或扩展 |
| `AudioBase` | 所有数据源的统一抽象；`StreamAudioData` 为其流式子类 |

### 数据流

```
宿主 API
   │  key 维度命令
   ▼
命令线程 ──► 通道装配 ──► IPlaybackSource
                              │
              ┌───────────────┴────────────────┐
              │ 流式源                          │ PCM 源
              ▼                                 ▼
      预取线程（解码/解密）              内存 PCM 直读
              │ 无锁环形缓冲                     │
              └───────────────┬────────────────┘
                              ▼
                     SDL 音频线程
                     ├─ 通道音效链
                     ├─ 多路混音
                     ├─ 全局音效 / PostMix
                     └─ 同步回调
                              │
                              ▼
                         音频设备
```

---

## 线程模型

引擎管理的线程数为 **2 + N**（不含 SDL 驱动内部线程），其中 N 为当前活跃的流式通道数（0..32）；PCM 通道不创建预取线程。

| 线程 | 数量 | 负责 | 约束 |
|------|------|------|------|
| 宿主调用线程 | 由宿主决定 | 调用同步 API、查询状态、注册回调 | 无特殊限制 |
| 命令线程 | 1 | key 维度的播放/停止/暂停/音量/循环/seek 命令；设备状态自愈；seek 超时轮询；资源淘汰执行 | 引擎内部线程，宿主不直接接触 |
| SDL 音频线程 | 1 | 32 路流回调、混音、音效处理、同步回调、PostMix | **禁止阻塞、加锁、磁盘/网络 IO、设备级与生命周期调用** |
| 流预取线程 | 每个活跃流式通道 1 个 | 阻塞式读取/解码/解密，写入 SPSC 无锁环形缓冲 | 与音频线程不共享锁；seek 由命令线程协调 |

关键规则：

- **音频回调必须轻量**。在 `add_sync_callback` / PostMix 回调中执行重活会导致优先级反转、输出欠载甚至设备丢失。
- 音频线程内禁止调用设备级或生命周期函数（`suspend/resume`、`free` 等）；C API 会返回 `MOE_AUDIO_ERR_WRONG_THREAD`。
- **key 维度的走带命令是异步的**：返回成功只表示命令已入队，通常约 10ms 内执行，立即查询可能仍是旧值。需要确定性时序时使用通道维度接口。
- **通道维度接口在调用者线程同步执行**，适合混音主控路径。
- `moe_audio_update()` / `AudioDataManager::update()` 必须由**固定单线程**周期调用，用于驱动资源淘汰；不需要淘汰时可以不调用。
- **热更新是生命周期级独占操作**：`moe_audio_reload_registry` / `moe_audio_restart_and_reload` 同步阻塞，执行期间其他线程的 C 调用返回 `MOE_AUDIO_ERR_NOT_INITIALIZED`，`update` 返回 OK 跳过。调用方应保证没有其他线程正在使用音频接口。

---

## 构建

### 环境要求

- CMake **3.26+**
- 支持 C++17 的编译器（MSVC 2019+、GCC 8+、Clang 7+）
- SDL3、miniaudio、spdlog、nlohmann/json（均以子模块内置）

完整构建（启用内置 MoePack 封包适配器）还需要：

- Vulkan SDK
- zstd
- libsodium

这些依赖由 MoePack 子模块引入，推荐通过 vcpkg 安装。

### 获取源码

```bash
git clone --recursive https://github.com/jkgwj/moe_audio.git
cd moe_audio
```

如果克隆时没有加 `--recursive`：

```bash
git submodule update --init --recursive
```

### 构建

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

如果只需要核心播放能力、不播放 `.moe` 封包资源，可跳过 MoePack 及其重型依赖：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DMOE_AUDIO_ENABLE_MOEPACK=OFF \
  -DMOE_AUDIO_BUNDLED_MOEPACK=OFF \
  -DMOE_BUILD_STATIC=ON
cmake --build build --config Release
```

构建产物输出到：

- `bin/<Config>/`：可执行文件与共享库
- `bin/lib/<Config>/`：静态库

构建测试时，如果存在 `res/` 目录，测试资源会被同步到可执行文件输出目录。

### CMake 选项

| 选项 | 默认 | 说明 |
|------|------|------|
| `MOE_AUDIO_BUNDLED_SDL3` | ON | 使用内置 SDL3 子模块 |
| `MOE_AUDIO_BUNDLED_MOEPACK` | ON | 使用内置 MoePack 子模块 |
| `MOE_AUDIO_BUNDLED_SPDLOG` | ON | 使用内置 spdlog |
| `MOE_AUDIO_BUNDLED_JSON` | ON | 使用内置 nlohmann/json |
| `MOE_AUDIO_BUNDLED_LL_MOE_LOG` | ON | 使用内置日志库 |
| `MOE_AUDIO_BUNDLED_TIMER` | ON | 使用内置计时器库 |
| `MOE_AUDIO_ENABLE_MOEPACK` | ON | 编译内置 `moe` 封包适配器 |
| `MOE_AUDIO_BUILD_TESTS` | ON | 构建测试可执行文件 |

`MOE_AUDIO_BUNDLED_*` 设为 `OFF` 时，由上层项目负责提供对应依赖的 CMake target 和头文件路径。

### 集成到你的项目

moe_audio 以顶层 CMake 工程构建。构建完成后：

- 将 `include/` 加入头文件搜索路径；`LL_MOE_LOG.h` 位于 `include/ll_moe_log/`。
- 链接 `bin/lib/<Config>/` 下生成的 moe_audio 库。
- 公共头文件依赖 SDL3。使用内置依赖时，还需加入 `libs/SDL3/include` 等第三方头文件路径，具体见根 `CMakeLists.txt`。

---

## 快速开始

### C++

```cpp
#include "moe_audio.h"
#include "LL_MOE_LOG.h"
#include <SDL3/SDL.h>

int main() {
    // 1. 日志初始化：进程内只调用一次，必须先于任何库调用
    LL_M::LL_MOE_LOG::LL_MOE_Init();

    // 2. SDL 初始化：引擎依赖 SDL3 音频设备
    if (!SDL_Init(SDL_INIT_AUDIO)) {
        return 1;
    }

    // 3. 加载资源清单（路径相对于进程工作目录解析）
    AudioEngine* engine = MoeAudio::Init("res/audio_manifest.json");
    if (!engine || engine->get_sample_rate() == 0) {
        MoeAudio::Free();
        SDL_Quit();
        return 1;
    }

    // 4. 播放。key 维度命令是异步的：返回不代表已经开播
    engine->Play_ex("bgm_01", -1);                 // -1 = 无限循环
    engine->set_volume("bgm_01", 0.6f);
    engine->add_effect("bgm_01", std::make_unique<EchoEffect>(250.0f, 0.35f));

    // 5. 查询与进度
    int64_t position_ms = engine->get_position_ms("bgm_01");  // 当前播放位置
    int64_t elapsed_ms  = engine->get_time_ms("bgm_01");      // 自 Play 起累计，seek 不重置

    (void)position_ms;
    (void)elapsed_ms;

    // 6. 淡出并停止
    engine->fade_out("bgm_01", 1000);

    // 7. 释放。顺序固定：先引擎/模块，再 SDL
    MoeAudio::Free();
    SDL_Quit();
    return 0;
}
```

### C API

C API 面向绑定层。日志与 SDL 的初始化由绑定层在进入 C API 前完成：

```c
#include "moe_audio_c.h"

/* 绑定层（C++ 编译单元）在进入 C API 前完成：
 *   LL_M::LL_MOE_LOG::LL_MOE_Init();
 *   SDL_Init(SDL_INIT_AUDIO);
 */

int main(void) {
    if (moe_audio_init("res/audio_manifest.json", NULL) != MOE_AUDIO_OK) {
        return 1;
    }

    moe_audio_play("bgm_01", -1);

    int64_t position_ms = 0;
    if (moe_audio_get_position_ms("bgm_01", &position_ms) != MOE_AUDIO_OK) {
        /* 查询失败，细节见 moe_audio_get_last_error() */
    }

    moe_audio_fade_out("bgm_01", 1000);
    moe_audio_free();
    return 0;
}
```

C API 的约定：

- 生命周期与操作类函数返回 `moe_audio_result`；状态、布尔与数值查询返回对应类型。失败细节由线程局部的 `moe_audio_get_last_error()` 提供。
- 字符串统一为 UTF-8、以 NUL 结尾。
- 回调是“函数指针 + `void* userdata`”，不跨越 C++ 异常和 STL 容器。
- 热更新：`moe_audio_reload_registry`（保留设备）与 `moe_audio_restart_and_reload`（重建设备）；清单路径传 `NULL` 复用上次成功路径。硬更新失败后需重新 `moe_audio_init`。
- 跨语言场景应始终以 C API 为稳定边界，C++ 接口不承诺 ABI 稳定。

---

## 资源清单

`audio_manifest.json` 描述资源键、文件与数据源类型：

```json
{
  "base_path": "res/bgm/",
  "resources": {
    "pinned": [
      { "key": "ui_click", "file": "ui_click.mp3", "type": "PCM" }
    ],
    "lazy": [
      { "key": "bgm_01", "file": "1.mp3", "type": "FileStream" },
      { "key": "voice_01", "file": "voice.moe", "type": "PackagedStream", "pack": "moe" }
    ]
  }
}
```

- `base_path + file` 组成实际文件路径，相对路径相对于进程工作目录解析。
- `type`：`PCM`、`FileStream`、`PackagedStream`、`NetworkStream`、`Generated`。
- `pack`：封包格式标识，省略表示普通音频文件。
- `key` 写数字等价于其十进制字符串（`"key": 2` 与 `"key": "2"` 等价）。
- `pinned` 资源在初始化时预加载；`lazy` 资源在首次播放时加载；`manual` 由宿主完全控制加载时机。

接入自定义封包格式：

```cpp
class MyPackProvider : public IPackProvider { /* ... */ };
class MyPackReader  : public IPackStreamReader { /* ... */ };

MoeAudio::RegisterPackProvider(std::make_unique<MyPackProvider>());
// 清单中写 "pack": "mypack"
```

---

## API 使用模型

### key 与 channel

引擎同时提供两个维度的接口：

| 维度 | 含义 | 典型用途 | 执行方式 |
|------|------|----------|----------|
| **key** | 逻辑资源标识，对应清单中的一条记录 | 业务层播放/停止某个音频 | 走带命令异步；查询同步 |
| **channel** | 固定混音槽位，范围 0..31 | 需要确定性通道、音量、音效控制 | 同步执行 |

- key 维度播放会自动分配空闲通道；通道被占用时不会抢占，而是寻找其他空闲通道。
- 指定通道播放会覆盖该通道当前的播放内容。
- 需要严格区分“谁占用了哪一路”时，使用 `play_on_channel` 及通道维度接口。

### 时间与进度

| 接口 | 语义 |
|------|------|
| `get_position_ms` | 当前轮内的播放位置，seek 后跳到目标，循环时回绕。UI 进度条应使用它 |
| `get_position` | 当前播放帧位置（设备采样率下的帧） |
| `get_time_ms` | 自 Play 起累计的播放时长，seek 不重置，循环持续累加 |
| `get_duration_ms` | 资源总时长 |

设备采样率通过 `get_sample_rate()` / `moe_audio_get_sample_rate()` 获取；除网络流按其自身格式输出外，资源在加载或打开时会重采样到该采样率。

### 音效

音效可挂接在三个作用域：

- **key**：作用于该 key 当前所在通道；key 未播放时不生效（C API 返回 `NOT_PLAYING`）。
- **channel**：作用于指定通道；通道未播放时音效保留，下次播放生效。
- **global**：作用于所有通道混音后的总线。

音效变更立即返回，最迟在下一个音频缓冲边界生效。另可通过 `set_postmix_callback` / `moe_audio_set_postmix_handler` 注册自定义混音后 DSP。

### 同步回调

`add_sync_callback` 支持两种回调：

- `ms >= 0`：播放到指定毫秒时触发；
- `ms < 0`：播放结束或停止时触发。

回调应在 Play 之前注册，并在 SDL 音频线程执行，必须保持轻量。

---

## 跨语言绑定与移植注意事项

1. **初始化顺序**：日志 → SDL → 引擎。
   - 日志：`LL_M::LL_MOE_LOG::LL_MOE_Init()`，进程内只调用一次，必须先于任何会产生日志的库调用。
   - SDL：`SDL_Init(SDL_INIT_AUDIO)` 必须早于 `MoeAudio::Init()` / `moe_audio_init()`。
   - 释放顺序相反：`MoeAudio::Free()` / `moe_audio_free()` 之后才调用 `SDL_Quit()`。
   - `Free` 后可以再次 `Init`：音频设备与命令线程会重新创建；硬更新失败后也通过 `Init` 恢复（解包口令需重新传入）。

2. **日志初始化是宿主责任**。当前日志接口位于 C++ 侧；纯 C 宿主需要在绑定层（一个 C++ 编译单元）中完成一次初始化，再进入 C API。不要在每帧或每次初始化时重复调用。

3. **不要从音频回调中调用重操作**。同步回调与 PostMix 运行在 SDL 音频线程；设备级、生命周期、阻塞 IO 和锁都不允许。跨线程的重活应投递回宿主线程。

4. **key 维度命令是异步的**。`play` 返回 `MOE_AUDIO_OK` 只代表命令已接受，不是“已经开始播放”。需要立即确定状态时，使用通道维度接口或轮询查询。

5. **`update` 只能由固定单线程调用**。它驱动资源淘汰计时器；无淘汰需求可以不调用。

6. **资源路径必须是真实文件系统路径**。清单中的 `base_path` 与 `file` 拼接后直接交给文件系统；沙箱或资源包宿主需要先定位/解压文件，再生成清单。

7. **不要假设源文件采样率**。引擎以设备实际采样率为准，常规资源在加载/打开时重采样（网络流例外）；查询进度时使用引擎返回的毫秒接口，不要自行按源文件采样率换算。

8. **跨语言以 C API 为边界**。C++ 头文件暴露 STL 类型与类布局，不承诺 ABI 稳定；共享库消费方在 Windows 下由头文件自动走 `dllimport`，静态库消费方需定义 `MOE_AUDIO_STATIC`。

9. **热更新与播放互斥**。软更新会强制停止全部播放并清空缓存/音效/postmix；硬更新还会重建音频设备。两者都是同步阻塞操作，应在加载界面或主线程调用，并确保其他线程没有正在使用音频接口。清单先解析后销毁：解析失败时现有状态不变。

---

## 测试

仓库包含以下测试可执行文件：

| 目标 | 验证内容 |
|------|----------|
| `moe_audio_test` | 音效全序列聆听示例 |
| `moe_audio_c_smoke` | C API 全链路冒烟、线程门禁、挂起/恢复 |
| `moe_audio_eviction_test` | 资源淘汰与通道写者串行化 |
| `moe_audio_seek_test` | 随机跳转、位置换算与 seek 语义 |
| `moe_audio_resample_test` | 源采样率到设备采样率的重采样 |
| `moe_audio_prefetch_test` | 预取引擎的 drain / seek / loop / underrun |
| `moe_audio_reload_test` | 软/硬热更新、坏清单零影响、路径复用、挂起态、并发 update、队列灌满、音频线程门禁、Free 后重新 Init |

测试需要本地 `res/` 目录中的清单与音频资源，并通过默认音频设备播放。请在项目根目录运行测试，或让 IDE 将工作目录设为项目根目录。

---

## 目录结构

```
moe_audio/
├── include/          公开头文件（core / data / engine / resource / pack）
├── src/              实现，与 include 镜像
├── test/             测试可执行文件
├── libs/             第三方依赖子模块
├── res/              本地测试资源（不参与库本身构建）
└── CMakeLists.txt
```

---

## 第三方依赖与致谢

moe_audio 构建于以下开源项目之上，感谢其作者与贡献者。

### 直接依赖

| 项目 | 用途 | 许可证 | 链接 |
|------|------|--------|------|
| SDL3 | 音频设备、音频流与混音 | zlib | [github.com/libsdl-org/SDL](https://github.com/libsdl-org/SDL) |
| miniaudio | 音频解码（MP3 / FLAC / WAV 等） | Public Domain / MIT-0 | [github.com/mackron/miniaudio](https://github.com/mackron/miniaudio) |
| spdlog | 日志 | MIT | [github.com/gabime/spdlog](https://github.com/gabime/spdlog) |
| nlohmann/json | 资源清单解析 | MIT | [github.com/nlohmann/json](https://github.com/nlohmann/json) |
| MoePack | `.moe` 封包/加密格式与流式解包 | Apache-2.0 | [github.com/jkgwj/MoePack_tool](https://github.com/jkgwj/MoePack_tool) |

### MoePack 的传递依赖

启用 `MOE_AUDIO_ENABLE_MOEPACK` 时，以下组件由 MoePack 子模块引入：

| 项目 | 用途 | 许可证 | 链接 |
|------|------|--------|------|
| KTX-Software | KTX2 纹理容器（MoePack 内部） | Apache-2.0 | [github.com/KhronosGroup/KTX-Software](https://github.com/KhronosGroup/KTX-Software) |
| stb | 图像/音频辅助头文件 | Public Domain / MIT | [github.com/nothings/stb](https://github.com/nothings/stb) |
| zstd | 压缩 | BSD-3-Clause / GPL-2.0 | [github.com/facebook/zstd](https://github.com/facebook/zstd) |
| libsodium | 加密原语 | ISC | [github.com/jedisct1/libsodium](https://github.com/jedisct1/libsodium) |

### 其他

- `stb_vorbis`（Ogg Vorbis 解码）随 miniaudio 的 `extras/` 一同分发，许可证为 Public Domain / MIT。
- `ll_moe_log` 与 `timer` 为本仓库内置模块，随本仓库一同发布。
- 各依赖的完整许可证文本位于 `libs/<name>/` 对应目录中；分发二进制时请一并保留这些许可证文件。

---

## 许可证

本项目采用 [Apache License 2.0](LICENSE) 发布。

Copyright 2026 jkgwj。完整版权与归属信息见 [NOTICE](NOTICE)。
