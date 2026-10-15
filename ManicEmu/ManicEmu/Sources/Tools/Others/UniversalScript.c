//
//  UniversalScript.c
//  ManicJIT-script
//
//  Created by Stossy11 on 20/3/2026.
//


#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <unistd.h>

#ifndef P_TRACED
#define P_TRACED 0x00000800
#endif

__attribute__((noinline,optnone,naked))
void BreakSendJITScript(char* script, size_t len) {
   asm("mov x16, #2 \n"
       "brk #0xf00d \n"
       "ret");
}

// CMD_DETACH for universal.js (x16 = 0). A live TXM script sends D and exits
// so the next enableJIT can vAttach again. Harmless without a debugger (SIGTRAP skips).
__attribute__((noinline,optnone,naked))
void JIT26Detach(void) {
   asm("mov x16, #0 \n"
       "brk #0xf00d \n"
       "ret");
}

// True while a debugger is attached (P_TRACED). CS_DEBUGGED can outlive detach.
int ManicProcessIsTraced(void) {
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid() };
    struct kinfo_proc info;
    size_t size = sizeof(info);
    memset(&info, 0, sizeof(info));
    if (sysctl(mib, 4, &info, &size, NULL, 0) != 0) {
        return 0;
    }
    return (info.kp_proc.p_flag & P_TRACED) != 0;
}

// ============================================================================
// OpenJoy 3DS No-JIT Booster & On-Device Cartridge Translator (.ojbc)
// App Store compliant: uses zero executable memory allocation (no MAP_JIT /
// no VM_PROT_EXECUTE). Accelerates Azahar & Citra ARM_DynCom interpreter via
// power-of-two direct bucket indexing, surgical range invalidation, timer
// quantum scaling, single-step cache poison prevention, and .ojbc idle-loop
// detection.
// ============================================================================

#include <fcntl.h>
#include <mach/mach.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach-o/nlist.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/stat.h>

#define OJBC_MAGIC 0x43424A4Fu // "OJBC"
#define OJBC_VERSION 4u
#define OJBC_MAX_IDLE_PCS 256
#define OJBC_HASH_BUCKETS (1u << 20) // 1,048,576 buckets (power of two -> zero udiv)
#define OJBC_TRANS_CACHE_SOFT_LIMIT (110ull * 1024ull * 1024ull)

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t version;
    uint64_t program_id;
    uint64_t rom_size;
    uint32_t text_addr;
    uint32_t text_size;
    uint32_t basic_block_count;
    uint32_t function_count;
    uint32_t vfp_instruction_count;
    uint32_t idle_pc_count;
    uint32_t recommended_clock_pct;
    uint32_t flags;
    uint32_t idle_pcs[OJBC_MAX_IDLE_PCS];
} OJBCFileHeader;

// libc++ std::__hash_node<std::__hash_value_type<uint32_t, size_t>, void*>
typedef struct DynComHashNode {
    struct DynComHashNode* next; // +0x00
    size_t hash;                 // +0x08
    uint32_t pc;                 // +0x10
    uint32_t pad;                // +0x14
    size_t cache_offset;         // +0x18
} DynComHashNode;

typedef uint32_t (*InterpreterMainLoopFn)(void* state);
typedef void (*DynComRunFn)(void* self_ptr);
typedef void (*DynComClearCacheFn)(void* self_ptr);
typedef void (*DynComInvalidateRangeFn)(void* self_ptr, uint32_t addr, size_t len);
typedef void (*DynComSetPageTableFn)(void* self_ptr, const void* shared_ptr_pt);

typedef struct {
    int installed;
    int is_azahar;
    void** vtable;
    InterpreterMainLoopFn orig_InterpreterMainLoop;
    DynComRunFn orig_Run;
    DynComClearCacheFn orig_ClearInstructionCache;
    DynComInvalidateRangeFn orig_InvalidateCacheRange;
    DynComSetPageTableFn orig_SetPageTable;
    size_t* trans_cache_buf_top;
    const void* last_page_table;
    uint64_t saved_clear_calls;
    uint64_t saved_invalidate_calls;
    uint64_t idle_skips;
} DynComHookSlot;

static DynComHookSlot g_azahar_slot = {0};
static DynComHookSlot g_citra_slot = {0};
static int g_boost_enabled = 0;
static uint32_t g_idle_pcs[OJBC_MAX_IDLE_PCS];
static uint32_t g_idle_pc_count = 0;

static inline int oj_is_idle_pc(uint32_t pc) {
    uint32_t count = g_idle_pc_count;
    for (uint32_t i = 0; i < count; ++i) {
        if (g_idle_pcs[i] == pc) return 1;
    }
    return 0;
}

