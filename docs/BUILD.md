# 编译步骤（Windows + WSL2）

本项目只在 **WSL2 Ubuntu + xpack ARM GCC 10.3.1** 下验证过。
（Ubuntu 自带的 gcc 14 也能编，但需要关掉 `-Werror`，且产生的镜像略大。）

## 1. 基础环境

```bash
sudo apt update
sudo apt install -y build-essential git python3 python3-pil python3-docutils zip unzip
```

> 注意：**不要装 `libnewlib-dev`**（会把 `/usr/include/newlib` 装出来，
> 与 ML 自带的 dietlibc 头文件冲突，编译时会出现 `setjmp.h: __dead2` 之类错误）。

## 2. ARM 交叉编译器（xpack gcc 10.3.1）

```bash
cd /opt
sudo curl -L -o gcc.tar.gz \
  https://github.com/xpack-dev-tools/arm-none-eabi-gcc-xpack/releases/download/v10.3.1-2.3/xpack-arm-none-eabi-gcc-10.3.1-2.3-linux-x64.tar.gz
sudo tar -xzf gcc.tar.gz
/opt/xpack-arm-none-eabi-gcc-10.3.1-2.3/bin/arm-none-eabi-gcc --version
```

国内网络可在 URL 前加 `https://gh-proxy.com/`。

## 3. 取源码并打补丁

```bash
git clone --depth 1 https://github.com/reticulatedpines/magiclantern_simplified ml
cd ml
git apply /path/to/ml-zh/patches/ml-zh.patch
cp /path/to/ml-zh/src/zh.c src/
cp /path/to/ml-zh/src/zh.h src/
```

## 4. 生成卡上数据文件

在 **Windows** 上（需要 Pillow 与微软雅黑 `C:\Windows\Fonts\msyh.ttc`）：

```powershell
python tools/make_zh_bin.py
# 产出：zh-package/ML/zh/zh.bin（约 360 KB）
```

脚本里的 `TSV_FILES` 指向 `translations/`；`OUT` 是输出路径，按需修改。
想调字号只改脚本顶部 `TIERS = [10, 18, 24, 32]`（对应 ML 的行高 12/23/32 与标签页），
重新生成数据后**不需要重编内核**。

## 5. 编译

```bash
cd platform/70D.112
make -j4 ARM_BINPATH=/opt/xpack-arm-none-eabi-gcc-10.3.1-2.3/bin
```

产物：

```
build/autoexec.bin   ← 内核镜像
build/zip/ML/        ← 模块与资源
build/magiclantern.zip
```

## 6. 验证体积

70D 的 ML 加载窗口有限。当前构建约 **443 KB**（英文基线 439 KB），
实测可正常运行。若继续加功能（比如把字库编进内核）需重新测量上限：

```bash
ls -l build/autoexec.bin
```

## 7. 常见问题

| 现象 | 原因 | 处理 |
|---|---|---|
| 开机黑屏、只能拔电池 | 绘制路径里做了文件 IO（死锁） | 确认 zh 加载只在后台任务 `zh_load`（`TASK_CREATE`）里读卡，不在 `ml_translate` 里读卡 |
| 相机能用但菜单全英文 | `zh.bin` 校验失败自动回退 | 检查 `ML/ZH/ZH.BIN` 是否存在、体积是否正确 |
| 中文显示成"重叠乱码" | 走了未处理的绘制分支 | 确认 `rbf_font.c` 的 justified/clipped 分支都改过 |
| 信息页全是英文 | 模块 `.mo` 里的 README 字符串没翻译 | 翻译 `modules/*/README.rst` 后重编模块 |
| `raw_vidx` 编译失败（label/declaration） | 上游旧代码 + 新编译器 | 本项目已把它从模块列表移除 |
| 模块字符串生成报 `IndexError` | `modules/rbf_read.py` 用字体表算宽度，中文越界 | 补丁已加 CJK 兜底宽度 |
