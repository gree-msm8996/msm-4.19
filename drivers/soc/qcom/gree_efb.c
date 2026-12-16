// SPDX-License-Identifier: GPL-2.0
/*
 * Early boot progress markers for the Gree G0245D (MSM8996 v3).
 *
 * This board has no accessible UART and its USB is dead as soon as the kernel
 * stops servicing it, so an early hang is completely silent.  LK leaves the
 * MDP scanning out a 1080x1920 RGBA buffer at 0x83401000 (cont-splash) and
 * nothing in a disabled-mdss kernel touches it, so that buffer doubles as a
 * display we can write to from the very first C code.
 *
 * Protocol, read top to bottom on a photo of the panel:
 *   - the whole screen is cleared to black on the first call, so "still the LK
 *     picture" versus "kernel reached setup_arch()" is unambiguous;
 *   - gree_efb_mark_early()/gree_efb_mark() paint a full width white band at
 *     row stage * 32;
 *   - gree_efb_tick() grows a white bar (rows 1000..1040) one column per
 *     initcall, so initcall progress is readable as a bar length.
 *
 * Before paging_init() the linear map does not cover RAM yet, so the buffer is
 * reached through early_ioremap() (stage marks 0..2 only, __init context).
 * Afterwards it is normal memory and __va() plus an explicit cache clean to
 * the point of coherency is used, because MDP reads DRAM directly.
 *
 * Debug only, enable with CONFIG_GREE_EARLY_FB.
 */

#include <linux/gree_efb.h>
#include <linux/sched.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/types.h>

#include <asm/cacheflush.h>
#include <asm/early_ioremap.h>

#define EFB_PBASE	0x83401000UL
#define EFB_WIDTH	1080
#define EFB_HEIGHT	1920
#define EFB_BPP		4
#define EFB_STRIDE	(EFB_WIDTH * EFB_BPP)

#define EFB_STAGE_STEP	32
#define EFB_STAGE_H	20
#define EFB_TICK_ROW	1000
#define EFB_TICK_H	40

/* early_ioremap() only has a handful of small fixmap slots */
#define EFB_CHUNK	(64 * 1024)

static bool efb_linear;
static void __iomem *efb_base;	/* framebuffer 是 no-map，只能 ioremap */

/* bring-up 期关闭 fixmap(btmaps) 早期绘制路径：见 docs/08 第 13 节 */
#define GREE_EFB_NO_EARLY 1

/*
 * Paint [row, row + h) with byte value val through the linear map.
 * val 0xff is opaque white in a8b8g8r8, val 0x00 is opaque black.
 */
static void efb_band_linear(int row, int h, u8 val)
{
	size_t off = (size_t)row * EFB_STRIDE;
	size_t len = (size_t)h * EFB_STRIDE;
	void *va = (void __force *)(efb_base + off);

	memset(va, val, len);
	__clean_dcache_area_poc(va, len);
}

/*
 * Same, but for the pre-paging_init() window where only early_ioremap() can
 * reach RAM.  __init context only.
 */
static void __init efb_band_early(int row, int h, u8 val)
{
#ifdef GREE_EFB_NO_EARLY
	return;
#endif
	size_t off = (size_t)row * EFB_STRIDE;
	size_t len = (size_t)h * EFB_STRIDE;
	size_t done;
	void __iomem *p;

	for (done = 0; done < len; done += EFB_CHUNK) {
		size_t n = min_t(size_t, EFB_CHUNK, len - done);

		p = early_ioremap(EFB_PBASE + off + done, n);
		if (!p)
			return;
		memset_io(p, val, n);
		/* the fixmap mapping may be cacheable: push the lines out so MDP,
		 * which reads DRAM directly, actually sees them */
		__clean_dcache_area_poc((void __force *)p, n);
		early_iounmap(p, n);
	}
}

static bool efb_row_ok(int row, int h)
{
	return row >= 0 && h > 0 && row + h <= EFB_HEIGHT;
}

/* Fill one horizontal run [x, x + w) of h rows.  Linear map version. */
static void efb_rect_linear(int row, int h, int x, int w, u8 val)
{
	int r;

	for (r = 0; r < h; r++) {
		u8 *p = (u8 __force *)efb_base +
			(size_t)(row + r) * EFB_STRIDE + (size_t)x * EFB_BPP;

		memset(p, val, (size_t)w * EFB_BPP);
	}
	__clean_dcache_area_poc((void __force *)efb_base +
				(size_t)row * EFB_STRIDE,
				(size_t)h * EFB_STRIDE);
}