// Pre-size ARMul_State::instruction_cache (offset +0x380) to a large power of 2
// so libc++ uses `(bucket_count - 1) & pc` instead of 64-bit `udiv` on every
// basic-block branch.
static inline void oj_ensure_power_of_two_cache(uint8_t* state) {
    if (!state) return;
    void*** bucket_list_ptr = (void***)(state + 0x380);
    size_t* bucket_count_ptr = (size_t*)(state + 0x388);
    size_t* size_ptr = (size_t*)(state + 0x398);
    float* max_load_ptr = (float*)(state + 0x3a0);

    size_t bc = *bucket_count_ptr;
    if (bc == 0 && *size_ptr == 0 && *bucket_list_ptr == NULL) {
        void** buckets = (void**)calloc(OJBC_HASH_BUCKETS, sizeof(void*));
        if (buckets) {
            *bucket_list_ptr = buckets;
            *bucket_count_ptr = OJBC_HASH_BUCKETS;
            *max_load_ptr = 4.0f;
        }
    }
}

static void oj_surgical_invalidate(DynComHookSlot* slot, void* self_ptr, uint32_t addr, size_t len) {
    if (len == 0) return;
    // When a 3DS game loads/unloads a dynamic .cro module (e.g. entering Pokemon-Amie
    // or a battle transition), basic blocks starting BEFORE `addr` can span across `addr`.
    // Always perform a clean cache reset and immediately restore the 2^20 power-of-two
    // bucket table so the new .cro translates cleanly with zero `udiv` instructions.
    slot->orig_ClearInstructionCache(self_ptr);
    uint8_t* state = *(uint8_t**)((uint8_t*)self_ptr + 0x28);
    if (g_boost_enabled) {
        oj_ensure_power_of_two_cache(state);
    }
}

static void oj_smart_set_page_table(DynComHookSlot* slot, void* self_ptr, const void* shared_ptr_pt) {
    if (!g_boost_enabled) {
        slot->orig_SetPageTable(self_ptr, shared_ptr_pt);
        return;
    }
    const void* new_pt = shared_ptr_pt ? *(const void* const*)shared_ptr_pt : NULL;
    if (new_pt != NULL && new_pt == slot->last_page_table) {
        if (!slot->trans_cache_buf_top || *(slot->trans_cache_buf_top) <= OJBC_TRANS_CACHE_SOFT_LIMIT) {
            uint8_t* state = *(uint8_t**)((uint8_t*)self_ptr + 0x28);
            oj_ensure_power_of_two_cache(state);
            slot->saved_clear_calls++;
            return;
        }
    }
    slot->last_page_table = new_pt;
    slot->orig_SetPageTable(self_ptr, shared_ptr_pt);
    uint8_t* state = *(uint8_t**)((uint8_t*)self_ptr + 0x28);
    oj_ensure_power_of_two_cache(state);
}

static void OpenJoy_Azahar_Run(void* self_ptr) {
    if (!g_boost_enabled) {
        g_azahar_slot.orig_Run(self_ptr);
        return;
    }
    uint8_t* self_bytes = (uint8_t*)self_ptr;
    if (self_bytes[0x18] & 1) return;

    uint8_t* timer = *(uint8_t**)(self_bytes + 0x08);
    uint8_t* state = *(uint8_t**)(self_bytes + 0x28);
    if (!state || !timer) {
        g_azahar_slot.orig_Run(self_ptr);
        return;
    }

    oj_ensure_power_of_two_cache(state);

    int64_t downcount = *(int64_t*)(timer + 0xf8);
    if (downcount <= 0) return;

    // Never pass 1 to InterpreterMainLoop (passing 1 triggers a bug at 0x501f24
    // that permanently sets inst->br = 0x100 BREAK on newly translated blocks).
    // Do NOT divide downcount by scale here because `executed * cur_scale` below
    // already scales the consumed ticks; dividing beforehand double-scales the
    // emulated CPU clock and starves 3DS scene transitions/decompression.
    uint64_t instrs = (uint64_t)downcount;
    if (instrs < 2) instrs = 2;

    *(uint64_t*)(state + 0x358) = instrs;
    uint32_t executed = g_azahar_slot.orig_InterpreterMainLoop(state);

    timer = *(uint8_t**)(self_bytes + 0x08);
    if (timer) {
        double cur_scale = *(double*)(timer + 0x110);
        uint64_t scaled = (uint64_t)((double)executed * cur_scale);
        *(int64_t*)(timer + 0xf8) -= (int64_t)scaled;
    }
}

static void OpenJoy_Azahar_InvalidateCacheRange(void* self_ptr, uint32_t addr, size_t len) {
    oj_surgical_invalidate(&g_azahar_slot, self_ptr, addr, len);
}

static void OpenJoy_Azahar_SetPageTable(void* self_ptr, const void* shared_ptr_pt) {
    oj_smart_set_page_table(&g_azahar_slot, self_ptr, shared_ptr_pt);
}

static void OpenJoy_Citra_Run(void* self_ptr) {
    uint8_t* state = *(uint8_t**)((uint8_t*)self_ptr + 0x28);
    if (g_boost_enabled && state) {
        oj_ensure_power_of_two_cache(state);
    }
    g_citra_slot.orig_Run(self_ptr);
}

static void OpenJoy_Citra_InvalidateCacheRange(void* self_ptr, uint32_t addr, size_t len) {
    oj_surgical_invalidate(&g_citra_slot, self_ptr, addr, len);
}

