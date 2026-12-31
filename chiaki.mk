# chiaki-lib for Orbis without CMake → build/libchiaki.a. Included by the Makefile.
# 06.11: remote/holepunch.c (PSN, over the internet) is in, patched for Orbis; aia.c without its OpenSSL half.

CHIAKI    := third_party/chiaki-ng
CHIAKI_TP := $(CHIAKI)/third-party
DEPS      := build/deps/prefix
GEN       := build/gen

CHIAKI_LIB_SRCS := $(filter-out \
	$(CHIAKI)/lib/src/aia_openssl.c \
	$(CHIAKI)/lib/src/ffmpegdecoder.c $(CHIAKI)/lib/src/pidecoder.c, \
	$(wildcard $(CHIAKI)/lib/src/*.c)) \
	$(CHIAKI)/lib/src/remote/rudp.c $(CHIAKI)/lib/src/remote/rudpsendbuffer.c $(GEN)/patched/remote/holepunch.c

# Upstream bugs fixed here, not in the submodule: patches/chiaki-ng/<file>-*.patch is applied to a copy
# of lib/src/<file>.c in $(GEN)/patched, which replaces the original in the build.
CHIAKI_PATCHES := $(wildcard patches/chiaki-ng/*.patch)
CHIAKI_PATCHED := $(sort $(foreach p,$(CHIAKI_PATCHES),$(firstword $(subst -, ,$(notdir $(p))))))
CHIAKI_LIB_SRCS := $(filter-out $(addprefix $(CHIAKI)/lib/src/,$(addsuffix .c,$(CHIAKI_PATCHED))),$(CHIAKI_LIB_SRCS)) \
	$(addprefix $(GEN)/patched/,$(addsuffix .c,$(CHIAKI_PATCHED)))

# 04.08: removing a patch changes no remaining file's mtime, so the copies also depend on the list itself
# (rewritten only when it changes). Without it a dropped probe patch stayed in the build.
CHIAKI_PATCH_LIST := $(GEN)/patched/patches.list
$(shell mkdir -p $(GEN)/patched; echo '$(CHIAKI_PATCHES)' | cmp -s - $(CHIAKI_PATCH_LIST) || echo '$(CHIAKI_PATCHES)' > $(CHIAKI_PATCH_LIST))

$(GEN)/patched/%.c: $(CHIAKI)/lib/src/%.c $(CHIAKI_PATCHES) $(CHIAKI_PATCH_LIST)
	@mkdir -p $(dir $@)
	cp $< $@.tmp
	for p in patches/chiaki-ng/$*-*.patch; do test -s $$p && patch -s -p1 -d $(dir $@) $(notdir $@).tmp < $$p || exit 1; done
	mv $@.tmp $@

# 06.11: holepunch.c polls its candidate sockets with select (chiaki-ng's Android branch, no libevent) and
# makes no IPv6 socket (as on the Switch): patches/chiaki-ng/remote/holepunch-orbis.patch, under -DCHIAKIPS4.
$(GEN)/patched/remote/holepunch.c: $(CHIAKI)/lib/src/remote/holepunch.c patches/chiaki-ng/remote/holepunch-orbis.patch
	@mkdir -p $(dir $@)
	cp $< $@.tmp
	patch -s -p1 -d $(dir $@) $(notdir $@).tmp < patches/chiaki-ng/remote/holepunch-orbis.patch
	mv $@.tmp $@

CHIAKI_SRCS := $(CHIAKI_LIB_SRCS) \
	$(GEN)/takion.pb.c \
	$(CHIAKI_TP)/nanopb/pb_common.c $(CHIAKI_TP)/nanopb/pb_decode.c $(CHIAKI_TP)/nanopb/pb_encode.c \
	$(addprefix $(CHIAKI_TP)/gf-complete/src/,gf.c gf_wgen.c gf_w4.c gf_w8.c gf_w16.c gf_w32.c gf_w64.c \
		gf_w128.c gf_rand.c gf_general.c gf_cpu.c) \
	$(addprefix $(CHIAKI_TP)/jerasure/src/,galois.c jerasure.c reed_sol.c cauchy.c liberation.c) \
	$(wildcard src/chiaki/*.c)

CHIAKI_OBJS := $(patsubst %.c,$(INTDIR)/chiaki/%.o,$(CHIAKI_SRCS))

CHIAKI_INCS := -I$(CHIAKI)/lib/include -I$(CHIAKI)/lib/src -I$(CHIAKI)/lib/src/remote -I$(GEN) -I$(CHIAKI_TP)/nanopb \
	-I$(CHIAKI_TP)/jerasure/include -I$(CHIAKI_TP)/gf-complete/include \
	-I$(CHIAKI_TP)/curl/include -I$(DEPS)/include

CHIAKI_CFLAGS := $(filter-out -Wall,$(CFLAGS)) $(CHIAKI_INCS) -w -include src/chiaki/orbis_compat.h \
	-DCHIAKI_LIB_ENABLE_MBEDTLS -DPB_C99_STATIC_ASSERT -DCHIAKIPS4 \
	-DCHIAKI_VERSION_MAJOR=1 -DCHIAKI_VERSION_MINOR=10 -DCHIAKI_VERSION_PATCH=0 -DCHIAKI_VERSION='"1.10.0-ps4"'

CHIAKI_LIBS := build/libchiaki.a $(DEPS)/lib/libcurl.a $(DEPS)/lib/libjson-c.a $(DEPS)/lib/libmbedtls.a $(DEPS)/lib/libmbedx509.a $(DEPS)/lib/libmbedcrypto.a \
	$(DEPS)/lib/libopus.a $(DEPS)/lib/libminiupnpc.a

# 06.03: one stamp for every lib build_deps.sh makes: as separate targets of one recipe, -j ran the script
# several times at once (and they broke each other's cmake trees)
DEPS_LIBS := $(DEPS)/lib/libmbedtls.a $(DEPS)/lib/libmbedx509.a $(DEPS)/lib/libmbedcrypto.a $(DEPS)/lib/libopus.a $(DEPS)/lib/libcurl.a $(DEPS)/lib/libjson-c.a $(DEPS)/lib/libminiupnpc.a
$(DEPS_LIBS): $(DEPS)/.stamp
$(DEPS)/.stamp: scripts/build_deps.sh cmake/orbis.cmake cmake/mbedtls_orbis_config.h src/chiaki/orbis_compat.h
	scripts/build_deps.sh
	touch $@

# config.h from lib/config.h.in: Opus on, no FFmpeg / Pi decoders.
$(GEN)/chiaki/config.h: $(CHIAKI)/lib/config.h.in chiaki.mk
	mkdir -p $(dir $@)
	sed -e 's/#cmakedefine01 CHIAKI_LIB_ENABLE_OPUS/#define CHIAKI_LIB_ENABLE_OPUS 1/' \
	    -e 's/#cmakedefine01 \(CHIAKI_LIB_ENABLE_[A-Z_]*\)/#define \1 0/' $< > $@

# takion.proto → takion.pb.{c,h} with chiaki-ng's nanopb generator (protoc and protobuf from a venv).
VENV := build/venv
$(VENV)/bin/python:
	python3 -m venv $(VENV)
	$(VENV)/bin/pip install -q protobuf grpcio-tools

$(GEN)/takion.pb.c $(GEN)/takion.pb.h: $(CHIAKI)/lib/protobuf/takion.proto | $(VENV)/bin/python
	mkdir -p $(GEN)
	$(VENV)/bin/python -m grpc_tools.protoc -o $(GEN)/takion.pb -I$(CHIAKI)/lib/protobuf $<
	cd $(GEN) && ../../$(VENV)/bin/python ../../$(CHIAKI_TP)/nanopb/generator/nanopb_generator.py takion.pb

$(CHIAKI_OBJS): $(GEN)/chiaki/config.h $(GEN)/takion.pb.h $(DEPS)/lib/libmbedcrypto.a $(DEPS)/lib/libopus.a $(DEPS)/lib/libminiupnpc.a

$(INTDIR)/chiaki/%.o: %.c chiaki.mk src/chiaki/orbis_compat.h
	@mkdir -p $(dir $@)
	$(CC) $(CHIAKI_CFLAGS) -c $< -o $@

build/libchiaki.a: $(CHIAKI_OBJS)
	rm -f $@
	$(LLVM_BIN)/llvm-ar rcs $@ $^

# keep the patched copies (make would delete them as intermediates and rebuild every time)
.SECONDARY: $(addprefix $(GEN)/patched/,$(addsuffix .c,$(CHIAKI_PATCHED))) $(GEN)/patched/remote/holepunch.c

# 03.03: H.264 decoding (libavcodec drags in libswresample for its own Opus decoder) with PacBrew's FFmpeg 5.0 for OpenOrbis (software, --disable-hwaccels), the build the
# Lumen player plays 1080p with. Copied from Lumen's unpacked PacBrew sysroot (PACBREW_SYSROOT) into
# build/deps/pacbrew; nothing is rebuilt.
PACBREW_SYSROOT ?= $(HOME)/repositories/lumen/third_party/pacbrew/sysroot
PACBREW         := build/deps/pacbrew
# 06.02: FreeType (+ the libpng / libbz2 it was built with) for the menu's fonts, from the same sysroot
FFMPEG_LIBS     := $(PACBREW)/lib/libswscale.a $(PACBREW)/lib/libavcodec.a $(PACBREW)/lib/libswresample.a $(PACBREW)/lib/libavutil.a \
	$(PACBREW)/lib/libfreetype.a $(PACBREW)/lib/libpng16.a $(PACBREW)/lib/libbz2.a $(PACBREW)/lib/libz.a

# one stamp: the libraries as separate targets of one recipe ran it once each under -j (a race on rm -rf)
$(FFMPEG_LIBS): $(PACBREW)/.stamp
$(PACBREW)/.stamp: chiaki.mk
	@test -f $(PACBREW_SYSROOT)/lib/libavcodec.a || { echo "PACBREW_SYSROOT=$(PACBREW_SYSROOT): no libavcodec.a (Lumen's third_party/pacbrew/sysroot)"; exit 1; }
	rm -rf $(PACBREW) && mkdir -p $(PACBREW)/lib $(PACBREW)/include
	cp $(addprefix $(PACBREW_SYSROOT)/lib/,libswscale.a libavcodec.a libswresample.a libavutil.a libfreetype.a libpng16.a libbz2.a libz.a) $(PACBREW)/lib/
	cp -R $(addprefix $(PACBREW_SYSROOT)/include/,libavcodec libavutil libswscale freetype2 zlib.h zconf.h) $(PACBREW)/include/
	touch $@
