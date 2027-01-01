RISCV_CC ?= $(shell command -v riscv32-esp-elf-gcc 2>/dev/null || ls -1 /home/*/.espressif/tools/riscv32-esp-elf/*/riscv32-esp-elf/bin/riscv32-esp-elf-gcc 2>/dev/null | head -n 1)
CFLAGS := -mabi=ilp32f -march=rv32imafc_zicsr_zifencei_zaamo_zalrsc_xesploop_xespv \
          -nostdlib -nostartfiles -ffreestanding -fPIC -shared \
          -Wall -Wextra -Werror=implicit-function-declaration \
          -fdata-sections -ffunction-sections -fvisibility=hidden -Os \
          -I../../avocado/hal -I.
LDFLAGS := -Wl,--gc-sections,-e,app_main,--strip-all
STAMP_PY := import hashlib, json, pathlib; p = pathlib.Path("app.elf"); h = hashlib.sha256(p.read_bytes()).hexdigest(); m = json.loads(pathlib.Path("manifest.json").read_text()); m["sha256"] = h; pathlib.Path("manifest.json").write_text(json.dumps(m, indent=2) + "\n"); cpath = pathlib.Path("../plugins.json"); cat = json.loads(cpath.read_text()); [e.__setitem__("sha256", h) for e in cat.get("plugins", []) if e.get("id") == m["id"]]; cpath.write_text(json.dumps(cat, indent=2) + "\n")

.PHONY: all sim clean

all: app.elf
	python3 -c '$(STAMP_PY)'

app.elf: $(PLUGIN_SRCS) $(PLUGIN_DEPS)
	$(RISCV_CC) $(CFLAGS) $(PLUGIN_SRCS) $(LDFLAGS) -o app.elf

sim: app.sim.so

app.sim.so: $(PLUGIN_SRCS) $(PLUGIN_DEPS)
	gcc -shared -fPIC -O2 -I../../avocado/hal -I. $(PLUGIN_SRCS) -o app.sim.so

clean:
	rm -f app.elf app.sim.so
