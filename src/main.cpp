#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

#if defined(_WIN32)
#include <conio.h>
#include <windows.h>
#else
#include <pthread.h>
#endif

#include "SDL2/SDL.h"

#include "z80.h"
#include "zx80_keyboard.h"
#include "zx80_memory.h"
#include "zx_tape.h"
#include "utils.h"


#if defined(_WIN32)
#define DEBUG_CYCLES 1		// console debugger on by default on Windows (--no-debug turns it off)
#else
#define DEBUG_CYCLES 0		// on Linux/macOS use --debug
#endif


const unsigned int keyboard_map[ZX80_TOTAL_KEYS] = {
	SDLK_1, SDLK_2, SDLK_3, SDLK_4, SDLK_5, SDLK_6, SDLK_7, SDLK_8, SDLK_9, SDLK_0,
	SDLK_q, SDLK_w, SDLK_e, SDLK_r, SDLK_t, SDLK_y, SDLK_u, SDLK_i, SDLK_o, SDLK_p,
	SDLK_a, SDLK_s, SDLK_d, SDLK_f, SDLK_g, SDLK_h, SDLK_j, SDLK_k, SDLK_l, SDLK_RETURN,
	SDLK_LSHIFT, SDLK_z, SDLK_x, SDLK_c, SDLK_v, SDLK_b, SDLK_n, SDLK_m, SDLK_PERIOD, SDLK_SPACE,
	SDLK_BACKSPACE, SDLK_LEFT, SDLK_DOWN, SDLK_UP, SDLK_RIGHT
};

typedef enum zx_keyboard {
	zxkey_n1, zxkey_n2, zxkey_n3, zxkey_n4, zxkey_n5, zxkey_n6, zxkey_n7, zxkey_n8, zxkey_n9, zxkey_n0,
	zxkey_q, zxkey_w, zxkey_e, zxkey_r, zxkey_t, zxkey_y, zxkey_u, zxkey_i, zxkey_o, zxkey_p,
	zxkey_a, zxkey_s, zxkey_d, zxkey_f, zxkey_g, zxkey_h, zxkey_j, zxkey_k, zxkey_l, zxkey_ret,
	zxkey_shift, zxkey_z, zxkey_x, zxkey_c, zxkey_v, zxkey_b, zxkey_n, zxkey_m, zxkey_period, zxkey_space,
	zxkey_backspace, zxkey_left, zxkey_down, zxkey_up, zxkey_right
} ZX_Keyboard;

char state = 0;
unsigned short mem_offset = 0;
int mem_follow = 0;
volatile char running = 1;

int debug_console = DEBUG_CYCLES;	// register / memory dump in the console
int speed_pct = 100;				// emulation speed (keys 7 / 8 in the console)
int autorun = 0;					// types LOAD "" after boot


// ---------------------------------------------------------------------------
// console (debugger)
// ---------------------------------------------------------------------------

#if defined(_WIN32)

void cls()
{
	HANDLE hConsole = GetStdHandle(STD_OUTPUT_HANDLE);
	COORD coordScreen = { 0, 0 };    // home for the cursor
	DWORD cCharsWritten;
	CONSOLE_SCREEN_BUFFER_INFO csbi;
	DWORD dwConSize;

	// Get the number of character cells in the current buffer.
	if (!GetConsoleScreenBufferInfo(hConsole, &csbi))
	{
		return;
	}

	dwConSize = csbi.dwSize.X * csbi.dwSize.Y;

	// Fill the entire screen with blanks.
	if (!FillConsoleOutputCharacter(hConsole,        // Handle to console screen buffer
		(TCHAR)' ',      // Character to write to the buffer
		dwConSize,       // Number of cells to write
		coordScreen,     // Coordinates of first cell
		&cCharsWritten)) // Receive number of characters written
	{
		return;
	}

	// Get the current text attribute.
	if (!GetConsoleScreenBufferInfo(hConsole, &csbi))
	{
		return;
	}

	// Set the buffer's attributes accordingly.
	if (!FillConsoleOutputAttribute(hConsole,         // Handle to console screen buffer
		csbi.wAttributes, // Character attributes to use
		dwConSize,        // Number of cells to set attribute
		coordScreen,      // Coordinates of first cell
		&cCharsWritten))  // Receive number of characters written
	{
		return;
	}

	// Put the cursor at its home coordinates.
	SetConsoleCursorPosition(hConsole, coordScreen);
}

void console_home()
{
	COORD pos = { 0, 0 };
	SetConsoleCursorPosition(GetStdHandle(STD_OUTPUT_HANDLE), pos);
}

void console_begin() {}
void console_end() {}

#else

