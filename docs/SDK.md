# KintsugiOS SDK

`src/user/sdk.h` — единая точка входа для прикладного ПО. Он включается
вместо набора разрозненных ABI-заголовков и даёт:

| Группа | Заголовок | Что доступно |
| --- | --- | --- |
| Процессы | `posix.h`, `sysabi.h` | `spawn`, `waitpid`, `kill`, `getpid`, `KOS_PROC_*`, `kos_state_name` |
| Файлы | `fsabi.h`, `runtime.h` | `open/read/write`, `malloc/free`, `kos_rtc` |
| Окружение/безопасность | `envabi.h`, `authabi.h`, `errors.h` | `getenv/setenv`, UID/elevate, `kos_error` |
| Рабочий стол | `desktopabi.h` | видеорежимы, мышь, LFB-информация, RTC, PCI, GUI-окна |
| Графика | `gfx.h` | surfaces, `gfx_blit`, `gfx_blit_rgba`, dirty-rect present |
| TUI | `tuiabi.h`, `ktuilib.h` | 80×25 сетка, CP866, box-drawing |
| Сигналы | `../shared/signal.h` | `SIGTERM`, `SIGKILL` и др. |

Правило: приложение говорит с ядром только через syscalls; состояние ядра —
только через ABI-структуры. SDK не предоставляет прямого доступа к портам
или физической памяти.

## Новые syscall-ы последнего реворка

* `KOS_SYS_WAITPID (94)` — `waitpid(pid, &status, WNOHANG)`; kernel reaps child.
* `KOS_SYS_PCI (95)` — перечисление PCI-устройств (`kos_pci_device[]`).
* `KOS_SYS_RTC (93)` — CMOS wall clock `(hh<<16)|(mm<<8)|ss`.

## Пример

```c
#include "sdk.h"

int main(void) {
    kos_pci_device devices[64];
    int n = syscall(KOS_SYS_PCI, (u32)devices, 64, 0, 0);
    return n < 0;
}
```

Сборка пользовательских ELF описана в `Makefile` (`USER_RULE`, `TUI_RULE`).
Новая программа автоматически попадает в образ через `install_system.py`,
достаточно добавить её в `USER_PROGRAMS` или `TUI_PROGRAMS`.
