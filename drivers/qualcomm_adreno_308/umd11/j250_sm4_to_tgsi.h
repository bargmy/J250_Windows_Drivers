/* SPDX-License-Identifier: MIT
 * Deterministic SM4 (J250Program) -> TGSI text lowering for Freedreno IR3.
 * Freestanding C11; writes into caller-provided buffer with no heap allocation.
 */
#ifndef J250_SM4_TO_TGSI_H
#define J250_SM4_TO_TGSI_H
#include <stddef.h>
#include <stdint.h>
#include "j250_shader_vm.h"

typedef struct {
    char *data;
    size_t capacity;
    size_t length;
    int overflow;
} J250TgsiWriter;

static inline void j250_tgsi_put(J250TgsiWriter *w, const char *s)
{
    while (*s) {
        if (w->length + 1u < w->capacity && w->data) {
            w->data[w->length] = *s;
        } else if (w->capacity && w->data) {
            w->overflow = 1;
        }
        ++w->length;
        ++s;
    }
}

static inline void j250_tgsi_uint(J250TgsiWriter *w, uint32_t v)
{
    char buf[12];
    unsigned n = 0;
    do { buf[n++] = (char)('0' + (v % 10u)); v /= 10u; } while (v);
    while (n) { char c[2] = { buf[--n], 0 }; j250_tgsi_put(w, c); }
}

static inline void j250_tgsi_float_bits(J250TgsiWriter *w, uint32_t bits)
{
    static const char hex[] = "0123456789abcdef";
    uint32_t exp = (bits >> 23) & 255u;
    uint32_t mant = (bits & 0x7fffffu) << 1;
    int power = exp ? (int)exp - 127 : -126;
    if (bits >> 31) j250_tgsi_put(w, "-");
    j250_tgsi_put(w, exp ? "0x1." : "0x0.");
    for (unsigned k = 0; k < 6u; ++k) {
        char d[2] = { hex[(mant >> (20u - k * 4u)) & 15u], 0 };
        j250_tgsi_put(w, d);
    }
    j250_tgsi_put(w, "p");
    if (power < 0) { j250_tgsi_put(w, "-"); power = -power; }
    else j250_tgsi_put(w, "+");
    j250_tgsi_uint(w, (uint32_t)power);
}

static inline void j250_tgsi_mask(J250TgsiWriter *w, uint32_t mask)
{
    static const char ch[4] = { 'x', 'y', 'z', 'w' };
    if ((mask & 15u) == 15u) return;
    j250_tgsi_put(w, ".");
    for (unsigned i = 0; i < 4u; ++i) {
        if (mask & (1u << i)) { char c[2] = { ch[i], 0 }; j250_tgsi_put(w, c); }
    }
}

static inline void j250_tgsi_swiz(J250TgsiWriter *w, uint32_t swiz)
{
    static const char ch[4] = { 'x', 'y', 'z', 'w' };
    if ((swiz & 0xffu) == 0xe4u) return;
    j250_tgsi_put(w, ".");
    for (unsigned i = 0; i < 4u; ++i) {
        char c[2] = { ch[(swiz >> (2u * i)) & 3u], 0 };
        j250_tgsi_put(w, c);
    }
}

#define J250_TGSI_MAX_IMMS 32u

typedef struct {
    uint32_t words[J250_TGSI_MAX_IMMS][4];
    uint32_t count;
} J250TgsiImms;

static inline int j250_tgsi_find_or_add_imm(J250TgsiImms *imms, const uint32_t lit[4], uint32_t *idx)
{
    for (uint32_t i = 0; i < imms->count; ++i) {
        if (imms->words[i][0] == lit[0] && imms->words[i][1] == lit[1] &&
            imms->words[i][2] == lit[2] && imms->words[i][3] == lit[3]) {
            *idx = i;
            return 1;
        }
    }
    if (imms->count >= J250_TGSI_MAX_IMMS) return 0;
    uint32_t i = imms->count++;
    for (uint32_t k = 0; k < 4u; ++k) imms->words[i][k] = lit[k];
    *idx = i;
    return 1;
}

