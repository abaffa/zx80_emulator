#include "zx_tape.h"
#include "z80.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

// ---------------------------------------------------------------------------
// ROM addresses (ZX80 4K ROM and ZX81 8K ROM "improved", as in the
// Logan / O'Hara and Grant listings)
//
//   ZX81  SAVE      02F6  CALL NAME ...
//         SAVE_XFER 02FF  HEADER: HL = start of the name; next comes the
//                         5 s leader, the name and the bytes 4009..E_LINE-1
//         LOAD      0340  CALL NAME ...
//         LOAD_XFER 0347  NEXT-PROG: DE = name (D bit 7 set = LOAD "")
//         EXIT      0207  where LOAD/SAVE (01FC) ends after the last byte
//
//   ZX80  SAVE      01B6  POP DE
//         SAVE_XFER 01BA  5 s leader, then the bytes 4000..E_LINE-1
//         LOAD      0206  POP DE
//         LOAD_XFER 0207  waits for the tape, then 4000..E_LINE-1
//         EXIT      0203  JP 0283, where LOAD/SAVE (01F8) ends
// ---------------------------------------------------------------------------

#define ZX81_SAVE       0x02F6
#define ZX81_SAVE_XFER  0x02FF
#define ZX81_LOAD       0x0340
#define ZX81_LOAD_XFER  0x0347
#define ZX81_EXIT       0x0207

#define ZX80_SAVE       0x01B6
#define ZX80_SAVE_XFER  0x01BA
#define ZX80_LOAD       0x0206
#define ZX80_LOAD_XFER  0x0207
#define ZX80_EXIT       0x0203

#define ERROR_RST08     0x0008

#define WAV_RATE        44100

static unsigned short peek16(Z80* z80, unsigned short a)
{
	return z80->RdZ80(z80->zx80_memory, a) | (z80->RdZ80(z80->zx80_memory, a + 1) << 8);
}

static bool rom_matches(Z80* z80, unsigned short a, const unsigned char* bytes, int n)
{
	for (int i = 0; i < n; i++)
		if (z80->RdZ80(z80->zx80_memory, a + i) != bytes[i])
			return false;
	return true;
}

void zx_tape_init(struct zx_tape* tape, Z80* z80)
{
	static const unsigned char zx81_save[] = { 0xCD, 0x46, 0x0F };   // 02FF CALL 0F46
	static const unsigned char zx81_load[] = { 0xCD, 0x4C, 0x03 };   // 0347 CALL 034C
	static const unsigned char zx81_exit[] = { 0x21, 0x3B, 0x40 };   // 0207 LD HL,403B
	static const unsigned char zx80_save[] = { 0x3E, 0x7F, 0xDB };   // 01BA LD A,7F / IN
	static const unsigned char zx80_load[] = { 0x11, 0x12, 0x57 };   // 0207 LD DE,5712
	static const unsigned char zx80_exit[] = { 0xC3, 0x83, 0x02 };   // 0203 JP 0283

	tape->rom = 0;
	if (z80->rom_size == 0x2000 &&
		rom_matches(z80, ZX81_SAVE_XFER, zx81_save, 3) &&
		rom_matches(z80, ZX81_LOAD_XFER, zx81_load, 3) &&
		rom_matches(z80, ZX81_EXIT, zx81_exit, 3))
		tape->rom = 81;
	else if (z80->rom_size == 0x1000 &&
		rom_matches(z80, ZX80_SAVE_XFER, zx80_save, 3) &&
		rom_matches(z80, ZX80_LOAD_XFER, zx80_load, 3) &&
		rom_matches(z80, ZX80_EXIT, zx80_exit, 3))
		tape->rom = 80;
	else
		printf("[tape] ROM not recognised: emulator LOAD/SAVE disabled\n");

	tape->busy = 0;
	tape->load_armed = 0;
	tape->save_armed = 0;
	tape->playing = 0;
	tape->ear_rate = WAV_RATE;
	tape->play_start = 0;
	tape->recording = 0;
	tape->rec_start = 0;
}

