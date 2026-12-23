# LeafRead - native Win32 ebook reader
CC      := x86_64-w64-mingw32-gcc
WINDRES := x86_64-w64-mingw32-windres
BUILD   := build
OBJ     := $(BUILD)/obj
TARGET  := dist/LeafRead.exe

OUR_SRCS := $(wildcard src/*.c)
LUA_SRCS := $(filter-out third_party/lua/lua.c third_party/lua/luac.c,$(wildcard third_party/lua/*.c))
MINIZ_SRCS := third_party/miniz/miniz.c
LIB_SRCS := $(LUA_SRCS) $(MINIZ_SRCS)

OUR_OBJS := $(patsubst src/%.c,$(OBJ)/own/%.o,$(OUR_SRCS))
OUR_DEPS := $(OUR_OBJS:.o=.d)
LIB_OBJS := $(patsubst third_party/%.c,$(OBJ)/lib/%.o,$(LIB_SRCS))
RES_OBJ  := $(BUILD)/app.res.o

COMMON_CFLAGS := -std=gnu11 -O2 -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00
OUR_CFLAGS := $(COMMON_CFLAGS) -municode -MMD -MP -Isrc -Ithird_party/lua -Ithird_party/miniz -Wall -Wextra \
              -Wno-unused-parameter -Wno-unused-variable -Wno-unused-function -Wno-unused-but-set-variable
LIB_CFLAGS := $(COMMON_CFLAGS) -w -Ithird_party/lua -Ithird_party/miniz
LDFLAGS := -municode -mwindows -O2 -flto -ffunction-sections -fdata-sections -static-libgcc \
           -Wl,--gc-sections -s
LIBS := -ld2d1 -ldwrite -lwindowscodecs -luuid -lole32 -lshlwapi -lshell32 -lcomdlg32 \
        -ladvapi32 -luser32 -lgdi32 -lkernel32

all: $(TARGET)

$(TARGET): $(OUR_OBJS) $(LIB_OBJS) $(RES_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

$(OBJ)/own/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(OUR_CFLAGS) -c $< -o $@

$(OBJ)/lib/%.o: third_party/%.c
	@mkdir -p $(dir $@)
	$(CC) $(LIB_CFLAGS) -c $< -o $@

$(RES_OBJ): res/app.rc res/app.ico res/app.manifest
	@mkdir -p $(dir $@)
	$(WINDRES) -i res/app.rc -o $@ --include-dir=res

-include $(OUR_DEPS)

clean:
	rm -rf $(BUILD) $(TARGET) dist/LeafRead_dbg.exe dist/LeafRead_o2.exe

.PHONY: all clean
