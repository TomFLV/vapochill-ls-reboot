# PC parts: tests and the simulator (Linux).  See docs/ for the Pico and DOS.
CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -Werror
all: build/chillsim
build/chillsim: sim/sim.c sim/fake.c sim/fake.h core/chill.c core/chill.h
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ sim/sim.c sim/fake.c core/chill.c -lm
build/test_core: tests/test_core.c core/chill.c core/chill.h
	@mkdir -p build
	$(CC) $(CFLAGS) -std=c89 -pedantic -fsanitize=address,undefined -o $@ tests/test_core.c core/chill.c -lm
build/test_curve: tests/test_curve.c core/curve.c core/curve.h
	@mkdir -p build
	$(CC) $(CFLAGS) -std=c89 -pedantic -fsanitize=address,undefined -o $@ tests/test_curve.c core/curve.c
test: build/test_core build/test_curve
	./build/test_curve
	./build/test_core tests/data/real_reports.txt
# Open Watcom v2: set WATCOM and have $$WATCOM/binl64 in PATH
dos: build/CHILL.EXE
build/CHILL.EXE: dos/chill.c
	@mkdir -p build
	cd build && INCLUDE=$$WATCOM/h wcl -zq -bt=dos -ms -0 -os -w4 -fe=CHILL.EXE ../dos/chill.c && rm -f chill.o
# Pico SDK 2.x: set PICO_SDK_PATH
PICO_BUILD ?= build/pico
pico:
	cmake -G Ninja -S pico -B $(PICO_BUILD) && ninja -C $(PICO_BUILD)
	@mkdir -p build
	cp $(PICO_BUILD)/chillbridge.uf2 build/
# Windows program, 64-bit, cross-built with MinGW-w64
MINGW ?= x86_64-w64-mingw32-
win: build/ChillControl.exe
build/ChillControl.exe: win/app.c win/usb.c win/usb.h win/app.rc win/app.manifest win/app.ico win/beaver.ico core/curve.c core/curve.h core/chill.c core/chill.h sim/fake.c sim/fake.h
	@mkdir -p build
	$(MINGW)windres -I win win/app.rc -O coff -o build/app.res
	$(MINGW)gcc -O2 -Wall -Wextra -Werror -municode -mwindows -static -s -o $@ win/app.c win/usb.c core/chill.c core/curve.c sim/fake.c build/app.res -lhid -lsetupapi -lgdi32 -ldwmapi -lm
# Linux web service; the Dockerfile uses this too
web: build/chillweb
build/chillweb: linux/web.c linux/usb.c linux/usb.h linux/index.html core/chill.c core/chill.h sim/fake.c sim/fake.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ linux/web.c linux/usb.c core/chill.c sim/fake.c -lm -lpthread
.PHONY: all test dos pico win web
