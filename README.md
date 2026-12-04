<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/tachbit-logo-dark.svg">
    <img src="assets/tachbit-logo-light.svg" alt="Tachbit" width="320">
  </picture>
</p>

# Tachbit 1.3

[English](README.en.md) · лицензия MIT ([LICENSE](LICENSE)) · полный справочник по языку: [docs/guide.md](docs/guide.md)

## Описание

Tachbit — язык, который читается почти как Python, а работает со скоростью C. Компилятор написан на самом Tachbit и собирает сам себя. Ошибки он объясняет простыми словами ещё до запуска.

```
func add(a: int, b: int)
    return a + b

func main()
    print(add(a: 7, b: 8))
```

Что есть в языке:
- **основа:** функции, `int`, `dec`, `bool`, текст, списки, `dict`, `obj`, `enum` и `match`, ярлыки `link`, несколько ответов `gives`, ошибки `fail`, `try`, `or`, `else err`, модули `use`;
- **скорость одним словом:** `on all cores` и `shared` (все ядра), `background` и `.wait`, каналы `channel`, `move`, `by columns`, `by vec` (SIMD), `temp`, `together`;
- **защита:** компилятор сам ловит гонки между ядрами, вечные замки и ярлыки в пустоту; ненужная память убирается сама;
- **3D как в больших движках (1.3):** модели и анимации из Blender (`.glb`) с материалами PBR, свои шейдеры на самом Tachbit (`gpu func`), лампы и тени, частицы, свечение и сглаживание на весь экран, большие миры с подгрузкой; подробнее — раздел «3D и игры» ниже;
- **окна и игры:** окно, мышь, клавиши, картинки, шрифты TTF, 2D и 3D на видеокарте (Metal на Mac, Vulkan на Linux и Windows), несколько настоящих окон, полный экран и мышь для шутера; буфер обмена, курсор мыши, резкость на Retina; библиотека окон `lib/ui.tb` (раскладка `ui.hbox` / `ui.vbox` без координат, темы, поля с выделением, списки, меню, вкладки, ползунки, подсказки, перетаскивание, окна внутри программы) и файловый менеджер `examples/apps/files`;
- **своё ядро ОС:** `tb bare` делает 64-битное ядро без ОС (вся программа через LLVM, без C); `danger` для адресов, портов, `asm`, прерываний и памяти руками (`new_mem`, `free_mem`, `grow_mem`, `copy_mem`, `fill_mem`); `shape` — раскладка байтов для регистров и пакетов (`u8`…`u64`, `i8`…`i64`, `bits N`, `bytes N`, `big`);
- **системный уровень:** звать C (`use c "библиотека"`) и быть библиотекой для C (`func … for c`, `tb lib`), области памяти `zone_*`, `syscall`, `shared x += 1` без замка.

Работает на Mac, Linux и Windows. Нужен только компилятор C (`clang` или `gcc`): Tachbit пишет LLVM или C, а он делает из этого программу.

## Команды

Установка одной командой (Mac и Linux, нужен `cc`; на Mac: `xcode-select --install`):

```
curl -fsSL https://raw.githubusercontent.com/superbro456/Tachbit/main/tools/get.sh | sh
```

Через Homebrew: `brew tap superbro456/tachbit https://github.com/superbro456/Tachbit && brew install --HEAD tachbit`.
Сайт: https://superbro456.github.io/Tachbit/ (исходник `docs/index.html`). Как выпустить язык: `docs/publish.md`.

Сообщения компилятора и программ — на русском или английском: язык берётся из системы, поменять — `tb lang ru` / `tb lang en` (или `TB_LANG=ru`). Переводы — в `compiler/lang/en.tsv` (после правки: `python3 tools/embed_lang.py`).

Из клона репозитория, один раз и после каждого `git pull`:

```
./tools/install.sh                 # Mac и Linux: команда tb в PATH
./tools/install_vscode.sh          # подсветка и запуск в VS Code
```

На Windows: `download/Tachbit-Setup.exe` (новая версия ставится поверх старой как обновление) или `powershell -ExecutionPolicy Bypass -File tools\install.ps1`.

Расширение для VS Code (подсказки, F12, ошибки в коде): `download/tachbit-vscode.vsix` → в VS Code Cmd/Ctrl+Shift+P → «Extensions: Install from VSIX...». Для Cursor и VSCodium — в Open VSX по слову «Tachbit».

