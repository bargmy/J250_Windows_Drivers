/* A Bison parser, made by GNU Bison 3.8.2.  */

/* Bison implementation for Yacc-like parsers in C

   Copyright (C) 1984, 1989-1990, 2000-2015, 2018-2021 Free Software Foundation,
   Inc.

   This program is free software: you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation, either version 3 of the License, or
   (at your option) any later version.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program.  If not, see <https://www.gnu.org/licenses/>.  */

/* As a special exception, you may create a larger work that contains
   part or all of the Bison parser skeleton and distribute that work
   under terms of your choice, so long as that work isn't itself a
   parser generator using the skeleton or a modified version thereof
   as a parser skeleton.  Alternatively, if you modify or redistribute
   the parser skeleton itself, you may (at your option) remove this
   special exception, which will cause the skeleton and the resulting
   Bison output files to be licensed under the GNU General Public
   License without this special exception.

   This special exception was added by the Free Software Foundation in
   version 2.2 of Bison.  */

/* C LALR(1) parser skeleton written by Richard Stallman, by
   simplifying the original so-called "semantic" parser.  */

/* DO NOT RELY ON FEATURES THAT ARE NOT DOCUMENTED in the manual,
   especially those whose name start with YY_ or yy_.  They are
   private implementation details that can be changed or removed.  */

/* All symbols defined below should begin with yy or YY, to avoid
   infringing on user name space.  This should be done even for local
   variables, as they might otherwise be expanded by user macros.
   There are some unavoidable exceptions within include files to
   define necessary library symbols; they are noted "INFRINGES ON
   USER NAME SPACE" below.  */

/* Identify Bison output, and Bison version.  */
#define YYBISON 30802

/* Bison version string.  */
#define YYBISON_VERSION "3.8.2"

/* Skeleton name.  */
#define YYSKELETON_NAME "yacc.c"

/* Pure parsers.  */
#define YYPURE 0

/* Push parsers.  */
#define YYPUSH 0

/* Pull parsers.  */
#define YYPULL 1


/* Substitute the variable and function names.  */
#define yyparse         ir3_yyparse
#define yylex           ir3_yylex
#define yyerror         ir3_yyerror
#define yydebug         ir3_yydebug
#define yynerrs         ir3_yynerrs
#define yylval          ir3_yylval
#define yychar          ir3_yychar

/* First part of user prologue.  */
#line 32 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"

#define YYDEBUG 0

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

#include "util/half_float.h"
#include "util/u_math.h"

#include "ir3/ir3.h"
#include "ir3/ir3_shader.h"
#include "ir3/instr-a3xx.h"

#include "ir3_parser.h"

#define swap(a, b) \
	do { __typeof(a) __tmp = (a); (a) = (b); (b) = __tmp; } while (0)

/* ir3 treats the abs/neg flags as separate flags for float vs integer,
 * but in the instruction encoding they are the same thing.  Tracking
 * them separately is only for the benefit of ir3 opt passes, and not
 * required here, so just use the float versions:
 */
#define IR3_REG_ABS     IR3_REG_FABS
#define IR3_REG_NEGATE  IR3_REG_FNEG

static struct ir3_kernel_info    *info;
static struct ir3_shader_variant *variant;
/* NOTE the assembler doesn't really use the ir3_block construction
 * like the compiler does.  Everything is treated as one large block.
 * Which might happen to contain flow control.  But since we don't
 * use any of the ir3 backend passes (sched, RA, etc) this doesn't
 * really matter.
 */
static struct ir3_block          *block;   /* current shader block */
static struct ir3_instruction    *instr;   /* current instruction */
static unsigned ip; /* current instruction pointer */
static struct hash_table *labels;

void *ir3_parser_dead_ctx;

static struct {
	unsigned flags;
	unsigned repeat;
	unsigned nop;
} iflags;

static struct {
	unsigned flags;
	unsigned wrmask;
} rflags;

static struct {
        uint32_t reg_address_hi;
        uint32_t reg_address_lo;
        uint32_t reg_tmp;

        uint32_t regs_to_dump[128];
        uint32_t regs_count;
} meta_print_data;

int ir3_yyget_lineno(void);

static void new_label(const char *name)
{
	ralloc_steal(labels, (void *) name);
	_mesa_hash_table_insert(labels, name, (void *)(uintptr_t)ip);
}

static struct ir3_instruction * new_instr(opc_t opc)
{
	instr = ir3_instr_create_at_end(block, opc, 4, 6);
	instr->flags = iflags.flags;
	instr->repeat = iflags.repeat;
	instr->nop = iflags.nop;
	instr->line = ir3_yyget_lineno();
	iflags.flags = iflags.repeat = iflags.nop = 0;
	ip++;
	return instr;
}

static void new_shader(void)
{
	variant->ir = ir3_create(variant->compiler, variant);
	block = ir3_block_create(variant->ir);
	list_addtail(&block->node, &variant->ir->block_list);
	ip = 0;
	labels = _mesa_hash_table_create(variant, _mesa_hash_string, _mesa_key_string_equal);
	ir3_parser_dead_ctx = ralloc_context(NULL);
}

static type_t parse_type(const char **type)
{
	if (!strncmp("f16", *type, 3)) {
		*type += 3;
		return TYPE_F16;
	} else if (!strncmp("f32", *type, 3)) {
		*type += 3;
		return TYPE_F32;
	} else if (!strncmp("u16", *type, 3)) {
		*type += 3;
		return TYPE_U16;
	} else if (!strncmp("u32", *type, 3)) {
		*type += 3;
		return TYPE_U32;
	} else if (!strncmp("s16", *type, 3)) {
		*type += 3;
		return TYPE_S16;
	} else if (!strncmp("s32", *type, 3)) {
		*type += 3;
		return TYPE_S32;
	} else if (!strncmp("u8", *type, 2)) {
		*type += 2;
		return TYPE_U8;
	} else if (!strncmp("u8_32", *type, 5)) {
		*type += 5;
		return TYPE_U8_32;
	} else if (!strncmp("u64", *type, 3)) {
		*type += 3;
		return TYPE_ATOMIC_U64;
	} else {
		assert(0);  /* shouldn't get here */
		return ~0;
	}
}

static struct ir3_instruction * parse_type_type(struct ir3_instruction *instr,
		const char *type_type)
{
	instr->cat1.src_type = parse_type(&type_type);
	instr->cat1.dst_type = parse_type(&type_type);
	return instr;
}

static struct ir3_register * new_src(int num, unsigned flags)
{
	struct ir3_register *reg;
	flags |= rflags.flags;
	if (num & 0x1)
		flags |= IR3_REG_HALF;
	reg = ir3_src_create(instr, num>>1, flags);
	reg->wrmask = MAX2(1, rflags.wrmask);
	rflags.flags = rflags.wrmask = 0;
	return reg;
}

static struct ir3_register * new_dst(int num, unsigned flags)
{
	struct ir3_register *reg;
	flags |= rflags.flags;
	if (num & 0x1)
		flags |= IR3_REG_HALF;
	reg = ir3_dst_create(instr, num>>1, flags);
	reg->wrmask = MAX2(1, rflags.wrmask);
	rflags.flags = rflags.wrmask = 0;
	return reg;
}

static struct ir3_register * dummy_dst(void)
{
	return new_dst(0, 0);
}

static void fixup_cat5_s2en(void)
{
	assert(opc_cat(instr->opc) == 5);
	if (!(instr->flags & IR3_INSTR_S2EN))
		return;
	/* For various reasons (ie. mainly to make the .s2en src easier to
	 * find, given that various different cat5 tex instructions can have
	 * different # of src registers), in ir3 the samp/tex src register
	 * is first, rather than last.  So we have to detect this case and
	 * fix things up.
	 */

	uint32_t s2en_off = instr->srcs_count - 1;
	if (instr->flags & IR3_INSTR_A1EN)
		s2en_off = instr->srcs_count - 2;

	struct ir3_register *s2en_src = instr->srcs[s2en_off];

	if (instr->flags & IR3_INSTR_B)
		assert(!(s2en_src->flags & IR3_REG_HALF));
	else
		assert(s2en_src->flags & IR3_REG_HALF);

	memmove(instr->srcs + 1, instr->srcs, s2en_off * sizeof(instr->srcs[0]));
	instr->srcs[0] = s2en_src;
}

static void add_const(unsigned reg, unsigned c0, unsigned c1, unsigned c2, unsigned c3)
{
	struct ir3_const_state *const_state = ir3_const_state_mut(variant);
	assert((reg & 0x7) == 0);
	int idx = reg >> (1 + 2); /* low bit is half vs full, next two bits are swiz */
	if (idx * 4 + 4 > const_state->immediates_size) {
		const_state->immediates = rerzalloc(const_state,
				const_state->immediates,
				__typeof__(const_state->immediates[0]),
				const_state->immediates_size,
				idx * 4 + 4);
		for (unsigned i = const_state->immediates_size; i < idx * 4; i++)
			const_state->immediates[i] = 0xd0d0d0d0;
		const_state->immediates_size = const_state->immediates_count = idx * 4 + 4;
	}
	const_state->immediates[idx * 4 + 0] = c0;
	const_state->immediates[idx * 4 + 1] = c1;
	const_state->immediates[idx * 4 + 2] = c2;
	const_state->immediates[idx * 4 + 3] = c3;
}

static void add_buf_init_val(uint32_t val)
{
	assert(info->num_bufs > 0);
	unsigned idx = info->num_bufs - 1;

	if (!info->buf_init_data[idx]) {
		unsigned sz = info->buf_sizes[idx] * 4;
		info->buf_init_data[idx] = malloc(sz);
		memset(info->buf_init_data[idx], 0, sz);
	}

	assert(info->buf_init_data_sizes[idx] < info->buf_sizes[idx]);
	info->buf_init_data[idx][info->buf_init_data_sizes[idx]++] = val;
}

static void add_sysval(unsigned reg, unsigned compmask, gl_system_value sysval)
{
	unsigned n = variant->inputs_count++;
	variant->inputs[n].regid = reg;
	variant->inputs[n].sysval = true;
	variant->inputs[n].slot = sysval;
	variant->inputs[n].compmask = compmask;
	variant->total_in++;
}

static bool resolve_labels(void)
{
	int instr_ip = 0;
	foreach_instr (instr, &block->instr_list) {
		if (opc_cat(instr->opc) == 0 && instr->cat0.target_label) {
			struct hash_entry *entry = _mesa_hash_table_search(labels, instr->cat0.target_label);
			if (!entry) {
				fprintf(stderr, "unknown label %s\n", instr->cat0.target_label);
				return false;
			}
			int target_ip = (uintptr_t)entry->data;
			instr->cat0.immed = target_ip - instr_ip;
		}
		instr_ip++;
	}
	return true;
}

#ifdef YYDEBUG
int yydebug;
#endif

extern int yylex(void);
void ir3_yyset_lineno(int _line_number);
void ir3_yyset_input(FILE *f);

int yyparse(void);

static void yyerror(const char *error)
{
	fprintf(stderr, "error at line %d: %s\n", ir3_yyget_lineno(), error);
}

struct ir3 * ir3_parse(struct ir3_shader_variant *v,
		struct ir3_kernel_info *k, FILE *f)
{
	ir3_yyset_lineno(1);
	ir3_yyset_input(f);
#ifdef YYDEBUG
	yydebug = 1;
#endif
	info = k;
	variant = v;
	if (yyparse() || !resolve_labels()) {
		ir3_destroy(variant->ir);
		variant->ir = NULL;
	}
	ralloc_free(labels);
	ralloc_free(ir3_parser_dead_ctx);
	return variant->ir;
}

#line 369 "src/freedreno/ir3/ir3_parser.c"

# ifndef YY_CAST
#  ifdef __cplusplus
#   define YY_CAST(Type, Val) static_cast<Type> (Val)
#   define YY_REINTERPRET_CAST(Type, Val) reinterpret_cast<Type> (Val)
#  else
#   define YY_CAST(Type, Val) ((Type) (Val))
#   define YY_REINTERPRET_CAST(Type, Val) ((Type) (Val))
#  endif
# endif
# ifndef YY_NULLPTR
#  if defined __cplusplus
#   if 201103L <= __cplusplus
#    define YY_NULLPTR nullptr
#   else
#    define YY_NULLPTR 0
#   endif
#  else
#   define YY_NULLPTR ((void*)0)
#  endif
# endif

