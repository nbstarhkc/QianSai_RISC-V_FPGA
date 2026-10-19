/* letter_sim.c — HUD 点阵字的移植（见 letter_sim.h）。逐行照抄 letterrender.c 的
 * 几何，只把 drawBox 换成引擎的 SOLID 矩形 d2_box。 */
#include "letter_sim.h"
#include "draw2_sim.h"

#include <stdio.h>

#include "letterdata_sim.h"     /* static float spData[][16][5]（原版 letterdata.h） */

void letter_draw(int idx, int lx, int ly, int ltSize, int d, int r, int g, int b)
{
    int i;
    if(idx<0||idx>=(int)(sizeof(spData)/sizeof(spData[0])))idx=37;
    for (i = 0;i<16; i++) {
        int deg = (int)spData[idx][i][4];
        float x, y, size, length;
        if (deg > 99990) break;
        x = -spData[idx][i][0];
        y = -spData[idx][i][1];
        size = spData[idx][i][2] * 0.66f;
        length = spData[idx][i][3] * 0.6f;
        switch (d) {
        case 0: x = -x; y = y; break;
        case 1: { float t = x; x = -y; y = -t; deg += 90; break; }
        case 2: x = x; y = -y; deg += 180; break;
        case 3: { float t = x; x = y; y = t; deg += 270; break; }
        }
        deg %= 180;
        if (deg <= 45 || deg > 135) {
            d2_box((float)((int)(x * ltSize) + lx), (float)((int)(y * ltSize) + ly),
                   (float)(int)(size * ltSize), (float)(int)(length * ltSize), r, g, b);
        } else {
            d2_box((float)((int)(x * ltSize) + lx), (float)((int)(y * ltSize) + ly),
                   (float)(int)(length * ltSize), (float)(int)(size * ltSize), r, g, b);
        }
    }
}

void letter_string(const char* str, int lx, int ly, int ltSize, int d,
                   int r, int g, int b)
{
    int x = lx, y = ly;
    int i, c, idx;
    for (i = 0;; i++) {
        if (str[i] == '\0') break;
        c = (unsigned char)str[i];
        if (c != ' ') {
            if (c >= '0' && c <= '9') idx = c - '0';
            else if (c >= 'A' && c <= 'Z') idx = c - 'A' + 10;
            else if (c >= 'a' && c <= 'z') idx = c - 'a' + 10;
            else if (c == '.') idx = 36;
            else if (c == '-') idx = 38;
            else if (c == '+') idx = 39;
            else idx = 37;
            letter_draw(idx, x, y, ltSize, d, r, g, b);
        }
        switch (d) {
        case 0: x += (int)(ltSize * 1.7f); break;
        case 1: y += (int)(ltSize * 1.7f); break;
        case 2: x -= (int)(ltSize * 1.7f); break;
        case 3: y -= (int)(ltSize * 1.7f); break;
        }
    }
}

int num_draw(int n, int x, int y, int s, int r, int g, int b)
{
    for (;;) {
        letter_draw(n % 10, x, y, s, 3, r, g, b);
        y += (int)(s * 1.7f);
        n /= 10;
        if (n <= 0) break;
    }
    return y;
}

int num_draw_right(int n, int x, int y, int s, int r, int g, int b)
{
    int d, nd, drawn = 0;
    for (d = 100000000; d > 0; d /= 10) {
        nd = n / d;
        if (nd > 0 || drawn) {
            n -= d * nd;
            letter_draw(nd % 10, x, y, s, 1, r, g, b);
            y += (int)(s * 1.7f);
            drawn = 1;
        }
    }
    if (!drawn) {
        letter_draw(0, x, y, s, 1, r, g, b);
        y += (int)(s * 1.7f);
    }
    return y;
}

int num_draw_center(int n, int x, int y, int s, int r, int g, int b)
{
    for (;;) {
        letter_draw(n % 10, x, y, s, 0, r, g, b);
        x -= (int)(s * 1.7f);
        n /= 10;
        if (n <= 0) break;
    }
    return y;
}

int time_draw_center(int n, int x, int y, int s, int r, int g, int b)
{
    int i;
    for (i = 0; i < 7; i++) {
        if (i != 4) {
            letter_draw(n % 10, x, y, s, 0, r, g, b);
            n /= 10;
        } else {
            letter_draw(n % 6, x, y, s, 0, r, g, b);
            n /= 6;
        }
        if ((i & 1) == 1 || i == 0) {
            switch (i) {
            case 3: letter_draw(41, x + (int)(s * 1.16f), y, s, 0, r, g, b); break;
            case 5: letter_draw(40, x + (int)(s * 1.16f), y, s, 0, r, g, b); break;
            }
            x -= (int)(s * 1.7f);
        } else {
            x -= (int)(s * 2.2f);
        }
        if (n <= 0) break;
    }
    return y;
}