static inline int j250_tgsi_emit_operand(J250TgsiWriter *w, const J250Operand *o,
                                         const J250TgsiImms *imms, int dest)
{
    if (!dest) {
        if (o->mod == 1u) j250_tgsi_put(w, "-");
        else if (o->mod == 2u) j250_tgsi_put(w, "|");
        else if (o->mod == 3u) j250_tgsi_put(w, "-|");
    }
    switch (o->type) {
    case 0u: /* TEMP */
        j250_tgsi_put(w, "TEMP["); j250_tgsi_uint(w, o->index); j250_tgsi_put(w, "]");
        break;
    case 1u: /* INPUT */
        j250_tgsi_put(w, "IN["); j250_tgsi_uint(w, o->index); j250_tgsi_put(w, "]");
        break;
    case 2u: /* OUTPUT */
        j250_tgsi_put(w, "OUT["); j250_tgsi_uint(w, o->index); j250_tgsi_put(w, "]");
        break;
    case 4u: { /* IMMEDIATE32 */
        uint32_t idx = 0;
        int found = 0;
        for (uint32_t i = 0; i < imms->count; ++i) {
            if (imms->words[i][0] == o->literal[0] && imms->words[i][1] == o->literal[1] &&
                imms->words[i][2] == o->literal[2] && imms->words[i][3] == o->literal[3]) {
                idx = i;
                found = 1;
                break;
            }
        }
        if (!found) return 0;
        j250_tgsi_put(w, "IMM["); j250_tgsi_uint(w, idx); j250_tgsi_put(w, "]");
        break;
    }
    case 8u: /* CONSTANT_BUFFER */
        j250_tgsi_put(w, "CONST["); j250_tgsi_uint(w, o->index);
        j250_tgsi_put(w, "]["); j250_tgsi_uint(w, o->row); j250_tgsi_put(w, "]");
        break;
    case 12u: /* OUTPUT_DEPTH */
        j250_tgsi_put(w, "OUT["); j250_tgsi_uint(w, 16u); j250_tgsi_put(w, "]");
        break;
    default:
        return 0;
    }
    if (dest) {
        j250_tgsi_mask(w, o->mask);
    } else {
        j250_tgsi_swiz(w, o->swizzle);
        if (o->mod == 2u || o->mod == 3u) j250_tgsi_put(w, "|");
    }
    return 1;
}

static inline const char *j250_sm4_op_to_tgsi(uint32_t op)
{
    switch (op) {
    case 0u: return "ADD";
    case 1u: return "AND";
    case 2u: return "BRK";
    case 3u: return "BRKC";
    case 7u: return "CONT";
    case 8u: return "CONTC";
    case 11u: return "DDX";
    case 12u: return "DDY";
    case 13u: return "KILL";
    case 14u: return "DIV";
    case 15u: return "DP2";
    case 16u: return "DP3";
    case 17u: return "DP4";
    case 18u: return "ELSE";
    case 21u: return "ENDIF";
    case 22u: return "ENDLOOP";
    case 24u: return "FSEQ";
    case 25u: return "EX2";
    case 26u: return "FRC";
    case 27u: return "F2I";
    case 28u: return "F2U";
    case 29u: return "FSGE";
    case 30u: return "UADD";
    case 31u: return "UIF";
    case 32u: return "USEQ";
    case 33u: return "ISGE";
    case 34u: return "ISLT";
    case 35u: return "UMAD";
    case 36u: return "IMAX";
    case 37u: return "IMIN";
    case 39u: return "USNE";
    case 40u: return "INEG";
    case 41u: return "SHL";
    case 42u: return "ISHR";
    case 43u: return "I2F";
    case 47u: return "LG2";
    case 48u: return "BGNLOOP";
    case 49u: return "FSLT";
    case 50u: return "MAD";
    case 51u: return "MIN";
    case 52u: return "MAX";
    case 54u: return "MOV";
    case 55u: return "UCMP";
    case 56u: return "MUL";
    case 57u: return "FSNE";
    case 58u: return "NOP";
    case 59u: return "NOT";
    case 60u: return "OR";
    case 62u: return "RET";
    case 63u: return "RETC";
    case 64u: return "ROUND";
    case 65u: return "FLR";
    case 66u: return "CEIL";
    case 67u: return "TRUNC";
    case 68u: return "RSQ";
    case 69u: return "TEX2";
    case 75u: return "SQRT";
    case 79u: return "USLT";
    case 80u: return "USGE";
    case 82u: return "UMAD";
    case 83u: return "UMAX";
    case 84u: return "UMIN";
    case 85u: return "USHR";
    case 86u: return "U2F";
    case 87u: return "XOR";
    default: return NULL;
    }
}

