/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Gree G0245D (MSM8996 v3) early boot progress markers.
 *
 * Debug only, see drivers/soc/qcom/gree_efb.c.
 */
#ifndef _LINUX_GREE_EFB_H
#define _LINUX_GREE_EFB_H

#include <linux/types.h>

#ifdef CONFIG_GREE_EARLY_FB

void gree_efb_mark(int stage);
void gree_efb_mark_early(int stage);
void gree_efb_init_early(void);
void gree_efb_linear_ready(void);
void gree_efb_dump_bits(int row, u32 val);
void gree_efb_tick(void);
void gree_efb_dt_result(phys_addr_t phys, u32 magic);
void gree_efb_dbg_mark(int slot, u64 val, u64 extra);

#else /* !CONFIG_GREE_EARLY_FB */

static inline void gree_efb_mark(int stage) { }
static inline void gree_efb_mark_early(int stage) { }
static inline void gree_efb_init_early(void) { }
static inline void gree_efb_linear_ready(void) { }
static inline void gree_efb_dump_bits(int row, u32 val) { }
static inline void gree_efb_tick(void) { }
static inline void gree_efb_dt_result(phys_addr_t phys, u32 magic) { }
static inline void gree_efb_dbg_mark(int slot, u64 val, u64 extra) { }

#endif /* CONFIG_GREE_EARLY_FB */

#endif /* _LINUX_GREE_EFB_H */