// ---------------------------------------------------------------------------
// names and paths
// ---------------------------------------------------------------------------

std::string zx81_to_ascii(const std::vector<unsigned char>& name)
{
	static const char* sym = " ??????????\"?$:?()><=+-*/;,.";   // 00..1B
	std::string s;
	for (size_t i = 0; i < name.size(); i++) {
		unsigned char c = name[i] & 0x3F;                    // drop inverse / end bit
		char a = '_';
		if (c <= 0x1B) a = sym[c];
		else if (c <= 0x25) a = '0' + (c - 0x1C);
		else a = 'A' + (c - 0x26);
		if (a == '?' || a == '"' || a == ':' || a == '/' || a == '*' || a == '<' || a == '>')
			a = '_';
		s += a;
	}
	while (!s.empty() && s[s.size() - 1] == ' ')
		s.erase(s.size() - 1);
	return s;
}

static std::vector<unsigned char> ascii_to_zx81(const std::string& s)
{
	std::vector<unsigned char> out;
	for (size_t i = 0; i < s.size(); i++) {
		char a = s[i];
		unsigned char c = 0x00;
		if (a >= '0' && a <= '9') c = 0x1C + (a - '0');
		else if (a >= 'A' && a <= 'Z') c = 0x26 + (a - 'A');
		else if (a >= 'a' && a <= 'z') c = 0x26 + (a - 'a');
		else if (a == '.') c = 0x1B;
		else continue;
		out.push_back(c);
	}
	if (out.empty())
		out.push_back(0x26);
	out[out.size() - 1] |= 0x80;                             // last character has bit 7 set
	return out;
}

static std::string path_join(const std::string& dir, const std::string& file)
{
	if (dir.empty() || dir == ".")
		return file;
	char last = dir[dir.size() - 1];
	if (last == '/' || last == '\\')
		return dir + file;
	return dir + "/" + file;
}

static bool file_exists(const std::string& path)
{
	FILE* f = fopen(path.c_str(), "rb");
	if (!f) return false;
	fclose(f);
	return true;
}

static std::string lower(std::string s)
{
	for (size_t i = 0; i < s.size(); i++)
		if (s[i] >= 'A' && s[i] <= 'Z') s[i] = s[i] - 'A' + 'a';
	return s;
}

static std::string extension(const std::string& path)
{
	size_t dot = path.find_last_of('.');
	size_t sep = path.find_last_of("/\\");
	if (dot == std::string::npos || (sep != std::string::npos && dot < sep))
		return "";
	return lower(path.substr(dot + 1));
}

static std::string base_name(const std::string& path)
{
	size_t sep = path.find_last_of("/\\");
	std::string b = sep == std::string::npos ? path : path.substr(sep + 1);
	size_t dot = b.find_last_of('.');
	if (dot != std::string::npos)
		b = b.substr(0, dot);
	return b;
}

static std::string find_program(struct zx_tape* tape, const std::string& name)
{
	const char* exts81[] = { ".p", ".P", ".81", ".wav", ".WAV", NULL };
	const char* exts80[] = { ".o", ".O", ".80", ".wav", ".WAV", NULL };
	const char** exts = tape->rom == 81 ? exts81 : exts80;
	std::string names[2] = { name, lower(name) };
	for (int n = 0; n < 2; n++)
		for (int i = 0; exts[i]; i++) {
			std::string p = path_join(tape->tape_dir, names[n] + exts[i]);
			if (file_exists(p))
				return p;
		}
	return "";
}

static bool read_file(const std::string& path, std::vector<unsigned char>& data)
{
	FILE* f = fopen(path.c_str(), "rb");
	if (!f) return false;
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	fseek(f, 0, SEEK_SET);
	data.resize(size > 0 ? size : 0);
	bool ok = size <= 0 || fread(&data[0], size, 1, f) == 1;
	fclose(f);
	return ok;
}

static bool write_file(const std::string& path, const std::vector<unsigned char>& data)
{
	FILE* f = fopen(path.c_str(), "wb");
	if (!f) return false;
	bool ok = data.empty() || fwrite(&data[0], data.size(), 1, f) == 1;
	fclose(f);
	return ok;
}

