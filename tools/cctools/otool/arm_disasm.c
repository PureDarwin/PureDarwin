// arm_disasm.c - 32-bit ARM and Thumb disassembly for otool through LLVM's MC disassembler
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
#include <stdio.h>
#include <string.h>
#include <mach-o/loader.h>
#include <mach-o/nlist.h>
#include <mach-o/reloc.h>
#include "stuff/bytesex.h"
#include "stuff/symbol.h"
#include "stuff/llvm.h"
#include "otool.h"
#include "arm_disasm.h"

enum bool in_thumb = FALSE;

static const char *
arm_mcpu(
cpu_subtype_t cpusubtype)
{
	switch(cpusubtype){
	case CPU_SUBTYPE_ARM_V7:
	    return("cortex-a8");
	case CPU_SUBTYPE_ARM_V7S:
	    return("swift");
	case CPU_SUBTYPE_ARM_V7K:
	    return("cortex-a7");
	case CPU_SUBTYPE_ARM_V7M:
	    return("cortex-m3");
	case CPU_SUBTYPE_ARM_V7EM:
	    return("cortex-m4");
	default:
	    return("");
	}
}

static const char *
arm_triple(
cpu_subtype_t cpusubtype,
enum bool thumb)
{
	switch(cpusubtype){
	case CPU_SUBTYPE_ARM_V7:
	case CPU_SUBTYPE_ARM_V7S:
	case CPU_SUBTYPE_ARM_V7K:
	    return(thumb ? "thumbv7-apple-darwin10" : "armv7-apple-darwin10");
	case CPU_SUBTYPE_ARM_V7M:
	    return(thumb ? "thumbv7m-apple-darwin10" : "armv7m-apple-darwin10");
	case CPU_SUBTYPE_ARM_V7EM:
	    return(thumb ? "thumbv7em-apple-darwin10" : "armv7em-apple-darwin10");
	case CPU_SUBTYPE_ARM_V6:
	case CPU_SUBTYPE_ARM_V6M:
	    return(thumb ? "thumbv6-apple-darwin10" : "armv6-apple-darwin10");
	default:
	    return(thumb ? "thumbv5-apple-darwin10" : "armv5-apple-darwin10");
	}
}

static LLVMDisasmContextRef
create_dc(
cpu_subtype_t cpusubtype,
enum bool thumb)
{
	return(llvm_create_disasm(arm_triple(cpusubtype, thumb),
				  arm_mcpu(cpusubtype), NULL, 0, NULL, NULL));
}

LLVMDisasmContextRef
create_arm_llvm_disassembler(
cpu_subtype_t cpusubtype)
{
	return(create_dc(cpusubtype, FALSE));
}

LLVMDisasmContextRef
create_thumb_llvm_disassembler(
cpu_subtype_t cpusubtype)
{
	return(create_dc(cpusubtype, TRUE));
}

void
delete_arm_llvm_disassembler(
LLVMDisasmContextRef dc)
{
	llvm_disasm_dispose(dc);
}

void
delete_thumb_llvm_disassembler(
LLVMDisasmContextRef dc)
{
	llvm_disasm_dispose(dc);
}

/* Prints a data-in-code entry that covers addr, if any. */
static uint32_t
print_dice(
char *sect,
uint32_t left,
uint32_t addr,
enum bool swapped,
struct data_in_code_entry *dices,
uint32_t ndices,
uint64_t seg_addr)
{
    uint32_t i, value;
    uint16_t value16;
    uint64_t start;

	for(i = 0; i < ndices; i++){
	    start = seg_addr + dices[i].offset;
	    if(addr < start || addr >= start + dices[i].length)
		continue;
	    if(dices[i].kind == DICE_KIND_JUMP_TABLE8 || left < 2){
		printf("\t.byte\t%u\t@ KIND_JUMP_TABLE8\n",
		       (unsigned char)sect[0]);
		return(1);
	    }
	    if(dices[i].kind == DICE_KIND_JUMP_TABLE16 || left < 4){
		memcpy(&value16, sect, sizeof(value16));
		if(swapped)
		    value16 = SWAP_SHORT(value16);
		printf("\t.short\t%u\t@ KIND_JUMP_TABLE16\n", value16);
		return(2);
	    }
	    memcpy(&value, sect, sizeof(value));
	    if(swapped)
		value = SWAP_INT(value);
	    printf("\t.long\t0x%08x\t@ %s\n", value,
		   dices[i].kind == DICE_KIND_DATA ? "KIND_DATA" :
		   "KIND_JUMP_TABLE32");
	    return(4);
	}
	return(0);
}