// kbhit() / getch() for Linux come from utils.cpp
void cls() { printf("\033[2J\033[H"); }
void console_home() { printf("\033[H"); }
void console_begin() {}
void console_end() {}

#endif

#ifndef BYTE_TO_BINARY
#define BYTE_TO_BINARY_PATTERN "%c%c%c%c%c%c%c%c"
#define BYTE_TO_BINARY(byte)  \
  (byte & 0x80 ? '1' : '0'), \
  (byte & 0x40 ? '1' : '0'), \
  (byte & 0x20 ? '1' : '0'), \
  (byte & 0x10 ? '1' : '0'), \
  (byte & 0x08 ? '1' : '0'), \
  (byte & 0x04 ? '1' : '0'), \
  (byte & 0x02 ? '1' : '0'), \
  (byte & 0x01 ? '1' : '0')
#endif


#define LSB(w) ((w) & 0xff)
#define MSB(w) (((w) >> 8) & 0xff)
#define WORD(l, h) (((h)<<8) | (l))
void cpu_print(Z80& z80, struct zx80_memory* zx80_memory) {

	printf("\t ""%c%c%c%c%c%c%c%c""\n", BYTE_TO_BINARY(MSB(z80.registers.AF)));

	printf("  AF  |  BC  |  DE  |  HL  || S | Z | H | P | V | N | C |\n");
	printf(" %04x |", z80.registers.AF);
	printf(" %04x |", z80.registers.BC);
	printf(" %04x |", z80.registers.DE);
	printf(" %04x ||", z80.registers.HL);
	printf(" %01x |", (z80.registers.AF & S_FLAG) >> 7);
	printf(" %01x |", (z80.registers.AF & Z_FLAG) >> 6);
	printf(" %01x |", (z80.registers.AF & H_FLAG) >> 4);
	printf(" %01x |", (z80.registers.AF & P_FLAG) >> 2);
	printf(" %01x |", (z80.registers.AF & V_FLAG) >> 2);
	printf(" %01x |", (z80.registers.AF & N_FLAG) >> 1);
	printf(" %01x |", (z80.registers.AF & C_FLAG));
	printf("FLAGS ""%c%c%c%c%c%c%c%c", BYTE_TO_BINARY(LSB(z80.registers.AF)));
	printf("\n\n");

	printf("  AF' |  BC' |  DE' |  HL' ||  PC  |  SP  ||  IX  |  IY  || I  | R  |\n");
	printf(" %04x |", z80.registers.AFl);
	printf(" %04x |", z80.registers.BCl);
	printf(" %04x |", z80.registers.DEl);
	printf(" %04x ||", z80.registers.HLl);
	printf(" %04x |", z80.registers.PC);
	printf(" %04x ||", z80.registers.SP);
	printf(" %04x |", z80.registers.IX);
	printf(" %04x ||", z80.registers.IY);
	printf(" %02x |", z80.registers.I);
	printf(" %02x |", z80.registers.R);
	printf("\n\n");
	printf("IFF ""%c%c%c%c%c%c%c%c", BYTE_TO_BINARY(z80.registers.IFF));
	printf("\n\n");

	if (mem_follow)
		mem_offset = (z80.registers.PC / 0x10) * 0x10;

	int i = 0;
	printf("offset: %04x\n", mem_offset);
	printf("        ");
	for (i = 0; i < 16; i++)
		printf("%02x ", i);
	printf("\n\n %04x ", mem_offset);

	for (i = 0 + mem_offset; i < 256 + mem_offset; i++) {
		if (i % 16 == 0)
			if (z80.registers.PC == i)
				printf(" #");
			else
				printf("  ");
		if (z80.registers.PC == i || z80.registers.PC - 1 == i)
			printf("%02x#", z80.RdZ80(zx80_memory, i));
		else
			printf("%02x ", z80.RdZ80(zx80_memory, i));

		if ((i + 1) % 16 == 0 && i < 255 + mem_offset)
			printf("\n %04x ", i + 1);
	}
	printf("\n\n");
	printf("Stack:");
	for (i = 0; i < 16; i += 2) {
		if (i % 2 == 0) printf("  ");
		printf("%02x", z80.RdZ80(zx80_memory, z80.registers.SP + i + 1));
		printf("%02x", z80.RdZ80(zx80_memory, z80.registers.SP + i));
	}

	printf("\n\n");

}



