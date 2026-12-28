/* number_check.sh: what GCC's checks call in a game built with
   -fsanitize=float-cast-overflow,shift-exponent,integer-divide-by-zero,bounds.
   Each place is reported once, and only where the N64 did another thing than
   the Wii does. */
#include <stdint.h>

extern void SYS_Report(const char *fmt, ...);

struct place { const char *file; uint32_t line, column; };
struct type { uint16_t kind, info; char name[]; };
struct cast { struct place at; const struct type *from, *to; };
struct shift { struct place at; const struct type *what, *count; };
struct division { struct place at; const struct type *type; };
struct index { struct place at; const struct type *array, *index; };

#define BITS(t) (1u << ((t)->info >> 1))

/* An integer as the checks hand it over: itself, or its address when it is
   longer than a register. */
static int64_t number(const struct type *t, uintptr_t v) {
    return BITS(t) > 32 ? *(const int64_t *)v : (t->info & 1) ? (int64_t)(int32_t)v : (int64_t)v;
}

/* A number with a fraction into an integer it does not fit. IDO: a negative
   number (or no number) into an unsigned type gives all ones. */
void __ubsan_handle_float_cast_overflow(struct cast *c, uintptr_t value) {
    double v;

    if (c->at.column == ~0u)
        return;
    if (c->from->info == 32) {
        union { uintptr_t u; float f; } b = { value };
        v = b.f;
    } else {
        v = *(const double *)value;
    }
    if (v == v && (v > -1.0 || c->to->kind != 0 || (c->to->info & 1)))
        return;
    c->at.column = ~0u;
    SYS_Report("NUMBER %s:%u negative into %s: %d/1000\n", c->at.file, (unsigned)c->at.line, c->to->name,
               v != v ? 0x7fffffff : v < -2000000.0 ? -2000000000 : (int)(v * 1000.0));
}

/* A count past the last bit. The N64 takes its low five bits, the Wii six. */
void __ubsan_handle_shift_out_of_bounds(struct shift *s, uintptr_t what, uintptr_t count) {
    int64_t n = number(s->count, count);

    if (s->at.column == ~0u || (BITS(s->what) <= 32 && !(n & 32)))
        return;
    s->at.column = ~0u;
    SYS_Report("NUMBER %s:%u shift of %s by: %d\n", s->at.file, (unsigned)s->at.line, s->what->name, (int)n);
}

/* The N64 stops at a division by zero, the Wii goes on with any number. (Also
   called for the lowest number divided by -1, where they agree.) */
void __ubsan_handle_divrem_overflow(struct division *d, uintptr_t a, uintptr_t b) {
    if (d->at.column == ~0u || d->type->kind != 0 || number(d->type, b) != 0)
        return;
    d->at.column = ~0u;
    SYS_Report("NUMBER %s:%u division by zero of: %d\n", d->at.file, (unsigned)d->at.line, (int)number(d->type, a));
}

/* An index past the end of an array (number_check.sh keeps those of a
   function's own arrays). */
void __ubsan_handle_out_of_bounds(struct index *x, uintptr_t index) {
    if (x->at.column == ~0u)
        return;
    x->at.column = ~0u;
    SYS_Report("NUMBER %s:%u index %d past %s\n", x->at.file, (unsigned)x->at.line, (int)number(x->index, index),
               x->array->name);
}
