# Cross-build TAKXP.EXE (1.0.0) for Windows XP with MinGW-w64 (i686).
# BEARSSL = path to the BearSSL source tree (headers in $(BEARSSL)/inc); libbearssl98.a is
# BearSSL built with the same CFLAGS plus -DBR_RDRAND=0 -DBR_AES_X86NI=0 -DBR_SSE2=0
# -DBR_USE_WIN32_RAND=0 -DBR_USE_WIN32_TIME=0 (see README.TXT).
CC      = i686-w64-mingw32-gcc
WINDRES = i686-w64-mingw32-windres
BEARSSL ?= ../bearssl
CFLAGS  = -O2 -march=pentium -mtune=pentium2 -mno-sse -mno-mmx -Wall -Wextra -Wno-unused-parameter \
          -Wno-cast-function-type -Wno-sign-compare -Wno-missing-field-initializers \
          -fno-stack-protector -fno-asynchronous-unwind-tables -fno-ident -I$(BEARSSL)/inc
LDFLAGS = -nostdlib -nostartfiles -Wl,-e,_TakEntry@0 -mwindows -s \
          -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 -Wl,--minor-os-version,0 \
          -Wl,--major-image-version,1 -Wl,--minor-image-version,0 \
          -Wl,--disable-auto-import -Wl,--disable-runtime-pseudo-reloc
LIBS    = libbearssl98.a -lcomctl32 -lcomdlg32 -lshell32 -lws2_32 -lgdi32 -luser32 -ladvapi32 -lkernel32 -lmsvcrt -lgcc -lmsvcrt -lkernel32
OBJS    = main.o map.o tiles.o net98.o icons.o pkgs.o channels.o enroll.o enroll98.o alerts98.o route.o roaddl.o route98.o shapes.o diag.o radio98.o conn.o cot.o overlay.o pkg.o zipw.o radio.o util.o stbimg.o ta.o aa.o xpfeat.o missions.o meshtastic.o takxpres.o

TAKXP.EXE: $(OBJS) libbearssl98.a
	$(CC) $(CFLAGS) -o $@ $(OBJS) $(LDFLAGS) $(LIBS)

%.o: %.c portable.h takxp.h resource.h aa.h
	$(CC) $(CFLAGS) -c $< -o $@

stbimg.o: stbimg.c stb_image.h
	$(CC) $(CFLAGS) -w -c stbimg.c -o $@

ta.o: ta.c
	$(CC) $(CFLAGS) -w -c ta.c -o $@

takxpres.o: takxp.rc takxp.manifest resource.h art/TAKXP.ICO art/LOGO.BMP art/LOGON.BMP
	$(WINDRES) -O coff takxp.rc -o $@

clean:
	rm -f *.o TAKXP.EXE
