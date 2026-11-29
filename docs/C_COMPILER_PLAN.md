# KCC: план внедрения базового C-компилятора в KintsugiOS

Версия: 1.0. Дата: 2026-11-29.

Цель — не «взять GCC», а вырастить **owned toolchain**: компилятор, который
понимает свой собственный код и работает внутри ОС. Это даёт контроль над ABI,
форматом ELF, syscall-слоем и позволяет в будущем проверять ядро на ядре.

Текущая реализация: `src/user/kcc.c`, бинарник `bin/user/KCC.ELF`.

---

## 1. Почему foothold, а не сразу полный компилятор

Полный C требует: препроцессора, типов, struct/union, указателей,
выравнивания ABI, optimizer-а, linker-а. Попытка сделать всё сразу создаёт
систему без работающего контура обратной связи. Поэтому выбран **вертикальный
срез**: минимальный текст → реальный машинный код → проверяемый результат.

Среза достаточно, чтобы:
1. проверить, что ядро исполняет сгенерированный код;
2. отладить ELF-эмиттер, не имея внешнего toolchain;
3. постепенно расширять грамматику, сохраняя работающий bootstrap.

---

## 2. Архитектура (конвейер)

```
Исходник → [Lexer] → tokens → [Parser] → AST/непосредственная генерация → [Emitter] → x86-32 bytes
                                                                     ↓
                                                              [ELF writer] → ELF32
                                                                     ↓
                                                          process_run() / shell
```

| Этап | Структура данных | Сложность | Инвариант |
| --- | --- | --- | --- |
| Lexer | линейный буфер `source[]`, `token{tag,value,text}` | O(n), один проход | комментарии и пробелы не создают токенов; неизвестный байт = EOF |
| Parser | recursive descent, 1-token lookahead | O(n), без backtracking | грамматика LL(1); каждая ветка потребляет хотя бы один токен |
| Symbol table | `local_names[32]`, линейный поиск | O(32) = O(1) | имя обязательно объявлено до использования |
| Emitter | `code[8192]`, `patch_offsets[64]` | O(1)/байт | все rel32 пропатчены до вывода |
| ELF writer | `Elf32_Ehdr/Shdr/Sym` | O(1) | смещения выровнены, `e_entry` указывает на `main` |

Выбор линейной таблицы символов вместо hash map объясняется размером:
≤ 32 локальных переменных, линейный поиск дешевле по константе и не требует
аллокатора. При росте числа символов заменить на открытую адресацию с
ёмкостью 128 (коэффициент заполнения ≤ 0.25).

---

## 3. Подмножество языка (этап 0)

```
program   := 'int' 'main' '(' ')' '{' stmt* '}'
stmt      := decl | assign | return | if | while | block | ';'
decl      := 'int' IDENT ( '=' expr )? ';'
assign    := IDENT '=' expr ';'
return    := 'return' expr ';'
if        := 'if' '(' expr ')' stmt ( 'else' stmt )?
while     := 'while' '(' expr ')' stmt
block     := '{' stmt* '}'
expr      := term ( ('+'|'-'|'=='|'<') term )*
term      := factor ( ('*'|'/') factor )*
factor    := NUM | IDENT | '(' expr ')'
```

Приоритеты соответствуют C: `* /` выше `+ -`, сравнения ниже арифметики.
Унарные операторы, `&&/||`, массивы и вызовы функций появятся на этапе 2.

---

## 4. Модель исполнения

* Стек x86 используется как стек вычислений: `expr` оставляет ровно одно
  значение на вершине (`push eax`).
* Локальные переменные: `[ebp - 4*(index+1)]`. Пролог резервирует
  `sub esp, 4*N`; immediate patch-ится после парсинга тела, когда N известен.
* `return` эмитирует epilogue (`mov esp,ebp; pop ebp; ret`) на месте —
  проще, чем единая точка выхода, и не требует таблицы cleanup.
* Условные переходы: `test eax,eax` + `0F 84 rel32`; rel32 патчится
  после генерации ветки. Один patch field на переход, PATCH_MAX=64.

### Таблица кодов (проверено дизассемблером на демо-программе)

