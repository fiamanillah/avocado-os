RISCV_CC ?= $(shell command -v riscv32-esp-elf-gcc 2>/dev/null || ls -1 /home/*/.espressif/tools/riscv32-esp-elf/*/riscv32-esp-elf/bin/riscv32-esp-elf-gcc 2>/dev/null | head -n 1)
CFLAGS = -mabi=ilp32f -march=rv32imafc_zicsr_zifencei_zaamo_zalrsc_xesploop_xespv \
         -nostdlib -nostartfiles -ffreestanding -fPIC -shared \
         -fdata-sections -ffunction-sections -fvisibility=hidden -Os \
         -I../../avocado/hal -I.
LDFLAGS = -Wl,--gc-sections,-e,app_main,--strip-all

all: app.elf
	python3 -c 'import hashlib, json, pathlib; p = pathlib.Path("app.elf"); h = hashlib.sha256(p.read_bytes()).hexdigest(); m = json.loads(pathlib.Path("manifest.json").read_text()); m["sha256"] = h; pathlib.Path("manifest.json").write_text(json.dumps(m, indent=2) + "\n"); cpath = pathlib.Path("../plugins.json"); cat = json.loads(cpath.read_text()); [e.__setitem__("sha256", h) for e in cat.get("plugins", []) if e.get("id") == m["id"]]; cpath.write_text(json.dumps(cat, indent=2) + "\n")'

app.elf: calculator.c calculator_engine.h decimal.h ../../avocado/hal/avocado_plugin_api.h
	$(RISCV_CC) $(CFLAGS) calculator.c $(LDFLAGS) -o app.elf

clean:
	rm -f app.elf
