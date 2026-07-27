# ESP32-C3 AS5600 Wi-Fi 采集系统实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task.

**Goal:** 实现 ESP32-C3 以 300 Hz 采集 AS5600、与 RK3588 达成 ±1 ms 软件时间同步、通过批量 UDP 传输，并在 RK3588 持续保存全部收到样本。

**Architecture:** ESP32 采样、同步与网络发送相互解耦；每 6 个样本组成一个带 CRC32 的 UDP 包。RK3588 C++ 服务同时提供时间同步、数据校验、序号统计与固定记录二进制落盘，并提供 CSV 转换器。

**Tech Stack:** Arduino ESP32 Core 3.3.11、C++17、POSIX UDP、CMake、systemd、Python 3 测试

## Global Constraints

- ESP32-C3 AS5600：SDA=GPIO4、SCL=GPIO5、I²C=400 kHz、地址=0x36。
- 采样频率：300 Hz，周期序列 3333/3333/3334 μs。
- 数据目标：10.42.0.1:46000；同步目标：10.42.0.1:46001。
- 每个 UDP 数据包固定 6 个样本。
- 时间同步验收目标：±1 ms。
- UDP 允许极少量丢包，不重传过期数据。
- RK3588 持续保存全部实际收到且通过校验的样本。
- 热点凭据不得进入仓库、文档、测试输出或普通日志。

---

### Task 1: 共享协议与测试向量

**Files:**
- Create: `protocol/as5600_protocol.h`
- Create: `protocol/as5600_protocol.md`
- Create: `rk3588/collector/tests/test_protocol.cpp`
- Create: `rk3588/collector/CMakeLists.txt`

**Interfaces:**
- Produces: DATA/SYNC 报文结构、网络字节序函数、CRC32、编解码函数和固定测试向量。

- [ ] 先写协议往返、错误 Magic、错误长度、错误 CRC 和字节序测试。
- [ ] 运行测试并确认因实现缺失而失败。
- [ ] 实现最小协议编解码与 CRC32。
- [ ] 运行测试并确认全部通过。

### Task 2: RK3588 接收、同步与存储

**Files:**
- Create: `rk3588/collector/src/main.cpp`
- Create: `rk3588/collector/src/collector.cpp`
- Create: `rk3588/collector/src/collector.h`
- Create: `rk3588/collector/tests/test_collector.cpp`
- Create: `rk3588/tools/as5600_to_csv.cpp`
- Create: `rk3588/systemd/as5600-collector.service`

**Interfaces:**
- Consumes: Task 1 协议 API。
- Produces: UDP 46000/46001 服务、`.bin` 数据文件、每秒状态、CSV 转换工具。

- [ ] 先写序号缺口、重复包、乱序、二进制记录和截断文件测试。
- [ ] 运行测试并确认失败原因正确。
- [ ] 实现接收状态机、同步响应、文件写入和转换器。
- [ ] 运行单元测试和本机 UDP 集成测试。

### Task 3: ESP32-C3 固件

**Files:**
- Create: `firmware/as5600_wifi_node/as5600_wifi_node.ino`
- Create: `firmware/as5600_wifi_node/protocol.h`
- Create: `firmware/as5600_wifi_node/credentials.example.h`
- Create privately: `firmware/as5600_wifi_node/credentials.private.h`

**Interfaces:**
- Consumes: Task 1 协议和 RK 端口。
- Produces: 300 Hz 样本、6 样本 UDP 包、时间同步请求、非阻塞诊断。

- [ ] 先验证 3333/3333/3334 周期生成器和数据包测试向量。
- [ ] 实现 AS5600 读取、绝对时刻调度、环形缓冲、Wi-Fi、同步拟合和 UDP 发送。
- [ ] 编译 `esp32:esp32:esp32c3` 并检查内存占用。
- [ ] 确认私有凭据文件权限为 0600 且未出现在日志中。

### Task 4: 部署与端到端验收

**Files:**
- Create: `docs/部署指南.md`
- Create: `docs/验收测试.md`

**Interfaces:**
- Consumes: Task 2 RK 服务和 Task 3 ESP 固件。
- Produces: RK systemd 服务、ESP 烧录结果、实际采集文件和验收记录。

- [ ] 部署 RK 二进制与 systemd 单元，启动并检查端口。
- [ ] 烧录 ESP32-C3 并确认连接 `Hotspot-lubancat`。
- [ ] 验证约 300 样本/秒、同步误差 ≤1 ms、丢包统计和文件持续增长。
- [ ] 运行不少于 10 分钟的验收采集。
- [ ] 转换 CSV 并核对序号、时间戳与角度。
