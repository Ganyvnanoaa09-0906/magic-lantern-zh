# Magic Lantern 简体中文（ml-zh）

[![License: GPL-2.0](https://img.shields.io/badge/license-GPL--2.0-blue.svg)](COPYING)
[![Release](https://img.shields.io/badge/release-v0.1.0--dev-green.svg)](https://github.com/Ganyvnanoaa09-0906/magic-lantern-zh/releases/tag/v0.1.0-dev)
[![Camera](https://img.shields.io/badge/tested-EOS%2070D%20fw%201.1.2-orange.svg)](docs/INSTALL.md)

**给 Canon 相机的 Magic Lantern（魔灯）固件做简体中文界面的补丁与工具。**

## ⚠️ 机型限定

> **只支持 Canon EOS 70D，固件版本 1.1.2（ML 构建名 `70D.112`）。**
>
> - 其他机型（70D 以外）**不要刷本发布包**：`autoexec.bin` 是按 70D 的内存布局、字体行高、
>   加载窗口单独编译的，刷到别的机器上轻则无效、重则黑屏
> - 70D 其他固件版本也不要用：ML 对固件版本极其敏感
> - 源码/补丁本身是通用的，移植到别的机型需要：重新编译该平台 + 重新生成数据文件
>   （字高映射见 `src/zh.c` 的 `zh_pick_tier()`）
>
> 已实测：EOS 70D + 固件 1.1.2，菜单/模块说明/帮助文案中文显示正常，拍照录像功能正常。

> 只想直接用：[下载 v0.1.0-dev 发布包](https://github.com/Ganyvnanoaa09-0906/magic-lantern-zh/releases/download/v0.1.0-dev/ml-zh-70D-112-v0.1.0-dev.zip)
> 解压到卡根即可，详见 [装卡说明](docs/INSTALL.md)。

> 实机截图见下方（由 ML 自带截图功能直出，720×480 原始分辨率）：
>
> ```bash
> # 自己也能截：调试菜单 → 截图-10秒 → 卡上生成 VRAMx.BMP（BMP 24bit，可直接转 PNG）
> ```

| 调试菜单 | 拍摄菜单 |
|---|---|
| ![调试菜单](docs/screenshots/01-debug-menu.png) | ![拍摄菜单](docs/screenshots/02-shoot-menu.png) |

## 特性

- **菜单全中文**：2188 条界面字符串（菜单名、选项值、帮助、提示、404/帮助页文案）
- **4 档字号**：10 / 18 / 24 / 32 px，按 ML 字体行高自动选档
- **翻译表与字库放卡上**：内核只增加约 2.5 KB 代码，镜像仍能塞进 70D 的加载窗口
- **模块说明中文**：25+ 个模块的 README（标题 / Summary / 正文）已翻译，模块列表与信息页中文
- **不改逻辑层**：只在绘制层做整串查表翻译，功能行为与英文版完全一致

实测：`autoexec.bin` 443,072 字节（英文基线 439,360 B），EOS 70D 上运行正常。

## 工作原理

```
   bmp_printf / big_bmp_printf      ← 所有界面文字都从这里出去
        ml_tr(buf)                  ← 整串查表：命中则换成中文
             │
   rbf_draw_string / width          ← UTF-8 识别：中文走自定义字模
   zh_draw_char / zh_char_width
             │
   ML/ZH/ZH.BIN（卡上 360 KB）= 翻译表 + 4 档字模
   运行时一次性读进内存（malloc），绘制路径只做内存查表
```

几个必须绕开的坑（都已处理，见 `src/zh.c` 注释与 `docs/BUILD.md`）：

1. **绝不在绘制路径里读卡**：`bmp_printf` 常在 `BMP_LOCK` 内调用，读卡会死锁 → 黑屏
   → 用后台任务 `zh_load`（`TASK_CREATE`）预加载
2. **ML 的 `FIO_ReadFile` 单次最多 8192 字节**（有断言，但只对普通内存；`fio_malloc` 的 DMA 缓冲没有这个限制）
   → DMA 缓冲一次大读，失败回退 8 KB 分块读
3. 数据文件做严格校验（magic / 大小 / 所有偏移范围），任何异常自动回退英文
4. RBF 字体的 justified / clipped 绘制分支也要处理 UTF-8，否则中文会被拆成字节乱码

## 目录

```
patches/ml-zh.patch   对上游的全部改动（git apply 即用，已在干净 clone 上验证）
src/zh.c, zh.h        中文支持模块（新增文件，补丁不含）
tools/make_zh_bin.py  生成卡上数据文件 ML/ZH/ZH.BIN
translations/         翻译表（TSV：英文<TAB>中文）
docs/BUILD.md         编译步骤（WSL + xpack gcc 10.3）
docs/INSTALL.md       装卡说明 + zh.bin 数据格式
COPYING               GPL-2.0（与 Magic Lantern 一致）
```

## 快速开始

```bash
# 1. 取上游
git clone --depth 1 https://github.com/reticulatedpines/magiclantern_simplified ml
cd ml

# 2. 打补丁
git apply /path/to/ml-zh/patches/ml-zh.patch
cp /path/to/ml-zh/src/zh.c src/
cp /path/to/ml-zh/src/zh.h src/

# 3. 生成卡上数据（Windows 上跑，需要 Pillow + 微软雅黑）
python tools/make_zh_bin.py

# 4. 编译（详见 docs/BUILD.md）
cd platform/70D.112
make -j4 ARM_BINPATH=/opt/xpack-arm-none-eabi-gcc-10.3.1-2.3/bin
```

## 性能

**已做的启动优化**

- **zh 数据后台加载**：不再用 `INIT_FUNC` 在 `ml_init` 里同步读（原 45 次 8 KB 读卡），
  改为 `TASK_CREATE("zh_load", …)` 后台任务；加载完成前 `ml_tr()` 回退英文，完成后中文生效
- **DMA 一次大读**：用 `fio_malloc` 的 DMA 缓冲一次读完 368 KB（绕开普通内存的 8192 B 断言），
  再 memcpy 到普通内存；分配/读失败自动回退 8 KB 分块读
- **缩短启动等待**：`init.c` 里两段固定等待 `msleep(200)`→`msleep(50)`、
  `msleep(500)`→`msleep(100)`

实测（`get_ms_clock()` 打点，临时探针版）：`ml_init` 从开始到 `ml_started=1`
由约 1.2–1.7 秒降到 **约 0.38 秒**；zh 数据加载 43–46 ms（与初始化并行，不再占启动关键路径）。

**还没做的**

- **字模逐像素绘制**：每个汉字约 `w×h` 次 `bmp_putpixel_fast` 调用，
  整屏菜单约 800 字 → 数十万次调用，翻页时能感觉到延迟
- 优化方向：按行批量写 VRAM / 颜色查表、数据压缩（RLE）、按档按需加载、字形渲染结果缓存

## 已知限制

- **INFO 图文帮助页未汉化**：上游这些页是预渲染的位图（`doc/01_audio.png` 等，
  英文已烧进像素），且本构建未包含这些图 → 按 INFO 显示的是"404 未记录文档"页（已汉化）
- 少数**运行时拼接**的文案（如 `Trap Focus: %s`）需要改源码字符串，不能只靠翻译表；
  `shoot.c` 里的陷阱对焦三行提示已经改掉
- 字模由 **微软雅黑** 渲染（`C:\Windows\Fonts\msyh.ttc`），生成数据前请确认系统有此字体

## 致谢 / 许可

- [Magic Lantern](https://www.magiclantern.fm/) 开发团队与社区（GPL-2.0）
- 上游源码使用 [reticulatedpines/magiclantern_simplified](https://github.com/reticulatedpines/magiclantern_simplified)（Git 版官方仓库）
- 翻译表部分来自 [0wsz0/magic-lantern-chinese](https://github.com/0wsz0/magic-lantern-chinese)（GPL-2.0）
- 本项目同样以 **GPL-2.0** 发布，见 `COPYING`
