# chiakiPs4's screens on the Mac (see main.cpp). Needs brew freetype.
SRC := ../../src
FT := $(shell pkg-config --cflags --libs freetype2 2>/dev/null || echo -I/opt/homebrew/include/freetype2 -L/opt/homebrew/lib -lfreetype)

all: menu_preview
	./menu_preview

qrcodegen.o: ../../third_party/qrcodegen/qrcodegen.c
	clang -O2 -c -o $@ $<

menu_preview: main.cpp qrcodegen.o $(SRC)/menu.cpp $(SRC)/menu.h $(wildcard $(SRC)/ui/*)
	clang++ -std=c++17 -O2 -Wall -I$(SRC) -I../../third_party -o $@ main.cpp $(SRC)/menu.cpp $(SRC)/ui/orbis_menu_ui.cpp \
	  $(SRC)/ui/orbis_menu_paint.cpp qrcodegen.o $(FT) -lz

clean:
	rm -f menu_preview qrcodegen.o *.png

.PHONY: all clean