void display_bit(SDL_Renderer* renderer, int x, int y, unsigned char b, int bit_y, char inverse) {
	int bit_x = 0;
	for (bit_x = 0; bit_x < 8; bit_x++) {
		if (
			((((b & 0xFF) << bit_x) & 0x80) == 0x80 && !inverse) ||
			((((b & 0xFF) << bit_x) & 0x80) == 0x00 && inverse)
			) {
			SDL_Rect r;
			r.x = ((x * 8 * ZX80_WINDOW_MULTIPLIER) + (bit_x * ZX80_WINDOW_MULTIPLIER)) + ZX80_BORDER;
			r.y = (y * 8 * ZX80_WINDOW_MULTIPLIER + bit_y * ZX80_WINDOW_MULTIPLIER) + ZX80_BORDER;
			r.w = ZX80_WINDOW_MULTIPLIER;
			r.h = ZX80_WINDOW_MULTIPLIER;
			SDL_RenderFillRect(renderer, &r);
		}
	}
}


// ---------------------------------------------------------------------------
// keyboard matrix
//
//	HEX  1    2    4    8    10
//	Port____Line____Bit__0____1____2____3____4__
//	FEFEh  0  (A8)     SHIFT  Z    X    C    V
//	FDFEh  1  (A9)       A    S    D    F    G
//	FBFEh  2  (A10)      Q    W    E    R    T
//	F7FEh  3  (A11)      1    2    3    4    5
//	EFFEh  4  (A12)      0    9    8    7    6
//	DFFEh  5  (A13)      P    O    I    U    Y
//	BFFEh  6  (A14)    ENTER  L    K    J    H
//	7FFEh  7  (A15)     SPC   .    M    N    B
// ---------------------------------------------------------------------------

void zx_key_press(Z80& z80, int vkey)
{
	if (vkey == zxkey_z)
		z80.PORT_FEFEh &= ~0x02;

	if (vkey == zxkey_x)
		z80.PORT_FEFEh &= ~0x04;

	if (vkey == zxkey_c)
		z80.PORT_FEFEh &= ~0x08;

	if (vkey == zxkey_v)
		z80.PORT_FEFEh &= ~0x10;


	//
	if (vkey == zxkey_a)
		z80.PORT_FDFEh &= ~0x01;

	if (vkey == zxkey_s)
		z80.PORT_FDFEh &= ~0x02;

	if (vkey == zxkey_d)
		z80.PORT_FDFEh &= ~0x04;

	if (vkey == zxkey_f)
		z80.PORT_FDFEh &= ~0x08;

	if (vkey == zxkey_g)
		z80.PORT_FDFEh &= ~0x10;

	//
	if (vkey == zxkey_q)
		z80.PORT_FBFEh &= ~0x01;

	if (vkey == zxkey_w)
		z80.PORT_FBFEh &= ~0x02;

	if (vkey == zxkey_e)
		z80.PORT_FBFEh &= ~0x04;

	if (vkey == zxkey_r)
		z80.PORT_FBFEh &= ~0x08;

	if (vkey == zxkey_t)
		z80.PORT_FBFEh &= ~0x10;

	//
	if (vkey == zxkey_n1)
		z80.PORT_F7FEh &= ~0x01;

	if (vkey == zxkey_n2)
		z80.PORT_F7FEh &= ~0x02;

	if (vkey == zxkey_n3)
		z80.PORT_F7FEh &= ~0x04;

	if (vkey == zxkey_n4)
		z80.PORT_F7FEh &= ~0x08;

	if (vkey == zxkey_n5)
		z80.PORT_F7FEh &= ~0x10;

	//
	if (vkey == zxkey_n0)
		z80.PORT_EFFEh &= ~0x01;

	if (vkey == zxkey_n9)
		z80.PORT_EFFEh &= ~0x02;

	if (vkey == zxkey_n8)
		z80.PORT_EFFEh &= ~0x04;

	if (vkey == zxkey_n7)
		z80.PORT_EFFEh &= ~0x08;

	if (vkey == zxkey_n6)
		z80.PORT_EFFEh &= ~0x10;

	//
	if (vkey == zxkey_p)
		z80.PORT_DFFEh &= ~0x01;

	if (vkey == zxkey_o)
		z80.PORT_DFFEh &= ~0x02;

	if (vkey == zxkey_i)
		z80.PORT_DFFEh &= ~0x04;

	if (vkey == zxkey_u)
		z80.PORT_DFFEh &= ~0x08;

	if (vkey == zxkey_y)
		z80.PORT_DFFEh &= ~0x10;

	//
	if (vkey == zxkey_ret)
		z80.PORT_BFFEh &= ~0x01;

	if (vkey == zxkey_l)
		z80.PORT_BFFEh &= ~0x02;

	if (vkey == zxkey_k)
		z80.PORT_BFFEh &= ~0x04;

	if (vkey == zxkey_j)
		z80.PORT_BFFEh &= ~0x08;

	if (vkey == zxkey_h)
		z80.PORT_BFFEh &= ~0x10;

	//
	if (vkey == zxkey_space)
		z80.PORT_7FFEh &= ~0x01;

	if (vkey == zxkey_period)
		z80.PORT_7FFEh &= ~0x02;

	if (vkey == zxkey_m)
		z80.PORT_7FFEh &= ~0x04;

	if (vkey == zxkey_n)
		z80.PORT_7FFEh &= ~0x08;

	if (vkey == zxkey_b)
		z80.PORT_7FFEh &= ~0x10;

	if (vkey == zxkey_shift)
		z80.PORT_FEFEh &= ~0x01;

	if (vkey == zxkey_backspace) {		// SHIFT + 0
		z80.PORT_EFFEh &= ~0x01;
		z80.PORT_FEFEh &= ~0x01;
	}

	// arrows: SHIFT + 5 / 6 / 7 / 8
	if (vkey == zxkey_left) {
		z80.PORT_F7FEh &= ~0x10;
		z80.PORT_FEFEh &= ~0x01;
	}
	if (vkey == zxkey_down) {
		z80.PORT_EFFEh &= ~0x10;
		z80.PORT_FEFEh &= ~0x01;
	}
	if (vkey == zxkey_up) {
		z80.PORT_EFFEh &= ~0x08;
		z80.PORT_FEFEh &= ~0x01;
	}
	if (vkey == zxkey_right) {
		z80.PORT_EFFEh &= ~0x04;
		z80.PORT_FEFEh &= ~0x01;
	}
}

