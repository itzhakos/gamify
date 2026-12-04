# Test tool for the bottle (docs/steam-link.md); output in build/stackprobe.
OUT = ../../build/stackprobe
all: $(OUT)/stackprobe.exe 
$(OUT)/stackprobe.exe: stackprobe.c
	mkdir -p $(OUT)
	x86_64-w64-mingw32-gcc -O1 -Wall -o $@ $< -ldbghelp
clean:
	rm -f $(OUT)/stackprobe.exe 