/* Switches to Thumb or ARM at a symbol that starts a function. */
static void
update_thumb(
uint32_t addr,
struct symbol *sorted_symbols,
uint32_t nsorted_symbols)
{
    uint32_t i;

	for(i = 0; i < nsorted_symbols; i++){
	    if(sorted_symbols[i].n_value == addr){
		in_thumb = sorted_symbols[i].is_thumb ? TRUE : FALSE;
		return;
	    }
	}
}

uint32_t
arm_disassemble(
char *sect,
uint32_t left,
uint32_t addr,
uint32_t sect_addr,
enum byte_sex object_byte_sex,
struct relocation_info *sorted_relocs,
uint32_t nsorted_relocs,
struct nlist *symbols,
uint32_t nsymbols,
struct symbol *sorted_symbols,
uint32_t nsorted_symbols,
char *strings,
uint32_t strings_size,
uint32_t *indirect_symbols,
uint32_t nindirect_symbols,
struct load_command *load_commands,
uint32_t ncmds,
uint32_t sizeofcmds,
cpu_subtype_t cpu_subtype,
enum bool verbose,
LLVMDisasmContextRef arm_dc,
LLVMDisasmContextRef thumb_dc,
char *object_addr,
uint64_t object_size,
struct data_in_code_entry *dices,
uint32_t ndices,
uint64_t seg_addr,
struct inst *inst,
struct inst *insts,
uint32_t ninsts)
{
    enum bool swapped;
    LLVMDisasmContextRef dc;
    uint32_t n, opcode;
    uint16_t opcode16;
    size_t size;
    char dst[4096];

	swapped = get_host_byte_sex() != object_byte_sex;

	n = print_dice(sect, left, addr, swapped, dices, ndices, seg_addr);
	if(n != 0)
	    return(n);

	if(verbose)
	    update_thumb(addr, sorted_symbols, nsorted_symbols);

	dc = in_thumb ? thumb_dc : arm_dc;
	size = 0;
	dst[4095] = '\0';
	if(dc != NULL)
	    size = llvm_disasm_instruction(dc, (uint8_t *)sect, left, addr,
					   dst, 4095);
	if(size == 0){
	    if(in_thumb || left < 4){
		if(left < 2){
		    printf("\t.byte\t0x%02x\n", (unsigned char)sect[0]);
		    return(1);
		}
		memcpy(&opcode16, sect, sizeof(opcode16));
		if(swapped)
		    opcode16 = SWAP_SHORT(opcode16);
		printf("\t.short\t0x%04x\n", opcode16);
		return(2);
	    }
	    memcpy(&opcode, sect, sizeof(opcode));
	    if(swapped)
		opcode = SWAP_INT(opcode);
	    printf("\t.long\t0x%08x\n", opcode);
	    return(4);
	}

	if(!Xflag && jflag && !no_show_raw_insn){
	    if(size == 4){
		memcpy(&opcode, sect, sizeof(opcode));
		if(swapped)
		    opcode = SWAP_INT(opcode);
		printf("\t%08x", opcode);
	    }
	    else{
		memcpy(&opcode16, sect, sizeof(opcode16));
		if(swapped)
		    opcode16 = SWAP_SHORT(opcode16);
		printf("\t%04x", opcode16);
	    }
	}
	printf("%s\n", dst);
	return((uint32_t)size);
}