void zx_key_release(Z80& z80, int vkey)
{
	if (vkey == zxkey_shift)
		z80.PORT_FEFEh |= 0x01;

	if (vkey == zxkey_z)
		z80.PORT_FEFEh |= 0x02;

	if (vkey == zxkey_x)
		z80.PORT_FEFEh |= 0x04;

	if (vkey == zxkey_c)
		z80.PORT_FEFEh |= 0x08;

	if (vkey == zxkey_v)
		z80.PORT_FEFEh |= 0x10;

	//
	if (vkey == zxkey_a)
		z80.PORT_FDFEh |= 0x01;

	if (vkey == zxkey_s)
		z80.PORT_FDFEh |= 0x02;

	if (vkey == zxkey_d)
		z80.PORT_FDFEh |= 0x04;

	if (vkey == zxkey_f)
		z80.PORT_FDFEh |= 0x08;

	if (vkey == zxkey_g)
		z80.PORT_FDFEh |= 0x10;

	//
	if (vkey == zxkey_q)
		z80.PORT_FBFEh |= 0x01;

	if (vkey == zxkey_w)
		z80.PORT_FBFEh |= 0x02;

	if (vkey == zxkey_e)
		z80.PORT_FBFEh |= 0x04;

	if (vkey == zxkey_r)
		z80.PORT_FBFEh |= 0x08;

	if (vkey == zxkey_t)
		z80.PORT_FBFEh |= 0x10;

	//
	if (vkey == zxkey_n1)
		z80.PORT_F7FEh |= 0x01;



	if (vkey == zxkey_n2)
		z80.PORT_F7FEh |= 0x02;

	if (vkey == zxkey_n3)
		z80.PORT_F7FEh |= 0x04;

	if (vkey == zxkey_n4)
		z80.PORT_F7FEh |= 0x08;

	if (vkey == zxkey_n5)
		z80.PORT_F7FEh |= 0x10;

	//
	if (vkey == zxkey_n0)
		z80.PORT_EFFEh |= 0x01;

	if (vkey == zxkey_n9)
		z80.PORT_EFFEh |= 0x02;

	if (vkey == zxkey_n8)
		z80.PORT_EFFEh |= 0x04;

	if (vkey == zxkey_n7)
		z80.PORT_EFFEh |= 0x08;

	if (vkey == zxkey_n6)
		z80.PORT_EFFEh |= 0x10;

	//
	if (vkey == zxkey_p)
		z80.PORT_DFFEh |= 0x01;

	if (vkey == zxkey_o)
		z80.PORT_DFFEh |= 0x02;

	if (vkey == zxkey_i)
		z80.PORT_DFFEh |= 0x04;

	if (vkey == zxkey_u)
		z80.PORT_DFFEh |= 0x08;

	if (vkey == zxkey_y)
		z80.PORT_DFFEh |= 0x10;

	//
	if (vkey == zxkey_ret)
		z80.PORT_BFFEh |= 0x01;

	if (vkey == zxkey_l)
		z80.PORT_BFFEh |= 0x02;

	if (vkey == zxkey_k)
		z80.PORT_BFFEh |= 0x04;

	if (vkey == zxkey_j)
		z80.PORT_BFFEh |= 0x08;

	if (vkey == zxkey_h)
		z80.PORT_BFFEh |= 0x10;

	//
	if (vkey == zxkey_space)
		z80.PORT_7FFEh |= 0x01;

	if (vkey == zxkey_period)
		z80.PORT_7FFEh |= 0x02;

	if (vkey == zxkey_m)
		z80.PORT_7FFEh |= 0x04;

	if (vkey == zxkey_n)
		z80.PORT_7FFEh |= 0x08;

	if (vkey == zxkey_b)
		z80.PORT_7FFEh |= 0x10;


	if (vkey == zxkey_backspace) {
		z80.PORT_EFFEh |= 0x01;
		z80.PORT_FEFEh |= 0x01;
	}

	if (vkey == zxkey_left) {
		z80.PORT_F7FEh |= 0x10;
		z80.PORT_FEFEh |= 0x01;
	}
	if (vkey == zxkey_down) {
		z80.PORT_EFFEh |= 0x10;
		z80.PORT_FEFEh |= 0x01;
	}
	if (vkey == zxkey_up) {
		z80.PORT_EFFEh |= 0x08;
		z80.PORT_FEFEh |= 0x01;
	}
	if (vkey == zxkey_right) {
		z80.PORT_EFFEh |= 0x04;
		z80.PORT_FEFEh |= 0x01;
	}
}


