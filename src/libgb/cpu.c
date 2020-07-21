#include "cpu.h"
#include "memory.h"

#include "bus.h"
#include "bits.h"

#include <stdbool.h>
#include <stdio.h>
#include <assert.h>
#include <string.h>

typedef uint8_t gb_cpu_flag_t;

typedef void (*gb_cpu_op_fn_t)(gb_cpu_t *);

typedef struct
{
    uint16_t code;
} gb_cpu_op_t;

typedef struct
{
    gb_cpu_op_t op;       /* op code */
    const char *disasm;   /* human readable pnumonic */
    const char *desc;     /* human readable description of operation */
    uint8_t width;        /* size in bytes of op + args */
    uint8_t cycles;       /* number of cpu cycles instruction takes to execute */
    uint8_t flags;        /* cpu flags impacted by instruction */
    gb_cpu_op_fn_t exec;  /* function to perform the operation */
} gb_cpu_instruction_t;

const gb_cpu_instruction_t instructions[256];
const gb_cpu_instruction_t cb_instructions[256];


typedef enum gb_cpu_interrupt_t {
    GB_CPU_INTERRUPT_VBLANK   = 0x0,
    GB_CPU_INTERRUPT_LCD_STAT = 0x1,
    GB_CPU_INTERRUPT_TIMER    = 0x2,
    GB_CPU_INTERRUPT_SERIAL   = 0x3,
    GB_CPU_INTERRUPT_JOYPAD   = 0x4,
    GB_CPU_INTERRUPT_COUNT    = 0x5,
} gb_cpu_interrupt_t;

/*
 * Known addresses
 */

/* Initial location of the PC - this is after any boot rom is executed */
const uint16_t GB_CPU_START_ADDR = 0x0100;


/* location of the byte used as the interrupt enable (IE) register */
static const uint16_t GB_CPU_INTERRUPT_ENALBE_ADDR = 0xFFFFu;

/* location of the byte used as the interrupt request flag (IR) */
static const uint16_t GB_CPU_INTERRUPT_FLAG_ADDR = 0xFF0Fu;

/*
 * zero fill:
 * This bit becomes set (1) if the result of an operation has been zero (0). Used for conditional jumps.
 */
static const gb_cpu_flag_t GB_CPU_FLAG_ZF = 7u;

/*
 * add/sub
 * These flags are (rarely) used for the DAA instruction only,
 * N Indicates whether the previous instruction has been an addition or subtraction,
 * and H indicates carry for lower 4bits of the result, also for DAA, the C flag must indicate carry for upper 8bits.
 * After adding/subtracting two BCD numbers, DAA is intended to convert the result into BCD format;
 * BCD numbers are ranged from 00h to 99h rather than 00h to FFh.
 * Because C and H flags must contain carry-outs for each digit,
 * DAA cannot be used for 16bit operations (which have 4 digits),
 * or for INC/DEC operations (which do not affect C-flag).
 */
static const gb_cpu_flag_t GB_CPU_FLAG_N = 6u; /* add/sub    */

/*
 * Carry flags
 * Becomes set when the result of an addition became bigger than FFh (8bit) or FFFFh (16bit).
 * Or when the result of a subtraction or comparision became less than zero
 * (much as for Z80 and 80x86 CPUs, but unlike as for 65XX and ARM CPUs).
 *
 * Also the flag becomes set when a rotate/shift operation has shifted-out a "1"-bit.
 * Used for conditional jumps, and for instructions such like ADC, SBC, RL, RLA, etc.
 */
static const gb_cpu_flag_t GB_CPU_FLAG_H = 5u;  /* half-carry */
static const gb_cpu_flag_t GB_CPU_FLAG_CY = 4u; /* carry      */

static const gb_cpu_flag_t GB_CPU_FLAG_NONE = 0u;

static const uint16_t GB_CPU_INTERRUPT_VECTORS[] = {
    0x0040u /* V Blank */,
    0x0048u /* LCD STAT */,
    0x0050u /* Timer */,
    0x0058u /* Serial */,
    0x0060u /* Joypad */,
    0x0000u /* count */,
};

/*
 * gb_cpu_register_t describes a general purpose 16 bit register
 * that may work as two independent 8 bit registers.
 */
typedef struct
{
    union
    {
        struct
        {
            uint8_t low;
            uint8_t high;
        };
        uint16_t value;
    };
} gb_cpu_register_t;

/*
 * gb_cpu_sp_t describes
 */
typedef struct
{
    uint16_t value;
} gp_cpu_sp_t;

typedef struct
{
    uint16_t value;
} gp_cpu_pc_t;

typedef struct gb_cpu_t
{
    struct
    {
        gb_cpu_register_t AF;
        gb_cpu_register_t BC;
        gb_cpu_register_t DE;
        gb_cpu_register_t HL;

        gp_cpu_sp_t SP;
        gp_cpu_pc_t PC;

        bool ime; /* interrupt master enable register */
    } registers;

    uint64_t counter; /* instruction counter - increments once per instruction */

    const gb_cpu_instruction_t instruction_set[256];    /* expected to have 256 entries */
    const gb_cpu_instruction_t cb_instruction_set[256]; /* expected to have 256 entries */

    gb_bus_t *bus;

    /*
     * application related fields
     */
    gb_log_fn_t log; /* logging callback */
    void *log_ctx;   /* logging context */
    const char *err; /* any error state */
} gb_cpu_t;

/*
 * aborting routines
 */
static void gb_cpu_abort(gb_cpu_t *cpu, const char *msg)
{
    cpu->err = msg;
}

/*
 * bit helpers
 */


/*
 * Flag controls
 */
static void gb_cpu_flag_set(gb_cpu_t *cpu, gb_cpu_flag_t flag)
{
    cpu->registers.AF.low = gb_bit_set(cpu->registers.AF.low, flag) & 0xF0u;
}

static void gb_cpu_flag_clr(gb_cpu_t *cpu, gb_cpu_flag_t flag)
{
    cpu->registers.AF.low &= ~(1u << flag);
    cpu->registers.AF.low &= 0xF0u;
}

static void gb_cpu_flag_set_cond(gb_cpu_t *cpu, gb_cpu_flag_t flag, bool cond)
{
    cond ? gb_cpu_flag_set(cpu, flag) : gb_cpu_flag_clr(cpu, flag);
}

static bool gb_cpu_flag_isset(gb_cpu_t *cpu, gb_cpu_flag_t flag)
{
    return gb_bit_isset(cpu->registers.AF.low, flag);
}

static void gb_cpu_flag_flip(gb_cpu_t *cpu, gb_cpu_flag_t flag)
{
    gb_cpu_flag_isset(cpu, flag) ? gb_cpu_flag_clr(cpu, flag) : gb_cpu_flag_set(cpu, flag);
}

/*
 * Memory helpers
 */
static uint8_t gb_cpu_get_addr(gb_cpu_t *cpu, uint16_t addr)
{
    uint8_t value = gb_bus_read(cpu->bus, addr);
    gb_bus_step(cpu->bus);
    return value;
}

static void gb_cpu_set_addr(gb_cpu_t *cpu, uint16_t addr, uint8_t value)
{
    gb_bus_write(cpu->bus, addr, value);
    gb_bus_step(cpu->bus);
}

/*
 * Register helpers
 */

/* @formatter:off */
uint16_t gb_cpu_get_reg_af(gb_cpu_t *cpu)             { return cpu->registers.AF.value; }
uint16_t gb_cpu_get_reg_bc(gb_cpu_t *cpu)             { return cpu->registers.BC.value; }
uint16_t gb_cpu_get_reg_de(gb_cpu_t *cpu)             { return cpu->registers.DE.value; }
uint16_t gb_cpu_get_reg_hl(gb_cpu_t *cpu)             { return cpu->registers.HL.value; }

static void gb_cpu_set_reg_af(gb_cpu_t *cpu, uint16_t value) {
    cpu->registers.AF.value = value;
    cpu->registers.AF.low &= 0xF0u; /* make sure nothing silly gets into those lower bits */
}

static void gb_cpu_set_reg_bc(gb_cpu_t *cpu, uint16_t value) { cpu->registers.BC.value = value; }
static void gb_cpu_set_reg_de(gb_cpu_t *cpu, uint16_t value) { cpu->registers.DE.value = value; }
static void gb_cpu_set_reg_hl(gb_cpu_t *cpu, uint16_t value) { cpu->registers.HL.value = value; }
static uint8_t gb_cpu_get_reg_a(gb_cpu_t *cpu)               { return cpu->registers.AF.high; }
static uint8_t gb_cpu_get_reg_b(gb_cpu_t *cpu)               { return cpu->registers.BC.high; }
static uint8_t gb_cpu_get_reg_c(gb_cpu_t *cpu)               { return cpu->registers.BC.low;  }
static uint8_t gb_cpu_get_reg_d(gb_cpu_t *cpu)               { return cpu->registers.DE.high; }
static uint8_t gb_cpu_get_reg_e(gb_cpu_t *cpu)               { return cpu->registers.DE.low;  }
static uint8_t gb_cpu_get_reg_h(gb_cpu_t *cpu)               { return cpu->registers.HL.high; }
static uint8_t gb_cpu_get_reg_l(gb_cpu_t *cpu)               { return cpu->registers.HL.low;  }
static void gb_cpu_set_reg_a(gb_cpu_t *cpu, uint8_t value)   {
    cpu->registers.AF.high = value;
}
static void gb_cpu_set_reg_b(gb_cpu_t *cpu, uint8_t value)   { cpu->registers.BC.high = value; }
static void gb_cpu_set_reg_c(gb_cpu_t *cpu, uint8_t value)   { cpu->registers.BC.low  = value; }
static void gb_cpu_set_reg_d(gb_cpu_t *cpu, uint8_t value)   { cpu->registers.DE.high = value; }
static void gb_cpu_set_reg_e(gb_cpu_t *cpu, uint8_t value)   { cpu->registers.DE.low  = value; }
static void gb_cpu_set_reg_h(gb_cpu_t *cpu, uint8_t value)   { cpu->registers.HL.high = value; }
static void gb_cpu_set_reg_l(gb_cpu_t *cpu, uint8_t value)   { cpu->registers.HL.low  = value; }

static uint16_t gb_cpu_geti_reg_hl(gb_cpu_t *cpu)     { return cpu->registers.HL.value++; }
static uint16_t gb_cpu_getd_reg_hl(gb_cpu_t *cpu)     { return cpu->registers.HL.value--; }

static bool gb_cpu_get_reg_ime(gb_cpu_t *cpu)
{
    return cpu->registers.ime;
}

static void gb_cpu_set_reg_ime(gb_cpu_t *cpu, bool value)
{
    cpu->registers.ime = value;
}


/* @formatter:on */

/*
 * get the current program counter
 */
uint16_t gb_cpu_get_pc(gb_cpu_t *cpu)
{
    return cpu->registers.PC.value;
}

static void gb_cpu_set_pc(gb_cpu_t *cpu, uint16_t pc)
{
    cpu->registers.PC.value = pc;
}

uint16_t gb_cpu_get_sp(gb_cpu_t *cpu)
{
    return cpu->registers.SP.value;
}

static void gb_cpu_set_sp(gb_cpu_t *cpu, uint16_t addr)
{
    cpu->registers.SP.value = addr;
}

/* stack operations */
static void gb_cpu_stack_push8(gb_cpu_t *cpu, uint8_t value)
{
    gb_cpu_set_addr(cpu, cpu->registers.SP.value--, value);
}

static uint8_t gb_cpu_stack_pop8(gb_cpu_t *cpu)
{
    return gb_cpu_get_addr(cpu, ++cpu->registers.SP.value);
}

static void gb_cpu_stack_push16(gb_cpu_t *cpu, uint16_t value)
{
    /* because the stack is decrementing, the higher order byte goes first */
    gb_cpu_stack_push8(cpu, (value >> 8u));
    gb_cpu_stack_push8(cpu, value & 0x00FFu);
}

static uint16_t gb_cpu_stack_pop16(gb_cpu_t *cpu)
{
    uint16_t low = gb_cpu_stack_pop8(cpu) & 0x00FFu;
    uint16_t high = (gb_cpu_stack_pop8(cpu) << 8u);
    return high | low;
}

static void gb_cpu_stack_push_pc(gb_cpu_t *cpu)
{
    gb_cpu_stack_push16(cpu, gb_cpu_get_pc(cpu));
}

static void gb_cpu_stack_pop_pc(gb_cpu_t *cpu)
{
    gb_cpu_set_pc(cpu, gb_cpu_stack_pop16(cpu));
}

/*
 * get the current value of the program counter, and advance it by one instruction
 */
static uint16_t gb_cpu_get_and_inc_pc(gb_cpu_t *cpu)
{
    return cpu->registers.PC.value++;
}

/*
 * decode one argument from the instruction stream as a uint8_t
 */
static uint8_t gb_cpu_args_take_uint8(gb_cpu_t *cpu)
{
    return gb_cpu_get_addr(cpu, gb_cpu_get_and_inc_pc(cpu));
}

static int8_t gb_cpu_args_take_int8(gb_cpu_t *cpu)
{
    return gb_cpu_get_addr(cpu, gb_cpu_get_and_inc_pc(cpu));
}

/*
 * decode two arguments from the instruction stream as a uint16_t
 */
static uint16_t gb_cpu_args_take_uint16(gb_cpu_t *cpu)
{
    uint16_t low = gb_cpu_args_take_uint8(cpu) & 0xFFu;
    uint16_t high = (gb_cpu_args_take_uint8(cpu) & 0xFFu) << 8u;
    return (uint16_t) (high | low);
}

static uint8_t gb_cpu_args_peek(gb_cpu_t *cpu, uint8_t skip)
{
    return gb_cpu_get_addr(cpu, gb_cpu_get_pc(cpu) + skip);
}

static bool gb_cpu_aborted(gb_cpu_t *cpu)
{
    return cpu->err != NULL;
}

static void gb_cpu_abort_not_implemented(gb_cpu_t *cpu, gb_cpu_op_t op)
{
    const char *fmt = "instruction not implemented: 0x%04X";
    char buffer[GB_ERROR_BUFFER_SIZE] = {0};

    snprintf(buffer, GB_ERROR_BUFFER_SIZE, fmt, (uint16_t) (op.code));

    char *msg = calloc(strlen(buffer) + 1, 1);
    strcpy(msg, buffer);

    gb_cpu_abort(cpu, msg);
}

/*
 * add a 16bit value to dst, setting appropriate carry flags on cpu
 * note: 16 bit adds do not modify the ZF flag
 */
