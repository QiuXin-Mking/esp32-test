# ESP32-C3 AS5600 Wi-Fi 采集系统设计

## 1. 文档状态

- 状态：已批准方案 A，待实施
- 目标硬件：ESP32-C3 Super Mini、AS5600、RK3588
- ESP32-C3 采样频率：300 Hz
- 时间同步目标：ESP32-C3 采样时间戳相对 RK3588 误差不超过 ±1 ms
- 传输策略：UDP 实时优先，允许极少量丢包，不重传过期数据
- 存储策略：RK3588 持续保存全部样本

## 2. 系统目标

1. ESP32-C3 通过 I²C 读取 AS5600 磁编码器。
2. ESP32-C3 以固定 300 Hz 产生带时间戳的样本。
3. ESP32-C3 连接 RK3588 提供的 Wi-Fi 热点。
4. ESP32-C3 将样本通过 UDP 发送至 RK3588。
5. RK3588 持续接收、校验并保存全部收到的样本。
6. RK3588 统计采样率、包率、丢包、乱序、重复包、同步质量和磁铁状态。
7. ESP32-C3 与 RK3588 进行双向时间同步，达到 ±1 ms 的验收目标。

## 3. 非目标

1. 实时链路不重传已经过期的 UDP 数据。
2. 第一版不实现云端上传、网页界面或数据库。
3. 第一版不自动删除历史采集文件。
4. 不以 UDP 到达 RK3588 的时间代替 ESP32-C3 的实际采样时间。
5. 普通 Wi-Fi 不提供硬件级 PTP 保证；±1 ms 通过软件同步与测量验证。

## 4. 已发现的运行环境

### 4.1 ESP32-C3

- 板卡定义：`esp32:esp32:esp32c3`
- Arduino ESP32 Core：3.3.11
- AS5600 SDA：GPIO4
- AS5600 SCL：GPIO5
- I²C 地址：`0x36`
- I²C 频率：400 kHz
- USB CDC：启用

### 4.2 RK3588

- 地址：`192.168.100.200`，用于 SSH 管理
- 系统：Debian 11
- 内核：Linux 5.10.160
- 热点接口：`wlan0`
- 热点地址：`10.42.0.1/24`
- 热点 SSID：`Hotspot-lubancat`
- 热点由 NetworkManager 管理并已运行
- DHCP/DNS 已运行
- NTP 服务已监听 `10.42.0.1:123`
- Python 3.9 与 GCC 可用

热点密码属于敏感配置，不写入本文档、终端日志或聊天输出。

## 5. 系统上下文

```mermaid
flowchart LR
    Magnet["旋转磁铁"] --> AS5600["AS5600 磁编码器"]
    AS5600 -->|"I²C 400 kHz"| ESP["ESP32-C3 采集节点"]
    ESP <-->|"时间同步 UDP"| RK["RK3588 时间主机与接收器"]
    ESP -->|"数据 UDP，6 样本/包"| RK
    RK --> Storage["本地二进制采集文件"]
    Storage --> Converter["离线 CSV 转换工具"]
    Operator["操作人员"] -->|"SSH 192.168.100.200"| RK
```

## 6. 容器设计

```mermaid
flowchart TB
    subgraph ESP32["ESP32-C3 固件"]
        Timer["300 Hz 定时调度"]
        Sampler["AS5600 采样器"]
        Clock["同步时钟映射"]
        Ring["无阻塞环形缓冲区"]
        Packetizer["6 样本 UDP 打包器"]
        SyncClient["时间同步客户端"]
        Wifi["Wi-Fi 管理器"]

        Timer --> Sampler
        Sampler --> Ring
        Clock --> Sampler
        Ring --> Packetizer
        Packetizer --> Wifi
        SyncClient <--> Clock
        SyncClient --> Wifi
    end

    subgraph RK3588["RK3588"]
        Hotspot["NetworkManager 热点"]
        Receiver["C++ UDP 接收服务"]
        SyncServer["时间同步服务"]
        Validator["协议校验与序号跟踪"]
        Writer["二进制文件写入器"]
        Metrics["每秒运行统计"]
        Csv["二进制转 CSV 工具"]

        Hotspot --> Receiver
        Receiver --> Validator
        Validator --> Writer
        Validator --> Metrics
        SyncServer --> Receiver
        Writer --> Csv
    end

    Wifi <-->|"UDP / 10.42.0.1"| Hotspot
```

## 7. ESP32-C3 固件设计

### 7.1 任务边界