static void __init efb_rect_early(int row, int h, int x, int w, u8 val)
{
#ifdef GREE_EFB_NO_EARLY
	return;
#endif
	int r0, r;

	for (r0 = 0; r0 < h; r0 += 8) {
		int nr = min(8, h - r0);
		size_t len = (size_t)nr * EFB_STRIDE;
		void __iomem *p;

		p = early_ioremap(EFB_PBASE + (size_t)(row + r0) * EFB_STRIDE, len);
		if (!p)
			return;
		for (r = 0; r < nr; r++)
			memset_io(p + (size_t)r * EFB_STRIDE + (size_t)x * EFB_BPP,
				  val, (size_t)w * EFB_BPP);
		__clean_dcache_area_poc((void __force *)p, len);
		early_iounmap(p, len);
	}
}

/*
 * Text output on the early framebuffer: 5x7 font blown up 18x.  Three lines
 *
 *	P<8 hex>   physical address of the device tree LK handed us
 *	M<8 hex>   the first word read there (FDT magic if all is well)
 *	S<2 digit> stage number
 *
 * are drawn on every mark, so one photo tells both where we stopped and what
 * the bootloader actually passed.
 */
#define FONT_SC		18
#define FONT_ADV	(6 * FONT_SC)
#define LINE_H		150
#define LINE_Y0		470
#define LINE_X		40
#define BIT_Y		120
#define BIT_SZ		160
#define BIT_X		20
#define BIT_STEP	200

static const u8 g_ch_S[5] = { 0x26, 0x49, 0x49, 0x49, 0x32 };
static const u8 g_ch_P[5] = { 0x7f, 0x09, 0x09, 0x09, 0x06 };
static const u8 g_ch_M[5] = { 0x7f, 0x02, 0x0c, 0x02, 0x7f };
static const u8 g_ch_A[5] = { 0x7c, 0x12, 0x11, 0x12, 0x7c };
static const u8 g_ch_B[5] = { 0x7f, 0x49, 0x49, 0x49, 0x36 };
static const u8 g_ch_C[5] = { 0x3e, 0x41, 0x41, 0x41, 0x22 };
static const u8 g_ch_D[5] = { 0x7f, 0x41, 0x41, 0x22, 0x1c };
static const u8 g_ch_E[5] = { 0x7f, 0x49, 0x49, 0x49, 0x41 };
static const u8 g_ch_F[5] = { 0x7f, 0x09, 0x09, 0x09, 0x01 };
static const u8 g_ch_X[5] = { 0x63, 0x14, 0x08, 0x14, 0x63 };
static const u8 g_ch_dig[10][5] = {
	{ 0x3e, 0x51, 0x49, 0x45, 0x3e },	/* 0 */
	{ 0x00, 0x42, 0x7f, 0x40, 0x00 },	/* 1 */
	{ 0x42, 0x61, 0x51, 0x49, 0x46 },	/* 2 */
	{ 0x21, 0x41, 0x45, 0x4b, 0x31 },	/* 3 */
	{ 0x18, 0x14, 0x12, 0x7f, 0x10 },	/* 4 */
	{ 0x27, 0x45, 0x45, 0x45, 0x39 },	/* 5 */
	{ 0x3c, 0x4a, 0x49, 0x49, 0x30 },	/* 6 */
	{ 0x01, 0x71, 0x09, 0x05, 0x03 },	/* 7 */
	{ 0x36, 0x49, 0x49, 0x49, 0x36 },	/* 8 */
	{ 0x06, 0x49, 0x49, 0x29, 0x1e },	/* 9 */
};

/* what the bootloader handed us, for the text dump above */
phys_addr_t gree_efb_dt_phys;
u32 gree_efb_dt_magic;

static const u8 *efb_glyph(char c)
{
	if (c >= '0' && c <= '9')
		return g_ch_dig[c - '0'];
	switch (c) {
	case 'P': return g_ch_P;
	case 'M': return g_ch_M;
	case 'S': return g_ch_S;
	case 'A': return g_ch_A;
	case 'B': return g_ch_B;
	case 'C': return g_ch_C;
	case 'D': return g_ch_D;
	case 'E': return g_ch_E;
	case 'F': return g_ch_F;
	case 'X': return g_ch_X;
	}
	return NULL;
}

static int efb_hex(char *buf, u32 v)
{
	int i;

	for (i = 0; i < 8; i++) {
		u32 nib = (v >> (28 - 4 * i)) & 0xf;

		buf[i] = nib < 10 ? '0' + nib : 'A' + nib - 10;
	}
	buf[8] = 0;
	return 8;
}