// ---------------------------------------------------------------------------
// --autorun: types LOAD "" (ZX81: J, SHIFT+P, SHIFT+P, NEWLINE / ZX80: W, NEWLINE)
// ---------------------------------------------------------------------------

#define AUTORUN_START 150		// frames after reset (about 3 s)
#define AUTORUN_HOLD  5			// frames each key stays down
#define AUTORUN_GAP   5			// frames between keys

void autorun_tick(Z80* z80, unsigned long long frame)
{
	static const int zx81_keys[] = { zxkey_j, -1, zxkey_shift, zxkey_p, -1, zxkey_shift, zxkey_p, -1, zxkey_ret, -1 };
	static const int zx80_keys[] = { zxkey_w, -1, zxkey_ret, -1 };
	const int* keys = z80->rom_size >= 0x2000 ? zx81_keys : zx80_keys;
	int count = z80->rom_size >= 0x2000 ? (int)(sizeof(zx81_keys) / sizeof(int)) : (int)(sizeof(zx80_keys) / sizeof(int));

	if (!autorun || frame < AUTORUN_START)
		return;
	unsigned long long f = frame - AUTORUN_START;
	int group = (int)(f / (AUTORUN_HOLD + AUTORUN_GAP));
	int phase = (int)(f % (AUTORUN_HOLD + AUTORUN_GAP));

	// find the keys of this group (groups end with -1)
	int g = 0, i = 0;
	while (i < count && g < group) {
		if (keys[i] == -1) g++;
		i++;
	}
	if (i >= count) {
		autorun = 0;
		return;
	}
	for (int k = i; k < count && keys[k] != -1; k++) {
		if (phase == 0) zx_key_press(*z80, keys[k]);
		if (phase == AUTORUN_HOLD) zx_key_release(*z80, keys[k]);
	}
}


// ---------------------------------------------------------------------------
// CPU thread: runs one video frame of T-states at a time, then waits for
// the host clock (no wait while a tape operation runs)
// ---------------------------------------------------------------------------

int do_steps = 0;