| Исходник | Байты |
| --- | --- |
| `push ebp; mov ebp,esp; sub esp,imm8` | `55 89 e5 83 ec imm8` |
| `push imm32` | `68 imm32` |
| `mov [ebp-disp32],eax` | `89 85 disp32` |
| `mov eax,[ebp-disp32]` | `8b 85 disp32` |
| `add/sub eax,ecx` | `01 c8` / `29 c8` |
| `imul eax,ecx` | `af c1` |
| `cdq; idiv ecx` | `99 f7 f9` |
| `cmp eax,ecx; setl al; movzx eax,al` | `39 c8 0f 9c c0 0f b6 c0` |
| `jz rel32` | `0f 84 rel32` |
| `jmp rel32` | `e9 rel32` |
| `epilogue` | `89 ec 5d c3` |

Демо `int main(){int a=7;int b=5;if(a<b)return b-a;return a+b;}` даёт
121 байт валидного кода (проверено hex-dump'ом KCC).

---

## 5. Этапы (checkbox)

* [x] **0.1** Lexer + LL(1) parser + x86 emitter + hex output (`KCC.ELF`).
* [x] **0.2** ELF32 writer: `e_ident`, program header, `_start`-trampoline,
       syscall-backed libc (`putchar/write/sleep/exit`). Проверено в QEMU:
       `kcc demo.c -o demo.elf` → `status=12` (7+5).
* [x] **0.2c** C99-подмножество: указатели (`int *p`, `&x`, `*p = v`), строковые
       литералы, `printf` (compile-time expansion: `%d/%u/%x/%c/%s/%%`),
       `getchar`, `for`, `i++/i--`, `char`, сравнения `!= <= > >=`.
       Проверено в QEMU: `a=9 b=12 sum=21` и `0 1 2 done`.
* [x] **0.2a** `kasm` — базовый x86-32 ассемблер: метки, `section .text/.data`,
       `db/dw/dd`, fixup-проход, ELF32 выход. Проверено: программа печатает
       `ASM OK` и корректно завершается.
* [ ] **0.3** Препроцессор: `#define`, `#if`, `#include` (только `/INCLUDE`),
       макросы с аргументами.
* [ ] **0.4** Типы: `char/short/int/unsigned`, `typedef`, `enum`, `sizeof`,
       выравнивание по ABI `mpreferred-stack-boundary=2`.
* [ ] **0.5** Указатели, адресация `[ebx+disp]`, массивы, `struct`.
* [ ] **0.6** Функции, вызовы по `cdecl`, внешние символы (syscall wrappers).
* [ ] **0.7** Оптимизатор: constant folding, peephole (`push imm; pop eax` → `mov eax,imm`),
       register allocation для локальных.
* [ ] **0.8** Self-hosting: переписать KCC на подмножество KCC и сравнить
       output двух генераций (fixed point).

---

## 6. Критерии приёмки

1. `make -j4` собирает `KCC.ELF` без новых предупреждений.
2. `kcc` без аргументов печатает hex-дамп демо; длина и первые 6 байт
   совпадают с таблицей выше (`55 89 e5 83 ec 08 68`).
3. `kcc /HOME/TEST.C -o /HOME/TEST.ELF` компилирует файл из POSIX-FS в ELF32.
4. Сгенерированный ELF запускается из shell и возвращает ожидаемый
   exit code (`status` в shell); демо `7+5` даёт `status=12`.
6. GUI-редактор KCED: кнопки Build/Run и горячие ^B/^R сохраняют буфер в
   `$HOME/build.c`, компилируют в `$HOME/build.elf` и запускают результат
   через KGTERM. Шаблон по умолчанию печатает "Hi" через `putchar`.
7. Ограничение ядра READ = 4096 байт: компилятор читает исходник чанками
   по 2048; KFS2 `write_op()` поддерживает рост файла при записи ELF.
5. На этапе 0.8 `$ kcc /SRC/KCC.C > KCC2.C && kcc KCC2.C` даёт тот же
   machine code — критерий self-hosting.

---

## 7. Связь с остальной ОС

* Syscall ABI: `KOS_SYS_*` из `desktopabi.h`/`ioabi.h` — эмиттер будет
  генерировать `int 0x80` напрямую на этапе 0.6.
* ELF: тот же формат, что грузит `process.c`; никакого динамического
  линкера, только статические PIE-free объекты.
* libc: `runtime.c` — образец минимальной libc, которую KCC сможет
  компилировать на этапе 0.7.
* Память: `malloc()` в userspace — пока единственный источник памяти для
  компилятора; на этапе 0.3 добавить arena allocator поверх `sbrk`.
