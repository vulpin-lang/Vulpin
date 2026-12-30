CC ?= cc
CPPFLAGS ?= -Iinclude
CFLAGS ?= -O2 -std=c11 -Wall -Wextra -Wpedantic
LDLIBS ?= -lm
TARGET := vulpin
SRC := src/vulpin.c src/colors.c
PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
DESTDIR ?=

.PHONY: all clean test install uninstall
all: $(TARGET)

$(TARGET): $(SRC) include/vulpin/colors.h include/vulpin/version.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SRC) -o $(TARGET) $(LDLIBS)

test:
	cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
	cmake --build build --config Release
	ctest --test-dir build -C Release --output-on-failure

install: $(TARGET)
	mkdir -p "$(DESTDIR)$(BINDIR)"
	install -m 755 "$(TARGET)" "$(DESTDIR)$(BINDIR)/vulpin"
	@printf 'Installed Vulpin to %s :D\n' "$(DESTDIR)$(BINDIR)/vulpin"

uninstall:
	rm -f "$(DESTDIR)$(BINDIR)/vulpin"

clean:
	rm -f $(TARGET) $(TARGET).exe
	rm -rf build
