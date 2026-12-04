# Test tool for the bottle (docs/steam-link.md); output in build/dispmodes.
OUT = ../../build/dispmodes
all: $(OUT)/dispmodes.exe
$(OUT)/dispmodes.exe: dispmodes.c
	mkdir -p $(OUT)
	x86_64-w64-mingw32-gcc -O1 -Wall -o $@ $< -luser32 -lgdi32 -ladvapi32 -lntdll
clean:
	rm -f $(OUT)/dispmodes.exe
