# libgamify_yuvguard.dylib: universal (the x86_64 slice does the work under Rosetta; arm64 is empty).
# nv12test.exe: D3D12 check, NV12 must fail with E_INVALIDARG while BGRA8/R10G10B10A2 succeed.
OUT = ../../build/yuvguard
all: $(OUT)/libgamify_yuvguard.dylib $(OUT)/nv12test.exe
$(OUT)/libgamify_yuvguard.dylib: yuvguard.c
	mkdir -p $(OUT)
	clang -arch x86_64 -arch arm64 -dynamiclib -O2 -Wall -fno-stack-protector -o $@ $<
	codesign -s - -f $@
$(OUT)/nv12test.exe: nv12test.c
	mkdir -p $(OUT)
	x86_64-w64-mingw32-gcc -O1 -o $@ $< -ld3d12 -luuid
clean:
	rm -f $(OUT)/libgamify_yuvguard.dylib $(OUT)/nv12test.exe
