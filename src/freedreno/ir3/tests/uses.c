/* SPDX-License-Identifier: MIT */
#include <stdio.h>

#include "ir3.h"
#include "ir3_shader.h"

#define CHECK(expr) do { if (!(expr)) { \
   fprintf(stderr, "failed: %s\n", #expr); return 1; \
} } while (0)

static struct ir3_instruction *
make_add(struct ir3_block *b)
{
   struct ir3_instruction *add = ir3_instr_create(b, OPC_ADD_F, 1, 2);
   __ssa_dst(add)->wrmask = 1;
   ir3_src_create(add, 0, IR3_REG_IMMED);
   ir3_src_create(add, 0, IR3_REG_IMMED);
   return add;
}

static struct ir3_instruction *
make_mov(struct ir3_block *b, struct ir3_instruction *src)
{
   struct ir3_instruction *mov = ir3_instr_create(b, OPC_MOV, 1, 1);
   __ssa_dst(mov)->wrmask = 1;
   __ssa_src(mov, src, 0);
   mov->cat1.src_type = TYPE_F32;
   mov->cat1.dst_type = TYPE_F16;
   mov->cat1.round = ROUND_ZERO;
   mov->dsts[0]->flags |= IR3_REG_HALF;
   return mov;
}

int
main(void)
{
   struct ir3_shader_variant *so = rzalloc(NULL, struct ir3_shader_variant);
   so->type = MESA_SHADER_FRAGMENT;
   struct ir3 *ir = ir3_create(NULL, so);
   struct ir3_block *b = ir3_block_create(ir);
   list_addtail(&b->node, &ir->block_list);
   struct ir3_instruction *add = make_add(b);
   CHECK(!ir3_cf(ir, so));
   CHECK(!ir3_shared_fold(ir));
   CHECK(!ir3_lower_shared_phis(ir));

   /* A non-conversion consumer seen before the MOV vetoes narrowing. */
   struct ir3_instruction *other = ir3_instr_create(b, OPC_MUL_F, 1, 2);
   __ssa_dst(other)->wrmask = 1;
   __ssa_src(other, add, 0);
   __ssa_src(other, add, 0);
   struct ir3_instruction *a = make_mov(b, add);
   struct ir3_instruction *c = make_mov(b, add);
   CHECK(!ir3_cf(ir, so) && !is_half(add));
   ir3_instr_remove(other);

   /* A forward reference, two real users, and an ordering dependency. */
   ir3_instr_move_before(a, add);
   struct ir3_instruction *ordered = make_add(b);
   ir3_instr_add_dep(ordered, add);
   CHECK(ir3_cf(ir, so) && is_half(add));
   CHECK(a->cat1.src_type == TYPE_F16 && c->cat1.src_type == TYPE_F16);
   CHECK(!ir3_cf(ir, so));

   /* Shared folding must find a second user and redirect it to a copy. */
   struct ir3_instruction *shared = make_add(b);
   shared->dsts[0]->flags |= IR3_REG_SHARED;
   struct ir3_instruction *mov = make_mov(b, shared);
   mov->dsts[0]->flags &= ~IR3_REG_HALF;
   mov->cat1.dst_type = TYPE_F32;
   struct ir3_instruction *user = ir3_instr_create(b, OPC_MUL_F, 1, 2);
   __ssa_dst(user)->wrmask = 1;
   __ssa_src(user, shared, 0);
   ir3_src_create(user, 0, IR3_REG_IMMED);
   CHECK(ir3_shared_fold(ir));
   CHECK(!is_shared(shared) && ssa(mov->srcs[0]) == shared);
   struct ir3_instruction *copy = ssa(user->srcs[0]);
   CHECK(copy && copy != shared && is_shared(copy));
   CHECK(ssa(copy->srcs[0]) == shared);

   /* Only the extra physical predecessor forces the shared phi to be
    * lowered. Its logical input and user both need a new MOV.
    */
   struct ir3_block *join = ir3_block_create(ir);
   struct ir3_block *extra = ir3_block_create(ir);
   list_addtail(&extra->node, &ir->block_list);
   list_addtail(&join->node, &ir->block_list);
   b->successors[0] = join;
   ir3_block_add_predecessor(join, b);
   ir3_block_link_physical(b, join);
   struct ir3_instruction *phi = ir3_instr_create(join, OPC_META_PHI, 1, 1);
   __ssa_dst(phi)->flags |= IR3_REG_SHARED;
   __ssa_src(phi, copy, 0);
   struct ir3_instruction *consumer = make_mov(join, phi);
   CHECK(!ir3_lower_shared_phis(ir) && is_shared(phi));
   ir3_block_link_physical(extra, join);
   CHECK(ir3_lower_shared_phis(ir) && !is_shared(phi));
   struct ir3_instruction *in = ssa(phi->srcs[0]);
   struct ir3_instruction *out = ssa(consumer->srcs[0]);
   CHECK(in && in->opc == OPC_MOV && ssa(in->srcs[0]) == copy);
   CHECK(out && out->opc == OPC_MOV && is_shared(out));
   CHECK(ssa(out->srcs[0]) == phi);
   CHECK(!ir3_lower_shared_phis(ir));
   ralloc_free(so);
   return 0;
}