static void __init efb_text_early(int line, const char *s)
{
#ifdef GREE_EFB_NO_EARLY
	return;
#endif
	int y = LINE_Y0 + line * LINE_H;
	int x = LINE_X;
	int n = 0, c, r;
	const char *q;

	for (q = s; *q; q++)
		n++;
	efb_rect_early(y - 8, 7 * FONT_SC + 16, x - 8,
		       n * FONT_ADV + 16, 0x00);
	for (q = s; *q; q++, x += FONT_ADV) {
		const u8 *g = efb_glyph(*q);

		if (!g)
			continue;
		for (c = 0; c < 5; c++)
			for (r = 0; r < 7; r++)
				if ((g[c] >> r) & 1)
					efb_rect_early(y + r * FONT_SC, FONT_SC,
						       x + c * FONT_SC, FONT_SC, 0xff);
	}
}

static void efb_text_linear(int line, const char *s)
{
	int y = LINE_Y0 + line * LINE_H;
	int x = LINE_X;
	int n = 0, c, r;
	const char *q;

	for (q = s; *q; q++)
		n++;
	efb_rect_linear(y - 8, 7 * FONT_SC + 16, x - 8,
		       n * FONT_ADV + 16, 0x00);
	for (q = s; *q; q++, x += FONT_ADV) {
		const u8 *g = efb_glyph(*q);

		if (!g)
			continue;
		for (c = 0; c < 5; c++)
			for (r = 0; r < 7; r++)
				if ((g[c] >> r) & 1)
					efb_rect_linear(y + r * FONT_SC, FONT_SC,
						       x + c * FONT_SC, FONT_SC, 0xff);
	}
}

static void efb_stage_lines(int stage, char *l0, char *l1, char *l2)
{
	char hx[9];
	int v = stage < 0 ? 0 : (stage > 99 ? 99 : stage);

	l0[0] = 'P';
	efb_hex(hx, (u32)gree_efb_dt_phys);
	l0[1] = hx[0]; l0[2] = hx[1]; l0[3] = hx[2]; l0[4] = hx[3];
	l0[5] = hx[4]; l0[6] = hx[5]; l0[7] = hx[6]; l0[8] = hx[7];
	l0[9] = 0;

	l1[0] = 'M';
	efb_hex(hx, gree_efb_dt_magic);
	l1[1] = hx[0]; l1[2] = hx[1]; l1[3] = hx[2]; l1[4] = hx[3];
	l1[5] = hx[4]; l1[6] = hx[5]; l1[7] = hx[6]; l1[8] = hx[7];
	l1[9] = 0;

	l2[0] = 'S';
	l2[1] = '0' + v / 10;
	l2[2] = '0' + v % 10;
	l2[3] = 0;
}

static void __init efb_stage_early(int stage)
{
	static char l0[10], l1[10], l2[4];
	int v = stage < 0 ? 0 : stage;
	int i;

	/* five big blocks = bits 0..4 of the stage, left to right */
	efb_rect_early(BIT_Y - 20, BIT_SZ + 40, 0, 5 * BIT_STEP + BIT_SZ + 20, 0x00);
	for (i = 0; i < 5; i++)
		if (v & (1 << i))
			efb_rect_early(BIT_Y, BIT_SZ, BIT_X + i * BIT_STEP,
				       BIT_SZ, 0xff);

	efb_stage_lines(stage, l0, l1, l2);
	efb_text_early(0, l0);
	efb_text_early(1, l1);
	efb_text_early(2, l2);
}

static void efb_stage_linear(int stage)
{
	static char l0[10], l1[10], l2[4];
	int v = stage < 0 ? 0 : stage;
	int i;

	efb_rect_linear(BIT_Y - 20, BIT_SZ + 40, 0, 5 * BIT_STEP + BIT_SZ + 20, 0x00);
	for (i = 0; i < 5; i++)
		if (v & (1 << i))
			efb_rect_linear(BIT_Y, BIT_SZ, BIT_X + i * BIT_STEP,
					BIT_SZ, 0xff);

	efb_stage_lines(stage, l0, l1, l2);
	efb_text_linear(0, l0);
	efb_text_linear(1, l1);
	efb_text_linear(2, l2);
}

/*
 * Called from the device tree probe: remember what LK passed and what the first
 * word there really is, so the next mark paints it.
 */