#if defined(_WIN32)
DWORD WINAPI run_thread(LPVOID vargp)
#else
void *run_thread(void *vargp)
#endif
{

	Z80 *z80 = (Z80*)vargp;

	if (debug_console) {
		cls();
		printf("0.0fMHz - 0\n");
		printf("Opcode: \n\n\n");
		cpu_print(*z80, z80->zx80_memory);
	}

	do_steps = 0;
	int step = 0;

	int do_breakpoint = 0;
	unsigned short breakpoint = 0x65B; //0x194; //0x168; //0x0154; 143 // 141

	// one frame: 310 lines (50 Hz) or 262 lines (60 Hz) of 207 T-states
	const int frame_t = (z80->hz == 60 ? 262 : 310) * ZX_LINE_T;
	const double frame_s = (double)frame_t / ZX_CPU_HZ;
	const double freq = (double)SDL_GetPerformanceFrequency();

	Uint64 next = SDL_GetPerformanceCounter();
	Uint64 last_console = next;
	Uint64 last_second = next;
	unsigned long long tstates_second = z80->tstates;
	double mhz = 0;
	unsigned long long frames = 0;

	while (running) {

		int t = 0;
		while (t < frame_t && running) {
			if (do_steps && !step)
				break;

			t += z80->z80_step();
			step = 0;

			if (do_breakpoint && z80->registers.PC == breakpoint)
				do_steps = 1;
		}
		if (t >= frame_t) {
			frames++;
			autorun_tick(z80, frames);
		}

		Uint64 now = SDL_GetPerformanceCounter();

		if ((now - last_second) / freq >= 1.0) {
			mhz = (z80->tstates - tstates_second) / ((now - last_second) / freq) / 1000000.0;
			tstates_second = z80->tstates;
			last_second = now;
		}

		if ((now - last_console) / freq >= 0.1) {
			last_console = now;

			if (debug_console && kbhit()) {
				int key = getch();

				if (key == (int)'b') {
					do_breakpoint = !do_breakpoint;
				}

				if (key == (int)'s') {
					do_steps = !do_steps;
				}

				if (key == (int)'r') {
					do_steps = 0;
				}

				if (key == (int)'n') {
					step = 1;
				}

				if (key == (int)'2') {
					if (mem_offset + 0x10 < ZX80_MEMORY_SIZE)
						mem_offset += 0x10;
				}
				if (key == (int)'1') {
					if (mem_offset - 0x10 > 0)
						mem_offset -= 0x10;
				}
				if (key == (int)'3') {
					if (mem_offset + 0x100 < ZX80_MEMORY_SIZE)
						mem_offset += 0x100;
				}
				if (key == (int)'4') {
					if (mem_offset - 0x100 > 0)
						mem_offset -= 0x100;
				}
				if (key == (int)'5') {
					if (mem_offset + 0x1000 < ZX80_MEMORY_SIZE)
						mem_offset += 0x1000;
				}
				if (key == (int)'6') {
					if (mem_offset - 0x1000 > 0)
						mem_offset -= 0x1000;
				}
				if (key == (int)'7') {		// faster
					if (speed_pct < 6400)
						speed_pct *= 2;
				}
				if (key == (int)'8') {		// slower
					if (speed_pct > 1)
						speed_pct /= 2;
				}
				if (key == (int)'9') {
					mem_follow = !mem_follow;
				}

				if (key == (int)'0')
					return 0;
			}

			if (debug_console) {
				console_home();
				printf("                                                                                                                                                      \r\n");
				printf("                                                                                                                                                      \n");
				printf("                                                                                                                                                      \n");
				console_home();
				printf("%.3fMHz - speed %d%%%s\n", mhz, speed_pct, (z80->tape && z80->tape->busy) ? " - tape (turbo)" : "");
				printf("%s", z80->last_op_desc);
				cpu_print(*z80, z80->zx80_memory);
			}
		}

		// pacing
		if (do_steps) {
			SDL_Delay(10);
			next = SDL_GetPerformanceCounter();
			continue;
		}
		if (z80->tape && z80->tape->busy) {
			next = now;
			continue;
		}
		next += (Uint64)(frame_s * 100.0 / speed_pct * freq);
		if (next > now) {
			Uint32 ms = (Uint32)((next - now) * 1000 / freq);
			if (ms > 0)
				SDL_Delay(ms);
		}
		else if ((now - next) / freq > 0.1)
			next = now;		// too far behind (debugger, slow host): don't try to catch up
	}

	return 0;
}


// ---------------------------------------------------------------------------

void usage()
{
	printf("usage: main [rom.bin] [options]\n");
	printf("  --model zx80|zx81        machine (default zx80; an 8K ROM without --model means zx81)\n");
	printf("  --rom file               ROM (default zx80rom.bin / zx81rom.bin)\n");
	printf("  --hz 50|60               video frequency (bit 6 of port FE)\n");
	printf("  --tape file              tape for LOAD \"\" (.p, .o or .wav)\n");
	printf("  --tape-dir dir           where LOAD \"NAME\" looks and SAVE writes (default: current dir)\n");
	printf("  --save-format p|wav|both what SAVE writes (default p; .o on the ZX80)\n");
	printf("  --tape-mode fast|real    fast: instant; real: audio signal through the port\n");
	printf("  --autorun                types LOAD \"\" after reset\n");
	printf("  --speed N                speed in %% (default 100)\n");
	printf("  --debug / --no-debug     console debugger\n");
}


