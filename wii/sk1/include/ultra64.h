/* Snowboard Kids' decomp has no ultra64.h (its sources include the PR/
   headers directly). The runtime includes this one, made of the same
   headers in the order libultra's own ultra64.h uses. */
#ifndef SK1_ULTRA64_H
#define SK1_ULTRA64_H
#include <PR/ultratypes.h>
#include <PR/rcp.h>
#include <PR/os.h>
#include <PR/region.h>
#include <PR/rmon.h>
#include <PR/sptask.h>
#include <PR/mbi.h>
#include <PR/libaudio.h>
#include <PR/gu.h>
#include <PR/ramrom.h>
#include <PR/sp.h>
#include <PR/ucode.h>
#include <PR/ultraerror.h>
#include <PR/ultralog.h>
#endif