| 模块 | 职责 |
|---|---|
| `As5600Reader` | 读取 12 位角度与磁铁状态 |
| `SampleScheduler` | 按绝对微秒时刻调度 300 Hz 采样，防止累计漂移 |
| `ClockSyncClient` | 与 RK3588 交换同步报文，估算偏移、RTT 和漂移 |
| `SampleRingBuffer` | 解耦采样和 Wi-Fi 发送；满时记录溢出，不阻塞采样 |
| `UdpDataSender` | 每 6 个样本生成一个数据包并发送 |
| `WifiManager` | 自动连接热点、断线重连、报告连接状态 |
| `Diagnostics` | USB 串口低频输出状态，不得阻塞采样 |

### 7.2 300 Hz 调度

`1,000,000 / 300` 不是整数微秒。调度周期使用：

```text
3333 μs, 3333 μs, 3334 μs
```

循环重复，三个周期总计 `10,000 μs`，长期平均频率恰好为 300 Hz。

调度必须满足：

1. 使用 ESP 单调微秒时钟。
2. 基于绝对截止时刻递增，不使用 `delay()`。
3. I²C 读取、网络发送和串口输出不能在同一阻塞路径中。
4. 每个样本在发起 AS5600 读取时捕获本地采样时间。
5. 环形缓冲区满时不阻塞采样；增加 `buffer_overrun` 计数。
6. 记录最大调度延迟与漏采数量。

### 7.3 样本内容

每个样本包含：

| 字段 | 类型 | 含义 |
|---|---|---|
| `sequence` | `uint32_t` | 单调递增样本序号，回绕按无符号数处理 |
| `esp_time_us` | `uint64_t` | ESP32-C3 单调采样时间 |
| `rk_time_ns` | `int64_t` | 根据同步模型换算的 RK3588 时间 |
| `raw_angle` | `uint16_t` | AS5600 12 位角度，范围 0–4095 |
| `status` | `uint8_t` | 磁铁与采样状态位 |
| `sync_quality` | `uint8_t` | 时间同步质量状态 |

角度值不以浮点数传输。角度转换：

```text
angle_degrees = raw_angle × 360 / 4096
```

由接收端或离线工具计算。

## 8. 时间同步设计

### 8.1 原则

时间同步解决“两个设备时间轴对齐”，不能替代 300 Hz 本地定时器。系统分别验证：

1. 采样周期准确度。
2. ESP 与 RK 时间戳对齐误差。

### 8.2 双向同步交换

每次交换使用四个时间：

```text
t1：ESP 发送请求的本地单调时间
t2：RK 收到请求的 RK 时间
t3：RK 发送响应的 RK 时间
t4：ESP 收到响应的本地单调时间
```

估算：

```text
round_trip = (t4 - t1) - (t3 - t2)
offset     = ((t2 - t1) + (t3 - t4)) / 2
```

由于两端时间单位和时间域不同，实际实现先统一到纳秒整数，并使用线性映射：

```text
rk_time_ns = scale × esp_time_us + offset_ns
```

### 8.3 抗网络抖动

1. 初次连接连续发送 20 次同步请求。
2. 按 RTT 排序，优先使用 RTT 最低的一组样本。
3. 使用最近同步点拟合偏移与时钟漂移。
4. 稳定后每秒同步一次。
5. Wi-Fi 重连后重新进入快速同步阶段。
6. RTT、偏移跳变或同步超时超过阈值时，将样本标记为“时间未锁定”。
7. 不因时间未锁定而停止采样或丢弃样本。

### 8.4 同步质量状态

| 状态 | 含义 |
|---|---|
| `UNSYNCED` | 尚无有效同步模型 |
| `ACQUIRING` | 正在收集初始同步样本 |
| `LOCKED` | 估计误差满足 ±1 ms 目标 |
| `DEGRADED` | 同步数据过旧、RTT 过大或偏移跳变 |

## 9. UDP 数据协议

### 9.1 网络端口

| 用途 | RK3588 地址 | UDP 端口 |
|---|---|---|
| 样本数据 | `10.42.0.1` | `46000` |
| 时间同步 | `10.42.0.1` | `46001` |

### 9.2 字节序与版本

- 所有多字节整数使用网络字节序（大端）。
- 报文包含 Magic 与版本号。
- 未知版本必须拒绝解析并计数。
- 报文尾部使用 CRC32 检测损坏。

### 9.3 数据包

每包包含 6 个样本。

```text
+----------------------+------------------------------+
| 字段                 | 类型                         |
+----------------------+------------------------------+
| magic = "AS56"       | 4 bytes                      |
| version = 1          | uint8                        |
| packet_type = DATA   | uint8                        |
| sample_count = 6     | uint8                        |
| flags                | uint8                        |
| device_id            | uint32                       |
| boot_id              | uint32                       |
| packet_sequence      | uint32                       |
| sync_offset_ns       | int64                        |
| sync_rtt_us          | uint32                       |
| samples[6]           | 固定长度样本记录             |
| crc32                | uint32                       |
+----------------------+------------------------------+
```

