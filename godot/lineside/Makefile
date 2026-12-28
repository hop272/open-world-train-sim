# Open World Train Sim - lineside build (level crossings + stations) and
# the GDExtension shared library for Godot.
#
#   make            build build/libow_lineside.so and build/ow_lineside_probe
#   make probe      build the CLI probe only
#   make clean      remove build output

CXX ?= g++
CC ?= gcc
AR ?= ar
CXXFLAGS ?= -O2 -g
CFLAGS ?= -O2 -g
DATA = ../data
CPPFLAGS += -Iinclude -I$(DATA)/include -I$(DATA)/src -I$(DATA)/third_party \
            -I$(DATA)/third_party/nlohmann -I$(DATA)/third_party/earcut \
            -I$(DATA)/third_party/miniz -I$(DATA)/third_party/zstd \
            -I$(DATA)/third_party/proj -I$(DATA)/third_party/curl/include \
            -I$(DATA)/gdextension
WARN = -Wall -Wextra -Wno-unused-parameter
LDFLAGS ?=
STD = -std=c++17

BUILD = build
OBJ = $(BUILD)/obj

DATA_SRC = http util projection osm dem nwr streamer
DATA_OBJ = $(addprefix $(OBJ)/data_,$(addsuffix .o,$(DATA_SRC)))
MINIZ_SRC = third_party/miniz/miniz.c third_party/miniz/miniz_tdef.c third_party/miniz/miniz_tinfl.c \
            third_party/miniz/miniz_zip.c
MINIZ_OBJ = $(addprefix $(OBJ)/miniz_,$(addsuffix .o,miniz miniz_tdef miniz_tinfl miniz_zip))
LINE_SRC = mesh crossings stations lineside
LINE_OBJ = $(addprefix $(OBJ)/line_,$(addsuffix .o,$(LINE_SRC)))

PROJ_LIB ?= $(if $(OW_PROJ_LIBDIR),-L$(OW_PROJ_LIBDIR) -lproj,$(if $(shell pkg-config --exists proj 2>/dev/null && echo yes),$(shell pkg-config --libs proj),-lproj))
CURL_LIB ?= $(if $(shell pkg-config --exists libcurl 2>/dev/null && echo yes),$(shell pkg-config --libs libcurl),-l:libcurl.so.4)
ZSTD_LIB ?= $(if $(shell pkg-config --exists libzstd 2>/dev/null && echo yes),$(shell pkg-config --libs libzstd),-l:libzstd.so.1)
LIBS = $(PROJ_LIB) $(CURL_LIB) $(ZSTD_LIB) -lm

all: $(BUILD)/libow_lineside.so $(BUILD)/ow_lineside_probe

$(OBJ)/data_%.o: $(DATA)/src/%.cpp
	@mkdir -p $(OBJ)
	$(CXX) $(STD) $(CXXFLAGS) $(WARN) $(CPPFLAGS) -fPIC -c $< -o $@

$(OBJ)/line_%.o: src/%.cpp include/ow/lineside.hpp $(DATA)/include/ow/data.hpp
	@mkdir -p $(OBJ)
	$(CXX) $(STD) $(CXXFLAGS) $(WARN) $(CPPFLAGS) -fPIC -c $< -o $@

$(OBJ)/miniz_%.o: $(DATA)/third_party/miniz/%.c
	@mkdir -p $(OBJ)
	$(CC) $(CFLAGS) $(CPPFLAGS) -fPIC -c $< -o $@

$(OBJ)/ow_ext.o: $(DATA)/gdextension/ow_ext.cpp $(DATA)/gdextension/gdextension_interface.h
	@mkdir -p $(OBJ)
	$(CXX) $(STD) $(CXXFLAGS) $(WARN) $(CPPFLAGS) -fPIC -c $< -o $@

$(BUILD)/libow_lineside.so: $(LINE_OBJ) $(DATA_OBJ) $(MINIZ_OBJ) $(OBJ)/ow_ext.o
	@mkdir -p $(BUILD)
	$(CXX) $(LDFLAGS) -shared -o $@ $^ $(LIBS)

$(BUILD)/ow_lineside_probe: tools/ow_lineside_probe.cpp $(LINE_OBJ) $(DATA_OBJ) $(MINIZ_OBJ)
	@mkdir -p $(BUILD)
	$(CXX) $(STD) $(CXXFLAGS) $(WARN) $(CPPFLAGS) $(LDFLAGS) tools/ow_lineside_probe.cpp $(LINE_OBJ) $(DATA_OBJ) $(MINIZ_OBJ) $(LIBS) -o $@

probe: $(BUILD)/ow_lineside_probe

clean:
	rm -rf $(BUILD)

.PHONY: all probe clean
