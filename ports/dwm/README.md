# dwm на KintsugiOS — плацдарм

`dwm` — динамический оконный менеджер из suckless, написанный под Xlib.
В KintsugiOS нет X-сервера: окна принадлежат ядру и композитору `kgui`, а
клиент рисует в `gfx_surface`. Порт поэтому состоит из двух слоёв.

## Слой 1. KGS

`src/user/kgs.h` — retained scene graph: дерево узлов, flex-раскладка,
отрисовка, hit-test и загрузка BMP/PPM. Это модель, на которой удобно
строить тайлинг: каждый клиент — узел, split-контейнер — тот же `KGS_ROW`
или `KGS_COLUMN`.

## Слой 2. Xlib compatibility shim

Нужен минимальный `<X11/Xlib.h>`-совместимый заголовок и реализация поверх
KGS. Начинать стоит с подмножества, которое реально использует dwm:

- `Display`, `Window`, `GC`, `XEvent`, `KeySym`, `Atom`, `Cursor`;
- `XOpenDisplay`, `XDefaultScreen`, `XRootWindow`, `XCreateSimpleWindow`,
  `XDestroyWindow`, `XMapWindow`, `XUnmapWindow`, `XMoveResizeWindow`;
- `XSelectInput`, `XNextEvent`, `XPending`, `XSendEvent`;
- `XSetWindowBackground`, `XClearWindow`, `XFillRectangle`, `XDrawString`,
  `XDrawLine`, `XCopyArea`, `XSync`, `XFlush`;
- `XInternAtom`, `XGetAtomName`, `XChangeProperty` (EWMH — позже);
- `XGrabKey`, `XUngrabKey`, `XGrabButton`, `XUngrabButton`;
- `XAllocNamedColor`, `XFreeColors`, `XCreateFontSet` (или упрощённый
  шрифт KGS).

`xlib_kos.h` в этом каталоге фиксирует контракт. Реализация (`xlib_kos.c`)
пока не входит в сборку: сначала нужно стабилизировать события клавиатуры и
фокус в KGS.

## Сборка

После добавления `xlib_kos.c` и исходников dwm в `ports/dwm/src/`:

```sh
make -f ports/dwm/Makefile
```

Makefile использует тот же freestanding `-m32` ABI, что и остальные
пользовательские программы, и линкует `runtime.o`, `gfx.o`, `kgs.o` и
`start.o`. `KCC` для dwm не подходит: нужны структуры, union, typedef и
function pointers, которых в C99-подмножестве KCC пока нет. Для порта
используется GCC.

## Что нужно ядру и KGS до реального запуска

1. События фокуса и захвата клавиатуры для активного окна.
2. `XGrabKey`-эквивалент: глобальные сочетания приходят композитору, а не
   только foreground-процессу.
3. Список окон и их геометрия через `KOS_SYS_GFX_WINDOW_LIST` (уже есть).
4. Атомы/свойства EWMH или их упрощённый аналог в KGS.
5. Клиппинг дочерних поверхностей и damage-обновления (сейчас blit полный).

## Почему не «просто собрать dwm»

dwm напрямую вызывает Xlib и полагается на X-сервер: управление фокусом,
grabs, свойства окон, Xft-шрифты и `XNextEvent`. Без слоя совместимости
бинарник соберётся, но не запустится. Плацдарм фиксирует границу: dwm
остаётся почти без изменений, а весь X-специфичный код живёт в
`xlib_kos.c`.
