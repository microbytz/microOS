/*
** init.c - initialize mruby core
**
** See Copyright Notice in mruby.h
*/

#include <mruby.h>

void mrb_init_symtbl(mrb_state*);
void mrb_init_class(mrb_state*);
void mrb_init_object(mrb_state*);
void mrb_init_kernel(mrb_state*);
void mrb_init_enumerable(mrb_state*);
void mrb_init_symbol(mrb_state*);
void mrb_init_string(mrb_state*);
void mrb_init_exception(mrb_state*);
void mrb_init_proc(mrb_state*);
void mrb_init_array(mrb_state*);
void mrb_init_hash(mrb_state*);
void mrb_init_numeric(mrb_state*);
void mrb_init_range(mrb_state*);
void mrb_init_gc(mrb_state*);
void mrb_init_math(mrb_state*);
void mrb_init_version(mrb_state*);
void mrb_init_mrblib(mrb_state*);

void
mrb_init_core(mrb_state *mrb)
{
  mrb_init_symtbl(mrb);
  mrb_gc_arena_restore(mrb, 0);

  mrb_init_class(mrb);
  mrb_gc_arena_restore(mrb, 0);

  mrb_init_object(mrb);
  mrb_gc_arena_restore(mrb, 0);

  mrb_init_kernel(mrb);
  mrb_gc_arena_restore(mrb, 0);

  mrb_init_enumerable(mrb);
  mrb_gc_arena_restore(mrb, 0);

  mrb_init_symbol(mrb);
  mrb_gc_arena_restore(mrb, 0);

  mrb_init_string(mrb);
  mrb_gc_arena_restore(mrb, 0);

  mrb_init_exception(mrb);
  mrb_gc_arena_restore(mrb, 0);

  mrb_init_proc(mrb);
  mrb_gc_arena_restore(mrb, 0);

  mrb_init_array(mrb);
  mrb_gc_arena_restore(mrb, 0);

  mrb_init_hash(mrb);
  mrb_gc_arena_restore(mrb, 0);

  mrb_init_numeric(mrb);
  mrb_gc_arena_restore(mrb, 0);

  mrb_init_range(mrb);
  mrb_gc_arena_restore(mrb, 0);

  mrb_init_gc(mrb);
  mrb_gc_arena_restore(mrb, 0);

  mrb_init_version(mrb);
  mrb_gc_arena_restore(mrb, 0);

  mrb_init_mrblib(mrb);
  mrb_gc_arena_restore(mrb, 0);
}
