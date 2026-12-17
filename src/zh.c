/** \file
 * 卡上汉化数据（zh.bin）的加载、翻译查表与中文字模绘制。
 *
 * 关键设计（之前崩溃的教训）：
 *   - **绝不在绘制路径里做文件 IO**：ML 的 bmp_printf 常在 BMP_LOCK 里调用，
 *     在里面读卡会死锁 → 屏幕变黑、只能拔电池。
 *     所以用后台任务（TASK_CREATE）预加载；加载失败就保持英文。
 *   - 数据文件做严格校验（magic/大小/偏移范围），任何异常都回退英文，绝不越界。
 *
 * 数据文件：ML/ZH/ZH.BIN（由 make_zh_bin.py 生成）
 */
#include "dryos.h"
#include "bmp.h"
#include "tasks.h"
#include "fio-ml.h"
#include "zh.h"

#define ZH_MAGIC 0x5A483031u   /* 'ZH01' */
#define ZH_MAX_TIERS 4
#define ZH_MAX_BYTES (2 * 1024 * 1024)

static uint8_t* zh_data = 0;
static uint32_t zh_size = 0;
static int zh_ready = 0;

static uint32_t zh_n_cp = 0, zh_cp_off = 0;
static uint32_t zh_n_tr = 0, zh_tr_off = 0, zh_blob_off = 0;
static uint32_t zh_tier_off[ZH_MAX_TIERS] = {0};
static uint8_t  zh_tier_w[ZH_MAX_TIERS] = {0};
static uint8_t  zh_tier_h[ZH_MAX_TIERS] = {0};
static uint16_t zh_tier_stride[ZH_MAX_TIERS] = {0};

