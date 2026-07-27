# 双 ESP32-C3 AS5600 采集服务实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 将现有单节点系统升级为同一固件支持两块 ESP32-C3、RK3588 单服务同时接收两路各 300 Hz 数据并按设备独立落盘。

**Architecture:** ESP32-C3 从 eFuse MAC 派生稳定 32 位设备 ID；RK3588 使用 `DeviceRegistry` 按 `device_id + boot_id` 管理最多两个设备会话，每个设备/启动会话独立建文件、统计序号和报告速率。协议 v1 与 64-byte 磁盘记录不变，生产端口仍为 UDP 46000/46001；测试可通过命令行选择备用端口。

**Tech Stack:** Arduino ESP32 Core 3.3.11、C++17、CMake/CTest、POSIX UDP、systemd、Git

## Global Constraints

- 正式 Git 根目录：`/Users/qiuxin/code/qiuxin_aliyun_back/嵌入式项目/09-开始做/09-ESP32-磁编码器`
- 活动产品源码唯一位于 `product/`；根目录同名旧副本只作为历史参考，不参与构建或部署。
- 任何层级的 `credentials.private.h` 不得被 Git 跟踪、复制到文档或打印到日志。
- 两块 ESP32-C3 使用完全相同的固件。
- 每节点采样频率保持 300 Hz；两节点总速率约 600 样本/秒。
- 数据端口保持 UDP 46000，同步端口保持 UDP 46001。
- 每个 UDP 数据包固定 6 个样本，协议版本保持 1。
- 每个设备和每个 `boot_id` 使用独立二进制文件；既有文件不得覆盖。
- 接收器最多接受两个不同 `device_id`；第三个设备必须被拒绝并计数。
- 任一路错误不得阻塞或污染另一路的序号、统计和文件。
- 纯 Wi-Fi 同步的现有精度限制保持原样，不宣称严格证明 ±1 ms。

---

### Task 1: 建立安全 Git 基线并声明唯一源码

**Files:**
- Create: `.gitignore`
- Create: `README.md`
- Copy: `docs/superpowers/specs/2026-07-27-two-esp32c3-collector-design.md`
- Copy: `docs/superpowers/plans/2026-07-27-two-esp32c3-collector.md`

**Interfaces:**
- Consumes: 当前正式项目目录和已批准规格。
- Produces: `main` 分支的本地 Git 仓库、安全忽略规则、明确的 `product/` 源码入口。

- [ ] **Step 1: 创建根级忽略规则**

使用 `apply_patch` 创建 `.gitignore`：

```gitignore
.DS_Store
**/credentials.private.h
**/build/
**/cmake-build-*/
**/CMakeFiles/
**/CMakeCache.txt
**/cmake_install.cmake
**/CTestTestfile.cmake
**/Testing/
*.bin
*.csv
*.log
```

- [ ] **Step 2: 创建根 README 声明源码边界**

使用 `apply_patch` 创建 `README.md`，至少包含：

```markdown
# ESP32-C3 AS5600 采集项目

正式产品源码位于 `product/`。

- `product/firmware/`：ESP32-C3 固件
- `product/protocol/`：共享 UDP 协议
- `product/rk3588/`：接收服务、转换工具和 systemd 单元
- `product/docs/`：部署与验收文档

根目录的 `firmware/`、`protocol/`、`rk3588/` 是单节点阶段保留副本，
不再参与构建和部署。热点私密配置 `credentials.private.h` 永不提交。
```

- [ ] **Step 3: 将批准规格和本计划复制到正式目录**

Run:

```bash
mkdir -p docs/superpowers/specs docs/superpowers/plans
rsync -a '/Users/qiuxin/Documents/Codex/2026-07-26/7-30-slack-plugin-slack-openai/docs/superpowers/specs/2026-07-27-two-esp32c3-collector-design.md' docs/superpowers/specs/
rsync -a '/Users/qiuxin/Documents/Codex/2026-07-26/7-30-slack-plugin-slack-openai/docs/superpowers/plans/2026-07-27-two-esp32c3-collector.md' docs/superpowers/plans/
```

Expected: 两个文件位于正式项目的 `docs/superpowers/` 下。

