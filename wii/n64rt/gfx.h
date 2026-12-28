/* N64-side graphics entry points (shared between shim and interpreter). */
#ifndef N64RT_GFX_H
#define N64RT_GFX_H

#include <ultra64.h>

/* Interpret one display list (a complete graphics task). */
void n64rt_gfx_run(Gfx *list);
/* Which microcode the next display list is written for. Their command
   numbers overlap. */
#define N64RT_UCODE_F3DEX2 0 /* 3D */
#define N64RT_UCODE_S2DEX 1  /* sprites and backgrounds */
#define N64RT_UCODE_F3DEX 2  /* F3DEX 1.x and F3DLX: the older 3D command format */
#define N64RT_UCODE_FAST3D 3 /* Fast3D, the first microcode: F3DEX 1.x's commands with
                                another vertex load and triangle encoding */
#define N64RT_UCODE_F3DDKR 4 /* Rare's Fast3D for Diddy Kong Racing: its own vertex
                                format, triangle lists in memory, matrix slots */
#define N64RT_UCODE_F3DPD 5  /* Rare's Fast3D for Perfect Dark: 12-byte vertices with
                                colours from a table (G_COL), four triangles per
                                command (G_TRI4) */
#define N64RT_UCODE_F3DTRI4 6  /* Rare's other Fast3D: Fast3D's own vertices,
                                and Perfect Dark's G_TRI4 */
void n64rt_gfx_set_microcode(int ucode);
/* The task that just ran asked for a buffer swap: present the frame. */
/* `wait`: wait for the GPU to finish the frame first (hang detection). The
   copy is queued after the frame's draws either way. */
int n64rt_gfx_is_repeat(const void *fb, unsigned int tasks);
void n64rt_gfx_swap(int wait);
/* The game presents this frame buffer (osViSwapBuffer). A task that draws
   into any other colour image is drawing a picture for later use (Dr. Mario
   64 draws its game backgrounds once, then uses them as a texture): what it
   drew is read back into that memory when the task ends. */
void n64rt_gfx_note_framebuffer(const void *fb);
/* Set by the OS layer: a task starts on another frame than the last task's
   while that one is not copied out yet (gfx_f3dex2.c, G_SETCIMG). */
extern void (*n64rt_gfx_frame_unshown)(void);

#endif