| Команда | Что делает |
|---|---|
| `tb new shop` | новый проект: папка `shop/` с `main.tb` |
| `tb start shop` | собрать и запустить проект (или файл) |
| `tb run файл.tb` | собрать и сразу запустить |
| `tb build файл.tb` | сделать программу рядом с файлом |
| `tb check файл.tb` | только найти ошибки |
| `tb bare файл.tb` | ядро без ОС (запуск: `tools/kernel.sh файл.tb`) |
| `tb lib файл.tb` | библиотека для C: `libфайл.a` и `файл.h` (функции с `for c`) |
| `tb ll файл.tb` / `tb c файл.tb` | показать, что получилось на LLVM / C |
| `--c`, `--llvm` | собрать через C или всегда через LLVM |

Переключатели при запуске:

| Переменная | Что делает |
|---|---|
| `TB_MEM_CHECK=1` | ловить чтение после `free_mem`, выход за край блока, второе освобождение, утечки |
| `TB_GPU=0` | рисовать на процессоре |
| `TB_GPU_CHECK=1` | рисовать и на видеокарте, и на процессоре и сверять каждый кадр |
| `TB_GPU_INFO=1` | сказать, чем рисуем |
| `TB_FPS_FREE=1` | не ждать экран (для замеров) |
| `TB_GC_STATS=1` | печатать каждую уборку памяти |
| `NO_COLOR=1` | ошибки без цвета |

### Слова языка

| Слово | Для чего |
|---|---|
| `func`, `return`, `gives` | функция, её ответ, несколько именованных ответов |
| `int`, `dec`, `bool`, `text` | целое (64 бита), дробь, `true` / `false`, текст |
| `list`, `dict` | список, словарь «ключ → значение» |
| `obj`, `enum`, `shape` | свой тип с качествами, набор вариантов, раскладка байтов в памяти |
| `const`, `link` | нельзя менять, ярлык на чужое значение |
| `if`, `else`, `match` | условие, разбор по вариантам |
| `each … in`, `count … from … to`, `repeat … times`, `repeat while` | циклы |
| `skip`, `stop` | следующий шаг цикла, выйти из цикла |
| `and`, `or`, `not`, `true`, `false` | логика |
| `fail`, `try`, `or`, `else err` | ошибка, передать её выше, запасное значение, свой ответ на ошибку |
| `use`, `modpub`, `modpri` | подключить файл, видно другим файлам, только своему |
| `use c`, `for c` | звать функции C; функция, которую зовёт C |
| `on all cores`, `shared`, `lock`, `unlock` | цикл на всех ядрах, общая переменная (`+=` и `-=` к ней — без замка), замок |
| `background`, `.wait`, `channel`, `move` | работа в фоне, забрать её ответ, очередь между потоками, отдать список без копии |
| `temp`, `together`, `by columns`, `by vec`, `by N` | временная память, память вперёд, хранение колонками, SIMD, куски |
| `danger`, `at`, `big`, `u8`…`u64`, `i8`…`i64`, `f32`, `bits`, `bytes` | железо: адреса, порты, `asm`, память руками, зоны, `syscall`, вызовы C, поля `shape` |
| `on keyboard`, `on timer`, `on interrupt N` | функция-обработчик прерывания (ядро без ОС) |

## Использование

Короткая шпаргалка: что и в каком случае пишется. Все слова с примерами — в [docs/guide.md](docs/guide.md).

**Переменные и типы.** Тип обычно не пишут, компилятор узнаёт его сам. Тип пишут, когда значения ещё нет или нужен другой тип:
```
x = 5                    // int: целое, 64 бита
price = 9.5              // dec: дробь
ok = true                // bool
name = "Ali"             // text
total = int 0            // тип явно
avg = dec 0              // дробь, хотя написан 0
names = list text        // пустой список текста
ages = dict text int     // пустой словарь: ключ text, значение int
const limit = 100        // нельзя менять
```
`7 / 2` у целых даёт `3`. Нужна дробь — пусть хотя бы одно число будет `dec`: `7.0 / 2`.
Типы `u8`…`u64`, `i8`…`i64` (и `f32`) пишутся **только** в полях `shape` и в функциях `use c`; в остальном коде любое целое — `int`.

**Функции.** У параметров тип пишется всегда, у ответа — никогда (его видно по `return`). Несколько ответов — через `gives`:
```
func area(w: int, h: int)
    return w * h

func divide(a: int, b: int) gives q: int, r: int
    q = a / b
    r = a % b

func main()
    print(area(3, 4))            // по порядку
    print(area(h: 4, w: 3))      // по именам
    q, r = divide(17, 5)
```
`link` в параметре — когда функция должна поменять чужое число: `func hit(link hp, damage: int)`, вызов `hit(u.hp, 3)`. Списки и `obj` и так передаются ярлыком.

