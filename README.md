## 基于 ARM Linux 的嵌入式多媒体交互系统

## 项目描述

GEC6818 开发板上的 Linux 触摸屏项目，包含以下功能模块：

- 主菜单交互
- 相册浏览
- 音乐播放
- 视频播放
- 2048 游戏

## 开发平台

- GEC6818 开发板
- Ubuntu 虚拟机

## 编译

在 Linux 主机上使用 ARM 交叉编译器：

```bash
make clean
make CC=arm-linux-gcc
```
