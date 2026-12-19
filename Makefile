CC         := clang
CFLAGS     := -std=c11 -O2 -Wall -Wextra -Werror -arch arm64 -Isrc
OBJCFLAGS  := -O2 -Wall -Wextra -Werror -arch arm64 -fobjc-arc -Isrc
ASFLAGS    := -arch arm64 -Wall -Wextra -Werror -Isrc
SANFLAGS   := -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -arch arm64 -Isrc
FRAMEWORKS := -framework Cocoa -framework QuartzCore -framework CoreGraphics -framework IOSurface -framework CoreVideo
SAVER_FW   := $(FRAMEWORKS) -framework ScreenSaver

BIN        := chronara-g9-live
SAVER      := ChronaraG9.saver
SAVER_BIN  := $(SAVER)/Contents/MacOS/ChronaraG9
TEST_BIN   := test_g9_neon
TEST_SAN   := test_g9_neon_san

.PHONY: all saver test install-saver clean

all: $(BIN) $(SAVER)

g9_neon.o: src/g9_neon.S src/g9_neon_abi.h
	$(CC) $(ASFLAGS) -c src/g9_neon.S -o $@

test_abi_canary.o: tests/test_abi_canary.S src/g9_neon_abi.h
	$(CC) $(ASFLAGS) -c tests/test_abi_canary.S -o $@

g9_engine.o: src/g9_engine.c src/g9_engine.h src/g9_neon_abi.h
	$(CC) $(CFLAGS) -c src/g9_engine.c -o $@

g9_saver_engine.o: src/saver/g9_saver_engine.c src/saver/g9_saver_engine.h src/g9_neon_abi.h
	$(CC) $(CFLAGS) -c src/saver/g9_saver_engine.c -o $@

g9_app.o: src/g9_app.m src/g9_engine.h src/g9_neon_abi.h
	$(CC) $(OBJCFLAGS) -c src/g9_app.m -o $@

ChronaraG9View.o: src/saver/ChronaraG9View.m src/saver/g9_saver_engine.h src/g9_engine.h src/g9_neon_abi.h
	$(CC) $(OBJCFLAGS) -c src/saver/ChronaraG9View.m -o $@

$(BIN): g9_app.o g9_engine.o g9_neon.o
	$(CC) -arch arm64 -fobjc-arc $^ -o $@ $(FRAMEWORKS)

saver: $(SAVER)

$(SAVER): ChronaraG9View.o g9_saver_engine.o g9_engine.o g9_neon.o src/saver/Info.plist
	mkdir -p $(SAVER)/Contents/MacOS $(SAVER)/Contents/Resources
	cp -f src/saver/Info.plist $(SAVER)/Contents/Info.plist
	$(CC) -bundle -arch arm64 -fobjc-arc ChronaraG9View.o g9_saver_engine.o g9_engine.o g9_neon.o -o $(SAVER_BIN) $(SAVER_FW)
	codesign --force --sign - $(SAVER)

install-saver: $(SAVER)
	mkdir -p "$$HOME/Library/Screen Savers"
	rm -rf "$$HOME/Library/Screen Savers/$(SAVER)"
	cp -R $(SAVER) "$$HOME/Library/Screen Savers/$(SAVER)"
	@echo "Installed $$HOME/Library/Screen Savers/$(SAVER)"

$(TEST_BIN): tests/test_g9_neon.c src/g9_engine.c src/saver/g9_saver_engine.c g9_neon.o test_abi_canary.o
	$(CC) $(CFLAGS) tests/test_g9_neon.c src/g9_engine.c src/saver/g9_saver_engine.c g9_neon.o test_abi_canary.o -o $@ -lm

$(TEST_SAN): tests/test_g9_neon.c src/g9_engine.c src/saver/g9_saver_engine.c g9_neon.o test_abi_canary.o
	$(CC) $(SANFLAGS) tests/test_g9_neon.c src/g9_engine.c src/saver/g9_saver_engine.c g9_neon.o test_abi_canary.o -o $@ -lm

test: $(TEST_SAN) $(TEST_BIN)
	./$(TEST_SAN)
	./$(TEST_BIN)

clean:
	rm -rf *.o *.dSYM $(BIN) $(SAVER) $(TEST_BIN) $(TEST_SAN)
