#!/usr/bin/env bash
# Cross-build chiaki-lib's static deps for Orbis into build/deps/prefix (cmake/orbis.cmake).
# LAN stage: mbedtls 2.28 + opus. curl / json-c / libevent / miniupnpc join at rung 06 (PSN).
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

echo "[deps] done → $prefix"
