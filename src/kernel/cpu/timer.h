#ifndef TIMER_H
#define TIMER_H

#include "../kklibc/ctypes.h"

/**
 * @brief Инициализация таймера
 *
 * @param freq частота
 **/
#define TIMER_HZ 50
#define TIMER_TICK_MS (1000 / TIMER_HZ)

void init_timer(u32 freq);

#endif
