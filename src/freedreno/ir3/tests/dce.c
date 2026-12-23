/* SPDX-License-Identifier: MIT */
#include <stdio.h>

#include "ir3.h"
#include "ir3_shader.h"

#define CHECK(expr) do { if (!(expr)) { \
   fprintf(stderr, "failed: %s\n", #expr); return 1; \
} } while (0)

int
main(void)
{
   struct ir3_shader_variant *so = rzalloc(NULL, struct ir3_shader_variant);
   so->type = MESA_SHADER_COMPUTE;
   struct ir3 *ir = ir3_create(NULL, so);
   struct ir3_block *a = ir3_block_create(ir);
   struct ir3_block *b = ir3_block_create(ir);
   list_addtail(&a->node, &ir->block_list);
   list_addtail(&b->node, &ir->block_list);

   /* A false dependency must disappear even when the consumer is visited
    * before its producer. Real dependencies and control instructions stay.
    */
   struct ir3_instruction *dead = ir3_instr_create(a, OPC_MOV, 0, 0);
   struct ir3_instruction *live = ir3_instr_create(a, OPC_MOV, 1, 0);
   __ssa_dst(live)->wrmask = 1;
   struct ir3_instruction *first = ir3_instr_create(a, OPC_MOV, 0, 1);
   __ssa_src(first, live, 0);
   array_insert(a, a->keeps, first);
   struct ir3_instruction *late = ir3_instr_create(b, OPC_MOV, 0, 0);
   struct ir3_instruction *lock = ir3_instr_create(b, OPC_LOCK, 0, 0);
   struct ir3_instruction *last = ir3_instr_create(b, OPC_MOV, 0, 1);
   __ssa_src(last, live, 0);
   array_insert(b, b->keeps, last);
   ir3_instr_add_dep(first, late);
   ir3_instr_add_dep(last, dead);
   ir3_instr_add_dep(last, late);
   ir3_instr_add_dep(last, lock);
   ir3_instr_add_dep(last, live);

   CHECK(ir3_dce(ir, so));
   CHECK(list_is_empty(&dead->node) && list_is_empty(&late->node));
   CHECK(!list_is_empty(&live->node) && !list_is_empty(&lock->node));
   CHECK(!first->deps[0] && !last->deps[0] && !last->deps[1]);
   CHECK(last->deps[2] == lock && last->deps[3] == live);
   CHECK(ssa(first->srcs[0]) == live && ssa(last->srcs[0]) == live);
   CHECK(!ir3_dce(ir, so));
   ralloc_free(so);
   return 0;
}
