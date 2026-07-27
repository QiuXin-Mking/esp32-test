# ESP32-C3 + AS5600 无线采集产品

本目录包含完整的 300 Hz 磁编码器采集链路：

- `firmware/as5600_wifi_node/`：ESP32-C3 固件
- `protocol/`：UDP 数据与时间同步协议
- `rk3588/collector/`：RK3588 接收、校验和二进制落盘服务
- `rk3588/tools/`：二进制转 CSV 工具
- `rk3588/systemd/`：开机自启服务
- `docs/`：部署和验收说明

当前固定参数：

| 项目 | 值 |
|---|---|
| AS5600 地址 | `0x36` |
| SDA / SCL | GPIO4 / GPIO5 |
| I²C | 400 kHz |
| 采样频率 | 300 Hz（3333/3333/3334 μs） |
| RK3588 热点地址 | `10.42.0.1` |
| 数据 / 同步端口 | UDP 46000 / 46001 |
| UDP 批量 | 6 样本/包 |
| 数据目录 | `/var/lib/as5600-collector/data/` |

热点密码只存在于权限为 `0600` 的
`firmware/as5600_wifi_node/credentials.private.h`，不得提交或复制到文档。

详见 [部署指南](docs/部署指南.md) 和 [验收测试](docs/验收测试.md)。