static void px_rect(uint32_t* fb, int x0, int y0, int x1, int y1, uint32_t c)
{
    int x, y;
    if (x0 < 0) x0 = 0;
    if (x1 > 640) x1 = 640;
    if (y0 < 0) y0 = 0;
    if (y1 > 360) y1 = 360;
    for (y = y0; y < y1; y++) {
        uint32_t* p = fb + y * 640;
        for (x = x0; x < x1; x++) p[x] = c;
    }
}
static void letter_draw_px(uint32_t* fb, int idx, int lx, int ly, int ltSize, uint32_t color)
{
    int i;
    if (idx < 0 || idx >= (int)(sizeof(spData)/sizeof(spData[0]))) idx = 37;
    for (i = 0; i < 16; i++) {
        int deg = (int)spData[idx][i][4];
        float x, y, size, length;
        int X, Y, W, H;
        if (deg > 99990) break;
        x = spData[idx][i][0]; y = -spData[idx][i][1];
        size = spData[idx][i][2] * 0.66f;
        length = spData[idx][i][3] * 0.6f;
        X = (int)(x * ltSize) + lx; Y = (int)(y * ltSize) + ly;
        W = (int)(size * ltSize); H = (int)(length * ltSize);
        if (!(deg <= 45 || deg > 135)) { int t = W; W = H; H = t; }
        px_rect(fb, 80 + ((X - W) * 3) / 4, ((Y - H) * 3) / 4,
                80 + ((X + W) * 3) / 4, ((Y + H) * 3) / 4, color);
    }
}
void letter_string_px(uint32_t* fb, const char* str, int lx, int ly, int ltSize, uint32_t color)
{
    int i, c, idx;
    for (i = 0;; i++) {
        if (str[i] == 0) break;
        c = (unsigned char)str[i];
        if (c != ' ') {
            if (c >= '0' && c <= '9') idx = c - '0';
            else if (c >= 'A' && c <= 'Z') idx = c - 'A' + 10;
            else if (c >= 'a' && c <= 'z') idx = c - 'a' + 10;
            else if (c == '.') idx = 36;
            else if (c == '-') idx = 38;
            else if (c == '+') idx = 39;
            else idx = 37;
            letter_draw_px(fb, idx, lx, ly, ltSize, color);
        }
        lx += (int)(ltSize * 1.7f);
    }
}

extern void rr_fill_screen(int x, int y, int w, int h, uint32_t c);
static void letter_draw_screen(int idx, int lx, int ly, int ltSize, uint32_t color)
{
    int i;
    if (idx < 0 || idx >= (int)(sizeof(spData)/sizeof(spData[0]))) idx = 37;
    for (i = 0; i < 16; i++) {
        int deg = (int)spData[idx][i][4];
        float x, y, size, length;
        int X, Y, W, H;
        if (deg > 99990) break;
        x = spData[idx][i][0]; y = -spData[idx][i][1];
        size = spData[idx][i][2] * 0.66f;
        length = spData[idx][i][3] * 0.6f;
        X = (int)(x * ltSize) + lx; Y = (int)(y * ltSize) + ly;
        W = (int)(size * ltSize); H = (int)(length * ltSize);
        if (!(deg <= 45 || deg > 135)) { int t = W; W = H; H = t; }
        rr_fill_screen(X - W, Y - H, 2 * W, 2 * H, color);
    }
}
void letter_string_screen(const char* str, int lx, int ly, int ltSize, uint32_t color)
{
    int i, c, idx;
    for (i = 0;; i++) {
        if (str[i] == 0) break;
        c = (unsigned char)str[i];
        if (c != ' ') {
            if (c >= '0' && c <= '9') idx = c - '0';
            else if (c >= 'A' && c <= 'Z') idx = c - 'A' + 10;
            else if (c >= 'a' && c <= 'z') idx = c - 'a' + 10;
            else if (c == '.') idx = 36;
            else if (c == '-') idx = 38;
            else if (c == '+') idx = 39;
            else idx = 37;
            letter_draw_screen(idx, lx, ly, ltSize, color);
        }
        lx += (int)(ltSize * 1.7f);
    }
}
