/* draw_submit.h — DrawList → d2_shape，参数与旧 drawBullets 逐表达式相同 */
#ifndef ST_DRAW_SUBMIT_H
#define ST_DRAW_SUBMIT_H

#include "drawlist.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 旧：d2_shape((float)x/10000, -(float)y/10000, bsize_f, 1023-get_deg(dx,dy),
 *              cnt, bshape, color%4)
 * 提交只做同一串表达式，保证像素/命令流一致。 */
void st_drawlist_submit_d2(const DrawList* dl);

#ifdef __cplusplus
}
#endif
#endif