#include "ir3_parser.h"
/* Symbol kind.  */
enum yysymbol_kind_t
{
  YYSYMBOL_YYEMPTY = -2,
  YYSYMBOL_YYEOF = 0,                      /* "end of file"  */
  YYSYMBOL_YYerror = 1,                    /* error  */
  YYSYMBOL_YYUNDEF = 2,                    /* "invalid token"  */
  YYSYMBOL_T_INT = 3,                      /* T_INT  */
  YYSYMBOL_T_HEX = 4,                      /* T_HEX  */
  YYSYMBOL_T_FLOAT = 5,                    /* T_FLOAT  */
  YYSYMBOL_T_IDENTIFIER = 6,               /* T_IDENTIFIER  */
  YYSYMBOL_T_REGISTER = 7,                 /* T_REGISTER  */
  YYSYMBOL_T_CONSTANT = 8,                 /* T_CONSTANT  */
  YYSYMBOL_T_A_LOCALSIZE = 9,              /* T_A_LOCALSIZE  */
  YYSYMBOL_T_A_CONST = 10,                 /* T_A_CONST  */
  YYSYMBOL_T_A_BUF = 11,                   /* T_A_BUF  */
  YYSYMBOL_T_A_INVOCATIONID = 12,          /* T_A_INVOCATIONID  */
  YYSYMBOL_T_A_WGID = 13,                  /* T_A_WGID  */
  YYSYMBOL_T_A_NUMWG = 14,                 /* T_A_NUMWG  */
  YYSYMBOL_T_A_BRANCHSTACK = 15,           /* T_A_BRANCHSTACK  */
  YYSYMBOL_T_A_IN = 16,                    /* T_A_IN  */
  YYSYMBOL_T_A_OUT = 17,                   /* T_A_OUT  */
  YYSYMBOL_T_A_TEX = 18,                   /* T_A_TEX  */
  YYSYMBOL_T_A_PVTMEM = 19,                /* T_A_PVTMEM  */
  YYSYMBOL_T_A_LOCALMEM = 20,              /* T_A_LOCALMEM  */
  YYSYMBOL_T_A_EARLYPREAMBLE = 21,         /* T_A_EARLYPREAMBLE  */
  YYSYMBOL_T_ABSNEG = 22,                  /* T_ABSNEG  */
  YYSYMBOL_T_NEG = 23,                     /* T_NEG  */
  YYSYMBOL_T_ABS = 24,                     /* T_ABS  */
  YYSYMBOL_T_R = 25,                       /* T_R  */
  YYSYMBOL_T_LAST = 26,                    /* T_LAST  */
  YYSYMBOL_T_HR = 27,                      /* T_HR  */
  YYSYMBOL_T_HC = 28,                      /* T_HC  */
  YYSYMBOL_T_EVEN = 29,                    /* T_EVEN  */
  YYSYMBOL_T_POS_INFINITY = 30,            /* T_POS_INFINITY  */
  YYSYMBOL_T_NEG_INFINITY = 31,            /* T_NEG_INFINITY  */
  YYSYMBOL_T_EI = 32,                      /* T_EI  */
  YYSYMBOL_T_WRMASK = 33,                  /* T_WRMASK  */
  YYSYMBOL_T_FLUT_0_0 = 34,                /* T_FLUT_0_0  */
  YYSYMBOL_T_FLUT_0_5 = 35,                /* T_FLUT_0_5  */
  YYSYMBOL_T_FLUT_1_0 = 36,                /* T_FLUT_1_0  */
  YYSYMBOL_T_FLUT_2_0 = 37,                /* T_FLUT_2_0  */
  YYSYMBOL_T_FLUT_E = 38,                  /* T_FLUT_E  */
  YYSYMBOL_T_FLUT_PI = 39,                 /* T_FLUT_PI  */
  YYSYMBOL_T_FLUT_INV_PI = 40,             /* T_FLUT_INV_PI  */
  YYSYMBOL_T_FLUT_INV_LOG2_E = 41,         /* T_FLUT_INV_LOG2_E  */
  YYSYMBOL_T_FLUT_LOG2_E = 42,             /* T_FLUT_LOG2_E  */
  YYSYMBOL_T_FLUT_INV_LOG2_10 = 43,        /* T_FLUT_INV_LOG2_10  */
  YYSYMBOL_T_FLUT_LOG2_10 = 44,            /* T_FLUT_LOG2_10  */
  YYSYMBOL_T_FLUT_4_0 = 45,                /* T_FLUT_4_0  */
  YYSYMBOL_T_SY = 46,                      /* T_SY  */
  YYSYMBOL_T_SS = 47,                      /* T_SS  */
  YYSYMBOL_T_JP = 48,                      /* T_JP  */
  YYSYMBOL_T_EQ_FLAG = 49,                 /* T_EQ_FLAG  */
  YYSYMBOL_T_SAT = 50,                     /* T_SAT  */
  YYSYMBOL_T_RPT = 51,                     /* T_RPT  */
  YYSYMBOL_T_UL = 52,                      /* T_UL  */
  YYSYMBOL_T_NOP = 53,                     /* T_NOP  */
  YYSYMBOL_T_OP_NOP = 54,                  /* T_OP_NOP  */
  YYSYMBOL_T_OP_BR = 55,                   /* T_OP_BR  */
  YYSYMBOL_T_OP_BRAO = 56,                 /* T_OP_BRAO  */
  YYSYMBOL_T_OP_BRAA = 57,                 /* T_OP_BRAA  */
  YYSYMBOL_T_OP_BRAC = 58,                 /* T_OP_BRAC  */
  YYSYMBOL_T_OP_BANY = 59,                 /* T_OP_BANY  */
  YYSYMBOL_T_OP_BALL = 60,                 /* T_OP_BALL  */
  YYSYMBOL_T_OP_BRAX = 61,                 /* T_OP_BRAX  */
  YYSYMBOL_T_OP_JUMP = 62,                 /* T_OP_JUMP  */
  YYSYMBOL_T_OP_CALL = 63,                 /* T_OP_CALL  */
  YYSYMBOL_T_OP_RET = 64,                  /* T_OP_RET  */
  YYSYMBOL_T_OP_KILL = 65,                 /* T_OP_KILL  */
  YYSYMBOL_T_OP_END = 66,                  /* T_OP_END  */
  YYSYMBOL_T_OP_EMIT = 67,                 /* T_OP_EMIT  */
  YYSYMBOL_T_OP_CUT = 68,                  /* T_OP_CUT  */
  YYSYMBOL_T_OP_CHMASK = 69,               /* T_OP_CHMASK  */
  YYSYMBOL_T_OP_CHSH = 70,                 /* T_OP_CHSH  */
  YYSYMBOL_T_OP_FLOW_REV = 71,             /* T_OP_FLOW_REV  */
  YYSYMBOL_T_OP_BKT = 72,                  /* T_OP_BKT  */
  YYSYMBOL_T_OP_STKS = 73,                 /* T_OP_STKS  */
  YYSYMBOL_T_OP_STKR = 74,                 /* T_OP_STKR  */
  YYSYMBOL_T_OP_XSET = 75,                 /* T_OP_XSET  */
  YYSYMBOL_T_OP_XCLR = 76,                 /* T_OP_XCLR  */
  YYSYMBOL_T_OP_GETLAST = 77,              /* T_OP_GETLAST  */
  YYSYMBOL_T_OP_GETONE = 78,               /* T_OP_GETONE  */
  YYSYMBOL_T_OP_DBG = 79,                  /* T_OP_DBG  */
  YYSYMBOL_T_OP_SHPS = 80,                 /* T_OP_SHPS  */
  YYSYMBOL_T_OP_SHPE = 81,                 /* T_OP_SHPE  */
  YYSYMBOL_T_OP_PREDT = 82,                /* T_OP_PREDT  */
  YYSYMBOL_T_OP_PREDF = 83,                /* T_OP_PREDF  */
  YYSYMBOL_T_OP_PREDE = 84,                /* T_OP_PREDE  */
  YYSYMBOL_T_OP_MOVMSK = 85,               /* T_OP_MOVMSK  */
  YYSYMBOL_T_OP_MOVA1 = 86,                /* T_OP_MOVA1  */
  YYSYMBOL_T_OP_MOVA = 87,                 /* T_OP_MOVA  */
  YYSYMBOL_T_OP_MOV = 88,                  /* T_OP_MOV  */
  YYSYMBOL_T_OP_COV = 89,                  /* T_OP_COV  */
  YYSYMBOL_T_OP_SWZ = 90,                  /* T_OP_SWZ  */
  YYSYMBOL_T_OP_GAT = 91,                  /* T_OP_GAT  */
  YYSYMBOL_T_OP_SCT = 92,                  /* T_OP_SCT  */
  YYSYMBOL_T_OP_ADD_F = 93,                /* T_OP_ADD_F  */
  YYSYMBOL_T_OP_MIN_F = 94,                /* T_OP_MIN_F  */
  YYSYMBOL_T_OP_MAX_F = 95,                /* T_OP_MAX_F  */
  YYSYMBOL_T_OP_MUL_F = 96,                /* T_OP_MUL_F  */
  YYSYMBOL_T_OP_SIGN_F = 97,               /* T_OP_SIGN_F  */
  YYSYMBOL_T_OP_CMPS_F = 98,               /* T_OP_CMPS_F  */
  YYSYMBOL_T_OP_ABSNEG_F = 99,             /* T_OP_ABSNEG_F  */
  YYSYMBOL_T_OP_CMPV_F = 100,              /* T_OP_CMPV_F  */
  YYSYMBOL_T_OP_FLOOR_F = 101,             /* T_OP_FLOOR_F  */
  YYSYMBOL_T_OP_CEIL_F = 102,              /* T_OP_CEIL_F  */
  YYSYMBOL_T_OP_RNDNE_F = 103,             /* T_OP_RNDNE_F  */
  YYSYMBOL_T_OP_RNDAZ_F = 104,             /* T_OP_RNDAZ_F  */
  YYSYMBOL_T_OP_TRUNC_F = 105,             /* T_OP_TRUNC_F  */
  YYSYMBOL_T_OP_ADD_U = 106,               /* T_OP_ADD_U  */
  YYSYMBOL_T_OP_ADD_S = 107,               /* T_OP_ADD_S  */
  YYSYMBOL_T_OP_SUB_U = 108,               /* T_OP_SUB_U  */
  YYSYMBOL_T_OP_SUB_S = 109,               /* T_OP_SUB_S  */
  YYSYMBOL_T_OP_CMPS_U = 110,              /* T_OP_CMPS_U  */
  YYSYMBOL_T_OP_CMPS_S = 111,              /* T_OP_CMPS_S  */
  YYSYMBOL_T_OP_MIN_U = 112,               /* T_OP_MIN_U  */
  YYSYMBOL_T_OP_MIN_S = 113,               /* T_OP_MIN_S  */
  YYSYMBOL_T_OP_MAX_U = 114,               /* T_OP_MAX_U  */
  YYSYMBOL_T_OP_MAX_S = 115,               /* T_OP_MAX_S  */
  YYSYMBOL_T_OP_ABSNEG_S = 116,            /* T_OP_ABSNEG_S  */
  YYSYMBOL_T_OP_AND_B = 117,               /* T_OP_AND_B  */
  YYSYMBOL_T_OP_OR_B = 118,                /* T_OP_OR_B  */
  YYSYMBOL_T_OP_NOT_B = 119,               /* T_OP_NOT_B  */
  YYSYMBOL_T_OP_XOR_B = 120,               /* T_OP_XOR_B  */
  YYSYMBOL_T_OP_CMPV_U = 121,              /* T_OP_CMPV_U  */
  YYSYMBOL_T_OP_CMPV_S = 122,              /* T_OP_CMPV_S  */
  YYSYMBOL_T_OP_MUL_U24 = 123,             /* T_OP_MUL_U24  */
  YYSYMBOL_T_OP_MUL_S24 = 124,             /* T_OP_MUL_S24  */
  YYSYMBOL_T_OP_MULL_U = 125,              /* T_OP_MULL_U  */
  YYSYMBOL_T_OP_BFREV_B = 126,             /* T_OP_BFREV_B  */
  YYSYMBOL_T_OP_CLZ_S = 127,               /* T_OP_CLZ_S  */
  YYSYMBOL_T_OP_CLZ_B = 128,               /* T_OP_CLZ_B  */
  YYSYMBOL_T_OP_SHL_B = 129,               /* T_OP_SHL_B  */
  YYSYMBOL_T_OP_SHR_B = 130,               /* T_OP_SHR_B  */
  YYSYMBOL_T_OP_ASHR_B = 131,              /* T_OP_ASHR_B  */
  YYSYMBOL_T_OP_BARY_F = 132,              /* T_OP_BARY_F  */
  YYSYMBOL_T_OP_FLAT_B = 133,              /* T_OP_FLAT_B  */
  YYSYMBOL_T_OP_MGEN_B = 134,              /* T_OP_MGEN_B  */
  YYSYMBOL_T_OP_GETBIT_B = 135,            /* T_OP_GETBIT_B  */
  YYSYMBOL_T_OP_SETRM = 136,               /* T_OP_SETRM  */
  YYSYMBOL_T_OP_CBITS_B = 137,             /* T_OP_CBITS_B  */
  YYSYMBOL_T_OP_SHB = 138,                 /* T_OP_SHB  */
  YYSYMBOL_T_OP_MSAD = 139,                /* T_OP_MSAD  */
  YYSYMBOL_T_OP_MAD_U16 = 140,             /* T_OP_MAD_U16  */
  YYSYMBOL_T_OP_MADSH_U16 = 141,           /* T_OP_MADSH_U16  */
  YYSYMBOL_T_OP_MAD_S16 = 142,             /* T_OP_MAD_S16  */
  YYSYMBOL_T_OP_MADSH_M16 = 143,           /* T_OP_MADSH_M16  */
  YYSYMBOL_T_OP_MAD_U24 = 144,             /* T_OP_MAD_U24  */
  YYSYMBOL_T_OP_MAD_S24 = 145,             /* T_OP_MAD_S24  */
  YYSYMBOL_T_OP_MAD_F16 = 146,             /* T_OP_MAD_F16  */
  YYSYMBOL_T_OP_MAD_F32 = 147,             /* T_OP_MAD_F32  */
  YYSYMBOL_T_OP_SEL_B16 = 148,             /* T_OP_SEL_B16  */
  YYSYMBOL_T_OP_SEL_B32 = 149,             /* T_OP_SEL_B32  */
  YYSYMBOL_T_OP_SEL_S16 = 150,             /* T_OP_SEL_S16  */
  YYSYMBOL_T_OP_SEL_S32 = 151,             /* T_OP_SEL_S32  */
  YYSYMBOL_T_OP_SEL_F16 = 152,             /* T_OP_SEL_F16  */
  YYSYMBOL_T_OP_SEL_F32 = 153,             /* T_OP_SEL_F32  */
  YYSYMBOL_T_OP_SAD_S16 = 154,             /* T_OP_SAD_S16  */
  YYSYMBOL_T_OP_SAD_S32 = 155,             /* T_OP_SAD_S32  */
  YYSYMBOL_T_OP_SHRM = 156,                /* T_OP_SHRM  */
  YYSYMBOL_T_OP_SHLM = 157,                /* T_OP_SHLM  */
  YYSYMBOL_T_OP_SHRG = 158,                /* T_OP_SHRG  */
  YYSYMBOL_T_OP_SHLG = 159,                /* T_OP_SHLG  */
  YYSYMBOL_T_OP_ANDG = 160,                /* T_OP_ANDG  */
  YYSYMBOL_T_OP_DP2ACC = 161,              /* T_OP_DP2ACC  */
  YYSYMBOL_T_OP_DP4ACC = 162,              /* T_OP_DP4ACC  */
  YYSYMBOL_T_OP_WMM = 163,                 /* T_OP_WMM  */
  YYSYMBOL_T_OP_WMM_ACCU = 164,            /* T_OP_WMM_ACCU  */
  YYSYMBOL_T_OP_RCP = 165,                 /* T_OP_RCP  */
  YYSYMBOL_T_OP_RSQ = 166,                 /* T_OP_RSQ  */
  YYSYMBOL_T_OP_LOG2 = 167,                /* T_OP_LOG2  */
  YYSYMBOL_T_OP_EXP2 = 168,                /* T_OP_EXP2  */
  YYSYMBOL_T_OP_SIN = 169,                 /* T_OP_SIN  */
  YYSYMBOL_T_OP_COS = 170,                 /* T_OP_COS  */
  YYSYMBOL_T_OP_SQRT = 171,                /* T_OP_SQRT  */
  YYSYMBOL_T_OP_HRSQ = 172,                /* T_OP_HRSQ  */
  YYSYMBOL_T_OP_HLOG2 = 173,               /* T_OP_HLOG2  */
  YYSYMBOL_T_OP_HEXP2 = 174,               /* T_OP_HEXP2  */
  YYSYMBOL_T_OP_ISAM = 175,                /* T_OP_ISAM  */
  YYSYMBOL_T_OP_ISAML = 176,               /* T_OP_ISAML  */
  YYSYMBOL_T_OP_ISAMM = 177,               /* T_OP_ISAMM  */
  YYSYMBOL_T_OP_SAM = 178,                 /* T_OP_SAM  */
  YYSYMBOL_T_OP_SAMB = 179,                /* T_OP_SAMB  */
  YYSYMBOL_T_OP_SAML = 180,                /* T_OP_SAML  */
  YYSYMBOL_T_OP_SAMGQ = 181,               /* T_OP_SAMGQ  */
  YYSYMBOL_T_OP_GETLOD = 182,              /* T_OP_GETLOD  */
  YYSYMBOL_T_OP_CONV = 183,                /* T_OP_CONV  */
  YYSYMBOL_T_OP_CONVM = 184,               /* T_OP_CONVM  */
  YYSYMBOL_T_OP_GETSIZE = 185,             /* T_OP_GETSIZE  */
  YYSYMBOL_T_OP_GETBUF = 186,              /* T_OP_GETBUF  */
  YYSYMBOL_T_OP_GETPOS = 187,              /* T_OP_GETPOS  */
  YYSYMBOL_T_OP_GETINFO = 188,             /* T_OP_GETINFO  */
  YYSYMBOL_T_OP_DSX = 189,                 /* T_OP_DSX  */
  YYSYMBOL_T_OP_DSY = 190,                 /* T_OP_DSY  */
  YYSYMBOL_T_OP_GATHER4R = 191,            /* T_OP_GATHER4R  */
  YYSYMBOL_T_OP_GATHER4G = 192,            /* T_OP_GATHER4G  */
  YYSYMBOL_T_OP_GATHER4B = 193,            /* T_OP_GATHER4B  */
  YYSYMBOL_T_OP_GATHER4A = 194,            /* T_OP_GATHER4A  */
  YYSYMBOL_T_OP_SAMGP0 = 195,              /* T_OP_SAMGP0  */
  YYSYMBOL_T_OP_SAMGP1 = 196,              /* T_OP_SAMGP1  */
  YYSYMBOL_T_OP_SAMGP2 = 197,              /* T_OP_SAMGP2  */
  YYSYMBOL_T_OP_SAMGP3 = 198,              /* T_OP_SAMGP3  */
  YYSYMBOL_T_OP_DSXPP_1 = 199,             /* T_OP_DSXPP_1  */
  YYSYMBOL_T_OP_DSYPP_1 = 200,             /* T_OP_DSYPP_1  */
  YYSYMBOL_T_OP_RGETPOS = 201,             /* T_OP_RGETPOS  */
  YYSYMBOL_T_OP_RGETINFO = 202,            /* T_OP_RGETINFO  */
  YYSYMBOL_T_OP_BRCST_A = 203,             /* T_OP_BRCST_A  */
  YYSYMBOL_T_OP_QSHUFFLE_BRCST = 204,      /* T_OP_QSHUFFLE_BRCST  */
  YYSYMBOL_T_OP_QSHUFFLE_H = 205,          /* T_OP_QSHUFFLE_H  */
  YYSYMBOL_T_OP_QSHUFFLE_V = 206,          /* T_OP_QSHUFFLE_V  */
  YYSYMBOL_T_OP_QSHUFFLE_DIAG = 207,       /* T_OP_QSHUFFLE_DIAG  */
  YYSYMBOL_T_OP_TCINV = 208,               /* T_OP_TCINV  */
  YYSYMBOL_T_OP_LDG = 209,                 /* T_OP_LDG  */
  YYSYMBOL_T_OP_LDG_A = 210,               /* T_OP_LDG_A  */
  YYSYMBOL_T_OP_LDG_K = 211,               /* T_OP_LDG_K  */
  YYSYMBOL_T_OP_LDL = 212,                 /* T_OP_LDL  */
  YYSYMBOL_T_OP_LDP = 213,                 /* T_OP_LDP  */
  YYSYMBOL_T_OP_STG = 214,                 /* T_OP_STG  */
  YYSYMBOL_T_OP_STG_A = 215,               /* T_OP_STG_A  */
  YYSYMBOL_T_OP_STL = 216,                 /* T_OP_STL  */
  YYSYMBOL_T_OP_STP = 217,                 /* T_OP_STP  */
  YYSYMBOL_T_OP_LDIB = 218,                /* T_OP_LDIB  */
  YYSYMBOL_T_OP_G2L = 219,                 /* T_OP_G2L  */
  YYSYMBOL_T_OP_L2G = 220,                 /* T_OP_L2G  */
  YYSYMBOL_T_OP_PREFETCH = 221,            /* T_OP_PREFETCH  */
  YYSYMBOL_T_OP_LDLW = 222,                /* T_OP_LDLW  */
  YYSYMBOL_T_OP_STLW = 223,                /* T_OP_STLW  */
  YYSYMBOL_T_OP_RESFMT = 224,              /* T_OP_RESFMT  */
  YYSYMBOL_T_OP_RESINFO = 225,             /* T_OP_RESINFO  */
  YYSYMBOL_T_OP_ATOMIC_ADD = 226,          /* T_OP_ATOMIC_ADD  */
  YYSYMBOL_T_OP_ATOMIC_SUB = 227,          /* T_OP_ATOMIC_SUB  */
  YYSYMBOL_T_OP_ATOMIC_XCHG = 228,         /* T_OP_ATOMIC_XCHG  */
  YYSYMBOL_T_OP_ATOMIC_INC = 229,          /* T_OP_ATOMIC_INC  */
  YYSYMBOL_T_OP_ATOMIC_DEC = 230,          /* T_OP_ATOMIC_DEC  */
  YYSYMBOL_T_OP_ATOMIC_CMPXCHG = 231,      /* T_OP_ATOMIC_CMPXCHG  */
  YYSYMBOL_T_OP_ATOMIC_MIN = 232,          /* T_OP_ATOMIC_MIN  */
  YYSYMBOL_T_OP_ATOMIC_MAX = 233,          /* T_OP_ATOMIC_MAX  */
  YYSYMBOL_T_OP_ATOMIC_AND = 234,          /* T_OP_ATOMIC_AND  */
  YYSYMBOL_T_OP_ATOMIC_OR = 235,           /* T_OP_ATOMIC_OR  */
  YYSYMBOL_T_OP_ATOMIC_XOR = 236,          /* T_OP_ATOMIC_XOR  */
  YYSYMBOL_T_OP_RESINFO_B = 237,           /* T_OP_RESINFO_B  */
  YYSYMBOL_T_OP_LDIB_B = 238,              /* T_OP_LDIB_B  */
  YYSYMBOL_T_OP_STIB_B = 239,              /* T_OP_STIB_B  */
  YYSYMBOL_T_OP_ATOMIC_B_ADD = 240,        /* T_OP_ATOMIC_B_ADD  */
  YYSYMBOL_T_OP_ATOMIC_B_SUB = 241,        /* T_OP_ATOMIC_B_SUB  */
  YYSYMBOL_T_OP_ATOMIC_B_XCHG = 242,       /* T_OP_ATOMIC_B_XCHG  */
  YYSYMBOL_T_OP_ATOMIC_B_INC = 243,        /* T_OP_ATOMIC_B_INC  */
  YYSYMBOL_T_OP_ATOMIC_B_DEC = 244,        /* T_OP_ATOMIC_B_DEC  */
  YYSYMBOL_T_OP_ATOMIC_B_CMPXCHG = 245,    /* T_OP_ATOMIC_B_CMPXCHG  */
  YYSYMBOL_T_OP_ATOMIC_B_MIN = 246,        /* T_OP_ATOMIC_B_MIN  */
  YYSYMBOL_T_OP_ATOMIC_B_MAX = 247,        /* T_OP_ATOMIC_B_MAX  */
  YYSYMBOL_T_OP_ATOMIC_B_AND = 248,        /* T_OP_ATOMIC_B_AND  */
  YYSYMBOL_T_OP_ATOMIC_B_OR = 249,         /* T_OP_ATOMIC_B_OR  */
  YYSYMBOL_T_OP_ATOMIC_B_XOR = 250,        /* T_OP_ATOMIC_B_XOR  */
  YYSYMBOL_T_OP_ATOMIC_S_ADD = 251,        /* T_OP_ATOMIC_S_ADD  */
  YYSYMBOL_T_OP_ATOMIC_S_SUB = 252,        /* T_OP_ATOMIC_S_SUB  */
  YYSYMBOL_T_OP_ATOMIC_S_XCHG = 253,       /* T_OP_ATOMIC_S_XCHG  */
  YYSYMBOL_T_OP_ATOMIC_S_INC = 254,        /* T_OP_ATOMIC_S_INC  */
  YYSYMBOL_T_OP_ATOMIC_S_DEC = 255,        /* T_OP_ATOMIC_S_DEC  */
  YYSYMBOL_T_OP_ATOMIC_S_CMPXCHG = 256,    /* T_OP_ATOMIC_S_CMPXCHG  */
  YYSYMBOL_T_OP_ATOMIC_S_MIN = 257,        /* T_OP_ATOMIC_S_MIN  */
  YYSYMBOL_T_OP_ATOMIC_S_MAX = 258,        /* T_OP_ATOMIC_S_MAX  */
  YYSYMBOL_T_OP_ATOMIC_S_AND = 259,        /* T_OP_ATOMIC_S_AND  */
  YYSYMBOL_T_OP_ATOMIC_S_OR = 260,         /* T_OP_ATOMIC_S_OR  */
  YYSYMBOL_T_OP_ATOMIC_S_XOR = 261,        /* T_OP_ATOMIC_S_XOR  */
  YYSYMBOL_T_OP_ATOMIC_G_ADD = 262,        /* T_OP_ATOMIC_G_ADD  */
  YYSYMBOL_T_OP_ATOMIC_G_SUB = 263,        /* T_OP_ATOMIC_G_SUB  */
  YYSYMBOL_T_OP_ATOMIC_G_XCHG = 264,       /* T_OP_ATOMIC_G_XCHG  */
  YYSYMBOL_T_OP_ATOMIC_G_INC = 265,        /* T_OP_ATOMIC_G_INC  */
  YYSYMBOL_T_OP_ATOMIC_G_DEC = 266,        /* T_OP_ATOMIC_G_DEC  */
  YYSYMBOL_T_OP_ATOMIC_G_CMPXCHG = 267,    /* T_OP_ATOMIC_G_CMPXCHG  */
  YYSYMBOL_T_OP_ATOMIC_G_MIN = 268,        /* T_OP_ATOMIC_G_MIN  */
  YYSYMBOL_T_OP_ATOMIC_G_MAX = 269,        /* T_OP_ATOMIC_G_MAX  */
  YYSYMBOL_T_OP_ATOMIC_G_AND = 270,        /* T_OP_ATOMIC_G_AND  */
  YYSYMBOL_T_OP_ATOMIC_G_OR = 271,         /* T_OP_ATOMIC_G_OR  */
  YYSYMBOL_T_OP_ATOMIC_G_XOR = 272,        /* T_OP_ATOMIC_G_XOR  */
  YYSYMBOL_T_OP_LDGB = 273,                /* T_OP_LDGB  */
  YYSYMBOL_T_OP_STGB = 274,                /* T_OP_STGB  */
  YYSYMBOL_T_OP_STIB = 275,                /* T_OP_STIB  */
  YYSYMBOL_T_OP_LDC = 276,                 /* T_OP_LDC  */
  YYSYMBOL_T_OP_LDLV = 277,                /* T_OP_LDLV  */
  YYSYMBOL_T_OP_GETSPID = 278,             /* T_OP_GETSPID  */
  YYSYMBOL_T_OP_GETWID = 279,              /* T_OP_GETWID  */
  YYSYMBOL_T_OP_GETFIBERID = 280,          /* T_OP_GETFIBERID  */
  YYSYMBOL_T_OP_STC = 281,                 /* T_OP_STC  */
  YYSYMBOL_T_OP_STSC = 282,                /* T_OP_STSC  */
  YYSYMBOL_T_OP_SHFL = 283,                /* T_OP_SHFL  */
  YYSYMBOL_T_OP_BAR = 284,                 /* T_OP_BAR  */
  YYSYMBOL_T_OP_FENCE = 285,               /* T_OP_FENCE  */
  YYSYMBOL_T_OP_SLEEP = 286,               /* T_OP_SLEEP  */
  YYSYMBOL_T_OP_ICINV = 287,               /* T_OP_ICINV  */
  YYSYMBOL_T_OP_DCCLN = 288,               /* T_OP_DCCLN  */
  YYSYMBOL_T_OP_DCINV = 289,               /* T_OP_DCINV  */
  YYSYMBOL_T_OP_DCFLU = 290,               /* T_OP_DCFLU  */
  YYSYMBOL_T_OP_CCINV = 291,               /* T_OP_CCINV  */
  YYSYMBOL_T_OP_LOCK = 292,                /* T_OP_LOCK  */
  YYSYMBOL_T_OP_UNLOCK = 293,              /* T_OP_UNLOCK  */
  YYSYMBOL_T_OP_ALIAS = 294,               /* T_OP_ALIAS  */
  YYSYMBOL_T_RAW = 295,                    /* T_RAW  */
  YYSYMBOL_T_OP_PRINT = 296,               /* T_OP_PRINT  */
  YYSYMBOL_T_TYPE_F16 = 297,               /* T_TYPE_F16  */
  YYSYMBOL_T_TYPE_F32 = 298,               /* T_TYPE_F32  */
  YYSYMBOL_T_TYPE_U16 = 299,               /* T_TYPE_U16  */
  YYSYMBOL_T_TYPE_U32 = 300,               /* T_TYPE_U32  */
  YYSYMBOL_T_TYPE_S16 = 301,               /* T_TYPE_S16  */
  YYSYMBOL_T_TYPE_S32 = 302,               /* T_TYPE_S32  */
  YYSYMBOL_T_TYPE_U8 = 303,                /* T_TYPE_U8  */
  YYSYMBOL_T_TYPE_U8_32 = 304,             /* T_TYPE_U8_32  */
  YYSYMBOL_T_TYPE_U64 = 305,               /* T_TYPE_U64  */
  YYSYMBOL_T_UNTYPED = 306,                /* T_UNTYPED  */
  YYSYMBOL_T_TYPED = 307,                  /* T_TYPED  */
  YYSYMBOL_T_MIXED = 308,                  /* T_MIXED  */
  YYSYMBOL_T_UNSIGNED = 309,               /* T_UNSIGNED  */
  YYSYMBOL_T_LOW = 310,                    /* T_LOW  */
  YYSYMBOL_T_HIGH = 311,                   /* T_HIGH  */
  YYSYMBOL_T_1D = 312,                     /* T_1D  */
  YYSYMBOL_T_2D = 313,                     /* T_2D  */
  YYSYMBOL_T_3D = 314,                     /* T_3D  */
  YYSYMBOL_T_4D = 315,                     /* T_4D  */
  YYSYMBOL_T_LT = 316,                     /* T_LT  */
  YYSYMBOL_T_LE = 317,                     /* T_LE  */
  YYSYMBOL_T_GT = 318,                     /* T_GT  */
  YYSYMBOL_T_GE = 319,                     /* T_GE  */
  YYSYMBOL_T_EQ = 320,                     /* T_EQ  */
  YYSYMBOL_T_NE = 321,                     /* T_NE  */
  YYSYMBOL_T_S2EN = 322,                   /* T_S2EN  */
  YYSYMBOL_T_SAMP = 323,                   /* T_SAMP  */
  YYSYMBOL_T_TEX = 324,                    /* T_TEX  */
  YYSYMBOL_T_BASE = 325,                   /* T_BASE  */
  YYSYMBOL_T_OFFSET = 326,                 /* T_OFFSET  */
  YYSYMBOL_T_UNIFORM = 327,                /* T_UNIFORM  */
  YYSYMBOL_T_NONUNIFORM = 328,             /* T_NONUNIFORM  */
  YYSYMBOL_T_IMM = 329,                    /* T_IMM  */
  YYSYMBOL_T_NAN = 330,                    /* T_NAN  */
  YYSYMBOL_T_INF = 331,                    /* T_INF  */
  YYSYMBOL_T_A0 = 332,                     /* T_A0  */
  YYSYMBOL_T_A1 = 333,                     /* T_A1  */
  YYSYMBOL_T_P0 = 334,                     /* T_P0  */
  YYSYMBOL_T_W = 335,                      /* T_W  */
  YYSYMBOL_T_CAT1_TYPE_TYPE = 336,         /* T_CAT1_TYPE_TYPE  */
  YYSYMBOL_T_INSTR_TYPE = 337,             /* T_INSTR_TYPE  */
  YYSYMBOL_T_MOD_TEX = 338,                /* T_MOD_TEX  */
  YYSYMBOL_T_MOD_MEM = 339,                /* T_MOD_MEM  */
  YYSYMBOL_T_MOD_RT = 340,                 /* T_MOD_RT  */
  YYSYMBOL_T_MOD_XOR = 341,                /* T_MOD_XOR  */
  YYSYMBOL_T_MOD_UP = 342,                 /* T_MOD_UP  */
  YYSYMBOL_T_MOD_DOWN = 343,               /* T_MOD_DOWN  */
  YYSYMBOL_T_MOD_RUP = 344,                /* T_MOD_RUP  */
  YYSYMBOL_T_MOD_RDOWN = 345,              /* T_MOD_RDOWN  */
  YYSYMBOL_346_ = 346,                     /* '-'  */
  YYSYMBOL_347_ = 347,                     /* ','  */
  YYSYMBOL_348_ = 348,                     /* '('  */
  YYSYMBOL_349_ = 349,                     /* ')'  */
  YYSYMBOL_350_ = 350,                     /* '='  */
  YYSYMBOL_351_ = 351,                     /* ':'  */
  YYSYMBOL_352_ = 352,                     /* '!'  */
  YYSYMBOL_353_ = 353,                     /* '#'  */
  YYSYMBOL_354_ = 354,                     /* '.'  */
  YYSYMBOL_355_a_ = 355,                   /* 'a'  */
  YYSYMBOL_356_o_ = 356,                   /* 'o'  */
  YYSYMBOL_357_p_ = 357,                   /* 'p'  */
  YYSYMBOL_358_s_ = 358,                   /* 's'  */
  YYSYMBOL_359_v_ = 359,                   /* 'v'  */
  YYSYMBOL_360_ = 360,                     /* '+'  */
  YYSYMBOL_361_ = 361,                     /* '<'  */
  YYSYMBOL_362_g_ = 362,                   /* 'g'  */
  YYSYMBOL_363_ = 363,                     /* '['  */
  YYSYMBOL_364_ = 364,                     /* ']'  */
  YYSYMBOL_365_c_ = 365,                   /* 'c'  */
  YYSYMBOL_366_l_ = 366,                   /* 'l'  */
  YYSYMBOL_367_u_ = 367,                   /* 'u'  */
  YYSYMBOL_368_k_ = 368,                   /* 'k'  */
  YYSYMBOL_369_w_ = 369,                   /* 'w'  */
  YYSYMBOL_370_r_ = 370,                   /* 'r'  */
  YYSYMBOL_371_ = 371,                     /* '>'  */
  YYSYMBOL_372_h_ = 372,                   /* 'h'  */
  YYSYMBOL_YYACCEPT = 373,                 /* $accept  */
  YYSYMBOL_shader = 374,                   /* shader  */
  YYSYMBOL_375_1 = 375,                    /* $@1  */
  YYSYMBOL_headers = 376,                  /* headers  */
  YYSYMBOL_header = 377,                   /* header  */
  YYSYMBOL_const_val = 378,                /* const_val  */
  YYSYMBOL_localsize_header = 379,         /* localsize_header  */
  YYSYMBOL_const_header = 380,             /* const_header  */
  YYSYMBOL_buf_header_init_val = 381,      /* buf_header_init_val  */
  YYSYMBOL_buf_header_init_vals = 382,     /* buf_header_init_vals  */
  YYSYMBOL_buf_header_addr_reg = 383,      /* buf_header_addr_reg  */
  YYSYMBOL_buf_header = 384,               /* buf_header  */
  YYSYMBOL_385_2 = 385,                    /* $@2  */
  YYSYMBOL_invocationid_header = 386,      /* invocationid_header  */
  YYSYMBOL_wgid_header = 387,              /* wgid_header  */
  YYSYMBOL_numwg_header = 388,             /* numwg_header  */
  YYSYMBOL_branchstack_header = 389,       /* branchstack_header  */
  YYSYMBOL_pvtmem_header = 390,            /* pvtmem_header  */
  YYSYMBOL_localmem_header = 391,          /* localmem_header  */
  YYSYMBOL_earlypreamble_header = 392,     /* earlypreamble_header  */
  YYSYMBOL_in_header = 393,                /* in_header  */
  YYSYMBOL_out_header = 394,               /* out_header  */
  YYSYMBOL_tex_header = 395,               /* tex_header  */
  YYSYMBOL_iflag = 396,                    /* iflag  */
  YYSYMBOL_iflags = 397,                   /* iflags  */
  YYSYMBOL_instrs = 398,                   /* instrs  */
  YYSYMBOL_instr = 399,                    /* instr  */
  YYSYMBOL_label = 400,                    /* label  */
  YYSYMBOL_cat0_src1 = 401,                /* cat0_src1  */
  YYSYMBOL_cat0_src2 = 402,                /* cat0_src2  */
  YYSYMBOL_cat0_immed = 403,               /* cat0_immed  */
  YYSYMBOL_cat0_instr = 404,               /* cat0_instr  */
  YYSYMBOL_405_3 = 405,                    /* $@3  */
  YYSYMBOL_406_4 = 406,                    /* $@4  */
  YYSYMBOL_407_5 = 407,                    /* $@5  */
  YYSYMBOL_408_6 = 408,                    /* $@6  */
  YYSYMBOL_409_7 = 409,                    /* $@7  */
  YYSYMBOL_410_8 = 410,                    /* $@8  */
  YYSYMBOL_411_9 = 411,                    /* $@9  */
  YYSYMBOL_412_10 = 412,                   /* $@10  */
  YYSYMBOL_413_11 = 413,                   /* $@11  */
  YYSYMBOL_414_12 = 414,                   /* $@12  */
  YYSYMBOL_415_13 = 415,                   /* $@13  */
  YYSYMBOL_416_14 = 416,                   /* $@14  */
  YYSYMBOL_417_15 = 417,                   /* $@15  */
  YYSYMBOL_418_16 = 418,                   /* $@16  */
  YYSYMBOL_cat1_opc = 419,                 /* cat1_opc  */
  YYSYMBOL_cat1_src = 420,                 /* cat1_src  */
  YYSYMBOL_cat1_movmsk = 421,              /* cat1_movmsk  */
  YYSYMBOL_422_17 = 422,                   /* $@17  */
  YYSYMBOL_mova_src = 423,                 /* mova_src  */
  YYSYMBOL_cat1_mova1 = 424,               /* cat1_mova1  */
  YYSYMBOL_425_18 = 425,                   /* $@18  */
  YYSYMBOL_cat1_mova = 426,                /* cat1_mova  */
  YYSYMBOL_427_19 = 427,                   /* $@19  */
  YYSYMBOL_cat1_swz = 428,                 /* cat1_swz  */
  YYSYMBOL_429_20 = 429,                   /* $@20  */
  YYSYMBOL_cat1_gat = 430,                 /* cat1_gat  */
  YYSYMBOL_431_21 = 431,                   /* $@21  */
  YYSYMBOL_cat1_sct = 432,                 /* cat1_sct  */
  YYSYMBOL_433_22 = 433,                   /* $@22  */
  YYSYMBOL_cat1_instr = 434,               /* cat1_instr  */
  YYSYMBOL_cat2_opc_1src = 435,            /* cat2_opc_1src  */
  YYSYMBOL_cat2_opc_2src_cnd = 436,        /* cat2_opc_2src_cnd  */
  YYSYMBOL_cat2_opc_2src = 437,            /* cat2_opc_2src  */
  YYSYMBOL_cond = 438,                     /* cond  */
  YYSYMBOL_cat2_instr = 439,               /* cat2_instr  */
  YYSYMBOL_cat3_dp_signedness = 440,       /* cat3_dp_signedness  */
  YYSYMBOL_cat3_dp_pack = 441,             /* cat3_dp_pack  */
  YYSYMBOL_cat3_opc = 442,                 /* cat3_opc  */
  YYSYMBOL_cat3_imm_reg_opc = 443,         /* cat3_imm_reg_opc  */
  YYSYMBOL_cat3_wmm = 444,                 /* cat3_wmm  */
  YYSYMBOL_cat3_dp = 445,                  /* cat3_dp  */
  YYSYMBOL_cat3_instr = 446,               /* cat3_instr  */
  YYSYMBOL_cat4_opc = 447,                 /* cat4_opc  */
  YYSYMBOL_cat4_instr = 448,               /* cat4_instr  */
  YYSYMBOL_cat5_opc_dsxypp = 449,          /* cat5_opc_dsxypp  */
  YYSYMBOL_cat5_opc_isam = 450,            /* cat5_opc_isam  */
  YYSYMBOL_cat5_opc = 451,                 /* cat5_opc  */
  YYSYMBOL_cat5_flag = 452,                /* cat5_flag  */
  YYSYMBOL_cat5_flags = 453,               /* cat5_flags  */
  YYSYMBOL_cat5_samp = 454,                /* cat5_samp  */
  YYSYMBOL_cat5_tex = 455,                 /* cat5_tex  */
  YYSYMBOL_cat5_type = 456,                /* cat5_type  */
  YYSYMBOL_cat5_a1 = 457,                  /* cat5_a1  */
  YYSYMBOL_cat5_samp_tex = 458,            /* cat5_samp_tex  */
  YYSYMBOL_cat5_samp_tex_all = 459,        /* cat5_samp_tex_all  */
  YYSYMBOL_cat5_instr = 460,               /* cat5_instr  */
  YYSYMBOL_cat6_typed = 461,               /* cat6_typed  */
  YYSYMBOL_cat6_dim = 462,                 /* cat6_dim  */
  YYSYMBOL_cat6_type = 463,                /* cat6_type  */
  YYSYMBOL_cat6_imm_offset = 464,          /* cat6_imm_offset  */
  YYSYMBOL_cat6_offset = 465,              /* cat6_offset  */
  YYSYMBOL_cat6_dst_offset = 466,          /* cat6_dst_offset  */
  YYSYMBOL_cat6_immed = 467,               /* cat6_immed  */
  YYSYMBOL_cat6_a6xx_global_address_pt3 = 468, /* cat6_a6xx_global_address_pt3  */
  YYSYMBOL_cat6_a6xx_global_address_pt2 = 469, /* cat6_a6xx_global_address_pt2  */
  YYSYMBOL_cat6_a6xx_global_address = 470, /* cat6_a6xx_global_address  */
  YYSYMBOL_cat6_load = 471,                /* cat6_load  */
  YYSYMBOL_472_23 = 472,                   /* $@23  */
  YYSYMBOL_473_24 = 473,                   /* $@24  */
  YYSYMBOL_474_25 = 474,                   /* $@25  */
  YYSYMBOL_475_26 = 475,                   /* $@26  */
  YYSYMBOL_476_27 = 476,                   /* $@27  */
  YYSYMBOL_477_28 = 477,                   /* $@28  */
  YYSYMBOL_478_29 = 478,                   /* $@29  */
  YYSYMBOL_479_30 = 479,                   /* $@30  */
  YYSYMBOL_cat6_store = 480,               /* cat6_store  */
  YYSYMBOL_481_31 = 481,                   /* $@31  */
  YYSYMBOL_482_32 = 482,                   /* $@32  */
  YYSYMBOL_483_33 = 483,                   /* $@33  */
  YYSYMBOL_484_34 = 484,                   /* $@34  */
  YYSYMBOL_485_35 = 485,                   /* $@35  */
  YYSYMBOL_cat6_loadib = 486,              /* cat6_loadib  */
  YYSYMBOL_487_36 = 487,                   /* $@36  */
  YYSYMBOL_cat6_storeib = 488,             /* cat6_storeib  */
  YYSYMBOL_489_37 = 489,                   /* $@37  */
  YYSYMBOL_cat6_prefetch = 490,            /* cat6_prefetch  */
  YYSYMBOL_491_38 = 491,                   /* $@38  */
  YYSYMBOL_cat6_atomic_opc = 492,          /* cat6_atomic_opc  */
  YYSYMBOL_cat6_a3xx_atomic_opc = 493,     /* cat6_a3xx_atomic_opc  */
  YYSYMBOL_cat6_a6xx_atomic_opc = 494,     /* cat6_a6xx_atomic_opc  */
  YYSYMBOL_cat6_a3xx_atomic_s = 495,       /* cat6_a3xx_atomic_s  */
  YYSYMBOL_cat6_a6xx_atomic_g = 496,       /* cat6_a6xx_atomic_g  */
  YYSYMBOL_cat6_atomic_l = 497,            /* cat6_atomic_l  */
  YYSYMBOL_cat6_atomic = 498,              /* cat6_atomic  */
  YYSYMBOL_cat6_ibo_opc_1src = 499,        /* cat6_ibo_opc_1src  */
  YYSYMBOL_cat6_ibo_opc_ldgb = 500,        /* cat6_ibo_opc_ldgb  */
  YYSYMBOL_cat6_ibo_opc_stgb = 501,        /* cat6_ibo_opc_stgb  */
  YYSYMBOL_cat6_ibo = 502,                 /* cat6_ibo  */
  YYSYMBOL_503_39 = 503,                   /* $@39  */
  YYSYMBOL_cat6_id_opc = 504,              /* cat6_id_opc  */
  YYSYMBOL_cat6_id = 505,                  /* cat6_id  */
  YYSYMBOL_cat6_bindless_base = 506,       /* cat6_bindless_base  */
  YYSYMBOL_cat6_bindless_mode = 507,       /* cat6_bindless_mode  */
  YYSYMBOL_cat6_reg_or_immed = 508,        /* cat6_reg_or_immed  */
  YYSYMBOL_cat6_bindless_ibo_opc_1src = 509, /* cat6_bindless_ibo_opc_1src  */
  YYSYMBOL_cat6_bindless_ibo_opc_2src = 510, /* cat6_bindless_ibo_opc_2src  */
  YYSYMBOL_cat6_bindless_ibo_opc_3src = 511, /* cat6_bindless_ibo_opc_3src  */
  YYSYMBOL_cat6_bindless_ibo_opc_3src_dst = 512, /* cat6_bindless_ibo_opc_3src_dst  */
  YYSYMBOL_cat6_bindless_ibo = 513,        /* cat6_bindless_ibo  */
  YYSYMBOL_cat6_bindless_ldc_opc = 514,    /* cat6_bindless_ldc_opc  */
  YYSYMBOL_cat6_bindless_ldc_middle = 515, /* cat6_bindless_ldc_middle  */
  YYSYMBOL_cat6_bindless_ldc = 516,        /* cat6_bindless_ldc  */
  YYSYMBOL_const_dst = 517,                /* const_dst  */
  YYSYMBOL_cat6_stc = 518,                 /* cat6_stc  */
  YYSYMBOL_519_40 = 519,                   /* $@40  */
  YYSYMBOL_520_41 = 520,                   /* $@41  */
  YYSYMBOL_cat6_shfl_mode = 521,           /* cat6_shfl_mode  */
  YYSYMBOL_cat6_shfl = 522,                /* cat6_shfl  */
  YYSYMBOL_523_42 = 523,                   /* $@42  */
  YYSYMBOL_cat6_todo = 524,                /* cat6_todo  */
  YYSYMBOL_cat6_instr = 525,               /* cat6_instr  */
  YYSYMBOL_cat7_scope = 526,               /* cat7_scope  */
  YYSYMBOL_cat7_scopes = 527,              /* cat7_scopes  */
  YYSYMBOL_cat7_barrier = 528,             /* cat7_barrier  */
  YYSYMBOL_529_43 = 529,                   /* $@43  */
  YYSYMBOL_530_44 = 530,                   /* $@44  */
  YYSYMBOL_cat7_data_cache = 531,          /* cat7_data_cache  */
  YYSYMBOL_cat7_alias_src = 532,           /* cat7_alias_src  */
  YYSYMBOL_cat7_alias_scope = 533,         /* cat7_alias_scope  */
  YYSYMBOL_cat7_instr = 534,               /* cat7_instr  */
  YYSYMBOL_535_45 = 535,                   /* $@45  */
  YYSYMBOL_raw_instr = 536,                /* raw_instr  */
  YYSYMBOL_meta_print_regs = 537,          /* meta_print_regs  */
  YYSYMBOL_meta_print_reg = 538,           /* meta_print_reg  */
  YYSYMBOL_meta_print_start = 539,         /* meta_print_start  */
  YYSYMBOL_meta_print = 540,               /* meta_print  */
  YYSYMBOL_src_gpr = 541,                  /* src_gpr  */
  YYSYMBOL_src_a0 = 542,                   /* src_a0  */
  YYSYMBOL_src_a1 = 543,                   /* src_a1  */
  YYSYMBOL_src_p0 = 544,                   /* src_p0  */
  YYSYMBOL_src = 545,                      /* src  */
  YYSYMBOL_dst = 546,                      /* dst  */
  YYSYMBOL_const = 547,                    /* const  */
  YYSYMBOL_dst_reg_flag = 548,             /* dst_reg_flag  */
  YYSYMBOL_dst_reg_flags = 549,            /* dst_reg_flags  */
  YYSYMBOL_dst_reg = 550,                  /* dst_reg  */
  YYSYMBOL_src_reg_flag = 551,             /* src_reg_flag  */
  YYSYMBOL_src_reg_flags = 552,            /* src_reg_flags  */
  YYSYMBOL_src_reg = 553,                  /* src_reg  */
  YYSYMBOL_src_reg_gpr = 554,              /* src_reg_gpr  */
  YYSYMBOL_src_const = 555,                /* src_const  */
  YYSYMBOL_src_reg_or_const = 556,         /* src_reg_or_const  */
  YYSYMBOL_src_reg_or_const_or_rel = 557,  /* src_reg_or_const_or_rel  */
  YYSYMBOL_src_reg_or_const_or_rel_or_imm = 558, /* src_reg_or_const_or_rel_or_imm  */
  YYSYMBOL_src_reg_or_rel_or_imm = 559,    /* src_reg_or_rel_or_imm  */
  YYSYMBOL_uoffset = 560,                  /* uoffset  */
  YYSYMBOL_offset = 561,                   /* offset  */
  YYSYMBOL_src_uoffset = 562,              /* src_uoffset  */
  YYSYMBOL_relative_gpr_src = 563,         /* relative_gpr_src  */
  YYSYMBOL_relative_gpr_dst = 564,         /* relative_gpr_dst  */
  YYSYMBOL_relative_const = 565,           /* relative_const  */
  YYSYMBOL_relative = 566,                 /* relative  */
  YYSYMBOL_immediate_cat1 = 567,           /* immediate_cat1  */
  YYSYMBOL_immediate = 568,                /* immediate  */
  YYSYMBOL_flut_immed = 569,               /* flut_immed  */
  YYSYMBOL_integer = 570,                  /* integer  */
  YYSYMBOL_float = 571,                    /* float  */
  YYSYMBOL_type = 572                      /* type  */
};
typedef enum yysymbol_kind_t yysymbol_kind_t;


/* Second part of user prologue.  */
#line 338 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"

#if YYDEBUG
static void print_token(FILE *file, int type, YYSTYPE value)
{
	fprintf(file, "\ntype: %d\n", type);
}

#define YYPRINT(file, type, value) print_token(file, type, value)
#endif

#line 986 "src/freedreno/ir3/ir3_parser.c"


#ifdef short
# undef short
#endif

/* On compilers that do not define __PTRDIFF_MAX__ etc., make sure
   <limits.h> and (if available) <stdint.h> are included
   so that the code can choose integer types of a good width.  */

#ifndef __PTRDIFF_MAX__
# include <limits.h> /* INFRINGES ON USER NAME SPACE */
# if defined __STDC_VERSION__ && 199901 <= __STDC_VERSION__
#  include <stdint.h> /* INFRINGES ON USER NAME SPACE */
#  define YY_STDINT_H
# endif
#endif

/* Narrow types that promote to a signed type and that can represent a
   signed or unsigned integer of at least N bits.  In tables they can
   save space and decrease cache pressure.  Promoting to a signed type
   helps avoid bugs in integer arithmetic.  */

#ifdef __INT_LEAST8_MAX__
typedef __INT_LEAST8_TYPE__ yytype_int8;
#elif defined YY_STDINT_H
typedef int_least8_t yytype_int8;
#else
typedef signed char yytype_int8;
#endif

#ifdef __INT_LEAST16_MAX__
typedef __INT_LEAST16_TYPE__ yytype_int16;
#elif defined YY_STDINT_H
typedef int_least16_t yytype_int16;
#else
typedef short yytype_int16;
#endif

/* Work around bug in HP-UX 11.23, which defines these macros
   incorrectly for preprocessor constants.  This workaround can likely
   be removed in 2023, as HPE has promised support for HP-UX 11.23
   (aka HP-UX 11i v2) only through the end of 2022; see Table 2 of
   <https://h20195.www2.hpe.com/V2/getpdf.aspx/4AA4-7673ENW.pdf>.  */
#ifdef __hpux
# undef UINT_LEAST8_MAX
# undef UINT_LEAST16_MAX
# define UINT_LEAST8_MAX 255
# define UINT_LEAST16_MAX 65535
#endif

#if defined __UINT_LEAST8_MAX__ && __UINT_LEAST8_MAX__ <= __INT_MAX__
typedef __UINT_LEAST8_TYPE__ yytype_uint8;
#elif (!defined __UINT_LEAST8_MAX__ && defined YY_STDINT_H \
       && UINT_LEAST8_MAX <= INT_MAX)
typedef uint_least8_t yytype_uint8;
#elif !defined __UINT_LEAST8_MAX__ && UCHAR_MAX <= INT_MAX
typedef unsigned char yytype_uint8;
#else
typedef short yytype_uint8;
#endif

