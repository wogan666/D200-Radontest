#!/bin/bash
# ==============================================================================
# 独立命令行构建脚本（绕开 MRS IDE 的 obj/ 目录）
#
# 背景：MRS IDE 开着自动构建时会改写 obj/ 下的 makefile 和 *.o（甚至写入
#       GBK 占位标记文件冒充目标文件），与命令行构建互相破坏。
#       本脚本把所有产物放到 build_cli/，IDE 不会碰这个目录。
#
# 用法：bash tools/build_cli.sh
# 产物：build_cli/ch592_gateway.elf / .hex / .bin
# 工具链：MRS3 自带 riscv-none-embed-gcc 8.2.0（脚本内自动定位）
# ==============================================================================
set -e

PROJ="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$PROJ/build_cli"

# ---- 自动定位 RISC-V 工具链（riscv-none-embed-gcc，随 MRS 安装）----
# 查找顺序：
#   1) 环境变量 RISCV_GCC_DIR（手动指定 bin 目录）
#   2) PATH 中的 riscv-none-embed-gcc
#   3) 常见 MRS3 安装位置（C/D/E 盘的 MounRiver_Studio3）
#   4) 在常见盘符下按目录名搜索（兼容 MRS2 / 自定义安装路径）
find_toolchain() {
  local d exe
  # 1) 环境变量
  if [ -n "${RISCV_GCC_DIR:-}" ] && [ -x "$RISCV_GCC_DIR/riscv-none-embed-gcc" ]; then
    echo "$RISCV_GCC_DIR"; return 0
  fi
  # 2) PATH
  exe="$(command -v riscv-none-embed-gcc 2>/dev/null || true)"
  if [ -n "$exe" ]; then
    d="$(cd "$(dirname "$exe")" && pwd)"; echo "$d"; return 0
  fi
  # 3) 常见安装位置
  local rel='MounRiver/MounRiver_Studio3/resources/app/resources/win32/components/WCH/Toolchain/RISC-V Embedded GCC/bin'
  for d in /c /d /e /f; do
    [ -x "$d/$rel/riscv-none-embed-gcc" ] && { echo "$d/$rel"; return 0; }
  done
  # 4) 兜底按文件名搜索（限深，避免全盘扫描过慢）
  for d in /c /d /e /f; do
    [ -d "$d" ] || continue
    exe="$(find "$d" -maxdepth 10 -type f -name 'riscv-none-embed-gcc*' 2>/dev/null | head -n 1)"
    if [ -n "$exe" ]; then
      echo "$(cd "$(dirname "$exe")" && pwd)"; return 0
    fi
  done
  return 1
}

GCC_DIR="$(find_toolchain || true)"
if [ -z "$GCC_DIR" ]; then
  echo "ERROR: 未找到 riscv-none-embed-gcc 工具链。" >&2
  echo "请安装 MounRiver Studio 3（自带 RISC-V 工具链），或用环境变量指定 bin 目录：" >&2
  echo '  export RISCV_GCC_DIR="/c/MounRiver/MounRiver_Studio3/.../RISC-V Embedded GCC/bin"' >&2
  exit 1
fi
echo "  工具链: $GCC_DIR"
GCC="$GCC_DIR/riscv-none-embed-gcc"
OBJCOPY="$GCC_DIR/riscv-none-embed-objcopy"
SIZE="$GCC_DIR/riscv-none-embed-size"

# 与 MRS 生成工程一致的编译/链接参数（路径全部用相对路径，免编码问题）
CFLAGS="-march=rv32imac -mabi=ilp32 -mcmodel=medany -msmall-data-limit=8 -mno-save-restore \
 -Os -fmessage-length=0 -fsigned-char -ffunction-sections -fdata-sections -fno-common -g \
 -DDEBUG=1 -std=gnu99 \
 -IStartup -IAPP/include -IDriver -IProfile/include -IStdPeriphDriver/inc \
 -IHAL/include -ILd -ILIB -IRVMSIS"
LDFLAGS="-march=rv32imac -mabi=ilp32 -mcmodel=medany -msmall-data-limit=8 -mno-save-restore \
 -T Ld/Link.ld -nostartfiles -Xlinker --gc-sections -Xlinker --print-memory-usage \
 -L. -LLIB -LStdPeriphDriver --specs=nano.specs --specs=nosys.specs"
LIBS="-lISP592 -lCH59xBLE -lm"