// ---------------------------------------------------------------------------
// WAV
// ---------------------------------------------------------------------------

static unsigned int rd32(const unsigned char* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned int)p[3] << 24); }
static unsigned int rd16(const unsigned char* p) { return p[0] | (p[1] << 8); }
static void wr32(std::vector<unsigned char>& v, unsigned int x) { for (int i = 0; i < 4; i++) v.push_back((x >> (8 * i)) & 0xFF); }
static void wr16(std::vector<unsigned char>& v, unsigned int x) { v.push_back(x & 0xFF); v.push_back((x >> 8) & 0xFF); }

bool zx_wav_read(const std::string& path, std::vector<short>& samples, int& rate)
{
	std::vector<unsigned char> f;
	if (!read_file(path, f) || f.size() < 12 || memcmp(&f[0], "RIFF", 4) || memcmp(&f[8], "WAVE", 4))
		return false;

	int channels = 0, bits = 0, format = 0;
	size_t pos = 12;
	rate = 0;
	samples.clear();
	while (pos + 8 <= f.size()) {
		unsigned int len = rd32(&f[pos + 4]);
		size_t body = pos + 8;
		if (!memcmp(&f[pos], "fmt ", 4) && body + 16 <= f.size()) {
			format = rd16(&f[body]);
			channels = rd16(&f[body + 2]);
			rate = rd32(&f[body + 4]);
			bits = rd16(&f[body + 14]);
		}
		else if (!memcmp(&f[pos], "data", 4)) {
			if (format != 1 || channels < 1 || (bits != 8 && bits != 16) || rate <= 0)
				return false;
			size_t end = body + len;
			if (end > f.size()) end = f.size();
			size_t step = channels * (bits / 8);
			for (size_t p = body; p + step <= end; p += step) {
				if (bits == 8) samples.push_back((short)((f[p] - 128) * 256));
				else samples.push_back((short)rd16(&f[p]));
			}
			return true;
		}
		pos = body + len + (len & 1);
	}
	return false;
}