#if defined __UINT_LEAST16_MAX__ && __UINT_LEAST16_MAX__ <= __INT_MAX__
typedef __UINT_LEAST16_TYPE__ yytype_uint16;
#elif (!defined __UINT_LEAST16_MAX__ && defined YY_STDINT_H \
       && UINT_LEAST16_MAX <= INT_MAX)
typedef uint_least16_t yytype_uint16;
#elif !defined __UINT_LEAST16_MAX__ && USHRT_MAX <= INT_MAX
typedef unsigned short yytype_uint16;
#else
typedef int yytype_uint16;
#endif

#ifndef YYPTRDIFF_T
# if defined __PTRDIFF_TYPE__ && defined __PTRDIFF_MAX__
#  define YYPTRDIFF_T __PTRDIFF_TYPE__
#  define YYPTRDIFF_MAXIMUM __PTRDIFF_MAX__
# elif defined PTRDIFF_MAX
#  ifndef ptrdiff_t
#   include <stddef.h> /* INFRINGES ON USER NAME SPACE */
#  endif
#  define YYPTRDIFF_T ptrdiff_t
#  define YYPTRDIFF_MAXIMUM PTRDIFF_MAX
# else
#  define YYPTRDIFF_T long
#  define YYPTRDIFF_MAXIMUM LONG_MAX
# endif
#endif

#ifndef YYSIZE_T
# ifdef __SIZE_TYPE__
#  define YYSIZE_T __SIZE_TYPE__
# elif defined size_t
#  define YYSIZE_T size_t
# elif defined __STDC_VERSION__ && 199901 <= __STDC_VERSION__
#  include <stddef.h> /* INFRINGES ON USER NAME SPACE */
#  define YYSIZE_T size_t
# else
#  define YYSIZE_T unsigned
# endif
#endif

#define YYSIZE_MAXIMUM                                  \
  YY_CAST (YYPTRDIFF_T,                                 \
           (YYPTRDIFF_MAXIMUM < YY_CAST (YYSIZE_T, -1)  \
            ? YYPTRDIFF_MAXIMUM                         \
            : YY_CAST (YYSIZE_T, -1)))

#define YYSIZEOF(X) YY_CAST (YYPTRDIFF_T, sizeof (X))


/* Stored state numbers (used for stacks). */
typedef yytype_int16 yy_state_t;

/* State numbers in computations.  */
typedef int yy_state_fast_t;

#ifndef YY_
# if defined YYENABLE_NLS && YYENABLE_NLS
#  if ENABLE_NLS
#   include <libintl.h> /* INFRINGES ON USER NAME SPACE */
#   define YY_(Msgid) dgettext ("bison-runtime", Msgid)
#  endif
# endif
# ifndef YY_
#  define YY_(Msgid) Msgid
# endif
#endif


#ifndef YY_ATTRIBUTE_PURE
# if defined __GNUC__ && 2 < __GNUC__ + (96 <= __GNUC_MINOR__)
#  define YY_ATTRIBUTE_PURE __attribute__ ((__pure__))
# else
#  define YY_ATTRIBUTE_PURE
# endif
#endif

#ifndef YY_ATTRIBUTE_UNUSED
# if defined __GNUC__ && 2 < __GNUC__ + (7 <= __GNUC_MINOR__)
#  define YY_ATTRIBUTE_UNUSED __attribute__ ((__unused__))
# else
#  define YY_ATTRIBUTE_UNUSED
# endif
#endif

/* Suppress unused-variable warnings by "using" E.  */
#if ! defined lint || defined __GNUC__
# define YY_USE(E) ((void) (E))
#else
# define YY_USE(E) /* empty */
#endif

/* Suppress an incorrect diagnostic about yylval being uninitialized.  */
#if defined __GNUC__ && ! defined __ICC && 406 <= __GNUC__ * 100 + __GNUC_MINOR__
# if __GNUC__ * 100 + __GNUC_MINOR__ < 407
#  define YY_IGNORE_MAYBE_UNINITIALIZED_BEGIN                           \
    _Pragma ("GCC diagnostic push")                                     \
    _Pragma ("GCC diagnostic ignored \"-Wuninitialized\"")
# else
#  define YY_IGNORE_MAYBE_UNINITIALIZED_BEGIN                           \
    _Pragma ("GCC diagnostic push")                                     \
    _Pragma ("GCC diagnostic ignored \"-Wuninitialized\"")              \
    _Pragma ("GCC diagnostic ignored \"-Wmaybe-uninitialized\"")
# endif
# define YY_IGNORE_MAYBE_UNINITIALIZED_END      \
    _Pragma ("GCC diagnostic pop")
#else
# define YY_INITIAL_VALUE(Value) Value
#endif
#ifndef YY_IGNORE_MAYBE_UNINITIALIZED_BEGIN
# define YY_IGNORE_MAYBE_UNINITIALIZED_BEGIN
# define YY_IGNORE_MAYBE_UNINITIALIZED_END
#endif
#ifndef YY_INITIAL_VALUE
# define YY_INITIAL_VALUE(Value) /* Nothing. */
#endif

#if defined __cplusplus && defined __GNUC__ && ! defined __ICC && 6 <= __GNUC__
# define YY_IGNORE_USELESS_CAST_BEGIN                          \
    _Pragma ("GCC diagnostic push")                            \
    _Pragma ("GCC diagnostic ignored \"-Wuseless-cast\"")
# define YY_IGNORE_USELESS_CAST_END            \
    _Pragma ("GCC diagnostic pop")
#endif
#ifndef YY_IGNORE_USELESS_CAST_BEGIN
# define YY_IGNORE_USELESS_CAST_BEGIN
# define YY_IGNORE_USELESS_CAST_END
#endif


#define YY_ASSERT(E) ((void) (0 && (E)))

#if 1

/* The parser invokes alloca or malloc; define the necessary symbols.  */

# ifdef YYSTACK_USE_ALLOCA
#  if YYSTACK_USE_ALLOCA
#   ifdef __GNUC__
#    define YYSTACK_ALLOC __builtin_alloca
#   elif defined __BUILTIN_VA_ARG_INCR
#    include <alloca.h> /* INFRINGES ON USER NAME SPACE */
#   elif defined _AIX
#    define YYSTACK_ALLOC __alloca
#   elif defined _MSC_VER
#    include <malloc.h> /* INFRINGES ON USER NAME SPACE */
#    define alloca _alloca
#   else
#    define YYSTACK_ALLOC alloca
#    if ! defined _ALLOCA_H && ! defined EXIT_SUCCESS
#     include <stdlib.h> /* INFRINGES ON USER NAME SPACE */
      /* Use EXIT_SUCCESS as a witness for stdlib.h.  */
#     ifndef EXIT_SUCCESS
#      define EXIT_SUCCESS 0
#     endif
#    endif
#   endif
#  endif
# endif

# ifdef YYSTACK_ALLOC
   /* Pacify GCC's 'empty if-body' warning.  */
#  define YYSTACK_FREE(Ptr) do { /* empty */; } while (0)
#  ifndef YYSTACK_ALLOC_MAXIMUM
    /* The OS might guarantee only one guard page at the bottom of the stack,
       and a page size can be as small as 4096 bytes.  So we cannot safely
       invoke alloca (N) if N exceeds 4096.  Use a slightly smaller number
       to allow for a few compiler-allocated temporary stack slots.  */
#   define YYSTACK_ALLOC_MAXIMUM 4032 /* reasonable circa 2006 */
#  endif
# else
#  define YYSTACK_ALLOC YYMALLOC
#  define YYSTACK_FREE YYFREE
#  ifndef YYSTACK_ALLOC_MAXIMUM
#   define YYSTACK_ALLOC_MAXIMUM YYSIZE_MAXIMUM
#  endif
#  if (defined __cplusplus && ! defined EXIT_SUCCESS \
       && ! ((defined YYMALLOC || defined malloc) \
             && (defined YYFREE || defined free)))
#   include <stdlib.h> /* INFRINGES ON USER NAME SPACE */
#   ifndef EXIT_SUCCESS
#    define EXIT_SUCCESS 0
#   endif
#  endif
#  ifndef YYMALLOC
#   define YYMALLOC malloc
#   if ! defined malloc && ! defined EXIT_SUCCESS
void *malloc (YYSIZE_T); /* INFRINGES ON USER NAME SPACE */
#   endif
#  endif
#  ifndef YYFREE
#   define YYFREE free
#   if ! defined free && ! defined EXIT_SUCCESS
void free (void *); /* INFRINGES ON USER NAME SPACE */
#   endif
#  endif
# endif
#endif /* 1 */

#if (! defined yyoverflow \
     && (! defined __cplusplus \
         || (defined YYSTYPE_IS_TRIVIAL && YYSTYPE_IS_TRIVIAL)))

/* A type that is properly aligned for any stack member.  */
union yyalloc
{
  yy_state_t yyss_alloc;
  YYSTYPE yyvs_alloc;
};

/* The size of the maximum gap between one aligned stack and the next.  */
# define YYSTACK_GAP_MAXIMUM (YYSIZEOF (union yyalloc) - 1)

/* The size of an array large to enough to hold all stacks, each with
   N elements.  */
# define YYSTACK_BYTES(N) \
     ((N) * (YYSIZEOF (yy_state_t) + YYSIZEOF (YYSTYPE)) \
      + YYSTACK_GAP_MAXIMUM)

# define YYCOPY_NEEDED 1

/* Relocate STACK from its old location to the new one.  The
   local variables YYSIZE and YYSTACKSIZE give the old and new number of
   elements in the stack, and YYPTR gives the new location of the
   stack.  Advance YYPTR to a properly aligned location for the next
   stack.  */
# define YYSTACK_RELOCATE(Stack_alloc, Stack)                           \
    do                                                                  \
      {                                                                 \
        YYPTRDIFF_T yynewbytes;                                         \
        YYCOPY (&yyptr->Stack_alloc, Stack, yysize);                    \
        Stack = &yyptr->Stack_alloc;                                    \
        yynewbytes = yystacksize * YYSIZEOF (*Stack) + YYSTACK_GAP_MAXIMUM; \
        yyptr += yynewbytes / YYSIZEOF (*yyptr);                        \
      }                                                                 \
    while (0)

#endif

#if defined YYCOPY_NEEDED && YYCOPY_NEEDED
/* Copy COUNT objects from SRC to DST.  The source and destination do
   not overlap.  */
# ifndef YYCOPY
#  if defined __GNUC__ && 1 < __GNUC__
#   define YYCOPY(Dst, Src, Count) \
      __builtin_memcpy (Dst, Src, YY_CAST (YYSIZE_T, (Count)) * sizeof (*(Src)))
#  else
#   define YYCOPY(Dst, Src, Count)              \
      do                                        \
        {                                       \
          YYPTRDIFF_T yyi;                      \
          for (yyi = 0; yyi < (Count); yyi++)   \
            (Dst)[yyi] = (Src)[yyi];            \
        }                                       \
      while (0)
#  endif
# endif
#endif /* !YYCOPY_NEEDED */

/* YYFINAL -- State number of the termination state.  */
#define YYFINAL  3
/* YYLAST -- Last index in YYTABLE.  */
#define YYLAST   1591

/* YYNTOKENS -- Number of terminals.  */
#define YYNTOKENS  373
/* YYNNTS -- Number of nonterminals.  */
#define YYNNTS  200
/* YYNRULES -- Number of rules.  */
#define YYNRULES  608
/* YYNSTATES -- Number of states.  */
#define YYNSTATES  1289

/* YYMAXUTOK -- Last valid token kind.  */
#define YYMAXUTOK   600


/* YYTRANSLATE(TOKEN-NUM) -- Symbol number corresponding to TOKEN-NUM
   as returned by yylex, with out-of-bounds checking.  */
#define YYTRANSLATE(YYX)                                \
  (0 <= (YYX) && (YYX) <= YYMAXUTOK                     \
   ? YY_CAST (yysymbol_kind_t, yytranslate[YYX])        \
   : YYSYMBOL_YYUNDEF)

/* YYTRANSLATE[TOKEN-NUM] -- Symbol number corresponding to TOKEN-NUM
   as returned by yylex.  */
static const yytype_int16 yytranslate[] =
{
       0,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,   352,     2,   353,     2,     2,     2,     2,
     348,   349,     2,   360,   347,   346,   354,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,   351,     2,
     361,   350,   371,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,   363,     2,   364,     2,     2,     2,   355,     2,   365,
       2,     2,     2,   362,   372,     2,     2,   368,   366,     2,
       2,   356,   357,     2,   370,   358,     2,   367,   359,   369,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       2,     2,     2,     2,     2,     2,     1,     2,     3,     4,
       5,     6,     7,     8,     9,    10,    11,    12,    13,    14,
      15,    16,    17,    18,    19,    20,    21,    22,    23,    24,
      25,    26,    27,    28,    29,    30,    31,    32,    33,    34,
      35,    36,    37,    38,    39,    40,    41,    42,    43,    44,
      45,    46,    47,    48,    49,    50,    51,    52,    53,    54,
      55,    56,    57,    58,    59,    60,    61,    62,    63,    64,
      65,    66,    67,    68,    69,    70,    71,    72,    73,    74,
      75,    76,    77,    78,    79,    80,    81,    82,    83,    84,
      85,    86,    87,    88,    89,    90,    91,    92,    93,    94,
      95,    96,    97,    98,    99,   100,   101,   102,   103,   104,
     105,   106,   107,   108,   109,   110,   111,   112,   113,   114,
     115,   116,   117,   118,   119,   120,   121,   122,   123,   124,
     125,   126,   127,   128,   129,   130,   131,   132,   133,   134,
     135,   136,   137,   138,   139,   140,   141,   142,   143,   144,
     145,   146,   147,   148,   149,   150,   151,   152,   153,   154,
     155,   156,   157,   158,   159,   160,   161,   162,   163,   164,
     165,   166,   167,   168,   169,   170,   171,   172,   173,   174,
     175,   176,   177,   178,   179,   180,   181,   182,   183,   184,
     185,   186,   187,   188,   189,   190,   191,   192,   193,   194,
     195,   196,   197,   198,   199,   200,   201,   202,   203,   204,
     205,   206,   207,   208,   209,   210,   211,   212,   213,   214,
     215,   216,   217,   218,   219,   220,   221,   222,   223,   224,
     225,   226,   227,   228,   229,   230,   231,   232,   233,   234,
     235,   236,   237,   238,   239,   240,   241,   242,   243,   244,
     245,   246,   247,   248,   249,   250,   251,   252,   253,   254,
     255,   256,   257,   258,   259,   260,   261,   262,   263,   264,
     265,   266,   267,   268,   269,   270,   271,   272,   273,   274,
     275,   276,   277,   278,   279,   280,   281,   282,   283,   284,
     285,   286,   287,   288,   289,   290,   291,   292,   293,   294,
     295,   296,   297,   298,   299,   300,   301,   302,   303,   304,
     305,   306,   307,   308,   309,   310,   311,   312,   313,   314,
     315,   316,   317,   318,   319,   320,   321,   322,   323,   324,
     325,   326,   327,   328,   329,   330,   331,   332,   333,   334,
     335,   336,   337,   338,   339,   340,   341,   342,   343,   344,
     345
};

#if YYDEBUG
/* YYRLINE[YYN] -- Source line where rule number YYN was defined.  */
static const yytype_int16 yyrline[] =
{
       0,   752,   752,   752,   754,   755,   757,   758,   759,   760,
     761,   762,   763,   764,   765,   766,   767,   768,   769,   771,
     772,   773,   774,   776,   782,   786,   787,   788,   789,   792,
     800,   802,   802,   808,   814,   821,   828,   837,   839,   841,
     843,   846,   848,   850,   857,   858,   859,   860,   861,   862,
     863,   864,   866,   867,   869,   870,   872,   873,   874,   875,
     876,   877,   878,   879,   880,   881,   882,   884,   886,   887,
     889,   890,   892,   893,   895,   896,   896,   897,   897,   898,
     898,   899,   899,   900,   900,   901,   901,   902,   902,   903,
     903,   904,   904,   905,   906,   906,   907,   908,   909,   910,
     911,   912,   913,   913,   914,   915,   916,   917,   918,   918,
     919,   920,   920,   921,   922,   923,   924,   925,   925,   927,
     930,   934,   935,   937,   937,   953,   954,   955,   957,   957,
     964,   964,   971,   971,   973,   973,   975,   975,   978,   979,
     980,   981,   982,   983,   984,   985,   987,   988,   989,   990,
     991,   992,   993,   994,   995,   996,   997,   998,   999,  1000,
    1002,  1003,  1004,  1005,  1006,  1007,  1009,  1010,  1011,  1012,
    1013,  1014,  1015,  1016,  1017,  1018,  1019,  1020,  1021,  1022,
    1023,  1024,  1025,  1026,  1027,  1028,  1029,  1030,  1031,  1032,
    1033,  1034,  1035,  1037,  1038,  1039,  1040,  1041,  1042,  1044,
    1045,  1046,  1048,  1049,  1051,  1052,  1054,  1055,  1056,  1057,
    1058,  1059,  1060,  1061,  1062,  1063,  1064,  1065,  1066,  1067,
    1068,  1069,  1071,  1072,  1073,  1074,  1075,  1077,  1078,  1080,
    1081,  1083,  1084,  1085,  1086,  1088,  1089,  1090,  1091,  1092,
    1093,  1094,  1095,  1096,  1097,  1099,  1101,  1102,  1104,  1106,
    1107,  1108,  1109,  1110,  1111,  1112,  1113,  1114,  1115,  1116,
    1117,  1118,  1119,  1120,  1121,  1122,  1123,  1124,  1125,  1126,
    1127,  1128,  1129,  1130,  1131,  1132,  1133,  1134,  1135,  1137,
    1138,  1139,  1140,  1141,  1142,  1143,  1144,  1145,  1146,  1147,
    1148,  1149,  1151,  1152,  1153,  1154,  1156,  1157,  1158,  1159,
    1161,  1162,  1163,  1164,  1166,  1167,  1168,  1169,  1170,  1171,
    1172,  1173,  1174,  1176,  1177,  1179,  1180,  1181,  1182,  1184,
    1185,  1186,  1187,  1188,  1189,  1191,  1194,  1199,  1205,  1211,
    1214,  1216,  1216,  1217,  1217,  1218,  1218,  1219,  1219,  1220,
    1220,  1221,  1221,  1222,  1222,  1222,  1226,  1226,  1227,  1227,
    1228,  1228,  1229,  1229,  1230,  1230,  1232,  1232,  1233,  1233,
    1235,  1235,  1237,  1238,  1239,  1240,  1241,  1242,  1243,  1244,
    1245,  1246,  1247,  1249,  1250,  1251,  1252,  1253,  1254,  1255,
    1256,  1257,  1258,  1259,  1261,  1262,  1263,  1264,  1265,  1266,
    1267,  1268,  1269,  1270,  1271,  1273,  1275,  1277,  1279,  1280,
    1281,  1283,  1285,  1286,  1288,  1289,  1290,  1290,  1293,  1294,
    1295,  1297,  1299,  1300,  1302,  1303,  1304,  1306,  1307,  1309,
    1311,  1312,  1313,  1314,  1315,  1316,  1317,  1318,  1319,  1320,
    1321,  1323,  1325,  1327,  1328,  1329,  1330,  1332,  1336,  1337,
    1338,  1340,  1346,  1347,  1348,  1351,  1351,  1352,  1352,  1354,
    1355,  1356,  1357,  1358,  1362,  1365,  1365,  1368,  1369,  1370,
    1372,  1373,  1374,  1375,  1376,  1377,  1378,  1379,  1380,  1381,
    1382,  1383,  1384,  1386,  1387,  1388,  1389,  1391,  1392,  1394,
    1394,  1395,  1395,  1397,  1398,  1399,  1401,  1402,  1404,  1405,
    1406,  1408,  1409,  1410,  1411,  1412,  1413,  1414,  1415,  1415,
    1422,  1424,  1425,  1427,  1431,  1438,  1496,  1497,  1498,  1499,
    1501,  1502,  1503,  1504,  1506,  1507,  1508,  1509,  1511,  1513,
    1514,  1515,  1516,  1517,  1519,  1520,  1523,  1524,  1526,  1527,
    1528,  1529,  1530,  1532,  1533,  1535,  1536,  1538,  1539,  1541,
    1542,  1544,  1545,  1547,  1548,  1549,  1551,  1552,  1553,  1555,
    1556,  1557,  1559,  1560,  1562,  1563,  1565,  1567,  1568,  1570,
    1571,  1573,  1574,  1576,  1577,  1586,  1587,  1588,  1589,  1590,
    1591,  1592,  1593,  1594,  1595,  1596,  1597,  1599,  1600,  1601,
    1602,  1603,  1606,  1607,  1608,  1609,  1610,  1611,  1612,  1613,
    1614,  1615,  1616,  1617,  1619,  1620,  1621,  1622,  1624,  1625,
    1627,  1628,  1629,  1630,  1631,  1632,  1633,  1634,  1635
};
#endif

/** Accessing symbol of state STATE.  */
#define YY_ACCESSING_SYMBOL(State) YY_CAST (yysymbol_kind_t, yystos[State])

#if 1
/* The user-facing name of the symbol whose (internal) number is
   YYSYMBOL.  No bounds checking.  */
static const char *yysymbol_name (yysymbol_kind_t yysymbol) YY_ATTRIBUTE_UNUSED;

/* YYTNAME[SYMBOL-NUM] -- String name of the symbol SYMBOL-NUM.
   First, the terminals, then, starting at YYNTOKENS, nonterminals.  */
static const char *const yytname[] =
{
  "\"end of file\"", "error", "\"invalid token\"", "T_INT", "T_HEX",
  "T_FLOAT", "T_IDENTIFIER", "T_REGISTER", "T_CONSTANT", "T_A_LOCALSIZE",
  "T_A_CONST", "T_A_BUF", "T_A_INVOCATIONID", "T_A_WGID", "T_A_NUMWG",
  "T_A_BRANCHSTACK", "T_A_IN", "T_A_OUT", "T_A_TEX", "T_A_PVTMEM",
  "T_A_LOCALMEM", "T_A_EARLYPREAMBLE", "T_ABSNEG", "T_NEG", "T_ABS", "T_R",
  "T_LAST", "T_HR", "T_HC", "T_EVEN", "T_POS_INFINITY", "T_NEG_INFINITY",
  "T_EI", "T_WRMASK", "T_FLUT_0_0", "T_FLUT_0_5", "T_FLUT_1_0",
  "T_FLUT_2_0", "T_FLUT_E", "T_FLUT_PI", "T_FLUT_INV_PI",
  "T_FLUT_INV_LOG2_E", "T_FLUT_LOG2_E", "T_FLUT_INV_LOG2_10",
  "T_FLUT_LOG2_10", "T_FLUT_4_0", "T_SY", "T_SS", "T_JP", "T_EQ_FLAG",
  "T_SAT", "T_RPT", "T_UL", "T_NOP", "T_OP_NOP", "T_OP_BR", "T_OP_BRAO",
  "T_OP_BRAA", "T_OP_BRAC", "T_OP_BANY", "T_OP_BALL", "T_OP_BRAX",
  "T_OP_JUMP", "T_OP_CALL", "T_OP_RET", "T_OP_KILL", "T_OP_END",
  "T_OP_EMIT", "T_OP_CUT", "T_OP_CHMASK", "T_OP_CHSH", "T_OP_FLOW_REV",
  "T_OP_BKT", "T_OP_STKS", "T_OP_STKR", "T_OP_XSET", "T_OP_XCLR",
  "T_OP_GETLAST", "T_OP_GETONE", "T_OP_DBG", "T_OP_SHPS", "T_OP_SHPE",
  "T_OP_PREDT", "T_OP_PREDF", "T_OP_PREDE", "T_OP_MOVMSK", "T_OP_MOVA1",
  "T_OP_MOVA", "T_OP_MOV", "T_OP_COV", "T_OP_SWZ", "T_OP_GAT", "T_OP_SCT",
  "T_OP_ADD_F", "T_OP_MIN_F", "T_OP_MAX_F", "T_OP_MUL_F", "T_OP_SIGN_F",
  "T_OP_CMPS_F", "T_OP_ABSNEG_F", "T_OP_CMPV_F", "T_OP_FLOOR_F",
  "T_OP_CEIL_F", "T_OP_RNDNE_F", "T_OP_RNDAZ_F", "T_OP_TRUNC_F",
  "T_OP_ADD_U", "T_OP_ADD_S", "T_OP_SUB_U", "T_OP_SUB_S", "T_OP_CMPS_U",
  "T_OP_CMPS_S", "T_OP_MIN_U", "T_OP_MIN_S", "T_OP_MAX_U", "T_OP_MAX_S",
  "T_OP_ABSNEG_S", "T_OP_AND_B", "T_OP_OR_B", "T_OP_NOT_B", "T_OP_XOR_B",
  "T_OP_CMPV_U", "T_OP_CMPV_S", "T_OP_MUL_U24", "T_OP_MUL_S24",
  "T_OP_MULL_U", "T_OP_BFREV_B", "T_OP_CLZ_S", "T_OP_CLZ_B", "T_OP_SHL_B",
  "T_OP_SHR_B", "T_OP_ASHR_B", "T_OP_BARY_F", "T_OP_FLAT_B", "T_OP_MGEN_B",
  "T_OP_GETBIT_B", "T_OP_SETRM", "T_OP_CBITS_B", "T_OP_SHB", "T_OP_MSAD",
  "T_OP_MAD_U16", "T_OP_MADSH_U16", "T_OP_MAD_S16", "T_OP_MADSH_M16",
  "T_OP_MAD_U24", "T_OP_MAD_S24", "T_OP_MAD_F16", "T_OP_MAD_F32",
  "T_OP_SEL_B16", "T_OP_SEL_B32", "T_OP_SEL_S16", "T_OP_SEL_S32",
  "T_OP_SEL_F16", "T_OP_SEL_F32", "T_OP_SAD_S16", "T_OP_SAD_S32",
  "T_OP_SHRM", "T_OP_SHLM", "T_OP_SHRG", "T_OP_SHLG", "T_OP_ANDG",
  "T_OP_DP2ACC", "T_OP_DP4ACC", "T_OP_WMM", "T_OP_WMM_ACCU", "T_OP_RCP",
  "T_OP_RSQ", "T_OP_LOG2", "T_OP_EXP2", "T_OP_SIN", "T_OP_COS",
  "T_OP_SQRT", "T_OP_HRSQ", "T_OP_HLOG2", "T_OP_HEXP2", "T_OP_ISAM",
  "T_OP_ISAML", "T_OP_ISAMM", "T_OP_SAM", "T_OP_SAMB", "T_OP_SAML",
  "T_OP_SAMGQ", "T_OP_GETLOD", "T_OP_CONV", "T_OP_CONVM", "T_OP_GETSIZE",
  "T_OP_GETBUF", "T_OP_GETPOS", "T_OP_GETINFO", "T_OP_DSX", "T_OP_DSY",
  "T_OP_GATHER4R", "T_OP_GATHER4G", "T_OP_GATHER4B", "T_OP_GATHER4A",
  "T_OP_SAMGP0", "T_OP_SAMGP1", "T_OP_SAMGP2", "T_OP_SAMGP3",
  "T_OP_DSXPP_1", "T_OP_DSYPP_1", "T_OP_RGETPOS", "T_OP_RGETINFO",
  "T_OP_BRCST_A", "T_OP_QSHUFFLE_BRCST", "T_OP_QSHUFFLE_H",
  "T_OP_QSHUFFLE_V", "T_OP_QSHUFFLE_DIAG", "T_OP_TCINV", "T_OP_LDG",
  "T_OP_LDG_A", "T_OP_LDG_K", "T_OP_LDL", "T_OP_LDP", "T_OP_STG",
  "T_OP_STG_A", "T_OP_STL", "T_OP_STP", "T_OP_LDIB", "T_OP_G2L",
  "T_OP_L2G", "T_OP_PREFETCH", "T_OP_LDLW", "T_OP_STLW", "T_OP_RESFMT",
  "T_OP_RESINFO", "T_OP_ATOMIC_ADD", "T_OP_ATOMIC_SUB", "T_OP_ATOMIC_XCHG",
  "T_OP_ATOMIC_INC", "T_OP_ATOMIC_DEC", "T_OP_ATOMIC_CMPXCHG",
  "T_OP_ATOMIC_MIN", "T_OP_ATOMIC_MAX", "T_OP_ATOMIC_AND",
  "T_OP_ATOMIC_OR", "T_OP_ATOMIC_XOR", "T_OP_RESINFO_B", "T_OP_LDIB_B",
  "T_OP_STIB_B", "T_OP_ATOMIC_B_ADD", "T_OP_ATOMIC_B_SUB",
  "T_OP_ATOMIC_B_XCHG", "T_OP_ATOMIC_B_INC", "T_OP_ATOMIC_B_DEC",
  "T_OP_ATOMIC_B_CMPXCHG", "T_OP_ATOMIC_B_MIN", "T_OP_ATOMIC_B_MAX",
  "T_OP_ATOMIC_B_AND", "T_OP_ATOMIC_B_OR", "T_OP_ATOMIC_B_XOR",
  "T_OP_ATOMIC_S_ADD", "T_OP_ATOMIC_S_SUB", "T_OP_ATOMIC_S_XCHG",
  "T_OP_ATOMIC_S_INC", "T_OP_ATOMIC_S_DEC", "T_OP_ATOMIC_S_CMPXCHG",
  "T_OP_ATOMIC_S_MIN", "T_OP_ATOMIC_S_MAX", "T_OP_ATOMIC_S_AND",
  "T_OP_ATOMIC_S_OR", "T_OP_ATOMIC_S_XOR", "T_OP_ATOMIC_G_ADD",
  "T_OP_ATOMIC_G_SUB", "T_OP_ATOMIC_G_XCHG", "T_OP_ATOMIC_G_INC",
  "T_OP_ATOMIC_G_DEC", "T_OP_ATOMIC_G_CMPXCHG", "T_OP_ATOMIC_G_MIN",
  "T_OP_ATOMIC_G_MAX", "T_OP_ATOMIC_G_AND", "T_OP_ATOMIC_G_OR",
  "T_OP_ATOMIC_G_XOR", "T_OP_LDGB", "T_OP_STGB", "T_OP_STIB", "T_OP_LDC",
  "T_OP_LDLV", "T_OP_GETSPID", "T_OP_GETWID", "T_OP_GETFIBERID",
  "T_OP_STC", "T_OP_STSC", "T_OP_SHFL", "T_OP_BAR", "T_OP_FENCE",
  "T_OP_SLEEP", "T_OP_ICINV", "T_OP_DCCLN", "T_OP_DCINV", "T_OP_DCFLU",
  "T_OP_CCINV", "T_OP_LOCK", "T_OP_UNLOCK", "T_OP_ALIAS", "T_RAW",
  "T_OP_PRINT", "T_TYPE_F16", "T_TYPE_F32", "T_TYPE_U16", "T_TYPE_U32",
  "T_TYPE_S16", "T_TYPE_S32", "T_TYPE_U8", "T_TYPE_U8_32", "T_TYPE_U64",
  "T_UNTYPED", "T_TYPED", "T_MIXED", "T_UNSIGNED", "T_LOW", "T_HIGH",
  "T_1D", "T_2D", "T_3D", "T_4D", "T_LT", "T_LE", "T_GT", "T_GE", "T_EQ",
  "T_NE", "T_S2EN", "T_SAMP", "T_TEX", "T_BASE", "T_OFFSET", "T_UNIFORM",
  "T_NONUNIFORM", "T_IMM", "T_NAN", "T_INF", "T_A0", "T_A1", "T_P0", "T_W",
  "T_CAT1_TYPE_TYPE", "T_INSTR_TYPE", "T_MOD_TEX", "T_MOD_MEM", "T_MOD_RT",
  "T_MOD_XOR", "T_MOD_UP", "T_MOD_DOWN", "T_MOD_RUP", "T_MOD_RDOWN", "'-'",
  "','", "'('", "')'", "'='", "':'", "'!'", "'#'", "'.'", "'a'", "'o'",
  "'p'", "'s'", "'v'", "'+'", "'<'", "'g'", "'['", "']'", "'c'", "'l'",
  "'u'", "'k'", "'w'", "'r'", "'>'", "'h'", "$accept", "shader", "$@1",
  "headers", "header", "const_val", "localsize_header", "const_header",
  "buf_header_init_val", "buf_header_init_vals", "buf_header_addr_reg",
  "buf_header", "$@2", "invocationid_header", "wgid_header",
  "numwg_header", "branchstack_header", "pvtmem_header", "localmem_header",
  "earlypreamble_header", "in_header", "out_header", "tex_header", "iflag",
  "iflags", "instrs", "instr", "label", "cat0_src1", "cat0_src2",
  "cat0_immed", "cat0_instr", "$@3", "$@4", "$@5", "$@6", "$@7", "$@8",
  "$@9", "$@10", "$@11", "$@12", "$@13", "$@14", "$@15", "$@16",
  "cat1_opc", "cat1_src", "cat1_movmsk", "$@17", "mova_src", "cat1_mova1",
  "$@18", "cat1_mova", "$@19", "cat1_swz", "$@20", "cat1_gat", "$@21",
  "cat1_sct", "$@22", "cat1_instr", "cat2_opc_1src", "cat2_opc_2src_cnd",
  "cat2_opc_2src", "cond", "cat2_instr", "cat3_dp_signedness",
  "cat3_dp_pack", "cat3_opc", "cat3_imm_reg_opc", "cat3_wmm", "cat3_dp",
  "cat3_instr", "cat4_opc", "cat4_instr", "cat5_opc_dsxypp",
  "cat5_opc_isam", "cat5_opc", "cat5_flag", "cat5_flags", "cat5_samp",
  "cat5_tex", "cat5_type", "cat5_a1", "cat5_samp_tex", "cat5_samp_tex_all",
  "cat5_instr", "cat6_typed", "cat6_dim", "cat6_type", "cat6_imm_offset",
  "cat6_offset", "cat6_dst_offset", "cat6_immed",
  "cat6_a6xx_global_address_pt3", "cat6_a6xx_global_address_pt2",
  "cat6_a6xx_global_address", "cat6_load", "$@23", "$@24", "$@25", "$@26",
  "$@27", "$@28", "$@29", "$@30", "cat6_store", "$@31", "$@32", "$@33",
  "$@34", "$@35", "cat6_loadib", "$@36", "cat6_storeib", "$@37",
  "cat6_prefetch", "$@38", "cat6_atomic_opc", "cat6_a3xx_atomic_opc",
  "cat6_a6xx_atomic_opc", "cat6_a3xx_atomic_s", "cat6_a6xx_atomic_g",
  "cat6_atomic_l", "cat6_atomic", "cat6_ibo_opc_1src", "cat6_ibo_opc_ldgb",
  "cat6_ibo_opc_stgb", "cat6_ibo", "$@39", "cat6_id_opc", "cat6_id",
  "cat6_bindless_base", "cat6_bindless_mode", "cat6_reg_or_immed",
  "cat6_bindless_ibo_opc_1src", "cat6_bindless_ibo_opc_2src",
  "cat6_bindless_ibo_opc_3src", "cat6_bindless_ibo_opc_3src_dst",
  "cat6_bindless_ibo", "cat6_bindless_ldc_opc", "cat6_bindless_ldc_middle",
  "cat6_bindless_ldc", "const_dst", "cat6_stc", "$@40", "$@41",
  "cat6_shfl_mode", "cat6_shfl", "$@42", "cat6_todo", "cat6_instr",
  "cat7_scope", "cat7_scopes", "cat7_barrier", "$@43", "$@44",
  "cat7_data_cache", "cat7_alias_src", "cat7_alias_scope", "cat7_instr",
  "$@45", "raw_instr", "meta_print_regs", "meta_print_reg",
  "meta_print_start", "meta_print", "src_gpr", "src_a0", "src_a1",
  "src_p0", "src", "dst", "const", "dst_reg_flag", "dst_reg_flags",
  "dst_reg", "src_reg_flag", "src_reg_flags", "src_reg", "src_reg_gpr",
  "src_const", "src_reg_or_const", "src_reg_or_const_or_rel",
  "src_reg_or_const_or_rel_or_imm", "src_reg_or_rel_or_imm", "uoffset",
  "offset", "src_uoffset", "relative_gpr_src", "relative_gpr_dst",
  "relative_const", "relative", "immediate_cat1", "immediate",
  "flut_immed", "integer", "float", "type", YY_NULLPTR
};