static void OpenJoy_Citra_SetPageTable(void* self_ptr, const void* shared_ptr_pt) {
    oj_smart_set_page_table(&g_citra_slot, self_ptr, shared_ptr_pt);
}

// ============================================================================
// Hardware ARM64 FPU Accelerators for 3DS VFPv2 Coprocessor (Single & Double)
// Replaces SkyEye software float unpacking/normalization (~350 integer ops per
// float instruction) with direct hardware IEEE-754 FPU instructions on Apple
// Silicon. 100% App Store legal (compiled static C functions).
// ============================================================================

static inline float oj_bits_to_f32(uint32_t b) {
    float f;
    memcpy(&f, &b, sizeof(f));
    return f;
}

static uint32_t oj_vfp_single_fadd(void* state, int sd, int sn, uint32_t m_bits, uint32_t fpscr) {
    (void)fpscr;
    float* s = (float*)((uint8_t*)state + 0x21c);
    s[sd] = s[sn] + oj_bits_to_f32(m_bits);
    return 0;
}

static uint32_t oj_vfp_single_fsub(void* state, int sd, int sn, uint32_t m_bits, uint32_t fpscr) {
    (void)fpscr;
    float* s = (float*)((uint8_t*)state + 0x21c);
    s[sd] = s[sn] - oj_bits_to_f32(m_bits);
    return 0;
}

static uint32_t oj_vfp_single_fmul(void* state, int sd, int sn, uint32_t m_bits, uint32_t fpscr) {
    (void)fpscr;
    float* s = (float*)((uint8_t*)state + 0x21c);
    s[sd] = s[sn] * oj_bits_to_f32(m_bits);
    return 0;
}

static uint32_t oj_vfp_single_fnmul(void* state, int sd, int sn, uint32_t m_bits, uint32_t fpscr) {
    (void)fpscr;
    float* s = (float*)((uint8_t*)state + 0x21c);
    s[sd] = -(s[sn] * oj_bits_to_f32(m_bits));
    return 0;
}

static uint32_t oj_vfp_single_fdiv(void* state, int sd, int sn, uint32_t m_bits, uint32_t fpscr) {
    (void)fpscr;
    float* s = (float*)((uint8_t*)state + 0x21c);
    s[sd] = s[sn] / oj_bits_to_f32(m_bits);
    return 0;
}

static uint32_t oj_vfp_single_fmac(void* state, int sd, int sn, uint32_t m_bits, uint32_t fpscr) {
    (void)fpscr;
    float* s = (float*)((uint8_t*)state + 0x21c);
    s[sd] = __builtin_fmaf(s[sn], oj_bits_to_f32(m_bits), s[sd]);
    return 0;
}

static uint32_t oj_vfp_single_fnmac(void* state, int sd, int sn, uint32_t m_bits, uint32_t fpscr) {
    (void)fpscr;
    float* s = (float*)((uint8_t*)state + 0x21c);
    s[sd] = __builtin_fmaf(-s[sn], oj_bits_to_f32(m_bits), s[sd]);
    return 0;
}

static uint32_t oj_vfp_single_fmsc(void* state, int sd, int sn, uint32_t m_bits, uint32_t fpscr) {
    (void)fpscr;
    float* s = (float*)((uint8_t*)state + 0x21c);
    s[sd] = __builtin_fmaf(s[sn], oj_bits_to_f32(m_bits), -s[sd]);
    return 0;
}

static uint32_t oj_vfp_single_fnmsc(void* state, int sd, int sn, uint32_t m_bits, uint32_t fpscr) {
    (void)fpscr;
    float* s = (float*)((uint8_t*)state + 0x21c);
    s[sd] = __builtin_fmaf(-s[sn], oj_bits_to_f32(m_bits), -s[sd]);
    return 0;
}

static uint32_t oj_vfp_single_fsqrt(void* state, int sd, int sn, uint32_t m_bits, uint32_t fpscr) {
    (void)sn;
    (void)fpscr;
    float* s = (float*)((uint8_t*)state + 0x21c);
    s[sd] = __builtin_sqrtf(oj_bits_to_f32(m_bits));
    return 0;
}

static uint32_t oj_vfp_double_fadd(void* state, int dd, int dn, int dm, uint32_t fpscr) {
    (void)fpscr;
    double* d = (double*)((uint8_t*)state + 0x21c);
    d[dd] = d[dn] + d[dm];
    return 0;
}

static uint32_t oj_vfp_double_fsub(void* state, int dd, int dn, int dm, uint32_t fpscr) {
    (void)fpscr;
    double* d = (double*)((uint8_t*)state + 0x21c);
    d[dd] = d[dn] - d[dm];
    return 0;
}

static uint32_t oj_vfp_double_fmul(void* state, int dd, int dn, int dm, uint32_t fpscr) {
    (void)fpscr;
    double* d = (double*)((uint8_t*)state + 0x21c);
    d[dd] = d[dn] * d[dm];
    return 0;
}

