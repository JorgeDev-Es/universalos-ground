CXX      := g++
PKG_DEPS := hyprland hyprgraphics hyprutils aquamarine pixman-1 libdrm
CXXFLAGS := -std=c++23 -O2 -Wall -Wextra -Wno-unused-parameter -fPIC -shared -Wl,-Bsymbolic $(shell pkg-config --cflags $(PKG_DEPS))
LDFLAGS  := -lhyprgraphics

TARGET := tacit-ground-rebuilt.so
SRCS   := src/main.cpp

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(SRCS)
	$(CXX) $(CXXFLAGS) $(SRCS) -o $(TARGET) $(LDFLAGS)

clean:
	rm -f $(TARGET)