- [ ] **Step 4: 初始化 Git 并先验证忽略规则**

Run:

```bash
git init -b main
git check-ignore -v firmware/as5600_wifi_node/credentials.private.h
git check-ignore -v product/firmware/as5600_wifi_node/credentials.private.h
```

Expected: 两个私密文件均由根 `.gitignore` 的
`**/credentials.private.h` 命中。

- [ ] **Step 5: 审计首个暂存区**

Run:

```bash
git add .
git diff --cached --check
git diff --cached --name-only
git diff --cached --name-only | rg 'credentials\.private\.h|\.bin$|\.csv$'
```

Expected: `git diff --cached --check` 无输出；最后一条 `rg` 无匹配并返回 1。
不得使用 `git add -f` 绕过忽略规则。

- [ ] **Step 6: 创建基线提交**

Run:

```bash
git commit -m "chore: establish AS5600 project baseline"
git status --short
```

Expected: 提交成功，工作树为空。若 Git 作者信息缺失，只在本仓库配置用户提供
的姓名和邮箱，不修改全局配置。

---

### Task 2: 用测试定义 MAC 派生设备 ID

**Files:**
- Create: `product/firmware/as5600_wifi_node/device_id.h`
- Create: `product/rk3588/collector/tests/test_device_id.cpp`
- Modify: `product/rk3588/collector/CMakeLists.txt`
- Modify: `product/firmware/as5600_wifi_node/as5600_wifi_node.ino`

**Interfaces:**
- Consumes: `ESP.getEfuseMac() -> uint64_t`。
- Produces: `constexpr uint32_t deviceIdFromEfuseMac(uint64_t mac)`；固件全局
  `uint32_t deviceId`。

- [ ] **Step 1: 写设备 ID 失败测试**

创建 `test_device_id.cpp`：

```cpp
#include "../../../firmware/as5600_wifi_node/device_id.h"
#include <cassert>
#include <iostream>

int main() {
  assert(deviceIdFromEfuseMac(0x00007CE8B1D3B9ECULL) == 0xB1D3B9ECU);
  assert(deviceIdFromEfuseMac(0x0000000012345678ULL) == 0x12345678U);
  assert(deviceIdFromEfuseMac(0x0000000000000000ULL) == 0U);
  std::cout << "device id tests passed\n";
}
```

在 `CMakeLists.txt` 注册：

```cmake
add_executable(test_device_id tests/test_device_id.cpp)
add_test(NAME device_id COMMAND test_device_id)
```

- [ ] **Step 2: 运行测试并确认 RED**

Run:

```bash
cmake -S product/rk3588/collector -B /tmp/as5600-dual-build
cmake --build /tmp/as5600-dual-build --target test_device_id
```

Expected: 编译失败，原因是 `device_id.h` 不存在；不能是路径拼写错误之外的失败。

- [ ] **Step 3: 实现最小纯函数**

创建 `device_id.h`：

```cpp
#pragma once
#include <cstdint>

constexpr uint32_t deviceIdFromEfuseMac(uint64_t mac) {
  return static_cast<uint32_t>(mac & 0xFFFFFFFFULL);
}
```

- [ ] **Step 4: 运行测试并确认 GREEN**

Run:

```bash
cmake -S product/rk3588/collector -B /tmp/as5600-dual-build
cmake --build /tmp/as5600-dual-build --target test_device_id
ctest --test-dir /tmp/as5600-dual-build -R device_id --output-on-failure
```

Expected: `1/1` 通过。

- [ ] **Step 5: 将固件切换到运行时设备 ID**

修改 `.ino`：

```cpp
#include "device_id.h"

uint32_t deviceId = 0;
```

删除 `constexpr uint32_t kDeviceId`，在 `setup()` 创建任务前设置：

```cpp
deviceId = deviceIdFromEfuseMac(ESP.getEfuseMac());
```

将 DATA、SYNC_REQUEST 和 SYNC_RESPONSE 校验中的 `kDeviceId` 全部替换为
`deviceId`。串口诊断格式增加：

```cpp
"device=%08lx wifi=%d sync=%u rtt=%u late=%u missed=%u overrun=%u\n"
```

并传入 `static_cast<unsigned long>(deviceId)`。

