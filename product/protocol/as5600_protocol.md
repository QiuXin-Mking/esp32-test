# AS5600 UDP 协议 v1

所有多字节整数均为网络字节序（大端），报文末尾为 IEEE CRC32。Magic 固定为
ASCII `AS56`，版本固定为 `1`。

## 端口

| 用途 | RK3588 UDP 端口 |
|---|---|
| 数据 | 46000 |
| 时间同步 | 46001 |

## 公共头

```text
offset  size  field
0       4     magic = "AS56"
4       1     version = 1
5       1     type: 1=DATA, 2=SYNC_REQUEST, 3=SYNC_RESPONSE
6       1     sample_count
7       1     flags
```

## DATA（180 bytes）

```text
8       4     device_id
12      4     boot_id
16      4     packet_sequence
20      8     sync_offset_ns
28      4     sync_rtt_us
32      24×6  samples
176     4     crc32(bytes[0..175])
```

每个 24-byte 样本：

```text
0       4     sample_sequence
4       8     esp_time_us
12      8     rk_time_ns
20      2     raw_angle
22      1     status
23      1     sync_quality
```

## SYNC_REQUEST（32 bytes）

```text
8       4     device_id
12      4     boot_id
16      4     sync_sequence
20      8     t1_esp_us
28      4     crc32(bytes[0..27])
```

## SYNC_RESPONSE（48 bytes）

响应原样带回请求标识和 `t1`：

```text
8       4     device_id
12      4     boot_id
16      4     sync_sequence
20      8     t1_esp_us
28      8     t2_rk_ns
36      8     t3_rk_ns
44      4     crc32(bytes[0..43])
```

## 状态

`status`：

| 位 | 含义 |
|---|---|
| 0 | I²C 读取成功 |
| 1 | 检测到磁铁 |
| 2 | 磁场过弱 |
| 3 | 磁场过强 |

`sync_quality`：

| 值 | 含义 |
|---|---|
| 0 | 未同步 |
| 1 | 正在获取 |
| 2 | 已建立时间映射 |

UDP 允许少量丢包且不重传。接收端以
`device_id + boot_id + sample_sequence` 判断连续性。
