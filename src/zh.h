/* [汉化] ML 中文界面支持：卡上数据加载 / 翻译查表 / 字模绘制 */
#ifndef ZH_H
#define ZH_H

#include <stdint.h>

int zh_init(void);                       /* 加载 ML/ZH/ZH.BIN，返回 1 成功 */
int zh_is_ready(void);
const char* ml_tr(const char* s);        /* 整串翻译，命中返回中文 */
int zh_char_width(int font_h, int cp);   /* 中文宽度；非中文 -1 */
int zh_draw_char(int x, int y, int cp, int font_h, uint32_t fontspec);
int zh_utf8_decode(const char* s, int* adv);
int zh_draw_text(int x, int y, const char* s, int font_h, uint32_t fontspec);

#endif