static const char *
yysymbol_name (yysymbol_kind_t yysymbol)
{
  return yytname[yysymbol];
}
#endif

#define YYPACT_NINF (-1008)

#define yypact_value_is_default(Yyn) \
  ((Yyn) == YYPACT_NINF)

#define YYTABLE_NINF (-4)

#define yytable_value_is_error(Yyn) \
  0

/* YYPACT[STATE-NUM] -- Index in YYTABLE of the portion describing
   STATE-NUM.  */
static const yytype_int16 yypact[] =
{
   -1008,   101,  1560, -1008,    83,  -239,    83,  -233,  -222,  -194,
      83,  -179,  -169,  -164,    83,    83, -1008,   943,  1560, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008,   194,  -143,   216, -1008,   222,
     113,   231, -1008,   242,   245,   269, -1008, -1008,   -65, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,   285,   565,
    1250,   624, -1008, -1008, -1008,   -54, -1008, -1008, -1008,    83,
     -45,   -43,   -39,   -37,   -23,   -22,   -19,   -17,   -13, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008,    11, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008,    15, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008,    18,    40,    43,    22,    36,    38,    56,
      58, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008,   178, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008,   626,    65,   626, -1008,   626,   626,   626,    67,
   -1008,   626, -1008,    70,    72,    70, -1008, -1008, -1008, -1008,
   -1008, -1008,    74,    74,    74, -1008, -1008, -1008, -1008,    76,
      74,    74, -1008,    76, -1008,    74,    74,    74,    74, -1008,
      77, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
     392, -1008,   -54,    62,    83,   403,    83, -1008, -1008, -1008,
   -1008,   429,   430,   431,  -230,  -230,  -230,    20,  -230,  -230,
      81,    81,    81,  -230,    81,   107,    81,    81,   108,   102,
     104,   112,   126,   129,   132,   135,    76,    76,    76,    76,
      76,    76,    76,    76,    76,    74,   111,    76,    76,    74,
      76,    76,    76,   123,   124,   124,   125, -1008,   105, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008,   133, -1008,   228,
      13,   137,   138,   143,   428,   144,   148,   151,   153,  -159,
     150,   158,  1233,    70,   626,   775,   160,   160,  -146,   159,
     159,   159,   680,   159,   159,   159,   626,   159,   159,   159,
     159,    35, -1008, -1008,    83,   171,   179, -1008,   173, -1008,
     161,   181,   180, -1008,   198,   195,   203,   207, -1008, -1008,
     162, -1008,   210,   211,   130, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008,   626,   626,   176,   626,   626,   201,   214,   199,   217,
     159,   197,   626,   213,   159,   626,   204,   208,    52,  -135,
     124, -1008, -1008,  -151,   251,   252, -1008, -1008,   876,   876,
      55, -1008, -1008, -1008, -1008, -1008, -1008,   626,    55,   149,
     315,    45, -1008, -1008,  -129,   626,    55, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,   230,
      70,   680,   626,   626, -1008, -1008,    92,    76,    76,    76,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
     626,    76,    76, -1008,    76,    76,    76,    76,   226,   234,
     239,   247, -1008, -1008,    83, -1008,    83,   589,   590,    20,
   -1008,    81,  -188,  -188, -1008, -1008,    81,    81,    81, -1008,
   -1008,    81,   626,   876,   876,   626,   626,   626,   253,   254,
     246,   278,   279,   266,   274,   287,   288,    76,    30,   281,
     290,    76,   305,   297,   299, -1008, -1008, -1008, -1008, -1008,
      76, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
     310,  -299,  -299, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
     271,   304, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
     109,   308,   320,   318, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008,   668,   205, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008,    20,   721,   781, -1008, -1008,
   -1008, -1008, -1008,   335,   336,   337,    30, -1008,   339, -1008,
   -1008, -1008,   349, -1008, -1008, -1008,   350, -1008,   691,   160,
     351,   352,   355, -1008, -1008, -1008, -1008,   353,   356,   357,
     362,   358,   361,   364,   367,   369,   371,    20,   377,   348,
     155,   379, -1008,   354,   380,   382, -1008, -1008,   393,   384,
     388, -1008, -1008, -1008, -1008, -1008, -1008,   919, -1008, -1008,
   -1008,   389,   390,   395,   378,   391,    37,   373,   411,    30,
     257,    30,    30,   396,  -296,   408,    30,   425,   414,    37,
      37,    13,   444,    20,    20, -1008,   412,   415,   450,   455,
   -1008,   441,   442,   212,   443,   445,   461,   464,   140, -1008,
   -1008, -1008, -1008,   448,    20, -1008, -1008,    55,    55,   257,
     257,   265,   315, -1008,   626, -1008,   691,    10,    20,    20,
      20,   436,    20,    20,    20,    20,    20,    20,   447,   449,
     451,   452, -1008, -1008,    83,    20,    20,   798, -1008,    81,
      81, -1008,   626,   265,   626,   465,   474,   446,   463, -1008,
     475,   476,  -299,   478,   289,   453,  -286,  -286,    20,   155,
   -1008,   479, -1008,   481,  -286,    20,   483,   484,   485,   467,
     456, -1008, -1008, -1008, -1008,  -299,  -299, -1008, -1008, -1008,
   -1008, -1008,  -299,  -299,   462,   501, -1008,   504,   507, -1008,
     508,   512,   514,   517,   518,   519, -1008, -1008,   520, -1008,
   -1008,   522,   516,   521,   531,   509,   626, -1008,   532,   533,
     534,   537,    57,    20,    57,   155,   529,   543,   544,   546,
   -1008, -1008,   547,   550,   558,    30,   257,    20,   559,    30,
      30,   545,   560,   219,   155,   551, -1008,   553,   626, -1008,
     561,    30,   554,   552,    20,   577,   578,    30,    20,   557,
     562,   566,   567, -1008, -1008, -1008,    55,   149,   315,   931,
     257,   691,    10,   605,    10,   564,   569,   570,   155,   592,
     574,    57,    57,    57,    57,   586,   586,   586,   626,   587,
     583, -1008,    83, -1008, -1008,    20,   265,   265,   626,  -296,
     579, -1008,   580,  -296,  -296,   603,    30,    30, -1008,  -160,
   -1008,   604,   610,   614,    20,  -296,   615,   600,   622,   265,
     931,   640,   626, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008,   650,   638,   652,   653, -1008, -1008,   654, -1008, -1008,
     655,   626,   626,   626,   639,   642,   644,   626,   265,   265,
     626,   627, -1008, -1008, -1008, -1008,    57,   647, -1008,   658,
     664,   667,   669,   651,   673,   660,   657,   663,    30,   677,
    -299,   155,   674, -1008,    30,    30,   666, -1008,   670,    30,
     931, -1008,   682,   690,   155,   692,   315, -1008,   693,  -217,
     705,   248,   248,   704,   707,   713, -1008,   701,   155,   723,
     724,   725,   726, -1008,   626,   741,  1069,   265,   265,   626,
     729,   931,    30,   730,   731,   732,   931,   733, -1008,    20,
     744,   745,   735,   746,   748,   737,   749,    20,    20, -1008,
     499, -1008,    10, -1008, -1008, -1008, -1008, -1008,   752, -1008,
     722,   742,    30,   155,   743,   155,   155,   155,   155, -1008,
     747,   755, -1008,   759,   761,   931, -1008,  -296,   931,   931,
     931, -1008,   751,  -299,   931,   931,   931,   931,   931,   762,
     931, -1008, -1008, -1008, -1008, -1008, -1008,   705,   753,   754,
     772,   756,   774, -1008,   776,   638,   638, -1008,    20,   265,
     265, -1008,   760, -1008, -1008, -1008,   764,   765, -1008, -1008,
     771, -1008, -1008,    30, -1008,   155,   155,    30,   789,    30,
     155,   790,   791,   792, -1008, -1008,   793,    20,   767,   795,
     802,   786,   788, -1008,    30,   807, -1008,   155,   155,  1149,
     931, -1008,    20,    30,    30,   809,   810,   811,   155, -1008,
   -1008,   813, -1008, -1008,   812,   814,    30,    30,    30,   817,
      20,    30,    30, -1008,   820, -1008,    30,   821, -1008, -1008,
      30, -1008,  1154,   822,   823,    30,    20, -1008, -1008
};

/* YYDEFACT[STATE-NUM] -- Default reduction number in state STATE-NUM.
   Performed when YYTABLE does not specify something else to do.  Zero
   means the default is an error.  */
static const yytype_int16 yydefact[] =
{
       2,     0,     4,     1,     0,     0,     0,     0,     0,     0,
       0,     0,     0,     0,     0,     0,    40,    52,     4,     6,
       7,     8,     9,    10,    11,    12,    16,    17,    18,    13,
      14,    15,    20,    22,    19,     0,     0,     0,    31,     0,
       0,     0,    37,     0,     0,     0,    38,    39,     0,    44,
      45,    46,    47,    48,    49,    50,    51,   500,     0,    52,
       0,    52,    55,    66,    64,     0,    65,     5,    21,     0,
       0,    30,     0,     0,     0,     0,     0,     0,     0,    67,
     504,    53,    74,    75,    77,    79,     0,    83,    85,    87,
      89,    91,    93,    94,    96,    97,    98,    99,   100,   101,
     102,   104,   105,   106,   107,     0,   108,   110,   111,   113,
     114,   115,   116,     0,     0,     0,     0,     0,     0,     0,
       0,   166,   167,   168,   169,   150,   160,   146,   163,   151,
     152,   153,   154,   155,   170,   171,   172,   173,   161,   162,
     174,   175,   176,   177,   147,   178,   179,   156,   180,   164,
     165,   181,   182,   183,   157,   149,   148,   184,   185,   186,
     187,   188,   189,   190,   158,   159,   191,   192,   206,   207,
     208,   209,   210,   211,   212,   213,   214,   215,   216,   217,
     218,   219,   220,   221,   222,   223,   224,   225,   226,   229,
     230,   227,   228,   235,   236,   237,   238,   239,   240,   241,
     242,   243,   244,   248,   249,   250,   251,   252,   253,   254,
     255,   256,   257,   258,   259,   260,   261,   262,   263,   264,
     265,   266,   267,   268,   269,   270,   271,   246,   247,   272,
     273,   274,   275,   276,   277,   278,   312,   331,   333,   335,
     339,   337,   346,   348,   352,   350,   356,   457,   458,   360,
     341,   354,   459,   401,   362,   363,   364,   365,   366,   367,
     368,   369,   370,   371,   372,   419,   432,   431,   420,   421,
     422,   423,   424,   425,   426,   427,   428,   429,   430,   373,
     374,   375,   376,   377,   378,   379,   380,   381,   382,   383,
     384,   385,   386,   387,   388,   389,   390,   391,   392,   393,
     394,   402,   403,   358,   437,   343,   408,   409,   410,   445,
     447,   455,   479,   481,   493,   495,   483,   484,   485,   494,
     496,   497,   498,    56,     0,   138,   139,   140,   141,   142,
     143,    57,     0,     0,     0,    58,     0,     0,     0,     0,
      59,     0,    60,   290,   290,   290,    61,   460,   462,   461,
     463,   464,     0,     0,     0,   399,   400,   398,   465,     0,
       0,     0,   466,     0,   467,     0,     0,     0,     0,   469,
       0,   468,   470,   471,   472,    62,   491,   492,    63,    54,
       0,   505,   501,     0,     0,     0,    28,    33,    34,    35,
      36,     0,     0,     0,     0,     0,     0,     0,     0,     0,
       0,     0,     0,     0,     0,     0,     0,     0,     0,     0,
       0,     0,     0,     0,     0,     0,     0,     0,     0,     0,
       0,     0,     0,     0,     0,     0,     0,     0,     0,     0,
       0,     0,     0,     0,   477,   477,     0,   514,     0,   519,
     520,   521,   522,   523,   515,   516,   517,     0,   526,   524,
       0,     0,     0,     0,     0,     0,     0,     0,     0,     0,
       0,     0,     0,   290,     0,     0,     0,     0,     0,     0,
       0,     0,     0,     0,     0,     0,     0,     0,     0,     0,
       0,     0,   503,   502,     0,     0,     0,    25,    26,    32,
       0,     0,     0,    69,     0,     0,     0,     0,   594,   596,
       0,    81,     0,     0,     0,    88,    90,    92,    95,   103,
     117,   109,   112,   123,   128,   130,   119,   120,   132,   134,
     136,     0,     0,     0,     0,     0,     0,     0,     0,     0,
       0,     0,     0,     0,     0,     0,     0,     0,     0,     0,
     477,   480,   482,     0,     0,     0,   525,   527,     0,     0,
       0,   193,   194,   195,   196,   197,   198,     0,     0,     0,
       0,     0,   202,   203,     0,     0,     0,   285,   279,   284,
     288,   286,   287,   289,   280,   281,   282,   283,   291,     0,
     290,     0,     0,     0,   313,   314,     0,     0,     0,     0,
     600,   601,   602,   603,   604,   605,   606,   607,   608,   319,
       0,     0,     0,   411,     0,     0,     0,     0,     0,     0,
       0,     0,   325,    23,     0,    29,    28,     0,     0,     0,
      68,     0,     0,     0,   595,   597,     0,     0,     0,    73,
      72,     0,     0,     0,     0,     0,     0,     0,     0,     0,
       0,     0,     0,     0,     0,     0,     0,     0,     0,     0,
       0,     0,     0,     0,     0,   449,   450,   451,   452,   453,
       0,   454,   476,   475,   473,   474,   478,   488,   489,   490,
       0,   552,   552,   506,   518,   528,   529,   530,   531,   532,
       0,     0,   572,   573,   574,   575,   576,   507,   508,   509,
       0,     0,     0,     0,   144,   510,   511,   512,   513,   535,
     539,   533,     0,   541,   542,   543,   121,   563,   564,   544,
     122,   565,   145,   582,   583,   584,   585,   586,   587,   588,
     589,   590,   591,   592,   593,     0,     0,     0,   546,   199,
     548,   579,   577,     0,     0,     0,     0,   549,     0,   550,
     551,   537,     0,   538,   204,   205,     0,   245,     0,     0,
       0,     0,   308,   315,   316,   317,   318,     0,     0,     0,
       0,     0,     0,     0,     0,     0,     0,     0,     0,     0,
       0,     0,    27,     0,     0,     0,    76,    71,     0,     0,
       0,    82,    84,    86,   118,   124,   129,     0,   125,   126,
     131,     0,     0,     0,     0,     0,     0,     0,     0,     0,
       0,     0,     0,     0,   552,     0,     0,     0,     0,     0,
       0,     0,     0,     0,     0,   554,     0,     0,     0,     0,
     598,     0,     0,     0,     0,     0,     0,     0,     0,   534,
     536,   540,   545,     0,     0,   581,   547,     0,     0,     0,
       0,     0,     0,   304,     0,   294,     0,     0,     0,     0,
       0,     0,     0,     0,     0,     0,     0,     0,     0,     0,
       0,     0,   417,   418,     0,     0,     0,     0,    70,     0,
       0,   127,     0,     0,     0,     0,     0,   443,     0,   442,
       0,     0,   552,     0,     0,     0,   552,   552,     0,     0,
     321,     0,   320,     0,   552,     0,     0,     0,     0,     0,
       0,   555,   553,   560,   559,   552,   552,   570,   571,   599,
     566,   567,   552,   552,     0,     0,   578,     0,     0,   201,
       0,     0,     0,     0,     0,     0,   292,   293,   298,   299,
     307,   296,     0,     0,     0,     0,     0,   406,     0,     0,
       0,     0,     0,     0,     0,     0,     0,     0,     0,     0,
      78,    80,     0,     0,     0,     0,     0,     0,     0,     0,
       0,     0,     0,     0,     0,     0,   323,     0,     0,   322,
       0,     0,     0,     0,     0,     0,     0,     0,     0,     0,
       0,     0,     0,   568,   569,   580,     0,     0,     0,     0,
       0,     0,     0,     0,     0,     0,     0,     0,     0,     0,
       0,     0,     0,     0,     0,   412,   412,   412,     0,     0,
       0,   441,     0,    41,    42,     0,     0,     0,     0,   552,
       0,   444,     0,   552,   552,     0,     0,     0,   330,     0,
     324,     0,     0,     0,     0,   552,     0,     0,     0,     0,
       0,     0,     0,   558,   562,   561,   557,   200,   231,   232,
     233,     0,   552,   298,   299,   300,   310,   296,   297,   306,
     296,     0,     0,     0,     0,     0,     0,     0,     0,     0,
       0,     0,   415,   416,   414,   438,     0,     0,    24,     0,
       0,     0,     0,     0,     0,     0,     0,     0,     0,     0,
     552,     0,     0,   329,     0,     0,     0,   361,     0,     0,
       0,   344,     0,     0,     0,     0,     0,   556,     0,     0,
       0,     0,     0,     0,     0,     0,   404,     0,     0,     0,
       0,     0,     0,   413,     0,     0,     0,     0,     0,     0,
       0,     0,     0,     0,     0,     0,     0,     0,   327,     0,
       0,     0,     0,     0,     0,     0,     0,     0,     0,   456,
       0,   234,     0,   301,   295,   302,   303,   309,   296,   305,
       0,     0,     0,     0,     0,     0,     0,     0,     0,   439,
       0,     0,   133,     0,     0,     0,   334,   552,     0,     0,
       0,   349,     0,   552,     0,     0,     0,     0,     0,     0,
       0,   446,   448,   499,   486,   487,   311,     0,     0,     0,
       0,     0,     0,   433,     0,   552,   552,   440,     0,     0,
       0,   332,     0,   340,   338,   347,     0,     0,   353,   351,
       0,   342,   355,     0,   345,     0,     0,     0,     0,     0,
       0,     0,     0,     0,   135,   137,     0,     0,     0,     0,
       0,     0,     0,   396,     0,     0,   434,     0,     0,     0,
       0,   328,     0,     0,     0,     0,     0,     0,     0,   435,
     436,     0,   336,   326,     0,     0,     0,     0,     0,     0,
       0,     0,     0,   397,     0,   405,     0,     0,   357,   359,
       0,   407,     0,     0,     0,     0,     0,   395,    43
};

/* YYPGOTO[NTERM-NUM].  */
static const yytype_int16 yypgoto[] =
{
   -1008, -1008, -1008,  1152, -1008,    -4, -1008, -1008, -1008,   563,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008,  1115, -1008,  1114, -1008,   -75,   555,
    -353, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008,   628, -1008, -1008,
     548, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
    -269,   333,  -774,  -436,  -889,   334,  -827, -1008,   665,   588,
     625,   301,  -833,  -746,  -725, -1008, -1008,   232, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008,  -765,  -398,  -390, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008,  -564, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008,  -389, -1008, -1008, -1008, -1008, -1008,
   -1008, -1008, -1008, -1008,   805, -1008, -1008, -1008,  -744, -1008,
    -972, -1008,   -82,  -429,  -670, -1008,   750,  -329, -1008,  -523,
    -542, -1008, -1008,  -734,  -515,  -536,  -758, -1007,  -643,  -939,
     630, -1008, -1008,  -547,  -619,  -544,   466,  -396,   365,   616
};

/* YYDEFGOTO[NTERM-NUM].  */
static const yytype_int16 yydefgoto[] =
{
       0,     1,     2,    17,    18,   487,    19,    20,   488,   489,
     386,    21,    71,    22,    23,    24,    25,    26,    27,    28,
      29,    30,    31,    59,    60,    61,    62,    63,   495,   779,
     505,   323,   394,   395,   396,   626,   398,   399,   400,   401,
     402,   403,   404,   406,   407,   631,   324,   694,   325,   632,
     786,   326,   633,   327,   634,   328,   635,   329,   636,   330,
     637,   331,   332,   333,   334,   557,   335,   460,   565,   336,
     337,   338,   339,   340,   341,   342,   343,   344,   345,   463,
     464,  1053,  1054,   582,  1156,  1055,  1056,   346,   469,   587,
     473,   890,   891,   965,   610,  1093,  1028,   883,   347,   416,
     417,   418,   420,   419,   427,   430,  1146,   348,   421,   422,
     424,   423,   428,   349,   425,   350,   429,   351,   426,   352,
     353,   354,   355,   356,   357,   358,   359,   360,   361,   362,
    1000,   363,   364,  1072,  1008,   861,   365,   366,   367,   368,
     369,   370,   611,   371,   878,   372,   431,   432,   660,   373,
     433,   374,   375,   540,   541,   376,   434,   435,   377,  1193,
     670,   378,   436,    64,   381,   382,    65,    66,   695,   696,
     697,   698,   699,   448,   700,   449,   450,   451,   701,   736,
     703,   742,   704,   705,   728,   729,   738,   815,   892,  1108,
     707,   452,   708,   709,   710,   730,   731,   732,   825,   599
};

/* YYTABLE[YYPACT[STATE-NUM]] -- What to do in state STATE-NUM.  If
   positive, shift that token.  If negative, reduce the rule whose
   number is the opposite.  If YYTABLE_NINF, syntax error.  */
static const yytype_int16 yytable[] =
{
      36,   501,    38,   453,   843,   455,    42,   456,   457,   458,
      46,    47,   461,   739,   789,   789,   740,   673,   737,   741,
     437,   547,   734,   498,   499,   702,   702,   727,   816,   817,
     747,   583,   831,   706,   706,   727,   702,   673,   498,   499,
     498,   499,   858,   727,   735,  1107,   542,   813,   506,   507,
     813,   509,   673,   511,   512,   498,   499,   831,   498,   499,
     813,   814,   673,   674,   889,   383,   885,   675,   676,   677,
     678,   679,   680,   929,   964,   466,   467,   675,   676,   677,
     678,   679,   680,   681,   923,   612,    32,    33,    34,   713,
     714,   715,   716,   717,   718,   719,   720,   721,   722,   723,
     724,     3,   925,   931,   493,   920,   921,   927,   630,    37,
     787,   787,   498,   499,   820,    39,   688,   831,   788,   788,
      73,    74,   494,   932,   933,   934,    40,   936,   937,   938,
     939,   940,   941,   498,   499,   579,   629,  1154,  1154,  1154,
    1154,   967,   661,   498,   499,   820,   777,   603,   972,   562,
     563,   666,   711,   711,    41,   832,   673,   674,   498,   499,
     584,   585,   673,   968,   778,   624,   625,  1059,   871,    43,
     973,   675,   676,   677,   678,   679,   680,   681,   829,    44,
     832,   744,   745,   836,    45,   437,  1083,   667,   668,   669,
    1086,  1087,   638,   639,   578,   641,   642,    68,  1107,  1107,
    1091,  1092,  1098,   649,    69,   438,   652,   439,   440,   441,
     442,   443,   673,   674,   831,   624,   625,   909,  1009,  1058,
    1153,  1155,   885,   775,    70,  1154,   673,   662,   733,    72,
    1049,   663,   680,   681,   664,   665,   746,   711,   711,    75,
     832,  1073,  1074,   966,   966,   897,   898,  1052,  1057,    76,
    1060,   966,    77,   751,   752,   673,  1051,   439,   440,   441,
     442,   443,   979,   980,   673,   674,  1231,  1232,   776,   981,
     982,   760,   673,   781,   782,   783,    78,   884,   784,   675,
     676,   677,   678,   679,  1157,  1159,    79,   675,   676,   677,
     678,   679,    80,   380,   824,   739,   673,   674,   740,   922,
     737,   918,   919,   785,   384,   385,   791,   792,   793,  1097,
     387,   749,   388,   844,   727,   727,   884,   884,   498,   499,
     496,   497,   673,   502,   503,  1196,   389,   390,   508,   833,
     391,   953,   392,   926,   927,  1058,   393,   675,   676,   677,
     678,   679,   680,   681,  1212,   444,   445,   446,  1151,   713,
     714,   715,   716,   717,   718,   719,   720,   721,   722,   723,
     724,   608,   687,   688,   689,   397,   500,  1158,  1158,   405,
     877,   612,   408,   409,   863,   410,   411,   687,   688,   689,
     485,   500,   899,   500,  1005,  1006,  1007,   687,   688,   689,
     412,   711,   413,   655,   656,   657,   658,   659,   500,   482,
     879,   500,   609,   725,   753,   754,   755,   756,  1158,   484,
     414,   486,   415,   879,   879,   692,  1194,   901,   902,   454,
     691,   459,  1191,  1192,   462,   692,   465,   726,   468,    35,
     472,   481,   914,   884,   504,   490,   491,   492,   917,   821,
     822,   739,   510,   513,   740,  1050,   737,  1137,   516,   514,
    1047,   515,   612,   612,   612,   823,   612,   612,   612,   612,
     612,   612,   517,   727,   702,   518,   544,   884,   519,   947,
     948,   520,  1048,   531,  1080,  1081,   500,   538,   539,   543,
     613,   687,   688,   689,   548,   549,   823,   687,   688,   689,
     550,   558,   612,   902,   545,   559,  1103,  1102,   560,   612,
     561,   500,   498,   499,   564,   566,   673,   674,   581,   617,
     444,   445,   446,   586,   691,   924,   950,   951,   614,   692,
     616,   675,   676,   677,   678,   679,  1120,  1121,   615,   618,
     619,  1195,   620,   682,   683,   684,   685,   687,   688,   689,
    1217,   640,   621,   952,   686,   954,  1010,   612,   447,   863,
     622,   687,   688,   689,   623,  1011,  1145,   627,   628,   739,
     648,  1021,   740,   643,   737,   645,   804,  1027,   902,   653,
     691,   926,   927,   654,   646,   692,   644,   748,  1038,   650,
     767,   688,  1042,   671,   672,  1172,  1173,  1176,   768,   687,
     688,   689,  1181,   769,   770,   773,   774,   687,   688,   689,
     794,   795,   863,  1067,  1068,  1069,  1070,   999,  1064,   796,
     771,    49,    50,    51,    52,    53,    54,    55,    56,  1079,
     830,   687,   688,   689,    -3,   797,   798,   884,   805,   799,
      48,  1211,   818,   437,  1213,  1214,  1215,   800,   612,  1033,
    1218,  1219,  1220,  1221,  1222,   830,  1224,   687,   688,   689,
     801,   802,   808,   806,   830,   439,   440,   441,   442,   443,
     809,   500,   810,   725,   812,   819,   828,  1234,  1235,   826,
      49,    50,    51,    52,    53,    54,    55,    56,  1124,  1075,
     691,   827,   837,   838,   839,   692,   840,   726,   862,  1082,
     675,   676,   677,   678,   679,   863,   841,   842,   673,   846,
     845,  1138,   847,   859,   865,   830,  1262,   848,   863,   851,
     849,   850,   852,  1105,  1149,   853,   860,   882,   854,   886,
     887,   855,   863,   856,   894,   857,   864,   868,  1164,   867,
     866,   869,  1113,  1114,  1115,   870,   872,   873,  1119,   880,
     875,  1122,   874,  1183,   551,   552,   553,   554,   555,   556,
     888,   612,   612,   876,   711,   713,   714,   715,   716,   717,
     718,   719,   720,   721,   722,   723,   724,   863,   881,   863,
     863,   863,   863,  1201,   893,  1203,  1204,  1205,  1206,   895,
     896,   900,   905,   903,   498,   499,   904,   906,   673,   674,
     907,   908,   910,   912,   911,  1169,   913,   916,   935,   945,
    1174,   942,   830,   943,   949,   944,   957,   969,   680,   681,
     978,   983,  1233,   963,   977,   713,   714,   715,   716,   717,
     718,   719,   720,   721,   722,   723,   724,   958,   955,   863,
     863,   687,   688,   689,   863,  1241,  1242,   956,   959,   960,
    1246,  1251,   962,   970,   971,   500,   974,   690,   975,   976,
     984,   863,   863,   985,   986,   987,  1263,  1259,  1260,   988,
     946,   989,   863,   862,   990,   991,   992,   993,  1269,   994,
     995,   693,   998,  1019,  1277,   996,  1012,  1023,  1024,   498,
     499,  1029,  1030,   673,   674,   997,  1001,  1002,  1003,  1035,
    1288,  1004,  1013,  1014,  1016,  1041,  1015,  1017,   675,   676,
     677,   678,   679,   680,   681,  1018,  1022,  1026,  1034,  1025,
     682,   683,   684,   685,  1037,  1031,   862,  1032,  1036,    57,
      58,   686,   498,   499,  1039,  1040,   673,   674,  1043,   927,
    1061,  1062,  1063,  1044,   498,   499,  1066,  1045,  1046,  1065,
    1071,  1076,  1085,  1084,  1089,  1090,   680,   681,  1077,    48,
    1088,  1094,  1123,   682,   683,   684,   685,  1095,   444,   445,
     446,  1096,  1099,  1100,   686,   713,   714,   715,   716,   717,
     718,   719,   720,   721,   722,   723,   724,   590,   591,   592,
     593,   594,   595,   596,   597,   598,  1101,  1104,   476,    49,
      50,    51,    52,    53,    54,    55,    56,  1106,   814,  1109,
    1110,  1111,  1112,  1116,  1117,  1126,  1135,  1118,  1078,   862,
    1125,  1127,  1140,  1141,  1128,  1130,  1129,  1144,   470,   471,
    1131,  1133,   862,  1132,  1136,   474,   475,  1134,  1142,  1147,
     477,   478,   479,   480,  1143,  1139,   862,  1148,   688,  1150,
    1152,   521,   522,   523,   524,   525,   526,   527,   528,   529,
    1177,  1160,   532,   533,  1161,   535,   536,   537,   588,   589,
    1162,   600,   601,   602,  1163,   604,   605,   606,   607,   834,
    1165,  1166,  1167,  1168,  1170,  1171,  1175,  1178,  1179,  1180,
    1200,   862,  1182,   862,   862,   862,   862,   567,  1198,   568,
     530,  1184,  1185,  1187,   534,  1188,  1190,   569,  1186,  1197,
     570,  1189,   571,   572,  1199,  1208,  1209,  1202,  1210,  1223,
     573,  1207,  1216,   687,   688,   689,  1225,  1226,   647,  1227,
    1228,  1229,   651,  1230,  1236,  1237,  1238,   500,  1252,   725,
     574,   575,   576,   577,   580,  1239,  1244,  1247,  1248,  1249,
    1250,  1240,  1253,   862,   862,  1243,   691,  1245,   862,  1254,
    1255,   692,  1256,   726,  1258,  1261,  1266,  1267,  1268,  1271,
    1284,  1272,  1257,  1270,  1276,   862,   862,  1280,  1282,  1285,
      67,  1264,  1265,  1286,    81,   379,   862,   712,   780,   772,
     928,   930,   790,   961,  1273,  1274,  1275,   483,  1020,  1278,
    1279,   743,   835,   915,  1281,     0,     0,   750,  1283,   546,
       0,     0,     0,  1287,     0,     0,     0,     0,   687,   688,
     689,     0,   757,   758,   759,     0,     0,     0,     0,     0,
       0,     0,   500,     0,   690,     0,   761,   762,     0,   763,
     764,   765,   766,     0,     0,     0,     0,     0,    57,    58,
       0,   691,     0,     0,     0,     0,   692,     0,   693,     0,
       0,   687,   688,   689,     0,     0,     0,     0,     0,     0,
       0,     0,     0,     0,     0,   500,     0,   690,     0,     0,
       0,     0,   803,     0,     0,     0,   807,   500,     0,   725,
       0,     0,     0,     0,   691,   811,     0,     0,     0,   692,
       0,   693,     0,     0,     0,     0,     0,     0,     0,     0,
       0,     0,     0,   726,    82,    83,    84,    85,    86,    87,
      88,    89,    90,    91,    92,    93,    94,    95,    96,    97,
      98,    99,   100,   101,   102,   103,   104,   105,   106,   107,
     108,   109,   110,   111,   112,   113,   114,   115,   116,   117,
     118,   119,   120,   121,   122,   123,   124,   125,   126,   127,
     128,   129,   130,   131,   132,   133,   134,   135,   136,   137,
     138,   139,   140,   141,   142,   143,   144,   145,   146,   147,
     148,   149,   150,   151,   152,   153,   154,   155,   156,   157,
     158,   159,   160,   161,   162,   163,   164,   165,   166,   167,
     168,   169,   170,   171,   172,   173,   174,   175,   176,   177,
     178,   179,   180,   181,   182,   183,   184,   185,   186,   187,
     188,   189,   190,   191,   192,   193,   194,   195,   196,   197,
     198,   199,   200,   201,   202,   203,   204,   205,   206,   207,
     208,   209,   210,   211,   212,   213,   214,   215,   216,   217,
     218,   219,   220,   221,   222,   223,   224,   225,   226,   227,
     228,   229,   230,   231,   232,   233,   234,   235,   236,   237,
     238,   239,   240,   241,   242,   243,   244,   245,   246,   247,
     248,   249,   250,   251,   252,   253,   254,   255,   256,   257,
     258,   259,   260,   261,   262,   263,   264,   265,   266,   267,
     268,   269,   270,   271,   272,   273,   274,   275,   276,   277,
     278,   279,   280,   281,   282,   283,   284,   285,   286,   287,
     288,   289,   290,   291,   292,   293,   294,   295,   296,   297,
     298,   299,   300,   301,   302,   303,   304,   305,   306,   307,
     308,   309,   310,   311,   312,   313,   314,   315,   316,   317,
     318,   319,   320,   321,   322,   567,     0,   568,     0,     0,
       0,     0,     0,     0,     0,   569,     0,     0,   570,     0,
     571,   572,     0,     0,     0,     0,     0,     0,   573,     4,
       5,     6,     7,     8,     9,    10,    11,    12,    13,    14,
      15,    16,     0,     0,     0,     0,     0,     0,   574,   575,
     576,   577
};

