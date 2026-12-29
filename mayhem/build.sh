#!/usr/bin/env bash
# Builds the memprof PHP extension (sanitized, statically) into a php-embed libFuzzer harness, plus the
# upstream phpt test suite setup (normal flags, extension loaded into a php cli).
set -euo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH
: "${SANITIZER_FLAGS=-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer}"
: "${DEBUG_FLAGS:=-g -gdwarf-3}"
: "${CC:=clang}" ; : "${CXX:=clang++}" ; : "${LIB_FUZZING_ENGINE:=-fsanitize=fuzzer}"
: "${MAYHEM_JOBS:=$(nproc)}"
: "${COVERAGE_FLAGS=}"
export SANITIZER_FLAGS DEBUG_FLAGS CC CXX LIB_FUZZING_ENGINE MAYHEM_JOBS COVERAGE_FLAGS
: "${SRC:=/mayhem}"
cd "$SRC"

PHP=/opt/toolchains/deps/php-8.2.37
PHP_INCLUDES="-I$PHP/include/php -I$PHP/include/php/main -I$PHP/include/php/TSRM -I$PHP/include/php/Zend -I$PHP/include/php/ext"
B="$SRC/build/fuzz"
rm -rf "$B"; mkdir -p "$B"

# 1) The project (memprof.c, util.c) with the sanitizers; mayhem/config.h replaces configure's config.h.
for f in memprof util; do
  $CC $SANITIZER_FLAGS $DEBUG_FLAGS -fsanitize=fuzzer-no-link -O1 -fPIC -I"$SRC/mayhem" -I"$SRC" $PHP_INCLUDES -DHAVE_CONFIG_H -c "$SRC/$f.c" -o "$B/$f.o"
done
$CXX $SANITIZER_FLAGS $DEBUG_FLAGS -c "$SRC/mayhem/lsan_off.cc" -o "$B/lsan_off.o"
$CC $SANITIZER_FLAGS $DEBUG_FLAGS -c "$STANDALONE_FUZZ_MAIN" -o "$B/standalone_main.o"
$CC $SANITIZER_FLAGS $DEBUG_FLAGS -fsanitize=fuzzer-no-link -O1 -fPIC $PHP_INCLUDES -c "$SRC/mayhem/fuzz_memprof.c" -o "$B/fuzz_memprof.o"

# 2) Harness: libFuzzer binary + standalone reproducer.
LIBS="$PHP/lib/libphp.a -lJudy -lrt -lm -ldl -lpthread"
$CC $SANITIZER_FLAGS $DEBUG_FLAGS $LIB_FUZZING_ENGINE "$B/fuzz_memprof.o" "$B/memprof.o" "$B/util.o" "$B/lsan_off.o" $LIBS -o "$SRC/fuzz_memprof"
$CC $SANITIZER_FLAGS $DEBUG_FLAGS "$B/standalone_main.o" "$B/fuzz_memprof.o" "$B/memprof.o" "$B/util.o" "$B/lsan_off.o" $LIBS -o "$SRC/fuzz_memprof-standalone"

# 3) Test suite build: the extension as a normal shared object (project's normal flags) for upstream's phpt tests.
T="$SRC/build/ext-test"
rm -rf "$T"; mkdir -p "$T"
cp -r "$SRC"/*.c "$SRC"/*.h "$SRC"/config.m4 "$SRC"/tests "$T"/
( cd "$T" && "$PHP/bin/phpize" >/dev/null && ./configure --with-php-config="$PHP/bin/php-config" CFLAGS="-O1 $COVERAGE_FLAGS" >/dev/null && make -j"$MAYHEM_JOBS" >/dev/null )
test -f "$T/modules/memprof.so"
cp "$PHP/src/run-tests.php" "$T/"