- [ ] **Step 6: 编译正式固件**

Run:

```bash
arduino-cli compile \
  --fqbn esp32:esp32:esp32c3:CDCOnBoot=cdc,FlashSize=4M \
  product/firmware/as5600_wifi_node
```

Expected: 编译成功，私密凭据内容不出现在输出中。

- [ ] **Step 7: 提交设备 ID 功能**

Run:

```bash
git add product/firmware/as5600_wifi_node/device_id.h \
  product/firmware/as5600_wifi_node/as5600_wifi_node.ino \
  product/rk3588/collector/tests/test_device_id.cpp \
  product/rk3588/collector/CMakeLists.txt
git commit -m "feat: derive ESP32 device id from hardware MAC"
```

---

### Task 3: 用测试定义双设备会话、统计和独立文件

**Files:**
- Create: `product/rk3588/common/disk_format.h`
- Create: `product/rk3588/collector/src/device_registry.h`
- Create: `product/rk3588/collector/src/device_registry.cpp`
- Create: `product/rk3588/collector/tests/test_device_registry.cpp`
- Modify: `product/rk3588/collector/CMakeLists.txt`
- Modify: `product/rk3588/tools/as5600_to_csv.cpp`

**Interfaces:**
- Consumes: `as5600_protocol::DataPacket`、源 IPv4（主机字节序）、接收时间 ns。
- Produces:
  - `enum class IngestResult { Accepted, CapacityRejected, IdentityConflict, StorageError }`
  - `struct StreamKey { uint32_t device_id; uint32_t boot_id; }`
  - `struct StreamStats`
  - `class DeviceRegistry`
  - `IngestResult DeviceRegistry::ingest(const DataPacket&, uint32_t source_ipv4, int64_t receive_ns)`
  - `std::vector<StreamStats> DeviceRegistry::stats() const`
  - `uint64_t DeviceRegistry::rejectedDevices() const`
  - `void DeviceRegistry::flushAll()`

- [ ] **Step 1: 抽取共享磁盘格式**

创建 `common/disk_format.h`，保持现有字节布局不变：

```cpp
#pragma once
#include <cstdint>

#pragma pack(push, 1)
struct FileHeader {
  char magic[4] = {'A', 'S', 'B', '1'};
  uint16_t version = 1;
  uint16_t record_size = 64;
  int64_t created_ns = 0;
};

struct DiskRecord {
  uint32_t device_id, boot_id, packet_sequence, sample_sequence;
  uint64_t esp_time_us;
  int64_t rk_time_ns, receive_time_ns, sync_offset_ns;
  uint32_t sync_rtt_us;
  uint16_t raw_angle;
  uint8_t status, sync_quality, reserved[8]{};
};
#pragma pack(pop)

static_assert(sizeof(FileHeader) == 16);
static_assert(sizeof(DiskRecord) == 64);
```

修改 CSV 转换器引用该头，删除本地重复定义。此步骤不改变输出行为。

- [ ] **Step 2: 写双路分流失败测试**

创建 `test_device_registry.cpp`，使用 `/tmp/as5600-registry-test` 下的临时目录，
构造每包 6 个连续样本，并按以下顺序断言：

```cpp
DeviceRegistry registry(test_directory, 2);
assert(registry.ingest(packet(0xA1, 1, 0), 0x0A2A0002, 1'000'000'000)
       == IngestResult::Accepted);
assert(registry.ingest(packet(0xB2, 2, 0), 0x0A2A0003, 1'000'100'000)
       == IngestResult::Accepted);
assert(registry.ingest(packet(0xA1, 1, 6), 0x0A2A0002, 1'003'333'333)
       == IngestResult::Accepted);
assert(registry.ingest(packet(0xB2, 2, 6), 0x0A2A0003, 1'003'433'333)
       == IngestResult::Accepted);
```

测试必须验证：

```cpp
assert(statsFor(0xA1).total_samples == 12);
assert(statsFor(0xB2).total_samples == 12);
assert(statsFor(0xA1).lost_samples == 0);
assert(statsFor(0xB2).lost_samples == 0);
assert(countDeviceFiles(test_directory, 0xA1) == 1);
assert(countDeviceFiles(test_directory, 0xB2) == 1);
assert(allRecordsHaveDevice(fileA, 0xA1));
assert(allRecordsHaveDevice(fileB, 0xB2));
```