static const yytype_int16 yycheck[] =
{
       4,   397,     6,   332,   748,   334,    10,   336,   337,   338,
      14,    15,   341,   560,   633,   634,   560,     7,   560,   561,
       7,   450,   558,     3,     4,   548,   549,   550,   671,   672,
     566,   467,   702,   548,   549,   558,   559,     7,     3,     4,
       3,     4,   767,   566,   559,  1052,   435,   346,   401,   402,
     346,   404,     7,   406,   407,     3,     4,   727,     3,     4,
     346,   360,     7,     8,   360,    69,   800,    22,    23,    24,
      25,    26,    27,   847,   360,   344,   345,    22,    23,    24,
      25,    26,    27,    28,   842,   481,     3,     4,     5,    34,
      35,    36,    37,    38,    39,    40,    41,    42,    43,    44,
      45,     0,   846,   847,   334,   839,   840,   324,   504,   348,
     633,   634,     3,     4,     5,   348,   333,   787,   633,   634,
       7,     8,   352,   848,   849,   850,   348,   852,   853,   854,
     855,   856,   857,     3,     4,   464,     6,  1109,  1110,  1111,
    1112,   887,   538,     3,     4,     5,   334,   476,   894,   308,
     309,   540,   548,   549,   348,   702,     7,     8,     3,     4,
     306,   307,     7,   888,   352,     3,     4,   994,   787,   348,
     895,    22,    23,    24,    25,    26,    27,    28,   701,   348,
     727,   310,   311,   727,   348,     7,  1019,   338,   339,   340,
    1023,  1024,   521,   522,   463,   524,   525,     3,  1205,  1206,
     360,   361,  1035,   532,   347,    27,   535,    29,    30,    31,
      32,    33,     7,     8,   884,     3,     4,     5,   943,   993,
    1109,  1110,   956,   619,     8,  1197,     7,   362,   557,     7,
     988,   366,    27,    28,   369,   370,   565,   633,   634,     8,
     787,  1006,  1007,   886,   887,   809,   810,   991,   992,     7,
     994,   894,     7,   582,   583,     7,   990,    29,    30,    31,
      32,    33,   905,   906,     7,     8,  1205,  1206,   621,   912,
     913,   600,     7,   626,   627,   628,     7,   800,   631,    22,
      23,    24,    25,    26,  1111,  1112,   351,    22,    23,    24,
      25,    26,     7,   347,   690,   842,     7,     8,   842,   841,
     842,   837,   838,   632,   349,   348,   635,   636,   637,  1034,
     349,   580,   349,   749,   837,   838,   839,   840,     3,     4,
     395,   396,     7,   398,   399,  1152,   349,   349,   403,   725,
     349,   873,   349,   323,   324,  1109,   349,    22,    23,    24,
      25,    26,    27,    28,  1177,   332,   333,   334,  1106,    34,
      35,    36,    37,    38,    39,    40,    41,    42,    43,    44,
      45,   326,   332,   333,   334,   354,   346,  1111,  1112,   354,
     333,   767,   354,   333,   770,   332,   354,   332,   333,   334,
     384,   346,   811,   346,   327,   328,   329,   332,   333,   334,
     354,   787,   354,   341,   342,   343,   344,   345,   346,     7,
     796,   346,   367,   348,   312,   313,   314,   315,  1152,   347,
     354,     8,   354,   809,   810,   370,  1150,   813,   814,   354,
     365,   354,  1147,  1148,   354,   370,   354,   372,   354,   346,
     354,   354,   828,   956,   353,     6,     6,     6,   834,   330,
     331,   988,   335,   335,   988,   989,   988,  1090,   336,   347,
     986,   347,   848,   849,   850,   346,   852,   853,   854,   855,
     856,   857,   336,   986,   987,   336,   361,   990,   336,   865,
     866,   336,   987,   362,  1016,  1017,   346,   354,   354,   354,
     484,   332,   333,   334,   347,   347,   346,   332,   333,   334,
     347,   347,   888,   889,   361,   347,  1040,  1039,   347,   895,
     347,   346,     3,     4,   354,   347,     7,     8,   348,   348,
     332,   333,   334,   354,   365,   844,   869,   870,   347,   370,
     347,    22,    23,    24,    25,    26,  1068,  1069,   349,   348,
     350,  1150,   334,    34,    35,    36,    37,   332,   333,   334,
    1183,   365,   347,   872,    45,   874,   944,   943,   370,   945,
     347,   332,   333,   334,   347,   945,  1100,   347,   347,  1106,
     363,   957,  1106,   362,  1106,   366,   648,   348,   964,   365,
     365,   323,   324,   365,   357,   370,   362,   347,   974,   366,
     354,   333,   978,   332,   332,  1127,  1128,  1131,   354,   332,
     333,   334,  1136,   354,   347,     6,     6,   332,   333,   334,
     347,   347,   998,  1001,  1002,  1003,  1004,   936,   998,   363,
     614,    46,    47,    48,    49,    50,    51,    52,    53,  1015,
     702,   332,   333,   334,     0,   347,   347,  1150,   347,   363,
       6,  1175,   361,     7,  1178,  1179,  1180,   363,  1034,   968,
    1184,  1185,  1186,  1187,  1188,   727,  1190,   332,   333,   334,
     363,   363,   347,   363,   736,    29,    30,    31,    32,    33,
     363,   346,   363,   348,   354,   361,   348,  1209,  1210,   361,
      46,    47,    48,    49,    50,    51,    52,    53,  1076,  1008,
     365,   361,   347,   347,   347,   370,   347,   372,   770,  1018,
      22,    23,    24,    25,    26,  1091,   347,   347,     7,   347,
     349,  1091,   347,   326,   350,   787,  1250,   354,  1104,   347,
     354,   354,   354,  1042,  1104,   354,   368,   799,   354,   801,
     802,   354,  1118,   354,   806,   354,   347,   334,  1118,   347,
     350,   347,  1061,  1062,  1063,   347,   347,   347,  1067,   366,
     362,  1070,   347,  1139,   316,   317,   318,   319,   320,   321,
     354,  1147,  1148,   362,  1150,    34,    35,    36,    37,    38,
      39,    40,    41,    42,    43,    44,    45,  1163,   357,  1165,
    1166,  1167,  1168,  1163,   366,  1165,  1166,  1167,  1168,   354,
     366,   337,   332,   371,     3,     4,   371,   332,     7,     8,
     349,   349,   349,   332,   349,  1124,   332,   349,   362,   347,
    1129,   354,   884,   354,     6,   354,   360,   889,    27,    28,
     354,   349,  1208,   360,   347,    34,    35,    36,    37,    38,
      39,    40,    41,    42,    43,    44,    45,   364,   363,  1225,
    1226,   332,   333,   334,  1230,  1225,  1226,   363,   363,   363,
    1230,  1237,   364,   364,   363,   346,   363,   348,   364,   364,
     349,  1247,  1248,   349,   347,   347,  1252,  1247,  1248,   347,
     864,   347,  1258,   945,   347,   347,   347,   347,  1258,   347,
     354,   372,   363,   955,  1270,   354,   347,   959,   960,     3,
       4,   963,   964,     7,     8,   354,   354,   354,   354,   971,
    1286,   354,   349,   349,   347,   977,   350,   347,    22,    23,
      24,    25,    26,    27,    28,   347,   347,   347,   347,   364,
      34,    35,    36,    37,   362,   364,   998,   364,   364,   295,
     296,    45,     3,     4,   347,   347,     7,     8,   371,   324,
     366,   362,   362,   371,     3,     4,   362,   371,   371,   347,
     354,   354,   362,   364,  1026,  1027,    27,    28,   365,     6,
     347,   347,   325,    34,    35,    36,    37,   347,   332,   333,
     334,   347,   347,   363,    45,    34,    35,    36,    37,    38,
      39,    40,    41,    42,    43,    44,    45,   297,   298,   299,
     300,   301,   302,   303,   304,   305,   364,   347,   363,    46,
      47,    48,    49,    50,    51,    52,    53,   347,   360,   347,
     347,   347,   347,   364,   362,   347,  1088,   363,  1012,  1091,
     363,   347,  1094,  1095,   347,   364,   347,  1099,   353,   354,
     347,   364,  1104,   363,   347,   360,   361,   364,   362,   347,
     365,   366,   367,   368,   364,   361,  1118,   347,   333,   347,
     347,   416,   417,   418,   419,   420,   421,   422,   423,   424,
    1132,   347,   427,   428,   347,   430,   431,   432,   470,   471,
     347,   473,   474,   475,   363,   477,   478,   479,   480,   348,
     347,   347,   347,   347,   333,     6,   347,   347,   347,   347,
    1162,  1163,   349,  1165,  1166,  1167,  1168,   312,   366,   314,
     425,   347,   347,   347,   429,   347,   347,   322,   363,   347,
     325,   364,   327,   328,   362,   350,   347,   364,   347,   347,
     335,   364,   361,   332,   333,   334,   363,   363,   530,   347,
     364,   347,   534,   347,   364,   361,   361,   346,   361,   348,
     355,   356,   357,   358,   359,   364,   347,   347,   347,   347,
     347,  1223,   347,  1225,  1226,  1227,   365,  1229,  1230,   347,
     364,   370,   364,   372,   347,     6,   347,   347,   347,   347,
       6,   347,  1244,   350,   347,  1247,  1248,   347,   347,   347,
      18,  1253,  1254,   350,    59,    61,  1258,   549,   623,   616,
     847,   847,   634,   882,  1266,  1267,  1268,   382,   956,  1271,
    1272,   561,   726,   828,  1276,    -1,    -1,   581,  1280,   449,
      -1,    -1,    -1,  1285,    -1,    -1,    -1,    -1,   332,   333,
     334,    -1,   587,   588,   589,    -1,    -1,    -1,    -1,    -1,
      -1,    -1,   346,    -1,   348,    -1,   601,   602,    -1,   604,
     605,   606,   607,    -1,    -1,    -1,    -1,    -1,   295,   296,
      -1,   365,    -1,    -1,    -1,    -1,   370,    -1,   372,    -1,
      -1,   332,   333,   334,    -1,    -1,    -1,    -1,    -1,    -1,
      -1,    -1,    -1,    -1,    -1,   346,    -1,   348,    -1,    -1,
      -1,    -1,   647,    -1,    -1,    -1,   651,   346,    -1,   348,
      -1,    -1,    -1,    -1,   365,   660,    -1,    -1,    -1,   370,
      -1,   372,    -1,    -1,    -1,    -1,    -1,    -1,    -1,    -1,
      -1,    -1,    -1,   372,    54,    55,    56,    57,    58,    59,
      60,    61,    62,    63,    64,    65,    66,    67,    68,    69,
      70,    71,    72,    73,    74,    75,    76,    77,    78,    79,
      80,    81,    82,    83,    84,    85,    86,    87,    88,    89,
      90,    91,    92,    93,    94,    95,    96,    97,    98,    99,
     100,   101,   102,   103,   104,   105,   106,   107,   108,   109,
     110,   111,   112,   113,   114,   115,   116,   117,   118,   119,
     120,   121,   122,   123,   124,   125,   126,   127,   128,   129,
     130,   131,   132,   133,   134,   135,   136,   137,   138,   139,
     140,   141,   142,   143,   144,   145,   146,   147,   148,   149,
     150,   151,   152,   153,   154,   155,   156,   157,   158,   159,
     160,   161,   162,   163,   164,   165,   166,   167,   168,   169,
     170,   171,   172,   173,   174,   175,   176,   177,   178,   179,
     180,   181,   182,   183,   184,   185,   186,   187,   188,   189,
     190,   191,   192,   193,   194,   195,   196,   197,   198,   199,
     200,   201,   202,   203,   204,   205,   206,   207,   208,   209,
     210,   211,   212,   213,   214,   215,   216,   217,   218,   219,
     220,   221,   222,   223,   224,   225,   226,   227,   228,   229,
     230,   231,   232,   233,   234,   235,   236,   237,   238,   239,
     240,   241,   242,   243,   244,   245,   246,   247,   248,   249,
     250,   251,   252,   253,   254,   255,   256,   257,   258,   259,
     260,   261,   262,   263,   264,   265,   266,   267,   268,   269,
     270,   271,   272,   273,   274,   275,   276,   277,   278,   279,
     280,   281,   282,   283,   284,   285,   286,   287,   288,   289,
     290,   291,   292,   293,   294,   312,    -1,   314,    -1,    -1,
      -1,    -1,    -1,    -1,    -1,   322,    -1,    -1,   325,    -1,
     327,   328,    -1,    -1,    -1,    -1,    -1,    -1,   335,     9,
      10,    11,    12,    13,    14,    15,    16,    17,    18,    19,
      20,    21,    -1,    -1,    -1,    -1,    -1,    -1,   355,   356,
     357,   358
};

/* YYSTOS[STATE-NUM] -- The symbol kind of the accessing symbol of
   state STATE-NUM.  */
static const yytype_int16 yystos[] =
{
       0,   374,   375,     0,     9,    10,    11,    12,    13,    14,
      15,    16,    17,    18,    19,    20,    21,   376,   377,   379,
     380,   384,   386,   387,   388,   389,   390,   391,   392,   393,
     394,   395,     3,     4,     5,   346,   378,   348,   378,   348,
     348,   348,   378,   348,   348,   348,   378,   378,     6,    46,
      47,    48,    49,    50,    51,    52,    53,   295,   296,   396,
     397,   398,   399,   400,   536,   539,   540,   376,     3,   347,
       8,   385,     7,     7,     8,     8,     7,     7,     7,   351,
       7,   397,    54,    55,    56,    57,    58,    59,    60,    61,
      62,    63,    64,    65,    66,    67,    68,    69,    70,    71,
      72,    73,    74,    75,    76,    77,    78,    79,    80,    81,
      82,    83,    84,    85,    86,    87,    88,    89,    90,    91,
      92,    93,    94,    95,    96,    97,    98,    99,   100,   101,
     102,   103,   104,   105,   106,   107,   108,   109,   110,   111,
     112,   113,   114,   115,   116,   117,   118,   119,   120,   121,
     122,   123,   124,   125,   126,   127,   128,   129,   130,   131,
     132,   133,   134,   135,   136,   137,   138,   139,   140,   141,
     142,   143,   144,   145,   146,   147,   148,   149,   150,   151,
     152,   153,   154,   155,   156,   157,   158,   159,   160,   161,
     162,   163,   164,   165,   166,   167,   168,   169,   170,   171,
     172,   173,   174,   175,   176,   177,   178,   179,   180,   181,
     182,   183,   184,   185,   186,   187,   188,   189,   190,   191,
     192,   193,   194,   195,   196,   197,   198,   199,   200,   201,
     202,   203,   204,   205,   206,   207,   208,   209,   210,   211,
     212,   213,   214,   215,   216,   217,   218,   219,   220,   221,
     222,   223,   224,   225,   226,   227,   228,   229,   230,   231,
     232,   233,   234,   235,   236,   237,   238,   239,   240,   241,
     242,   243,   244,   245,   246,   247,   248,   249,   250,   251,
     252,   253,   254,   255,   256,   257,   258,   259,   260,   261,
     262,   263,   264,   265,   266,   267,   268,   269,   270,   271,
     272,   273,   274,   275,   276,   277,   278,   279,   280,   281,
     282,   283,   284,   285,   286,   287,   288,   289,   290,   291,
     292,   293,   294,   404,   419,   421,   424,   426,   428,   430,
     432,   434,   435,   436,   437,   439,   442,   443,   444,   445,
     446,   447,   448,   449,   450,   451,   460,   471,   480,   486,
     488,   490,   492,   493,   494,   495,   496,   497,   498,   499,
     500,   501,   502,   504,   505,   509,   510,   511,   512,   513,
     514,   516,   518,   522,   524,   525,   528,   531,   534,   399,
     347,   537,   538,   378,   349,   348,   383,   349,   349,   349,
     349,   349,   349,   349,   405,   406,   407,   354,   409,   410,
     411,   412,   413,   414,   415,   354,   416,   417,   354,   333,
     332,   354,   354,   354,   354,   354,   472,   473,   474,   476,
     475,   481,   482,   484,   483,   487,   491,   477,   485,   489,
     478,   519,   520,   523,   529,   530,   535,     7,    27,    29,
      30,    31,    32,    33,   332,   333,   334,   370,   546,   548,
     549,   550,   564,   550,   354,   550,   550,   550,   550,   354,
     440,   550,   354,   452,   453,   354,   453,   453,   354,   461,
     461,   461,   354,   463,   461,   461,   463,   461,   461,   461,
     461,   354,     7,   537,   347,   378,     8,   378,   381,   382,
       6,     6,     6,   334,   352,   401,   401,   401,     3,     4,
     346,   570,   401,   401,   353,   403,   403,   403,   401,   403,
     335,   403,   403,   335,   347,   347,   336,   336,   336,   336,
     336,   463,   463,   463,   463,   463,   463,   463,   463,   463,
     461,   362,   463,   463,   461,   463,   463,   463,   354,   354,
     526,   527,   527,   354,   361,   361,   549,   546,   347,   347,
     347,   316,   317,   318,   319,   320,   321,   438,   347,   347,
     347,   347,   308,   309,   354,   441,   347,   312,   314,   322,
     325,   327,   328,   335,   355,   356,   357,   358,   453,   550,
     359,   348,   456,   456,   306,   307,   354,   462,   462,   462,
     297,   298,   299,   300,   301,   302,   303,   304,   305,   572,
     462,   462,   462,   550,   462,   462,   462,   462,   326,   367,
     467,   515,   570,   378,   347,   349,   347,   348,   348,   350,
     334,   347,   347,   347,     3,     4,   408,   347,   347,     6,
     570,   418,   422,   425,   427,   429,   431,   433,   550,   550,
     365,   550,   550,   362,   362,   366,   357,   462,   363,   550,
     366,   462,   550,   365,   365,   341,   342,   343,   344,   345,
     521,   570,   362,   366,   369,   370,   527,   338,   339,   340,
     533,   332,   332,     7,     8,    22,    23,    24,    25,    26,
      27,    28,    34,    35,    36,    37,    45,   332,   333,   334,
     348,   365,   370,   372,   420,   541,   542,   543,   544,   545,
     547,   551,   552,   553,   555,   556,   557,   563,   565,   566,
     567,   570,   420,    34,    35,    36,    37,    38,    39,    40,
      41,    42,    43,    44,    45,   348,   372,   552,   557,   558,
     568,   569,   570,   550,   558,   557,   552,   553,   559,   566,
     568,   553,   554,   563,   310,   311,   550,   558,   347,   453,
     572,   550,   550,   312,   313,   314,   315,   463,   463,   463,
     550,   463,   463,   463,   463,   463,   463,   354,   354,   354,
     347,   378,   382,     6,     6,   570,   403,   334,   352,   402,
     402,   403,   403,   403,   403,   550,   423,   552,   557,   567,
     423,   550,   550,   550,   347,   347,   363,   347,   347,   363,
     363,   363,   363,   463,   545,   347,   363,   463,   347,   363,
     363,   463,   354,   346,   360,   560,   561,   561,   361,   361,
       5,   330,   331,   346,   570,   571,   361,   361,   348,   552,
     545,   547,   566,   570,   348,   569,   568,   347,   347,   347,
     347,   347,   347,   541,   456,   349,   347,   347,   354,   354,
     354,   347,   354,   354,   354,   354,   354,   354,   467,   326,
     368,   508,   545,   570,   347,   350,   350,   347,   334,   347,
     347,   567,   347,   347,   347,   362,   362,   333,   517,   570,
     366,   357,   545,   470,   552,   556,   545,   545,   354,   360,
     464,   465,   561,   366,   545,   354,   366,   517,   517,   546,
     337,   570,   570,   371,   371,   332,   332,   349,   349,     5,
     349,   349,   332,   332,   570,   571,   349,   570,   558,   558,
     556,   556,   553,   559,   550,   541,   323,   324,   454,   455,
     458,   541,   467,   467,   467,   362,   467,   467,   467,   467,
     467,   467,   354,   354,   354,   347,   378,   570,   570,     6,
     403,   403,   550,   553,   550,   363,   363,   360,   364,   363,
     363,   464,   364,   360,   360,   466,   561,   466,   467,   545,
     364,   363,   466,   467,   363,   364,   364,   347,   354,   561,
     561,   561,   561,   349,   349,   349,   347,   347,   347,   347,
     347,   347,   347,   347,   347,   354,   354,   354,   363,   550,
     503,   354,   354,   354,   354,   327,   328,   329,   507,   467,
     507,   508,   347,   349,   349,   350,   347,   347,   347,   545,
     470,   570,   347,   545,   545,   364,   347,   348,   469,   545,
     545,   364,   364,   550,   347,   545,   364,   362,   570,   347,
     347,   545,   570,   371,   371,   371,   371,   558,   557,   559,
     568,   556,   541,   454,   455,   458,   459,   541,   455,   459,
     541,   366,   362,   362,   508,   347,   362,   507,   507,   507,
     507,   354,   506,   506,   506,   550,   354,   365,   378,   570,
     553,   553,   550,   465,   364,   362,   465,   465,   347,   545,
     545,   360,   361,   468,   347,   347,   347,   467,   465,   347,
     363,   364,   553,   568,   347,   550,   347,   560,   562,   347,
     347,   347,   347,   550,   550,   550,   364,   362,   363,   550,
     553,   553,   550,   325,   507,   363,   347,   347,   347,   347,
     364,   347,   363,   364,   364,   545,   347,   561,   508,   361,
     545,   545,   362,   364,   545,   568,   479,   347,   347,   508,
     347,   559,   347,   457,   543,   457,   457,   459,   541,   459,
     347,   347,   347,   363,   508,   347,   347,   347,   347,   550,
     333,     6,   553,   553,   550,   347,   568,   545,   347,   347,
     347,   568,   349,   570,   347,   347,   363,   347,   347,   364,
     347,   467,   467,   532,   556,   567,   459,   347,   366,   362,
     545,   508,   364,   508,   508,   508,   508,   364,   350,   347,
     347,   568,   465,   568,   568,   568,   361,   561,   568,   568,
     568,   568,   568,   347,   568,   363,   363,   347,   364,   347,
     347,   562,   562,   570,   553,   553,   364,   361,   361,   364,
     545,   508,   508,   545,   347,   545,   508,   347,   347,   347,
     347,   570,   361,   347,   347,   364,   364,   545,   347,   508,
     508,     6,   568,   570,   545,   545,   347,   347,   347,   508,
     350,   347,   347,   545,   545,   545,   347,   570,   545,   545,
     347,   545,   347,   545,     6,   347,   350,   545,   570
};

/* YYR1[RULE-NUM] -- Symbol kind of the left-hand side of rule RULE-NUM.  */
static const yytype_int16 yyr1[] =
{
       0,   373,   375,   374,   376,   376,   377,   377,   377,   377,
     377,   377,   377,   377,   377,   377,   377,   377,   377,   378,
     378,   378,   378,   379,   380,   381,   382,   382,   382,   383,
     383,   385,   384,   386,   387,   387,   388,   389,   390,   391,
     392,   393,   394,   395,   396,   396,   396,   396,   396,   396,
     396,   396,   397,   397,   398,   398,   399,   399,   399,   399,
     399,   399,   399,   399,   399,   399,   399,   400,   401,   401,
     402,   402,   403,   403,   404,   405,   404,   406,   404,   407,
     404,   408,   404,   409,   404,   410,   404,   411,   404,   412,
     404,   413,   404,   404,   414,   404,   404,   404,   404,   404,
     404,   404,   415,   404,   404,   404,   404,   404,   416,   404,
     404,   417,   404,   404,   404,   404,   404,   418,   404,   419,
     419,   420,   420,   422,   421,   423,   423,   423,   425,   424,
     427,   426,   429,   428,   431,   430,   433,   432,   434,   434,
     434,   434,   434,   434,   434,   434,   435,   435,   435,   435,
     435,   435,   435,   435,   435,   435,   435,   435,   435,   435,
     436,   436,   436,   436,   436,   436,   437,   437,   437,   437,
     437,   437,   437,   437,   437,   437,   437,   437,   437,   437,
     437,   437,   437,   437,   437,   437,   437,   437,   437,   437,
     437,   437,   437,   438,   438,   438,   438,   438,   438,   439,
     439,   439,   440,   440,   441,   441,   442,   442,   442,   442,
     442,   442,   442,   442,   442,   442,   442,   442,   442,   442,
     442,   442,   443,   443,   443,   443,   443,   444,   444,   445,
     445,   446,   446,   446,   446,   447,   447,   447,   447,   447,
     447,   447,   447,   447,   447,   448,   449,   449,   450,   451,
     451,   451,   451,   451,   451,   451,   451,   451,   451,   451,
     451,   451,   451,   451,   451,   451,   451,   451,   451,   451,
     451,   451,   451,   451,   451,   451,   451,   451,   451,   452,
     452,   452,   452,   452,   452,   452,   452,   452,   452,   452,
     453,   453,   454,   455,   456,   457,   458,   458,   458,   458,
     459,   459,   459,   459,   460,   460,   460,   460,   460,   460,
     460,   460,   460,   461,   461,   462,   462,   462,   462,   463,
     464,   465,   465,   466,   466,   467,   468,   468,   469,   469,
     470,   472,   471,   473,   471,   474,   471,   475,   471,   476,
     471,   477,   471,   478,   479,   471,   481,   480,   482,   480,
     483,   480,   484,   480,   485,   480,   487,   486,   489,   488,
     491,   490,   492,   492,   492,   492,   492,   492,   492,   492,
     492,   492,   492,   493,   493,   493,   493,   493,   493,   493,
     493,   493,   493,   493,   494,   494,   494,   494,   494,   494,
     494,   494,   494,   494,   494,   495,   496,   497,   498,   498,
     498,   499,   500,   501,   502,   502,   503,   502,   504,   504,
     504,   505,   506,   506,   507,   507,   507,   508,   508,   509,
     510,   510,   510,   510,   510,   510,   510,   510,   510,   510,
     510,   511,   512,   513,   513,   513,   513,   514,   515,   515,
     515,   516,   517,   517,   517,   519,   518,   520,   518,   521,
     521,   521,   521,   521,   521,   523,   522,   524,   524,   524,
     525,   525,   525,   525,   525,   525,   525,   525,   525,   525,
     525,   525,   525,   526,   526,   526,   526,   527,   527,   529,
     528,   530,   528,   531,   531,   531,   532,   532,   533,   533,
     533,   534,   534,   534,   534,   534,   534,   534,   535,   534,
     536,   537,   537,   538,   539,   540,   541,   542,   543,   544,
     545,   545,   545,   545,   546,   546,   546,   546,   547,   548,
     548,   548,   548,   548,   549,   549,   550,   550,   551,   551,
     551,   551,   551,   552,   552,   553,   553,   554,   554,   555,
     555,   556,   556,   557,   557,   557,   558,   558,   558,   559,
     559,   559,   560,   560,   561,   561,   562,   563,   563,   564,
     564,   565,   565,   566,   566,   567,   567,   567,   567,   567,
     567,   567,   567,   567,   567,   567,   567,   568,   568,   568,
     568,   568,   569,   569,   569,   569,   569,   569,   569,   569,
     569,   569,   569,   569,   570,   570,   570,   570,   571,   571,
     572,   572,   572,   572,   572,   572,   572,   572,   572
};

/* YYR2[RULE-NUM] -- Number of symbols on the right-hand side of rule RULE-NUM.  */
static const yytype_int8 yyr2[] =
{
       0,     2,     0,     3,     0,     2,     1,     1,     1,     1,
       1,     1,     1,     1,     1,     1,     1,     1,     1,     1,
       1,     2,     1,     6,    11,     1,     1,     3,     0,     3,
       0,     0,     5,     4,     4,     4,     4,     2,     2,     2,
       1,    10,    10,    23,     1,     1,     1,     1,     1,     1,
       1,     1,     0,     2,     2,     1,     2,     2,     2,     2,
       2,     2,     2,     2,     1,     1,     1,     2,     2,     1,
       2,     1,     2,     2,     1,     0,     5,     0,     7,     0,
       7,     0,     5,     0,     5,     0,     5,     0,     3,     0,
       3,     0,     3,     1,     0,     3,     1,     1,     1,     1,
       1,     1,     0,     3,     1,     1,     1,     1,     0,     3,
       1,     0,     3,     1,     1,     1,     1,     0,     5,     3,
       3,     1,     1,     0,     5,     1,     1,     2,     0,     5,
       0,     5,     0,    11,     0,    13,     0,    13,     1,     1,
       1,     1,     1,     1,     4,     4,     1,     1,     1,     1,
       1,     1,     1,     1,     1,     1,     1,     1,     1,     1,
       1,     1,     1,     1,     1,     1,     1,     1,     1,     1,
       1,     1,     1,     1,     1,     1,     1,     1,     1,     1,
       1,     1,     1,     1,     1,     1,     1,     1,     1,     1,
       1,     1,     1,     1,     1,     1,     1,     1,     1,     4,
       8,     6,     2,     2,     2,     2,     1,     1,     1,     1,
       1,     1,     1,     1,     1,     1,     1,     1,     1,     1,
       1,     1,     1,     1,     1,     1,     1,     1,     1,     1,
       1,     8,     8,     8,    10,     1,     1,     1,     1,     1,
       1,     1,     1,     1,     1,     4,     1,     1,     1,     1,
       1,     1,     1,     1,     1,     1,     1,     1,     1,     1,
       1,     1,     1,     1,     1,     1,     1,     1,     1,     1,
       1,     1,     1,     1,     1,     1,     1,     1,     1,     2,
       2,     2,     2,     2,     2,     2,     2,     2,     2,     2,
       0,     2,     1,     1,     3,     1,     1,     3,     1,     1,
       1,     3,     3,     3,     5,    10,     8,     6,     4,    10,
       8,    11,     1,     2,     2,     2,     2,     2,     2,     2,
       1,     1,     2,     1,     2,     1,     7,     2,     7,     2,
       3,     0,    12,     0,    11,     0,    15,     0,    12,     0,
      12,     0,    12,     0,     0,    12,     0,    12,     0,    11,
       0,    12,     0,    12,     0,    12,     0,    17,     0,    17,
       0,     9,     1,     1,     1,     1,     1,     1,     1,     1,
       1,     1,     1,     1,     1,     1,     1,     1,     1,     1,
       1,     1,     1,     1,     1,     1,     1,     1,     1,     1,
       1,     1,     1,     1,     1,    20,    13,    16,     1,     1,
       1,     1,     1,     1,     9,    16,     0,    17,     1,     1,
       1,     3,     0,     2,     2,     2,     2,     1,     1,     1,
       1,     1,     1,     1,     1,     1,     1,     1,     1,     1,
       1,     1,     1,    11,    13,    14,    14,     1,     6,     8,
       9,     7,     1,     1,     3,     0,    11,     0,    11,     1,
       1,     1,     1,     1,     1,     0,    10,     1,     1,     1,
       1,     1,     1,     1,     1,     1,     1,     1,     1,     1,
       1,     1,     1,     2,     2,     2,     2,     0,     2,     0,
       3,     0,     3,     1,     1,     1,     1,     1,     1,     1,
       1,     1,     1,     1,     1,     1,     1,     1,     0,    11,
       1,     1,     2,     2,     2,     2,     1,     1,     1,     1,
       1,     1,     1,     1,     1,     1,     1,     1,     1,     1,
       1,     1,     1,     1,     1,     2,     1,     2,     1,     1,
       1,     1,     1,     1,     2,     1,     2,     1,     1,     1,
       2,     1,     1,     1,     1,     2,     1,     2,     1,     1,
       1,     1,     0,     2,     1,     2,     1,     5,     5,     5,
       5,     5,     5,     1,     1,     1,     3,     3,     4,     4,
       3,     3,     1,     1,     1,     1,     1,     1,     3,     1,
       4,     2,     1,     1,     1,     1,     1,     1,     1,     1,
       1,     1,     1,     1,     1,     2,     1,     2,     1,     2,
       1,     1,     1,     1,     1,     1,     1,     1,     1
};


