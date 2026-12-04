# deskshot: GDI screen capture check for a bottle (docs/steam-link.md); output in build/deskshot.
OUT = ../../build/deskshot
all: $(OUT)/deskshot.exe
$(OUT)/deskshot.exe: deskshot.c
	mkdir -p $(OUT)
	x86_64-w64-mingw32-gcc -O1 -Wall -o $@ $< -lgdi32 -luser32
clean:
	rm -f $(OUT)/deskshot.exe