static inline uint32_t rd32(uint32_t off)
{
    const uint8_t* p = zh_data + off;
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline const char* str_at(uint32_t off)
{
    return (const char*)(zh_data + off);
}

/** 偏移是否安全落在文件内（size 由调用方传入，校验时 zh_size 还没赋值） */
static int off_ok(uint32_t size, uint32_t off, uint32_t need)
{
    return off < size && need <= size && off + need <= size;
}

/** 打开 ML/ZH/ZH.BIN 并加载；失败返回 0（保持英文） */
int zh_init(void)
{
    if (zh_ready) return 1;


    static const char* names[] = {
        "ML/ZH/ZH.BIN", "ML/zh/zh.bin", "ML/Zh/Zh.bin", "ML/zh/ZH.BIN", "ML/ZH/zh.bin"
    };
    FILE* f = 0;
    const char* fname = 0;
    for (unsigned i = 0; i < sizeof(names)/sizeof(names[0]); i++)
    {
        f = FIO_OpenFile(names[i], O_RDONLY | O_SYNC);
        if (f) { fname = names[i]; printf("[zh] 打开 %s\n", names[i]); break; }
    }
    if (!f)
    {
        printf("[zh] 找不到 zh.bin\n");
        return 0;
    }

    uint8_t hdr[64];
    int r = FIO_ReadFile(f, hdr, sizeof(hdr));
    if (r < 64) { FIO_CloseFile(f); printf("[zh] 头读取失败\n"); return 0; }

    uint32_t magic = (uint32_t)hdr[0] | ((uint32_t)hdr[1] << 8) | ((uint32_t)hdr[2] << 16) | ((uint32_t)hdr[3] << 24);
    if (magic != ZH_MAGIC) { FIO_CloseFile(f); printf("[zh] magic 不符\n"); return 0; }

    uint32_t total = (uint32_t)hdr[60] | ((uint32_t)hdr[61] << 8) | ((uint32_t)hdr[62] << 16) | ((uint32_t)hdr[63] << 24);
    if (total < 4096 || total > ZH_MAX_BYTES) { FIO_CloseFile(f); printf("[zh] 大小异常\n"); return 0; }

    uint8_t* buf = (uint8_t*)malloc(total);
    if (!buf) { FIO_CloseFile(f); printf("[zh] 内存不足\n"); return 0; }

    /*
     * 启动速度优化：
     *   FIO_ReadFile 对普通（可缓存）内存有 8192 字节上限（fio-ml.c 的断言），
     *   但传入 fio_malloc 的 DMA 缓冲时会直接走 _FIO_ReadFile，没有这个上限。
     *   所以先用 DMA 缓冲一次读完整个文件（368 KB 只要 1 次读），再 memcpy 到
     *   普通内存（绘制路径会频繁随机读，放普通内存更快）。
     *   DMA 分配或大读失败时，回退到原来的 8 KB 分块读。
     */
    int read_ok = 0;
    uint8_t* dma = (uint8_t*)fio_malloc(total);
    if (dma)
    {
        FIO_SeekSkipFile(f, 0, SEEK_SET);
        int got = FIO_ReadFile(f, dma, total);
        if (got == (int)total)
        {
            memcpy(buf, dma, total);
            read_ok = 1;
        }
        fio_free(dma);
    }

    if (!read_ok)
    {
        /* 回退：8 KB 分块读。重新打开文件，从头读起（含 64 字节头） */
        FIO_CloseFile(f);
        f = FIO_OpenFile(fname, O_RDONLY | O_SYNC);
        if (f)
        {
            read_ok = 1;
            uint32_t done = 0;
            while (done < total)
            {
                uint32_t chunk = (total - done) > 8192 ? 8192 : (total - done);
                int got = FIO_ReadFile(f, buf + done, chunk);
                if (got != (int)chunk)
                {
                    read_ok = 0;
                    break;
                }
                done += chunk;
            }
        }
    }
    FIO_CloseFile(f);
    if (!read_ok)
    {
        free(buf);
        printf("[zh] 读取不全\n");
        return 0;
    }

    /* 解析头部（先写入临时变量，校验通过才采纳） */
    uint8_t* p = buf;
    uint32_t n_cp   = (uint32_t)p[4]  | ((uint32_t)p[5]  << 8) | ((uint32_t)p[6]  << 16) | ((uint32_t)p[7] << 24);
    uint32_t cp_off = (uint32_t)p[8]  | ((uint32_t)p[9]  << 8) | ((uint32_t)p[10] << 16) | ((uint32_t)p[11] << 24);
    uint32_t n_tiers = (uint32_t)p[12] | ((uint32_t)p[13] << 8) | ((uint32_t)p[14] << 16) | ((uint32_t)p[15] << 24);
    uint32_t tier_off[ZH_MAX_TIERS] = {0};
    for (uint32_t i = 0; i < ZH_MAX_TIERS; i++)
        tier_off[i] = (uint32_t)p[16 + 4*i] | ((uint32_t)p[17 + 4*i] << 8)
                    | ((uint32_t)p[18 + 4*i] << 16) | ((uint32_t)p[19 + 4*i] << 24);
    uint32_t q = 16 + 4 * ZH_MAX_TIERS;   /* 随档数自动调整 */
    uint8_t tw[ZH_MAX_TIERS], th[ZH_MAX_TIERS];
    uint16_t ts[ZH_MAX_TIERS];
    for (uint32_t i = 0; i < ZH_MAX_TIERS; i++) tw[i] = p[q++];
    for (uint32_t i = 0; i < ZH_MAX_TIERS; i++) th[i] = p[q++];
    for (uint32_t i = 0; i < ZH_MAX_TIERS; i++) { ts[i] = (uint16_t)(p[q] | (p[q+1] << 8)); q += 2; }
    uint32_t n_tr   = (uint32_t)p[q]   | ((uint32_t)p[q+1] << 8) | ((uint32_t)p[q+2] << 16) | ((uint32_t)p[q+3] << 24); q += 4;
    uint32_t tr_off = (uint32_t)p[q]   | ((uint32_t)p[q+1] << 8) | ((uint32_t)p[q+2] << 16) | ((uint32_t)p[q+3] << 24); q += 4;
    uint32_t bl_off = (uint32_t)p[q]   | ((uint32_t)p[q+1] << 8) | ((uint32_t)p[q+2] << 16) | ((uint32_t)p[q+3] << 24); q += 4;

    /* 校验：任何一项不合法就放弃（绝不让坏数据进绘制路径） */
    int bad = 0;
    if (n_tiers < 1 || n_tiers > ZH_MAX_TIERS) bad |= 1;
    if (n_cp == 0 || n_cp > 5000) bad |= 2;
    if (!off_ok(total, cp_off, 4 * n_cp)) bad |= 4;
    for (uint32_t i = 0; i < ZH_MAX_TIERS; i++)
    {
        if (tw[i] < 8 || tw[i] > 64 || th[i] < 8 || th[i] > 64 || ts[i] < 1 || ts[i] > 16) bad |= 8;
        if (!off_ok(total, tier_off[i], (uint32_t)ts[i] * th[i] * n_cp)) bad |= 16;
    }
    if (n_tr == 0 || n_tr > 8000) bad |= 32;
    if (!off_ok(total, tr_off, 8 * n_tr)) bad |= 64;
    if (!off_ok(total, bl_off, 1)) bad |= 128;

    if (bad)
    {
        free(buf);
        printf("[zh] 数据校验失败 bad=%x\n", bad);
        return 0;
    }

    zh_data = buf;
    zh_size = total;
    zh_n_cp = n_cp;   zh_cp_off = cp_off;
    zh_n_tr = n_tr;   zh_tr_off = tr_off;   zh_blob_off = bl_off;
    for (uint32_t i = 0; i < ZH_MAX_TIERS; i++)
    {
        zh_tier_off[i] = tier_off[i];
        zh_tier_w[i] = tw[i];
        zh_tier_h[i] = th[i];
        zh_tier_stride[i] = ts[i];
    }
    zh_ready = 1;
    printf("[zh] 已加载 %d B：%d 字形 / %d 翻译\n", (int)zh_size, (int)zh_n_cp, (int)zh_n_tr);

    return 1;
}

int zh_is_ready(void) { return zh_ready; }

/** 整串翻译：命中返回中文，否则原样返回（纯内存查表，绝不做 IO） */
const char* ml_tr(const char* s)
{
    if (!zh_ready || !s || !*s) return s;
    if (!zh_n_tr) return s;

    uint32_t lo = 0, hi = zh_n_tr - 1;
    while (lo <= hi)
    {
        uint32_t mid = (lo + hi) / 2;
        uint32_t e = zh_tr_off + 8 * mid;
        uint32_t ko = rd32(e);
        uint32_t vo = rd32(e + 4);
        if (ko >= zh_size || vo >= zh_size) return s;
        const char* key = str_at(ko);
        int cmp = strcmp(s, key);
        if (cmp == 0) return str_at(vo);
        if (cmp < 0)
        {
            if (mid == 0) break;
            hi = mid - 1;
        }
        else lo = mid + 1;
    }
    return s;
}

/** 码点二分查询，返回字形下标，找不到返回 -1 */
static int zh_find(int cp)
{
    if (!zh_ready) return -1;
    int lo = 0, hi = (int)zh_n_cp - 1;
    while (lo <= hi)
    {
        int mid = (lo + hi) / 2;
        int v = (int)rd32(zh_cp_off + 4 * mid);
        if (v == cp) return mid;
        if (v < cp) lo = mid + 1; else hi = mid - 1;
    }
    return -1;
}

static int zh_pick_tier(int font_h)
{
    if (font_h <= 16) return 0;
    if (font_h <= 26) return 1;
    if (font_h <= 38) return 2;
    return 3;   /* 顶部标签用更大字档 */
}

/** 中文字形宽度；非中文返回 -1 */
int zh_char_width(int font_h, int cp)
{
    if (zh_find(cp) < 0) return -1;
    return zh_tier_w[zh_pick_tier(font_h)];
}

/** 画一个中文字形，返回推进宽度；非中文返回 -1 */
int zh_draw_char(int x, int y, int cp, int font_h, uint32_t fontspec)
{
    int idx = zh_find(cp);
    if (idx < 0) return -1;

    int tier = zh_pick_tier(font_h);
    int w = zh_tier_w[tier];
    int h = zh_tier_h[tier];
    int stride = zh_tier_stride[tier];
    const uint8_t* g = zh_data + zh_tier_off[tier] + (uint32_t)idx * stride * h;

    uint8_t* vram = bmp_vram();
    uint32_t fg = FONT_FG(fontspec);
    uint32_t bg = FONT_BG(fontspec);

    /* 字模比行高小，垂直居中（避免中文贴顶、与英文不协调） */
    int yoff = (font_h - h) / 2 - 2;   /* 略微上移，避免下缘被行底裁掉 */
    if (yoff < 0) yoff = 0;

    for (int yy = 0; yy < h; yy++)
    {
        int py = y + yoff + yy;
        if (py < BMP_H_MINUS) continue;
        if (py >= BMP_H_PLUS) break;
        for (int xx = 0; xx < w; xx++)
        {
            int px = x + xx;
            if (px < BMP_W_MINUS) continue;
            if (px >= BMP_W_PLUS) break;
            int on = (g[yy * stride + (xx >> 3)] >> (xx & 7)) & 1;
            bmp_putpixel_fast(vram, px, py, on ? (uint8_t)fg : (uint8_t)bg);
        }
    }
    return w;
}

/** UTF-8 解码：返回码点，*adv = 字节数；ASCII 返回 -1 */
int zh_utf8_decode(const char* s, int* adv)
{
    const unsigned char* p = (const unsigned char*)s;
    unsigned char c0 = p[0];
    if (c0 < 0x80) { *adv = 1; return -1; }
    if ((c0 & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80)
    {
        *adv = 2;
        return ((c0 & 0x1F) << 6) | (p[1] & 0x3F);
    }
    if ((c0 & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80)
    {
        *adv = 3;
        return ((c0 & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
    }
    if ((c0 & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80)
    {
        *adv = 4;
        return ((c0 & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) | (p[3] & 0x3F);
    }
    *adv = 1;
    return -1;
}

/** 画一整串文字（只处理中文，ASCII 由调用方处理）；返回推进宽度 */
int zh_draw_text(int x, int y, const char* s, int font_h, uint32_t fontspec)
{
    int l = 0;
    while (*s)
    {
        if (*s == '\n') { s++; continue; }
        int adv = 1;
        int cp = zh_utf8_decode(s, &adv);
        if (cp >= 0)
        {
            int w = zh_draw_char(x + l, y, cp, font_h, fontspec);
            if (w > 0) { l += w; s += adv; continue; }
        }
        s++;
    }
    return l;
}

/** 后台加载任务（不在 BMP_LOCK 内，可以安全读卡） */
static void zh_load_task(void *arg)
{
    (void)arg;
    zh_init();
}

/*
 * 启动速度优化：以前用 INIT_FUNC 在 ml_init 里同步读 368 KB（45 次 8KB 读卡），
 * 开机时要等它读完。改成 TASK_CREATE 后台任务：ml_init 不等待，
 * 加载完成前 ml_tr 自动回退英文（zh_ready==0），完成后中文生效。
 */
TASK_CREATE("zh_load", zh_load_task, 0, 0x1c, 0x2000);