- [ ] **Step 3: 写隔离、重启、容量和冲突失败测试**

在同一测试程序增加独立测试函数：

```cpp
test_gap_is_isolated_to_one_device();
test_new_boot_creates_new_file_without_overwrite();
test_third_device_is_rejected();
test_same_id_from_second_ip_within_ten_seconds_conflicts();
test_same_id_accepts_new_ip_after_ten_seconds();
test_duplicate_and_out_of_order_are_per_stream();
```

关键断言：

```cpp
assert(statsFor(0xA1).lost_samples == 6);
assert(statsFor(0xB2).lost_samples == 0);
assert(registry.ingest(packet(0xC3, 3, 0), ip3, now)
       == IngestResult::CapacityRejected);
assert(registry.ingest(packet(0xA1, 1, 12), second_ip, now + 9'000'000'000)
       == IngestResult::IdentityConflict);
assert(registry.ingest(packet(0xA1, 1, 12), second_ip, now + 11'000'000'000)
       == IngestResult::Accepted);
```

- [ ] **Step 4: 运行测试并确认 RED**

在 CMake 创建 `device_registry` 库和测试目标引用，但暂不创建生产头和实现：

```cmake
add_executable(test_device_registry tests/test_device_registry.cpp)
target_link_libraries(test_device_registry PRIVATE device_registry)
add_test(NAME device_registry COMMAND test_device_registry)
```

Run:

```bash
cmake -S product/rk3588/collector -B /tmp/as5600-dual-build
cmake --build /tmp/as5600-dual-build --target test_device_registry
```

Expected: 因 `device_registry.h` 或目标实现缺失而失败。

- [ ] **Step 5: 实现最小 DeviceRegistry**

`device_registry.h` 定义：

```cpp
enum class IngestResult {
  Accepted,
  CapacityRejected,
  IdentityConflict,
  StorageError
};

struct StreamStats {
  uint32_t device_id = 0;
  uint32_t boot_id = 0;
  uint64_t total_samples = 0;
  uint64_t lost_samples = 0;
  uint64_t duplicate_packets = 0;
  uint64_t out_of_order_packets = 0;
  uint64_t report_start_samples = 0;
  uint16_t latest_angle = 0;
  uint8_t sync_quality = 0;
  uint32_t sync_rtt_us = 0;
  bool storage_error = false;
};
```

`DeviceRegistry` 内部以 `device_id` 为键保存当前 `DeviceSession`。首次包：

1. 检查设备容量；
2. 创建 `device_%08x` 目录；
3. 用 `O_CREAT | O_EXCL` 创建
   `as5600_<UTC>_boot_%08x.bin`；冲突时尝试 `_01` 到 `_99`；
4. 写 `FileHeader`；
5. 为 6 个样本写 `DiskRecord`。

新 `boot_id` 到达时刷新并关闭原文件，清零该设备会话统计后创建新会话文件。
文件写入失败设置 `storage_error` 并返回 `StorageError`，但不修改其他设备。

- [ ] **Step 6: 运行测试并确认 GREEN**

Run:

```bash
cmake -S product/rk3588/collector -B /tmp/as5600-dual-build
cmake --build /tmp/as5600-dual-build -j4
ctest --test-dir /tmp/as5600-dual-build -R device_registry --output-on-failure
```

Expected: DeviceRegistry 全部测试通过。

- [ ] **Step 7: 运行完整回归**

Run:

```bash
ctest --test-dir /tmp/as5600-dual-build --output-on-failure
```

Expected: `protocol`、`device_id`、`device_registry` 全部通过。

- [ ] **Step 8: 提交设备注册表**

Run:

```bash
git add product/rk3588/common/disk_format.h \
  product/rk3588/collector/src/device_registry.h \
  product/rk3588/collector/src/device_registry.cpp \
  product/rk3588/collector/tests/test_device_registry.cpp \
  product/rk3588/collector/CMakeLists.txt \
  product/rk3588/tools/as5600_to_csv.cpp
git commit -m "feat: store AS5600 streams in per-device sessions"
```

