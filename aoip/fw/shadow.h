/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* S32 port: included before every file (Makefile, -include). Headers that must be ours come first here, with the same guards:
 * the neighbour in sd16/ is then empty. */
#if !defined SHADOW_H && !defined __ASSEMBLER__
#define SHADOW_H
#include "events.h"
#include "sg.h"
#include "web_state.h"
#if defined(__riscv) || defined(__arm__)
#include "hal.h"
#endif

/* The whole web page is in program flash on the S32, so PAGE_BESIDE is zero. */
#define PAGE_ROM_H
#define PAGE_BESIDE 0
uint32_t page_beside(unsigned i);

#endif
