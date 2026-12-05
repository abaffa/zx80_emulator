#ifndef CONFIG_H
#define CONFIG_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define EMULATOR_WINDOW_TITLE "ZX80 Emulator"

// web build (web_emul.cpp) defines SERVER_WEB 1 before including this file
#ifndef SERVER_WEB
#define SERVER_WEB 0
#endif

#define DEBUG_OPCODE 0
#define DEBUG_LOG 0


#define ZX80_MEMORY_SIZE 0x10000 // 64K: ROM at the bottom, RAM everywhere else
#define Z80_PROGRAM_LOAD_ADDRESS 0X000
#define ZX80_WIDTH 256 //32 x 8
#define ZX80_HEIGHT 192 // 24 x 8
#define ZX80_BORDER 40
#define ZX80_WINDOW_MULTIPLIER 2


#define Z80_TOTAL_DATA_REGISTERS 16
#define Z80_TOTAL_STACK_DEPTH 16
#define ZX80_TOTAL_KEYS 45 // 40 keys + backspace + 4 arrows
#define Z80_CHARACTER_SET_LOAD_ADDRESS 0x00
#define Z80_DEFAULT_SPRITE_HEIGHT 5

#endif


