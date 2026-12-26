/*
 * 模块：EC11 旋转编码器。
 * 接线与 ec11-test 相同：CLK=GPIO4，DT=GPIO5，按下=GPIO6，内部上拉。
 * 刷屏期间单独累计，不丢格。按下只产生一种结果：单击、双击或长按。
 */
#pragma once

void encoder_start(void);
/* 取走上次调用之后的格数，顺时针为正。 */
int encoder_take_delta(void);
/* 单击，确认。短按后 1.5 秒内没有第二下才记下。 */
int encoder_take_click(void);
/* 短按一松开就记。菜单用它马上确认进入，并取消上面那次还在等的单击。 */
int encoder_take_tap(void);
/* 长按，回菜单。按住超过 0.7 秒记一次，松手不再算单击或双击。 */
int encoder_take_long(void);
/* 双击，取消。1.5 秒内的第二次短按，抬起时就记下。 */
int encoder_take_double(void);
/* 还在等第二下的那次短按作废，换档时用。 */
void encoder_cancel_pending(void);
