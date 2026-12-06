/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include "lower.c"

static void memory_slot(LLVMContextRef ctx, LLVMModuleRef mod, Ia64Opcode op,
                        const char *name)
{
    static const IA64LLVMLayout layout = {
        .gr = 0, .read_tag = 0, .write_tag = 8, .addend = 16,
        .tlb_mask = 0, .tlb_table = 8, .page_bits = 12, .entry_bits = 5,
    };
    IA64LLVMCode output = {0};
    Lower l = {
        .code = &output,
        .layout = &layout,
        .ctx = ctx,
        .mod = mod,
        .b = LLVMCreateBuilderInContext(ctx),
        .i1 = LLVMInt1TypeInContext(ctx),
        .i32 = LLVMInt32TypeInContext(ctx),
        .i64 = LLVMInt64TypeInContext(ctx),
        .ptr = LLVMPointerTypeInContext(ctx, 0),
    };

    LLVMTypeRef fn_args[] = { l.ptr, l.i32, l.ptr, l.ptr };
    LLVMTypeRef probe_args[] = { l.ptr, l.i64, l.i32 };
    l.probe_type = LLVMFunctionType(l.ptr, probe_args, 3, 0);
    l.probe = LLVMGetNamedFunction(mod, "probe");
    if (!l.probe) {
        l.probe = LLVMAddFunction(mod, "probe", l.probe_type);
    }
    l.fn = LLVMAddFunction(mod, name, LLVMFunctionType(l.i32, fn_args, 4, 0));
    LLVMBasicBlockRef start = LLVMAppendBasicBlockInContext(ctx, l.fn, "start");
    l.retry = LLVMAppendBasicBlockInContext(ctx, l.fn, "retry");
    LLVMPositionBuilderAtEnd(l.b, l.retry);
    LLVMBuildRet(l.b, LLVMConstInt(l.i32, IA64_LLVM_RETRY, 0));
    LLVMPositionBuilderAtEnd(l.b, start);
    l.page = LLVMBuildAlloca(l.b, l.i64, "");
    l.host = LLVMBuildAlloca(l.b, l.ptr, "");
    LLVMBuildStore(l.b, constant(&l, UINT64_MAX), l.page);

    Ia64Instruction instruction = {
        .valid = true,
        .opcode = op,
        .operands.memory = { .destination = 9, .source = 10, .base = 8 },
    };
    if (!lift_slot(&l, &instruction, 0)) {
        fprintf(stderr, "LLVM rejected memory opcode %s\n", name);
        exit(EXIT_FAILURE);
    }
    write_frame(&l);
    LLVMBuildRet(l.b, LLVMConstInt(l.i32, IA64_LLVM_COMPLETE, 0));
    LLVMDisposeBuilder(l.b);
}

int main(void)
{
    LLVMContextRef ctx = LLVMContextCreate();
    LLVMModuleRef mod = LLVMModuleCreateWithNameInContext("ia64-memory-slot", ctx);
#define SLOT(op) memory_slot(ctx, mod, IA64_OP_##op, #op)
    SLOT(LD1);
    SLOT(LD2);
    SLOT(LD4);
    SLOT(LD8);
    SLOT(ST1);
    SLOT(ST2);
    SLOT(ST4);
    SLOT(ST8);
#undef SLOT
    if (LLVMVerifyModule(mod, LLVMPrintMessageAction, NULL)) {
        return EXIT_FAILURE;
    }
    char *ir = LLVMPrintModuleToString(mod);
    puts(ir);
    LLVMDisposeMessage(ir);
    LLVMDisposeModule(mod);
    LLVMContextDispose(ctx);
    return EXIT_SUCCESS;
}
