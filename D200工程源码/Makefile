# ==============================================================================
#  CH592 氡气检测工装（ST7735S 160x80 显示 + BLE 透传 + USB CDC）
#  工具链：标准 riscv64-unknown-elf-gcc + picolibc（-DINT_SOFT 免 WCH 定制版）
#
#  说明：MRS IDE 工程用 .cproject 构建；想在命令行构建且用 MRS 自带工具链，
#        用 tools/build_cli.sh（产物在 build_cli/，与 IDE 的 obj/ 互不干扰）。
#        本 Makefile 面向 Linux/标准工具链环境，两者产物不共用。
#
#  用法：
#     make            # 编译，产出 build/ch592_gateway.elf / .hex / .bin
#     make clean
# ==============================================================================

TARGET      := ch592_gateway
TOOLCHAIN   := riscv64-unknown-elf-

CC          := $(TOOLCHAIN)gcc
OBJCOPY     := $(TOOLCHAIN)objcopy
SIZE        := $(TOOLCHAIN)size
RM          := rm -rf

BUILD_DIR   := build

# ------------------------------------------------------------------------------
# 头文件搜索路径
# ------------------------------------------------------------------------------
INCLUDES := \
	-I APP/include \
	-I Driver \
	-I Profile/include \
	-I HAL/include \
	-I StdPeriphDriver/inc \
	-I LIB \
	-I RVMSIS \
	-I Startup \
	-I Ld

# ------------------------------------------------------------------------------
# 架构与优化
# ------------------------------------------------------------------------------
ARCH := -march=rv32imac_zicsr_zifencei -mabi=ilp32 -mcmodel=medlow -msmall-data-limit=8 -mno-save-restore

# INT_SOFT：让 CH59x_common.h 使用标准 __attribute__((interrupt()))，
#          从而兼容 riscv64-unknown-elf-gcc（非 WCH 定制版工具链）。
CFLAGS := $(ARCH) -Os -std=gnu99 -fsigned-char \
          -ffunction-sections -fdata-sections -fno-common \
          -Wall -DINT_SOFT $(INCLUDES) --specs=picolibc.specs

ASFLAGS := $(ARCH) -Os $(INCLUDES)

all : $(BUILD_DIR)/$(TARGET).elf $(BUILD_DIR)/$(TARGET).hex $(BUILD_DIR)/$(TARGET).bin

$(BUILD_DIR) :
	@mkdir -p $(BUILD_DIR)

# ------------------------------------------------------------------------------
# 源文件
# ------------------------------------------------------------------------------
STD_SRCS := $(filter-out \
	StdPeriphDriver/CH59x_usbhostBase.c \
	StdPeriphDriver/CH59x_usbhostClass.c, \
	$(wildcard StdPeriphDriver/*.c))

C_SRCS := \
	$(wildcard APP/*.c) \
	$(wildcard Driver/*.c) \
	$(wildcard Profile/*.c) \
	$(wildcard HAL/*.c) \
	$(STD_SRCS) \
	$(wildcard RVMSIS/*.c)

ASM_SRCS := Startup/startup_CH592.S

C_OBJS   := $(addprefix $(BUILD_DIR)/,$(C_SRCS:.c=.o))
ASM_OBJS := $(addprefix $(BUILD_DIR)/,$(ASM_SRCS:.S=.o))
OBJS     := $(C_OBJS) $(ASM_OBJS)

# ------------------------------------------------------------------------------
# 链接
# ------------------------------------------------------------------------------
LDSCRIPT := Ld/Link.ld
LIBS     := -L StdPeriphDriver -lISP592 LIB/LIBCH59xBLE.a

LDFLAGS := $(ARCH) -nostartfiles \
           --specs=picolibc.specs \
           -Wl,--gc-sections -Wl,--print-memory-usage \
           -Wl,-Map=$(BUILD_DIR)/$(TARGET).map \
           -T $(LDSCRIPT) $(LIBS)

# ------------------------------------------------------------------------------
# 规则
# ------------------------------------------------------------------------------
$(BUILD_DIR)/%.o : %.c | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	@echo "  CC      $<"
	@$(CC) -c $(CFLAGS) $< -o $@

$(BUILD_DIR)/%.o : %.S | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	@echo "  AS      $<"
	@$(CC) -x assembler-with-cpp -c $(ASFLAGS) $< -o $@

$(BUILD_DIR)/$(TARGET).elf : $(OBJS)
	@echo "  LD      $@"
	@$(CC) $(OBJS) $(LDFLAGS) -o $@
	@$(SIZE) $@

$(BUILD_DIR)/$(TARGET).hex : $(BUILD_DIR)/$(TARGET).elf
	@$(OBJCOPY) -O ihex $< $@
	@echo "  HEX     $@"

$(BUILD_DIR)/$(TARGET).bin : $(BUILD_DIR)/$(TARGET).elf
	@$(OBJCOPY) -O binary $< $@
	@echo "  BIN     $@"

clean :
	@$(RM) $(BUILD_DIR)

.PHONY : all clean
