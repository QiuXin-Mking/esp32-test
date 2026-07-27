# ESP32-C3 AS5600 采集项目

正式产品源码位于 `product/`。

- `product/firmware/`：ESP32-C3 固件
- `product/protocol/`：共享 UDP 协议
- `product/rk3588/`：接收服务、转换工具和 systemd 单元
- `product/docs/`：部署与验收文档

根目录的 `firmware/`、`protocol/`、`rk3588/` 是单节点阶段保留副本，
不再参与构建和部署。热点私密配置 `credentials.private.h` 永不提交。
