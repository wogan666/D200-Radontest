################################################################################
# MRS Version: 3.0.0
# Automatically-generated file. Do not edit!
################################################################################
-include ../makefile.init

RM := rm -rf
FLAGS_C :=  -march=rv32imac -mabi=ilp32 -mcmodel=medany -msmall-data-limit=8 -mno-save-restore -fmax-errors=20 -Os -fmessage-length=0 -fsigned-char -ffunction-sections -fdata-sections -fno-common -g -DDEBUG=1 -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Startup" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/APP/include" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Driver" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Profile/include" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/StdPeriphDriver/inc" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/HAL/include" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Ld" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/LIB" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/RVMSIS" -std=gnu99
FLAGS_C_FILE := .compile_c_flags

FLAGS_CPP :=  -march=rv32imac -mabi=ilp32 -mcmodel=medany -msmall-data-limit=8 -mno-save-restore -fmax-errors=20 -Os -fmessage-length=0 -fsigned-char -ffunction-sections -fdata-sections -fno-common -g -std=gnu++11 -fabi-version=0
FLAGS_CPP_FILE := .compile_cpp_flags

FLAGS_ASM :=  -march=rv32imac -mabi=ilp32 -mcmodel=medany -msmall-data-limit=8 -mno-save-restore -fmax-errors=20 -Os -fmessage-length=0 -fsigned-char -ffunction-sections -fdata-sections -fno-common -g -x assembler-with-cpp
FLAGS_ASM_FILE := .compile_asm_flags

FLAGS_LD:=  -march=rv32imac -mabi=ilp32 -mcmodel=medany -msmall-data-limit=8 -mno-save-restore -fmax-errors=20 -Os -fmessage-length=0 -fsigned-char -ffunction-sections -fdata-sections -fno-common -g -T "d:\邓志强\氡气工装\氡气开发板\D200工程源码\Ld\Link.ld" -nostartfiles -Xlinker --gc-sections -L"d:\邓志强\氡气工装\氡气开发板\D200工程源码" -L"d:\邓志强\氡气工装\氡气开发板\D200工程源码\LIB" -L"d:\邓志强\氡气工装\氡气开发板\D200工程源码\StdPeriphDriver" -Xlinker --print-memory-usage -Wl,-Map,"ch592_gateway.map" --specs=nano.specs --specs=nosys.specs
FLAGS_LD_FILE := .ld_flags

$(FLAGS_C_FILE): FORCE
	@echo '$(FLAGS_C)' | cmp -s - $@ || echo '$(FLAGS_C)' > $@
$(FLAGS_CPP_FILE): FORCE
	@echo '$(FLAGS_CPP)' | cmp -s - $@ || echo '$(FLAGS_CPP)' > $@
$(FLAGS_ASM_FILE): FORCE
	@echo '$(FLAGS_ASM)' | cmp -s - $@ || echo '$(FLAGS_ASM)' > $@
$(FLAGS_LD_FILE): FORCE
	@echo '$(FLAGS_LD)' | cmp -s - $@ || echo '$(FLAGS_LD)' > $@
.PHONY: FORCE
FORCE:

# All of the sources participating in the build are defined here
-include sources.mk
-include tools/subdir.mk
-include StdPeriphDriver/subdir.mk
-include Startup/subdir.mk
-include RVMSIS/subdir.mk
-include Profile/subdir.mk
-include LIB/subdir.mk
-include HAL/subdir.mk
-include Driver/subdir.mk
-include APP/subdir.mk
-include objects.mk

ifneq ($(MAKECMDGOALS),clean)
ifneq ($(strip $(S_DEPS)),)
-include $(S_DEPS)
endif
ifneq ($(strip $(S_UPPER_DEPS)),)
-include $(S_UPPER_DEPS)
endif
ifneq ($(strip $(ASM_DEPS)),)
-include $(ASM_DEPS)
endif
ifneq ($(strip $(ASM_UPPER_DEPS)),)
-include $(ASM_UPPER_DEPS)
endif
ifneq ($(strip $(C_DEPS)),)
-include $(C_DEPS)
endif
endif

-include ../makefile.defs

SOURCES_LIST := .sources_list
$(SOURCES_LIST): FORCE
	@echo '$(C_SRCS) $(CPP_SRCS) $(S_UPPER_SRCS)' | tr ' ' '\n' | sort > $@.tmp
	@cmp -s $@.tmp $@ || mv $@.tmp $@
	@rm -f $@.tmp

LD_SCRIPTS := d:/邓志强/氡气工装/氡气开发板/D200工程源码/Ld/Link.ld

# Add inputs and outputs from these tool invocations to the build variables 
SECONDARY_FLASH += \
ch592_gateway.hex \

SECONDARY_LIST += \
ch592_gateway.lst \

SECONDARY_SIZE += \
ch592_gateway.siz \


# All Target
all: 
	$(MAKE) --no-print-directory main-build 

main-build: ch592_gateway.elf secondary-outputs

# Tool invocations
ch592_gateway.elf: $(OBJS) $(USER_OBJS_ESCAPE) $(SOURCES_LIST) $(FLAGS_LD_FILE) $(LD_SCRIPTS)
	@	riscv-none-embed-gcc -march=rv32imac -mabi=ilp32 -mcmodel=medany -msmall-data-limit=8 -mno-save-restore -fmax-errors=20 -Os -fmessage-length=0 -fsigned-char -ffunction-sections -fdata-sections -fno-common -g -T "d:\邓志强\氡气工装\氡气开发板\D200工程源码\Ld\Link.ld" -nostartfiles -Xlinker --gc-sections -L"d:\邓志强\氡气工装\氡气开发板\D200工程源码" -L"d:\邓志强\氡气工装\氡气开发板\D200工程源码\LIB" -L"d:\邓志强\氡气工装\氡气开发板\D200工程源码\StdPeriphDriver" -Xlinker --print-memory-usage -Wl,-Map,"ch592_gateway.map" --specs=nano.specs --specs=nosys.specs -o "ch592_gateway.elf" $(OBJS) $(LIBS)
ch592_gateway.hex: ch592_gateway.elf
	@	riscv-none-embed-objcopy -O ihex "ch592_gateway.elf" "ch592_gateway.hex"
ch592_gateway.lst: ch592_gateway.elf
	@	riscv-none-embed-objdump --source --all-headers --demangle --line-numbers --wide "ch592_gateway.elf" > "ch592_gateway.lst"
ch592_gateway.siz: ch592_gateway.elf
	riscv-none-embed-size --format=berkeley "ch592_gateway.elf"

# Other Targets
clean:
	-$(RM) $(DIR_OBJS) $(SECONDARY_FLASH)$(SECONDARY_LIST)$(SECONDARY_SIZE) ch592_gateway.elf
	-$(RM) $(DIR_EXPANDS) $(CALLGRAPH_DOT)
	-$(RM) $(DIR_DEPS)
	-$(RM) $(FLAGS_C_FILE) $(FLAGS_CPP_FILE) $(FLAGS_ASM_FILE) $(FLAGS_LD_FILE) $(SOURCES_LIST)
secondary-outputs: $(SECONDARY_FLASH) $(SECONDARY_LIST) $(SECONDARY_SIZE)

.PHONY: all clean dependents

-include ../makefile.targets