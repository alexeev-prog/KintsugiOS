# Клавиатура и Keyboard Manager

## Драйвер

`src/kernel/drivers/keyboard.c` обрабатывает IRQ1, scancode set 1:

- `Shift`, `Ctrl`, `Alt`, `Caps Lock`;
- русская раскладка ЙЦУКЕН (unicode keycodes) и английская US;
- расширенные клавиши (`E0`): стрелки, Home/End/Delete, PageUp/PageDown,
  Insert;
- F1–F10, F12 — переключение раскладки;
- Ctrl+C — прерывание foreground-процесса;
- typematic 30 символов/с, задержка ~250 мс (команда `F3 0x02` контроллеру).

Состояние модификаторов отдаётся маской:

| бит | значение |
| --- | --- |
| 0 | Shift |
| 1 | Ctrl |
| 2 | Alt |
| 3 | Caps Lock |
| 4 | русская раскладка |

## Syscall

`KOS_SYS_KEYBOARD` (98):

- `ebx = 0` — вернуть текущую раскладку (0 English, 1 Russian);
- `ebx = 1`, `ecx = 0/1` — переключить раскладку (только foreground);
- `ebx = 2` — вернуть маску модификаторов.

Обёртки для приложений: `syscall(KOS_SYS_KEYBOARD, ...)` из
`desktopabi.h`.

## Keyboard Manager

`/bin/KKEY.ELF` (исходник `src/user/kkey.c`):

- показывает активную раскладку и живую маску модификаторов;
- `1` / `2` — English / Russian, `Tab` — переключение;
- `C` — очистить тестовое поле, `Q`/Esc — выход;
- справочник сочетаний: F12, Ctrl+Shift, Alt+Shift, Ctrl+C, Shift, Caps;
- тестовая строка для проверки ввода в выбранной раскладке.

Менеджер не меняет скан-коды и не пишет конфиг: это следующий шаг
(таблица переназначений в `/etc/KEYMAP.CONF` и горячие клавиши композитора).
