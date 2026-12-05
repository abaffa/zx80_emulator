#include "z80.h"
#include "z80_opcodes.h"
#include "byte_utils.h"
#include <stdio.h>
#include <stdlib.h>
#include <memory.h>
#include <assert.h>
#include <time.h>
#include <string.h>

#include "tasm_opcode.h"
#include "utils.h"
#include "zx_tape.h"

#include <unordered_map>
using namespace std;
unordered_map<string, Tasm_Opcode> ht_opcodes;
FILE *fa;

// Z80 OPCODES
//https://clrhome.org/table/
//http://z80-heaven.wikidot.com/opcode-reference-chart

//Z80 REGISTERS
//https://link.springer.com/chapter/10.1007/978-1-349-06957-6_5
//http://www.z80.info/z80arki.htm
//https://onlinetoolz.net/bitshift#base=16&value=20&bits=8&steps=1&dir=l&type=rtc&carry=1&allsteps=1

//ZX80 REF
//https://k1.spdns.de/Develop/Projects/zxsp-osx/Info/nocash%20Sinclair%20ZX%20Specs.html
//https://en.wikipedia.org/wiki/ZX80_character_set

#include "z80_tables.h"
#define WORD(l, h) (((h)<<8) | (l))
#define LSB(w) ((w) & 0xff)
#define MSB(w) (((w) >> 8) & 0xff)
#define SET_LSB(Rg, l) Rg = ((Rg & 0xFF00) | ((l) & 0xff))
#define SET_MSB(Rg, h) Rg = ((h)<<8) | (Rg & 0x00FF)
#define SET_WORD(Rg, l, h) Rg = WORD(l, h)




void Z80::z80_init()
{
	//memset(z80, 0, sizeof(struct z80));

	this->registers.PC = 0;
	//this->registers.PC = Z80_PROGRAM_LOAD_ADDRESS;

	this->model = ZX_MODEL_ZX80;
	this->rom_size = 0x1000;
	this->hz = 50;
	this->key_autorelease = 0;
	this->tape = NULL;
	this->zx80_memory = NULL;
	this->TrapBadOps = 0;
	this->IAutoReset = 0;
	this->User = 0;
	this->last_op_desc[0] = 0;

	if (!DEBUG_LOG)
		return;

	char str_out[255];
	char buff[255];
	//	char buff2[255];
	FILE *fp;

	fp = fopen("tasm80.tab", "r");

	if (fp == NULL)
	{
		printf("Could not found tasm80.tab file!");
		return;
	}

	while (fscanf(fp, "%255[^\n]%*c\n", buff) != EOF) {


		char _desc[50];
		char _opcode[50];
		char __size[50];
		int _size = 0;

		int col = 0;


		char *token = strtok(buff, "*\t");
		while (token != NULL) {

			if (col == 0)
				sprintf(_desc, "%s", token);

			else if (col == 1)
				sprintf(_opcode, "%s", token);

			else if (col == 2) {
				sprintf(__size, "%s", token);
				_size = atoi(__size);
			}
			col++;
			token = strtok(NULL, "*\t");
		}

		if (_size >= 1) {
			ht_opcodes[strlower(_opcode)] = Tasm_Opcode(_opcode, _desc, _size);
		}
	}

	fclose(fp);



	fa = fopen("debug_trace.log", "w");
	if (fa == NULL) {
		printf("can not open debug file\n");
		exit(1);
	}




}

void Z80::z80_reset()
{
	this->registers.AF = 0x0000;
	this->registers.BC = 0x0000;
	this->registers.DE = 0x0000;
	this->registers.HL = 0x0000;

	this->registers.AFl = 0x0000;
	this->registers.BCl = 0x0000;
	this->registers.DEl = 0x0000;
	this->registers.HLl = 0x0000;

	this->registers.IX = 0x0000;
	this->registers.IY = 0x0000;
	this->registers.SP = 0x0000;
	//this->registers.SP     = 0xF000;
	//this->registers.SP     = 0x00F0;

	this->registers.I = 0x00;
	this->registers.R = 0x00;

	this->registers.PC = 0x0000;

	this->registers.IFF = 0x00;

	this->IPeriod = 0;

	this->ICount = this->IPeriod;
	this->IRequest = INT_NONE;
	this->IBackup = 0;

	this->JumpZ80(this->registers.PC);

	this->PORT_FEFEh = 0xFF;
	this->PORT_FDFEh = 0xFF;
	this->PORT_FBFEh = 0xFF;
	this->PORT_F7FEh = 0xFF;
	this->PORT_EFFEh = 0xFF;
	this->PORT_DFFEh = 0xFF;
	this->PORT_BFFEh = 0xFF;
	this->PORT_7FFEh = 0xFF;

	this->nmi_enabled = 0;
	this->vsync = 0;
	this->line_t = 0;
	this->tstates = 0;
	this->vsync_count = 0;
}





