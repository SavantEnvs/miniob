#!/usr/bin/env bash
# mayhem/build.sh — build miniob's fuzz harnesses (sanitized) and its unit tests (normal flags).
# Dependencies (libevent, jsoncpp, replxx, googletest at the commits upstream's submodules pin) are
# prebuilt by mayhem/Dockerfile under /opt/toolchains/deps; nothing here touches the network.
set -euo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH
: "${SANITIZER_FLAGS=-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer}"
: "${DEBUG_FLAGS:=-g -gdwarf-3}"
: "${CC:=clang}" ; : "${CXX:=clang++}" ; : "${LIB_FUZZING_ENGINE:=-fsanitize=fuzzer}"
: "${MAYHEM_JOBS:=$(nproc)}"
: "${COVERAGE_FLAGS=}"
: "${SRC:=/mayhem}"
export CC CXX
cd "$SRC"

DEPS=/opt/toolchains/deps
PREFIX="$(echo $DEPS/libevent-* $DEPS/jsoncpp-* $DEPS/replxx-* $DEPS/googletest-* | tr ' ' ';')"

# Upstream's CMakeLists overwrites CMAKE_CXX_FLAGS with CMAKE_COMMON_FLAGS (then appends -Wall -Werror
# and the build-type flags), so the sanitizer/coverage flags go in CMAKE_COMMON_FLAGS; the
# per-config flags are appended last, so DWARF 3 and -Wno-error (clang-19 warns where upstream's
# compilers did not) win. ENABLE_ASAN=OFF: upstream's switch would add its own -fsanitize=address.
common_opts=(-G Ninja -DCMAKE_BUILD_TYPE=Release -DENABLE_ASAN=OFF -DWITH_BENCHMARK=OFF
  -DWITH_CPPLINGS=OFF -DWITH_MEMTRACER=OFF -DCONCURRENCY=OFF "-DCMAKE_PREFIX_PATH=$PREFIX")

# 1) the project, sanitized + coverage-instrumented for the fuzzers
FUZZ_COMMON="$SANITIZER_FLAGS -fsanitize=fuzzer-no-link"
cmake -S . -B build_fuzz "${common_opts[@]}" -DWITH_UNIT_TESTS=OFF \
  "-DCMAKE_COMMON_FLAGS=$FUZZ_COMMON" \
  "-DCMAKE_CXX_FLAGS_RELEASE=-O1 $DEBUG_FLAGS -Wno-error" "-DCMAKE_C_FLAGS_RELEASE=-O1 $DEBUG_FLAGS -Wno-error"
cmake --build build_fuzz -j"$MAYHEM_JOBS" --target observer_static clog_dump

# 2) harnesses, each linked twice: libFuzzer binary + run-once standalone reproducer
L=build_fuzz/lib
LIBS=("$L/libobserver.a" "$L/liboblsm.a" "$L/libcommon.a"
  $DEPS/libevent-*/lib/libevent_pthreads.a $DEPS/libevent-*/lib/libevent_core.a
  $DEPS/jsoncpp-*/lib/libjsoncpp.a $DEPS/replxx-*/lib/libreplxx*.a -lpthread -ldl -lm)
INCS=(-Isrc/observer -Isrc -I. -Ideps -Isrc/observer/sql/parser)
for d in $DEPS/libevent-*/include $DEPS/jsoncpp-*/include $DEPS/replxx-*/include; do INCS+=("-I$d"); done
CXXF=(-std=c++20 -DUNIX -DLINUX -O1 $SANITIZER_FLAGS $DEBUG_FLAGS)
mkdir -p build_fuzz/mayhem
$CXX $SANITIZER_FLAGS $DEBUG_FLAGS -c mayhem/lsan_off.cc -o build_fuzz/mayhem/lsan_off.o
$CC $SANITIZER_FLAGS $DEBUG_FLAGS -c "$STANDALONE_FUZZ_MAIN" -o build_fuzz/mayhem/standalone_main.o

build_harness() {  # <name> <source> [extra flags...]
  local name="$1" src="$2"; shift 2
  $CXX "${CXXF[@]}" "$@" "${INCS[@]}" -c "$src" -o "build_fuzz/mayhem/$name.o"
  $CXX "${CXXF[@]}" $LIB_FUZZING_ENGINE "build_fuzz/mayhem/$name.o" build_fuzz/mayhem/lsan_off.o \
    "${LIBS[@]}" -o "$SRC/$name"
  $CXX "${CXXF[@]}" build_fuzz/mayhem/standalone_main.o "build_fuzz/mayhem/$name.o" build_fuzz/mayhem/lsan_off.o \
    "${LIBS[@]}" -o "$SRC/$name-standalone"
}
build_harness sql_fuzzer mayhem/harnesses/sql_fuzzer.cpp
build_harness sql_mvcc_fuzzer mayhem/harnesses/sql_fuzzer.cpp '-DMINIOB_TRX_KIT="mvcc"' '-DMINIOB_LOG_HANDLER="disk"'
build_harness load_data_fuzzer mayhem/harnesses/sql_fuzzer.cpp -DMINIOB_LOAD_DATA
build_harness mysql_fuzzer mayhem/harnesses/mysql_fuzzer.cpp
build_harness db_files_fuzzer mayhem/harnesses/db_files_fuzzer.cpp
build_harness parse_fuzzer mayhem/harnesses/parse_fuzzer.cpp
build_harness clog_dump_fuzzer mayhem/harnesses/clog_dump_fuzzer.cpp
build_harness ini_fuzzer mayhem/harnesses/ini_fuzzer.cpp
build_harness oblsm_manifest_fuzzer mayhem/harnesses/oblsm_manifest_fuzzer.cpp

# 3) the unit tests (googletest), normal flags, for mayhem/test.sh
cmake -S . -B build_test "${common_opts[@]}" -DWITH_UNIT_TESTS=ON \
  "-DCMAKE_COMMON_FLAGS=$COVERAGE_FLAGS" \
  "-DCMAKE_CXX_FLAGS_RELEASE=-O2 -g -Wno-error" "-DCMAKE_C_FLAGS_RELEASE=-O2 -g -Wno-error"
cmake --build build_test -j"$MAYHEM_JOBS"