static uint16_t gb_cpu_op_add16(gb_cpu_t *cpu, uint16_t rand, uint16_t inc)
{
    uint32_t result = rand + inc;

    /* check for overflow */
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_CY, result > 0xFFFFu);

    {
        uint8_t op = rand >> 8u, arg = inc >> 8u;
        gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_H, (((op & 0xFu) + (arg & 0xFu)) & 0x10u) == 0x10);
    }
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_N);

    return result & 0xFFFFu;
}

static uint8_t gb_cpu_op_add8(gb_cpu_t *cpu, uint8_t rand, uint8_t inc)
{
    uint16_t result = rand + inc;

    /* determine flags to set */
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_ZF, (result & 0xFFu) == 0x00);
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_CY, result > 0xFFu);

    /*
     * check for half carry
     * https://stackoverflow.com/questions/8868396/game-boy-what-constitutes-a-half-carry/8874607#8874607
     * do a 4 bit add, and then theck the 5th bit for overflow
     */
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_H, (((rand & 0xFu) + (inc & 0xFu)) & 0x10u) == 0x10);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_N);
    return result & 0xFFu;
}

static uint8_t gb_cpu_op_sub8(gb_cpu_t *cpu, uint8_t rand, uint8_t dec)
{
    uint16_t result = rand - dec;
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_ZF, (result & 0xFFu) == 0x00);
    gb_cpu_flag_set(cpu, GB_CPU_FLAG_N);
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_H, (((rand & 0xFu) - (dec & 0xFu)) & 0x10u) == 0x10);
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_CY, result > rand);

    return result & 0xFFu;
}

static uint16_t gb_cpu_op_sub16(gb_cpu_t *cpu, uint16_t rand, uint16_t dec)
{
    /*
     * note: 16 bit subtraction does not impact any flags
     * it (seems like) it's only used for decrementing the 16 bit registers
     */
    uint32_t result = rand - dec;
    return result & 0xFFFFu;
}

static uint8_t gb_cpu_op_sbc8(gb_cpu_t *cpu, uint8_t rand, uint8_t dec)
{
    return gb_cpu_op_sub8(cpu, rand, dec - (gb_cpu_flag_isset(cpu, GB_CPU_FLAG_CY) & 0x1u));
}

static void gb_cpu_op_sbc_a_a(gb_cpu_t *cpu)
{

    gb_cpu_set_reg_a(cpu, gb_cpu_op_sbc8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_get_reg_a(cpu)));
}

/* HW instructions */

/*
 * do nothing for a cycle
 */
static void gb_cpu_op_noop(gb_cpu_t *_)
{};

/* load operations */
static void gb_cpu_op_ld_bc_d16(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_bc(cpu, gb_cpu_args_take_uint16(cpu));
}

static void gb_cpu_op_ld_hl_a(gb_cpu_t *cpu)
{
    gb_cpu_set_addr(cpu, gb_cpu_get_reg_hl(cpu), gb_cpu_get_reg_a(cpu));
}

static void gb_cpu_op_ld_hl_b(gb_cpu_t *cpu)
{
    gb_cpu_set_addr(cpu, gb_cpu_get_reg_hl(cpu), gb_cpu_get_reg_b(cpu));
}

static void gb_cpu_op_ld_hl_c(gb_cpu_t *cpu)
{
    gb_cpu_set_addr(cpu, gb_cpu_get_reg_hl(cpu), gb_cpu_get_reg_c(cpu));
}

static void gb_cpu_op_ld_hl_d(gb_cpu_t *cpu)
{
    gb_cpu_set_addr(cpu, gb_cpu_get_reg_hl(cpu), gb_cpu_get_reg_d(cpu));
}

static void gb_cpu_op_ld_hl_e(gb_cpu_t *cpu)
{
    gb_cpu_set_addr(cpu, gb_cpu_get_reg_hl(cpu), gb_cpu_get_reg_e(cpu));
}

static void gb_cpu_op_ld_hl_d16(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_hl(cpu, gb_cpu_args_take_uint16(cpu));
}

static void gb_cpu_op_ld_de_d16(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_de(cpu, gb_cpu_args_take_uint16(cpu));
}

static void gb_cpu_op_ld_de_a(gb_cpu_t *cpu)
{
    gb_cpu_set_addr(cpu, gb_cpu_get_reg_de(cpu), gb_cpu_get_reg_a(cpu));
}

static void gb_cpu_op_ld_bc_a(gb_cpu_t *cpu)
{
    gb_cpu_set_addr(cpu, gb_cpu_get_reg_bc(cpu), gb_cpu_get_reg_a(cpu));
}

static void gb_cpu_op_ld_a_a(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_get_reg_a(cpu));
}

static void gb_cpu_op_ld_b_a(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_b(cpu, gb_cpu_get_reg_a(cpu));
}

static void gb_cpu_op_ld_b_hl(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_b(cpu, gb_cpu_get_addr(cpu, gb_cpu_get_reg_hl(cpu)));
}

static void gb_cpu_op_ld_a_b(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_get_reg_b(cpu));
}

static void gb_cpu_op_ld_a_c(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_get_reg_c(cpu));
}

static void gb_cpu_op_ld_a_d(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_get_reg_d(cpu));
}

static void gb_cpu_op_ld_a_e(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_get_reg_e(cpu));
}

static void gb_cpu_op_ld_a_h(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_get_reg_h(cpu));
}

static void gb_cpu_op_ld_a_l(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_get_reg_l(cpu));
}

static void gb_cpu_op_ld_a_de(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_get_addr(cpu, gb_cpu_get_reg_de(cpu)));
}

static void gb_cpu_op_ld_a_hl(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_get_addr(cpu, gb_cpu_get_reg_hl(cpu)));
}

static void gb_cpu_op_ld_l_a(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_l(cpu, gb_cpu_get_reg_a(cpu));
}

static void gb_cpu_op_ld_l_b(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_l(cpu, gb_cpu_get_reg_b(cpu));
}

static void gb_cpu_op_ld_l_c(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_l(cpu, gb_cpu_get_reg_c(cpu));
}

static void gb_cpu_op_ld_l_d(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_l(cpu, gb_cpu_get_reg_d(cpu));
}

static void gb_cpu_op_ld_l_e(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_l(cpu, gb_cpu_get_reg_e(cpu));
}

static void gb_cpu_op_ld_l_l(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_l(cpu, gb_cpu_get_reg_l(cpu));
}

static void gb_cpu_op_ld_l_h(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_l(cpu, gb_cpu_get_reg_h(cpu));
}

static void gb_cpu_op_ld_l_hl(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_l(cpu, gb_cpu_get_addr(cpu, gb_cpu_get_reg_hl(cpu)));
}

static void gb_cpu_op_ld_h_a(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_h(cpu, gb_cpu_get_reg_a(cpu));
}

static void gb_cpu_op_ld_h_hl(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_h(cpu, gb_cpu_get_addr(cpu, gb_cpu_get_reg_hl(cpu)));
}

static void gb_cpu_op_ld_a_d8(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_args_take_uint8(cpu));
}

static void gb_cpu_op_ld_a_a8(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_get_addr(cpu, 0xFF00u | gb_cpu_args_take_uint8(cpu)));
}

static void gb_cpu_op_ld_a_a16(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_get_addr(cpu, gb_cpu_args_take_uint16(cpu)));
}

static void gb_cpu_op_ld_b_d8(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_b(cpu, gb_cpu_args_take_uint8(cpu));
}

static void gb_cpu_op_ld_c_d8(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_c(cpu, gb_cpu_args_take_uint8(cpu));
}

static void gb_cpu_op_ld_c_hl(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_c(cpu, gb_cpu_get_addr(cpu, gb_cpu_get_reg_hl(cpu)));
}

static void gb_cpu_op_ld_c_a(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_c(cpu, gb_cpu_get_reg_a(cpu));
}

static void gb_cpu_op_ld_d_d8(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_d(cpu, gb_cpu_args_take_uint8(cpu));
}

static void gb_cpu_op_ld_d_hl(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_d(cpu, gb_cpu_get_addr(cpu, gb_cpu_get_reg_hl(cpu)));
}

static void gb_cpu_op_ld_d_a(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_d(cpu, gb_cpu_get_reg_a(cpu));
}

static void gb_cpu_op_ld_e_a(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_e(cpu, gb_cpu_get_reg_a(cpu));
}

static void gb_cpu_op_ld_e_l(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_e(cpu, gb_cpu_get_reg_l(cpu));
}

static void gb_cpu_op_ld_e_hl(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_e(cpu, gb_cpu_get_addr(cpu, gb_cpu_get_reg_hl(cpu)));
}

static void gb_cpu_op_ld_h_d8(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_h(cpu, gb_cpu_args_take_uint8(cpu));
}

static void gb_cpu_op_ld_h_b(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_h(cpu, gb_cpu_get_reg_b(cpu));
}

static void gb_cpu_op_ld_h_c(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_h(cpu, gb_cpu_get_reg_c(cpu));
}

static void gb_cpu_op_ld_h_d(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_h(cpu, gb_cpu_get_reg_d(cpu));
}

static void gb_cpu_op_ld_h_e(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_h(cpu, gb_cpu_get_reg_e(cpu));
}


static void gb_cpu_op_ld_l_d8(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_args_take_uint8(cpu));
}

static void gb_cpu_op_ld_a16_sp(gb_cpu_t *cpu)
{
    uint16_t addr = gb_cpu_args_take_uint16(cpu);
    gb_cpu_set_addr(cpu, addr, (cpu->registers.SP.value & 0x00FFu));
    gb_cpu_set_addr(cpu, addr + 1, (cpu->registers.SP.value & 0xFF00u));
}

static void gb_cpu_op_ld_sp_d16(gb_cpu_t *cpu)
{
    gb_cpu_set_sp(cpu, gb_cpu_args_take_uint16(cpu));
}

static void gb_cpu_op_ld_sp_hl(gb_cpu_t *cpu)
{
    gb_cpu_set_sp(cpu, gb_cpu_get_reg_hl(cpu));
}

static void gb_cpu_op_ld_a_bc(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_get_addr(cpu, gb_cpu_get_reg_bc(cpu)));
}

static void gb_cpu_op_ld_hl_inc_a(gb_cpu_t *cpu)
{
    gb_cpu_set_addr(cpu, gb_cpu_geti_reg_hl(cpu), gb_cpu_get_reg_a(cpu));
}

static void gb_cpu_op_ld_hl_d8(gb_cpu_t *cpu)
{
    gb_cpu_set_addr(cpu, gb_cpu_get_reg_hl(cpu), gb_cpu_args_take_uint8(cpu));
}

static void gb_cpu_op_ld_a_hl_inc(gb_cpu_t *cpu)
{
    /*
     * for some reason, this this instruction doesn't seem to set the Z or CY flags
     * so instead of using gb_cpu_op_add8, just increment directly
     */
    gb_cpu_set_reg_a(cpu, gb_cpu_get_addr(cpu, gb_cpu_geti_reg_hl(cpu)));
}

static void gb_cpu_op_ld_hl_dec_a(gb_cpu_t *cpu)
{
    /*
     * for some reason, this this instruction doesn't seem to set the Z or CY flags
     * so instead of using gb_cpu_op_dec8, just decrement directly
     */
    gb_cpu_set_reg_a(cpu, gb_cpu_get_addr(cpu, gb_cpu_getd_reg_hl(cpu)));
}

static void gb_cpu_op_ld_a8_a(gb_cpu_t *cpu)
{
    gb_cpu_set_addr(cpu, 0xFF00u | gb_cpu_args_take_uint8(cpu), gb_cpu_get_reg_a(cpu));
}

static void gb_cpu_op_ld_a16_a(gb_cpu_t *cpu)
{
    gb_cpu_set_addr(cpu, gb_cpu_args_take_uint16(cpu), gb_cpu_get_reg_a(cpu));
}

/*
 * increment operations
 * Notes:
 * - incrementing the 16-bit registers doesnt't impact any flags, so they shouldn't use gb_cpu_op_add16
 * - 8-bit increments don't modify the CY flag, so they should use gb_cpu_op_inc8 instead of gb_cpu_op_add8
 */

static void gb_cpu_op_inc_sp(gb_cpu_t *cpu)
{
    gb_cpu_set_sp(cpu, gb_cpu_get_sp(cpu) + 1);
}

static void gb_cpu_op_inc_bc(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_bc(cpu, gb_cpu_get_reg_bc(cpu) + 1);
};

static void gb_cpu_op_inc_de(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_de(cpu, gb_cpu_get_reg_de(cpu) + 1);
}

static void gb_cpu_op_inc_hl(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_hl(cpu, gb_cpu_get_reg_hl(cpu) + 1);
}

static uint8_t gb_cpu_op_inc8(gb_cpu_t *cpu, uint8_t rand)
{
    uint16_t result = rand + 1;

    /*
     * determine flags to set
     * note inc8 doesn't check for carry or set the CY flag
     */
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_ZF, (result & 0xFFu) == 0x00);
    /*
     * check for half carry
     * https://stackoverflow.com/questions/8868396/game-boy-what-constitutes-a-half-carry/8874607#8874607
     * do a 4 bit add, and then check the 5th bit for overflow
     */
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_H, (((rand & 0xFu) + 1) & 0x10u) == 0x10);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_N);
    return result & 0xFFu;
}

static void gb_cpu_op_inc_a(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_inc8(cpu, gb_cpu_get_reg_a(cpu)));
}

static void gb_cpu_op_inc_b(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_b(cpu, gb_cpu_op_inc8(cpu, gb_cpu_get_reg_b(cpu)));
}

static void gb_cpu_op_inc_c(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_c(cpu, gb_cpu_op_inc8(cpu, gb_cpu_get_reg_c(cpu)));
}

static void gb_cpu_op_inc_d(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_d(cpu, gb_cpu_op_inc8(cpu, gb_cpu_get_reg_d(cpu)));
}

static void gb_cpu_op_inc_e(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_e(cpu, gb_cpu_op_inc8(cpu, gb_cpu_get_reg_e(cpu)));
}

static void gb_cpu_op_inc_h(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_h(cpu, gb_cpu_op_inc8(cpu, gb_cpu_get_reg_h(cpu)));
}

static void gb_cpu_op_inc_l(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_l(cpu, gb_cpu_op_inc8(cpu, gb_cpu_get_reg_l(cpu)));
}

static void gb_cpu_op_dec_bc(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_bc(cpu, gb_cpu_op_sub16(cpu, gb_cpu_get_reg_bc(cpu), 1));
}