////


/////
unsigned char Z80::OpZ80(struct zx80_memory* zx80_memory, unsigned short A)
{
	unsigned char b = this->RdZ80(zx80_memory, A);   //(RAM[A>>13][A&0x1FFF]); 
	this->registers.PC++;
	return b;
}

// Opcode fetch (M1). Above 32K the ZX80/ZX81 video hardware mirrors the fetch
// to the lower 32K (A15 is not used for M1) and, when bit 6 of the byte is 0,
// takes it as a character for the display and puts a NOP on the data bus.
// Bytes with bit 6 set (HALT at the end of each display line) are executed.
unsigned char Z80::FetchM1(struct zx80_memory* zx80_memory)
{
	unsigned short A = this->registers.PC;
	unsigned char b;

	if ((A & 0x8000) && this->model != 0) {		// model 0: plain Z80 (CPU tests)
		b = zx80_memory->memory[A & 0x7FFF];
		if ((b & 0x40) == 0)
			b = 0x00;
	}
	else
		b = zx80_memory->memory[A];

	this->registers.PC++;
	return b;
}

// 64K: ROM at 0000..rom_size-1 (read only), RAM everywhere else.
unsigned char Z80::RdZ80(struct zx80_memory* zx80_memory, unsigned short Address) {
	return  zx80_memory->memory[Address];
}

void Z80::WrZ80(struct zx80_memory* zx80_memory, unsigned short Address, unsigned char V)
{
	if (Address >= this->rom_size)
		zx80_memory->memory[Address] = V;
}

void Z80::set_vsync(unsigned char on)
{
	if (on == this->vsync)
		return;
	this->vsync = on;
	if (on)
		this->vsync_count++;
	// the cassette output (MIC) follows the video signal: low during sync
	if (this->tape)
		zx_tape_mic(this->tape, this, on ? 0 : 1);
}

void Z80::OutZ80(struct zx80_memory* zx80_memory, unsigned short Port, unsigned char Value) {
	// ZX81 only: OUT (FE) switches the NMI generator on (SLOW), OUT (FD) off
	if (this->model == ZX_MODEL_ZX81) {
		if ((Port & 0x01) == 0) this->nmi_enabled = 1;
		if ((Port & 0x02) == 0) this->nmi_enabled = 0;
	}
	// any OUT ends the vertical sync
	this->set_vsync(0);
}

