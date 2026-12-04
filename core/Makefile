CC ?= gcc
CXX ?= g++
CXXFLAGS ?= -O2 -fPIC -Wall -Wextra -std=c++17 -Iinclude
LDFLAGS ?= -shared -lcurl -lsqlite3 -lmarisa -lpthread

PREFIX ?= /usr/local
LIBDIR ?= $(PREFIX)/lib
INCDIR ?= $(PREFIX)/include

BUILD_DIR ?= ../build/core
TARGET = $(BUILD_DIR)/libakshar.so
SRCS = src/cache.cpp src/fetcher.cpp src/languages.cpp src/dictionary.cpp src/barahkhadi.cpp src/engine.cpp
OBJS = $(patsubst src/%.cpp,$(BUILD_DIR)/%.o,$(SRCS))

all: $(TARGET)

$(TARGET): $(OBJS)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDFLAGS)

$(BUILD_DIR)/%.o: src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

install: $(TARGET)
	install -d $(DESTDIR)$(LIBDIR)
	install -m 755 $(TARGET) $(DESTDIR)$(LIBDIR)/libakshar.so
	install -d $(DESTDIR)$(INCDIR)/akshar
	install -m 644 include/akshar.h $(DESTDIR)$(INCDIR)/akshar/
	@if command -v ldconfig >/dev/null 2>&1 && [ "$$(id -u)" -eq 0 ]; then ldconfig; fi

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all install clean
