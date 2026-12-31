# D200 氡气检测工装固件（CH592F）

沁恒 CH592F（RISC-V）固件。源码在 `D200工程源码/` 目录，工程名 `ch592_gateway`。

## 编译依赖

本工程是裸机嵌入式 C 工程，需要 RISC-V 交叉工具链，不能用普通 PC 的 gcc 编译。三种方式任选其一：

| 方式 | 工具链 | 平台 |
|---|---|---|
| MounRiver Studio 3（MRS IDE） | 自带 `riscv-none-embed-gcc 8.2.0` | Windows |
| `tools/build_cli.sh` | 同上（自动探测） | Windows + Git Bash |
| 根目录 `Makefile` | `riscv64-unknown-elf-gcc` + picolibc | Linux |

MounRiver Studio 3 官方下载：https://www.mounriver.com/download/

## 编译

```bash
cd D200工程源码
```

- **MRS IDE**：用 MRS3 打开 `.project` 导入，Build 前先 Clean 一次。
- **命令行脚本**：`bash tools/build_cli.sh`，产物在 `build_cli/`。
- **Makefile**：`make`，产物在 `build/`。

`build_cli.sh` 自动定位工具链：环境变量 `RISCV_GCC_DIR` → `PATH` → 常见 MRS 安装目录 → 按文件名搜索。装在非标准位置时手动指定：

```bash
export RISCV_GCC_DIR="/你的路径/RISC-V Embedded GCC/bin"
```
