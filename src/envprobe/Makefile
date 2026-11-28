# 64- and 32-bit (Steam is 32-bit: a 32-bit parent goes through the i386 kernelbase).
all: envprobe.exe envprobe32.exe
envprobe.exe: envprobe.c
	x86_64-w64-mingw32-gcc -O1 -Wall -o $@ $<
envprobe32.exe: envprobe.c
	i686-w64-mingw32-gcc -O1 -Wall -o $@ $<
clean:
	rm -f envprobe.exe envprobe32.exe
