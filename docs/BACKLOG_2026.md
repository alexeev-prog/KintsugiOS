# KintsugiOS — рабочий бэклог 2026 (что создать и что улучшить)

Версия: 1.0. Дата: 2026-11-29.

Это **единый список работ**, которых просил пользователь и которые выявлены
при аудите кода. Каждый пункт содержит статус, проблему, предлагаемое решение
с точки зрения computer science / system design и критерий приёмки.
Статусы: **DONE** — сделано и собирается, **WIP** — частично, **TODO** — не начато.

Смежные документы: `GUI_REWORK_DESIGN.md` (контракт GUI), `SDK.md` (ABI),
`C_COMPILER_PLAN.md` (плацдарм компилятора), `MEMORY_RU.md`, `processes.md`.

---

## 0. Критические исправления (эта сессия)

| ID | Статус | Проблема → решение |
| --- | --- | --- |
| C1 | **DONE** | `framebuffer.c: fb_target()` при `fb_shadow == NULL` вызывал сам себя → бесконечная рекурсия/стековый мусор при любом выводе пикселя. Заменено на явный `fb_lfb()`; back buffer теперь включается только через `KOS_SYS_GFX_MODE(1)`. |
| C2 | **DONE** | Перетаскивание окна оставляло следы: обработчик motion вызывал `cursor_move()` и делал Present *до* `drag_move()`, в то время как само окно ещё не двигалось. Теперь во время drag курсор и окно публикуются **одним отложенным Present** в конце кадра (`changed = 1`, `gui_deferred_dirty`). |
| C3 | **DONE** | Userspace libc почти пустая. Добавлены `memmove/memset/memcmp/strlen/strnlen/strcmp/strncmp/strcasecmp/strcpy/strncpy/strchr/strrchr/atoi/ctype/snprintf` в `runtime.c` (все bounded, без аллокаций). |
| C4 | **DONE** | **KGUI page fault при старте**: `cr2` в heap'е, `eip` в `split()`. `expand_heap()` обновлял PTE в master page directory, а CR3 содержал копию процесса → новые страницы не были видны ядру. Теперь PDE heap'а создаются при boot и разделяются всеми address space; `vmm_share_pde()` синхронизирует active CR3 при MMIO/новых PDE; `split()` проверяет границу `heap_current_end`. |
| C5 | **DONE** | Build/Run в GUI-редакторе: исправлены четыре независимых дефекта — (1) `snprintf` в `runtime.c` копировал `%s` дважды и писал мусор в путь; (2) KCC читал исходник запросом 16 КБ, а ядро ограничивает READ 4096 байт → пустой ввод; (3) KFS2 `write_op()` возвращал ENOSPC при росте файла → ELF не создавался; (4) KFS3 проверяла `/HOME` регистрочувствительно → EPERM. Добавлены ^B/^R, шаблон с `putchar`, запуск KCED как GUI-окна по имени. |

---

## 1. GUI: корректность, плавность, оптимизация

| ID | Статус | Задача |
| --- | --- | --- |
| G1 | **DONE** | Проблема следов при drag решена через один отложенный Present (см. C2). Opaque drag сохранён: он информативнее wireframe и теперь стоит столько же Present-ов. |
| G2 | **WIP** | Опциональный **wireframe/frame drag** (`KGUI.CFG: drag_outline=1`). Алгоритм: окно остаётся на месте, по `desktop` движется только рамка; старая рамка очищается через `dirty` и `compose()` (retained wallpaper/windows как источник истины). Сложность O(периметр) вместо O(площадь). Критерий: при 1600×900 drag не вызывает более одного `KOS_SYS_GFX_BLIT` на кадр. |
| G3 | **WIP** | Унификация геометрии (I1): `dialog_rect`, `context_menu_rect`, `dock_layout`, `desktop_icon_rect`, `fit_window_rect` уже есть. Проверить остальные хардкоды (поиск `+ 44`, `+ 20`, `320`). |
| G4 | **WIP** | Плавность анимаций: fixed-point таблицы есть; добавить кадровый бюджет (`SLEEP(10)` = 100 Гц) и измерение времени `present`, чтобы animation-only не превышала 8 мс/кадр. |
| G5 | **TODO** | Оптимизация композитора: `dirty` как interval tree / union bounding box (сейчас один bbox — O(1)); для нескольких разрозненных оверлеев хранить `gfx_dirty[4]` и презентовать по одному прямоугольнику на damage-кластер. |
| G6 | **TODO** | Per-tile magnification (`mag[16]` вместо одного владельца), autohide дока, кэш превью обоев. |
| G7 | **TODO** | Масштабируемый outline-шрифт в RAM вместо bitmap 12×15; единый `theme.ink` в ядре темы (убрать остатки `GFX_BLACK`). |
| G8 | **DONE** | NeXTSTEP-полировка: целочисленный вертикальный градиент титульной полосы (`gfx_gradient_v`), мягкая тень активного окна, панель **Build/Run** в GUI-редакторе. Редактор сохраняет буфер в `$HOME/build.c`, вызывает KCC (или KASM для `.asm`) и запускает результат через встроенный KGTERM. |
| G9 | **DONE** | Новые GUI-темы: **Light**, **Dark**, **Borland** (в `gfx.c`, `gfx.h`, Settings, `ksettings`). Сетка кнопок тем уплотнена до 4×3 без наложения на wallpaper chooser. |