static void gb_cpu_op_dec_de(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_de(cpu, gb_cpu_op_sub16(cpu, gb_cpu_get_reg_de(cpu), 1));
}

/*
 * Decrement Operations
 * note: unlike 8-bit subtractions, 8-bit decrements don't modify the CY flag
 */
static uint8_t gb_cpu_op_dec8(gb_cpu_t *cpu, uint8_t rand)
{
    uint16_t result = rand - 1u;
    gb_cpu_flag_set(cpu, GB_CPU_FLAG_N);
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_ZF, (result & 0xFFu) == 0x00);
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_H, (((rand & 0xFu) - 1u) & 0x10u) == 0x10);
    return result & 0xFFu;
}

static void gb_cpu_op_dec_hl(gb_cpu_t *cpu)
{
    uint16_t addr = gb_cpu_get_reg_hl(cpu);
    gb_cpu_set_addr(cpu, addr, gb_cpu_op_dec8(cpu, gb_cpu_get_addr(cpu, addr)));
}

static void gb_cpu_op_dec_a(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_dec8(cpu, gb_cpu_get_reg_a(cpu)));
}

static void gb_cpu_op_dec_b(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_b(cpu, gb_cpu_op_dec8(cpu, gb_cpu_get_reg_b(cpu)));
}

static void gb_cpu_op_dec_c(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_c(cpu, gb_cpu_op_dec8(cpu, gb_cpu_get_reg_c(cpu)));
}

static void gb_cpu_op_dec_d(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_d(cpu, gb_cpu_op_dec8(cpu, gb_cpu_get_reg_d(cpu)));
}

static void gb_cpu_op_dec_e(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_e(cpu, gb_cpu_op_dec8(cpu, gb_cpu_get_reg_e(cpu)));
}

static void gb_cpu_op_dec_h(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_h(cpu, gb_cpu_op_dec8(cpu, gb_cpu_get_reg_h(cpu)));
}

static void gb_cpu_op_dec_l(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_l(cpu, gb_cpu_op_dec8(cpu, gb_cpu_get_reg_l(cpu)));
}

/*
 * Arithmetic Operations
 */

static void gb_cpu_op_add_hl_bc(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_hl(cpu, gb_cpu_op_add16(cpu, gb_cpu_get_reg_hl(cpu), gb_cpu_get_reg_bc(cpu)));
}

static void gb_cpu_op_add_hl_de(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_hl(cpu, gb_cpu_op_add16(cpu, gb_cpu_get_reg_hl(cpu), gb_cpu_get_reg_de(cpu)));
}

static void gb_cpu_op_add_hl_hl(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_hl(cpu, gb_cpu_op_add16(cpu, gb_cpu_get_reg_hl(cpu), gb_cpu_get_reg_hl(cpu)));
}

static void gb_cpu_op_add_a_d8(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_add8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_args_take_uint8(cpu)));
}

static void gb_cpu_op_add_a_b(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_add8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_get_reg_b(cpu)));
}

static void gb_cpu_op_add_a_c(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_add8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_get_reg_c(cpu)));
}

static void gb_cpu_op_add_a_l(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_add8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_get_reg_l(cpu)));
}

static void gb_cpu_op_add_a_hl(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_add8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_get_addr(cpu, gb_cpu_get_reg_hl(cpu))));
}

static void gb_cpu_op_adc_a_d8(gb_cpu_t *cpu)
{
    uint8_t rand = gb_cpu_get_reg_a(cpu);
    uint8_t arg = gb_cpu_args_take_uint8(cpu);
    uint8_t cy = gb_cpu_flag_isset(cpu, GB_CPU_FLAG_CY) & 1u;
    uint8_t res = gb_cpu_op_add8(cpu, rand, arg + cy);
    gb_cpu_set_reg_a(cpu, res);
}

static void gb_cpu_op_sub_d8(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_sub8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_args_take_uint8(cpu)));
}

static void gb_cpu_op_sub_b(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_sub8(cpu, gb_cpu_get_reg_b(cpu), gb_cpu_args_take_uint8(cpu)));
}

static void gb_cpu_op_sub_c(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_sub8(cpu, gb_cpu_get_reg_c(cpu), gb_cpu_args_take_uint8(cpu)));
}

static void gb_cpu_op_sub_d(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_sub8(cpu, gb_cpu_get_reg_d(cpu), gb_cpu_args_take_uint8(cpu)));
}

static void gb_cpu_op_sub_e(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_sub8(cpu, gb_cpu_get_reg_e(cpu), gb_cpu_args_take_uint8(cpu)));
}

/*
 * Logical Operations
 */
static uint8_t gb_cpu_op_and8(gb_cpu_t *cpu, uint8_t rand, uint8_t arg)
{
    rand &= arg;
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_ZF, rand == 0x00);
    gb_cpu_flag_set(cpu, GB_CPU_FLAG_H);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_N);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_CY);
    return rand;
}

static uint8_t gb_cpu_op_or8(gb_cpu_t *cpu, uint8_t rand, uint8_t arg)
{
    rand |= arg;
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_ZF, rand == 0x00);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_N);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_H);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_CY);
    return rand;
}

static uint8_t gb_cpu_op_xor8(gb_cpu_t *cpu, uint8_t rand, uint8_t arg)
{
    rand ^= arg;
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_ZF, rand == 0x00);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_N);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_H);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_CY);
    return rand;
}

static void gb_cpu_op_and_d8(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_and8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_args_take_uint8(cpu)));
}

static void gb_cpu_op_or_hl(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_or8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_get_addr(cpu, gb_cpu_get_reg_hl(cpu))));
}

static void gb_cpu_op_or_a(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_or8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_get_reg_a(cpu)));
}

static void gb_cpu_op_or_c(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_or8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_get_reg_c(cpu)));
}

static void gb_cpu_op_xor_d8(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_xor8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_args_take_uint8(cpu)));
}

static void gb_cpu_op_xor_a(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_xor8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_get_reg_a(cpu)));
}

static void gb_cpu_op_xor_hl(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_xor8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_get_addr(cpu, gb_cpu_get_reg_hl(cpu))));
}

static void gb_cpu_op_xor_c(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_xor8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_get_reg_c(cpu)));
}

static void gb_cpu_op_xor_l(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_xor8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_get_reg_l(cpu)));
}

/*
 * Rotation Operations
 */
static void gb_cpu_op_rotl_a(gb_cpu_t *cpu)
{
    uint8_t value = gb_cpu_get_reg_a(cpu), high = 0;

    /* get the high bit so it can be stored in CY and pushed into the lowest bit */
    high = (uint8_t) (value >> 7u) & 0x1u;

    /* rotate one to the left, flip the 0th bit if necessary */
    value = (uint8_t) (value << 1u) | high;

    /* make sure that the CY bit is set, only if the high bit was a 1 */
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_CY, high);

    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_ZF);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_N);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_H);

    /* store the final rotation value */
    gb_cpu_set_reg_a(cpu, value);
}

static void gb_cpu_op_rl_a(gb_cpu_t *cpu)
{
    /* @formatter:off */
    uint8_t value = gb_cpu_get_reg_a(cpu),
             high = (uint8_t) (value >> 7u) & 0x1u,                /* get the high bit so it can be stored in CY */
             low  = gb_cpu_flag_isset(cpu, GB_CPU_FLAG_CY) & 0x1u; /* get the current value of the CY flag to store in the low bit of the result */
    /* @formatter:on */

    /* rotate one to the left, flip the 0th bit if necessary store in A */
    gb_cpu_set_reg_a(cpu, (uint8_t) (value << 1u) | low);

    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_CY, high);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_ZF);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_N);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_H);
}

static void gb_cpu_op_rrc_a(gb_cpu_t *cpu)
{
    /* @formatter:off */
    uint8_t value = gb_cpu_get_reg_a(cpu),
             low  = (uint8_t) (value & 0x1u); /* get the low bit so it can be stored in CY */
    /* @formatter:on */

    /* rotate one to the right, flip the 7th bit if necessary, store in A */
    uint8_t result = ((uint8_t) (low << 7u) | (uint8_t) (value >> 1u));
    gb_cpu_set_reg_a(cpu, result);

    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_CY, low);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_ZF);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_H);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_N);
}

static uint8_t gb_cpu_op_rr8(gb_cpu_t *cpu, uint8_t rand)
{
    bool cy = (rand & 1u) == 1u; /* set carry if the 0th bit, which is getting rotated out, is set */
    rand >>= 1u;
    rand = gb_bit_set_cond(rand, 7, gb_cpu_flag_isset(cpu, GB_CPU_FLAG_CY));
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_CY, cy);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_ZF); /* note: surprisingly, RR clears the ZF flag */
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_N);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_H);
    return rand;
}

static void gb_cpu_op_rr_a(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_rr8(cpu, gb_cpu_get_reg_a(cpu)));
}

static void gb_cpu_op_rr_c(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_c(cpu, gb_cpu_op_rr8(cpu, gb_cpu_get_reg_c(cpu)));
}

static void gb_cpu_op_rr_d(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_d(cpu, gb_cpu_op_rr8(cpu, gb_cpu_get_reg_d(cpu)));
}

static void gb_cpu_op_rr_e(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_e(cpu, gb_cpu_op_rr8(cpu, gb_cpu_get_reg_e(cpu)));
}

/*
 * Shift Operations
 */
static void gb_cpu_op_srl_b(gb_cpu_t *cpu)
{
    uint8_t value = gb_cpu_get_reg_b(cpu);
    bool cy = (value & 1u) == 1u;

    value >>= 1u;
    assert((value >> 7u) == 0);

    gb_cpu_set_reg_b(cpu, value);
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_ZF, value == 0);
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_CY, cy);

    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_N);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_H);
}

/*
 * Swap Operations
 */
static uint8_t gb_cpu_op_swap8(gb_cpu_t *cpu, uint8_t rand)
{
    uint8_t upper = (rand << 4u);
    uint8_t lower = (rand >> 4u);

    uint8_t result = upper | lower;
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_ZF, result == 0);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_N);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_H);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_CY);

    return result;
}

static void gb_cpu_op_swap_a(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_swap8(cpu, gb_cpu_get_reg_a(cpu)));
}

/*
 * Stack Operations
 */

static void gb_cpu_op_push_af(gb_cpu_t *cpu)
{
    gb_cpu_stack_push16(cpu, gb_cpu_get_reg_af(cpu));
}

static void gb_cpu_op_pop_af(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_af(cpu, gb_cpu_stack_pop16(cpu));
}

static void gb_cpu_op_push_de(gb_cpu_t *cpu)
{
    gb_cpu_stack_push16(cpu, gb_cpu_get_reg_de(cpu));
}

static void gb_cpu_op_pop_de(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_de(cpu, gb_cpu_stack_pop16(cpu));
}

static void gb_cpu_op_push_hl(gb_cpu_t *cpu)
{
    gb_cpu_stack_push16(cpu, gb_cpu_get_reg_hl(cpu));
}

static void gb_cpu_op_pop_hl(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_hl(cpu, gb_cpu_stack_pop16(cpu));
}

static void gb_cpu_op_push_bc(gb_cpu_t *cpu)
{
    gb_cpu_stack_push16(cpu, gb_cpu_get_reg_bc(cpu));
}

static void gb_cpu_op_pop_bc(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_bc(cpu, gb_cpu_stack_pop16(cpu));
}

/*
 * Jump Operations
 */

static void gb_cpu_op_jp_nz_a16(gb_cpu_t *cpu)
{
    uint16_t addr = gb_cpu_args_take_uint16(cpu);
    if(!gb_cpu_flag_isset(cpu, GB_CPU_FLAG_ZF))
    {
        gb_cpu_set_pc(cpu, addr);
    }
}

static void gb_cpu_op_jr_s8(gb_cpu_t *cpu)
{
    /*
     * getting the argument needs to happen before the gb_cpu_get_pc() call,
     * so that pc is past the argument when calculating the absolute address from the relative jump
     */
    int8_t relative = gb_cpu_args_take_int8(cpu);
    gb_cpu_set_pc(cpu, gb_cpu_get_pc(cpu) + relative);
}

static void gb_cpu_op_jr_z_s8(gb_cpu_t *cpu)
{
    int8_t relative = gb_cpu_args_take_int8(cpu);
    if(gb_cpu_flag_isset(cpu, GB_CPU_FLAG_ZF))
    {
        gb_cpu_set_pc(cpu, gb_cpu_get_pc(cpu) + relative);
    }
}

static void gb_cpu_op_jr_nz_s8(gb_cpu_t *cpu)
{
    int8_t relative = gb_cpu_args_take_int8(cpu);
    if(!gb_cpu_flag_isset(cpu, GB_CPU_FLAG_ZF))
    {
        gb_cpu_set_pc(cpu, gb_cpu_get_pc(cpu) + relative);
    }
}

static void gb_cpu_op_jr_nc_s8(gb_cpu_t *cpu)
{
    int8_t relative = gb_cpu_args_take_int8(cpu);
    if(!gb_cpu_flag_isset(cpu, GB_CPU_FLAG_CY))
    {
        gb_cpu_set_pc(cpu, gb_cpu_get_pc(cpu) + relative);
    }
}

static void gb_cpu_op_jr_c_s8(gb_cpu_t *cpu)
{
    int8_t relative = gb_cpu_args_take_int8(cpu);
    if(gb_cpu_flag_isset(cpu, GB_CPU_FLAG_CY))
    {
        gb_cpu_set_pc(cpu, gb_cpu_get_pc(cpu) + relative);
    }
}

static void gb_cpu_op_jp_a16(gb_cpu_t *cpu)
{
    gb_cpu_set_pc(cpu, gb_cpu_args_take_uint16(cpu));
}

static void gb_cpu_op_jp_hl(gb_cpu_t *cpu)
{
    gb_cpu_set_pc(cpu, gb_cpu_get_reg_hl(cpu));
}

/* comparison operations */

static void gb_cpu_op_cp_a(gb_cpu_t *cpu)
{
    uint8_t value = gb_cpu_get_reg_a(cpu);
    gb_cpu_op_sub8(cpu, value, value);
}

static void gb_cpu_op_cp_b(gb_cpu_t *cpu)
{
    gb_cpu_op_sub8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_get_reg_b(cpu));
}

static void gb_cpu_op_cp_c(gb_cpu_t *cpu)
{
    gb_cpu_op_sub8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_get_reg_c(cpu));
}

