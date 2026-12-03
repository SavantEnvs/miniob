# syntax=docker/dockerfile:1.7
#
# Commit image for miniob (oceanbase/miniob): a teaching SQL database (flex/bison SQL parser,
# optimizer, executor, heap/B+tree storage, clog). Built on the org base image.
#
#   DOCKER_BUILDKIT=1 docker build -f mayhem/Dockerfile --build-arg COMMIT=$(git rev-parse HEAD) -t miniob .
FROM ghcr.io/savantenvs/base:20261023

ARG COMMIT
ARG REPO_URL
ARG SOURCE_DATE_EPOCH
ARG SANITIZER_FLAGS
ARG COVERAGE_FLAGS=
ARG MAYHEM_JOBS=

# googletest is only for the unit-test oracle (mayhem/test.sh).
# miniob's own build.sh fetches its deps as git submodules (deps/3rd/*) and installs them into the
# tree. Instead, build each once here from the commit the submodule pins, into a static prefix under
# /opt/toolchains/deps (SPEC §6.2 item 19), uninstrumented, -g -gdwarf-3, no .so. build.sh points
# CMAKE_PREFIX_PATH at them, so the re-run needs no network.
USER root
SHELL ["/bin/bash", "-c"]
ARG LIBEVENT_SHA=5df3037d10556bfcb675bc73e516978b75fc7bc7
ARG JSONCPP_SHA=8190e061bc2d95da37479a638aa2c9e483e58ec6
ARG REPLXX_SHA=1f149bfe20bf6e49c1afd4154eaf0032c8c2fda2
ARG GOOGLETEST_SHA=974e18ee6f146a2418f9cea83170c640e7d622d6
RUN set -eux; \
    dep() { name="$1" url="$2" sha="$3"; shift 3; \
      d="/opt/toolchains/deps/${name}-${sha:0:12}"; mkdir -p "$d/src" /tmp/dep-build; \
      git -C "$d/src" init -q; git -C "$d/src" fetch -q --depth 1 "$url" "$sha"; \
      git -C "$d/src" checkout -q FETCH_HEAD; test "$(git -C "$d/src" rev-parse HEAD)" = "$sha"; \
      rm -rf "$d/src/.git"; \
      cmake -S "$d/src" -B /tmp/dep-build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
        -DCMAKE_C_FLAGS="-O2 -g -gdwarf-3 -fPIC" -DCMAKE_CXX_FLAGS="-O2 -g -gdwarf-3 -fPIC" \
        -DCMAKE_INSTALL_PREFIX="$d" -DCMAKE_INSTALL_LIBDIR=lib -DBUILD_SHARED_LIBS=OFF "$@"; \
      cmake --build /tmp/dep-build -j"$(nproc)"; cmake --install /tmp/dep-build; \
      rm -rf /tmp/dep-build; find "$d" -name '*.so*' -delete; chmod -R a+rX,go-w "$d"; }; \
    dep libevent https://github.com/libevent/libevent "$LIBEVENT_SHA" \
        -DEVENT__DISABLE_OPENSSL=ON -DEVENT__LIBRARY_TYPE=STATIC -DEVENT__DISABLE_TESTS=ON \
        -DEVENT__DISABLE_SAMPLES=ON -DEVENT__DISABLE_BENCHMARK=ON -DEVENT__DISABLE_REGRESS=ON -DEVENT__DISABLE_MBEDTLS=ON; \
    dep jsoncpp https://github.com/open-source-parsers/jsoncpp "$JSONCPP_SHA" \
        -DJSONCPP_WITH_TESTS=OFF -DJSONCPP_WITH_POST_BUILD_UNITTEST=OFF -DBUILD_STATIC_LIBS=ON \
        -DBUILD_OBJECT_LIBS=OFF -DJSONCPP_WITH_PKGCONFIG_SUPPORT=OFF; \
    dep replxx https://github.com/AmokHuginnsson/replxx "$REPLXX_SHA" \
        -DREPLXX_BUILD_EXAMPLES=OFF -DREPLXX_BUILD_PACKAGE=OFF; \
    dep googletest https://github.com/google/googletest "$GOOGLETEST_SHA" -Dgtest_force_shared_crt=ON
USER mayhem
SHELL ["/bin/sh", "-c"]

WORKDIR /mayhem
COPY --chown=2000:2000 . /mayhem

RUN if [ -x /opt/mayhem/ccache/prefill ]; then /opt/mayhem/ccache/prefill bash mayhem/build.sh; \
    else bash mayhem/build.sh; fi

RUN if [ -f mayhem/test.sh ]; then bash mayhem/test.sh; else echo "no mayhem/test.sh"; fi

LABEL org.opencontainers.image.source="${REPO_URL}" \
      org.opencontainers.image.revision="${COMMIT}" \
      rlenv.tier="commit" \
      rlenv.source_date_epoch="${SOURCE_DATE_EPOCH}" \
      rlenv.user="mayhem"

USER mayhem
SHELL ["/bin/sh", "-c"]
WORKDIR /mayhem