enum { YYENOMEM = -2 };

#define yyerrok         (yyerrstatus = 0)
#define yyclearin       (yychar = YYEMPTY)

#define YYACCEPT        goto yyacceptlab
#define YYABORT         goto yyabortlab
#define YYERROR         goto yyerrorlab
#define YYNOMEM         goto yyexhaustedlab


#define YYRECOVERING()  (!!yyerrstatus)

#define YYBACKUP(Token, Value)                                    \
  do                                                              \
    if (yychar == YYEMPTY)                                        \
      {                                                           \
        yychar = (Token);                                         \
        yylval = (Value);                                         \
        YYPOPSTACK (yylen);                                       \
        yystate = *yyssp;                                         \
        goto yybackup;                                            \
      }                                                           \
    else                                                          \
      {                                                           \
        yyerror (YY_("syntax error: cannot back up")); \
        YYERROR;                                                  \
      }                                                           \
  while (0)

/* Backward compatibility with an undocumented macro.
   Use YYerror or YYUNDEF. */
#define YYERRCODE YYUNDEF


/* Enable debugging if requested.  */
#if YYDEBUG

# ifndef YYFPRINTF
#  include <stdio.h> /* INFRINGES ON USER NAME SPACE */
#  define YYFPRINTF fprintf
# endif

# define YYDPRINTF(Args)                        \
do {                                            \
  if (yydebug)                                  \
    YYFPRINTF Args;                             \
} while (0)




# define YY_SYMBOL_PRINT(Title, Kind, Value, Location)                    \
do {                                                                      \
  if (yydebug)                                                            \
    {                                                                     \
      YYFPRINTF (stderr, "%s ", Title);                                   \
      yy_symbol_print (stderr,                                            \
                  Kind, Value); \
      YYFPRINTF (stderr, "\n");                                           \
    }                                                                     \
} while (0)


/*-----------------------------------.
| Print this symbol's value on YYO.  |
`-----------------------------------*/

static void
yy_symbol_value_print (FILE *yyo,
                       yysymbol_kind_t yykind, YYSTYPE const * const yyvaluep)
{
  FILE *yyoutput = yyo;
  YY_USE (yyoutput);
  if (!yyvaluep)
    return;
  YY_IGNORE_MAYBE_UNINITIALIZED_BEGIN
  YY_USE (yykind);
  YY_IGNORE_MAYBE_UNINITIALIZED_END
}


/*---------------------------.
| Print this symbol on YYO.  |
`---------------------------*/

static void
yy_symbol_print (FILE *yyo,
                 yysymbol_kind_t yykind, YYSTYPE const * const yyvaluep)
{
  YYFPRINTF (yyo, "%s %s (",
             yykind < YYNTOKENS ? "token" : "nterm", yysymbol_name (yykind));

  yy_symbol_value_print (yyo, yykind, yyvaluep);
  YYFPRINTF (yyo, ")");
}

/*------------------------------------------------------------------.
| yy_stack_print -- Print the state stack from its BOTTOM up to its |
| TOP (included).                                                   |
`------------------------------------------------------------------*/

static void
yy_stack_print (yy_state_t *yybottom, yy_state_t *yytop)
{
  YYFPRINTF (stderr, "Stack now");
  for (; yybottom <= yytop; yybottom++)
    {
      int yybot = *yybottom;
      YYFPRINTF (stderr, " %d", yybot);
    }
  YYFPRINTF (stderr, "\n");
}

# define YY_STACK_PRINT(Bottom, Top)                            \
do {                                                            \
  if (yydebug)                                                  \
    yy_stack_print ((Bottom), (Top));                           \
} while (0)


/*------------------------------------------------.
| Report that the YYRULE is going to be reduced.  |
`------------------------------------------------*/

static void
yy_reduce_print (yy_state_t *yyssp, YYSTYPE *yyvsp,
                 int yyrule)
{
  int yylno = yyrline[yyrule];
  int yynrhs = yyr2[yyrule];
  int yyi;
  YYFPRINTF (stderr, "Reducing stack by rule %d (line %d):\n",
             yyrule - 1, yylno);
  /* The symbols being reduced.  */
  for (yyi = 0; yyi < yynrhs; yyi++)
    {
      YYFPRINTF (stderr, "   $%d = ", yyi + 1);
      yy_symbol_print (stderr,
                       YY_ACCESSING_SYMBOL (+yyssp[yyi + 1 - yynrhs]),
                       &yyvsp[(yyi + 1) - (yynrhs)]);
      YYFPRINTF (stderr, "\n");
    }
}

# define YY_REDUCE_PRINT(Rule)          \
do {                                    \
  if (yydebug)                          \
    yy_reduce_print (yyssp, yyvsp, Rule); \
} while (0)

/* Nonzero means print parse trace.  It is left uninitialized so that
   multiple parsers can coexist.  */
int yydebug;
#else /* !YYDEBUG */
# define YYDPRINTF(Args) ((void) 0)
# define YY_SYMBOL_PRINT(Title, Kind, Value, Location)
# define YY_STACK_PRINT(Bottom, Top)
# define YY_REDUCE_PRINT(Rule)
#endif /* !YYDEBUG */


/* YYINITDEPTH -- initial size of the parser's stacks.  */
#ifndef YYINITDEPTH
# define YYINITDEPTH 200
#endif

/* YYMAXDEPTH -- maximum size the stacks can grow to (effective only
   if the built-in stack extension method is used).

   Do not make this value too large; the results are undefined if
   YYSTACK_ALLOC_MAXIMUM < YYSTACK_BYTES (YYMAXDEPTH)
   evaluated with infinite-precision integer arithmetic.  */

#ifndef YYMAXDEPTH
# define YYMAXDEPTH 10000
#endif


/* Context of a parse error.  */
typedef struct
{
  yy_state_t *yyssp;
  yysymbol_kind_t yytoken;
} yypcontext_t;

/* Put in YYARG at most YYARGN of the expected tokens given the
   current YYCTX, and return the number of tokens stored in YYARG.  If
   YYARG is null, return the number of expected tokens (guaranteed to
   be less than YYNTOKENS).  Return YYENOMEM on memory exhaustion.
   Return 0 if there are more than YYARGN expected tokens, yet fill
   YYARG up to YYARGN. */
static int
yypcontext_expected_tokens (const yypcontext_t *yyctx,
                            yysymbol_kind_t yyarg[], int yyargn)
{
  /* Actual size of YYARG. */
  int yycount = 0;
  int yyn = yypact[+*yyctx->yyssp];
  if (!yypact_value_is_default (yyn))
    {
      /* Start YYX at -YYN if negative to avoid negative indexes in
         YYCHECK.  In other words, skip the first -YYN actions for
         this state because they are default actions.  */
      int yyxbegin = yyn < 0 ? -yyn : 0;
      /* Stay within bounds of both yycheck and yytname.  */
      int yychecklim = YYLAST - yyn + 1;
      int yyxend = yychecklim < YYNTOKENS ? yychecklim : YYNTOKENS;
      int yyx;
      for (yyx = yyxbegin; yyx < yyxend; ++yyx)
        if (yycheck[yyx + yyn] == yyx && yyx != YYSYMBOL_YYerror
            && !yytable_value_is_error (yytable[yyx + yyn]))
          {
            if (!yyarg)
              ++yycount;
            else if (yycount == yyargn)
              return 0;
            else
              yyarg[yycount++] = YY_CAST (yysymbol_kind_t, yyx);
          }
    }
  if (yyarg && yycount == 0 && 0 < yyargn)
    yyarg[0] = YYSYMBOL_YYEMPTY;
  return yycount;
}




#ifndef yystrlen
# if defined __GLIBC__ && defined _STRING_H
#  define yystrlen(S) (YY_CAST (YYPTRDIFF_T, strlen (S)))
# else
/* Return the length of YYSTR.  */
static YYPTRDIFF_T
yystrlen (const char *yystr)
{
  YYPTRDIFF_T yylen;
  for (yylen = 0; yystr[yylen]; yylen++)
    continue;
  return yylen;
}
# endif
#endif

#ifndef yystpcpy
# if defined __GLIBC__ && defined _STRING_H && defined _GNU_SOURCE
#  define yystpcpy stpcpy
# else
/* Copy YYSRC to YYDEST, returning the address of the terminating '\0' in
   YYDEST.  */
static char *
yystpcpy (char *yydest, const char *yysrc)
{
  char *yyd = yydest;
  const char *yys = yysrc;

  while ((*yyd++ = *yys++) != '\0')
    continue;

  return yyd - 1;
}
# endif
#endif

#ifndef yytnamerr
/* Copy to YYRES the contents of YYSTR after stripping away unnecessary
   quotes and backslashes, so that it's suitable for yyerror.  The
   heuristic is that double-quoting is unnecessary unless the string
   contains an apostrophe, a comma, or backslash (other than
   backslash-backslash).  YYSTR is taken from yytname.  If YYRES is
   null, do not copy; instead, return the length of what the result
   would have been.  */
static YYPTRDIFF_T
yytnamerr (char *yyres, const char *yystr)
{
  if (*yystr == '"')
    {
      YYPTRDIFF_T yyn = 0;
      char const *yyp = yystr;
      for (;;)
        switch (*++yyp)
          {
          case '\'':
          case ',':
            goto do_not_strip_quotes;

          case '\\':
            if (*++yyp != '\\')
              goto do_not_strip_quotes;
            else
              goto append;

          append:
          default:
            if (yyres)
              yyres[yyn] = *yyp;
            yyn++;
            break;

          case '"':
            if (yyres)
              yyres[yyn] = '\0';
            return yyn;
          }
    do_not_strip_quotes: ;
    }

  if (yyres)
    return yystpcpy (yyres, yystr) - yyres;
  else
    return yystrlen (yystr);
}
#endif


static int
yy_syntax_error_arguments (const yypcontext_t *yyctx,
                           yysymbol_kind_t yyarg[], int yyargn)
{
  /* Actual size of YYARG. */
  int yycount = 0;
  /* There are many possibilities here to consider:
     - If this state is a consistent state with a default action, then
       the only way this function was invoked is if the default action
       is an error action.  In that case, don't check for expected
       tokens because there are none.
     - The only way there can be no lookahead present (in yychar) is if
       this state is a consistent state with a default action.  Thus,
       detecting the absence of a lookahead is sufficient to determine
       that there is no unexpected or expected token to report.  In that
       case, just report a simple "syntax error".
     - Don't assume there isn't a lookahead just because this state is a
       consistent state with a default action.  There might have been a
       previous inconsistent state, consistent state with a non-default
       action, or user semantic action that manipulated yychar.
     - Of course, the expected token list depends on states to have
       correct lookahead information, and it depends on the parser not
       to perform extra reductions after fetching a lookahead from the
       scanner and before detecting a syntax error.  Thus, state merging
       (from LALR or IELR) and default reductions corrupt the expected
       token list.  However, the list is correct for canonical LR with
       one exception: it will still contain any token that will not be
       accepted due to an error action in a later state.
  */
  if (yyctx->yytoken != YYSYMBOL_YYEMPTY)
    {
      int yyn;
      if (yyarg)
        yyarg[yycount] = yyctx->yytoken;
      ++yycount;
      yyn = yypcontext_expected_tokens (yyctx,
                                        yyarg ? yyarg + 1 : yyarg, yyargn - 1);
      if (yyn == YYENOMEM)
        return YYENOMEM;
      else
        yycount += yyn;
    }
  return yycount;
}

/* Copy into *YYMSG, which is of size *YYMSG_ALLOC, an error message
   about the unexpected token YYTOKEN for the state stack whose top is
   YYSSP.

   Return 0 if *YYMSG was successfully written.  Return -1 if *YYMSG is
   not large enough to hold the message.  In that case, also set
   *YYMSG_ALLOC to the required number of bytes.  Return YYENOMEM if the
   required number of bytes is too large to store.  */
static int
yysyntax_error (YYPTRDIFF_T *yymsg_alloc, char **yymsg,
                const yypcontext_t *yyctx)
{
  enum { YYARGS_MAX = 5 };
  /* Internationalized format string. */
  const char *yyformat = YY_NULLPTR;
  /* Arguments of yyformat: reported tokens (one for the "unexpected",
     one per "expected"). */
  yysymbol_kind_t yyarg[YYARGS_MAX];
  /* Cumulated lengths of YYARG.  */
  YYPTRDIFF_T yysize = 0;

  /* Actual size of YYARG. */
  int yycount = yy_syntax_error_arguments (yyctx, yyarg, YYARGS_MAX);
  if (yycount == YYENOMEM)
    return YYENOMEM;

  switch (yycount)
    {
#define YYCASE_(N, S)                       \
      case N:                               \
        yyformat = S;                       \
        break
    default: /* Avoid compiler warnings. */
      YYCASE_(0, YY_("syntax error"));
      YYCASE_(1, YY_("syntax error, unexpected %s"));
      YYCASE_(2, YY_("syntax error, unexpected %s, expecting %s"));
      YYCASE_(3, YY_("syntax error, unexpected %s, expecting %s or %s"));
      YYCASE_(4, YY_("syntax error, unexpected %s, expecting %s or %s or %s"));
      YYCASE_(5, YY_("syntax error, unexpected %s, expecting %s or %s or %s or %s"));
#undef YYCASE_
    }

  /* Compute error message size.  Don't count the "%s"s, but reserve
     room for the terminator.  */
  yysize = yystrlen (yyformat) - 2 * yycount + 1;
  {
    int yyi;
    for (yyi = 0; yyi < yycount; ++yyi)
      {
        YYPTRDIFF_T yysize1
          = yysize + yytnamerr (YY_NULLPTR, yytname[yyarg[yyi]]);
        if (yysize <= yysize1 && yysize1 <= YYSTACK_ALLOC_MAXIMUM)
          yysize = yysize1;
        else
          return YYENOMEM;
      }
  }

  if (*yymsg_alloc < yysize)
    {
      *yymsg_alloc = 2 * yysize;
      if (! (yysize <= *yymsg_alloc
             && *yymsg_alloc <= YYSTACK_ALLOC_MAXIMUM))
        *yymsg_alloc = YYSTACK_ALLOC_MAXIMUM;
      return -1;
    }

  /* Avoid sprintf, as that infringes on the user's name space.
     Don't have undefined behavior even if the translation
     produced a string with the wrong number of "%s"s.  */
  {
    char *yyp = *yymsg;
    int yyi = 0;
    while ((*yyp = *yyformat) != '\0')
      if (*yyp == '%' && yyformat[1] == 's' && yyi < yycount)
        {
          yyp += yytnamerr (yyp, yytname[yyarg[yyi++]]);
          yyformat += 2;
        }
      else
        {
          ++yyp;
          ++yyformat;
        }
  }
  return 0;
}


/*-----------------------------------------------.
| Release the memory associated to this symbol.  |
`-----------------------------------------------*/

static void
yydestruct (const char *yymsg,
            yysymbol_kind_t yykind, YYSTYPE *yyvaluep)
{
  YY_USE (yyvaluep);
  if (!yymsg)
    yymsg = "Deleting";
  YY_SYMBOL_PRINT (yymsg, yykind, yyvaluep, yylocationp);

  YY_IGNORE_MAYBE_UNINITIALIZED_BEGIN
  YY_USE (yykind);
  YY_IGNORE_MAYBE_UNINITIALIZED_END
}


/* Lookahead token kind.  */
int yychar;

/* The semantic value of the lookahead symbol.  */
YYSTYPE yylval;
/* Number of syntax errors so far.  */
int yynerrs;




/*----------.
| yyparse.  |
`----------*/

int
yyparse (void)
{
    yy_state_fast_t yystate = 0;
    /* Number of tokens to shift before error messages enabled.  */
    int yyerrstatus = 0;

    /* Refer to the stacks through separate pointers, to allow yyoverflow
       to reallocate them elsewhere.  */

    /* Their size.  */
    YYPTRDIFF_T yystacksize = YYINITDEPTH;

    /* The state stack: array, bottom, top.  */
    yy_state_t yyssa[YYINITDEPTH];
    yy_state_t *yyss = yyssa;
    yy_state_t *yyssp = yyss;

    /* The semantic value stack: array, bottom, top.  */
    YYSTYPE yyvsa[YYINITDEPTH];
    YYSTYPE *yyvs = yyvsa;
    YYSTYPE *yyvsp = yyvs;

  int yyn;
  /* The return value of yyparse.  */
  int yyresult;
  /* Lookahead symbol kind.  */
  yysymbol_kind_t yytoken = YYSYMBOL_YYEMPTY;
  /* The variables used to return semantic value and location from the
     action routines.  */
  YYSTYPE yyval;

  /* Buffer for error messages, and its allocated size.  */
  char yymsgbuf[128];
  char *yymsg = yymsgbuf;
  YYPTRDIFF_T yymsg_alloc = sizeof yymsgbuf;

#define YYPOPSTACK(N)   (yyvsp -= (N), yyssp -= (N))

  /* The number of symbols on the RHS of the reduced rule.
     Keep to zero when no symbol should be popped.  */
  int yylen = 0;

  YYDPRINTF ((stderr, "Starting parse\n"));

  yychar = YYEMPTY; /* Cause a token to be read.  */

  goto yysetstate;


/*------------------------------------------------------------.
| yynewstate -- push a new state, which is found in yystate.  |
`------------------------------------------------------------*/
yynewstate:
  /* In all cases, when you get here, the value and location stacks
     have just been pushed.  So pushing a state here evens the stacks.  */
  yyssp++;


/*--------------------------------------------------------------------.
| yysetstate -- set current state (the top of the stack) to yystate.  |
`--------------------------------------------------------------------*/
yysetstate:
  YYDPRINTF ((stderr, "Entering state %d\n", yystate));
  YY_ASSERT (0 <= yystate && yystate < YYNSTATES);
  YY_IGNORE_USELESS_CAST_BEGIN
  *yyssp = YY_CAST (yy_state_t, yystate);
  YY_IGNORE_USELESS_CAST_END
  YY_STACK_PRINT (yyss, yyssp);

  if (yyss + yystacksize - 1 <= yyssp)
#if !defined yyoverflow && !defined YYSTACK_RELOCATE
    YYNOMEM;
#else
    {
      /* Get the current used size of the three stacks, in elements.  */
      YYPTRDIFF_T yysize = yyssp - yyss + 1;

# if defined yyoverflow
      {
        /* Give user a chance to reallocate the stack.  Use copies of
           these so that the &'s don't force the real ones into
           memory.  */
        yy_state_t *yyss1 = yyss;
        YYSTYPE *yyvs1 = yyvs;

        /* Each stack pointer address is followed by the size of the
           data in use in that stack, in bytes.  This used to be a
           conditional around just the two extra args, but that might
           be undefined if yyoverflow is a macro.  */
        yyoverflow (YY_("memory exhausted"),
                    &yyss1, yysize * YYSIZEOF (*yyssp),
                    &yyvs1, yysize * YYSIZEOF (*yyvsp),
                    &yystacksize);
        yyss = yyss1;
        yyvs = yyvs1;
      }
# else /* defined YYSTACK_RELOCATE */
      /* Extend the stack our own way.  */
      if (YYMAXDEPTH <= yystacksize)
        YYNOMEM;
      yystacksize *= 2;
      if (YYMAXDEPTH < yystacksize)
        yystacksize = YYMAXDEPTH;

      {
        yy_state_t *yyss1 = yyss;
        union yyalloc *yyptr =
          YY_CAST (union yyalloc *,
                   YYSTACK_ALLOC (YY_CAST (YYSIZE_T, YYSTACK_BYTES (yystacksize))));
        if (! yyptr)
          YYNOMEM;
        YYSTACK_RELOCATE (yyss_alloc, yyss);
        YYSTACK_RELOCATE (yyvs_alloc, yyvs);
#  undef YYSTACK_RELOCATE
        if (yyss1 != yyssa)
          YYSTACK_FREE (yyss1);
      }
# endif

      yyssp = yyss + yysize - 1;
      yyvsp = yyvs + yysize - 1;

      YY_IGNORE_USELESS_CAST_BEGIN
      YYDPRINTF ((stderr, "Stack size increased to %ld\n",
                  YY_CAST (long, yystacksize)));
      YY_IGNORE_USELESS_CAST_END

      if (yyss + yystacksize - 1 <= yyssp)
        YYABORT;
    }
#endif /* !defined yyoverflow && !defined YYSTACK_RELOCATE */


  if (yystate == YYFINAL)
    YYACCEPT;

  goto yybackup;


/*-----------.
| yybackup.  |
`-----------*/
yybackup:
  /* Do appropriate processing given the current state.  Read a
     lookahead token if we need one and don't already have one.  */

  /* First try to decide what to do without reference to lookahead token.  */
  yyn = yypact[yystate];
  if (yypact_value_is_default (yyn))
    goto yydefault;

  /* Not known => get a lookahead token if don't already have one.  */

  /* YYCHAR is either empty, or end-of-input, or a valid lookahead.  */
  if (yychar == YYEMPTY)
    {
      YYDPRINTF ((stderr, "Reading a token\n"));
      yychar = yylex ();
    }

  if (yychar <= YYEOF)
    {
      yychar = YYEOF;
      yytoken = YYSYMBOL_YYEOF;
      YYDPRINTF ((stderr, "Now at end of input.\n"));
    }
  else if (yychar == YYerror)
    {
      /* The scanner already issued an error message, process directly
         to error recovery.  But do not keep the error token as
         lookahead, it is too special and may lead us to an endless
         loop in error recovery. */
      yychar = YYUNDEF;
      yytoken = YYSYMBOL_YYerror;
      goto yyerrlab1;
    }
  else
    {
      yytoken = YYTRANSLATE (yychar);
      YY_SYMBOL_PRINT ("Next token is", yytoken, &yylval, &yylloc);
    }

  /* If the proper action on seeing token YYTOKEN is to reduce or to
     detect an error, take that action.  */
  yyn += yytoken;
  if (yyn < 0 || YYLAST < yyn || yycheck[yyn] != yytoken)
    goto yydefault;
  yyn = yytable[yyn];
  if (yyn <= 0)
    {
      if (yytable_value_is_error (yyn))
        goto yyerrlab;
      yyn = -yyn;
      goto yyreduce;
    }

  /* Count tokens shifted since error; after three, turn off error
     status.  */
  if (yyerrstatus)
    yyerrstatus--;

  /* Shift the lookahead token.  */
  YY_SYMBOL_PRINT ("Shifting", yytoken, &yylval, &yylloc);
  yystate = yyn;
  YY_IGNORE_MAYBE_UNINITIALIZED_BEGIN
  *++yyvsp = yylval;
  YY_IGNORE_MAYBE_UNINITIALIZED_END

  /* Discard the shifted token.  */
  yychar = YYEMPTY;
  goto yynewstate;


/*-----------------------------------------------------------.
| yydefault -- do the default action for the current state.  |
`-----------------------------------------------------------*/
yydefault:
  yyn = yydefact[yystate];
  if (yyn == 0)
    goto yyerrlab;
  goto yyreduce;


/*-----------------------------.
| yyreduce -- do a reduction.  |
`-----------------------------*/
yyreduce:
  /* yyn is the number of a rule to reduce with.  */
  yylen = yyr2[yyn];

  /* If YYLEN is nonzero, implement the default value of the action:
     '$$ = $1'.

     Otherwise, the following line sets YYVAL to garbage.
     This behavior is undocumented and Bison
     users should not rely upon it.  Assigning to YYVAL
     unconditionally makes the parser a bit smaller, and it avoids a
     GCC warning that YYVAL may be used uninitialized.  */
  yyval = yyvsp[1-yylen];


  YY_REDUCE_PRINT (yyn);
  switch (yyn)
    {
  case 2: /* $@1: %empty  */
#line 752 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                   { new_shader(); }
#line 3271 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 19: /* const_val: T_FLOAT  */
#line 771 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                             { (yyval.unum) = fui((yyvsp[0].flt)); }
#line 3277 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 20: /* const_val: T_INT  */
#line 772 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                             { (yyval.unum) = (yyvsp[0].num);      }
#line 3283 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 21: /* const_val: '-' T_INT  */
#line 773 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                             { (yyval.unum) = -(yyvsp[0].num);     }
#line 3289 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 22: /* const_val: T_HEX  */
#line 774 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                             { (yyval.unum) = (yyvsp[0].unum);      }
#line 3295 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 23: /* localsize_header: T_A_LOCALSIZE const_val ',' const_val ',' const_val  */
#line 776 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                                       {
                       variant->local_size[0] = (yyvsp[-4].unum);
                       variant->local_size[1] = (yyvsp[-2].unum);
                       variant->local_size[2] = (yyvsp[0].unum);
}
#line 3305 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 24: /* const_header: T_A_CONST '(' T_CONSTANT ')' const_val ',' const_val ',' const_val ',' const_val  */
#line 782 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                                                                    {
                       add_const((yyvsp[-8].num), (yyvsp[-6].unum), (yyvsp[-4].unum), (yyvsp[-2].unum), (yyvsp[0].unum));
}
#line 3313 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 25: /* buf_header_init_val: const_val  */
#line 786 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                { add_buf_init_val((yyvsp[0].unum)); }
#line 3319 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 29: /* buf_header_addr_reg: '(' T_CONSTANT ')'  */
#line 792 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                      {
                       assert(((yyvsp[-1].num) & 0x1) == 0);  /* half-reg not allowed */
                       unsigned reg = (yyvsp[-1].num) >> 1;

                       info->buf_addr_regs[info->num_bufs - 1] = reg;
                       /* reserve space in immediates for the actual value to be plugged in later: */
                       add_const((yyvsp[-1].num), 0, 0, 0, 0);
}
#line 3332 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 31: /* $@2: %empty  */
#line 802 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                     {
                       int idx = info->num_bufs++;
                       assert(idx < MAX_BUFS);
                       info->buf_sizes[idx] = (yyvsp[0].unum);
}
#line 3342 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 33: /* invocationid_header: T_A_INVOCATIONID '(' T_REGISTER ')'  */
#line 808 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                         {
                       assert(((yyvsp[-1].num) & 0x1) == 0);  /* half-reg not allowed */
                       unsigned reg = (yyvsp[-1].num) >> 1;
                       add_sysval(reg, 0x7, SYSTEM_VALUE_LOCAL_INVOCATION_ID);
}
#line 3352 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 34: /* wgid_header: T_A_WGID '(' T_REGISTER ')'  */
#line 814 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                               {
                       assert(((yyvsp[-1].num) & 0x1) == 0);  /* half-reg not allowed */
                       unsigned reg = (yyvsp[-1].num) >> 1;
                       assert(variant->compiler->gen >= 5);
                       assert(reg >= regid(48, 0)); /* must be a high reg */
                       add_sysval(reg, 0x7, SYSTEM_VALUE_WORKGROUP_ID);
}
#line 3364 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 35: /* wgid_header: T_A_WGID '(' T_CONSTANT ')'  */
#line 821 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                               {
                       assert(((yyvsp[-1].num) & 0x1) == 0);  /* half-reg not allowed */
                       unsigned reg = (yyvsp[-1].num) >> 1;
                       assert(variant->compiler->gen < 5);
                       info->wgid = reg;
}
#line 3375 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 36: /* numwg_header: T_A_NUMWG '(' T_CONSTANT ')'  */
#line 828 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                {
                       assert(((yyvsp[-1].num) & 0x1) == 0);  /* half-reg not allowed */
                       unsigned reg = (yyvsp[-1].num) >> 1;
                       info->numwg = reg;
                       /* reserve space in immediates for the actual value to be plugged in later: */
                       if (variant->compiler->gen >= 5)
                          add_const((yyvsp[-1].num), 0, 0, 0, 0);
}
#line 3388 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 37: /* branchstack_header: T_A_BRANCHSTACK const_val  */
#line 837 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { variant->branchstack = (yyvsp[0].unum); }
#line 3394 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 38: /* pvtmem_header: T_A_PVTMEM const_val  */
#line 839 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                    { variant->pvtmem_size = (yyvsp[0].unum); }
#line 3400 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 39: /* localmem_header: T_A_LOCALMEM const_val  */
#line 841 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                        { variant->shared_size = (yyvsp[0].unum); }
#line 3406 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 40: /* earlypreamble_header: T_A_EARLYPREAMBLE  */
#line 843 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                        { variant->early_preamble = 1; }
#line 3412 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 41: /* in_header: T_A_IN '(' T_REGISTER ')' T_IDENTIFIER '(' T_IDENTIFIER '=' integer ')'  */
#line 846 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                                                           { }
#line 3418 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 42: /* out_header: T_A_OUT '(' T_REGISTER ')' T_IDENTIFIER '(' T_IDENTIFIER '=' integer ')'  */
#line 848 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                                                            { }
#line 3424 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 43: /* tex_header: T_A_TEX '(' T_REGISTER ')' T_IDENTIFIER '=' integer ',' T_IDENTIFIER '=' integer ',' T_IDENTIFIER '=' integer ',' T_IDENTIFIER '=' integer ',' T_IDENTIFIER '=' integer  */
#line 855 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                              { }
#line 3430 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 44: /* iflag: T_SY  */
#line 857 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                          { iflags.flags |= IR3_INSTR_SY; }
#line 3436 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 45: /* iflag: T_SS  */
#line 858 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                          { iflags.flags |= IR3_INSTR_SS; }
#line 3442 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 46: /* iflag: T_JP  */
#line 859 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                          { iflags.flags |= IR3_INSTR_JP; }
#line 3448 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 47: /* iflag: T_EQ_FLAG  */
#line 860 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                             { iflags.flags |= IR3_INSTR_EQ; }
#line 3454 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 48: /* iflag: T_SAT  */
#line 861 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                          { iflags.flags |= IR3_INSTR_SAT; }
#line 3460 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 49: /* iflag: T_RPT  */
#line 862 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                          { iflags.repeat = (yyvsp[0].num); }
#line 3466 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 50: /* iflag: T_UL  */
#line 863 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                          { iflags.flags |= IR3_INSTR_UL; }
#line 3472 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 51: /* iflag: T_NOP  */
#line 864 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                          { iflags.nop = (yyvsp[0].tok); }
#line 3478 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 61: /* instr: iflags cat5_instr  */
#line 877 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                     { fixup_cat5_s2en(); }
#line 3484 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 67: /* label: T_IDENTIFIER ':'  */
#line 884 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                    { new_label((yyvsp[-1].str)); }
#line 3490 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 68: /* cat0_src1: '!' T_P0  */
#line 886 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { instr->cat0.inv1 = true; (yyval.reg) = new_src((62 << 3) + (yyvsp[0].num), IR3_REG_PREDICATE); }
#line 3496 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 69: /* cat0_src1: T_P0  */
#line 887 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { (yyval.reg) = new_src((62 << 3) + (yyvsp[0].num), IR3_REG_PREDICATE); }
#line 3502 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 70: /* cat0_src2: '!' T_P0  */
#line 889 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { instr->cat0.inv2 = true; (yyval.reg) = new_src((62 << 3) + (yyvsp[0].num), IR3_REG_PREDICATE); }
#line 3508 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 71: /* cat0_src2: T_P0  */
#line 890 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { (yyval.reg) = new_src((62 << 3) + (yyvsp[0].num), IR3_REG_PREDICATE); }
#line 3514 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 72: /* cat0_immed: '#' integer  */
#line 892 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { instr->cat0.immed = (yyvsp[0].num); }
#line 3520 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 73: /* cat0_immed: '#' T_IDENTIFIER  */
#line 893 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                    { ralloc_steal(instr, (void *)(yyvsp[0].str)); instr->cat0.target_label = (yyvsp[0].str); }
#line 3526 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 74: /* cat0_instr: T_OP_NOP  */
#line 895 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_NOP); }
#line 3532 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 75: /* $@3: %empty  */
#line 896 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_BR);   }
#line 3538 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 77: /* $@4: %empty  */
#line 897 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_BRAO); }
#line 3544 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 79: /* $@5: %empty  */
#line 898 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_BRAA); }
#line 3550 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 81: /* $@6: %empty  */
#line 899 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                         { new_instr(OPC_BRAC)->cat0.idx = (yyvsp[0].num); }
#line 3556 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 83: /* $@7: %empty  */
#line 900 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_BANY); }
#line 3562 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 85: /* $@8: %empty  */
#line 901 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_BALL); }
#line 3568 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 87: /* $@9: %empty  */
#line 902 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_BRAX); }
#line 3574 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 89: /* $@10: %empty  */
#line 903 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_JUMP); }
#line 3580 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 91: /* $@11: %empty  */
#line 904 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_CALL); }
#line 3586 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 93: /* cat0_instr: T_OP_RET  */
#line 905 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_RET); }
#line 3592 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 94: /* $@12: %empty  */
#line 906 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_KILL); }
#line 3598 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 96: /* cat0_instr: T_OP_END  */
#line 907 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_END); }
#line 3604 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 97: /* cat0_instr: T_OP_EMIT  */
#line 908 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_EMIT); }
#line 3610 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 98: /* cat0_instr: T_OP_CUT  */
#line 909 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_CUT); }
#line 3616 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 99: /* cat0_instr: T_OP_CHMASK  */
#line 910 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_CHMASK); }
#line 3622 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 100: /* cat0_instr: T_OP_CHSH  */
#line 911 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_CHSH); }
#line 3628 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 101: /* cat0_instr: T_OP_FLOW_REV  */
#line 912 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_FLOW_REV); }
#line 3634 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 102: /* $@13: %empty  */
#line 913 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_BKT); }
#line 3640 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 104: /* cat0_instr: T_OP_STKS  */
#line 914 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_STKS); }
#line 3646 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 105: /* cat0_instr: T_OP_STKR  */
#line 915 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_STKR); }
#line 3652 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 106: /* cat0_instr: T_OP_XSET  */
#line 916 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_XSET); }
#line 3658 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 107: /* cat0_instr: T_OP_XCLR  */
#line 917 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_XCLR); }
#line 3664 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 108: /* $@14: %empty  */
#line 918 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_GETONE); }
#line 3670 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 110: /* cat0_instr: T_OP_DBG  */
#line 919 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_DBG); }
#line 3676 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 111: /* $@15: %empty  */
#line 920 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_SHPS); }
#line 3682 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 113: /* cat0_instr: T_OP_SHPE  */
#line 921 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_SHPE); }
#line 3688 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 114: /* cat0_instr: T_OP_PREDT  */
#line 922 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_PREDT); }
#line 3694 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 115: /* cat0_instr: T_OP_PREDF  */
#line 923 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_PREDF); }
#line 3700 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 116: /* cat0_instr: T_OP_PREDE  */
#line 924 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_PREDE); }
#line 3706 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 117: /* $@16: %empty  */
#line 925 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                        { new_instr(OPC_GETLAST); }
#line 3712 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 119: /* cat1_opc: T_OP_MOV '.' T_CAT1_TYPE_TYPE  */
#line 927 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                 {
                       parse_type_type(new_instr(OPC_MOV), (yyvsp[0].str));
}
#line 3720 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 120: /* cat1_opc: T_OP_COV '.' T_CAT1_TYPE_TYPE  */
#line 930 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                 {
                       parse_type_type(new_instr(OPC_MOV), (yyvsp[0].str));
}
#line 3728 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 123: /* $@17: %empty  */
#line 937 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       {
                       new_instr(OPC_MOVMSK);
                       instr->cat1.src_type = TYPE_U32;
                       instr->cat1.dst_type = TYPE_U32;
                   }