static void gb_cpu_op_cp_d(gb_cpu_t *cpu)
{
    gb_cpu_op_sub8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_get_reg_d(cpu));
}

static void gb_cpu_op_cp_e(gb_cpu_t *cpu)
{
    gb_cpu_op_sub8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_get_reg_e(cpu));
}

static void gb_cpu_op_cp_hl(gb_cpu_t *cpu)
{
    gb_cpu_op_sub8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_get_addr(cpu, gb_cpu_get_reg_hl(cpu)));
}

static void gb_cpu_op_cp_d8(gb_cpu_t *cpu)
{
    gb_cpu_op_sub8(cpu, gb_cpu_get_reg_a(cpu), gb_cpu_args_take_uint8(cpu));
}

/* flag operations */

static void gb_cpu_op_flag_ccy(gb_cpu_t *cpu)
{
    gb_cpu_flag_flip(cpu, GB_CPU_FLAG_CY);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_N);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_H);
}

static void gb_cpu_call(gb_cpu_t *cpu, uint16_t location)
{
    gb_cpu_stack_push_pc(cpu);
    gb_cpu_set_pc(cpu, location);
}

static void gb_cpu_ret(gb_cpu_t *cpu)
{
    gb_cpu_stack_pop_pc(cpu);
}

/* RST instructions */

static void gb_cpu_op_rst_7(gb_cpu_t *cpu)
{
    /* set sp to address 0x0038 */
    gb_cpu_call(cpu, 0x038u);
}

/*
 * Call Instructions
 */

static void gb_cpu_op_call_a16(gb_cpu_t *cpu)
{
    gb_cpu_call(cpu, gb_cpu_args_take_uint16(cpu));
}

static void gb_cpu_op_call_nz_a16(gb_cpu_t *cpu)
{
    uint16_t location = gb_cpu_args_take_uint16(cpu);
    if(!gb_cpu_flag_isset(cpu, GB_CPU_FLAG_ZF))
    {
        gb_cpu_call(cpu, location);
    }
}

/* return instructions */
static void gb_cpu_op_ret(gb_cpu_t *cpu)
{
    gb_cpu_ret(cpu);
}

static void gb_cpu_op_ret_c(gb_cpu_t *cpu)
{
    if(gb_cpu_flag_isset(cpu, GB_CPU_FLAG_CY))
    {
        gb_cpu_ret(cpu);
    }
}

static void gb_cpu_op_ret_nc(gb_cpu_t *cpu)
{
    if(!gb_cpu_flag_isset(cpu, GB_CPU_FLAG_CY))
    {
        gb_cpu_ret(cpu);
    }
}

static void gb_cpu_op_ret_z(gb_cpu_t *cpu)
{
    if(gb_cpu_flag_isset(cpu, GB_CPU_FLAG_ZF))
    {
        gb_cpu_ret(cpu);
    }
}

static void gb_cpu_op_ret_nz(gb_cpu_t *cpu)
{
    if(!gb_cpu_flag_isset(cpu, GB_CPU_FLAG_ZF))
    {
        gb_cpu_ret(cpu);
    }
}

/*
 * Complement instructions
 */

static uint8_t gb_cpu_op_cpl8(gb_cpu_t *cpu, uint8_t rand)
{
    gb_cpu_flag_set(cpu, GB_CPU_FLAG_N);
    gb_cpu_flag_set(cpu, GB_CPU_FLAG_H);

    return ~rand;
}

static void gb_cpu_op_cpl_a(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_a(cpu, gb_cpu_op_cpl8(cpu, gb_cpu_get_reg_a(cpu)));
}

/*
 * BCD instructions
 * https://ehaskins.com/2018-01-30%20Z80%20DAA/
 */

uint16_t gb_cpu_daa(uint8_t input, bool sub, bool half, bool carry, bool *set_carry)
{
    uint16_t value = input;

    if(sub)
    {
        if(carry)
        {
            value -= 0x60u;
            *set_carry = true;
        }

        if(half)
        {
            value = (value - 0x6u) & 0xFFu;
        }
    }
    else
    {
        if(carry || value > 0x99u)
        {
            value += 0x60u;
            *set_carry = true;
        }
        if(half || (value & 0x0Fu) > 0x09u)
        {
            value += 0x6u;
        }
    }

    if((value & 0x100u) == 0x100)
    {
        *set_carry = true;
    }

    return value & 0xFFu;
}

static void gb_cpu_op_daa(gb_cpu_t *cpu)
{
    bool sub = gb_cpu_flag_isset(cpu, GB_CPU_FLAG_N),
        h = gb_cpu_flag_isset(cpu, GB_CPU_FLAG_H),
        c = gb_cpu_flag_isset(cpu, GB_CPU_FLAG_CY);

    bool set_carry = false;
    uint16_t value = gb_cpu_daa(gb_cpu_get_reg_a(cpu), sub, h, c, &set_carry);

    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_ZF, value == 0x00u);
    gb_cpu_flag_set_cond(cpu, GB_CPU_FLAG_CY, set_carry);
    gb_cpu_flag_clr(cpu, GB_CPU_FLAG_H);

    gb_cpu_set_reg_a(cpu, value & 0x00FFu);
}


/*
 * misc instructions
 */
static void gb_cpu_op_di(gb_cpu_t *cpu)
{
    gb_cpu_set_reg_ime(cpu, false);
}

static void gb_cpu_op_stop(gb_cpu_t *cpu)
{
    gb_cpu_abort(cpu, "STOPed");
}

static void gb_cpu_op_cb(gb_cpu_t *cpu)
{
    gb_cpu_abort(cpu, "should not execute instruction 0xCB directly");
}

static const gb_cpu_instruction_t *gb_cpu_next_instr(gb_cpu_t *cpu)
{
    uint16_t pc = gb_cpu_get_and_inc_pc(cpu);
    uint8_t code = gb_cpu_get_addr(cpu, pc);

    const gb_cpu_instruction_t *instr = &cpu->instruction_set[code];
    assert(instr->op.code == code);

    if(code == 0xCBu)
    {
        code = gb_cpu_args_take_uint8(cpu);
        instr = &cpu->cb_instruction_set[code];
        assert(instr->op.code == ((0xCBu << 8u) | code));
    }

    return instr;
}

static void gb_cpu_reset(gb_cpu_t *cpu)
{
    /*
     * Initial states, per pandoc:
     *   AF=$01B0
     *   BC=$0013
     *   DE=$00D8
     *   HL=$014D
     *   Stack Pointer=$FFFE
     */
    gb_cpu_set_reg_af(cpu, 0x01B0);
    gb_cpu_set_reg_bc(cpu, 0x0013);
    gb_cpu_set_reg_de(cpu, 0x00D8);
    gb_cpu_set_reg_hl(cpu, 0x014D);
    gb_cpu_set_sp(cpu, 0xFFFE);
    gb_cpu_set_pc(cpu, GB_CPU_START_ADDR);

    /*
     *   [$FF05] = $00   ; TIMA
     */
    gb_cpu_set_addr(cpu, 0xFF05, 0x00);

    /*
     *   [$FF06] = $00   ; TMA
     */
    gb_cpu_set_addr(cpu, 0xFF06, 0x00);

    /*
     *   [$FF07] = $00   ; TAC
     */
    gb_cpu_set_addr(cpu, 0xFF07, 0x00);

    /*
     *   [$FF10] = $80   ; NR10
     */
    gb_cpu_set_addr(cpu, 0xFF10, 0x80);

    /*
     *   [$FF11] = $BF   ; NR11
     */
    gb_cpu_set_addr(cpu, 0xFF11, 0xBF);

    /*
     *   [$FF12] = $F3   ; NR12
     */
    gb_cpu_set_addr(cpu, 0xFF12, 0xF3);

    /*
     *   [$FF14] = $BF   ; NR14
     */
    gb_cpu_set_addr(cpu, 0xFF14, 0xBF);

    /*
     *   [$FF16] = $3F   ; NR21
     */
    gb_cpu_set_addr(cpu, 0xFF16, 0x3F);

    /*
     *   [$FF17] = $00   ; NR22
     */
    gb_cpu_set_addr(cpu, 0xFF17, 0x00);

    /*
     *   [$FF19] = $BF   ; NR24
     */
    gb_cpu_set_addr(cpu, 0xFF19, 0xBF);

    /*
     *   [$FF1A] = $7F   ; NR30
     */
    gb_cpu_set_addr(cpu, 0xFF1A, 0x7F);

    /*
     *   [$FF1B] = $FF   ; NR31
     */
    gb_cpu_set_addr(cpu, 0xFF1B, 0xFF);

    /*
     *   [$FF1C] = $9F   ; NR32
     */
    gb_cpu_set_addr(cpu, 0xFF1C, 0x9F);

    /*
     *   [$FF1E] = $BF   ; NR33
     */
    gb_cpu_set_addr(cpu, 0xFF1E, 0xBF);

    /*
     *   [$FF20] = $FF   ; NR41
     */
    gb_cpu_set_addr(cpu, 0xFF20, 0xFF);

    /*
     *   [$FF21] = $00   ; NR42
     */
    gb_cpu_set_addr(cpu, 0xFF21, 0x00);

    /*
     *   [$FF22] = $00   ; NR43
     */
    gb_cpu_set_addr(cpu, 0xFF22, 0x00);

    /*
     *   [$FF23] = $BF   ; NR44
     */
    gb_cpu_set_addr(cpu, 0xFF23, 0xBF);

    /*
     *   [$FF24] = $77   ; NR50
     */
    gb_cpu_set_addr(cpu, 0xFF24, 0x77);

    /*
     *   [$FF25] = $F3   ; NR51
     */
    gb_cpu_set_addr(cpu, 0xFF25, 0xF3);

    /*
     *   [$FF26] = $F1-GB, $F0-SGB ; NR52
     */
    gb_cpu_set_addr(cpu, 0xFF25, 0xF1);

    /*
     *   [$FF40] = $91   ; LCDC
     */
    gb_cpu_set_addr(cpu, 0xFF40, 0x91);

    /*
     *   [$FF42] = $00   ; SCY
     */
    gb_cpu_set_addr(cpu, 0xFF42, 0x00);

    /*
     *   [$FF43] = $00   ; SCX
     */
    gb_cpu_set_addr(cpu, 0xFF43, 0x00);

    /*
     *   [$FF45] = $00   ; LYC
     */
    gb_cpu_set_addr(cpu, 0xFF45, 0x00);

    /*
     *   [$FF47] = $FC   ; BGP
     */
    gb_cpu_set_addr(cpu, 0xFF47, 0xFC);

    /*
     *   [$FF48] = $FF   ; OBP0
     */
    gb_cpu_set_addr(cpu, 0xFF48, 0xFF);

    /*
     *   [$FF49] = $FF   ; OBP1
     */
    gb_cpu_set_addr(cpu, 0xFF49, 0xFF);

    /*
     *   [$FF4A] = $00   ; WY
     */
    gb_cpu_set_addr(cpu, 0xFF4A, 0x00);

    /*
     *   [$FF4B] = $00   ; WX
     */
    gb_cpu_set_addr(cpu, 0xFF4B, 0x00);

    /*
     *   [$FFFF] = $00   ; IE
     */
    gb_cpu_set_addr(cpu, 0xFFFF, 0x00);
}

static void gb_cpu_log_instr(gb_cpu_t *cpu, const gb_cpu_instruction_t *instr, uint16_t pc)
{
    if(!cpu->log)
    {
        return;
    }

    /* run the next instruction */
    const char *msg = "executing instruction #%lu @ 0x%04X: 0x%04X 0x%02X 0x%02X: %20s; " /* counter, pc, instruction & args */
                      "sp: 0x%04X; a: 0x%02X f: 0x%02X b: 0x%02X c: 0x%02X d: 0x%02X e: 0x%02X l: 0x%02X " /* SP & 8 bit registers */
                      "af: 0x%04X bc: 0x%04X de: 0x%04X hl: 0x%04X " /* 16 bit registers */
                      "z: %x n: %x h: %x c: %x\n"; /* flags */
    uint8_t args[2] = {0, 0};
    switch(instr->width)
    {
        case 1:
            break;
        case 2:
            args[0] = gb_cpu_args_peek(cpu, 0);
            break;
        case 3:
            args[0] = gb_cpu_args_peek(cpu, 0);
            args[1] = gb_cpu_args_peek(cpu, 1);
            break;
        default:
            gb_cpu_abort(cpu, "instruction has invalid width");
            break;
    }

    /* @formatter:off */
    char *buffer = alloca(strlen(msg) * 3); /* nice safe buffer size */
    snprintf(buffer, (strlen(msg) * 3) - 1, msg,
             cpu->counter, pc, instr->op.code, args[0], args[1], instr->disasm,
            gb_cpu_get_sp(cpu),
            gb_cpu_get_reg_a(cpu),
            gb_cpu_get_reg_af(cpu) & 0x00FFu,
            gb_cpu_get_reg_b(cpu),
            gb_cpu_get_reg_c(cpu),
            gb_cpu_get_reg_d(cpu),
            gb_cpu_get_reg_e(cpu),
            gb_cpu_get_reg_l(cpu),
            gb_cpu_get_reg_af(cpu),
            gb_cpu_get_reg_bc(cpu),
            gb_cpu_get_reg_de(cpu),
            gb_cpu_get_reg_hl(cpu),
            gb_cpu_flag_isset(cpu, GB_CPU_FLAG_ZF),
            gb_cpu_flag_isset(cpu, GB_CPU_FLAG_N),
            gb_cpu_flag_isset(cpu, GB_CPU_FLAG_H),
            gb_cpu_flag_isset(cpu, GB_CPU_FLAG_CY));
    /* @formatter:on */

    cpu->log(cpu->log_ctx, buffer);
}


static bool gb_cpu_interrupt_enabled(gb_cpu_t *cpu, gb_cpu_interrupt_t interrupt)
{
    assert(interrupt >= GB_CPU_INTERRUPT_VBLANK);
    assert(interrupt < GB_CPU_INTERRUPT_COUNT);
    return gb_bit_isset(gb_cpu_get_addr(cpu, GB_CPU_INTERRUPT_ENALBE_ADDR), interrupt);
}