void __init gree_efb_dt_result(phys_addr_t phys, u32 magic)
{
	gree_efb_dt_phys = phys;
	gree_efb_dt_magic = magic;
}
void __init gree_efb_mark_early(int stage)
{
	if (stage < 0 || stage > 60 || !efb_row_ok(stage * EFB_STAGE_STEP, EFB_STAGE_H))
		return;

	efb_band_early(stage * EFB_STAGE_STEP, EFB_STAGE_H, 0xff);
	efb_stage_early(stage);
}

void gree_efb_mark(int stage)
{
	gree_efb_dbg_mark(103, (u64)stage, ((u64)smp_processor_id() << 32) | (u32)jiffies);
	if (!efb_linear || stage < 0 || stage > 60)
		return;
	if (!efb_row_ok(stage * EFB_STAGE_STEP, EFB_STAGE_H))
		return;

	efb_band_linear(stage * EFB_STAGE_STEP, EFB_STAGE_H, 0xff);
	gree_efb_dbg_mark(104, (u64)stage, ((u64)smp_processor_id() << 32) | (u32)jiffies);
	efb_stage_linear(stage);
	gree_efb_dbg_mark(105, (u64)stage, ((u64)smp_processor_id() << 32) | (u32)jiffies);
}

/*
 * Called right after early_ioremap_init().  Clears the LK splash so that the
 * panel content itself tells whether the kernel got this far.
 */
void __init gree_efb_init_early(void)
{
	int row;

	for (row = 0; row < EFB_HEIGHT; row += 64)
		efb_band_early(row, 64, 0x00);

	gree_efb_mark_early(0);
}

/*
 * Called once the linear map is up, right after paging_init().
 */
void __init gree_efb_linear_ready(void)
{
	/*
	 * 阶段一必须用线性映射：本函数在 setup_arch() 内、slab 尚未初始化，
	 * ioremap_cache() 会在 kmem_cache_alloc_trace 里炸掉。
	 * 前提是 dts 的 splash 节点没有 no-map（见 g0245d dts 注释）。
	 */
	efb_base = (void __iomem *)__va(EFB_PBASE);
	efb_linear = true;
}

void gree_efb_tick(void)
{
	static unsigned int col;
	gree_efb_dbg_mark(60, (u64)jiffies, ((u64)smp_processor_id() << 32));
	size_t off = (size_t)EFB_TICK_ROW * EFB_STRIDE;
	u32 *p;
	int row;

	if (!efb_linear || col >= EFB_WIDTH)
		return;

	p = (u32 __force *)(efb_base + off);
	for (row = 0; row < EFB_TICK_H; row++)
		p[col + (row * EFB_WIDTH)] = 0xffffffff;

	__clean_dcache_area_poc(p, (size_t)EFB_TICK_H * EFB_STRIDE);

	col++;
}

/*
 * Paint a 32 bit binary value as 32 white blocks of 32x40 pixels, MSB on the
 * left, at the given row.  __init context only.
 */
void __init gree_efb_dump_bits(int row, u32 val)
{
	const int blk = 32;
	const int h = 40;
	void __iomem *p;
	size_t off;
	int i, r, rr;

	if (!efb_row_ok(row, h))
		return;

	for (r = 0; r < h; r += 8) {
		off = (size_t)(row + r) * EFB_STRIDE;
		p = early_ioremap(EFB_PBASE + off, (size_t)8 * EFB_STRIDE);
		if (!p)
			return;
		for (i = 0; i < 32; i++) {
			if (!((val >> (31 - i)) & 1))
				continue;
			for (rr = 0; rr < 8; rr++)
				memset_io(p + (size_t)rr * EFB_STRIDE +
					  (size_t)i * blk * EFB_BPP,
					  0xff, (size_t)blk * EFB_BPP);
		}
		__clean_dcache_area_poc((void __force *)p, (size_t)8 * EFB_STRIDE);
		early_iounmap(p, (size_t)8 * EFB_STRIDE);
	}
}


struct gree_dbg_mark {
	u64 val;
	u64 extra;
	u64 task;
};

struct gree_dbg_mark gree_dbg_marks[128] __aligned(64);

void gree_efb_dbg_mark(int slot, u64 val, u64 extra)
{
	if (slot < 0 || slot >= 128)
		return;
	gree_dbg_marks[slot].val = val;
	gree_dbg_marks[slot].extra = extra;
	gree_dbg_marks[slot].task = (u64)(unsigned long)current;
	__clean_dcache_area_poc(&gree_dbg_marks[slot], sizeof(gree_dbg_marks[slot]));
}
