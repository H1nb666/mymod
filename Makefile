obj-m := esp.o
KDIR ?= /lib/modules/$(shell uname -r)/build
PWD := $(shell pwd)

all:
	\((MAKE) -C \)(KDIR) M=$(PWD) ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
clean:
	\((MAKE) -C \)(KDIR) M=$(PWD) clean