static void gb_cpu_handle_interrupt(gb_cpu_t *cpu, gb_cpu_interrupt_t interrupt)
{
    assert(interrupt >= GB_CPU_INTERRUPT_VBLANK);
    assert(interrupt < GB_CPU_INTERRUPT_COUNT);

    /* Interrupts are only serviced if the IME is enabled, and the particular interrupt is enabled */
    if(!gb_cpu_get_reg_ime(cpu))
    {
        return;
    }

    if(!gb_cpu_interrupt_enabled(cpu, interrupt))
    {
        return;
    }

    /*
     * Interrupt is enabled - it can actually be handled
     * - disable the IME, so no new interrupts can fire during the handling of this one
     * - CALL the appropriate interrupt vector address for this interrupt
     */
    gb_cpu_set_reg_ime(cpu, false);

    gb_cpu_call(cpu, GB_CPU_INTERRUPT_VECTORS[interrupt]);
}

void gb_cpu_handle_interrupts(gb_cpu_t *cpu)
{
    uint8_t interrupts = gb_cpu_get_addr(cpu, GB_CPU_INTERRUPT_FLAG_ADDR);

    for(gb_cpu_interrupt_t i = GB_CPU_INTERRUPT_VBLANK; i < GB_CPU_INTERRUPT_COUNT; i++)
    {
        /* interrupt's IF bit is set 1 if an interrupt is requested */
        if(!gb_bit_isset(interrupts, i))
        {
            continue;
        }

        gb_cpu_handle_interrupt(cpu, i);

        /* Now that it's been handled, clear the IR  flag */
        gb_cpu_set_addr(cpu, GB_CPU_INTERRUPT_FLAG_ADDR, gb_bit_clr(interrupts, i));
    }
}

void gb_cpu_step(gb_cpu_t *cpu)
{
    /* assert(!gb_cpu_halted(cpu)); */
    if(gb_cpu_aborted(cpu))
    {
        return;
    }

    if(gb_cpu_get_pc(cpu) == 0x00)
    {
        gb_cpu_reset(cpu);
    }

    /* capture the current PC for debugging */
    uint16_t pc = gb_cpu_get_pc(cpu);

    /* fetch the next instruction */
    const gb_cpu_instruction_t *instr = gb_cpu_next_instr(cpu);

    /* things are still in development, make sure that the instruction has actually been implemented */
    if(!instr->exec)
    {
        gb_cpu_abort_not_implemented(cpu, instr->op);
        return;
    }

    gb_cpu_log_instr(cpu, instr, pc);

    instr->exec(cpu);
    cpu->counter++;

    gb_cpu_handle_interrupts(cpu);

    // fprintf(stderr, "finished instruction 0x%04X %s\n", instr->op.code, instr->disasm);
}

gb_cpu_t *gb_cpu_new(gb_bus_t *bus)
{
    /* create new cpu */
    gb_cpu_t *cpu = calloc(1, sizeof *cpu);
    cpu->bus = bus;

    /* copy in the default instruction set */
    memcpy((gb_cpu_instruction_t *) (cpu->instruction_set), instructions, sizeof(cpu->instruction_set));
    memcpy((gb_cpu_instruction_t *) (cpu->cb_instruction_set), cb_instructions, sizeof(cpu->cb_instruction_set));

    return cpu;
}

const char *gb_cpu_strerr(gb_cpu_t *cpu)
{
    return cpu->err;
}

void gb_cpu_set_log_cb(gb_cpu_t *cpu, gb_log_fn_t cb, void *data)
{
    cpu->log = cb;
    cpu->log_ctx = data;
}

