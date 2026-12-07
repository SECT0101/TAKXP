#!/bin/sh
# Build BearSSL for Windows 98 / Pentium II (no SSE, no AES-NI, no RDRAND, no Win32 RNG import).
# Usage: sh build_bearssl.sh /path/to/BearSSL   -> writes libbearssl98.a here
B=${1:-../bearssl}
CF="-O2 -march=pentium -mtune=pentium2 -mno-sse -mno-mmx -fno-stack-protector -fno-asynchronous-unwind-tables \
 -DBR_RDRAND=0 -DBR_AES_X86NI=0 -DBR_SSE2=0 -DBR_USE_WIN32_RAND=0 -DBR_USE_WIN32_TIME=0 -DBR_USE_UNIX_TIME=0 \
 -DBR_USE_URANDOM=0 -DBR_POWER8=0 -DBR_INT128=0 -DBR_UMUL128=0 -I$B/inc -I$B/src"
mkdir -p obj98 && rm -f obj98/*.o
for f in $(find "$B/src" -name '*.c'); do
  o=obj98/$(echo "$f" | sed "s|$B/src/||; s|/|_|g; s|\.c$|.o|")
  i686-w64-mingw32-gcc $CF -c "$f" -o "$o" || exit 1
done
i686-w64-mingw32-ar rcs libbearssl98.a obj98/*.o && echo "libbearssl98.a ready"