## 2. Framebuffer / video memory / видеодрайвер

| ID | Статус | Задача |
| --- | --- | --- |
| F1 | **DONE** | **LFB double buffer**: `framebuffer_enable_backbuffer()` / `disable()` / `present()`; `fb_target()` рисует в RAM-shadow, `present()` копирует только dirty-строки в LFB через `rep movsl`; shadow пересоздаётся при смене режима; включается автоматически при `KOS_SYS_GFX_MODE(1)`. |
| F2 | **DONE** | PAT: PA3 = Write-Combining, PTE LFB `0x9b`; fallback `PWT|PCD`. |
| F3 | **WIP** | Измерить стоимость Present при 1024×768 / 1600×900 и добавить adaptive full-vs-dirty порог (когда dirt > 60 % кадра, дешевле полная копия). |
| F4 | **TODO** | DISPI hardware page flip через `VIRT_HEIGHT` (idx 7) + `Y_OFFSET` (idx 9) при VRAM ≥ 2×frame; запрос размера VRAM через PCI BAR mask. Устраняет копию целиком. |
| F5 | **TODO** | VESA VBE fallback (int 0x10, 4F00/4F01/4F02) для железных adapters без Bochs DISPI. |
| F6 | **TODO** | Аппаратный курсор (без save/restore пикселей), vsync-счётчик, сканирование коннекторов в sysinfo. |

## 3. CPU, процессы, планировщик

| ID | Статус | Задача |
| --- | --- | --- |
| P1 | **DONE** | **Run queue + aging**: 4 уровня, FIFO на уровне, promoted после `RUNQ_AGE_TICKS` ready-ticks, O(1) enqueue/dequeue, O(n_process) aging. |
| P2 | **WIP** | Привязать `quantum` к уровню (сейчас переключение раз в 5 тиков для всех): high level = короткий quantum для интерактива, low = длинный для batch. Иначе приоритет влияет только на порядок выбора. |
| P3 | **DONE** | `KOS_SYS_WAITPID` с `WNOHANG`, kernel reaping, VMA-валидация user-указателей. |
| P4 | **WIP** | Accounting: `utime/stime`, load average (1/5/15 min) через экспоненциальное сглаживание на `__builtin_clz`; экспорт в `/proc/stat`. |
| P5 | **TODO** | SMP: LAPIC timer per-CPU, per-CPU run queue, IPI для balancing. Пока `-smp 1`. |

## 4. MMIO / APIC / прерывания

| ID | Статус | Задача |
| --- | --- | --- |
| A1 | **DONE** | `vmm_map_mmio()` — supervisor-only UC PTE (`P|RW|PWT|PCD`), повторное маппирование accept only same PA. |
| A2 | **DONE** | `apic.c`: CPUID detection, IA32_APIC_BASE, explicit LAPIC window map, calibration по PIT, vector 48, `apic_eoi()` в `irq_handler()`. По умолчанию таймер выключен (`KOS_APIC_TIMER=0`) — PIC остаётся надёжным source. |
| A3 | **WIP** | Включить LAPIC timer в QEMU smoke test (`KOS_APIC_TIMER=1`), проверить, что `process_tick()` получает 50 Гц и нет spurious IRQ. |
| A4 | **TODO** | IO APIC + MSI для PCI устройств; unify IRQ routing table (PIC/IOAPIC/LAPIC) с одним API `irq_route()`. |

## 5. TTY / терминал / TUI

| ID | Статус | Задача |
| --- | --- | --- |
| T1 | **DONE** | **TTY emulator**: termios-подобная line discipline в `tty.c` — `ICANON/ECHO/ECHOE/ECHOK/ISIG/IEXTEN`, `ICRNL/IGNCR/ISTRIP/IXON`, `VERASE/VKILL/VWERASE/VEOF/VEOL/VINTR/VQUIT/VSUSP/VSTART/VSTOP`. Syscall `KOS_SYS_TTYCTL (96)`, обёртки `isatty/tcgetattr/tcsetattr` в `posix.h`. |
| T2 | **DONE** | Output processing в `tty_write`: `OPOST|ONLCR` (`\n` → `\r\n`) и `OXTABS` (табы в 8 пробелов), включается через `tcsetattr`. |
| T3 | **DONE** | TUI capture работает на process group; вложенные TUI из KGTERM получают экран и клавиши. |
| T4 | **WIP** | Унифицировать `ktuilib` widgets (spinner, scroll view, text field) и убрать дубли в kced/kedit. |
| T5 | **TODO** | Alt-screen буфер, 256-color SGR parser в терминале, mouse reporting (SGR 1006). |

## 6. Файловые системы / устройства