/* @formatter:off */
#define NOT_IMPLEMENTED(opcode) {.op = {.code = (opcode)}, .disasm = "NOT_IMPL", .desc = "NOT IMPLEMENTED"}
const gb_cpu_instruction_t instructions[256] = {
    {
        .op     = {.code = 0x00},
        .disasm = "NOOP",
        .desc   = "Do nothing for one cycle",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_noop
    },
    {
        .op     = {.code = 0x01},
        .disasm = "LD BC,d16",
        .desc   = "load next 16 bytes of data into register BC",
        .width  = 3,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_bc_d16,
    },
    {
        .op     = {.code = 0x02},
        .disasm = "LD BC,A",
        .desc   = "store contents of register A in the memory location pointed to by register BC",
        .width  = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_bc_a,
    },
    {
        .op     = {.code = 0x03},
        .disasm = "INC BC",
        .desc   = "increment contents of register pair BC by one",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_inc_bc,
    },
    {
        .op     = {.code = 0x04},
        .disasm = "INC B",
        .desc   = "increment contents of register B by one.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_inc_b,
    },
    {
        .op     = {.code = 0x05},
        .disasm = "DEC B",
        .desc   = "decrement contents of register B by one.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_dec_b,
    },
    {
        .op     = {.code = 0x06},
        .disasm = "LD B,d8",
        .desc   = "load the 8bit immediate operand d8 into register B",
        .width  = 2,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_b_d8,
    },
    {
        .op     = {.code = 0x07},
        .disasm = "RCLA",
        .desc   = "rotate contents of register A to the left. "
                  "the contents of bit 0 are copied to bit 1, and the previous "
                  "contents of of bit 1 are copied to bit 2."
                  "the contents of bit 7 are copied ",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_rotl_a,
    },
    {
        .op     = {.code = 0x08},
        .disasm = "LD (a16),SP",
        .desc   = "load the lower byte of stack pointer SP at the address specified by "
                  "the immediate 16 bit operand, and store the upper byte of SP at a16+1",
        .width  = 3,
        .cycles = 5,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_a16_sp,
    },
    {
        .op     = {.code = 0x09},
        .disasm = "ADD HL,BC",
        .desc   = "add the contents of register pair BC to the contents of register HL. "
                  "store the result in register HL",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_add_hl_bc,
    },
    {
        .op     = {.code = 0x0A},
        .disasm = "LD A,(BC)",
        .desc   = "load the 8-bit contents of memory specified by register pair BC into register A.",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_a_bc,
    },
    {
        .op     = {.code = 0x0B},
        .disasm = "DEC BC",
        .desc   = "decrement contents of register pair BC by one.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_dec_bc,
    },
    {
        .op     = {.code = 0x0C},
        .disasm = "INC C",
        .desc   = "increment contents of register C by one.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_inc_c,
    },
    {
        .op     = {.code = 0x0D},
        .disasm = "DEC C",
        .desc   = "decrement contents of register C by one.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_dec_c,
    },
    {
        .op     = {.code = 0x0E},
        .disasm = "LD C,a8",
        .desc   = "load the 1 bytes of immediate data into register C",
        .width  = 2,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_c_d8,
    },
    {
        .op     = {.code = 0x0F},
        .disasm = "RRCA",
        .desc   = "rotate contents of register A to the right. "
                  "the contents of bit 7 are copied to bit 6, and the previous "
                  "contents of of bit 6 are copied to bit 5."
                  "the contents of bit 0 are copied in both the CY flag and register A",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_rrc_a,
    },
    {
        .op     = {.code = 0x10},
        .disasm = "STOP",
        .desc   = "execution of a STOP instruction stops both the system clock and oscillator circuit. "
                  "STOP mode is entered, and the LCD controller also stops. However, the status of the internal "
                  "RAM register ports remains unchanged.  STOP mode can be cancelled by a reset signal. "
                  "If the RESET terminal goes low in STOP mode, it becomes that of a normal reset status.",
        .width  = 2,
        .cycles = 3,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_stop,
    },
    {
        .op     = {.code = 0x11},
        .disasm = "LD DE,d16",
        .desc   = "load the 2 bytes of immediate data into register pair DE",
        .width  = 3,
        .cycles = 3,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_de_d16,
    },
    {
        .op     = {.code = 0x12},
        .disasm = "LD (DE),A",
        .desc   = "load the contents of register A in the memory location specified by register DE",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_de_a,
    },
    {
        .op     = {.code = 0x13},
        .disasm = "INC DE",
        .desc   = "increment contents of register pair DE by one.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_inc_de,
    },
    {
        .op     = {.code = 0x14},
        .disasm = "INC D",
        .desc   = "increment contents of register D by one.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_inc_d,
    },
    {
        .op     = {.code = 0x15},
        .disasm = "DEC D",
        .desc   = "decrement contents of register D by one.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_dec_d,
    },
    {
        .op     = {.code = 0x16},
        .disasm = "LD D,d8",
        .desc   = "load the immediate operand d8 into register D.",
        .width  = 2,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_d_d8,
    },
    {
        .op     = {.code = 0x17},
        .disasm = "RLA",
        .desc   = "rotate contents of register A to the left, through the carry flag CY. "
                  "contents of of bit 1 are copied to bit 2. "
                  "the previous contents of the carry flag are copied to bit 0.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_rl_a,
    },
    {
        .op = {.code = 0x18 },
        .disasm = "JR s8",
        .desc   = "Jump s8 steps from the current address in the program counter PC.",
        .width  = 2,
        .cycles = 3,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_jr_s8,
    },
    {
        .op     = {.code = 0x19},
        .disasm = "ADD HL,DE",
        .desc   = "add the contents of register pair DE to the contents of register HL. "
                  "store the result in register HL",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_add_hl_de,
    },
    {
        .op     = {.code = 0x1A},
        .disasm = "LD A,(DE)",
        .desc   = "Load the 8-bit contents of memory specified by register DE into register A",
        .width  = 2,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_a_de,
    },
    {
        .op     = {.code = 0x1B},
        .disasm = "DEC DE",
        .desc   = "decrement contents of register pair DE by one.",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_dec_de,
    },
    {
        .op     = {.code = 0x1C},
        .disasm = "INC E",
        .desc   = "increment contents of register E by one.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_inc_e,
    },
    {
        .op     = {.code = 0x1D},
        .disasm = "DEC E",
        .desc   = "decrement contents of register E by one.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_dec_e,
    },
    NOT_IMPLEMENTED(0x1E),
    {
        .op     = {.code = 0x1F},
        .disasm = "RR A",
        .desc   = "Rotate contents of register A to the right. Store the previous contents of flag CY in bit 7 of register A.",
        .width  = 2,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_rr_a,
    },
    {
        .op = {.code = 0x20 },
        .disasm = "JR NZ,s8",
        .desc   = "if the Z flag is 0, jump s8 steps from the current address stored in "
                  "the program counter.  if not, the instruction following the current JP instruction "
                  "is executed, per normal",
        .width  = 2,
        .cycles = 3,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_jr_nz_s8,
    },
    {
        .op     = {.code = 0x21},
        .disasm = "LD HL,d16",
        .desc   = "load next 16 bytes of data into register HL",
        .width  = 3,
        .cycles = 3,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_hl_d16,
    },
    {
        .op     = {.code = 0x22},
        .disasm = "LD (HL+),A",
        .desc   = "load the contents of register A into the memory specified by register pair HL. "
                  "simultaneously, increment the value of register HL",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_hl_inc_a,
    },
    {
        .op     = {.code = 0x23},
        .disasm = "INC HL",
        .desc   = "increment contents of register pair HL by one.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_inc_hl,
    },
    {
        .op     = {.code = 0x24},
        .disasm = "INC H",
        .desc   = "increment contents of register H by one.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_inc_h,
    },
    {
        .op     = {.code = 0x25},
        .disasm = "DEC H",
        .desc   = "decrement contents of register H by one.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_dec_h,
    },
    {
        .op     = {.code = 0x26},
        .disasm = "LD H,d8",
        .desc   = "load the immediate 8-bit operand d8 into register H. ",
        .width  = 2,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_h_d8,
    },
    {
        .op = {.code = 0x27 },
        .disasm = "DAA",
        .desc   = "Adjust the A register to a binary coded decimal (BCD) number after BCD addition and subtraction operations",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_H | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_daa,
    },
    {
        .op = {.code = 0x28 },
        .disasm = "JR Z,s8",
        .desc   = "if the Z flag is 1, jump s8 steps from the current address stored in "
                  "the program counter.  if not, the instruction following the current JP instruction "
                  "is executed, per normal",
        .width  = 2,
        .cycles = 3,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_jr_z_s8,
    },
    {
        .op     = {.code = 0x29},
        .disasm = "ADD HL,HL",
        .desc   = "add the contents of register pair HL to register pair HL. store the result in register pair HL",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_add_hl_hl,
    },
    {
        .op     = {.code = 0x2A},
        .disasm = "LD A,(HL+)",
        .desc   = "load the contents of memory specified by register pair HL into register A. "
                  "simultaneously, increment the value of register HL",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_a_hl_inc,
    },
    NOT_IMPLEMENTED(0x2B),
    {
        .op     = {.code = 0x2C},
        .disasm = "INC L",
        .desc   = "increment contents of register L by one.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_inc_l,
    },
    {
        .op     = {.code = 0x2D},
        .disasm = "DEC L",
        .desc   = "decrement contents of register L by one.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_dec_l,
    },
    {
        .op     = {.code = 0x2E},
        .disasm = "LD L,d8",
        .desc   = "load the immediate 8-bit operand d8 into register L. ",
        .width  = 2,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_l_d8,
    },
    {
        .op     = {.code = 0x2F},
        .disasm = "CPL A",
        .desc   = "take ones compliment (i.e, flip all bits) of register A.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_N | GB_CPU_FLAG_H,
        .exec   = gb_cpu_op_cpl_a,
    },
    {
        .op = {.code = 0x30 },
        .disasm = "JR NC,s8",
        .desc   = "if the CY flag is 0, jump s8 steps from the current address stored in "
                  "the program counter.  if not, the instruction following the current JR instruction "
                  "is executed, per normal",
        .width  = 2,
        .cycles = 3,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_jr_nc_s8,
    },
    {
        .op     = {.code = 0x31},
        .disasm = "LD SP,d16",
        .desc   = "Load the contents of the immediate 16 bit operand into the stack pointer SP",
        .width  = 3,
        .cycles = 3,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_sp_d16,
    },
    {
        .op     = {.code = 0x32},
        .disasm = "LD (HL-),A",
        .desc   = "Load the contents of register A into the memory address specified by register HL. "
                  "Simultaneously, decrement the contents of register HL.",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_hl_dec_a,
    },
    {
        .op     = {.code = 0x33},
        .disasm = "INC SP",
        .desc   = "increment contents of register SP by one",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_inc_sp,
    },
    NOT_IMPLEMENTED(0x34),
    {
        .op     = {.code = 0x35},
        .disasm = "DEC (HL)",
        .desc   = "Decrement the contents of memory specified by register HL by one.",
        .width  = 1,
        .cycles = 3,
        .flags  =  GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_dec_hl,
    },
    {
        .op     = {.code = 0x36},
        .disasm = "LD (HL),d8",
        .desc   = "Load the immediate  into the memory address specified by register HL. "
                  "Simultaneously, decrement the contents of register HL.",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_hl_d8,
    },
    NOT_IMPLEMENTED(0x37),
    {
        .op = {.code = 0x38 },
        .disasm = "JR C,s8",
        .desc   = "if the CY flag is 1, jump s8 steps from the current address stored in "
                  "the program counter.  if not, the instruction following the current JR instruction "
                  "is executed, per normal",
        .width  = 2,
        .cycles = 3,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_jr_c_s8,
    },
    NOT_IMPLEMENTED(0x39),
    NOT_IMPLEMENTED(0x3A),
    NOT_IMPLEMENTED(0x3B),
    {
        .op     = {.code = 0x3C},
        .disasm = "INC A",
        .desc   = "Increment the contents of register A by one.",
        .width  = 1,
        .cycles = 1,
        .flags  =  GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_inc_a,
    },
    {
        .op     = {.code = 0x3D},
        .disasm = "DEC A",
        .desc   = "Decrement the contents of register A by one.",
        .width  = 1,
        .cycles = 1,
        .flags  =  GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_dec_a,
    },
    {
        .op     = {.code = 0x3E},
        .disasm = "LD A,d8",
        .desc   = "Load the immediate 8 bit operand into register A.",
        .width  = 2,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_a_d8,
    },
    {
        .op     = {.code = 0x3F},
        .disasm = "CCY",
        .desc   = "flip the carry flag CY",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_flag_ccy,
    },
    NOT_IMPLEMENTED(0x40),
    NOT_IMPLEMENTED(0x41),
    NOT_IMPLEMENTED(0x42),
    NOT_IMPLEMENTED(0x43),
    NOT_IMPLEMENTED(0x44),
    NOT_IMPLEMENTED(0x45),
    {
        .op     = {.code = 0x46},
        .disasm = "LD B,(HL)",
        .desc   = "load the contents of memory specified by register pair HL into register B",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_b_hl,
    },
    {
        .op     = {.code = 0x47},
        .disasm = "LD B,A",
        .desc   = "load the contents of register A into register B",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_b_a,
    },
    NOT_IMPLEMENTED(0x48),
    NOT_IMPLEMENTED(0x49),
    NOT_IMPLEMENTED(0x4A),
    NOT_IMPLEMENTED(0x4B),
    NOT_IMPLEMENTED(0x4C),
    NOT_IMPLEMENTED(0x4D),
    {
        .op     = {.code = 0x4E},
        .disasm = "LD C,(HL)",
        .desc   = "load the contents of memory specified by register pair HL into register C.",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_c_hl,
    },
    {
        .op     = {.code = 0x4F},
        .disasm = "LD C,A",
        .desc   = "load the contents of register A into register C",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_c_a,
    },
    NOT_IMPLEMENTED(0x50),
    NOT_IMPLEMENTED(0x51),
    NOT_IMPLEMENTED(0x52),
    NOT_IMPLEMENTED(0x53),
    NOT_IMPLEMENTED(0x54),
    NOT_IMPLEMENTED(0x55),
    {
        .op     = {.code = 0x56},
        .disasm = "LD D,(HL)",
        .desc   = "load the contents of memory specified by register pair HL into register D.",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_d_hl,
    },
    {
        .op     = {.code = 0x57},
        .disasm = "LD D,A",
        .desc   = "Load the contents of register A into the register D.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_d_a,
    },
    NOT_IMPLEMENTED(0x58),
    NOT_IMPLEMENTED(0x59),
    NOT_IMPLEMENTED(0x5A),
    NOT_IMPLEMENTED(0x5B),
    NOT_IMPLEMENTED(0x5C),
    {
        .op     = {.code = 0x5D},
        .disasm = "LD E,L",
        .desc   = "Load the contents of register L into the register E.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_e_l,
    },
    {
        .op     = {.code = 0x5E},
        .disasm = "LD E,(HL)",
        .desc   = "load the contents of memory specified by register pair HL into register e.",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_e_hl,
    },
    {
        .op     = {.code = 0x5F},
        .disasm = "LD E,A",
        .desc   = "Load the contents of register A into the register E.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_e_a,
    },
    {
        .op     = {.code = 0x60},
        .disasm = "LD H,B",
        .desc   = "Load the contents of register B into the register H.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_h_b,
    },
    {
        .op     = {.code = 0x61},
        .disasm = "LD H,C",
        .desc   = "Load the contents of register C into the register H.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_h_c,
    },
    {
        .op     = {.code = 0x62},
        .disasm = "LD H,D",
        .desc   = "Load the contents of register D into the register H.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_h_d,
    },
    {
        .op     = {.code = 0x63},
        .disasm = "LD H,E",
        .desc   = "Load the contents of register E into the register H.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_h_e,
    },
    NOT_IMPLEMENTED(0x64),
    NOT_IMPLEMENTED(0x65),
    {
        .op     = {.code = 0x66},
        .disasm = "LD H,(HL)",
        .desc   = "Load the 8-bit contents of memory specified by register pair HL into register H.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_h_hl,
    },
    {
        .op     = {.code = 0x67},
        .disasm = "LD H,A",
        .desc   = "Load the contents of register A into register H",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_h_a,
    },
    {
        .op     = {.code = 0x68},
        .disasm = "LD L,B",
        .desc   = "Load the contents of register B into register L",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_l_b,
    },
    {
        .op     = {.code = 0x69},
        .disasm = "LD L,C",
        .desc   = "Load the contents of register C into register L",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_l_c,
    },
    {
        .op     = {.code = 0x6A},
        .disasm = "LD L,D",
        .desc   = "Load the contents of register D into register L",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_l_d,
    },
    {
        .op     = {.code = 0x6B},
        .disasm = "LD L,E",
        .desc   = "Load the contents of register E into register L",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_l_e,
    },
    {
        .op     = {.code = 0x6C},
        .disasm = "LD L,H",
        .desc   = "Load the contents of register H into register L",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_l_h,
    },
    {
        .op     = {.code = 0x6D},
        .disasm = "LD L,L",
        .desc   = "Load the contents of register L into register L",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_l_l,
    },
    {
        .op     = {.code = 0x6E},
        .disasm = "LD L,(HL)",
        .desc   = "load the contents of memory specified by register pair HL into register L.",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_l_hl,
    },
    {
        .op     = {.code = 0x6F},
        .disasm = "LD L,A",
        .desc   = "Load the contents of register A into register L",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_l_a,
    },
    {
        .op     = {.code = 0x70},
        .disasm = "LD (HL),B",
        .desc   = "load the contents of register B into the memory location specified by register HL",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_hl_b,
    },
    {
        .op     = {.code = 0x71},
        .disasm = "LD (HL),C",
        .desc   = "load the contents of register D into the memory location specified by register HL",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_hl_c,
    },
    {
        .op     = {.code = 0x72},
        .disasm = "LD (HL),D",
        .desc   = "load the contents of register D into the memory location specified by register HL",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_hl_d,
    },
    {
        .op     = {.code = 0x73},
        .disasm = "LD (HL),E",
        .desc   = "load the contents of register E into the memory location specified by register HL",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_hl_e,
    },
    NOT_IMPLEMENTED(0x74),
    NOT_IMPLEMENTED(0x75),
    NOT_IMPLEMENTED(0x76),
    {
        .op     = {.code = 0x77},
        .disasm = "LD (HL),A",
        .desc   = "load the contents of register A into the memory location specified by register HL",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_hl_a,
    },
    {
        .op     = {.code = 0x78},
        .disasm = "LD A,B",
        .desc   = "load the contents of register A into register B",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_a_b,
    },
    {
        .op     = {.code = 0x79},
        .disasm = "LD A,C",
        .desc   = "load the contents of register C into register A",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_a_c,
    },
    {
        .op     = {.code = 0x7A},
        .disasm = "LD A,D",
        .desc   = "load the contents of register D into register A",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_a_d,
    },
    {
        .op     = {.code = 0x7B},
        .disasm = "LD A,E",
        .desc   = "Load the contents of register E into the register A.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_a_e,
    },
    {
        .op     = {.code = 0x7C},
        .disasm = "LD A,H",
        .desc   = "load the contents of register H into register A",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_a_h,
    },
    {
        .op     = {.code = 0x7D},
        .disasm = "LD A,L",
        .desc   = "load the contents of register L into register A",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_a_l,
    },
    {
        .op     = {.code = 0x7E},
        .disasm = "LD A,(HL)",
        .desc   = "load the 8-bit contents of memory specified by register pair HL into register A",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_a_hl,
    },
    {
        .op     = {.code = 0x7F},
        .disasm = "LD A,A",
        .desc   = "load the contents of register A into register A",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_a_a,
    },
    {
        .op     = {.code = 0x80},
        .disasm = "ADD A,B",
        .desc   = "add the contents of register B to the contents of register A. "
                  "store the result in register A",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_add_a_b,
    },
    {
        .op     = {.code = 0x81},
        .disasm = "ADD A,C",
        .desc   = "load the contents of register C into register A",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_add_a_c,
    },
    NOT_IMPLEMENTED(0x82),
    NOT_IMPLEMENTED(0x83),
    NOT_IMPLEMENTED(0x84),
    {
        .op     = {.code = 0x85},
        .disasm = "ADD A,L",
        .desc   = "add the contents of register L to the contents of register A. "
                  "store the result in register A",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_add_a_l,
    },
    {
        .op     = {.code = 0x86},
        .disasm = "ADD A,(HL)",
        .desc   = "add the 8-bit contents of memory specified by register pair HL to register A. store the result in register A.",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_add_a_hl,
    },
    NOT_IMPLEMENTED(0x87),
    NOT_IMPLEMENTED(0x88),
    NOT_IMPLEMENTED(0x89),
    NOT_IMPLEMENTED(0x8A),
    NOT_IMPLEMENTED(0x8B),
    NOT_IMPLEMENTED(0x8C),
    NOT_IMPLEMENTED(0x8D),
    NOT_IMPLEMENTED(0x8E),
    NOT_IMPLEMENTED(0x8F),
    {
        .op     = {.code = 0x90},
        .disasm = "SUB B",
        .desc   = "Subtract the contents of register C from the contents of register A, "
                  "and store the results in register A.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_N | GB_CPU_FLAG_H | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_sub_b,
    },
    {
        .op     = {.code = 0x91},
        .disasm = "SUB C",
        .desc   = "Subtract the contents of register C from the contents of register A, "
                  "and store the results in register A.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_N | GB_CPU_FLAG_H | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_sub_c,
    },
    {
        .op     = {.code = 0x92},
        .disasm = "SUB D",
        .desc   = "Subtract the contents of register D from the contents of register A, "
                  "and store the results in register A.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_N | GB_CPU_FLAG_H | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_sub_d,
    },
    {
        .op     = {.code = 0x93},
        .disasm = "SUB E",
        .desc   = "Subtract the contents of register E from the contents of register A, "
                  "and store the results in register A.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_N | GB_CPU_FLAG_H | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_sub_e,
    },
    NOT_IMPLEMENTED(0x94),
    NOT_IMPLEMENTED(0x95),
    NOT_IMPLEMENTED(0x96),
    NOT_IMPLEMENTED(0x97),
    NOT_IMPLEMENTED(0x98),
    NOT_IMPLEMENTED(0x99),
    NOT_IMPLEMENTED(0x9A),
    NOT_IMPLEMENTED(0x9B),
    NOT_IMPLEMENTED(0x9C),
    NOT_IMPLEMENTED(0x9D),
    NOT_IMPLEMENTED(0x9E),
    {
        .op     = {.code = 0x9F},
        .disasm = "SBC A,A",
        .desc   = "Subtract the contents of register A and the CY flag from the contents of register A, "
                  "and store the results in register A.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_N | GB_CPU_FLAG_H | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_sbc_a_a,
    },
    NOT_IMPLEMENTED(0xA0),
    NOT_IMPLEMENTED(0xA1),
    NOT_IMPLEMENTED(0xA2),
    NOT_IMPLEMENTED(0xA3),
    NOT_IMPLEMENTED(0xA4),
    NOT_IMPLEMENTED(0xA5),
    NOT_IMPLEMENTED(0xA6),
    NOT_IMPLEMENTED(0xA7),
    NOT_IMPLEMENTED(0xA8),
    {
        .op     = {.code = 0xA9},
        .disasm = "XOR C",
        .desc   = "Take the logical XOR for each bit of the contents of register C, and the contents of register A. "
                  "Store the results in register A.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF,
        .exec   = gb_cpu_op_xor_c,
    },
    NOT_IMPLEMENTED(0xAA),
    NOT_IMPLEMENTED(0xAB),
    NOT_IMPLEMENTED(0xAC),
    {
        .op     = {.code = 0xAD},
        .disasm = "XOR L",
        .desc   = "Take the logical XOR for each bit of the contents of register L, and the contents of register A. "
                  "Store the results in register A.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF,
        .exec   = gb_cpu_op_xor_l,
    },
    {
        .op     = {.code = 0xAE},
        .disasm = "XOR (HL)",
        .desc   = "Take the logical XOR for each bit of the contents of memory specified by register pair HL, and the contents of register A. "
                  "Store the results in register A.",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_ZF,
        .exec   = gb_cpu_op_xor_hl,
    },
    {
        .op     = {.code = 0xAF},
        .disasm = "XOR A",
        .desc   = "Take the logical XOR for each bit of register A, and the contents of register A. "
                  "Store the results in register A.",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_ZF,
        .exec   = gb_cpu_op_xor_a,
    },
    NOT_IMPLEMENTED(0xB0),
    {
        .op     = {.code = 0xB1},
        .disasm = "OR C",
        .desc   = "Take the logical OR for each bit of the contents of register C, and the contents of register A. "
                  "Store the results in register A.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF,
        .exec   = gb_cpu_op_or_c,
    },
    NOT_IMPLEMENTED(0xB2),
    NOT_IMPLEMENTED(0xB3),
    NOT_IMPLEMENTED(0xB4),
    NOT_IMPLEMENTED(0xB5),
    {
        .op     = {.code = 0xB6},
        .disasm = "OR (HL)",
        .desc   = "Take the logical OR for each bit of the contents of memory specified by register HL, and the contents of register A. "
                  "Store the results in register A.",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_ZF,
        .exec   = gb_cpu_op_or_hl,
    },
    {
        .op     = {.code = 0xB7},
        .disasm = "OR A",
        .desc   = "Take the logical OR for each bit of the contents of register A, and the contents of register A. "
                  "Store the results in register A.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF,
        .exec   = gb_cpu_op_or_a,
    },
    {
        .op = {.code = 0xB8 },
        .disasm = "CP B",
        .desc   = "compare the register B to the register A by calculating A-B, and set "
                  "the Z flag if they are equal.  The execution of this instruction does not "
                  "affect the contents of register A",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF,
        .exec   = gb_cpu_op_cp_b,
    },
    {
        .op = {.code = 0xB9 },
        .disasm = "CP C",
        .desc   = "compare the register D to the register A by calculating A-C, and set "
                  "the Z flag if they are equal.  The execution of this instruction does not "
                  "affect the contents of register A",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF,
        .exec   = gb_cpu_op_cp_c,
    },
    {
        .op = {.code = 0xBA },
        .disasm = "CP D",
        .desc   = "compare the register D to the register A by calculating A-D, and set "
                  "the Z flag if they are equal.  The execution of this instruction does not "
                  "affect the contents of register A",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF,
        .exec   = gb_cpu_op_cp_d,
    },
    {
        .op = {.code = 0xBB },
        .disasm = "CP E",
        .desc   = "compare the register E to the register A by calculating A-E, and set "
                  "the Z flag if they are equal.  The execution of this instruction does not "
                  "affect the contents of register A",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF,
        .exec   = gb_cpu_op_cp_e,
    },
    NOT_IMPLEMENTED(0xBC),
    NOT_IMPLEMENTED(0xBD),
    {
        .op = {.code = 0xBE },
        .disasm = "CP (HL)",
        .desc   = "compare the contents of memory specified by register HL and the register A by calculating A-(HL), and set "
                  "the Z flag if they are equal.  The execution of this instruction does not "
                  "affect the contents of register A",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF,
        .exec   = gb_cpu_op_cp_hl,
    },
    {
        .op = {.code = 0xBF },
        .disasm = "CP A",
        .desc   = "compare the register A to the register A by calculating A-A, and set "
                  "the Z flag if they are equal.  The execution of this instruction does not "
                  "affect the contents of register A",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF,
        .exec   = gb_cpu_op_cp_a,
    },
    {
        .op = {.code = 0xC0 },
        .disasm = "RET NZ",
        .desc   = "If the Z flag is 0, pop from the memory stack the program counter PC value that was pushed when the subroutine was called, "
                  "returning control to the source program.",
        .width  = 1,
        .cycles = 4,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ret_nz,
    },
    {
        .op     = {.code = 0xC1},
        .disasm = "POP BC",
        .desc   = "Pop the contents of the memory stack into the register pair BC.",
        .width  = 1,
        .cycles = 3,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_pop_bc,
    },
    {
        .op = {.code = 0xC2 },
        .disasm = "JP NZ, a16",
        .desc   = "load the 16 bit immediate operand into the program counter if the z flag is zero. "
                  "if the z flag is zero, then the subsequent instruction starts at a16."
                  "if not, the contents of PC are incremented, and the instruction following the "
                  "JP instruction is executed, as usual.",
        .width  = 3,
        .cycles = 3,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_jp_nz_a16,
    },
    {
        .op = {.code = 0xC3 },
        .disasm = "JP a16",
        .desc   = "load the 16 bit immediate operand into the program counter. "
                  "a16 specifies the address of the subsequently executed instruction.",
        .width  = 3,
        .cycles = 4,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_jp_a16,
    },
    {
        .op = {.code = 0xC4 },
        .disasm = "CALL NZ,a16",
        .desc   = "If the Z flag is 0, in memory, push the program counter PC value corresponding to the address following the "
                  "CALL instruction to the two bytes following the byte currently specified by the stack pointer SP "
                  "then load the immediate 16 bit operand a16 into PC. "
                  "The subroutine is placed after the location specified by the new PC value. When the subroutine finishes, "
                  "control is returned to the source program using a return instruction and by popping the address of the next instruction "
                  "(which was just pushed) and moving it to the PC. ",
        .width  = 3,
        .cycles = 6,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_call_nz_a16,
    },
    {
        .op = {.code = 0xC5 },
        .disasm = "PUSH BC",
        .desc   = "Push the contents of register pair BC onto the memory stack",
        .width  = 1,
        .cycles = 4,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_push_bc,
    },
    {
        .op     = {.code = 0xC6},
        .disasm = "ADD A,d8",
        .desc   = "add the immediate 8-bit operand d8 to register A, and store the results in register A.",
        .width  = 2,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_add_a_d8,
    },
    NOT_IMPLEMENTED(0xC7),
    {
        .op = {.code = 0xC8 },
        .disasm = "RET Z",
        .desc   = "If the Z flag is 1, control is returned to the source program by popping from the memory stack "
                  "the value that was pushed to the stack when the subroutine was called.",
        .width  = 1,
        .cycles = 5,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ret_z,
    },
    {
        .op = {.code = 0xC9 },
        .disasm = "RET",
        .desc   = "Pop from the memory stack the program counter PC value that was pushed when the subroutine was called, "
                  "returning control to the source program.",
        .width  = 1,
        .cycles = 4,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ret,
    },
    NOT_IMPLEMENTED(0xCA),
    {
        .op = {.code = 0xCB },
        .disasm = "PREFIX CB",
        .desc   = "CB Prefixed instructions",
        .width  = 0,
        .cycles = 0,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_cb,
    },
    NOT_IMPLEMENTED(0xCC),
    {
        .op = {.code = 0xCD },
        .disasm = "CALL a16",
        .desc   = "In memory, push the program counter PC value corresponding to the address following the "
                  "CALL instruction to the two bytes following the byte currently specified by the stack pointer SP "
                  "then load the immediate 16 bit operand a16 into PC. "
                  "The subroutine is placed after the location specified by the new PC value. When the subroutine finishes, "
                  "control is returned to the source program using a return instruction and by popping the address of the next instruction "
                  "(which was just pushed) and moving it to the PC. ",
        .width  = 3,
        .cycles = 6,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_call_a16,
    },
    {
        .op     = {.code = 0xCE},
        .disasm = "ADC A,d8",
        .desc   = "add the immediate 8-bit operand d8 to register A, as well as the carry flag CY. store the results in register A.",
        .width  = 2,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_adc_a_d8,
    },
    NOT_IMPLEMENTED(0xDF),
    {
        .op = {.code = 0xD0 },
        .disasm = "RET NC",
        .desc   = "If the C flag is 0, control is returned to the source program by popping from the memory stack "
                  "the value that was pushed to the stack when the subroutine was called.",
        .width  = 1,
        .cycles = 5,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ret_nc,
    },
    {
        .op = {.code = 0xD1 },
        .disasm = "POP DE",
        .desc   = "Pop the contents of from the memory stack into register pair DE",
        .width  = 1,
        .cycles = 3,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_pop_de,
    },
    NOT_IMPLEMENTED(0xD2),
    NOT_IMPLEMENTED(0xD3),
    NOT_IMPLEMENTED(0xD4),
    {
        .op = {.code = 0xD5 },
        .disasm = "PUSH DE",
        .desc   = "Push the contents of register pair DE onto the memory stack",
        .width  = 1,
        .cycles = 4,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_push_de,
    },
    {
        .op     = {.code = 0xD6},
        .disasm = "SUB d8",
        .desc   = "Subtract the contents of the immediate 8-bit operand d8 from the contents of register A, "
                  "and store the results in register A.",
        .width  = 2,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_sub_d8,
    },
    NOT_IMPLEMENTED(0xD7),
    {
        .op = {.code = 0xD8 },
        .disasm = "RET C",
        .desc   = "If the CY flag is 1, control is returned to the source program by popping from the memory stack "
                  "the value that was pushed to the stack when the subroutine was called.",
        .width  = 1,
        .cycles = 5,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ret_c,
    },
    NOT_IMPLEMENTED(0xD9),
    NOT_IMPLEMENTED(0xDA),
    NOT_IMPLEMENTED(0xDB),
    NOT_IMPLEMENTED(0xDC),
    NOT_IMPLEMENTED(0xDD),
    NOT_IMPLEMENTED(0xDE),
    NOT_IMPLEMENTED(0xDF),
    {
        .op = {.code = 0xE0 },
        .disasm = "LD (a8),A",
        .desc   = "Store the contents of register A in internal RAM, port register, or mode register "
                  "between 0xFF00-0xFFFF, specified by the immediate 8 bit operand a8. "
                  "Note: immediate operand only has the lower 8 bits ",
        .width  = 2,
        .cycles = 3,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_a8_a,
    },
    {
        .op = {.code = 0xE1 },
        .disasm = "POP HL",
        .desc   = "Pop the contents of from the memory stack into register pair HL",
        .width  = 1,
        .cycles = 3,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_pop_hl,
    },
    NOT_IMPLEMENTED(0xE2),
    NOT_IMPLEMENTED(0xE3),
    NOT_IMPLEMENTED(0xE4),
    {
        .op = {.code = 0xE5 },
        .disasm = "PUSH HL",
        .desc   = "Push the contents of register pair HL onto the memory stack",
        .width  = 1,
        .cycles = 4,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_push_hl,
    },
    {
        .op     = {.code = 0xE6},
        .disasm = "AND d8",
        .desc   = "Take the logical ANd for each bit of the immediate 8-bit operand, and the contents of register A. "
                  "Store the results in register A.",
        .width  = 2,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_H,
        .exec   = gb_cpu_op_and_d8,
    },
    NOT_IMPLEMENTED(0xE7),
    NOT_IMPLEMENTED(0xE8),
    {
        .op = {.code = 0xE9 },
        .disasm = "JP HL",
        .desc   = "load the contents of register pair HL into the program counter. "
                  "register pair HL specifies the address of the subsequently executed instruction.",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_jp_hl,
    },
    {
        .op = {.code = 0xEA },
        .disasm = "LD (a16),A",
        .desc   = "Store the contents of register A in the memory address specified by the immediate 16 bit operand a16",
        .width  = 2,
        .cycles = 4,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_a16_a,
    },
    NOT_IMPLEMENTED(0xEB),
    NOT_IMPLEMENTED(0xEC),
    NOT_IMPLEMENTED(0xED),
    {
        .op     = {.code = 0xEE},
        .disasm = "XOR d8",
        .desc   = "Take the logical XOR for each bit of the immediate 8-bit operand, and the contents of register A. "
                  "Store the results in register A.",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_N | GB_CPU_FLAG_H | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_xor_d8,
    },
    NOT_IMPLEMENTED(0xEF),
    {
        .op     = {.code = 0xF0},
        .disasm = "LD A,(a8)",
        .desc   = "Load into register A the contents of internal RAM, port register, or mode register "
                  "between 0xFF00-0xFFFF, specified by the immediate 8 bit operand a8. "
                  "Note: immediate operand only has the lower 8 bits ",
        .width  = 2,
        .cycles = 3,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_a_a8,
    },
    {
        .op = {.code = 0xF1 },
        .disasm = "POP AF",
        .desc   = "Pop the contents of the memory stack into register pair AF.",
        .width  = 1,
        .cycles = 3,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_pop_af,
    },
    NOT_IMPLEMENTED(0xF2),
    {
        .op = {.code = 0xF3 },
        .disasm = "DI",
        .desc   = "Reset the interrupt master enable (IME) flag and prohibit maskable interrupts. "
                  "Even if a DI instruction is executed in an interrupt routine, the IME flag is set if "
                  "the routine is performed with a RETI instruction.",
        .width  = 1,
        .cycles = 4,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_di,
    },
    NOT_IMPLEMENTED(0xF4),
    {
        .op = {.code = 0xF5 },
        .disasm = "PUSH AF",
        .desc   = "Push the contents of register pair AF onto the memory stack",
        .width  = 1,
        .cycles = 4,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_push_af,
    },
    NOT_IMPLEMENTED(0xF6),
    NOT_IMPLEMENTED(0xF7),
    NOT_IMPLEMENTED(0xF8),
    {
        .op     = {.code = 0xF9},
        .disasm = "LD SP,HL",
        .desc   = "load the contents of register pair HL in the stack pointer SP",
        .width  = 1,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_sp_hl,
    },
    {
        .op     = {.code = 0xFA},
        .disasm = "LD A,(a16)",
        .desc   = "load the contents of register A in the memory location specified by the 16 bit immediate operand a16",
        .width  = 3,
        .cycles = 4,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_ld_a_a16,
    },
    NOT_IMPLEMENTED(0xFB),
    NOT_IMPLEMENTED(0xFC),
    NOT_IMPLEMENTED(0xFD),
    {
        .op = {.code = 0xFE },
        .disasm = "CP d8",
        .desc   = "compare the register A to the immediate 8 bit operand d8 by calculating A-d8 and "
                  "the Z flag if they are equal.  The execution of this instruction does not "
                  "affect the contents of register A",
        .width  = 2,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF,
        .exec   = gb_cpu_op_cp_d8,
    },
    {
        .op = {.code = 0xFF },
        .disasm = "RST 7",
        .desc   = "push the current value of the program counter onto the memory stack, "
                  "and load into the PC the 8th byte of page 0 memory address, 0x38. "
                  "the next instruction is fetched from the address specified by the new content of the PC (as usual). "

                  "With the push, the contents of the stack pointer SP is decremented by 1, and the high order byte "
                  "of PC is loaded in the memory address specified by by the new SP value.  The value of SP is "
                  "again decremented by 1, adn the lower order byte of the PC is loaded in memory address specied by "
                  "that value of the SP.",
        .width  = 1,
        .cycles = 4,
        .flags  = GB_CPU_FLAG_NONE,
        .exec   = gb_cpu_op_rst_7,
    },
};

