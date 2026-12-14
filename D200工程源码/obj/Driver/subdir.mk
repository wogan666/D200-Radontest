################################################################################
# MRS Version: 3.0.0
# Automatically-generated file. Do not edit!
################################################################################

# Add inputs and outputs from these tool invocations to the build variables 
C_SRCS += \
../Driver/ble_name.c \
../Driver/font8x16.c \
../Driver/history.c \
../Driver/key_drv.c \
../Driver/radon.c \
../Driver/sc7a26.c \
../Driver/soft_rtc.c \
../Driver/st7735s.c \
../Driver/threshold.c \
../Driver/uart_dbg.c \
../Driver/uart_port.c \
../Driver/usb_cdc.c \
../Driver/wth20.c 

C_DEPS += \
./Driver/ble_name.d \
./Driver/font8x16.d \
./Driver/history.d \
./Driver/key_drv.d \
./Driver/radon.d \
./Driver/sc7a26.d \
./Driver/soft_rtc.d \
./Driver/st7735s.d \
./Driver/threshold.d \
./Driver/uart_dbg.d \
./Driver/uart_port.d \
./Driver/usb_cdc.d \
./Driver/wth20.d 

OBJS += \
./Driver/ble_name.o \
./Driver/font8x16.o \
./Driver/history.o \
./Driver/key_drv.o \
./Driver/radon.o \
./Driver/sc7a26.o \
./Driver/soft_rtc.o \
./Driver/st7735s.o \
./Driver/threshold.o \
./Driver/uart_dbg.o \
./Driver/uart_port.o \
./Driver/usb_cdc.o \
./Driver/wth20.o 

DIR_OBJS += \
./Driver/*.o \

DIR_DEPS += \
./Driver/*.d \

DIR_EXPANDS += \
./Driver/*.234r.expand \


# Each subdirectory must supply rules for building sources it contributes
Driver/%.o: ../Driver/%.c $(FLAGS_C_FILE)
	@	riscv-none-embed-gcc -march=rv32imac -mabi=ilp32 -mcmodel=medany -msmall-data-limit=8 -mno-save-restore -fmax-errors=20 -Os -fmessage-length=0 -fsigned-char -ffunction-sections -fdata-sections -fno-common -g -DDEBUG=1 -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Startup" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/APP/include" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Driver" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Profile/include" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/StdPeriphDriver/inc" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/HAL/include" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Ld" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/LIB" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/RVMSIS" -std=gnu99 -MMD -MP -MF"$(@:%.o=%.d)" -MT"$(@)" -c -o "$@" "$<"