`boot_id` 在每次 ESP 重启时随机生成，用于区分样本序号重新从零开始。

### 9.4 样本状态位

| 位 | 名称 | 含义 |
|---|---|---|
| 0 | `READ_OK` | AS5600 读取成功 |
| 1 | `MAGNET_DETECTED` | 检测到磁铁 |
| 2 | `MAGNET_TOO_WEAK` | 磁场过弱 |
| 3 | `MAGNET_TOO_STRONG` | 磁场过强 |
| 4 | `BUFFER_OVERRUN` | 采样缓冲区曾溢出 |
| 5 | `SAMPLE_LATE` | 样本调度超过允许延迟 |

## 10. RK3588 接收与存储

### 10.1 接收服务

使用 C++17 实现，原因：

1. 固定结构二进制解析明确。
2. 能精确控制字节序、缓冲区和文件写入。
3. 长时间 300 Hz 运行时开销稳定。
4. 易于作为 systemd 服务运行。

服务职责：

1. 绑定 `10.42.0.1:46000` 和 `10.42.0.1:46001`。
2. 响应时间同步请求。
3. 校验 Magic、版本、长度、CRC32 和样本数量。
4. 按 `device_id + boot_id` 跟踪序号。
5. 记录丢包、乱序、重复包与无效包。
6. 持续写入全部有效样本。
7. 每秒输出一次运行状态。

### 10.2 存储目录

建议：

```text
/var/lib/as5600-collector/
├── data/
│   └── as5600_<UTC时间>_<device_id>_<boot_id>.bin
└── logs/
```

每次服务启动或设备 `boot_id` 改变时创建新文件，不覆盖旧文件。

第一版不自动删除数据。部署时必须监控剩余磁盘空间；磁盘不足时服务进入告警状态并停止追加，不能静默丢弃。

### 10.3 二进制文件

文件由：

1. 文件头；
2. 固定长度样本记录；
3. 可选的结束统计记录；

组成。

每个落盘样本记录至少包含：

```text
device_id
boot_id
packet_sequence
sample_sequence
esp_time_us
rk_time_ns
receive_time_ns
raw_angle
status
sync_quality
sync_offset_ns
sync_rtt_us
```

`receive_time_ns` 仅用于诊断网络延迟，不作为采样时间。

### 10.4 刷盘策略

1. 用户态缓冲按块写入。
2. 每秒执行一次 `fdatasync`，平衡数据安全与闪存写放大。
3. 正常退出时写入结束统计并同步。
4. 文件结构允许断电后读取到最后一个完整记录。

## 11. CSV 转换工具

提供命令：

```text
as5600_to_csv input.bin output.csv
```

CSV 字段：

```text
device_id,boot_id,packet_sequence,sample_sequence,
esp_time_us,rk_time_ns,receive_time_ns,
raw_angle,angle_degrees,status,sync_quality,
sync_offset_ns,sync_rtt_us
```

转换工具必须检测：

- 文件头版本；
- 记录长度；
- 截断记录；
- 序号间隙；
- 时间戳倒退。

## 12. Wi-Fi 与热点

1. 保留现有 NetworkManager 热点，不重建、不更换 SSID。
2. `eth0` 继续用于 SSH 管理。
3. ESP32 固件使用已授权读取的现有热点凭据。
4. 密码不提交到设计文档或聊天输出。
5. 固件源代码中的凭据文件不应进入版本控制；使用构建期私有头文件。
6. ESP32 断线时继续本地采样并计数，但有限环形缓冲区满后允许覆盖最旧未发送数据，同时记录丢失范围。

## 13. systemd 服务

RK3588 部署：

```text
/usr/local/bin/as5600_collector
/usr/local/bin/as5600_to_csv
/etc/systemd/system/as5600-collector.service
/var/lib/as5600-collector/data/
```

服务要求：

- 网络就绪后自动启动；
- 异常退出自动重启；
- 使用固定工作目录；
- 日志写入 journald；
- 默认不以 shell 管道启动；
- 停止时处理 SIGTERM 并安全关闭数据文件。

## 14. 可观测性

RK3588 每秒输出：

```text
device
boot_id
received_samples_per_second
total_samples
lost_samples
out_of_order_packets
duplicate_packets
crc_errors
latest_angle
magnet_status
sync_quality
sync_offset_us
sync_rtt_us
estimated_sync_error_us
last_packet_age_ms
data_file
disk_free_bytes
```

ESP32 USB 串口最多每秒输出一次摘要，且必须使用非阻塞写入。

## 15. 故障行为