bool zx_wav_write(const std::string& path, const std::vector<unsigned char>& samples8, int rate)
{
	std::vector<unsigned char> v;
	v.insert(v.end(), { 'R', 'I', 'F', 'F' });
	wr32(v, 36 + (unsigned int)samples8.size());
	v.insert(v.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
	wr32(v, 16);
	wr16(v, 1);           // PCM
	wr16(v, 1);           // mono
	wr32(v, rate);
	wr32(v, rate);        // bytes per second
	wr16(v, 1);           // block align
	wr16(v, 8);           // bits
	v.insert(v.end(), { 'd', 'a', 't', 'a' });
	wr32(v, (unsigned int)samples8.size());
	v.insert(v.end(), samples8.begin(), samples8.end());
	return write_file(path, v);
}

#define LEVEL_HIGH    0xE0
#define LEVEL_LOW     0x20
#define LEVEL_SILENCE 0x80

static void put_level(std::vector<unsigned char>& s, double& t, double us, unsigned char level, int rate)
{
	double end = t + us * rate / 1000000.0;
	while ((double)s.size() < end)
		s.push_back(level);
	t = end;
}

// bytes as the ROM writes them: 5 s leader, then each byte MSB first
void zx_tape_synth(const std::vector<unsigned char>& bytes, std::vector<unsigned char>& samples8, int rate)
{
	double t = 0;
	samples8.clear();
	put_level(samples8, t, 5000000, LEVEL_SILENCE, rate);
	for (size_t i = 0; i < bytes.size(); i++) {
		for (int b = 7; b >= 0; b--) {
			int pulses = (bytes[i] >> b) & 1 ? 9 : 4;
			for (int p = 0; p < pulses; p++) {
				put_level(samples8, t, 150, LEVEL_HIGH, rate);
				put_level(samples8, t, 150, LEVEL_LOW, rate);
			}
			put_level(samples8, t, 1300, LEVEL_SILENCE, rate);
		}
	}
	put_level(samples8, t, 1000000, LEVEL_SILENCE, rate);
}

// audio -> 0/1 levels: DC removed with a 1 ms moving average, comparator with hysteresis
void zx_tape_levels(const std::vector<short>& samples, int rate, std::vector<unsigned char>& levels)
{
	size_t n = samples.size();
	levels.assign(n, 0);
	if (n == 0) return;

	std::vector<long long> sum(n + 1, 0);
	for (size_t i = 0; i < n; i++)
		sum[i + 1] = sum[i] + samples[i];

	long win = rate / 1000;
	if (win < 1) win = 1;
	std::vector<int> d(n);
	int peak = 0;
	for (size_t i = 0; i < n; i++) {
		long a = (long)i - win, b = (long)i + win + 1;
		if (a < 0) a = 0;
		if (b > (long)n) b = (long)n;
		int avg = (int)((sum[b] - sum[a]) / (b - a));
		d[i] = samples[i] - avg;
		int m = d[i] < 0 ? -d[i] : d[i];
		if (m > peak) peak = m;
	}

	int thr = peak * 15 / 100;
	if (thr < 200) thr = 200;
	unsigned char state = 0;
	for (size_t i = 0; i < n; i++) {
		if (d[i] > thr) state = 1;
		else if (d[i] < -thr) state = 0;
		levels[i] = state;
	}
}

// levels -> bytes of the first program: pulses are counted between gaps;
// 4 pulses = 0, 9 pulses = 1; a silence of 50 ms or more separates programs
bool zx_tape_decode(const std::vector<unsigned char>& levels, int rate, std::vector<unsigned char>& bytes)
{
	const double gap_bit = 0.0007 * rate;     // > 700 us between pulses ends a bit
	const double gap_prog = 0.050 * rate;     // > 50 ms ends a program
	std::vector<unsigned char> bits;
	long prev = -1;
	int pulses = 0;

	bytes.clear();
	for (size_t i = 1; i <= levels.size(); i++) {
		bool rising = i < levels.size() && levels[i] && !levels[i - 1];
		bool end = i == levels.size();
		if (!rising && !end)
			continue;

		long gap = end ? (long)gap_prog + 1 : (prev < 0 ? 0 : (long)i - prev);
		if (prev >= 0 && gap > gap_bit) {
			if (pulses > 0)
				bits.push_back(pulses >= 7 ? 1 : 0);
			pulses = 0;
		}
		if (prev >= 0 && gap > gap_prog) {
			if (bits.size() >= 8 * 10)
				break;                        // a whole program was read
			bits.clear();                     // noise before the leader
		}
		if (rising) {
			pulses++;
			prev = (long)i;
		}
	}

	for (size_t i = 0; i + 8 <= bits.size(); i += 8) {
		unsigned char b = 0;
		for (int j = 0; j < 8; j++)
			b = (b << 1) | bits[i + j];
		bytes.push_back(b);
	}
	return bytes.size() >= 10;
}

// ---------------------------------------------------------------------------
// program blocks
// ---------------------------------------------------------------------------

// start address and system variable E_LINE of each machine's tape block
static unsigned short block_start(struct zx_tape* tape) { return tape->rom == 81 ? 0x4009 : 0x4000; }
static unsigned short eline_addr(struct zx_tape* tape) { return tape->rom == 81 ? 0x4014 : 0x400A; }

static bool memory_block(struct zx_tape* tape, Z80* z80, std::vector<unsigned char>& data)
{
	unsigned short start = block_start(tape);
	unsigned int eline = peek16(z80, eline_addr(tape));
	if (eline <= (unsigned int)eline_addr(tape) + 1 || eline > 0x10000) {
		printf("[tape] invalid E_LINE (%04X): nothing saved\n", eline);
		return false;
	}
	data.clear();
	for (unsigned int a = start; a < eline; a++)
		data.push_back(z80->RdZ80(z80->zx80_memory, (unsigned short)a));
	return true;
}

// keeps only the bytes up to E_LINE-1 (files often carry extra bytes at the end)
static bool trim_block(struct zx_tape* tape, std::vector<unsigned char>& data)
{
	unsigned short start = block_start(tape);
	size_t off = eline_addr(tape) - start;
	if (data.size() < off + 2)
		return false;
	unsigned int eline = data[off] | (data[off + 1] << 8);
	if (eline <= (unsigned int)start + off + 1)
		return false;
	size_t len = eline - start;
	if (len > data.size())
		return false;                   // incomplete file
	data.resize(len);
	return true;
}

static std::string timestamp_name()
{
	char buf[64];
	time_t now = time(NULL);
	strftime(buf, sizeof(buf), "zx80_%Y%m%d_%H%M%S", localtime(&now));
	return buf;
}

static void save_files(struct zx_tape* tape, const std::string& name,
	const std::vector<unsigned char>& name_bytes, const std::vector<unsigned char>& data,
	const std::vector<unsigned char>* recorded_wav)
{
	std::string ext = tape->rom == 81 ? ".p" : ".o";

	if (tape->save_format & ZX_SAVE_P) {
		std::string p = path_join(tape->tape_dir, name + ext);
		if (write_file(p, data)) {
			printf("[tape] SAVE: %s (%u bytes)\n", p.c_str(), (unsigned)data.size());
			tape->last_saved = p;
		}
		else
			printf("[tape] SAVE: could not write %s\n", p.c_str());
	}
	if (tape->save_format & ZX_SAVE_WAV) {
		std::vector<unsigned char> samples;
		if (recorded_wav)
			samples = *recorded_wav;
		else {
			std::vector<unsigned char> stream(name_bytes);
			stream.insert(stream.end(), data.begin(), data.end());
			zx_tape_synth(stream, samples, WAV_RATE);
		}
		std::string p = path_join(tape->tape_dir, name + ".wav");
		if (zx_wav_write(p, samples, WAV_RATE)) {
			printf("[tape] SAVE: %s\n", p.c_str());
			if (!(tape->save_format & ZX_SAVE_P))
				tape->last_saved = p;
		}
		else
			printf("[tape] SAVE: could not write %s\n", p.c_str());
	}
}

// reads a program file; returns the name bytes (ZX81 .wav) and the data block
static bool load_program(struct zx_tape* tape, const std::string& path,
	std::vector<unsigned char>& name_bytes, std::vector<unsigned char>& data,
	std::vector<unsigned char>* levels, int* rate)
{
	std::string ext = extension(path);
	name_bytes.clear();
	data.clear();

	if (ext == "wav") {
		std::vector<short> samples;
		int r = 0;
		std::vector<unsigned char> lv;
		if (!zx_wav_read(path, samples, r)) {
			printf("[tape] %s: not an 8/16-bit PCM WAV\n", path.c_str());
			return false;
		}
		zx_tape_levels(samples, r, lv);
		if (levels) {
			*levels = lv;
			*rate = r;
			return true;                       // real mode plays the sound as it is
		}
		std::vector<unsigned char> bytes;
		if (!zx_tape_decode(lv, r, bytes)) {
			printf("[tape] %s: no program found in the audio\n", path.c_str());
			return false;
		}
		size_t i = 0;
		if (tape->rom == 81) {
			while (i < bytes.size() && i < 127 && !(bytes[i] & 0x80))
				i++;
			i++;
			name_bytes.assign(bytes.begin(), bytes.begin() + (i < bytes.size() ? i : bytes.size()));
		}
		if (i >= bytes.size())
			return false;
		data.assign(bytes.begin() + i, bytes.end());
	}
	else {
		bool is81 = ext == "p" || ext == "81";
		bool is80 = ext == "o" || ext == "80";
		if ((tape->rom == 81 && is80) || (tape->rom == 80 && is81)) {
			printf("[tape] %s is for the other model (ZX80 uses .o, ZX81 uses .p)\n", path.c_str());
			return false;
		}
		if (!read_file(path, data)) {
			printf("[tape] could not read %s\n", path.c_str());
			return false;
		}
	}

	if (!trim_block(tape, data)) {
		printf("[tape] %s: invalid program block\n", path.c_str());
		return false;
	}
	return true;
}

// ---------------------------------------------------------------------------
// SAVE / LOAD at the ROM transfer points
// ---------------------------------------------------------------------------

static void do_save(struct zx_tape* tape, Z80* z80)
{
	std::vector<unsigned char> name_bytes;
	std::string name;

	if (tape->rom == 81) {
		unsigned short a = z80->registers.HL;          // NAME left HL at the first character
		for (int i = 0; i < 127; i++) {
			unsigned char c = z80->RdZ80(z80->zx80_memory, a + i);
			name_bytes.push_back(c);
			if (c & 0x80) break;
		}
		name = zx81_to_ascii(name_bytes);
		if (name.empty()) name = "zx81";
	}
	else
		name = timestamp_name();

	if (tape->mode == ZX_TAPE_REAL) {
		// record the MIC signal until the ROM leaves SAVE
		tape->recording = 1;
		tape->busy = 1;
		tape->rec_start = z80->tstates;
		tape->mic_t.clear();
		tape->mic_level.clear();
		tape->mic_t.push_back(z80->tstates);
		tape->mic_level.push_back(z80->vsync ? 0 : 1);
		tape->rec_name = name;
		tape->rec_name_bytes = name_bytes;
		printf("[tape] SAVE: recording the signal of \"%s\"...\n", name.c_str());
		return;
	}

	std::vector<unsigned char> data;
	if (!memory_block(tape, z80, data))
		return;                                         // the ROM saves to the (silent) tape
	save_files(tape, name, name_bytes, data, NULL);
	z80->registers.PC = tape->rom == 81 ? ZX81_EXIT : ZX80_EXIT;
}

static void finish_recording(struct zx_tape* tape, Z80* z80, bool ok)
{
	tape->recording = 0;
	tape->busy = 0;
	if (!ok || tape->mic_t.size() < 100) {
		printf("[tape] SAVE interrupted\n");
		return;
	}

	// MIC level sampled at 44.1 kHz through a 1 ms high-pass (the output coupling
	// capacitor): pulses keep their shape, long stretches settle at the centre
	unsigned long long end = z80->tstates;
	size_t n = (size_t)((end - tape->rec_start) * (double)WAV_RATE / ZX_CPU_HZ) + WAV_RATE;
	const double tau = 0.001, dt = 1.0 / WAV_RATE, k = tau / (tau + dt);
	std::vector<unsigned char> samples(n);
	size_t e = 0;
	double x_prev = tape->mic_level[0] ? 1.0 : -1.0, y = 0;
	for (size_t i = 0; i < n; i++) {
		unsigned long long t = tape->rec_start + (unsigned long long)(i * (double)ZX_CPU_HZ / WAV_RATE);
		while (e + 1 < tape->mic_t.size() && tape->mic_t[e + 1] <= t)
			e++;
		double x = tape->mic_level[e] ? 1.0 : -1.0;
		y = k * (y + x - x_prev);
		x_prev = x;
		int v = 128 + (int)(y * 96);
		samples[i] = (unsigned char)(v < 0 ? 0 : v > 255 ? 255 : v);
	}

	std::vector<unsigned char> data;
	if (!memory_block(tape, z80, data))
		data.clear();
	save_files(tape, tape->rec_name, tape->rec_name_bytes, data, &samples);
}

static void do_load(struct zx_tape* tape, Z80* z80)
{
	std::string path;
	std::vector<unsigned char> requested;

	if (tape->rom == 81 && !(z80->registers.DE & 0x8000)) {
		unsigned short a = z80->registers.DE & 0x7FFF;
		for (int i = 0; i < 127; i++) {
			unsigned char c = z80->RdZ80(z80->zx80_memory, a + i);
			requested.push_back(c);
			if (c & 0x80) break;
		}
		std::string name = zx81_to_ascii(requested);
		path = find_program(tape, name);
		if (path.empty()) {
			printf("[tape] LOAD \"%s\": file not found in '%s' (BREAK cancels)\n",
				name.c_str(), tape->tape_dir.c_str());
			return;
		}
	}
	else {
		path = !tape->tape_file.empty() ? tape->tape_file : tape->last_saved;
		if (path.empty()) {
			printf("[tape] LOAD: no tape (use --tape file; BREAK cancels)\n");
			return;
		}
		if (tape->rom == 81)
			requested = ascii_to_zx81(base_name(path));
	}

	std::vector<unsigned char> name_bytes, data;

	if (tape->mode == ZX_TAPE_REAL) {
		std::vector<unsigned char> levels;
		int rate = WAV_RATE;
		if (extension(path) == "wav") {
			if (!load_program(tape, path, name_bytes, data, &levels, &rate))
				return;
		}
		else {
			if (!load_program(tape, path, name_bytes, data, NULL, NULL))
				return;
			std::vector<unsigned char> stream(requested), s8;
			stream.insert(stream.end(), data.begin(), data.end());
			zx_tape_synth(stream, s8, WAV_RATE);
			std::vector<short> s16(s8.size());
			for (size_t i = 0; i < s8.size(); i++)
				s16[i] = (short)((s8[i] - 128) * 256);
			zx_tape_levels(s16, WAV_RATE, levels);
		}
		tape->ear.swap(levels);
		tape->ear_rate = rate;
		tape->play_start = z80->tstates;
		tape->playing = 1;
		tape->busy = 1;
		printf("[tape] LOAD: playing %s\n", path.c_str());
		return;
	}

	if (!load_program(tape, path, name_bytes, data, NULL, NULL))
		return;

	unsigned short start = block_start(tape);
	for (size_t i = 0; i < data.size() && start + i < 0x10000; i++)
		z80->WrZ80(z80->zx80_memory, (unsigned short)(start + i), data[i]);
	printf("[tape] LOAD: %s (%u bytes)\n", path.c_str(), (unsigned)data.size());
	z80->registers.PC = tape->rom == 81 ? ZX81_EXIT : ZX80_EXIT;
}

void zx_tape_trap(struct zx_tape* tape, Z80* z80)
{
	unsigned short pc = z80->registers.PC;

	if (tape->rom == 81) {
		if (pc == ZX81_SAVE) tape->save_armed = 1;
		else if (pc == ZX81_SAVE_XFER && tape->save_armed) { tape->save_armed = 0; do_save(tape, z80); }
		else if (pc == ZX81_LOAD) tape->load_armed = 1;
		else if (pc == ZX81_LOAD_XFER && tape->load_armed) { tape->load_armed = 0; do_load(tape, z80); }
		else if (pc == ZX81_EXIT && tape->recording) finish_recording(tape, z80, true);
	}
	else if (tape->rom == 80) {
		if (pc == ZX80_SAVE) tape->save_armed = 1;
		else if (pc == ZX80_SAVE_XFER && tape->save_armed) { tape->save_armed = 0; do_save(tape, z80); }
		else if (pc == ZX80_LOAD) tape->load_armed = 1;
		else if (pc == ZX80_LOAD_XFER && tape->load_armed) { tape->load_armed = 0; do_load(tape, z80); }
		else if (pc == ZX80_EXIT && tape->recording) finish_recording(tape, z80, true);
	}

	if (pc == ERROR_RST08 && tape->recording)           // BREAK or error during SAVE
		finish_recording(tape, z80, false);
}

unsigned char zx_tape_ear(struct zx_tape* tape, Z80* z80)
{
	if (!tape->playing)
		return 0;
	unsigned long long i = (unsigned long long)((z80->tstates - tape->play_start) * tape->ear_rate / ZX_CPU_HZ);
	if (i >= tape->ear.size()) {
		tape->playing = 0;
		tape->busy = 0;
		printf("[tape] end of tape\n");
		return 0;
	}
	return tape->ear[(size_t)i];
}

void zx_tape_mic(struct zx_tape* tape, Z80* z80, unsigned char level)
{
	if (!tape->recording)
		return;
	tape->mic_t.push_back(z80->tstates);
	tape->mic_level.push_back(level);
}