static inline const char *j250_tgsi_tex_dim_str(uint32_t dim, int shadow)
{
    if (shadow) return (dim == 5u) ? "SHADOWCUBE" : "SHADOW2D";
    if (dim == 5u) return "CUBE";
    if (dim == 4u) return "3D";
    return "2D";
}

/* Lower a validated J250Program (SM4/SM5) to TGSI text.
 * Returns 1 on success, 0 on unsupported instruction or buffer overflow. */
static inline int j250_sm4_to_tgsi(const J250Program *p, char *out, size_t capacity, size_t *out_len)
{
    J250TgsiWriter w = { out, capacity, 0, 0 };
    J250TgsiImms imms = {0};
    uint32_t max_temp = 0, has_temp = 0, need_scratch = 0, zero_imm = 0, has_zero_imm = 0;
    if (out_len) *out_len = 0;
    if (!p || (p->stage != 1u && p->stage != 2u)) return 0;

    j250_tgsi_put(&w, p->stage == 1u ? "VERT\n" : "FRAG\n");
    /* A3xx push constants cannot address the 250-row D2D arrays. The
     * bounded vertex gather supplies clip-space position and varyings. */
    if(p->gather){
        if(p->stage!=1u||p->sampled)return 0;
        for(uint32_t r=0;r<J250_VM_IO;r++)if(p->outputs[r]){
            j250_tgsi_put(&w,"DCL IN[");j250_tgsi_uint(&w,r);
            j250_tgsi_put(&w,"]\nDCL OUT[");j250_tgsi_uint(&w,r);
            if(r==p->position_reg)j250_tgsi_put(&w,"], POSITION\n");
            else{
                j250_tgsi_put(&w,"], GENERIC[");j250_tgsi_uint(&w,r-(r>p->position_reg));
                j250_tgsi_put(&w,"]\n");
            }
        }
        for(uint32_t r=0;r<J250_VM_IO;r++)if(p->outputs[r]){
            j250_tgsi_put(&w,"  MOV OUT[");j250_tgsi_uint(&w,r);
            j250_tgsi_put(&w,"], IN[");j250_tgsi_uint(&w,r);j250_tgsi_put(&w,"]\n");
        }
        j250_tgsi_put(&w,"  END\n");
        if(!w.data||w.overflow||w.length>=w.capacity)return 0;
        w.data[w.length]=0;
        if(out_len)*out_len=w.length;
        return 1;
    }

    /* Scan max temp index and collect unique immediate vectors */
    for (uint32_t i = 0; i < p->count; ++i) {
        const J250Instruction *ins = &p->ins[i];
        uint32_t dcnt = j250_dests(ins->op);
        uint32_t total = j250_tex_op(ins->op) ? (ins->sources + 1u) : (dcnt + ins->sources);
        if (total > 6u) total = 6u;
        for (uint32_t k = 0; k < total; ++k) {
            uint32_t idx = (j250_tex_op(ins->op) && k >= 2u) ? (k + 1u) : k;
            if (idx >= 6u) continue;
            if(ins->a[idx].mod==4u)need_scratch=3;
            if (ins->a[idx].type == 0u && (ins->a[idx].mask || idx >= dcnt)) {
                if (!has_temp || ins->a[idx].index > max_temp) max_temp = ins->a[idx].index;
                has_temp = 1u;
            } else if (ins->a[idx].type == 4u && (idx >= dcnt || j250_flow_cond(ins->op))) {
                uint32_t imm_idx = 0;
                if (!j250_tgsi_find_or_add_imm(&imms, ins->a[idx].literal, &imm_idx)) return 0;
            }
        }
        if ((ins->op == 31u && !ins->nonzero) || ins->op == 70u || ins->op == 71u || ins->op == 72u || ins->op == 74u) {
            if(!need_scratch)need_scratch = 1u;
        }
        if (ins->op == 31u && !ins->nonzero && !has_zero_imm) {
            uint32_t z[4] = { 0u, 0u, 0u, 0u };
            if (!j250_tgsi_find_or_add_imm(&imms, z, &zero_imm)) return 0;
            has_zero_imm = 1u;
        }
    }
    uint32_t scratch_temp = has_temp ? (max_temp + 1u) : 0u;
    if (need_scratch) { max_temp = scratch_temp+need_scratch-1u; has_temp = 1u; }

    for (uint32_t i = 0; i < J250_VM_IO; ++i) {
        if (p->inputs[i]) {
            j250_tgsi_put(&w, "DCL IN["); j250_tgsi_uint(&w, i); j250_tgsi_put(&w, "]");
            if (p->stage == 2u) {
                if (i == 0u) {
                    j250_tgsi_put(&w, ", POSITION\n");
                } else {
                    j250_tgsi_put(&w, ", GENERIC["); j250_tgsi_uint(&w, i - 1u); j250_tgsi_put(&w, "], ");
                    switch (p->interp[i]) {
                    case 1u: j250_tgsi_put(&w, "CONSTANT\n"); break;
                    case 3u: j250_tgsi_put(&w, "PERSPECTIVE, CENTROID\n"); break;
                    case 4u: j250_tgsi_put(&w, "LINEAR\n"); break;
                    case 5u: j250_tgsi_put(&w, "LINEAR, CENTROID\n"); break;
                    default: j250_tgsi_put(&w, "PERSPECTIVE\n"); break;
                    }
                }
            } else {
                j250_tgsi_put(&w, "\n");
            }
        }
    }
    for (uint32_t i = 0; i < J250_VM_IO; ++i) {
        if (p->outputs[i]) {
            j250_tgsi_put(&w, "DCL OUT["); j250_tgsi_uint(&w, i); j250_tgsi_put(&w, "]");
            if (p->stage == 1u) {
                if (i == p->position_reg) j250_tgsi_put(&w, ", POSITION\n");
                else {
                    uint32_t g = (i > p->position_reg) ? (i - 1u) : i;
                    j250_tgsi_put(&w, ", GENERIC["); j250_tgsi_uint(&w, g); j250_tgsi_put(&w, "]\n");
                }
            } else {
                j250_tgsi_put(&w, ", COLOR["); j250_tgsi_uint(&w, i); j250_tgsi_put(&w, "]\n");
            }
        }
    }
    if (p->stage == 2u && p->output_depth) {
        j250_tgsi_put(&w, "DCL OUT[16], DEPTH\n");
    }
    if (has_temp) {
        j250_tgsi_put(&w, "DCL TEMP[0.."); j250_tgsi_uint(&w, max_temp); j250_tgsi_put(&w, "]\n");
    }
    for (uint32_t cb = 0; cb < J250_VM_CB; ++cb) {
        if (p->cb_rows[cb]) {
            j250_tgsi_put(&w, "DCL CONST["); j250_tgsi_uint(&w, cb);
            j250_tgsi_put(&w, "][0.."); j250_tgsi_uint(&w, p->cb_rows[cb] - 1u); j250_tgsi_put(&w, "]\n");
        }
    }
    if (p->sampled) {
        uint32_t smask = p->sampler_mask ? p->sampler_mask : (1u << (p->sampler_slot & 15u));
        uint32_t rmask = p->resource_mask ? p->resource_mask : (p->resource_slot < 16u ? (1u << p->resource_slot) : 0u);
        uint32_t paired[16]={0};
        for (uint32_t i = 0; i < p->count; ++i) {
            const J250Instruction *ins=&p->ins[i];
            if (!j250_tex_op(ins->op)) continue;
            if (ins->tex_slot>=16u || ins->samp_slot>=16u) return 0;
            smask |= 1u << ins->tex_slot;
            if(ins->op==45u)continue;
            uint32_t *slot=&paired[ins->tex_slot];
            if(*slot && *slot!=ins->samp_slot+1u)return 0;
            *slot=ins->samp_slot+1u;
        }
        for (uint32_t s = 0; s < 16u; ++s) {
            if (smask & (1u << s)) {
                j250_tgsi_put(&w, "DCL SAMP["); j250_tgsi_uint(&w, s); j250_tgsi_put(&w, "]\n");
            }
        }
        if (rmask) {
            for (uint32_t r = 0; r < 16u; ++r) {
                if (rmask & (1u << r)) {
                    j250_tgsi_put(&w, "DCL SVIEW["); j250_tgsi_uint(&w, r); j250_tgsi_put(&w, "], ");
                    j250_tgsi_put(&w, j250_tgsi_tex_dim_str(p->res_dim[r], 0));
                    j250_tgsi_put(&w, ", FLOAT\n");
                }
            }
        } else {
            j250_tgsi_put(&w, "DCL SVIEW["); j250_tgsi_uint(&w, p->resource_slot); j250_tgsi_put(&w, "], 2D, FLOAT\n");
        }
    }
    for (uint32_t i = 0; i < imms.count; ++i) {
#ifdef J250_WP81
        /* TGSI instructions interpret the raw register bits. Avoid requiring
         * C99 hexadecimal float support in the phone's CRT. */
        j250_tgsi_put(&w, "IMM UINT32 { ");
#else
        j250_tgsi_put(&w, "IMM FLT32 { ");
#endif
        for (uint32_t k = 0; k < 4u; ++k) {
            if (k) j250_tgsi_put(&w, ", ");
#ifdef J250_WP81
            j250_tgsi_uint(&w, imms.words[i][k]);
#else
            j250_tgsi_float_bits(&w, imms.words[i][k]);
#endif
        }
        j250_tgsi_put(&w, " }\n");
    }

    for (uint32_t i = 0; i < p->count; ++i) {
        const J250Instruction *ins = &p->ins[i];
        if (ins->op == 58u) continue; /* NOP */
        /* Mesa ends the main shader at END and cannot lower subroutine RET. */
        if (ins->op == 62u && i + 1u == p->count) continue;
        if (ins->op == 62u || ins->op == 63u) return 0;
        if (ins->op == 38u || ins->op == 81u || ins->op == 78u || ins->op == 77u) {
            const char *op0 = (ins->op == 38u) ? "IMUL_HI" : (ins->op == 81u) ? "UMUL_HI" : (ins->op == 78u) ? "UDIV" : "SIN";
            const char *op1 = (ins->op == 38u || ins->op == 81u) ? "UMUL" : (ins->op == 78u) ? "UMOD" : "COS";
            for (uint32_t d = 0; d < 2u; ++d) {
                if (ins->a[d].type == 13u) continue; /* NULL */
                j250_tgsi_put(&w, "  "); j250_tgsi_put(&w, d == 0u ? op0 : op1);
                if (ins->sat) j250_tgsi_put(&w, "_SAT");
                j250_tgsi_put(&w, " ");
                if (!j250_tgsi_emit_operand(&w, &ins->a[d], &imms, 1)) return 0;
                for (uint32_t s = 0; s < ins->sources; ++s) {
                    j250_tgsi_put(&w, ", ");
                    if (!j250_tgsi_emit_operand(&w, &ins->a[2u + s], &imms, 0)) return 0;
                }
                j250_tgsi_put(&w, "\n");
            }
            continue;
        }
        if (j250_tex_op(ins->op)) {
            /* Combined Mesa units use the resource index; draw binds its paired sampler. */
            if (ins->tex_slot >= 16u) return 0;
            if (ins->op == 70u || ins->op == 71u) return 0; /* comparison requires separate reference packing */
            const char *dim = j250_tgsi_tex_dim_str(ins->tex_dim, (ins->op == 70u || ins->op == 71u));
            if (ins->op == 45u) {
                j250_tgsi_put(&w, "  TXF ");
                if (!j250_tgsi_emit_operand(&w, &ins->a[0], &imms, 1)) return 0;
                j250_tgsi_put(&w, ", ");
                if (!j250_tgsi_emit_operand(&w, &ins->a[1], &imms, 0)) return 0;
                j250_tgsi_put(&w, ", SAMP["); j250_tgsi_uint(&w, ins->tex_slot); j250_tgsi_put(&w, "], ");
                j250_tgsi_put(&w, dim); j250_tgsi_put(&w, "\n");
                continue;
            }
            if (ins->op == 72u || ins->op == 74u) {
                j250_tgsi_put(&w, "  MOV TEMP["); j250_tgsi_uint(&w, scratch_temp); j250_tgsi_put(&w, "].xyz, ");
                if (!j250_tgsi_emit_operand(&w, &ins->a[1], &imms, 0)) return 0;
                j250_tgsi_put(&w, "\n  MOV TEMP["); j250_tgsi_uint(&w, scratch_temp); j250_tgsi_put(&w, "].w, ");
                if (!j250_tgsi_emit_operand(&w, &ins->a[3], &imms, 0)) return 0;
                j250_tgsi_put(&w, "\n  ");
                j250_tgsi_put(&w, (ins->op == 74u) ? "TXB" : "TXL");
                if (ins->sat) j250_tgsi_put(&w, "_SAT");
                j250_tgsi_put(&w, " ");
                if (!j250_tgsi_emit_operand(&w, &ins->a[0], &imms, 1)) return 0;
                j250_tgsi_put(&w, ", TEMP["); j250_tgsi_uint(&w, scratch_temp); j250_tgsi_put(&w, "]");
                j250_tgsi_put(&w, ", SAMP["); j250_tgsi_uint(&w, ins->tex_slot);
                j250_tgsi_put(&w, "], "); j250_tgsi_put(&w, dim); j250_tgsi_put(&w, "\n");
                continue;
            }
            if (ins->op == 73u) {
                j250_tgsi_put(&w, "  TXD");
                if (ins->sat) j250_tgsi_put(&w, "_SAT");
                j250_tgsi_put(&w, " ");
                if (!j250_tgsi_emit_operand(&w, &ins->a[0], &imms, 1)) return 0;
                j250_tgsi_put(&w, ", ");
                if (!j250_tgsi_emit_operand(&w, &ins->a[1], &imms, 0)) return 0;
                j250_tgsi_put(&w, ", ");
                if (!j250_tgsi_emit_operand(&w, &ins->a[3], &imms, 0)) return 0;
                j250_tgsi_put(&w, ", ");
                if (!j250_tgsi_emit_operand(&w, &ins->a[4], &imms, 0)) return 0;
                j250_tgsi_put(&w, ", SAMP["); j250_tgsi_uint(&w, ins->tex_slot);
                j250_tgsi_put(&w, "], "); j250_tgsi_put(&w, dim); j250_tgsi_put(&w, "\n");
                continue;
            }
            /* SAMPLE (69) */
            j250_tgsi_put(&w, "  TEX");
            if (ins->sat) j250_tgsi_put(&w, "_SAT");
            j250_tgsi_put(&w, " ");
            if (!j250_tgsi_emit_operand(&w, &ins->a[0], &imms, 1)) return 0;
            j250_tgsi_put(&w, ", ");
            if (!j250_tgsi_emit_operand(&w, &ins->a[1], &imms, 0)) return 0;
            j250_tgsi_put(&w, ", SAMP["); j250_tgsi_uint(&w, ins->tex_slot);
            j250_tgsi_put(&w, "], "); j250_tgsi_put(&w, dim); j250_tgsi_put(&w, "\n");
            continue;
        }
        if (j250_flow_op(ins->op)) {
            if (ins->op == 31u) {
                if (ins->nonzero) {
                    j250_tgsi_put(&w, "  UIF ");
                    if (!j250_tgsi_emit_operand(&w, &ins->a[0], &imms, 0)) return 0;
                    j250_tgsi_put(&w, "\n");
                } else {
                    j250_tgsi_put(&w, "  USEQ TEMP["); j250_tgsi_uint(&w, scratch_temp); j250_tgsi_put(&w, "].x, ");
                    if (!j250_tgsi_emit_operand(&w, &ins->a[0], &imms, 0)) return 0;
                    j250_tgsi_put(&w, ", IMM["); j250_tgsi_uint(&w, zero_imm); j250_tgsi_put(&w, "].xxxx\n");
                    j250_tgsi_put(&w, "  UIF TEMP["); j250_tgsi_uint(&w, scratch_temp); j250_tgsi_put(&w, "].xxxx\n");
                }
                continue;
            }
            if (ins->op == 3u || ins->op == 8u || ins->op == 13u) {
                const char *act = (ins->op == 3u) ? "BRK" : (ins->op == 8u) ? "CONT" : "KILL";
                j250_tgsi_put(&w, "  UIF ");
                if (!j250_tgsi_emit_operand(&w, &ins->a[0], &imms, 0)) return 0;
                j250_tgsi_put(&w, "\n");
                if (!ins->nonzero) j250_tgsi_put(&w, "  ELSE\n");
                j250_tgsi_put(&w, "  "); j250_tgsi_put(&w, act); j250_tgsi_put(&w, "\n  ENDIF\n");
                continue;
            }
            const char *opname = j250_sm4_op_to_tgsi(ins->op);
            if (!opname) return 0;
            j250_tgsi_put(&w, "  "); j250_tgsi_put(&w, opname);
            if (j250_flow_cond(ins->op)) {
                j250_tgsi_put(&w, " ");
                if (!j250_tgsi_emit_operand(&w, &ins->a[0], &imms, 0)) return 0;
            }
            j250_tgsi_put(&w, "\n");
            continue;
        }
        const char *opname = j250_sm4_op_to_tgsi(ins->op);
        if (!opname) return 0;
        for(uint32_t s=0;s<ins->sources;s++)if(ins->a[s+1].mod==4u){
            j250_tgsi_put(&w,"  INEG TEMP[");j250_tgsi_uint(&w,scratch_temp+s);
            j250_tgsi_put(&w,"], ");
            if(!j250_tgsi_emit_operand(&w,&ins->a[s+1],&imms,0))return 0;
            j250_tgsi_put(&w,"\n");
        }
        j250_tgsi_put(&w, "  ");
        j250_tgsi_put(&w, opname);
        if (ins->sat) j250_tgsi_put(&w, "_SAT");
        j250_tgsi_put(&w, " ");
        if (!j250_tgsi_emit_operand(&w, &ins->a[0], &imms, 1)) return 0;
        for (uint32_t s = 0; s < ins->sources; ++s) {
            j250_tgsi_put(&w, ", ");
            if(ins->a[s+1].mod==4u){
                j250_tgsi_put(&w,"TEMP[");j250_tgsi_uint(&w,scratch_temp+s);j250_tgsi_put(&w,"]");
            }else if (!j250_tgsi_emit_operand(&w, &ins->a[1u + s], &imms, 0)) return 0;
        }
        j250_tgsi_put(&w, "\n");
    }
    j250_tgsi_put(&w, "  END\n");
    if (w.capacity && w.data) {
        size_t term = w.length < w.capacity ? w.length : w.capacity - 1u;
        w.data[term] = '\0';
    }
    if (out_len) *out_len = w.length;
    return !w.overflow;
}
#endif