| 故障 | 行为 |
|---|---|
| AS5600 I²C 失败 | 保留样本序号与时间戳，标记 `READ_OK=0` |
| 磁铁异常 | 保存角度与磁铁状态，不停止采样 |
| Wi-Fi 断开 | 继续采样、尝试重连、记录缓冲区溢出 |
| RK 接收服务重启 | ESP 继续发送；RK 创建新接收会话并重新同步 |
| 时间同步失锁 | 保留 ESP 单调时间，标记同步质量，不伪造精确 RK 时间 |
| UDP 丢包 | RK 根据序号统计，不请求重传 |
| 数据文件损坏/截断 | CSV 工具读取到最后一个完整记录并报告错误 |
| 磁盘空间不足 | 告警并停止写入，禁止静默丢样本 |

## 16. 验收标准

### 16.1 采样

1. 连续运行不少于 10 分钟。
2. ESP 调度目标为 300 Hz。
3. 三个相邻周期总时长目标为 10,000 μs。
4. 无串口或 Wi-Fi 操作阻塞采样任务。
5. 报告漏采数量和最大调度延迟。

### 16.2 时间同步

1. 初始连接后进入 `LOCKED`。
2. 稳定状态估计同步误差不超过 ±1 ms。
3. 断开并重连 Wi-Fi 后能重新锁定。
4. 未锁定期间样本被保存且明确标记。

### 16.3 网络

1. 每个 UDP 数据包包含 6 个样本。
2. RK 正确检测人为制造的丢包、乱序、重复包和 CRC 错误。
3. 网络中断不能让 ESP 采样任务停止。

### 16.4 存储

1. RK 保存全部实际收到的有效样本。
2. 文件重新打开后记录可完整解析。
3. CSV 转换后的样本序号、角度和时间戳与二进制记录一致。
4. 程序重启不覆盖旧数据。

### 16.5 端到端

1. ESP 连接 `Hotspot-lubancat`。
2. RK 在 `10.42.0.1` 收到实时样本。
3. 运行状态显示约 300 样本/秒。
4. 转动磁铁时 RK 最新角度连续变化。
5. 采集文件持续增长且可转换为 CSV。

## 17. 架构决策记录

### ADR-001：UDP 批量传输

**背景：** 300 Hz 数据要求实时优先，并允许极少量丢包。

**候选：**

1. 每样本一个 UDP 包；
2. 每 6 样本一个 UDP 包；
3. TCP 持续流。

**决定：** 每 6 样本一个 UDP 包。

**原因：** 将包率降至约 50 包/秒，避免 TCP 重传导致最新数据被旧数据阻塞，同时每个样本仍保留独立序号和时间戳。

**后果：** 最坏情况下单包丢失会损失 6 个连续样本；RK 必须按样本序号记录缺口。

### ADR-002：双向软件时间同步

**背景：** 普通 ESP32-C3 Wi-Fi 没有跨设备硬件时间戳，目标为 ±1 ms。

**候选：**

1. 仅使用 UDP 到达时间；
2. 仅使用标准 SNTP；
3. 使用双向同步、低 RTT 样本筛选和漂移拟合。

**决定：** 使用方案 3，RK3588 作为时间主机。

**原因：** 到达时间包含不可控网络排队；标准 SNTP 单独使用难以提供可验证的每样本误差。双向同步可观测 RTT、偏移和同步质量。

**后果：** 协议和固件复杂度增加；同步误差必须被记录和验收。

### ADR-003：二进制持续存储

**背景：** 要求保存全部 300 Hz 样本。

**候选：**

1. 每样本 JSON；
2. 每样本 CSV；
3. 固定长度二进制记录，离线转换 CSV。

**决定：** 固定长度二进制记录。

**原因：** 写入开销和空间占用更稳定，结构可版本化，适合持续采集。

**后果：** 人工查看需要转换工具；必须维护协议版本兼容。

### ADR-004：凭据不进入架构文档

**背景：** ESP 固件需要连接现有热点。

**决定：** 通过私有构建配置注入 SSID 和密码，源文件只保留模板。

**后果：** 构建和部署流程必须确保私有凭据文件存在，并防止其被提交或输出。

## 18. 实施目录建议

```text
09-ESP32-磁编码器/
├── firmware/
│   └── as5600_wifi_node/
│       ├── as5600_wifi_node.ino
│       ├── protocol.h
│       ├── credentials.example.h
│       └── credentials.private.h
├── rk3588/
│   ├── collector/
│   │   ├── CMakeLists.txt
│   │   ├── src/
│   │   └── tests/
│   ├── tools/
│   │   └── as5600_to_csv.cpp
│   └── systemd/
│       └── as5600-collector.service
├── protocol/
│   ├── as5600_protocol.md
│   └── test_vectors/
└── docs/
    ├── ESP32-C3-AS5600-WiFi采集系统设计.md
    ├── 部署指南.md
    └── 验收测试.md
```