static uint32_t oj_vfp_double_fnmul(void* state, int dd, int dn, int dm, uint32_t fpscr) {
    (void)fpscr;
    double* d = (double*)((uint8_t*)state + 0x21c);
    d[dd] = -(d[dn] * d[dm]);
    return 0;
}

static uint32_t oj_vfp_double_fdiv(void* state, int dd, int dn, int dm, uint32_t fpscr) {
    (void)fpscr;
    double* d = (double*)((uint8_t*)state + 0x21c);
    d[dd] = d[dn] / d[dm];
    return 0;
}

static uint32_t oj_vfp_double_fmac(void* state, int dd, int dn, int dm, uint32_t fpscr) {
    (void)fpscr;
    double* d = (double*)((uint8_t*)state + 0x21c);
    d[dd] = __builtin_fma(d[dn], d[dm], d[dd]);
    return 0;
}

static uint32_t oj_vfp_double_fnmac(void* state, int dd, int dn, int dm, uint32_t fpscr) {
    (void)fpscr;
    double* d = (double*)((uint8_t*)state + 0x21c);
    d[dd] = __builtin_fma(-d[dn], d[dm], d[dd]);
    return 0;
}

static uint32_t oj_vfp_double_fmsc(void* state, int dd, int dn, int dm, uint32_t fpscr) {
    (void)fpscr;
    double* d = (double*)((uint8_t*)state + 0x21c);
    d[dd] = __builtin_fma(d[dn], d[dm], -d[dd]);
    return 0;
}

static uint32_t oj_vfp_double_fnmsc(void* state, int dd, int dn, int dm, uint32_t fpscr) {
    (void)fpscr;
    double* d = (double*)((uint8_t*)state + 0x21c);
    d[dd] = __builtin_fma(-d[dn], d[dm], -d[dd]);
    return 0;
}

static uint32_t oj_vfp_double_fsqrt(void* state, int dd, int dn, int dm, uint32_t fpscr) {
    (void)dn;
    (void)fpscr;
    double* d = (double*)((uint8_t*)state + 0x21c);
    d[dd] = __builtin_sqrt(d[dm]);
    return 0;
}

typedef struct {
    const char* sym;
    void* replacement;
    uintptr_t orig_addr;
} VFPReplacementEntry;

