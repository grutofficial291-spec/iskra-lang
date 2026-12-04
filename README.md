# Iskra (Искра)

Небольшой самостоятельный язык программирования, написанный на C11 и собираемый GCC.
Синтаксис — простой, как у Python, а исполнение идёт через собственный байткод и стековую
виртуальную машину, поэтому программы работают быстро. Есть встроенная графика через
raylib.

```
$ iskra examples\hello.isk
Привет, Искра!
```

## Возможности

- Отступы вместо фигурных скобок, как в Python.
- `let`, `fn`, `if / elif / else`, `while`, `for ... in`, `return`, `break`, `continue`, `pass`.
- Динамические значения: `nil`, `bool`, `int` (64-бит), `float` (double), `string`, `list`, `map`, `range`, функции.
- Замыкания и рекурсия.
- Модули: `import mathx`, `import "lib/util.isk"`, `import modules.helper`.
- Функции стандартной библиотеки C: строки, ctype, математика, окружение, файлы.
- Байткод-компилятор + стековая VM, mark-and-sweep сборщик мусора.
- Строки в UTF-8, f-строки: `f"x = {x}"`.
- Встроенная графика raylib: окно, фигуры, текст, ввод, время, FPS.
- Сборка программы в самостоятельный `.exe` (интерпретатор + скрипт в одном файле).
- REPL, запуск файлов, `-e "код"`, проверка синтаксиса `--check`.

## Требования

- Windows x64.
- GCC (проект собран и проверен на w64devkit GCC 16.2.0).
- raylib уже лежит в `vendor/raylib` (заголовок, `libraylib.a`, `raylib.dll`).
  Линковка статическая, `raylib.dll` рядом с `iskra.exe` не нужен.

## Сборка

```bat
build.bat
```

или вручную:

```bat
gcc -std=c11 -O2 -Wall -Wextra -Isrc -Ivendor\raylib ^
  src\value.c src\lexer.c src\ast.c src\parser.c src\compiler.c ^
  src\vm.c src\builtins.c src\gfx.c src\main.c ^
  -Lvendor\raylib -lraylib -lopengl32 -lgdi32 -lwinmm -lshell32 -lm ^
  -o iskra.exe
```

Если GCC не в `C:\Users\nikik\Downloads\w64devkit\bin`, поправьте `GCC` в `build.bat`
или используйте `make`.

## Запуск

```bat
iskra.exe examples\hello.isk     :: выполнить файл
iskra.exe examples\fib.isk
iskra.exe examples\particles.isk :: демо с raylib
iskra.exe -e "print(2 + 2)"      :: выполнить код из строки
iskra.exe --check file.isk       :: только проверить синтаксис
iskra.exe --build app.isk        :: собрать app.exe
iskra.exe                        :: REPL
iskra.exe -h                     :: справка
```

## Сборка программы в .exe

```bat
iskra.exe --build examples\hello.isk
iskra.exe --build examples\particles.isk -o particles.exe
```

Получается самостоятельный исполняемый файл: внутри него уже есть интерпретатор
Iskra и raylib, а исходник дописан в конец файла. Для запуска собранного `.exe`
не нужны ни `iskra.exe`, ни `.isk`, ни GCC.

```bat
examples\hello.exe
particles.exe
```

Аргументы командной строки попадают в глобальный список `args`:

```bat
tests\args_app.exe alpha beta
:: ["alpha", "beta"]
```

## Синтаксис

### Переменные и значения

```python
let x = 10
let name = "Iskra"
let xs = [1, 2, 3]
let m = {"a": 1, "b": 2}
let nothing = nil
```

### Функции и замыкания

```python
fn add(a, b):
    return a + b

fn make_counter():
    let n = 0
    fn step():
        n += 1
        return n
    return step

let counter = make_counter()
print(counter())  # 1
print(counter())  # 2
```

### Условия и циклы

```python
if x > 10:
    print("большое")
elif x > 0:
    print("положительное")
else:
    print("не положительное")

for i in range(5):
    if i == 2:
        continue
    if i == 4:
        break
    print(i)

let i = 0
while i < 3:
    print(i)
    i += 1
```

Однострочные блоки тоже работают, оператор `;` разделяет инструкции:

```python
for i in range(3): print(i); print(i * i)
```

### f-строки

```python
let x = 42
print(f"x = {x}, квадрат = {x * x}")
```

### Операторы

`+  -  *  /  //  %  **`, сравнения `==  !=  <  <=  >  >=`, логика `and  or  not`,
битовые `&  |  ^  ~  <<  >>`, присваивания `=  +=  -=  *=  /=  //=  %=  **=`.
Индексация: `xs[0]`, `xs[-1]`, `m["key"]`. Срезы списков и строк: `xs[1:4]`.

### Модули

```python
import mathx              # examples/mathx.isk рядом с программой
import geometry           # модуль может импортировать другие модули
import "lib/util.isk"     # явный путь
import modules.helper     # точки превращаются в папки: modules/helper.isk
```

- Расширение `.isk` можно не писать.
- Путь ищется относительно файла, который делает `import`, затем в `modules/`.
- Один и тот же модуль выполняется только один раз.
- Все `let` и `fn` модуля становятся доступны после `import`.

```python
# examples/use_module.isk
import mathx
import geometry

print(square(7))
print(circle_area(2))
```

## Встроенные функции

