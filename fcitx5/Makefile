CXX ?= g++
CXXFLAGS ?= -std=c++20 -O2 -fPIC -Wall -Wextra -MMD -MP
PREFIX ?= $(HOME)/.local
LIBDIR ?= $(PREFIX)/lib/fcitx5
DATADIR ?= $(PREFIX)/share/fcitx5
ICONDIR ?= $(PREFIX)/share/icons/hicolor/scalable/apps

BUILD_DIR ?= ../build/fcitx5
CORE_BUILD_DIR ?= ../build/core

PKG_CONFIG ?= pkg-config
FCITX5_CFLAGS := $(strip $(shell $(PKG_CONFIG) --cflags Fcitx5Core Fcitx5Utils 2>/dev/null) \
                         $(shell $(PKG_CONFIG) --cflags Fcitx5Config 2>/dev/null))
FCITX5_LIBS   := $(strip $(shell $(PKG_CONFIG) --libs Fcitx5Core Fcitx5Utils 2>/dev/null))

ifeq ($(FCITX5_CFLAGS),)
FCITX5_CFLAGS := -I/usr/include/Fcitx5/Core -I/usr/include/Fcitx5/Utils -I/usr/include/Fcitx5/Config
endif
ifeq ($(FCITX5_LIBS),)
FCITX5_LIBS := -lFcitx5Core -lFcitx5Utils
endif

INCLUDES = -I./headers -I../core/include $(FCITX5_CFLAGS)

LDFLAGS ?= -shared -L$(CORE_BUILD_DIR) \
           -Wl,-rpath,'$$ORIGIN/..:$$ORIGIN:$$ORIGIN/../../lib:$$ORIGIN/../../local/lib:/usr/local/lib' \
           -lakshar $(FCITX5_LIBS) -lpthread

SRCS = src/akshar_state.cpp src/akshar_engine.cpp
OBJS = $(patsubst src/%.cpp,$(BUILD_DIR)/%.o,$(SRCS))
DEPS = $(OBJS:.o=.d)
TARGET = $(BUILD_DIR)/libakshar-fcitx5.so

all: $(TARGET)

$(TARGET): $(OBJS)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ $(LDFLAGS) -o $@

$(BUILD_DIR)/%.o: src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

-include $(DEPS)

install: $(TARGET)
	mkdir -p $(DESTDIR)$(LIBDIR)
	mkdir -p $(DESTDIR)$(DATADIR)/addon
	mkdir -p $(DESTDIR)$(DATADIR)/inputmethod
	mkdir -p $(DESTDIR)$(DATADIR)/themes
	mkdir -p $(DESTDIR)$(ICONDIR)
	install -m 755 $(TARGET) $(DESTDIR)$(LIBDIR)/libakshar-fcitx5.so
	install -m 644 addon/akshar.conf $(DESTDIR)$(DATADIR)/addon/
	install -m 644 inputmethod/*.conf $(DESTDIR)$(DATADIR)/inputmethod/
	rm -rf $(DESTDIR)$(DATADIR)/themes/akshar-light $(DESTDIR)$(DATADIR)/themes/akshar-dark
	cp -r themes/akshar-light themes/akshar-dark $(DESTDIR)$(DATADIR)/themes/
	if [ -f ../assets/icon.svg ]; then install -m 644 ../assets/icon.svg $(DESTDIR)$(ICONDIR)/akshar-input-tools.svg; fi
	@echo "Akshar Fcitx5 addon installed successfully to $(PREFIX)!"

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all install clean