**Свои типы.**
- `obj` — когда у вещи несколько качеств: `obj User` и ниже `name: text`, `age: int`; создать: `u = User(name: "Ali", age: 20)`.
- `enum` — когда значение одно из нескольких: `enum Status` и ниже `new`, `paid`; значение `Status.paid`, разбор `match s`, а ниже сами варианты (`paid` и под ним действие; `new, sent` — один ответ на два; `else` — всё остальное).
- `shape` — когда байты уже лежат в памяти (регистр, пакет): поля `u8`…`i64`, `bits N`, `bytes N`, `big`; `p = Ip4 at адрес` внутри `danger`.

**Ошибки.** Функция с `fail` или `try` внутри может сломаться, и компилятор не даст вызвать её просто так:
```
data = try read_file("a.txt")       // сломалась — сломается и эта функция
n = to_int(s) or 0                   // сломалась — взять 0
f = read_file("a.txt") else err      // свой ответ
    print(err)
    return
```

**Циклы.** `each x in nums` — по списку, тексту, dict или каналу; `count i from 1 to 10` — по числам (10 входит); `repeat 3 times`; `repeat while x > 0`.

**Скорость — одно слово, когда нужно:**
- `on all cores` в конце строки цикла — работа большая и шаги друг от друга не зависят; общий счёт копить в `shared`;
- `background f(...)` и потом `.wait` — две разные работы одновременно;
- `temp` — блок создаёт много временных текстов и списков;
- `obj … by columns` — большой список obj, а цикл читает одно-два качества;
- `each x in nums by vec` — простая математика над длинным списком чисел.

**Железо и ОС.** Всё про адреса — внутри `danger`: `read32`, `write8`, `port_out8`, `asm`, `new_mem` / `free_mem`, `shape … at`. Ядро без ОС собирается командой `tb bare`.
- много кусков на одно время (кадр, запрос, разбор файла) — `zone_new`, `zone_take`, потом разом `zone_clear` или `zone_free`;
- общий счётчик для ядер и `background` — `shared hits = int 0` и `hits += 1`, замок не нужен;
- что-то, чего нет в языке, есть в ОС — `syscall(номер, ...)` (Linux и Mac).

**Связь с C.** Нужна готовая библиотека C — блок `use c`, вызов внутри `danger`:
```
use c "sqlite3"                      // или файл рядом: use c "my.c"; без имени — libc
    func sqlite3_libversion() gives text

func main()
    danger
        print(sqlite3.sqlite3_libversion())
```
Нужно, чтобы Tachbit звала программа на C — `for c` у функции и `tb lib файл.tb` (получатся `libфайл.a` и `файл.h`):
```
func add(a: int, b: int) for c
    return a + b
```

**Окна.** `try window_open(800, 600, "Игра")`, потом цикл `repeat while window_alive()`; кнопки и поля — `use ui`.

## 3D и игры (1.3)

Модели, персонажей и уровни делают в Blender и сохраняют в `.glb` (File → Export → glTF 2.0). Tachbit сам берёт оттуда сетки, кости, анимации и материалы, а сама игра пишется на Tachbit:

```
use model

func main()
    try window_open(1280, 720, "Игра")
    hero = try model.load("hero.glb")     // материалы Blender приходят сами
    model.fit(hero, 1.8)
    model.build(hero)
    t = 0.0
    repeat while window_alive()
        t += frame_ms() / 1000.0
        sunlight(0.5, 0.8, -0.4, 0.3)
        shadows(16)
        clear_window(rgb(30, 34, 44))
        camera(0, 2, -5, 0, 1, 0)
        model.play(hero, "run", t)
        model.draw(hero, 0, 0, 0, 0, 0, 0)
        screen_shader("glow")
```

| Что | Слова | Пример |
|---|---|---|
| модели и анимации | `model.load` (OBJ, glTF, GLB), `model.build`, `model.draw`, `model.play`, `model.joint` | `examples/apps/walker` |
| материалы как в Blender | металл, шероховатость, карты нормалей и металла, свечение, прозрачность — из файла сами; `model.materials` | `examples/apps/blender_look` |
| свет и тени | `sunlight`, `point_light`, `spot_light`, `shadows`, `light_shadow`, `fog` | `examples/apps/pbr_room` |
| свои шейдеры | `gpu func` (точка `pixel`, угол `corner`, экран `screen`), `mesh_shader`, `shader_set`, `shader_image`; готовые в `lib/shaders.tb`: `pbr`, `standard`, `toon`, вода, огонь, небо, ветер, голограмма, растворение | `examples/basics/shader_scene.tb`, `examples/apps/cube_man` |
| эффекты на весь кадр | `screen_shader`, `screen_set`: свечение (bloom), сглаживание (FXAA), туман по глубине, цвет, виньетка, контур, размытие | `examples/apps/pbr_room` (клавиша X) |
| частицы | `shaders.particles(n, "fire")`: огонь, дым, искры, фонтан, снег; десятки тысяч, считает видеокарта | `examples/apps/campfire` |
| большие миры | `mesh_simplify`, `mesh_lod`, `mesh_far` (дальнее проще или не рисуется), отсечение невидимого само, `mesh_free`; подгрузка кусков `use stream` | `examples/apps/big_world` |
| окна и управление | `window_new`, `window_fullscreen`, меню системы `menu_add` `menu_pick` `menu_native`, `mouse_lock`, `mouse_dx`, `mouse_dy`, геймпад `pad_*`, звук в 3D `play_sound_at` | `examples/basics/look_around.tb` |

