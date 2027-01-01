/* Included before every host source of a mingw build (build.py, RECOMP_TARGET=mingw): what mingw-w64's headers lack or keep elsewhere. */
#ifndef PLAT_MINGW_PRE_H
#define PLAT_MINGW_PRE_H
#include <io.h>
#include <stdlib.h>
#ifndef _countof
#define _countof(a) (sizeof(a) / sizeof((a)[0]))
#endif
#ifndef MFT_ENUM_FLAG_UNTRUSTED_STOREMFT
#define MFT_ENUM_FLAG_UNTRUSTED_STOREMFT 0x400
#endif
#endif