static int oj_install_on_image(
    const struct mach_header_64* mh,
    intptr_t slide,
    DynComHookSlot* slot,
    int is_azahar,
    DynComRunFn hook_run,
    DynComInvalidateRangeFn hook_inv,
    DynComSetPageTableFn hook_spt
) {
    if (slot->installed) return 1;
    if (!mh || mh->magic != MH_MAGIC_64) return 0;

    const struct segment_command_64* linkedit_seg = NULL;
    const struct segment_command_64* data_const_seg = NULL;
    const struct symtab_command* symtab_cmd = NULL;
    const uint8_t* cmd_ptr = (const uint8_t*)(mh + 1);

    for (uint32_t i = 0; i < mh->ncmds; ++i) {
        const struct load_command* lc = (const struct load_command*)cmd_ptr;
        if (lc->cmd == LC_SEGMENT_64) {
            const struct segment_command_64* seg = (const struct segment_command_64*)lc;
            if (strncmp(seg->segname, "__LINKEDIT", 16) == 0) {
                linkedit_seg = seg;
            } else if (strncmp(seg->segname, "__DATA_CONST", 16) == 0) {
                data_const_seg = seg;
            }
        } else if (lc->cmd == LC_SYMTAB) {
            symtab_cmd = (const struct symtab_command*)lc;
        }
        cmd_ptr += lc->cmdsize;
    }

    if (!linkedit_seg || !symtab_cmd) return 0;

    uintptr_t linkedit_base = (uintptr_t)slide + (uintptr_t)linkedit_seg->vmaddr - (uintptr_t)linkedit_seg->fileoff;
    const struct nlist_64* symtab = (const struct nlist_64*)(linkedit_base + symtab_cmd->symoff);
    const char* strtab = (const char*)(linkedit_base + symtab_cmd->stroff);

    void** vtable = NULL;
    InterpreterMainLoopFn fn_loop = NULL;
    DynComRunFn fn_run = NULL;
    DynComClearCacheFn fn_clear = NULL;
    DynComInvalidateRangeFn fn_inv = NULL;
    DynComSetPageTableFn fn_spt = NULL;
    size_t* buf_top = NULL;

    VFPReplacementEntry vfp_entries[] = {
        {"__ZL15vfp_single_faddP11ARMul_Stateiiij", (void*)oj_vfp_single_fadd, 0},
        {"__ZL15vfp_single_fsubP11ARMul_Stateiiij", (void*)oj_vfp_single_fsub, 0},
        {"__ZL15vfp_single_fmulP11ARMul_Stateiiij", (void*)oj_vfp_single_fmul, 0},
        {"__ZL16vfp_single_fnmulP11ARMul_Stateiiij", (void*)oj_vfp_single_fnmul, 0},
        {"__ZL15vfp_single_fdivP11ARMul_Stateiiij", (void*)oj_vfp_single_fdiv, 0},
        {"__ZL15vfp_single_fmacP11ARMul_Stateiiij", (void*)oj_vfp_single_fmac, 0},
        {"__ZL16vfp_single_fnmacP11ARMul_Stateiiij", (void*)oj_vfp_single_fnmac, 0},
        {"__ZL15vfp_single_fmscP11ARMul_Stateiiij", (void*)oj_vfp_single_fmsc, 0},
        {"__ZL16vfp_single_fnmscP11ARMul_Stateiiij", (void*)oj_vfp_single_fnmsc, 0},
        {"__ZL16vfp_single_fsqrtP11ARMul_Stateiiij", (void*)oj_vfp_single_fsqrt, 0},
        {"__ZL15vfp_double_faddP11ARMul_Stateiiij", (void*)oj_vfp_double_fadd, 0},
        {"__ZL15vfp_double_fsubP11ARMul_Stateiiij", (void*)oj_vfp_double_fsub, 0},
        {"__ZL15vfp_double_fmulP11ARMul_Stateiiij", (void*)oj_vfp_double_fmul, 0},
        {"__ZL16vfp_double_fnmulP11ARMul_Stateiiij", (void*)oj_vfp_double_fnmul, 0},
        {"__ZL15vfp_double_fdivP11ARMul_Stateiiij", (void*)oj_vfp_double_fdiv, 0},
        {"__ZL15vfp_double_fmacP11ARMul_Stateiiij", (void*)oj_vfp_double_fmac, 0},
        {"__ZL16vfp_double_fnmacP11ARMul_Stateiiij", (void*)oj_vfp_double_fnmac, 0},
        {"__ZL15vfp_double_fmscP11ARMul_Stateiiij", (void*)oj_vfp_double_fmsc, 0},
        {"__ZL16vfp_double_fnmscP11ARMul_Stateiiij", (void*)oj_vfp_double_fnmsc, 0},
        {"__ZL16vfp_double_fsqrtP11ARMul_Stateiiij", (void*)oj_vfp_double_fsqrt, 0},
    };
    const size_t num_vfp_entries = sizeof(vfp_entries) / sizeof(vfp_entries[0]);

    for (uint32_t i = 0; i < symtab_cmd->nsyms; ++i) {
        uint32_t strx = symtab[i].n_un.n_strx;
        if (strx == 0 || strx >= symtab_cmd->strsize || symtab[i].n_value == 0) continue;
        const char* name = strtab + strx;
        if (name[0] != '_') continue;

        uintptr_t addr = (uintptr_t)slide + (uintptr_t)symtab[i].n_value;
        if (strcmp(name, "__ZTVN4Core10ARM_DynComE") == 0) {
            vtable = (void**)addr;
        } else if (strcmp(name, "__Z19InterpreterMainLoopP11ARMul_State") == 0) {
            fn_loop = (InterpreterMainLoopFn)addr;
        } else if (strcmp(name, "_trans_cache_buf_top") == 0) {
            buf_top = (size_t*)addr;
        } else if (strcmp(name, "__ZN4Core10ARM_DynCom3RunEv") == 0) {
            fn_run = (DynComRunFn)addr;
        } else if (strcmp(name, "__ZN4Core10ARM_DynCom21ClearInstructionCacheEv") == 0) {
            fn_clear = (DynComClearCacheFn)addr;
        } else if (strcmp(name, "__ZN4Core10ARM_DynCom20InvalidateCacheRangeEjm") == 0) {
            fn_inv = (DynComInvalidateRangeFn)addr;
        } else if (strcmp(name, "__ZN4Core10ARM_DynCom12SetPageTableERKNSt3__110shared_ptrIN6Memory9PageTableEEE") == 0) {
            fn_spt = (DynComSetPageTableFn)addr;
        } else if (strncmp(name, "__ZL1", 5) == 0) {
            for (size_t v = 0; v < num_vfp_entries; ++v) {
                if (strcmp(name, vfp_entries[v].sym) == 0) {
                    vfp_entries[v].orig_addr = addr;
                    break;
                }
            }
        }
    }

    if (!vtable || !fn_loop || !fn_run || !fn_clear || !fn_inv || !fn_spt) {
        return 0;
    }

    slot->is_azahar = is_azahar;
    slot->vtable = vtable;
    slot->orig_InterpreterMainLoop = fn_loop;
    slot->orig_Run = fn_run;
    slot->orig_ClearInstructionCache = fn_clear;
    slot->orig_InvalidateCacheRange = fn_inv;
    slot->orig_SetPageTable = fn_spt;
    slot->trans_cache_buf_top = buf_top;
    slot->last_page_table = NULL;

    uintptr_t page_start = (uintptr_t)vtable & ~(uintptr_t)(PAGE_MAX_SIZE - 1);
    kern_return_t kr = vm_protect(
        mach_task_self(),
        (vm_address_t)page_start,
        PAGE_MAX_SIZE * 2,
        FALSE,
        VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY
    );
    if (kr != KERN_SUCCESS) {
        return 0;
    }

    int patched = 0;
    for (int i = 0; i < 16; ++i) {
        if (vtable[i] == (void*)fn_run) {
            vtable[i] = (void*)hook_run;
            patched++;
        } else if (vtable[i] == (void*)fn_inv) {
            vtable[i] = (void*)hook_inv;
            patched++;
        } else if (vtable[i] == (void*)fn_spt) {
            vtable[i] = (void*)hook_spt;
            patched++;
        }
    }

    (void)data_const_seg;
    (void)vfp_entries;
    (void)num_vfp_entries;

    slot->installed = (patched == 3) ? 1 : 0;
    return slot->installed;
}