mkdir -p "$OUT"

# 源文件（tools/ 是宿主机单元测试，不进固件；usbhost 两个文件按 MRS 配置排除）
# 注意：不跟踪头文件依赖，改了 .h 后请删除 build_cli 里相关 .o 或整个目录重建
SRCS=""
for d in APP Driver Profile HAL RVMSIS; do
  for f in "$PROJ"/$d/*.c; do SRCS="$SRCS $f"; done
done
for f in "$PROJ"/StdPeriphDriver/*.c; do
  case "$f" in *usbhostBase.c|*usbhostClass.c) continue;; esac
  SRCS="$SRCS $f"
done

objname() { echo "$OUT/$(echo "$1" | sed "s|$PROJ/||; s|/|_|g; s|\.c$|.o|")"; }

# 收集待编译清单（.o 不存在 / 源文件更新 / .o 被加密软件破坏）
REBUILD=""
for f in $SRCS; do
  o=$(objname "$f")
  if [ ! -f "$o" ] || [ "$f" -nt "$o" ] || [ "$(head -c 4 "$o" | od -A n -t x1 | tr -d ' \n')" != "7f454c46" ]; then
    REBUILD="$REBUILD $f"
  fi
done

# 并行编译（每批 8 个）+ ELF 魔数校验重试。
# 背景：本机文档透明加密软件会间歇性把新建的 .o 加密（文件头变成
# "这是个加密文件"标记），链接器读不了。并行压缩编译窗口 + 校验重试
# 基本能赢；若仍失败，关掉加密客户端或在 MRS IDE 里构建。
ATTEMPT=0
while [ -n "$(echo $REBUILD | tr -d ' ')" ] && [ $ATTEMPT -lt 12 ]; do
  ATTEMPT=$((ATTEMPT+1))
  BATCH=""
  N=0
  NEXT=""
  for f in $REBUILD; do
    if [ $N -lt 8 ]; then
      BATCH="$BATCH $f"
      N=$((N+1))
    else
      NEXT="$NEXT $f"
    fi
  done
  PIDS=""
  for f in $BATCH; do
    echo "  CC  $(basename "$f")${ATTEMPT:+ (retry $ATTEMPT)}"
    (cd "$PROJ" && "$GCC" -c $CFLAGS "$f" -o "$(objname "$f")") &
    PIDS="$PIDS $!"
  done
  for p in $PIDS; do wait $p || exit 1; done
  REBUILD="$NEXT"
  for f in $BATCH; do
    o=$(objname "$f")
    if [ "$(head -c 4 "$o" | od -A n -t x1 | tr -d ' \n')" != "7f454c46" ]; then
      REBUILD="$REBUILD $f"          # 被加密了，进下一轮重编
    fi
  done
done

# 最终确认全部有效
FAIL=""
for f in $SRCS; do
  o=$(objname "$f")
  if [ "$(head -c 4 "$o" | od -A n -t x1 | tr -d ' \n')" != "7f454c46" ]; then
    FAIL="$FAIL $o"
  fi
done
if [ -n "$FAIL" ]; then
  echo "ERROR: 以下目标文件被加密软件破坏，重试 12 次仍失败：$FAIL" >&2
  echo "请关闭加密客户端后重试，或在 MRS IDE 里构建。" >&2
  exit 1
fi

OBJS=""
for f in $SRCS; do OBJS="$OBJS $(objname "$f")"; done

A_O="$OUT/Startup_startup_CH592.o"
if [ ! -f "$A_O" ] || [ "$PROJ/Startup/startup_CH592.S" -nt "$A_O" ]; then
  echo "  AS  startup_CH592.S"
  (cd "$PROJ" && "$GCC" -x assembler-with-cpp -c $CFLAGS Startup/startup_CH592.S -o "$A_O")
fi
OBJS="$OBJS $A_O"

echo "  LD  ch592_gateway.elf"
(cd "$PROJ" && "$GCC" $LDFLAGS $OBJS $LIBS -o "$OUT/ch592_gateway.elf")
"$OBJCOPY" -O ihex  "$OUT/ch592_gateway.elf" "$OUT/ch592_gateway.hex"
"$OBJCOPY" -O binary "$OUT/ch592_gateway.elf" "$OUT/ch592_gateway.bin"
"$SIZE" "$OUT/ch592_gateway.elf"
echo "OK -> $OUT/ch592_gateway.hex"
