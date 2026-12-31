# chiakiPs4 — chiaki-ng Remote Play client for PS4 (OpenOrbis). One PKG per rung: bump VERSION.
#   make -j            → ChiakiPS4.pkg
#   make upload        → GoldHEN FTP → /data/pkg/ChiakiPS4.pkg
#   make fetch-log     → _boot_latest.log (from /data/chiakips4/boot.log)
#   make account-id    → PSN AccountID (once; put it in local.env as CHIAKI_ACCOUNT_ID)
#   make regist PIN=…  → register with the PS5 while the app runs

VERSION    := 06.17
TITLE      := chiaki PS4
TITLE_ID   := CHKI00001
CONTENT_ID := IV0000-CHKI00001_00-CHIAKIPS40000000
PKG_NAME   := ChiakiPS4.pkg

OO_PS4_TOOLCHAIN ?= $(HOME)/OpenOrbis/PS4Toolchain
export OO_PS4_TOOLCHAIN
TOOLCHAIN := $(OO_PS4_TOOLCHAIN)

HOST := $(shell uname -s | tr A-Z a-z)
ifeq ($(HOST),darwin)
  # OpenOrbis ships x86_64 Mach-O tools (Rosetta 2 on Apple Silicon); brew llvm + lld for the compiler.
  CDIR  := macos
  FSELF := create-fself-macos
  LLVM_BIN ?= $(firstword $(wildcard /opt/homebrew/opt/llvm/bin /usr/local/opt/llvm/bin))
  LLD_BIN  ?= $(firstword $(wildcard /opt/homebrew/opt/lld/bin /usr/local/opt/lld/bin) $(LLVM_BIN))
else
  CDIR  := linux
  FSELF := create-fself
  LLD_BIN ?= $(LLVM_BIN)
endif
ifneq ($(LLVM_BIN),)
  CC := $(LLVM_BIN)/clang
  LD := $(LLD_BIN)/ld.lld
else
  CC := clang
  LD := ld.lld
endif
CDIRBIN := $(TOOLCHAIN)/bin/$(CDIR)
INTDIR  := build

CFLAGS := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -O2 -Wall -std=gnu11 \
	-isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -Isrc \
	-D__PS4__ -D__ORBIS__ -DCHIAKIPS4_VERSION='"$(VERSION)"'

LDFLAGS := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x --eh-frame-hdr \
	$(TOOLCHAIN)/lib/crt1.o -L$(TOOLCHAIN)/lib \
	-lScePigletv2VSH -lScePrecompiledShaders -lScePad -lSceUserService -lSceSysmodule -lSceAudioOut \
	-lSceNet -lSceNetCtl -lSceRandom -lSceSystemService -lkernel -lc -lc++ -lpthread -lm