| Группа | Функции |
| --- | --- |
| Вывод | `print(...)`, `write(...)`, `input([prompt])` |
| Преобразование | `str`, `int`, `float`, `bool`, `type`, `chr`, `ord` |
| Списки | `len`, `push`, `pop`, `insert`, `remove`, `sort`, `reverse`, `slice`, `list`, `sum` |
| Словари | `keys`, `values`, `has` / `contains`, `map_delete` |
| Строки | `split`, `join`, `replace`, `find`, `upper`, `lower`, `trim` |
| Числа | `range`, `abs`, `min`, `max`, `floor`, `ceil`, `round`, `sqrt`, `pow`, `sin`, `cos`, `tan`, `atan2`, `log`, `exp` |
| Случайность | `rand()`, `randint(a, b)`, `seed(n)` |
| Время | `clock()`, `time()` |
| Файлы | `read_file(path)`, `write_file(path, text)` |
| Прочее | `assert(cond, [msg])`, `error(msg)`, `exit([code])`, `gc()` |

Константы: `PI`, `E`, `TAU`, `INF`. Глобальная переменная `args` содержит аргументы
командной строки после имени файла.

### Функции стандартной библиотеки C

| Группа | Функции |
| --- | --- |
| Строки | `strcmp`, `strncmp`, `strchr`, `strrchr`, `strstr` |
| Символы (ctype) | `isalpha`, `isdigit`, `isalnum`, `isspace`, `isupper`, `islower`, `toupper`, `tolower` |
| Математика | `asin`, `acos`, `atan`, `sinh`, `cosh`, `tanh`, `log10`, `log2`, `trunc`, `cbrt`, `fmod`, `hypot`, `isnan`, `isinf` |
| Ввод-вывод | `puts`, `putchar`, `getchar` |
| Окружение | `getenv`, `system` |
| Пределы | `INT_MAX`, `INT_MIN`, `INT64_MAX`, `INT64_MIN`, `DBL_MAX`, `NAN` |

`strchr`, `strrchr`, `strstr` возвращают индекс или `-1`. `toupper`/`tolower` принимают
код символа или строку и возвращают код. Функции с указателями и файловыми
дескрипторами (`malloc`, `fopen`, `printf` и т.п.) намеренно не выставлены — для них
есть безопасные обёртки `read_file`, `write_file`, `print`.

## Графика (raylib)

Графика доступна через глобальный словарь `gfx`:

```python
gfx.init(960, 540, "Окно")
while not gfx.should_close():
    gfx.begin()
    gfx.clear(10, 12, 24)
    gfx.circle(480, 270, 80, gfx.rgba(255, 180, 80))
    gfx.text(20, 20, "Привет!", 24, gfx.rgba(230, 240, 255))
    gfx.end()
gfx.close()
```

Основные функции:

- Окно: `gfx.init(w, h, title)`, `gfx.close()`, `gfx.should_close()`, `gfx.begin()`, `gfx.end()`,
  `gfx.set_fps(n)`, `gfx.width()`, `gfx.height()`.
- Рисование: `gfx.clear(r, g, b)`, `gfx.circle(x, y, r, color)`, `gfx.circle_lines`,
  `gfx.rect(x, y, w, h, color)`, `gfx.rect_lines`, `gfx.line`, `gfx.triangle`, `gfx.poly`,
  `gfx.text(x, y, text, size, color)`, `gfx.draw_fps(x, y)`, `gfx.screenshot(path)`.
- Ввод: `gfx.key("a")`, `gfx.key_pressed("space")`, `gfx.key_released("esc")`,
  `gfx.mouse_button(0)`, `gfx.mouse_pressed(0)`, `gfx.mouse_x()`, `gfx.mouse_y()`, `gfx.wheel()`.
- Время: `gfx.time()`, `gfx.dt()`, `gfx.fps()`.
- Цвета: `gfx.rgba(r, g, b, [a])`, `gfx.color(r, g, b)`, `gfx.random_color()`.

Имена клавиш: `a`–`z`, `0`–`9`, `space`, `enter`, `escape` / `esc`, `left`, `right`, `up`,
`down`, `shift`, `ctrl`, `alt`, `tab`, `backspace`, `delete`, `home`, `end`, `pageup`, `pagedown`.

## Примеры

- `examples/hello.isk` — базовый обзор языка.
- `examples/fib.isk` — рекурсия, циклы, замер времени.
- `examples/particles.isk` — интерактивные частицы на raylib.
- `examples/mathx.isk`, `examples/geometry.isk` — модули.
- `examples/use_module.isk` — импорт модулей.
- `tests/basics.isk` — набор проверок языка.

## Устройство

```
src/
  value.h/.c     значения, объекты, куча, GC
  lexer.h/.c     токенизация с учётом отступов
  ast.h/.c       узлы AST
  parser.h/.c    рекурсивный парсер
  opcodes.h      набор байткод-инструкций
  compiler.h/.c  AST -> байткод, области видимости, замыкания
  vm.c           стековая VM, вызовы, итерация, GC
  builtins.c     встроенные функции
  gfx.c          привязки raylib
  main.c         CLI и REPL
vendor/raylib/   raylib 6.2.0 (заголовок и статические библиотеки)
```

## Ограничения

- Динамическая типизация: ошибки типов обнаруживаются во время выполнения.
- Нет классов и модулей; функции, списки и словари покрывают большинство задач.
- Однострочные составные блоки после `:` разбираются как единый блок до конца строки;
  для вложенных условий и циклов лучше использовать отступы.
