# gpio

suniv PIO GPIO 示例：PA–PF 六个 bank 的 GPIO API、GPIO shell 和边沿中断自测。

## 构建

```sh
west build -p always -b mangopi_r3/f1c200s \
    -d build/gpio \
    zephyr-suniv-examples/drivers/gpio
```

Lichee Nano 使用 PD0 作为自测引脚：

```sh
west build -p always -b lichee_nano/f1c100s -d build/gpio-nano \
    zephyr-suniv-examples/drivers/gpio -- \
    -DCONFIG_GPIO_TEST_BANK=3 -DCONFIG_GPIO_TEST_PIN=0
```

## 命令

以下命令使用 R3 排针 P3 上的 PE0。Nano 上将 `gpioe 0` 换成 `gpiod 0`，避免占用 UART0 的 PE0。

```text
gpio devices
gpio conf gpioe 0 o1
gpio get gpioe 0
gpio set gpioe 0 0
gpio get gpioe 0
gpio conf gpioe 0 iu
gpio get gpioe 0
gpio conf gpioe 0 id
gpio get gpioe 0
gpio_irq_test
```

## 说明

- 自测 bank/pin 由 `CONFIG_GPIO_TEST_BANK` 和 `CONFIG_GPIO_TEST_PIN` 选择；
  默认 PE0（bank 4、pin 0）。
- 电平中断可以由驱动配置，但测试不要使用持续有效的电平，否则会不断重入。
