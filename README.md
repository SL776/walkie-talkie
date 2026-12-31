# Walkie Talkie — AI Passport 双机半双工对讲机

为 FoloToy AI Passport(ESP32-C3,240x320 竖屏)写的对讲机应用。两台设备在
同一个 Wi-Fi 直连环境里语音对讲:按住确定键说话,松开后听对方。不经过路由器,
也不经过公网服务器;跨网对讲、MQTT、中转服务器本轮都不做。

## 对讲方式(半双工 PTT)

- 开机进菜单:上 / 下键选择 Host(开热点)或 Guest(连主机),确定键进入联机。
- Host 自己开一个开放热点 WALKIE-HOST,Guest 连上这个热点后直连主机
  192.168.4.1,用 TCP 传音频帧。
- 联机后:按住确定键(PRESS)进入说话状态,麦克风采集并发送;松开确定键
  (RELEASE)回到收听状态,播放对端发来的语音。同一时刻只有一方说话。
- 联机状态双击确定键离开对讲;等待状态长按确定键退回菜单并断开链路。
- 右上角显示当前电量百分比。

## 音频参数

- 采样率 16000 Hz,16 bit,单声道。
- 每帧 256 个采样(512 字节 PCM),约 16 ms 一个切片,边录边传,不在本机长录音。
- 输出音量默认 80%。

## 目录结构

```
main/
  walkie_proto.c/.h   联机报文打包拆包(纯 C,可在电脑上测)
  walkie_link.c/.h    Wi-Fi 热点 / 直连 + TCP 收发、断线处理
  radio_prep.c/.h     NVS 与全局网络服务准备
  walkie_app.c/.h     控制器:串起按键、链路、音频任务和画面
  main.c              启动入口:初始化 I2C、屏幕、电量、按键
  key_guard.h         深睡按键唤醒后的按键动作守卫
tests/
  test_walkie_proto.c 报文帧解析宿主测试
tools/
  host_tests.sh       电脑上跑逻辑测试的脚本
  validate.sh         --static 跑宿主测试;--firmware 编译合并固件
  verify_firmware.py  合并镜像布局校验
  archive_firmware.py 固件产物归档
```

## 在电脑上跑逻辑测试(不需要开发板)

```
sh tools/host_tests.sh
```

## 编译固件(需要 ESP-IDF 5.5.3)

```
. $IDF_PATH/export.sh
idf.py set-target esp32c3
idf.py build
```

编译产物在 `build/FoloToy-AI-Passport.bin`;合并后的整包镜像由
`tools/validate.sh --firmware` 生成到 `build/FoloToy-AI-Passport-full.bin`。

## 在 GitHub Actions 里编译

仓库自带两条流程:

- `Static checks`:在普通 Linux 上跑纯逻辑宿主测试。
- `Firmware checks`:用 ESP-IDF 5.5.3 编译 esp32c3 固件,校验并上传整包镜像作为产物。

## 已知边界

- 只支持同一环境直连:主机开热点、客人连热点;不在两个不同 Wi-Fi 下组网。
- 半双工:说话时听不到对方,需要松开后再听。
- 本机无 PSRAM,音频只走小切片缓冲,不做本地录音回放。
