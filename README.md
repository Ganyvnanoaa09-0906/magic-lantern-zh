# Magic Lantern 简体中文（ml-zh）

给 **Magic Lantern（魔灯）** 固件做简体中文界面的一套补丁 + 工具。

> 目标机型：Canon EOS 70D（固件 1.1.2），上游基于
> [reticulatedpines/magiclantern_simplified](https://github.com/reticulatedpines/magiclantern_simplified) `dev` 分支。

## 特性

- **菜单全中文**：2188 条界面字符串（菜单名、选项值、帮助、提示、404/帮助页文案）
- **1 套字库 / 4 档字号**：10 / 18 / 24 / 32 px，按 ML 字体行高自动选档
- **翻译表与字库放卡上**：内核只增加约 2.5 KB 代码，镜像仍能塞进 70D 的加载窗口
- **模块说明中文**：25+ 个模块的 README（标题/Summary/正文）已翻译，模块列表与信息页中文
- **不改逻辑层**：只在绘制层做整串查表翻译，功能行为与英文版完全一致

实测：`autoexec.bin` 443,072 字节（英文基线 439,360 B），EOS 70D 上运行正常。

## 工作原理

```
          ┌────────────────────────────┐
          │  bmp_printf / big_bmp_printf│   ← 所有界面文字都从这里出去
          │      ml_tr(buf)             │   ← 整串查表：命中则换成中文
          └──────────────┬─────────────┘
                         │
          ┌──────────────▼─────────────┐
          │  rbf_draw_string / width    │   ← UTF-8 识别：中文走自定义字模
          │  zh_draw_char / zh_char_width│
          └────────────────────────────┘

  ML/ZH/ZH.BIN（卡上 360 KB）＝ 翻译表 + 4 档字模
  运行时一次性读进内存（malloc），绘制路径只做内存查表
```

几个必须绕开的坑（都已处理，见 `src/zh.c` 注释）：

1. **绝不在绘制路径里读卡**：`bmp_printf` 常在 `BMP_LOCK` 内调用，读卡会死锁 → 黑屏
   → 用 `INIT_FUNC` 在 `ml_init` 任务里预加载
2. **ML 的 `FIO_ReadFile` 单次最多 8192 字节**（有断言）→ 分块读
3. 数据文件做严格校验（magic / 大小 / 所有偏移范围），任何异常自动回退英文
4. RBF 字体的 justified/clipped 绘制分支也要处理 UTF-8，否则中文会被拆成字节乱码

## 目录

```
patches/ml-zh.patch   对上游的全部改动（git apply 即用）
src/zh.c, zh.h        中文支持模块（新增文件，补丁不含）
tools/make_zh_bin.py  生成卡上数据文件 ML/ZH/ZH.BIN
translations/         翻译表（TSV：英文<TAB>中文）
docs/BUILD.md         编译步骤（WSL + xpack gcc 10.3）
docs/INSTALL.md       装卡与目录结构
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

# 3. 生成卡上数据（Windows 上跑，需要 PIL + 微软雅黑）
python tools/make_zh_bin.py

# 4. 编译（详见 docs/BUILD.md）
cd platform/70D.112
make -j4 ARM_BINPATH=/opt/xpack-arm-none-eabi-gcc-10.3.1-2.3/bin

# 5. 装卡
#    autoexec.bin            ← build/autoexec.bin
#    ML/                     ← build/zip/ML
#    ML/ZH/ZH.BIN            ← tools 生成的数据文件
```

## 已知限制

- **INFO 帮助页（图文）未汉化**：上游这些页是预渲染的位图（`doc/01_audio.png` 等，
  英文已烧进像素），且我们的构建包里并未包含 → 按 INFO 显示的是"404 未记录文档"页（已汉化）
- 少数**运行时拼接**的文案（如 `Trap Focus: %s`）需要改源码字符串，不能只靠翻译表；
  `shoot.c` 里的陷阱对焦三行提示已经改掉
- 字模由 **微软雅黑** 渲染（`C:\Windows\Fonts\msyh.ttc`），字库本身需自行准备

## 性能现状（下个版本优化）

当前实现是"能用优先"，还没做性能优化：

- **字模逐像素绘制**：每个汉字约 `w×h` 次 `bmp_putpixel_fast` 调用，
  整屏菜单约 800 字 → 数十万次调用，翻页时能感觉到延迟
- **数据一次性加载**：开机时把 368 KB 的 `zh.bin` 整块读入内存（分块 8 KB 读）

下个版本的优化方向：按行批量写 VRAM / 颜色查表、数据压缩（RLE）、
按档按需加载、以及字形渲染结果缓存。

## 致谢 / 许可

- [Magic Lantern](https://www.magiclantern.fm/) 开发团队与社区（GPL-2.0）
- 翻译表部分来自 [0wsz0/magic-lantern-chinese](https://github.com/0wsz0/magic-lantern-chinese)（GPL-2.0）
- 本项目同样以 **GPL-2.0** 发布，见 `COPYING`