Шейдеры пишутся на Tachbit, а компилятор сам делает из них код для видеокарты: SPIR-V для Vulkan, MSL для Metal и C для рисования на процессоре. Свет из сцены Blender не переносится, лампы ставятся в коде.

## Тесты и замеры

| Команда | Что проверяет | Сейчас |
|---|---|---|
| `./tests/run_tests.sh` | программы через C: `tests/ok` (вывод), `tests/err` (ошибки), `tests/mod` (модули) | 231 из 231 |
| `./tests/run_tests_llvm.sh` | те же программы через LLVM | 231 из 231 |
| `./tests/run_bare.sh` | ядра без ОС в QEMU | 72 из 72 |
| `./tests/run_gpu.sh` | видеокарта рисует точка в точку как процессор | 44 из 46 на Linux (Vulkan, llvmpipe); 2 — давнее расхождение в 15 точках в `tests/gpu/shapes.tb`; шейдеры 1.3 на Mac (Metal) ещё не проверены |
| `./tests/run_sound.sh` | звук в файл: длина, частота, лево/право в 3D, не трещит (LLVM и C) | 2 из 2 |
| `./tests/run_lib.sh` | библиотеки `lib/*.tb`: physics, anim, model, stream, svg, online, vec, hash, zip, re, web (+http), csv, flags, check (LLVM и C) | 32 из 32 |
| `tb test [папка]` | свои тесты `*_test.tb` с библиотекой `check` | — |
| `./tests/run_clib.sh` | `tb lib`: программа на C зовёт функции Tachbit | 1 из 1 |

После намеренной правки эталоны обновляются флагом `--update`.

Скорость: `./tests/bench/run.sh` решает одни и те же задачи на Tachbit, C и Python. MacBook Pro, Intel i9:

| Задача | Tachbit | C | Python |
|---|---|---|---|
| `fib(40)` | 0.25 с | 0.24 с | 14.9 с |
| простые числа до 20 млн | 0.07 с | 0.10 с | 7.8 с |
| все ядра (`on all cores`) | 0.21 с | 1.23 с | 50.2 с |
| колонки (`by columns`) | 0.81 с | 1.32 с | 34 с |
| временная память (`temp`) | 0.18 с | 1.95 с | 3.5 с |
| SIMD (`by vec`) | 0.16 с | 0.29 с | 15 с |
| физика, 10 000 шаров | 0.43 с | 0.42 с | |

Там, где Tachbit быстрее, у него одно слово (`on all cores`, `temp`), а в C ту же хитрость пишут вручную. С той же хитростью C его догоняет: оба в конце идут через clang. Подробный разбор лежит в [docs/guide.md](docs/guide.md).

3D на видеокарте (Mac, AMD Radeon Pro 5500M, `tests/bench/cubes.tb`): 14 400 кубов, 172 800 треугольников в кадре, 487 кадров/с.

## Ядро заморожено (1.2, 1.3)

С версии 1.2 ядро языка заморожено: компилятор, правила записи (синтаксис) и встроенные слова больше не меняются. Программа, которая собирается на 1.2, будет собираться и дальше. 1.3 — единственное решённое отдельно дополнение: полное 3D и несколько настоящих окон; старые программы собираются как раньше.

- **Что можно менять:** библиотеки в `lib/` и новые библиотеки поверх языка, приложения, Omnium, примеры, исправления ошибок в компиляторе и ускорения, которые не меняют смысл программ.
- **Что нельзя без отдельного решения:** новые слова языка, новые встроенные функции, изменение смысла существующих слов.
- **Что сознательно не вошло:** проверка переполнения `int` в сумме `on all cores` и `by vec`.

Новое сначала пробуем сделать библиотекой на Tachbit. Если без нового слова никак, это решается отдельно и выходит следующей версией.