SRCS := $(wildcard src/*.c)
CXXSRCS := $(wildcard src/*.cpp) $(wildcard src/ui/*.cpp) # 06.02: the menu (C++, from the HL2 port)
OBJS := $(patsubst src/%.c,$(INTDIR)/%.o,$(SRCS)) $(patsubst src/%.cpp,$(INTDIR)/%.o,$(CXXSRCS)) $(INTDIR)/qrcodegen.o
LIBMODULES := sce_module/libc.prx sce_module/libSceFios2.prx

all: $(PKG_NAME)

include chiaki.mk

$(INTDIR):
	mkdir -p $@

$(INTDIR)/%.o: src/%.c Makefile | $(INTDIR)
	$(CC) $(CFLAGS) $(CHIAKI_INCS) -I$(PACBREW)/include -Ithird_party/qrcodegen -DCHIAKI_LIB_ENABLE_MBEDTLS -c $< -o $@

CXX := $(patsubst %clang,%clang++,$(CC))
CXXFLAGS := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -O2 -Wall -std=c++17 -fno-exceptions -fno-rtti \
	-isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include/c++/v1 -isystem $(TOOLCHAIN)/include -Isrc -Ithird_party \
	-I$(PACBREW)/include/freetype2 -D__PS4__ -D__ORBIS__

$(INTDIR)/%.o: src/%.cpp src/menu.h $(wildcard src/ui/*.h) Makefile $(FFMPEG_LIBS) | $(INTDIR)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(INTDIR)/qrcodegen.o: third_party/qrcodegen/qrcodegen.c | $(INTDIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJS): $(GEN)/chiaki/config.h $(GEN)/takion.pb.h $(FFMPEG_LIBS) | $(DEPS)/.stamp

eboot.bin: $(OBJS) $(CHIAKI_LIBS) $(FFMPEG_LIBS) Makefile
	$(LD) $(OBJS) $(CHIAKI_LIBS) $(FFMPEG_LIBS) -o $(INTDIR)/eboot.elf $(LDFLAGS)
	$(CDIRBIN)/$(FSELF) -in=$(INTDIR)/eboot.elf -out=$(INTDIR)/eboot.oelf --eboot eboot.bin --paid 0x3800000000000011 \
		--authinfo $(AUTHINFO)

cacert.pem: assets/cacert.pem
	cp -f $< $@

%.ttf: assets/fonts/%.ttf
	cp -f $< $@

sce_sys/about/right.sprx:
	mkdir -p $(dir $@)
	cp -f $(TOOLCHAIN)/samples/hello_world/$@ $@

sce_module/%.prx:
	mkdir -p $(dir $@)
	cp -f $(TOOLCHAIN)/samples/hello_world/$@ $@

# 03.06: Piglet (libScePigletv2VSH) gave EGL_NO_DISPLAY in 03.05 with plain game caps. Lumen, whose Piglet
# works, signs with these system caps and sets ATTRIBUTE 32 / CATEGORY gde (as SysHUD / Apollo do).
AUTHINFO := 000000000000000000000000001C004000FF000000000080000000000000000000000000000000000000008000400040000000000000008000000000000000080040FFFF000000F000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000

sce_sys/param.sfo: Makefile
	$(CDIRBIN)/PkgTool.Core sfo_new $@
	$(CDIRBIN)/PkgTool.Core sfo_setentry $@ APP_TYPE --type Integer --maxsize 4 --value 1
	$(CDIRBIN)/PkgTool.Core sfo_setentry $@ APP_VER --type Utf8 --maxsize 8 --value '$(VERSION)'
	$(CDIRBIN)/PkgTool.Core sfo_setentry $@ ATTRIBUTE --type Integer --maxsize 4 --value 32
	$(CDIRBIN)/PkgTool.Core sfo_setentry $@ CATEGORY --type Utf8 --maxsize 4 --value 'gde'
	$(CDIRBIN)/PkgTool.Core sfo_setentry $@ CONTENT_ID --type Utf8 --maxsize 48 --value '$(CONTENT_ID)'
	$(CDIRBIN)/PkgTool.Core sfo_setentry $@ DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
	$(CDIRBIN)/PkgTool.Core sfo_setentry $@ SYSTEM_VER --type Integer --maxsize 4 --value 0
	$(CDIRBIN)/PkgTool.Core sfo_setentry $@ TITLE --type Utf8 --maxsize 128 --value '$(TITLE)'
	$(CDIRBIN)/PkgTool.Core sfo_setentry $@ TITLE_ID --type Utf8 --maxsize 12 --value '$(TITLE_ID)'
	$(CDIRBIN)/PkgTool.Core sfo_setentry $@ VERSION --type Utf8 --maxsize 8 --value '$(VERSION)'

# 06.01: cacert.pem: the Mozilla roots (from macOS /etc/ssl/cert.pem) for curl's TLS to Sony, at /app0/cacert.pem
# 06.02: the menu's fonts (GamepadUI's: DIN 1451 alt, Noto Sans under the SIL OFL) in /app0. In the PKG's root:
# create-gp4 writes no directory entries, and PkgTool cannot place a file in a missing directory.
FONTS := din1451alt.ttf notosans-regular.ttf
PKG_FILES := eboot.bin cacert.pem $(FONTS) sce_sys/param.sfo sce_sys/icon0.png sce_sys/about/right.sprx $(LIBMODULES)

pkg.gp4: $(PKG_FILES)
	$(CDIRBIN)/create-gp4 -out $@ --content-id=$(CONTENT_ID) --files "$(PKG_FILES)"

$(PKG_NAME): pkg.gp4
	$(CDIRBIN)/PkgTool.Core pkg_build $< .
	cp -f $(CONTENT_ID).pkg $@
	@echo "Built $@ — $(TITLE) $(VERSION)"

upload: $(PKG_NAME)
	scripts/upload.sh $(PKG_NAME)

fetch-log:
	scripts/fetch_log.sh

# Registration (rung 02): make regist PIN=12345678 [ACCOUNT=<base64>]
regist:
	scripts/regist.sh '$(PIN)' $(ACCOUNT)

# PSN AccountID (base64) of the account that owns the PS5: chiaki-ng's script, browser login to Sony.
account-id: $(VENV)/bin/python
	$(VENV)/bin/pip install -q requests
	$(VENV)/bin/python $(CHIAKI)/scripts/psn-account-id.py

clean:
	rm -rf $(INTDIR) eboot.bin cacert.pem *.ttf pkg.gp4 $(CONTENT_ID).pkg $(PKG_NAME) sce_sys/param.sfo sce_sys/about sce_module

.PHONY: all upload fetch-log regist account-id clean
