################################################################################
# MRS Version: 3.0.0
# Automatically-generated file. Do not edit!
################################################################################

# Add inputs and outputs from these tool invocations to the build variables 
C_SRCS += \
../StdPeriphDriver/CH59x_adc.c \
../StdPeriphDriver/CH59x_clk.c \
../StdPeriphDriver/CH59x_flash.c \
../StdPeriphDriver/CH59x_gpio.c \
../StdPeriphDriver/CH59x_i2c.c \
../StdPeriphDriver/CH59x_lcd.c \
../StdPeriphDriver/CH59x_pwr.c \
../StdPeriphDriver/CH59x_spi0.c \
../StdPeriphDriver/CH59x_sys.c \
../StdPeriphDriver/CH59x_uart1.c \
../StdPeriphDriver/CH59x_usbdev.c 

C_DEPS += \
./StdPeriphDriver/CH59x_adc.d \
./StdPeriphDriver/CH59x_clk.d \
./StdPeriphDriver/CH59x_flash.d \
./StdPeriphDriver/CH59x_gpio.d \
./StdPeriphDriver/CH59x_i2c.d \
./StdPeriphDriver/CH59x_lcd.d \
./StdPeriphDriver/CH59x_pwr.d \
./StdPeriphDriver/CH59x_spi0.d \
./StdPeriphDriver/CH59x_sys.d \
./StdPeriphDriver/CH59x_uart1.d \
./StdPeriphDriver/CH59x_usbdev.d 

OBJS += \
./StdPeriphDriver/CH59x_adc.o \
./StdPeriphDriver/CH59x_clk.o \
./StdPeriphDriver/CH59x_flash.o \
./StdPeriphDriver/CH59x_gpio.o \
./StdPeriphDriver/CH59x_i2c.o \
./StdPeriphDriver/CH59x_lcd.o \
./StdPeriphDriver/CH59x_pwr.o \
./StdPeriphDriver/CH59x_spi0.o \
./StdPeriphDriver/CH59x_sys.o \
./StdPeriphDriver/CH59x_uart1.o \
./StdPeriphDriver/CH59x_usbdev.o 

DIR_OBJS += \
./StdPeriphDriver/*.o \

DIR_DEPS += \
./StdPeriphDriver/*.d \

DIR_EXPANDS += \
./StdPeriphDriver/*.234r.expand \


# Each subdirectory must supply rules for building sources it contributes
StdPeriphDriver/%.o: ../StdPeriphDriver/%.c $(FLAGS_C_FILE)
	@	riscv-none-embed-gcc -march=rv32imac -mabi=ilp32 -mcmodel=medany -msmall-data-limit=8 -mno-save-restore -fmax-errors=20 -Os -fmessage-length=0 -fsigned-char -ffunction-sections -fdata-sections -fno-common -g -DDEBUG=1 -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Startup" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/APP/include" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Driver" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Profile/include" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/StdPeriphDriver/inc" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/HAL/include" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Ld" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/LIB" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/RVMSIS" -std=gnu99 -MMD -MP -MF"$(@:%.o=%.d)" -MT"$(@)" -c -o "$@" "$<"