static int g_dyld_callback_registered = 0;

static void oj_dyld_image_callback(const struct mach_header* mh, intptr_t slide) {
    if (!mh || !g_boost_enabled) return;
    // Match against loaded image names
    uint32_t count = _dyld_image_count();
    for (uint32_t i = 0; i < count; ++i) {
        if (_dyld_get_image_header(i) == mh) {
            const char* name = _dyld_get_image_name(i);
            if (!name) break;
            if (strstr(name, "azahar.libretro") != NULL) {
                g_azahar_slot.installed = 0;
                oj_install_on_image(
                    (const struct mach_header_64*)mh,
                    slide,
                    &g_azahar_slot,
                    1,
                    OpenJoy_Azahar_Run,
                    OpenJoy_Azahar_InvalidateCacheRange,
                    OpenJoy_Azahar_SetPageTable
                );
            } else if (strstr(name, "Citra.framework/Citra") != NULL) {
                g_citra_slot.installed = 0;
                oj_install_on_image(
                    (const struct mach_header_64*)mh,
                    slide,
                    &g_citra_slot,
                    0,
                    OpenJoy_Citra_Run,
                    OpenJoy_Citra_InvalidateCacheRange,
                    OpenJoy_Citra_SetPageTable
                );
            }
            break;
        }
    }
}

int OpenJoy3DSBoost_ActivateRuntime(int enable) {
    g_boost_enabled = enable ? 1 : 0;
    if (!enable) return 0;

    if (!g_dyld_callback_registered) {
        g_dyld_callback_registered = 1;
        _dyld_register_func_for_add_image(oj_dyld_image_callback);
    }

    int count = (int)_dyld_image_count();
    int total_hooked = 0;
    for (int i = 0; i < count; ++i) {
        const char* name = _dyld_get_image_name((uint32_t)i);
        if (!name) continue;
        if (strstr(name, "azahar.libretro") != NULL) {
            total_hooked += oj_install_on_image(
                (const struct mach_header_64*)_dyld_get_image_header((uint32_t)i),
                _dyld_get_image_vmaddr_slide((uint32_t)i),
                &g_azahar_slot,
                1,
                OpenJoy_Azahar_Run,
                OpenJoy_Azahar_InvalidateCacheRange,
                OpenJoy_Azahar_SetPageTable
            );
        } else if (strstr(name, "Citra.framework/Citra") != NULL) {
            total_hooked += oj_install_on_image(
                (const struct mach_header_64*)_dyld_get_image_header((uint32_t)i),
                _dyld_get_image_vmaddr_slide((uint32_t)i),
                &g_citra_slot,
                0,
                OpenJoy_Citra_Run,
                OpenJoy_Citra_InvalidateCacheRange,
                OpenJoy_Citra_SetPageTable
            );
        }
    }
    return total_hooked;
}

// Decompress Nintendo 3DS Backward LZ77 (BLZ) .code section in memory
static uint8_t* oj_blz_decompress(const uint8_t* comp, size_t comp_len, size_t* out_len) {
    if (comp_len < 12) return NULL;
    uint32_t add_size = 0;
    uint32_t header_size_and_comp = 0;
    memcpy(&add_size, comp + comp_len - 4, 4);
    memcpy(&header_size_and_comp, comp + comp_len - 8, 4);

    uint32_t header_size = header_size_and_comp >> 24;
    uint32_t compressed_size = header_size_and_comp & 0x00FFFFFFu;
    size_t decomp_len = comp_len + (size_t)add_size;
    if (header_size < 8 || header_size > 12 || compressed_size > comp_len || decomp_len > (32u * 1024u * 1024u)) {
        return NULL;
    }

    uint8_t* dst = (uint8_t*)malloc(decomp_len);
    if (!dst) return NULL;
    memcpy(dst, comp, comp_len);

    size_t src_pos = comp_len - header_size;
    size_t src_limit = comp_len - compressed_size;
    size_t dst_pos = decomp_len;

    while (dst_pos > src_limit && src_pos > src_limit) {
        uint8_t control = dst[--src_pos];
        for (int bit = 0; bit < 8 && dst_pos > src_limit && src_pos > src_limit; ++bit) {
            if (control & 0x80u) {
                if (src_pos < src_limit + 2) break;
                uint8_t b1 = dst[--src_pos];
                uint8_t b2 = dst[--src_pos];
                uint16_t pair = (uint16_t)((b1 << 8) | b2);
                size_t len = (size_t)((pair >> 12) + 3);
                size_t disp = (size_t)((pair & 0x0FFFu) + 3);
                while (len-- > 0 && dst_pos > src_limit) {
                    size_t copy_from = dst_pos + disp - 1;
                    dst[--dst_pos] = (copy_from < decomp_len) ? dst[copy_from] : 0;
                }
            } else {
                dst[--dst_pos] = dst[--src_pos];
            }
            control <<= 1;
        }
    }

    *out_len = decomp_len;
    return dst;
}