| ID | Статус | Задача |
| --- | --- | --- |
| D1 | **DONE** | **ATAPI** PIO read в `atapi.c`, ISO9660 mount `/cd`. |
| D2 | **DONE** | **Joliet** (UCS-2BE → ASCII) и **Rock Ridge NM** в `parse_record()`. |
| D3 | **DONE** | Rock Ridge: `NM` с флагом CONTINUE (имя собирается из нескольких SUA-записей), `PX` (directory bit), `TF` (mtime: modify, fallback creation) → `iso9660_stat`. |
| D4 | **DONE** | Joliet: UCS-2BE → UTF-8, включая surrogate pairs (4 байта) и U+FFFD для одиночных суррогатов. |
| D5 | **DONE** | MBR primary partitions, `block_set_partition()`, fallback whole disk. |
| D6 | **TODO** | GPT (EFI), ext2 dir index (htree), journaling recovery, discard/TRIM. |

## 7. POSIX / Unix compatibility (Windows / macOS / BSD / Linux черты)

| ID | Статус | Задача |
| --- | --- | --- |
| U1 | **DONE** | `posix.h`: getpid/getuid/getgid/waitpid/chdir/getcwd/mkdir/rmdir/unlink/stat/usleep. |
| U2 | **DONE** | Сигналы: `kill`, signal 0 = liveness probe, `SIGTERM`, `WNOHANG`. |
| U3 | **WIP** | Доделать libc (C3) и добавить `errno`/`strerror`, `getppid`, `isatty`, `tcgetattr/tcsetattr`, `strtol`, `qsort`, `bsearch`. |
| U4 | **TODO** | Кроссплатформенный слой `kos_port.h`: единый разделитель путей (`\` → `/` как в Windows), CR/LF как в Windows, `PATH` как в Unix, регистронезависимый поиск как в Windows/macOS, POSIX-права как в BSD. Никаких «faked success»: неподдерживаемый вызов возвращает `ENOSYS`. |
| U5 | **TODO** | Resource limits (`getrlimit/setrlimit`), `umask`, `fsync`, `realpath`, `readlink`, `symlink`. |
| U6 | **DONE** | Многопользовательская безопасность: `kfs3_permit()` теперь проверяет групповые биты (0020/0040) через `process_egid()` и primary gid владельца, помимо owner/other и root-bypass. |

## 8. Память и libc

| ID | Статус | Задача |
| --- | --- | --- |
| M1 | **DONE** | PMM (E820 bitmap), VMM (identity + user + MMIO), heap (best-fit + merge), VMA in process. |
| M2 | **DONE** | Userspace libc baseline (C3), kernel kklibc (mem/stdio/stdlib/ctypes/math). |
| M3 | **WIP** | Добавить `calloc/realloc` в userspace, guard pages, heap canary, `malloc_stats`. |
| M4 | **TODO** | Demand paging: page fault → VMA → zero page / file-backed, copy-on-write fork. Сейчас ELF fully loaded. |
| M5 | **TODO** | NUMA-aware allocator and slab cache for fixed-size kernel objects (process, fd, vma). |

## 9. Плацдарм C-компилятора

| ID | Статус | Задача |
| --- | --- | --- |
| K1 | **DONE** | `src/user/kcc.c`: lexer → LL(1) recursive descent → x86-32 emitter, `KCC.ELF` в Makefile, демо-компиляция. Подмножество: `int main`, локальные int, `if/else/while`, `return`, `+ - * / == <`. Проверено: 121 байт валидного кода для демо. |
| K2 | **DONE** | `docs/C_COMPILER_PLAN.md`: архитектура, IR, этапы, критерии self-hosting. |
| K3 | **DONE** | `kcc -o OUT.ELF` эмитирует валидный ELF32 ET_EXEC (PT_LOAD по 0x40000000), с `_start`-trampoline и syscall-backed libc: `putchar`, `write`, `sleep`, `exit`, `getchar`, внутренние `print_int/print_str`. Проверено в QEMU: программа вернула `status=12`, а C99-демо напечатало `a=9 b=12 sum=21` / `0 1 2 done`. |
| K6 | **DONE** | Подсветка ассемблера в KCED расширена до всех мнемоник/регистров KASM (`.asm/.s/.inc` → `GUI_LANG_ASM`), Build в редакторе для `.asm` вызывает `kasm`. |
| K4 | **TODO** | Стандартный препроцессор `#define/#include`, `typedef`, `struct`, указатели, функции. |
| K5 | **TODO** | Self-hosting: переписать KCC на KCC, bootstrap compare output. |

---

## Приоритет на следующую сессию

1. G2 (wireframe drag как опция) и G5 (damage clusters) — продолжение GUI-плавности.
2. F3/F4 (adaptive present, DISPI page flip) — устранение копии кадра.
3. U3 (errno/strerror/getppid/qsort) и K3 (ELF emitter).
4. D5/D6 (GPT, ext2 htree) и P2/P4 (quantum, accounting).

Каждый пункт обязан заканчиваться: `make -j4` без новых предупреждений + `make test-tui` PASS + update документа.
