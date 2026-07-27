# ESP32-C3 Super Mini 引脚图

原始图片：[ESP32-C3-Super-Mini-引脚图.png](./ESP32-C3-Super-Mini-引脚图.png)

## ASCII 引脚图

方向：USB 接口朝上，元件面朝向观察者。

```text
                         +-------------+
                         |     USB     |
                         +-------------+

             LEFT        |  ESP32-C3   |        RIGHT
                          | Super Mini  |
        5V  o-------------|             |-------------o GP5
       GND  o-------------|             |-------------o GP6
  3V3 OUT  o-------------|             |-------------o GP7
       GP4  o-------------|             |-------------o GP8   [WS2812 DIN]
       GP3  o-------------|             |-------------o GP9
       GP2  o-------------|             |-------------o GP10
       GP1  o-------------|             |-------------o GP20  [UART1 RX]
       GP0  o-------------|             |-------------o GP21  [UART1 TX]
                          +-------------+
```

## 排针顺序

```text
USB 朝上

左侧（从上到下）       右侧（从上到下）
----------------       ----------------
5V                     GP5
GND                    GP6
3V3 OUT                GP7
GP4                    GP8   <- WS2812 RGB LED DIN
GP3                    GP9
GP2                    GP10
GP1                    GP20  <- UART1 RX
GP0                    GP21  <- UART1 TX
```

## 引脚功能表

| 引脚 | 图片标注的可用功能 | 备注 |
|---|---|---|
| 5V | Power | 5V 电源 |
| GND | GND | 地 |
| 3V3 | Power | 3.3V 输出 |
| GP0 | UART1、PWM、TWAI、I2S、ADC、I2C、SPI | 通用 GPIO |
| GP1 | UART1、PWM、TWAI、I2S、ADC、I2C、SPI | 通用 GPIO |
| GP2 | UART1、PWM、TWAI、I2S、ADC、I2C、SPI | 通用 GPIO |
| GP3 | UART1、PWM、TWAI、I2S、ADC、I2C、SPI | 通用 GPIO |
| GP4 | UART1、PWM、TWAI、I2S、ADC、I2C、SPI | 通用 GPIO |
| GP5 | SPI、I2C、I2S、TWAI、PWM、UART1 | 图片中未标 ADC |
| GP6 | SPI、I2C、ADC、I2S、TWAI、PWM、UART1 | 通用 GPIO |
| GP7 | SPI、I2C、ADC、I2S、TWAI、PWM、UART1 | 通用 GPIO |
| GP8 | SPI、I2C、ADC、I2S、TWAI、PWM、UART1 | 板载 WS2812 RGB LED 的 DIN |
| GP9 | SPI、I2C、ADC、I2S、TWAI、PWM、UART1 | 常与 BOOT 功能有关，使用前确认板型 |
| GP10 | SPI、I2C、ADC、I2S、TWAI、PWM、UART1 | 通用 GPIO |
| GP20 | UART1 RX | 图片标注为串口接收 |
| GP21 | UART1 TX | 图片标注为串口发送 |

## 重要提醒

1. `GP8` 已连接板载 WS2812 RGB LED。把它用于其他外设时，板载灯可能受到影响。
2. `GP20` 和 `GP21` 分别标注为 `UART1 RX` 和 `UART1 TX`。
3. 引脚复用功能表示芯片支持该外设，不代表 Arduino 程序会自动使用这些引脚；仍需在代码中指定。
4. ESP32-C3 使用 3.3V 逻辑电平。GPIO 不应直接接入 5V 信号。
5. 不同厂家或批次的 Super Mini 可能存在差异，接线前应结合实物丝印确认。