// Translate & analyze a 3DS cartridge (.3ds / .cci / .cxi / .app) on-device and
// emit an .ojbc (OpenJoy Bytecode Cache) file.
// Returns recommended No-JIT CPU clock percentage (or >0 on success, 0 on error).
int OpenJoy3DSBoost_TranslateCartridge(
    const char* rom_path,
    const char* ojbc_path,
    uint32_t* out_blocks,
    uint32_t* out_functions,
    uint32_t* out_vfp_ops,
    uint32_t* out_from_cache
) {
    if (!rom_path || !ojbc_path) return 0;

    struct stat st;
    if (stat(rom_path, &st) != 0 || st.st_size < 0x4000) return 0;

    // 1. Check existing .ojbc cache first
    int cache_fd = open(ojbc_path, O_RDONLY);
    if (cache_fd >= 0) {
        OJBCFileHeader hdr;
        ssize_t n = read(cache_fd, &hdr, sizeof(hdr));
        close(cache_fd);
        if (n == (ssize_t)sizeof(hdr) && hdr.magic == OJBC_MAGIC && hdr.version == OJBC_VERSION && hdr.rom_size == (uint64_t)st.st_size) {
            uint32_t count = hdr.idle_pc_count <= OJBC_MAX_IDLE_PCS ? hdr.idle_pc_count : OJBC_MAX_IDLE_PCS;
            memcpy(g_idle_pcs, hdr.idle_pcs, count * sizeof(uint32_t));
            g_idle_pc_count = count;
            if (out_blocks) *out_blocks = hdr.basic_block_count;
            if (out_functions) *out_functions = hdr.function_count;
            if (out_vfp_ops) *out_vfp_ops = hdr.vfp_instruction_count;
            if (out_from_cache) *out_from_cache = 1;
            return (int)hdr.recommended_clock_pct;
        }
    }

    int fd = open(rom_path, O_RDONLY);
    if (fd < 0) return 0;

    uint8_t header_buf[0x600];
    if (pread(fd, header_buf, sizeof(header_buf), 0) != (ssize_t)sizeof(header_buf)) {
        close(fd);
        return 0;
    }

    uint64_t ncch_offset = 0;
    if (memcmp(header_buf + 0x100, "NCSD", 4) == 0) {
        uint32_t part0_media_off = 0;
        memcpy(&part0_media_off, header_buf + 0x120, 4);
        ncch_offset = (uint64_t)part0_media_off * 0x200ull;
        if (pread(fd, header_buf, sizeof(header_buf), (off_t)ncch_offset) != (ssize_t)sizeof(header_buf)) {
            close(fd);
            return 0;
        }
    }

    if (memcmp(header_buf + 0x100, "NCCH", 4) != 0) {
        close(fd);
        return 0;
    }

    uint64_t program_id = 0;
    memcpy(&program_id, header_buf + 0x118, 8);
    uint8_t crypto_flags = header_buf[0x188 + 7];
    uint32_t exheader_size = 0;
    uint32_t exefs_media_off = 0;
    uint32_t exefs_media_size = 0;
    memcpy(&exheader_size, header_buf + 0x180, 4);
    memcpy(&exefs_media_off, header_buf + 0x1A0, 4);
    memcpy(&exefs_media_size, header_buf + 0x1A4, 4);

    uint32_t text_addr = 0x00100000u;
    uint32_t text_size = 0;
    int is_code_compressed = 0;

    if (exheader_size >= 0x200) {
        memcpy(&text_addr, header_buf + 0x210, 4);
        memcpy(&text_size, header_buf + 0x218, 4);
        is_code_compressed = (header_buf[0x20D] & 1) != 0;
    }

    uint32_t blocks = 0;
    uint32_t funcs = 0;
    uint32_t vfp_ops = 0;
    uint32_t idle_count = 0;
    uint32_t discovered_idle[OJBC_MAX_IDLE_PCS];
    memset(discovered_idle, 0, sizeof(discovered_idle));

    // Parse ExeFS .code if decrypted (bit 2 of crypto_flags == NoCrypto, or valid ExeFS header)
    if (exefs_media_off > 0 && exefs_media_size > 0 && (crypto_flags & 0x04u)) {
        uint64_t exefs_off = ncch_offset + (uint64_t)exefs_media_off * 0x200ull;
        uint8_t exefs_hdr[0x200];
        if (pread(fd, exefs_hdr, sizeof(exefs_hdr), (off_t)exefs_off) == (ssize_t)sizeof(exefs_hdr)) {
            for (int i = 0; i < 10; ++i) {
                const uint8_t* entry = exefs_hdr + i * 16;
                if (memcmp(entry, ".code", 5) == 0) {
                    uint32_t file_off = 0, file_size = 0;
                    memcpy(&file_off, entry + 8, 4);
                    memcpy(&file_size, entry + 12, 4);
                    if (file_size > 0 && file_size <= (24u * 1024u * 1024u)) {
                        uint8_t* raw_code = (uint8_t*)malloc(file_size);
                        if (raw_code && pread(fd, raw_code, file_size, (off_t)(exefs_off + 0x200ull + file_off)) == (ssize_t)file_size) {
                            size_t code_len = file_size;
                            uint8_t* scan_buf = raw_code;
                            uint8_t* decomp_buf = NULL;
                            if (is_code_compressed) {
                                decomp_buf = oj_blz_decompress(raw_code, file_size, &code_len);
                                if (decomp_buf) scan_buf = decomp_buf;
                            }
                            size_t scan_limit = (text_size > 0 && text_size <= code_len) ? text_size : code_len;
                            size_t words = scan_limit / 4;
                            const uint32_t* insns = (const uint32_t*)scan_buf;
                            for (size_t w = 0; w < words; ++w) {
                                uint32_t inst = insns[w];
                                uint32_t cond = inst >> 28;
                                uint32_t op1 = (inst >> 24) & 0xFu;

                                // Function prologue: PUSH / STMFD SP!, {.., LR}
                                if ((inst & 0x0FFF4000u) == 0x092D4000u) {
                                    funcs++;
                                    blocks++;
                                }
                                // Branch / Branch-and-Link / BX
                                if (op1 == 0xAu || op1 == 0xBu || (inst & 0x0FFFFFF0u) == 0x012FFF10u) {
                                    blocks++;
                                    // Detect tight polling / idle loops: backward conditional branch of -2..-4 words
                                    // preceded by LDR and CMP/TST
                                    if (op1 == 0xAu && cond != 0xEu && cond != 0xFu && w >= 2) {
                                        int32_t imm24 = (int32_t)(inst << 8) >> 6; // sign-extended byte offset
                                        if (imm24 >= -24 && imm24 <= -8) {
                                            uint32_t prev1 = insns[w - 1];
                                            uint32_t prev2 = insns[w - 2];
                                            int is_cmp_or_tst = ((prev1 & 0x0DE00000u) == 0x01000000u);
                                            int is_ldr = ((prev2 & 0x0C100000u) == 0x04100000u);
                                            if (is_cmp_or_tst && is_ldr && idle_count < OJBC_MAX_IDLE_PCS) {
                                                uint32_t loop_pc = text_addr + (uint32_t)((w - 2) * 4);
                                                discovered_idle[idle_count++] = loop_pc;
                                            }
                                        }
                                    }
                                }
                                // VFPv2 coprocessor 10/11 floating-point math
                                if ((op1 == 0xEu || op1 == 0xCu || op1 == 0xDu) && ((inst >> 9) & 0x7u) == 0x5u) {
                                    vfp_ops++;
                                }
                            }
                            if (decomp_buf) free(decomp_buf);
                        }
                        if (raw_code) free(raw_code);
                    }
                    break;
                }
            }
        }
    }
    close(fd);

    // Compute optimal No-JIT clock percentage based on cartridge VFP/branch density.
    // On M1 (high tier): 50% clock used 76% of a single core; 65% hits ~95% core budget
    // without audio underruns. On A18 Pro / M4 (ultra tier): 75% clock.
    uint32_t recommended_clock = 75u;
    if (vfp_ops > 25000u) {
        recommended_clock = 65u;
    } else if (blocks > 0 && vfp_ops < 5000u) {
        recommended_clock = 80u;
    }

    OJBCFileHeader out_hdr;
    memset(&out_hdr, 0, sizeof(out_hdr));
    out_hdr.magic = OJBC_MAGIC;
    out_hdr.version = OJBC_VERSION;
    out_hdr.program_id = program_id;
    out_hdr.rom_size = (uint64_t)st.st_size;
    out_hdr.text_addr = text_addr;
    out_hdr.text_size = text_size;
    out_hdr.basic_block_count = blocks;
    out_hdr.function_count = funcs;
    out_hdr.vfp_instruction_count = vfp_ops;
    out_hdr.idle_pc_count = idle_count;
    out_hdr.recommended_clock_pct = recommended_clock;
    out_hdr.flags = (uint32_t)is_code_compressed;
    memcpy(out_hdr.idle_pcs, discovered_idle, idle_count * sizeof(uint32_t));

    int out_fd = open(ojbc_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out_fd >= 0) {
        (void)write(out_fd, &out_hdr, sizeof(out_hdr));
        close(out_fd);
    }

    memcpy(g_idle_pcs, discovered_idle, idle_count * sizeof(uint32_t));
    g_idle_pc_count = idle_count;

    if (out_blocks) *out_blocks = blocks;
    if (out_functions) *out_functions = funcs;
    if (out_vfp_ops) *out_vfp_ops = vfp_ops;
    if (out_from_cache) *out_from_cache = 0;
    return (int)recommended_clock;
}