const gb_cpu_instruction_t cb_instructions[256] = {
    NOT_IMPLEMENTED(0xCB00),
    NOT_IMPLEMENTED(0xCB01),
    NOT_IMPLEMENTED(0xCB02),
    NOT_IMPLEMENTED(0xCB03),
    NOT_IMPLEMENTED(0xCB04),
    NOT_IMPLEMENTED(0xCB05),
    NOT_IMPLEMENTED(0xCB06),
    NOT_IMPLEMENTED(0xCB07),
    NOT_IMPLEMENTED(0xCB08),
    NOT_IMPLEMENTED(0xCB09),
    NOT_IMPLEMENTED(0xCB0A),
    NOT_IMPLEMENTED(0xCB0B),
    NOT_IMPLEMENTED(0xCB0C),
    NOT_IMPLEMENTED(0xCB0D),
    NOT_IMPLEMENTED(0xCB0E),
    NOT_IMPLEMENTED(0xCB0F),
    NOT_IMPLEMENTED(0xCB10),
    NOT_IMPLEMENTED(0xCB11),
    NOT_IMPLEMENTED(0xCB12),
    NOT_IMPLEMENTED(0xCB13),
    NOT_IMPLEMENTED(0xCB14),
    NOT_IMPLEMENTED(0xCB15),
    NOT_IMPLEMENTED(0xCB16),
    NOT_IMPLEMENTED(0xCB17),
    NOT_IMPLEMENTED(0xCB18),
    {
        .op     = {.code = 0xCB19},
        .disasm = "RR C",
        .desc   = "Rotate contents of register C to the right. Store the previous contents of flag CY in bit 7 of register C.",
        .width  = 2,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_rr_c,
    },
    {
        .op     = {.code = 0xCB1A},
        .disasm = "RR D",
        .desc   = "Rotate contents of register D to the right. Store the previous contents of flag CY in bit 7 of register D.",
        .width  = 2,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_rr_d,
    },
    {
        .op     = {.code = 0xCB1B},
        .disasm = "RR D",
        .desc   = "Rotate contents of register E to the right. Store the previous contents of flag CY in bit 7 of register E.",
        .width  = 2,
        .cycles = 2,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_rr_e,
    },
    NOT_IMPLEMENTED(0xCB1C),
    NOT_IMPLEMENTED(0xCB1D),
    NOT_IMPLEMENTED(0xCB1E),
    NOT_IMPLEMENTED(0xCB1F),
    NOT_IMPLEMENTED(0xCB20),
    NOT_IMPLEMENTED(0xCB21),
    NOT_IMPLEMENTED(0xCB22),
    NOT_IMPLEMENTED(0xCB23),
    NOT_IMPLEMENTED(0xCB24),
    NOT_IMPLEMENTED(0xCB25),
    NOT_IMPLEMENTED(0xCB26),
    NOT_IMPLEMENTED(0xCB27),
    NOT_IMPLEMENTED(0xCB28),
    NOT_IMPLEMENTED(0xCB29),
    NOT_IMPLEMENTED(0xCB2A),
    NOT_IMPLEMENTED(0xCB2B),
    NOT_IMPLEMENTED(0xCB2C),
    NOT_IMPLEMENTED(0xCB2D),
    NOT_IMPLEMENTED(0xCB2E),
    NOT_IMPLEMENTED(0xCB2F),
    NOT_IMPLEMENTED(0xCB30),
    NOT_IMPLEMENTED(0xCB31),
    NOT_IMPLEMENTED(0xCB32),
    NOT_IMPLEMENTED(0xCB33),
    NOT_IMPLEMENTED(0xCB34),
    NOT_IMPLEMENTED(0xCB35),
    NOT_IMPLEMENTED(0xCB36),
    {
        .op     = {.code = 0xCB37},
        .disasm = "SWAP A",
        .desc   = "swap the contents of the lower order bits (0-3) with the higher order bits ",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF,
        .exec   = gb_cpu_op_swap_a,
    },
    {
        .op     = {.code = 0xCB38},
        .disasm = "SRL B",
        .desc   = "shift contents of register B to the right. "
                  "the contents of bit 7 are copied to bit 6, and the previous "
                  "contents of of bit 6 are copied to bit 5."
                  "the contents of bit 0 are copied in both the CY flag and bit 7 is set to zero",
        .width  = 1,
        .cycles = 1,
        .flags  = GB_CPU_FLAG_ZF | GB_CPU_FLAG_CY,
        .exec   = gb_cpu_op_srl_b,
    },
    NOT_IMPLEMENTED(0xCB39),
    NOT_IMPLEMENTED(0xCB3A),
    NOT_IMPLEMENTED(0xCB3B),
    NOT_IMPLEMENTED(0xCB3C),
    NOT_IMPLEMENTED(0xCB3D),
    NOT_IMPLEMENTED(0xCB3E),
    NOT_IMPLEMENTED(0xCB3F),
    NOT_IMPLEMENTED(0xCB40),
    NOT_IMPLEMENTED(0xCB41),
    NOT_IMPLEMENTED(0xCB42),
    NOT_IMPLEMENTED(0xCB43),
    NOT_IMPLEMENTED(0xCB44),
    NOT_IMPLEMENTED(0xCB45),
    NOT_IMPLEMENTED(0xCB46),
    NOT_IMPLEMENTED(0xCB47),
    NOT_IMPLEMENTED(0xCB48),
    NOT_IMPLEMENTED(0xCB49),
    NOT_IMPLEMENTED(0xCB4A),
    NOT_IMPLEMENTED(0xCB4B),
    NOT_IMPLEMENTED(0xCB4C),
    NOT_IMPLEMENTED(0xCB4D),
    NOT_IMPLEMENTED(0xCB4E),
    NOT_IMPLEMENTED(0xCB4F),
    NOT_IMPLEMENTED(0xCB50),
    NOT_IMPLEMENTED(0xCB51),
    NOT_IMPLEMENTED(0xCB52),
    NOT_IMPLEMENTED(0xCB53),
    NOT_IMPLEMENTED(0xCB54),
    NOT_IMPLEMENTED(0xCB55),
    NOT_IMPLEMENTED(0xCB56),
    NOT_IMPLEMENTED(0xCB57),
    NOT_IMPLEMENTED(0xCB58),
    NOT_IMPLEMENTED(0xCB59),
    NOT_IMPLEMENTED(0xCB5A),
    NOT_IMPLEMENTED(0xCB5B),
    NOT_IMPLEMENTED(0xCB5C),
    NOT_IMPLEMENTED(0xCB5D),
    NOT_IMPLEMENTED(0xCB5E),
    NOT_IMPLEMENTED(0xCB5F),
    NOT_IMPLEMENTED(0xCB60),
    NOT_IMPLEMENTED(0xCB61),
    NOT_IMPLEMENTED(0xCB62),
    NOT_IMPLEMENTED(0xCB63),
    NOT_IMPLEMENTED(0xCB64),
    NOT_IMPLEMENTED(0xCB65),
    NOT_IMPLEMENTED(0xCB66),
    NOT_IMPLEMENTED(0xCB67),
    NOT_IMPLEMENTED(0xCB68),
    NOT_IMPLEMENTED(0xCB69),
    NOT_IMPLEMENTED(0xCB6A),
    NOT_IMPLEMENTED(0xCB6B),
    NOT_IMPLEMENTED(0xCB6C),
    NOT_IMPLEMENTED(0xCB6D),
    NOT_IMPLEMENTED(0xCB6E),
    NOT_IMPLEMENTED(0xCB6F),
    NOT_IMPLEMENTED(0xCB70),
    NOT_IMPLEMENTED(0xCB71),
    NOT_IMPLEMENTED(0xCB72),
    NOT_IMPLEMENTED(0xCB73),
    NOT_IMPLEMENTED(0xCB74),
    NOT_IMPLEMENTED(0xCB75),
    NOT_IMPLEMENTED(0xCB76),
    NOT_IMPLEMENTED(0xCB77),
    NOT_IMPLEMENTED(0xCB78),
    NOT_IMPLEMENTED(0xCB79),
    NOT_IMPLEMENTED(0xCB7A),
    NOT_IMPLEMENTED(0xCB7B),
    NOT_IMPLEMENTED(0xCB7C),
    NOT_IMPLEMENTED(0xCB7D),
    NOT_IMPLEMENTED(0xCB7E),
    NOT_IMPLEMENTED(0xCB7F),
    NOT_IMPLEMENTED(0xCB80),
    NOT_IMPLEMENTED(0xCB81),
    NOT_IMPLEMENTED(0xCB82),
    NOT_IMPLEMENTED(0xCB83),
    NOT_IMPLEMENTED(0xCB84),
    NOT_IMPLEMENTED(0xCB85),
    NOT_IMPLEMENTED(0xCB86),
    NOT_IMPLEMENTED(0xCB87),
    NOT_IMPLEMENTED(0xCB88),
    NOT_IMPLEMENTED(0xCB89),
    NOT_IMPLEMENTED(0xCB8A),
    NOT_IMPLEMENTED(0xCB8B),
    NOT_IMPLEMENTED(0xCB8C),
    NOT_IMPLEMENTED(0xCB8D),
    NOT_IMPLEMENTED(0xCB8E),
    NOT_IMPLEMENTED(0xCB8F),
    NOT_IMPLEMENTED(0xCB90),
    NOT_IMPLEMENTED(0xCB91),
    NOT_IMPLEMENTED(0xCB92),
    NOT_IMPLEMENTED(0xCB93),
    NOT_IMPLEMENTED(0xCB94),
    NOT_IMPLEMENTED(0xCB95),
    NOT_IMPLEMENTED(0xCB96),
    NOT_IMPLEMENTED(0xCB97),
    NOT_IMPLEMENTED(0xCB98),
    NOT_IMPLEMENTED(0xCB99),
    NOT_IMPLEMENTED(0xCB9A),
    NOT_IMPLEMENTED(0xCB9B),
    NOT_IMPLEMENTED(0xCB9C),
    NOT_IMPLEMENTED(0xCB9D),
    NOT_IMPLEMENTED(0xCB9E),
    NOT_IMPLEMENTED(0xCB9F),
    NOT_IMPLEMENTED(0xCBA0),
    NOT_IMPLEMENTED(0xCBA1),
    NOT_IMPLEMENTED(0xCBA2),
    NOT_IMPLEMENTED(0xCBA3),
    NOT_IMPLEMENTED(0xCBA4),
    NOT_IMPLEMENTED(0xCBA5),
    NOT_IMPLEMENTED(0xCBA6),
    NOT_IMPLEMENTED(0xCBA7),
    NOT_IMPLEMENTED(0xCBA8),
    NOT_IMPLEMENTED(0xCBA9),
    NOT_IMPLEMENTED(0xCBAA),
    NOT_IMPLEMENTED(0xCBAB),
    NOT_IMPLEMENTED(0xCBAC),
    NOT_IMPLEMENTED(0xCBAD),
    NOT_IMPLEMENTED(0xCBAE),
    NOT_IMPLEMENTED(0xCBAF),
    NOT_IMPLEMENTED(0xCBB0),
    NOT_IMPLEMENTED(0xCBB1),
    NOT_IMPLEMENTED(0xCBB2),
    NOT_IMPLEMENTED(0xCBB3),
    NOT_IMPLEMENTED(0xCBB4),
    NOT_IMPLEMENTED(0xCBB5),
    NOT_IMPLEMENTED(0xCBB6),
    NOT_IMPLEMENTED(0xCBB7),
    NOT_IMPLEMENTED(0xCBB8),
    NOT_IMPLEMENTED(0xCBB9),
    NOT_IMPLEMENTED(0xCBBA),
    NOT_IMPLEMENTED(0xCBBB),
    NOT_IMPLEMENTED(0xCBBC),
    NOT_IMPLEMENTED(0xCBBD),
    NOT_IMPLEMENTED(0xCBBE),
    NOT_IMPLEMENTED(0xCBBF),
    NOT_IMPLEMENTED(0xCBC0),
    NOT_IMPLEMENTED(0xCBC1),
    NOT_IMPLEMENTED(0xCBC2),
    NOT_IMPLEMENTED(0xCBC3),
    NOT_IMPLEMENTED(0xCBC4),
    NOT_IMPLEMENTED(0xCBC5),
    NOT_IMPLEMENTED(0xCBC6),
    NOT_IMPLEMENTED(0xCBC7),
    NOT_IMPLEMENTED(0xCBC8),
    NOT_IMPLEMENTED(0xCBC9),
    NOT_IMPLEMENTED(0xCBCA),
    NOT_IMPLEMENTED(0xCBCB),
    NOT_IMPLEMENTED(0xCBCC),
    NOT_IMPLEMENTED(0xCBCD),
    NOT_IMPLEMENTED(0xCBCE),
    NOT_IMPLEMENTED(0xCBCF),
    NOT_IMPLEMENTED(0xCBD0),
    NOT_IMPLEMENTED(0xCBD1),
    NOT_IMPLEMENTED(0xCBD2),
    NOT_IMPLEMENTED(0xCBD3),
    NOT_IMPLEMENTED(0xCBD4),
    NOT_IMPLEMENTED(0xCBD5),
    NOT_IMPLEMENTED(0xCBD6),
    NOT_IMPLEMENTED(0xCBD7),
    NOT_IMPLEMENTED(0xCBD8),
    NOT_IMPLEMENTED(0xCBD9),
    NOT_IMPLEMENTED(0xCBDA),
    NOT_IMPLEMENTED(0xCBDB),
    NOT_IMPLEMENTED(0xCBDC),
    NOT_IMPLEMENTED(0xCBDD),
    NOT_IMPLEMENTED(0xCBDE),
    NOT_IMPLEMENTED(0xCBDF),
    NOT_IMPLEMENTED(0xCBE0),
    NOT_IMPLEMENTED(0xCBE1),
    NOT_IMPLEMENTED(0xCBE2),
    NOT_IMPLEMENTED(0xCBE3),
    NOT_IMPLEMENTED(0xCBE4),
    NOT_IMPLEMENTED(0xCBE5),
    NOT_IMPLEMENTED(0xCBE6),
    NOT_IMPLEMENTED(0xCBE7),
    NOT_IMPLEMENTED(0xCBE8),
    NOT_IMPLEMENTED(0xCBE9),
    NOT_IMPLEMENTED(0xCBEA),
    NOT_IMPLEMENTED(0xCBEB),
    NOT_IMPLEMENTED(0xCBEC),
    NOT_IMPLEMENTED(0xCBED),
    NOT_IMPLEMENTED(0xCBEE),
    NOT_IMPLEMENTED(0xCBEF),
    NOT_IMPLEMENTED(0xCBF0),
    NOT_IMPLEMENTED(0xCBF1),
    NOT_IMPLEMENTED(0xCBF2),
    NOT_IMPLEMENTED(0xCBF3),
    NOT_IMPLEMENTED(0xCBF4),
    NOT_IMPLEMENTED(0xCBF5),
    NOT_IMPLEMENTED(0xCBF6),
    NOT_IMPLEMENTED(0xCBF7),
    NOT_IMPLEMENTED(0xCBF8),
    NOT_IMPLEMENTED(0xCBF9),
    NOT_IMPLEMENTED(0xCBFA),
    NOT_IMPLEMENTED(0xCBFB),
    NOT_IMPLEMENTED(0xCBFC),
    NOT_IMPLEMENTED(0xCBFD),
    NOT_IMPLEMENTED(0xCBFE),
    NOT_IMPLEMENTED(0xCBFF),
};

/* @formatter:on */