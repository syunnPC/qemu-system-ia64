/* IA-64 TCG helper ABI adapters for interrupt and timer state. */

#include "qemu/osdep.h"
#include "cpu.h"
#include "exec/helper-proto.h"
#include "arch/arch.h"

uint64_t helper_itc_read(CPUIA64State *env)
{
    return ia64_interrupt_itc_read(env);
}

/*
 * The translator calls this before a bundle of a guest idle loop that
 * spins instead of calling PAL_HALT_LIGHT (ia64_guest_idle_bundle()).
 * r8 is 0 when the loop found no work.  Then halt the vCPU at the start
 * of the next TB, after the bundle's branch back to the top of the loop,
 * as PAL_HALT_LIGHT would.  The next interrupt wakes the vCPU, and the
 * loop looks for work again.
 */
void HELPER(guest_idle)(CPUIA64State *env)
{
    CPUState *cs = env_cpu(env);

    if ((uint32_t)env->gr[8] != 0 || (env->nat[0] & (1ULL << 8)) ||
        !(env->psr & IA64_PSR_I) ||
        cpu_test_interrupt(cs, CPU_INTERRUPT_HARD)) {
        return;
    }
    ia64_itc_enter_halt(env);
    cpu_set_interrupt(cs, CPU_INTERRUPT_HALT);
    /* As tcg_handle_interrupt() does for its own CPU: end the TB chain. */
    qatomic_set(&cs->neg.icount_decr.u16.high, -1);
}
