/* Scooby-Doo! Classic Creep Capers: the decomp's names for libultra's
   functions, and the runtime's (libultra's own). Included before every file of
   the game (Makefile). The arguments and the structures are the same
   (NOTES.md), so the game's own prototypes then declare libultra's functions. */
#ifndef SCOOBY_OS_NAMES_H
#define SCOOBY_OS_NAMES_H

/* Threads, messages, time */
#define initialize_thread osCreateThread
#define start_thread osStartThread
#define destroy_system_thread osDestroyThread
#define get_thread_priority osGetThreadPri
#define set_thread_priority osSetThreadPri
#define yield_running_thread osYieldThread
#define create_message_queue osCreateMesgQueue
#define send_message osSendMesg
#define jam_message osJamMesg
#define receive_message osRecvMesg
#define register_event osSetEventMesg
#define read_system_time osGetTime
#define schedule_timer osSetTimer
#define read_count osGetCount
#define change_interrupt_mask osSetIntMask

/* Video */
#define create_video_manager osCreateViManager
#define vi_select_mode osViSetMode
#define vi_set_features osViSetSpecialFeatures
#define vi_set_vertical_scale osViSetYScale
#define set_video_blackout osViBlack
#define vi_schedule_retrace osViSetEvent
#define vi_queue_framebuffer osViSwapBuffer
#define current_framebuffer osViGetCurrentFramebuffer
#define pending_framebuffer osViGetNextFramebuffer

/* RSP tasks, cartridge, caches */
#define prepare_signal_task osSpTaskLoad
#define resume_signal_processor osSpTaskStartGo
#define request_task_yield osSpTaskYield
#define task_yielded osSpTaskYielded
#define pi_initialize_manager osCreatePiManager
#define pi_initialize_cartridge osCartRomInit
#define submit_pi_dma osPiStartDma
#define pi_submit_request osEPiStartDma
#define invalidate_data_cache osInvalDCache
#define invalidate_instruction_cache osInvalICache
#define write_back_data_cache osWritebackDCache
#define write_back_all_data_cache osWritebackDCacheAll
#define guest_physical_address osVirtualToPhysical

/* Controllers and what is plugged into them. The Controller Pak's file system
   (os_pak's pfs_*) stays the game's own C, on contpak.c's block reads and
   writes. */
#define initialize_controller_ports osContInit
#define set_pad_count osContSetCh
#define request_pad_read osContStartReadData
#define parse_pad_input osContGetReadData
#define request_pad_query osContStartQuery
#define read_pad_status osContGetQuery
#define rumble_initialize osMotorInit
#define rumble_send __osMotorAccess
#define pfs_read_block __osContRamRead
#define pfs_write_block __osContRamWrite
#define pfs_status __osPfsGetStatus
#define pfs_detect_devices osPfsIsPlug
#define acquire_serial_lock __osSiGetAccess
#define release_serial_lock __osSiRelAccess

/* Audio interface and synthesizer (libmus on n_audio: audio_naudio.c) */
#define ai_status osAiGetStatus
#define ai_buffer_length osAiGetLength
#define queue_ai_buffer osAiSetNextBuffer
#define build_mixer_frame alAudioFrame
#define attach_mixer_player n_alSynAddPlayer
#define allocate_mixer_voice n_alSynAllocVoice
#define start_mixer_voice n_alSynStartVoice
#define stop_mixer_voice n_alSynStopVoice
#define set_voice_volume n_alSynSetVol
#define set_voice_pan n_alSynSetPan
#define set_voice_effect_mix n_alSynSetFXMix
#define set_voice_pitch n_alSynSetPitch
#define initialize_audio_heap alHeapInit
#define allocate_audio_block alHeapDBAlloc
#define insert_audio_link alLink
#define remove_audio_link alUnlink

#endif
