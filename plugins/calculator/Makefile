RISCV_CC ?= /home/fiamanillah/.espressif/tools/riscv32-esp-elf/esp-15.2.0_20251204/riscv32-esp-elf/bin/riscv32-esp-elf-gcc
CFLAGS = -mabi=ilp32f -march=rv32imafc_zicsr_zifencei_zaamo_zalrsc_xesploop_xespv \
         -nostdlib -nostartfiles -ffreestanding -fPIC -shared \
         -fdata-sections -ffunction-sections -fvisibility=hidden -Os \
         -I../../avocado/hal -I.
LDFLAGS = -Wl,--gc-sections,-e,app_main,--strip-all

all: app.elf

app.elf: calculator.c calculator_engine.h ../../avocado/hal/avocado_plugin_api.h
	$(RISCV_CC) $(CFLAGS) calculator.c $(LDFLAGS) -o app.elf

clean:
	rm -f app.elf