int main(int argc, char** argv)
{

	const char* filename = NULL;
	int model = 0;
	int hz = 50;
	struct zx_tape tape;
	tape.mode = ZX_TAPE_FAST;
	tape.save_format = ZX_SAVE_P;
	tape.tape_dir = ".";

	for (int a = 1; a < argc; a++) {
		std::string arg = argv[a];
		bool has_value = a + 1 < argc;

		if (arg == "--model" && has_value) {
			std::string v = argv[++a];
			if (v == "zx80" || v == "80") model = ZX_MODEL_ZX80;
			else if (v == "zx81" || v == "81") model = ZX_MODEL_ZX81;
			else { usage(); return -1; }
		}
		else if (arg == "--rom" && has_value) filename = argv[++a];
		else if (arg == "--hz" && has_value) hz = atoi(argv[++a]) == 60 ? 60 : 50;
		else if (arg == "--tape" && has_value) tape.tape_file = argv[++a];
		else if (arg == "--tape-dir" && has_value) tape.tape_dir = argv[++a];
		else if (arg == "--save-format" && has_value) {
			std::string v = argv[++a];
			tape.save_format = v == "wav" ? ZX_SAVE_WAV : v == "both" ? ZX_SAVE_BOTH : ZX_SAVE_P;
		}
		else if (arg == "--tape-mode" && has_value) {
			std::string v = argv[++a];
			tape.mode = v == "real" ? ZX_TAPE_REAL : ZX_TAPE_FAST;
		}
		else if (arg == "--autorun") autorun = 1;
		else if (arg == "--speed" && has_value) {
			speed_pct = atoi(argv[++a]);
			if (speed_pct < 1) speed_pct = 1;
		}
		else if (arg == "--debug") debug_console = 1;
		else if (arg == "--no-debug") debug_console = 0;
		else if (arg == "--help" || arg == "-h") { usage(); return 0; }
		else if (arg[0] != '-') filename = argv[a];		// as before: ROM file as the first argument
		else { usage(); return -1; }
	}

	if (filename == NULL)
	{
		printf("Loading Default Rom\n");
		filename = model == ZX_MODEL_ZX81 ? "zx81rom.bin" : "zx80rom.bin";
	}

	printf("The filename to load is: %s\n", filename);

	FILE* f = fopen(filename, "rb");
	if (!f)
	{
		printf("Failed to open the file\n");
		return -1;
	}

	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	fseek(f, 0, SEEK_SET);

	if (size <= 0 || size > 0x4000) {
		printf("ROM size not supported: %ld bytes\n", size);
		fclose(f);
		return -1;
	}

	char* buf = (char*)malloc(size * sizeof(char));

	int res = fread(buf, size, 1, f);
	fclose(f);
	if (res != 1)
	{
		printf("Failed to read from file");
		return -1;
	}

	if (model == 0)
		model = size > 0x1000 ? ZX_MODEL_ZX81 : ZX_MODEL_ZX80;


	struct zx80_keyboard zx80_keyboard;
	struct zx80_memory zx80_memory;
	Z80 z80;
	z80.z80_init();

	///////////////////////////////////////////////////////////////////////////
	// 64K: ROM at 0000 (read only), RAM everywhere else
	zx80_memory.memory = (unsigned char*)malloc(ZX80_MEMORY_SIZE * sizeof(unsigned char));

	int j = 0;
	for (j = 0; j < ZX80_MEMORY_SIZE; j++) {
		zx80_memory.memory[j] = 0x07;
	}

	memcpy(&zx80_memory.memory[0], buf, size);
	free(buf);
	///////////////////////////////////////////////////////////////////////////

	z80.model = model;
	z80.rom_size = size <= 0x1000 ? 0x1000 : size <= 0x2000 ? 0x2000 : 0x4000;
	z80.hz = hz;
	z80.z80_reset();

	z80.zx80_memory = &zx80_memory;
	zx80_keyboard_set_map(&zx80_keyboard, keyboard_map);

	zx_tape_init(&tape, &z80);
	z80.tape = &tape;

	printf("Machine: %s, ROM %dK, RAM %dK, %d Hz, tape %s\n",
		model == ZX_MODEL_ZX81 ? "ZX81" : "ZX80", z80.rom_size / 1024, (0x10000 - z80.rom_size) / 1024, hz,
		tape.mode == ZX_TAPE_REAL ? "real" : "fast");

	SDL_Init(SDL_INIT_VIDEO);
	SDL_Window* window = SDL_CreateWindow(
		model == ZX_MODEL_ZX81 ? "ZX81 Emulator" : EMULATOR_WINDOW_TITLE,
		SDL_WINDOWPOS_UNDEFINED,
		SDL_WINDOWPOS_UNDEFINED,
		(ZX80_WIDTH * ZX80_WINDOW_MULTIPLIER) + (ZX80_BORDER * 2),
		(ZX80_HEIGHT * ZX80_WINDOW_MULTIPLIER) + (ZX80_BORDER * 2),
		SDL_WINDOW_SHOWN
	);

	SDL_Renderer* renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED);

	if (debug_console)
		console_begin();

#if defined(_WIN32)
	DWORD tid;
	HANDLE myHandle = CreateThread(0, 0, run_thread, reinterpret_cast<void*>(&z80), 0, &tid);
