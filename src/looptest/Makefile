# WASAPI loopback test for the bottle (docs/steam-link.md); output in build/looptest.
# analyze.py <wav>: where the tone is, its frequency, glitches.
OUT = ../../build/looptest
all: $(OUT)/looptest.exe $(OUT)/looptest32.exe
$(OUT)/looptest.exe: looptest.c
	mkdir -p $(OUT)
	x86_64-w64-mingw32-gcc -O1 -Wall -o $@ $< -lole32 -luuid
$(OUT)/looptest32.exe: looptest.c
	mkdir -p $(OUT)
	i686-w64-mingw32-gcc -O1 -Wall -o $@ $< -lole32 -luuid
clean:
	rm -f $(OUT)/looptest.exe $(OUT)/looptest32.exe