---

### Task 4: 集成双路接收主循环和可隔离测试端口

**Files:**
- Modify: `product/rk3588/collector/src/main.cpp`
- Create: `product/rk3588/collector/src/cli_options.h`
- Create: `product/rk3588/collector/tests/test_cli_options.cpp`
- Create: `product/rk3588/collector/tests/dual_stream_simulator.cpp`
- Modify: `product/rk3588/collector/CMakeLists.txt`

**Interfaces:**
- Consumes: `DeviceRegistry::ingest()`、协议 DATA 编码。
- Produces:
  - `as5600_collector [data_directory] [data_port] [sync_port]`
  - `dual_stream_simulator HOST DATA_PORT SECONDS`

- [ ] **Step 1: 写端口解析失败测试**

创建 `test_cli_options.cpp`：

```cpp
#include "cli_options.h"
#include <cassert>

int main() {
  uint16_t port = 0;
  assert(parsePort("46000", port) && port == 46000);
  assert(parsePort("1", port) && port == 1);
  assert(parsePort("65535", port) && port == 65535);
  assert(!parsePort("0", port));
  assert(!parsePort("65536", port));
  assert(!parsePort("abc", port));
  assert(!parsePort("46000x", port));
}
```

在 CMake 注册 `test_cli_options`，先运行并确认因 `cli_options.h` 不存在而编译失败。

- [ ] **Step 2: 实现并验证端口解析**

创建只依赖标准库的 `cli_options.h`：

```cpp
#pragma once
#include <cerrno>
#include <cstdint>
#include <cstdlib>

inline bool parsePort(const char* text, uint16_t& port) {
  if (!text || !*text) return false;
  char* end = nullptr;
  errno = 0;
  const unsigned long value = std::strtoul(text, &end, 10);
  if (errno || *end != '\0' || value == 0 || value > 65535) return false;
  port = static_cast<uint16_t>(value);
  return true;
}
```

Run:

```bash
cmake -S product/rk3588/collector -B /tmp/as5600-dual-build
cmake --build /tmp/as5600-dual-build --target test_cli_options
ctest --test-dir /tmp/as5600-dual-build -R cli_options --output-on-failure
```

Expected: `1/1` 通过。

- [ ] **Step 3: 写双路 UDP 模拟器**

模拟器创建一个 UDP socket，以 20 ms 的绝对截止时刻循环；每次为两个设备各发送
一个含 6 个连续样本的数据包：

```cpp
constexpr uint32_t kDeviceA = 0xA1A1A1A1;
constexpr uint32_t kDeviceB = 0xB2B2B2B2;
constexpr uint32_t kBootA = 0x11111111;
constexpr uint32_t kBootB = 0x22222222;
```

每路每秒 50 包 × 6 样本 = 300 Hz。样本 `esp_time_us` 使用
3333/3333/3334 μs 序列，角度使用 `sequence & 0x0FFF`。

- [ ] **Step 4: 修改主程序接入 DeviceRegistry**

删除 `main.cpp` 内的单文件 `ofstream`、全局 `expectedSequence` 和共享设备统计。
保留 UDP 解码和同步响应，在有效 DATA 包后调用：

```cpp
const uint32_t sourceIpv4 = ntohl(peer.sin_addr.s_addr);
const auto result = registry.ingest(packet, sourceIpv4, receiveNs);
```

CRC 等解析错误增加全局 `badPackets`。每秒：

```text
aggregate rate=600.0Hz devices=2 bad=0 rejected=0
device=a1a1a1a1 boot=11111111 rate=300.0Hz total=18000 lost=0 duplicate=0 out_of_order=0 angle=1583 sync=2 rtt_us=2800
```

每次报告后调用 `registry.flushAll()`。

- [ ] **Step 5: 增加测试端口参数**

解析参数：

```cpp
const std::string dataDirectory = argc > 1 ? argv[1] : "./data";
uint16_t dataPort = 46000, syncPort = 46001;
if ((argc > 2 && !parsePort(argv[2], dataPort)) ||
    (argc > 3 && !parsePort(argv[3], syncPort)) || argc > 4) {
  std::cerr << "usage: as5600_collector [data_directory] [data_port] [sync_port]\n";
  return 2;
}
```

