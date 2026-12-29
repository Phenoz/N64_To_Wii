/* Donald Duck: the decomp's names for libultra's functions, and the runtime's
   (libultra's own). Included before every file of the game (Makefile). The
   arguments and the structures are the same (NOTES.md), so the game's own
   prototypes then declare libultra's functions. */
#ifndef DDGQ_OS_NAMES_H
#define DDGQ_OS_NAMES_H

/* Threads, messages, time */
#define os_create_thread osCreateThread
#define os_start_thread osStartThread
#define os_destroy_thread osDestroyThread
#define os_thread_id osGetThreadId
#define os_thread_priority osGetThreadPri
#define os_set_thread_priority osSetThreadPri
#define os_yield osYieldThread
#define os_create_message_queue osCreateMesgQueue
#define os_send_message osSendMesg
#define os_jam_message osJamMesg
#define os_receive_message osRecvMesg
#define os_set_event_message osSetEventMesg
#define os_get_time osGetTime
#define os_set_time osSetTime
#define os_set_timer osSetTimer
#define os_read_count osGetCount
#define os_set_interrupt_mask osSetIntMask

/* Video */
#define os_create_video_manager osCreateViManager
#define os_set_video_mode osViSetMode
#define os_video_features osViSetSpecialFeatures
#define os_set_video_y_scale osViSetYScale
#define os_video_black osViBlack
#define os_set_retrace_message osViSetEvent
#define os_swap_buffer ddgq_swap_buffer /* ddgq_stubs.c: pictures the processor painted */
#define os_current_framebuffer osViGetCurrentFramebuffer

/* RSP tasks, cartridge, caches */
#define os_task_load osSpTaskLoad
#define os_task_start osSpTaskStartGo
#define os_task_yield osSpTaskYield
#define os_task_yielded osSpTaskYielded
#define os_create_pi_manager osCreatePiManager
#define os_pi_dma osPiStartDma
#define os_invalidate_dcache osInvalDCache
#define os_invalidate_icache osInvalICache
#define os_writeback_dcache osWritebackDCache
#ifdef DDGQ_NO_PAINT /* the files that only hand data to the RSP (Makefile) */
#define os_writeback_dcache_all osWritebackDCacheAll
#else
#define os_writeback_dcache_all ddgq_painted
#endif
#define os_virtual_to_physical osVirtualToPhysical

/* Controllers and what is plugged into them. The Controller Pak's file
   system (os_pfs) stays the game's own C, on contpak.c's block reads and
   writes. */
#define os_start_query osContStartQuery
#define os_get_query osContGetQuery
#define os_start_pad_read osContStartReadData
#define os_get_pad osContGetReadData
#define os_reset_controllers osContReset
#define os_init_controllers osContInit
#define os_set_cont_ports osContSetCh
#define os_motor_init osMotorInit
#define os_pak_read __osContRamRead
#define os_pak_write __osContRamWrite
#define os_pak_status __osPfsGetStatus
#define os_pak_detect osPfsIsPlug
#define os_si_lock __osSiGetAccess
#define os_si_unlock __osSiRelAccess

/* Audio interface and synthesizer (libaudio's alSyn*, audio_naudio.c) */
#define os_set_audio_frequency osAiSetFrequency
#define os_queue_audio_buffer osAiSetNextBuffer
#define os_audio_length osAiGetLength
#define audio_render alAudioFrame
#define audio_heap_alloc alHeapDBAlloc
#define audio_heap_setup alHeapInit
#define audio_link alLink
#define audio_unlink alUnlink
#define synth_add_client alSynAddPlayer
#define synth_remove_client alSynRemovePlayer
#define synth_allocate_voice alSynAllocVoice
#define synth_free_voice alSynFreeVoice
#define synth_start_voice alSynStartVoiceParams
#define synth_stop_voice alSynStopVoice
#define synth_set_pitch alSynSetPitch
#define synth_set_volume alSynSetVol
#define synth_set_pan alSynSetPan
#define synth_set_mix alSynSetFXMix
#define synth_set_priority alSynSetPriority

/* The port's own (ddgq_stubs.c): the game's clock on a Wii. */
extern void ddgq_wait_step(int ms);
extern void ddgq_clock_tick(int step, int demo);
extern int ddgq_frame_due;
extern float ddgq_frames;
extern int ddgq_test_poked(unsigned int address, unsigned int instruction);

#endif