#line 3738 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 124: /* cat1_movmsk: T_OP_MOVMSK '.' T_W $@17 dst_reg  */
#line 941 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                             {
                       if (((yyvsp[-2].num) % 32) != 0)
                          yyerror("w# must be multiple of 32");
                       if ((yyvsp[-2].num) < 32)
                          yyerror("w# must be at least 32");

                       int num = (yyvsp[-2].num) / 32;

                       instr->repeat = num - 1;
                       instr->dsts[0]->wrmask = (1 << num) - 1;
                   }
#line 3754 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 128: /* $@18: %empty  */
#line 957 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       {
                       new_instr(OPC_MOV);
                       instr->cat1.src_type = TYPE_U16;
                       instr->cat1.dst_type = TYPE_U16;
                       new_dst((61 << 3) + 2, IR3_REG_HALF);
                   }
#line 3765 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 130: /* $@19: %empty  */
#line 964 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                      {
                       new_instr(OPC_MOV);
                       instr->cat1.src_type = TYPE_S16;
                       instr->cat1.dst_type = TYPE_S16;
                       new_dst((61 << 3), IR3_REG_HALF);
                   }
#line 3776 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 132: /* $@20: %empty  */
#line 971 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                 { parse_type_type(new_instr(OPC_SWZ), (yyvsp[0].str)); }
#line 3782 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 134: /* $@21: %empty  */
#line 973 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                 { parse_type_type(new_instr(OPC_GAT), (yyvsp[0].str)); }
#line 3788 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 136: /* $@22: %empty  */
#line 975 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                 { parse_type_type(new_instr(OPC_SCT), (yyvsp[0].str)); }
#line 3794 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 146: /* cat2_opc_1src: T_OP_ABSNEG_F  */
#line 987 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_ABSNEG_F); }
#line 3800 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 147: /* cat2_opc_1src: T_OP_ABSNEG_S  */
#line 988 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_ABSNEG_S); }
#line 3806 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 148: /* cat2_opc_1src: T_OP_CLZ_B  */
#line 989 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_CLZ_B); }
#line 3812 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 149: /* cat2_opc_1src: T_OP_CLZ_S  */
#line 990 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_CLZ_S); }
#line 3818 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 150: /* cat2_opc_1src: T_OP_SIGN_F  */
#line 991 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SIGN_F); }
#line 3824 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 151: /* cat2_opc_1src: T_OP_FLOOR_F  */
#line 992 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_FLOOR_F); }
#line 3830 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 152: /* cat2_opc_1src: T_OP_CEIL_F  */
#line 993 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_CEIL_F); }
#line 3836 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 153: /* cat2_opc_1src: T_OP_RNDNE_F  */
#line 994 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_RNDNE_F); }
#line 3842 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 154: /* cat2_opc_1src: T_OP_RNDAZ_F  */
#line 995 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_RNDAZ_F); }
#line 3848 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 155: /* cat2_opc_1src: T_OP_TRUNC_F  */
#line 996 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_TRUNC_F); }
#line 3854 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 156: /* cat2_opc_1src: T_OP_NOT_B  */
#line 997 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_NOT_B); }
#line 3860 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 157: /* cat2_opc_1src: T_OP_BFREV_B  */
#line 998 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_BFREV_B); }
#line 3866 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 158: /* cat2_opc_1src: T_OP_SETRM  */
#line 999 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SETRM); }
#line 3872 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 159: /* cat2_opc_1src: T_OP_CBITS_B  */
#line 1000 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_CBITS_B); }
#line 3878 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 160: /* cat2_opc_2src_cnd: T_OP_CMPS_F  */
#line 1002 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_CMPS_F); }
#line 3884 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 161: /* cat2_opc_2src_cnd: T_OP_CMPS_U  */
#line 1003 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_CMPS_U); }
#line 3890 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 162: /* cat2_opc_2src_cnd: T_OP_CMPS_S  */
#line 1004 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_CMPS_S); }
#line 3896 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 163: /* cat2_opc_2src_cnd: T_OP_CMPV_F  */
#line 1005 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_CMPV_F); }
#line 3902 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 164: /* cat2_opc_2src_cnd: T_OP_CMPV_U  */
#line 1006 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_CMPV_U); }
#line 3908 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 165: /* cat2_opc_2src_cnd: T_OP_CMPV_S  */
#line 1007 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_CMPV_S); }
#line 3914 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 166: /* cat2_opc_2src: T_OP_ADD_F  */
#line 1009 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_ADD_F); }
#line 3920 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 167: /* cat2_opc_2src: T_OP_MIN_F  */
#line 1010 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MIN_F); }
#line 3926 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 168: /* cat2_opc_2src: T_OP_MAX_F  */
#line 1011 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MAX_F); }
#line 3932 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 169: /* cat2_opc_2src: T_OP_MUL_F  */
#line 1012 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MUL_F); }
#line 3938 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 170: /* cat2_opc_2src: T_OP_ADD_U  */
#line 1013 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_ADD_U); }
#line 3944 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 171: /* cat2_opc_2src: T_OP_ADD_S  */
#line 1014 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_ADD_S); }
#line 3950 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 172: /* cat2_opc_2src: T_OP_SUB_U  */
#line 1015 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SUB_U); }
#line 3956 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 173: /* cat2_opc_2src: T_OP_SUB_S  */
#line 1016 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SUB_S); }
#line 3962 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 174: /* cat2_opc_2src: T_OP_MIN_U  */
#line 1017 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MIN_U); }
#line 3968 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 175: /* cat2_opc_2src: T_OP_MIN_S  */
#line 1018 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MIN_S); }
#line 3974 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 176: /* cat2_opc_2src: T_OP_MAX_U  */
#line 1019 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MAX_U); }
#line 3980 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 177: /* cat2_opc_2src: T_OP_MAX_S  */
#line 1020 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MAX_S); }
#line 3986 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 178: /* cat2_opc_2src: T_OP_AND_B  */
#line 1021 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_AND_B); }
#line 3992 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 179: /* cat2_opc_2src: T_OP_OR_B  */
#line 1022 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_OR_B); }
#line 3998 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 180: /* cat2_opc_2src: T_OP_XOR_B  */
#line 1023 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_XOR_B); }
#line 4004 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 181: /* cat2_opc_2src: T_OP_MUL_U24  */
#line 1024 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MUL_U24); }
#line 4010 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 182: /* cat2_opc_2src: T_OP_MUL_S24  */
#line 1025 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MUL_S24); }
#line 4016 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 183: /* cat2_opc_2src: T_OP_MULL_U  */
#line 1026 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MULL_U); }
#line 4022 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 184: /* cat2_opc_2src: T_OP_SHL_B  */
#line 1027 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SHL_B); }
#line 4028 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 185: /* cat2_opc_2src: T_OP_SHR_B  */
#line 1028 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SHR_B); }
#line 4034 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 186: /* cat2_opc_2src: T_OP_ASHR_B  */
#line 1029 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_ASHR_B); }
#line 4040 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 187: /* cat2_opc_2src: T_OP_BARY_F  */
#line 1030 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_BARY_F); }
#line 4046 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 188: /* cat2_opc_2src: T_OP_FLAT_B  */
#line 1031 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_FLAT_B); }
#line 4052 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 189: /* cat2_opc_2src: T_OP_MGEN_B  */
#line 1032 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MGEN_B); }
#line 4058 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 190: /* cat2_opc_2src: T_OP_GETBIT_B  */
#line 1033 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_GETBIT_B); }
#line 4064 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 191: /* cat2_opc_2src: T_OP_SHB  */
#line 1034 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SHB); }
#line 4070 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 192: /* cat2_opc_2src: T_OP_MSAD  */
#line 1035 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MSAD); }
#line 4076 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 193: /* cond: T_LT  */
#line 1037 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->cat2.condition = IR3_COND_LT; }
#line 4082 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 194: /* cond: T_LE  */
#line 1038 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->cat2.condition = IR3_COND_LE; }
#line 4088 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 195: /* cond: T_GT  */
#line 1039 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->cat2.condition = IR3_COND_GT; }
#line 4094 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 196: /* cond: T_GE  */
#line 1040 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->cat2.condition = IR3_COND_GE; }
#line 4100 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 197: /* cond: T_EQ  */
#line 1041 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->cat2.condition = IR3_COND_EQ; }
#line 4106 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 198: /* cond: T_NE  */
#line 1042 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->cat2.condition = IR3_COND_NE; }
#line 4112 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 202: /* cat3_dp_signedness: '.' T_MIXED  */
#line 1048 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                 { instr->cat3.signedness = IR3_SRC_MIXED; }
#line 4118 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 203: /* cat3_dp_signedness: '.' T_UNSIGNED  */
#line 1049 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                 { instr->cat3.signedness = IR3_SRC_UNSIGNED; }
#line 4124 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 204: /* cat3_dp_pack: '.' T_LOW  */
#line 1051 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                 { instr->cat3.packed = IR3_SRC_PACKED_LOW; }
#line 4130 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 205: /* cat3_dp_pack: '.' T_HIGH  */
#line 1052 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                 { instr->cat3.packed = IR3_SRC_PACKED_HIGH; }
#line 4136 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 206: /* cat3_opc: T_OP_MAD_U16  */
#line 1054 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MAD_U16); }
#line 4142 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 207: /* cat3_opc: T_OP_MADSH_U16  */
#line 1055 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MADSH_U16); }
#line 4148 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 208: /* cat3_opc: T_OP_MAD_S16  */
#line 1056 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MAD_S16); }
#line 4154 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 209: /* cat3_opc: T_OP_MADSH_M16  */
#line 1057 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MADSH_M16); }
#line 4160 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 210: /* cat3_opc: T_OP_MAD_U24  */
#line 1058 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MAD_U24); }
#line 4166 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 211: /* cat3_opc: T_OP_MAD_S24  */
#line 1059 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MAD_S24); }
#line 4172 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 212: /* cat3_opc: T_OP_MAD_F16  */
#line 1060 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MAD_F16); }
#line 4178 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 213: /* cat3_opc: T_OP_MAD_F32  */
#line 1061 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_MAD_F32); }
#line 4184 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 214: /* cat3_opc: T_OP_SEL_B16  */
#line 1062 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SEL_B16); }
#line 4190 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 215: /* cat3_opc: T_OP_SEL_B32  */
#line 1063 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SEL_B32); }
#line 4196 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 216: /* cat3_opc: T_OP_SEL_S16  */
#line 1064 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SEL_S16); }
#line 4202 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 217: /* cat3_opc: T_OP_SEL_S32  */
#line 1065 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SEL_S32); }
#line 4208 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 218: /* cat3_opc: T_OP_SEL_F16  */
#line 1066 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SEL_F16); }
#line 4214 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 219: /* cat3_opc: T_OP_SEL_F32  */
#line 1067 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SEL_F32); }
#line 4220 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 220: /* cat3_opc: T_OP_SAD_S16  */
#line 1068 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SAD_S16); }
#line 4226 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 221: /* cat3_opc: T_OP_SAD_S32  */
#line 1069 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SAD_S32); }
#line 4232 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 222: /* cat3_imm_reg_opc: T_OP_SHRM  */
#line 1071 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SHRM); }
#line 4238 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 223: /* cat3_imm_reg_opc: T_OP_SHLM  */
#line 1072 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SHLM); }
#line 4244 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 224: /* cat3_imm_reg_opc: T_OP_SHRG  */
#line 1073 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SHRG); }
#line 4250 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 225: /* cat3_imm_reg_opc: T_OP_SHLG  */
#line 1074 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SHLG); }
#line 4256 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 226: /* cat3_imm_reg_opc: T_OP_ANDG  */
#line 1075 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_ANDG); }
#line 4262 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 227: /* cat3_wmm: T_OP_WMM  */
#line 1077 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_WMM); }
#line 4268 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 228: /* cat3_wmm: T_OP_WMM_ACCU  */
#line 1078 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_WMM_ACCU); }
#line 4274 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 229: /* cat3_dp: T_OP_DP2ACC  */
#line 1080 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_DP2ACC); }
#line 4280 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 230: /* cat3_dp: T_OP_DP4ACC  */
#line 1081 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_DP4ACC); }
#line 4286 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 235: /* cat4_opc: T_OP_RCP  */
#line 1088 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_RCP); }
#line 4292 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 236: /* cat4_opc: T_OP_RSQ  */
#line 1089 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_RSQ); }
#line 4298 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 237: /* cat4_opc: T_OP_LOG2  */
#line 1090 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_LOG2); }
#line 4304 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 238: /* cat4_opc: T_OP_EXP2  */
#line 1091 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_EXP2); }
#line 4310 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 239: /* cat4_opc: T_OP_SIN  */
#line 1092 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SIN); }
#line 4316 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 240: /* cat4_opc: T_OP_COS  */
#line 1093 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_COS); }
#line 4322 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 241: /* cat4_opc: T_OP_SQRT  */
#line 1094 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SQRT); }
#line 4328 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 242: /* cat4_opc: T_OP_HRSQ  */
#line 1095 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_HRSQ); }
#line 4334 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 243: /* cat4_opc: T_OP_HLOG2  */
#line 1096 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_HLOG2); }
#line 4340 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 244: /* cat4_opc: T_OP_HEXP2  */
#line 1097 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_HEXP2); }
#line 4346 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 246: /* cat5_opc_dsxypp: T_OP_DSXPP_1  */
#line 1101 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_DSXPP_1)->cat5.type = TYPE_F32; }
#line 4352 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 247: /* cat5_opc_dsxypp: T_OP_DSYPP_1  */
#line 1102 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_DSYPP_1)->cat5.type = TYPE_F32; }
#line 4358 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 248: /* cat5_opc_isam: T_OP_ISAM  */
#line 1104 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_ISAM)->flags |= IR3_INSTR_INV_1D; }
#line 4364 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 249: /* cat5_opc: T_OP_ISAML  */
#line 1106 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_ISAML); }
#line 4370 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 250: /* cat5_opc: T_OP_ISAMM  */
#line 1107 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_ISAMM); }
#line 4376 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 251: /* cat5_opc: T_OP_SAM  */
#line 1108 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SAM); }
#line 4382 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 252: /* cat5_opc: T_OP_SAMB  */
#line 1109 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SAMB); }
#line 4388 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 253: /* cat5_opc: T_OP_SAML  */
#line 1110 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SAML); }
#line 4394 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 254: /* cat5_opc: T_OP_SAMGQ  */
#line 1111 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SAMGQ); }
#line 4400 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 255: /* cat5_opc: T_OP_GETLOD  */
#line 1112 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_GETLOD); }
#line 4406 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 256: /* cat5_opc: T_OP_CONV  */
#line 1113 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_CONV); }
#line 4412 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 257: /* cat5_opc: T_OP_CONVM  */
#line 1114 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_CONVM); }
#line 4418 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 258: /* cat5_opc: T_OP_GETSIZE  */
#line 1115 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_GETSIZE); }
#line 4424 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 259: /* cat5_opc: T_OP_GETBUF  */
#line 1116 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_GETBUF); }
#line 4430 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 260: /* cat5_opc: T_OP_GETPOS  */
#line 1117 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_GETPOS); }
#line 4436 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 261: /* cat5_opc: T_OP_GETINFO  */
#line 1118 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_GETINFO); }
#line 4442 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 262: /* cat5_opc: T_OP_DSX  */
#line 1119 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_DSX); }
#line 4448 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 263: /* cat5_opc: T_OP_DSY  */
#line 1120 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_DSY); }
#line 4454 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 264: /* cat5_opc: T_OP_GATHER4R  */
#line 1121 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_GATHER4R); }
#line 4460 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 265: /* cat5_opc: T_OP_GATHER4G  */
#line 1122 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_GATHER4G); }
#line 4466 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 266: /* cat5_opc: T_OP_GATHER4B  */
#line 1123 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_GATHER4B); }
#line 4472 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 267: /* cat5_opc: T_OP_GATHER4A  */
#line 1124 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_GATHER4A); }
#line 4478 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 268: /* cat5_opc: T_OP_SAMGP0  */
#line 1125 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SAMGP0); }
#line 4484 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 269: /* cat5_opc: T_OP_SAMGP1  */
#line 1126 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SAMGP1); }
#line 4490 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 270: /* cat5_opc: T_OP_SAMGP2  */
#line 1127 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SAMGP2); }
#line 4496 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 271: /* cat5_opc: T_OP_SAMGP3  */
#line 1128 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_SAMGP3); }
#line 4502 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 272: /* cat5_opc: T_OP_RGETPOS  */
#line 1129 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_RGETPOS); }
#line 4508 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 273: /* cat5_opc: T_OP_RGETINFO  */
#line 1130 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_RGETINFO); }
#line 4514 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 274: /* cat5_opc: T_OP_BRCST_A  */
#line 1131 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_BRCST_ACTIVE); }
#line 4520 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 275: /* cat5_opc: T_OP_QSHUFFLE_BRCST  */
#line 1132 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_instr(OPC_QUAD_SHUFFLE_BRCST); }
#line 4526 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 276: /* cat5_opc: T_OP_QSHUFFLE_H  */
#line 1133 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_instr(OPC_QUAD_SHUFFLE_HORIZ); }
#line 4532 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 277: /* cat5_opc: T_OP_QSHUFFLE_V  */
#line 1134 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_instr(OPC_QUAD_SHUFFLE_VERT); }
#line 4538 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 278: /* cat5_opc: T_OP_QSHUFFLE_DIAG  */
#line 1135 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_instr(OPC_QUAD_SHUFFLE_DIAG); }
#line 4544 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 279: /* cat5_flag: '.' T_3D  */
#line 1137 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->flags |= IR3_INSTR_3D; }
#line 4550 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 280: /* cat5_flag: '.' 'a'  */
#line 1138 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->flags |= IR3_INSTR_A; }
#line 4556 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 281: /* cat5_flag: '.' 'o'  */
#line 1139 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->flags |= IR3_INSTR_O; }
#line 4562 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 282: /* cat5_flag: '.' 'p'  */
#line 1140 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->flags |= IR3_INSTR_P; }
#line 4568 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 283: /* cat5_flag: '.' 's'  */
#line 1141 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->flags |= IR3_INSTR_S; }
#line 4574 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 284: /* cat5_flag: '.' T_S2EN  */
#line 1142 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->flags |= IR3_INSTR_S2EN; }
#line 4580 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 285: /* cat5_flag: '.' T_1D  */
#line 1143 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->flags &= ~IR3_INSTR_INV_1D; }
#line 4586 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 286: /* cat5_flag: '.' T_UNIFORM  */
#line 1144 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { }
#line 4592 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 287: /* cat5_flag: '.' T_NONUNIFORM  */
#line 1145 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                     { instr->flags |= IR3_INSTR_NONUNIF; }
#line 4598 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 288: /* cat5_flag: '.' T_BASE  */
#line 1146 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->flags |= IR3_INSTR_B; instr->cat5.tex_base = (yyvsp[0].tok); }
#line 4604 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 289: /* cat5_flag: '.' T_W  */
#line 1147 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->cat5.cluster_size = (yyvsp[0].num); }
#line 4610 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 292: /* cat5_samp: T_SAMP  */
#line 1151 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->cat5.samp = (yyvsp[0].tok); }
#line 4616 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 293: /* cat5_tex: T_TEX  */
#line 1152 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->cat5.tex = (yyvsp[0].tok); }
#line 4622 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 294: /* cat5_type: '(' type ')'  */
#line 1153 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->cat5.type = (yyvsp[-1].type); }
#line 4628 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 295: /* cat5_a1: src_a1  */
#line 1154 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->flags |= IR3_INSTR_A1EN; }
#line 4634 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 311: /* cat5_instr: cat5_opc_isam '.' 'v' cat5_flags cat5_type dst_reg ',' src_gpr src_uoffset ',' cat5_samp_tex_all  */
#line 1173 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                                                                                    { instr->flags |= IR3_INSTR_V; }
#line 4640 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 312: /* cat5_instr: T_OP_TCINV  */
#line 1174 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                              { new_instr(OPC_TCINV); }
#line 4646 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 313: /* cat6_typed: '.' T_UNTYPED  */
#line 1176 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->cat6.typed = 0; }
#line 4652 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 314: /* cat6_typed: '.' T_TYPED  */
#line 1177 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->cat6.typed = 1; }
#line 4658 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 315: /* cat6_dim: '.' T_1D  */
#line 1179 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                             { instr->cat6.d = 1; }
#line 4664 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 316: /* cat6_dim: '.' T_2D  */
#line 1180 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                             { instr->cat6.d = 2; }
#line 4670 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 317: /* cat6_dim: '.' T_3D  */
#line 1181 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                             { instr->cat6.d = 3; }
#line 4676 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 318: /* cat6_dim: '.' T_4D  */
#line 1182 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                             { instr->cat6.d = 4; }
#line 4682 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 319: /* cat6_type: '.' type  */
#line 1184 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                             { instr->cat6.type = (yyvsp[0].type); }
#line 4688 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 320: /* cat6_imm_offset: offset  */
#line 1185 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                             { new_src(0, IR3_REG_IMMED)->iim_val = (yyvsp[0].num); }
#line 4694 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 323: /* cat6_dst_offset: offset  */
#line 1188 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                             { instr->cat6.dst_offset = (yyvsp[0].num); }
#line 4700 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 325: /* cat6_immed: integer  */
#line 1191 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                             { instr->cat6.iim_val = (yyvsp[0].num); }
#line 4706 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 326: /* cat6_a6xx_global_address_pt3: '<' '<' integer offset '<' '<' integer  */
#line 1194 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                          {
                        assert((yyvsp[0].num) == 2);
                        new_src(0, IR3_REG_IMMED)->uim_val = (yyvsp[-4].num) - 2;
                        new_src(0, IR3_REG_IMMED)->uim_val = (yyvsp[-3].num);
                   }
#line 4716 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 327: /* cat6_a6xx_global_address_pt3: '+' cat6_reg_or_immed  */
#line 1199 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                         {
                        // Dummy src to smooth the difference between a6xx and a7xx
                        new_src(0, IR3_REG_IMMED)->uim_val = 0;
                   }
#line 4725 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 328: /* cat6_a6xx_global_address_pt2: '(' src offset ')' '<' '<' integer  */
#line 1205 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                      {
                        assert((yyvsp[0].num) == 2);
                        new_src(0, IR3_REG_IMMED)->uim_val = 0;
                        new_src(0, IR3_REG_IMMED)->uim_val = (yyvsp[-4].num);
                   }
#line 4735 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 331: /* $@23: %empty  */
#line 1216 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                              { new_instr(OPC_LDG); }
#line 4741 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 333: /* $@24: %empty  */
#line 1217 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                              { new_instr(OPC_LDG_A); }
#line 4747 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 335: /* $@25: %empty  */
#line 1218 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                              { new_instr(OPC_LDG_K); }
#line 4753 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 337: /* $@26: %empty  */
#line 1219 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                              { new_instr(OPC_LDP); }
#line 4759 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 339: /* $@27: %empty  */
#line 1220 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                              { new_instr(OPC_LDL); }
#line 4765 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 341: /* $@28: %empty  */
#line 1221 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                              { new_instr(OPC_LDLW); }
#line 4771 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 343: /* $@29: %empty  */
#line 1222 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                              { new_instr(OPC_LDLV); }
#line 4777 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 344: /* $@30: %empty  */
#line 1222 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                                                                  {
                       new_src(0, IR3_REG_IMMED)->iim_val = (yyvsp[-1].num);
                   }