端口必须为 1–65535；非法值输出用法并返回 2。systemd 不传端口，因此生产行为
保持 46000/46001。

- [ ] **Step 6: 注册并构建模拟器**

在 CMake 增加：

```cmake
add_executable(dual_stream_simulator tests/dual_stream_simulator.cpp)
target_link_libraries(dual_stream_simulator PRIVATE as5600_protocol)
```

Run:

```bash
cmake -S product/rk3588/collector -B /tmp/as5600-dual-build
cmake --build /tmp/as5600-dual-build -j4
ctest --test-dir /tmp/as5600-dual-build --output-on-failure
```

Expected: 所有单元测试通过，接收器和模拟器均构建成功。

- [ ] **Step 7: 本机 5 秒冒烟测试**

在独立终端启动：

```bash
/tmp/as5600-dual-build/as5600_collector /tmp/as5600-dual-smoke 46100 46101
```

运行：

```bash
/tmp/as5600-dual-build/dual_stream_simulator 127.0.0.1 46100 5
```

终止测试接收器后验证：

```bash
find /tmp/as5600-dual-smoke -type f -name '*.bin' -print
```

Expected: 两个 `device_*` 目录各一个文件，日志总速率约 600 Hz、每路约 300 Hz，
丢包/重复/乱序均为 0。

- [ ] **Step 8: 提交主循环集成**

Run:

```bash
git add product/rk3588/collector/src/main.cpp \
  product/rk3588/collector/src/cli_options.h \
  product/rk3588/collector/tests/test_cli_options.cpp \
  product/rk3588/collector/tests/dual_stream_simulator.cpp \
  product/rk3588/collector/CMakeLists.txt
git commit -m "feat: receive two 300 Hz AS5600 devices"
```

---

### Task 5: 部署 RK3588 并完成双路 60 秒模拟验收

**Files:**
- Deploy: `/root/as5600-product/`
- Install: `/usr/local/bin/as5600_collector`
- Install: `/usr/local/bin/as5600_to_csv`
- Preserve: `/etc/systemd/system/as5600-collector.service`

**Interfaces:**
- Consumes: Task 4 构建产物。
- Produces: 正在运行的双设备接收服务、RK3588 双路测试证据。

- [ ] **Step 1: 同步源码到 RK3588**

Run:

```bash
rsync -a product/protocol/ root@192.168.100.200:/root/as5600-product/protocol/
rsync -a product/rk3588/ root@192.168.100.200:/root/as5600-product/rk3588/
```

Expected: 只传输公开的 `protocol/` 和 `rk3588/`；固件目录和
`credentials.private.h` 不会进入远端。

- [ ] **Step 2: 在 RK3588 构建并测试**

Run:

```bash
ssh root@192.168.100.200 \
  'cmake -S /root/as5600-product/rk3588/collector -B /root/as5600-product/build &&
   cmake --build /root/as5600-product/build -j4 &&
   ctest --test-dir /root/as5600-product/build --output-on-failure'
```

Expected: 所有测试通过。

- [ ] **Step 3: 使用备用端口启动隔离接收器**

Run:

```bash
ssh root@192.168.100.200 \
  '/root/as5600-product/build/as5600_collector /tmp/as5600-dual-acceptance 46100 46101'
```

该进程独立运行，不停止生产服务，不占用生产 46000/46001。

- [ ] **Step 4: 连续发送两路各 300 Hz 数据 60 秒**

Run:

```bash
ssh root@192.168.100.200 \
  '/root/as5600-product/build/dual_stream_simulator 127.0.0.1 46100 60'
```

Expected: 模拟器正常退出；隔离接收器累计约 36,000 样本。

- [ ] **Step 5: 停止隔离接收器并验证两个文件**

对隔离接收器发送 SIGTERM，让它刷新并关闭文件。分别运行：

