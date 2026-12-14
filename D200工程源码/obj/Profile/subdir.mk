################################################################################
# MRS Version: 3.0.0
# Automatically-generated file. Do not edit!
################################################################################

# Add inputs and outputs from these tool invocations to the build variables 
C_SRCS += \
../Profile/ble_usb_service.c \
../Profile/devinfoservice.c \
../Profile/gattprofile.c 

C_DEPS += \
./Profile/ble_usb_service.d \
./Profile/devinfoservice.d \
./Profile/gattprofile.d 

OBJS += \
./Profile/ble_usb_service.o \
./Profile/devinfoservice.o \
./Profile/gattprofile.o 

DIR_OBJS += \
./Profile/*.o \

DIR_DEPS += \
./Profile/*.d \

DIR_EXPANDS += \
./Profile/*.234r.expand \


# Each subdirectory must supply rules for building sources it contributes
Profile/%.o: ../Profile/%.c $(FLAGS_C_FILE)
	@	riscv-none-embed-gcc -march=rv32imac -mabi=ilp32 -mcmodel=medany -msmall-data-limit=8 -mno-save-restore -fmax-errors=20 -Os -fmessage-length=0 -fsigned-char -ffunction-sections -fdata-sections -fno-common -g -DDEBUG=1 -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Startup" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/APP/include" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Driver" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Profile/include" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/StdPeriphDriver/inc" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/HAL/include" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/Ld" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/LIB" -I"d:/邓志强/氡气工装/氡气开发板/D200工程源码/RVMSIS" -std=gnu99 -MMD -MP -MF"$(@:%.o=%.d)" -MT"$(@)" -c -o "$@" "$<"

