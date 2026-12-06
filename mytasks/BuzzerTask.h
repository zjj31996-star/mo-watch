#ifndef BUZZER_TASK_H
#define BUZZER_TASK_H

#include <stdint.h>

/* 播放一个提示音: 只入队, 立即返回, 不阻塞调用者 (UI 动画不被声音拖慢) */
void Buzzer_Play(uint16_t freq_hz, uint16_t duration_ms);

void BuzzerTask(void *argument);

#endif /* BUZZER_TASK_H */
