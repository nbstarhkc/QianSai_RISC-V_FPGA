/* glyph_bbox.c — 打印 letterdata 里每个字形在给定 ltSize 下的像素包围盒，
 * 用来排版标题画面的点阵字（避免越界/压字）。 */
#include <stdio.h>
#include "letterdata_sim.h"

int main(void)
{
    int idx, lts;
    for (lts = 8; lts <= 12; lts += 2) {
        int gi, worst_lo = 0, worst_hi = 0, worst_w = 0;
        for (gi = 0; gi < 40; gi++) {
            float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
            int i;
            for (i = 0;; i++) {
                int deg = (int)spData[gi][i][4];
                float x, y, size, length;
                if (deg > 99990) break;
                x = -spData[gi][i][0];
                y = -spData[gi][i][1];
                size = spData[gi][i][2] * 0.66f;
                length = spData[gi][i][3] * 0.6f;
                x = -x; y = y;
                deg %= 180;
                if (deg <= 45 || deg > 135) {
                    if ((int)(y * lts) < y0) y0 = (float)(int)(y * lts);
                    if ((int)(y * lts) + (int)(length * lts) > y1) y1 = (float)((int)(y * lts) + (int)(length * lts));
                    if ((int)(x * lts) < x0) x0 = (float)(int)(x * lts);
                    if ((int)(x * lts) + (int)(size * lts) > x1) x1 = (float)((int)(x * lts) + (int)(size * lts));
                } else {
                    if ((int)(y * lts) < y0) y0 = (float)(int)(y * lts);
                    if ((int)(y * lts) + (int)(size * lts) > y1) y1 = (float)((int)(y * lts) + (int)(size * lts));
                    if ((int)(x * lts) < x0) x0 = (float)(int)(x * lts);
                    if ((int)(x * lts) + (int)(length * lts) > x1) x1 = (float)((int)(x * lts) + (int)(length * lts));
                }
            }
            if ((int)y0 < worst_lo) worst_lo = (int)y0;
            if ((int)y1 > worst_hi) worst_hi = (int)y1;
            if ((int)(x1 - x0) > worst_w) worst_w = (int)(x1 - x0);
            if (gi == 36 || gi == 38)   /* '.' '-' 看最小的 */
                printf("ltSize=%d glyph %d bbox x[%d..%d] y[%d..%d]\n", lts, gi, (int)x0, (int)x1, (int)y0, (int)y1);
            if (lts == 8)
                printf("  glyph %2d: x[%4d..%4d] y[%4d..%4d] 笔画 %d\n", gi,
                       (int)x0, (int)x1, (int)y0, (int)y1, (int)(x1 - x0) * (int)(y1 - y0) > 0 ? 1 : 0);
        }
        printf("ltSize=%d 全字形: y 相对原点 [%d..%d]（高 %d），最宽 %d\n",
               lts, worst_lo, worst_hi, worst_hi - worst_lo, worst_w);
    }
    return 0;
}
