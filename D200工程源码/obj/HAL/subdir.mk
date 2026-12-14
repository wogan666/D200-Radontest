################################################################################
# MRS Version: 3.0.0
# Automatically-generated file. Do not edit!
################################################################################

# Add inputs and outputs from these tool invocations to the build variables 
C_SRCS += \
../HAL/MCU.c \
../HAL/RTC.c \
../HAL/SLEEP.c 

C_DEPS += \
./HAL/MCU.d \
./HAL/RTC.d \
./HAL/SLEEP.d 

OBJS += \
./HAL/MCU.o \
./HAL/RTC.o \
./HAL/SLEEP.o 

DIR_OBJS += \
./HAL/*.o \

DIR_DEPS += \
./HAL/*.d \

DIR_EXPANDS += \
./HAL/*.234r.expand \


# Each subdirectory must supply rules for building sources it contributes
HAL/%.o: ../HAL/%.c $(FLAGS_C_FILE)
	@	riscv-none-embed-gcc -march=rv32imac -mabi=ilp32 -mcmodel=medany -msmall-data-limit=8 -mno-save-restore -fmax-errors=20 -Os -fmessage-length=0 -fsigned-char -ffunction-sections -fdata-sections -fno-common -g -DDEBUG=1 -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Startup" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/APP/include" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Driver" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Profile/include" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/StdPeriphDriver/inc" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/HAL/include" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Ld" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/LIB" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/RVMSIS" -std=gnu99 -MMD -MP -MF"$(@:%.o=%.d)" -MT"$(@)" -c -o "$@" "$<"

