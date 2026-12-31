# Open World Train Sim - C++ data layer build.
#
#   make            build libow_data.a and the ow_probe test tool
#   make probe      build only ow_probe
#   make clean      remove build output
#
# Links against the system PROJ, libcurl and libzstd. On a machine without
# their -dev packages, point OW_PROJ_LIBDIR / OW_PROJ_DATADIR at a PROJ build
# and keep the runtime libraries (libcurl.so.4, libzstd.so.1) installed.

CXX ?= g++
CC ?= gcc
AR ?= ar
CXXFLAGS ?= -O2 -g
CFLAGS ?= -O2 -g
CPPFLAGS += -Iinclude -Isrc -Ithird_party -Ithird_party/nlohmann -Ithird_party/earcut \
            -Ithird_party/miniz -Ithird_party/zstd -Ithird_party/proj -Ithird_party/curl/include
WARN = -Wall -Wextra -Wno-unused-parameter
STD = -std=c++17

BUILD = build
OBJ = $(BUILD)/obj

DATA_SRC = src/http.cpp src/util.cpp src/projection.cpp src/osm.cpp src/dem.cpp src/nwr.cpp src/streamer.cpp
DATA_OBJ = $(patsubst src/%.cpp,$(OBJ)/%.o,$(DATA_SRC))
MINIZ_SRC = third_party/miniz/miniz.c third_party/miniz/miniz_tdef.c third_party/miniz/miniz_tinfl.c \
            third_party/miniz/miniz_zip.c
MINIZ_OBJ = $(patsubst third_party/miniz/%.c,$(OBJ)/miniz_%.o,$(MINIZ_SRC))

PROJ_LIB ?= $(if $(OW_PROJ_LIBDIR),-L$(OW_PROJ_LIBDIR) -lproj,$(if $(shell pkg-config --exists proj 2>/dev/null && echo yes),$(shell pkg-config --libs proj),-lproj))
CURL_LIB ?= $(if $(shell pkg-config --exists libcurl 2>/dev/null && echo yes),$(shell pkg-config --libs libcurl),-l:libcurl.so.4)
ZSTD_LIB ?= $(if $(shell pkg-config --exists libzstd 2>/dev/null && echo yes),$(shell pkg-config --libs libzstd),-l:libzstd.so.1)
LIBS = $(PROJ_LIB) $(CURL_LIB) $(ZSTD_LIB) -lm

all: $(BUILD)/libow_data.a $(BUILD)/ow_probe

$(BUILD)/libow_data.a: $(DATA_OBJ) $(MINIZ_OBJ)
	@mkdir -p $(BUILD)
	$(AR) rcs $@ $^

$(OBJ)/%.o: src/%.cpp include/ow/data.hpp src/internal.hpp
	@mkdir -p $(OBJ)
	$(CXX) $(STD) $(CXXFLAGS) $(WARN) $(CPPFLAGS) -c $< -o $@

$(OBJ)/miniz_%.o: third_party/miniz/%.c
	@mkdir -p $(OBJ)
	$(CC) $(CFLAGS) -Ithird_party/miniz -c $< -o $@

$(BUILD)/ow_probe: tools/ow_probe.cpp $(BUILD)/libow_data.a
	@mkdir -p $(BUILD)
	$(CXX) $(STD) $(CXXFLAGS) $(WARN) $(CPPFLAGS) tools/ow_probe.cpp $(BUILD)/libow_data.a $(LIBS) -o $@

probe: $(BUILD)/ow_probe

clean:
	rm -rf $(BUILD)

.PHONY: all probe clean
