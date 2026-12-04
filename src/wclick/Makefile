# Test tool for the bottle (docs/steam-link.md); output in build/wclick.
OUT = ../../build/wclick
all: $(OUT)/wclick.exe
$(OUT)/wclick.exe: wclick.c
	mkdir -p $(OUT)
	x86_64-w64-mingw32-gcc -O1 -Wall -o $@ $<
clean:
	rm -f $(OUT)/wclick.exe
