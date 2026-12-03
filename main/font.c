// font.c — X9FT 4bpp 抗锯齿字库（28x32 默认）
#include <string.h>
#include "esp_partition.h"
#include "esp_log.h"
#include "canvas.h"
#include "font.h"
#include "protocol.h"

static const char *TAG = "font";

typedef struct __attribute__((packed)) {
    char     magic[4];        // "X9FT"
    uint16_t version;
    uint8_t  width, height, bpp, baseline;
    uint16_t reserved0;
    uint32_t count;
    uint32_t index_offset;
    uint32_t bitmap_offset;
    uint32_t glyph_bytes;
    uint32_t reserved1;
} x9ft_header_t;

typedef struct __attribute__((packed)) {
    uint32_t cp;
    uint8_t  advance;
    uint8_t  reserved[3];
} x9ft_index_t;

_Static_assert(sizeof(x9ft_header_t) == 32, "hdr");
_Static_assert(sizeof(x9ft_index_t) == 8, "idx");

static const x9ft_header_t *s_hdr;
static const x9ft_index_t *s_idx;
static const uint8_t *s_bmp;
static esp_partition_mmap_handle_t s_map;

bool font_init(void)
{
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x40, "font");
    if (!part) {
        ESP_LOGW(TAG, "no 'font' partition");
        return false;
    }
    const void *ptr;
    if (esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &ptr, &s_map) != ESP_OK) {
        ESP_LOGW(TAG, "mmap failed");
        return false;
    }
    const x9ft_header_t *h = ptr;
    if (memcmp(h->magic, "X9FT", 4) != 0 || h->version != 1 || h->bpp != 4 ||
        h->count == 0 || h->count > 30000 ||
        h->bitmap_offset + (uint64_t)h->count * h->glyph_bytes > part->size) {
        ESP_LOGW(TAG, "font partition empty/invalid (flash fonts/font.bin to 0x%lx)",
                 (unsigned long)part->address);
        esp_partition_munmap(s_map);
        return false;
    }
    s_hdr = h;
    s_idx = (const x9ft_index_t *)((const uint8_t *)ptr + h->index_offset);
    s_bmp = (const uint8_t *)ptr + h->bitmap_offset;
    ESP_LOGI(TAG, "font %ux%u, %lu glyphs", h->width, h->height, (unsigned long)h->count);
    return true;
}

bool font_available(void) { return s_hdr != NULL; }
int font_height(void) { return s_hdr ? s_hdr->height : 32; }

static int find_glyph(uint32_t cp)
{
    int lo = 0, hi = (int)s_hdr->count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        uint32_t c = s_idx[mid].cp;
        if (c == cp) return mid;
        if (c < cp) lo = mid + 1; else hi = mid - 1;
    }
    return -1;
}

static uint32_t utf8_next(const char **ps, const char *end)
{
    const unsigned char *s = (const unsigned char *)*ps;
    uint32_t cp;
    int n;
    if (s[0] < 0x80) { cp = s[0]; n = 1; }
    else if ((s[0] & 0xE0) == 0xC0) { cp = s[0] & 0x1F; n = 2; }
    else if ((s[0] & 0xF0) == 0xE0) { cp = s[0] & 0x0F; n = 3; }
    else if ((s[0] & 0xF8) == 0xF0) { cp = s[0] & 0x07; n = 4; }
    else { *ps += 1; return '?'; }
    if ((const char *)s + n > end) { *ps = end; return '?'; }
    for (int i = 1; i < n; ++i) {
        if ((s[i] & 0xC0) != 0x80) { *ps += i; return '?'; }
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    *ps += n;
    return cp;
}

int font_draw_utf8(int x, int y, const char *s, size_t len, uint8_t flags)
{
    const bool inv = flags & X9S3_F_INVERT;
    const bool half = flags & X9S3_F_HALF;
    const char *end = s + len;
    int x0 = x;

    if (!s_hdr) {
        // 无字库：内置 8x16 ASCII ×2 (16x32) 兜底，非 ASCII 显示 '?'
        char tmp[2] = {0};
        int scale = half ? 1 : 2;
        while (s < end && *s) {
            uint32_t cp = utf8_next(&s, end);
            tmp[0] = (cp >= 0x20 && cp < 0x7F) ? (char)cp : '?';
            x += canvas_text8x16(x, y, tmp, scale, inv ? 0 : 15);
        }
        return x - x0;
    }

    const int w = s_hdr->width, h = s_hdr->height, stride = (w + 1) / 2;
    while (s < end && *s) {
        uint32_t cp = utf8_next(&s, end);
        int gi = find_glyph(cp);
        if (gi < 0) gi = find_glyph('?');
        if (gi < 0) continue;
        canvas_glyph4(x, y, s_bmp + (size_t)gi * s_hdr->glyph_bytes, w, h, stride, inv, half);
        int adv = s_idx[gi].advance;
        x += half ? (adv + 1) / 2 : adv;
    }
    return x - x0;
}