// key auto-release (web build: keys arrive as single events, without key up)
static int key_reads[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
static const int key_reads_limit[8] = { 5, 2, 2, 2, 2, 2, 2, 2 };

unsigned char Z80::InZ80(unsigned short Port) {

	unsigned char c = 0x7F;

	// keyboard, cassette and 50/60 Hz: any port with A0 = 0, rows selected by A8..A15
	if ((Port & 0x01) == 0) {
		volatile unsigned char* rows[8] = {
			&this->PORT_FEFEh, &this->PORT_FDFEh, &this->PORT_FBFEh, &this->PORT_F7FEh,
			&this->PORT_EFFEh, &this->PORT_DFFEh, &this->PORT_BFFEh, &this->PORT_7FFEh
		};
		unsigned char high = Port >> 8;
		int i;

		c = 0x1F;
		for (i = 0; i < 8; i++) {
			if ((high & (1 << i)) == 0) {
				unsigned char r = *rows[i];
				c &= r;
				if (this->key_autorelease && r != 0xFF) {
					if (++key_reads[i] > key_reads_limit[i]) {
						*rows[i] = 0xFF;
						key_reads[i] = 0;
					}
				}
			}
		}
		c &= 0x1F;
		c |= 0x20;                                  // bit 5: unused, reads 1
		if (this->hz != 60) c |= 0x40;              // bit 6: 1 = 50 Hz, 0 = 60 Hz
		if (this->tape && zx_tape_ear(this->tape, this))
			c |= 0x80;                              // bit 7: cassette input

		// IN starts the vertical sync (on the ZX81 only while the NMI generator is off)
		if (!(this->model == ZX_MODEL_ZX81 && this->nmi_enabled))
			this->set_vsync(1);
	}

	return c;
}

// ALU


void Z80::JumpZ80(unsigned short PC) {}


unsigned short Z80::LoopZ80() { return INT_NONE; }


void Z80::IntZ80(struct zx80_memory* zx80_memory, unsigned short Vector)
{
	/* If HALTed, take CPU off HALT instruction */
	if (this->registers.IFF & IFF_HALT) { this->registers.PC++; this->registers.IFF &= ~IFF_HALT; }

	if ((this->registers.IFF & IFF_1) || (Vector == INT_NMI))
	{
		/* Save PC on stack */
		M_PUSH(this, zx80_memory, PC);

		/* Automatically reset IRequest if needed */
		if (this->IAutoReset && (Vector == this->IRequest)) this->IRequest = INT_NONE;

		/* If it is NMI... */
		if (Vector == INT_NMI)
		{
			/* Clear IFF1 */
			this->registers.IFF &= ~(IFF_1 | IFF_EI);
			/* Jump to hardwired NMI vector */
			this->registers.PC = 0x0066;
			this->JumpZ80(0x0066);
			/* Done */
			return;
		}

		/* Further interrupts off */
		this->registers.IFF &= ~(IFF_1 | IFF_2 | IFF_EI);

		/* If in IM2 mode... */
		if (this->registers.IFF & IFF_IM2)
		{
			/* Make up the vector address */
			Vector = (Vector & 0xFF) | ((unsigned short)(this->registers.I) << 8);
			/* Read the vector */
			SET_LSB(this->registers.PC, this->RdZ80(zx80_memory, Vector++));
			SET_MSB(this->registers.PC, this->RdZ80(zx80_memory, Vector));
			this->JumpZ80(this->registers.PC);
			/* Done */
			return;
		}

		/* If in IM1 mode, just jump to hardwired IRQ vector */
		if (this->registers.IFF & IFF_IM1) {
			this->registers.PC = 0x0038;
			this->JumpZ80(0x0038);
			return;
		}

		/* If in IM0 mode... */

		/* Jump to a vector */
		switch (Vector)
		{
		case INT_RST00: this->registers.PC = 0x0000; this->JumpZ80(0x0000); break;
		case INT_RST08: this->registers.PC = 0x0008; this->JumpZ80(0x0008); break;
		case INT_RST10: this->registers.PC = 0x0010; this->JumpZ80(0x0010); break;
		case INT_RST18: this->registers.PC = 0x0018; this->JumpZ80(0x0018); break;
		case INT_RST20: this->registers.PC = 0x0020; this->JumpZ80(0x0020); break;
		case INT_RST28: this->registers.PC = 0x0028; this->JumpZ80(0x0028); break;
		case INT_RST30: this->registers.PC = 0x0030; this->JumpZ80(0x0030); break;
		case INT_RST38: this->registers.PC = 0x0038; this->JumpZ80(0x0038); break;
		}
	}
}



void Z80::debug_opcode(char *op, char *desc) {
	if (DEBUG_OPCODE == 1) {
		sprintf(this->last_op_desc, "opcode: %s\n%s\n\n", op, desc);
		//printf("%s", this->last_op_desc);

		//printf("opcode: %s\n", op);
		//printf("%s\n\n", desc);
	}
}

void Z80::debug_opcode_reg_word(struct zx80_memory* zx80_memory, char *op, char *desc) {
	if (DEBUG_OPCODE == 1) {
		sprintf(this->last_op_desc, "opcode: %s_%04x\n%s\n\n", op,
			WORD(this->RdZ80(zx80_memory, this->registers.PC), this->RdZ80(zx80_memory, this->registers.PC + 1)),
			desc);
		//printf("%s", this->last_op_desc);

		//printf("opcode: %s_%02x\n", op, WORD(this->memory.this->RdZ80(zx80_memory, this->registers.PC), this->memory.zx80_memory->memory[this->registers.PC+1]));
		//printf("%s\n\n", desc);
	}
}

void Z80::debug_opcode_reg_byte(struct zx80_memory* zx80_memory, char *op, char *desc) {
	if (DEBUG_OPCODE == 1) {
		sprintf(this->last_op_desc, "opcode: %s_%02x\n%s\n\n", op,
			this->RdZ80(zx80_memory, this->registers.PC),
			desc);
		//printf("%s", this->last_op_desc);

		//printf("opcode: %s_&01x\n", op, this->memory.this->RdZ80(zx80_memory, this->registers.PC));
		//printf("%s\n\n", desc);
	}
}
void Z80::debug_opcode_reg_byte_byte(struct zx80_memory* zx80_memory, char *op, char *desc) {
	if (DEBUG_OPCODE == 1) {
		sprintf(this->last_op_desc, "opcode: %s_%02x_%02x\n%s\n\n", op,
			this->RdZ80(zx80_memory, this->registers.PC),
			this->RdZ80(zx80_memory, this->registers.PC + 1),
			desc);
		//printf("%s", this->last_op_desc);

		//printf("opcode: %s_&01x\n", op, this->memory.this->RdZ80(zx80_memory, this->registers.PC));
		//printf("%s\n\n", desc);
	}
}



void Z80::disassembly_current_opcode(struct zx80_memory* zx80_memory, unsigned char current_opcode) {

	char temp[5];
	char line[255];
	unsigned short memADDR = this->registers.PC;

	if (current_opcode == 0xCB ||
		current_opcode == 0xED ||
		current_opcode == 0xDD ||
		current_opcode == 0xFD) {

		memADDR++;
		current_opcode = (((unsigned short)current_opcode) << 8) | RdZ80(zx80_memory, memADDR);
		sprintf(temp, "%04x", current_opcode);
	}
	else
		sprintf(temp, "%02x", current_opcode);



	if (ht_opcodes.find(temp) != ht_opcodes.end()) {
		Tasm_Opcode tt = ht_opcodes[temp];

		sprintf(line, "    %04x]\t%02x:%s", (int)(memADDR - (strlen(temp) / 2)), current_opcode, tt.desc.c_str());

		if (tt.size > 1) {

			int i = 0;
			int opcodesize = (strlen(temp) / 2) - 1;
			int param_size = tt.size - opcodesize;
			sprintf(line + strlen(line), " (");

			for (i = param_size - 2; i >= 0; i--) {
				if (i != param_size - 2)
					//sprintf(line + strlen(line), " %02x", this->cpu.get_current_memory()[memADDR + i]);
					sprintf(line + strlen(line), " %02x", this->RdZ80(zx80_memory, memADDR + i));

				else
					//sprintf(line + strlen(line), "%02x", this->cpu.get_current_memory()[memADDR + i]);
					sprintf(line + strlen(line), "%02x", this->RdZ80(zx80_memory, memADDR + i));
			}
			sprintf(line + strlen(line), ")");
		}

		if (current_opcode == 0xFE)
			sprintf(line + strlen(line), " - %x \'%c\'", MSB(this->registers.AF), MSB(this->registers.AF));

		sprintf(line + strlen(line), "\r\n");

		char str_out[255];
		save_to_log(str_out, fa, line);
		//this->hw_tty.print(str_out);
	}

}


#include "z80_exec_main_codes.h"
#include "z80_extended_code_CB.h"
#include "z80_extended_code_ED.h"
#include "z80_extended_code_DD.h"
#include "z80_extended_code_FD.h"


void Z80::z80_exec(struct zx80_memory* zx80_memory)
{
	unsigned char I; //register
	unsigned short J; //register

	/* Turn tracing on when reached trap address */
	//if(this->registers.PC == this->Trap) this->Trace=1;
	/* Call single-step debugger, exit if requested */
	//if(this->Trace) if(!DebugZ80(z80)) return(this->registers.PC);


	//unsigned char opcode = z80_memory_get(&this->memory, this->registers.PC);
	//this->registers.PC += 1;


	I = this->FetchM1(zx80_memory);
	if (DEBUG_LOG)
		this->disassembly_current_opcode(zx80_memory, I);

	unsigned char opcode = I;
	this->ICount -= Cycles[I];

	this->registers.R = (this->registers.R & 0x80) | ((this->registers.R + 1) & 0x7F);

	switch (opcode)
	{
	case PFX_CB: //Bit instructions (CB)
		this->registers.R = (this->registers.R & 0x80) | ((this->registers.R + 1) & 0x7F);
		/*
			this->debug_opcode("PFX_CB","Bit instructions (CB)");
			this->registers.PC--;
			this->registers.IFF |= IFF_HALT;
			this->IBackup = 0;
			this->registers.PC = 0;
			*/
		this->z80_exec_extended_CB(zx80_memory);
		break;
	case PFX_DD: //IX instructions (DD) ..... IX bit instructions (DDCB)
		this->registers.R = (this->registers.R & 0x80) | ((this->registers.R + 1) & 0x7F);
		/*
			this->debug_opcode("PFX_DD","IX instructions (DD) ..... IX bit instructions (DDCB)");
			this->registers.PC--;
			this->registers.IFF |= IFF_HALT;
			this->IBackup = 0;
			this->registers.PC = 0;
			*/
		this->z80_exec_extended_DD(zx80_memory);
		break;
	case PFX_ED: //Extended instructions (ED)
		this->registers.R = (this->registers.R & 0x80) | ((this->registers.R + 1) & 0x7F);
		/*
		this->debug_opcode("PFX_ED","Extended instructions (ED)");
		this->registers.PC--;
		this->registers.IFF |= IFF_HALT;
		this->IBackup = 0;
		this->registers.PC = 0;
		*/
		this->z80_exec_extended_ED(zx80_memory);
		break;
	case PFX_FD: //IY instructions (FD) ...... IY bit instructions (FDCB)
		this->registers.R = (this->registers.R & 0x80) | ((this->registers.R + 1) & 0x7F);
		/*
		this->debug_opcode("PFX_FD","IY instructions (FD) ...... IY bit instructions (FDCB)");
		this->registers.PC--;
		this->registers.IFF |= IFF_HALT;
		this->IBackup = 0;
		this->registers.PC = 0;
		*/
		this->z80_exec_extended_FD(zx80_memory);
		break;

	default: {
		this->z80_exec_main_code(opcode, zx80_memory);

	}
	}

	/* If cycle counter expired... */
	if (this->ICount <= 0 && 0)
	{
		/* If we have come after EI, get address from IRequest */
		/* Otherwise, get it from the loop handler             */
		if (this->registers.IFF & IFF_EI)
		{
			this->registers.IFF = (this->registers.IFF & ~IFF_EI) | IFF_1; /* Done with AfterEI state */
			this->ICount += this->IBackup - 1;       /* Restore the ICount      */

			/* Call periodic handler or set pending IRQ */
			if (this->ICount > 0) J = this->IRequest;
			else
			{
				J = this->LoopZ80();        /* Call periodic handler    */
				this->ICount += this->IPeriod; /* Reset the cycle counter  */
				if (J == INT_NONE) J = this->IRequest;  /* Pending IRQ */
			}
		}
		else
		{
			J = this->LoopZ80();          /* Call periodic handler    */
			this->ICount += this->IPeriod;   /* Reset the cycle counter  */
			if (J == INT_NONE) J = this->IRequest;    /* Pending IRQ */
		}

		if (J == INT_QUIT) return;// (this->registers.PC); /* Exit if INT_QUIT */
		if (J != INT_NONE)
			this->IntZ80(zx80_memory, J);   /* Int-pt if needed */
	}
}



// One machine step: runs one instruction (or 4 T-states of HALT), then the
// ZX80/ZX81 interrupt sources. Returns the T-states used.
int Z80::z80_step()
{
	struct zx80_memory* zx80_memory = this->zx80_memory;
	int t;

	if (this->tape)
		zx_tape_trap(this->tape, this);

	if (this->registers.IFF & IFF_HALT) {
		// HALT executes NOPs internally: 4 T each, R keeps counting
		t = 4;
		this->registers.R = (this->registers.R & 0x80) | ((this->registers.R + 1) & 0x7F);
	}
	else {
		unsigned char ei_pending = this->registers.IFF & IFF_EI;
		this->ICount = 0;
		this->z80_exec(zx80_memory);
		t = -this->ICount;
		if (t <= 0) t = 4;
		// EI: interrupts are accepted only after the instruction that follows it
		if (ei_pending && (this->registers.IFF & IFF_EI))
			this->registers.IFF = (this->registers.IFF & ~IFF_EI) | IFF_1;
	}

	// /INT is wired to A6 of the refresh address: bit 6 of R at 0 requests an interrupt
	if (this->model != 0 && (this->registers.R & 0x40) == 0 && (this->registers.IFF & IFF_1) && !(this->registers.IFF & IFF_EI)) {
		this->IntZ80(zx80_memory, INT_IRQ);
		t += 13;
	}

	// ZX81 NMI generator: one NMI per scanline (207 T) while enabled
	this->line_t += t;
	if (this->line_t >= ZX_LINE_T) {
		this->line_t -= ZX_LINE_T;
		if (this->model == ZX_MODEL_ZX81 && this->nmi_enabled) {
			this->IntZ80(zx80_memory, INT_NMI);
			t += 11;
			this->line_t += 11;
		}
	}

	this->tstates += t;
	return t;
}
