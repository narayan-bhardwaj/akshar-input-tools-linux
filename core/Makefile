CXX ?= g++
CXXFLAGS ?= -O2 -fPIC -Wall -Wextra -std=c++20 -MMD -MP -Iinclude -Iheaders
LDFLAGS ?= -shared -lcurl -lsqlite3 -lmarisa -lpthread

PREFIX ?= /usr/local
LIBDIR ?= $(PREFIX)/lib
INCDIR ?= $(PREFIX)/include

BUILD_DIR ?= ../build/core
TARGET = $(BUILD_DIR)/libakshar.so
PILLAR_SRCS = src/pillars/cache.cpp src/pillars/dictionary.cpp src/pillars/fetcher.cpp src/pillars/rule_provider.cpp
LEXICON_SRCS = src/lexicons/hi_lexicon.cpp
RULE_SRCS = $(sort $(wildcard src/rules/*_rules.cpp))
SRCS = src/languages.cpp src/language_registry.cpp src/scorer.cpp src/engine.cpp $(PILLAR_SRCS) $(LEXICON_SRCS) $(RULE_SRCS)
OBJS = $(patsubst src/%.cpp,$(BUILD_DIR)/%.o,$(SRCS))
DEPS = $(OBJS:.o=.d)

all: $(TARGET)

$(TARGET): $(OBJS)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDFLAGS)

$(BUILD_DIR)/%.o: src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

-include $(DEPS)

install: $(TARGET)
	install -d $(DESTDIR)$(LIBDIR)
	install -m 755 $(TARGET) $(DESTDIR)$(LIBDIR)/libakshar.so
	install -d $(DESTDIR)$(INCDIR)/akshar
	install -m 644 include/akshar.h $(DESTDIR)$(INCDIR)/akshar/
	@if command -v ldconfig >/dev/null 2>&1 && [ "$$(id -u)" -eq 0 ]; then ldconfig; fi

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all install clean