#else
	pthread_t tid;
	pthread_create(&tid, NULL, run_thread, (void *)&z80);
#endif


	// a ZX81/ZX80 reads a key only if it stays down for a few frames:
	// very quick taps are held for at least KEY_MIN_HOLD ms
	const Uint32 KEY_MIN_HOLD = 80;
	Uint32 key_down_at[ZX80_TOTAL_KEYS];
	Uint32 key_release_at[ZX80_TOTAL_KEYS];
	memset(key_down_at, 0, sizeof(key_down_at));
	memset(key_release_at, 0, sizeof(key_release_at));

	while (running) {

		// delayed releases
		Uint32 now_ms = SDL_GetTicks();
		for (int k = 0; k < ZX80_TOTAL_KEYS; k++) {
			if (key_release_at[k] && now_ms >= key_release_at[k]) {
				key_release_at[k] = 0;
				zx80_keyboard_up(&zx80_keyboard, k);
				zx_key_release(z80, k);
				for (int h = 0; h < ZX80_TOTAL_KEYS; h++)
					if (zx80_keyboard_is_down(&zx80_keyboard, h))
						zx_key_press(z80, h);
			}
		}

		SDL_Event event;
		while (SDL_PollEvent(&event)) {

			switch (event.type) {


			case SDL_QUIT:
				running = 0;
				break;

			case SDL_KEYDOWN: {
				if (event.key.repeat)
					break;
				int key = event.key.keysym.sym;

				int vkey = zx80_keyboard_map(&zx80_keyboard, key);
				if (vkey != -1) {
					key_release_at[vkey] = 0;
					key_down_at[vkey] = SDL_GetTicks();
					zx80_keyboard_down(&zx80_keyboard, vkey);
					zx_key_press(z80, vkey);
				}
			}
							  break;

			case SDL_KEYUP: {
				int key = event.key.keysym.sym;
				int vkey = zx80_keyboard_map(&zx80_keyboard, key);
				if (vkey != -1) {

					if (SDL_GetTicks() - key_down_at[vkey] < KEY_MIN_HOLD) {
						key_release_at[vkey] = key_down_at[vkey] + KEY_MIN_HOLD;
						break;
					}

					zx80_keyboard_up(&zx80_keyboard, vkey);
					zx_key_release(z80, vkey);

					// keys that share a matrix position (SHIFT, 0, backspace, arrows) stay down
					int k;
					for (k = 0; k < ZX80_TOTAL_KEYS; k++)
						if (zx80_keyboard_is_down(&zx80_keyboard, k))
							zx_key_press(z80, k);

					state = !state;
				}
			}
							break;
			}
		}


		SDL_SetRenderDrawColor(renderer, 255, 255, 255, 0);
		SDL_RenderClear(renderer);
		SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);


		unsigned short i = 0;
		int y = 0;
		int x = 0;


		unsigned short vram = 0x400C;		// D_FILE (ZX80 and ZX81)

		vram = WORD(z80.RdZ80(&zx80_memory, vram), z80.RdZ80(&zx80_memory, vram + 1));

		// the character patterns are read at I * 256 (ZX80 ROM: I = 0Eh, ZX81 ROM: I = 1Eh)
		unsigned short charset = (unsigned short)z80.registers.I << 8;

		// the display file starts with a NEWLINE
		if (z80.RdZ80(&zx80_memory, vram) == 0x76)
			vram++;

		for (i = 0; i < 24; i++) {

			while (z80.RdZ80(&zx80_memory, vram) != 0x76) {
				unsigned char keymap_code = z80.RdZ80(&zx80_memory, vram);
				int is_inversed = (keymap_code & 0x80) != 0;
				int keymap_address = charset + (keymap_code & 0x3F) * 8;

				int bit_y = 0;
				int ka;
				for (ka = keymap_address; ka < keymap_address + 8; ka++) {
					display_bit(renderer, x, y, z80.RdZ80(&zx80_memory, ka), bit_y, is_inversed);
					bit_y++;
				}
				vram++;
				x++;

				if (x >= 32)
					break;
			}
			vram++;
			y++;
			x = 0;
		}

		SDL_RenderPresent(renderer);
		SDL_Delay(15);
	}

	running = 0;
#if defined(_WIN32)
	WaitForSingleObject(myHandle, INFINITE);
	CloseHandle(myHandle);
#else
	pthread_join(tid, NULL);
#endif

	if (debug_console)
		console_end();

	SDL_DestroyRenderer(renderer);
	SDL_DestroyWindow(window);
	SDL_Quit();
	free(zx80_memory.memory);

	return 0;
}