```bash
find /tmp/as5600-dual-acceptance -type f -name '*.bin' | sort > /tmp/as5600-dual-files.txt
test "$(wc -l < /tmp/as5600-dual-files.txt)" -eq 2
file_a="$(sed -n '1p' /tmp/as5600-dual-files.txt)"
file_b="$(sed -n '2p' /tmp/as5600-dual-files.txt)"
/root/as5600-product/build/as5600_to_csv "$file_a" /tmp/device_a.csv
/root/as5600-product/build/as5600_to_csv "$file_b" /tmp/device_b.csv
```

使用 `awk` 验证每个 CSV：

```awk
NR == 2 { device=$1; first=$4; prev=$4; start=$5 }
NR > 2 {
  if ($1 != device) mixed++;
  if ($4 != prev + 1) gaps++;
  prev=$4;
  finish=$5;
}
END {
  rate=(NR-2-1)/((finish-start)/1000000);
  print device, NR-2, gaps+0, mixed+0, rate;
}
```

Expected:

- 恰好两个设备目录；
- 每个 CSV 约 18,000 条；
- 每个文件只含一个且不同的 `device_id`；
- `gaps=0`、`mixed=0`；
- 每路平均速率约 300 Hz。

- [ ] **Step 6: 安装新版服务并回归生产状态**

Run:

```bash
ssh root@192.168.100.200 \
  'install -m 0755 /root/as5600-product/build/as5600_collector /usr/local/bin/ &&
   install -m 0755 /root/as5600-product/build/as5600_to_csv /usr/local/bin/ &&
   systemctl restart as5600-collector.service &&
   systemctl is-active as5600-collector.service &&
   ss -lunp | grep -E "46000|46001"'
```

Expected: 服务 `active`，生产端口 46000/46001 均由新版进程监听。

---

### Task 6: 烧录现有 ESP32-C3 并验证 MAC 设备目录

**Files:**
- Flash: `product/firmware/as5600_wifi_node/as5600_wifi_node.ino`
- Verify: `/var/lib/as5600-collector/data/device_XXXXXXXX/`，其中 `XXXXXXXX`
  与串口报告的 8 位设备 ID 一致

**Interfaces:**
- Consumes: Task 2 固件、Task 5 接收服务。
- Produces: 第一块实物设备的稳定 MAC 派生 ID 和独立生产数据文件。

- [ ] **Step 1: 确认串口并烧录**

Run:

```bash
arduino-cli board list
arduino-cli upload \
  -p /dev/cu.usbmodem11301 \
  --fqbn esp32:esp32:esp32c3:CDCOnBoot=cdc,FlashSize=4M \
  product/firmware/as5600_wifi_node
```

Expected: ESP32-C3 写入哈希校验通过。

- [ ] **Step 2: 读取低频诊断**

Run:

```bash
arduino-cli monitor \
  --port /dev/cu.usbmodem11301 \
  --config baudrate=115200
```

Expected:

```text
device=b1d3b9ec wifi=1 sync=2 rtt=2800 late=120 missed=0 overrun=0
```

- [ ] **Step 3: 验证 RK 独立设备目录**

Run:

```bash
ssh root@192.168.100.200 \
  'find /var/lib/as5600-collector/data -maxdepth 2 -type f -name "*.bin" -print'
```

Expected: 出现与串口 `device` 一致的目录，例如
`device_b1d3b9ec/`，文件持续增长；日志显示该设备约 300 Hz。

- [ ] **Step 4: 第二块设备待接入验收**

第二块硬件接入后使用同一 upload 命令烧录，无需改源码或凭据。必须验证：

```text
device ID1 != device ID2
aggregate rate ≈ 600 Hz
device ID1 rate ≈ 300 Hz
device ID2 rate ≈ 300 Hz
```

两路连续运行 10 分钟后分别转换 CSV，验证两路序号缺口和串流均为 0。此步骤在
第二块硬件未接入时明确标记为“待实物验收”，不能伪造通过结果。

- [ ] **Step 5: 提交部署记录**

更新 `product/docs/验收测试.md`，写入双路模拟结果、第一块设备 ID、服务状态，
并明确第二块实物状态。

Run:

```bash
git add product/docs/验收测试.md
git commit -m "docs: record dual-device collector acceptance"
git status --short
```

Expected: 工作树为空；Git 历史包含基线、设备 ID、分流存储、主循环集成和验收
记录，不包含私密凭据。
