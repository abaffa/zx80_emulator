#ifndef ZX_TAPE_H
#define ZX_TAPE_H

// Virtual cassette for the ZX80 / ZX81.
//
// The ROM keeps doing SAVE and LOAD (name, FAST/SLOW, errors, auto-run);
// the emulator only replaces what goes through the cassette:
//
//  fast mode: traps at the start of the data transfer copy the whole block
//             between memory and the file (.p / .o / .wav) and jump to the
//             ROM's own exit of the routine.
//  real mode: the cassette signal itself. SAVE records the MIC output (the
//             video signal) into a .wav; LOAD plays a .wav (or a .p/.o turned
//             into sound) into bit 7 of port FE.
//
// Files:  .p/.81  ZX81, data from 4009h to E_LINE-1 (E_LINE at 4014h), no name
//         .o/.80  ZX80, data from 4000h to E_LINE-1 (E_LINE at 400Ah)
//         .wav    tape audio; a 0 bit is 4 pulses, a 1 bit is 9 pulses,
//                 150 us high + 150 us low each, 1300 us gap after each bit

#include <string>
#include <vector>

class Z80;

#define ZX_TAPE_FAST 0
#define ZX_TAPE_REAL 1

#define ZX_SAVE_P    1
#define ZX_SAVE_WAV  2
#define ZX_SAVE_BOTH 3

struct zx_tape
{
	int mode;                 // ZX_TAPE_FAST or ZX_TAPE_REAL
	int save_format;          // ZX_SAVE_P, ZX_SAVE_WAV or ZX_SAVE_BOTH
	std::string tape_file;    // --tape: used by LOAD "" (and by LOAD on the ZX80)
	std::string tape_dir;     // --tape-dir: where LOAD "NAME" looks and SAVE writes
	std::string last_saved;   // last file written in this session

	int rom;                  // 80, 81 or 0: which ROM routines are trapped
	volatile int busy;        // a tape operation is running (emulator runs in turbo)

	int load_armed;           // LOAD entered: the next transfer point picks the file
	int save_armed;

	// real mode: playback
	std::vector<unsigned char> ear;   // input level per sample (0/1)
	double ear_rate;
	unsigned long long play_start;
	int playing;

	// real mode: recording
	int recording;
	unsigned long long rec_start;
	std::vector<unsigned long long> mic_t;
	std::vector<unsigned char> mic_level;
	std::string rec_name;     // file name without extension
	std::vector<unsigned char> rec_name_bytes;
};

void zx_tape_init(struct zx_tape* tape, Z80* z80);

// called by Z80::z80_step() before each instruction
void zx_tape_trap(struct zx_tape* tape, Z80* z80);

// cassette input level (bit 7 of port FE) and output level (MIC)
unsigned char zx_tape_ear(struct zx_tape* tape, Z80* z80);
void zx_tape_mic(struct zx_tape* tape, Z80* z80, unsigned char level);

// file helpers (also usable on their own)
bool zx_wav_read(const std::string& path, std::vector<short>& samples, int& rate);
bool zx_wav_write(const std::string& path, const std::vector<unsigned char>& samples8, int rate);
void zx_tape_synth(const std::vector<unsigned char>& bytes, std::vector<unsigned char>& samples8, int rate);
void zx_tape_levels(const std::vector<short>& samples, int rate, std::vector<unsigned char>& levels);
bool zx_tape_decode(const std::vector<unsigned char>& levels, int rate, std::vector<unsigned char>& bytes);

std::string zx81_to_ascii(const std::vector<unsigned char>& name);

#endif
