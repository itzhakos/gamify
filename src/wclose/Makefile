# Test tool for the bottle (docs/steam-link.md); output in build/wclose.
OUT = ../../build/wclose
all: $(OUT)/wclose.exe 
$(OUT)/wclose.exe: wclose.c
	mkdir -p $(OUT)
	x86_64-w64-mingw32-gcc -O1 -Wall -o $@ $< 
clean:
	rm -f $(OUT)/wclose.exe 
