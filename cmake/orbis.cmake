# CMake toolchain for OpenOrbis static libraries (deps of chiaki-lib). Used by scripts/build_deps.sh.
set(CMAKE_SYSTEM_NAME FreeBSD)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

if(NOT DEFINED ENV{OO_PS4_TOOLCHAIN})
	set(ENV{OO_PS4_TOOLCHAIN} "$ENV{HOME}/OpenOrbis/PS4Toolchain")
endif()
set(OO_PS4_TOOLCHAIN "$ENV{OO_PS4_TOOLCHAIN}")

foreach(_p "$ENV{LLVM_BIN}" /opt/homebrew/opt/llvm/bin /usr/local/opt/llvm/bin)
	if(NOT ORBIS_LLVM_BIN AND EXISTS "${_p}/clang")
		set(ORBIS_LLVM_BIN "${_p}")
	endif()
endforeach()
set(CMAKE_C_COMPILER "${ORBIS_LLVM_BIN}/clang")
set(CMAKE_CXX_COMPILER "${ORBIS_LLVM_BIN}/clang++")
set(CMAKE_AR "${ORBIS_LLVM_BIN}/llvm-ar")
set(CMAKE_RANLIB "${ORBIS_LLVM_BIN}/llvm-ranlib")
set(CMAKE_C_COMPILER_TARGET x86_64-pc-freebsd12-elf)
set(CMAKE_CXX_COMPILER_TARGET x86_64-pc-freebsd12-elf)

set(CMAKE_SYSROOT "${OO_PS4_TOOLCHAIN}")
set(_orbis_flags "-fPIC -funwind-tables -D__PS4__ -D__ORBIS__")
set(CMAKE_C_FLAGS_INIT "${_orbis_flags}")
set(CMAKE_CXX_FLAGS_INIT "${_orbis_flags}")
# Headers live in <toolchain>/include, not <sysroot>/usr/include; kept apart from CMAKE_C_FLAGS so a
# dep's -DCMAKE_C_FLAGS=... cannot drop them.
set(CMAKE_C_STANDARD_INCLUDE_DIRECTORIES "${OO_PS4_TOOLCHAIN}/include")
set(CMAKE_CXX_STANDARD_INCLUDE_DIRECTORIES "${OO_PS4_TOOLCHAIN}/include/c++/v1" "${OO_PS4_TOOLCHAIN}/include")

# Only static libraries: try_compile must not try to link an Orbis executable.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

set(CMAKE_FIND_ROOT_PATH "${OO_PS4_TOOLCHAIN}" "${ORBIS_DEPS_PREFIX}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
