#!/usr/bin/env bash
# Cross-build chiaki-lib's static deps for Orbis into build/deps/prefix (cmake/orbis.cmake).
# mbedtls 2.28 + opus; 06.01: curl (HTTPS over mbedtls) + json-c for the PSN sign-in and holepunch;
# 06.11: miniupnpc (holepunch asks the router for a port mapping).
#   build_deps.sh            # build what is missing
#   build_deps.sh --force    # rebuild everything
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
export OO_PS4_TOOLCHAIN="${OO_PS4_TOOLCHAIN:-$HOME/OpenOrbis/PS4Toolchain}"
prefix="$root/build/deps/prefix"
work="$root/build/deps/work"
force=0; [ "${1:-}" = "--force" ] && force=1
mkdir -p "$prefix" "$work"

cmake_dep() {  # cmake_dep <name> <srcdir> <stamp-file-in-prefix> [cmake args...]
	local name="$1" src="$2" stamp="$3"; shift 3
	if [ $force = 0 ] && [ -f "$prefix/$stamp" ]; then echo "[deps] $name: up to date"; return; fi
	echo "[deps] $name"
	rm -rf "$work/$name"
	cmake -S "$src" -B "$work/$name" -G "Unix Makefiles" \
		-DCMAKE_TOOLCHAIN_FILE="$root/cmake/orbis.cmake" -DORBIS_DEPS_PREFIX="$prefix" \
		-DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 "$@" > "$work/$name.cmake.log" 2>&1 \
		|| { tail -30 "$work/$name.cmake.log"; exit 1; }
	cmake --build "$work/$name" -j "$(sysctl -n hw.ncpu 2>/dev/null || nproc)" > "$work/$name.build.log" 2>&1 \
		|| { grep -m20 -B2 -A6 "error" "$work/$name.build.log" || tail -30 "$work/$name.build.log"; exit 1; }
	cmake --install "$work/$name" > /dev/null
}

cmake_dep mbedtls "$root/third_party/mbedtls" lib/libmbedcrypto.a \
	-DENABLE_PROGRAMS=OFF -DENABLE_TESTING=OFF -DUSE_SHARED_MBEDTLS_LIBRARY=OFF \
	-DCMAKE_C_FLAGS="-fPIC -funwind-tables -D__PS4__ -D__ORBIS__ -DMBEDTLS_USER_CONFIG_FILE='\"$root/cmake/mbedtls_orbis_config.h\"'"

cmake_dep opus "$root/third_party/opus" lib/libopus.a \
	-DOPUS_BUILD_PROGRAMS=OFF -DOPUS_BUILD_TESTING=OFF -DOPUS_INSTALL_CMAKE_CONFIG_MODULE=OFF \
	-DOPUS_X86_MAY_HAVE_SSE4_1=OFF -DOPUS_X86_MAY_HAVE_AVX2=OFF -DOPUS_DISABLE_INTRINSICS=OFF

# 06.11: the CA bundle is curl's default (/app0/cacert.pem, in the PKG): holepunch.c's requests set none.
# 06.01: curl, HTTP(S) only, TLS from our mbedtls. Force-included orbis_compat.h routes its getaddrinfo to ours
# (chiakips4_getaddrinfo: numeric hosts, and names through our own DNS client: the console's DNS blocks Sony).
compat="-include $root/src/chiaki/orbis_compat.h"
cmake_dep curl "$root/third_party/chiaki-ng/third-party/curl" lib/libcurl.a \
	-DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON -DBUILD_CURL_EXE=OFF -DBUILD_TESTING=OFF -DBUILD_LIBCURL_DOCS=OFF \
	-DBUILD_MISC_DOCS=OFF -DENABLE_CURL_MANUAL=OFF \
	-DCURL_USE_MBEDTLS=ON -DCURL_USE_OPENSSL=OFF -DMBEDTLS_INCLUDE_DIR="$prefix/include" \
	-DMBEDTLS_LIBRARY="$prefix/lib/libmbedtls.a" -DMBEDX509_LIBRARY="$prefix/lib/libmbedx509.a" \
	-DMBEDCRYPTO_LIBRARY="$prefix/lib/libmbedcrypto.a" \
	-DHTTP_ONLY=ON -DCURL_DISABLE_LDAP=ON -DUSE_LIBIDN2=OFF -DCURL_USE_LIBPSL=OFF -DCURL_USE_LIBSSH2=OFF \
	-DCURL_ZLIB=OFF -DCURL_BROTLI=OFF -DCURL_ZSTD=OFF -DUSE_NGHTTP2=OFF -DENABLE_THREADED_RESOLVER=OFF \
	-DHAVE__FSEEKI64=OFF -DHAVE_STROPTS_H=OFF -DHAVE_EVENTFD=OFF -DENABLE_IPV6=OFF -DENABLE_UNIX_SOCKETS=OFF -DCURL_CA_BUNDLE=/app0/cacert.pem -DCURL_CA_PATH=none -DCURL_DISABLE_NETRC=ON \
	-DCMAKE_C_FLAGS="-fPIC -funwind-tables -D__PS4__ -D__ORBIS__ -DSOL_IP=0 $compat"

cmake_dep json-c "$root/third_party/json-c" lib/libjson-c.a \
	-DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON -DBUILD_TESTING=OFF -DBUILD_APPS=OFF -DDISABLE_EXTRA_LIBS=ON \
	-DCMAKE_C_FLAGS="-fPIC -funwind-tables -D__PS4__ -D__ORBIS__"

# 06.11: UPnP port mapping for holepunch (chiaki-ng links it unconditionally); a static lib only
cmake_dep miniupnpc "$root/third_party/miniupnp/miniupnpc" lib/libminiupnpc.a \
	-DUPNPC_BUILD_STATIC=ON -DUPNPC_BUILD_SHARED=OFF -DUPNPC_BUILD_TESTS=OFF -DUPNPC_BUILD_SAMPLE=OFF \
	-DCMAKE_C_FLAGS="-fPIC -funwind-tables -D__PS4__ -D__ORBIS__ $compat"

echo "[deps] done → $prefix"
