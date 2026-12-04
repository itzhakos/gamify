# Test tool for the bottle (docs/steam-link.md); output in build/wkey.
OUT = ../../build/wkey
all: $(OUT)/wkey.exe 
$(OUT)/wkey.exe: wkey.c
	mkdir -p $(OUT)
	x86_64-w64-mingw32-gcc -O1 -Wall -o $@ $< 
clean:
	rm -f $(OUT)/wkey.exe 