#line 4785 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 346: /* $@31: %empty  */
#line 1226 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                              { new_instr(OPC_STG); dummy_dst(); }
#line 4791 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 348: /* $@32: %empty  */
#line 1227 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                              { new_instr(OPC_STG_A); dummy_dst(); }
#line 4797 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 350: /* $@33: %empty  */
#line 1228 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                             { new_instr(OPC_STP); dummy_dst(); }
#line 4803 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 352: /* $@34: %empty  */
#line 1229 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                             { new_instr(OPC_STL); dummy_dst(); }
#line 4809 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 354: /* $@35: %empty  */
#line 1230 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                             { new_instr(OPC_STLW); dummy_dst(); }
#line 4815 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 356: /* $@36: %empty  */
#line 1232 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                             { new_instr(OPC_LDIB); }
#line 4821 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 358: /* $@37: %empty  */
#line 1233 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                             { new_instr(OPC_STIB); dummy_dst(); }
#line 4827 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 360: /* $@38: %empty  */
#line 1235 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                 { new_instr(OPC_PREFETCH); new_dst(0,0); /* dummy dst */ }
#line 4833 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 362: /* cat6_atomic_opc: T_OP_ATOMIC_ADD  */
#line 1237 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_instr(OPC_ATOMIC_ADD); }
#line 4839 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 363: /* cat6_atomic_opc: T_OP_ATOMIC_SUB  */
#line 1238 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_instr(OPC_ATOMIC_SUB); }
#line 4845 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 364: /* cat6_atomic_opc: T_OP_ATOMIC_XCHG  */
#line 1239 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_instr(OPC_ATOMIC_XCHG); }
#line 4851 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 365: /* cat6_atomic_opc: T_OP_ATOMIC_INC  */
#line 1240 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_instr(OPC_ATOMIC_INC); }
#line 4857 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 366: /* cat6_atomic_opc: T_OP_ATOMIC_DEC  */
#line 1241 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_instr(OPC_ATOMIC_DEC); }
#line 4863 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 367: /* cat6_atomic_opc: T_OP_ATOMIC_CMPXCHG  */
#line 1242 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_instr(OPC_ATOMIC_CMPXCHG); }
#line 4869 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 368: /* cat6_atomic_opc: T_OP_ATOMIC_MIN  */
#line 1243 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_instr(OPC_ATOMIC_MIN); }
#line 4875 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 369: /* cat6_atomic_opc: T_OP_ATOMIC_MAX  */
#line 1244 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_instr(OPC_ATOMIC_MAX); }
#line 4881 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 370: /* cat6_atomic_opc: T_OP_ATOMIC_AND  */
#line 1245 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_instr(OPC_ATOMIC_AND); }
#line 4887 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 371: /* cat6_atomic_opc: T_OP_ATOMIC_OR  */
#line 1246 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_instr(OPC_ATOMIC_OR); }
#line 4893 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 372: /* cat6_atomic_opc: T_OP_ATOMIC_XOR  */
#line 1247 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_instr(OPC_ATOMIC_XOR); }
#line 4899 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 373: /* cat6_a3xx_atomic_opc: T_OP_ATOMIC_S_ADD  */
#line 1249 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_S_ADD); }
#line 4905 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 374: /* cat6_a3xx_atomic_opc: T_OP_ATOMIC_S_SUB  */
#line 1250 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_S_SUB); }
#line 4911 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 375: /* cat6_a3xx_atomic_opc: T_OP_ATOMIC_S_XCHG  */
#line 1251 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_S_XCHG); }
#line 4917 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 376: /* cat6_a3xx_atomic_opc: T_OP_ATOMIC_S_INC  */
#line 1252 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_S_INC); }
#line 4923 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 377: /* cat6_a3xx_atomic_opc: T_OP_ATOMIC_S_DEC  */
#line 1253 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_S_DEC); }
#line 4929 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 378: /* cat6_a3xx_atomic_opc: T_OP_ATOMIC_S_CMPXCHG  */
#line 1254 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_S_CMPXCHG); }
#line 4935 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 379: /* cat6_a3xx_atomic_opc: T_OP_ATOMIC_S_MIN  */
#line 1255 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_S_MIN); }
#line 4941 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 380: /* cat6_a3xx_atomic_opc: T_OP_ATOMIC_S_MAX  */
#line 1256 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_S_MAX); }
#line 4947 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 381: /* cat6_a3xx_atomic_opc: T_OP_ATOMIC_S_AND  */
#line 1257 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_S_AND); }
#line 4953 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 382: /* cat6_a3xx_atomic_opc: T_OP_ATOMIC_S_OR  */
#line 1258 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_S_OR); }
#line 4959 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 383: /* cat6_a3xx_atomic_opc: T_OP_ATOMIC_S_XOR  */
#line 1259 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_S_XOR); }
#line 4965 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 384: /* cat6_a6xx_atomic_opc: T_OP_ATOMIC_G_ADD  */
#line 1261 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_G_ADD); }
#line 4971 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 385: /* cat6_a6xx_atomic_opc: T_OP_ATOMIC_G_SUB  */
#line 1262 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_G_SUB); }
#line 4977 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 386: /* cat6_a6xx_atomic_opc: T_OP_ATOMIC_G_XCHG  */
#line 1263 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_G_XCHG); }
#line 4983 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 387: /* cat6_a6xx_atomic_opc: T_OP_ATOMIC_G_INC  */
#line 1264 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_G_INC); }
#line 4989 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 388: /* cat6_a6xx_atomic_opc: T_OP_ATOMIC_G_DEC  */
#line 1265 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_G_DEC); }
#line 4995 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 389: /* cat6_a6xx_atomic_opc: T_OP_ATOMIC_G_CMPXCHG  */
#line 1266 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_G_CMPXCHG); }
#line 5001 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 390: /* cat6_a6xx_atomic_opc: T_OP_ATOMIC_G_MIN  */
#line 1267 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_G_MIN); }
#line 5007 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 391: /* cat6_a6xx_atomic_opc: T_OP_ATOMIC_G_MAX  */
#line 1268 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_G_MAX); }
#line 5013 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 392: /* cat6_a6xx_atomic_opc: T_OP_ATOMIC_G_AND  */
#line 1269 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_G_AND); }
#line 5019 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 393: /* cat6_a6xx_atomic_opc: T_OP_ATOMIC_G_OR  */
#line 1270 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_G_OR); }
#line 5025 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 394: /* cat6_a6xx_atomic_opc: T_OP_ATOMIC_G_XOR  */
#line 1271 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                              { new_instr(OPC_ATOMIC_G_XOR); }
#line 5031 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 401: /* cat6_ibo_opc_1src: T_OP_RESINFO  */
#line 1283 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_RESINFO); }
#line 5037 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 402: /* cat6_ibo_opc_ldgb: T_OP_LDGB  */
#line 1285 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_LDGB); }
#line 5043 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 403: /* cat6_ibo_opc_stgb: T_OP_STGB  */
#line 1286 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { new_instr(OPC_STGB); }
#line 5049 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 406: /* $@39: %empty  */
#line 1290 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                                                  { dummy_dst(); }
#line 5055 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 408: /* cat6_id_opc: T_OP_GETSPID  */
#line 1293 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                { new_instr(OPC_GETSPID); }
#line 5061 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 409: /* cat6_id_opc: T_OP_GETWID  */
#line 1294 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                { new_instr(OPC_GETWID); }
#line 5067 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 410: /* cat6_id_opc: T_OP_GETFIBERID  */
#line 1295 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_instr(OPC_GETFIBERID); }
#line 5073 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 413: /* cat6_bindless_base: '.' T_BASE  */
#line 1300 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                              { instr->flags |= IR3_INSTR_B; instr->cat6.base = (yyvsp[0].tok); }
#line 5079 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 416: /* cat6_bindless_mode: T_NONUNIFORM cat6_bindless_base  */
#line 1304 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                   { instr->flags |= IR3_INSTR_NONUNIF; }
#line 5085 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 418: /* cat6_reg_or_immed: integer  */
#line 1307 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                           { new_src(0, IR3_REG_IMMED)->iim_val = (yyvsp[0].num); }
#line 5091 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 419: /* cat6_bindless_ibo_opc_1src: T_OP_RESINFO_B  */
#line 1309 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                 { new_instr(OPC_RESINFO); }
#line 5097 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 420: /* cat6_bindless_ibo_opc_2src: T_OP_ATOMIC_B_ADD  */
#line 1311 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                     { new_instr(OPC_ATOMIC_B_ADD); dummy_dst(); }
#line 5103 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 421: /* cat6_bindless_ibo_opc_2src: T_OP_ATOMIC_B_SUB  */
#line 1312 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                            { new_instr(OPC_ATOMIC_B_SUB); dummy_dst(); }
#line 5109 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 422: /* cat6_bindless_ibo_opc_2src: T_OP_ATOMIC_B_XCHG  */
#line 1313 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                            { new_instr(OPC_ATOMIC_B_XCHG); dummy_dst(); }
#line 5115 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 423: /* cat6_bindless_ibo_opc_2src: T_OP_ATOMIC_B_INC  */
#line 1314 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                            { new_instr(OPC_ATOMIC_B_INC); dummy_dst(); }
#line 5121 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 424: /* cat6_bindless_ibo_opc_2src: T_OP_ATOMIC_B_DEC  */
#line 1315 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                            { new_instr(OPC_ATOMIC_B_DEC); dummy_dst(); }
#line 5127 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 425: /* cat6_bindless_ibo_opc_2src: T_OP_ATOMIC_B_CMPXCHG  */
#line 1316 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                            { new_instr(OPC_ATOMIC_B_CMPXCHG); dummy_dst(); }
#line 5133 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 426: /* cat6_bindless_ibo_opc_2src: T_OP_ATOMIC_B_MIN  */
#line 1317 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                            { new_instr(OPC_ATOMIC_B_MIN); dummy_dst(); }
#line 5139 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 427: /* cat6_bindless_ibo_opc_2src: T_OP_ATOMIC_B_MAX  */
#line 1318 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                            { new_instr(OPC_ATOMIC_B_MAX); dummy_dst(); }
#line 5145 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 428: /* cat6_bindless_ibo_opc_2src: T_OP_ATOMIC_B_AND  */
#line 1319 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                            { new_instr(OPC_ATOMIC_B_AND); dummy_dst(); }
#line 5151 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 429: /* cat6_bindless_ibo_opc_2src: T_OP_ATOMIC_B_OR  */
#line 1320 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                            { new_instr(OPC_ATOMIC_B_OR); dummy_dst(); }
#line 5157 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 430: /* cat6_bindless_ibo_opc_2src: T_OP_ATOMIC_B_XOR  */
#line 1321 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                            { new_instr(OPC_ATOMIC_B_XOR); dummy_dst(); }
#line 5163 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 431: /* cat6_bindless_ibo_opc_3src: T_OP_STIB_B  */
#line 1323 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                            { new_instr(OPC_STIB); dummy_dst(); }
#line 5169 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 432: /* cat6_bindless_ibo_opc_3src_dst: T_OP_LDIB_B  */
#line 1325 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                         { new_instr(OPC_LDIB); }
#line 5175 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 434: /* cat6_bindless_ibo: cat6_bindless_ibo_opc_2src cat6_typed cat6_dim cat6_type '.' cat6_immed '.' cat6_bindless_mode src_reg ',' cat6_reg_or_immed ',' cat6_reg_or_immed  */
#line 1328 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                                                                                                                                      { swap(instr->srcs[0], instr->srcs[2]); }
#line 5181 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 435: /* cat6_bindless_ibo: cat6_bindless_ibo_opc_3src cat6_typed cat6_dim cat6_type '.' cat6_immed '.' cat6_bindless_mode src_reg ',' cat6_reg_or_immed src_uoffset ',' cat6_reg_or_immed  */
#line 1329 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                                                                                                                                                  { swap(instr->srcs[0], instr->srcs[3]); }
#line 5187 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 436: /* cat6_bindless_ibo: cat6_bindless_ibo_opc_3src_dst cat6_typed cat6_dim cat6_type '.' cat6_immed '.' cat6_bindless_mode dst_reg ',' cat6_reg_or_immed src_uoffset ',' cat6_reg_or_immed  */
#line 1330 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                                                                                                                                                      { swap(instr->srcs[0], instr->srcs[2]); swap(instr->srcs[1], instr->srcs[2]); }
#line 5193 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 437: /* cat6_bindless_ldc_opc: T_OP_LDC  */
#line 1332 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                 { new_instr(OPC_LDC); }
#line 5199 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 438: /* cat6_bindless_ldc_middle: T_OFFSET '.' cat6_immed '.' cat6_bindless_mode dst_reg  */
#line 1336 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                                               { instr->cat6.d = (yyvsp[-5].tok); }
#line 5205 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 439: /* cat6_bindless_ldc_middle: 'u' '.' T_OFFSET '.' cat6_immed '.' cat6_bindless_mode dst_reg  */
#line 1337 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                                                       { instr->flags |= IR3_INSTR_U; instr->cat6.d = (yyvsp[-5].tok); }
#line 5211 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 440: /* cat6_bindless_ldc_middle: cat6_immed '.' 'k' '.' cat6_bindless_mode 'c' '[' T_A1 ']'  */
#line 1338 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                                                   { instr->opc = OPC_LDC_K; }
#line 5217 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 441: /* cat6_bindless_ldc: cat6_bindless_ldc_opc '.' cat6_bindless_ldc_middle ',' cat6_reg_or_immed ',' cat6_reg_or_immed  */
#line 1340 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                                                                                  {
                      instr->cat6.type = TYPE_U32;
                      /* TODO cleanup ir3 src order: */
                      swap(instr->srcs[0], instr->srcs[1]);
                   }
#line 5227 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 442: /* const_dst: integer  */
#line 1346 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                          { new_src(0, IR3_REG_IMMED)->iim_val = (yyvsp[0].num); }
#line 5233 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 443: /* const_dst: T_A1  */
#line 1347 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                       { new_src(0, IR3_REG_IMMED)->iim_val = 0; instr->flags |= IR3_INSTR_A1EN; }
#line 5239 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 444: /* const_dst: T_A1 '+' integer  */
#line 1348 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                   { new_src(0, IR3_REG_IMMED)->iim_val = (yyvsp[0].num); instr->flags |= IR3_INSTR_A1EN; }
#line 5245 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 445: /* $@40: %empty  */
#line 1351 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                        { new_instr(OPC_STC); }
#line 5251 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 447: /* $@41: %empty  */
#line 1352 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                        { new_instr(OPC_STSC); }
#line 5257 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 449: /* cat6_shfl_mode: T_MOD_XOR  */
#line 1354 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                            { instr->cat6.shfl_mode = SHFL_XOR;   }
#line 5263 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 450: /* cat6_shfl_mode: T_MOD_UP  */
#line 1355 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                            { instr->cat6.shfl_mode = SHFL_UP;    }
#line 5269 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 451: /* cat6_shfl_mode: T_MOD_DOWN  */
#line 1356 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                            { instr->cat6.shfl_mode = SHFL_DOWN;  }
#line 5275 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 452: /* cat6_shfl_mode: T_MOD_RUP  */
#line 1357 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                            { instr->cat6.shfl_mode = SHFL_RUP;   }
#line 5281 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 453: /* cat6_shfl_mode: T_MOD_RDOWN  */
#line 1358 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                            { instr->cat6.shfl_mode = SHFL_RDOWN; }
#line 5287 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 454: /* cat6_shfl_mode: integer  */
#line 1362 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                            { instr->cat6.shfl_mode = (yyvsp[0].num); }
#line 5293 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 455: /* $@42: %empty  */
#line 1365 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                   { new_instr(OPC_SHFL); }
#line 5299 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 457: /* cat6_todo: T_OP_G2L  */
#line 1368 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                            { new_instr(OPC_G2L); }
#line 5305 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 458: /* cat6_todo: T_OP_L2G  */
#line 1369 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                            { new_instr(OPC_L2G); }
#line 5311 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 459: /* cat6_todo: T_OP_RESFMT  */
#line 1370 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                            { new_instr(OPC_RESFMT); }
#line 5317 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 473: /* cat7_scope: '.' 'w'  */
#line 1386 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                            { instr->cat7.w = true; }
#line 5323 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 474: /* cat7_scope: '.' 'r'  */
#line 1387 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                            { instr->cat7.r = true; }
#line 5329 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 475: /* cat7_scope: '.' 'l'  */
#line 1388 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                            { instr->cat7.l = true; }
#line 5335 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 476: /* cat7_scope: '.' 'g'  */
#line 1389 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                            { instr->cat7.g = true; }
#line 5341 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 479: /* $@43: %empty  */
#line 1394 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                           { new_instr(OPC_BAR); }
#line 5347 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 481: /* $@44: %empty  */
#line 1395 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                           { new_instr(OPC_FENCE); }
#line 5353 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 483: /* cat7_data_cache: T_OP_DCCLN  */
#line 1397 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                           { new_instr(OPC_DCCLN); }
#line 5359 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 484: /* cat7_data_cache: T_OP_DCINV  */
#line 1398 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                           { new_instr(OPC_DCINV); }
#line 5365 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 485: /* cat7_data_cache: T_OP_DCFLU  */
#line 1399 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                           { new_instr(OPC_DCFLU); }
#line 5371 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 488: /* cat7_alias_scope: T_MOD_TEX  */
#line 1404 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                { instr->cat7.alias_scope = ALIAS_TEX; }
#line 5377 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 489: /* cat7_alias_scope: T_MOD_MEM  */
#line 1405 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                { instr->cat7.alias_scope = ALIAS_MEM; }
#line 5383 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 490: /* cat7_alias_scope: T_MOD_RT  */
#line 1406 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                { instr->cat7.alias_scope = ALIAS_RT; }
#line 5389 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 493: /* cat7_instr: T_OP_SLEEP  */
#line 1410 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                           { new_instr(OPC_SLEEP); }
#line 5395 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 494: /* cat7_instr: T_OP_CCINV  */
#line 1411 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                           { new_instr(OPC_CCINV); }
#line 5401 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 495: /* cat7_instr: T_OP_ICINV  */
#line 1412 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                           { new_instr(OPC_ICINV); }
#line 5407 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 496: /* cat7_instr: T_OP_LOCK  */
#line 1413 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                           { new_instr(OPC_LOCK); }
#line 5413 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 497: /* cat7_instr: T_OP_UNLOCK  */
#line 1414 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                           { new_instr(OPC_UNLOCK); }
#line 5419 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 498: /* $@45: %empty  */
#line 1415 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                              {
                       /* TODO: handle T_INSTR_TYPE */
                       new_instr(OPC_ALIAS);
                   }
#line 5428 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 499: /* cat7_instr: T_OP_ALIAS $@45 '.' cat7_alias_scope '.' T_INSTR_TYPE '.' integer dst_reg ',' cat7_alias_src  */
#line 1418 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                                                                                  {
                       new_src(0, IR3_REG_IMMED)->uim_val = (yyvsp[-3].num);
                   }
#line 5436 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 500: /* raw_instr: T_RAW  */
#line 1422 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                   {new_instr(OPC_META_RAW)->raw.value = (yyvsp[0].u64);}
#line 5442 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 503: /* meta_print_reg: ',' T_REGISTER  */
#line 1427 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                               {
	meta_print_data.regs_to_dump[meta_print_data.regs_count++] = (yyvsp[0].num);
}
#line 5450 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 504: /* meta_print_start: T_OP_PRINT T_REGISTER  */
#line 1431 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                        {
	meta_print_data.reg_address_lo = (yyvsp[0].num);
	meta_print_data.reg_address_hi = (yyvsp[0].num) + 2;
	meta_print_data.reg_tmp = (yyvsp[0].num) + 4;
	meta_print_data.regs_count = 0;
}
#line 5461 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 505: /* meta_print: meta_print_start meta_print_regs  */
#line 1438 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                             {
	/* low */
	new_instr(OPC_MOV);
	instr->cat1.src_type = TYPE_U32;
	instr->cat1.dst_type = TYPE_U32;
	new_dst(meta_print_data.reg_address_lo, 0);
	new_src(0, IR3_REG_IMMED)->uim_val = info->shader_print_buffer_iova & 0xffffffff;

	/* high */
	new_instr(OPC_MOV);
	instr->cat1.src_type = TYPE_U32;
	instr->cat1.dst_type = TYPE_U32;
	new_dst(meta_print_data.reg_address_hi, 0);
	new_src(0, IR3_REG_IMMED)->uim_val = info->shader_print_buffer_iova >> 32;

	/* offset */
	new_instr(OPC_MOV);
	instr->cat1.src_type = TYPE_U32;
	instr->cat1.dst_type = TYPE_U32;
	new_dst(meta_print_data.reg_tmp, 0);
	new_src(0, IR3_REG_IMMED)->uim_val = 4 * meta_print_data.regs_count;

	new_instr(OPC_NOP);
	instr->repeat = 5;

	/* Increment and get current offset into print buffer */
	new_instr(OPC_ATOMIC_G_ADD);
	instr->cat6.d = 1;
	instr->cat6.typed = 0;
	instr->cat6.type = TYPE_U32;
	instr->cat6.iim_val = 1;

	new_dst(meta_print_data.reg_address_lo, 0);
	new_src(meta_print_data.reg_address_lo, 0);
	new_src(meta_print_data.reg_tmp, 0);

	/* Store all regs */
	for (uint32_t i = 0; i < meta_print_data.regs_count; i++) {
		new_instr(OPC_STG);
		dummy_dst();
		instr->cat6.type = TYPE_U32;
		instr->flags = IR3_INSTR_SY;
		new_src(meta_print_data.reg_address_lo, 0);
		new_src(0, IR3_REG_IMMED)->iim_val = 0;
		new_src(meta_print_data.regs_to_dump[i], IR3_REG_R);
		new_src(0, IR3_REG_IMMED)->iim_val = 1;

		new_instr(OPC_ADD_U);
		instr->flags = IR3_INSTR_SS;
		new_dst(meta_print_data.reg_address_lo, 0);
		new_src(meta_print_data.reg_address_lo, 0);
		new_src(0, IR3_REG_IMMED)->uim_val = 4;

		new_instr(OPC_NOP);
		instr->repeat = 5;
	}
}
#line 5523 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 506: /* src_gpr: T_REGISTER  */
#line 1496 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { (yyval.reg) = new_src((yyvsp[0].num), 0); }
#line 5529 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 507: /* src_a0: T_A0  */
#line 1497 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { (yyval.reg) = new_src((61 << 3), IR3_REG_HALF); }
#line 5535 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 508: /* src_a1: T_A1  */
#line 1498 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { (yyval.reg) = new_src((61 << 3) + 1, IR3_REG_HALF); }
#line 5541 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 509: /* src_p0: T_P0  */
#line 1499 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { (yyval.reg) = new_src((62 << 3) + (yyvsp[0].num), IR3_REG_PREDICATE); }
#line 5547 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 514: /* dst: T_REGISTER  */
#line 1506 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { (yyval.reg) = new_dst((yyvsp[0].num), 0); }
#line 5553 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 515: /* dst: T_A0  */
#line 1507 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { (yyval.reg) = new_dst((61 << 3), IR3_REG_HALF); }
#line 5559 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 516: /* dst: T_A1  */
#line 1508 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { (yyval.reg) = new_dst((61 << 3) + 1, IR3_REG_HALF); }
#line 5565 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 517: /* dst: T_P0  */
#line 1509 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { (yyval.reg) = new_dst((62 << 3) + (yyvsp[0].num), IR3_REG_PREDICATE); }
#line 5571 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 518: /* const: T_CONSTANT  */
#line 1511 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { (yyval.reg) = new_src((yyvsp[0].num), IR3_REG_CONST); }
#line 5577 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 519: /* dst_reg_flag: T_EVEN  */
#line 1513 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->cat1.round = ROUND_EVEN; }
#line 5583 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 520: /* dst_reg_flag: T_POS_INFINITY  */
#line 1514 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->cat1.round = ROUND_POS_INF; }
#line 5589 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 521: /* dst_reg_flag: T_NEG_INFINITY  */
#line 1515 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { instr->cat1.round = ROUND_NEG_INF; }
#line 5595 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 522: /* dst_reg_flag: T_EI  */
#line 1516 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { rflags.flags |= IR3_REG_EI; }
#line 5601 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 523: /* dst_reg_flag: T_WRMASK  */
#line 1517 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { rflags.wrmask = (yyvsp[0].num); }
#line 5607 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 526: /* dst_reg: dst  */
#line 1523 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { (yyvsp[0].reg)->flags |= IR3_REG_R; }
#line 5613 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 527: /* dst_reg: dst_reg_flags dst  */
#line 1524 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { (yyvsp[0].reg)->flags |= IR3_REG_R; }
#line 5619 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 528: /* src_reg_flag: T_ABSNEG  */
#line 1526 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { rflags.flags |= IR3_REG_ABS|IR3_REG_NEGATE; }
#line 5625 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 529: /* src_reg_flag: T_NEG  */
#line 1527 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { rflags.flags |= IR3_REG_NEGATE; }
#line 5631 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 530: /* src_reg_flag: T_ABS  */
#line 1528 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { rflags.flags |= IR3_REG_ABS; }
#line 5637 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 531: /* src_reg_flag: T_R  */
#line 1529 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { rflags.flags |= IR3_REG_R; }
#line 5643 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 532: /* src_reg_flag: T_LAST  */
#line 1530 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                  { rflags.flags |= IR3_REG_LAST_USE; }
#line 5649 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 552: /* uoffset: %empty  */
#line 1559 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                   { (yyval.num) = 0; }
#line 5655 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 553: /* uoffset: '+' integer  */
#line 1560 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                               { (yyval.num) = (yyvsp[0].num); }
#line 5661 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 555: /* offset: '-' integer  */
#line 1563 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                               { (yyval.num) = -(yyvsp[0].num); }
#line 5667 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 556: /* src_uoffset: uoffset  */
#line 1565 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                           { new_src(0, IR3_REG_IMMED)->uim_val = (yyvsp[0].num); if ((yyvsp[0].num)) instr->flags |= IR3_INSTR_IMM_OFFSET; }
#line 5673 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 557: /* relative_gpr_src: 'r' '<' T_A0 offset '>'  */
#line 1567 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                            { new_src(0, IR3_REG_RELATIV)->array.offset = (yyvsp[-1].num); }
#line 5679 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 558: /* relative_gpr_src: T_HR '<' T_A0 offset '>'  */
#line 1568 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                             { new_src(0, IR3_REG_RELATIV | IR3_REG_HALF)->array.offset = (yyvsp[-1].num); }
#line 5685 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 559: /* relative_gpr_dst: 'r' '<' T_A0 offset '>'  */
#line 1570 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                            { new_dst(0, IR3_REG_RELATIV)->array.offset = (yyvsp[-1].num); }
#line 5691 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 560: /* relative_gpr_dst: T_HR '<' T_A0 offset '>'  */
#line 1571 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                             { new_dst(0, IR3_REG_RELATIV | IR3_REG_HALF)->array.offset = (yyvsp[-1].num); }
#line 5697 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 561: /* relative_const: 'c' '<' T_A0 offset '>'  */
#line 1573 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                            { new_src(0, IR3_REG_RELATIV | IR3_REG_CONST)->array.offset = (yyvsp[-1].num); }
#line 5703 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 562: /* relative_const: T_HC '<' T_A0 offset '>'  */
#line 1574 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                             { new_src(0, IR3_REG_RELATIV | IR3_REG_CONST | IR3_REG_HALF)->array.offset = (yyvsp[-1].num); }
#line 5709 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 565: /* immediate_cat1: integer  */
#line 1586 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_src(0, IR3_REG_IMMED)->iim_val = type_size(instr->cat1.src_type) < 32 ? (yyvsp[0].num) & 0xffff : (yyvsp[0].num); }
#line 5715 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 566: /* immediate_cat1: '(' integer ')'  */
#line 1587 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_src(0, IR3_REG_IMMED)->fim_val = (yyvsp[-1].num); }
#line 5721 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 567: /* immediate_cat1: '(' float ')'  */
#line 1588 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_src(0, IR3_REG_IMMED)->fim_val = (yyvsp[-1].flt); }
#line 5727 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 568: /* immediate_cat1: 'h' '(' integer ')'  */
#line 1589 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_src(0, IR3_REG_IMMED | IR3_REG_HALF)->iim_val = (yyvsp[-1].num) & 0xffff; }
#line 5733 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 569: /* immediate_cat1: 'h' '(' float ')'  */
#line 1590 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_src(0, IR3_REG_IMMED | IR3_REG_HALF)->uim_val = _mesa_float_to_half((yyvsp[-1].flt)); }
#line 5739 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 570: /* immediate_cat1: '(' T_NAN ')'  */
#line 1591 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_src(0, IR3_REG_IMMED)->fim_val = NAN; }
#line 5745 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 571: /* immediate_cat1: '(' T_INF ')'  */
#line 1592 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_src(0, IR3_REG_IMMED)->fim_val = INFINITY; }
#line 5751 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 572: /* immediate_cat1: T_FLUT_0_0  */
#line 1593 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_src(0, IR3_REG_IMMED)->fim_val = 0.0; }
#line 5757 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 573: /* immediate_cat1: T_FLUT_0_5  */
#line 1594 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_src(0, IR3_REG_IMMED)->fim_val = 0.5; }
#line 5763 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 574: /* immediate_cat1: T_FLUT_1_0  */
#line 1595 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_src(0, IR3_REG_IMMED)->fim_val = 1.0; }
#line 5769 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 575: /* immediate_cat1: T_FLUT_2_0  */
#line 1596 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_src(0, IR3_REG_IMMED)->fim_val = 2.0; }
#line 5775 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 576: /* immediate_cat1: T_FLUT_4_0  */
#line 1597 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_src(0, IR3_REG_IMMED)->fim_val = 4.0; }
#line 5781 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 577: /* immediate: integer  */
#line 1599 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_src(0, IR3_REG_IMMED)->iim_val = (yyvsp[0].num); }
#line 5787 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 578: /* immediate: '(' integer ')'  */
#line 1600 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_src(0, IR3_REG_IMMED)->fim_val = (yyvsp[-1].num); }
#line 5793 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 579: /* immediate: flut_immed  */
#line 1601 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_src(0, IR3_REG_IMMED)->uim_val = (yyvsp[0].num); }
#line 5799 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 580: /* immediate: 'h' '(' integer ')'  */
#line 1602 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_src(0, IR3_REG_IMMED | IR3_REG_HALF)->iim_val = (yyvsp[-1].num); }
#line 5805 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 581: /* immediate: 'h' flut_immed  */
#line 1603 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                       { new_src(0, IR3_REG_IMMED | IR3_REG_HALF)->uim_val = (yyvsp[0].num); }
#line 5811 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 594: /* integer: T_INT  */
#line 1619 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                               { (yyval.num) = (yyvsp[0].num); }
#line 5817 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 595: /* integer: '-' T_INT  */
#line 1620 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                               { (yyval.num) = -(yyvsp[0].num); }
#line 5823 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 596: /* integer: T_HEX  */
#line 1621 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                               { (yyval.num) = (yyvsp[0].unum); }
#line 5829 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 597: /* integer: '-' T_HEX  */
#line 1622 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                               { (yyval.num) = -(yyvsp[0].unum); }
#line 5835 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 598: /* float: T_FLOAT  */
#line 1624 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                               { (yyval.flt) = (yyvsp[0].flt); }
#line 5841 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 599: /* float: '-' T_FLOAT  */
#line 1625 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                               { (yyval.flt) = -(yyvsp[0].flt); }
#line 5847 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 600: /* type: T_TYPE_F16  */
#line 1627 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                { (yyval.type) = TYPE_F16;   }
#line 5853 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 601: /* type: T_TYPE_F32  */
#line 1628 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                { (yyval.type) = TYPE_F32;   }
#line 5859 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 602: /* type: T_TYPE_U16  */
#line 1629 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                { (yyval.type) = TYPE_U16;   }
#line 5865 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 603: /* type: T_TYPE_U32  */
#line 1630 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                { (yyval.type) = TYPE_U32;   }
#line 5871 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 604: /* type: T_TYPE_S16  */
#line 1631 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                { (yyval.type) = TYPE_S16;   }
#line 5877 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 605: /* type: T_TYPE_S32  */
#line 1632 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                { (yyval.type) = TYPE_S32;   }
#line 5883 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 606: /* type: T_TYPE_U8  */
#line 1633 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                { (yyval.type) = TYPE_U8;    }
#line 5889 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 607: /* type: T_TYPE_U8_32  */
#line 1634 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                { (yyval.type) = TYPE_U8_32; }
#line 5895 "src/freedreno/ir3/ir3_parser.c"
    break;

  case 608: /* type: T_TYPE_U64  */
#line 1635 "../mesa-24.3.0/src/freedreno/ir3/ir3_parser.y"
                                { (yyval.type) = TYPE_ATOMIC_U64;  }
#line 5901 "src/freedreno/ir3/ir3_parser.c"
    break;


#line 5905 "src/freedreno/ir3/ir3_parser.c"

      default: break;
    }
  /* User semantic actions sometimes alter yychar, and that requires
     that yytoken be updated with the new translation.  We take the
     approach of translating immediately before every use of yytoken.
     One alternative is translating here after every semantic action,
     but that translation would be missed if the semantic action invokes
     YYABORT, YYACCEPT, or YYERROR immediately after altering yychar or
     if it invokes YYBACKUP.  In the case of YYABORT or YYACCEPT, an
     incorrect destructor might then be invoked immediately.  In the
     case of YYERROR or YYBACKUP, subsequent parser actions might lead
     to an incorrect destructor call or verbose syntax error message
     before the lookahead is translated.  */
  YY_SYMBOL_PRINT ("-> $$ =", YY_CAST (yysymbol_kind_t, yyr1[yyn]), &yyval, &yyloc);

  YYPOPSTACK (yylen);
  yylen = 0;

  *++yyvsp = yyval;

  /* Now 'shift' the result of the reduction.  Determine what state
     that goes to, based on the state we popped back to and the rule
     number reduced by.  */
  {
    const int yylhs = yyr1[yyn] - YYNTOKENS;
    const int yyi = yypgoto[yylhs] + *yyssp;
    yystate = (0 <= yyi && yyi <= YYLAST && yycheck[yyi] == *yyssp
               ? yytable[yyi]
               : yydefgoto[yylhs]);
  }

  goto yynewstate;


/*--------------------------------------.
| yyerrlab -- here on detecting error.  |
`--------------------------------------*/
yyerrlab:
  /* Make sure we have latest lookahead translation.  See comments at
     user semantic actions for why this is necessary.  */
  yytoken = yychar == YYEMPTY ? YYSYMBOL_YYEMPTY : YYTRANSLATE (yychar);
  /* If not already recovering from an error, report this error.  */
  if (!yyerrstatus)
    {
      ++yynerrs;
      {
        yypcontext_t yyctx
          = {yyssp, yytoken};
        char const *yymsgp = YY_("syntax error");
        int yysyntax_error_status;
        yysyntax_error_status = yysyntax_error (&yymsg_alloc, &yymsg, &yyctx);
        if (yysyntax_error_status == 0)
          yymsgp = yymsg;
        else if (yysyntax_error_status == -1)
          {
            if (yymsg != yymsgbuf)
              YYSTACK_FREE (yymsg);
            yymsg = YY_CAST (char *,
                             YYSTACK_ALLOC (YY_CAST (YYSIZE_T, yymsg_alloc)));
            if (yymsg)
              {
                yysyntax_error_status
                  = yysyntax_error (&yymsg_alloc, &yymsg, &yyctx);
                yymsgp = yymsg;
              }
            else
              {
                yymsg = yymsgbuf;
                yymsg_alloc = sizeof yymsgbuf;
                yysyntax_error_status = YYENOMEM;
              }
          }
        yyerror (yymsgp);
        if (yysyntax_error_status == YYENOMEM)
          YYNOMEM;
      }
    }

  if (yyerrstatus == 3)
    {
      /* If just tried and failed to reuse lookahead token after an
         error, discard it.  */

      if (yychar <= YYEOF)
        {
          /* Return failure if at end of input.  */
          if (yychar == YYEOF)
            YYABORT;
        }
      else
        {
          yydestruct ("Error: discarding",
                      yytoken, &yylval);
          yychar = YYEMPTY;
        }
    }

  /* Else will try to reuse lookahead token after shifting the error
     token.  */
  goto yyerrlab1;


/*---------------------------------------------------.
| yyerrorlab -- error raised explicitly by YYERROR.  |
`---------------------------------------------------*/
yyerrorlab:
  /* Pacify compilers when the user code never invokes YYERROR and the
     label yyerrorlab therefore never appears in user code.  */
  if (0)
    YYERROR;
  ++yynerrs;

  /* Do not reclaim the symbols of the rule whose action triggered
     this YYERROR.  */
  YYPOPSTACK (yylen);
  yylen = 0;
  YY_STACK_PRINT (yyss, yyssp);
  yystate = *yyssp;
  goto yyerrlab1;


/*-------------------------------------------------------------.
| yyerrlab1 -- common code for both syntax error and YYERROR.  |
`-------------------------------------------------------------*/
yyerrlab1:
  yyerrstatus = 3;      /* Each real token shifted decrements this.  */

  /* Pop stack until we find a state that shifts the error token.  */
  for (;;)
    {
      yyn = yypact[yystate];
      if (!yypact_value_is_default (yyn))
        {
          yyn += YYSYMBOL_YYerror;
          if (0 <= yyn && yyn <= YYLAST && yycheck[yyn] == YYSYMBOL_YYerror)
            {
              yyn = yytable[yyn];
              if (0 < yyn)
                break;
            }
        }

      /* Pop the current state because it cannot handle the error token.  */
      if (yyssp == yyss)
        YYABORT;


      yydestruct ("Error: popping",
                  YY_ACCESSING_SYMBOL (yystate), yyvsp);
      YYPOPSTACK (1);
      yystate = *yyssp;
      YY_STACK_PRINT (yyss, yyssp);
    }

  YY_IGNORE_MAYBE_UNINITIALIZED_BEGIN
  *++yyvsp = yylval;
  YY_IGNORE_MAYBE_UNINITIALIZED_END


  /* Shift the error token.  */
  YY_SYMBOL_PRINT ("Shifting", YY_ACCESSING_SYMBOL (yyn), yyvsp, yylsp);

  yystate = yyn;
  goto yynewstate;


/*-------------------------------------.
| yyacceptlab -- YYACCEPT comes here.  |
`-------------------------------------*/
yyacceptlab:
  yyresult = 0;
  goto yyreturnlab;


/*-----------------------------------.
| yyabortlab -- YYABORT comes here.  |
`-----------------------------------*/
yyabortlab:
  yyresult = 1;
  goto yyreturnlab;


/*-----------------------------------------------------------.
| yyexhaustedlab -- YYNOMEM (memory exhaustion) comes here.  |
`-----------------------------------------------------------*/
yyexhaustedlab:
  yyerror (YY_("memory exhausted"));
  yyresult = 2;
  goto yyreturnlab;


/*----------------------------------------------------------.
| yyreturnlab -- parsing is finished, clean up and return.  |
`----------------------------------------------------------*/
yyreturnlab:
  if (yychar != YYEMPTY)
    {
      /* Make sure we have latest lookahead translation.  See comments at
         user semantic actions for why this is necessary.  */
      yytoken = YYTRANSLATE (yychar);
      yydestruct ("Cleanup: discarding lookahead",
                  yytoken, &yylval);
    }
  /* Do not reclaim the symbols of the rule whose action triggered
     this YYABORT or YYACCEPT.  */
  YYPOPSTACK (yylen);
  YY_STACK_PRINT (yyss, yyssp);
  while (yyssp != yyss)
    {
      yydestruct ("Cleanup: popping",
                  YY_ACCESSING_SYMBOL (+*yyssp), yyvsp);
      YYPOPSTACK (1);
    }
#ifndef yyoverflow
  if (yyss != yyssa)
    YYSTACK_FREE (yyss);
#endif
  if (yymsg != yymsgbuf)
    YYSTACK_FREE (yymsg);
  return yyresult;
}