## Версии

| Версия | Что появилось |
|---|---|
| 1.3 | `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2`, `pow`, `exp`, `log`, `floor`, `ceil`, `pi()`; несколько ответов сразу в ячейки и качества (`xs[k], p.y = f()`); мягкие слова языка (`times`, `from`, `to`, `in` ...) можно брать именами; полное 3D (раздел «3D и игры»): лампы и тени, туман, стекло, кости и анимации из `.glb`, материалы как в Blender, свои шейдеры `gpu func`, эффекты на весь кадр, частицы, большие миры с упрощёнными копиями и подгрузкой (`lib/stream.tb`); несколько настоящих окон `window_new`, полный экран `window_fullscreen`, мышь для шутера `mouse_lock` |
| 1.4 (в работе) | сетевая игра: быстрые сообщения `udp_open`, `udp_send`, `udp_receive`, `udp_from`, `udp_from_port`, `net_ready` и библиотека `lib/online.tb` (открыть игру, подключиться, плавное движение чужих игроков, точные события); пример `examples/apps/online_star`; скорость: `TB_HUD=1` — полоска замеров в окне, кэш шейдеров на диске (второй запуск без рывка), свёрнутое окно — 10 кадров в секунду; готовая камера `lib/cam.tb` (вращение мышью, колёсико, от первого лица, за героем) и слова `mouse_right`, `mouse_middle`; остров: 10 островов, мастерская, день / вечер / ночь; сила солнца `sun_power` (тёмная лунная ночь); гладкие края в 3D: углы треугольников с точностью 1/16 точки и сглаживание по кадрам TAA (сдвиги камеры — решётка Фибоначчи 34) само, без настроек (`TB_TAA=0` — выключить); рёбра как в Blender — эффект `edges` (в `use mood` включён сам), примеры `world_demo` и `mood_demo` в Retina (`window_sharp`); картины и модели формулами `lib/sdf.tb` (SDF: формы, шум, свет, тени, отражения, облака; модель в OBJ), слова `save_frame` (кадр в PNG) и `gpu_value` (gpu func на процессоре), примеры `examples/art`; движок, этап 2: умения вещей `on_start`, `on_frame`, `on_click`, `on_hit` в `lib/world.tb` (функция `on_...` из главного файла заменяет одноимённую в библиотеке), пример `abilities_demo` |
| 1.2 (ядро заморожено) | сеть `net_*`; текст по буквам (`len`, `s[i]`, `cut`, `find`, `each`) и слова для байтов `byte_len`, `byte_at`, `byte_char`; переполнение `int` — ошибка; геймпад `pad_*`; 3D: `draw_mesh_rot`, `sunlight`, `mesh_image`, `mesh_add_uv`;  системный уровень: `use c` (звать C), `for c` и `tb lib` (библиотека для C), `zone_*`, `syscall`, `shared x += 1` без замка; `shape` — раскладка байтов для драйверов (`u8`…`i64`, `bits N`, `bytes N`, `big`, `Packet at адрес`); память руками в `danger`: `new_mem`, `free_mem`, `grow_mem`, `copy_mem`, `fill_mem` и `TB_MEM_CHECK=1`; шрифты TTF, горячие клавиши, колесо и боковые кнопки мыши, буфер обмена (`clipboard_get`, `clipboard_set`), курсор (`set_cursor`), Retina (`window_sharp`, `window_scale`), библиотека окон `lib/ui.tb`, «Файлы»; видеокарта = процессор и на AMD; звук (`load_sound`, `play_sound`, `play_sound_at`, `listener` ...: микшер, 3D с задержкой между ушами и Доплером, ограничитель), библиотеки `lib/physics.tb` (тела, столкновения, лучи) и `lib/anim.tb` (плавность, ключи, кости, переходы), `lib/model.tb` (готовые модели OBJ, glTF, GLB), пример «Площадка» |
| 1.1 | уборка памяти; весь язык через LLVM; окна, картинки, 2D и 3D на видеокарте |
| 1.0 | каналы, `move`, `enum` и `match`, JSON, `http_get`, время, понятные ошибки сборки, MIT |
| 0.9 | защита: гонки между ядрами, вечные замки, ярлыки в пустоту |
| 0.7 | скорость: `on all cores`, `shared`, `by columns`, `temp`, `by vec`, `together`, `background`; ядро без ОС (`tb bare`, `danger`, прерывания, задачи) |
| 0.5 | компилятор на самом Tachbit, собирает сам себя |
| 0.3 | ошибки, `dict`, библиотека, модули |
| 0.2 | `obj`, списки, `link`, `gives` |
| 0.1 | первый компилятор |
