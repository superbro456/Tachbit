// функции библиотеки: внутри файла (static). Для --llvm файл .ll зовёт их через
// маленькие обёртки tb_x_* (их пишет компилятор в конце библиотеки), LTO встраивает всё обратно
#define TB_API static
#define TB_INL static inline
// то, что видно из .ll (shared, tb_show_N, tb_new_X, обёртки): с --llvm без static
#ifdef TB_LL
#define TB_LLV
#else
#define TB_LLV static
#endif
// Библиотека, которую Tachbit кладёт в начало каждой программы на C.
// Это обычный C. Компилятор на Tachbit встраивает этот текст через runtime_text.tb,
// который делает tools/embed_runtime.py. Поменял этот файл — запусти:
//     python3 tools/embed_runtime.py
#ifdef TB_BARE
//@include omnium/kernel/kernel.h
#else
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <pthread.h>
#include <unistd.h>
#include <stdint.h>
#include <sched.h>
#include <dirent.h>
#include <errno.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
// память с выравниванием (для сборщика мусора и др.): на Windows нет posix_memalign
TB_INL void *tb_aligned_alloc(size_t align, size_t n) {
#ifdef _WIN32
    return _aligned_malloc(n, align);
#else
    void *p = 0;
    return posix_memalign(&p, align, n) == 0 ? p : 0;
#endif
}
TB_INL void tb_aligned_free(void *p) {
#ifdef _WIN32
    _aligned_free(p);
#else
    free(p);
#endif
}
#ifdef _WIN32
// ---------- Windows (MinGW-w64: gcc или clang) ----------
// Пути, слова запуска и переменные окружения в Tachbit — UTF-8. Windows для
// «узких» функций (fopen, mkdir, getenv...) берёт кодовую страницу ANSI, и русские
// имена ломаются. Поэтому здесь свои обёртки через «широкие» функции (_wfopen...),
// а имена POSIX ниже подменяются на них — код библиотеки остаётся одним на все системы.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <io.h>
#include <fcntl.h>
#include <direct.h>
#include <malloc.h>
TB_API wchar_t *tb_wide(const char *s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, 0, 0);
    wchar_t *w = malloc((size_t)(n > 0 ? n : 1) * sizeof(wchar_t));
    if (!w) return 0;
    if (n <= 0) w[0] = 0; else MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}
TB_API char *tb_narrow(const wchar_t *w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, 0, 0, 0, 0);
    char *s = malloc((size_t)(n > 0 ? n : 1));
    if (!s) return 0;
    if (n <= 0) s[0] = 0; else WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, 0, 0);
    return s;
}
TB_API FILE *tb_win_fopen(const char *path, const char *mode) {
    wchar_t *p = tb_wide(path), *m = tb_wide(mode);
    FILE *f = p && m ? _wfopen(p, m) : 0;
    free(p); free(m);
    return f;
}
TB_API int tb_win_stat(const char *path, struct stat *st) {
    wchar_t *p = tb_wide(path);
    if (!p) return -1;
    // «папка/» с косой чертой в конце _wstat не находит
    size_t n = wcslen(p);
    while (n > 1 && (p[n - 1] == L'/' || p[n - 1] == L'\\') && p[n - 2] != L':') p[--n] = 0;
    struct _stat64 s;
    int r = _wstat64(p, &s);
    free(p);
    if (r != 0) return r;
    memset(st, 0, sizeof *st);
    st->st_mode = s.st_mode;
    st->st_size = (_off_t)s.st_size;
    st->st_mtime = (time_t)s.st_mtime;
    return 0;
}
TB_API int tb_win_mkdir(const char *path) { wchar_t *p = tb_wide(path); int r = p ? _wmkdir(p) : -1; free(p); return r; }
TB_API int tb_win_rmdir(const char *path) { wchar_t *p = tb_wide(path); int r = p ? _wrmdir(p) : -1; free(p); return r; }
TB_API int tb_win_unlink(const char *path) { wchar_t *p = tb_wide(path); int r = p ? _wunlink(p) : -1; free(p); return r; }
// как в POSIX: файл на месте назначения заменяется (обычный rename на Windows так не умеет)
TB_API int tb_win_rename(const char *from, const char *to) {
    wchar_t *a = tb_wide(from), *b = tb_wide(to);
    int ok = a && b && MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING);
    DWORD e = ok ? 0 : GetLastError();
    free(a); free(b);
    if (ok) return 0;
    errno = e == ERROR_NOT_SAME_DEVICE ? EXDEV : e == ERROR_ACCESS_DENIED ? EACCES : ENOENT;
    return -1;
}
// getenv в UTF-8; ответ живёт до конца программы (их мало и они короткие).
// HOME на Windows обычно нет: тогда это USERPROFILE (C:\Users\имя)
TB_API char *tb_win_getenv(const char *name) {
    wchar_t *n = tb_wide(name);
    const wchar_t *v = n ? _wgetenv(n) : 0;
    if (!v && strcmp(name, "HOME") == 0) v = _wgetenv(L"USERPROFILE");
    free(n);
    return v ? tb_narrow(v) : 0;
}
// cmd.exe /c убирает первую и последнюю кавычку, если кавычек больше двух:
// поэтому команда целиком берётся ещё в одни кавычки
TB_API wchar_t *tb_win_cmd(const char *command) {
    size_t n = strlen(command);
    char *q = malloc(n + 3);
    if (!q) return 0;
    q[0] = '"'; memcpy(q + 1, command, n); q[n + 1] = '"'; q[n + 2] = 0;
    wchar_t *w = tb_wide(q);
    free(q);
    return w;
}
TB_API int tb_win_system(const char *command) {
    wchar_t *c = tb_win_cmd(command);
    int r = c ? _wsystem(c) : -1;
    free(c);
    return r;
}
TB_API FILE *tb_win_popen(const char *command, const char *mode) {
    wchar_t *c = tb_win_cmd(command), *m = tb_wide(mode);
    FILE *f = c && m ? _wpopen(c, m) : 0;
    free(c); free(m);
    return f;
}
// папка: _wopendir / _wreaddir, имена — в UTF-8
struct tb_win_dirent { char d_name[MAX_PATH * 4]; };
typedef struct { _WDIR *d; struct tb_win_dirent e; } tb_win_dir;
TB_API tb_win_dir *tb_win_opendir(const char *path) {
    wchar_t *p = tb_wide(path);
    _WDIR *d = p ? _wopendir(p) : 0;
    free(p);
    if (!d) return 0;
    tb_win_dir *r = calloc(1, sizeof *r);
    if (!r) { _wclosedir(d); return 0; }
    r->d = d;
    return r;
}
TB_API struct tb_win_dirent *tb_win_readdir(tb_win_dir *d) {
    struct _wdirent *e = _wreaddir(d->d);
    if (!e) return 0;
    if (WideCharToMultiByte(CP_UTF8, 0, e->d_name, -1, d->e.d_name, sizeof d->e.d_name, 0, 0) <= 0) d->e.d_name[0] = 0;
    return &d->e;
}
TB_API int tb_win_closedir(tb_win_dir *d) { _wclosedir(d->d); free(d); return 0; }
// цвет в консоли — только если удалось включить ESC-последовательности (Windows 10+)
TB_API int tb_win_vt = 0;
TB_API int tb_win_isatty(int fd) { return tb_win_vt && _isatty(fd); }
// число ядер
#ifndef _SC_NPROCESSORS_ONLN
#define _SC_NPROCESSORS_ONLN 84
#endif
TB_API long tb_win_sysconf(int what) {
    (void)what;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return (long)si.dwNumberOfProcessors;
}
#define fopen(p, m) tb_win_fopen(p, m)
#define stat(p, s) tb_win_stat(p, s)
#define mkdir(p, mode) tb_win_mkdir(p)
#define rmdir(p) tb_win_rmdir(p)
#define unlink(p) tb_win_unlink(p)
#define rename(a, b) tb_win_rename(a, b)
#define getenv(n) tb_win_getenv(n)
#undef popen
#undef pclose
#define popen(c, m) tb_win_popen(c, m)
#define pclose(f) _pclose(f)
#define DIR tb_win_dir
#define dirent tb_win_dirent
#define opendir(p) tb_win_opendir(p)
#define readdir(d) tb_win_readdir(d)
#define closedir(d) tb_win_closedir(d)
#define isatty(fd) tb_win_isatty(fd)
#define sysconf(x) tb_win_sysconf(x)
#define localtime_r(t, r) (localtime_s((r), (t)) == 0 ? (r) : 0)
#endif
#endif

// подсказки для clang / gcc: ошибка бывает редко, а tb_crash не возвращается
#if defined(__GNUC__)
#define TB_RARE(x) __builtin_expect(!!(x), 0)
#define TB_COLD __attribute__((cold, noreturn, noinline))
#else
#define TB_RARE(x) (x)
#define TB_COLD
#endif

// список: кусок памяти, len элементов по size байт, место на cap
typedef struct { char *data; long long len; long long cap; long long size; } tb_list;

// ---------- язык сообщений: русский или английский ----------
// TB_LANG=en/ru, иначе файл ~/.tachbit/lang (его пишет tb lang en/ru), иначе язык системы (LANG).
// tb_tr заменяет русские куски сообщения английскими по таблице tb_lang_tab.
#ifdef TB_BARE
#define tb_tr(s) (s)
#define tb_lang_en() 0
#else
// ---- TB_LANG_TAB (сделано tools/embed_lang.py, не правь руками) ----
static const char *const tb_lang_tab[] = {
    "net_ready(связь)  →  yes, если есть что прочитать (не ждёт)", "net_ready(connection)  →  yes if there is something to read (does not wait)",
    "sun_power(сила 0…1) — сила солнца: 1 — день, 0.15 — лунная ночь, 0 — только фон", "sun_power(strength 0…1) — sun strength: 1 — day, 0.15 — moonlit night, 0 — ambient only",
    "udp_open(5000)  →  гнездо для быстрых сообщений (0 — любой порт)", "udp_open(5000)  →  a socket for fast messages (0 — any port)",
    "udp_send(гнездо, \"127.0.0.1\", 5000, текст)", "udp_send(socket, \"127.0.0.1\", 5000, text)",
    "udp_receive(гнездо)  →  сообщение или \"\" (не ждёт)", "udp_receive(socket)  →  a message or \"\" (does not wait)",
    "udp_from()  →  адрес того, кто прислал последнее сообщение", "udp_from()  →  the address of whoever sent the last message",
    "udp_from_port()  →  порт того, кто прислал последнее сообщение", "udp_from_port()  →  the port of whoever sent the last message",
    "сообщение UDP больше 60 000 байт: раздели его или возьми net_send", "a UDP message is over 60 000 bytes: split it or use net_send",
    "menu_add(\"Файл/Сохранить\", \"cmd+s\")  —  пункт в меню системы (после window_open); \"Файл/-\" — черта, \"\" — без клавиши", "menu_add(\"File/Save\", \"cmd+s\")  —  an item in the system menu (after window_open); \"File/-\" — a separator line, \"\" — no key",
    "menu_pick()  →  какой пункт меню выбрали с прошлого раза: \"Файл/Сохранить\" (\"\" — никакой)", "menu_pick()  →  which menu item was picked since last time: \"File/Save\" (\"\" — none)",
    "menu_native()  →  есть меню системы? (Mac и Windows — да, Linux — нет: рисуй своё)", "menu_native()  →  is there a system menu? (Mac and Windows — yes, Linux — no: draw your own)",
    "text_keys()  →  команды правки текста от системы с прошлого раза: \"moveWordLeft: deleteBackward:\" (\"\" — ничего)", "text_keys()  →  text editing commands from the system since last time: \"moveWordLeft: deleteBackward:\" (\"\" — none)",
    "text_keys_native()  →  система сама толкует клавиши для текста? (Mac — да: смотри text_keys)", "text_keys_native()  →  does the system interpret keys for text itself? (Mac — yes: see text_keys)",
    "menu_add: пункт пишется как \"Меню/Пункт\", например \"Файл/Сохранить\"", "menu_add: an item is written as \"Menu/Item\", for example \"File/Save\"",
    "menu_add: сначала открой окно (window_open)", "menu_add: open a window first (window_open)",
    "menu_add: больше 256 пунктов меню не бывает", "menu_add: there can't be more than 256 menu items",
    "menu_add: клавиша «", "menu_add: key «",
    "» — нужна одна буква, цифра или знак, например \"cmd+s\"", "» — it needs one letter, digit or sign, for example \"cmd+s\"",
    "кусок живёт только внутри своего цикла: его можно читать и менять по номеру, ходить по нему each и передавать в функцию, но нельзя сохранять, растить .add и уменьшать .pop", "a piece lives only inside its loop: you can read and change it by number, go over it with each and pass it to a function, but you cannot keep it, grow it with .add or shrink it with .pop",
    "в background функция получает только int, dec, bool, text и channel (а список — через move: f(move xs)): списки и obj могли бы меняться сразу из двух мест", "in background a function gets only int, dec, bool, text and channel (and a list via move: f(move xs)): lists and obj could be changed from two places at once",
    "внутри on all cores эта функция меняет полученный список или obj, а он снаружи цикла: собери свой список или obj внутри цикла и передай его", "inside on all cores this function changes a list or obj it got, and that one is outside the loop: make your own list or obj inside the loop and pass it",
    "для ядра нужен clang (или инструменты LLVM: opt, llc, llvm-link): на Mac — xcode-select --install, на Linux — apt install clang", "a kernel needs clang (or LLVM tools: opt, llc, llvm-link): on Mac — xcode-select --install, on Linux — apt install clang",
    "пока жив ярлык на элемент этого списка или dict, его нельзя растить и уменьшать: память переедет, и ярлык поведёт в пустоту", "while a link to an element of this list or dict is alive, it cannot grow or shrink: the memory would move and the link would point to nothing",
    "из dict нельзя убирать ключи, пока по нему идёт each: часть ключей пропустится. Собери ключи в список и убери после цикла", "you cannot remove keys from a dict while each goes over it: some keys would be skipped. Collect the keys in a list and remove them after the loop",
    "этот список уже отдан в background через move: им больше пользоваться нельзя (можно дать ему новое значение: xs = [1, 2])", "this list was already given to background with move: it cannot be used any more (you can give it a new value: xs = [1, 2])",
    "через move пока отдают список или dict из int, dec, bool, text или channel: obj внутри могли бы быть видны ещё откуда-то", "for now move gives away only a list or dict of int, dec, bool, text or channel: obj inside could be seen from somewhere else",
    "draw_round(x, y, ширина, высота, радиус, \"углы\", цвет)  — углы: \"\" все, \"top\", \"bottom\", \"left\", \"right\", \"tl tr bl br\"", "draw_round(x, y, width, height, radius, \"corners\", color)  — corners: \"\" all, \"top\", \"bottom\", \"left\", \"right\", \"tl tr bl br\"",
    "внутри temp не видно списков, dict и obj снаружи (кроме списков чисел): создай данные внутри temp или передай числа", "lists, dict and obj from outside are not seen inside temp (except number lists): make the data inside temp or pass numbers",
    "у gpu func параметры int, dec, bool, а первым может быть p: pixel (точка), v: corner (угол) или s: screen (экран)", "gpu func parameters are int, dec, bool, and the first can be p: pixel, v: corner or s: screen",
    "эту shared меняет функция, которая идёт параллельно (background или on all cores): меняй её под замком  lock имя", "this shared is changed by a function that runs in parallel (background or on all cores): change it under a lock  lock name",
    "эта функция меняет список, а на его элемент смотрит живой ярлык: если список вырастет, ярлык поведёт в пустоту", "this function changes a list while a live link looks at its element: if the list grows, the link would point to nothing",
    "в цикле через move отдают только список, созданный в этом же шаге цикла: иначе на следующем шаге его уже нет", "in a loop move gives away only a list made in this same loop step: otherwise it is gone on the next step",
    "в функцию отдают ярлык на элемент списка и сам список: если функция вырастит список, ярлык поведёт в пустоту", "the function gets a link to a list element and the list itself: if the function grows the list, the link would point to nothing",
    "  tachbit app    файл.tb   сделать программу для Омниума (файл.oapp); --own — своим машинным кодом, без LLVM", "  tachbit app    file.tb   make a program for Omnium (file.oapp); --own — own machine code, without LLVM",
    "этот список виден ещё откуда-то (второе имя или лежит в другом списке/obj): move отдал бы его сразу двоим", "this list is seen from somewhere else (a second name, or it lies in another list/obj): move would give it to two at once",
    "в gpu func можно звать только встроенные числовые функции (sin, cos, mix, noise ...) и другие gpu func", "in gpu func you can call only built-in number functions (sin, cos, mix, noise ...) and other gpu func",
    "из temp наружу можно сохранить только int, dec или bool: текст, списки и obj удалятся в конце блока", "only int, dec or bool can be kept outside temp: texts, lists and obj are deleted at the end of the block",
    "spot_light(номер 0…7, x, y, z, куда x, куда y, куда z, ширина в градусах, цвет, дальность) — фонарь", "spot_light(number 0…7, x, y, z, look x, look y, look z, width in degrees, color, range) — a spotlight",
    " нельзя менять списки и obj снаружи цикла и то, что из них взято (свои, созданные внутри, — можно)", " you cannot change lists and obj from outside the loop, or what was taken from them (your own, made inside, are fine)",
    "подключение C-файлов через link будет в версии 0.9 (вместе с danger); файлы Tachbit подключает use", "connecting C files with link will come in version 0.9 (together with danger); use connects Tachbit files",
    "mouse_lock(true)  —  мышь для игр от первого лица: курсора нет, поворот — mouse_dx() и mouse_dy()", "mouse_lock(true)  —  mouse for first-person games: no cursor, turning — mouse_dx() and mouse_dy()",
    "у этого значения нет методов: они есть у списков (.add .pop) и dict (.has .remove .keys .values)", "this value has no methods: lists have them (.add .pop) and dict (.has .remove .keys .values)",
    "программа упала: ошибка памяти. Это ошибка Tachbit, а не твоя: пришли, пожалуйста, эту программу", "the program crashed: memory error. This is a Tachbit bug, not yours: please send this program",
    "skip и stop внутри lock работают только для циклов внутри lock: иначе замок останется закрытым", "skip and stop inside lock work only for loops inside lock: otherwise the lock would stay closed",
    "не получилось собрать библиотеку. Это ошибка Tachbit, а не твоя: твой код прошёл все проверки.", "could not build the library. This is a Tachbit bug, not yours: your code passed all checks.",
    "unlock пишется прямо в блоке lock, не внутри if и циклов: так всегда ясно, взят замок или нет", "unlock is written right in the lock block, not inside if or loops: that way it is always clear whether the lock is taken",
    "не получилось собрать программу. Это ошибка Tachbit, а не твоя: твой код прошёл все проверки.", "could not build the program. This is a Tachbit bug, not yours: your code passed all checks.",
    ", а где-то наоборот — две работы могут ждать друг друга вечно. Бери их везде в одном порядке", ", and somewhere the other way — two jobs can wait for each other forever. Take them in the same order everywhere",
    "  --llvm / --c   к build / run: собрать через LLVM (так и есть, если есть clang) или через C", "  --llvm / --c   for build / run: build through LLVM (the default if there is clang) or through C",
    "через move отдают только свою переменную, созданную в этой функции (не параметр и не ярлык)", "move gives away only your own variable made in this function (not a parameter and not a link)",
    "внутри lock return нельзя: замок останется закрытым; сохрани число снаружи и выйди из блока", "return is not allowed inside lock: the lock would stay closed; save the number outside and leave the block",
    "ярлык на элемент list bool нельзя: там каждый элемент — один бит, у бита нет своего адреса", "a link to an element of list bool is not allowed: each element there is one bit, and a bit has no address of its own",
    "функция вызывает сама себя раньше первого return со значением: поставь простой return выше", "the function calls itself before its first return with a value: put a simple return above",
    "внутри each ... by N return нельзя: сохрани число в переменную снаружи и выйди через stop", "return is not allowed inside each ... by N: save the number in an outside variable and leave with stop",
    "mouse_wheel()  →  на сколько шагов повернули колёсико: + вперёд, − назад, 0 — не крутили", "mouse_wheel()  →  how many steps the wheel turned: + forward, − back, 0 — not turned",
    "shadows(размер) — тени от солнца в квадрате размер × размер вокруг камеры; 0 — без теней", "shadows(size) — sun shadows in a size × size square around the camera; 0 — no shadows",
    "light_shadow(лампа 0…7, true) — лампа даёт тени на сетки со своими шейдерами (до 4 ламп)", "light_shadow(lamp 0…7, true) — the lamp casts shadows on meshes with their own shaders (up to 4 lamps)",
    "функция for c не может заканчиваться ошибкой: C не умеет её поймать; верни, например, -1", "a for c function cannot end with an error: C cannot catch it; return, for example, -1",
    "mesh_bounds(сетка, x, y, z, радиус) — шар, из которого сетка не выходит (для отсечения)", "mesh_bounds(mesh, x, y, z, radius) — a ball the mesh never leaves (for culling)",
    "mesh_free(сетка) — сетка больше не нужна: память отдаётся, номер достанется новой сетке", "mesh_free(mesh) — the mesh is not needed any more: memory is freed, the number goes to a new mesh",
    "функция может закончиться ошибкой: напиши  try f(),  f() or запасное  или  f() else err", "the function can end with an error: write  try f(),  f() or fallback  or  f() else err",
    "shared внутри on all cores можно только менять через += или -=, а читать — после цикла", "shared inside on all cores can only be changed with += or -=, and read after the loop",
    "функция с fail в background пока нельзя: пусть она отдаёт текст ошибки обычным выходом", "a function with fail cannot go to background yet: let it give the error text as a normal output",
    "у поля shape пишется размер: u8, u16, u32, u64, i8, i16, i32, i64, bits N или bytes N", "a shape field has a size: u8, u16, u32, u64, i8, i16, i32, i64, bits N or bytes N",
    "число не помещается в int: больше 9223372036854775807 или меньше -9223372036854775808", "the number does not fit in int: more than 9223372036854775807 or less than -9223372036854775808",
    "ярлык на элемент списка колонок нельзя: возьми ярлык на качество, например pts[i].x", "a link to an element of a column list is not allowed: take a link to a field, for example pts[i].x",
    "это может закончиться ошибкой: напиши  try ...,  ... or запасное  или  ... else err", "this can end with an error: write  try ...,  ... or fallback  or  ... else err",
    "список нельзя растить, пока по нему идёт each ... by N (и сам кусок растить нельзя)", "a list cannot grow while each ... by N goes over it (and the piece itself cannot grow)",
    "shader_image(сетка, слот 0…3, картинка) — картинка для tex_r(слот, u, v) в шейдере", "shader_image(mesh, slot 0…3, picture) — a picture for tex_r(slot, u, v) in the shader",
    "снаружи функций можно писать только use, func, gpu func, obj, enum, shape и shared", "outside functions you can write only use, func, gpu func, obj, enum, shape and shared",
    "шейдер точки, угла или экрана сам не зовут: его ставят mesh_shader и screen_shader", "a pixel, corner or screen shader is not called directly: mesh_shader and screen_shader set it",
    "draw_image_alpha(картинка, x, y)  — с настоящей прозрачностью (мягкие края, тени)", "draw_image_alpha(picture, x, y)  — with real transparency (soft edges, shadows)",
    "draw_shadow(x, y, ширина, высота, скругление, размер, цвет)  — мягкая тень вокруг", "draw_shadow(x, y, width, height, rounding, size, color)  — a soft shadow around",
    "  tb start имя [слова]     собрать проект и запустить (без имени — текущая папка)", "  tb start name [words]    build the project and run it (no name — current folder)",
    "  tachbit lib    файл.tb   библиотека для C: libфайл.a и файл.h (функции с for c)", "  tachbit lib    file.tb   a library for C: libfile.a and file.h (functions with for c)",
    ": это не адрес из new_mem или блок уже освобождён (точнее покажет TB_MEM_CHECK=1)", ": this is not an address from new_mem or the block is already freed (TB_MEM_CHECK=1 will show more)",
    "mesh_shader(сетка, \"water\") — свой шейдер (gpu func) на сетку; \"\" — обычный свет", "mesh_shader(mesh, \"water\") — your own shader (gpu func) on a mesh; \"\" — normal light",
    "bone_box(сетка, кость, x1, y1, z1, x2, y2, z2) — углы в коробке слушаются кости", "bone_box(mesh, bone, x1, y1, z1, x2, y2, z2) — corners in the box follow the bone",
    "key_down(\"left\")  — стрелки left right up down, space, enter, escape, буквы \"a\"", "key_down(\"left\")  — arrows left right up down, space, enter, escape, letters \"a\"",
    "функции C зовут внутри danger: C может испортить память, Tachbit её не проверит", "C functions are called inside danger: C can spoil memory, Tachbit will not check it",
    "внутри temp background нельзя: память блока удалится, пока функция ещё работает", "background is not allowed inside temp: the block memory would be deleted while the function still works",
    "в by vec переменную, которую копишь через += или -=, нельзя читать внутри цикла", "in by vec a variable accumulated with += or -= cannot be read inside the loop",
    "image_from_mem(адрес, байт)  →  номер картинки (PNG, JPEG, BMP, GIF из памяти)", "image_from_mem(address, bytes)  →  picture number (PNG, JPEG, BMP, GIF from memory)",
    "mesh_add_uv(сетка, x1, y1, z1, u1, v1, x2, y2, z2, u2, v2, x3, y3, z3, u3, v3)", "mesh_add_uv(mesh, x1, y1, z1, u1, v1, x2, y2, z2, u2, v2, x3, y3, z3, u3, v3)",
    "point_light(номер 0…7, x, y, z, цвет, дальность) — лампа светит во все стороны", "point_light(number 0…7, x, y, z, color, range) — a lamp shining in all directions",
    "fog(цвет, с какого расстояния, где уже весь цвет) — fog(0, 0, 0) убирает туман", "fog(color, from what distance, where it is all color) — fog(0, 0, 0) removes fog",
    "внутри temp return нельзя: сохрани число в переменную снаружи и выйди из блока", "return is not allowed inside temp: save the number in an outside variable and leave the block",
    "shared снаружи функций начинается с числа или true/false: shared ticks = int 0", "shared outside functions starts with a number or true/false: shared ticks = int 0",
    "bone_quat(сетка, кость, x, y, z, w) — поворот кости кватернионом (как в glTF)", "bone_quat(mesh, bone, x, y, z, w) — turn the bone by a quaternion (as in glTF)",
    "()  →  на сколько точек сдвинули мышь с прошлого раза (вправо и вниз — плюс)", "()  →  how many points the mouse moved since last time (right and down — plus)",
    "этот замок уже взят выше: второй lock с тем же именем ждал бы сам себя вечно", "this lock is already taken above: a second lock with the same name would wait for itself forever",
    "нет такого размера: u8, u16, u32, u64, i8, i16, i32, i64, bits N или bytes N", "no such size: u8, u16, u32, u64, i8, i16, i32, i64, bits N or bytes N",
    "ядро пока не собрать (это ошибка Tachbit, а не твоя): в LLVM не переводится ", "the kernel cannot be built yet (this is a Tachbit bug, not yours): LLVM cannot translate ",
    "TB_GPU_CHECK: смешивание на этой видеокарте не как округление к ближайшему: ", "TB_GPU_CHECK: blending on this GPU is not round-to-nearest: ",
    "функция с таким именем есть в двух модулях, напиши модуль: money.total(...)", "a function with this name is in two modules, name the module: money.total(...)",
    " нельзя менять переменную снаружи: сделай её shared и меняй через += или -=", " you cannot change an outside variable: make it shared and change it with += or -=",
    " нельзя менять списки и obj снаружи цикла (свои, созданные внутри, — можно)", " you cannot change lists and obj outside the loop (your own, made inside, are fine)",
    "у функции с несколькими gives return пишется без значения: он отдаёт выходы", "in a function with several gives, return is written without a value: it gives the outputs",
    "после background (service) пишется вызов функции: a = background load(name)", "after background (service) comes a function call: a = background load(name)",
    "window_sharp()  —  до window_open: окно в настоящих точках экрана (Retina)", "window_sharp()  —  before window_open: the window in real screen points (Retina)",
    " try нельзя: ядро не может остановить всю функцию, пиши  or  или  else err", " try is not allowed: the core cannot stop the whole function, write  or  or  else err",
    "по каналу each идёт просто: each x in ch (без on all cores, by vec и by N)", "each over a channel goes simply: each x in ch (without on all cores, by vec and by N)",
    "у самого shape есть только size (сколько байт); поля читают у адреса: p = ", "shape itself has only size (how many bytes); fields are read at an address: p = ",
    "window_use(окно)  —  рисовать, мышь и клавиши — в этом окне (0 — главное)", "window_use(window)  —  drawing, mouse and keys go to this window (0 — the main one)",
    "внутри lock each по каналу нельзя: пока ждёшь, замок держат все остальные", "each over a channel is not allowed inside lock: while you wait, everyone else is held by the lock",
    "прерывания бывают только в ядре без ОС: собери файл командой tachbit bare", "interrupts exist only in a kernel without an OS: build the file with tachbit bare",
    "стек переполнен: функция зовёт себя слишком глубоко (рекурсия без конца?)", "the stack is full: a function calls itself too deep (endless recursion?)",
    "blur_rect(x, y, ширина, высота, сила)  — размыть то, что уже нарисовано", "blur_rect(x, y, width, height, strength)  — blur what is already drawn",
    "clip_rect(x, y, ширина, высота)  — дальше 2D рисуется только внутри (вкладываются; clip_end — снять)", "clip_rect(x, y, width, height)  — draw 2D only inside from now on (nests; clip_end removes)",
    "clip_round(x, y, ширина, высота, радиус)  — как clip_rect, и углы скруглены", "clip_round(x, y, width, height, radius)  — like clip_rect, with rounded corners",
    "clip_end()  — снять последнюю обрезку clip_rect", "clip_end()  — remove the last clip_rect",
    "mesh_image(сетка, картинка) — картинка из load_image; -1 — без картинки", "mesh_image(mesh, picture) — a picture from load_image; -1 — no picture",
    "screen_shader(\"glow\") — пропустить весь кадр через gpu func с s: screen", "screen_shader(\"glow\") — pass the whole frame through a gpu func with s: screen",
    "save_frame(\"картина.png\") — сохранить кадр в PNG, когда он покажется (на window_alive)", "save_frame(\"picture.png\") — save the frame as PNG when it is shown (at window_alive)",
    "save_frame: не получилось записать %s\n", "save_frame: could not write %s\n",
    "gpu_value: нет gpu func %s(x: dec, y: dec, z: dec) gives d: dec\n", "gpu_value: there is no gpu func %s(x: dec, y: dec, z: dec) gives d: dec\n",
    "gpu_value(\"scene\", x, y, z)  →  число из gpu func с тремя dec (на процессоре)", "gpu_value(\"scene\", x, y, z)  →  a number from a gpu func with three dec (on the CPU)",
    "внутри by vec нельзя менять переменную снаружи: копи её через += или -=", "inside by vec you cannot change an outside variable: accumulate it with += or -=",
    "не получилось скачать (нет сети, нет curl или сервер ответил ошибкой): ", "could not download (no network, no curl or the server answered with an error): ",
    "слева от = через запятую пишутся имена, ячейки xs[i] или качества u.age", "left of = come names, cells xs[i] or fields u.age, separated by commas",
    "draw_mesh_rot(сетка, x, y, z, поворот, наклон, крен) — углы в градусах", "draw_mesh_rot(mesh, x, y, z, turn, tilt, roll) — angles in degrees",
    "pad_axis(0, \"lx\")  →  от -1 до 1: lx ly rx ry; курки l2 r2 — от 0 до 1", "pad_axis(0, \"lx\")  →  from -1 to 1: lx ly rx ry; triggers l2 r2 — from 0 to 1",
    " читает кадр только в самом шейдере экрана (s: screen), не в помощнике", " reads the frame only in the screen shader itself (s: screen), not in a helper",
    "mesh_lod(сетка, сетка попроще или -1, даль) — дальше рисовать попроще", "mesh_lod(mesh, simpler mesh or -1, distance) — draw the simpler one further away",
    "screen_image()  →  номер картинки: снимок того, что нарисовано сейчас", "screen_image()  →  picture number: a snapshot of what is drawn now",
    "у функции прерывания не бывает параметров и gives: её зовёт процессор", "an interrupt function has no parameters and no gives: the processor calls it",
    "после channel напиши, что по нему идёт: channel int, channel text ...", "after channel write what it carries: channel int, channel text ...",
    "у use c ниже с отступом пишутся функции C: func abs(x: i32) gives i32", "use c has C functions below, indented: func abs(x: i32) gives i32",
    "у функции C пишется тип: int, dec, bool, text, i8…i64, u8…u64 или f32", "a C function has a type: int, dec, bool, text, i8…i64, u8…u64 or f32",
    "mesh_shadow(сетка, false) — сетка не отбрасывает тень (небо, стекло)", "mesh_shadow(mesh, false) — the mesh casts no shadow (sky, glass)",
    "sunlight(к солнцу x, y, z, фон 0…1) — sunlight(0, 0, 0, 0) выключает", "sunlight(to the sun x, y, z, ambient 0…1) — sunlight(0, 0, 0, 0) turns it off",
    "такое имя у use c уже есть: файлы C с одинаковым именем не различить", "use c already has this name: C files with the same name cannot be told apart",
    "внутри lock receive() нельзя: пока ждёшь, замок держат все остальные", "receive() is not allowed inside lock: while you wait, everyone else is held by the lock",
    "each ходит по списку, по ключам dict, по каналу или по буквам текста", "each goes over a list, over dict keys, over a channel or over the letters of a text",
    "у match ниже с отступом пишутся варианты: paid  или  1, 2  или  else", "match has its variants below, indented: paid  or  1, 2  or  else",
    "on all cores в gpu func не бывает: шейдер и так идёт на тысячах ядер", "there is no on all cores in gpu func: a shader already runs on thousands of cores",
    "так называется встроенная функция языка, возьми для своей другое имя", "a built-in function of the language has this name, pick another name for yours",
    "enum к тексту пока не приписывается: print(s) печатает имя варианта", "an enum cannot be added to text yet: print(s) prints the variant name",
    "set_fps(кадров_в_секунду)  — 0: сколько успеет, без ожидания экрана", "set_fps(frames_per_second)  — 0: as fast as possible, no waiting for the screen",
    "listener(x, y, z, куда x, куда y, куда z)  — где уши и куда смотрят", "listener(x, y, z, look x, look y, look z)  — where the ears are and where they look",
    "image_scaled(картинка, w, h)  →  номер новой картинки этого размера", "image_scaled(picture, w, h)  →  number of a new picture of this size",
    "rgba(красный, зелёный, синий, непрозрачность)  — каждый от 0 до 255", "rgba(red, green, blue, opacity)  — each from 0 to 255",
    "раньше функция вернула int, а тут dec: сделай оба числа одного типа", "earlier the function returned int, and here dec: make both numbers the same type",
    "в together пишутся только новые переменные со значением: a = d[key]", "together takes only new variables with a value: a = d[key]",
    "on all cores и by vec внутри другого on all cores или by vec нельзя", "on all cores and by vec are not allowed inside another on all cores or by vec",
    "shape читает и пишет память по адресу: пиши это внутри блока danger", "shape reads and writes memory at an address: write this inside a danger block",
    "  tachbit ll     файл.tb   показать LLVM IR числовых функций (опыт)", "  tachbit ll     file.tb   show LLVM IR of number functions (experimental)",
    "этот шрифт не TrueType (контуры CFF/OTF пока не читаю): возьми .ttf", "this font is not TrueType (CFF/OTF outlines are not read yet): take a .ttf",
    "mesh_drawn()  →  сколько draw_mesh дошло до экрана в прошлом кадре", "mesh_drawn()  →  how many draw_mesh reached the screen in the last frame",
    "shared бывает int, dec или text: shared y = int 0, shared out = \"\"", "shared is int, dec or text: shared y = int 0, shared out = \"\"",
    "stop внутри on all cores нельзя: остальные ядра всё равно работают", "stop is not allowed inside on all cores: the other cores keep working anyway",
    "  tachbit bare   файл.tb   сделать ядро без ОС (файл.elf для QEMU)", "  tachbit bare   file.tb   make a kernel without an OS (file.elf for QEMU)",
    " работает только в ядре без ОС: собери файл командой tachbit bare", " works only in a kernel without an OS: build the file with tachbit bare",
    "syscall(номер, a, b, ...)  — все значения int (адреса тоже числа)", "syscall(number, a, b, ...)  — all values are int (addresses are numbers too)",
    "window_new(ширина, высота, \"заголовок\")  →  номер ещё одного окна", "window_new(width, height, \"title\")  →  number of one more window",
    "у dict нет такого метода (есть .has .remove .keys .values .clear)", "dict has no such method (there are .has .remove .keys .values .clear)",
    "строки в together не должны зависеть друг от друга, а здесь нужна", "lines in together must not depend on each other, but here this is needed:",
    "  tb lang en / tb lang ru  язык сообщений: английский или русский", "  tb lang en / tb lang ru  message language: English or Russian",
    "bone_add(сетка, родитель или -1, сустав x, y, z)  →  номер кости", "bone_add(mesh, parent or -1, joint x, y, z)  →  bone number",
    "bone_turn(сетка, кость, поворот, наклон, крен) — углы в градусах", "bone_turn(mesh, bone, turn, tilt, roll) — angles in degrees",
    "в ярлык link можно передать только переменную, u.age или nums[i]", "only a variable, u.age or nums[i] can be passed to a link",
    "функция с link ни разу не вызвана, поэтому тип ярлыка неизвестен", "a function with link is never called, so the link type is unknown",
    "  tachbit run    файл.tb [слова]   сделать программу и запустить", "  tachbit run    file.tb [words]   make a program and run it",
    "typed_text()  →  буквы, набранные с прошлого раза (\"\" — ничего)", "typed_text()  →  letters typed since last time (\"\" — nothing)",
    "ярлык на значение в dict нельзя: dict может переложить значения", "a link to a value in a dict is not allowed: the dict may move its values",
    "for c бывает только в обычной программе или библиотеке (tb lib)", "for c is only in a normal program or a library (tb lib)",
    "внутри by vec число снаружи можно только копить через += или -=", "inside by vec an outside number can only be accumulated with += or -=",
    "ожидался тип: int, dec, text, bool, list ... или имя obj, а тут", "a type was expected: int, dec, text, bool, list ... or an obj name, but here is",
    "число не влезает в поле i32: от -2 147 483 648 до 2 147 483 647", "the number does not fit in an i32 field: from -2 147 483 648 to 2 147 483 647",
    "число не влезает в поле bits: от 0 до 2 в степени N без единицы", "the number does not fit in a bits field: from 0 to 2 to the power N minus one",
    "»; есть arrow, hand, text, move, resize_x, resize_y, wait, none", "»; there are arrow, hand, text, move, resize_x, resize_y, wait, none",
    "window_scale()  →  во сколько раз точек больше (1.0, 1.5, 2.0)", "window_scale()  →  how many times more points (1.0, 1.5, 2.0)",
    "(звук, x, y, z)  →  номер голоса (звук в мире: слышно, где он)", "(sound, x, y, z)  →  voice number (a sound in the world: you hear where it is)",
    "skip и stop внутри temp работают только для циклов внутри temp", "skip and stop inside temp work only for loops inside temp",
    "main бывает только в главном файле, в модуле её быть не должно", "main can only be in the main file, not in a module",
    "номер прерывания железа: от 32 (таймер) до 47; 33 — клавиатура", "hardware interrupt number: from 32 (timer) to 47; 33 — keyboard",
    "gpu func пока только в обычной программе (tachbit build / run)", "gpu func is only in a normal program for now (tachbit build / run)",
    "byte_char: байт должен быть от 1 до 255 (байт 0 кончает текст)", "byte_char: the byte must be from 1 to 255 (byte 0 ends a text)",
    "atan2(y, x)  →  угол точки (x, y) в радианах, от -pi() до pi()", "atan2(y, x)  →  the angle of point (x, y) in radians, from -pi() to pi()",
    "эта функция спрятана в своём модуле: поставь перед ней modpub", "this function is hidden in its module: put modpub before it",
    "window_fullscreen(true)  —  на весь экран; false — снова окно", "window_fullscreen(true)  —  full screen; false — a window again",
    " — его адрес, а писать в него — copy_mem, fill_mem или write8", " is its address, and you write into it with copy_mem, fill_mem or write8",
    "  tb new   имя             новый проект: папка имя/ с main.tb", "  tb new   name            new project: folder name/ with main.tb",
    "use, modpub и modpri пишутся снаружи функций, в начале строки", "use, modpub and modpri are written outside functions, at the start of a line",
    "из этого имени не выходит имя для вызова: назови файл буквами", "no name for a call comes out of this name: name the file with letters",
    "mesh_simplify(сетка, доля углов 0…1)  →  новая сетка попроще", "mesh_simplify(mesh, share of corners 0…1)  →  a new simpler mesh",
    "переменная уже есть: тип и const пишутся только в первый раз", "the variable already exists: type and const are written only the first time",
    "background запускает свою функцию: a = background load(name)", "background starts its own function: a = background load(name)",
    "в together заводятся только новые переменные, а эта уже есть", "together makes only new variables, and this one already exists",
    "link в начале строки подключает файл: это будет в версии 0.3", "link at the start of a line connects a file: this will come in version 0.3",
    "в gpu func поля есть только у точки, угла или экрана шейдера", "in gpu func only the shader point, corner or screen has fields",
    "screen_set(\"glow\", \"power\", 0.8) — настройка шейдера экрана", "screen_set(\"glow\", \"power\", 0.8) — a setting of the screen shader",
    "в by vec одну переменную копят одним знаком: или +=, или -=", "in by vec one variable is accumulated with one sign: either += or -=",
    "shared снаружи функций пока бывает только int, dec или bool", "shared outside functions can only be int, dec or bool for now",
    "  tachbit build  файл.tb   сделать программу рядом с файлом", "  tachbit build  file.tb   make a program next to the file",
    "после list напиши, что в нём лежит: list int, list text ...", "after list write what it holds: list int, list text ...",
    "у enum ниже с отступом пишутся варианты, по одному в строке", "an enum has its variants below, indented, one per line",
    "после shared пишется новая переменная: shared ticks = int 0", "after shared comes a new variable: shared ticks = int 0",
    "gpu func не может звать сама себя (и по кругу через другие)", "a gpu func cannot call itself (or in a circle through others)",
    "PNG с чересстрочностью (interlace) не умею: сохрани без неё", "interlaced PNG is not supported: save it without interlace",
    "net_accept(сервер)  →  связь с тем, кто подключился (ждёт)", "net_accept(server)  →  connection to whoever connected (waits)",
    "у функции for c один ответ: C не знает gives с несколькими", "a for c function has one answer: C does not know gives with several",
    "shared внутри on all cores меняется только через += или -=", "shared inside on all cores is changed only with += or -=",
    "подряд идущих bits больше 64: раздели их полем u8, u16 ...", "more than 64 bits in a row: split them with a u8, u16 ... field",
    "общей переменной сразу дают значение: shared ticks = int 0", "a shared variable gets a value right away: shared ticks = int 0",
    "функция лежит в другом модуле: добавь в начало файла  use", "the function is in another module: add at the top of the file  use",
    "zone_new(байт)  →  новая зона; байт — размер одного куска", "zone_new(bytes)  →  a new zone; bytes — size of one piece",
    "mesh_add(сетка, x1, y1, z1, x2, y2, z2, x3, y3, z3, цвет)", "mesh_add(mesh, x1, y1, z1, x2, y2, z2, x3, y3, z3, color)",
    "mesh_smooth(сетка, true) — плавный свет (нормали в углах)", "mesh_smooth(mesh, true) — smooth light (normals at corners)",
    "внутри each ... by N fail нельзя: пиши  or  или  else err", "fail is not allowed inside each ... by N: write  or  or  else err",
    "результат вызова пропадает: сохрани его, например x = ...", "the result of the call is lost: save it, for example x = ...",
    "нет компилятора C (gcc или clang). Поставь его, например:", "no C compiler (gcc or clang). Install one, for example:",
    "TB_GPU_CHECK: кадров со своими шейдерами (не сверялись): ", "TB_GPU_CHECK: frames with own shaders (not compared): ",
    "у функции нет значения, тут подходит  try  или  else err", "the function has no value, use  try  or  else err  here",
    "shader_set(сетка, \"wave\", 0.3) — настройка шейдера сетки", "shader_set(mesh, \"wave\", 0.3) — a setting of the mesh shader",
    "у функции for c параметры только int, dec, bool или text", "a for c function has only int, dec, bool or text parameters",
    "внутри each ... by N try нельзя: пиши  or  или  else err", "try is not allowed inside each ... by N: write  or  or  else err",
    "on all cores ходит по списку (или count from ... to ...)", "on all cores goes over a list (or count from ... to ...)",
    "3D на видеокарте не собралось (сетки считает процессор):", "3D on the GPU did not build (the CPU computes meshes):",
    ", а она сама берёт этот замок: ждала бы сама себя вечно", ", and it takes this lock itself: it would wait for itself forever",
    "больше / меньше работают с числами или с двумя текстами", "greater / less work with numbers or with two texts",
    "clipboard_get()  →  текст из буфера обмена (\"\" — пусто)", "clipboard_get()  →  text from the clipboard (\"\" — empty)",
    "mesh_alpha(сетка, 0…1) — прозрачность: 1 — непрозрачная", "mesh_alpha(mesh, 0…1) — transparency: 1 — solid",
    "mesh_far(сетка, даль) — дальше не рисовать (0 — всегда)", "mesh_far(mesh, distance) — do not draw further away (0 — always)",
    "у канала есть .send(x), .receive(), .ready() и .close()", "a channel has .send(x), .receive(), .ready() and .close()",
    "этот вызов не может закончиться ошибкой, здесь не нужно", "this call cannot end with an error, it is not needed here",
    "в background функция с несколькими выходами пока нельзя", "a function with several outputs cannot go to background yet",
    "выход и параметр с одним именем должны быть одного типа", "an output and a parameter with the same name must have the same type",
    "size у shape уже есть: Packet.size — сколько в нём байт", "shape already has size: Packet.size — how many bytes it has",
    "после on пишется all cores: each x in nums on all cores", "after on comes all cores: each x in nums on all cores",
    "после shared пишется новая переменная: shared y = int 0", "after shared comes a new variable: shared y = int 0",
    "тут в JSON не объект и не список, а дальше в пути ещё: ", "here JSON is not an object or a list, but the path goes further: ",
    "это ничего не возвращает, значение нельзя использовать", "this returns nothing, the value cannot be used",
    " трогает железо напрямую: пиши его внутри блока danger", " touches the hardware directly: write it inside a danger block",
    "net_listen(8080)  →  сервер (0 — любой свободный порт)", "net_listen(8080)  →  server (0 — any free port)",
    "draw_font(шрифт, x, y, \"текст\", размер_в_точках, цвет)", "draw_font(font, x, y, \"text\", size_in_points, color)",
    "text_width(шрифт, \"текст\", размер)  →  ширина в точках", "text_width(font, \"text\", size)  →  width in points",
    "внутри by vec нельзя менять списки и obj снаружи цикла", "inside by vec you cannot change lists and obj outside the loop",
    "в match варианты пишутся числом или текстом в кавычках", "in match variants are written as a number or a text in quotes",
    "и открой терминал заново. Подробнее: tools/install.ps1", "and open the terminal again. More: tools/install.ps1",
    "  tachbit c      файл.tb   показать, какой C получился", "  tachbit c      file.tb   show the C code it made",
    "после obj ... by пишется columns: obj Point by columns", "after obj ... by comes columns: obj Point by columns",
    "такой WAV не умею: нужен PCM 8/16/24/32 бита или float", "this WAV is not supported: PCM 8/16/24/32 bit or float is needed",
    "window_shown(окно)  →  открыто? (false — его закрыли)", "window_shown(window)  →  open? (false — it was closed)",
    "функция for c отвечает только int, dec, bool или text", "a for c function answers only int, dec, bool or text",
    "к тексту можно приписать только текст, число или bool", "only text, a number or bool can be added to text",
    "шейдер точки или угла ничего не отдаёт: просто return", "a pixel or corner shader gives nothing: just return",
    "такой JPEG (без потерь / арифметический) пока не умею", "this JPEG (lossless / arithmetic) is not supported yet",
    "address_of даёт адрес данных списка: address_of(buf)", "address_of gives the address of the list data: address_of(buf)",
    "grow_mem(адрес, байт)  →  адрес блока нового размера", "grow_mem(address, bytes)  →  address of the block with the new size",
    "frame_ms()  →  сколько мс шёл прошлый кадр (дробное)", "frame_ms()  →  how many ms the last frame took (decimal)",
    "этот модуль не подключён: добавь в начало файла  use", "this module is not connected: add at the top of the file  use",
    "by N режет на куски список: each piece in nums by 64", "by N cuts a list into pieces: each piece in nums by 64",
    "список колонок (by columns) на куски пока не режется", "a column list (by columns) cannot be cut into pieces yet",
    "list bool хранится битами и на куски пока не режется", "list bool is stored as bits and cannot be cut into pieces yet",
    "нет функции main: программа начинается с func main()", "no function main: a program starts with func main()",
    "после on пишется keyboard, timer или interrupt номер", "after on comes keyboard, timer or interrupt number",
    "условие должно быть true или false (например a > 3)", "the condition must be true or false (for example a > 3)",
    "by vec ходит по списку чисел: list int или list dec", "by vec goes over a list of numbers: list int or list dec",
    "в together эта переменная уже заведена строкой выше", "in together this variable is already made in a line above",
    "библиотека ядра не собралась (это ошибка Tachbit): ", "the kernel library did not build (this is a Tachbit bug): ",
    "не получилось положить файлы в ядро (нужен python3)", "could not put the files into the kernel (python3 is needed)",
    "LLVM не справился (это ошибка Tachbit, а не твоя): ", "LLVM failed (this is a Tachbit bug, not yours): ",
    "в gpu func вызов отдельной строкой ничего не делает", "in gpu func a call on its own line does nothing",
    " ничего не отдаёт (gives не нужен): он меняет поля ", " gives nothing (no gives needed): it changes the fields ",
    "master_volume(громкость)  — 1.0 как было, 0 тишина", "master_volume(volume)  — 1.0 as it was, 0 silence",
    "rgb(красный, зелёный, синий)  — каждый от 0 до 255", "rgb(red, green, blue)  — each from 0 to 255",
    "после именованных аргументов обычные писать нельзя", "plain arguments cannot come after named ones",
    "две функции for c с одним именем: C их не различит", "two for c functions with the same name: C cannot tell them apart",
    "готова программа для Омниума (свой машинный код): ", "program for Omnium ready (own machine code): ",
    "у obj ниже с отступом пишутся качества: name: text", "an obj has its fields below, indented: name: text",
    ".clear() нельзя, пока по списку идёт each ... by N", ".clear() is not allowed while each ... by N goes over the list",
    "число не влезает в поле u32: от 0 до 4 294 967 295", "the number does not fit in a u32 field: from 0 to 4 294 967 295",
    "формат картинки не знаю (умею PNG, JPEG, BMP, GIF)", "unknown picture format (PNG, JPEG, BMP, GIF are supported)",
    "менять можно только переменную, u.age или nums[i]", "you can change only a variable, u.age or nums[i]",
    "внутри lock fail нельзя: замок останется закрытым", "fail is not allowed inside lock: the lock would stay closed",
    "после fail пишется текст ошибки: fail \"нет файла\"", "after fail comes the error text: fail \"no file\"",
    " background нельзя: цикл и так идёт на всех ядрах", " background is not allowed: the loop already runs on all cores",
    "ядро без ОС пока собирается только на Linux и Mac", "a kernel without an OS builds only on Linux and Mac for now",
    "слева от знака должно быть имя, nums[i] или u.age", "left of the sign there must be a name, nums[i] or u.age",
    "в gpu func аргументы пишутся по порядку, без имён", "in gpu func arguments are written in order, without names",
    "помощник gpu func отдаёт одно число: gives r: dec", "a gpu func helper gives one number: gives r: dec",
    ": это не зона из zone_new или она уже освобождена", ": this is not a zone from zone_new or it is already freed",
    "число не влезает в поле i16: от -32 768 до 32 767", "the number does not fit in an i16 field: from -32 768 to 32 767",
    "по каналу пока идут только int, dec, bool и text", "a channel can only carry int, dec, bool and text for now",
    " нет в ядре без ОС: там нет файлов, окон и часов", " is not in a kernel without an OS: there are no files, windows or clock",
    "в asm пишется текст в кавычках сразу: asm(\"cli\")", "asm takes a text in quotes right away: asm(\"cli\")",
    "syscall(номер, до 6 чисел): например syscall(39)", "syscall(number, up to 6 numbers): for example syscall(39)",
    "byte_len(\"привет\")  →  12 (байт, а len — 6 букв)", "byte_len(\"привет\")  →  12 (bytes, while len gives 6 letters)",
    "net_receive(связь)  →  текст, \"\" — связь закрыта", "net_receive(connection)  →  text, \"\" — connection closed",
    "это const или переменная цикла, её нельзя менять", "this is a const or a loop variable, it cannot be changed",
    "буквы в тексте менять нельзя, собери новый текст", "letters in a text cannot be changed, build a new text",
    "ярлык link ведёт к переменной, u.age или nums[i]", "a link leads to a variable, u.age or nums[i]",
    "внутри temp fail нельзя: пиши  or  или  else err", "fail is not allowed inside temp: write  or  or  else err",
    "адрес должен начинаться с http:// или https://: ", "the address must start with http:// or https://: ",
    "shader_set: у шейдеров этой сетки нет настройки ", "shader_set: the shaders of this mesh have no setting ",
    "у встроенных функций аргументы пишутся без имён", "arguments of built-in functions are written without names",
    "play_tone(герцы, миллисекунды)  →  номер голоса", "play_tone(hertz, milliseconds)  →  voice number",
    "у списка колонок (by columns) .clear() пока нет", "a column list (by columns) has no .clear() yet",
    "внутри lock try нельзя: пиши  or  или  else err", "try is not allowed inside lock: write  or  or  else err",
    "внутри temp try нельзя: пиши  or  или  else err", "try is not allowed inside temp: write  or  or  else err",
    "после двоеточия в строке ожидалось link (ярлык)", "after the colon in the line link was expected",
    "char: такого номера буквы нет (от 1 до 1114111)", "char: no letter with this number (from 1 to 1114111)",
    "видеокарта: не получилось поменять размер кадра", "GPU: could not change the frame size",
    "mesh_shader: в программе нет gpu func с именем ", "mesh_shader: the program has no gpu func named ",
    "list_dir(\"папка\")  →  имена, у папок / в конце", "list_dir(\"folder\")  →  names, folders end with /",
    "json_get(текст_json, \"users.0.name\")  →  текст", "json_get(json_text, \"users.0.name\")  →  text",
    "mesh_glow(сетка, свечение 0…1) — светится сама", "mesh_glow(mesh, glow 0…1) — glows by itself",
    "bone_move(сетка, кость, x, y, z) — сдвиг кости", "bone_move(mesh, bone, x, y, z) — move the bone",
    "пустой dict пишется с типом: d = dict text int", "an empty dict is written with its types: d = dict text int",
    "return отдаёт другой тип, чем написано в gives", "return gives another type than written in gives",
    "big у одного байта ничего не меняет: убери его", "big changes nothing for one byte: remove it",
    "  tachbit check  файл.tb   только найти ошибки", "  tachbit check  file.tb   only find errors",
    "после ключа напиши тип значения: dict text int", "after the key write the value type: dict text int",
    "on all cores и by N (куски) вместе пока нельзя", "on all cores and by N (pieces) cannot go together yet",
    "после unlock пишется имя замка: unlock counter", "after unlock comes the lock name: unlock counter",
    "у shape ниже с отступом пишутся поля: kind: u8", "a shape has its fields below, indented: kind: u8",
    "эта память уже освобождена: free_mem в строке ", "this memory is already freed: free_mem on line ",
    "через move отдают переменную целиком: move xs", "move gives away a whole variable: move xs",
    "у функции несколько выходов: пиши  a, b = ...", "the function has several outputs: write  a, b = ...",
    "fill_mem(адрес, значение байта, сколько байт)", "fill_mem(address, byte value, how many bytes)",
    "load_image(\"картинка.png\")  →  номер картинки", "load_image(\"picture.png\")  →  picture number",
    "draw_mesh(сетка, x, y, z, поворот в градусах)", "draw_mesh(mesh, x, y, z, turn in degrees)",
    "у списка колонок (by columns) .pop() пока нет", "a column list (by columns) has no .pop() yet",
    "у списка нет такого метода (есть .add и .pop)", "list has no such method (there are .add and .pop)",
    "main ничего не возвращает: пиши просто return", "main returns nothing: just write return",
    "big у bytes не пишется: это просто кусок байт", "big is not written for bytes: it is just a piece of bytes",
    "zone_take(зона, байт)  →  адрес куска (нули)", "zone_take(zone, bytes)  →  address of a piece (zeros)",
    "mesh_clear(сетка) — стереть все треугольники", "mesh_clear(mesh) — erase all triangles",
    "bone_weight(сетка, кость, x, y, z угла, вес)", "bone_weight(mesh, bone, corner x, y, z, weight)",
    "pad_count()  →  сколько геймпадов подключено", "pad_count()  →  how many gamepads are connected",
    "main не бывает for c: C зовёт другие функции", "main cannot be for c: C calls other functions",
    "unlock пишется внутри своего блока  lock имя", "unlock is written inside its own block  lock name",
    "/build/    — сюда кладётся готовая программа", "/build/    — the finished program goes here",
    "в gpu func нет текста: только числа и да/нет", "there is no text in gpu func: only numbers and yes/no",
    "точку шейдера заменить нельзя, меняй её поля", "the shader point cannot be replaced, change its fields",
    "пустой список пишется с типом: x = list int", "an empty list is written with its type: x = list int",
    "new_mem(байт)  →  адрес нового блока (нули)", "new_mem(bytes)  →  address of a new block (zeros)",
    "cut(текст, с какого номера, по какой номер)", "cut(text, from number, to number)",
    "run(\"команда терминала\")  →  код выхода int", "run(\"terminal command\")  →  exit code int",
    "json_text(текст)  →  строка JSON в кавычках", "json_text(text)  →  a JSON string in quotes",
    "mesh_count(сетка)  →  сколько треугольников", "mesh_count(mesh)  →  how many triangles",
    "draw_triangle(x1, y1, x2, y2, x3, y3, цвет)", "draw_triangle(x1, y1, x2, y2, x3, y3, color)",
    " нет такой функции: напиши её в блоке use c", " there is no such function: write it in the use c block",
    "в int нельзя добавить дробь: сделай его dec", "a fraction cannot be added to int: make it dec",
    "сначала отпускают внутренний замок: unlock ", "release the inner lock first: unlock ",
    "background у функции с несколькими выходами", "background for a function with several outputs",
    "отступ не совпадает ни с одним уровнем выше", "the indentation does not match any level above",
    " — это папка. Переименуй папку или файл .tb", " — it is a folder. Rename the folder or the .tb file",
    "функцию нельзя писать внутри другой функции", "a function cannot be written inside another function",
    "число не влезает в поле u16: от 0 до 65 535", "the number does not fit in a u16 field: from 0 to 65 535",
    "канал закрыт и пуст: receive() нечего взять", "the channel is closed and empty: receive() has nothing to take",
    "список или объект нельзя сложить с текстом", "a list or object cannot be added to text",
    "в поле shape пишут целое число: p.len = 20", "a shape field takes a whole number: p.len = 20",
    "http_get(\"https://...\")  →  текст страницы", "http_get(\"https://...\")  →  page text",
    " нельзя: забери готовое до цикла или после", " is not allowed: take the result before the loop or after it",
    "  tachbit tree   файл.tb   показать дерево", "  tachbit tree   file.tb   show the tree",
    "  tachbit tokens файл.tb   показать токены", "  tachbit tokens file.tb   show the tokens",
    "это слово занято языком, возьми другое имя", "this word is taken by the language, pick another name",
    "после lock пишется имя замка: lock counter", "after lock comes the lock name: lock counter",
    "в gpu func слева бывает имя или поле точки", "in gpu func the left side is a name or a point field",
    "в поле u64 число больше, чем влезает в int", "the u64 field has a number bigger than fits in int",
    "число не влезает в поле i8: от -128 до 127", "the number does not fit in an i8 field: from -128 to 127",
    "main запускается сама, её нельзя вызывать", "main starts by itself, it cannot be called",
    "в условии сравнение пишется двумя знаками", "in a condition comparison is written with two signs",
    "zone_take: размер должен быть больше нуля", "zone_take: the size must be more than zero",
    "не то количество значений, правильно так", "wrong number of values, the right way is",
    "byte_char(200)  →  текст из одного байта", "byte_char(200)  →  text of one byte",
    "net_connect(\"example.com\", 80)  →  связь", "net_connect(\"example.com\", 80)  →  connection",
    "window_open(ширина, высота, \"заголовок\")", "window_open(width, height, \"title\")",
    "shared пишется только у новой переменной", "shared is written only for a new variable",
    "справа должен быть вызов функции с gives", "the right side must be a call of a function with gives",
    "у этой функции один выход, пиши  x = ...", "this function has one output, write  x = ...",
    "background с link или строкой by columns", "background with link or a by columns list",
    "on all cores и by vec вместе пока нельзя", "on all cores and by vec cannot go together yet",
    "не понимаю, что делает строка, начиная с", "I do not understand what the line does, starting from",
    "grow_mem: размер должен быть больше нуля", "grow_mem: the size must be more than zero",
    "zone_new: размер должен быть больше нуля", "zone_new: the size must be more than zero",
    "канал уже закрыт: в него больше не пишут", "the channel is already closed: nothing more is written into it",
    "сначала открой главное окно: window_open", "open the main window first: window_open",
    "screen_shader: в программе нет gpu func ", "screen_shader: the program has no gpu func ",
    "запасное значение после or другого типа", "the fallback value after or has another type",
    "and / or работают только с true и false", "and / or work only with true and false",
    "списки и объекты пока нельзя сравнивать", "lists and objects cannot be compared yet",
    "в одном списке все значения одного типа", "all values in one list have the same type",
    "(голос, во сколько раз)  — 1.0 как было", "(voice, how many times)  — 1.0 as it was",
    "camera(x, y, z, куда x, куда y, куда z)", "camera(x, y, z, look x, look y, look z)",
    "load_font(\"шрифт.ttf\")  →  номер шрифта", "load_font(\"font.ttf\")  →  font number",
    "skip и stop пишутся только внутри цикла", "skip and stop are written only inside a loop",
    "у enum должен быть хотя бы один вариант", "an enum must have at least one variant",
    " нет main.tb — с него начинается проект", " there is no main.tb — a project starts with it",
    "подробности для разработчиков Tachbit: ", "details for Tachbit developers: ",
    "после этой строки нужен блок с отступом", "this line needs an indented block after it",
    "new_mem: размер должен быть больше нуля", "new_mem: the size must be more than zero",
    "число не влезает в поле u8: от 0 до 255", "the number does not fit in a u8 field: from 0 to 255",
    "эта операция работает только с числами", "this operation works only with numbers",
    "zone_used(зона)  →  сколько байт взято", "zone_used(zone)  →  how many bytes are taken",
    "byte_at(текст, номер байта)  →  0..255", "byte_at(text, byte number)  →  0..255",
    "find(текст, что ищем)  →  номер или -1", "find(text, what to find)  →  number or -1",
    "load_sound(\"звук.wav\")  →  номер звука", "load_sound(\"sound.wav\")  →  sound number",
    "draw_text(x, y, \"текст\", размер, цвет)", "draw_text(x, y, \"text\", size, color)",
    "у функций C аргументы пишутся без имён", "arguments of C functions are written without names",
    "else пишется последним вариантом match", "else is written as the last variant of match",
    "у списка в JSON номер — число, а тут: ", "a JSON list index is a number, but here: ",
    "в поле u64 не бывает чисел меньше нуля", "a u64 field has no numbers below zero",
    "Metal: шейдеры gpu func не собрались: ", "Metal: gpu func shaders did not build: ",
    "shader_image: слот картинки 0…3, а не ", "shader_image: picture slot is 0…3, not ",
    "OGG пока не умею: сохрани звук как WAV", "OGG is not supported yet: save the sound as WAV",
    "размер куска в by должен быть больше 0", "the piece size in by must be more than 0",
    "поменять:  tb lang en  или  tb lang ru", "to change:  tb lang en  or  tb lang ru",
    "log: логарифм только от числа больше 0", "log: logarithm only of a number greater than 0",
    "draw_rect(x, y, ширина, высота, цвет)", "draw_rect(x, y, width, height, color)",
    "точка с качеством бывает только у obj", "a dot with a field is only for obj",
    "раньше эта функция вернула другой тип", "earlier this function returned another type",
    " fail нельзя: пиши  or  или  else err", " fail is not allowed: write  or  or  else err",
    "у shape должно быть хотя бы одно поле", "a shape must have at least one field",
    "это вся точка шейдера; пиши её поле: ", "this is the whole shader point; write its field: ",
    "count в gpu func идёт по целым числам", "count in gpu func goes over whole numbers",
    "больше 6 параметров вместе с выходами", "more than 6 parameters together with outputs",
    "screen_set: в программе нет gpu func ", "screen_set: the program has no gpu func ",
    "kernel_symbol(\"имя\")  →  адрес или 0", "kernel_symbol(\"name\")  →  address or 0",
    "sound_playing(голос)  →  ещё играет?", "sound_playing(voice)  →  still playing?",
    "mesh_shine(сетка, блеск 0…1) — блики", "mesh_shine(mesh, shine 0…1) — highlights",
    "у методов аргументы пишутся без имён", "arguments of methods are written without names",
    "запуск:  qemu-system-x86_64 -kernel ", "run:  qemu-system-x86_64 -kernel ",
    "else без if над ним (проверь отступ)", "else without an if above it (check the indentation)",
    "эта команда будет в следующей версии", "this command will come in the next version",
    "replace: что заменять — пустой текст", "replace: what to replace is an empty text",
    "sqrt: корень из отрицательного числа", "sqrt: root of a negative number",
    "TB_MEM_CHECK: не освобождено блоков ", "TB_MEM_CHECK: blocks not freed ",
    "видеокарта не приняла шейдер экрана ", "the GPU did not accept the screen shader ",
    "видеокарта не собрала шейдер экрана ", "the GPU did not build the screen shader ",
    "read_key()  →  нажатая буква или \"\"", "read_key()  →  the pressed letter or \"\"",
    "unix_time()  →  секунды с 1970 года", "unix_time()  →  seconds since 1970",
    "у main не бывает параметров и gives", "main has no parameters and no gives",
    "новый проект делается так:  tb new ", "a new project is made like this:  tb new ",
    "/main.tb   — здесь пишешь программу", "/main.tb   — write your program here",
    "готовую программу некуда положить: ", "there is nowhere to put the finished program: ",
    "Tachbit 1.3 (компилятор на Tachbit)", "Tachbit 1.3 (compiler written in Tachbit)",
    "modpub и modpri ставятся перед func", "modpub and modpri go before func",
    "(x, y) ждёт два числа: точку экрана", "(x, y) expects two numbers: a screen point",
    "в gpu func тип пишется сам: x = 0.5", "in gpu func the type is written by itself: x = 0.5",
    "нельзя переместить на другой диск: ", "cannot move to another disk: ",
    " байт), первый из new_mem в строке ", " bytes), the first from new_mem on line ",
    "остаток % считается только для int", "remainder % is only for int",
    "ядро берёт файл с собой, а его нет", "the kernel takes the file with it, but the file is missing",
    "не тот тип значения, правильно так", "wrong type of value, the right way is",
    "file_size(\"путь\")  →  байты или -1", "file_size(\"path\")  →  bytes or -1",
    "не то количество значений в вызове", "wrong number of values in the call",
    "функция прерывания не бывает for c", "an interrupt function cannot be for c",
    "not работает только с true и false", "not works only with true and false",
    "минус ставится только перед числом", "minus goes only before a number",
    "значение не того типа, что написан", "the value is not of the type written",
    "match разбирает enum, int или text", "match takes apart an enum, int or text",
    "на это прерывание уже есть функция", "there is already a function for this interrupt",
    ": свой машинный код пока не умеет ", ": own machine code cannot do this yet: ",
    "byte_at: номер за пределами текста", "byte_at: number outside the text",
    "не получилось запустить background", "could not start background",
    "syscall есть только на Linux и Mac", "syscall exists only on Linux and Mac",
    "asin: число должно быть от -1 до 1", "asin: the number must be from -1 to 1",
    "acos: число должно быть от -1 до 1", "acos: the number must be from -1 to 1",
    "такое имя уже есть, возьми другое", "this name is already taken, pick another",
    "light_off(номер) — погасить лампу", "light_off(number) — turn off a lamp",
    "так уже называется модуль Tachbit", "a Tachbit module already has this name",
    "[номер] берут у списка или текста", "[number] is taken from a list or a text",
    "уже есть папка или файл с именем ", "there is already a folder or file named ",
    "repeat ... times ждёт целое число", "repeat ... times expects a whole number",
    "split: разделитель — пустой текст", "split: the separator is an empty text",
    "в шрифте нет таблицы букв Unicode", "the font has no Unicode letter table",
    "объект пустой: его ещё не создали", "the object is empty: it was not created yet",
    "у этого списка есть второе имя: ", "this list has a second name: ",
    " — move отдал бы его сразу двоим", " — move would give it to two at once",
    " берут в разном порядке: где-то ", " are taken in different order: somewhere ",
    "net_port(сервер)  →  номер порта", "net_port(server)  →  port number",
    ".send кладёт ровно одно значение", ".send puts exactly one value",
    "match разбирает не все варианты ", "match does not handle all variants of ",
    "чтение или запись за краем блока", "reading or writing past the edge of a block",
    "copy_mem: число байт меньше нуля", "copy_mem: the number of bytes is less than zero",
    "zone_new: слишком большой размер", "zone_new: the size is too big",
    "fill_mem: число байт меньше нуля", "fill_mem: the number of bytes is less than zero",
    "не могу открыть окно: нет экрана", "cannot open the window: no screen",
    "в WAV нет звука (нет куска data)", "the WAV has no sound (no data chunk)",
    "remove(\"файл или пустая папка\")", "remove(\"file or empty folder\")",
    "draw_circle(x, y, радиус, цвет)", "draw_circle(x, y, radius, color)",
    "draw_line(x1, y1, x2, y2, цвет)", "draw_line(x1, y1, x2, y2, color)",
    "этот ярлык уже был другого типа", "this link already had another type",
    "в этом модуле нет такой функции", "this module has no such function",
    "эта функция C уже написана выше", "this C function is already written above",
    "по этому каналу идёт другой тип", "this channel carries another type",
    ".add кладёт ровно одно значение", ".add puts exactly one value",
    "в этот список кладут другой тип", "this list holds another type",
    "ключ у dict бывает text или int", "a dict key is text or int",
    "чтобы создать obj, нужны скобки", "brackets are needed to make an obj",
    "в этом enum нет такого варианта", "this enum has no such variant",
    "у этого obj нет такого качества", "this obj has no such field",
    "общую shared-переменную внутри ", "the common shared variable inside ",
    "такая общая переменная уже есть", "this shared variable already exists",
    "напиши имя проекта:  tb new имя", "write the project name:  tb new name",
    "const нужно сразу дать значение", "a const needs a value right away",
    "в gpu func нет такой переменной", "no such variable in gpu func",
    "после repeat while нужно да/нет", "after repeat while yes/no is needed",
    "cut: номера за пределами текста", "cut: numbers outside the text",
    ": блок уже освобождён в строке ", ": the block was already freed on line ",
    "такую глубину цвета PNG не умею", "this PNG color depth is not supported",
    "не могу прочитать файл картинки", "cannot read the picture file",
    "шрифт сломан: нет нужных таблиц", "the font is broken: tables are missing",
    "Packet at адрес  (адрес — int)", "Packet at address  (address — int)",
    "поле shape читается так: p.len", "a shape field is read like this: p.len",
    "join(список text, разделитель)", "join(list text, separator)",
    "sort(список int, dec или text)", "sort(list int, dec or text)",
    "ключ у этого dict другого типа", "the key of this dict has another type",
    ".clear() есть у списков и dict", ".clear() is on lists and dict",
    "номер в списке должен быть int", "a list index must be int",
    "у функции другое число выходов", "the function has another number of outputs",
    "этот вариант уже разобран выше", "this variant is already handled above",
    "готова программа для Омниума: ", "program for Omnium ready: ",
    "не получилось собрать ядро из ", "could not build the kernel from ",
    "у шейдера не больше 8 настроек", "a shader has no more than 8 settings",
    "obj пустой: его ещё не создали", "the obj is empty: it was not created yet",
    "JSON сломан: не могу разобрать", "JSON is broken: cannot read it",
    "порт должен быть от 0 до 65535", "the port must be from 0 to 65535",
    "порт должен быть от 1 до 65535", "the port must be from 1 to 65535",
    "grow_mem: слишком большой блок", "grow_mem: the block is too big",
    "видеокарта не собрала шейдеры ", "the GPU did not build the shaders ",
    "не нашёл домашнюю папку (HOME)", "could not find the home folder (HOME)",
    "не то количество значений: у ", "wrong number of values: ",
    ".clear() пишется без значений", ".clear() is written without values",
    "счётчик count должен быть int", "the count counter must be int",
    "new_mem: слишком большой блок", "new_mem: the block is too big",
    "не могу прочитать файл шрифта", "cannot read the font file",
    "видеокарта не приняла шейдер ", "the GPU did not accept the shader ",
    "copy_mem(куда, откуда, байт)", "copy_mem(to, from, bytes)",
    "нет параметра с таким именем", "no parameter with this name",
    "это переменная, а не функция", "this is a variable, not a function",
    "в ядре без ОС use c пока нет", "there is no use c in a kernel without an OS yet",
    " меняют под замком: lock имя", " is changed under a lock: lock name",
    "слишком глубокая вложенность", "nesting is too deep",
    "не хватило памяти для уборки", "out of memory for cleanup",
    "не получилось запустить ядро", "could not start a core",
    "zone_take: не хватило памяти", "zone_take: out of memory",
    "не могу прочитать файл звука", "cannot read the sound file",
    "нет такого типа, obj и enum", "no such type, obj or enum",
    "нельзя сравнить разные типы", "cannot compare different types",
    "len(список, текст или dict)", "len(list, text or dict)",
    "replace(текст, что, на что)", "replace(text, what, with what)",
    "net_close(связь или сервер)", "net_close(connection or server)",
    ".pop() пишется без значений", ".pop() is written without values",
    "здесь нужно целое число int", "a whole number int is needed here",
    "этот замок уже отпущен выше", "this lock is already released above",
    "без clang не вышло, смотри ", "without clang it did not work, see ",
    "минус ставится перед числом", "minus goes before a number",
    " бывает только внутри цикла", " is only inside a loop",
    "две gpu func с одним именем", "two gpu func with the same name",
    "настройка шейдера — число: ", "a shader setting is a number: ",
    " (блок из new_mem в строке ", " (block from new_mem on line ",
    "кто-то писал за краем блока", "someone wrote past the edge of a block",
    "grow_mem: не хватило памяти", "grow_mem: out of memory",
    "zone_new: не хватило памяти", "zone_new: out of memory",
    "JPEG не 8 бит: пока не умею", "JPEG that is not 8 bit is not supported yet",
    "shader_image: нет картинки ", "shader_image: no picture ",
    "слишком много разных типов", "too many different types",
    "так уже называется функция", "a function already has this name",
    "функцию зовут из-под lock ", "the function is called under lock ",
    "starts_with(текст, начало)", "starts_with(text, start)",
    "move_sound(голос, x, y, z)", "move_sound(voice, x, y, z)",
    "draw_image(картинка, x, y)", "draw_image(picture, x, y)",
    "mesh_new()  →  номер сетки", "mesh_new()  →  mesh number",
    "текст в кавычках не закрыт", "the text in quotes is not closed",
    "считать можно только числа", "only numbers can be counted",
    " с таким числом параметров", " with this number of parameters",
    "остаток от деления на ноль", "remainder of division by zero",
    "не отправил: связь закрыта", "not sent: the connection is closed",
    "new_mem: не хватило памяти", "new_mem: out of memory",
    "Metal: нет шейдера экрана ", "Metal: no screen shader ",
    " (шейдера точки или углов)", " (pixel or corner shader)",
    " дошла до конца без return", " reached the end without return",
    "язык сообщений: английский", "message language: English",
    "write_file(\"путь\", текст)", "write_file(\"path\", text)",
    "split(текст, разделитель)", "split(text, separator)",
    "это имя уже есть в списке", "this name is already in the list",
    "ожидалось значение, а тут", "a value was expected, but here is",
    "not ставится перед да/нет", "not goes before yes/no",
    "номер за пределами списка", "index outside the list",
    "номер за пределами текста", "index outside the text",
    "в списке JSON нет номера ", "the JSON list has no index ",
    ": это не адрес из new_mem", ": this is not an address from new_mem",
    "нет такого файла картинки", "no such picture file",
    "нет такого файла шрифта: ", "no such font file: ",
    "set_cursor: нет курсора «", "set_cursor: no cursor «",
    "слишком много переменных", "too many variables",
    "параметр указан два раза", "the parameter is given twice",
    "параметр ждёт другой тип", "the parameter expects another type",
    "все значения одного типа", "all values have the same type",
    "bytes — кусок памяти: p.", "bytes is a piece of memory: p.",
    "нет памяти на видеокарте", "no memory on the GPU",
    "размер окна от 1 до 8192", "window size is from 1 to 8192",
    "окон больше 16 не бывает", "there are no more than 16 windows",
    "(звук)  →  номер голоса", "(sound)  →  voice number",
    "переменная другого типа", "the variable has another type",
    " (или добавь else), нет", " (or add else), missing",
    "строка ничего не делает", "the line does nothing",
    "bytes бывает от 1 байта", "bytes starts from 1 byte",
    "нет проекта или файла: ", "no project or file: ",
    "не могу сделать папку: ", "cannot make the folder: ",
    "не могу записать файл: ", "cannot write the file: ",
    " нет такого поля (есть ", " has no such field (there are ",
    "не тот тип у аргумента ", "wrong type of argument ",
    ".pop() у пустого списка", ".pop() on an empty list",
    "не могу открыть папку: ", "cannot open the folder: ",
    "не могу создать папку: ", "cannot make the folder: ",
    "порт занят или закрыт: ", "the port is busy or closed: ",
    "не дождался подключения", "no one connected",
    "JPEG CMYK: пока не умею", "JPEG CMYK is not supported yet",
    "такой размер не годится", "this size does not fit",
    "язык сообщений: русский", "message language: Russian",
    "так уже называется obj", "an obj already has this name",
    "move(\"откуда\", \"куда\")", "move(\"from\", \"to\")",
    "net_send(связь, текст)", "net_send(connection, text)",
    "clipboard_set(\"текст\")", "clipboard_set(\"text\")",
    "draw_pixel(x, y, цвет)", "draw_pixel(x, y, color)",
    "у функции нужны скобки", "the function needs brackets",
    "здесь лежит другой тип", "another type lies here",
    "такой вариант уже есть", "this variant already exists",
    "bits бывает от 1 до 64", "bits goes from 1 to 64",
    "не могу открыть файл: ", "cannot open the file: ",
    "после = нужно значение", "a value is needed after =",
    " бывает только у чисел", " is only for numbers",
    "это не дробное число: ", "this is not a decimal number: ",
    "не могу запустить curl", "cannot start curl",
    "такой BMP пока не умею", "this BMP is not supported yet",
    "слишком много картинок", "too many pictures",
    "screen_set: у шейдера ", "screen_set: shader ",
    "нет такого файла звука", "no such sound file",
    "качество другого типа", "the field has another type",
    "нужен ровно один ключ", "exactly one key is needed",
    "все ключи одного типа", "all keys have the same type",
    "each ... by N внутри ", "each ... by N is not allowed inside ",
    "слишком много функций", "too many functions",
    "значение другого типа", "the value has another type",
    "слишком много модулей", "too many modules",
    "лишнее в конце строки", "extra text at the end of the line",
    "так сравнивать нельзя", "cannot compare like this",
    "в gpu func так нельзя", "this is not allowed in gpu func",
    "после if нужно да/нет", "after if yes/no is needed",
    "пустое значение типа ", "empty value of type ",
    "не могу переместить: ", "cannot move: ",
    ": блок уже освобождён", ": the block is already freed",
    "шрифт сломан: размеры", "the font is broken: sizes",
    "TB_GPU_CHECK: кадров ", "TB_GPU_CHECK: frames ",
    "не собрался конвейер:", "the pipeline did not build:",
    "Metal: шейдер экрана ", "Metal: screen shader ",
    "(картинка)  →  точки", "(picture)  →  points",
    "пишется без значений", "is written without values",
    "нет такой переменной", "no such variable",
    " нет такого варианта", " there is no such variant",
    "здесь нужен вариант ", "the variant needed here is ",
    "вариант другого типа", "the variant has another type",
    " — возьми другое имя", " — pick another name",
    "ожидалось имя, а тут", "a name was expected, but here is",
    "не могу открыть сеть", "cannot open the network",
    "не могу слушать порт", "cannot listen on the port",
    "видеокарта (Vulkan, ", "GPU (Vulkan, ",
    "нет библиотеки Metal", "no Metal library",
    "не могу открыть окно", "cannot open the window",
    "call_address(адрес)", "call_address(address)",
    "file_exists(\"путь\")", "file_exists(\"path\")",
    "make_folder(\"путь\")", "make_folder(\"path\")",
    "такое поле уже есть", "this field already exists",
    " ждёт целых чисел: ", " expects whole numbers: ",
    "справа нет значения", "there is no value on the right",
    " (собери без --own)", " (build without --own)",
    "минус у такого типа", "minus for such a type",
    "больше 6 параметров", "more than 6 parameters",
    "окно ещё не открыто", "the window is not open yet",
    "TB_GPU_CHECK: кадр ", "TB_GPU_CHECK: frame ",
    ": не совпало точек ", ": points differ ",
    "Metal: нет шейдера ", "Metal: no shader ",
    "шейдер не собрался:", "the shader did not build:",
    "нет функций шейдера", "no shader functions",
    "видеокарта (Metal, ", "GPU (Metal, ",
    "ошибка: window_use(", "error: window_use(",
    "pow(число, степень)", "pow(number, power)",
    "номерок background", "background ticket",
    "address_of(список)", "address_of(list)",
    "window_close(окно)", "window_close(window)",
    "clear_window(цвет)", "clear_window(color)",
    "нет такого файла C", "no such C file",
    "это имя уже занято", "this name is already taken",
    ".a и -lm -lpthread", ".a and -lm -lpthread",
    "запуск:  tb start ", "run:  tb start ",
    "такой тип в тексте", "such a type in a text",
    " у такого значения", " for such a value",
    "code: текст пустой", "code: the text is empty",
    "в JSON нет ключа: ", "no key in JSON: ",
    "в dict нет ключа: ", "no key in dict: ",
    "в PNG нет картинки", "the PNG has no picture",
    "файл JPEG испорчен", "the JPEG file is broken",
    "нет такой картинки", "no such picture",
    "нет глубины для 3D", "no depth for 3D",
    "): нет такого окна", "): no such window",
    "Привет из проекта ", "Hello from project ",
    "несколько выходов", "several outputs",
    "нет такой функции", "no such function",
    "read_file(\"путь\")", "read_file(\"path\")",
    "is_folder(\"путь\")", "is_folder(\"path\")",
    "stop_sound(голос)", "stop_sound(voice)",
    "слишком много obj", "too many obj",
    "слишком много use", "too many use",
    "непонятный символ", "unknown symbol",
    "нет файла для use", "no file for use",
    "(готовые шейдеры)", "(ready shaders)",
    "ожидалась команда", "a command was expected",
    "link здесь нельзя", "link is not allowed here",
    " соединяет да/нет", " joins yes/no",
    " ждёт целые числа", " expects whole numbers",
    "len у такого типа", "len for such a type",
    "не хватило памяти", "out of memory",
    "папка не пустая: ", "the folder is not empty: ",
    "не могу удалить: ", "cannot remove: ",
    "не подключился к ", "could not connect to ",
    "файл GIF испорчен", "the GIF file is broken",
    "слишком много or", "too many or",
    " нет такого поля", " there is no such field",
    "нет такого shape", "no such shape",
    " (нужен python3)", " (python3 is needed)",
    " пишется число: ", " comes a number: ",
    "d[k] += у текста", "d[k] += for text",
    "a, b = ... здесь", "a, b = ... here",
    "» в начале файла", "» at the start of the file",
    "не нашёл адрес: ", "address not found: ",
    "связь оборвалась", "the connection broke",
    "это не гнездо udp_open", "this is not a udp_open socket",
    "приём сломался", "receiving broke",
    "не отправил", "did not send",
    "файл PNG обрезан", "the PNG file is cut off",
    "файл BMP обрезан", "the BMP file is cut off",
    ", 3D тоже на ней", ", 3D on it too",
    "окно уже открыто", "the window is already open",
    "free_mem(адрес)", "free_mem(address)",
    "параметры типа ", "parameters of type ",
    "деление на ноль", "division by zero",
    "Metal: шейдеры ", "Metal: shaders ",
    " не собрались: ", " did not build: ",
    " нет настройки ", " has no setting ",
    "это не WAV-файл", "this is not a WAV file",
    "bit_not(число)", "bit_not(number)",
    "(адрес, число)", "(address, number)",
    "asm(\"команда\")", "asm(\"instruction\")",
    "(номер модуля)", "(module number)",
    "random(от, до)", "random(from, to)",
    " return нельзя", " return is not allowed",
    " (и код на C: ", " (and the C code: ",
    " у такого типа", " for such a type",
    "параметры link", "link parameters",
    "это не число: ", "this is not a number: ",
    "нет видеокарты", "no GPU",
    " не собрался: ", " did not build: ",
    "(порт, число)", "(port, number)",
    "через clang: ", "through clang: ",
    "функция в C: ", "function in C: ",
    "готов проект ", "project ready ",
    "готово ядро: ", "kernel ready: ",
    "лишний отступ", "extra indentation",
    "ожидался знак", "a sign was expected",
    " ждёт чисел: ", " expects numbers: ",
    "ввод кончился", "input ended",
    "пустая память", "empty memory",
    "окно: рисует ", "window: drawn by ",
    ": видеокарта ", ": GPU ",
    "round(число)", "round(number)",
    "upper(текст)", "upper(text)",
    " пока нельзя", " yet",
    "встроенная: ", "built-in: ",
    "КОНЕЦ СТРОКИ", "END OF LINE",
    "конец строки", "end of line",
    "ВЫЗОВ-СТРОКА", "CALL-LINE",
    "такие списки", "such lists",
    "печать типа ", "printing of type ",
    "shared типа ", "shared of type ",
    " мс, чистка ", " ms, sweep ",
    "PNG испорчен", "the PNG is broken",
    ", разошлось ", ", differed ",
    ", процессор ", ", CPU ",
    "sqrt(число)", "sqrt(number)",
    "КОНЕЦ ФАЙЛА", "END OF FILE",
    "конец блока", "end of block",
    "конец файла", "end of file",
    "GPU ФУНКЦИЯ", "GPU FUNCTION",
    " ждёт числа", " expects numbers",
    ", а обещано", ", but promised",
    "переменную ", "variable ",
    "ответ типа ", "answer of type ",
    " МБ, обход ", " MB, mark ",
    "это не JPEG", "this is not a JPEG",
    ", первая x=", ", first x=",
    "abs(число)", "abs(number)",
    "ошибок нет", "no errors",
    ", а справа", ", and on the right",
    " у дробных", " for decimals",
    "такие dict", "such dict",
    " МБ, было ", " MB, was ",
    "уже есть: ", "already exists: ",
    "это не PNG", "this is not a PNG",
    "это не BMP", "this is not a BMP",
    "это не GIF", "this is not a GIF",
    "exit(код)", "exit(code)",
    "параметр ", "parameter ",
    " at адрес", " at address",
    " (строка ", " (line ",
    ", строка ", ", line ",
    "ПРОГРАММА", "PROGRAM",
    "ПРИСВОИТЬ", "ASSIGN",
    "НЕСКОЛЬКО", "SEVERAL",
    "ОДИНОЧНАЯ", "UNARY",
    "ФУНКЦИЯ C", "C FUNCTION",
    "такие obj", "such obj",
    " у текста", " for text",
    "процессор", "CPU",
    "в use c ", "in use c ",
    "в shape ", "in shape ",
    "в папке ", "in the folder ",
    "готово: ", "done: ",
    "ПАРАМЕТР", "PARAMETER",
    "ИЗМЕНИТЬ", "CHANGE",
    "АРГУМЕНТ", "ARGUMENT",
    "ОПЕРАЦИЯ", "OPERATION",
    "КАЧЕСТВО", "FIELD",
    " вместо ", " instead of ",
    "[уборка ", "[cleanup ",
    ": нужно ", ": need ",
    "ошибка: ", "error: ",
    "функция ", "function ",
    "внутри ", "inside ",
    " потом ", " then ",
    "(адрес)", "(address)",
    "(число)", "(number)",
    "КОМАНДА", "COMMAND",
    "ФУНКЦИЯ", "FUNCTION",
    "СЛОВАРЬ", "DICT",
    "ВАРИАНТ", "VARIANT",
    "ВЫЗОВ C", "C CALL",
    "отдаёт ", "gives ",
    "шейдер ", "shader ",
    "строка ", "line ",
    " у bool", " for bool",
    "ничего", "nothing",
    "замки ", "locks ",
    "(порт)", "(port)",
    "(зона)", "(zone)",
    " ждёт ", " expects ",
    " (вид)", " (kind)",
    "ОТСТУП", "INDENT",
    "ВЫСТУП", "DEDENT",
    "после ", "after ",
    "ДА/НЕТ", "YES/NO",
    "СПИСОК", "LIST",
    "ИНДЕКС", "INDEX",
    "слева ", "left ",
    "дробь ", "decimal ",
    "слово ", "word ",
    " здесь", " here",
    "число ", "number ",
    " (код ", " (code ",
    "пусто", "empty",
    "ЧИСЛО", "NUMBER",
    "ДРОБЬ", "DECIMAL",
    "ТЕКСТ", "TEXT",
    "ЯРЛЫК", "LINK",
    "ВЫЗОВ", "CALL",
    "МЕТОД", "METHOD",
    " тип ", " type ",
    "знак ", "sign ",
    " или ", " or ",
    " их ", " has ",
    "ЗНАК", "SIGN",
    "БЛОК", "BLOCK",
    "ЕСЛИ", "IF",
    " мс]", " ms]",
    " из ", " of ",
    " и ", " and ",
    "ИМЯ", "NAME",
    "ТИП", "TYPE",
    "в ", "in ",
    "у ", "",
    0, 0 };
// ---- TB_LANG_TAB конец ----
static int tb_lang_en_v = -1;
TB_API int tb_lang_en(void) {
    if (tb_lang_en_v >= 0) return tb_lang_en_v;
    int en = -1;
    const char *e = getenv("TB_LANG");
    if (e && *e) en = e[0] != 'r';
    if (en < 0) {
        const char *h = getenv("HOME");
        if (!h || !*h) h = getenv("USERPROFILE");
        if (h && *h) {
            char path[1024];
            snprintf(path, sizeof path, "%s/.tachbit/lang", h);
            FILE *f = fopen(path, "r");
            if (f) { int c = fgetc(f); fclose(f); if (c == 'r' || c == 'e') en = c == 'e'; }
        }
    }
    if (en < 0) {
        const char *l = getenv("LC_ALL");
        if (!l || !*l) l = getenv("LC_MESSAGES");
        if (!l || !*l) l = getenv("LANG");
        en = !(l && l[0] == 'r' && l[1] == 'u');
    }
    tb_lang_en_v = en;
    return en;
}
TB_API const char *tb_tr(const char *s) {
    if (!s || !tb_lang_en()) return s;
    const unsigned char *c = (const unsigned char *)s;
    while (*c && *c != 0xD0 && *c != 0xD1) c++;   // русских букв нет — нечего менять
    if (!*c) return s;
    size_t cap = strlen(s) * 2 + 64;
    char *out = (char *)malloc(cap);
    if (!out) return s;
    strcpy(out, s);
    for (int i = 0; tb_lang_tab[i]; i += 2) {
        const char *ru = tb_lang_tab[i], *en = tb_lang_tab[i + 1];
        char *hit = strstr(out, ru);
        if (!hit) continue;
        size_t rl = strlen(ru), el = strlen(en);
        while (hit) {
            size_t pos = (size_t)(hit - out), ol = strlen(out), need = ol - rl + el + 1;
            if (need > cap) { cap = need * 2; char *n = (char *)realloc(out, cap); if (!n) return out; out = n; }
            memmove(out + pos + el, out + pos + rl, ol - pos - rl + 1);
            memcpy(out + pos, en, el);
            hit = strstr(out + pos + el, ru);
        }
    }
    return out;
}
#endif

TB_COLD TB_API void tb_crash(int line, const char *msg) {
#ifdef TB_BARE
    if (tb_cell_can_fall()) tb_cell_fall(msg, line);
#endif
    fflush(stdout);
    // в терминале — красным (если не задан NO_COLOR)
    int color = isatty(2) && getenv("NO_COLOR") == 0;
    if (color) fputs("\033[31m", stderr);
    if (line > 0) fprintf(stderr, tb_tr("строка %d: %s"), line, tb_tr(msg));
    else fprintf(stderr, "%s", tb_tr(msg));
    fputs(color ? "\033[0m\n" : "\n", stderr);
    exit(1);
}
#ifndef TB_BARE
// ---------- падение по памяти: понятное сообщение вместо «Segmentation fault» ----------
// Чаще всего это стек: функция зовёт себя слишком глубоко. Обработчик работает
// на своём маленьком стеке (sigaltstack), потому что основной уже кончился.
#ifndef _WIN32
#include <signal.h>
#include <sys/resource.h>
#else
// На Windows нет сигналов и sigaltstack: переполнение стека ловит обработчик
// исключений (tb_guard_init ниже), а место для него в конце стека даёт
// SetThreadStackGuarantee. Этот sigaltstack только помнит память потока,
// чтобы tb_tramp_run мог её отдать, и просит у Windows запас стека.
typedef struct { void *ss_sp; size_t ss_size; int ss_flags; } stack_t;
#define SS_DISABLE 4
TB_API _Thread_local void *tb_win_alt;
TB_API int sigaltstack(const stack_t *ss, stack_t *old) {
    if (old) { old->ss_sp = tb_win_alt; old->ss_size = 0; old->ss_flags = 0; }
    if (ss) {
        tb_win_alt = (ss->ss_flags & SS_DISABLE) ? 0 : ss->ss_sp;
        if (!(ss->ss_flags & SS_DISABLE)) { ULONG g = 65536; SetThreadStackGuarantee(&g); }
    }
    return 0;
}
#endif
// у каждого потока своё: где начинается его стек и сколько в нём места
TB_API _Thread_local char *tb_main_sp;
TB_API _Thread_local long long tb_stack_lim;
#define TB_THREAD_STACK (8LL << 20)
#ifndef _WIN32
TB_API void tb_on_segv(int sig, siginfo_t *si, void *u) {
    (void)sig; (void)u;
    char *a = (char *)si->si_addr;
    long long lim = tb_stack_lim;
    if (lim == 0) {
        lim = 8LL << 20;
        struct rlimit rl;
        if (getrlimit(RLIMIT_STACK, &rl) == 0 && rl.rlim_cur != RLIM_INFINITY) lim = (long long)rl.rlim_cur;
    }
    const char *m;
    if (tb_main_sp && a <= tb_main_sp + 65536 && a >= tb_main_sp - lim - (1 << 20))
        m = tb_lang_en_v == 1 ? "the stack is full: a function calls itself too deep (endless recursion?)\n"
                              : "стек переполнен: функция зовёт себя слишком глубоко (рекурсия без конца?)\n";
    else
        m = tb_lang_en_v == 1 ? "the program crashed: memory error. This is a Tachbit bug, not yours: please send this program\n"
                              : "программа упала: ошибка памяти. Это ошибка Tachbit, а не твоя: пришли, пожалуйста, эту программу\n";
    if (write(2, m, strlen(m)) < 0) _exit(1);
    _exit(1);
}
#endif
// свой маленький стек для сообщения: у главного потока — постоянный, у остальных — из malloc
TB_API void tb_guard_thread(char *here, long long lim) {
    stack_t ss;
    ss.ss_sp = malloc(65536); ss.ss_size = 65536; ss.ss_flags = 0;
    if (ss.ss_sp) sigaltstack(&ss, 0);
    tb_main_sp = here;
    tb_stack_lim = lim;
}
// поток background или ядра: сначала ставим защиту стека, потом сама работа
// сколько потоков background / ядер работает сейчас: уборка памяти ждёт, пока их нет
TB_API int tb_gthreads = 0;
// короткое ожидание без сна (подсказка процессору)
#if defined(__x86_64__) || defined(__i386__)
#define __builtin_ia32_pause_or_yield() __builtin_ia32_pause()
#elif defined(__aarch64__)
#define __builtin_ia32_pause_or_yield() __asm__ volatile("yield")
#else
#define __builtin_ia32_pause_or_yield() ((void)0)
#endif
typedef struct { void *(*run)(void *); void *arg; } tb_tramp;
TB_API void *tb_tramp_run(void *p) {
    tb_tramp t = *(tb_tramp *)p;
    free(p);
    char here;
    tb_guard_thread(&here, TB_THREAD_STACK);
    void *r = t.run(t.arg);
    __atomic_sub_fetch(&tb_gthreads, 1, __ATOMIC_RELEASE);
    stack_t ss, old;
    ss.ss_sp = 0; ss.ss_size = 0; ss.ss_flags = SS_DISABLE;
    if (sigaltstack(&ss, &old) == 0 && old.ss_sp) free(old.ss_sp);
    return r;
}
// поток с 8 МБ стека (на Mac по умолчанию всего 512 КБ) и с понятным сообщением при переполнении
TB_API int tb_thread_create(pthread_t *th, void *(*run)(void *), void *arg) {
    tb_tramp *t = malloc(sizeof(tb_tramp));
    if (!t) return -1;
    t->run = run; t->arg = arg;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, (size_t)TB_THREAD_STACK);
    __atomic_add_fetch(&tb_gthreads, 1, __ATOMIC_ACQ_REL);
    int r = pthread_create(th, &at, tb_tramp_run, t);
    pthread_attr_destroy(&at);
    if (r != 0) { free(t); __atomic_sub_fetch(&tb_gthreads, 1, __ATOMIC_RELEASE); }
    return r;
}
#ifdef _WIN32
TB_API void tb_win_fatal(const char *m) {
    DWORD w;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), m, (DWORD)strlen(m), &w, 0);
    TerminateProcess(GetCurrentProcess(), 1);   // как _exit(1): без уборки, она может упасть ещё раз
}
#define TB_WIN_STACK_MSG (tb_lang_en_v == 1 ? "the stack is full: a function calls itself too deep (endless recursion?)\n" \
                                            : "стек переполнен: функция зовёт себя слишком глубоко (рекурсия без конца?)\n")
// переполнение стека — сразу (это никогда не «нормальное» исключение)
TB_API LONG CALLBACK tb_win_overflow(EXCEPTION_POINTERS *e) {
    if (e->ExceptionRecord->ExceptionCode == EXCEPTION_STACK_OVERFLOW) tb_win_fatal(TB_WIN_STACK_MSG);
    return EXCEPTION_CONTINUE_SEARCH;
}
// остальные падения — только если их никто не поймал
TB_API LONG WINAPI tb_win_crashed(EXCEPTION_POINTERS *e) {
    DWORD c = e->ExceptionRecord->ExceptionCode;
    if (c == EXCEPTION_STACK_OVERFLOW) tb_win_fatal(TB_WIN_STACK_MSG);
    if (c == EXCEPTION_ACCESS_VIOLATION || c == EXCEPTION_IN_PAGE_ERROR || c == EXCEPTION_GUARD_PAGE) {
        char *a = e->ExceptionRecord->NumberParameters >= 2 ? (char *)e->ExceptionRecord->ExceptionInformation[1] : 0;
        long long lim = tb_stack_lim ? tb_stack_lim : 8LL << 20;
        if (tb_main_sp && a <= tb_main_sp + 65536 && a >= tb_main_sp - lim - (1 << 20)) tb_win_fatal(TB_WIN_STACK_MSG);
        tb_win_fatal("программа упала: ошибка памяти. Это ошибка Tachbit, а не твоя: пришли, пожалуйста, эту программу\n");
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
// начало программы на Windows: русский текст в консоли, цвета, слова запуска в UTF-8,
// понятное сообщение при переполнении стека
TB_API void tb_win_init(int *argc, char ***argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    // \n остаётся \n (как на Linux и Mac): одинаковый вывод в файл и в трубу
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
    DWORD mode;
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE), err = GetStdHandle(STD_ERROR_HANDLE);
    if (GetConsoleMode(out, &mode)) SetConsoleMode(out, mode | 0x0004);   // ENABLE_VIRTUAL_TERMINAL_PROCESSING
    if (GetConsoleMode(err, &mode) && SetConsoleMode(err, mode | 0x0004)) tb_win_vt = 1;
    int n = 0;
    wchar_t **wa = CommandLineToArgvW(GetCommandLineW(), &n);
    if (wa && n > 0) {
        char **a = malloc(sizeof(char *) * (size_t)(n + 1));
        if (a) {
            for (int i = 0; i < n; i++) a[i] = tb_narrow(wa[i]);
            a[n] = 0;
            *argc = n; *argv = a;
        }
        LocalFree(wa);
    }
    AddVectoredExceptionHandler(1, tb_win_overflow);
    SetUnhandledExceptionFilter(tb_win_crashed);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    ULONG g = 65536;
    SetThreadStackGuarantee(&g);
    char here;
    tb_main_sp = &here;
}
// main() зовёт tb_guard_init(): на Windows ей нужны ещё argc и argv из main
#define tb_guard_init() tb_win_init(&argc, &argv)
#else
TB_API void tb_guard_init(void) {
    tb_lang_en();   // язык узнаём заранее: в обработчике падения уже нельзя читать файлы
    static char alt[65536];
    stack_t ss;
    ss.ss_sp = alt; ss.ss_size = sizeof alt; ss.ss_flags = 0;
    sigaltstack(&ss, 0);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = tb_on_segv;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigaction(SIGSEGV, &sa, 0);
    sigaction(SIGBUS, &sa, 0);
    char here;
    tb_main_sp = &here;
}
#endif
#endif
// ---------- temp: временная память ----------
// Внутри блока temp память берётся из больших кусков подряд (быстро, без malloc),
// а в конце блока все куски отдаются разом. У каждого ядра свои куски.
typedef struct { char *mem; long long size, used; } tb_chunk;
typedef struct { int n; long long used; } tb_mark;
TB_API _Thread_local tb_chunk *tb_chunks = 0;
TB_API _Thread_local int tb_nchunks = 0, tb_capchunks = 0, tb_temp_depth = 0;
TB_API int tb_in_temp(const void *p) {
    for (int i = tb_nchunks - 1; i >= 0; i--) {
        if ((const char *)p >= tb_chunks[i].mem && (const char *)p < tb_chunks[i].mem + tb_chunks[i].size) return 1;
    }
    return 0;
}
TB_API void *tb_temp_alloc(long long n) {
    n = n > 0 ? (n + 15) & ~15LL : 16;
    tb_chunk *c = tb_nchunks > 0 ? &tb_chunks[tb_nchunks - 1] : 0;
    if (c == 0 || c->used + n > c->size) {
        long long size = c != 0 ? c->size * 2 : (1LL << 20);
        if (size < n) size = n;
        if (tb_nchunks == tb_capchunks) {
            tb_capchunks = tb_capchunks * 2 + 8;
            tb_chunks = realloc(tb_chunks, sizeof(tb_chunk) * tb_capchunks);
            if (tb_chunks == 0) tb_crash(0, "не хватило памяти");
        }
        char *mem = malloc(size);
        if (mem == 0) tb_crash(0, "не хватило памяти");
        tb_chunks[tb_nchunks] = (tb_chunk){mem, size, 0};
        c = &tb_chunks[tb_nchunks];
        tb_nchunks += 1;
    }
    void *p = c->mem + c->used;
    c->used += n;
    return p;
}
// метки открытых temp (и арен шага / функции): самая последняя — текущая область
TB_API _Thread_local tb_mark *tb_marks = 0;
TB_API _Thread_local int tb_capmarks = 0;
TB_INL tb_mark tb_temp_begin(void) {
    tb_mark m = {tb_nchunks, tb_nchunks > 0 ? tb_chunks[tb_nchunks - 1].used : 0};
    if (tb_temp_depth == tb_capmarks) {
        tb_capmarks = tb_capmarks * 2 + 16;
        tb_marks = realloc(tb_marks, sizeof(tb_mark) * tb_capmarks);
        if (tb_marks == 0) tb_crash(0, "не хватило памяти");
    }
    tb_marks[tb_temp_depth] = m;
    tb_temp_depth += 1;
    return m;
}
// p во временной памяти текущей (самой внутренней) области, а не во внешней
TB_API int tb_in_cur_temp(const void *p) {
    if (tb_temp_depth == 0) return 0;
    tb_mark t = tb_marks[tb_temp_depth - 1];
    for (int i = tb_nchunks - 1; i >= 0; i--) {
        const char *m = tb_chunks[i].mem;
        if ((const char *)p >= m && (const char *)p < m + tb_chunks[i].size)
            return i > t.n - 1 || (i == t.n - 1 && (const char *)p - m >= t.used);
    }
    return 0;
}
// длина последних текстов: s[i] в цикле не пересчитывает strlen каждый раз
TB_API _Thread_local const char *tb_lc_p[2];
TB_API _Thread_local long long tb_lc_n[2];
TB_API _Thread_local int tb_lc_next;
TB_INL void tb_u8c_clear(void);
TB_INL void tb_lc_clear(void) { tb_lc_p[0] = 0; tb_lc_p[1] = 0; tb_u8c_clear(); }
TB_INL void tb_temp_end(tb_mark m) {
    // первый кусок оставляем пустым: следующий temp возьмёт его без malloc
    while (tb_nchunks > m.n && tb_nchunks > 1) {
        tb_nchunks -= 1;
        free(tb_chunks[tb_nchunks].mem);
    }
    if (tb_nchunks > m.n) tb_chunks[0].used = 0;
    else if (tb_nchunks > 0) tb_chunks[tb_nchunks - 1].used = m.used;
    tb_temp_depth -= 1;
    tb_lc_clear();
}
// --llvm: то же через указатель (из файла .ll так проще, чем отдавать struct по значению)
TB_INL void tb_temp_begin_p(tb_mark *m) { *m = tb_temp_begin(); }
TB_INL void tb_temp_end_p(tb_mark *m) { tb_temp_end(*m); }
// память функции: своя область, только если функцию позвали не изнутри другой области
TB_INL int tb_fa_begin(tb_mark *m) { if (tb_temp_depth != 0) return 0; *m = tb_temp_begin(); return 1; }
TB_INL void tb_fa_end(int fa, tb_mark *m) { if (fa) tb_temp_end(*m); }
// ---------- уборка памяти: сборщик мусора ----------
// Шаги циклов, функции и temp уже отдают память сами (своя временная память).
// А то, что живёт дольше (obj, списки, dict, тексты), раньше жило до конца программы.
// Теперь иногда (когда набралось много новой памяти) программа делает обход:
//   1) смотрит, что видно из переменных: стек, общие (shared) переменные, временная память;
//   2) от них идёт по всему, на что они указывают, и помечает это «нужно»;
//   3) всё не помеченное — мусор, его место отдаётся под новые значения.
// Обход идёт, только когда работает один поток: пока идут background или on all cores, ждём.
// TB_GC=0 — выключить уборку (для проверки), TB_GC_STRESS=N — обход на каждом N-м выделении,
// TB_GC_STATS=1 — печатать каждый обход.
#ifdef TB_BARE
TB_API void *tb_gc_alloc(long long n) {
    void *p = malloc(n > 0 ? n : 1);
    if (p == 0) tb_crash(0, "не хватило памяти");
    return p;
}
TB_API void tb_gc_free(void *p) { free(p); }
#define tb_gc_alloc_np tb_gc_alloc
TB_API void *tb_gc_realloc(void *p, long long old_n, long long new_n) {
    (void)old_n;
    p = realloc(p, new_n > 0 ? new_n : 1);
    if (p == 0) tb_crash(0, "не хватило памяти");
    return p;
}
#define tb_gc_root(p, n) ((void)(p), (void)(n))
#else
#include <setjmp.h>
#define TB_GSH 16
#define TB_GPG (1LL << TB_GSH)
#define TB_GNC 37
#define TB_GBIG 32768
// размеры мелких блоков: страница 64 КБ делится на блоки одного размера (шаг 8 байт у мелких — плотно, как подряд)
TB_API const long long tb_gsz[TB_GNC] = {16, 24, 32, 40, 48, 56, 64, 72, 80, 96, 112, 128, 160, 192, 224, 256,
    320, 384, 448, 512, 640, 768, 1024, 1280, 1536, 2048, 2560, 3072, 4096, 5120, 6144, 8192, 10240, 12288,
    16384, 21840, 32768};
typedef struct tb_gpage {
    char *start;
    long long bsize, nblocks;      // мелкие: размер блока и сколько их
    long long nbytes, cap;         // большой блок: сколько занято и сколько взято
    unsigned long long inv;        // 2^32 / bsize (вверх): номер блока умножением, без деления
    int large, cls, in_avail, np;  // np: внутри нет адресов (числа, тексты) — обход туда не смотрит
    unsigned char *fl;             // по байту на блок: 1 — занят, 2 — нужен (найден при обходе)
    unsigned char lfl;             // то же для большого блока
    void *free; long long nfree, bump;   // bump: блоки с этого номера ещё ни разу не брали (там нули)
    struct tb_gpage *next, *prev, *anext;
} tb_gpage;
typedef struct { char *p; long long n; } tb_grange;
TB_API unsigned char tb_gcls[TB_GBIG / 8 + 1];
TB_API tb_gpage *tb_gall = 0, *tb_glarge = 0, *tb_gavail[2][TB_GNC];
// адрес → страница: таблица в два шага (биты 47..32, потом 31..16)
TB_API tb_gpage **tb_gdir[1 << 16];
TB_API uintptr_t tb_glo = ~(uintptr_t)0, tb_ghi = 0;
TB_API long long tb_gsince = 0, tb_glive = 0, tb_gnext = 8LL << 20, tb_gstress = 0, tb_gcount = 0, tb_gruns = 0;
TB_API int tb_gready = 0, tb_goff = 0, tb_gstats = 0;
TB_API char *tb_gtop = 0;
TB_API pthread_mutex_t tb_glock = PTHREAD_MUTEX_INITIALIZER;
TB_API tb_grange *tb_groots = 0;
TB_API long long tb_gnroots = 0, tb_gcaproots = 0;

TB_API void tb_gsetup(void) {
    int c = 0;
    for (long long i = 0; i <= TB_GBIG / 8; i++) {
        while (tb_gsz[c] < i * 8) c++;
        tb_gcls[i] = (unsigned char)c;
    }
    tb_gready = 1;
}
TB_INL tb_gpage *tb_gmap_get(uintptr_t a) {
    if (a >> 48) return 0;
    tb_gpage **l2 = tb_gdir[a >> 32];
    return l2 ? l2[(a >> TB_GSH) & 0xFFFF] : 0;
}
TB_API void tb_gmap_put(uintptr_t a, tb_gpage *pg) {
    tb_gpage ***d = &tb_gdir[a >> 32];
    if (!*d) {
        *d = calloc(1 << 16, sizeof(tb_gpage *));
        if (!*d) tb_crash(0, "не хватило памяти");
    }
    (*d)[(a >> TB_GSH) & 0xFFFF] = pg;
}
TB_API void tb_gmap_add(tb_gpage *pg, long long size) {
    for (long long o = 0; o < size; o += TB_GPG) tb_gmap_put((uintptr_t)pg->start + o, pg);
    if ((uintptr_t)pg->start < tb_glo) tb_glo = (uintptr_t)pg->start;
    if ((uintptr_t)pg->start + size > tb_ghi) tb_ghi = (uintptr_t)pg->start + size;
}
TB_API void tb_gmap_remove(tb_gpage *pg, long long size) {
    for (long long o = 0; o < size; o += TB_GPG) tb_gmap_put((uintptr_t)pg->start + o, 0);
}
// память у системы: mmap всегда отдаёт нули и выровнено по 64 КБ (лишнее по краям отдаём назад)
#ifdef _WIN32
// Windows: VirtualAlloc тоже даёт нули, и адрес у него всегда кратен 64 КБ — обрезать нечего.
// munmap здесь зовётся только для целого куска из tb_gsys — это VirtualFree(MEM_RELEASE).
TB_API char *tb_gsys(long long size) {
    char *m = VirtualAlloc(0, (SIZE_T)size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!m) tb_crash(0, "не хватило памяти");
    return m;
}
#define munmap(p, n) (VirtualFree((p), 0, MEM_RELEASE) ? 0 : -1)
#else
#include <sys/mman.h>
#ifdef __linux__
#ifndef MREMAP_MAYMOVE
#define MREMAP_MAYMOVE 1
#endif
#ifndef MREMAP_FIXED
#define MREMAP_FIXED 2
#endif
extern void *mremap(void *old, size_t old_size, size_t new_size, int flags, ...);
#endif
TB_API char *tb_gsys(long long size) {
    size_t tot = (size_t)size + (size_t)TB_GPG;
    char *m = mmap(0, tot, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (m == MAP_FAILED) tb_crash(0, "не хватило памяти");
    uintptr_t a = ((uintptr_t)m + TB_GPG - 1) & ~(uintptr_t)(TB_GPG - 1);
    if (a > (uintptr_t)m) munmap(m, a - (uintptr_t)m);
    size_t tail = (uintptr_t)m + tot - (a + (size_t)size);
    if (tail) munmap((char *)a + size, tail);
    return (char *)a;
}
#endif
// страницы по 64 КБ берём у системы пачкой по 4 МБ; пустые страницы возвращаются в запас
TB_API char *tb_gfresh = 0, *tb_gfresh_end = 0;
TB_API void *tb_gspare = 0;
TB_API char *tb_gpage_mem(void) {
    if (tb_gspare) { void *p = tb_gspare; tb_gspare = *(void **)p; *(void **)p = 0; return p; }
    if (tb_gfresh == tb_gfresh_end) { tb_gfresh = tb_gsys(64 * TB_GPG); tb_gfresh_end = tb_gfresh + 64 * TB_GPG; }
    char *p = tb_gfresh;
    tb_gfresh += TB_GPG;
    return p;
}
TB_API tb_gpage *tb_gnewpage(int cls, int np) {
    tb_gpage *pg = calloc(1, sizeof(tb_gpage));
    if (!pg) tb_crash(0, "не хватило памяти");
    pg->start = tb_gpage_mem();
    pg->cls = cls; pg->np = np; pg->bsize = tb_gsz[cls]; pg->nblocks = TB_GPG / pg->bsize;
    pg->inv = ((1ULL << 32) + pg->bsize - 1) / pg->bsize;
    pg->fl = calloc(pg->nblocks, 1);
    if (!pg->fl) tb_crash(0, "не хватило памяти");
    pg->free = 0; pg->bump = 0;
    pg->nfree = pg->nblocks;
    pg->next = tb_gall; tb_gall = pg;
    tb_gmap_add(pg, TB_GPG);
    pg->anext = tb_gavail[np][cls]; tb_gavail[np][cls] = pg; pg->in_avail = 1;
    return pg;
}
#define TB_GIDX(pg, off) ((long long)(((unsigned long long)(off) * (pg)->inv) >> 32))
// блок, внутрь которого указывает адрес a (или 0, если это не наша занятая память)
TB_INL char *tb_gblock(uintptr_t a, tb_gpage **out) {
    if (a < tb_glo || a >= tb_ghi) return 0;
    tb_gpage *pg = tb_gmap_get(a);
    if (!pg) return 0;
    if (pg->large) {
        if (a >= (uintptr_t)pg->start + (uintptr_t)pg->nbytes) return 0;
        *out = pg;
        return pg->start;
    }
    long long i = TB_GIDX(pg, a - (uintptr_t)pg->start);
    if (i >= pg->nblocks || !(pg->fl[i] & 1)) return 0;
    *out = pg;
    return pg->start + i * pg->bsize;
}
TB_API void tb_gc_collect(void);
TB_API void *tb_galloc_locked(long long n, int np) {
    if (!tb_gready) tb_gsetup();
    if (n <= 0) n = 1;
    // +1 байт: адрес «сразу за концом» (так иногда считает C) всё ещё внутри блока
    if (n >= 64) n += 1;
    if (TB_RARE(tb_gsince >= tb_gnext || tb_gstress) && !tb_goff && tb_gtop &&
        __atomic_load_n(&tb_gthreads, __ATOMIC_ACQUIRE) == 0 &&
        (tb_gsince >= tb_gnext || (tb_gstress && ++tb_gcount % tb_gstress == 0)))
        tb_gc_collect();
    if (n <= TB_GBIG) {
        int cls = tb_gcls[(n + 7) >> 3];
        tb_gpage *pg = tb_gavail[np][cls];
        if (TB_RARE(!pg)) pg = tb_gnewpage(cls, np);
        void **b;
        if (pg->free) {
            b = pg->free;
            pg->free = *b;
            *b = 0;
            pg->fl[TB_GIDX(pg, (char *)b - pg->start)] = 1;
        } else {
            b = (void **)(pg->start + pg->bump * pg->bsize);
            pg->fl[pg->bump++] = 1;
        }
        if (--pg->nfree == 0) { tb_gavail[np][cls] = pg->anext; pg->in_avail = 0; }
        tb_gsince += pg->bsize;
        return b;
    }
    long long cap = (n + TB_GPG - 1) & ~(TB_GPG - 1);
    tb_gpage *pg = calloc(1, sizeof(tb_gpage));
    if (!pg) tb_crash(0, "не хватило памяти");
    pg->start = tb_gsys(cap);
    pg->large = 1; pg->np = np; pg->nbytes = n; pg->cap = cap; pg->lfl = 1;
    pg->next = tb_glarge; if (tb_glarge) tb_glarge->prev = pg; tb_glarge = pg;
    tb_gmap_add(pg, cap);
    tb_gsince += cap;
    return pg->start;
}
TB_API void tb_gfree_locked(void *p) {
    tb_gpage *pg = 0;
    char *b = tb_gblock((uintptr_t)p, &pg);
    if (!b || b != (char *)p) return;   // не наша память (например, текст из кода) — не трогаем
    if (pg->large) {
        if (pg->prev) pg->prev->next = pg->next; else tb_glarge = pg->next;
        if (pg->next) pg->next->prev = pg->prev;
        tb_gmap_remove(pg, pg->cap);
        munmap(pg->start, pg->cap);
        free(pg);
        return;
    }
    memset(b, 0, pg->bsize);
    pg->fl[TB_GIDX(pg, b - pg->start)] = 0;
    *(void **)b = pg->free; pg->free = b; pg->nfree++;
    if (!pg->in_avail) { pg->anext = tb_gavail[pg->np][pg->cls]; tb_gavail[pg->np][pg->cls] = pg; pg->in_avail = 1; }
}
TB_INL int tb_gneed_lock(void) { return __atomic_load_n(&tb_gthreads, __ATOMIC_ACQUIRE) > 0; }
TB_INL void *tb_gc_alloc2(long long n, int np) {
    if (TB_RARE(tb_gneed_lock())) {
        pthread_mutex_lock(&tb_glock);
        void *p = tb_galloc_locked(n, np);
        pthread_mutex_unlock(&tb_glock);
        return p;
    }
    return tb_galloc_locked(n, np);
}
TB_API void *tb_gc_alloc(long long n) { return tb_gc_alloc2(n, 0); }
// память без адресов внутри (числа, тексты): уборка не читает её содержимое
TB_API void *tb_gc_alloc_np(long long n) { return tb_gc_alloc2(n, 1); }
TB_API void tb_gc_free(void *p) {
    if (!p) return;
    int lk = tb_gneed_lock();
    if (lk) pthread_mutex_lock(&tb_glock);
    tb_gfree_locked(p);
    if (lk) pthread_mutex_unlock(&tb_glock);
}
// вырастить блок: если места хватает — тот же блок, иначе новый, старый отдаём
TB_API void *tb_gc_realloc(void *p, long long old_n, long long new_n) {
    int lk = tb_gneed_lock();
    if (lk) pthread_mutex_lock(&tb_glock);
    tb_gpage *pg = 0;
    char *b = p ? tb_gblock((uintptr_t)p, &pg) : 0;
    int own = b != 0 && b == (char *)p;
    long long want = new_n >= 64 ? new_n + 1 : (new_n > 0 ? new_n : 1);
    if (own && pg->large && want <= pg->cap) {
        if (want > pg->nbytes) pg->nbytes = want;
        if (lk) pthread_mutex_unlock(&tb_glock);
        return p;
    }
    if (own && !pg->large && want <= pg->bsize) {
        if (lk) pthread_mutex_unlock(&tb_glock);
        return p;
    }
#ifdef __linux__
    // большой блок растёт без копирования: система переносит его страницы на новое место
    if (own && pg->large) {
        long long cap = (want + TB_GPG - 1) & ~(TB_GPG - 1);
        if (cap < 2 * pg->cap) cap = 2 * pg->cap;
        char *dst = tb_gsys(cap);
        void *r = mremap(pg->start, (size_t)pg->cap, (size_t)cap, MREMAP_MAYMOVE | MREMAP_FIXED, dst);
        if (r != MAP_FAILED) {
            tb_gmap_remove(pg, pg->cap);
            pg->start = (char *)r; pg->cap = cap; pg->nbytes = want;
            tb_gmap_add(pg, cap);
            tb_gsince += cap / 2;
            if (lk) pthread_mutex_unlock(&tb_glock);
            return r;
        }
        munmap(dst, cap);
    }
#endif
    long long keep = old_n < new_n ? old_n : new_n;
    if (own) { long long room = pg->large ? pg->nbytes : pg->bsize; if (keep > room) keep = room; }
    void *q = tb_galloc_locked(new_n, own ? pg->np : 0);
    if (keep > 0 && p) memcpy(q, p, keep);
    if (own) tb_gfree_locked(p);
    if (lk) pthread_mutex_unlock(&tb_glock);
    return q;
}
// место, где программа хранит значения вне стека (общие переменные): обход смотрит и туда
TB_API void tb_gc_root(void *p, long long n) {
    if (tb_gnroots == tb_gcaproots) {
        tb_gcaproots = tb_gcaproots * 2 + 16;
        tb_groots = realloc(tb_groots, sizeof(tb_grange) * tb_gcaproots);
        if (!tb_groots) tb_crash(0, "не хватило памяти");
    }
    tb_groots[tb_gnroots].p = (char *)p;
    tb_groots[tb_gnroots].n = n;
    tb_gnroots++;
}
// очередь обхода
typedef struct { tb_grange *a; long long n, cap; } tb_gms;
TB_API _Thread_local tb_gms *tb_gcur = 0;
TB_API tb_gms tb_gmain_q = {0, 0, 0};
TB_INL void tb_gpush(tb_gms *q, char *p, long long n) {
    if (TB_RARE(q->n == q->cap)) {
        q->cap = q->cap * 2 + 1024;
        q->a = realloc(q->a, sizeof(tb_grange) * q->cap);
        if (!q->a) tb_crash(0, "не хватило памяти для уборки");
    }
    q->a[q->n].p = p;
    q->a[q->n].n = n;
    q->n++;
}
// последние страницы обхода: соседние адреса обычно ведут на ту же страницу — без поиска по таблице
TB_API _Thread_local tb_gpage *tb_glast[16];
TB_INL void tb_gmark(uintptr_t a) {
    tb_gpage *pg = tb_glast[(a >> TB_GSH) & 15];
    char *b;
    unsigned char *f;
    if (pg && a - (uintptr_t)pg->start < (uintptr_t)TB_GPG) {
        long long i = TB_GIDX(pg, a - (uintptr_t)pg->start);
        if (i >= pg->nblocks || !(pg->fl[i] & 1)) return;
        b = pg->start + i * pg->bsize;
        f = &pg->fl[i];
    } else {
        if (a < tb_glo || a >= tb_ghi) return;
        b = tb_gblock(a, &pg);
        if (!b) return;
        if (pg->large) f = &pg->lfl;
        else { f = &pg->fl[TB_GIDX(pg, b - pg->start)]; tb_glast[(a >> TB_GSH) & 15] = pg; }
    }
    if (*f & 2) return;
    *f |= 2;
    if (pg->np) return;
    tb_gpush(tb_gcur, b, pg->large ? pg->nbytes : pg->bsize);
    __builtin_prefetch(b);
}
TB_API void tb_gscan(const char *lo, const char *hi) {
    uintptr_t p = ((uintptr_t)lo + 7) & ~(uintptr_t)7;
    for (; p + 8 <= (uintptr_t)hi; p += 8) tb_gmark(*(const uintptr_t *)p);
}
// одна запись очереди: большой блок читаем кусками по 4 КБ, остаток кладём обратно,
// а найденное в куске обходим сразу — так очередь остаётся маленькой
TB_INL void tb_gstep(tb_gms *q) {
    tb_grange r = q->a[--q->n];
    if (r.n > 4096) {
        q->a[q->n].p = r.p + 4096;
        q->a[q->n].n = r.n - 4096;
        q->n++;
        r.n = 4096;
    }
    tb_gscan(r.p, r.p + r.n);
}
TB_API void tb_gdrain(void) {
    tb_gms *q = tb_gcur;
    while (q->n > 0) tb_gstep(q);
}
__attribute__((noinline)) TB_API void tb_gscan_stack(void) {
    volatile char here = 0;
    tb_gscan((const char *)&here, tb_gtop);
}
__attribute__((noinline)) TB_API void tb_gc_run(void) {
    memset(tb_glast, 0, sizeof tb_glast);
    tb_gcur = &tb_gmain_q;
    // регистры процессора — на стек: в них тоже могут быть нужные адреса
    __builtin_unwind_init();
    jmp_buf jb;
    setjmp(jb);
    tb_gscan((const char *)&jb, (const char *)&jb + sizeof jb);
    tb_gscan_stack();
    tb_gdrain();
    for (long long i = 0; i < tb_gnroots; i++) { tb_gscan(tb_groots[i].p, tb_groots[i].p + tb_groots[i].n); tb_gdrain(); }
    for (int i = 0; i < tb_nchunks; i++) {
        // временная память может быть большой: тоже кусками
        for (long long o = 0; o < tb_chunks[i].used; o += 4096) {
            long long e = o + 4096 < tb_chunks[i].used ? o + 4096 : tb_chunks[i].used;
            tb_gscan(tb_chunks[i].mem + o, tb_chunks[i].mem + e);
            tb_gdrain();
        }
    }
    tb_gdrain();
    memset(tb_glast, 0, sizeof tb_glast);
}
TB_API double tb_gnow(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6; }
TB_API void tb_gc_collect(void) {
    tb_gruns++;
    double t0 = tb_gstats ? tb_gnow() : 0;
    tb_gc_run();
    double t1 = tb_gstats ? tb_gnow() : 0;
    // всё не помеченное — мусор
    long long live = 0;
    int keep_empty[TB_GNC];
    for (int c = 0; c < TB_GNC; c++) { tb_gavail[0][c] = 0; tb_gavail[1][c] = 0; keep_empty[c] = 2; }
    tb_gpage **pp = &tb_gall;
    while (*pp) {
        tb_gpage *pg = *pp;
        long long used = 0;
        pg->free = 0; pg->nfree = pg->nblocks - pg->bump;
        long long i = pg->bump - 1;
        // быстрый путь: 8 подряд занятых и нужных блоков — просто снимаем отметки
        long long full = 0;
        for (long long k = 0; k + 8 <= pg->bump; k += 8) {
            unsigned long long w;
            memcpy(&w, pg->fl + k, 8);
            if (w != 0x0303030303030303ULL) break;
            w = 0x0101010101010101ULL;
            memcpy(pg->fl + k, &w, 8);
            full = k + 8;
        }
        used += full;
        for (; i >= full; i--) {
            char *b = pg->start + i * pg->bsize;
            if (pg->fl[i] == 3) { pg->fl[i] = 1; used++; continue; }
            if (pg->fl[i] & 1) memset(b, 0, pg->bsize);
            pg->fl[i] = 0;
            *(void **)b = pg->free; pg->free = b; pg->nfree++;
        }
        if (used == 0 && keep_empty[pg->cls] == 0) {
            *pp = pg->next;
            tb_gmap_remove(pg, TB_GPG);
            // страница — в запас, чистой (в свободных блоках лежали ссылки на соседей)
            memset(pg->start, 0, pg->bump * pg->bsize);
            *(void **)pg->start = tb_gspare; tb_gspare = pg->start;
            free(pg->fl); free(pg);
            continue;
        }
        if (used == 0) keep_empty[pg->cls]--;
        live += used * pg->bsize;
        pg->in_avail = pg->nfree > 0;
        if (pg->in_avail) { pg->anext = tb_gavail[pg->np][pg->cls]; tb_gavail[pg->np][pg->cls] = pg; }
        pp = &pg->next;
    }
    tb_gpage *pg = tb_glarge;
    while (pg) {
        tb_gpage *nx = pg->next;
        if (!(pg->lfl & 2)) {
            if (pg->prev) pg->prev->next = pg->next; else tb_glarge = pg->next;
            if (pg->next) pg->next->prev = pg->prev;
            tb_gmap_remove(pg, pg->cap);
            munmap(pg->start, pg->cap);
            free(pg);
        } else {
            pg->lfl = 1;
            live += pg->cap;
        }
        pg = nx;
    }
    tb_lc_clear();   // длины текстов по адресу: адрес мог достаться новому тексту
    long long before = tb_glive + tb_gsince;
    tb_glive = live;
    tb_gsince = 0;
    // следующий обход — когда новой памяти станет вдвое больше нужной
    // если мусора почти не нашлось (программа копит данные), следующий обход — ещё позже
    // если мусора почти не нашлось (программа копит данные) два раза подряд — ещё реже (×8),
    // но лишней памяти сверх «вдвое» не больше 512 МБ
    static int tb_gkeep = 0;
    tb_gkeep = live * 10 > before * 9 ? tb_gkeep + 1 : 0;
    long long k = tb_gkeep >= 2 ? 8 : (live * 4 > before * 3 ? 4 : 2);
    long long next = k * live;
    long long cap = 2 * live > live + (512LL << 20) ? 2 * live : live + (512LL << 20);
    if (next > cap) next = cap;
    tb_gnext = next > (8LL << 20) ? next : (8LL << 20);
    if (tb_gstats) fprintf(stderr, tb_tr("[уборка %lld: нужно %lld МБ, было %lld МБ, обход %.1f мс, чистка %.1f мс]\n"),
        tb_gruns, live >> 20, before >> 20, t1 - t0, tb_gnow() - t1);
}
// начало программы: top — адрес в кадре main, выше всех кадров программы
// main программы зовём через этот шаг (не встраивается): её переменные точно ниже tb_top
__attribute__((noinline)) TB_API void tb_call_main(void (*f)(void)) {
    void (*volatile g)(void) = f;
    g();
}
TB_API void tb_gc_init(void *top) {
    tb_gtop = (char *)top;
    const char *e = getenv("TB_GC");
    if (e && e[0] == '0') tb_goff = 1;
    e = getenv("TB_GC_STATS");
    if (e && e[0] == '1') tb_gstats = 1;
    e = getenv("TB_GC_STRESS");
    if (e) tb_gstress = atoll(e);
}
#endif
TB_API void *tb_mem(long long n) {
    if (tb_temp_depth > 0) return tb_temp_alloc(n);
    return tb_gc_alloc(n);
}
// то же для памяти без адресов внутри: текст, числа
TB_API void *tb_mem_np(long long n) {
    if (tb_temp_depth > 0) return tb_temp_alloc(n);
    return tb_gc_alloc_np(n);
}
#define tb_tmem tb_mem_np
// вырасти кусок: временный текущей области растёт там же, обычный — через realloc.
// Кусок из внешней области (список создан снаружи, растёт внутри temp или шага цикла)
// переезжает в обычную память: внутренняя область скоро отдаётся, а список живёт дольше.
TB_API void *tb_resize(void *p, long long old_n, long long new_n) {
    tb_lc_clear();
    if (tb_nchunks > 0 && tb_in_temp(p)) {
        void *q = tb_in_cur_temp(p) ? tb_temp_alloc(new_n) : tb_gc_alloc(new_n);
        memcpy(q, p, old_n);
        return q;
    }
    return tb_gc_realloc(p, old_n, new_n);
}
TB_API tb_list *tb_list_new(long long size) {
    tb_list *l = tb_mem(sizeof(tb_list));
    l->len = 0; l->cap = 4; l->size = size; l->data = tb_mem(size * 4);
    return l;
}
TB_API tb_list *tb_list_new_np(long long size) {
    tb_list *l = tb_mem(sizeof(tb_list));
    l->len = 0; l->cap = 4; l->size = size; l->data = tb_mem_np(size * 4);
    return l;
}
TB_API tb_list *tb_list_from_np(long long n, long long size, const void *src) {
    tb_list *l = tb_mem(sizeof(tb_list));
    l->len = n; l->cap = n; l->size = size; l->data = tb_mem_np(size * n);
    memcpy(l->data, src, size * n);
    return l;
}
TB_API tb_list *tb_list_from(long long n, long long size, const void *src) {
    tb_list *l = tb_mem(sizeof(tb_list));
    l->len = n; l->cap = n; l->size = size; l->data = tb_mem(size * n);
    memcpy(l->data, src, size * n);
    return l;
}
// size передаётся как sizeof(T): после встраивания C знает его заранее
TB_INL void *tb_at(tb_list *l, long long i, long long size, int line) {
    // одно сравнение вместо двух: отрицательный номер как unsigned становится огромным
    if (TB_RARE((unsigned long long)i >= (unsigned long long)l->len)) tb_crash(line, "номер за пределами списка");
    return l->data + i * size;
}
TB_INL void *tb_grow(tb_list *l) {
    // cap < 0: это кусок (each piece in data by N) или список, который сейчас режут на куски
    if (TB_RARE(l->len >= l->cap)) {
        if (l->cap < 0) tb_crash(0, "список нельзя растить, пока по нему идёт each ... by N (и сам кусок растить нельзя)");
        long long old = l->cap * l->size;
        l->cap = l->cap * 2 + 4;
        // realloc часто растит большой кусок на месте, без копирования
        l->data = tb_resize(l->data, old, l->cap * l->size);
    }
    l->len += 1;
    return l->data + (l->len - 1) * l->size;
}
TB_API void *tb_pop(tb_list *l, int line) {
    if (l->len == 0) tb_crash(line, ".pop() у пустого списка");
    l->len -= 1;
    return l->data + l->len * l->size;
}
// ---------- list bool: по одному биту на элемент (в 8 раз меньше памяти) ----------
// тот же tb_list: len и cap — в битах, size = 0, data — слова по 64 бита
TB_API tb_list *tb_bits_new(void) {
    tb_list *l = tb_mem(sizeof(tb_list));
    l->len = 0; l->cap = 64; l->size = 0; l->data = tb_mem_np(8);
    memset(l->data, 0, 8);
    return l;
}
TB_API tb_list *tb_bits_from(long long n, const unsigned char *src) {
    tb_list *l = tb_mem(sizeof(tb_list));
    long long words = (n + 63) / 64 + (n == 0);
    l->len = n; l->cap = words * 64; l->size = 0; l->data = tb_mem_np(words * 8);
    memset(l->data, 0, words * 8);
    unsigned long long *w = (unsigned long long *)l->data;
    for (long long i = 0; i < n; i++) if (src[i]) w[i >> 6] |= 1ULL << (i & 63);
    return l;
}
// бит без проверки номера (для each — номер всегда внутри)
#define TB_BIT(l, i) ((_Bool)((((unsigned long long *)(l)->data)[(i) >> 6] >> ((i) & 63)) & 1))
TB_INL _Bool tb_bget(tb_list *l, long long i, int line) {
    if (TB_RARE((unsigned long long)i >= (unsigned long long)l->len)) tb_crash(line, "номер за пределами списка");
    return TB_BIT(l, i);
}
TB_INL void tb_bset(tb_list *l, long long i, _Bool v, int line) {
    if (TB_RARE((unsigned long long)i >= (unsigned long long)l->len)) tb_crash(line, "номер за пределами списка");
    unsigned long long *w = (unsigned long long *)l->data + (i >> 6), m = 1ULL << (i & 63);
    *w = v ? (*w | m) : (*w & ~m);
}
TB_INL void tb_badd(tb_list *l, _Bool v) {
    if (TB_RARE(l->len >= l->cap)) {
        if (l->cap < 0) tb_crash(0, "список нельзя растить, пока по нему идёт each ... by N (и сам кусок растить нельзя)");
        long long old = l->cap / 8;
        l->cap = l->cap * 2;
        l->data = tb_resize(l->data, old, l->cap / 8);
        memset(l->data + old, 0, l->cap / 8 - old);
    }
    long long i = l->len++;
    unsigned long long *w = (unsigned long long *)l->data + (i >> 6), m = 1ULL << (i & 63);
    *w = v ? (*w | m) : (*w & ~m);
}
TB_INL _Bool tb_bpop(tb_list *l, int line) {
    if (l->len == 0) tb_crash(line, ".pop() у пустого списка");
    l->len -= 1;
    return TB_BIT(l, l->len);
}
// N одинаковых битов в конец (repeat N times: flags.add(true))
TB_API void tb_bfill(tb_list *l, long long n, _Bool v) {
    if (n <= 0) return;
    if (l->cap < 0) tb_crash(0, "список нельзя растить, пока по нему идёт each ... by N (и сам кусок растить нельзя)");
    long long need = l->len + n;
    if (need > l->cap) {
        long long old = l->cap / 8, cap = l->cap;
        while (cap < need) cap *= 2;
        l->data = tb_resize(l->data, old, cap / 8);
        memset(l->data + old, 0, cap / 8 - old);
        l->cap = cap;
    }
    unsigned long long *w = (unsigned long long *)l->data;
    long long i = l->len;
    for (; i < need && (i & 63); i++) w[i >> 6] = v ? (w[i >> 6] | 1ULL << (i & 63)) : (w[i >> 6] & ~(1ULL << (i & 63)));
    if (need - i >= 64) { memset(w + (i >> 6), v ? 0xff : 0, ((need - i) >> 6) * 8); i += (need - i) & ~63LL; }
    for (; i < need; i++) w[i >> 6] = v ? (w[i >> 6] | 1ULL << (i & 63)) : (w[i >> 6] & ~(1ULL << (i & 63)));
    l->len = need;
}
// значения dict bool лежат байтами — в list bool их надо переложить в биты
TB_API tb_list *tb_bits_of_bytes(tb_list *b) { return tb_bits_from(b->len, (const unsigned char *)b->data); }
// N одинаковых элементов в конец (repeat N times: nums.add(0))
TB_API void tb_fill(tb_list *l, long long n, const void *v) {
    if (n <= 0) return;
    if (l->len + n > l->cap) {
        if (l->cap < 0) tb_crash(0, "список нельзя растить, пока по нему идёт each ... by N (и сам кусок растить нельзя)");
        long long cap = l->cap * 2 + 4;
        if (cap < l->len + n) cap = l->len + n;
        l->data = tb_resize(l->data, l->cap * l->size, cap * l->size);
        l->cap = cap;
    }
    char *p = l->data + l->len * l->size;
    int zero = 1;
    for (long long b = 0; b < l->size; b++) if (((const char *)v)[b]) zero = 0;
    if (zero) memset(p, 0, n * l->size);
    else for (long long i = 0; i < n; i++) memcpy(p + i * l->size, v, l->size);
    l->len += n;
}
TB_API void *tb_nn(void *p, int line) {
    if (p == 0) tb_crash(line, "obj пустой: его ещё не создали");
    return p;
}
TB_API const char *tb_cat(const char *a, const char *b) {
    size_t la = strlen(a), lb = strlen(b);
    char *s = tb_tmem(la + lb + 1);
    memcpy(s, a, la);
    memcpy(s + la, b, lb + 1);
    return s;
}
TB_API const char *tb_itos(long long x) { char *s = tb_tmem(32); snprintf(s, 32, "%lld", x); return s; }
TB_API const char *tb_dtos(double x) { char *s = tb_tmem(40); snprintf(s, 40, "%g", x); return s; }
TB_API const char *tb_btos(int x) { return x ? "true" : "false"; }
// текст из одного байта: 256 готовых строк, без выделения памяти на каждую букву
// таблица постоянная: компилятор C видит, что второй байт всегда 0, и  ch == ","  становится одним сравнением байта
TB_API const char tb_chars[512] = {
    0,0,1,0,2,0,3,0,4,0,5,0,6,0,7,0,8,0,9,0,10,0,11,0,12,0,13,0,14,0,15,0,
    16,0,17,0,18,0,19,0,20,0,21,0,22,0,23,0,24,0,25,0,26,0,27,0,28,0,29,0,30,0,31,0,
    32,0,33,0,34,0,35,0,36,0,37,0,38,0,39,0,40,0,41,0,42,0,43,0,44,0,45,0,46,0,47,0,
    48,0,49,0,50,0,51,0,52,0,53,0,54,0,55,0,56,0,57,0,58,0,59,0,60,0,61,0,62,0,63,0,
    64,0,65,0,66,0,67,0,68,0,69,0,70,0,71,0,72,0,73,0,74,0,75,0,76,0,77,0,78,0,79,0,
    80,0,81,0,82,0,83,0,84,0,85,0,86,0,87,0,88,0,89,0,90,0,91,0,92,0,93,0,94,0,95,0,
    96,0,97,0,98,0,99,0,100,0,101,0,102,0,103,0,104,0,105,0,106,0,107,0,108,0,109,0,110,0,111,0,
    112,0,113,0,114,0,115,0,116,0,117,0,118,0,119,0,120,0,121,0,122,0,123,0,124,0,125,0,126,0,127,0,
    128,0,129,0,130,0,131,0,132,0,133,0,134,0,135,0,136,0,137,0,138,0,139,0,140,0,141,0,142,0,143,0,
    144,0,145,0,146,0,147,0,148,0,149,0,150,0,151,0,152,0,153,0,154,0,155,0,156,0,157,0,158,0,159,0,
    160,0,161,0,162,0,163,0,164,0,165,0,166,0,167,0,168,0,169,0,170,0,171,0,172,0,173,0,174,0,175,0,
    176,0,177,0,178,0,179,0,180,0,181,0,182,0,183,0,184,0,185,0,186,0,187,0,188,0,189,0,190,0,191,0,
    192,0,193,0,194,0,195,0,196,0,197,0,198,0,199,0,200,0,201,0,202,0,203,0,204,0,205,0,206,0,207,0,
    208,0,209,0,210,0,211,0,212,0,213,0,214,0,215,0,216,0,217,0,218,0,219,0,220,0,221,0,222,0,223,0,
    224,0,225,0,226,0,227,0,228,0,229,0,230,0,231,0,232,0,233,0,234,0,235,0,236,0,237,0,238,0,239,0,
    240,0,241,0,242,0,243,0,244,0,245,0,246,0,247,0,248,0,249,0,250,0,251,0,252,0,253,0,254,0,255,0,
};
TB_INL const char *tb_chr(long long c) { return tb_chars + 2 * (unsigned char)c; }
TB_INL long long tb_tlen(const char *s) {
    if (tb_lc_p[0] == s) return tb_lc_n[0];
    if (tb_lc_p[1] == s) return tb_lc_n[1];
    long long n = (long long)strlen(s);
    tb_lc_p[tb_lc_next] = s; tb_lc_n[tb_lc_next] = n; tb_lc_next ^= 1;
    return n;
}
// ---------- буквы: len, s[i], cut, find, code, char и each считают буквы, а не байты ----------
// Текст хранится в UTF-8: латинская буква — 1 байт, русская — 2, иероглиф — 3, смайлик — 4.
// Байт, который не складывается в букву (испорченный UTF-8, байты с диска), — сам себе буква.
TB_INL long long tb_u8n(const unsigned char *p) {
    unsigned char b = p[0];
    if (b < 0xC2 || b > 0xF4) return 1;
    long long need = b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4;
    for (long long k = 1; k < need; k++) if ((p[k] & 0xC0) != 0x80) return 1;
    return need;
}
// сколько букв в первых nb байтах
TB_API long long tb_u8count(const char *s, long long nb) {
    const unsigned char *p = (const unsigned char *)s, *e = p + nb;
    long long n = 0;
    while (p < e) {
        if (*p < 0x80) { p++; n++; continue; }
        long long k = tb_u8n(p);
        if (p + k > e) k = 1;
        p += k; n++;
    }
    return n;
}
// память о последних текстах: адрес, байты, буквы и где мы стояли (буква li начинается с байта bi).
// s[i] подряд в цикле — шаг вперёд от прошлого места, а не счёт с начала.
typedef struct { const char *p; long long nb, nl, li, bi; } tb_u8slot;
TB_API _Thread_local tb_u8slot tb_u8c[4];
TB_API _Thread_local int tb_u8c_next;
TB_INL void tb_u8c_clear(void) { for (int k = 0; k < 4; k++) tb_u8c[k].p = 0; }
// nb < 0: длину в байтах посчитать (текст не меняется); nb >= 0: текст, в который дописывают
TB_API tb_u8slot *tb_u8info(const char *s, long long nb) {
    for (int k = 0; k < 4; k++) {
        tb_u8slot *c = &tb_u8c[k];
        if (c->p != s) continue;
        if (nb < 0 || nb == c->nb) return c;
        if (nb > c->nb) {   // дописали в конец: досчитать только новое
            // последняя буква могла быть недописанной: пересчитать с её начала (не дальше 3 байт назад)
            long long from = c->nb, b = c->nb;
            while (b > 0 && c->nb - b < 3 && ((unsigned char)s[b - 1] & 0xC0) == 0x80) b--;
            if (b > 0 && (unsigned char)s[b - 1] >= 0xC0) from = b - 1;
            c->nl = c->nl - tb_u8count(s + from, c->nb - from) + tb_u8count(s + from, nb - from);
            c->nb = nb;
            if (c->bi > from) { c->li = 0; c->bi = 0; }
            return c;
        }
        break;
    }
    tb_u8slot *c = &tb_u8c[tb_u8c_next];
    tb_u8c_next = (tb_u8c_next + 1) & 3;
    c->p = s;
    c->nb = nb >= 0 ? nb : (long long)strlen(s);
    c->nl = tb_u8count(s, c->nb);
    c->li = 0; c->bi = 0;
    return c;
}
TB_API long long tb_ulen(const char *s) { return tb_u8info(s, -1)->nl; }
TB_API long long tb_ulen_n(const char *s, long long nb) { return nb < 0 ? tb_ulen(s) : tb_u8info(s, nb)->nl; }
// байт, с которого начинается буква i (i == букв — конец текста)
TB_API long long tb_u8off(tb_u8slot *c, long long i) {
    if (c->nl == c->nb) return i;   // одна латиница: буква = байт
    const unsigned char *s = (const unsigned char *)c->p;
    long long li = c->li, bi = c->bi;
    if (i < li && i < li - i) { li = 0; bi = 0; }   // ближе к началу, чем к прошлому месту
    while (li < i) { long long k = tb_u8n(s + bi); if (bi + k > c->nb) k = 1; bi += k; li++; }
    while (li > i) {   // назад: на начало предыдущей буквы
        long long b = bi - 1, back = 0;
        while (b > 0 && (s[b] & 0xC0) == 0x80 && back < 3) { b--; back++; }
        if (b + tb_u8n(s + b) != bi) b = bi - 1;   // не сложилось в букву — один байт
        bi = b; li--;
    }
    c->li = li; c->bi = bi;
    return bi;
}
// буквы из двух байт (русские, греческие...): готовые строки, как tb_chars для латиницы
TB_API char tb_chars2[2048 * 4];
TB_API const char *tb_u8text(const char *p, long long n) {
    if (n == 1) return tb_chr((unsigned char)p[0]);
    if (n == 2) {
        unsigned cp = (((unsigned char)p[0] & 0x1F) << 6) | ((unsigned char)p[1] & 0x3F);
        char *t = tb_chars2 + cp * 4;
        if (!t[0]) { t[1] = p[1]; t[2] = 0; __atomic_store_n(&t[0], p[0], __ATOMIC_RELEASE); }
        return t;
    }
    char *r = tb_tmem(n + 1);
    memcpy(r, p, n); r[n] = 0;
    return r;
}
// s[i]: буква номер i; n — длина в байтах, если компилятор её знает (текст, в который дописывают), иначе -1
TB_API const char *tb_char_at(const char *s, long long i, long long n, int line) {
    tb_u8slot *c = tb_u8info(s, n);
    if (i < 0 || i >= c->nl) tb_crash(line, "номер за пределами текста");
    if (c->nl == c->nb) return tb_chr((unsigned char)s[i]);
    long long b = tb_u8off(c, i);
    long long k = tb_u8n((const unsigned char *)s + b);
    if (b + k > c->nb) k = 1;
    return tb_u8text(s + b, k);
}
// each ch in s: буква с байта *i; *i становится последним байтом буквы (цикл сам прибавит 1)
TB_API const char *tb_u8take(const char *s, long long *i) {
    const unsigned char *p = (const unsigned char *)s + *i;
    if (*p < 0x80) return tb_chr(*p);
    long long k = tb_u8n(p);
    *i += k - 1;
    return tb_u8text((const char *)p, k);
}
// s += b: дописать в конец своей памяти s, а не собирать третий текст из двух.
// *rl — длина s в своей памяти (-1: своей памяти нет, s могли сохранить где-то ещё — сначала копия),
// *rc — сколько там места.
TB_API void tb_app_n(const char **p, long long *rl, long long *rc, const char *b, long long lb);
// число цифрами в конец буфера d[24]: вернёт начало цифр, длину — в *n
TB_INL const char *tb_digits(long long x, char *d, long long *n) {
    unsigned long long u = x < 0 ? 0ULL - (unsigned long long)x : (unsigned long long)x;
    char *p = d + 24;
    do { *--p = (char)('0' + u % 10); u /= 10; } while (u);
    if (x < 0) *--p = '-';
    *n = d + 24 - p;
    return p;
}
TB_INL void tb_app(const char **p, long long *rl, long long *rc, const char *b) {
    tb_app_n(p, rl, rc, b, (long long)strlen(b));
}
// дописать число: цифры пишутся прямо в конец, без отдельного текста
TB_INL void tb_app_i(const char **p, long long *rl, long long *rc, long long x) {
    char d[24]; int n = 0;
    unsigned long long u = x < 0 ? 0ULL - (unsigned long long)x : (unsigned long long)x;
    do { d[23 - n++] = (char)('0' + u % 10); u /= 10; } while (u);
    if (x < 0) d[23 - n++] = '-';
    tb_app_n(p, rl, rc, d + 24 - n, n);
}
TB_API void tb_app_n(const char **p, long long *rl, long long *rc, const char *b, long long lb);
// ядро отдаёт свой кусок в общий текст: если общий ещё пустой — забирает память куска целиком, без копии
TB_API void tb_app_take(const char **p, long long *rl, long long *rc, const char *b, long long brl, long long brc) {
    if (*rl < 0 && (*p)[0] == 0 && brl >= 0) { *p = b; *rl = brl; *rc = brc; return; }
    tb_app_n(p, rl, rc, b, brl >= 0 ? brl : (long long)strlen(b));
}
TB_API void tb_app_n(const char **p, long long *rl, long long *rc, const char *b, long long lb) {
    char *s = (char *)*p;
    if (*rl < 0) {
        long long la = (long long)strlen(s);
        long long cap = 2 * (la + lb) + 1;
        if (cap < 64) cap = 64;
        char *r = tb_tmem(cap);
        memcpy(r, s, la);
        memcpy(r + la, b, lb);
        r[la + lb] = 0;
        *p = r; *rl = la + lb; *rc = cap;
        return;
    }
    long long need = *rl + lb + 1;
    if (need > *rc) {
        long long cap = 2 * need;
        long long off = (b >= s && b < s + *rc) ? b - s : -1;
        s = tb_resize(s, *rl + 1, cap);
        if (off >= 0) b = s + off;
        *p = s; *rc = cap;
    }
    memmove(s + *rl, b, lb);
    *rl += lb;
    s[*rl] = 0;
}
TB_API const char *tb_cut(const char *s, long long from, long long to, int line) {
    tb_u8slot *c = tb_u8info(s, -1);
    if (from < 0 || to >= c->nl || from > to + 1) tb_crash(line, "cut: номера за пределами текста");
    long long a = tb_u8off(c, from), b = tb_u8off(c, to + 1);
    char *r = tb_tmem(b - a + 1);
    memcpy(r, s + a, b - a);
    r[b - a] = 0;
    return r;
}
// байты текста (для дисков, сети, форматов файлов): byte_len, byte_at, byte_char
TB_API long long tb_byte_len(const char *s) { return tb_tlen(s); }
TB_API long long tb_byte_at(const char *s, long long i, int line) {
    if (i < 0 || i >= tb_tlen(s)) tb_crash(line, "byte_at: номер за пределами текста");
    return (unsigned char)s[i];
}
TB_API const char *tb_byte_char(long long b, int line) {
    if (b < 1 || b > 255) tb_crash(line, "byte_char: байт должен быть от 1 до 255 (байт 0 кончает текст)");
    return tb_chr(b);
}
TB_API long long tb_code(const char *s, int line) {
    if (s[0] == 0) tb_crash(line, "code: текст пустой");
    const unsigned char *p = (const unsigned char *)s;
    long long k = tb_u8n(p);
    if (k == 1) return p[0];
    if (k == 2) return ((p[0] & 0x1F) << 6) | (p[1] & 0x3F);
    if (k == 3) return ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
    return ((p[0] & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) | (p[3] & 0x3F);
}
// char(1087) → "п": буква по её номеру в Юникоде
TB_API const char *tb_uchr(long long x, int line) {
    if (x < 1 || x > 0x10FFFF || (x >= 0xD800 && x <= 0xDFFF)) tb_crash(line, "char: такого номера буквы нет (от 1 до 1114111)");
    if (x < 0x80) return tb_chr(x);
    char b[4];
    if (x < 0x800) { b[0] = (char)(0xC0 | (x >> 6)); b[1] = (char)(0x80 | (x & 0x3F)); return tb_u8text(b, 2); }
    if (x < 0x10000) { b[0] = (char)(0xE0 | (x >> 12)); b[1] = (char)(0x80 | ((x >> 6) & 0x3F)); b[2] = (char)(0x80 | (x & 0x3F)); return tb_u8text(b, 3); }
    b[0] = (char)(0xF0 | (x >> 18)); b[1] = (char)(0x80 | ((x >> 12) & 0x3F)); b[2] = (char)(0x80 | ((x >> 6) & 0x3F)); b[3] = (char)(0x80 | (x & 0x3F));
    return tb_u8text(b, 4);
}
// переполнение int — остановка с номером строки (внутри danger числа заворачиваются, как в железе)
TB_COLD TB_API void tb_ovf(int line) { tb_crash(line, "число не помещается в int: больше 9223372036854775807 или меньше -9223372036854775808"); }
TB_INL long long tb_addo(long long a, long long b, int line) { long long r; if (__builtin_expect(__builtin_add_overflow(a, b, &r), 0)) tb_ovf(line); return r; }
TB_INL long long tb_subo(long long a, long long b, int line) { long long r; if (__builtin_expect(__builtin_sub_overflow(a, b, &r), 0)) tb_ovf(line); return r; }
TB_INL long long tb_mulo(long long a, long long b, int line) { long long r; if (__builtin_expect(__builtin_mul_overflow(a, b, &r), 0)) tb_ovf(line); return r; }
TB_INL long long tb_nego(long long a, int line) { if (__builtin_expect(a == (-9223372036854775807LL - 1), 0)) tb_ovf(line); return -a; }
TB_API long long tb_div(long long a, long long b, int line) { if (b == 0) tb_crash(line, "деление на ноль"); if (b == -1) return tb_nego(a, line); return a / b; }
TB_API long long tb_mod(long long a, long long b, int line) { if (b == 0) tb_crash(line, "остаток от деления на ноль"); if (b == -1) return 0; return a % b; }
TB_API long long tb_round(double x) { return (long long)(x < 0 ? x - 0.5 : x + 0.5); }
TB_API void tb_ps(const char *s) { fputs(s, stdout); }



// ---------- ошибки fail / try / or / else err ----------
// Функция, которая сломалась, кладёт текст ошибки в tb_err и сразу выходит.
// Тот, кто её вызвал, смотрит в tb_err.
TB_API _Thread_local const char *tb_err = 0;   // у каждого ядра своя

TB_COLD TB_API void tb_die(const char *msg) {
    fflush(stdout);
    fprintf(stderr, tb_tr("ошибка: %s\n"), tb_tr(msg));
    exit(1);
}

// ---------- текст ----------
// большие и маленькие буквы: латиница и русские (русская буква в UTF-8 — 2 байта, длина та же)
TB_API const char *tb_upper(const char *s) {
    size_t n = strlen(s); unsigned char *r = (unsigned char *)tb_tmem(n + 1);
    memcpy(r, s, n + 1);
    for (size_t i = 0; i < n; i++) {
        unsigned char a = r[i], b = r[i + 1];
        if (a >= 'a' && a <= 'z') r[i] = a - 32;
        else if (a == 0xD0 && b >= 0xB0 && b <= 0xBF) { r[i + 1] = b - 0x20; i++; }              // а..п → А..П
        else if (a == 0xD1 && b >= 0x80 && b <= 0x8F) { r[i] = 0xD0; r[i + 1] = b + 0x20; i++; } // р..я → Р..Я
        else if (a == 0xD1 && b == 0x91) { r[i] = 0xD0; r[i + 1] = 0x81; i++; }                  // ё → Ё
        else if (a >= 0xC0 && b) i++;
    }
    return (const char *)r;
}
TB_API const char *tb_lower(const char *s) {
    size_t n = strlen(s); unsigned char *r = (unsigned char *)tb_tmem(n + 1);
    memcpy(r, s, n + 1);
    for (size_t i = 0; i < n; i++) {
        unsigned char a = r[i], b = r[i + 1];
        if (a >= 'A' && a <= 'Z') r[i] = a + 32;
        else if (a == 0xD0 && b >= 0x90 && b <= 0x9F) { r[i + 1] = b + 0x20; i++; }              // А..П → а..п
        else if (a == 0xD0 && b >= 0xA0 && b <= 0xAF) { r[i] = 0xD1; r[i + 1] = b - 0x20; i++; } // Р..Я → р..я
        else if (a == 0xD0 && b == 0x81) { r[i] = 0xD1; r[i + 1] = 0x91; i++; }                  // Ё → ё
        else if (a >= 0xC0 && b) i++;
    }
    return (const char *)r;
}
TB_API int tb_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
TB_API const char *tb_trim(const char *s) {
    size_t a = 0, b = strlen(s);
    while (a < b && tb_space(s[a])) a++;
    while (b > a && tb_space(s[b - 1])) b--;
    char *r = tb_tmem(b - a + 1); memcpy(r, s + a, b - a); r[b - a] = 0;
    return r;
}
TB_API long long tb_find(const char *s, const char *part) {
    const char *p = strstr(s, part);
    return p ? tb_u8count(s, (long long)(p - s)) : -1;   // номер буквы, а не байта
}
TB_API int tb_starts(const char *s, const char *p) { return strncmp(s, p, strlen(p)) == 0; }
TB_API int tb_ends(const char *s, const char *p) {
    size_t a = strlen(s), b = strlen(p);
    return b <= a && strcmp(s + a - b, p) == 0;
}
TB_API const char *tb_replace(const char *s, const char *from, const char *to, int line) {
    size_t lf = strlen(from), lt = strlen(to), count = 0;
    if (lf == 0) tb_crash(line, "replace: что заменять — пустой текст");
    for (const char *p = strstr(s, from); p; p = strstr(p + lf, from)) count++;
    char *r = tb_tmem(strlen(s) + count * lt + 1), *w = r;
    const char *p = s, *q;
    while ((q = strstr(p, from)) != 0) {
        memcpy(w, p, q - p); w += q - p;
        memcpy(w, to, lt); w += lt;
        p = q + lf;
    }
    strcpy(w, p);
    return r;
}
TB_API tb_list *tb_split(const char *s, const char *sep, int line) {
    size_t ls = strlen(sep);
    if (ls == 0) tb_crash(line, "split: разделитель — пустой текст");
    tb_list *l = tb_list_new(sizeof(const char *));
    const char *p = s, *q;
    while (1) {
        q = strstr(p, sep);
        size_t n = q ? (size_t)(q - p) : strlen(p);
        char *part = tb_tmem(n + 1); memcpy(part, p, n); part[n] = 0;
        *(const char **)tb_grow(l) = part;
        if (!q) break;
        p = q + ls;
    }
    return l;
}
TB_API const char *tb_join(tb_list *l, const char *sep) {
    size_t n = 0, ls = strlen(sep);
    for (long long i = 0; i < l->len; i++) n += strlen(((const char **)l->data)[i]) + ls;
    char *r = tb_tmem(n + 1), *w = r;
    for (long long i = 0; i < l->len; i++) {
        const char *part = ((const char **)l->data)[i];
        if (i > 0) { memcpy(w, sep, ls); w += ls; }
        memcpy(w, part, strlen(part)); w += strlen(part);
    }
    *w = 0;
    return r;
}
TB_API long long tb_to_int(const char *s) {
    long long v = 0; int i = 0, minus = 0;
    if (s[0] == '-') { minus = 1; i = 1; }
    if (s[i] == 0) { tb_err = tb_cat("это не число: ", s); return 0; }
    for (; s[i]; i++) {
        if (s[i] < '0' || s[i] > '9') { tb_err = tb_cat("это не число: ", s); return 0; }
        v = v * 10 + (s[i] - '0');
    }
    return minus ? -v : v;
}
TB_API double tb_to_dec(const char *s) {
    char *end = 0;
    double v = strtod(s, &end);
    if (s[0] == 0 || *end != 0) { tb_err = tb_cat("это не дробное число: ", s); return 0; }
    return v;
}

// ---------- файлы, ввод, слова запуска ----------
TB_API const char *tb_read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f == 0) { tb_err = tb_cat("не могу открыть файл: ", path); return ""; }
    size_t cap = 4096, n = 0, got;
    char *buf = tb_tmem(cap);
    while ((got = fread(buf + n, 1, cap - n - 1, f)) > 0) {
        n += got;
        if (n + 1 == cap) { buf = tb_resize(buf, cap, cap * 2); cap *= 2; }
    }
    fclose(f);
    buf[n] = 0;
    return buf;
}
TB_API void tb_write_file(const char *path, const char *s) {
    FILE *f = fopen(path, "wb");
    if (f == 0) { tb_err = tb_cat("не могу записать файл: ", path); return; }
    fputs(s, f);
    fclose(f);
}
TB_API const char *tb_input(void) {
    fflush(stdout);
    size_t cap = 256, n = 0;
    char *buf = tb_tmem(cap);
    int c;
    while ((c = getchar()) != EOF && c != '\n') {
        if (n + 1 == cap) { buf = tb_resize(buf, cap, cap * 2); cap *= 2; }
        buf[n++] = (char)c;
    }
    if (c == EOF && n == 0) { tb_err = "ввод кончился"; return ""; }
    if (n > 0 && buf[n - 1] == '\r') n--;
    buf[n] = 0;
    return buf;
}
TB_API tb_list *tb_args;
TB_API long long tb_run(const char *command) {
    fflush(stdout);
#ifdef _WIN32
    // на Windows команду выполняет cmd.exe, а system сразу отдаёт код выхода
    fflush(stderr);
    return tb_win_system(command);
#else
    int code = system(command);
    if (code == -1) return -1;
    return code == 0 ? 0 : (code > 255 ? code / 256 : code);
#endif
}
TB_API void tb_exit(long long code) { fflush(stdout); exit((int)code); }
TB_API int tb_file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f == 0) return 0;
    fclose(f);
    return 1;
}
// ---------- папки (в ядре без ОС их нет) ----------
#ifndef TB_BARE
TB_API int tb_name_cmp(const void *a, const void *b) {
    const char *x = *(const char * const *)a, *y = *(const char * const *)b;
    size_t lx = strlen(x), ly = strlen(y);
    int dx = lx > 0 && x[lx - 1] == '/', dy = ly > 0 && y[ly - 1] == '/';
    if (dx != dy) return dy - dx;          // папки первыми
    return strcasecmp(x, y);
}
TB_API int tb_is_folder(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}
TB_API tb_list *tb_list_dir(const char *path) {
    tb_list *l = tb_list_new(sizeof(const char *));
    DIR *d = opendir(path);
    if (d == 0) { tb_err = tb_cat("не могу открыть папку: ", path); return l; }
    struct dirent *e;
    size_t lp = strlen(path);
    while ((e = readdir(d)) != 0) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        size_t n = strlen(e->d_name);
        char *full = tb_tmem(lp + n + 2);
        memcpy(full, path, lp); full[lp] = '/'; memcpy(full + lp + 1, e->d_name, n + 1);
        int dir = tb_is_folder(full);
        char *name = tb_tmem(n + 2);
        memcpy(name, e->d_name, n);
        if (dir) name[n++] = '/';
        name[n] = 0;
        *(const char **)tb_grow(l) = name;
    }
    closedir(d);
    if (l->len > 1) qsort(l->data, l->len, sizeof(const char *), tb_name_cmp);
    return l;
}
TB_API void tb_make_folder(const char *path) {
    if (mkdir(path, 0755) != 0) tb_err = tb_cat(errno == EEXIST ? "уже есть: " : "не могу создать папку: ", path);
}
TB_API void tb_move(const char *from, const char *to) {
    if (rename(from, to) != 0) tb_err = tb_cat(errno == EXDEV ? "нельзя переместить на другой диск: " : "не могу переместить: ", from);
}
TB_API void tb_remove(const char *path) {
    int r = tb_is_folder(path) ? rmdir(path) : unlink(path);
    if (r != 0) tb_err = tb_cat(errno == ENOTEMPTY || errno == EEXIST ? "папка не пустая: " : "не могу удалить: ", path);
}
TB_API const char *tb_env(const char *name) {
    const char *v = getenv(name);
    return v ? v : "";
}
TB_API long long tb_file_size(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return -1;
    return (long long)st.st_size;
}

// ---------- время и дата ----------
TB_API long long tb_unix_time(void) { return (long long)time(0); }
TB_API const char *tb_date_now(void) {
    time_t t = time(0);
    struct tm tmv;
    localtime_r(&t, &tmv);
    char *s = tb_tmem(32);
    strftime(s, 32, "%Y-%m-%d %H:%M:%S", &tmv);
    return s;
}

// ---------- http_get: страница из интернета через curl (есть на Mac и почти на любом Linux) ----------
TB_API const char *tb_http_get(const char *url) {
    if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0) {
        tb_err = tb_cat("адрес должен начинаться с http:// или https://: ", url);
        return "";
    }
    // адрес — в одинарных кавычках для shell: ' внутри адреса пишется как '\''
    size_t n = strlen(url);
    char *cmd = malloc(n * 4 + 80);
    if (!cmd) { tb_err = "не хватило памяти"; return ""; }
#ifdef _WIN32
    // curl.exe есть в Windows 10 и новее; адрес — в двойных кавычках для cmd.exe,
    // (внутри кавычек & | < > ^ для cmd — простые знаки), а " внутри адреса — как %22
    size_t k = (size_t)sprintf(cmd, "curl.exe -fsSL --max-time 30 \"");
    for (size_t i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)url[i];
        if (ch == '"' || ch < 32) { sprintf(cmd + k, "%%%02X", ch); k += 3; }
        else cmd[k++] = url[i];
    }
    strcpy(cmd + k, "\" 2>NUL");
    FILE *p = popen(cmd, "rb");
#else
    size_t k = (size_t)sprintf(cmd, "curl -fsSL --max-time 30 '");
    for (size_t i = 0; i < n; i++) {
        if (url[i] == '\'') { memcpy(cmd + k, "'\\''", 4); k += 4; }
        else cmd[k++] = url[i];
    }
    strcpy(cmd + k, "' 2>/dev/null");
    FILE *p = popen(cmd, "r");
#endif
    free(cmd);
    if (p == 0) { tb_err = "не могу запустить curl"; return ""; }
    size_t cap = 4096, len = 0, got;
    char *buf = tb_tmem(cap);
    while ((got = fread(buf + len, 1, cap - len - 1, p)) > 0) {
        len += got;
        if (len + 1 == cap) { buf = tb_resize(buf, cap, cap * 2); cap *= 2; }
    }
    buf[len] = 0;
    if (pclose(p) != 0) { tb_err = tb_cat("не получилось скачать (нет сети, нет curl или сервер ответил ошибкой): ", url); return ""; }
    return buf;
}

// ---------- JSON: json_get(текст, "users.0.name") и json_text(текст) ----------
TB_API const char *tb_js_ws(const char *p) { while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++; return p; }
// пропустить одно значение; адрес после него или 0, если JSON сломан
TB_API const char *tb_js_skip(const char *p) {
    p = tb_js_ws(p);
    if (*p == '"') {
        p++;
        while (*p && *p != '"') { if (*p == '\\' && p[1]) p++; p++; }
        return *p ? p + 1 : 0;
    }
    if (*p == '{' || *p == '[') {
        int d = 0;
        while (*p) {
            if (*p == '"') { p = tb_js_skip(p); if (!p) return 0; continue; }
            if (*p == '{' || *p == '[') d++;
            else if (*p == '}' || *p == ']') { d--; if (d == 0) return p + 1; }
            p++;
        }
        return 0;
    }
    const char *s = p;
    while (*p && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\n' && *p != '\r' && *p != '\t') p++;
    return p == s ? 0 : p;
}
TB_API int tb_js_hex(const char *p) {
    int v = 0;
    for (int i = 0; i < 4; i++) {
        char ch = p[i]; v <<= 4;
        if (ch >= '0' && ch <= '9') v |= ch - '0';
        else if (ch >= 'a' && ch <= 'f') v |= ch - 'a' + 10;
        else if (ch >= 'A' && ch <= 'F') v |= ch - 'A' + 10;
        else return -1;
    }
    return v;
}
// строка JSON (p смотрит на ") → обычный текст
TB_API const char *tb_js_str(const char *p) {
    const char *e = tb_js_skip(p);
    if (!e) return 0;
    char *out = tb_tmem(e - p + 1), *o = out;
    p++;
    while (*p != '"') {
        if (*p != '\\') { *o++ = *p++; continue; }
        p++;
        char ch = *p++;
        if (ch == 'n') *o++ = '\n'; else if (ch == 't') *o++ = '\t'; else if (ch == 'r') *o++ = '\r';
        else if (ch == 'b') *o++ = '\b'; else if (ch == 'f') *o++ = '\f';
        else if (ch == 'u') {
            int cp = tb_js_hex(p);
            if (cp < 0) return 0;
            p += 4;
            if (cp >= 0xD800 && cp < 0xDC00 && p[0] == '\\' && p[1] == 'u') {
                int lo = tb_js_hex(p + 2);
                if (lo >= 0xDC00 && lo < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); p += 6; }
            }
            if (cp < 0x80) *o++ = (char)cp;
            else if (cp < 0x800) { *o++ = (char)(0xC0 | (cp >> 6)); *o++ = (char)(0x80 | (cp & 63)); }
            else if (cp < 0x10000) { *o++ = (char)(0xE0 | (cp >> 12)); *o++ = (char)(0x80 | ((cp >> 6) & 63)); *o++ = (char)(0x80 | (cp & 63)); }
            else { *o++ = (char)(0xF0 | (cp >> 18)); *o++ = (char)(0x80 | ((cp >> 12) & 63)); *o++ = (char)(0x80 | ((cp >> 6) & 63)); *o++ = (char)(0x80 | (cp & 63)); }
        }
        else *o++ = ch;
    }
    *o = 0;
    return out;
}
TB_API const char *tb_json_get(const char *js, const char *path) {
    const char *p = tb_js_ws(js), *seg = path;
    while (*seg) {
        char key[256];
        size_t k = 0;
        while (seg[k] && seg[k] != '.' && k < 255) { key[k] = seg[k]; k++; }
        key[k] = 0;
        seg += k;
        if (*seg == '.') seg++;
        p = tb_js_ws(p);
        if (*p == '{') {
            p++;
            int found = 0;
            for (;;) {
                p = tb_js_ws(p);
                if (*p == '}') break;
                if (*p != '"') goto bad;
                const char *name = tb_js_str(p);
                p = tb_js_skip(p);
                if (!name || !p) goto bad;
                p = tb_js_ws(p);
                if (*p != ':') goto bad;
                p = tb_js_ws(p + 1);
                if (strcmp(name, key) == 0) { found = 1; break; }
                p = tb_js_skip(p);
                if (!p) goto bad;
                p = tb_js_ws(p);
                if (*p == ',') { p++; continue; }
                if (*p == '}') break;
                goto bad;
            }
            if (!found) { tb_err = tb_cat("в JSON нет ключа: ", key); return ""; }
        } else if (*p == '[') {
            char *end;
            long long want = strtoll(key, &end, 10);
            if (key[0] == 0 || *end != 0 || want < 0) { tb_err = tb_cat("у списка в JSON номер — число, а тут: ", key); return ""; }
            p++;
            for (long long i = 0;; i++) {
                p = tb_js_ws(p);
                if (*p == ']') { tb_err = tb_cat("в списке JSON нет номера ", key); return ""; }
                if (i == want) break;
                p = tb_js_skip(p);
                if (!p) goto bad;
                p = tb_js_ws(p);
                if (*p == ',') p++;
                else if (*p != ']') goto bad;
            }
        } else {
            tb_err = tb_cat("тут в JSON не объект и не список, а дальше в пути ещё: ", key);
            return "";
        }
    }
    p = tb_js_ws(p);
    if (*p == '"') { const char *s = tb_js_str(p); if (!s) goto bad; return s; }
    {
        const char *e = tb_js_skip(p);
        if (!e) goto bad;
        char *out = tb_tmem(e - p + 1);
        memcpy(out, p, e - p);
        out[e - p] = 0;
        return out;
    }
bad:
    tb_err = "JSON сломан: не могу разобрать";
    return "";
}
// текст → строка JSON в кавычках: "a\"b"
TB_API const char *tb_json_text(const char *s) {
    size_t n = strlen(s);
    char *out = tb_tmem(n * 6 + 3), *o = out;
    *o++ = '"';
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p == '"' || *p == '\\') { *o++ = '\\'; *o++ = (char)*p; }
        else if (*p == '\n') { *o++ = '\\'; *o++ = 'n'; }
        else if (*p == '\r') { *o++ = '\\'; *o++ = 'r'; }
        else if (*p == '\t') { *o++ = '\\'; *o++ = 't'; }
        else if (*p < 32) o += sprintf(o, "\\u%04x", *p);
        else *o++ = (char)*p;
    }
    *o++ = '"';
    *o = 0;
    return out;
}
// ---------- сеть: свой сервер и клиент (TCP) ----------
// net_listen(порт) → сервер, net_accept(сервер) → связь, net_connect(адрес, порт) → связь,
// net_send(связь, текст), net_receive(связь) → текст ("" — другая сторона закрыла), net_close(что угодно)
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
TB_API int tb_net_ready = 0;
TB_API void tb_net_start(void) { if (!tb_net_ready) { WSADATA w; WSAStartup(MAKEWORD(2, 2), &w); tb_net_ready = 1; } }
#define tb_sock_close closesocket
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <signal.h>
TB_API int tb_net_ready = 0;
// запись в закрытую связь не должна молча убивать программу (SIGPIPE): пусть будет ошибкой
TB_API void tb_net_start(void) { if (!tb_net_ready) { signal(SIGPIPE, SIG_IGN); tb_net_ready = 1; } }
#define tb_sock_close close
#endif
TB_API const char *tb_net_why(const char *what) {
#ifdef _WIN32
    char num[32]; sprintf(num, " (код %d)", WSAGetLastError());
    return tb_cat(what, num);
#else
    return tb_cat(tb_cat(what, ": "), strerror(errno));
#endif
}
TB_API long long tb_net_listen(long long port) {
    tb_net_start();
    if (port < 0 || port > 65535) { tb_err = "порт должен быть от 0 до 65535"; return -1; }
    long long s = (long long)socket(AF_INET6, SOCK_STREAM, 0);
    int v6 = 1;
    if (s < 0) { s = (long long)socket(AF_INET, SOCK_STREAM, 0); v6 = 0; }
    if (s < 0) { tb_err = tb_net_why("не могу открыть сеть"); return -1; }
    int one = 1, zero = 0;
    setsockopt((int)s, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof one);
    int r;
    if (v6) {
        setsockopt((int)s, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&zero, sizeof zero);  // и IPv4, и IPv6
        struct sockaddr_in6 a; memset(&a, 0, sizeof a);
        a.sin6_family = AF_INET6; a.sin6_port = htons((unsigned short)port); a.sin6_addr = in6addr_any;
        r = bind((int)s, (struct sockaddr *)&a, sizeof a);
    } else {
        struct sockaddr_in a; memset(&a, 0, sizeof a);
        a.sin_family = AF_INET; a.sin_port = htons((unsigned short)port); a.sin_addr.s_addr = htonl(INADDR_ANY);
        r = bind((int)s, (struct sockaddr *)&a, sizeof a);
    }
    if (r != 0) {
        char num[32]; sprintf(num, "%lld", port);
        tb_err = tb_net_why(tb_cat("порт занят или закрыт: ", num));
        tb_sock_close((int)s); return -1;
    }
    if (listen((int)s, 64) != 0) { tb_err = tb_net_why("не могу слушать порт"); tb_sock_close((int)s); return -1; }
    return s;
}
// номер порта сервера (полезно, если слушали порт 0 — тогда система выбрала свободный)
TB_API long long tb_net_port(long long s) {
    struct sockaddr_storage a; socklen_t n = sizeof a;
    if (getsockname((int)s, (struct sockaddr *)&a, &n) != 0) return -1;
    if (a.ss_family == AF_INET6) return ntohs(((struct sockaddr_in6 *)&a)->sin6_port);
    return ntohs(((struct sockaddr_in *)&a)->sin_port);
}
TB_API long long tb_net_accept(long long s) {
    fflush(stdout);
    long long c = (long long)accept((int)s, 0, 0);
    if (c < 0) { tb_err = tb_net_why("не дождался подключения"); return -1; }
    int one = 1;
    setsockopt((int)c, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof one);
    return c;
}
TB_API long long tb_net_connect(const char *host, long long port) {
    tb_net_start();
    if (port <= 0 || port > 65535) { tb_err = "порт должен быть от 1 до 65535"; return -1; }
    char ps[16]; sprintf(ps, "%lld", port);
    struct addrinfo hint, *res = 0, *p;
    memset(&hint, 0, sizeof hint);
    hint.ai_family = AF_UNSPEC; hint.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, ps, &hint, &res) != 0 || !res) { tb_err = tb_cat("не нашёл адрес: ", host); return -1; }
    long long s = -1;
    for (p = res; p; p = p->ai_next) {
        s = (long long)socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (s < 0) continue;
        if (connect((int)s, p->ai_addr, (int)p->ai_addrlen) == 0) break;
        tb_sock_close((int)s); s = -1;
    }
    freeaddrinfo(res);
    if (s < 0) { tb_err = tb_net_why(tb_cat(tb_cat(tb_cat("не подключился к ", host), ":"), ps)); return -1; }
    int one = 1;
    setsockopt((int)s, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof one);
    return s;
}
TB_API void tb_net_send(long long c, const char *t) {
    size_t n = strlen(t), done = 0;
    while (done < n) {
        long long k = (long long)send((int)c, t + done, (int)(n - done), 0);
        if (k <= 0) { tb_err = tb_net_why("не отправил: связь закрыта"); return; }
        done += (size_t)k;
    }
}
// всё, что пришло сейчас (до 64 КБ за раз); "" — другая сторона закрыла связь
TB_API const char *tb_net_receive(long long c) {
    fflush(stdout);
    char *buf = tb_tmem(65537);
    long long k = (long long)recv((int)c, buf, 65536, 0);
    if (k < 0) { tb_err = tb_net_why("связь оборвалась"); return ""; }
    buf[k] = 0;
    return buf;
}
TB_API void tb_net_close(long long c) { if (c >= 0) tb_sock_close((int)c); }
// ---------- быстрые сообщения (UDP) для сетевых игр ----------
// udp_open(порт) → гнездо (0 — любой свободный порт; узнать: net_port), не ждёт;
// udp_send(гнездо, адрес, порт, текст) — одно сообщение (до 60 000 байт), может потеряться;
// udp_receive(гнездо) → следующее пришедшее сообщение или "" (сейчас ничего нет, не ждёт);
// udp_from() / udp_from_port() — кто прислал последнее сообщение; net_ready(связь) — есть ли что читать.
TB_API long long tb_udp_open(long long port) {
    tb_net_start();
    if (port < 0 || port > 65535) { tb_err = "порт должен быть от 0 до 65535"; return -1; }
    long long s = (long long)socket(AF_INET6, SOCK_DGRAM, 0);
    int v6 = 1;
    if (s < 0) { s = (long long)socket(AF_INET, SOCK_DGRAM, 0); v6 = 0; }
    if (s < 0) { tb_err = tb_net_why("не могу открыть сеть"); return -1; }
    int zero = 0, r;
    if (v6) {
        setsockopt((int)s, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&zero, sizeof zero);
        struct sockaddr_in6 a; memset(&a, 0, sizeof a);
        a.sin6_family = AF_INET6; a.sin6_port = htons((unsigned short)port); a.sin6_addr = in6addr_any;
        r = bind((int)s, (struct sockaddr *)&a, sizeof a);
    } else {
        struct sockaddr_in a; memset(&a, 0, sizeof a);
        a.sin_family = AF_INET; a.sin_port = htons((unsigned short)port); a.sin_addr.s_addr = htonl(INADDR_ANY);
        r = bind((int)s, (struct sockaddr *)&a, sizeof a);
    }
    if (r != 0) {
        char num[32]; sprintf(num, "%lld", port);
        tb_err = tb_net_why(tb_cat("порт занят или закрыт: ", num));
        tb_sock_close((int)s); return -1;
    }
#ifdef _WIN32
    u_long nb = 1; ioctlsocket((SOCKET)s, FIONBIO, &nb);
    // без этого Windows после «порт закрыт» у другой стороны ломает приём
    DWORD no = 0, got = 0;
    WSAIoctl((SOCKET)s, _WSAIOW(IOC_VENDOR, 12), &no, sizeof no, 0, 0, &got, 0, 0);
#else
    fcntl((int)s, F_SETFL, fcntl((int)s, F_GETFL, 0) | O_NONBLOCK);
#endif
    int big = 1 << 20;
    setsockopt((int)s, SOL_SOCKET, SO_RCVBUF, (const char *)&big, sizeof big);
    return s;
}
// маленькая память адресов: getaddrinfo на каждое сообщение — слишком медленно для 60 раз в секунду
typedef struct { char host[128]; long long port; int fam; struct sockaddr_storage a; socklen_t n; } tb_udp_addr;
TB_API tb_udp_addr tb_udp_addrs[16];
TB_API int tb_udp_naddr = 0, tb_udp_next = 0;
static int tb_udp_find(const char *host, long long port, int fam, struct sockaddr_storage *out, socklen_t *on) {
    for (int i = 0; i < tb_udp_naddr; i++)
        if (tb_udp_addrs[i].port == port && tb_udp_addrs[i].fam == fam && strcmp(tb_udp_addrs[i].host, host) == 0) {
            *out = tb_udp_addrs[i].a; *on = tb_udp_addrs[i].n; return 1;
        }
    char ps[16]; sprintf(ps, "%lld", port);
    struct addrinfo hint, *res = 0, *p;
    memset(&hint, 0, sizeof hint);
    hint.ai_family = AF_UNSPEC; hint.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host, ps, &hint, &res) != 0 || !res) return 0;
    int ok = 0;
    for (int pass = 0; pass < 2 && !ok; pass++)
        for (p = res; p && !ok; p = p->ai_next) {
            if (fam == AF_INET && p->ai_family != AF_INET) continue;
            if (pass == 0 && fam == AF_INET6 && p->ai_family != AF_INET6) continue;   // сначала IPv6, потом IPv4
            memset(out, 0, sizeof *out);
            if (fam == AF_INET6 && p->ai_family == AF_INET) {
                // IPv4 через гнездо IPv6: адрес ::ffff:a.b.c.d
                struct sockaddr_in *v4 = (struct sockaddr_in *)p->ai_addr;
                struct sockaddr_in6 *v6 = (struct sockaddr_in6 *)out;
                v6->sin6_family = AF_INET6; v6->sin6_port = v4->sin_port;
                unsigned char *b = (unsigned char *)&v6->sin6_addr;
                b[10] = 0xff; b[11] = 0xff; memcpy(b + 12, &v4->sin_addr, 4);
                *on = sizeof(struct sockaddr_in6);
            } else {
                memcpy(out, p->ai_addr, p->ai_addrlen); *on = (socklen_t)p->ai_addrlen;
            }
            ok = 1;
        }
    freeaddrinfo(res);
    if (!ok || strlen(host) >= 128) return ok;
    tb_udp_addr *c = &tb_udp_addrs[tb_udp_naddr < 16 ? tb_udp_naddr++ : (tb_udp_next++ & 15)];
    strcpy(c->host, host); c->port = port; c->fam = fam; c->a = *out; c->n = *on;
    return 1;
}
TB_API void tb_udp_send(long long s, const char *host, long long port, const char *t) {
    if (port <= 0 || port > 65535) { tb_err = "порт должен быть от 1 до 65535"; return; }
    size_t n = strlen(t);
    if (n > 60000) { tb_err = "сообщение UDP больше 60 000 байт: раздели его или возьми net_send"; return; }
    struct sockaddr_storage me; socklen_t mn = sizeof me;
    if (getsockname((int)s, (struct sockaddr *)&me, &mn) != 0) { tb_err = tb_net_why("это не гнездо udp_open"); return; }
    struct sockaddr_storage a; socklen_t an = 0;
    if (!tb_udp_find(host, port, me.ss_family, &a, &an)) { tb_err = tb_cat("не нашёл адрес: ", host); return; }
    long long k = (long long)sendto((int)s, t, (int)n, 0, (struct sockaddr *)&a, (int)an);
    if (k < 0) {
#ifdef _WIN32
        if (WSAGetLastError() == WSAEWOULDBLOCK) return;   // очередь полна: сообщение потерялось, как и бывает в UDP
#else
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == ENOBUFS) return;
#endif
        tb_err = tb_net_why("не отправил");
    }
}
TB_API char tb_udp_from_host[64] = "";
TB_API long long tb_udp_from_p = 0;
TB_API const char *tb_udp_receive(long long s) {
    char *buf = tb_tmem(65537);
    for (;;) {
        struct sockaddr_storage a; socklen_t an = sizeof a;
        long long k = (long long)recvfrom((int)s, buf, 65536, 0, (struct sockaddr *)&a, &an);
        if (k < 0) {
#ifdef _WIN32
            int e = WSAGetLastError();
            if (e == WSAECONNRESET || e == WSAEMSGSIZE) continue;
            if (e == WSAEWOULDBLOCK) return "";
#else
            if (errno == EINTR || errno == ECONNREFUSED) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) return "";
#endif
            tb_err = tb_net_why("приём сломался");
            return "";
        }
        if (k == 0) continue;   // пустое сообщение — как будто его не было
        buf[k] = 0;
        if (a.ss_family == AF_INET6) {
            struct sockaddr_in6 *v6 = (struct sockaddr_in6 *)&a;
            unsigned char *b = (unsigned char *)&v6->sin6_addr;
            static const unsigned char pre[12] = {0,0,0,0,0,0,0,0,0,0,0xff,0xff};
            if (memcmp(b, pre, 12) == 0) sprintf(tb_udp_from_host, "%d.%d.%d.%d", b[12], b[13], b[14], b[15]);
            else inet_ntop(AF_INET6, &v6->sin6_addr, tb_udp_from_host, sizeof tb_udp_from_host);
            tb_udp_from_p = ntohs(v6->sin6_port);
        } else {
            struct sockaddr_in *v4 = (struct sockaddr_in *)&a;
            unsigned char *b = (unsigned char *)&v4->sin_addr;
            sprintf(tb_udp_from_host, "%d.%d.%d.%d", b[0], b[1], b[2], b[3]);
            tb_udp_from_p = ntohs(v4->sin_port);
        }
        return buf;
    }
}
TB_API const char *tb_udp_from(void) { char *o = tb_tmem(64); strcpy(o, tb_udp_from_host); return o; }
TB_API long long tb_udp_from_port(void) { return tb_udp_from_p; }
// есть ли что прочитать (или кто-то ждёт net_accept) — не ждёт
TB_API int tb_net_has(long long c) {
    fd_set r; FD_ZERO(&r); FD_SET((int)c, &r);
    struct timeval tv = {0, 0};
    return select((int)c + 1, &r, 0, 0, &tv) > 0;
}
// ---------- время и случайные числа ----------
TB_API long long tb_time_us(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}
TB_API long long tb_time_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
TB_API void tb_wait_ms(long long n) { fflush(stdout); if (n > 0) usleep((useconds_t)(n * 1000)); }
#endif
TB_API unsigned long long tb_rand_state = 0;
// цвет из красного, зелёного и синего (0..255) — одно число 0xRRGGBB
TB_API long long tb_rgb(long long r, long long g, long long b) {
    r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
    return (r << 16) | (g << 8) | b;
}
// цвет с непрозрачностью a: 255 — сплошной (как rgb), 0 — не виден. Рисование смешивает его с тем, что под ним
TB_API long long tb_rgba(long long r, long long g, long long b, long long a) {
    a = a < 0 ? 0 : a > 255 ? 255 : a;
    return ((255 - a) << 24) | tb_rgb(r, g, b);
}
// случайное целое от a до b (оба входят)
TB_API long long tb_random(long long a, long long b) {
    if (tb_rand_state == 0) {
#ifdef TB_BARE
        unsigned lo, hi; __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
        tb_rand_state = ((unsigned long long)hi << 32 | lo) ^ 0x9E3779B97F4A7C15ULL;
#else
        struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
        tb_rand_state = ((unsigned long long)ts.tv_nsec << 20) ^ (unsigned long long)ts.tv_sec ^ 0x9E3779B97F4A7C15ULL;
#endif
    }
    if (b < a) { long long t = a; a = b; b = t; }
    tb_rand_state ^= tb_rand_state << 13; tb_rand_state ^= tb_rand_state >> 7; tb_rand_state ^= tb_rand_state << 17;
    unsigned long long span = (unsigned long long)(b - a) + 1;
    return span == 0 ? (long long)tb_rand_state : a + (long long)(tb_rand_state % span);
}
#ifdef TB_BARE
TB_API const char *tb_env(const char *name) { (void)name; return ""; }   // переменных окружения в ядре нет
#endif

// ---------- числа ----------
TB_API long long tb_absi(long long x) { return x < 0 ? -x : x; }
TB_API long long tb_mini(long long a, long long b) { return a < b ? a : b; }
TB_API long long tb_maxi(long long a, long long b) { return a > b ? a : b; }
TB_API double tb_mind(double a, double b) { return a < b ? a : b; }
TB_API double tb_maxd(double a, double b) { return a > b ? a : b; }
TB_API double tb_sqrt(double x, int line) { if (x < 0) tb_crash(line, "sqrt: корень из отрицательного числа"); return sqrt(x); }
// углы в радианах
TB_API double tb_pi(void) { return 3.14159265358979323846; }
TB_API double tb_m_sin(double x, int line) { (void)line; return sin(x); }
TB_API double tb_m_cos(double x, int line) { (void)line; return cos(x); }
TB_API double tb_m_tan(double x, int line) { (void)line; return tan(x); }
TB_API double tb_m_asin(double x, int line) { if (x < -1 || x > 1) tb_crash(line, "asin: число должно быть от -1 до 1"); return asin(x); }
TB_API double tb_m_acos(double x, int line) { if (x < -1 || x > 1) tb_crash(line, "acos: число должно быть от -1 до 1"); return acos(x); }
TB_API double tb_m_atan(double x, int line) { (void)line; return atan(x); }
TB_API double tb_m_atan2(double y, double x, int line) { (void)line; return atan2(y, x); }
TB_API double tb_m_exp(double x, int line) { (void)line; return exp(x); }
TB_API double tb_m_log(double x, int line) { if (!(x > 0)) tb_crash(line, "log: логарифм только от числа больше 0"); return log(x); }
TB_API double tb_m_pow(double a, double b, int line) { (void)line; return pow(a, b); }
TB_API double tb_m_floor(double x, int line) { (void)line; return floor(x); }
TB_API double tb_m_ceil(double x, int line) { (void)line; return ceil(x); }

// ---------- sort ----------
TB_API int tb_cmp_int(const void *a, const void *b) { long long x = *(const long long *)a, y = *(const long long *)b; return (x > y) - (x < y); }
TB_API int tb_cmp_dec(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
TB_API int tb_cmp_text(const void *a, const void *b) { return strcmp(*(const char * const *)a, *(const char * const *)b); }
TB_API tb_list *tb_copy(tb_list *l) {
    if (l->size == 0) {
        tb_list *r = tb_mem(sizeof(tb_list));
        long long bytes = l->cap / 8;
        r->len = l->len; r->cap = l->cap; r->size = 0; r->data = tb_mem_np(bytes);
        memcpy(r->data, l->data, bytes);
        return r;
    }
    return tb_list_from(l->len, l->size, l->data);
}
TB_API void tb_sort_list(tb_list *l, int (*cmp)(const void *, const void *)) { qsort(l->data, l->len, l->size, cmp); }

// ---------- dict: ключи и значения лежат в двух списках по порядку добавления,
// а найти номер по ключу можно тремя способами (mode):
//   1 — «номер = адрес»: ключи int шли подряд base, base+1, base+2 ... — номер = ключ - base, без поиска;
//   2 — «адресное хранение»: ключи int лежат плотно — pos[ключ - base] = номер + 1, один взгляд;
//   0 — таблица slots с хешем (текст или разбросанные числа) ----------
typedef struct {
    tb_list *keys; tb_list *vals; long long *slots; long long nslots; int text;
    int mode; long long base; long long *pos; long long npos;
} tb_dict;
#ifdef TB_BARE
// список целиком: сам список, его память и (texts) тексты-элементы
TB_API void tb_export_list(tb_list *l, int texts) {
    if (!l) return;
    if (texts) for (long long i = 0; i < l->len; i++) tb_export(((char **)l->data)[i]);
    tb_export(l->data);
    tb_export(l);
}
TB_API void tb_export_dict(tb_dict *d, int ktext, int vtext) {
    if (!d) return;
    tb_export_list(d->keys, ktext);
    tb_export_list(d->vals, vtext);
    tb_export(d->slots);
    tb_export(d->pos);
    tb_export(d);
}
#endif

// ячейка таблицы: номер ключа + 1 (младшие 40 бит) и метка из старших битов хеша
#define TB_DAT ((1LL << 40) - 1)
#define TB_DTAG(h) ((long long)(((h) >> 40) << 40) & ~TB_DAT & 0x7FFFFFFFFFFFFFFFLL)
TB_API unsigned long long tb_hash(tb_dict *d, const void *k) {
    unsigned long long h = 1469598103934665603ULL;
    if (d->text) {
        for (const unsigned char *p = *(const unsigned char * const *)k; *p; p++) { h ^= *p; h *= 1099511628211ULL; }
    } else {
        h ^= (unsigned long long)*(const long long *)k;
        h *= 0x9E3779B97F4A7C15ULL;
        h ^= h >> 32;
    }
    return h;
}
TB_API int tb_keq(tb_dict *d, const void *a, const void *b) {
    if (d->text) return strcmp(*(const char * const *)a, *(const char * const *)b) == 0;
    return *(const long long *)a == *(const long long *)b;
}
TB_INL long long tb_dfind(tb_dict *d, const void *k) {
    if (d->mode == 1) {
        unsigned long long at = (unsigned long long)(*(const long long *)k - d->base);
        return at < (unsigned long long)d->keys->len ? (long long)at : -1;
    }
    if (d->mode == 2) {
        unsigned long long o = (unsigned long long)(*(const long long *)k - d->base);
        return o < (unsigned long long)d->npos ? d->pos[o] - 1 : -1;
    }
    unsigned long long h = tb_hash(d, k), mask = d->nslots - 1, i = h & mask;
    long long tag = TB_DTAG(h);
    while (d->slots[i] != 0) {
        long long sl = d->slots[i];
        // метка хеша совпала — только тогда сравниваем сами ключи (текст — дорого)
        if ((sl & ~TB_DAT) == tag) {
            long long at = (sl & TB_DAT) - 1;
            if (tb_keq(d, d->keys->data + at * d->keys->size, k)) return at;
        }
        i = (i + 1) & mask;
    }
    return -1;
}
// память для таблиц dict — там же, где лежат его ключи (временная или обычная)
TB_API void *tb_dalloc(tb_dict *d, void *old, long long bytes) {
    if (old && !(tb_nchunks > 0 && tb_in_temp(old))) tb_gc_free(old);
    void *p = tb_in_cur_temp(d->keys->data) ? tb_temp_alloc(bytes) : tb_gc_alloc_np(bytes);
    if (!p) tb_crash(0, "не хватило памяти");
    return p;
}
TB_API void tb_dreindex(tb_dict *d, long long nslots) {
    d->mode = 0;
    if (d->pos) {
        if (!(tb_nchunks > 0 && tb_in_temp(d->pos))) tb_gc_free(d->pos);
        d->pos = 0; d->npos = 0;
    }
    d->nslots = nslots;
    d->slots = tb_dalloc(d, d->slots, nslots * sizeof(long long));
    memset(d->slots, 0, nslots * sizeof(long long));
    unsigned long long mask = nslots - 1;
    for (long long at = 0; at < d->keys->len; at++) {
        unsigned long long h = tb_hash(d, d->keys->data + at * d->keys->size), i = h & mask;
        while (d->slots[i] != 0) i = (i + 1) & mask;
        d->slots[i] = (at + 1) | TB_DTAG(h);
    }
}
// перейти на таблицу с хешем (ключ ушёл далеко от остальных или его удалили)
TB_API void tb_dto_hash(tb_dict *d) {
    long long n = 8;
    while (n < d->keys->len * 2 + 2) n *= 2;
    tb_dreindex(d, n);
}
// mode 2: таблица pos на ключи base .. base+npos-1
TB_API void tb_dto_pos(tb_dict *d, long long npos) {
    long long *p = tb_dalloc(d, 0, npos * sizeof(long long));
    memset(p, 0, npos * sizeof(long long));
    const long long *ks = (const long long *)d->keys->data;
    for (long long at = 0; at < d->keys->len; at++) p[ks[at] - d->base] = at + 1;
    if (d->pos && !(tb_nchunks > 0 && tb_in_temp(d->pos))) tb_gc_free(d->pos);
    d->pos = p;
    d->npos = npos;
    d->mode = 2;
}
TB_API tb_dict *tb_dict_new(int text, long long vsize) {
    tb_dict *d = tb_mem(sizeof(tb_dict));
    d->text = text;
    d->keys = text ? tb_list_new(sizeof(const char *)) : tb_list_new_np(sizeof(long long));
    d->vals = tb_list_new(vsize);
    d->slots = 0; d->pos = 0; d->npos = 0; d->base = 0;
    if (text) tb_dreindex(d, 8);
    else { d->mode = 1; d->nslots = 0; }
    return d;
}
// .clear(): список снова пустой; свой кусок памяти отдаётся (если он не временный).
// Тексты и obj внутри не удаляются: на них могут смотреть другие переменные.
TB_API void tb_lclear(tb_list *l, int line) {
    if (l->cap < 0) tb_crash(line, ".clear() нельзя, пока по списку идёт each ... by N");
    int temp = tb_nchunks > 0 && tb_in_temp(l->data);
    if (!temp) tb_gc_free(l->data);
    long long cap = l->size == 0 ? 64 : 4;
    long long bytes = l->size == 0 ? 8 : l->size * 4;
    l->data = tb_in_cur_temp(l->data) ? tb_temp_alloc(bytes) : tb_gc_alloc(bytes);
    if (l->data == 0) tb_crash(line, "не хватило памяти");
    memset(l->data, 0, bytes);
    l->len = 0; l->cap = cap;
}
// --llvm: число ключей (из .ll не надо знать устройство tb_dict)
TB_INL long long tb_dlen(tb_dict *d) { return d->keys->len; }
TB_INL tb_list *tb_dkeys_copy(tb_dict *d) { return tb_copy(d->keys); }
TB_INL tb_list *tb_dvals_copy(tb_dict *d) { return tb_copy(d->vals); }
TB_API void tb_dclear(tb_dict *d, int line) {
    tb_lclear(d->keys, line);
    tb_lclear(d->vals, line);
    if (d->pos && !(tb_nchunks > 0 && tb_in_temp(d->pos))) tb_gc_free(d->pos);
    if (d->slots && !(tb_nchunks > 0 && tb_in_temp(d->slots))) tb_gc_free(d->slots);
    d->slots = 0; d->pos = 0; d->npos = 0; d->base = 0;
    if (d->text) tb_dreindex(d, 8);
    else { d->mode = 1; d->nslots = 0; }
}
// новый ключ int k: можно ли остаться без поиска (mode 1 или 2)
TB_API void tb_dplace_int(tb_dict *d, long long k) {
    long long n = d->keys->len;          // уже вместе с новым ключом
    if (d->mode == 1) {
        if (n == 1) { d->base = k; return; }
        if (k == d->base + n - 1) return;  // подряд — остаёмся в mode 1
    }
    if (d->mode == 1 || d->mode == 2) {
        // плотно ли: ключи не дальше 4 ячеек на один ключ
        long long o = k - d->base;
        if (o >= 0 && o < 4 * n + 64) {
            if (d->mode == 2 && o < d->npos) { d->pos[o] = n; return; }
            long long want = d->npos * 2 > o + 1 ? d->npos * 2 : o + 1 + n;
            if (want < 16) want = 16;
            tb_dto_pos(d, want);
            return;
        }
        tb_dto_hash(d);
        return;
    }
}
// место под значение ключа k; если ключа нет — добавить со значением *def
TB_API void *tb_dput(tb_dict *d, const void *k, const void *def) {
    long long at = tb_dfind(d, k);
    if (at >= 0) return d->vals->data + at * d->vals->size;
    memcpy(tb_grow(d->keys), k, d->keys->size);
    void *v = tb_grow(d->vals);
    if (def) memcpy(v, def, d->vals->size); else memset(v, 0, d->vals->size);
    if (d->mode != 0) {
        // без поиска; если ключ лёг далеко, tb_dplace_int сам перейдёт на хеш и впишет все ключи
        tb_dplace_int(d, *(const long long *)k);
        return v;
    }
    if (d->keys->len * 2 > d->nslots) tb_dreindex(d, d->nslots * 2);
    else {
        unsigned long long h = tb_hash(d, k), mask = d->nslots - 1, i = h & mask;
        while (d->slots[i] != 0) i = (i + 1) & mask;
        d->slots[i] = d->keys->len | TB_DTAG(h);
    }
    return v;
}
TB_API void *tb_dget(tb_dict *d, const void *k, int line) {
    long long at = tb_dfind(d, k);
    if (TB_RARE(at < 0)) {
        if (d->text) tb_crash(line, tb_cat("в dict нет ключа: ", *(const char * const *)k));
        tb_crash(line, tb_cat("в dict нет ключа: ", tb_itos(*(const long long *)k)));
    }
    return d->vals->data + at * d->vals->size;
}
// together: шаг 1 — просим память принести место ключа заранее
TB_INL unsigned long long tb_dpre1(tb_dict *d, const void *k) {
    if (d->mode == 1) {
        unsigned long long at = (unsigned long long)(*(const long long *)k - d->base);
        if (at < (unsigned long long)d->vals->len) __builtin_prefetch(d->vals->data + at * d->vals->size);
        return ~0ULL;
    }
    if (d->mode == 2) {
        unsigned long long o = (unsigned long long)(*(const long long *)k - d->base);
        if (o < (unsigned long long)d->npos) { __builtin_prefetch(&d->pos[o]); return o; }
        return ~0ULL;
    }
    unsigned long long i = tb_hash(d, k) & (d->nslots - 1);
    __builtin_prefetch(&d->slots[i]);
    return i;
}
// шаг 2 — место приехало: просим принести ключ и значение
TB_INL void tb_dpre2(tb_dict *d, unsigned long long i) {
    if (i == ~0ULL || d->mode == 1) return;
    long long s = d->mode == 2 ? d->pos[i] : (d->slots[i] & TB_DAT);
    if (s != 0) {
        if (d->mode == 0) __builtin_prefetch(d->keys->data + (s - 1) * d->keys->size);
        __builtin_prefetch(d->vals->data + (s - 1) * d->vals->size);
    }
}
// элемент списка заранее (prefetch за пределами списка ничего не ломает)
TB_INL void tb_lpre(tb_list *l, long long i) {
    __builtin_prefetch(l->data + i * l->size);
}
// ---------- холодные качества obj: своя память, отдельно от горячих ----------
TB_API void *tb_cold_mem(long long n) {
    if (tb_temp_depth > 0) return tb_mem(n);
    void *r = tb_gc_alloc(n);
    memset(r, 0, n);
    return r;
}
TB_API void *tb_cold_mem_np(long long n) {
    if (tb_temp_depth > 0) return tb_mem(n);
    void *r = tb_gc_alloc_np(n);
    memset(r, 0, n);
    return r;
}
// ---------- obj: память ----------
// Внутри temp и шага цикла — из временной памяти, иначе — из памяти с уборкой.
TB_API void *tb_obj_mem(long long n) {
    if (tb_temp_depth > 0) return tb_mem(n);
    return tb_gc_alloc(n);
}
TB_API void *tb_obj_mem_np(long long n) {
    if (tb_temp_depth > 0) return tb_mem(n);
    return tb_gc_alloc_np(n);
}
// ---------- background: работа в своём потоке ----------
#ifndef TB_BARE
typedef struct { pthread_t th; int done; void *res; } tb_task;
TB_API void tb_task_start(tb_task *t, void *(*run)(void *), void *arg) {
    t->done = 0;
    if (tb_thread_create(&t->th, run, arg) != 0) tb_crash(0, "не получилось запустить background");
}
// a = service f(): в программе с ОС служба — тот же background (запас памяти есть только в ядре)
TB_API void tb_service_start(tb_task *t, void *(*run)(void *), void *arg) { tb_task_start(t, run, arg); }
// a.wait: дождаться потока (один раз) и отдать адрес ответа
TB_API void *tb_wait(tb_task *t) {
    if (!t->done) { pthread_join(t->th, 0); t->done = 1; }
    return t->res;
}
// a.crashed: в обычной программе падение задачи роняет всю программу — сюда доходят только целые
TB_API _Bool tb_crashed(tb_task *t) { tb_wait(t); return 0; }
#endif
TB_API int tb_dhas(tb_dict *d, const void *k) { return tb_dfind(d, k) >= 0; }
TB_API void tb_dremove(tb_dict *d, const void *k) {
    long long at = tb_dfind(d, k);
    if (at < 0) return;
    if (d->mode != 0) tb_dto_hash(d);
    long long last = d->keys->len - 1;
    // на место удалённого ставим последний: порядок меняется только у него
    memcpy(d->keys->data + at * d->keys->size, d->keys->data + last * d->keys->size, d->keys->size);
    memcpy(d->vals->data + at * d->vals->size, d->vals->data + last * d->vals->size, d->vals->size);
    d->keys->len -= 1;
    d->vals->len -= 1;
    tb_dreindex(d, d->nslots);
}
TB_API tb_dict *tb_dict_from(int text, long long vsize, long long n, const void *keys, const void *vals) {
    tb_dict *d = tb_dict_new(text, vsize);
    long long ksize = d->keys->size;
    for (long long i = 0; i < n; i++) {
        memcpy(tb_dput(d, (const char *)keys + i * ksize, 0), (const char *)vals + i * vsize, vsize);
    }
    return d;
}

// ---------- on all cores: цикл на всех ядрах ----------
// Работа делится на куски; каждое ядро берёт следующий свободный кусок,
// пока они не кончатся (так ядра не простаивают, если куски разные по тяжести).
// shared: каждое ядро копит своё на «листке», потом один раз добавляет под замком.
TB_API pthread_mutex_t tb_par_lock = PTHREAD_MUTEX_INITIALIZER;
TB_API int tb_cores(void) {
    const char *want = getenv("TB_CORES");   // TB_CORES=1 — проверить на одном ядре
    long n = want != 0 ? atol(want) : sysconf(_SC_NPROCESSORS_ONLN);
    return n < 1 ? 1 : (n > 256 ? 256 : (int)n);
}
#ifdef TB_BARE
TB_API void tb_par_run(void *(*work)(void *), void *job, long long total) {
    int n = tb_cores();
    if (n > total) n = (int)total;
    if (n < 1) n = 1;
    pthread_t t[256];
    for (int i = 1; i < n; i++)
        if (pthread_create(&t[i], 0, work, job) != 0) tb_crash(0, "не получилось запустить ядро");
    work(job);
    for (int i = 1; i < n; i++) pthread_join(t[i], 0);
}
#else
// Готовые потоки: создаются один раз (при первом on all cores) и ждут работу.
// Раньше каждый цикл на ядрах создавал и закрывал потоки — для коротких циклов это было дольше самой работы.
TB_API pthread_mutex_t tb_pool_m = PTHREAD_MUTEX_INITIALIZER;
TB_API pthread_cond_t tb_pool_go = PTHREAD_COND_INITIALIZER, tb_pool_end = PTHREAD_COND_INITIALIZER;
TB_API int tb_pool_n = 0, tb_pool_want = 0, tb_pool_busy = 0;
TB_API volatile long long tb_pool_gen = 0;
TB_API volatile int tb_pool_left = 0;
TB_API void *(*tb_pool_work)(void *) = 0;
TB_API void *tb_pool_job = 0;
TB_API void *tb_pool_loop(void *arg) {
    int me = (int)(long long)arg;
    // поток пула не считается «работающим», пока ждёт: уборка памяти может идти
    __atomic_sub_fetch(&tb_gthreads, 1, __ATOMIC_RELEASE);
    long long seen = 0;
    for (;;) {
        // немного ждём без сна: циклы на ядрах часто идут один за другим
        for (int spin = 0; spin < 20000 && __atomic_load_n(&tb_pool_gen, __ATOMIC_ACQUIRE) == seen; spin++)
            __builtin_ia32_pause_or_yield();
        pthread_mutex_lock(&tb_pool_m);
        while (tb_pool_gen == seen) pthread_cond_wait(&tb_pool_go, &tb_pool_m);
        seen = tb_pool_gen;
        int mine = me < tb_pool_want;
        void *(*work)(void *) = tb_pool_work;
        void *job = tb_pool_job;
        pthread_mutex_unlock(&tb_pool_m);
        if (!mine) continue;
        work(job);
        __atomic_sub_fetch(&tb_gthreads, 1, __ATOMIC_RELEASE);
        if (__atomic_sub_fetch(&tb_pool_left, 1, __ATOMIC_ACQ_REL) == 0) {
            pthread_mutex_lock(&tb_pool_m);
            pthread_cond_signal(&tb_pool_end);
            pthread_mutex_unlock(&tb_pool_m);
        }
    }
    return 0;
}
TB_API void tb_par_run(void *(*work)(void *), void *job, long long total) {
    int n = tb_cores();
    if (n > total) n = (int)total;
    if (n < 1) n = 1;
    if (n == 1) { work(job); return; }
    // пул уже занят (цикл на ядрах из background или изнутри другого) — по-старому, своими потоками
    if (__atomic_exchange_n(&tb_pool_busy, 1, __ATOMIC_ACQ_REL)) {
        pthread_t t[256];
        for (int i = 1; i < n; i++)
            if (tb_thread_create(&t[i], work, job) != 0) tb_crash(0, "не получилось запустить ядро");
        work(job);
        for (int i = 1; i < n; i++) pthread_join(t[i], 0);
        return;
    }
    while (tb_pool_n < n - 1) {
        pthread_t th;
        if (tb_thread_create(&th, tb_pool_loop, (void *)(long long)tb_pool_n) != 0) tb_crash(0, "не получилось запустить ядро");
        pthread_detach(th);
        tb_pool_n++;
    }
    pthread_mutex_lock(&tb_pool_m);
    tb_pool_work = work; tb_pool_job = job; tb_pool_want = n - 1;
    __atomic_store_n(&tb_pool_left, n - 1, __ATOMIC_RELEASE);
    __atomic_add_fetch(&tb_gthreads, n - 1, __ATOMIC_ACQ_REL);
    __atomic_add_fetch(&tb_pool_gen, 1, __ATOMIC_RELEASE);
    pthread_cond_broadcast(&tb_pool_go);
    pthread_mutex_unlock(&tb_pool_m);
    work(job);
    if (__atomic_load_n(&tb_pool_left, __ATOMIC_ACQUIRE) != 0) {
        for (int spin = 0; spin < 20000 && __atomic_load_n(&tb_pool_left, __ATOMIC_ACQUIRE) != 0; spin++)
            __builtin_ia32_pause_or_yield();
        pthread_mutex_lock(&tb_pool_m);
        while (__atomic_load_n(&tb_pool_left, __ATOMIC_ACQUIRE) != 0) pthread_cond_wait(&tb_pool_end, &tb_pool_m);
        pthread_mutex_unlock(&tb_pool_m);
    }
    __atomic_store_n(&tb_pool_busy, 0, __ATOMIC_RELEASE);
}
#endif
TB_API long long tb_par_step(long long total) {
    long long s = total / ((long long)tb_cores() * 16);
    return s < 1 ? 1 : s;
}

// ---------- биты, адреса, порты, замки (danger и lock) ----------
TB_INL long long tb_band(long long a, long long b) { return a & b; }
TB_INL long long tb_bor(long long a, long long b) { return a | b; }
TB_INL long long tb_bxor(long long a, long long b) { return a ^ b; }
TB_INL long long tb_bnot(long long a) { return ~a; }
TB_INL long long tb_shl(long long a, long long n) { return (long long)((unsigned long long)a << (n & 63)); }
TB_INL long long tb_shr(long long a, long long n) { return (long long)((unsigned long long)a >> (n & 63)); }
// чтение и запись по адресу: volatile — компилятор C не выкинет и не переставит их
// shared x += n без замка. В ядре без ОС одно ядро процессора: хватает выключить прерывания
#ifdef TB_BARE
static inline void tb_atomic_addi(volatile long long *p, long long v) { uint64_t f = tb_irq_save(); *p += v; tb_irq_restore(f); }
static inline void tb_atomic_addd(volatile double *p, double v) { uint64_t f = tb_irq_save(); *p += v; tb_irq_restore(f); }
#else
static inline void tb_atomic_addi(volatile long long *p, long long v) { __atomic_fetch_add(p, v, __ATOMIC_SEQ_CST); }
// дробь: сравнить и заменить, пока никто не успел поменять
static inline void tb_atomic_addd(volatile double *p, double v) {
    volatile uint64_t *q = (volatile uint64_t *)p;
    uint64_t old = __atomic_load_n(q, __ATOMIC_SEQ_CST), nw;
    do {
        union { uint64_t u; double d; } a, b;
        a.u = old; b.d = a.d + v; nw = b.u;
    } while (!__atomic_compare_exchange_n(q, &old, nw, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST));
}
#endif

// ---------- память руками: new_mem, free_mem, grow_mem, copy_mem, fill_mem (только в danger) ----------
// Перед каждым блоком 16 байт: размер и метка «живой» / «освобождён» — так free_mem ловит чужой
// адрес и второе освобождение. TB_MEM_CHECK=1 (не в ядре): за блоком 16 байт-сторожей, освобождённые
// блоки не отдаются обратно (их чтение и запись ловятся), read/write/copy_mem/fill_mem проверяют
// адрес, а в конце программы печатается, что не освобождено
#define TB_MEM_LIVE 0x4D454D4C49564521ULL
#define TB_MEM_DEAD 0x4D454D4445414421ULL
#define TB_MEM_GUARD 16
typedef struct { uint64_t size, magic; } tb_memh;
typedef struct { uintptr_t a; uint64_t n; int live, line, fline; } tb_memb;
TB_API int tb_mem_check = -1;
TB_API tb_memb *tb_mem_all = 0;
TB_API long long tb_mem_n = 0, tb_mem_cap = 0;
TB_API volatile int tb_mem_spin = 0;
TB_API void tb_mem_report(void);
TB_INL int tb_memchk(void) {
    if (TB_RARE(tb_mem_check < 0)) {
#ifdef TB_BARE
        tb_mem_check = 0;
#else
        const char *e = getenv("TB_MEM_CHECK");
        tb_mem_check = e && e[0] == '1';
        if (tb_mem_check) atexit(tb_mem_report);
#endif
    }
    return tb_mem_check;
}
static void tb_mem_lock(void) { while (__sync_lock_test_and_set(&tb_mem_spin, 1)) { } }
static void tb_mem_unlock(void) { __sync_lock_release(&tb_mem_spin); }
TB_COLD static void tb_mem_die(int line, const char *what, int at) {
    char buf[200];
    if (at > 0) snprintf(buf, sizeof buf, "%s (блок из new_mem в строке %d)", what, at);
    else snprintf(buf, sizeof buf, "%s", what);
    tb_mem_check = 0;   // программа падает: отчёт о неосвобождённом не нужен
    tb_mem_unlock();
    tb_crash(line, buf);
}
TB_API void tb_mem_report(void) {
    long long n = 0, bytes = 0; int first = 0;
    for (long long i = 0; i < tb_mem_n; i++)
        if (tb_mem_all[i].live) { if (!n) first = tb_mem_all[i].line; n++; bytes += (long long)tb_mem_all[i].n; }
    if (n && tb_mem_check) fprintf(stderr, tb_tr("TB_MEM_CHECK: не освобождено блоков %lld (%lld байт), первый из new_mem в строке %d\n"), n, bytes, first);
}
// TB_MEM_CHECK: можно ли трогать байты [a, a + n)
static void tb_mem_touch(uintptr_t a, uint64_t n, int line) {
    if (n == 0) return;
    tb_mem_lock();
    for (long long i = 0; i < tb_mem_n; i++) {
        tb_memb *b = &tb_mem_all[i];
        uintptr_t lo = b->a - sizeof(tb_memh), hi = b->a + b->n + TB_MEM_GUARD;
        if (a + n <= lo || a >= hi) continue;
        if (!b->live) {
            char buf[400];
            snprintf(buf, sizeof buf, "эта память уже освобождена: free_mem в строке %d", b->fline);
            tb_mem_die(line, buf, b->line);
        }
        if (a < b->a || a + n > b->a + b->n) tb_mem_die(line, "чтение или запись за краем блока", b->line);
    }
    tb_mem_unlock();
}
static tb_memb *tb_mem_find(uintptr_t a) {
    for (long long i = tb_mem_n - 1; i >= 0; i--) if (tb_mem_all[i].a == a) return &tb_mem_all[i];
    return 0;
}
// чтение и запись по адресу: volatile — компилятор C не выкинет и не переставит их
#define TB_TOUCH(a, n) if (TB_RARE(tb_memchk())) tb_mem_touch((uintptr_t)(a), (n), line)
TB_INL long long tb_rd8(long long a, int line) { TB_TOUCH(a, 1); return *(volatile uint8_t *)(uintptr_t)a; }
TB_INL long long tb_rd16(long long a, int line) { TB_TOUCH(a, 2); return *(volatile uint16_t *)(uintptr_t)a; }
TB_INL long long tb_rd32(long long a, int line) { TB_TOUCH(a, 4); return *(volatile uint32_t *)(uintptr_t)a; }
TB_INL long long tb_rd64(long long a, int line) { TB_TOUCH(a, 8); return (long long)*(volatile uint64_t *)(uintptr_t)a; }
TB_INL void tb_wr8(long long a, long long v, int line) { TB_TOUCH(a, 1); *(volatile uint8_t *)(uintptr_t)a = (uint8_t)v; }
TB_INL void tb_wr16(long long a, long long v, int line) { TB_TOUCH(a, 2); *(volatile uint16_t *)(uintptr_t)a = (uint16_t)v; }
TB_INL void tb_wr32(long long a, long long v, int line) { TB_TOUCH(a, 4); *(volatile uint32_t *)(uintptr_t)a = (uint32_t)v; }
TB_INL void tb_wr64(long long a, long long v, int line) { TB_TOUCH(a, 8); *(volatile uint64_t *)(uintptr_t)a = (uint64_t)v; }
TB_INL long long tb_addr_of(tb_list *l) { return (long long)(uintptr_t)l->data; }
// new_mem(байт): новый блок, заполнен нулями; адрес — число. Может не получиться (нет памяти)
TB_API long long tb_new_mem(long long n, int line) {
    if (n <= 0) { tb_err = "new_mem: размер должен быть больше нуля"; return 0; }
    if ((unsigned long long)n > ((unsigned long long)1 << 46)) { tb_err = "new_mem: слишком большой блок"; return 0; }
    int chk = tb_memchk();
#ifdef TB_BARE
    tb_mem_soft(1);
#endif
    tb_memh *h = malloc(sizeof(tb_memh) + (size_t)n + (chk ? TB_MEM_GUARD : 0));
#ifdef TB_BARE
    tb_mem_soft(-1);
#endif
    if (!h) { tb_err = "new_mem: не хватило памяти"; return 0; }
    h->size = (uint64_t)n; h->magic = TB_MEM_LIVE;
    unsigned char *p = (unsigned char *)(h + 1);
    memset(p, 0, (size_t)n);
    if (chk) {
        memset(p + n, 0xFB, TB_MEM_GUARD);
        tb_mem_lock();
        if (tb_mem_n == tb_mem_cap) {
            long long nc = tb_mem_cap ? tb_mem_cap * 2 : 256;
            tb_memb *all = realloc(tb_mem_all, (size_t)nc * sizeof(tb_memb));
            if (!all) tb_mem_die(line, "не хватило памяти", 0);
            tb_mem_all = all; tb_mem_cap = nc;
        }
        tb_memb b = { (uintptr_t)p, (uint64_t)n, 1, line, 0 };
        tb_mem_all[tb_mem_n++] = b;
        tb_mem_unlock();
    }
    return (long long)(uintptr_t)p;
}
// проверить адрес для free_mem / grow_mem; вернуть заголовок блока
static tb_memh *tb_mem_own(long long a, int line, const char *who) {
    char buf[400];
    if (tb_memchk()) {
        tb_mem_lock();
        tb_memb *b = tb_mem_find((uintptr_t)a);
        if (!b) { snprintf(buf, sizeof buf, "%s: это не адрес из new_mem", who); tb_mem_die(line, buf, 0); }
        if (!b->live) {
            snprintf(buf, sizeof buf, "%s: блок уже освобождён в строке %d", who, b->fline);
            tb_mem_die(line, buf, b->line);
        }
        const unsigned char *g = (const unsigned char *)(uintptr_t)a + b->n;
        for (int i = 0; i < TB_MEM_GUARD; i++)
            if (g[i] != 0xFB) tb_mem_die(line, "кто-то писал за краем блока", b->line);
        tb_mem_unlock();
        return (tb_memh *)(uintptr_t)a - 1;
    }
    tb_memh *h = (tb_memh *)(uintptr_t)a - 1;
    if (h->magic == TB_MEM_DEAD) { snprintf(buf, sizeof buf, "%s: блок уже освобождён", who); tb_crash(line, buf); }
    if (h->magic != TB_MEM_LIVE) { snprintf(buf, sizeof buf, "%s: это не адрес из new_mem или блок уже освобождён (точнее покажет TB_MEM_CHECK=1)", who); tb_crash(line, buf); }
    return h;
}
// TB_MEM_CHECK: блок не отдаётся обратно, а помечается — чтобы поймать чтение после free_mem
static void tb_mem_bury(long long a, int line) {
    tb_mem_lock();
    tb_memb *b = tb_mem_find((uintptr_t)a);
    b->live = 0; b->fline = line;
    memset((void *)(uintptr_t)a, 0xDD, (size_t)b->n);
    ((tb_memh *)(uintptr_t)a - 1)->magic = TB_MEM_DEAD;
    tb_mem_unlock();
}
// free_mem(адрес): отдать блок; free_mem(0) ничего не делает
TB_API void tb_free_mem(long long a, int line) {
    if (a == 0) return;
    tb_memh *h = tb_mem_own(a, line, "free_mem");
    if (tb_memchk()) { tb_mem_bury(a, line); return; }
    h->magic = TB_MEM_DEAD;
    free(h);
}
// grow_mem(адрес, байт): блок нового размера (данные сохраняются, новое место — нули); адрес может стать другим
TB_API long long tb_grow_mem(long long a, long long n, int line) {
    if (a == 0) return tb_new_mem(n, line);
    if (n <= 0) { tb_err = "grow_mem: размер должен быть больше нуля"; return 0; }
    if ((unsigned long long)n > ((unsigned long long)1 << 46)) { tb_err = "grow_mem: слишком большой блок"; return 0; }
    tb_memh *h = tb_mem_own(a, line, "grow_mem");
    uint64_t old = h->size;
    if (tb_memchk()) {
        long long b = tb_new_mem(n, line);
        if (!b) return 0;
        memcpy((void *)(uintptr_t)b, (void *)(uintptr_t)a, (size_t)(old < (uint64_t)n ? old : (uint64_t)n));
        tb_mem_bury(a, line);
        return b;
    }
#ifdef TB_BARE
    tb_mem_soft(1);
#endif
    tb_memh *q = realloc(h, sizeof(tb_memh) + (size_t)n);
#ifdef TB_BARE
    tb_mem_soft(-1);
#endif
    if (!q) { tb_err = "grow_mem: не хватило памяти"; return 0; }
    if ((uint64_t)n > old) memset((unsigned char *)(q + 1) + old, 0, (size_t)((uint64_t)n - old));
    q->size = (uint64_t)n;
    return (long long)(uintptr_t)(q + 1);
}
// copy_mem(куда, откуда, байт): блоки могут перекрываться
TB_API void tb_copy_mem(long long dst, long long src, long long n, int line) {
    if (n < 0) tb_crash(line, "copy_mem: число байт меньше нуля");
    if (n == 0) return;
    if (tb_memchk()) { tb_mem_touch((uintptr_t)src, (uint64_t)n, line); tb_mem_touch((uintptr_t)dst, (uint64_t)n, line); }
    memmove((void *)(uintptr_t)dst, (const void *)(uintptr_t)src, (size_t)n);
}
// ---------- use c: функции из C ----------
// настоящее имя функции C (на Mac у имён в библиотеке спереди _)
#ifdef __APPLE__
#define TB_CSYM(s) __asm__("_" s)
#else
#define TB_CSYM(s) __asm__(s)
#endif
// текст из C: копия в память Tachbit (C может потом поменять или отдать свой); NULL → ""
TB_API const char *tb_ctext(const char *p) {
    if (!p) return "";
    size_t n = strlen(p);
    char *s = tb_tmem(n + 1);
    memcpy(s, p, n + 1);
    return s;
}

// ---------- zone: область памяти. Много кусков берутся быстро и освобождаются разом ----------
// Зона — цепочка больших кусков. zone_take отрезает от текущего куска (16 байт выравнивание, нули),
// кончился кусок — берёт новый. zone_clear отдаёт всё, кроме первого куска; zone_free — всё.
#define TB_ZONE_LIVE 0x5A4F4E454C495645ULL
typedef struct tb_zchunk { struct tb_zchunk *next; uint64_t size, used, pad; } tb_zchunk;   // 32 байта: данные с выравниванием 16
typedef struct { uint64_t magic, step; tb_zchunk *first, *cur; } tb_zone;
// данные куска: сразу за заголовком, с выравниванием 16 (malloc в ядре выравнивает меньше)
#define TB_ZDATA(k) ((unsigned char *)(((uintptr_t)((k) + 1) + 15) & ~(uintptr_t)15))
static tb_zchunk *tb_zone_chunk(uint64_t n) {
    tb_zchunk *k = malloc(sizeof(tb_zchunk) + (size_t)n + 16);
    if (!k) return 0;
    k->next = 0; k->size = n; k->used = 0;
    memset(TB_ZDATA(k), 0, (size_t)n);
    return k;
}
// zone_new(байт): первый кусок такого размера; дальше куски того же размера (или больше, если нужно)
TB_API long long tb_zone_new(long long n, int line) {
    (void)line;
    if (n <= 0) { tb_err = "zone_new: размер должен быть больше нуля"; return 0; }
    if ((unsigned long long)n > ((unsigned long long)1 << 46)) { tb_err = "zone_new: слишком большой размер"; return 0; }
    tb_zone *z = malloc(sizeof(tb_zone));
    if (!z) { tb_err = "zone_new: не хватило памяти"; return 0; }
    uint64_t step = ((uint64_t)n + 15) & ~(uint64_t)15;
    z->first = z->cur = tb_zone_chunk(step);
    if (!z->first) { free(z); tb_err = "zone_new: не хватило памяти"; return 0; }
    z->magic = TB_ZONE_LIVE; z->step = step;
    return (long long)(uintptr_t)z;
}
static tb_zone *tb_zone_own(long long a, int line, const char *who) {
    tb_zone *z = (tb_zone *)(uintptr_t)a;
    if (!z || z->magic != TB_ZONE_LIVE) {
        char buf[400];
        snprintf(buf, sizeof buf, "%s: это не зона из zone_new или она уже освобождена", who);
        tb_crash(line, buf);
    }
    return z;
}
// zone_take(зона, байт): адрес нового куска (нули)
TB_API long long tb_zone_take(long long a, long long n, int line) {
    tb_zone *z = tb_zone_own(a, line, "zone_take");
    if (n <= 0) tb_crash(line, "zone_take: размер должен быть больше нуля");
    uint64_t need = ((uint64_t)n + 15) & ~(uint64_t)15;
    tb_zchunk *k = z->cur;
    if (k->size - k->used < need) {
        if (k->next && k->next->size >= need) k = k->next;
        else {
            tb_zchunk *nk = tb_zone_chunk(need > z->step ? need : z->step);
            if (!nk) tb_crash(line, "zone_take: не хватило памяти");
            nk->next = k->next; k->next = nk; k = nk;
        }
        z->cur = k;
    }
    unsigned char *p = TB_ZDATA(k) + k->used;
    k->used += need;
    return (long long)(uintptr_t)p;
}
// zone_clear(зона): всё взятое больше не нужно; первый кусок остаётся для новых zone_take
TB_API void tb_zone_clear(long long a, int line) {
    tb_zone *z = tb_zone_own(a, line, "zone_clear");
    tb_zchunk *k = z->first->next;
    while (k) { tb_zchunk *nx = k->next; free(k); k = nx; }
    z->first->next = 0;
    memset(TB_ZDATA(z->first), 0, (size_t)z->first->used);
    z->first->used = 0;
    z->cur = z->first;
}
// zone_free(зона): отдать всё; zone_free(0) ничего не делает
TB_API void tb_zone_free(long long a, int line) {
    if (a == 0) return;
    tb_zone *z = tb_zone_own(a, line, "zone_free");
    tb_zchunk *k = z->first;
    while (k) { tb_zchunk *nx = k->next; free(k); k = nx; }
    z->magic = 0;
    free(z);
}
// zone_used(зона): сколько байт взято (с выравниванием)
TB_API long long tb_zone_used(long long a, int line) {
    tb_zone *z = tb_zone_own(a, line, "zone_used");
    long long s = 0;
    for (tb_zchunk *k = z->first; k; k = k->next) s += (long long)k->used;
    return s;
}

// ---------- syscall(номер, ...): прямой вызов ядра ОС (Linux, Mac). Ответ -1 → -номер ошибки ----------
#if !defined(TB_BARE) && !defined(_WIN32)
#include <sys/syscall.h>
#include <errno.h>
#ifdef __APPLE__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif
TB_API long long tb_syscall(long long n, long long a, long long b, long long c, long long d, long long e, long long f, int line) {
    (void)line;
    long r = syscall((long)n, (long)a, (long)b, (long)c, (long)d, (long)e, (long)f);
    if (r == -1) return -(long long)errno;
    return (long long)r;
}
#ifdef __APPLE__
#pragma clang diagnostic pop
#endif
#else
TB_API long long tb_syscall(long long n, long long a, long long b, long long c, long long d, long long e, long long f, int line) {
    (void)n; (void)a; (void)b; (void)c; (void)d; (void)e; (void)f;
    tb_crash(line, "syscall есть только на Linux и Mac");
    return 0;
}
#endif

// ---------- shape: поля с размером прямо в памяти (регистры, заголовки пакетов) ----------
// k = смещение × 2^20 + байт (1, 2, 4, 8; 0 — bytes: отдать адрес) + 16 со знаком + 32 big
//     + 64 × первый бит + 4096 × сколько бит (0 — поле целиком).
// Поле читается и пишется одним volatile-доступом своей ширины: регистр u32 — одной 32-битной операцией.
static inline uint64_t tb_shape_raw(uintptr_t p, int nb) {
    if (nb == 1) return *(volatile uint8_t *)p;
    if (nb == 2) return *(volatile uint16_t *)p;
    if (nb == 4) return *(volatile uint32_t *)p;
    return *(volatile uint64_t *)p;
}
static inline void tb_shape_put(uintptr_t p, int nb, uint64_t v) {
    if (nb == 1) *(volatile uint8_t *)p = (uint8_t)v;
    else if (nb == 2) *(volatile uint16_t *)p = (uint16_t)v;
    else if (nb == 4) *(volatile uint32_t *)p = (uint32_t)v;
    else *(volatile uint64_t *)p = v;
}
static inline uint64_t tb_shape_swap(uint64_t v, int nb) {
    if (nb == 2) return __builtin_bswap16((uint16_t)v);
    if (nb == 4) return __builtin_bswap32((uint32_t)v);
    if (nb == 8) return __builtin_bswap64(v);
    return v;
}
TB_INL long long tb_shape_at(long long a) { return a; }
TB_API long long tb_shape_get(long long a, long long k, int line) {
    uintptr_t p = (uintptr_t)(a + (k >> 20));
    int nb = (int)(k & 15), bo = (int)((k >> 6) & 63), bn = (int)((k >> 12) & 127);
    if (!nb) return (long long)p;
    TB_TOUCH(p, nb);
    uint64_t v = tb_shape_raw(p, nb);
    if (k & 32) v = tb_shape_swap(v, nb);
    if (bn) {
        v >>= bo;
        if (bn < 64) v &= ((uint64_t)1 << bn) - 1;
        return (long long)v;
    }
    if (k & 16) {
        if (nb < 8) { int sh = 64 - 8 * nb; return (long long)(v << sh) >> sh; }
        return (long long)v;
    }
    if (nb == 8 && (v >> 63)) tb_crash(line, "в поле u64 число больше, чем влезает в int");
    return (long long)v;
}
TB_API void tb_shape_set(long long a, long long k, long long x, int line) {
    uintptr_t p = (uintptr_t)(a + (k >> 20));
    int nb = (int)(k & 15), bo = (int)((k >> 6) & 63), bn = (int)((k >> 12) & 127);
    static const char *uns[9] = { 0, "число не влезает в поле u8: от 0 до 255", "число не влезает в поле u16: от 0 до 65 535", 0,
        "число не влезает в поле u32: от 0 до 4 294 967 295", 0, 0, 0, "в поле u64 не бывает чисел меньше нуля" };
    static const char *sig[9] = { 0, "число не влезает в поле i8: от -128 до 127", "число не влезает в поле i16: от -32 768 до 32 767", 0,
        "число не влезает в поле i32: от -2 147 483 648 до 2 147 483 647", 0, 0, 0, 0 };
    TB_TOUCH(p, nb);
    if (bn) {
        if (x < 0 || (bn < 63 && (x >> bn))) tb_crash(line, "число не влезает в поле bits: от 0 до 2 в степени N без единицы");
        uint64_t m = bn < 64 ? (((uint64_t)1 << bn) - 1) << bo : ~(uint64_t)0;
        uint64_t v = tb_shape_raw(p, nb);
        if (k & 32) v = tb_shape_swap(v, nb);
        v = (v & ~m) | (((uint64_t)x << bo) & m);
        if (k & 32) v = tb_shape_swap(v, nb);
        tb_shape_put(p, nb, v);
        return;
    }
    if (k & 16) {
        if (nb < 8) { long long hi = ((long long)1 << (8 * nb - 1)) - 1; if (x > hi || x < -hi - 1) tb_crash(line, sig[nb]); }
    } else if (x < 0 || (nb < 8 && (x >> (8 * nb)))) tb_crash(line, uns[nb]);
    uint64_t v = (uint64_t)x;
    if (k & 32) v = tb_shape_swap(v, nb);
    tb_shape_put(p, nb, v);
}
// fill_mem(адрес, байт-значение, сколько)
TB_API void tb_fill_mem(long long a, long long v, long long n, int line) {
    if (n < 0) tb_crash(line, "fill_mem: число байт меньше нуля");
    if (n == 0) return;
    if (tb_memchk()) tb_mem_touch((uintptr_t)a, (uint64_t)n, line);
    memset((void *)(uintptr_t)a, (int)(v & 255), (size_t)n);
}
#ifdef TB_BARE
TB_INL long long tb_pin8(long long p) { return tb_inb((unsigned short)p); }
TB_INL long long tb_pin16(long long p) { return tb_inw((unsigned short)p); }
TB_INL long long tb_pin32(long long p) { return tb_inl((unsigned short)p); }
TB_INL void tb_pout8(long long p, long long v) { tb_outb((unsigned short)p, (unsigned char)v); }
TB_INL void tb_pout16(long long p, long long v) { tb_outw((unsigned short)p, (unsigned short)v); }
TB_INL void tb_pout32(long long p, long long v) { tb_outl((unsigned short)p, (unsigned int)v); }
// замок в ядре: одна команда xchg + прерывания выключены, пока замок у нас
// (так прерывание не застрянет на замке, который держит прерванная задача)
// Клетка помнит, какие замки держит: упадёт — ядро их отпустит
TB_INL unsigned long tb_lock_take(int *l) {
    uint64_t f = tb_irq_save();
    while (__atomic_exchange_n(l, 1, __ATOMIC_ACQUIRE)) { tb_irq_restore(f); tb_yield(); f = tb_irq_save(); }
    tb_kslot *s = &tb_slots[tb_cur];
    if (!tb_in_irq && s->nlocks < 8) s->locks[s->nlocks++] = l;
    return f;
}
TB_INL void tb_lock_give(int *l, unsigned long f) {
    tb_kslot *s = &tb_slots[tb_cur];
    if (!tb_in_irq)
        for (int i = s->nlocks - 1; i >= 0; i--)
            if (s->locks[i] == l) { s->locks[i] = s->locks[--s->nlocks]; break; }
    __atomic_store_n(l, 0, __ATOMIC_RELEASE);
    tb_irq_restore((uint64_t)f);
}
#else
// замок в программе: атомарный обмен; занято — сначала коротко ждём, потом уступаем ядро
TB_INL unsigned long tb_lock_take(int *l) {
    while (__atomic_exchange_n(l, 1, __ATOMIC_ACQUIRE)) {
        for (int i = 0; __atomic_load_n(l, __ATOMIC_RELAXED); i++) {
            if (i >= 64) sched_yield();
#if defined(__x86_64__) || defined(__i386__)
            else __builtin_ia32_pause();
#endif
        }
    }
    return 0;
}
TB_INL void tb_lock_give(int *l, unsigned long f) { (void)f; __atomic_store_n(l, 0, __ATOMIC_RELEASE); }
#endif

// ---------- канал: очередь между потоками (channel int / text ...) ----------
// send кладёт в конец (очередь растёт, отправитель не ждёт), receive берёт из начала
// и ждёт, пока что-то придёт. close: больше не пишут; each по каналу кончается,
// когда он закрыт и пуст. Текст копируется: отправитель может удалить свою память.
typedef struct {
#ifdef TB_BARE
    int lk;
#else
    pthread_mutex_t m; pthread_cond_t cv;
#endif
    char *buf; long long cap, head, len, size; int text, closed;
} tb_chan;
TB_API tb_chan *tb_chan_new(long long size, int text) {
    tb_chan *ch = tb_gc_alloc(sizeof(tb_chan));
    if (!ch) tb_crash(0, "не хватило памяти");
    memset(ch, 0, sizeof(tb_chan));
#ifndef TB_BARE
    pthread_mutex_init(&ch->m, 0); pthread_cond_init(&ch->cv, 0);
#endif
    ch->size = size; ch->text = text; ch->cap = 16;
    ch->buf = tb_gc_alloc(ch->cap * size);
    if (!ch->buf) tb_crash(0, "не хватило памяти");
#ifdef TB_BARE
    tb_export(ch); tb_export(ch->buf);   // канал общий: он ничей и не уходит вместе с клеткой
#endif
    return ch;
}
#ifdef TB_BARE
#define TB_CH_LOCK(ch) unsigned long tb_chf = tb_lock_take(&(ch)->lk)
#define TB_CH_UNLOCK(ch) tb_lock_give(&(ch)->lk, tb_chf)
#else
#define TB_CH_LOCK(ch) pthread_mutex_lock(&(ch)->m)
#define TB_CH_UNLOCK(ch) pthread_mutex_unlock(&(ch)->m)
#endif
TB_API void tb_chan_send(tb_chan *ch, const void *v, int line) {
    char tmp[16];
    const void *src = v;
    if (ch->text) {
        const char *t = *(const char * const *)v;
        size_t n = strlen(t) + 1;
        char *copy = tb_gc_alloc(n);
        if (!copy) tb_crash(line, "не хватило памяти");
        memcpy(copy, t, n);
#ifdef TB_BARE
        tb_export(copy);   // текст в пути — ничей, пока его не возьмут
#endif
        memcpy(tmp, &copy, sizeof copy);
        src = tmp;
    }
    TB_CH_LOCK(ch);
    if (ch->closed) { TB_CH_UNLOCK(ch); tb_crash(line, "канал уже закрыт: в него больше не пишут"); }
    if (ch->len == ch->cap) {
        char *nb = tb_gc_alloc(ch->cap * 2 * ch->size);
        if (!nb) { TB_CH_UNLOCK(ch); tb_crash(line, "не хватило памяти"); }
        for (long long i = 0; i < ch->len; i++)
            memcpy(nb + i * ch->size, ch->buf + ((ch->head + i) % ch->cap) * ch->size, ch->size);
        tb_gc_free(ch->buf); ch->buf = nb; ch->head = 0; ch->cap *= 2;
#ifdef TB_BARE
        tb_export(nb);
#endif
    }
    memcpy(ch->buf + ((ch->head + ch->len) % ch->cap) * ch->size, src, ch->size);
    ch->len++;
#ifndef TB_BARE
    pthread_cond_signal(&ch->cv);
#endif
    TB_CH_UNLOCK(ch);
}
// взять следующее значение; 0 — канал закрыт и пуст
TB_API int tb_chan_take(tb_chan *ch, void *out) {
#ifdef TB_BARE
    unsigned long tb_chf;
    for (;;) {
        tb_chf = tb_lock_take(&ch->lk);
        if (ch->len > 0 || ch->closed) break;
        tb_lock_give(&ch->lk, tb_chf);
        tb_yield();
    }
#else
    TB_CH_LOCK(ch);
    while (ch->len == 0 && !ch->closed) pthread_cond_wait(&ch->cv, &ch->m);
#endif
    if (ch->len == 0) { TB_CH_UNLOCK(ch); return 0; }
    memcpy(out, ch->buf + ch->head * ch->size, ch->size);
    ch->head = (ch->head + 1) % ch->cap;
    ch->len--;
    TB_CH_UNLOCK(ch);
#ifdef TB_BARE
    if (ch->text) tb_adopt(*(char **)out);   // взятый текст теперь принадлежит этой клетке
#endif
    return 1;
}
TB_API void tb_chan_close(tb_chan *ch) {
    TB_CH_LOCK(ch);
    ch->closed = 1;
#ifndef TB_BARE
    pthread_cond_broadcast(&ch->cv);
#endif
    TB_CH_UNLOCK(ch);
}
// ch.ready(): в канале уже лежит значение — receive() не будет ждать
TB_API _Bool tb_chan_ready(tb_chan *ch) {
    TB_CH_LOCK(ch);
    int r = ch->len > 0;
    TB_CH_UNLOCK(ch);
    return r;
}
#define TB_CH_RECV(T, ch, line) ({ T tb_cv; if (!tb_chan_take((ch), &tb_cv)) tb_crash((line), "канал закрыт и пуст: receive() нечего взять"); tb_cv; })

// ---------- окно и рисование (только если программа рисует) ----------
#if defined(TB_GFX)
// сцена 3D ждёт (тени, прозрачные сетки): перед любым 2D рисованием и в конце кадра она рисуется
TB_API long long tb_nscene = 0;
TB_API void tb_scene_flush(void);
#define TB_SCENE() do { if (tb_nscene) tb_scene_flush(); } while (0)
TB_API int tb_hidden = 0;   // окно свёрнуто или спрятано: кадры реже (меньше тепла и батареи)
// карты теней на видеокарте: своя у каждого набора (TB_GSLOTS × N × N)
TB_API uint32_t *tb_gsm = 0;
TB_API const unsigned char tb_font[161][16] = {
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x18,0x18,0x18,0x18,0x00,0x18,0x18,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x64,0x64,0x64,0x64,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x12,0x16,0x7f,0x24,0x2c,0xfe,0x68,0x48,0x00,0x00},
{0x00,0x00,0x00,0x00,0x10,0x10,0x3c,0x78,0x70,0x3c,0x1e,0x16,0x7e,0x3c,0x10,0x10},
{0x00,0x00,0x00,0x00,0x00,0x70,0xd0,0xd0,0x72,0x18,0x4e,0x0b,0x0b,0x0e,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x38,0x64,0x30,0x30,0x7b,0xcf,0xce,0x6e,0x3f,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x18,0x18,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
{0x00,0x00,0x00,0x0c,0x18,0x18,0x18,0x10,0x30,0x30,0x10,0x18,0x18,0x18,0x0c,0x00},
{0x00,0x00,0x00,0x30,0x10,0x18,0x18,0x18,0x08,0x08,0x18,0x18,0x18,0x10,0x30,0x00},
{0x00,0x00,0x00,0x00,0x00,0x18,0x5a,0x3c,0x3c,0x5a,0x18,0x00,0x00,0x00,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x18,0xfe,0xfe,0x18,0x18,0x18,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x18,0x30},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x3c,0x3c,0x00,0x00,0x00,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x06,0x04,0x0c,0x0c,0x08,0x18,0x10,0x30,0x20,0x60,0x40},
{0x00,0x00,0x00,0x00,0x00,0x3c,0x66,0x66,0x7e,0x7e,0x66,0x66,0x66,0x3c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x78,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x7e,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x3c,0x4c,0x06,0x0e,0x0c,0x18,0x30,0x60,0x7e,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x3c,0x46,0x06,0x3c,0x06,0x06,0x06,0x46,0x3c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x0c,0x1c,0x3c,0x6c,0x4c,0x7e,0x0c,0x0c,0x0c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x7c,0x60,0x60,0x7c,0x4e,0x06,0x06,0x4e,0x3c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x3c,0x60,0x60,0x7c,0x66,0x66,0x66,0x66,0x3c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x7e,0x06,0x0c,0x0c,0x1c,0x18,0x18,0x30,0x30,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x3c,0x66,0x66,0x3c,0x66,0x66,0x66,0x66,0x3c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x3c,0x6e,0x66,0x66,0x6e,0x3e,0x06,0x4c,0x38,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00,0x00,0x00,0x18,0x18,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00,0x00,0x00,0x18,0x18,0x18,0x30},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x02,0x1e,0x78,0xe0,0x78,0x1e,0x02,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xfe,0xfe,0x00,0xfe,0xfe,0x00,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x40,0x70,0x1e,0x06,0x1e,0x70,0x40,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x3c,0x06,0x06,0x0c,0x18,0x18,0x00,0x18,0x18,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x3c,0x62,0x5e,0xd2,0xb2,0xb2,0xb2,0xd2,0x5e,0x62,0x1e},
{0x00,0x00,0x00,0x00,0x00,0x18,0x3c,0x3c,0x2c,0x64,0x7e,0x66,0x46,0xc3,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x7c,0x66,0x66,0x66,0x7c,0x66,0x66,0x66,0x7c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x1c,0x32,0x60,0x60,0x60,0x60,0x60,0x32,0x1c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x7c,0x6e,0x66,0x66,0x66,0x66,0x66,0x6e,0x7c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x7e,0x60,0x60,0x60,0x7e,0x60,0x60,0x60,0x7e,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x7e,0x60,0x60,0x60,0x7e,0x60,0x60,0x60,0x60,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x1c,0x72,0x60,0x60,0x6e,0x66,0x66,0x36,0x3e,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x66,0x66,0x66,0x66,0x7e,0x66,0x66,0x66,0x66,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x7e,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x7e,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x3c,0x0c,0x0c,0x0c,0x0c,0x0c,0x0c,0x4c,0x7c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x66,0x6c,0x7c,0x78,0x78,0x6c,0x6c,0x66,0x67,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x60,0x60,0x60,0x60,0x60,0x60,0x60,0x60,0x7e,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0xe6,0xe6,0xfe,0xfe,0xda,0xda,0xc2,0xc2,0xc2,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x66,0x66,0x76,0x76,0x5e,0x4e,0x4e,0x4e,0x46,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x3c,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x3c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x7c,0x66,0x66,0x66,0x66,0x7c,0x60,0x60,0x60,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x3c,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x3c,0x0e,0x04},
{0x00,0x00,0x00,0x00,0x00,0x7c,0x66,0x66,0x66,0x66,0x7c,0x6c,0x66,0x67,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x3c,0x62,0x60,0x70,0x3c,0x0e,0x06,0x46,0x3c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x7e,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x3c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0xc6,0x66,0x66,0x66,0x64,0x3c,0x3c,0x3c,0x38,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0xc3,0xc3,0xdb,0xda,0x5a,0x7e,0x6e,0x66,0x66,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0xe6,0x66,0x3c,0x3c,0x18,0x3c,0x3c,0x66,0xc6,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0xc7,0x66,0x6e,0x3c,0x38,0x18,0x18,0x18,0x18,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x7e,0x06,0x0e,0x1c,0x18,0x38,0x70,0x60,0x7e,0x00,0x00},
{0x00,0x00,0x00,0x1c,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x1c,0x00},
{0x00,0x00,0x00,0x00,0x00,0x40,0x60,0x20,0x30,0x10,0x18,0x08,0x0c,0x0c,0x04,0x06},
{0x00,0x00,0x00,0x38,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x38,0x00},
{0x00,0x00,0x00,0x00,0x00,0x18,0x3c,0x6c,0x46,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xfe,0x00},
{0x00,0x00,0x00,0x00,0x30,0x10,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x3c,0x46,0x06,0x7e,0x66,0x66,0x7e,0x00,0x00},
{0x00,0x00,0x00,0x60,0x60,0x60,0x60,0x7c,0x66,0x66,0x66,0x66,0x66,0x7c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x1c,0x32,0x60,0x60,0x60,0x32,0x1c,0x00,0x00},
{0x00,0x00,0x00,0x06,0x06,0x06,0x06,0x3e,0x6e,0x66,0x66,0x66,0x6e,0x3e,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x3c,0x66,0x66,0x7e,0x60,0x62,0x3c,0x00,0x00},
{0x00,0x00,0x00,0x0e,0x18,0x18,0x18,0x7e,0x18,0x18,0x18,0x18,0x18,0x18,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x3e,0x6e,0x66,0x66,0x66,0x6e,0x3e,0x06,0x46},
{0x00,0x00,0x00,0x60,0x60,0x60,0x60,0x7c,0x66,0x66,0x66,0x66,0x66,0x66,0x00,0x00},
{0x00,0x00,0x00,0x18,0x18,0x00,0x00,0x78,0x18,0x18,0x18,0x18,0x18,0x7e,0x00,0x00},
{0x00,0x00,0x00,0x18,0x18,0x00,0x00,0x38,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x18},
{0x00,0x00,0x00,0x60,0x60,0x60,0x60,0x66,0x6c,0x78,0x78,0x6c,0x66,0x66,0x00,0x00},
{0x00,0x00,0x00,0x70,0x30,0x30,0x30,0x30,0x30,0x30,0x30,0x30,0x18,0x1e,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xfe,0xda,0xda,0xda,0xda,0xda,0xda,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x7c,0x66,0x66,0x66,0x66,0x66,0x66,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x3c,0x66,0x66,0x66,0x66,0x66,0x3c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x7c,0x66,0x66,0x66,0x66,0x66,0x7c,0x60,0x60},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x3e,0x6e,0x66,0x66,0x66,0x6e,0x3e,0x06,0x06},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x3e,0x38,0x30,0x30,0x30,0x30,0x30,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x3c,0x64,0x70,0x3c,0x0e,0x46,0x3c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x30,0x30,0x7e,0x30,0x30,0x30,0x30,0x18,0x1e,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x66,0x66,0x66,0x66,0x66,0x6e,0x3e,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x66,0x66,0x66,0x2c,0x3c,0x3c,0x18,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xc3,0xc3,0xda,0x5a,0x7e,0x6e,0x66,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x66,0x3c,0x3c,0x18,0x3c,0x6c,0x66,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x66,0x66,0x66,0x3c,0x3c,0x3c,0x18,0x18,0x38},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x7e,0x0e,0x1c,0x18,0x30,0x70,0x7e,0x00,0x00},
{0x00,0x00,0x00,0x0e,0x18,0x18,0x18,0x18,0x18,0x70,0x18,0x18,0x18,0x18,0x0e,0x00},
{0x00,0x00,0x00,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x18},
{0x00,0x00,0x00,0x70,0x18,0x18,0x18,0x18,0x18,0x0e,0x18,0x18,0x18,0x18,0x70,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x70,0x0e,0x00,0x00,0x00,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x18,0x3c,0x3c,0x2c,0x64,0x7e,0x66,0x46,0xc3,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x7e,0x60,0x60,0x7c,0x66,0x66,0x66,0x66,0x7c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x7c,0x66,0x66,0x66,0x7c,0x66,0x66,0x66,0x7c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x7e,0x60,0x60,0x60,0x60,0x60,0x60,0x60,0x60,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x7e,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0xff,0xc3,0xc3},
{0x00,0x00,0x00,0x00,0x00,0x7e,0x60,0x60,0x60,0x7e,0x60,0x60,0x60,0x7e,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0xdb,0x5e,0x7e,0x3c,0x7c,0x7e,0x5e,0xda,0xdb,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x3c,0x46,0x06,0x3c,0x06,0x06,0x06,0x46,0x3c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x46,0x4e,0x4e,0x4e,0x5e,0x76,0x76,0x66,0x66,0x00,0x00},
{0x00,0x00,0x24,0x38,0x00,0x46,0x4e,0x4e,0x4e,0x5e,0x76,0x76,0x66,0x66,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x66,0x6c,0x7c,0x78,0x78,0x6c,0x6c,0x66,0x67,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x7e,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0xc6,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0xe6,0xe6,0xfe,0xfe,0xda,0xda,0xc2,0xc2,0xc2,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x66,0x66,0x66,0x66,0x7e,0x66,0x66,0x66,0x66,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x3c,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x3c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x7e,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x7c,0x66,0x66,0x66,0x66,0x7c,0x60,0x60,0x60,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x1c,0x32,0x60,0x60,0x60,0x60,0x60,0x32,0x1c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x7e,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x00,0x00},
{0x00,0x00,0x00,0x00,0x42,0x66,0x66,0x3e,0x3c,0x1c,0x18,0x18,0x70,0x70,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x18,0x3c,0x5e,0xdb,0xdb,0xdb,0x5e,0x3c,0x18,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0xe6,0x66,0x3c,0x3c,0x18,0x3c,0x3c,0x66,0xc6,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0xc6,0xc6,0xc6,0xc6,0xc6,0xc6,0xc6,0xc6,0xff,0x03,0x03},
{0x00,0x00,0x00,0x00,0x00,0x66,0x66,0x66,0x7e,0x06,0x06,0x06,0x06,0x06,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0xda,0xda,0xda,0xda,0xda,0xda,0xda,0xda,0xfe,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0xda,0xda,0xda,0xda,0xda,0xda,0xda,0xda,0xff,0x03,0x03},
{0x00,0x00,0x00,0x00,0x60,0xf0,0x30,0x30,0x3c,0x3e,0x36,0x36,0x3e,0x3c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x02,0xc3,0xc3,0xc3,0xf3,0xfb,0xcb,0xcb,0xfb,0xf3,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x60,0x60,0x60,0x7c,0x66,0x66,0x66,0x66,0x7c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x30,0x7c,0x4c,0x06,0x3e,0x7e,0x06,0x0e,0x7c,0x78,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0xce,0xde,0xdb,0xdb,0xf3,0xd3,0xdb,0xde,0xce,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x3e,0x66,0x66,0x66,0x66,0x3e,0x36,0x76,0x66,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x3c,0x46,0x06,0x7e,0x66,0x66,0x7e,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x3c,0x60,0x7c,0xe6,0xe6,0x66,0x66,0x66,0x3c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x7c,0x66,0x66,0x7c,0x66,0x66,0x7c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x7e,0x60,0x60,0x60,0x60,0x60,0x60,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x7e,0x66,0x66,0x66,0x66,0x66,0xff,0xc3,0xc3},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x3c,0x66,0x66,0x7e,0x60,0x62,0x3c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xda,0x7e,0x7c,0x7e,0x7e,0x5a,0xdb,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x7c,0x0e,0x0e,0x3c,0x06,0x06,0x7c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x66,0x6e,0x6e,0x7e,0x76,0x76,0x66,0x00,0x00},
{0x00,0x00,0x00,0x00,0x24,0x38,0x00,0x66,0x6e,0x6e,0x7e,0x76,0x76,0x66,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x66,0x6c,0x78,0x78,0x6c,0x66,0x66,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x3e,0x36,0x36,0x36,0x36,0x66,0xe6,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xe6,0xe6,0xfe,0xfe,0xda,0xda,0xc2,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x66,0x66,0x7e,0x66,0x66,0x66,0x66,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x3c,0x66,0x66,0x66,0x66,0x66,0x3c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x7e,0x66,0x66,0x66,0x66,0x66,0x66,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x7c,0x66,0x66,0x66,0x66,0x66,0x7c,0x60,0x60},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x1c,0x32,0x60,0x60,0x60,0x32,0x1c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x7e,0x18,0x18,0x18,0x18,0x18,0x18,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x66,0x66,0x66,0x3c,0x3c,0x3c,0x18,0x18,0x38},
{0x00,0x00,0x00,0x18,0x18,0x18,0x18,0x3c,0x7e,0x5a,0xda,0x5a,0x7e,0x3c,0x18,0x18},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x66,0x3c,0x3c,0x18,0x3c,0x6c,0x66,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x6c,0x6c,0x6c,0x6c,0x6c,0x6c,0x7e,0x02,0x02},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x66,0x66,0x66,0x3e,0x06,0x06,0x06,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xda,0xda,0xda,0xda,0xda,0xda,0xfe,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xda,0xda,0xda,0xda,0xda,0xda,0xff,0x03,0x03},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xf0,0x30,0x30,0x3e,0x36,0x36,0x3e,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xc3,0xc3,0xc3,0xfb,0xdb,0xfb,0xf3,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x60,0x60,0x60,0x7c,0x66,0x66,0x7c,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x7c,0x4c,0x0e,0x3e,0x06,0x5c,0x78,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xcc,0xde,0xd2,0xf2,0xd2,0xde,0xcc,0x00,0x00},
{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x3e,0x66,0x66,0x3e,0x36,0x76,0x66,0x00,0x00},
{0x00,0x00,0x34,0x34,0x00,0x7e,0x60,0x60,0x60,0x7e,0x60,0x60,0x60,0x7e,0x00,0x00},
{0x00,0x00,0x00,0x00,0x34,0x34,0x00,0x3c,0x66,0x66,0x7e,0x60,0x62,0x3c,0x00,0x00}
};
TB_API uint32_t *tb_px = 0;
TB_API int tb_gw = 0, tb_gh = 0, tb_gclosed = 0, tb_mx = 0, tb_my = 0, tb_mdown = 0;
// короткий щелчок (касание тачпада): нажали и отпустили между двумя кадрами — mouse_down() всё равно разок скажет «да»
TB_API int tb_mtap = 0;
// колёсико: шагов с прошлого mouse_wheel() (+ вперёд, от себя; − назад); у тачпада шаги дробные — копим
TB_API int tb_wheel = 0;
// боковые кнопки мыши: [0] назад, [1] вперёд; tap — нажали и отпустили между кадрами
TB_API int tb_mside[4], tb_mside_tap[4];   // 0 назад, 1 вперёд, 2 правая, 3 средняя
TB_API void tb_side(int b, int down) { tb_mside[b] = down; if (down) tb_mside_tap[b] = 1; }
TB_API double tb_wheel_f = 0;
TB_API void tb_wheel_add(double d) {
    tb_wheel_f += d;
    int n = (int)tb_wheel_f;
    tb_wheel += n;
    tb_wheel_f -= n;
}
// буквы, набранные с прошлого typed_text(), в UTF-8 (стрелки, Enter и прочие не буквы не попадают)
TB_API char tb_typed[512];
TB_API int tb_ntyped = 0;
TB_API char *tb_gfx_clip_get(void);          // свои у каждой системы: текст (malloc) или 0
TB_API void tb_gfx_clip_set(const char *s);
TB_API void tb_gfx_cursor(int k);              // 0 стрелка, 1 рука, 2 текст, 3 двигать, 4 ↔, 5 ↕, 6 ждать, 7 спрятать
TB_API int tb_cursor_want = 0;                 // курсор, который просили до window_open
TB_API void tb_type_cp(unsigned u) {
    if (u < 32 || u == 127 || (u >= 0xF700 && u <= 0xF8FF) || u > 0x10FFFF) return;
    if (tb_ntyped + 4 >= (int)sizeof tb_typed) return;
    char *o = tb_typed + tb_ntyped;
    if (u < 0x80) { o[0] = (char)u; tb_ntyped += 1; }
    else if (u < 0x800) { o[0] = (char)(0xC0 | (u >> 6)); o[1] = (char)(0x80 | (u & 63)); tb_ntyped += 2; }
    else if (u < 0x10000) { o[0] = (char)(0xE0 | (u >> 12)); o[1] = (char)(0x80 | ((u >> 6) & 63)); o[2] = (char)(0x80 | (u & 63)); tb_ntyped += 3; }
    else { o[0] = (char)(0xF0 | (u >> 18)); o[1] = (char)(0x80 | ((u >> 12) & 63)); o[2] = (char)(0x80 | ((u >> 6) & 63)); o[3] = (char)(0x80 | (u & 63)); tb_ntyped += 4; }
}
TB_API void tb_type_utf8(const char *s) {
    const unsigned char *p = (const unsigned char *)s;
    while (p && *p) {
        unsigned u = *p++;
        if (u >= 0x80) {
            int more = u >= 0xF0 ? 3 : u >= 0xE0 ? 2 : u >= 0xC0 ? 1 : 0;
            u &= 0x3F >> more;
            while (more-- > 0 && (*p & 0xC0) == 0x80) u = (u << 6) | (*p++ & 0x3F);
        }
        tb_type_cp(u);
    }
}
TB_API unsigned char tb_keys[256];
TB_API unsigned char tb_ktap[256];   // клавишу нажали и отпустили между кадрами: key_down() разок скажет «да»
TB_API long long tb_last_frame = 0;
// клавиши: буквы и цифры — свой код ASCII (A..Z, 0..9), остальные:
enum { TB_K_ENTER = 10, TB_K_ESC = 27, TB_K_SPACE = 32, TB_K_BACK = 8, TB_K_TAB = 9,
       TB_K_UP = 17, TB_K_DOWN = 18, TB_K_RIGHT = 19, TB_K_LEFT = 20, TB_K_SHIFT = 21,
       TB_K_CMD = 1, TB_K_CTRL = 2, TB_K_ALT = 3, TB_K_DEL = 4, TB_K_HOME = 5, TB_K_END = 6, TB_K_PGUP = 7,
       TB_K_PGDN = 11, TB_K_F1 = 128 };   // F1..F12 — 128..139
// ---------- картинки PNG (load_image; JPEG, BMP, GIF — ниже) ----------
// Свой маленький разбор PNG: распаковка deflate (как zlib) и фильтры строк.
// Картинка хранится точками 0xAARRGGBB; точка видна, если её прозрачность (A) не меньше 128.
typedef struct { const unsigned char *p, *end; unsigned bits; int nb, err; unsigned char *out; size_t n, cap; } tb_zs;
typedef struct { short count[16], sym[320]; } tb_huff;
TB_API unsigned tb_zbits(tb_zs *z, int n) {
    while (z->nb < n) {
        if (z->p >= z->end) { z->err = 1; return 0; }
        z->bits |= (unsigned)*z->p++ << z->nb; z->nb += 8;
    }
    unsigned v = z->bits & ((1u << n) - 1);
    z->bits >>= n; z->nb -= n;
    return v;
}
TB_API void tb_zput(tb_zs *z, unsigned char b) {
    if (z->n == z->cap) {
        size_t nc = z->cap ? z->cap * 2 : 65536;
        unsigned char *q = realloc(z->out, nc);
        if (!q) { z->err = 1; return; }
        z->out = q; z->cap = nc;
    }
    z->out[z->n++] = b;
}
TB_API void tb_hbuild(tb_huff *h, const unsigned char *len, int n) {
    short offs[16];
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0;
    offs[1] = 0;
    for (int l = 1; l < 15; l++) offs[l + 1] = offs[l] + h->count[l];
    for (int i = 0; i < n; i++) if (len[i]) h->sym[offs[len[i]]++] = (short)i;
}
TB_API int tb_hdec(tb_zs *z, const tb_huff *h) {
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        code |= (int)tb_zbits(z, 1);
        int c = h->count[l];
        if (code - c < first) return h->sym[index + (code - first)];
        index += c; first += c; first <<= 1; code <<= 1;
        if (z->err) return -1;
    }
    z->err = 1;
    return -1;
}
TB_API int tb_inflate(tb_zs *z) {
    static const short lbase[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
    static const unsigned char lext[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
    static const short dbase[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
    static const unsigned char dext[30] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };
    static const unsigned char order[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
    int last;
    do {
        last = (int)tb_zbits(z, 1);
        int type = (int)tb_zbits(z, 2);
        if (type == 0) {   // без сжатия
            z->bits >>= z->nb & 7; z->nb -= z->nb & 7;
            unsigned len = tb_zbits(z, 16), nlen = tb_zbits(z, 16);
            if ((len ^ 0xFFFF) != nlen) return 0;
            while (len-- && !z->err) tb_zput(z, (unsigned char)tb_zbits(z, 8));
        } else if (type == 1 || type == 2) {
            tb_huff lh, dh;
            unsigned char lens[320];
            int nl = 288, nd = 30;
            if (type == 1) {   // готовые коды
                for (int i = 0; i < 144; i++) lens[i] = 8;
                for (int i = 144; i < 256; i++) lens[i] = 9;
                for (int i = 256; i < 280; i++) lens[i] = 7;
                for (int i = 280; i < 288; i++) lens[i] = 8;
                for (int i = 0; i < 30; i++) lens[288 + i] = 5;
            } else {           // свои коды в начале блока
                nl = (int)tb_zbits(z, 5) + 257; nd = (int)tb_zbits(z, 5) + 1;
                int nc = (int)tb_zbits(z, 4) + 4;
                unsigned char cl[19] = { 0 };
                for (int i = 0; i < nc; i++) cl[order[i]] = (unsigned char)tb_zbits(z, 3);
                tb_huff ch; tb_hbuild(&ch, cl, 19);
                int i = 0;
                while (i < nl + nd && !z->err) {
                    int s = tb_hdec(z, &ch), rep = 0, val = 0;
                    if (s < 16) { lens[i++] = (unsigned char)s; continue; }
                    if (s == 16) { if (!i) return 0; val = lens[i - 1]; rep = 3 + (int)tb_zbits(z, 2); }
                    else if (s == 17) rep = 3 + (int)tb_zbits(z, 3);
                    else if (s == 18) rep = 11 + (int)tb_zbits(z, 7);
                    else return 0;
                    if (i + rep > nl + nd) return 0;
                    while (rep--) lens[i++] = (unsigned char)val;
                }
                if (type == 2) memmove(lens + 288, lens + nl, (size_t)nd);
            }
            tb_hbuild(&lh, lens, nl);
            tb_hbuild(&dh, lens + 288, nd);
            while (!z->err) {
                int s = tb_hdec(z, &lh);
                if (s < 0) return 0;
                if (s < 256) { tb_zput(z, (unsigned char)s); continue; }
                if (s == 256) break;
                s -= 257;
                if (s >= 29) return 0;
                int len = lbase[s] + (int)tb_zbits(z, lext[s]);
                int d = tb_hdec(z, &dh);
                if (d < 0 || d >= 30) return 0;
                size_t dist = (size_t)dbase[d] + tb_zbits(z, dext[d]);
                if (dist > z->n) return 0;
                while (len-- && !z->err) tb_zput(z, z->out[z->n - dist]);
            }
        } else return 0;
    } while (!last && !z->err);
    return !z->err;
}
TB_API unsigned tb_be32(const unsigned char *p) { return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) | ((unsigned)p[2] << 8) | p[3]; }
TB_INL int tb_paeth(int a, int b, int c) {
    int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}
// разобрать PNG из памяти; ответ — точки 0xAARRGGBB (malloc) или 0 и текст ошибки в *why
TB_API uint32_t *tb_png(const unsigned char *d, size_t n, int *pw, int *ph, const char **why) {
    static const unsigned char sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    *why = "это не PNG";
    if (n < 33 || memcmp(d, sig, 8) != 0) return 0;
    unsigned w = 0, h = 0; int depth = 0, ctype = 0, inter = 0;
    unsigned char pal[256][4]; int npal = 0, trns = 0; unsigned key[3] = { 0, 0, 0 };
    memset(pal, 255, sizeof pal);
    unsigned char *idat = 0; size_t ni = 0, ci = 0;
    size_t at = 8;
    while (at + 12 <= n) {
        unsigned len = tb_be32(d + at);
        const unsigned char *type = d + at + 4, *c = d + at + 8;
        if (len > n - at - 12) { free(idat); *why = "файл PNG обрезан"; return 0; }
        if (!memcmp(type, "IHDR", 4) && len >= 13) {
            w = tb_be32(c); h = tb_be32(c + 4); depth = c[8]; ctype = c[9]; inter = c[12];
        } else if (!memcmp(type, "PLTE", 4)) {
            npal = (int)(len / 3 > 256 ? 256 : len / 3);
            for (int i = 0; i < npal; i++) { pal[i][0] = c[i * 3]; pal[i][1] = c[i * 3 + 1]; pal[i][2] = c[i * 3 + 2]; }
        } else if (!memcmp(type, "tRNS", 4)) {
            trns = 1;
            if (ctype == 3) for (unsigned i = 0; i < len && i < 256; i++) pal[i][3] = c[i];
            else if (ctype == 0 && len >= 2) key[0] = ((unsigned)c[0] << 8) | c[1];
            else if (ctype == 2 && len >= 6) for (int k = 0; k < 3; k++) key[k] = ((unsigned)c[k * 2] << 8) | c[k * 2 + 1];
        } else if (!memcmp(type, "IDAT", 4)) {
            if (ni + len > ci) {
                ci = (ni + len) * 2;
                unsigned char *q = realloc(idat, ci);
                if (!q) { free(idat); *why = "не хватило памяти"; return 0; }
                idat = q;
            }
            memcpy(idat + ni, c, len); ni += len;
        } else if (!memcmp(type, "IEND", 4)) break;
        at += 12 + len;
    }
    int ch = ctype == 0 ? 1 : ctype == 2 ? 3 : ctype == 3 ? 1 : ctype == 4 ? 2 : ctype == 6 ? 4 : 0;
    if (!w || !h || w > 16384 || h > 16384 || !ch || !idat) { free(idat); *why = "в PNG нет картинки"; return 0; }
    if (inter) { free(idat); *why = "PNG с чересстрочностью (interlace) не умею: сохрани без неё"; return 0; }
    if (!(depth == 8 || depth == 16 || (depth < 8 && (ctype == 0 || ctype == 3) && (depth == 1 || depth == 2 || depth == 4)))) {
        free(idat); *why = "такую глубину цвета PNG не умею"; return 0;
    }
    tb_zs z; memset(&z, 0, sizeof z);
    z.p = idat + 2; z.end = idat + ni;   // 2 байта заголовка zlib
    int ok = ni > 2 && (idat[0] & 15) == 8 && tb_inflate(&z);
    free(idat);
    size_t bitsp = (size_t)ch * depth, stride = (w * bitsp + 7) / 8, bpp = bitsp >= 8 ? bitsp / 8 : 1;
    if (!ok || z.n < (stride + 1) * h) { free(z.out); *why = "PNG испорчен"; return 0; }
    uint32_t *px = malloc((size_t)w * h * 4);
    if (!px) { free(z.out); *why = "не хватило памяти"; return 0; }
    unsigned char *prev = 0;
    for (unsigned y = 0; y < h; y++) {
        unsigned char *row = z.out + y * (stride + 1), f = row[0], *r = row + 1;
        for (size_t i = 0; i < stride; i++) {   // фильтры строк PNG
            int a = i >= bpp ? r[i - bpp] : 0, b = prev ? prev[i] : 0, c = prev && i >= bpp ? prev[i - bpp] : 0;
            int v = r[i];
            if (f == 1) v += a; else if (f == 2) v += b; else if (f == 3) v += (a + b) / 2; else if (f == 4) v += tb_paeth(a, b, c);
            r[i] = (unsigned char)v;
        }
        prev = r;
        for (unsigned x = 0; x < w; x++) {
            unsigned s[4] = { 0, 0, 0, 255 }, raw[4] = { 0, 0, 0, 0 };
            for (int k = 0; k < ch; k++) {
                if (depth == 8) raw[k] = r[x * ch + k], s[k] = raw[k];
                else if (depth == 16) raw[k] = ((unsigned)r[(x * ch + k) * 2] << 8) | r[(x * ch + k) * 2 + 1], s[k] = raw[k] >> 8;
                else {
                    unsigned bit = x * depth, v = (r[bit / 8] >> (8 - depth - bit % 8)) & ((1u << depth) - 1);
                    raw[k] = v; s[k] = ctype == 3 ? v : v * 255 / ((1u << depth) - 1);
                }
            }
            unsigned R, G, B, A;
            if (ctype == 3) { unsigned i = s[0] < 256 ? s[0] : 0; R = pal[i][0]; G = pal[i][1]; B = pal[i][2]; A = pal[i][3]; }
            else if (ctype == 0 || ctype == 4) { R = G = B = s[0]; A = ctype == 4 ? s[1] : (trns && raw[0] == key[0] ? 0 : 255); }
            else { R = s[0]; G = s[1]; B = s[2]; A = ctype == 6 ? s[3] : (trns && raw[0] == key[0] && raw[1] == key[1] && raw[2] == key[2] ? 0 : 255); }
            px[(size_t)y * w + x] = (A << 24) | (R << 16) | (G << 8) | B;
        }
    }
    free(z.out);
    *pw = (int)w; *ph = (int)h;
    return px;
}
// ---------- запись PNG (save_frame) ----------
// Свой маленький deflate: повторы ищем по хешу трёх байт (LZ77), коды — постоянные (fixed Huffman).
// Строки PNG с фильтром Paeth: у гладких картинок остаются малые числа, они хорошо сжимаются.
typedef struct { unsigned char *d; size_t n, cap; unsigned bits; int nb; } tb_zw;
static void tb_zw_byte(tb_zw *w, unsigned char b) {
    if (w->n == w->cap) { w->cap = w->cap ? w->cap * 2 : 65536; w->d = (unsigned char *)realloc(w->d, w->cap); }
    w->d[w->n++] = b;
}
static void tb_zw_bits(tb_zw *w, unsigned v, int k) {   // k бит, младшие вперёд
    w->bits |= v << w->nb; w->nb += k;
    while (w->nb >= 8) { tb_zw_byte(w, (unsigned char)w->bits); w->bits >>= 8; w->nb -= 8; }
}
static void tb_zw_code(tb_zw *w, unsigned c, int k) {   // код Хаффмана: старшие биты вперёд
    unsigned r = 0;
    for (int i = 0; i < k; i++) r |= ((c >> i) & 1) << (k - 1 - i);
    tb_zw_bits(w, r, k);
}
static void tb_zw_lit(tb_zw *w, int v) {
    if (v < 144) tb_zw_code(w, 0x30 + v, 8);
    else if (v < 256) tb_zw_code(w, 0x190 + v - 144, 9);
    else if (v < 280) tb_zw_code(w, v - 256, 7);
    else tb_zw_code(w, 0xC0 + v - 280, 8);
}
static void tb_zw_match(tb_zw *w, int len, int dist) {
    static const short lb[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
    static const char le[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
    static const int db[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
    int i = 28;
    while (lb[i] > len) i--;
    tb_zw_lit(w, 257 + i);
    if (le[i]) tb_zw_bits(w, len - lb[i], le[i]);
    int j = 29;
    while (db[j] > dist) j--;
    tb_zw_code(w, j, 5);
    int de = j < 4 ? 0 : j / 2 - 1;
    if (de) tb_zw_bits(w, dist - db[j], de);
}
TB_API unsigned tb_crc32(unsigned crc, const unsigned char *p, size_t n) {
    static unsigned t[256]; static int ready = 0;
    if (!ready) { for (unsigned i = 0; i < 256; i++) { unsigned c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; t[i] = c; } ready = 1; }
    crc = ~crc;
    for (size_t i = 0; i < n; i++) crc = t[(crc ^ p[i]) & 255] ^ (crc >> 8);
    return ~crc;
}
// сжать n байт в поток zlib (malloc), длина в *on
TB_API unsigned char *tb_zlib(const unsigned char *in, size_t n, size_t *on) {
    tb_zw w = { 0, 0, 0, 0, 0 };
    tb_zw_byte(&w, 0x78); tb_zw_byte(&w, 0x01);
    tb_zw_bits(&w, 1, 1); tb_zw_bits(&w, 1, 2);   // один последний блок, постоянные коды
    enum { HB = 15, WIN = 32768 };
    int *head = (int *)malloc(sizeof(int) << HB), *prev = (int *)malloc(sizeof(int) * WIN);
    for (int i = 0; i < (1 << HB); i++) head[i] = -1;
    size_t i = 0;
    while (i < n) {
        int best = 0, bd = 0;
        if (i + 3 <= n) {
            unsigned h = ((in[i] << 10) ^ (in[i + 1] << 5) ^ in[i + 2]) & ((1 << HB) - 1);
            int c = head[h], tries = 32;
            while (c >= 0 && (int)i - c <= WIN - 1 && tries--) {
                int m = 0, lim = (int)(n - i < 258 ? n - i : 258);
                while (m < lim && in[c + m] == in[i + m]) m++;
                if (m > best) { best = m; bd = (int)i - c; if (m == lim) break; }
                c = prev[c & (WIN - 1)];
            }
            prev[i & (WIN - 1)] = head[h]; head[h] = (int)i;
        }
        if (best >= 3) {
            tb_zw_match(&w, best, bd);
            for (int k = 1; k < best; k++) {   // запомнить и пропущенные места
                size_t q = i + k;
                if (q + 3 <= n) {
                    unsigned h = ((in[q] << 10) ^ (in[q + 1] << 5) ^ in[q + 2]) & ((1 << HB) - 1);
                    prev[q & (WIN - 1)] = head[h]; head[h] = (int)q;
                }
            }
            i += best;
        } else tb_zw_lit(&w, in[i++]);
    }
    tb_zw_lit(&w, 256);
    if (w.nb) tb_zw_byte(&w, (unsigned char)w.bits);
    unsigned a = 1, b = 0;
    for (size_t k = 0; k < n; k++) { a = (a + in[k]) % 65521; b = (b + a) % 65521; }
    unsigned ad = (b << 16) | a;
    for (int k = 3; k >= 0; k--) tb_zw_byte(&w, (unsigned char)(ad >> (8 * k)));
    free(head); free(prev);
    *on = w.n;
    return w.d;
}
static void tb_png_chunk(FILE *f, const char *type, const unsigned char *d, size_t n) {
    unsigned char hd[8] = { (unsigned char)(n >> 24), (unsigned char)(n >> 16), (unsigned char)(n >> 8), (unsigned char)n,
        (unsigned char)type[0], (unsigned char)type[1], (unsigned char)type[2], (unsigned char)type[3] };
    fwrite(hd, 1, 8, f);
    if (n) fwrite(d, 1, n, f);
    unsigned c = tb_crc32(tb_crc32(0, hd + 4, 4), d, n);
    unsigned char cb[4] = { (unsigned char)(c >> 24), (unsigned char)(c >> 16), (unsigned char)(c >> 8), (unsigned char)c };
    fwrite(cb, 1, 4, f);
}
// точки 0x..RRGGBB → файл PNG (RGB, 8 бит); 1 — записан
TB_API int tb_png_write(const char *path, const uint32_t *px, int w, int h) {
    size_t stride = (size_t)w * 3, rn = (stride + 1) * h;
    unsigned char *raw = (unsigned char *)malloc(rn), *row = (unsigned char *)malloc(stride * 2);
    if (!raw || !row) { free(raw); free(row); return 0; }
    unsigned char *cur = row, *up = row + stride;
    memset(up, 0, stride);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint32_t c = px[(size_t)y * w + x];
            cur[x * 3] = (unsigned char)(c >> 16); cur[x * 3 + 1] = (unsigned char)(c >> 8); cur[x * 3 + 2] = (unsigned char)c;
        }
        unsigned char *o = raw + (stride + 1) * y;
        o[0] = 4;   // Paeth
        for (size_t i = 0; i < stride; i++) {
            int a = i >= 3 ? cur[i - 3] : 0, b = up[i], c = i >= 3 ? up[i - 3] : 0;
            o[1 + i] = (unsigned char)(cur[i] - tb_paeth(a, b, c));
        }
        unsigned char *t = cur; cur = up; up = t;
    }
    free(row);
    size_t zn = 0;
    unsigned char *z = tb_zlib(raw, rn, &zn);
    free(raw);
    FILE *f = fopen(path, "wb");
    if (!f) { free(z); return 0; }
    static const unsigned char sig[8] = { 137, 'P', 'N', 'G', 13, 10, 26, 10 };
    fwrite(sig, 1, 8, f);
    unsigned char ih[13] = { (unsigned char)(w >> 24), (unsigned char)(w >> 16), (unsigned char)(w >> 8), (unsigned char)w,
        (unsigned char)(h >> 24), (unsigned char)(h >> 16), (unsigned char)(h >> 8), (unsigned char)h, 8, 2, 0, 0, 0 };
    tb_png_chunk(f, "IHDR", ih, 13);
    tb_png_chunk(f, "IDAT", z, zn);
    tb_png_chunk(f, "IEND", 0, 0);
    free(z);
    return fclose(f) == 0;
}
// ---------- картинки JPEG, BMP, GIF (load_image, image_from_mem) ----------
// Свои маленькие разборы, без чужих библиотек. Ответ у всех — точки 0xAARRGGBB (malloc) или 0 и *why.
// JPEG: обычный (baseline) и прогрессивный, 8 бит, оттенки серого и цветной (YCbCr), любое прореживание.
// BMP: 1/4/8 бит с палитрой, 16/24/32 бита. GIF: первый кадр, прозрачный цвет.
TB_INL int tb_jround(float x) { return x >= 0 ? (int)(x + 0.5f) : -(int)(-x + 0.5f); }
typedef struct { unsigned char len[17]; unsigned char val[256]; int maxcode[18], valptr[17], mincode[17]; } tb_jhuff;
typedef struct {
    const unsigned char *p, *end;
    unsigned bits; int nb, marker;
    tb_jhuff dc[4], ac[4];
    unsigned short q[4][64];
    int w, h, nc, prog, mcux, mcuy, hmax, vmax, restart;
    struct { int id, h, v, tq, td, ta, bw, bh, dcpred; short *coef; } c[4];
    int ss, se, ah, al, eobrun;
} tb_jpg;
static const unsigned char tb_jzz[64] = { 0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,
    28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63 };
TB_API void tb_jhuff_build(tb_jhuff *t) {
    int code = 0, k = 0;
    for (int l = 1; l <= 16; l++) {
        t->valptr[l] = k; t->mincode[l] = code;
        code += t->len[l]; k += t->len[l];
        t->maxcode[l] = t->len[l] ? code - 1 : -1;
        code <<= 1;
    }
    t->maxcode[17] = 0x7FFFFFFF;
}
TB_API int tb_jbit(tb_jpg *j) {
    if (j->nb == 0) {
        int b = 0;
        if (j->marker || j->p >= j->end) b = 0;
        else {
            b = *j->p++;
            if (b == 0xFF) {
                int b2 = j->p < j->end ? *j->p : 0;
                if (b2 == 0) j->p++;
                else { j->marker = b2; b = 0; }
            }
        }
        j->bits = (unsigned)b; j->nb = 8;
    }
    j->nb--;
    return (j->bits >> j->nb) & 1;
}
TB_API int tb_jbits(tb_jpg *j, int n) { int v = 0; while (n-- > 0) v = (v << 1) | tb_jbit(j); return v; }
TB_API int tb_jext(int v, int n) { return n == 0 ? 0 : (v < (1 << (n - 1)) ? v - (1 << n) + 1 : v); }
TB_API int tb_jdec(tb_jpg *j, tb_jhuff *t) {
    int code = 0;
    for (int l = 1; l <= 16; l++) {
        code = (code << 1) | tb_jbit(j);
        if (t->maxcode[l] >= 0 && code <= t->maxcode[l]) return t->val[(t->valptr[l] + code - t->mincode[l]) & 255];
    }
    return -1;
}
// один блок 8×8 (коэффициенты в зигзаге → в c->coef по порядку строк)
TB_API int tb_jblock(tb_jpg *j, int ci, short *b) {
    if (!j->prog) {
        int s = tb_jdec(j, &j->dc[j->c[ci].td]);
        if (s < 0) return 0;
        j->c[ci].dcpred += tb_jext(tb_jbits(j, s), s);
        b[0] = (short)j->c[ci].dcpred;
        for (int k = 1; k < 64; ) {
            int rs = tb_jdec(j, &j->ac[j->c[ci].ta]);
            if (rs < 0) return 0;
            int r = rs >> 4; s = rs & 15;
            if (s == 0) { if (r != 15) break; k += 16; continue; }
            k += r;
            if (k > 63) return 0;
            b[tb_jzz[k++]] = (short)tb_jext(tb_jbits(j, s), s);
        }
        return 1;
    }
    if (j->ss == 0) {                                   // прогрессивный: DC
        if (j->ah == 0) {
            int s = tb_jdec(j, &j->dc[j->c[ci].td]);
            if (s < 0) return 0;
            j->c[ci].dcpred += tb_jext(tb_jbits(j, s), s);
            b[0] = (short)(j->c[ci].dcpred * (1 << j->al));
        } else if (tb_jbit(j)) b[0] = (short)(b[0] | (1 << j->al));
        return 1;
    }
    if (j->ah == 0) {                                   // AC, первый проход
        if (j->eobrun > 0) { j->eobrun--; return 1; }
        for (int k = j->ss; k <= j->se; ) {
            int rs = tb_jdec(j, &j->ac[j->c[ci].ta]);
            if (rs < 0) return 0;
            int r = rs >> 4, s = rs & 15;
            if (s == 0) {
                if (r < 15) { j->eobrun = (1 << r) - 1; if (r) j->eobrun += tb_jbits(j, r); break; }
                k += 16; continue;
            }
            k += r;
            if (k > 63) return 0;
            b[tb_jzz[k++]] = (short)(tb_jext(tb_jbits(j, s), s) * (1 << j->al));
        }
        return 1;
    }
    // AC, уточнение
    int p1 = 1 << j->al, m1 = -1 * (1 << j->al), k = j->ss;
    if (j->eobrun <= 0) {
        for (; k <= j->se; ) {
            int rs = tb_jdec(j, &j->ac[j->c[ci].ta]);
            if (rs < 0) return 0;
            int r = rs >> 4, s = rs & 15, v = 0;
            if (s == 0) {
                if (r < 15) { j->eobrun = 1 << r; if (r) j->eobrun += tb_jbits(j, r); break; }
            } else v = tb_jbit(j) ? p1 : m1;
            while (k <= j->se) {
                short *z = &b[tb_jzz[k]];
                if (*z != 0) {
                    if (tb_jbit(j) && (*z & p1) == 0) *z = (short)(*z >= 0 ? *z + p1 : *z + m1);
                } else {
                    if (r == 0) { if (v) *z = (short)v; k++; break; }
                    r--;
                }
                k++;
            }
        }
    }
    if (j->eobrun > 0) {
        for (; k <= j->se; k++) {
            short *z = &b[tb_jzz[k]];
            if (*z != 0 && tb_jbit(j) && (*z & p1) == 0) *z = (short)(*z >= 0 ? *z + p1 : *z + m1);
        }
        j->eobrun--;
    }
    return 1;
}
// один скан: компоненты ids[0..n-1]
TB_API int tb_jscan(tb_jpg *j, int n, const int *ids) {
    j->bits = 0; j->nb = 0; j->marker = 0; j->eobrun = 0;
    for (int i = 0; i < 4; i++) j->c[i].dcpred = 0;
    int left = j->restart;
    if (n == 1) {
        int ci = ids[0];
        int bw = (j->w * j->c[ci].h + j->hmax * 8 - 1) / (j->hmax * 8), bh = (j->h * j->c[ci].v + j->vmax * 8 - 1) / (j->vmax * 8);
        for (int y = 0; y < bh; y++)
            for (int x = 0; x < bw; x++) {
                if (j->restart && left == 0) {
                    j->nb = 0; if (j->marker) { j->p++; j->marker = 0; }
                    for (int i = 0; i < 4; i++) j->c[i].dcpred = 0;
                    j->eobrun = 0; left = j->restart;
                }
                if (!tb_jblock(j, ci, j->c[ci].coef + ((size_t)y * j->c[ci].bw + x) * 64)) return 0;
                left--;
            }
        return 1;
    }
    for (int my = 0; my < j->mcuy; my++)
        for (int mx = 0; mx < j->mcux; mx++) {
            if (j->restart && left == 0) {
                j->nb = 0; if (j->marker) { j->p++; j->marker = 0; }
                for (int i = 0; i < 4; i++) j->c[i].dcpred = 0;
                j->eobrun = 0; left = j->restart;
            }
            for (int q = 0; q < n; q++) {
                int ci = ids[q];
                for (int v = 0; v < j->c[ci].v; v++)
                    for (int h = 0; h < j->c[ci].h; h++) {
                        int bx = mx * j->c[ci].h + h, by = my * j->c[ci].v + v;
                        if (!tb_jblock(j, ci, j->c[ci].coef + ((size_t)by * j->c[ci].bw + bx) * 64)) return 0;
                    }
            }
            left--;
        }
    return 1;
}
// обратное косинусное преобразование 8×8 (простое, с таблицей косинусов)
TB_API void tb_jidct(const short *in, const unsigned short *q, unsigned char *out, int stride) {
    static float cs[8][8]; static int ready = 0;
    if (!ready) {
        for (int x = 0; x < 8; x++)
            for (int u = 0; u < 8; u++) cs[x][u] = (float)((u == 0 ? 0.70710678 : 1.0) * cos((2 * x + 1) * u * 3.14159265358979 / 16));
        ready = 1;
    }
    float t[64], r[64];
    for (int i = 0; i < 64; i++) t[i] = (float)in[i] * q[i];
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            float s = 0;
            for (int u = 0; u < 8; u++) s += cs[x][u] * t[y * 8 + u];
            r[y * 8 + x] = s;
        }
    for (int x = 0; x < 8; x++)
        for (int y = 0; y < 8; y++) {
            float s = 0;
            for (int v = 0; v < 8; v++) s += cs[y][v] * r[v * 8 + x];
            int p = (int)tb_jround(s / 4 + 128);
            out[y * stride + x] = (unsigned char)(p < 0 ? 0 : p > 255 ? 255 : p);
        }
}
TB_API uint32_t *tb_jpeg(const unsigned char *d, size_t n, int *pw, int *ph, const char **why) {
    *why = "это не JPEG";
    if (n < 4 || d[0] != 0xFF || d[1] != 0xD8) return 0;
    tb_jpg *j = calloc(1, sizeof(tb_jpg));
    if (!j) { *why = "не хватило памяти"; return 0; }
    uint32_t *px = 0;
    const unsigned char *p = d + 2, *end = d + n;
    int frame = 0, ok = 0;
    *why = "файл JPEG испорчен";
    while (p + 4 <= end) {
        if (p[0] != 0xFF) { p++; continue; }
        int m = p[1];
        if (m == 0xFF) { p++; continue; }
        if (m == 0xD9) { ok = frame; break; }
        if (m == 0xD8 || (m >= 0xD0 && m <= 0xD7) || m == 0x01) { p += 2; continue; }
        int len = (p[2] << 8) | p[3];
        const unsigned char *s = p + 4, *se = p + 2 + len;
        if (len < 2 || se > end) break;
        if (m == 0xC0 || m == 0xC1 || m == 0xC2) {
            j->prog = m == 0xC2;
            if (s[0] != 8) { *why = "JPEG не 8 бит: пока не умею"; break; }
            j->h = (s[1] << 8) | s[2]; j->w = (s[3] << 8) | s[4]; j->nc = s[5];
            if (j->nc != 1 && j->nc != 3) { *why = "JPEG CMYK: пока не умею"; break; }
            if (j->w <= 0 || j->h <= 0 || (long long)j->w * j->h > (1ll << 26)) break;
            j->hmax = j->vmax = 1;
            for (int i = 0; i < j->nc; i++) {
                j->c[i].id = s[6 + i * 3]; j->c[i].h = s[7 + i * 3] >> 4; j->c[i].v = s[7 + i * 3] & 15; j->c[i].tq = s[8 + i * 3] & 3;
                if (j->c[i].h < 1 || j->c[i].h > 4 || j->c[i].v < 1 || j->c[i].v > 4) goto bad;
                if (j->c[i].h > j->hmax) j->hmax = j->c[i].h;
                if (j->c[i].v > j->vmax) j->vmax = j->c[i].v;
            }
            j->mcux = (j->w + j->hmax * 8 - 1) / (j->hmax * 8); j->mcuy = (j->h + j->vmax * 8 - 1) / (j->vmax * 8);
            for (int i = 0; i < j->nc; i++) {
                j->c[i].bw = j->mcux * j->c[i].h; j->c[i].bh = j->mcuy * j->c[i].v;
                j->c[i].coef = calloc((size_t)j->c[i].bw * j->c[i].bh * 64, sizeof(short));
                if (!j->c[i].coef) { *why = "не хватило памяти"; goto bad; }
            }
            frame = 1;
        } else if (m >= 0xC3 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {
            *why = "такой JPEG (без потерь / арифметический) пока не умею"; break;
        } else if (m == 0xC4) {
            while (s + 17 <= se) {
                int tc = s[0] >> 4, th = s[0] & 3, total = 0;
                tb_jhuff *t = tc ? &j->ac[th] : &j->dc[th];
                memset(t, 0, sizeof *t);
                for (int l = 1; l <= 16; l++) { t->len[l] = s[l]; total += s[l]; }
                if (total > 256 || s + 17 + total > se) goto bad;
                memcpy(t->val, s + 17, (size_t)total);
                tb_jhuff_build(t);
                s += 17 + total;
            }
        } else if (m == 0xDB) {
            while (s + 65 <= se) {
                int pq = s[0] >> 4, tq = s[0] & 3;
                for (int k = 0; k < 64; k++) j->q[tq][tb_jzz[k]] = pq ? (unsigned short)((s[1 + k * 2] << 8) | s[2 + k * 2]) : s[1 + k];
                s += pq ? 129 : 65;
            }
        } else if (m == 0xDD) {
            j->restart = (s[0] << 8) | s[1];
        } else if (m == 0xDA) {
            if (!frame) goto bad;
            int ns = s[0], ids[4];
            if (ns < 1 || ns > 4) goto bad;
            for (int i = 0; i < ns; i++) {
                int id = s[1 + i * 2], ci = -1;
                for (int k = 0; k < j->nc; k++) if (j->c[k].id == id) ci = k;
                if (ci < 0) goto bad;
                ids[i] = ci; j->c[ci].td = s[2 + i * 2] >> 4 & 3; j->c[ci].ta = s[2 + i * 2] & 3;
            }
            const unsigned char *t = s + 1 + ns * 2;
            j->ss = t[0]; j->se = t[1]; j->ah = t[2] >> 4; j->al = t[2] & 15;
            j->p = se; j->end = end;
            if (!tb_jscan(j, ns, ids)) goto bad;
            // данные скана кончились: ищем следующий маркер
            p = j->p;
            while (p + 1 < end && !(p[0] == 0xFF && p[1] != 0 && !(p[1] >= 0xD0 && p[1] <= 0xD7))) p++;
            continue;
        }
        p = se;
    }
    if (frame && !ok) ok = 1;                        // нет EOI — берём что есть
    if (!ok) goto bad;
    {
        int w = j->w, h = j->h;
        unsigned char *pl[3] = { 0, 0, 0 };
        for (int i = 0; i < j->nc; i++) {
            int stride = j->c[i].bw * 8;
            pl[i] = malloc((size_t)stride * j->c[i].bh * 8);
            if (!pl[i]) { *why = "не хватило памяти"; for (int k = 0; k < i; k++) free(pl[k]); goto bad; }
            for (int by = 0; by < j->c[i].bh; by++)
                for (int bx = 0; bx < j->c[i].bw; bx++)
                    tb_jidct(j->c[i].coef + ((size_t)by * j->c[i].bw + bx) * 64, j->q[j->c[i].tq], pl[i] + (size_t)by * 8 * stride + bx * 8, stride);
        }
        px = malloc((size_t)w * h * 4);
        if (px) {
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    int v[3];
                    for (int i = 0; i < j->nc; i++) {
                        int sx = x * j->c[i].h / j->hmax, sy = y * j->c[i].v / j->vmax;
                        v[i] = pl[i][(size_t)sy * j->c[i].bw * 8 + sx];
                    }
                    int r, g, b;
                    if (j->nc == 1) r = g = b = v[0];
                    else {
                        float Y = (float)v[0], cb = v[1] - 128.0f, cr = v[2] - 128.0f;
                        r = (int)tb_jround(Y + 1.402f * cr); g = (int)tb_jround(Y - 0.344136f * cb - 0.714136f * cr); b = (int)tb_jround(Y + 1.772f * cb);
                        r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
                    }
                    px[(size_t)y * w + x] = 0xFF000000u | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
                }
            *pw = w; *ph = h;
        } else *why = "не хватило памяти";
        for (int i = 0; i < j->nc; i++) free(pl[i]);
    }
bad:
    for (int i = 0; i < 4; i++) free(j->c[i].coef);
    free(j);
    return px;
}
// BMP: заголовок BITMAPINFOHEADER и новее; строки снизу вверх (или сверху, если высота < 0)
TB_API uint32_t *tb_bmp(const unsigned char *d, size_t n, int *pw, int *ph, const char **why) {
    *why = "это не BMP";
    if (n < 54 || d[0] != 'B' || d[1] != 'M') return 0;
    unsigned off = d[10] | d[11] << 8 | d[12] << 16 | (unsigned)d[13] << 24;
    unsigned hs = d[14] | d[15] << 8 | d[16] << 16 | (unsigned)d[17] << 24;
    int w = (int)(d[18] | d[19] << 8 | d[20] << 16 | (unsigned)d[21] << 24);
    int h = (int)(d[22] | d[23] << 8 | d[24] << 16 | (unsigned)d[25] << 24);
    int bpp = d[28] | d[29] << 8, comp = d[30] | d[31] << 8;
    int top = h < 0; if (top) h = -h;
    *why = "такой BMP пока не умею";
    if (w <= 0 || h <= 0 || (long long)w * h > (1ll << 26) || hs < 40) return 0;
    if (!(comp == 0 || (comp == 3 && (bpp == 16 || bpp == 32)))) return 0;
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32) return 0;
    uint32_t mr = 0x7C00, mg = 0x03E0, mb = 0x001F, ma = 0;
    if (bpp == 32) { mr = 0xFF0000; mg = 0xFF00; mb = 0xFF; ma = 0; }
    if (comp == 3 && 14 + hs + 12 <= n) {
        const unsigned char *m = d + 54;
        if (hs >= 52) m = d + 14 + 40;
        mr = m[0] | m[1] << 8 | m[2] << 16 | (uint32_t)m[3] << 24; mg = m[4] | m[5] << 8 | m[6] << 16 | (uint32_t)m[7] << 24;
        mb = m[8] | m[9] << 8 | m[10] << 16 | (uint32_t)m[11] << 24;
        if (hs >= 56) ma = m[12] | m[13] << 8 | m[14] << 16 | (uint32_t)m[15] << 24;
    }
    const unsigned char *pal = d + 14 + hs;
    size_t row = ((size_t)w * bpp + 31) / 32 * 4;
    *why = "файл BMP обрезан";
    if (off > n || row * h > n - off) return 0;
    uint32_t *px = malloc((size_t)w * h * 4);
    if (!px) { *why = "не хватило памяти"; return 0; }
    for (int y = 0; y < h; y++) {
        const unsigned char *r = d + off + row * (size_t)(top ? y : h - 1 - y);
        for (int x = 0; x < w; x++) {
            uint32_t c;
            if (bpp <= 8) {
                int i = bpp == 8 ? r[x] : bpp == 4 ? (r[x / 2] >> (x & 1 ? 0 : 4)) & 15 : (r[x / 8] >> (7 - (x & 7))) & 1;
                const unsigned char *e = pal + i * 4;
                c = (e + 3 <= d + n) ? 0xFF000000u | (uint32_t)e[2] << 16 | (uint32_t)e[1] << 8 | e[0] : 0xFF000000u;
            } else if (bpp == 24) c = 0xFF000000u | (uint32_t)r[x * 3 + 2] << 16 | (uint32_t)r[x * 3 + 1] << 8 | r[x * 3];
            else {
                uint32_t v = bpp == 16 ? (uint32_t)(r[x * 2] | r[x * 2 + 1] << 8) : (uint32_t)(r[x * 4] | r[x * 4 + 1] << 8 | r[x * 4 + 2] << 16 | (uint32_t)r[x * 4 + 3] << 24);
                uint32_t ch[4] = { mr, mg, mb, ma }, o[4] = { 0, 0, 0, 255 };
                for (int k = 0; k < 4; k++) {
                    if (!ch[k]) continue;
                    int sh = 0; while (!((ch[k] >> sh) & 1)) sh++;
                    uint32_t mx = ch[k] >> sh, val = (v & ch[k]) >> sh;
                    o[k] = mx ? val * 255 / mx : 0;
                }
                c = o[3] << 24 | o[0] << 16 | o[1] << 8 | o[2];
            }
            px[(size_t)y * w + x] = c;
        }
    }
    *pw = w; *ph = h;
    return px;
}
// GIF: первый кадр (LZW), палитра общая или своя, прозрачный цвет, через строку (interlace)
TB_API uint32_t *tb_gif(const unsigned char *d, size_t n, int *pw, int *ph, const char **why) {
    *why = "это не GIF";
    if (n < 13 || memcmp(d, "GIF8", 4) != 0) return 0;
    int w = d[6] | d[7] << 8, h = d[8] | d[9] << 8, fl = d[10];
    size_t at = 13;
    const unsigned char *gpal = 0; int gn = 0, trans = -1;
    if (fl & 0x80) { gn = 2 << (fl & 7); gpal = d + at; at += (size_t)gn * 3; }
    *why = "файл GIF испорчен";
    if (w <= 0 || h <= 0 || (long long)w * h > (1ll << 26)) return 0;
    while (at < n) {
        int b = d[at++];
        if (b == 0x21 && at + 1 < n) {
            int lab = d[at++];
            if (lab == 0xF9 && at + 5 < n && d[at] >= 4 && (d[at + 1] & 1)) trans = d[at + 4];
            while (at < n && d[at]) at += d[at] + 1;
            at++;
            continue;
        }
        if (b != 0x2C || at + 9 > n) break;
        int fx = d[at] | d[at + 1] << 8, fy = d[at + 2] | d[at + 3] << 8, fw = d[at + 4] | d[at + 5] << 8, fh = d[at + 6] | d[at + 7] << 8, ff = d[at + 8];
        at += 9;
        const unsigned char *pal = gpal; int pn = gn;
        if (ff & 0x80) { pn = 2 << (ff & 7); pal = d + at; at += (size_t)pn * 3; }
        if (!pal || at >= n) break;
        int mcs = d[at++];
        if (mcs < 2 || mcs > 8) break;
        // данные кусками → одна полоса
        size_t tot = 0, a2 = at;
        while (a2 < n && d[a2]) { tot += d[a2]; a2 += d[a2] + 1; }
        unsigned char *buf = malloc(tot + 4), *idx = calloc((size_t)fw * fh + 1, 1);
        uint16_t *pre = malloc(4096 * 2); unsigned char *suf = malloc(4096), *stk = malloc(4097);
        uint32_t *px = malloc((size_t)w * h * 4);
        if (!buf || !idx || !pre || !suf || !stk || !px) { free(buf); free(idx); free(pre); free(suf); free(stk); free(px); *why = "не хватило памяти"; return 0; }
        size_t k = 0; a2 = at;
        while (a2 < n && d[a2]) { size_t c = d[a2]; if (a2 + 1 + c > n) c = n - a2 - 1; memcpy(buf + k, d + a2 + 1, c); k += c; a2 += d[a2] + 1; }
        int clear = 1 << mcs, eoi = clear + 1, size = mcs + 1, next = clear + 2, old = -1, first = 0;
        size_t bitp = 0, out = 0, total = (size_t)fw * fh;
        for (int i = 0; i < clear; i++) { pre[i] = 0xFFFF; suf[i] = (unsigned char)i; }
        while (out < total && (bitp + size) <= k * 8) {
            int code = 0;
            for (int i = 0; i < size; i++, bitp++) code |= ((buf[bitp >> 3] >> (bitp & 7)) & 1) << i;
            if (code == clear) { size = mcs + 1; next = clear + 2; old = -1; continue; }
            if (code == eoi) break;
            int c = code, sp = 0;
            if (old < 0) { if (c >= clear) break; idx[out++] = (unsigned char)c; old = c; first = c; continue; }
            if (c >= next) { stk[sp++] = (unsigned char)first; c = old; }
            while (c >= clear && sp < 4096) { stk[sp++] = suf[c]; c = pre[c]; }
            stk[sp++] = (unsigned char)c; first = c;
            while (sp > 0 && out < total) idx[out++] = stk[--sp];
            if (next < 4096) { pre[next] = (uint16_t)old; suf[next] = (unsigned char)first; next++; if (next == (1 << size) && size < 12) size++; }
            old = code;
        }
        // фон — прозрачный; кадр на своё место
        for (size_t i = 0; i < (size_t)w * h; i++) px[i] = 0;
        for (int y = 0; y < fh; y++) {
            int sy = y;
            if (ff & 0x40) {                          // через строку: 0,8,16.. 4,12.. 2,6.. 1,3..
                int g1 = (fh + 7) / 8, g2 = (fh + 3) / 8, g3 = (fh + 1) / 4;
                if (y < g1) sy = y * 8; else if (y < g1 + g2) sy = (y - g1) * 8 + 4;
                else if (y < g1 + g2 + g3) sy = (y - g1 - g2) * 4 + 2; else sy = (y - g1 - g2 - g3) * 2 + 1;
            }
            for (int x = 0; x < fw; x++) {
                int c = idx[(size_t)y * fw + x], X = fx + x, Y = fy + sy;
                if (X >= w || Y >= h || c == trans || c >= pn) continue;
                px[(size_t)Y * w + X] = 0xFF000000u | (uint32_t)pal[c * 3] << 16 | (uint32_t)pal[c * 3 + 1] << 8 | pal[c * 3 + 2];
            }
        }
        free(buf); free(idx); free(pre); free(suf); free(stk);
        *pw = w; *ph = h;
        return px;
    }
    return 0;
}
// любой формат: по первым байтам
TB_API uint32_t *tb_image_decode(const unsigned char *d, size_t n, int *pw, int *ph, const char **why) {
    if (n >= 8 && d[0] == 137 && d[1] == 'P') return tb_png(d, n, pw, ph, why);
    if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8) return tb_jpeg(d, n, pw, ph, why);
    if (n >= 2 && d[0] == 'B' && d[1] == 'M') return tb_bmp(d, n, pw, ph, why);
    if (n >= 4 && !memcmp(d, "GIF8", 4)) return tb_gif(d, n, pw, ph, why);
    *why = "формат картинки не знаю (умею PNG, JPEG, BMP, GIF)";
    return 0;
}
// все картинки программы: точки подряд в одном большом массиве (его же видит видеокарта)
typedef struct { int w, h; uint32_t off; } tb_image;
TB_API tb_image *tb_imgs = 0;
TB_API int tb_nimg = 0, tb_img_dirty = 0;
TB_API uint32_t *tb_imgpx = 0;
TB_API size_t tb_imgpx_n = 0;
// картинка из байтов в памяти (PNG, JPEG, BMP, GIF) → номер картинки; -1 и tb_err — не вышло
TB_API long long tb_image_add(const unsigned char *d, size_t sz) {
    int w = 0, h = 0; const char *why = 0;
    uint32_t *px = tb_image_decode(d, sz, &w, &h, &why);
    if (!px) { tb_err = why; return -1; }
    size_t need = tb_imgpx_n + (size_t)w * h;
    if (need > 0xFFFFFFFFu) { free(px); tb_err = "слишком много картинок"; return -1; }
    uint32_t *all = realloc(tb_imgpx, need * 4);
    tb_image *list = realloc(tb_imgs, (size_t)(tb_nimg + 1) * sizeof(tb_image));
    if (all) tb_imgpx = all;
    if (list) tb_imgs = list;
    if (!all || !list) { free(px); tb_err = "не хватило памяти"; return -1; }
    memcpy(tb_imgpx + tb_imgpx_n, px, (size_t)w * h * 4);
    free(px);
    tb_imgs[tb_nimg].w = w; tb_imgs[tb_nimg].h = h; tb_imgs[tb_nimg].off = (uint32_t)tb_imgpx_n;
    tb_imgpx_n = need;
    tb_img_dirty = 1;
    return tb_nimg++;
}
TB_API long long tb_load_image(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { tb_err = "нет такого файла картинки"; return -1; }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *d = sz > 0 ? malloc((size_t)sz) : 0;
    if (!d || fread(d, 1, (size_t)sz, f) != (size_t)sz) { fclose(f); free(d); tb_err = "не могу прочитать файл картинки"; return -1; }
    fclose(f);
    long long r = tb_image_add(d, (size_t)sz);
    free(d);
    return r;
}
// image_from_mem(адрес, байт): картинка из памяти (файл прочитан со своего диска, пришёл по сети ...)
TB_API long long tb_image_from_mem(long long a, long long n, int line) {
    (void)line;
    if (!a || n <= 0) { tb_err = "пустая память"; return -1; }
    return tb_image_add((const unsigned char *)(uintptr_t)a, (size_t)n);
}
// image_scaled(картинка, w, h): новая картинка другого размера (уменьшение — среднее по площади,
// увеличение — ближайшая точка). Так фото с диска влезает в окно, значок — в свой квадрат.
TB_API long long tb_image_scaled(long long i, long long w, long long h) {
    if (i < 0 || i >= tb_nimg) { tb_err = "нет такой картинки"; return -1; }
    if (w < 1 || h < 1 || w * h > (1ll << 26)) { tb_err = "такой размер не годится"; return -1; }
    int sw = tb_imgs[i].w, sh = tb_imgs[i].h;
    size_t need = tb_imgpx_n + (size_t)w * h;
    if (need > 0xFFFFFFFFu) { tb_err = "слишком много картинок"; return -1; }
    uint32_t *all = realloc(tb_imgpx, need * 4);
    if (all) tb_imgpx = all;
    tb_image *list = realloc(tb_imgs, (size_t)(tb_nimg + 1) * sizeof(tb_image));
    if (list) tb_imgs = list;
    if (!all || !list) { tb_err = "не хватило памяти"; return -1; }
    const uint32_t *src = tb_imgpx + tb_imgs[i].off;
    uint32_t *dst = tb_imgpx + tb_imgpx_n;
    for (long long y = 0; y < h; y++) {
        int y0 = (int)(y * sh / h), y1 = (int)((y + 1) * sh / h);
        if (y1 <= y0) y1 = y0 + 1;
        for (long long x = 0; x < w; x++) {
            int x0 = (int)(x * sw / w), x1 = (int)((x + 1) * sw / w);
            if (x1 <= x0) x1 = x0 + 1;
            unsigned long long a = 0, r = 0, g = 0, b = 0, n = 0;
            for (int yy = y0; yy < y1; yy++)
                for (int xx = x0; xx < x1; xx++) {
                    uint32_t c = src[(size_t)yy * sw + xx];
                    a += c >> 24; r += c >> 16 & 255; g += c >> 8 & 255; b += c & 255; n++;
                }
            dst[(size_t)y * w + x] = (uint32_t)(a / n) << 24 | (uint32_t)(r / n) << 16 | (uint32_t)(g / n) << 8 | (uint32_t)(b / n);
        }
    }
    tb_imgs[tb_nimg].w = (int)w; tb_imgs[tb_nimg].h = (int)h; tb_imgs[tb_nimg].off = (uint32_t)tb_imgpx_n;
    tb_imgpx_n = need;
    tb_img_dirty = 1;
    return tb_nimg++;
}
// снимок кадра (что нарисовано сейчас) — новая картинка; потом draw_image рисует её за один раз
TB_API long long tb_screen_image(void) {
    TB_SCENE();
    if (!tb_px) { tb_err = "окно ещё не открыто"; return -1; }
    size_t n = (size_t)tb_gw * tb_gh, need = tb_imgpx_n + n;
    uint32_t *all = realloc(tb_imgpx, need * 4);
    if (all) tb_imgpx = all;
    tb_image *list = realloc(tb_imgs, (size_t)(tb_nimg + 1) * sizeof(tb_image));
    if (list) tb_imgs = list;
    if (!all || !list) return -1;
    for (size_t i = 0; i < n; i++) tb_imgpx[tb_imgpx_n + i] = tb_px[i] | 0xFF000000u;
    tb_imgs[tb_nimg].w = tb_gw; tb_imgs[tb_nimg].h = tb_gh; tb_imgs[tb_nimg].off = (uint32_t)tb_imgpx_n;
    tb_imgpx_n = need;
    tb_img_dirty = 1;
    return tb_nimg++;
}
TB_API long long tb_image_w(long long i) { return i >= 0 && i < tb_nimg ? tb_imgs[i].w : 0; }
TB_API long long tb_image_h(long long i) { return i >= 0 && i < tb_nimg ? tb_imgs[i].h : 0; }
// ---------- шрифты TTF: свой чтец (таблицы glyf, без чужих библиотек) ----------
// Буква рисуется на процессоре один раз в маленькую картинку с прозрачностью (сглаживание),
// дальше её рисуют и видеокарта, и процессор одинаково: точка = (цвет * a + фон * (255 - a)) / 255.
typedef struct { unsigned char *d; size_t n; uint32_t glyf, loca, hmtx, cmap; int upem, locfmt, nglyphs, nhm, asc, desc, cfmt; } tb_font_t;
TB_API tb_font_t *tb_fonts = 0;
TB_API int tb_nfonts = 0;
static unsigned tb_u16(const tb_font_t *f, size_t o) { return o + 2 <= f->n ? (unsigned)(f->d[o] << 8 | f->d[o + 1]) : 0; }
static int tb_s16(const tb_font_t *f, size_t o) { return (int16_t)tb_u16(f, o); }
static uint32_t tb_u32(const tb_font_t *f, size_t o) { return o + 4 <= f->n ? ((uint32_t)f->d[o] << 24 | (uint32_t)f->d[o + 1] << 16 | (uint32_t)f->d[o + 2] << 8 | f->d[o + 3]) : 0; }
static uint32_t tb_ttf_table(const tb_font_t *f, size_t base, const char *tag) {
    unsigned n = tb_u16(f, base + 4);
    for (unsigned i = 0; i < n; i++) {
        size_t e = base + 12 + 16 * (size_t)i;
        if (e + 16 <= f->n && memcmp(f->d + e, tag, 4) == 0) return tb_u32(f, e + 8);
    }
    return 0;
}
TB_API void tb_gpu_blend_probe(void);   // TB_GPU_CHECK: проба смешивания букв (ниже)
TB_API long long tb_load_font(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) { tb_err = tb_cat("нет такого файла шрифта: ", path); return -1; }
    fseek(fp, 0, SEEK_END); long sz = ftell(fp); fseek(fp, 0, SEEK_SET);
    unsigned char *d = sz > 12 ? malloc((size_t)sz) : 0;
    if (!d || fread(d, 1, (size_t)sz, fp) != (size_t)sz) { fclose(fp); free(d); tb_err = "не могу прочитать файл шрифта"; return -1; }
    fclose(fp);
    tb_font_t f = { d, (size_t)sz };
    size_t base = 0;
    if (memcmp(d, "ttcf", 4) == 0) base = tb_u32(&f, 12);   // сборник шрифтов (.ttc): берём первый
    uint32_t head = tb_ttf_table(&f, base, "head"), maxp = tb_ttf_table(&f, base, "maxp"), hhea = tb_ttf_table(&f, base, "hhea");
    f.glyf = tb_ttf_table(&f, base, "glyf"); f.loca = tb_ttf_table(&f, base, "loca");
    f.hmtx = tb_ttf_table(&f, base, "hmtx");
    uint32_t cmap = tb_ttf_table(&f, base, "cmap");
    if (!f.glyf || !f.loca) { free(d); tb_err = "этот шрифт не TrueType (контуры CFF/OTF пока не читаю): возьми .ttf"; return -1; }
    if (!head || !maxp || !hhea || !f.hmtx || !cmap) { free(d); tb_err = "шрифт сломан: нет нужных таблиц"; return -1; }
    f.upem = (int)tb_u16(&f, head + 18); f.locfmt = tb_s16(&f, head + 50);
    f.nglyphs = (int)tb_u16(&f, maxp + 4);
    f.asc = tb_s16(&f, hhea + 4); f.desc = tb_s16(&f, hhea + 6); f.nhm = (int)tb_u16(&f, hhea + 34);
    if (f.upem <= 0 || f.nhm <= 0 || f.asc - f.desc <= 0) { free(d); tb_err = "шрифт сломан: размеры"; return -1; }
    // буквы → номера глифов: Unicode-таблица формата 12 (все буквы) или 4 (до U+FFFF)
    unsigned nt = tb_u16(&f, cmap + 2);
    int best = 0;
    for (unsigned i = 0; i < nt; i++) {
        size_t e = cmap + 4 + 8 * (size_t)i;
        unsigned pid = tb_u16(&f, e), eid = tb_u16(&f, e + 2);
        uint32_t off = cmap + tb_u32(&f, e + 4);
        unsigned fmt = tb_u16(&f, off);
        int score = 0;
        if (fmt == 12 && (pid == 0 || (pid == 3 && eid == 10))) score = 3;
        else if (fmt == 4 && (pid == 0 || (pid == 3 && eid == 1))) score = 2;
        if (score > best) { best = score; f.cmap = off; f.cfmt = (int)fmt; }
    }
    if (!best) { free(d); tb_err = "в шрифте нет таблицы букв Unicode"; return -1; }
    tb_font_t *all = realloc(tb_fonts, (size_t)(tb_nfonts + 1) * sizeof(tb_font_t));
    if (!all) { free(d); tb_err = "не хватило памяти"; return -1; }
    tb_fonts = all;
    tb_fonts[tb_nfonts++] = f;
    tb_gpu_blend_probe();
    return tb_nfonts - 1;
}
static unsigned tb_ttf_glyph(const tb_font_t *f, unsigned u) {
    size_t c = f->cmap;
    if (f->cfmt == 12) {
        uint32_t n = tb_u32(f, c + 12);
        for (uint32_t lo = 0, hi = n; lo < hi;) {
            uint32_t mid = (lo + hi) / 2; size_t g = c + 16 + 12 * (size_t)mid;
            uint32_t a = tb_u32(f, g), b = tb_u32(f, g + 4);
            if (u < a) hi = mid; else if (u > b) lo = mid + 1; else return tb_u32(f, g + 8) + (u - a);
        }
        return 0;
    }
    if (u > 0xFFFF) return 0;
    unsigned segs = tb_u16(f, c + 6) / 2;
    size_t ends = c + 14, starts = ends + 2 * segs + 2, deltas = starts + 2 * segs, ranges = deltas + 2 * segs;
    for (unsigned i = 0; i < segs; i++) {
        if (u > tb_u16(f, ends + 2 * i)) continue;
        unsigned s = tb_u16(f, starts + 2 * i);
        if (u < s) return 0;
        unsigned delta = tb_u16(f, deltas + 2 * i), ro = tb_u16(f, ranges + 2 * i);
        if (ro == 0) return (u + delta) & 0xFFFF;
        unsigned g = tb_u16(f, ranges + 2 * i + ro + 2 * (u - s));
        return g ? (g + delta) & 0xFFFF : 0;
    }
    return 0;
}
static double tb_ttf_adv(const tb_font_t *f, unsigned g) {
    unsigned i = (int)g < f->nhm ? g : (unsigned)f->nhm - 1;
    return tb_u16(f, f->hmtx + 4 * (size_t)i);
}
static size_t tb_ttf_gpos(const tb_font_t *f, unsigned g, size_t *len) {
    if ((int)g >= f->nglyphs) { *len = 0; return 0; }
    size_t a, b;
    if (f->locfmt == 0) { a = 2 * (size_t)tb_u16(f, f->loca + 2 * g); b = 2 * (size_t)tb_u16(f, f->loca + 2 * g + 2); }
    else { a = tb_u32(f, f->loca + 4 * g); b = tb_u32(f, f->loca + 4 * g + 4); }
    *len = b > a ? b - a : 0;
    return f->glyf + a;
}
// контур буквы → отрезки (в точках экрана, y вниз); m — матрица шрифт → экран: x' = m0 x + m2 y + m4, y' = m1 x + m3 y + m5
typedef struct { float *e; int n, cap; } tb_edges;
static void tb_edge(tb_edges *E, double x0, double y0, double x1, double y1) {
    if (y0 == y1) return;
    if (E->n == E->cap) { E->cap = E->cap ? E->cap * 2 : 256; E->e = realloc(E->e, (size_t)E->cap * 4 * sizeof(float)); }
    float *p = E->e + 4 * E->n++;
    p[0] = (float)x0; p[1] = (float)y0; p[2] = (float)x1; p[3] = (float)y1;
}
static void tb_quad(tb_edges *E, double x0, double y0, double cx, double cy, double x1, double y1) {
    double dx = x0 - 2 * cx + x1, dy = y0 - 2 * cy + y1;
    int n = 1 + (int)sqrt(sqrt(dx * dx + dy * dy) * 4);
    if (n > 16) n = 16;
    double px = x0, py = y0;
    for (int i = 1; i <= n; i++) {
        double t = (double)i / n, u = 1 - t;
        double qx = u * u * x0 + 2 * u * t * cx + t * t * x1, qy = u * u * y0 + 2 * u * t * cy + t * t * y1;
        tb_edge(E, px, py, qx, qy);
        px = qx; py = qy;
    }
}
static void tb_ttf_outline(const tb_font_t *f, unsigned g, const double *m, tb_edges *E, int depth) {
    size_t len, o = tb_ttf_gpos(f, g, &len);
    if (len < 10 || depth > 8) return;
    int nc = tb_s16(f, o);
    if (nc < 0) {   // составная буква (ё = е + точки): части со своим сдвигом и масштабом
        size_t p = o + 10;
        for (;;) {
            unsigned fl = tb_u16(f, p), sub = tb_u16(f, p + 2);
            p += 4;
            double dx = 0, dy = 0;
            if (fl & 1) { if (fl & 2) { dx = tb_s16(f, p); dy = tb_s16(f, p + 2); } p += 4; }
            else { if (fl & 2) { dx = (int8_t)f->d[p]; dy = (int8_t)f->d[p + 1]; } p += 2; }
            double a = 1, b = 0, c = 0, dd = 1;
            if (fl & 8) { a = dd = tb_s16(f, p) / 16384.0; p += 2; }
            else if (fl & 0x40) { a = tb_s16(f, p) / 16384.0; dd = tb_s16(f, p + 2) / 16384.0; p += 4; }
            else if (fl & 0x80) { a = tb_s16(f, p) / 16384.0; b = tb_s16(f, p + 2) / 16384.0; c = tb_s16(f, p + 4) / 16384.0; dd = tb_s16(f, p + 6) / 16384.0; p += 8; }
            double mm[6] = { m[0] * a + m[2] * b, m[1] * a + m[3] * b, m[0] * c + m[2] * dd, m[1] * c + m[3] * dd,
                             m[0] * dx + m[2] * dy + m[4], m[1] * dx + m[3] * dy + m[5] };
            tb_ttf_outline(f, sub, mm, E, depth + 1);
            if (!(fl & 0x20) || p >= f->n) break;
        }
        return;
    }
    size_t ends = o + 10;
    int npts = nc > 0 ? (int)tb_u16(f, ends + 2 * (size_t)(nc - 1)) + 1 : 0;
    if (npts <= 0 || npts > 20000) return;
    size_t p = ends + 2 * (size_t)nc;
    p += 2 + tb_u16(f, p);   // пропускаем команды подсказок (hinting)
    unsigned char *fl = malloc((size_t)npts);
    double *xy = malloc((size_t)npts * 2 * sizeof(double));
    for (int i = 0; i < npts && p < f->n;) {
        unsigned char v = f->d[p++];
        int rep = 1;
        if (v & 8) rep += p < f->n ? f->d[p++] : 0;
        while (rep-- > 0 && i < npts) fl[i++] = v;
    }
    int x = 0;
    for (int i = 0; i < npts; i++) {
        if (fl[i] & 2) { int v = p < f->n ? f->d[p++] : 0; x += (fl[i] & 16) ? v : -v; }
        else if (!(fl[i] & 16)) { x += tb_s16(f, p); p += 2; }
        xy[2 * i] = x;
    }
    int y = 0;
    for (int i = 0; i < npts; i++) {
        if (fl[i] & 4) { int v = p < f->n ? f->d[p++] : 0; y += (fl[i] & 32) ? v : -v; }
        else if (!(fl[i] & 32)) { y += tb_s16(f, p); p += 2; }
        xy[2 * i + 1] = y;
    }
    for (int i = 0; i < npts; i++) {
        double X = xy[2 * i], Y = xy[2 * i + 1];
        xy[2 * i] = m[0] * X + m[2] * Y + m[4];
        xy[2 * i + 1] = m[1] * X + m[3] * Y + m[5];
    }
    int start = 0;
    for (int c = 0; c < nc; c++) {
        int end = (int)tb_u16(f, ends + 2 * (size_t)c);
        if (end >= npts || end < start) break;
        int n = end - start + 1;
        // начинаем с точки на контуре (если такой нет — с середины между первыми двумя)
        int first = -1;
        for (int k = 0; k < n; k++) if (fl[start + k] & 1) { first = k; break; }
        double sx, sy;
        if (first >= 0) { sx = xy[2 * (start + first)]; sy = xy[2 * (start + first) + 1]; }
        else { first = 0; sx = (xy[2 * start] + xy[2 * (start + 1 < end ? start + 1 : start)]) / 2; sy = (xy[2 * start + 1] + xy[2 * (start + 1 < end ? start + 1 : start) + 1]) / 2; }
        double px = sx, py = sy, cx = 0, cy = 0;
        int have_c = 0;
        for (int k = 1; k <= n; k++) {
            int i = start + (first + k) % n;
            double X = xy[2 * i], Y = xy[2 * i + 1];
            if (fl[i] & 1) {
                if (have_c) tb_quad(E, px, py, cx, cy, X, Y); else tb_edge(E, px, py, X, Y);
                px = X; py = Y; have_c = 0;
            } else {
                if (have_c) {   // две точки-«магнита» подряд: между ними — точка на контуре
                    double mx = (cx + X) / 2, my = (cy + Y) / 2;
                    tb_quad(E, px, py, cx, cy, mx, my);
                    px = mx; py = my;
                }
                cx = X; cy = Y; have_c = 1;
            }
        }
        if (have_c) tb_quad(E, px, py, cx, cy, sx, sy); else tb_edge(E, px, py, sx, sy);
        start = end + 1;
    }
    free(fl); free(xy);
}
// закраска с сглаживанием: каждая сторона добавляет в клетки, сколько площади под ней (как font-rs)
static void tb_raster(const tb_edges *E, int w, int h, float *acc) {
    for (int k = 0; k < E->n; k++) {
        const float *e = E->e + 4 * k;
        double x0 = e[0], y0 = e[1], x1 = e[2], y1 = e[3], dir = 1;
        if (y0 > y1) { double t; t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; dir = -1; }
        double dxdy = (x1 - x0) / (y1 - y0), x = x0;
        if (y0 < 0) { x -= y0 * dxdy; y0 = 0; }
        if (y1 > h) y1 = h;
        for (int yi = (int)floor(y0); yi < h && yi < y1; yi++) {
            double ya = yi > y0 ? yi : y0, yb = yi + 1 < y1 ? yi + 1 : y1, dy = yb - ya;
            if (dy <= 0) continue;
            double xn = x + dxdy * dy, d = dy * dir;
            double xa = x < xn ? x : xn, xb = x < xn ? xn : x;
            if (xa < 0) xa = 0;
            if (xb < 0) xb = 0;
            float *row = acc + (size_t)yi * (w + 2);
            int xai = (int)floor(xa), xbc = (int)ceil(xb);
            if (xai > w) xai = w;
            if (xbc > w + 1) xbc = w + 1;
            if (xbc <= xai + 1) {
                double xm = 0.5 * (x + xn) - xai;
                if (xm < 0) xm = 0;
                if (xm > 1) xm = 1;
                row[xai] += (float)(d - d * xm);
                row[xai + 1] += (float)(d * xm);
            } else {
                double s = 1 / (xb - xa), xaf = xa - xai, a0 = 0.5 * s * (1 - xaf) * (1 - xaf);
                double xbf = xb - xbc + 1, am = 0.5 * s * xbf * xbf;
                row[xai] += (float)(d * a0);
                if (xbc == xai + 2) row[xai + 1] += (float)(d * (1 - a0 - am));
                else {
                    double a1 = s * (1.5 - xaf);
                    row[xai + 1] += (float)(d * (a1 - a0));
                    for (int xi = xai + 2; xi < xbc - 1; xi++) row[xi] += (float)(d * s);
                    double a2 = a1 + (xbc - xai - 3) * s;
                    row[xbc - 1] += (float)(d * (1 - a2 - am));
                }
                row[xbc] += (float)(d * am);
            }
            x = xn;
        }
    }
}
// готовые буквы: шрифт + глиф + размер + цвет → картинка с прозрачностью и где её ставить
typedef struct { int font, glyph, size; uint32_t color; int img, left, top, used; } tb_gcache;
TB_API tb_gcache *tb_gc = 0;
TB_API int tb_gc_cap = 0, tb_gc_n = 0;
static tb_gcache *tb_glyph_img(int fi, unsigned g, int size, uint32_t color) {
    if (tb_gc_n * 2 >= tb_gc_cap) {   // таблица заполнилась наполовину: вдвое больше
        int cap = tb_gc_cap ? tb_gc_cap * 2 : 1024;
        tb_gcache *nt = calloc((size_t)cap, sizeof(tb_gcache));
        for (int i = 0; i < tb_gc_cap; i++) if (tb_gc[i].used) {
            unsigned hh = ((unsigned)tb_gc[i].font * 31u + (unsigned)tb_gc[i].glyph * 2654435761u + (unsigned)tb_gc[i].size * 40503u + tb_gc[i].color * 97u) & (unsigned)(cap - 1);
            while (nt[hh].used) hh = (hh + 1) & (unsigned)(cap - 1);
            nt[hh] = tb_gc[i];
        }
        free(tb_gc); tb_gc = nt; tb_gc_cap = cap;
    }
    unsigned hh = ((unsigned)fi * 31u + g * 2654435761u + (unsigned)size * 40503u + color * 97u) & (unsigned)(tb_gc_cap - 1);
    while (tb_gc[hh].used) {
        tb_gcache *c = &tb_gc[hh];
        if (c->font == fi && c->glyph == (int)g && c->size == size && c->color == color) return c;
        hh = (hh + 1) & (unsigned)(tb_gc_cap - 1);
    }
    tb_gcache *c = &tb_gc[hh];
    c->used = 1; c->font = fi; c->glyph = (int)g; c->size = size; c->color = color; c->img = -1;
    tb_gc_n++;
    const tb_font_t *f = &tb_fonts[fi];
    size_t len, o = tb_ttf_gpos(f, g, &len);
    if (len < 10) return c;   // пробел: рисовать нечего
    double s = (double)size / f->upem;
    int left = (int)floor(tb_s16(f, o + 2) * s) - 1, right = (int)ceil(tb_s16(f, o + 6) * s) + 1;
    int top = (int)floor(-tb_s16(f, o + 8) * s) - 1, bottom = (int)ceil(-tb_s16(f, o + 4) * s) + 1;
    int w = right - left, h = bottom - top;
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) return c;
    double m[6] = { s, 0, 0, -s, -left, -top };
    tb_edges E = { 0 };
    tb_ttf_outline(f, g, m, &E, 0);
    float *acc = calloc((size_t)(w + 2) * (h + 1), sizeof(float));
    tb_raster(&E, w, h, acc);
    free(E.e);
    size_t need = tb_imgpx_n + (size_t)w * h;
    uint32_t *all = realloc(tb_imgpx, need * 4);
    tb_image *list = realloc(tb_imgs, (size_t)(tb_nimg + 1) * sizeof(tb_image));
    if (all) tb_imgpx = all;
    if (list) tb_imgs = list;
    if (!all || !list) { free(acc); return c; }
    uint32_t *px = tb_imgpx + tb_imgpx_n;
    for (int j = 0; j < h; j++) {
        float sum = 0;
        const float *row = acc + (size_t)j * (w + 2);
        for (int i = 0; i < w; i++) {
            sum += row[i];
            float a = sum < 0 ? -sum : sum;
            int ai = a >= 1 ? 255 : (int)(a * 255 + 0.5f);
            px[j * w + i] = ((uint32_t)ai << 24) | (color & 0xFFFFFF);
        }
    }
    free(acc);
    tb_imgs[tb_nimg].w = w; tb_imgs[tb_nimg].h = h; tb_imgs[tb_nimg].off = (uint32_t)tb_imgpx_n;
    tb_imgpx_n = need;
    tb_img_dirty = 1;
    c->img = tb_nimg++; c->left = left; c->top = top;
    return c;
}
// высота строки — size * 5 / 4; линия букв — так, чтобы верх и низ шрифта легли в эту строку
static int tb_font_base(const tb_font_t *f, long long size) {
    double lh = size * 5 / 4.0;
    return (int)floor(lh * f->asc / (f->asc - f->desc) + 0.5);
}
static unsigned tb_utf8_next(const unsigned char **pp) {
    const unsigned char *p = *pp;
    unsigned u = *p++;
    if (u >= 0x80) {
        int more = u >= 0xF0 ? 3 : u >= 0xE0 ? 2 : u >= 0xC0 ? 1 : 0;
        u &= 0x3F >> more;
        while (more-- > 0 && (*p & 0xC0) == 0x80) u = (u << 6) | (*p++ & 0x3F);
    }
    *pp = p;
    return u;
}
TB_API long long tb_text_width(long long fi, const char *s, long long size) {
    if (fi < 0 || fi >= tb_nfonts || size <= 0) return 0;
    const tb_font_t *f = &tb_fonts[fi];
    double scale = (double)size / f->upem, pen = 0, best = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        unsigned u = tb_utf8_next(&p);
        if (u == '\n') { if (pen > best) best = pen; pen = 0; continue; }
        pen += tb_ttf_adv(f, tb_ttf_glyph(f, u)) * scale;
    }
    if (pen > best) best = pen;
    return (long long)floor(best + 0.5);
}
TB_API void tb_draw_image_a(long long id, long long x, long long y);
TB_API void tb_draw_font(long long fi, long long x, long long y, const char *s, long long size, long long c) {
    if (!tb_px || fi < 0 || fi >= tb_nfonts || size <= 0 || size > 1000) return;
    const tb_font_t *f = &tb_fonts[fi];
    double scale = (double)size / f->upem, pen = 0;
    long long base = y + tb_font_base(f, size), lh = size * 5 / 4;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        unsigned u = tb_utf8_next(&p);
        if (u == '\n') { pen = 0; base += lh; continue; }
        unsigned g = tb_ttf_glyph(f, u);
        long long gx = x + (long long)floor(pen + 0.5);
        pen += tb_ttf_adv(f, g) * scale;
        if (u == ' ' || gx >= tb_gw || base - 2 * size > tb_gh) continue;
        tb_gcache *gc = tb_glyph_img((int)fi, g, (int)size, (uint32_t)c & 0xFFFFFF);
        if (gc->img >= 0) tb_draw_image_a(gc->img, gx + gc->left, base + gc->top);
    }
}
// ---------- рисование на видеокарте (GPU) ----------
// Кадр не рисуется точками на процессоре: каждая фигура записывается как «экземпляр»
// (прямоугольник, круг или буква), а видеокарта рисует их все разом — по тем же правилам
// точек, что и процессор (tb_draw_* ниже). Mac — Metal, Linux и Windows — Vulkan.
// Если видеокарты нет (нет драйвера Vulkan, нет экрана) — рисуем как раньше, на процессоре.
//   TB_GPU=0        — всегда на процессоре
//   TB_GPU_CHECK=1  — рисовать и там и там и сверять каждый кадр точка в точку
//   TB_GPU_INFO=1   — сказать, чем рисуем
// обрезка 2D (clip): прямоугольник, вне которого 2D не рисуется. Клипы вкладываются стопкой: новый —
// пересечение с прежним, clip_end возвращает прежний. Каждый кадр (window_alive) и clear_window стопка пустая.
// 3D (сетки, шейдеры экрана) обрезку не слушает. Границы TB_KX0..TB_KX1 (x1, y1 — не включая), всегда внутри окна
enum { TB_CLIP_MAX = 64 };
TB_API long long tb_kx0 = 0, tb_ky0 = 0, tb_kx1 = 1LL << 40, tb_ky1 = 1LL << 40;
TB_API long long tb_ks[TB_CLIP_MAX][9];
TB_API int tb_kn = 0, tb_kover = 0;   // клипов в стопке; сверх TB_CLIP_MAX (их прежнее не помним)
// скруглённая обрезка (clip_round): углы прямоугольника krx0..krx1, kry0..kry1 срезаны по кругу радиуса kr
// (сглаженно, та же формула, что у draw_round); kr = 0 — углов нет. Вложенная обрезка наследует скругление.
// На видеокарте скругление — постоянные шейдера: при смене в фигуры кладётся метка (m = 9), tb_gpu_flush
// передаёт новое скругление шейдеру. tb_krec — что уже записано метками, tb_kstart — каким было в начале набора
TB_API long long tb_krx0 = 0, tb_kry0 = 0, tb_krx1 = 0, tb_kry1 = 0, tb_kr = 0;
TB_API int32_t tb_krec[5] = { 0 }, tb_kstart[5] = { 0 }, tb_kcur[5] = { 0 };
TB_API void tb_gpu_kmark(void);
#define TB_KX0 tb_kx0
#define TB_KY0 tb_ky0
#define TB_KX1 (tb_kx1 < tb_gw ? tb_kx1 : (long long)tb_gw)
#define TB_KY1 (tb_ky1 < tb_gh ? tb_ky1 : (long long)tb_gh)
TB_API void tb_clip(long long x, long long y, long long w, long long h) {
    if (tb_kn < TB_CLIP_MAX) {
        long long *k = tb_ks[tb_kn++];
        k[0] = tb_kx0; k[1] = tb_ky0; k[2] = tb_kx1; k[3] = tb_ky1; k[4] = tb_krx0; k[5] = tb_kry0; k[6] = tb_krx1; k[7] = tb_kry1; k[8] = tb_kr;
    }
    else tb_kover++;
    if (w < 0) w = 0;
    if (h < 0) h = 0;
    if (x > tb_kx0) tb_kx0 = x;
    if (y > tb_ky0) tb_ky0 = y;
    if (x + w < tb_kx1) tb_kx1 = x + w;
    if (y + h < tb_ky1) tb_ky1 = y + h;
    if (tb_kx1 < tb_kx0) tb_kx1 = tb_kx0;
    if (tb_ky1 < tb_ky0) tb_ky1 = tb_ky0;
}
// clip_round(x, y, w, h, r): обрезка, как clip_rect, и углы срезаны по кругу радиуса r (≤ 255, ≤ половины стороны)
TB_API void tb_clip_round(long long x, long long y, long long w, long long h, long long r) {
    tb_clip(x, y, w, h);
    if (w < 0) w = 0;
    if (h < 0) h = 0;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r > 255) r = 255;
    if (r > 0) { tb_krx0 = x; tb_kry0 = y; tb_krx1 = x + w; tb_kry1 = y + h; tb_kr = r; tb_gpu_kmark(); }
}
TB_API void tb_clip_end(void) {
    if (tb_kover > 0) { tb_kover--; return; }
    if (tb_kn == 0) return;
    long long *k = tb_ks[--tb_kn];
    tb_kx0 = k[0]; tb_ky0 = k[1]; tb_kx1 = k[2]; tb_ky1 = k[3]; tb_krx0 = k[4]; tb_kry0 = k[5]; tb_krx1 = k[6]; tb_kry1 = k[7]; tb_kr = k[8];
    tb_gpu_kmark();
}
TB_API void tb_clip_reset(void) {
    tb_kn = tb_kover = 0; tb_kx0 = tb_ky0 = 0; tb_kx1 = tb_ky1 = 1LL << 40;
    tb_krx0 = tb_kry0 = tb_krx1 = tb_kry1 = tb_kr = 0;
    tb_gpu_kmark();
}
typedef struct { int32_t x0, y0, x1, y1, ox, oy; uint32_t c, m; } tb_ginst;   // 32 байта
enum { TB_GI_CAP = 65536 };
TB_API int tb_gpu_on = 0, tb_gpu_check = 0, tb_gpu_first = 1;
TB_API tb_ginst *tb_gi = 0;            // память экземпляров (видна видеокарте)
TB_API int tb_gin = 0;
// 3D: глубина. У треугольника сетки своя «плоскость глубины» A, B, C (целые числа, см. tb_tri3_depth);
// она лежит в tb_gplane[набор * TB_GI_CAP + номер фигуры], а в m — 2 | (это место << 2)
typedef struct { uint32_t a, b, c, pad; } tb_gplane_t;
TB_API tb_gplane_t *tb_gplane = 0;
// 3D с картинкой (mesh_image): у треугольника ещё запись текстуры — плоскости u·W и v·W (по 64 бита)
// и сама картинка; номер записи — в pad его плоскости глубины, а в m ещё бит 29
typedef struct { int64_t au, bu, cu, av, bv, cv; uint32_t off, w, h, pad; } tb_gtex_t;   // 64 байта
enum { TB_GT_CAP = 16384 };
TB_API tb_gtex_t *tb_gtex = 0;
TB_API int tb_gtn = 0, tb_gpu_tex = 0;   // записей в текущем наборе; видеокарта умеет картинки на сетках
// «новые» треугольники 3D (свет по углам, тени, туман, прозрачность — см. tb_lit_px): у каждого запись — W трёх углов,
// флаги (1 — тени, 2 — туман, прозрачность << 8), по 12 чисел на угол (значение × W), туман, картинка, карта теней.
// Номер записи — в pad плоскости глубины, а в m — бит 28 (и бит 27 у прозрачного)
typedef struct { int32_t w[3], flags; int32_t v[3][12]; int32_t fogc, fogn, fogf, tex, smn, smbase, pad0, pad1; } tb_glit_t;   // 192 байта
enum { TB_GL_CAP = 16384, TB_LV = 11, TB_SM_N = 1024 };
TB_API tb_glit_t *tb_glit = 0;           // записи всех наборов (видны видеокарте; появляются при первом таком треугольнике)
TB_API int tb_gln = 0, tb_gpu_lit = 0;   // записей в текущем наборе; видеокарта умеет такие треугольники
TB_API void tb_gpu_lit_mem(int shadow);  // своя у каждой системы: память записей (0) или карт теней (1)
TB_API void tb_gpu_tril(const long long *t, long long c, const uint32_t *pl, const tb_glit_t *L, const tb_gtex_t *tx);
TB_API int tb_gzclr = 1;               // видеокарта: в начале кадра стереть глубину
TB_API int tb_zclr = 1;                // процессор: то же для tb_zb
TB_API uint32_t *tb_zb = 0;            // процессор: глубина каждой точки
TB_API long long tb_zb_n = 0;
// 3D на видеокарте: сетка один раз ложится в память видеокарты (tb_mesh_pack), а на каждый draw_mesh
// пишется только запись: 3 строки по 4 целых — поворот (камера × поворот сетки) × 2^30 и сдвиг × 4096.
// В пачке фигур это одна особая фигура m = 3: x0 — сетка, y0 — какие грани не видны, x1 — первая запись,
// y1 — сколько записей подряд. Углы, экран и глубину считает видеокарта (tb3.vert) целыми числами —
// той же формулой, что процессор (tb_m3_corner): кадры совпадают точка в точку
typedef struct { int32_t r[16]; } tb_grec;   // 4 строки: поворот × 2^30 и сдвиг × 4096 (3), свет в сетке (x, y, z × 2^14, фон × 256; фон -1 — без света)
enum { TB_GR_CAP = 65536 };
TB_API tb_grec *tb_grec_p = 0;         // записи всех наборов подряд (видны видеокарте)
TB_API int tb_grn = 0;                 // сколько записей в текущем наборе
TB_API int tb_gpu_mesh = 0;            // 1: видеокарта умеет считать сетки сама (конвейер собрался)
TB_API int tb_mesh_gdirty = 1;         // сетки поменялись: перед рисованием залить заново
TB_API long long tb_gbatch = 1;        // номер текущей пачки (растёт после каждой отдачи видеокарте)
typedef struct { float size[2]; int32_t tbase, ntri, rbase, f, gw, gh, cull; } tb_gpc;   // постоянные шейдера сеток
TB_API long long tb_mesh_pack(int32_t *dst);   // все сетки подряд для видеокарты (dst = 0: только размер)
TB_API void tb_mesh_gpc(const tb_ginst *g, int slot, tb_gpc *pc);   // постоянные для фигуры m = 3
// TB_GSLOTS наборов памяти по кругу: пока видеокарта рисует один кадр, программа уже пишет следующий
enum { TB_GSLOTS = 3 };
TB_API int tb_gslot = 0;
TB_API uint32_t *tb_gpu_back = 0;      // TB_GPU_CHECK: кадр, прочитанный обратно с видеокарты
TB_API long long tb_gpu_frames = 0, tb_gpu_bad = 0, tb_gpu_shskip = 0;
TB_API void tb_gpu_flush(int present);   // своя у каждой системы: Metal или Vulkan
TB_API void tb_gpu_vsync(void);          // включить или выключить ожидание экрана (tb_gpu_nosync)
TB_API int tb_gpu_nosync = 0;
TB_API int tb_gpu_resize(int ow, int oh);   // окно поменяло размер
// окно можно тянуть мышью, если программа спросила его размер (window_w, window_h)
TB_API int tb_resizable = 0, tb_new_w = 0, tb_new_h = 0;
// несколько окон (1.3): номер текущего окна, сколько мест занято, ручка каждого окна в системе
#define TB_WMAX 16
TB_API int tb_wcur = 0, tb_wn = 0;
TB_API uintptr_t tb_whand[TB_WMAX];
TB_API int tb_wfind(uintptr_t h);
TB_API void tb_wswitch(int i);
TB_API void tb_wmark_closed(int i);
// полный экран и мышь для шутера (1.3): сдвиг мыши с прошлого mouse_dx/mouse_dy, мышь захвачена
TB_API double tb_mdx = 0, tb_mdy = 0;
TB_API int tb_mlock = 0, tb_mseen = 0, tb_mwarp = 0, tb_cursor_prog = 0;
TB_API void tb_gfx_fullscreen(int on);   // свои у каждой системы
// меню в строке системы (1.3): Mac — верхняя строка экрана, Windows — полоса меню окна, Linux — нет
#define TB_MENU_MAX 256
TB_API int tb_menu_hit = 0, tb_menu_n = 0;   // hit: номер выбранного пункта + 1 (0 — ничего)
TB_API int tb_gfx_menu_add(int id, const char *top, const char *item, const char *key, int mods);
TB_API int tb_gfx_menu_native(void);
// команды правки текста от системы (1.3): Mac сам решает, что значит клавиша (Option+← — moveWordLeft:)
TB_API char tb_tkeys[2048];
TB_API int tb_ntkeys = 0, tb_tkeys_on = 0;   // on: система присылает команды (Mac)
TB_API void tb_tkeys_add(const char *name) {
    size_t n = strlen(name);
    if (!n || !strcmp(name, "noop:") || tb_ntkeys + (int)n + 2 >= (int)sizeof tb_tkeys) return;
    if (tb_ntkeys) tb_tkeys[tb_ntkeys++] = ' ';
    memcpy(tb_tkeys + tb_ntkeys, name, n);
    tb_ntkeys += (int)n;
}
TB_API void tb_gfx_lock(int on);
// мышь в точке (x, y) окна: копим сдвиг. Захвачена — меряем от середины окна, мышь потом вернётся туда
TB_API void tb_mouse_at(int x, int y) {
    if (tb_mlock) {
        int cx = tb_gw / 2, cy = tb_gh / 2;
        if (x == cx && y == cy) return;
        tb_mdx += x - cx; tb_mdy += y - cy; tb_mwarp = 1;
        return;
    }
    if (tb_mseen) { tb_mdx += x - tb_mx; tb_mdy += y - tb_my; }
    tb_mseen = 1; tb_mx = x; tb_my = y;
}
TB_API int tb_sharp = 0;       // window_sharp(): окно в настоящих точках экрана
TB_API double tb_sc = 1;        // во сколько раз точек больше (Retina — 2)
TB_API void tb_gfx_resizable(void);   // свои у каждой системы
TB_API void tb_gfx_reimage(void);            // 1: не ждать обновления экрана (set_fps(0), TB_FPS_FREE=1)
TB_API int tb_gpu_want(void) {
    const char *e = getenv("TB_GPU");
    tb_gpu_check = getenv("TB_GPU_CHECK") != 0 && getenv("TB_GPU_CHECK")[0] == '1';
    if (getenv("TB_FPS_FREE")) tb_gpu_nosync = 1;
    return !(e && e[0] == '0');
}
TB_API void tb_gpu_say(const char *what) {
    const char *e = getenv("TB_GPU_INFO");
    if ((e && e[0] == '1') || tb_gpu_check) fprintf(stderr, tb_tr("окно: рисует %s\n"), what);
}
TB_API void tb_gpu_report(void) {
    fprintf(stderr, tb_tr("TB_GPU_CHECK: кадров %lld, разошлось %lld\n"), tb_gpu_frames, tb_gpu_bad);
    if (tb_gpu_shskip) fprintf(stderr, tb_tr("TB_GPU_CHECK: кадров со своими шейдерами (не сверялись): %lld\n"), tb_gpu_shskip);
}
// ---- gpu func (1.3): шейдеры программы — их собрал компилятор Tachbit из gpu func ----
// У каждого: имя, вид (0 — углы, 1 — точка), функция для процессора, SPIR-V, имена настроек по порядку.
// Metal берёт все шейдеры из одного текста tb_sh_msl. Сетка со своим шейдером рисуется обычными
// дробными числами (не точка в точку с процессором): в пачке это фигура m = 7 — x0 номер записи,
// y0 шейдер углов, x1 шейдер точки, y1 сколько углов; углы сетки лежат в своём буфере видеокарты
// R — своя запись draw_mesh (лампы, картинки, тени), T — точки всех картинок (tb_imgpx), S — карты теней (tb_shm)
typedef void (*tb_shfn)(const float *R, const uint32_t *T, const uint32_t *S, float *io);
// Вид 2 — шейдер экрана (screen_shader): функция (io, кадр, глубина), в пачке фигура m = 8 — x0 номер записи, x1 шейдер;
// вид 3 — вершины для экрана (один треугольник на всё окно). sv — настройки шейдера экрана (screen_set)
typedef void (*tb_scrfn)(const float *R, const uint32_t *T, const uint32_t *S, float *io, const uint32_t *scr, const float *scz);
typedef struct { const char *name; int stage; tb_shfn fn; const uint32_t *spv; size_t bytes; int nsets; char sets[8][32]; float sv[8]; } tb_shader_t;
enum { TB_SH_MAX = 64, TB_SHR_CAP = 4096, TB_SHR_N = 224, TB_SHB_CAP = 12 * 32768 };   // TB_SHB_CAP — числа матриц костей на набор
TB_API tb_shader_t tb_shaders[TB_SH_MAX];
TB_API int tb_nshaders = 0;
TB_API const char *tb_sh_msl = 0;
TB_API float *tb_shrecs = 0;          // записи текущего набора: TB_SHR_N чисел на draw_mesh
TB_API int tb_shrn = 0;            // сколько записей в текущем наборе
TB_API float *tb_shbones = 0;      // матрицы костей текущего набора (после всех записей в том же буфере)
TB_API long long tb_shbn = 0, tb_shbase = 0;   // сколько чисел занято; где они начинаются в буфере (номер числа)
#define TB_SHB_AT(map) do { tb_shbase = (long long)TB_SHR_N * TB_SHR_CAP * TB_GSLOTS + (long long)tb_gslot * TB_SHB_CAP; tb_shbones = (map) + tb_shbase; tb_shbn = 0; } while (0)
TB_API int tb_sh_frame = 0;        // в кадре была сетка со своим шейдером: TB_GPU_CHECK кадр не сверяет
TB_API void tb_sh_lib(const char *msl) { tb_sh_msl = msl; }
// gpu_value("scene", x, y, z): помощник gpu func (три dec → dec) на процессоре — например, чтобы из формул SDF
// построить сетку и сохранить модель. Видеокарта не нужна: компилятор пишет C-версию каждой gpu func
typedef float (*tb_gvfn)(float, float, float);
TB_API struct { const char *name; tb_gvfn fn; } tb_gvals[256];
TB_API int tb_ngvals = 0;
TB_API void tb_gv_reg(const char *name, tb_gvfn fn) { if (tb_ngvals < 256) { tb_gvals[tb_ngvals].name = name; tb_gvals[tb_ngvals].fn = fn; tb_ngvals++; } }
TB_API double tb_gpu_value(const char *name, double x, double y, double z) {
    static int last = -1;
    if (last < 0 || last >= tb_ngvals || strcmp(tb_gvals[last].name, name) != 0) {
        last = -1;
        for (int i = 0; i < tb_ngvals; i++) if (strcmp(tb_gvals[i].name, name) == 0) { last = i; break; }
        if (last < 0) { fprintf(stderr, tb_tr("gpu_value: нет gpu func %s(x: dec, y: dec, z: dec) gives d: dec\n"), name); exit(1); }
    }
    return tb_gvals[last].fn((float)x, (float)y, (float)z);
}
TB_API void tb_sh_reg(const char *name, int stage, tb_shfn fn, const uint32_t *spv, size_t bytes, const char *sets) {
    if (tb_nshaders == TB_SH_MAX) return;
    tb_shader_t *s = &tb_shaders[tb_nshaders++];
    memset(s, 0, sizeof *s);
    s->name = name; s->stage = stage; s->fn = fn; s->spv = spv; s->bytes = bytes;
    for (const char *p = sets; *p && s->nsets < 8;) {
        int n = 0;
        while (p[n] && p[n] != ',') n++;
        int k = n > 31 ? 31 : n;
        memcpy(s->sets[s->nsets], p, (size_t)k);
        s->sets[s->nsets][k] = 0;
        s->nsets++;
        p += n;
        if (*p == ',') p++;
    }
}
TB_API int tb_sh_find(const char *name, int stage) {
    for (int i = 0; i < tb_nshaders; i++) if (tb_shaders[i].stage == stage && strcmp(tb_shaders[i].name, name) == 0) return i;
    return -1;
}
// свои у каждой системы: готова ли видеокарта; углы сетки в её буфер (старый отдаётся); фигура m = 7 в пачку
TB_API int tb_gpu_sh_ready(void);
TB_API void *tb_gpu_sh_vbuf(void *old, const float *v, long long nfloats);
TB_API void tb_gpu_sh_add(void *vb, int cs, int ps, long long nverts, int nowrite);   // nowrite: глубину не писать (прозрачная сетка)
TB_API int tb_gpu_scr_ready(void);
// ---- тени для gpu func: карта солнца (1024 × 1024) и кубы ламп (6 × 256 × 256, до 4 ламп) по 16 бит —
// две глубины в слове; у каждого набора видеокарты свои (прошлые кадры ещё рисуются). Начало — число 207 записи
enum { TB_LSM_N = 256, TB_LSM_MAX = 4 };
#define TB_SHM_SLOT ((size_t)2 * 1024 * 1024 + (size_t)TB_LSM_MAX * 6 * TB_LSM_N * TB_LSM_N)   // солнце, кубы ламп, ближняя карта солнца
TB_API uint32_t *tb_shm = 0;
TB_API int tb_lshadow[8];             // light_shadow: лампа даёт тени
TB_API int tb_lsm_of[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };   // куб лампы в картах этой сцены
TB_API int tb_shm_sun = 0;            // в картах этой сцены есть солнце
TB_API long long tb_shm_batch = -1;
TB_API uint32_t *tb_gpu_shm(void);    // своя у каждой системы: память карт, которую видит видеокарта (0 — нет)
TB_API void tb_gpu_scr_add(int ps);
// HDR (1.5): яркость больше 1 без новых форматов кадра. Кадр по-прежнему 8 бит на канал, а в альфе точки —
// код множителя: A = 255 / m (m от 1 до 8), цвет в кадре — настоящий / m. A = 255 и A < 24 — множитель 1
// (обычные фигуры так и пишут). Свои шейдеры (точки и экрана) пишут код, шейдеры экрана читают уже настоящую яркость,
// а в конце кадра, если в нём были свои шейдеры, точки переводятся обратно (ярче 1 — обрезается).
TB_API int tb_hdr_frame = 0;
TB_INL float tb_hdr_m(uint32_t c) { uint32_t A = c >> 24; return A >= 24 && A < 255 ? 255.0f / (float)A : 1.0f; }
TB_API void tb_hdr_present(void);
// сверить кадр видеокарты с кадром процессора (видны только младшие 24 бита цвета)
// TB_GPU_CHECK: как видеокарта смешивает букву с фоном — таблица из пробы (tb_gpu_blend_probe)
TB_API int tb_blend_cal = 0;
TB_API uint8_t *tb_blend_lut = 0;   // [цвет][фон][a] → точка, 2^24 байт
TB_API int tb_gpu_probing = 0;   // TB_GPU_CHECK: идёт проба смешивания (tb_gpu_blend_probe), кадры не сверять
TB_API void tb_gpu_compare(void) {
    if (!tb_gpu_back || tb_gpu_probing || !tb_gpu_check) return;
    if (tb_sh_frame) { tb_sh_frame = 0; tb_gpu_shskip++; return; }   // свои шейдеры: дробные числа, точка в точку не сверяются
    tb_gpu_frames++;
    long long n = (long long)tb_gw * tb_gh, bad = 0, first = -1;
    for (long long i = 0; i < n; i++)
        if (((tb_gpu_back[i] ^ tb_px[i]) & 0xFFFFFF) != 0) { if (first < 0) first = i; bad++; }
    if (bad) {
        tb_gpu_bad++;
        if (tb_gpu_bad <= 5)
            fprintf(stderr, tb_tr("TB_GPU_CHECK: кадр %lld: не совпало точек %lld, первая x=%lld y=%lld: видеокарта %06x, процессор %06x\n"),
                tb_gpu_frames, bad, first % tb_gw, first / tb_gw, tb_gpu_back[first] & 0xFFFFFF, tb_px[first] & 0xFFFFFF);
    }
}
// ---- save_frame("картина.png"): кадр в файл, когда он покажется (на ближайшем window_alive) ----
// Без видеокарты точки уже в tb_px; с видеокартой кадр один раз читается обратно (как в TB_GPU_CHECK)
TB_API char tb_shot[1024] = "";
TB_API int tb_shot_rb = 0;
TB_API int tb_gpu_readback(void);   // своя у каждой системы: Metal или Vulkan
TB_API void tb_save_frame(const char *path) {
    if (!path || !*path) return;
    snprintf(tb_shot, sizeof tb_shot, "%s", path);
}
static void tb_shot_done(const uint32_t *px) {
    if (!px || !tb_png_write(tb_shot, px, tb_gw, tb_gh)) fprintf(stderr, tb_tr("save_frame: не получилось записать %s\n"), tb_shot);
    tb_shot[0] = 0;
}
TB_API void tb_shot_before(void) {
    if (!tb_shot[0] || !tb_px) return;
    if (!tb_gpu_on || tb_gpu_check) { tb_shot_done(tb_px); return; }
    tb_shot_rb = 1;
    if (!tb_gpu_readback()) { tb_shot_rb = 0; tb_gpu_back = 0; tb_shot_done(0); }
}
TB_API void tb_shot_after(void) {
    if (!tb_shot_rb) return;
    tb_shot_rb = 0;
    tb_shot_done(tb_gpu_back);
    tb_gpu_back = 0;
}
TB_INL void tb_gpu_add(long long x0, long long y0, long long x1, long long y1, long long ox, long long oy, uint32_t c, uint32_t m) {
    if (tb_gin == TB_GI_CAP) tb_gpu_flush(0);
    tb_ginst *g = &tb_gi[tb_gin++];
    g->x0 = (int32_t)x0; g->y0 = (int32_t)y0; g->x1 = (int32_t)x1; g->y1 = (int32_t)y1;
    g->ox = (int32_t)ox; g->oy = (int32_t)oy; g->c = c; g->m = m;
}
// скругление обрезки поменялось: метка в фигуры (m = 9: x0..y1 — прямоугольник, ox — радиус)
TB_API void tb_gpu_kmark(void) {
    if (!tb_gpu_on) return;
    int32_t k[5] = { (int32_t)tb_krx0, (int32_t)tb_kry0, (int32_t)tb_krx1, (int32_t)tb_kry1, (int32_t)tb_kr };
    if (!k[4]) k[0] = k[1] = k[2] = k[3] = 0;
    if (memcmp(k, tb_krec, sizeof k) == 0) return;
    tb_gpu_add(k[0], k[1], k[2], k[3], k[4], 0, 0, 9u);
    memcpy(tb_krec, k, sizeof k);
}
// постоянные 2D-шейдера: размер окна и скругление обрезки (tb.frag читает k и kr)
typedef struct { float size[2]; int32_t pad[2], k[4], kr; } tb_k2d;
TB_INL tb_k2d tb_k2d_now(void) {
    tb_k2d p = { { (float)tb_gw, (float)tb_gh }, { 0, 0 }, { tb_kcur[0], tb_kcur[1], tb_kcur[2], tb_kcur[3] }, tb_kcur[4] };
    return p;
}
// прямоугольник: обрезан окном; соседние полоски одного цвета склеиваются (линии, точки по одной)
TB_API void tb_gpu_rect(long long x, long long y, long long w, long long h, long long c) {
    long long x0 = x < TB_KX0 ? TB_KX0 : x, y0 = y < TB_KY0 ? TB_KY0 : y, x1 = x + w > TB_KX1 ? TB_KX1 : x + w, y1 = y + h > TB_KY1 ? TB_KY1 : y + h;
    if (x0 >= x1 || y0 >= y1) return;
    uint32_t cc = (uint32_t)c;   // старший байт — прозрачность (rgba): видеокарта смешивает так же, как tb_mix
    if (tb_gin > 0) {
        tb_ginst *g = &tb_gi[tb_gin - 1];
        if (g->m == 0 && g->c == cc) {
            if (g->y0 == y0 && g->y1 == y1) {
                if (g->x1 == x0) { g->x1 = (int32_t)x1; return; }
                if (g->x0 == x1) { g->x0 = (int32_t)x0; return; }
            }
            if (g->x0 == x0 && g->x1 == x1) {
                if (g->y1 == y0) { g->y1 = (int32_t)y1; return; }
                if (g->y0 == y1) { g->y0 = (int32_t)y0; return; }
            }
        }
    }
    tb_gpu_add(x0, y0, x1, y1, 0, 0, cc, 0);
}
TB_API void tb_gpu_circle(long long cx, long long cy, long long r, long long c) {
    if (r < 0 || cx + r < TB_KX0 || cy + r < TB_KY0 || cx - r >= TB_KX1 || cy - r >= TB_KY1) return;
    if (r <= 16384) {
        long long x0 = cx - r < TB_KX0 ? TB_KX0 : cx - r, y0 = cy - r < TB_KY0 ? TB_KY0 : cy - r;
        long long x1 = cx + r + 1 > TB_KX1 ? TB_KX1 : cx + r + 1, y1 = cy + r + 1 > TB_KY1 ? TB_KY1 : cy + r + 1;
        if (x0 >= x1 || y0 >= y1) return;
        tb_gpu_add(x0, y0, x1, y1, cx, cy, (uint32_t)c, (1u << 30) | (uint32_t)r);
        return;
    }
    // огромный круг: по строкам, полосками (то же правило i*i + j*j <= r*r + r)
    long long ja = -r > TB_KY0 - cy ? -r : TB_KY0 - cy, jb = r < TB_KY1 - 1 - cy ? r : TB_KY1 - 1 - cy;
    for (long long j = ja; j <= jb; j++) {
        long long rest = r * r + r - j * j, i = (long long)sqrt((double)rest);
        while (i * i > rest) i--;
        while ((i + 1) * (i + 1) <= rest) i++;
        tb_gpu_rect(cx - i, cy + j, 2 * i + 1, 1, c);
    }
}
// сглаженный угол (bit 29) или угол тени (bit 28): рисуется только квадрат x0..x1, y0..y1, центр (ox, oy) — угол между точками
TB_API void tb_gpu_soft(long long x0, long long y0, long long x1, long long y1, long long ox, long long oy, long long c, uint32_t m) {
    if (x0 < TB_KX0) x0 = TB_KX0;
    if (y0 < TB_KY0) y0 = TB_KY0;
    if (x1 > TB_KX1) x1 = TB_KX1;
    if (y1 > TB_KY1) y1 = TB_KY1;
    if (x0 >= x1 || y0 >= y1) return;
    tb_gpu_add(x0, y0, x1, y1, ox, oy, (uint32_t)c, (1u << 30) | m);
}
TB_API void tb_gpu_image(long long id, long long x, long long y) {
    tb_image *im = &tb_imgs[id];
    if (x >= TB_KX1 || y >= TB_KY1 || x + im->w <= TB_KX0 || y + im->h <= TB_KY0) return;
    long long x0 = x < TB_KX0 ? TB_KX0 : x, y0 = y < TB_KY0 ? TB_KY0 : y;
    long long x1 = x + im->w > TB_KX1 ? TB_KX1 : x + im->w, y1 = y + im->h > TB_KY1 ? TB_KY1 : y + im->h;
    tb_gpu_add(x0, y0, x1, y1, x, y, im->off, (3u << 30) | (uint32_t)im->w);
}
// картинка с настоящей прозрачностью (буквы шрифта): видеокарта смешивает с тем, что уже нарисовано
TB_API void tb_gpu_image_a(long long id, long long x, long long y) {
    tb_image *im = &tb_imgs[id];
    if (x >= TB_KX1 || y >= TB_KY1 || x + im->w <= TB_KX0 || y + im->h <= TB_KY0) return;
    long long x0 = x < TB_KX0 ? TB_KX0 : x, y0 = y < TB_KY0 ? TB_KY0 : y;
    long long x1 = x + im->w > TB_KX1 ? TB_KX1 : x + im->w, y1 = y + im->h > TB_KY1 ? TB_KY1 : y + im->h;
    tb_gpu_add(x0, y0, x1, y1, x, y, im->off, (3u << 30) | (1u << 29) | (uint32_t)im->w);
}
// треугольник: m = 1 (вид 0, но не прямоугольник); в q и o — три угла, уже по кругу «как надо» (tb_tri_prep).
// Квадрат вокруг строит шейдер, а какие точки внутри — решает то же правило, что на процессоре (tb_tri_in)
TB_API void tb_gpu_triangle(const long long *t, long long c) {
    tb_gpu_add(t[0], t[1], t[2], t[3], t[4], t[5], (uint32_t)c & 0xFFFFFF, 1u);
}
// треугольник сетки (3D): как треугольник, плюс плоскость глубины в tb_gplane
TB_API void tb_gpu_tri3(const long long *t, long long c, const uint32_t *pl) {
    if (tb_gin == TB_GI_CAP) tb_gpu_flush(0);
    uint32_t at = (uint32_t)(tb_gslot * TB_GI_CAP + tb_gin);
    tb_gplane_t *g = &tb_gplane[at];
    g->a = pl[0]; g->b = pl[1]; g->c = pl[2]; g->pad = 0;
    tb_gpu_add(t[0], t[1], t[2], t[3], t[4], t[5], (uint32_t)c & 0xFFFFFF, 2u | (at << 2));
}
// треугольник сетки с картинкой: плоскость глубины и запись текстуры; m = 2 | бит 29 | (место << 2)
// какой конвейер у фигуры: 0 — 2D, 1 — 3D (глубина), 2 — 3D с картинкой
// 3 — «новый» треугольник, 4 — он же прозрачный (глубину не пишет)
TB_INL int tb_gkind(uint32_t m) { return (m & 0xC0000003u) != 2u ? 0 : (m >> 28) & 1u ? 3 + (int)((m >> 27) & 1u) : (m >> 29) & 1u ? 2 : 1; }
TB_API void tb_gpu_tri3t(const long long *t, long long c, const uint32_t *pl, const tb_gtex_t *tx) {
    if (tb_gin == TB_GI_CAP || tb_gtn == TB_GT_CAP) tb_gpu_flush(0);
    uint32_t at = (uint32_t)(tb_gslot * TB_GI_CAP + tb_gin), gt = (uint32_t)(tb_gslot * TB_GT_CAP + tb_gtn++);
    tb_gplane_t *g = &tb_gplane[at];
    g->a = pl[0]; g->b = pl[1]; g->c = pl[2]; g->pad = gt;
    tb_gtex[gt] = *tx;
    tb_gpu_add(t[0], t[1], t[2], t[3], t[4], t[5], (uint32_t)c & 0xFFFFFF, 2u | (1u << 29) | (at << 2));
}
TB_API void tb_gpu_glyph(long long x, long long y, int g, long long size, long long c) {
    if (x >= TB_KX1 || y >= TB_KY1 || x + 8 * size <= TB_KX0 || y + 16 * size <= TB_KY0) return;
    if (size >= (1 << 22) || x < -(1LL << 30) || y < -(1LL << 30)) {
        for (int row = 0; row < 16; row++) for (int col = 0; col < 8; col++)
            if (tb_font[g][row] & (0x80 >> col)) tb_gpu_rect(x + col * size, y + row * size, size, size, c & 0xFFFFFF);
        return;
    }
    long long x0 = x < TB_KX0 ? TB_KX0 : x, y0 = y < TB_KY0 ? TB_KY0 : y;
    long long x1 = x + 8 * size > TB_KX1 ? TB_KX1 : x + 8 * size, y1 = y + 16 * size > TB_KY1 ? TB_KY1 : y + 16 * size;
    tb_gpu_add(x0, y0, x1, y1, x, y, (uint32_t)c & 0xFFFFFF, (2u << 30) | ((uint32_t)g << 22) | (uint32_t)size);
}
#if !defined(__APPLE__) && !defined(TB_BARE)
#ifndef _WIN32
#include <dlfcn.h>
#endif
// ---------- Vulkan (Linux и Windows) ----------
// Свои описания Vulkan (только то, что нужно): программе не нужны заголовки Vulkan,
// а сама библиотека Vulkan грузится при запуске (dlopen) — нет её, рисуем на процессоре.
#if defined(_WIN32) && !defined(_WIN64)
#define TBVK_CALL __stdcall
#else
#define TBVK_CALL
#endif
typedef int32_t VkResult;
typedef uint32_t VkFlags, VkBool32;
typedef uint64_t VkDeviceSize;
typedef struct VkInstance_T *VkInstance;
typedef struct VkPhysicalDevice_T *VkPhysicalDevice;
typedef struct VkDevice_T *VkDevice;
typedef struct VkQueue_T *VkQueue;
typedef struct VkCommandBuffer_T *VkCommandBuffer;
typedef uint64_t VkSurfaceKHR, VkSwapchainKHR, VkImage, VkImageView, VkDeviceMemory, VkBuffer, VkRenderPass,
    VkFramebuffer, VkPipeline, VkPipelineLayout, VkShaderModule, VkCommandPool, VkFence, VkSemaphore,
    VkDescriptorSetLayout, VkDescriptorPool, VkDescriptorSet;
typedef void (TBVK_CALL *PFN_vkVoidFunction)(void);
typedef struct { uint32_t width, height; } VkExtent2D;
typedef struct { uint32_t width, height, depth; } VkExtent3D;
typedef struct { int32_t x, y; } VkOffset2D;
typedef struct { int32_t x, y, z; } VkOffset3D;
typedef struct { VkOffset2D offset; VkExtent2D extent; } VkRect2D;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; size_t initialDataSize; const void *pInitialData; } VkPipelineCacheCreateInfo;
typedef struct { uint32_t sType; const void *pNext; const char *pApplicationName; uint32_t applicationVersion;
    const char *pEngineName; uint32_t engineVersion; uint32_t apiVersion; } VkApplicationInfo;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; const VkApplicationInfo *pApplicationInfo;
    uint32_t enabledLayerCount; const char *const *ppEnabledLayerNames; uint32_t enabledExtensionCount;
    const char *const *ppEnabledExtensionNames; } VkInstanceCreateInfo;
typedef struct { VkFlags queueFlags; uint32_t queueCount, timestampValidBits; VkExtent3D minImageTransferGranularity; } VkQueueFamilyProperties;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; uint32_t queueFamilyIndex, queueCount;
    const float *pQueuePriorities; } VkDeviceQueueCreateInfo;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; uint32_t queueCreateInfoCount;
    const VkDeviceQueueCreateInfo *pQueueCreateInfos; uint32_t enabledLayerCount; const char *const *ppEnabledLayerNames;
    uint32_t enabledExtensionCount; const char *const *ppEnabledExtensionNames; const void *pEnabledFeatures; } VkDeviceCreateInfo;
typedef struct { uint32_t minImageCount, maxImageCount; VkExtent2D currentExtent, minImageExtent, maxImageExtent;
    uint32_t maxImageArrayLayers; VkFlags supportedTransforms; uint32_t currentTransform; VkFlags supportedCompositeAlpha;
    VkFlags supportedUsageFlags; } VkSurfaceCapabilitiesKHR;
typedef struct { uint32_t format, colorSpace; } VkSurfaceFormatKHR;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; VkSurfaceKHR surface; uint32_t minImageCount;
    uint32_t imageFormat, imageColorSpace; VkExtent2D imageExtent; uint32_t imageArrayLayers; VkFlags imageUsage;
    uint32_t imageSharingMode, queueFamilyIndexCount; const uint32_t *pQueueFamilyIndices; uint32_t preTransform;
    uint32_t compositeAlpha, presentMode; VkBool32 clipped; VkSwapchainKHR oldSwapchain; } VkSwapchainCreateInfoKHR;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; uint32_t imageType, format; VkExtent3D extent;
    uint32_t mipLevels, arrayLayers, samples, tiling; VkFlags usage; uint32_t sharingMode, queueFamilyIndexCount;
    const uint32_t *pQueueFamilyIndices; uint32_t initialLayout; } VkImageCreateInfo;
typedef struct { VkDeviceSize size, alignment; uint32_t memoryTypeBits; } VkMemoryRequirements;
typedef struct { uint32_t memoryTypeCount; struct { VkFlags propertyFlags; uint32_t heapIndex; } memoryTypes[32];
    uint32_t memoryHeapCount; struct { VkDeviceSize size; VkFlags flags; } memoryHeaps[16]; } VkPhysicalDeviceMemoryProperties;
typedef struct { uint32_t sType; const void *pNext; VkDeviceSize allocationSize; uint32_t memoryTypeIndex; } VkMemoryAllocateInfo;
typedef struct { VkFlags aspectMask; uint32_t baseMipLevel, levelCount, baseArrayLayer, layerCount; } VkImageSubresourceRange;
typedef struct { VkFlags aspectMask; uint32_t mipLevel, baseArrayLayer, layerCount; } VkImageSubresourceLayers;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; VkImage image; uint32_t viewType, format;
    uint32_t components[4]; VkImageSubresourceRange subresourceRange; } VkImageViewCreateInfo;
typedef struct { VkFlags flags; uint32_t format, samples, loadOp, storeOp, stencilLoadOp, stencilStoreOp, initialLayout,
    finalLayout; } VkAttachmentDescription;
typedef struct { uint32_t attachment, layout; } VkAttachmentReference;
typedef struct { VkFlags flags; uint32_t pipelineBindPoint, inputAttachmentCount; const VkAttachmentReference *pInputAttachments;
    uint32_t colorAttachmentCount; const VkAttachmentReference *pColorAttachments, *pResolveAttachments, *pDepthStencilAttachment;
    uint32_t preserveAttachmentCount; const uint32_t *pPreserveAttachments; } VkSubpassDescription;
typedef struct { uint32_t srcSubpass, dstSubpass; VkFlags srcStageMask, dstStageMask, srcAccessMask, dstAccessMask,
    dependencyFlags; } VkSubpassDependency;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; uint32_t attachmentCount; const VkAttachmentDescription *pAttachments;
    uint32_t subpassCount; const VkSubpassDescription *pSubpasses; uint32_t dependencyCount;
    const VkSubpassDependency *pDependencies; } VkRenderPassCreateInfo;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; VkRenderPass renderPass; uint32_t attachmentCount;
    const VkImageView *pAttachments; uint32_t width, height, layers; } VkFramebufferCreateInfo;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; size_t codeSize; const uint32_t *pCode; } VkShaderModuleCreateInfo;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; uint32_t stage; VkShaderModule module; const char *pName;
    const void *pSpecializationInfo; } VkPipelineShaderStageCreateInfo;
typedef struct { uint32_t binding, stride, inputRate; } VkVertexInputBindingDescription;
typedef struct { uint32_t location, binding, format, offset; } VkVertexInputAttributeDescription;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; uint32_t vertexBindingDescriptionCount;
    const VkVertexInputBindingDescription *pVertexBindingDescriptions; uint32_t vertexAttributeDescriptionCount;
    const VkVertexInputAttributeDescription *pVertexAttributeDescriptions; } VkPipelineVertexInputStateCreateInfo;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; uint32_t topology; VkBool32 primitiveRestartEnable; } VkPipelineInputAssemblyStateCreateInfo;
typedef struct { float x, y, width, height, minDepth, maxDepth; } VkViewport;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; uint32_t viewportCount; const VkViewport *pViewports;
    uint32_t scissorCount; const VkRect2D *pScissors; } VkPipelineViewportStateCreateInfo;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; VkBool32 depthClampEnable, rasterizerDiscardEnable;
    uint32_t polygonMode; VkFlags cullMode; uint32_t frontFace; VkBool32 depthBiasEnable; float depthBiasConstantFactor,
    depthBiasClamp, depthBiasSlopeFactor, lineWidth; } VkPipelineRasterizationStateCreateInfo;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; uint32_t rasterizationSamples; VkBool32 sampleShadingEnable;
    float minSampleShading; const uint32_t *pSampleMask; VkBool32 alphaToCoverageEnable, alphaToOneEnable; } VkPipelineMultisampleStateCreateInfo;
typedef struct { VkBool32 blendEnable; uint32_t srcColorBlendFactor, dstColorBlendFactor, colorBlendOp, srcAlphaBlendFactor,
    dstAlphaBlendFactor, alphaBlendOp; VkFlags colorWriteMask; } VkPipelineColorBlendAttachmentState;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; VkBool32 logicOpEnable; uint32_t logicOp, attachmentCount;
    const VkPipelineColorBlendAttachmentState *pAttachments; float blendConstants[4]; } VkPipelineColorBlendStateCreateInfo;
typedef struct { VkFlags stageFlags; uint32_t offset, size; } VkPushConstantRange;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; uint32_t setLayoutCount; const VkDescriptorSetLayout *pSetLayouts;
    uint32_t pushConstantRangeCount; const VkPushConstantRange *pPushConstantRanges; } VkPipelineLayoutCreateInfo;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; uint32_t stageCount; const VkPipelineShaderStageCreateInfo *pStages;
    const VkPipelineVertexInputStateCreateInfo *pVertexInputState; const VkPipelineInputAssemblyStateCreateInfo *pInputAssemblyState;
    const void *pTessellationState; const VkPipelineViewportStateCreateInfo *pViewportState;
    const VkPipelineRasterizationStateCreateInfo *pRasterizationState; const VkPipelineMultisampleStateCreateInfo *pMultisampleState;
    const void *pDepthStencilState; const VkPipelineColorBlendStateCreateInfo *pColorBlendState; const void *pDynamicState;
    VkPipelineLayout layout; VkRenderPass renderPass; uint32_t subpass; VkPipeline basePipelineHandle;
    int32_t basePipelineIndex; } VkGraphicsPipelineCreateInfo;
typedef struct { uint32_t binding, descriptorType, descriptorCount; VkFlags stageFlags; const void *pImmutableSamplers; } VkDescriptorSetLayoutBinding;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; uint32_t bindingCount; const VkDescriptorSetLayoutBinding *pBindings; } VkDescriptorSetLayoutCreateInfo;
typedef struct { uint32_t type, descriptorCount; } VkDescriptorPoolSize;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; uint32_t maxSets, poolSizeCount; const VkDescriptorPoolSize *pPoolSizes; } VkDescriptorPoolCreateInfo;
typedef struct { uint32_t sType; const void *pNext; VkDescriptorPool descriptorPool; uint32_t descriptorSetCount;
    const VkDescriptorSetLayout *pSetLayouts; } VkDescriptorSetAllocateInfo;
typedef struct { VkBuffer buffer; VkDeviceSize offset, range; } VkDescriptorBufferInfo;
typedef struct { uint32_t sType; const void *pNext; VkDescriptorSet dstSet; uint32_t dstBinding, dstArrayElement, descriptorCount,
    descriptorType; const void *pImageInfo; const VkDescriptorBufferInfo *pBufferInfo; const void *pTexelBufferView; } VkWriteDescriptorSet;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; VkDeviceSize size; VkFlags usage; uint32_t sharingMode,
    queueFamilyIndexCount; const uint32_t *pQueueFamilyIndices; } VkBufferCreateInfo;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; uint32_t queueFamilyIndex; } VkCommandPoolCreateInfo;
typedef struct { uint32_t sType; const void *pNext; VkCommandPool commandPool; uint32_t level, commandBufferCount; } VkCommandBufferAllocateInfo;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; const void *pInheritanceInfo; } VkCommandBufferBeginInfo;
typedef union { float float32[4]; int32_t int32[4]; uint32_t uint32[4]; } VkClearColorValue;
typedef struct { uint32_t sType; const void *pNext; VkRenderPass renderPass; VkFramebuffer framebuffer; VkRect2D renderArea;
    uint32_t clearValueCount; const VkClearColorValue *pClearValues; } VkRenderPassBeginInfo;
typedef struct { uint32_t sType; const void *pNext; VkFlags srcAccessMask, dstAccessMask; uint32_t oldLayout, newLayout,
    srcQueueFamilyIndex, dstQueueFamilyIndex; VkImage image; VkImageSubresourceRange subresourceRange; } VkImageMemoryBarrier;
typedef struct { VkImageSubresourceLayers srcSubresource; VkOffset3D srcOffsets[2]; VkImageSubresourceLayers dstSubresource;
    VkOffset3D dstOffsets[2]; } VkImageBlit;
typedef struct { VkImageSubresourceLayers srcSubresource; VkOffset3D srcOffset; VkImageSubresourceLayers dstSubresource;
    VkOffset3D dstOffset; VkExtent3D extent; } VkImageCopy;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; uint32_t dynamicStateCount; const uint32_t *pDynamicStates; } VkPipelineDynamicStateCreateInfo;
typedef struct { VkDeviceSize bufferOffset; uint32_t bufferRowLength, bufferImageHeight; VkImageSubresourceLayers imageSubresource;
    VkOffset3D imageOffset; VkExtent3D imageExtent; } VkBufferImageCopy;
typedef struct { uint32_t sType; const void *pNext; uint32_t waitSemaphoreCount; const VkSemaphore *pWaitSemaphores;
    const VkFlags *pWaitDstStageMask; uint32_t commandBufferCount; const VkCommandBuffer *pCommandBuffers;
    uint32_t signalSemaphoreCount; const VkSemaphore *pSignalSemaphores; } VkSubmitInfo;
typedef struct { uint32_t sType; const void *pNext; uint32_t waitSemaphoreCount; const VkSemaphore *pWaitSemaphores;
    uint32_t swapchainCount; const VkSwapchainKHR *pSwapchains; const uint32_t *pImageIndices; VkResult *pResults; } VkPresentInfoKHR;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; } VkFenceCreateInfo;
typedef struct { VkFlags linearTilingFeatures, optimalTilingFeatures, bufferFeatures; } VkFormatProperties;
typedef struct { uint32_t failOp, passOp, depthFailOp, compareOp, compareMask, writeMask, reference; } VkStencilOpState;
typedef struct { uint32_t sType; const void *pNext; VkFlags flags; VkBool32 depthTestEnable, depthWriteEnable; uint32_t depthCompareOp;
    VkBool32 depthBoundsTestEnable, stencilTestEnable; VkStencilOpState front, back; float minDepthBounds, maxDepthBounds; } VkPipelineDepthStencilStateCreateInfo;
typedef struct { VkFlags aspectMask; uint32_t colorAttachment; VkClearColorValue clearValue; } VkClearAttachment;   // глубина — float32[0]
typedef struct { VkRect2D rect; uint32_t baseArrayLayer, layerCount; } VkClearRect;
// нужные функции Vulkan: имя, ответ, параметры
#define TBVK_FUNCS(X) \
    X(EnumeratePhysicalDevices, VkResult, (VkInstance, uint32_t *, VkPhysicalDevice *)) \
    X(GetPhysicalDeviceProperties, void, (VkPhysicalDevice, void *)) \
    X(GetPhysicalDeviceFeatures, void, (VkPhysicalDevice, VkBool32 *)) \
    X(GetPhysicalDeviceQueueFamilyProperties, void, (VkPhysicalDevice, uint32_t *, VkQueueFamilyProperties *)) \
    X(GetPhysicalDeviceMemoryProperties, void, (VkPhysicalDevice, VkPhysicalDeviceMemoryProperties *)) \
    X(GetPhysicalDeviceFormatProperties, void, (VkPhysicalDevice, uint32_t, VkFormatProperties *)) \
    X(GetPhysicalDeviceSurfaceSupportKHR, VkResult, (VkPhysicalDevice, uint32_t, VkSurfaceKHR, VkBool32 *)) \
    X(GetPhysicalDeviceSurfaceCapabilitiesKHR, VkResult, (VkPhysicalDevice, VkSurfaceKHR, VkSurfaceCapabilitiesKHR *)) \
    X(GetPhysicalDeviceSurfaceFormatsKHR, VkResult, (VkPhysicalDevice, VkSurfaceKHR, uint32_t *, VkSurfaceFormatKHR *)) \
    X(GetPhysicalDeviceSurfacePresentModesKHR, VkResult, (VkPhysicalDevice, VkSurfaceKHR, uint32_t *, uint32_t *)) \
    X(CreateDevice, VkResult, (VkPhysicalDevice, const VkDeviceCreateInfo *, const void *, VkDevice *)) \
    X(GetDeviceQueue, void, (VkDevice, uint32_t, uint32_t, VkQueue *)) \
    X(CreateSwapchainKHR, VkResult, (VkDevice, const VkSwapchainCreateInfoKHR *, const void *, VkSwapchainKHR *)) \
    X(DestroySwapchainKHR, void, (VkDevice, VkSwapchainKHR, const void *)) \
    X(GetSwapchainImagesKHR, VkResult, (VkDevice, VkSwapchainKHR, uint32_t *, VkImage *)) \
    X(AcquireNextImageKHR, VkResult, (VkDevice, VkSwapchainKHR, uint64_t, VkSemaphore, VkFence, uint32_t *)) \
    X(QueuePresentKHR, VkResult, (VkQueue, const VkPresentInfoKHR *)) \
    X(CreateImage, VkResult, (VkDevice, const VkImageCreateInfo *, const void *, VkImage *)) \
    X(GetImageMemoryRequirements, void, (VkDevice, VkImage, VkMemoryRequirements *)) \
    X(BindImageMemory, VkResult, (VkDevice, VkImage, VkDeviceMemory, VkDeviceSize)) \
    X(CreateImageView, VkResult, (VkDevice, const VkImageViewCreateInfo *, const void *, VkImageView *)) \
    X(CreateBuffer, VkResult, (VkDevice, const VkBufferCreateInfo *, const void *, VkBuffer *)) \
    X(GetBufferMemoryRequirements, void, (VkDevice, VkBuffer, VkMemoryRequirements *)) \
    X(BindBufferMemory, VkResult, (VkDevice, VkBuffer, VkDeviceMemory, VkDeviceSize)) \
    X(AllocateMemory, VkResult, (VkDevice, const VkMemoryAllocateInfo *, const void *, VkDeviceMemory *)) \
    X(DestroyBuffer, void, (VkDevice, VkBuffer, const void *)) \
    X(DestroyImage, void, (VkDevice, VkImage, const void *)) \
    X(DestroyImageView, void, (VkDevice, VkImageView, const void *)) \
    X(DestroyFramebuffer, void, (VkDevice, VkFramebuffer, const void *)) \
    X(CmdCopyImage, void, (VkCommandBuffer, VkImage, uint32_t, VkImage, uint32_t, uint32_t, const VkImageCopy *)) \
    X(CmdSetViewport, void, (VkCommandBuffer, uint32_t, uint32_t, const VkViewport *)) \
    X(CmdSetScissor, void, (VkCommandBuffer, uint32_t, uint32_t, const VkRect2D *)) \
    X(CmdClearAttachments, void, (VkCommandBuffer, uint32_t, const VkClearAttachment *, uint32_t, const VkClearRect *)) \
    X(FreeMemory, void, (VkDevice, VkDeviceMemory, const void *)) \
    X(MapMemory, VkResult, (VkDevice, VkDeviceMemory, VkDeviceSize, VkDeviceSize, VkFlags, void **)) \
    X(CreateRenderPass, VkResult, (VkDevice, const VkRenderPassCreateInfo *, const void *, VkRenderPass *)) \
    X(CreateFramebuffer, VkResult, (VkDevice, const VkFramebufferCreateInfo *, const void *, VkFramebuffer *)) \
    X(CreateShaderModule, VkResult, (VkDevice, const VkShaderModuleCreateInfo *, const void *, VkShaderModule *)) \
    X(CreateDescriptorSetLayout, VkResult, (VkDevice, const VkDescriptorSetLayoutCreateInfo *, const void *, VkDescriptorSetLayout *)) \
    X(CreateDescriptorPool, VkResult, (VkDevice, const VkDescriptorPoolCreateInfo *, const void *, VkDescriptorPool *)) \
    X(AllocateDescriptorSets, VkResult, (VkDevice, const VkDescriptorSetAllocateInfo *, VkDescriptorSet *)) \
    X(UpdateDescriptorSets, void, (VkDevice, uint32_t, const VkWriteDescriptorSet *, uint32_t, const void *)) \
    X(CreatePipelineLayout, VkResult, (VkDevice, const VkPipelineLayoutCreateInfo *, const void *, VkPipelineLayout *)) \
    X(CreateGraphicsPipelines, VkResult, (VkDevice, uint64_t, uint32_t, const VkGraphicsPipelineCreateInfo *, const void *, VkPipeline *)) \
    X(CreatePipelineCache, VkResult, (VkDevice, const VkPipelineCacheCreateInfo *, const void *, uint64_t *)) \
    X(GetPipelineCacheData, VkResult, (VkDevice, uint64_t, size_t *, void *)) \
    X(CreateCommandPool, VkResult, (VkDevice, const VkCommandPoolCreateInfo *, const void *, VkCommandPool *)) \
    X(AllocateCommandBuffers, VkResult, (VkDevice, const VkCommandBufferAllocateInfo *, VkCommandBuffer *)) \
    X(CreateFence, VkResult, (VkDevice, const VkFenceCreateInfo *, const void *, VkFence *)) \
    X(CreateSemaphore, VkResult, (VkDevice, const VkFenceCreateInfo *, const void *, VkSemaphore *)) \
    X(WaitForFences, VkResult, (VkDevice, uint32_t, const VkFence *, VkBool32, uint64_t)) \
    X(ResetFences, VkResult, (VkDevice, uint32_t, const VkFence *)) \
    X(DeviceWaitIdle, VkResult, (VkDevice)) \
    X(BeginCommandBuffer, VkResult, (VkCommandBuffer, const VkCommandBufferBeginInfo *)) \
    X(EndCommandBuffer, VkResult, (VkCommandBuffer)) \
    X(ResetCommandBuffer, VkResult, (VkCommandBuffer, VkFlags)) \
    X(CmdBeginRenderPass, void, (VkCommandBuffer, const VkRenderPassBeginInfo *, uint32_t)) \
    X(CmdEndRenderPass, void, (VkCommandBuffer)) \
    X(CmdBindPipeline, void, (VkCommandBuffer, uint32_t, VkPipeline)) \
    X(CmdBindDescriptorSets, void, (VkCommandBuffer, uint32_t, VkPipelineLayout, uint32_t, uint32_t, const VkDescriptorSet *, uint32_t, const uint32_t *)) \
    X(CmdBindVertexBuffers, void, (VkCommandBuffer, uint32_t, uint32_t, const VkBuffer *, const VkDeviceSize *)) \
    X(CmdPushConstants, void, (VkCommandBuffer, VkPipelineLayout, VkFlags, uint32_t, uint32_t, const void *)) \
    X(CmdDraw, void, (VkCommandBuffer, uint32_t, uint32_t, uint32_t, uint32_t)) \
    X(CmdPipelineBarrier, void, (VkCommandBuffer, VkFlags, VkFlags, VkFlags, uint32_t, const void *, uint32_t, const void *, uint32_t, const VkImageMemoryBarrier *)) \
    X(CmdBlitImage, void, (VkCommandBuffer, VkImage, uint32_t, VkImage, uint32_t, uint32_t, const VkImageBlit *, uint32_t)) \
    X(CmdCopyImageToBuffer, void, (VkCommandBuffer, VkImage, uint32_t, VkBuffer, uint32_t, const VkBufferImageCopy *)) \
    X(CmdFillBuffer, void, (VkCommandBuffer, VkBuffer, VkDeviceSize, VkDeviceSize, uint32_t)) \
    X(CmdClearColorImage, void, (VkCommandBuffer, VkImage, uint32_t, const VkClearColorValue *, uint32_t, const VkImageSubresourceRange *)) \
    X(QueueSubmit, VkResult, (VkQueue, uint32_t, const VkSubmitInfo *, VkFence))
#define TBVK_DECL(n, r, p) TB_API r (TBVK_CALL *tbvk_##n) p = 0;
TBVK_FUNCS(TBVK_DECL)
TB_API PFN_vkVoidFunction (TBVK_CALL *tbvk_gipa)(VkInstance, const char *) = 0;
TB_API VkResult (TBVK_CALL *tbvk_CreateInstance)(const VkInstanceCreateInfo *, const void *, VkInstance *) = 0;
// шейдеры: compiler/gpu/tb.vert и tb.frag, переведены в SPIR-V (tools/gpu_shaders.py)
// @@SPIRV-BEGIN@@
TB_API const uint32_t tb_spv_vert[971] = {
    0x07230203, 0x00010000, 0x0008000b, 0x0000009e, 0x00000000, 0x00020011, 0x00000001, 0x0006000b,
    0x00000001, 0x4c534c47, 0x6474732e, 0x3035342e, 0x00000000, 0x0003000e, 0x00000000, 0x00000001,
    0x000e000f, 0x00000000, 0x00000004, 0x6e69616d, 0x00000000, 0x0000000a, 0x00000010, 0x00000016,
    0x0000002e, 0x00000081, 0x00000092, 0x00000095, 0x00000098, 0x0000009c, 0x00030003, 0x00000002,
    0x000001c2, 0x00040005, 0x00000004, 0x6e69616d, 0x00000000, 0x00030005, 0x00000008, 0x00000076,
    0x00060005, 0x0000000a, 0x565f6c67, 0x65747265, 0x646e4978, 0x00007865, 0x00030005, 0x0000000e,
    0x00000062, 0x00030005, 0x00000010, 0x00000071, 0x00030005, 0x00000016, 0x00006d63, 0x00030005,
    0x0000002e, 0x0000006f, 0x00030005, 0x0000004f, 0x00000050, 0x00050006, 0x0000004f, 0x00000000,
    0x657a6973, 0x00000000, 0x00030005, 0x00000051, 0x00006370, 0x00030005, 0x00000060, 0x00000070,
    0x00060005, 0x0000007f, 0x505f6c67, 0x65567265, 0x78657472, 0x00000000, 0x00060006, 0x0000007f,
    0x00000000, 0x505f6c67, 0x7469736f, 0x006e6f69, 0x00070006, 0x0000007f, 0x00000001, 0x505f6c67,
    0x746e696f, 0x657a6953, 0x00000000, 0x00070006, 0x0000007f, 0x00000002, 0x435f6c67, 0x4470696c,
    0x61747369, 0x0065636e, 0x00070006, 0x0000007f, 0x00000003, 0x435f6c67, 0x446c6c75, 0x61747369,
    0x0065636e, 0x00030005, 0x00000081, 0x00000000, 0x00030005, 0x00000092, 0x00006f76, 0x00030005,
    0x00000095, 0x006d6376, 0x00030005, 0x00000098, 0x00007176, 0x00030005, 0x0000009c, 0x00007076,
    0x00040047, 0x0000000a, 0x0000000b, 0x0000002a, 0x00040047, 0x00000010, 0x0000001e, 0x00000000,
    0x00040047, 0x00000016, 0x0000001e, 0x00000002, 0x00040047, 0x0000002e, 0x0000001e, 0x00000001,
    0x00030047, 0x0000004f, 0x00000002, 0x00050048, 0x0000004f, 0x00000000, 0x00000023, 0x00000000,
    0x00030047, 0x0000007f, 0x00000002, 0x00050048, 0x0000007f, 0x00000000, 0x0000000b, 0x00000000,
    0x00050048, 0x0000007f, 0x00000001, 0x0000000b, 0x00000001, 0x00050048, 0x0000007f, 0x00000002,
    0x0000000b, 0x00000003, 0x00050048, 0x0000007f, 0x00000003, 0x0000000b, 0x00000004, 0x00030047,
    0x00000092, 0x0000000e, 0x00040047, 0x00000092, 0x0000001e, 0x00000000, 0x00030047, 0x00000095,
    0x0000000e, 0x00040047, 0x00000095, 0x0000001e, 0x00000001, 0x00030047, 0x00000098, 0x0000000e,
    0x00040047, 0x00000098, 0x0000001e, 0x00000002, 0x00030047, 0x0000009c, 0x0000000e, 0x00040047,
    0x0000009c, 0x0000001e, 0x00000003, 0x00020013, 0x00000002, 0x00030021, 0x00000003, 0x00000002,
    0x00040015, 0x00000006, 0x00000020, 0x00000001, 0x00040020, 0x00000007, 0x00000007, 0x00000006,
    0x00040020, 0x00000009, 0x00000001, 0x00000006, 0x0004003b, 0x00000009, 0x0000000a, 0x00000001,
    0x00040017, 0x0000000c, 0x00000006, 0x00000004, 0x00040020, 0x0000000d, 0x00000007, 0x0000000c,
    0x00040020, 0x0000000f, 0x00000001, 0x0000000c, 0x0004003b, 0x0000000f, 0x00000010, 0x00000001,
    0x00020014, 0x00000012, 0x00040015, 0x00000013, 0x00000020, 0x00000000, 0x00040017, 0x00000014,
    0x00000013, 0x00000002, 0x00040020, 0x00000015, 0x00000001, 0x00000014, 0x0004003b, 0x00000015,
    0x00000016, 0x00000001, 0x0004002b, 0x00000013, 0x00000017, 0x00000001, 0x00040020, 0x00000018,
    0x00000001, 0x00000013, 0x0004002b, 0x00000013, 0x0000001b, 0x00000000, 0x0004002b, 0x00000006,
    0x00000021, 0x0000001e, 0x00040017, 0x00000027, 0x00000006, 0x00000002, 0x00040020, 0x0000002d,
    0x00000001, 0x00000027, 0x0004003b, 0x0000002d, 0x0000002e, 0x00000001, 0x0004002b, 0x00000006,
    0x00000031, 0x00000004, 0x0004002b, 0x00000006, 0x00000041, 0x00000001, 0x0004002b, 0x00000013,
    0x00000044, 0x00000002, 0x0004002b, 0x00000013, 0x00000047, 0x00000003, 0x0004002b, 0x00000006,
    0x0000004b, 0x00000000, 0x0007002c, 0x0000000c, 0x0000004c, 0x0000004b, 0x0000004b, 0x0000004b,
    0x0000004b, 0x00030016, 0x0000004d, 0x00000020, 0x00040017, 0x0000004e, 0x0000004d, 0x00000002,
    0x0003001e, 0x0000004f, 0x0000004e, 0x00040020, 0x00000050, 0x00000009, 0x0000004f, 0x0004003b,
    0x00000050, 0x00000051, 0x00000009, 0x00040020, 0x00000052, 0x00000009, 0x0000004e, 0x00040020,
    0x0000005f, 0x00000007, 0x0000004e, 0x0004002b, 0x00000006, 0x0000006f, 0x00000002, 0x00040017,
    0x0000007d, 0x0000004d, 0x00000004, 0x0004001c, 0x0000007e, 0x0000004d, 0x00000017, 0x0006001e,
    0x0000007f, 0x0000007d, 0x0000004d, 0x0000007e, 0x0000007e, 0x00040020, 0x00000080, 0x00000003,
    0x0000007f, 0x0004003b, 0x00000080, 0x00000081, 0x00000003, 0x0004002b, 0x0000004d, 0x00000086,
    0x40000000, 0x0004002b, 0x0000004d, 0x00000088, 0x3f800000, 0x0004002b, 0x0000004d, 0x0000008b,
    0x00000000, 0x00040020, 0x0000008f, 0x00000003, 0x0000007d, 0x00040020, 0x00000091, 0x00000003,
    0x00000027, 0x0004003b, 0x00000091, 0x00000092, 0x00000003, 0x00040020, 0x00000094, 0x00000003,
    0x00000014, 0x0004003b, 0x00000094, 0x00000095, 0x00000003, 0x00040020, 0x00000097, 0x00000003,
    0x0000000c, 0x0004003b, 0x00000097, 0x00000098, 0x00000003, 0x00040017, 0x0000009a, 0x00000013,
    0x00000004, 0x00040020, 0x0000009b, 0x00000003, 0x0000009a, 0x0004003b, 0x0000009b, 0x0000009c,
    0x00000003, 0x0007002c, 0x0000009a, 0x0000009d, 0x0000001b, 0x0000001b, 0x0000001b, 0x0000001b,
    0x00050036, 0x00000002, 0x00000004, 0x00000000, 0x00000003, 0x000200f8, 0x00000005, 0x0004003b,
    0x00000007, 0x00000008, 0x00000007, 0x0004003b, 0x0000000d, 0x0000000e, 0x00000007, 0x0004003b,
    0x0000005f, 0x00000060, 0x00000007, 0x0004003b, 0x00000007, 0x00000064, 0x00000007, 0x0004003b,
    0x00000007, 0x00000072, 0x00000007, 0x0004003d, 0x00000006, 0x0000000b, 0x0000000a, 0x0003003e,
    0x00000008, 0x0000000b, 0x0004003d, 0x0000000c, 0x00000011, 0x00000010, 0x0003003e, 0x0000000e,
    0x00000011, 0x00050041, 0x00000018, 0x00000019, 0x00000016, 0x00000017, 0x0004003d, 0x00000013,
    0x0000001a, 0x00000019, 0x000500ab, 0x00000012, 0x0000001c, 0x0000001a, 0x0000001b, 0x000300f7,
    0x0000001e, 0x00000000, 0x000400fa, 0x0000001c, 0x0000001d, 0x0000001e, 0x000200f8, 0x0000001d,
    0x00050041, 0x00000018, 0x0000001f, 0x00000016, 0x00000017, 0x0004003d, 0x00000013, 0x00000020,
    0x0000001f, 0x000500c2, 0x00000013, 0x00000022, 0x00000020, 0x00000021, 0x000500aa, 0x00000012,
    0x00000023, 0x00000022, 0x0000001b, 0x000200f9, 0x0000001e, 0x000200f8, 0x0000001e, 0x000700f5,
    0x00000012, 0x00000024, 0x0000001c, 0x00000005, 0x00000023, 0x0000001d, 0x000300f7, 0x00000026,
    0x00000000, 0x000400fa, 0x00000024, 0x00000025, 0x00000026, 0x000200f8, 0x00000025, 0x0004003d,
    0x0000000c, 0x00000028, 0x00000010, 0x0007004f, 0x00000027, 0x00000029, 0x00000028, 0x00000028,
    0x00000000, 0x00000001, 0x0004003d, 0x0000000c, 0x0000002a, 0x00000010, 0x0007004f, 0x00000027,
    0x0000002b, 0x0000002a, 0x0000002a, 0x00000002, 0x00000003, 0x0007000c, 0x00000027, 0x0000002c,
    0x00000001, 0x00000027, 0x00000029, 0x0000002b, 0x0004003d, 0x00000027, 0x0000002f, 0x0000002e,
    0x0007000c, 0x00000027, 0x00000030, 0x00000001, 0x00000027, 0x0000002c, 0x0000002f, 0x00050050,
    0x00000027, 0x00000032, 0x00000031, 0x00000031, 0x000500c3, 0x00000027, 0x00000033, 0x00000030,
    0x00000032, 0x00050041, 0x00000007, 0x00000034, 0x0000000e, 0x0000001b, 0x00050051, 0x00000006,
    0x00000035, 0x00000033, 0x00000000, 0x0003003e, 0x00000034, 0x00000035, 0x00050041, 0x00000007,
    0x00000036, 0x0000000e, 0x00000017, 0x00050051, 0x00000006, 0x00000037, 0x00000033, 0x00000001,
    0x0003003e, 0x00000036, 0x00000037, 0x0004003d, 0x0000000c, 0x00000038, 0x00000010, 0x0007004f,
    0x00000027, 0x00000039, 0x00000038, 0x00000038, 0x00000000, 0x00000001, 0x0004003d, 0x0000000c,
    0x0000003a, 0x00000010, 0x0007004f, 0x00000027, 0x0000003b, 0x0000003a, 0x0000003a, 0x00000002,
    0x00000003, 0x0007000c, 0x00000027, 0x0000003c, 0x00000001, 0x0000002a, 0x00000039, 0x0000003b,
    0x0004003d, 0x00000027, 0x0000003d, 0x0000002e, 0x0007000c, 0x00000027, 0x0000003e, 0x00000001,
    0x0000002a, 0x0000003c, 0x0000003d, 0x00050050, 0x00000027, 0x0000003f, 0x00000031, 0x00000031,
    0x000500c3, 0x00000027, 0x00000040, 0x0000003e, 0x0000003f, 0x00050050, 0x00000027, 0x00000042,
    0x00000041, 0x00000041, 0x00050080, 0x00000027, 0x00000043, 0x00000040, 0x00000042, 0x00050041,
    0x00000007, 0x00000045, 0x0000000e, 0x00000044, 0x00050051, 0x00000006, 0x00000046, 0x00000043,
    0x00000000, 0x0003003e, 0x00000045, 0x00000046, 0x00050041, 0x00000007, 0x00000048, 0x0000000e,
    0x00000047, 0x00050051, 0x00000006, 0x00000049, 0x00000043, 0x00000001, 0x0003003e, 0x00000048,
    0x00000049, 0x0004003d, 0x0000000c, 0x0000004a, 0x0000000e, 0x00050041, 0x00000052, 0x00000053,
    0x00000051, 0x0000004b, 0x0004003d, 0x0000004e, 0x00000054, 0x00000053, 0x0004006e, 0x00000027,
    0x00000055, 0x00000054, 0x00050041, 0x00000052, 0x00000056, 0x00000051, 0x0000004b, 0x0004003d,
    0x0000004e, 0x00000057, 0x00000056, 0x0004006e, 0x00000027, 0x00000058, 0x00000057, 0x00050051,
    0x00000006, 0x00000059, 0x00000055, 0x00000000, 0x00050051, 0x00000006, 0x0000005a, 0x00000055,
    0x00000001, 0x00050051, 0x00000006, 0x0000005b, 0x00000058, 0x00000000, 0x00050051, 0x00000006,
    0x0000005c, 0x00000058, 0x00000001, 0x00070050, 0x0000000c, 0x0000005d, 0x00000059, 0x0000005a,
    0x0000005b, 0x0000005c, 0x0008000c, 0x0000000c, 0x0000005e, 0x00000001, 0x0000002d, 0x0000004a,
    0x0000004c, 0x0000005d, 0x0003003e, 0x0000000e, 0x0000005e, 0x000200f9, 0x00000026, 0x000200f8,
    0x00000026, 0x0004003d, 0x00000006, 0x00000061, 0x00000008, 0x000500c7, 0x00000006, 0x00000062,
    0x00000061, 0x00000041, 0x000500ab, 0x00000012, 0x00000063, 0x00000062, 0x0000004b, 0x000300f7,
    0x00000066, 0x00000000, 0x000400fa, 0x00000063, 0x00000065, 0x00000069, 0x000200f8, 0x00000065,
    0x00050041, 0x00000007, 0x00000067, 0x0000000e, 0x00000044, 0x0004003d, 0x00000006, 0x00000068,
    0x00000067, 0x0003003e, 0x00000064, 0x00000068, 0x000200f9, 0x00000066, 0x000200f8, 0x00000069,
    0x00050041, 0x00000007, 0x0000006a, 0x0000000e, 0x0000001b, 0x0004003d, 0x00000006, 0x0000006b,
    0x0000006a, 0x0003003e, 0x00000064, 0x0000006b, 0x000200f9, 0x00000066, 0x000200f8, 0x00000066,
    0x0004003d, 0x00000006, 0x0000006c, 0x00000064, 0x0004006f, 0x0000004d, 0x0000006d, 0x0000006c,
    0x0004003d, 0x00000006, 0x0000006e, 0x00000008, 0x000500c7, 0x00000006, 0x00000070, 0x0000006e,
    0x0000006f, 0x000500ab, 0x00000012, 0x00000071, 0x00000070, 0x0000004b, 0x000300f7, 0x00000074,
    0x00000000, 0x000400fa, 0x00000071, 0x00000073, 0x00000077, 0x000200f8, 0x00000073, 0x00050041,
    0x00000007, 0x00000075, 0x0000000e, 0x00000047, 0x0004003d, 0x00000006, 0x00000076, 0x00000075,
    0x0003003e, 0x00000072, 0x00000076, 0x000200f9, 0x00000074, 0x000200f8, 0x00000077, 0x00050041,
    0x00000007, 0x00000078, 0x0000000e, 0x00000017, 0x0004003d, 0x00000006, 0x00000079, 0x00000078,
    0x0003003e, 0x00000072, 0x00000079, 0x000200f9, 0x00000074, 0x000200f8, 0x00000074, 0x0004003d,
    0x00000006, 0x0000007a, 0x00000072, 0x0004006f, 0x0000004d, 0x0000007b, 0x0000007a, 0x00050050,
    0x0000004e, 0x0000007c, 0x0000006d, 0x0000007b, 0x0003003e, 0x00000060, 0x0000007c, 0x0004003d,
    0x0000004e, 0x00000082, 0x00000060, 0x00050041, 0x00000052, 0x00000083, 0x00000051, 0x0000004b,
    0x0004003d, 0x0000004e, 0x00000084, 0x00000083, 0x00050088, 0x0000004e, 0x00000085, 0x00000082,
    0x00000084, 0x0005008e, 0x0000004e, 0x00000087, 0x00000085, 0x00000086, 0x00050050, 0x0000004e,
    0x00000089, 0x00000088, 0x00000088, 0x00050083, 0x0000004e, 0x0000008a, 0x00000087, 0x00000089,
    0x00050051, 0x0000004d, 0x0000008c, 0x0000008a, 0x00000000, 0x00050051, 0x0000004d, 0x0000008d,
    0x0000008a, 0x00000001, 0x00070050, 0x0000007d, 0x0000008e, 0x0000008c, 0x0000008d, 0x0000008b,
    0x00000088, 0x00050041, 0x0000008f, 0x00000090, 0x00000081, 0x0000004b, 0x0003003e, 0x00000090,
    0x0000008e, 0x0004003d, 0x00000027, 0x00000093, 0x0000002e, 0x0003003e, 0x00000092, 0x00000093,
    0x0004003d, 0x00000014, 0x00000096, 0x00000016, 0x0003003e, 0x00000095, 0x00000096, 0x0004003d,
    0x0000000c, 0x00000099, 0x00000010, 0x0003003e, 0x00000098, 0x00000099, 0x0003003e, 0x0000009c,
    0x0000009d, 0x000100fd, 0x00010038,
};
TB_API const uint32_t tb_spv_frag[4291] = {
    0x07230203, 0x00010000, 0x0008000b, 0x00000315, 0x00000000, 0x00020011, 0x00000001, 0x00020011,
    0x0000000b, 0x0006000b, 0x00000001, 0x4c534c47, 0x6474732e, 0x3035342e, 0x00000000, 0x0003000e,
    0x00000000, 0x00000001, 0x000c000f, 0x00000004, 0x00000004, 0x6e69616d, 0x00000000, 0x00000170,
    0x00000177, 0x0000019a, 0x000001a9, 0x000001d2, 0x000002f1, 0x00000308, 0x00030010, 0x00000004,
    0x00000007, 0x00030010, 0x00000004, 0x0000000c, 0x00030003, 0x00000002, 0x000001c2, 0x00070004,
    0x415f4c47, 0x675f4252, 0x735f7570, 0x65646168, 0x6e695f72, 0x00343674, 0x00040005, 0x00000004,
    0x6e69616d, 0x00000000, 0x00070005, 0x0000000e, 0x65676465, 0x32697628, 0x3269763b, 0x3269763b,
    0x0000003b, 0x00030005, 0x0000000b, 0x00000061, 0x00030005, 0x0000000c, 0x00000062, 0x00030005,
    0x0000000d, 0x00000070, 0x00040005, 0x00000014, 0x28717369, 0x003b3175, 0x00030005, 0x00000013,
    0x0000006e, 0x00070005, 0x0000001a, 0x6e756f72, 0x6f635f64, 0x31752876, 0x3b31693b, 0x00000000,
    0x00030005, 0x00000018, 0x00000071, 0x00030005, 0x00000019, 0x00000072, 0x00080005, 0x00000021,
    0x64616873, 0x615f776f, 0x3b317528, 0x693b3169, 0x31753b31, 0x0000003b, 0x00030005, 0x0000001d,
    0x00000071, 0x00030005, 0x0000001e, 0x00000072, 0x00040005, 0x0000001f, 0x657a6973, 0x00000000,
    0x00030005, 0x00000020, 0x00006163, 0x00050005, 0x00000025, 0x766f636b, 0x32697628, 0x0000003b,
    0x00030005, 0x00000024, 0x00000070, 0x00030005, 0x00000029, 0x00007865, 0x00030005, 0x00000031,
    0x00007965, 0x00030005, 0x00000039, 0x00000065, 0x00030005, 0x0000006d, 0x00000073, 0x00030005,
    0x00000091, 0x00006f6c, 0x00030005, 0x00000095, 0x00006968, 0x00030005, 0x000000b2, 0x00000076,
    0x00040005, 0x000000bb, 0x61726170, 0x0000006d, 0x00030005, 0x000000e4, 0x00000067, 0x00040005,
    0x000000eb, 0x61726170, 0x0000006d, 0x00030005, 0x000000f4, 0x00000053, 0x00030005, 0x0000010b,
    0x00000072, 0x00030005, 0x0000010e, 0x00000050, 0x00050006, 0x0000010e, 0x00000000, 0x657a6973,
    0x00000000, 0x00040006, 0x0000010e, 0x00000001, 0x0000006b, 0x00040006, 0x0000010e, 0x00000002,
    0x0000726b, 0x00030005, 0x00000110, 0x00006370, 0x00030005, 0x0000011d, 0x0000786f, 0x00030005,
    0x0000013b, 0x0000796f, 0x00030005, 0x00000151, 0x00007864, 0x00030005, 0x00000158, 0x00007964,
    0x00040005, 0x00000167, 0x61726170, 0x0000006d, 0x00040005, 0x00000168, 0x61726170, 0x0000006d,
    0x00030005, 0x0000016d, 0x00000070, 0x00060005, 0x00000170, 0x465f6c67, 0x43676172, 0x64726f6f,
    0x00000000, 0x00030005, 0x00000174, 0x0000006d, 0x00030005, 0x00000177, 0x006d6376, 0x00030005,
    0x0000017b, 0x0000006b, 0x00040005, 0x00000180, 0x74706564, 0x00000068, 0x00030005, 0x00000182,
    0x00000061, 0x00030005, 0x0000019a, 0x00007176, 0x00040005, 0x0000019b, 0x61726170, 0x0000006d,
    0x00040005, 0x0000019e, 0x61726170, 0x0000006d, 0x00040005, 0x000001a1, 0x61726170, 0x0000006d,
    0x00030005, 0x000001a9, 0x00006f76, 0x00040005, 0x000001aa, 0x61726170, 0x0000006d, 0x00040005,
    0x000001ad, 0x61726170, 0x0000006d, 0x00040005, 0x000001af, 0x61726170, 0x0000006d, 0x00040005,
    0x000001b7, 0x61726170, 0x0000006d, 0x00040005, 0x000001b9, 0x61726170, 0x0000006d, 0x00040005,
    0x000001bc, 0x61726170, 0x0000006d, 0x00030005, 0x000001cb, 0x00000050, 0x00030005, 0x000001d2,
    0x00007076, 0x00030005, 0x000001d6, 0x00006c50, 0x00040006, 0x000001d6, 0x00000000, 0x00006c70,
    0x00040005, 0x000001d8, 0x6e616c70, 0x00007365, 0x00030005, 0x000001df, 0x00006b6b, 0x00030005,
    0x00000202, 0x00000069, 0x00030005, 0x00000209, 0x0000006a, 0x00030005, 0x00000215, 0x00000072,
    0x00030005, 0x0000022b, 0x00007864, 0x00030005, 0x0000022f, 0x00007964, 0x00030005, 0x00000233,
    0x00000071, 0x00040005, 0x00000246, 0x61726170, 0x0000006d, 0x00040005, 0x00000248, 0x61726170,
    0x0000006d, 0x00040005, 0x00000258, 0x61726170, 0x0000006d, 0x00040005, 0x0000025a, 0x61726170,
    0x0000006d, 0x00040005, 0x0000025b, 0x61726170, 0x0000006d, 0x00040005, 0x0000025c, 0x61726170,
    0x0000006d, 0x00030005, 0x00000264, 0x00000073, 0x00030005, 0x00000268, 0x00007863, 0x00030005,
    0x00000270, 0x00007972, 0x00030005, 0x00000278, 0x00000067, 0x00030005, 0x0000027d, 0x00000062,
    0x00040005, 0x00000280, 0x746e6f46, 0x00000000, 0x00040006, 0x00000280, 0x00000000, 0x00000066,
    0x00040005, 0x00000282, 0x746e6f66, 0x00000000, 0x00030005, 0x0000029f, 0x00000063, 0x00030005,
    0x000002a6, 0x00000076, 0x00030005, 0x000002a8, 0x00676d49, 0x00040006, 0x000002a8, 0x00000000,
    0x00007870, 0x00030005, 0x000002aa, 0x00676d69, 0x00040005, 0x000002e5, 0x61726170, 0x0000006d,
    0x00060005, 0x000002f1, 0x465f6c67, 0x44676172, 0x68747065, 0x00000000, 0x00030005, 0x000002f5,
    0x00006b6b, 0x00030005, 0x00000308, 0x006c6f63, 0x00030047, 0x0000010e, 0x00000002, 0x00050048,
    0x0000010e, 0x00000000, 0x00000023, 0x00000000, 0x00050048, 0x0000010e, 0x00000001, 0x00000023,
    0x00000010, 0x00050048, 0x0000010e, 0x00000002, 0x00000023, 0x00000020, 0x00040047, 0x00000170,
    0x0000000b, 0x0000000f, 0x00030047, 0x00000177, 0x0000000e, 0x00040047, 0x00000177, 0x0000001e,
    0x00000001, 0x00030047, 0x0000019a, 0x0000000e, 0x00040047, 0x0000019a, 0x0000001e, 0x00000002,
    0x00030047, 0x000001a9, 0x0000000e, 0x00040047, 0x000001a9, 0x0000001e, 0x00000000, 0x00030047,
    0x000001d2, 0x0000000e, 0x00040047, 0x000001d2, 0x0000001e, 0x00000003, 0x00040047, 0x000001d5,
    0x00000006, 0x00000010, 0x00030047, 0x000001d6, 0x00000003, 0x00040048, 0x000001d6, 0x00000000,
    0x00000018, 0x00050048, 0x000001d6, 0x00000000, 0x00000023, 0x00000000, 0x00030047, 0x000001d8,
    0x00000018, 0x00040047, 0x000001d8, 0x00000021, 0x00000002, 0x00040047, 0x000001d8, 0x00000022,
    0x00000000, 0x00040047, 0x0000027f, 0x00000006, 0x00000010, 0x00030047, 0x00000280, 0x00000002,
    0x00050048, 0x00000280, 0x00000000, 0x00000023, 0x00000000, 0x00040047, 0x00000282, 0x00000021,
    0x00000000, 0x00040047, 0x00000282, 0x00000022, 0x00000000, 0x00040047, 0x000002a7, 0x00000006,
    0x00000004, 0x00030047, 0x000002a8, 0x00000003, 0x00040048, 0x000002a8, 0x00000000, 0x00000018,
    0x00050048, 0x000002a8, 0x00000000, 0x00000023, 0x00000000, 0x00030047, 0x000002aa, 0x00000018,
    0x00040047, 0x000002aa, 0x00000021, 0x00000001, 0x00040047, 0x000002aa, 0x00000022, 0x00000000,
    0x00040047, 0x000002f1, 0x0000000b, 0x00000016, 0x00040047, 0x00000308, 0x0000001e, 0x00000000,
    0x00020013, 0x00000002, 0x00030021, 0x00000003, 0x00000002, 0x00040015, 0x00000006, 0x00000020,
    0x00000001, 0x00040017, 0x00000007, 0x00000006, 0x00000002, 0x00040020, 0x00000008, 0x00000007,
    0x00000007, 0x00020014, 0x00000009, 0x00060021, 0x0000000a, 0x00000009, 0x00000008, 0x00000008,
    0x00000008, 0x00040015, 0x00000010, 0x00000020, 0x00000000, 0x00040020, 0x00000011, 0x00000007,
    0x00000010, 0x00040021, 0x00000012, 0x00000010, 0x00000011, 0x00040020, 0x00000016, 0x00000007,
    0x00000006, 0x00050021, 0x00000017, 0x00000010, 0x00000011, 0x00000016, 0x00070021, 0x0000001c,
    0x00000010, 0x00000011, 0x00000016, 0x00000016, 0x00000011, 0x00040021, 0x00000023, 0x00000010,
    0x00000008, 0x00040015, 0x00000027, 0x00000040, 0x00000001, 0x00040020, 0x00000028, 0x00000007,
    0x00000027, 0x0004002b, 0x00000010, 0x0000002a, 0x00000000, 0x0004002b, 0x00000010, 0x00000032,
    0x00000001, 0x0004002b, 0x00000006, 0x0000003b, 0x00000020, 0x0004002b, 0x00000006, 0x0000003f,
    0x00000010, 0x0004002b, 0x00000006, 0x00000041, 0x00000002, 0x0005002b, 0x00000027, 0x00000055,
    0x00000000, 0x00000000, 0x00030016, 0x0000006f, 0x00000020, 0x0004002b, 0x00000006, 0x0000007e,
    0x00000001, 0x0004002b, 0x00000006, 0x0000009a, 0x00000000, 0x0004002b, 0x00000010, 0x000000a7,
    0x000000ff, 0x0004002b, 0x00000006, 0x000000b6, 0x00000040, 0x0004002b, 0x00000010, 0x000000b9,
    0x00001000, 0x0004002b, 0x00000006, 0x000000c1, 0x000000ff, 0x0004002b, 0x00000006, 0x000000c4,
    0x00000080, 0x0004002b, 0x00000006, 0x000000cb, 0x00000004, 0x0004002b, 0x00000006, 0x000000ef,
    0x00000003, 0x0004002b, 0x00000010, 0x00000102, 0x00000002, 0x00040017, 0x0000010c, 0x0000006f,
    0x00000002, 0x00040017, 0x0000010d, 0x00000006, 0x00000004, 0x0005001e, 0x0000010e, 0x0000010c,
    0x0000010d, 0x00000006, 0x00040020, 0x0000010f, 0x00000009, 0x0000010e, 0x0004003b, 0x0000010f,
    0x00000110, 0x00000009, 0x00040020, 0x00000111, 0x00000009, 0x00000006, 0x0004002b, 0x00000010,
    0x00000143, 0x00000003, 0x00040017, 0x0000016e, 0x0000006f, 0x00000004, 0x00040020, 0x0000016f,
    0x00000001, 0x0000016e, 0x0004003b, 0x0000016f, 0x00000170, 0x00000001, 0x00040017, 0x00000175,
    0x00000010, 0x00000002, 0x00040020, 0x00000176, 0x00000001, 0x00000175, 0x0004003b, 0x00000176,
    0x00000177, 0x00000001, 0x00040020, 0x00000178, 0x00000001, 0x00000010, 0x0004002b, 0x00000006,
    0x0000017d, 0x0000001e, 0x00040020, 0x0000017f, 0x00000007, 0x0000006f, 0x0004002b, 0x0000006f,
    0x00000181, 0x00000000, 0x0004002b, 0x00000006, 0x0000018f, 0x00000018, 0x00040020, 0x00000199,
    0x00000001, 0x0000010d, 0x0004003b, 0x00000199, 0x0000019a, 0x00000001, 0x00040020, 0x000001a8,
    0x00000001, 0x00000007, 0x0004003b, 0x000001a8, 0x000001a9, 0x00000001, 0x00040017, 0x000001c9,
    0x00000010, 0x00000004, 0x00040020, 0x000001ca, 0x00000007, 0x000001c9, 0x00040020, 0x000001d1,
    0x00000001, 0x000001c9, 0x0004003b, 0x000001d1, 0x000001d2, 0x00000001, 0x0003001d, 0x000001d5,
    0x000001c9, 0x0003001e, 0x000001d6, 0x000001d5, 0x00040020, 0x000001d7, 0x00000002, 0x000001d6,
    0x0004003b, 0x000001d7, 0x000001d8, 0x00000002, 0x00040020, 0x000001db, 0x00000002, 0x000001c9,
    0x0004002b, 0x00000006, 0x000001f6, 0x00000006, 0x0004002b, 0x00000006, 0x000001f8, 0x00ffffff,
    0x0004002b, 0x0000006f, 0x000001fb, 0x4b800000, 0x00040020, 0x00000205, 0x00000001, 0x00000006,
    0x0004002b, 0x00000010, 0x00000210, 0x30000000, 0x0004002b, 0x00000010, 0x00000217, 0x003fffff,
    0x0004002b, 0x00000010, 0x0000023d, 0x20000000, 0x0004002b, 0x00000010, 0x00000243, 0x000007ff,
    0x0004002b, 0x00000010, 0x0000024c, 0x0000007f, 0x0004002b, 0x00000006, 0x00000254, 0x0000000b,
    0x0004002b, 0x00000006, 0x0000027a, 0x00000016, 0x0004002b, 0x00000010, 0x0000027e, 0x000000a1,
    0x0004001c, 0x0000027f, 0x000001c9, 0x0000027e, 0x0003001e, 0x00000280, 0x0000027f, 0x00040020,
    0x00000281, 0x00000002, 0x00000280, 0x0004003b, 0x00000281, 0x00000282, 0x00000002, 0x00040020,
    0x00000286, 0x00000002, 0x00000010, 0x0004002b, 0x00000010, 0x0000028c, 0x00000008, 0x0004002b,
    0x00000010, 0x00000291, 0x00000080, 0x0003001d, 0x000002a7, 0x00000010, 0x0003001e, 0x000002a8,
    0x000002a7, 0x00040020, 0x000002a9, 0x00000002, 0x000002a8, 0x0004003b, 0x000002a9, 0x000002aa,
    0x00000002, 0x00040020, 0x000002f0, 0x00000003, 0x0000006f, 0x0004003b, 0x000002f0, 0x000002f1,
    0x00000003, 0x00040017, 0x000002f3, 0x00000010, 0x00000003, 0x00040020, 0x000002f4, 0x00000007,
    0x000002f3, 0x0004002b, 0x00000006, 0x000002fa, 0x00000008, 0x00040020, 0x00000307, 0x00000003,
    0x0000016e, 0x0004003b, 0x00000307, 0x00000308, 0x00000003, 0x00040017, 0x0000030a, 0x0000006f,
    0x00000003, 0x0004002b, 0x0000006f, 0x00000312, 0x437f0000, 0x00050036, 0x00000002, 0x00000004,
    0x00000000, 0x00000003, 0x000200f8, 0x00000005, 0x0004003b, 0x00000008, 0x0000016d, 0x00000007,
    0x0004003b, 0x00000011, 0x00000174, 0x00000007, 0x0004003b, 0x00000011, 0x0000017b, 0x00000007,
    0x0004003b, 0x0000017f, 0x00000180, 0x00000007, 0x0004003b, 0x00000011, 0x00000182, 0x00000007,
    0x0004003b, 0x00000008, 0x0000019b, 0x00000007, 0x0004003b, 0x00000008, 0x0000019e, 0x00000007,
    0x0004003b, 0x00000008, 0x000001a1, 0x00000007, 0x0004003b, 0x00000008, 0x000001aa, 0x00000007,
    0x0004003b, 0x00000008, 0x000001ad, 0x00000007, 0x0004003b, 0x00000008, 0x000001af, 0x00000007,
    0x0004003b, 0x00000008, 0x000001b7, 0x00000007, 0x0004003b, 0x00000008, 0x000001b9, 0x00000007,
    0x0004003b, 0x00000008, 0x000001bc, 0x00000007, 0x0004003b, 0x000001ca, 0x000001cb, 0x00000007,
    0x0004003b, 0x000001ca, 0x000001ce, 0x00000007, 0x0004003b, 0x00000011, 0x000001df, 0x00000007,
    0x0004003b, 0x00000016, 0x00000202, 0x00000007, 0x0004003b, 0x00000016, 0x00000209, 0x00000007,
    0x0004003b, 0x00000016, 0x00000215, 0x00000007, 0x0004003b, 0x00000016, 0x0000022b, 0x00000007,
    0x0004003b, 0x00000016, 0x0000022f, 0x00000007, 0x0004003b, 0x00000011, 0x00000233, 0x00000007,
    0x0004003b, 0x00000011, 0x00000246, 0x00000007, 0x0004003b, 0x00000016, 0x00000248, 0x00000007,
    0x0004003b, 0x00000011, 0x00000258, 0x00000007, 0x0004003b, 0x00000016, 0x0000025a, 0x00000007,
    0x0004003b, 0x00000016, 0x0000025b, 0x00000007, 0x0004003b, 0x00000011, 0x0000025c, 0x00000007,
    0x0004003b, 0x00000016, 0x00000264, 0x00000007, 0x0004003b, 0x00000016, 0x00000268, 0x00000007,
    0x0004003b, 0x00000016, 0x00000270, 0x00000007, 0x0004003b, 0x00000011, 0x00000278, 0x00000007,
    0x0004003b, 0x00000011, 0x0000027d, 0x00000007, 0x0004003b, 0x00000011, 0x0000029f, 0x00000007,
    0x0004003b, 0x00000011, 0x000002a6, 0x00000007, 0x0004003b, 0x00000008, 0x000002e5, 0x00000007,
    0x0004003b, 0x000002f4, 0x000002f5, 0x00000007, 0x0004003d, 0x0000016e, 0x00000171, 0x00000170,
    0x0007004f, 0x0000010c, 0x00000172, 0x00000171, 0x00000171, 0x00000000, 0x00000001, 0x0004006e,
    0x00000007, 0x00000173, 0x00000172, 0x0003003e, 0x0000016d, 0x00000173, 0x00050041, 0x00000178,
    0x00000179, 0x00000177, 0x00000032, 0x0004003d, 0x00000010, 0x0000017a, 0x00000179, 0x0003003e,
    0x00000174, 0x0000017a, 0x0004003d, 0x00000010, 0x0000017c, 0x00000174, 0x000500c2, 0x00000010,
    0x0000017e, 0x0000017c, 0x0000017d, 0x0003003e, 0x0000017b, 0x0000017e, 0x0003003e, 0x00000180,
    0x00000181, 0x0003003e, 0x00000182, 0x000000a7, 0x0004003d, 0x00000010, 0x00000183, 0x0000017b,
    0x000500aa, 0x00000009, 0x00000184, 0x00000183, 0x0000002a, 0x0004003d, 0x00000010, 0x00000185,
    0x00000174, 0x000500aa, 0x00000009, 0x00000186, 0x00000185, 0x0000002a, 0x000500a7, 0x00000009,
    0x00000187, 0x00000184, 0x00000186, 0x0004003d, 0x00000010, 0x00000188, 0x0000017b, 0x000500aa,
    0x00000009, 0x00000189, 0x00000188, 0x00000032, 0x000500a6, 0x00000009, 0x0000018a, 0x00000187,
    0x00000189, 0x000300f7, 0x0000018c, 0x00000000, 0x000400fa, 0x0000018a, 0x0000018b, 0x0000018c,
    0x000200f8, 0x0000018b, 0x00050041, 0x00000178, 0x0000018d, 0x00000177, 0x0000002a, 0x0004003d,
    0x00000010, 0x0000018e, 0x0000018d, 0x000500c2, 0x00000010, 0x00000190, 0x0000018e, 0x0000018f,
    0x00050082, 0x00000010, 0x00000191, 0x000000a7, 0x00000190, 0x0003003e, 0x00000182, 0x00000191,
    0x000200f9, 0x0000018c, 0x000200f8, 0x0000018c, 0x0004003d, 0x00000010, 0x00000192, 0x00000174,
    0x000500ab, 0x00000009, 0x00000193, 0x00000192, 0x0000002a, 0x0004003d, 0x00000010, 0x00000194,
    0x0000017b, 0x000500aa, 0x00000009, 0x00000195, 0x00000194, 0x0000002a, 0x000500a7, 0x00000009,
    0x00000196, 0x00000193, 0x00000195, 0x000300f7, 0x00000198, 0x00000000, 0x000400fa, 0x00000196,
    0x00000197, 0x000001fd, 0x000200f8, 0x00000197, 0x0004003d, 0x0000010d, 0x0000019c, 0x0000019a,
    0x0007004f, 0x00000007, 0x0000019d, 0x0000019c, 0x0000019c, 0x00000000, 0x00000001, 0x0003003e,
    0x0000019b, 0x0000019d, 0x0004003d, 0x0000010d, 0x0000019f, 0x0000019a, 0x0007004f, 0x00000007,
    0x000001a0, 0x0000019f, 0x0000019f, 0x00000002, 0x00000003, 0x0003003e, 0x0000019e, 0x000001a0,
    0x0004003d, 0x00000007, 0x000001a2, 0x0000016d, 0x0003003e, 0x000001a1, 0x000001a2, 0x00070039,
    0x00000009, 0x000001a3, 0x0000000e, 0x0000019b, 0x0000019e, 0x000001a1, 0x000400a8, 0x00000009,
    0x000001a4, 0x000001a3, 0x000400a8, 0x00000009, 0x000001a5, 0x000001a4, 0x000300f7, 0x000001a7,
    0x00000000, 0x000400fa, 0x000001a5, 0x000001a6, 0x000001a7, 0x000200f8, 0x000001a6, 0x0004003d,
    0x0000010d, 0x000001ab, 0x0000019a, 0x0007004f, 0x00000007, 0x000001ac, 0x000001ab, 0x000001ab,
    0x00000002, 0x00000003, 0x0003003e, 0x000001aa, 0x000001ac, 0x0004003d, 0x00000007, 0x000001ae,
    0x000001a9, 0x0003003e, 0x000001ad, 0x000001ae, 0x0004003d, 0x00000007, 0x000001b0, 0x0000016d,
    0x0003003e, 0x000001af, 0x000001b0, 0x00070039, 0x00000009, 0x000001b1, 0x0000000e, 0x000001aa,
    0x000001ad, 0x000001af, 0x000400a8, 0x00000009, 0x000001b2, 0x000001b1, 0x000200f9, 0x000001a7,
    0x000200f8, 0x000001a7, 0x000700f5, 0x00000009, 0x000001b3, 0x000001a4, 0x00000197, 0x000001b2,
    0x000001a6, 0x000400a8, 0x00000009, 0x000001b4, 0x000001b3, 0x000300f7, 0x000001b6, 0x00000000,
    0x000400fa, 0x000001b4, 0x000001b5, 0x000001b6, 0x000200f8, 0x000001b5, 0x0004003d, 0x00000007,
    0x000001b8, 0x000001a9, 0x0003003e, 0x000001b7, 0x000001b8, 0x0004003d, 0x0000010d, 0x000001ba,
    0x0000019a, 0x0007004f, 0x00000007, 0x000001bb, 0x000001ba, 0x000001ba, 0x00000000, 0x00000001,
    0x0003003e, 0x000001b9, 0x000001bb, 0x0004003d, 0x00000007, 0x000001bd, 0x0000016d, 0x0003003e,
    0x000001bc, 0x000001bd, 0x00070039, 0x00000009, 0x000001be, 0x0000000e, 0x000001b7, 0x000001b9,
    0x000001bc, 0x000400a8, 0x00000009, 0x000001bf, 0x000001be, 0x000200f9, 0x000001b6, 0x000200f8,
    0x000001b6, 0x000700f5, 0x00000009, 0x000001c0, 0x000001b3, 0x000001a7, 0x000001bf, 0x000001b5,
    0x000300f7, 0x000001c2, 0x00000000, 0x000400fa, 0x000001c0, 0x000001c1, 0x000001c2, 0x000200f8,
    0x000001c1, 0x000100fc, 0x000200f8, 0x000001c2, 0x0004003d, 0x00000010, 0x000001c4, 0x00000174,
    0x000500c7, 0x00000010, 0x000001c5, 0x000001c4, 0x00000102, 0x000500ab, 0x00000009, 0x000001c6,
    0x000001c5, 0x0000002a, 0x000300f7, 0x000001c8, 0x00000000, 0x000400fa, 0x000001c6, 0x000001c7,
    0x000001c8, 0x000200f8, 0x000001c7, 0x0004003d, 0x00000010, 0x000001cc, 0x00000174, 0x000500aa,
    0x00000009, 0x000001cd, 0x000001cc, 0x00000143, 0x000300f7, 0x000001d0, 0x00000000, 0x000400fa,
    0x000001cd, 0x000001cf, 0x000001d4, 0x000200f8, 0x000001cf, 0x0004003d, 0x000001c9, 0x000001d3,
    0x000001d2, 0x0003003e, 0x000001ce, 0x000001d3, 0x000200f9, 0x000001d0, 0x000200f8, 0x000001d4,
    0x0004003d, 0x00000010, 0x000001d9, 0x00000174, 0x000500c2, 0x00000010, 0x000001da, 0x000001d9,
    0x00000041, 0x00060041, 0x000001db, 0x000001dc, 0x000001d8, 0x0000009a, 0x000001da, 0x0004003d,
    0x000001c9, 0x000001dd, 0x000001dc, 0x0003003e, 0x000001ce, 0x000001dd, 0x000200f9, 0x000001d0,
    0x000200f8, 0x000001d0, 0x0004003d, 0x000001c9, 0x000001de, 0x000001ce, 0x0003003e, 0x000001cb,
    0x000001de, 0x00050041, 0x00000011, 0x000001e0, 0x000001cb, 0x00000102, 0x0004003d, 0x00000010,
    0x000001e1, 0x000001e0, 0x00050041, 0x00000011, 0x000001e2, 0x000001cb, 0x0000002a, 0x0004003d,
    0x00000010, 0x000001e3, 0x000001e2, 0x00050041, 0x00000016, 0x000001e4, 0x0000016d, 0x0000002a,
    0x0004003d, 0x00000006, 0x000001e5, 0x000001e4, 0x00050084, 0x00000006, 0x000001e6, 0x00000041,
    0x000001e5, 0x00050080, 0x00000006, 0x000001e7, 0x000001e6, 0x0000007e, 0x0004007c, 0x00000010,
    0x000001e8, 0x000001e7, 0x00050084, 0x00000010, 0x000001e9, 0x000001e3, 0x000001e8, 0x00050080,
    0x00000010, 0x000001ea, 0x000001e1, 0x000001e9, 0x00050041, 0x00000011, 0x000001eb, 0x000001cb,
    0x00000032, 0x0004003d, 0x00000010, 0x000001ec, 0x000001eb, 0x00050041, 0x00000016, 0x000001ed,
    0x0000016d, 0x00000032, 0x0004003d, 0x00000006, 0x000001ee, 0x000001ed, 0x00050084, 0x00000006,
    0x000001ef, 0x00000041, 0x000001ee, 0x00050080, 0x00000006, 0x000001f0, 0x000001ef, 0x0000007e,
    0x0004007c, 0x00000010, 0x000001f1, 0x000001f0, 0x00050084, 0x00000010, 0x000001f2, 0x000001ec,
    0x000001f1, 0x00050080, 0x00000010, 0x000001f3, 0x000001ea, 0x000001f2, 0x0003003e, 0x000001df,
    0x000001f3, 0x0004003d, 0x00000010, 0x000001f4, 0x000001df, 0x0004007c, 0x00000006, 0x000001f5,
    0x000001f4, 0x000500c3, 0x00000006, 0x000001f7, 0x000001f5, 0x000001f6, 0x0008000c, 0x00000006,
    0x000001f9, 0x00000001, 0x0000002d, 0x000001f7, 0x0000009a, 0x000001f8, 0x0004006f, 0x0000006f,
    0x000001fa, 0x000001f9, 0x00050088, 0x0000006f, 0x000001fc, 0x000001fa, 0x000001fb, 0x0003003e,
    0x00000180, 0x000001fc, 0x000200f9, 0x000001c8, 0x000200f8, 0x000001c8, 0x000200f9, 0x00000198,
    0x000200f8, 0x000001fd, 0x0004003d, 0x00000010, 0x000001fe, 0x0000017b, 0x000500aa, 0x00000009,
    0x000001ff, 0x000001fe, 0x00000032, 0x000300f7, 0x00000201, 0x00000000, 0x000400fa, 0x000001ff,
    0x00000200, 0x0000025f, 0x000200f8, 0x00000200, 0x00050041, 0x00000016, 0x00000203, 0x0000016d,
    0x0000002a, 0x0004003d, 0x00000006, 0x00000204, 0x00000203, 0x00050041, 0x00000205, 0x00000206,
    0x000001a9, 0x0000002a, 0x0004003d, 0x00000006, 0x00000207, 0x00000206, 0x00050082, 0x00000006,
    0x00000208, 0x00000204, 0x00000207, 0x0003003e, 0x00000202, 0x00000208, 0x00050041, 0x00000016,
    0x0000020a, 0x0000016d, 0x00000032, 0x0004003d, 0x00000006, 0x0000020b, 0x0000020a, 0x00050041,
    0x00000205, 0x0000020c, 0x000001a9, 0x00000032, 0x0004003d, 0x00000006, 0x0000020d, 0x0000020c,
    0x00050082, 0x00000006, 0x0000020e, 0x0000020b, 0x0000020d, 0x0003003e, 0x00000209, 0x0000020e,
    0x0004003d, 0x00000010, 0x0000020f, 0x00000174, 0x000500c7, 0x00000010, 0x00000211, 0x0000020f,
    0x00000210, 0x000500aa, 0x00000009, 0x00000212, 0x00000211, 0x0000002a, 0x000300f7, 0x00000214,
    0x00000000, 0x000400fa, 0x00000212, 0x00000213, 0x0000022a, 0x000200f8, 0x00000213, 0x0004003d,
    0x00000010, 0x00000216, 0x00000174, 0x000500c7, 0x00000010, 0x00000218, 0x00000216, 0x00000217,
    0x0004007c, 0x00000006, 0x00000219, 0x00000218, 0x0003003e, 0x00000215, 0x00000219, 0x0004003d,
    0x00000006, 0x0000021a, 0x00000202, 0x0004003d, 0x00000006, 0x0000021b, 0x00000202, 0x00050084,
    0x00000006, 0x0000021c, 0x0000021a, 0x0000021b, 0x0004003d, 0x00000006, 0x0000021d, 0x00000209,
    0x0004003d, 0x00000006, 0x0000021e, 0x00000209, 0x00050084, 0x00000006, 0x0000021f, 0x0000021d,
    0x0000021e, 0x00050080, 0x00000006, 0x00000220, 0x0000021c, 0x0000021f, 0x0004003d, 0x00000006,
    0x00000221, 0x00000215, 0x0004003d, 0x00000006, 0x00000222, 0x00000215, 0x00050084, 0x00000006,
    0x00000223, 0x00000221, 0x00000222, 0x0004003d, 0x00000006, 0x00000224, 0x00000215, 0x00050080,
    0x00000006, 0x00000225, 0x00000223, 0x00000224, 0x000500ad, 0x00000009, 0x00000226, 0x00000220,
    0x00000225, 0x000300f7, 0x00000228, 0x00000000, 0x000400fa, 0x00000226, 0x00000227, 0x00000228,
    0x000200f8, 0x00000227, 0x000100fc, 0x000200f8, 0x00000228, 0x000200f9, 0x00000214, 0x000200f8,
    0x0000022a, 0x0004003d, 0x00000006, 0x0000022c, 0x00000202, 0x00050084, 0x00000006, 0x0000022d,
    0x00000041, 0x0000022c, 0x00050080, 0x00000006, 0x0000022e, 0x0000022d, 0x0000007e, 0x0003003e,
    0x0000022b, 0x0000022e, 0x0004003d, 0x00000006, 0x00000230, 0x00000209, 0x00050084, 0x00000006,
    0x00000231, 0x00000041, 0x00000230, 0x00050080, 0x00000006, 0x00000232, 0x00000231, 0x0000007e,
    0x0003003e, 0x0000022f, 0x00000232, 0x0004003d, 0x00000006, 0x00000234, 0x0000022b, 0x0004003d,
    0x00000006, 0x00000235, 0x0000022b, 0x00050084, 0x00000006, 0x00000236, 0x00000234, 0x00000235,
    0x0004003d, 0x00000006, 0x00000237, 0x0000022f, 0x0004003d, 0x00000006, 0x00000238, 0x0000022f,
    0x00050084, 0x00000006, 0x00000239, 0x00000237, 0x00000238, 0x00050080, 0x00000006, 0x0000023a,
    0x00000236, 0x00000239, 0x0004007c, 0x00000010, 0x0000023b, 0x0000023a, 0x0003003e, 0x00000233,
    0x0000023b, 0x0004003d, 0x00000010, 0x0000023c, 0x00000174, 0x000500c7, 0x00000010, 0x0000023e,
    0x0000023c, 0x0000023d, 0x000500ab, 0x00000009, 0x0000023f, 0x0000023e, 0x0000002a, 0x000300f7,
    0x00000241, 0x00000000, 0x000400fa, 0x0000023f, 0x00000240, 0x0000024f, 0x000200f8, 0x00000240,
    0x0004003d, 0x00000010, 0x00000242, 0x00000174, 0x000500c7, 0x00000010, 0x00000244, 0x00000242,
    0x00000243, 0x0004007c, 0x00000006, 0x00000245, 0x00000244, 0x0004003d, 0x00000010, 0x00000247,
    0x00000233, 0x0003003e, 0x00000246, 0x00000247, 0x0003003e, 0x00000248, 0x00000245, 0x00060039,
    0x00000010, 0x00000249, 0x0000001a, 0x00000246, 0x00000248, 0x0004003d, 0x00000010, 0x0000024a,
    0x00000182, 0x00050084, 0x00000010, 0x0000024b, 0x00000249, 0x0000024a, 0x00050080, 0x00000010,
    0x0000024d, 0x0000024b, 0x0000024c, 0x00050086, 0x00000010, 0x0000024e, 0x0000024d, 0x000000a7,
    0x0003003e, 0x00000182, 0x0000024e, 0x000200f9, 0x00000241, 0x000200f8, 0x0000024f, 0x0004003d,
    0x00000010, 0x00000250, 0x00000174, 0x000500c7, 0x00000010, 0x00000251, 0x00000250, 0x00000243,
    0x0004007c, 0x00000006, 0x00000252, 0x00000251, 0x0004003d, 0x00000010, 0x00000253, 0x00000174,
    0x000500c2, 0x00000010, 0x00000255, 0x00000253, 0x00000254, 0x000500c7, 0x00000010, 0x00000256,
    0x00000255, 0x00000243, 0x0004007c, 0x00000006, 0x00000257, 0x00000256, 0x0004003d, 0x00000010,
    0x00000259, 0x00000233, 0x0003003e, 0x00000258, 0x00000259, 0x0003003e, 0x0000025a, 0x00000252,
    0x0003003e, 0x0000025b, 0x00000257, 0x0004003d, 0x00000010, 0x0000025d, 0x00000182, 0x0003003e,
    0x0000025c, 0x0000025d, 0x00080039, 0x00000010, 0x0000025e, 0x00000021, 0x00000258, 0x0000025a,
    0x0000025b, 0x0000025c, 0x0003003e, 0x00000182, 0x0000025e, 0x000200f9, 0x00000241, 0x000200f8,
    0x00000241, 0x000200f9, 0x00000214, 0x000200f8, 0x00000214, 0x000200f9, 0x00000201, 0x000200f8,
    0x0000025f, 0x0004003d, 0x00000010, 0x00000260, 0x0000017b, 0x000500aa, 0x00000009, 0x00000261,
    0x00000260, 0x00000102, 0x000300f7, 0x00000263, 0x00000000, 0x000400fa, 0x00000261, 0x00000262,
    0x00000263, 0x000200f8, 0x00000262, 0x0004003d, 0x00000010, 0x00000265, 0x00000174, 0x000500c7,
    0x00000010, 0x00000266, 0x00000265, 0x00000217, 0x0004007c, 0x00000006, 0x00000267, 0x00000266,
    0x0003003e, 0x00000264, 0x00000267, 0x00050041, 0x00000016, 0x00000269, 0x0000016d, 0x0000002a,
    0x0004003d, 0x00000006, 0x0000026a, 0x00000269, 0x00050041, 0x00000205, 0x0000026b, 0x000001a9,
    0x0000002a, 0x0004003d, 0x00000006, 0x0000026c, 0x0000026b, 0x00050082, 0x00000006, 0x0000026d,
    0x0000026a, 0x0000026c, 0x0004003d, 0x00000006, 0x0000026e, 0x00000264, 0x00050087, 0x00000006,
    0x0000026f, 0x0000026d, 0x0000026e, 0x0003003e, 0x00000268, 0x0000026f, 0x00050041, 0x00000016,
    0x00000271, 0x0000016d, 0x00000032, 0x0004003d, 0x00000006, 0x00000272, 0x00000271, 0x00050041,
    0x00000205, 0x00000273, 0x000001a9, 0x00000032, 0x0004003d, 0x00000006, 0x00000274, 0x00000273,
    0x00050082, 0x00000006, 0x00000275, 0x00000272, 0x00000274, 0x0004003d, 0x00000006, 0x00000276,
    0x00000264, 0x00050087, 0x00000006, 0x00000277, 0x00000275, 0x00000276, 0x0003003e, 0x00000270,
    0x00000277, 0x0004003d, 0x00000010, 0x00000279, 0x00000174, 0x000500c2, 0x00000010, 0x0000027b,
    0x00000279, 0x0000027a, 0x000500c7, 0x00000010, 0x0000027c, 0x0000027b, 0x000000a7, 0x0003003e,
    0x00000278, 0x0000027c, 0x0004003d, 0x00000010, 0x00000283, 0x00000278, 0x0004003d, 0x00000006,
    0x00000284, 0x00000270, 0x000500c3, 0x00000006, 0x00000285, 0x00000284, 0x00000041, 0x00070041,
    0x00000286, 0x00000287, 0x00000282, 0x0000009a, 0x00000283, 0x00000285, 0x0004003d, 0x00000010,
    0x00000288, 0x00000287, 0x0004003d, 0x00000006, 0x00000289, 0x00000270, 0x000500c7, 0x00000006,
    0x0000028a, 0x00000289, 0x000000ef, 0x0004007c, 0x00000010, 0x0000028b, 0x0000028a, 0x00050084,
    0x00000010, 0x0000028d, 0x0000028b, 0x0000028c, 0x000500c2, 0x00000010, 0x0000028e, 0x00000288,
    0x0000028d, 0x000500c7, 0x00000010, 0x0000028f, 0x0000028e, 0x000000a7, 0x0003003e, 0x0000027d,
    0x0000028f, 0x0004003d, 0x00000010, 0x00000290, 0x0000027d, 0x0004003d, 0x00000006, 0x00000292,
    0x00000268, 0x0004007c, 0x00000010, 0x00000293, 0x00000292, 0x000500c2, 0x00000010, 0x00000294,
    0x00000291, 0x00000293, 0x000500c7, 0x00000010, 0x00000295, 0x00000290, 0x00000294, 0x000500aa,
    0x00000009, 0x00000296, 0x00000295, 0x0000002a, 0x000300f7, 0x00000298, 0x00000000, 0x000400fa,
    0x00000296, 0x00000297, 0x00000298, 0x000200f8, 0x00000297, 0x000100fc, 0x000200f8, 0x00000298,
    0x000200f9, 0x00000263, 0x000200f8, 0x00000263, 0x000200f9, 0x00000201, 0x000200f8, 0x00000201,
    0x000200f9, 0x00000198, 0x000200f8, 0x00000198, 0x0004003d, 0x00000010, 0x0000029a, 0x00000182,
    0x000500aa, 0x00000009, 0x0000029b, 0x0000029a, 0x0000002a, 0x000300f7, 0x0000029d, 0x00000000,
    0x000400fa, 0x0000029b, 0x0000029c, 0x0000029d, 0x000200f8, 0x0000029c, 0x000100fc, 0x000200f8,
    0x0000029d, 0x00050041, 0x00000178, 0x000002a0, 0x00000177, 0x0000002a, 0x0004003d, 0x00000010,
    0x000002a1, 0x000002a0, 0x0003003e, 0x0000029f, 0x000002a1, 0x0004003d, 0x00000010, 0x000002a2,
    0x0000017b, 0x000500aa, 0x00000009, 0x000002a3, 0x000002a2, 0x00000143, 0x000300f7, 0x000002a5,
    0x00000000, 0x000400fa, 0x000002a3, 0x000002a4, 0x000002a5, 0x000200f8, 0x000002a4, 0x00050041,
    0x00000178, 0x000002ab, 0x00000177, 0x0000002a, 0x0004003d, 0x00000010, 0x000002ac, 0x000002ab,
    0x00050041, 0x00000016, 0x000002ad, 0x0000016d, 0x00000032, 0x0004003d, 0x00000006, 0x000002ae,
    0x000002ad, 0x00050041, 0x00000205, 0x000002af, 0x000001a9, 0x00000032, 0x0004003d, 0x00000006,
    0x000002b0, 0x000002af, 0x00050082, 0x00000006, 0x000002b1, 0x000002ae, 0x000002b0, 0x0004007c,
    0x00000010, 0x000002b2, 0x000002b1, 0x0004003d, 0x00000010, 0x000002b3, 0x00000174, 0x000500c7,
    0x00000010, 0x000002b4, 0x000002b3, 0x00000217, 0x00050084, 0x00000010, 0x000002b5, 0x000002b2,
    0x000002b4, 0x00050080, 0x00000010, 0x000002b6, 0x000002ac, 0x000002b5, 0x00050041, 0x00000016,
    0x000002b7, 0x0000016d, 0x0000002a, 0x0004003d, 0x00000006, 0x000002b8, 0x000002b7, 0x00050041,
    0x00000205, 0x000002b9, 0x000001a9, 0x0000002a, 0x0004003d, 0x00000006, 0x000002ba, 0x000002b9,
    0x00050082, 0x00000006, 0x000002bb, 0x000002b8, 0x000002ba, 0x0004007c, 0x00000010, 0x000002bc,
    0x000002bb, 0x00050080, 0x00000010, 0x000002bd, 0x000002b6, 0x000002bc, 0x00060041, 0x00000286,
    0x000002be, 0x000002aa, 0x0000009a, 0x000002bd, 0x0004003d, 0x00000010, 0x000002bf, 0x000002be,
    0x0003003e, 0x000002a6, 0x000002bf, 0x0004003d, 0x00000010, 0x000002c0, 0x000002a6, 0x000500c2,
    0x00000010, 0x000002c1, 0x000002c0, 0x0000018f, 0x0003003e, 0x00000182, 0x000002c1, 0x0004003d,
    0x00000010, 0x000002c2, 0x00000174, 0x000500c7, 0x00000010, 0x000002c3, 0x000002c2, 0x0000023d,
    0x000500ab, 0x00000009, 0x000002c4, 0x000002c3, 0x0000002a, 0x000300f7, 0x000002c6, 0x00000000,
    0x000400fa, 0x000002c4, 0x000002c5, 0x000002cc, 0x000200f8, 0x000002c5, 0x0004003d, 0x00000010,
    0x000002c7, 0x00000182, 0x000500aa, 0x00000009, 0x000002c8, 0x000002c7, 0x0000002a, 0x000300f7,
    0x000002ca, 0x00000000, 0x000400fa, 0x000002c8, 0x000002c9, 0x000002ca, 0x000200f8, 0x000002c9,
    0x000100fc, 0x000200f8, 0x000002ca, 0x000200f9, 0x000002c6, 0x000200f8, 0x000002cc, 0x0004003d,
    0x00000010, 0x000002cd, 0x00000182, 0x000500b0, 0x00000009, 0x000002ce, 0x000002cd, 0x00000291,
    0x000300f7, 0x000002d0, 0x00000000, 0x000400fa, 0x000002ce, 0x000002cf, 0x000002d0, 0x000200f8,
    0x000002cf, 0x000100fc, 0x000200f8, 0x000002d0, 0x0003003e, 0x00000182, 0x000000a7, 0x000200f9,
    0x000002c6, 0x000200f8, 0x000002c6, 0x0004003d, 0x00000010, 0x000002d2, 0x000002a6, 0x0003003e,
    0x0000029f, 0x000002d2, 0x000200f9, 0x000002a5, 0x000200f8, 0x000002a5, 0x00050041, 0x00000111,
    0x000002d3, 0x00000110, 0x00000041, 0x0004003d, 0x00000006, 0x000002d4, 0x000002d3, 0x000500ad,
    0x00000009, 0x000002d5, 0x000002d4, 0x0000009a, 0x000300f7, 0x000002d7, 0x00000000, 0x000400fa,
    0x000002d5, 0x000002d6, 0x000002d7, 0x000200f8, 0x000002d6, 0x0004003d, 0x00000010, 0x000002d8,
    0x0000017b, 0x000500aa, 0x00000009, 0x000002d9, 0x000002d8, 0x0000002a, 0x000300f7, 0x000002db,
    0x00000000, 0x000400fa, 0x000002d9, 0x000002da, 0x000002db, 0x000200f8, 0x000002da, 0x0004003d,
    0x00000010, 0x000002dc, 0x00000174, 0x000500c7, 0x00000010, 0x000002dd, 0x000002dc, 0x00000102,
    0x000500ab, 0x00000009, 0x000002de, 0x000002dd, 0x0000002a, 0x000200f9, 0x000002db, 0x000200f8,
    0x000002db, 0x000700f5, 0x00000009, 0x000002df, 0x000002d9, 0x000002d6, 0x000002de, 0x000002da,
    0x000400a8, 0x00000009, 0x000002e0, 0x000002df, 0x000200f9, 0x000002d7, 0x000200f8, 0x000002d7,
    0x000700f5, 0x00000009, 0x000002e1, 0x000002d5, 0x000002a5, 0x000002e0, 0x000002db, 0x000300f7,
    0x000002e3, 0x00000000, 0x000400fa, 0x000002e1, 0x000002e2, 0x000002e3, 0x000200f8, 0x000002e2,
    0x0004003d, 0x00000010, 0x000002e4, 0x00000182, 0x0004003d, 0x00000007, 0x000002e6, 0x0000016d,
    0x0003003e, 0x000002e5, 0x000002e6, 0x00050039, 0x00000010, 0x000002e7, 0x00000025, 0x000002e5,
    0x00050084, 0x00000010, 0x000002e8, 0x000002e4, 0x000002e7, 0x00050080, 0x00000010, 0x000002e9,
    0x000002e8, 0x0000024c, 0x00050086, 0x00000010, 0x000002ea, 0x000002e9, 0x000000a7, 0x0003003e,
    0x00000182, 0x000002ea, 0x0004003d, 0x00000010, 0x000002eb, 0x00000182, 0x000500aa, 0x00000009,
    0x000002ec, 0x000002eb, 0x0000002a, 0x000300f7, 0x000002ee, 0x00000000, 0x000400fa, 0x000002ec,
    0x000002ed, 0x000002ee, 0x000200f8, 0x000002ed, 0x000100fc, 0x000200f8, 0x000002ee, 0x000200f9,
    0x000002e3, 0x000200f8, 0x000002e3, 0x0004003d, 0x0000006f, 0x000002f2, 0x00000180, 0x0003003e,
    0x000002f1, 0x000002f2, 0x0004003d, 0x00000010, 0x000002f6, 0x0000029f, 0x000500c2, 0x00000010,
    0x000002f7, 0x000002f6, 0x0000003f, 0x000500c7, 0x00000010, 0x000002f8, 0x000002f7, 0x000000a7,
    0x0004003d, 0x00000010, 0x000002f9, 0x0000029f, 0x000500c2, 0x00000010, 0x000002fb, 0x000002f9,
    0x000002fa, 0x000500c7, 0x00000010, 0x000002fc, 0x000002fb, 0x000000a7, 0x0004003d, 0x00000010,
    0x000002fd, 0x0000029f, 0x000500c7, 0x00000010, 0x000002fe, 0x000002fd, 0x000000a7, 0x00060050,
    0x000002f3, 0x000002ff, 0x000002f8, 0x000002fc, 0x000002fe, 0x0004003d, 0x00000010, 0x00000300,
    0x00000182, 0x00060050, 0x000002f3, 0x00000301, 0x00000300, 0x00000300, 0x00000300, 0x00050084,
    0x000002f3, 0x00000302, 0x000002ff, 0x00000301, 0x00060050, 0x000002f3, 0x00000303, 0x0000024c,
    0x0000024c, 0x0000024c, 0x00050080, 0x000002f3, 0x00000304, 0x00000302, 0x00000303, 0x00060050,
    0x000002f3, 0x00000305, 0x000000a7, 0x000000a7, 0x000000a7, 0x00050086, 0x000002f3, 0x00000306,
    0x00000304, 0x00000305, 0x0003003e, 0x000002f5, 0x00000306, 0x0004003d, 0x000002f3, 0x00000309,
    0x000002f5, 0x00040070, 0x0000030a, 0x0000030b, 0x00000309, 0x0004003d, 0x00000010, 0x0000030c,
    0x00000182, 0x00040070, 0x0000006f, 0x0000030d, 0x0000030c, 0x00050051, 0x0000006f, 0x0000030e,
    0x0000030b, 0x00000000, 0x00050051, 0x0000006f, 0x0000030f, 0x0000030b, 0x00000001, 0x00050051,
    0x0000006f, 0x00000310, 0x0000030b, 0x00000002, 0x00070050, 0x0000016e, 0x00000311, 0x0000030e,
    0x0000030f, 0x00000310, 0x0000030d, 0x00070050, 0x0000016e, 0x00000313, 0x00000312, 0x00000312,
    0x00000312, 0x00000312, 0x00050088, 0x0000016e, 0x00000314, 0x00000311, 0x00000313, 0x0003003e,
    0x00000308, 0x00000314, 0x000100fd, 0x00010038, 0x00050036, 0x00000009, 0x0000000e, 0x00000000,
    0x0000000a, 0x00030037, 0x00000008, 0x0000000b, 0x00030037, 0x00000008, 0x0000000c, 0x00030037,
    0x00000008, 0x0000000d, 0x000200f8, 0x0000000f, 0x0004003b, 0x00000028, 0x00000029, 0x00000007,
    0x0004003b, 0x00000028, 0x00000031, 0x00000007, 0x0004003b, 0x00000028, 0x00000039, 0x00000007,
    0x00050041, 0x00000016, 0x0000002b, 0x0000000c, 0x0000002a, 0x0004003d, 0x00000006, 0x0000002c,
    0x0000002b, 0x00050041, 0x00000016, 0x0000002d, 0x0000000b, 0x0000002a, 0x0004003d, 0x00000006,
    0x0000002e, 0x0000002d, 0x00050082, 0x00000006, 0x0000002f, 0x0000002c, 0x0000002e, 0x00040072,
    0x00000027, 0x00000030, 0x0000002f, 0x0003003e, 0x00000029, 0x00000030, 0x00050041, 0x00000016,
    0x00000033, 0x0000000c, 0x00000032, 0x0004003d, 0x00000006, 0x00000034, 0x00000033, 0x00050041,
    0x00000016, 0x00000035, 0x0000000b, 0x00000032, 0x0004003d, 0x00000006, 0x00000036, 0x00000035,
    0x00050082, 0x00000006, 0x00000037, 0x00000034, 0x00000036, 0x00040072, 0x00000027, 0x00000038,
    0x00000037, 0x0003003e, 0x00000031, 0x00000038, 0x0004003d, 0x00000027, 0x0000003a, 0x00000029,
    0x00050041, 0x00000016, 0x0000003c, 0x0000000d, 0x00000032, 0x0004003d, 0x00000006, 0x0000003d,
    0x0000003c, 0x00050084, 0x00000006, 0x0000003e, 0x0000003b, 0x0000003d, 0x00050080, 0x00000006,
    0x00000040, 0x0000003e, 0x0000003f, 0x00050041, 0x00000016, 0x00000042, 0x0000000b, 0x00000032,
    0x0004003d, 0x00000006, 0x00000043, 0x00000042, 0x00050084, 0x00000006, 0x00000044, 0x00000041,
    0x00000043, 0x00050082, 0x00000006, 0x00000045, 0x00000040, 0x00000044, 0x00040072, 0x00000027,
    0x00000046, 0x00000045, 0x00050084, 0x00000027, 0x00000047, 0x0000003a, 0x00000046, 0x0004003d,
    0x00000027, 0x00000048, 0x00000031, 0x00050041, 0x00000016, 0x00000049, 0x0000000d, 0x0000002a,
    0x0004003d, 0x00000006, 0x0000004a, 0x00000049, 0x00050084, 0x00000006, 0x0000004b, 0x0000003b,
    0x0000004a, 0x00050080, 0x00000006, 0x0000004c, 0x0000004b, 0x0000003f, 0x00050041, 0x00000016,
    0x0000004d, 0x0000000b, 0x0000002a, 0x0004003d, 0x00000006, 0x0000004e, 0x0000004d, 0x00050084,
    0x00000006, 0x0000004f, 0x00000041, 0x0000004e, 0x00050082, 0x00000006, 0x00000050, 0x0000004c,
    0x0000004f, 0x00040072, 0x00000027, 0x00000051, 0x00000050, 0x00050084, 0x00000027, 0x00000052,
    0x00000048, 0x00000051, 0x00050082, 0x00000027, 0x00000053, 0x00000047, 0x00000052, 0x0003003e,
    0x00000039, 0x00000053, 0x0004003d, 0x00000027, 0x00000054, 0x00000039, 0x000500ad, 0x00000009,
    0x00000056, 0x00000054, 0x00000055, 0x000400a8, 0x00000009, 0x00000057, 0x00000056, 0x000300f7,
    0x00000059, 0x00000000, 0x000400fa, 0x00000057, 0x00000058, 0x00000059, 0x000200f8, 0x00000058,
    0x0004003d, 0x00000027, 0x0000005a, 0x00000039, 0x000500aa, 0x00000009, 0x0000005b, 0x0000005a,
    0x00000055, 0x000300f7, 0x0000005d, 0x00000000, 0x000400fa, 0x0000005b, 0x0000005c, 0x0000005d,
    0x000200f8, 0x0000005c, 0x0004003d, 0x00000027, 0x0000005e, 0x00000031, 0x000500ad, 0x00000009,
    0x0000005f, 0x0000005e, 0x00000055, 0x000400a8, 0x00000009, 0x00000060, 0x0000005f, 0x000300f7,
    0x00000062, 0x00000000, 0x000400fa, 0x00000060, 0x00000061, 0x00000062, 0x000200f8, 0x00000061,
    0x0004003d, 0x00000027, 0x00000063, 0x00000031, 0x000500aa, 0x00000009, 0x00000064, 0x00000063,
    0x00000055, 0x0004003d, 0x00000027, 0x00000065, 0x00000029, 0x000500b1, 0x00000009, 0x00000066,
    0x00000065, 0x00000055, 0x000500a7, 0x00000009, 0x00000067, 0x00000064, 0x00000066, 0x000200f9,
    0x00000062, 0x000200f8, 0x00000062, 0x000700f5, 0x00000009, 0x00000068, 0x0000005f, 0x0000005c,
    0x00000067, 0x00000061, 0x000200f9, 0x0000005d, 0x000200f8, 0x0000005d, 0x000700f5, 0x00000009,
    0x00000069, 0x0000005b, 0x00000058, 0x00000068, 0x00000062, 0x000200f9, 0x00000059, 0x000200f8,
    0x00000059, 0x000700f5, 0x00000009, 0x0000006a, 0x00000056, 0x0000000f, 0x00000069, 0x0000005d,
    0x000200fe, 0x0000006a, 0x00010038, 0x00050036, 0x00000010, 0x00000014, 0x00000000, 0x00000012,
    0x00030037, 0x00000011, 0x00000013, 0x000200f8, 0x00000015, 0x0004003b, 0x00000011, 0x0000006d,
    0x00000007, 0x0004003d, 0x00000010, 0x0000006e, 0x00000013, 0x00040070, 0x0000006f, 0x00000070,
    0x0000006e, 0x0006000c, 0x0000006f, 0x00000071, 0x00000001, 0x0000001f, 0x00000070, 0x0004006d,
    0x00000010, 0x00000072, 0x00000071, 0x0003003e, 0x0000006d, 0x00000072, 0x000200f9, 0x00000073,
    0x000200f8, 0x00000073, 0x000400f6, 0x00000075, 0x00000076, 0x00000000, 0x000200f9, 0x00000077,
    0x000200f8, 0x00000077, 0x0004003d, 0x00000010, 0x00000078, 0x0000006d, 0x0004003d, 0x00000010,
    0x00000079, 0x0000006d, 0x00050084, 0x00000010, 0x0000007a, 0x00000078, 0x00000079, 0x0004003d,
    0x00000010, 0x0000007b, 0x00000013, 0x000500ac, 0x00000009, 0x0000007c, 0x0000007a, 0x0000007b,
    0x000400fa, 0x0000007c, 0x00000074, 0x00000075, 0x000200f8, 0x00000074, 0x0004003d, 0x00000010,
    0x0000007d, 0x0000006d, 0x00050082, 0x00000010, 0x0000007f, 0x0000007d, 0x0000007e, 0x0003003e,
    0x0000006d, 0x0000007f, 0x000200f9, 0x00000076, 0x000200f8, 0x00000076, 0x000200f9, 0x00000073,
    0x000200f8, 0x00000075, 0x000200f9, 0x00000080, 0x000200f8, 0x00000080, 0x000400f6, 0x00000082,
    0x00000083, 0x00000000, 0x000200f9, 0x00000084, 0x000200f8, 0x00000084, 0x0004003d, 0x00000010,
    0x00000085, 0x0000006d, 0x00050080, 0x00000010, 0x00000086, 0x00000085, 0x00000032, 0x0004003d,
    0x00000010, 0x00000087, 0x0000006d, 0x00050080, 0x00000010, 0x00000088, 0x00000087, 0x00000032,
    0x00050084, 0x00000010, 0x00000089, 0x00000086, 0x00000088, 0x0004003d, 0x00000010, 0x0000008a,
    0x00000013, 0x000500b2, 0x00000009, 0x0000008b, 0x00000089, 0x0000008a, 0x000400fa, 0x0000008b,
    0x00000081, 0x00000082, 0x000200f8, 0x00000081, 0x0004003d, 0x00000010, 0x0000008c, 0x0000006d,
    0x00050080, 0x00000010, 0x0000008d, 0x0000008c, 0x0000007e, 0x0003003e, 0x0000006d, 0x0000008d,
    0x000200f9, 0x00000083, 0x000200f8, 0x00000083, 0x000200f9, 0x00000080, 0x000200f8, 0x00000082,
    0x0004003d, 0x00000010, 0x0000008e, 0x0000006d, 0x000200fe, 0x0000008e, 0x00010038, 0x00050036,
    0x00000010, 0x0000001a, 0x00000000, 0x00000017, 0x00030037, 0x00000011, 0x00000018, 0x00030037,
    0x00000016, 0x00000019, 0x000200f8, 0x0000001b, 0x0004003b, 0x00000016, 0x00000091, 0x00000007,
    0x0004003b, 0x00000016, 0x00000095, 0x00000007, 0x0004003b, 0x00000016, 0x000000b2, 0x00000007,
    0x0004003b, 0x00000011, 0x000000bb, 0x00000007, 0x0004003d, 0x00000006, 0x00000092, 0x00000019,
    0x00050084, 0x00000006, 0x00000093, 0x00000041, 0x00000092, 0x00050082, 0x00000006, 0x00000094,
    0x00000093, 0x0000007e, 0x0003003e, 0x00000091, 0x00000094, 0x0004003d, 0x00000006, 0x00000096,
    0x00000019, 0x00050084, 0x00000006, 0x00000097, 0x00000041, 0x00000096, 0x00050080, 0x00000006,
    0x00000098, 0x00000097, 0x0000007e, 0x0003003e, 0x00000095, 0x00000098, 0x0004003d, 0x00000006,
    0x00000099, 0x00000091, 0x000500af, 0x00000009, 0x0000009b, 0x00000099, 0x0000009a, 0x000300f7,
    0x0000009d, 0x00000000, 0x000400fa, 0x0000009b, 0x0000009c, 0x0000009d, 0x000200f8, 0x0000009c,
    0x0004003d, 0x00000010, 0x0000009e, 0x00000018, 0x0004003d, 0x00000006, 0x0000009f, 0x00000091,
    0x0004003d, 0x00000006, 0x000000a0, 0x00000091, 0x00050084, 0x00000006, 0x000000a1, 0x0000009f,
    0x000000a0, 0x0004007c, 0x00000010, 0x000000a2, 0x000000a1, 0x000500b2, 0x00000009, 0x000000a3,
    0x0000009e, 0x000000a2, 0x000200f9, 0x0000009d, 0x000200f8, 0x0000009d, 0x000700f5, 0x00000009,
    0x000000a4, 0x0000009b, 0x0000001b, 0x000000a3, 0x0000009c, 0x000300f7, 0x000000a6, 0x00000000,
    0x000400fa, 0x000000a4, 0x000000a5, 0x000000a6, 0x000200f8, 0x000000a5, 0x000200fe, 0x000000a7,
    0x000200f8, 0x000000a6, 0x0004003d, 0x00000010, 0x000000a9, 0x00000018, 0x0004003d, 0x00000006,
    0x000000aa, 0x00000095, 0x0004003d, 0x00000006, 0x000000ab, 0x00000095, 0x00050084, 0x00000006,
    0x000000ac, 0x000000aa, 0x000000ab, 0x0004007c, 0x00000010, 0x000000ad, 0x000000ac, 0x000500ae,
    0x00000009, 0x000000ae, 0x000000a9, 0x000000ad, 0x000300f7, 0x000000b0, 0x00000000, 0x000400fa,
    0x000000ae, 0x000000af, 0x000000b0, 0x000200f8, 0x000000af, 0x000200fe, 0x0000002a, 0x000200f8,
    0x000000b0, 0x0004003d, 0x00000006, 0x000000b3, 0x00000019, 0x00050084, 0x00000006, 0x000000b4,
    0x00000041, 0x000000b3, 0x00050080, 0x00000006, 0x000000b5, 0x000000b4, 0x0000007e, 0x00050084,
    0x00000006, 0x000000b7, 0x000000b5, 0x000000b6, 0x0004003d, 0x00000010, 0x000000b8, 0x00000018,
    0x00050084, 0x00000010, 0x000000ba, 0x000000b8, 0x000000b9, 0x0003003e, 0x000000bb, 0x000000ba,
    0x00050039, 0x00000010, 0x000000bc, 0x00000014, 0x000000bb, 0x0004007c, 0x00000006, 0x000000bd,
    0x000000bc, 0x00050082, 0x00000006, 0x000000be, 0x000000b7, 0x000000bd, 0x0007000c, 0x00000006,
    0x000000bf, 0x00000001, 0x0000002a, 0x000000be, 0x0000009a, 0x0003003e, 0x000000b2, 0x000000bf,
    0x0004003d, 0x00000006, 0x000000c0, 0x000000b2, 0x00050084, 0x00000006, 0x000000c2, 0x000000c0,
    0x000000c1, 0x00050080, 0x00000006, 0x000000c3, 0x000000c2, 0x000000b6, 0x00050087, 0x00000006,
    0x000000c5, 0x000000c3, 0x000000c4, 0x0007000c, 0x00000006, 0x000000c6, 0x00000001, 0x00000027,
    0x000000c5, 0x000000c1, 0x0004007c, 0x00000010, 0x000000c7, 0x000000c6, 0x000200fe, 0x000000c7,
    0x00010038, 0x00050036, 0x00000010, 0x00000021, 0x00000000, 0x0000001c, 0x00030037, 0x00000011,
    0x0000001d, 0x00030037, 0x00000016, 0x0000001e, 0x00030037, 0x00000016, 0x0000001f, 0x00030037,
    0x00000011, 0x00000020, 0x000200f8, 0x00000022, 0x0004003b, 0x00000016, 0x000000e4, 0x00000007,
    0x0004003b, 0x00000011, 0x000000eb, 0x00000007, 0x0004003b, 0x00000011, 0x000000f4, 0x00000007,
    0x0004003d, 0x00000010, 0x000000ca, 0x0000001d, 0x0004003d, 0x00000006, 0x000000cc, 0x0000001e,
    0x00050084, 0x00000006, 0x000000cd, 0x000000cb, 0x000000cc, 0x0004003d, 0x00000006, 0x000000ce,
    0x0000001e, 0x00050084, 0x00000006, 0x000000cf, 0x000000cd, 0x000000ce, 0x0004007c, 0x00000010,
    0x000000d0, 0x000000cf, 0x000500b2, 0x00000009, 0x000000d1, 0x000000ca, 0x000000d0, 0x000300f7,
    0x000000d3, 0x00000000, 0x000400fa, 0x000000d1, 0x000000d2, 0x000000d3, 0x000200f8, 0x000000d2,
    0x0004003d, 0x00000010, 0x000000d4, 0x00000020, 0x000200fe, 0x000000d4, 0x000200f8, 0x000000d3,
    0x0004003d, 0x00000010, 0x000000d6, 0x0000001d, 0x0004003d, 0x00000006, 0x000000d7, 0x0000001e,
    0x0004003d, 0x00000006, 0x000000d8, 0x0000001f, 0x00050080, 0x00000006, 0x000000d9, 0x000000d7,
    0x000000d8, 0x00050084, 0x00000006, 0x000000da, 0x000000cb, 0x000000d9, 0x0004003d, 0x00000006,
    0x000000db, 0x0000001e, 0x0004003d, 0x00000006, 0x000000dc, 0x0000001f, 0x00050080, 0x00000006,
    0x000000dd, 0x000000db, 0x000000dc, 0x00050084, 0x00000006, 0x000000de, 0x000000da, 0x000000dd,
    0x0004007c, 0x00000010, 0x000000df, 0x000000de, 0x000500ae, 0x00000009, 0x000000e0, 0x000000d6,
    0x000000df, 0x000300f7, 0x000000e2, 0x00000000, 0x000400fa, 0x000000e0, 0x000000e1, 0x000000e2,
    0x000200f8, 0x000000e1, 0x000200fe, 0x0000002a, 0x000200f8, 0x000000e2, 0x0004003d, 0x00000006,
    0x000000e5, 0x0000001e, 0x0004003d, 0x00000006, 0x000000e6, 0x0000001f, 0x00050080, 0x00000006,
    0x000000e7, 0x000000e5, 0x000000e6, 0x00050084, 0x00000006, 0x000000e8, 0x000000e7, 0x000000c4,
    0x0004003d, 0x00000010, 0x000000e9, 0x0000001d, 0x00050084, 0x00000010, 0x000000ea, 0x000000e9,
    0x000000b9, 0x0003003e, 0x000000eb, 0x000000ea, 0x00050039, 0x00000010, 0x000000ec, 0x00000014,
    0x000000eb, 0x0004007c, 0x00000006, 0x000000ed, 0x000000ec, 0x00050082, 0x00000006, 0x000000ee,
    0x000000e8, 0x000000ed, 0x000500c3, 0x00000006, 0x000000f0, 0x000000ee, 0x000000ef, 0x0004003d,
    0x00000006, 0x000000f1, 0x0000001f, 0x00050084, 0x00000006, 0x000000f2, 0x000000f1, 0x0000003f,
    0x0008000c, 0x00000006, 0x000000f3, 0x00000001, 0x0000002d, 0x000000f0, 0x0000009a, 0x000000f2,
    0x0003003e, 0x000000e4, 0x000000f3, 0x0004003d, 0x00000006, 0x000000f5, 0x0000001f, 0x00050084,
    0x00000006, 0x000000f6, 0x000000f5, 0x0000003f, 0x0004007c, 0x00000010, 0x000000f7, 0x000000f6,
    0x0003003e, 0x000000f4, 0x000000f7, 0x0004003d, 0x00000010, 0x000000f8, 0x00000020, 0x0004003d,
    0x00000006, 0x000000f9, 0x000000e4, 0x0004007c, 0x00000010, 0x000000fa, 0x000000f9, 0x00050084,
    0x00000010, 0x000000fb, 0x000000f8, 0x000000fa, 0x0004003d, 0x00000006, 0x000000fc, 0x000000e4,
    0x0004007c, 0x00000010, 0x000000fd, 0x000000fc, 0x00050084, 0x00000010, 0x000000fe, 0x000000fb,
    0x000000fd, 0x0004003d, 0x00000010, 0x000000ff, 0x000000f4, 0x0004003d, 0x00000010, 0x00000100,
    0x000000f4, 0x00050084, 0x00000010, 0x00000101, 0x000000ff, 0x00000100, 0x00050086, 0x00000010,
    0x00000103, 0x00000101, 0x00000102, 0x00050080, 0x00000010, 0x00000104, 0x000000fe, 0x00000103,
    0x0004003d, 0x00000010, 0x00000105, 0x000000f4, 0x0004003d, 0x00000010, 0x00000106, 0x000000f4,
    0x00050084, 0x00000010, 0x00000107, 0x00000105, 0x00000106, 0x00050086, 0x00000010, 0x00000108,
    0x00000104, 0x00000107, 0x000200fe, 0x00000108, 0x00010038, 0x00050036, 0x00000010, 0x00000025,
    0x00000000, 0x00000023, 0x00030037, 0x00000008, 0x00000024, 0x000200f8, 0x00000026, 0x0004003b,
    0x00000016, 0x0000010b, 0x00000007, 0x0004003b, 0x00000016, 0x0000011d, 0x00000007, 0x0004003b,
    0x00000016, 0x0000013b, 0x00000007, 0x0004003b, 0x00000016, 0x00000151, 0x00000007, 0x0004003b,
    0x00000016, 0x00000158, 0x00000007, 0x0004003b, 0x00000011, 0x00000167, 0x00000007, 0x0004003b,
    0x00000016, 0x00000168, 0x00000007, 0x00050041, 0x00000111, 0x00000112, 0x00000110, 0x00000041,
    0x0004003d, 0x00000006, 0x00000113, 0x00000112, 0x0003003e, 0x0000010b, 0x00000113, 0x00050041,
    0x00000016, 0x00000114, 0x00000024, 0x0000002a, 0x0004003d, 0x00000006, 0x00000115, 0x00000114,
    0x00060041, 0x00000111, 0x00000116, 0x00000110, 0x0000007e, 0x0000002a, 0x0004003d, 0x00000006,
    0x00000117, 0x00000116, 0x0004003d, 0x00000006, 0x00000118, 0x0000010b, 0x00050080, 0x00000006,
    0x00000119, 0x00000117, 0x00000118, 0x000500b1, 0x00000009, 0x0000011a, 0x00000115, 0x00000119,
    0x000300f7, 0x0000011c, 0x00000000, 0x000400fa, 0x0000011a, 0x0000011b, 0x00000122, 0x000200f8,
    0x0000011b, 0x00060041, 0x00000111, 0x0000011e, 0x00000110, 0x0000007e, 0x0000002a, 0x0004003d,
    0x00000006, 0x0000011f, 0x0000011e, 0x0004003d, 0x00000006, 0x00000120, 0x0000010b, 0x00050080,
    0x00000006, 0x00000121, 0x0000011f, 0x00000120, 0x0003003e, 0x0000011d, 0x00000121, 0x000200f9,
    0x0000011c, 0x000200f8, 0x00000122, 0x00050041, 0x00000016, 0x00000123, 0x00000024, 0x0000002a,
    0x0004003d, 0x00000006, 0x00000124, 0x00000123, 0x00060041, 0x00000111, 0x00000125, 0x00000110,
    0x0000007e, 0x00000102, 0x0004003d, 0x00000006, 0x00000126, 0x00000125, 0x0004003d, 0x00000006,
    0x00000127, 0x0000010b, 0x00050082, 0x00000006, 0x00000128, 0x00000126, 0x00000127, 0x000500af,
    0x00000009, 0x00000129, 0x00000124, 0x00000128, 0x000300f7, 0x0000012b, 0x00000000, 0x000400fa,
    0x00000129, 0x0000012a, 0x00000130, 0x000200f8, 0x0000012a, 0x00060041, 0x00000111, 0x0000012c,
    0x00000110, 0x0000007e, 0x00000102, 0x0004003d, 0x00000006, 0x0000012d, 0x0000012c, 0x0004003d,
    0x00000006, 0x0000012e, 0x0000010b, 0x00050082, 0x00000006, 0x0000012f, 0x0000012d, 0x0000012e,
    0x0003003e, 0x0000011d, 0x0000012f, 0x000200f9, 0x0000012b, 0x000200f8, 0x00000130, 0x000200fe,
    0x000000a7, 0x000200f8, 0x0000012b, 0x000200f9, 0x0000011c, 0x000200f8, 0x0000011c, 0x00050041,
    0x00000016, 0x00000132, 0x00000024, 0x00000032, 0x0004003d, 0x00000006, 0x00000133, 0x00000132,
    0x00060041, 0x00000111, 0x00000134, 0x00000110, 0x0000007e, 0x00000032, 0x0004003d, 0x00000006,
    0x00000135, 0x00000134, 0x0004003d, 0x00000006, 0x00000136, 0x0000010b, 0x00050080, 0x00000006,
    0x00000137, 0x00000135, 0x00000136, 0x000500b1, 0x00000009, 0x00000138, 0x00000133, 0x00000137,
    0x000300f7, 0x0000013a, 0x00000000, 0x000400fa, 0x00000138, 0x00000139, 0x00000140, 0x000200f8,
    0x00000139, 0x00060041, 0x00000111, 0x0000013c, 0x00000110, 0x0000007e, 0x00000032, 0x0004003d,
    0x00000006, 0x0000013d, 0x0000013c, 0x0004003d, 0x00000006, 0x0000013e, 0x0000010b, 0x00050080,
    0x00000006, 0x0000013f, 0x0000013d, 0x0000013e, 0x0003003e, 0x0000013b, 0x0000013f, 0x000200f9,
    0x0000013a, 0x000200f8, 0x00000140, 0x00050041, 0x00000016, 0x00000141, 0x00000024, 0x00000032,
    0x0004003d, 0x00000006, 0x00000142, 0x00000141, 0x00060041, 0x00000111, 0x00000144, 0x00000110,
    0x0000007e, 0x00000143, 0x0004003d, 0x00000006, 0x00000145, 0x00000144, 0x0004003d, 0x00000006,
    0x00000146, 0x0000010b, 0x00050082, 0x00000006, 0x00000147, 0x00000145, 0x00000146, 0x000500af,
    0x00000009, 0x00000148, 0x00000142, 0x00000147, 0x000300f7, 0x0000014a, 0x00000000, 0x000400fa,
    0x00000148, 0x00000149, 0x0000014f, 0x000200f8, 0x00000149, 0x00060041, 0x00000111, 0x0000014b,
    0x00000110, 0x0000007e, 0x00000143, 0x0004003d, 0x00000006, 0x0000014c, 0x0000014b, 0x0004003d,
    0x00000006, 0x0000014d, 0x0000010b, 0x00050082, 0x00000006, 0x0000014e, 0x0000014c, 0x0000014d,
    0x0003003e, 0x0000013b, 0x0000014e, 0x000200f9, 0x0000014a, 0x000200f8, 0x0000014f, 0x000200fe,
    0x000000a7, 0x000200f8, 0x0000014a, 0x000200f9, 0x0000013a, 0x000200f8, 0x0000013a, 0x00050041,
    0x00000016, 0x00000152, 0x00000024, 0x0000002a, 0x0004003d, 0x00000006, 0x00000153, 0x00000152,
    0x0004003d, 0x00000006, 0x00000154, 0x0000011d, 0x00050082, 0x00000006, 0x00000155, 0x00000153,
    0x00000154, 0x00050084, 0x00000006, 0x00000156, 0x00000041, 0x00000155, 0x00050080, 0x00000006,
    0x00000157, 0x00000156, 0x0000007e, 0x0003003e, 0x00000151, 0x00000157, 0x00050041, 0x00000016,
    0x00000159, 0x00000024, 0x00000032, 0x0004003d, 0x00000006, 0x0000015a, 0x00000159, 0x0004003d,
    0x00000006, 0x0000015b, 0x0000013b, 0x00050082, 0x00000006, 0x0000015c, 0x0000015a, 0x0000015b,
    0x00050084, 0x00000006, 0x0000015d, 0x00000041, 0x0000015c, 0x00050080, 0x00000006, 0x0000015e,
    0x0000015d, 0x0000007e, 0x0003003e, 0x00000158, 0x0000015e, 0x0004003d, 0x00000006, 0x0000015f,
    0x00000151, 0x0004003d, 0x00000006, 0x00000160, 0x00000151, 0x00050084, 0x00000006, 0x00000161,
    0x0000015f, 0x00000160, 0x0004003d, 0x00000006, 0x00000162, 0x00000158, 0x0004003d, 0x00000006,
    0x00000163, 0x00000158, 0x00050084, 0x00000006, 0x00000164, 0x00000162, 0x00000163, 0x00050080,
    0x00000006, 0x00000165, 0x00000161, 0x00000164, 0x0004007c, 0x00000010, 0x00000166, 0x00000165,
    0x0003003e, 0x00000167, 0x00000166, 0x0004003d, 0x00000006, 0x00000169, 0x0000010b, 0x0003003e,
    0x00000168, 0x00000169, 0x00060039, 0x00000010, 0x0000016a, 0x0000001a, 0x00000167, 0x00000168,
    0x000200fe, 0x0000016a, 0x00010038,
};
TB_API const uint32_t tb_spv_vert3[3626] = {
    0x07230203, 0x00010000, 0x0008000b, 0x0000027a, 0x00000000, 0x00020011, 0x00000001, 0x00020011,
    0x0000000b, 0x0006000b, 0x00000001, 0x4c534c47, 0x6474732e, 0x3035342e, 0x00000000, 0x0003000e,
    0x00000000, 0x00000001, 0x000c000f, 0x00000000, 0x00000004, 0x6e69616d, 0x00000000, 0x000000ad,
    0x0000022b, 0x0000024e, 0x0000025f, 0x00000263, 0x00000267, 0x0000026b, 0x00030003, 0x00000002,
    0x000001c2, 0x00070004, 0x415f4c47, 0x675f4252, 0x735f7570, 0x65646168, 0x6e695f72, 0x00343674,
    0x00040005, 0x00000004, 0x6e69616d, 0x00000000, 0x00060005, 0x0000000b, 0x76696466, 0x34366928,
    0x36693b31, 0x003b3134, 0x00030005, 0x00000009, 0x00000061, 0x00030005, 0x0000000a, 0x00000062,
    0x00060005, 0x00000015, 0x6e726f63, 0x76287265, 0x693b3469, 0x00003b31, 0x00030005, 0x00000013,
    0x00000070, 0x00030005, 0x00000014, 0x00006972, 0x00030005, 0x00000034, 0x0000006b, 0x00030005,
    0x0000003e, 0x0000006d, 0x00030005, 0x00000040, 0x00636552, 0x00040006, 0x00000040, 0x00000000,
    0x00000072, 0x00030005, 0x00000042, 0x00636572, 0x00030005, 0x0000004d, 0x00000063, 0x00030005,
    0x00000073, 0x00000066, 0x00030005, 0x00000076, 0x00000050, 0x00050006, 0x00000076, 0x00000000,
    0x657a6973, 0x00000000, 0x00050006, 0x00000076, 0x00000001, 0x73616274, 0x00000065, 0x00050006,
    0x00000076, 0x00000002, 0x6972746e, 0x00000000, 0x00050006, 0x00000076, 0x00000003, 0x73616272,
    0x00000065, 0x00040006, 0x00000076, 0x00000004, 0x00000066, 0x00040006, 0x00000076, 0x00000005,
    0x00007767, 0x00040006, 0x00000076, 0x00000006, 0x00006867, 0x00050006, 0x00000076, 0x00000007,
    0x6c6c7563, 0x00000000, 0x00030005, 0x00000078, 0x00006370, 0x00040005, 0x00000087, 0x61726170,
    0x0000006d, 0x00040005, 0x00000088, 0x61726170, 0x0000006d, 0x00040005, 0x00000098, 0x61726170,
    0x0000006d, 0x00040005, 0x00000099, 0x61726170, 0x0000006d, 0x00040005, 0x000000a2, 0x61726170,
    0x0000006d, 0x00040005, 0x000000a3, 0x61726170, 0x0000006d, 0x00030005, 0x000000ab, 0x00646969,
    0x00070005, 0x000000ad, 0x495f6c67, 0x6174736e, 0x4965636e, 0x7865646e, 0x00000000, 0x00030005,
    0x000000af, 0x00000064, 0x00030005, 0x000000b4, 0x00000074, 0x00030005, 0x000000bb, 0x00007274,
    0x00040005, 0x000000bd, 0x6873654d, 0x00000000, 0x00040006, 0x000000bd, 0x00000000, 0x00000076,
    0x00040005, 0x000000bf, 0x6873656d, 0x00000000, 0x00030005, 0x000000c7, 0x0000726e, 0x00030005,
    0x000000d0, 0x00006972, 0x00030005, 0x000000d7, 0x00000061, 0x00040005, 0x000000da, 0x61726170,
    0x0000006d, 0x00040005, 0x000000dd, 0x61726170, 0x0000006d, 0x00030005, 0x000000e0, 0x00000062,
    0x00040005, 0x000000e3, 0x61726170, 0x0000006d, 0x00040005, 0x000000e6, 0x61726170, 0x0000006d,
    0x00030005, 0x000000e9, 0x00000063, 0x00040005, 0x000000ec, 0x61726170, 0x0000006d, 0x00040005,
    0x000000ef, 0x61726170, 0x0000006d, 0x00040005, 0x000000f2, 0x61657261, 0x00000000, 0x00040005,
    0x0000010b, 0x70696b73, 0x00000000, 0x00030005, 0x00000124, 0x006c6f63, 0x00030005, 0x0000012a,
    0x0000004c, 0x00030005, 0x00000134, 0x00000073, 0x00030005, 0x00000150, 0x0000006b, 0x00030005,
    0x0000017e, 0x0000006b, 0x00030005, 0x00000188, 0x00783165, 0x00030005, 0x0000018e, 0x00793165,
    0x00030005, 0x00000194, 0x00783265, 0x00030005, 0x0000019a, 0x00793265, 0x00030005, 0x000001a0,
    0x00003164, 0x00030005, 0x000001a6, 0x00003264, 0x00030005, 0x000001ac, 0x00000041, 0x00040005,
    0x000001bb, 0x61726170, 0x0000006d, 0x00040005, 0x000001bc, 0x61726170, 0x0000006d, 0x00030005,
    0x000001be, 0x00000042, 0x00040005, 0x000001cb, 0x61726170, 0x0000006d, 0x00040005, 0x000001cc,
    0x61726170, 0x0000006d, 0x00030005, 0x000001ce, 0x00000043, 0x00040005, 0x000001df, 0x61726170,
    0x0000006d, 0x00040005, 0x000001e0, 0x61726170, 0x0000006d, 0x00030005, 0x000001e3, 0x00000071,
    0x00030005, 0x000001f3, 0x0000006f, 0x00030005, 0x000001fb, 0x00006262, 0x00030005, 0x0000022a,
    0x00000076, 0x00060005, 0x0000022b, 0x565f6c67, 0x65747265, 0x646e4978, 0x00007865, 0x00030005,
    0x0000022e, 0x00000070, 0x00060005, 0x0000024c, 0x505f6c67, 0x65567265, 0x78657472, 0x00000000,
    0x00060006, 0x0000024c, 0x00000000, 0x505f6c67, 0x7469736f, 0x006e6f69, 0x00070006, 0x0000024c,
    0x00000001, 0x505f6c67, 0x746e696f, 0x657a6953, 0x00000000, 0x00070006, 0x0000024c, 0x00000002,
    0x435f6c67, 0x4470696c, 0x61747369, 0x0065636e, 0x00070006, 0x0000024c, 0x00000003, 0x435f6c67,
    0x446c6c75, 0x61747369, 0x0065636e, 0x00030005, 0x0000024e, 0x00000000, 0x00030005, 0x0000025f,
    0x00006f76, 0x00030005, 0x00000263, 0x006d6376, 0x00030005, 0x00000267, 0x00007176, 0x00030005,
    0x0000026b, 0x00007076, 0x00040047, 0x0000003f, 0x00000006, 0x00000010, 0x00030047, 0x00000040,
    0x00000003, 0x00040048, 0x00000040, 0x00000000, 0x00000018, 0x00050048, 0x00000040, 0x00000000,
    0x00000023, 0x00000000, 0x00030047, 0x00000042, 0x00000018, 0x00040047, 0x00000042, 0x00000021,
    0x00000004, 0x00040047, 0x00000042, 0x00000022, 0x00000000, 0x00030047, 0x00000076, 0x00000002,
    0x00050048, 0x00000076, 0x00000000, 0x00000023, 0x00000000, 0x00050048, 0x00000076, 0x00000001,
    0x00000023, 0x00000008, 0x00050048, 0x00000076, 0x00000002, 0x00000023, 0x0000000c, 0x00050048,
    0x00000076, 0x00000003, 0x00000023, 0x00000010, 0x00050048, 0x00000076, 0x00000004, 0x00000023,
    0x00000014, 0x00050048, 0x00000076, 0x00000005, 0x00000023, 0x00000018, 0x00050048, 0x00000076,
    0x00000006, 0x00000023, 0x0000001c, 0x00050048, 0x00000076, 0x00000007, 0x00000023, 0x00000020,
    0x00040047, 0x000000ad, 0x0000000b, 0x0000002b, 0x00040047, 0x000000bc, 0x00000006, 0x00000010,
    0x00030047, 0x000000bd, 0x00000003, 0x00040048, 0x000000bd, 0x00000000, 0x00000018, 0x00050048,
    0x000000bd, 0x00000000, 0x00000023, 0x00000000, 0x00030047, 0x000000bf, 0x00000018, 0x00040047,
    0x000000bf, 0x00000021, 0x00000003, 0x00040047, 0x000000bf, 0x00000022, 0x00000000, 0x00040047,
    0x0000022b, 0x0000000b, 0x0000002a, 0x00030047, 0x0000024c, 0x00000002, 0x00050048, 0x0000024c,
    0x00000000, 0x0000000b, 0x00000000, 0x00050048, 0x0000024c, 0x00000001, 0x0000000b, 0x00000001,
    0x00050048, 0x0000024c, 0x00000002, 0x0000000b, 0x00000003, 0x00050048, 0x0000024c, 0x00000003,
    0x0000000b, 0x00000004, 0x00030047, 0x0000025f, 0x0000000e, 0x00040047, 0x0000025f, 0x0000001e,
    0x00000000, 0x00030047, 0x00000263, 0x0000000e, 0x00040047, 0x00000263, 0x0000001e, 0x00000001,
    0x00030047, 0x00000267, 0x0000000e, 0x00040047, 0x00000267, 0x0000001e, 0x00000002, 0x00030047,
    0x0000026b, 0x0000000e, 0x00040047, 0x0000026b, 0x0000001e, 0x00000003, 0x00020013, 0x00000002,
    0x00030021, 0x00000003, 0x00000002, 0x00040015, 0x00000006, 0x00000040, 0x00000001, 0x00040020,
    0x00000007, 0x00000007, 0x00000006, 0x00050021, 0x00000008, 0x00000006, 0x00000007, 0x00000007,
    0x00040015, 0x0000000d, 0x00000020, 0x00000001, 0x00040017, 0x0000000e, 0x0000000d, 0x00000004,
    0x00040020, 0x0000000f, 0x00000007, 0x0000000e, 0x00040020, 0x00000010, 0x00000007, 0x0000000d,
    0x00040017, 0x00000011, 0x00000006, 0x00000003, 0x00050021, 0x00000012, 0x00000011, 0x0000000f,
    0x00000010, 0x0005002b, 0x00000006, 0x00000018, 0x00000000, 0x00000000, 0x00020014, 0x00000019,
    0x00040015, 0x0000001e, 0x00000040, 0x00000000, 0x0005002b, 0x0000001e, 0x0000002b, 0x00000001,
    0x00000000, 0x0004002b, 0x0000000d, 0x00000035, 0x00000000, 0x0004002b, 0x0000000d, 0x0000003c,
    0x00000003, 0x0003001d, 0x0000003f, 0x0000000e, 0x0003001e, 0x00000040, 0x0000003f, 0x00040020,
    0x00000041, 0x00000002, 0x00000040, 0x0004003b, 0x00000041, 0x00000042, 0x00000002, 0x00040020,
    0x00000046, 0x00000002, 0x0000000e, 0x00040015, 0x00000049, 0x00000020, 0x00000000, 0x0004002b,
    0x00000049, 0x0000004a, 0x00000003, 0x0004001c, 0x0000004b, 0x00000006, 0x0000004a, 0x00040020,
    0x0000004c, 0x00000007, 0x0000004b, 0x0004002b, 0x00000049, 0x0000004f, 0x00000000, 0x0004002b,
    0x00000049, 0x00000057, 0x00000001, 0x0004002b, 0x00000049, 0x00000060, 0x00000002, 0x0004002b,
    0x0000000d, 0x00000069, 0x0000001e, 0x0004002b, 0x0000000d, 0x00000071, 0x00000001, 0x00030016,
    0x00000074, 0x00000020, 0x00040017, 0x00000075, 0x00000074, 0x00000002, 0x000a001e, 0x00000076,
    0x00000075, 0x0000000d, 0x0000000d, 0x0000000d, 0x0000000d, 0x0000000d, 0x0000000d, 0x0000000d,
    0x00040020, 0x00000077, 0x00000009, 0x00000076, 0x0004003b, 0x00000077, 0x00000078, 0x00000009,
    0x0004002b, 0x0000000d, 0x00000079, 0x00000004, 0x00040020, 0x0000007a, 0x00000009, 0x0000000d,
    0x0004002b, 0x0000000d, 0x0000007e, 0x00000005, 0x0004002b, 0x0000000d, 0x00000086, 0x00000002,
    0x0005002b, 0x00000006, 0x0000008d, 0x00000008, 0x00000000, 0x0004002b, 0x0000000d, 0x00000090,
    0x00000006, 0x0005002b, 0x00000006, 0x000000a0, 0x01000000, 0x00000000, 0x0005002b, 0x00000006,
    0x000000a1, 0xcd000000, 0x00000000, 0x00040020, 0x000000ac, 0x00000001, 0x0000000d, 0x0004003b,
    0x000000ac, 0x000000ad, 0x00000001, 0x0003001d, 0x000000bc, 0x0000000e, 0x0003001e, 0x000000bd,
    0x000000bc, 0x00040020, 0x000000be, 0x00000002, 0x000000bd, 0x0004003b, 0x000000be, 0x000000bf,
    0x00000002, 0x00040020, 0x000000d6, 0x00000007, 0x00000011, 0x00040020, 0x0000010a, 0x00000007,
    0x00000019, 0x0004002b, 0x0000000d, 0x00000111, 0x00000007, 0x00040020, 0x00000123, 0x00000007,
    0x00000049, 0x0004002b, 0x00000049, 0x00000128, 0x00ffffff, 0x0004002b, 0x0000000d, 0x00000153,
    0x00000100, 0x0004002b, 0x0000000d, 0x00000158, 0x0000000e, 0x0004002b, 0x0000000d, 0x0000015f,
    0x00000010, 0x0004002b, 0x00000049, 0x00000161, 0x000000ff, 0x0004002b, 0x00000049, 0x00000165,
    0x00000080, 0x0004002b, 0x0000000d, 0x00000167, 0x00000008, 0x0005002b, 0x00000006, 0x00000187,
    0x00000001, 0x00000000, 0x0005002b, 0x00000006, 0x000001ad, 0x00000400, 0x00000000, 0x0005002b,
    0x00000006, 0x000001b8, 0x00000002, 0x00000000, 0x0005002b, 0x00000006, 0x000001cf, 0x00000040,
    0x00000000, 0x0005002b, 0x00000006, 0x000001de, 0x00000010, 0x00000000, 0x00040017, 0x000001f1,
    0x0000000d, 0x00000002, 0x00040020, 0x000001f2, 0x00000007, 0x000001f1, 0x0007002c, 0x0000000e,
    0x00000219, 0x00000035, 0x00000035, 0x00000035, 0x00000035, 0x00040020, 0x0000021a, 0x00000009,
    0x00000075, 0x0004003b, 0x000000ac, 0x0000022b, 0x00000001, 0x00040020, 0x0000022d, 0x00000007,
    0x00000075, 0x00040017, 0x0000024a, 0x00000074, 0x00000004, 0x0004001c, 0x0000024b, 0x00000074,
    0x00000057, 0x0006001e, 0x0000024c, 0x0000024a, 0x00000074, 0x0000024b, 0x0000024b, 0x00040020,
    0x0000024d, 0x00000003, 0x0000024c, 0x0004003b, 0x0000024d, 0x0000024e, 0x00000003, 0x0004002b,
    0x00000074, 0x00000253, 0x40000000, 0x0004002b, 0x00000074, 0x00000255, 0x3f800000, 0x0004002b,
    0x00000074, 0x00000258, 0x00000000, 0x00040020, 0x0000025c, 0x00000003, 0x0000024a, 0x00040020,
    0x0000025e, 0x00000003, 0x000001f1, 0x0004003b, 0x0000025e, 0x0000025f, 0x00000003, 0x00040017,
    0x00000261, 0x00000049, 0x00000002, 0x00040020, 0x00000262, 0x00000003, 0x00000261, 0x0004003b,
    0x00000262, 0x00000263, 0x00000003, 0x00040020, 0x00000266, 0x00000003, 0x0000000e, 0x0004003b,
    0x00000266, 0x00000267, 0x00000003, 0x00040017, 0x00000269, 0x00000049, 0x00000004, 0x00040020,
    0x0000026a, 0x00000003, 0x00000269, 0x0004003b, 0x0000026a, 0x0000026b, 0x00000003, 0x0005002b,
    0x0000001e, 0x0000026e, 0xffffffff, 0x00000000, 0x00050036, 0x00000002, 0x00000004, 0x00000000,
    0x00000003, 0x000200f8, 0x00000005, 0x0004003b, 0x00000010, 0x000000ab, 0x00000007, 0x0004003b,
    0x00000010, 0x000000af, 0x00000007, 0x0004003b, 0x00000010, 0x000000b4, 0x00000007, 0x0004003b,
    0x0000000f, 0x000000bb, 0x00000007, 0x0004003b, 0x0000000f, 0x000000c7, 0x00000007, 0x0004003b,
    0x00000010, 0x000000d0, 0x00000007, 0x0004003b, 0x000000d6, 0x000000d7, 0x00000007, 0x0004003b,
    0x0000000f, 0x000000da, 0x00000007, 0x0004003b, 0x00000010, 0x000000dd, 0x00000007, 0x0004003b,
    0x000000d6, 0x000000e0, 0x00000007, 0x0004003b, 0x0000000f, 0x000000e3, 0x00000007, 0x0004003b,
    0x00000010, 0x000000e6, 0x00000007, 0x0004003b, 0x000000d6, 0x000000e9, 0x00000007, 0x0004003b,
    0x0000000f, 0x000000ec, 0x00000007, 0x0004003b, 0x00000010, 0x000000ef, 0x00000007, 0x0004003b,
    0x00000007, 0x000000f2, 0x00000007, 0x0004003b, 0x0000010a, 0x0000010b, 0x00000007, 0x0004003b,
    0x00000123, 0x00000124, 0x00000007, 0x0004003b, 0x0000000f, 0x0000012a, 0x00000007, 0x0004003b,
    0x00000010, 0x00000134, 0x00000007, 0x0004003b, 0x00000123, 0x00000150, 0x00000007, 0x0004003b,
    0x000000d6, 0x0000017e, 0x00000007, 0x0004003b, 0x00000007, 0x00000188, 0x00000007, 0x0004003b,
    0x00000007, 0x0000018e, 0x00000007, 0x0004003b, 0x00000007, 0x00000194, 0x00000007, 0x0004003b,
    0x00000007, 0x0000019a, 0x00000007, 0x0004003b, 0x00000007, 0x000001a0, 0x00000007, 0x0004003b,
    0x00000007, 0x000001a6, 0x00000007, 0x0004003b, 0x00000007, 0x000001ac, 0x00000007, 0x0004003b,
    0x00000007, 0x000001bb, 0x00000007, 0x0004003b, 0x00000007, 0x000001bc, 0x00000007, 0x0004003b,
    0x00000007, 0x000001be, 0x00000007, 0x0004003b, 0x00000007, 0x000001cb, 0x00000007, 0x0004003b,
    0x00000007, 0x000001cc, 0x00000007, 0x0004003b, 0x00000007, 0x000001ce, 0x00000007, 0x0004003b,
    0x00000007, 0x000001df, 0x00000007, 0x0004003b, 0x00000007, 0x000001e0, 0x00000007, 0x0004003b,
    0x0000000f, 0x000001e3, 0x00000007, 0x0004003b, 0x000001f2, 0x000001f3, 0x00000007, 0x0004003b,
    0x0000000f, 0x000001fb, 0x00000007, 0x0004003b, 0x00000010, 0x0000022a, 0x00000007, 0x0004003b,
    0x0000022d, 0x0000022e, 0x00000007, 0x0004003b, 0x00000010, 0x00000232, 0x00000007, 0x0004003b,
    0x00000010, 0x0000023f, 0x00000007, 0x0004003d, 0x0000000d, 0x000000ae, 0x000000ad, 0x0003003e,
    0x000000ab, 0x000000ae, 0x0004003d, 0x0000000d, 0x000000b0, 0x000000ab, 0x00050041, 0x0000007a,
    0x000000b1, 0x00000078, 0x00000086, 0x0004003d, 0x0000000d, 0x000000b2, 0x000000b1, 0x00050087,
    0x0000000d, 0x000000b3, 0x000000b0, 0x000000b2, 0x0003003e, 0x000000af, 0x000000b3, 0x0004003d,
    0x0000000d, 0x000000b5, 0x000000ab, 0x0004003d, 0x0000000d, 0x000000b6, 0x000000af, 0x00050041,
    0x0000007a, 0x000000b7, 0x00000078, 0x00000086, 0x0004003d, 0x0000000d, 0x000000b8, 0x000000b7,
    0x00050084, 0x0000000d, 0x000000b9, 0x000000b6, 0x000000b8, 0x00050082, 0x0000000d, 0x000000ba,
    0x000000b5, 0x000000b9, 0x0003003e, 0x000000b4, 0x000000ba, 0x00050041, 0x0000007a, 0x000000c0,
    0x00000078, 0x00000071, 0x0004003d, 0x0000000d, 0x000000c1, 0x000000c0, 0x0004003d, 0x0000000d,
    0x000000c2, 0x000000b4, 0x00050084, 0x0000000d, 0x000000c3, 0x00000086, 0x000000c2, 0x00050080,
    0x0000000d, 0x000000c4, 0x000000c1, 0x000000c3, 0x00060041, 0x00000046, 0x000000c5, 0x000000bf,
    0x00000035, 0x000000c4, 0x0004003d, 0x0000000e, 0x000000c6, 0x000000c5, 0x0003003e, 0x000000bb,
    0x000000c6, 0x00050041, 0x0000007a, 0x000000c8, 0x00000078, 0x00000071, 0x0004003d, 0x0000000d,
    0x000000c9, 0x000000c8, 0x0004003d, 0x0000000d, 0x000000ca, 0x000000b4, 0x00050084, 0x0000000d,
    0x000000cb, 0x00000086, 0x000000ca, 0x00050080, 0x0000000d, 0x000000cc, 0x000000c9, 0x000000cb,
    0x00050080, 0x0000000d, 0x000000cd, 0x000000cc, 0x00000071, 0x00060041, 0x00000046, 0x000000ce,
    0x000000bf, 0x00000035, 0x000000cd, 0x0004003d, 0x0000000e, 0x000000cf, 0x000000ce, 0x0003003e,
    0x000000c7, 0x000000cf, 0x00050041, 0x0000007a, 0x000000d1, 0x00000078, 0x0000003c, 0x0004003d,
    0x0000000d, 0x000000d2, 0x000000d1, 0x0004003d, 0x0000000d, 0x000000d3, 0x000000af, 0x00050084,
    0x0000000d, 0x000000d4, 0x000000d3, 0x00000079, 0x00050080, 0x0000000d, 0x000000d5, 0x000000d2,
    0x000000d4, 0x0003003e, 0x000000d0, 0x000000d5, 0x00050041, 0x00000010, 0x000000d8, 0x000000bb,
    0x0000004f, 0x0004003d, 0x0000000d, 0x000000d9, 0x000000d8, 0x00060041, 0x00000046, 0x000000db,
    0x000000bf, 0x00000035, 0x000000d9, 0x0004003d, 0x0000000e, 0x000000dc, 0x000000db, 0x0003003e,
    0x000000da, 0x000000dc, 0x0004003d, 0x0000000d, 0x000000de, 0x000000d0, 0x0003003e, 0x000000dd,
    0x000000de, 0x00060039, 0x00000011, 0x000000df, 0x00000015, 0x000000da, 0x000000dd, 0x0003003e,
    0x000000d7, 0x000000df, 0x00050041, 0x00000010, 0x000000e1, 0x000000bb, 0x00000057, 0x0004003d,
    0x0000000d, 0x000000e2, 0x000000e1, 0x00060041, 0x00000046, 0x000000e4, 0x000000bf, 0x00000035,
    0x000000e2, 0x0004003d, 0x0000000e, 0x000000e5, 0x000000e4, 0x0003003e, 0x000000e3, 0x000000e5,
    0x0004003d, 0x0000000d, 0x000000e7, 0x000000d0, 0x0003003e, 0x000000e6, 0x000000e7, 0x00060039,
    0x00000011, 0x000000e8, 0x00000015, 0x000000e3, 0x000000e6, 0x0003003e, 0x000000e0, 0x000000e8,
    0x00050041, 0x00000010, 0x000000ea, 0x000000bb, 0x00000060, 0x0004003d, 0x0000000d, 0x000000eb,
    0x000000ea, 0x00060041, 0x00000046, 0x000000ed, 0x000000bf, 0x00000035, 0x000000eb, 0x0004003d,
    0x0000000e, 0x000000ee, 0x000000ed, 0x0003003e, 0x000000ec, 0x000000ee, 0x0004003d, 0x0000000d,
    0x000000f0, 0x000000d0, 0x0003003e, 0x000000ef, 0x000000f0, 0x00060039, 0x00000011, 0x000000f1,
    0x00000015, 0x000000ec, 0x000000ef, 0x0003003e, 0x000000e9, 0x000000f1, 0x00050041, 0x00000007,
    0x000000f3, 0x000000e0, 0x0000004f, 0x0004003d, 0x00000006, 0x000000f4, 0x000000f3, 0x00050041,
    0x00000007, 0x000000f5, 0x000000d7, 0x0000004f, 0x0004003d, 0x00000006, 0x000000f6, 0x000000f5,
    0x00050082, 0x00000006, 0x000000f7, 0x000000f4, 0x000000f6, 0x00050041, 0x00000007, 0x000000f8,
    0x000000e9, 0x00000057, 0x0004003d, 0x00000006, 0x000000f9, 0x000000f8, 0x00050041, 0x00000007,
    0x000000fa, 0x000000d7, 0x00000057, 0x0004003d, 0x00000006, 0x000000fb, 0x000000fa, 0x00050082,
    0x00000006, 0x000000fc, 0x000000f9, 0x000000fb, 0x00050084, 0x00000006, 0x000000fd, 0x000000f7,
    0x000000fc, 0x00050041, 0x00000007, 0x000000fe, 0x000000e0, 0x00000057, 0x0004003d, 0x00000006,
    0x000000ff, 0x000000fe, 0x00050041, 0x00000007, 0x00000100, 0x000000d7, 0x00000057, 0x0004003d,
    0x00000006, 0x00000101, 0x00000100, 0x00050082, 0x00000006, 0x00000102, 0x000000ff, 0x00000101,
    0x00050041, 0x00000007, 0x00000103, 0x000000e9, 0x0000004f, 0x0004003d, 0x00000006, 0x00000104,
    0x00000103, 0x00050041, 0x00000007, 0x00000105, 0x000000d7, 0x0000004f, 0x0004003d, 0x00000006,
    0x00000106, 0x00000105, 0x00050082, 0x00000006, 0x00000107, 0x00000104, 0x00000106, 0x00050084,
    0x00000006, 0x00000108, 0x00000102, 0x00000107, 0x00050082, 0x00000006, 0x00000109, 0x000000fd,
    0x00000108, 0x0003003e, 0x000000f2, 0x00000109, 0x0004003d, 0x00000006, 0x0000010c, 0x000000f2,
    0x000500aa, 0x00000019, 0x0000010d, 0x0000010c, 0x00000018, 0x000400a8, 0x00000019, 0x0000010e,
    0x0000010d, 0x000300f7, 0x00000110, 0x00000000, 0x000400fa, 0x0000010e, 0x0000010f, 0x00000110,
    0x000200f8, 0x0000010f, 0x00050041, 0x0000007a, 0x00000112, 0x00000078, 0x00000111, 0x0004003d,
    0x0000000d, 0x00000113, 0x00000112, 0x000500ad, 0x00000019, 0x00000114, 0x00000113, 0x00000035,
    0x0004003d, 0x00000006, 0x00000115, 0x000000f2, 0x000500ad, 0x00000019, 0x00000116, 0x00000115,
    0x00000018, 0x000500a7, 0x00000019, 0x00000117, 0x00000114, 0x00000116, 0x000200f9, 0x00000110,
    0x000200f8, 0x00000110, 0x000700f5, 0x00000019, 0x00000118, 0x0000010d, 0x00000005, 0x00000117,
    0x0000010f, 0x000400a8, 0x00000019, 0x00000119, 0x00000118, 0x000300f7, 0x0000011b, 0x00000000,
    0x000400fa, 0x00000119, 0x0000011a, 0x0000011b, 0x000200f8, 0x0000011a, 0x00050041, 0x0000007a,
    0x0000011c, 0x00000078, 0x00000111, 0x0004003d, 0x0000000d, 0x0000011d, 0x0000011c, 0x000500b1,
    0x00000019, 0x0000011e, 0x0000011d, 0x00000035, 0x0004003d, 0x00000006, 0x0000011f, 0x000000f2,
    0x000500b1, 0x00000019, 0x00000120, 0x0000011f, 0x00000018, 0x000500a7, 0x00000019, 0x00000121,
    0x0000011e, 0x00000120, 0x000200f9, 0x0000011b, 0x000200f8, 0x0000011b, 0x000700f5, 0x00000019,
    0x00000122, 0x00000118, 0x00000110, 0x00000121, 0x0000011a, 0x0003003e, 0x0000010b, 0x00000122,
    0x00050041, 0x00000010, 0x00000125, 0x000000bb, 0x0000004a, 0x0004003d, 0x0000000d, 0x00000126,
    0x00000125, 0x0004007c, 0x00000049, 0x00000127, 0x00000126, 0x000500c7, 0x00000049, 0x00000129,
    0x00000127, 0x00000128, 0x0003003e, 0x00000124, 0x00000129, 0x0004003d, 0x0000000d, 0x0000012b,
    0x000000d0, 0x00050080, 0x0000000d, 0x0000012c, 0x0000012b, 0x0000003c, 0x00060041, 0x00000046,
    0x0000012d, 0x00000042, 0x00000035, 0x0000012c, 0x0004003d, 0x0000000e, 0x0000012e, 0x0000012d,
    0x0003003e, 0x0000012a, 0x0000012e, 0x00050041, 0x00000010, 0x0000012f, 0x0000012a, 0x0000004a,
    0x0004003d, 0x0000000d, 0x00000130, 0x0000012f, 0x000500af, 0x00000019, 0x00000131, 0x00000130,
    0x00000035, 0x000300f7, 0x00000133, 0x00000000, 0x000400fa, 0x00000131, 0x00000132, 0x00000133,
    0x000200f8, 0x00000132, 0x00050041, 0x00000010, 0x00000135, 0x000000c7, 0x0000004f, 0x0004003d,
    0x0000000d, 0x00000136, 0x00000135, 0x00050041, 0x00000010, 0x00000137, 0x0000012a, 0x0000004f,
    0x0004003d, 0x0000000d, 0x00000138, 0x00000137, 0x00050084, 0x0000000d, 0x00000139, 0x00000136,
    0x00000138, 0x00050041, 0x00000010, 0x0000013a, 0x000000c7, 0x00000057, 0x0004003d, 0x0000000d,
    0x0000013b, 0x0000013a, 0x00050041, 0x00000010, 0x0000013c, 0x0000012a, 0x00000057, 0x0004003d,
    0x0000000d, 0x0000013d, 0x0000013c, 0x00050084, 0x0000000d, 0x0000013e, 0x0000013b, 0x0000013d,
    0x00050080, 0x0000000d, 0x0000013f, 0x00000139, 0x0000013e, 0x00050041, 0x00000010, 0x00000140,
    0x000000c7, 0x00000060, 0x0004003d, 0x0000000d, 0x00000141, 0x00000140, 0x00050041, 0x00000010,
    0x00000142, 0x0000012a, 0x00000060, 0x0004003d, 0x0000000d, 0x00000143, 0x00000142, 0x00050084,
    0x0000000d, 0x00000144, 0x00000141, 0x00000143, 0x00050080, 0x0000000d, 0x00000145, 0x0000013f,
    0x00000144, 0x0003003e, 0x00000134, 0x00000145, 0x0004003d, 0x00000006, 0x00000146, 0x000000f2,
    0x000500b1, 0x00000019, 0x00000147, 0x00000146, 0x00000018, 0x000300f7, 0x00000149, 0x00000000,
    0x000400fa, 0x00000147, 0x00000148, 0x00000149, 0x000200f8, 0x00000148, 0x0004003d, 0x0000000d,
    0x0000014a, 0x00000134, 0x0004007e, 0x0000000d, 0x0000014b, 0x0000014a, 0x0003003e, 0x00000134,
    0x0000014b, 0x000200f9, 0x00000149, 0x000200f8, 0x00000149, 0x0004003d, 0x0000000d, 0x0000014c,
    0x00000134, 0x000500b1, 0x00000019, 0x0000014d, 0x0000014c, 0x00000035, 0x000300f7, 0x0000014f,
    0x00000000, 0x000400fa, 0x0000014d, 0x0000014e, 0x0000014f, 0x000200f8, 0x0000014e, 0x0003003e,
    0x00000134, 0x00000035, 0x000200f9, 0x0000014f, 0x000200f8, 0x0000014f, 0x00050041, 0x00000010,
    0x00000151, 0x0000012a, 0x0000004a, 0x0004003d, 0x0000000d, 0x00000152, 0x00000151, 0x00050041,
    0x00000010, 0x00000154, 0x0000012a, 0x0000004a, 0x0004003d, 0x0000000d, 0x00000155, 0x00000154,
    0x00050082, 0x0000000d, 0x00000156, 0x00000153, 0x00000155, 0x0004003d, 0x0000000d, 0x00000157,
    0x00000134, 0x000500c3, 0x0000000d, 0x00000159, 0x00000157, 0x00000158, 0x00050084, 0x0000000d,
    0x0000015a, 0x00000156, 0x00000159, 0x000500c3, 0x0000000d, 0x0000015b, 0x0000015a, 0x00000158,
    0x00050080, 0x0000000d, 0x0000015c, 0x00000152, 0x0000015b, 0x0004007c, 0x00000049, 0x0000015d,
    0x0000015c, 0x0003003e, 0x00000150, 0x0000015d, 0x0004003d, 0x00000049, 0x0000015e, 0x00000124,
    0x000500c2, 0x00000049, 0x00000160, 0x0000015e, 0x0000015f, 0x000500c7, 0x00000049, 0x00000162,
    0x00000160, 0x00000161, 0x0004003d, 0x00000049, 0x00000163, 0x00000150, 0x00050084, 0x00000049,
    0x00000164, 0x00000162, 0x00000163, 0x00050080, 0x00000049, 0x00000166, 0x00000164, 0x00000165,
    0x000500c2, 0x00000049, 0x00000168, 0x00000166, 0x00000167, 0x000500c4, 0x00000049, 0x00000169,
    0x00000168, 0x0000015f, 0x0004003d, 0x00000049, 0x0000016a, 0x00000124, 0x000500c2, 0x00000049,
    0x0000016b, 0x0000016a, 0x00000167, 0x000500c7, 0x00000049, 0x0000016c, 0x0000016b, 0x00000161,
    0x0004003d, 0x00000049, 0x0000016d, 0x00000150, 0x00050084, 0x00000049, 0x0000016e, 0x0000016c,
    0x0000016d, 0x00050080, 0x00000049, 0x0000016f, 0x0000016e, 0x00000165, 0x000500c2, 0x00000049,
    0x00000170, 0x0000016f, 0x00000167, 0x000500c4, 0x00000049, 0x00000171, 0x00000170, 0x00000167,
    0x000500c5, 0x00000049, 0x00000172, 0x00000169, 0x00000171, 0x0004003d, 0x00000049, 0x00000173,
    0x00000124, 0x000500c7, 0x00000049, 0x00000174, 0x00000173, 0x00000161, 0x0004003d, 0x00000049,
    0x00000175, 0x00000150, 0x00050084, 0x00000049, 0x00000176, 0x00000174, 0x00000175, 0x00050080,
    0x00000049, 0x00000177, 0x00000176, 0x00000165, 0x000500c2, 0x00000049, 0x00000178, 0x00000177,
    0x00000167, 0x000500c5, 0x00000049, 0x00000179, 0x00000172, 0x00000178, 0x0003003e, 0x00000124,
    0x00000179, 0x000200f9, 0x00000133, 0x000200f8, 0x00000133, 0x0004003d, 0x00000006, 0x0000017a,
    0x000000f2, 0x000500b1, 0x00000019, 0x0000017b, 0x0000017a, 0x00000018, 0x000300f7, 0x0000017d,
    0x00000000, 0x000400fa, 0x0000017b, 0x0000017c, 0x0000017d, 0x000200f8, 0x0000017c, 0x0004003d,
    0x00000011, 0x0000017f, 0x000000e0, 0x0003003e, 0x0000017e, 0x0000017f, 0x0004003d, 0x00000011,
    0x00000180, 0x000000e9, 0x0003003e, 0x000000e0, 0x00000180, 0x0004003d, 0x00000011, 0x00000181,
    0x0000017e, 0x0003003e, 0x000000e9, 0x00000181, 0x0004003d, 0x00000006, 0x00000182, 0x000000f2,
    0x0004007e, 0x00000006, 0x00000183, 0x00000182, 0x0003003e, 0x000000f2, 0x00000183, 0x000200f9,
    0x0000017d, 0x000200f8, 0x0000017d, 0x0004003d, 0x00000019, 0x00000184, 0x0000010b, 0x000300f7,
    0x00000186, 0x00000000, 0x000400fa, 0x00000184, 0x00000185, 0x00000186, 0x000200f8, 0x00000185,
    0x0003003e, 0x000000f2, 0x00000187, 0x000200f9, 0x00000186, 0x000200f8, 0x00000186, 0x00050041,
    0x00000007, 0x00000189, 0x000000e0, 0x0000004f, 0x0004003d, 0x00000006, 0x0000018a, 0x00000189,
    0x00050041, 0x00000007, 0x0000018b, 0x000000d7, 0x0000004f, 0x0004003d, 0x00000006, 0x0000018c,
    0x0000018b, 0x00050082, 0x00000006, 0x0000018d, 0x0000018a, 0x0000018c, 0x0003003e, 0x00000188,
    0x0000018d, 0x00050041, 0x00000007, 0x0000018f, 0x000000e0, 0x00000057, 0x0004003d, 0x00000006,
    0x00000190, 0x0000018f, 0x00050041, 0x00000007, 0x00000191, 0x000000d7, 0x00000057, 0x0004003d,
    0x00000006, 0x00000192, 0x00000191, 0x00050082, 0x00000006, 0x00000193, 0x00000190, 0x00000192,
    0x0003003e, 0x0000018e, 0x00000193, 0x00050041, 0x00000007, 0x00000195, 0x000000e9, 0x0000004f,
    0x0004003d, 0x00000006, 0x00000196, 0x00000195, 0x00050041, 0x00000007, 0x00000197, 0x000000d7,
    0x0000004f, 0x0004003d, 0x00000006, 0x00000198, 0x00000197, 0x00050082, 0x00000006, 0x00000199,
    0x00000196, 0x00000198, 0x0003003e, 0x00000194, 0x00000199, 0x00050041, 0x00000007, 0x0000019b,
    0x000000e9, 0x00000057, 0x0004003d, 0x00000006, 0x0000019c, 0x0000019b, 0x00050041, 0x00000007,
    0x0000019d, 0x000000d7, 0x00000057, 0x0004003d, 0x00000006, 0x0000019e, 0x0000019d, 0x00050082,
    0x00000006, 0x0000019f, 0x0000019c, 0x0000019e, 0x0003003e, 0x0000019a, 0x0000019f, 0x00050041,
    0x00000007, 0x000001a1, 0x000000e0, 0x00000060, 0x0004003d, 0x00000006, 0x000001a2, 0x000001a1,
    0x00050041, 0x00000007, 0x000001a3, 0x000000d7, 0x00000060, 0x0004003d, 0x00000006, 0x000001a4,
    0x000001a3, 0x00050082, 0x00000006, 0x000001a5, 0x000001a2, 0x000001a4, 0x0003003e, 0x000001a0,
    0x000001a5, 0x00050041, 0x00000007, 0x000001a7, 0x000000e9, 0x00000060, 0x0004003d, 0x00000006,
    0x000001a8, 0x000001a7, 0x00050041, 0x00000007, 0x000001a9, 0x000000d7, 0x00000060, 0x0004003d,
    0x00000006, 0x000001aa, 0x000001a9, 0x00050082, 0x00000006, 0x000001ab, 0x000001a8, 0x000001aa,
    0x0003003e, 0x000001a6, 0x000001ab, 0x0004003d, 0x00000006, 0x000001ae, 0x000001a0, 0x0004003d,
    0x00000006, 0x000001af, 0x0000019a, 0x00050084, 0x00000006, 0x000001b0, 0x000001ae, 0x000001af,
    0x0004003d, 0x00000006, 0x000001b1, 0x000001a6, 0x0004003d, 0x00000006, 0x000001b2, 0x0000018e,
    0x00050084, 0x00000006, 0x000001b3, 0x000001b1, 0x000001b2, 0x00050082, 0x00000006, 0x000001b4,
    0x000001b0, 0x000001b3, 0x00050084, 0x00000006, 0x000001b5, 0x000001ad, 0x000001b4, 0x0004003d,
    0x00000006, 0x000001b6, 0x000000f2, 0x00050080, 0x00000006, 0x000001b7, 0x000001b5, 0x000001b6,
    0x0004003d, 0x00000006, 0x000001b9, 0x000000f2, 0x00050084, 0x00000006, 0x000001ba, 0x000001b8,
    0x000001b9, 0x0003003e, 0x000001bb, 0x000001b7, 0x0003003e, 0x000001bc, 0x000001ba, 0x00060039,
    0x00000006, 0x000001bd, 0x0000000b, 0x000001bb, 0x000001bc, 0x0003003e, 0x000001ac, 0x000001bd,
    0x0004003d, 0x00000006, 0x000001bf, 0x000001a6, 0x0004003d, 0x00000006, 0x000001c0, 0x00000188,
    0x00050084, 0x00000006, 0x000001c1, 0x000001bf, 0x000001c0, 0x0004003d, 0x00000006, 0x000001c2,
    0x000001a0, 0x0004003d, 0x00000006, 0x000001c3, 0x00000194, 0x00050084, 0x00000006, 0x000001c4,
    0x000001c2, 0x000001c3, 0x00050082, 0x00000006, 0x000001c5, 0x000001c1, 0x000001c4, 0x00050084,
    0x00000006, 0x000001c6, 0x000001ad, 0x000001c5, 0x0004003d, 0x00000006, 0x000001c7, 0x000000f2,
    0x00050080, 0x00000006, 0x000001c8, 0x000001c6, 0x000001c7, 0x0004003d, 0x00000006, 0x000001c9,
    0x000000f2, 0x00050084, 0x00000006, 0x000001ca, 0x000001b8, 0x000001c9, 0x0003003e, 0x000001cb,
    0x000001c8, 0x0003003e, 0x000001cc, 0x000001ca, 0x00060039, 0x00000006, 0x000001cd, 0x0000000b,
    0x000001cb, 0x000001cc, 0x0003003e, 0x000001be, 0x000001cd, 0x00050041, 0x00000007, 0x000001d0,
    0x000000d7, 0x00000060, 0x0004003d, 0x00000006, 0x000001d1, 0x000001d0, 0x00050084, 0x00000006,
    0x000001d2, 0x000001cf, 0x000001d1, 0x0004003d, 0x00000006, 0x000001d3, 0x000001ac, 0x00050084,
    0x00000006, 0x000001d4, 0x000001b8, 0x000001d3, 0x00050041, 0x00000007, 0x000001d5, 0x000000d7,
    0x0000004f, 0x0004003d, 0x00000006, 0x000001d6, 0x000001d5, 0x00050084, 0x00000006, 0x000001d7,
    0x000001d4, 0x000001d6, 0x0004003d, 0x00000006, 0x000001d8, 0x000001be, 0x00050084, 0x00000006,
    0x000001d9, 0x000001b8, 0x000001d8, 0x00050041, 0x00000007, 0x000001da, 0x000000d7, 0x00000057,
    0x0004003d, 0x00000006, 0x000001db, 0x000001da, 0x00050084, 0x00000006, 0x000001dc, 0x000001d9,
    0x000001db, 0x00050080, 0x00000006, 0x000001dd, 0x000001d7, 0x000001dc, 0x0003003e, 0x000001df,
    0x000001dd, 0x0003003e, 0x000001e0, 0x000001de, 0x00060039, 0x00000006, 0x000001e1, 0x0000000b,
    0x000001df, 0x000001e0, 0x00050082, 0x00000006, 0x000001e2, 0x000001d2, 0x000001e1, 0x0003003e,
    0x000001ce, 0x000001e2, 0x00050041, 0x00000007, 0x000001e4, 0x000000d7, 0x0000004f, 0x0004003d,
    0x00000006, 0x000001e5, 0x000001e4, 0x00040072, 0x0000000d, 0x000001e6, 0x000001e5, 0x00050041,
    0x00000007, 0x000001e7, 0x000000d7, 0x00000057, 0x0004003d, 0x00000006, 0x000001e8, 0x000001e7,
    0x00040072, 0x0000000d, 0x000001e9, 0x000001e8, 0x00050041, 0x00000007, 0x000001ea, 0x000000e0,
    0x0000004f, 0x0004003d, 0x00000006, 0x000001eb, 0x000001ea, 0x00040072, 0x0000000d, 0x000001ec,
    0x000001eb, 0x00050041, 0x00000007, 0x000001ed, 0x000000e0, 0x00000057, 0x0004003d, 0x00000006,
    0x000001ee, 0x000001ed, 0x00040072, 0x0000000d, 0x000001ef, 0x000001ee, 0x00070050, 0x0000000e,
    0x000001f0, 0x000001e6, 0x000001e9, 0x000001ec, 0x000001ef, 0x0003003e, 0x000001e3, 0x000001f0,
    0x00050041, 0x00000007, 0x000001f4, 0x000000e9, 0x0000004f, 0x0004003d, 0x00000006, 0x000001f5,
    0x000001f4, 0x00040072, 0x0000000d, 0x000001f6, 0x000001f5, 0x00050041, 0x00000007, 0x000001f7,
    0x000000e9, 0x00000057, 0x0004003d, 0x00000006, 0x000001f8, 0x000001f7, 0x00040072, 0x0000000d,
    0x000001f9, 0x000001f8, 0x00050050, 0x000001f1, 0x000001fa, 0x000001f6, 0x000001f9, 0x0003003e,
    0x000001f3, 0x000001fa, 0x0004003d, 0x0000000e, 0x000001fc, 0x000001e3, 0x0007004f, 0x000001f1,
    0x000001fd, 0x000001fc, 0x000001fc, 0x00000000, 0x00000001, 0x0004003d, 0x0000000e, 0x000001fe,
    0x000001e3, 0x0007004f, 0x000001f1, 0x000001ff, 0x000001fe, 0x000001fe, 0x00000002, 0x00000003,
    0x0007000c, 0x000001f1, 0x00000200, 0x00000001, 0x00000027, 0x000001fd, 0x000001ff, 0x0004003d,
    0x000001f1, 0x00000201, 0x000001f3, 0x0007000c, 0x000001f1, 0x00000202, 0x00000001, 0x00000027,
    0x00000200, 0x00000201, 0x00050050, 0x000001f1, 0x00000203, 0x00000079, 0x00000079, 0x000500c3,
    0x000001f1, 0x00000204, 0x00000202, 0x00000203, 0x00050041, 0x00000010, 0x00000205, 0x000001fb,
    0x0000004f, 0x00050051, 0x0000000d, 0x00000206, 0x00000204, 0x00000000, 0x0003003e, 0x00000205,
    0x00000206, 0x00050041, 0x00000010, 0x00000207, 0x000001fb, 0x00000057, 0x00050051, 0x0000000d,
    0x00000208, 0x00000204, 0x00000001, 0x0003003e, 0x00000207, 0x00000208, 0x0004003d, 0x0000000e,
    0x00000209, 0x000001e3, 0x0007004f, 0x000001f1, 0x0000020a, 0x00000209, 0x00000209, 0x00000000,
    0x00000001, 0x0004003d, 0x0000000e, 0x0000020b, 0x000001e3, 0x0007004f, 0x000001f1, 0x0000020c,
    0x0000020b, 0x0000020b, 0x00000002, 0x00000003, 0x0007000c, 0x000001f1, 0x0000020d, 0x00000001,
    0x0000002a, 0x0000020a, 0x0000020c, 0x0004003d, 0x000001f1, 0x0000020e, 0x000001f3, 0x0007000c,
    0x000001f1, 0x0000020f, 0x00000001, 0x0000002a, 0x0000020d, 0x0000020e, 0x00050050, 0x000001f1,
    0x00000210, 0x00000079, 0x00000079, 0x000500c3, 0x000001f1, 0x00000211, 0x0000020f, 0x00000210,
    0x00050050, 0x000001f1, 0x00000212, 0x00000071, 0x00000071, 0x00050080, 0x000001f1, 0x00000213,
    0x00000211, 0x00000212, 0x00050041, 0x00000010, 0x00000214, 0x000001fb, 0x00000060, 0x00050051,
    0x0000000d, 0x00000215, 0x00000213, 0x00000000, 0x0003003e, 0x00000214, 0x00000215, 0x00050041,
    0x00000010, 0x00000216, 0x000001fb, 0x0000004a, 0x00050051, 0x0000000d, 0x00000217, 0x00000213,
    0x00000001, 0x0003003e, 0x00000216, 0x00000217, 0x0004003d, 0x0000000e, 0x00000218, 0x000001fb,
    0x00050041, 0x0000021a, 0x0000021b, 0x00000078, 0x00000035, 0x0004003d, 0x00000075, 0x0000021c,
    0x0000021b, 0x0004006e, 0x000001f1, 0x0000021d, 0x0000021c, 0x00050041, 0x0000021a, 0x0000021e,
    0x00000078, 0x00000035, 0x0004003d, 0x00000075, 0x0000021f, 0x0000021e, 0x0004006e, 0x000001f1,
    0x00000220, 0x0000021f, 0x00050051, 0x0000000d, 0x00000221, 0x0000021d, 0x00000000, 0x00050051,
    0x0000000d, 0x00000222, 0x0000021d, 0x00000001, 0x00050051, 0x0000000d, 0x00000223, 0x00000220,
    0x00000000, 0x00050051, 0x0000000d, 0x00000224, 0x00000220, 0x00000001, 0x00070050, 0x0000000e,
    0x00000225, 0x00000221, 0x00000222, 0x00000223, 0x00000224, 0x0008000c, 0x0000000e, 0x00000226,
    0x00000001, 0x0000002d, 0x00000218, 0x00000219, 0x00000225, 0x0003003e, 0x000001fb, 0x00000226,
    0x0004003d, 0x00000019, 0x00000227, 0x0000010b, 0x000300f7, 0x00000229, 0x00000000, 0x000400fa,
    0x00000227, 0x00000228, 0x00000229, 0x000200f8, 0x00000228, 0x0003003e, 0x000001fb, 0x00000219,
    0x000200f9, 0x00000229, 0x000200f8, 0x00000229, 0x0004003d, 0x0000000d, 0x0000022c, 0x0000022b,
    0x0003003e, 0x0000022a, 0x0000022c, 0x0004003d, 0x0000000d, 0x0000022f, 0x0000022a, 0x000500c7,
    0x0000000d, 0x00000230, 0x0000022f, 0x00000071, 0x000500ab, 0x00000019, 0x00000231, 0x00000230,
    0x00000035, 0x000300f7, 0x00000234, 0x00000000, 0x000400fa, 0x00000231, 0x00000233, 0x00000237,
    0x000200f8, 0x00000233, 0x00050041, 0x00000010, 0x00000235, 0x000001fb, 0x00000060, 0x0004003d,
    0x0000000d, 0x00000236, 0x00000235, 0x0003003e, 0x00000232, 0x00000236, 0x000200f9, 0x00000234,
    0x000200f8, 0x00000237, 0x00050041, 0x00000010, 0x00000238, 0x000001fb, 0x0000004f, 0x0004003d,
    0x0000000d, 0x00000239, 0x00000238, 0x0003003e, 0x00000232, 0x00000239, 0x000200f9, 0x00000234,
    0x000200f8, 0x00000234, 0x0004003d, 0x0000000d, 0x0000023a, 0x00000232, 0x0004006f, 0x00000074,
    0x0000023b, 0x0000023a, 0x0004003d, 0x0000000d, 0x0000023c, 0x0000022a, 0x000500c7, 0x0000000d,
    0x0000023d, 0x0000023c, 0x00000086, 0x000500ab, 0x00000019, 0x0000023e, 0x0000023d, 0x00000035,
    0x000300f7, 0x00000241, 0x00000000, 0x000400fa, 0x0000023e, 0x00000240, 0x00000244, 0x000200f8,
    0x00000240, 0x00050041, 0x00000010, 0x00000242, 0x000001fb, 0x0000004a, 0x0004003d, 0x0000000d,
    0x00000243, 0x00000242, 0x0003003e, 0x0000023f, 0x00000243, 0x000200f9, 0x00000241, 0x000200f8,
    0x00000244, 0x00050041, 0x00000010, 0x00000245, 0x000001fb, 0x00000057, 0x0004003d, 0x0000000d,
    0x00000246, 0x00000245, 0x0003003e, 0x0000023f, 0x00000246, 0x000200f9, 0x00000241, 0x000200f8,
    0x00000241, 0x0004003d, 0x0000000d, 0x00000247, 0x0000023f, 0x0004006f, 0x00000074, 0x00000248,
    0x00000247, 0x00050050, 0x00000075, 0x00000249, 0x0000023b, 0x00000248, 0x0003003e, 0x0000022e,
    0x00000249, 0x0004003d, 0x00000075, 0x0000024f, 0x0000022e, 0x00050041, 0x0000021a, 0x00000250,
    0x00000078, 0x00000035, 0x0004003d, 0x00000075, 0x00000251, 0x00000250, 0x00050088, 0x00000075,
    0x00000252, 0x0000024f, 0x00000251, 0x0005008e, 0x00000075, 0x00000254, 0x00000252, 0x00000253,
    0x00050050, 0x00000075, 0x00000256, 0x00000255, 0x00000255, 0x00050083, 0x00000075, 0x00000257,
    0x00000254, 0x00000256, 0x00050051, 0x00000074, 0x00000259, 0x00000257, 0x00000000, 0x00050051,
    0x00000074, 0x0000025a, 0x00000257, 0x00000001, 0x00070050, 0x0000024a, 0x0000025b, 0x00000259,
    0x0000025a, 0x00000258, 0x00000255, 0x00050041, 0x0000025c, 0x0000025d, 0x0000024e, 0x00000035,
    0x0003003e, 0x0000025d, 0x0000025b, 0x0004003d, 0x000001f1, 0x00000260, 0x000001f3, 0x0003003e,
    0x0000025f, 0x00000260, 0x0004003d, 0x00000049, 0x00000264, 0x00000124, 0x00050050, 0x00000261,
    0x00000265, 0x00000264, 0x0000004a, 0x0003003e, 0x00000263, 0x00000265, 0x0004003d, 0x0000000e,
    0x00000268, 0x000001e3, 0x0003003e, 0x00000267, 0x00000268, 0x0004003d, 0x00000006, 0x0000026c,
    0x000001ac, 0x0004007c, 0x0000001e, 0x0000026d, 0x0000026c, 0x000500c7, 0x0000001e, 0x0000026f,
    0x0000026d, 0x0000026e, 0x00040071, 0x00000049, 0x00000270, 0x0000026f, 0x0004003d, 0x00000006,
    0x00000271, 0x000001be, 0x0004007c, 0x0000001e, 0x00000272, 0x00000271, 0x000500c7, 0x0000001e,
    0x00000273, 0x00000272, 0x0000026e, 0x00040071, 0x00000049, 0x00000274, 0x00000273, 0x0004003d,
    0x00000006, 0x00000275, 0x000001ce, 0x0004007c, 0x0000001e, 0x00000276, 0x00000275, 0x000500c7,
    0x0000001e, 0x00000277, 0x00000276, 0x0000026e, 0x00040071, 0x00000049, 0x00000278, 0x00000277,
    0x00070050, 0x00000269, 0x00000279, 0x00000270, 0x00000274, 0x00000278, 0x0000004f, 0x0003003e,
    0x0000026b, 0x00000279, 0x000100fd, 0x00010038, 0x00050036, 0x00000006, 0x0000000b, 0x00000000,
    0x00000008, 0x00030037, 0x00000007, 0x00000009, 0x00030037, 0x00000007, 0x0000000a, 0x000200f8,
    0x0000000c, 0x0004003d, 0x00000006, 0x00000017, 0x00000009, 0x000500af, 0x00000019, 0x0000001a,
    0x00000017, 0x00000018, 0x000300f7, 0x0000001c, 0x00000000, 0x000400fa, 0x0000001a, 0x0000001b,
    0x0000001c, 0x000200f8, 0x0000001b, 0x0004003d, 0x00000006, 0x0000001d, 0x00000009, 0x0004007c,
    0x0000001e, 0x0000001f, 0x0000001d, 0x0004003d, 0x00000006, 0x00000020, 0x0000000a, 0x0004007c,
    0x0000001e, 0x00000021, 0x00000020, 0x00050086, 0x0000001e, 0x00000022, 0x0000001f, 0x00000021,
    0x0004007c, 0x00000006, 0x00000023, 0x00000022, 0x000200fe, 0x00000023, 0x000200f8, 0x0000001c,
    0x0004003d, 0x00000006, 0x00000025, 0x00000009, 0x0004007e, 0x00000006, 0x00000026, 0x00000025,
    0x0004007c, 0x0000001e, 0x00000027, 0x00000026, 0x0004003d, 0x00000006, 0x00000028, 0x0000000a,
    0x0004007c, 0x0000001e, 0x00000029, 0x00000028, 0x00050080, 0x0000001e, 0x0000002a, 0x00000027,
    0x00000029, 0x00050082, 0x0000001e, 0x0000002c, 0x0000002a, 0x0000002b, 0x0004003d, 0x00000006,
    0x0000002d, 0x0000000a, 0x0004007c, 0x0000001e, 0x0000002e, 0x0000002d, 0x00050086, 0x0000001e,
    0x0000002f, 0x0000002c, 0x0000002e, 0x0004007c, 0x00000006, 0x00000030, 0x0000002f, 0x0004007e,
    0x00000006, 0x00000031, 0x00000030, 0x000200fe, 0x00000031, 0x00010038, 0x00050036, 0x00000011,
    0x00000015, 0x00000000, 0x00000012, 0x00030037, 0x0000000f, 0x00000013, 0x00030037, 0x00000010,
    0x00000014, 0x000200f8, 0x00000016, 0x0004003b, 0x00000010, 0x00000034, 0x00000007, 0x0004003b,
    0x0000000f, 0x0000003e, 0x00000007, 0x0004003b, 0x0000004c, 0x0000004d, 0x00000007, 0x0004003b,
    0x00000007, 0x00000073, 0x00000007, 0x0004003b, 0x00000007, 0x00000087, 0x00000007, 0x0004003b,
    0x00000007, 0x00000088, 0x00000007, 0x0004003b, 0x00000007, 0x00000098, 0x00000007, 0x0004003b,
    0x00000007, 0x00000099, 0x00000007, 0x0004003b, 0x00000007, 0x000000a2, 0x00000007, 0x0004003b,
    0x00000007, 0x000000a3, 0x00000007, 0x0003003e, 0x00000034, 0x00000035, 0x000200f9, 0x00000036,
    0x000200f8, 0x00000036, 0x000400f6, 0x00000038, 0x00000039, 0x00000000, 0x000200f9, 0x0000003a,
    0x000200f8, 0x0000003a, 0x0004003d, 0x0000000d, 0x0000003b, 0x00000034, 0x000500b1, 0x00000019,
    0x0000003d, 0x0000003b, 0x0000003c, 0x000400fa, 0x0000003d, 0x00000037, 0x00000038, 0x000200f8,
    0x00000037, 0x0004003d, 0x0000000d, 0x00000043, 0x00000014, 0x0004003d, 0x0000000d, 0x00000044,
    0x00000034, 0x00050080, 0x0000000d, 0x00000045, 0x00000043, 0x00000044, 0x00060041, 0x00000046,
    0x00000047, 0x00000042, 0x00000035, 0x00000045, 0x0004003d, 0x0000000e, 0x00000048, 0x00000047,
    0x0003003e, 0x0000003e, 0x00000048, 0x0004003d, 0x0000000d, 0x0000004e, 0x00000034, 0x00050041,
    0x00000010, 0x00000050, 0x0000003e, 0x0000004f, 0x0004003d, 0x0000000d, 0x00000051, 0x00000050,
    0x00040072, 0x00000006, 0x00000052, 0x00000051, 0x00050041, 0x00000010, 0x00000053, 0x00000013,
    0x0000004f, 0x0004003d, 0x0000000d, 0x00000054, 0x00000053, 0x00040072, 0x00000006, 0x00000055,
    0x00000054, 0x00050084, 0x00000006, 0x00000056, 0x00000052, 0x00000055, 0x00050041, 0x00000010,
    0x00000058, 0x0000003e, 0x00000057, 0x0004003d, 0x0000000d, 0x00000059, 0x00000058, 0x00040072,
    0x00000006, 0x0000005a, 0x00000059, 0x00050041, 0x00000010, 0x0000005b, 0x00000013, 0x00000057,
    0x0004003d, 0x0000000d, 0x0000005c, 0x0000005b, 0x00040072, 0x00000006, 0x0000005d, 0x0000005c,
    0x00050084, 0x00000006, 0x0000005e, 0x0000005a, 0x0000005d, 0x00050080, 0x00000006, 0x0000005f,
    0x00000056, 0x0000005e, 0x00050041, 0x00000010, 0x00000061, 0x0000003e, 0x00000060, 0x0004003d,
    0x0000000d, 0x00000062, 0x00000061, 0x00040072, 0x00000006, 0x00000063, 0x00000062, 0x00050041,
    0x00000010, 0x00000064, 0x00000013, 0x00000060, 0x0004003d, 0x0000000d, 0x00000065, 0x00000064,
    0x00040072, 0x00000006, 0x00000066, 0x00000065, 0x00050084, 0x00000006, 0x00000067, 0x00000063,
    0x00000066, 0x00050080, 0x00000006, 0x00000068, 0x0000005f, 0x00000067, 0x000500c3, 0x00000006,
    0x0000006a, 0x00000068, 0x00000069, 0x00050041, 0x00000010, 0x0000006b, 0x0000003e, 0x0000004a,
    0x0004003d, 0x0000000d, 0x0000006c, 0x0000006b, 0x00040072, 0x00000006, 0x0000006d, 0x0000006c,
    0x00050080, 0x00000006, 0x0000006e, 0x0000006a, 0x0000006d, 0x00050041, 0x00000007, 0x0000006f,
    0x0000004d, 0x0000004e, 0x0003003e, 0x0000006f, 0x0000006e, 0x000200f9, 0x00000039, 0x000200f8,
    0x00000039, 0x0004003d, 0x0000000d, 0x00000070, 0x00000034, 0x00050080, 0x0000000d, 0x00000072,
    0x00000070, 0x00000071, 0x0003003e, 0x00000034, 0x00000072, 0x000200f9, 0x00000036, 0x000200f8,
    0x00000038, 0x00050041, 0x0000007a, 0x0000007b, 0x00000078, 0x00000079, 0x0004003d, 0x0000000d,
    0x0000007c, 0x0000007b, 0x00040072, 0x00000006, 0x0000007d, 0x0000007c, 0x0003003e, 0x00000073,
    0x0000007d, 0x00050041, 0x0000007a, 0x0000007f, 0x00000078, 0x0000007e, 0x0004003d, 0x0000000d,
    0x00000080, 0x0000007f, 0x00040072, 0x00000006, 0x00000081, 0x00000080, 0x0004003d, 0x00000006,
    0x00000082, 0x00000073, 0x00050041, 0x00000007, 0x00000083, 0x0000004d, 0x00000035, 0x0004003d,
    0x00000006, 0x00000084, 0x00000083, 0x00050084, 0x00000006, 0x00000085, 0x00000082, 0x00000084,
    0x0003003e, 0x00000087, 0x00000085, 0x00050041, 0x00000007, 0x00000089, 0x0000004d, 0x00000086,
    0x0004003d, 0x00000006, 0x0000008a, 0x00000089, 0x0003003e, 0x00000088, 0x0000008a, 0x00060039,
    0x00000006, 0x0000008b, 0x0000000b, 0x00000087, 0x00000088, 0x00050080, 0x00000006, 0x0000008c,
    0x00000081, 0x0000008b, 0x00050080, 0x00000006, 0x0000008e, 0x0000008c, 0x0000008d, 0x000500c3,
    0x00000006, 0x0000008f, 0x0000008e, 0x00000079, 0x00050041, 0x0000007a, 0x00000091, 0x00000078,
    0x00000090, 0x0004003d, 0x0000000d, 0x00000092, 0x00000091, 0x00040072, 0x00000006, 0x00000093,
    0x00000092, 0x0004003d, 0x00000006, 0x00000094, 0x00000073, 0x00050041, 0x00000007, 0x00000095,
    0x0000004d, 0x00000071, 0x0004003d, 0x00000006, 0x00000096, 0x00000095, 0x00050084, 0x00000006,
    0x00000097, 0x00000094, 0x00000096, 0x0003003e, 0x00000098, 0x00000097, 0x00050041, 0x00000007,
    0x0000009a, 0x0000004d, 0x00000086, 0x0004003d, 0x00000006, 0x0000009b, 0x0000009a, 0x0003003e,
    0x00000099, 0x0000009b, 0x00060039, 0x00000006, 0x0000009c, 0x0000000b, 0x00000098, 0x00000099,
    0x00050082, 0x00000006, 0x0000009d, 0x00000093, 0x0000009c, 0x00050080, 0x00000006, 0x0000009e,
    0x0000009d, 0x0000008d, 0x000500c3, 0x00000006, 0x0000009f, 0x0000009e, 0x00000079, 0x0003003e,
    0x000000a2, 0x000000a1, 0x00050041, 0x00000007, 0x000000a4, 0x0000004d, 0x00000086, 0x0004003d,
    0x00000006, 0x000000a5, 0x000000a4, 0x0003003e, 0x000000a3, 0x000000a5, 0x00060039, 0x00000006,
    0x000000a6, 0x0000000b, 0x000000a2, 0x000000a3, 0x00050082, 0x00000006, 0x000000a7, 0x000000a0,
    0x000000a6, 0x00060050, 0x00000011, 0x000000a8, 0x0000008f, 0x0000009f, 0x000000a7, 0x000200fe,
    0x000000a8, 0x00010038,
};
TB_API const uint32_t tb_spv_fragt[2888] = {
    0x07230203, 0x00010000, 0x0008000b, 0x000001f1, 0x00000000, 0x00020011, 0x00000001, 0x00020011,
    0x0000000b, 0x0006000b, 0x00000001, 0x4c534c47, 0x6474732e, 0x3035342e, 0x00000000, 0x0003000e,
    0x00000000, 0x00000001, 0x000c000f, 0x00000004, 0x00000004, 0x6e69616d, 0x00000000, 0x0000008b,
    0x00000092, 0x000000a1, 0x000000c6, 0x000001de, 0x000001e4, 0x000001f0, 0x00030010, 0x00000004,
    0x00000007, 0x00030010, 0x00000004, 0x0000000c, 0x00030003, 0x00000002, 0x000001c2, 0x00070004,
    0x415f4c47, 0x675f4252, 0x735f7570, 0x65646168, 0x6e695f72, 0x00343674, 0x00040005, 0x00000004,
    0x6e69616d, 0x00000000, 0x00070005, 0x0000000e, 0x65676465, 0x32697628, 0x3269763b, 0x3269763b,
    0x0000003b, 0x00030005, 0x0000000b, 0x00000061, 0x00030005, 0x0000000c, 0x00000062, 0x00030005,
    0x0000000d, 0x00000070, 0x00060005, 0x00000015, 0x76696466, 0x34366928, 0x36693b31, 0x003b3134,
    0x00030005, 0x00000013, 0x00000061, 0x00030005, 0x00000014, 0x00000062, 0x00050005, 0x0000001b,
    0x28343669, 0x693b3169, 0x00003b31, 0x00030005, 0x00000019, 0x00006f6c, 0x00030005, 0x0000001a,
    0x00006968, 0x00030005, 0x0000001d, 0x00007865, 0x00030005, 0x00000026, 0x00007965, 0x00030005,
    0x0000002e, 0x00000065, 0x00030005, 0x00000087, 0x00000070, 0x00060005, 0x0000008b, 0x465f6c67,
    0x43676172, 0x64726f6f, 0x00000000, 0x00030005, 0x00000092, 0x00007176, 0x00040005, 0x00000093,
    0x61726170, 0x0000006d, 0x00040005, 0x00000096, 0x61726170, 0x0000006d, 0x00040005, 0x00000099,
    0x61726170, 0x0000006d, 0x00030005, 0x000000a1, 0x00006f76, 0x00040005, 0x000000a2, 0x61726170,
    0x0000006d, 0x00040005, 0x000000a5, 0x61726170, 0x0000006d, 0x00040005, 0x000000a7, 0x61726170,
    0x0000006d, 0x00040005, 0x000000af, 0x61726170, 0x0000006d, 0x00040005, 0x000000b1, 0x61726170,
    0x0000006d, 0x00040005, 0x000000b4, 0x61726170, 0x0000006d, 0x00030005, 0x000000be, 0x00000050,
    0x00030005, 0x000000c0, 0x00006c50, 0x00040006, 0x000000c0, 0x00000000, 0x00006c70, 0x00040005,
    0x000000c2, 0x6e616c70, 0x00007365, 0x00030005, 0x000000c6, 0x006d6376, 0x00030005, 0x000000d1,
    0x00006b6b, 0x00030005, 0x000000e8, 0x00000064, 0x00030005, 0x000000ef, 0x00000072, 0x00030005,
    0x000000f7, 0x00003074, 0x00030005, 0x000000f9, 0x00786554, 0x00040006, 0x000000f9, 0x00000000,
    0x00000074, 0x00030005, 0x000000fb, 0x00786574, 0x00030005, 0x00000100, 0x00003174, 0x00030005,
    0x00000105, 0x00003274, 0x00030005, 0x0000010a, 0x00003374, 0x00030005, 0x00000110, 0x00007561,
    0x00040005, 0x00000111, 0x61726170, 0x0000006d, 0x00040005, 0x00000114, 0x61726170, 0x0000006d,
    0x00030005, 0x00000118, 0x00007562, 0x00040005, 0x00000119, 0x61726170, 0x0000006d, 0x00040005,
    0x0000011c, 0x61726170, 0x0000006d, 0x00030005, 0x00000120, 0x00007563, 0x00040005, 0x00000121,
    0x61726170, 0x0000006d, 0x00040005, 0x00000124, 0x61726170, 0x0000006d, 0x00030005, 0x00000128,
    0x00007661, 0x00040005, 0x00000129, 0x61726170, 0x0000006d, 0x00040005, 0x0000012c, 0x61726170,
    0x0000006d, 0x00030005, 0x00000130, 0x00007662, 0x00040005, 0x00000131, 0x61726170, 0x0000006d,
    0x00040005, 0x00000134, 0x61726170, 0x0000006d, 0x00030005, 0x00000138, 0x00007663, 0x00040005,
    0x00000139, 0x61726170, 0x0000006d, 0x00040005, 0x0000013c, 0x61726170, 0x0000006d, 0x00030005,
    0x00000140, 0x00000057, 0x00030005, 0x0000014b, 0x00000058, 0x00030005, 0x00000151, 0x00000059,
    0x00030005, 0x00000157, 0x00007573, 0x00030005, 0x00000162, 0x00007673, 0x00030005, 0x0000016d,
    0x00000077, 0x00030005, 0x00000173, 0x00000068, 0x00030005, 0x00000179, 0x00000075, 0x00040005,
    0x0000017a, 0x61726170, 0x0000006d, 0x00040005, 0x0000017c, 0x61726170, 0x0000006d, 0x00040005,
    0x00000180, 0x61726170, 0x0000006d, 0x00040005, 0x00000181, 0x61726170, 0x0000006d, 0x00030005,
    0x00000183, 0x00000076, 0x00040005, 0x00000184, 0x61726170, 0x0000006d, 0x00040005, 0x00000186,
    0x61726170, 0x0000006d, 0x00040005, 0x00000189, 0x61726170, 0x0000006d, 0x00040005, 0x0000018a,
    0x61726170, 0x0000006d, 0x00040005, 0x0000018c, 0x61726170, 0x0000006d, 0x00040005, 0x0000018e,
    0x61726170, 0x0000006d, 0x00040005, 0x00000195, 0x61726170, 0x0000006d, 0x00040005, 0x00000197,
    0x61726170, 0x0000006d, 0x00030005, 0x0000019e, 0x00007074, 0x00030005, 0x000001a0, 0x00676d49,
    0x00040006, 0x000001a0, 0x00000000, 0x00007870, 0x00030005, 0x000001a2, 0x00676d69, 0x00030005,
    0x000001bd, 0x00000063, 0x00030005, 0x000001c2, 0x0000006b, 0x00060005, 0x000001de, 0x465f6c67,
    0x44676172, 0x68747065, 0x00000000, 0x00030005, 0x000001e4, 0x006c6f63, 0x00030005, 0x000001f0,
    0x00007076, 0x00040047, 0x0000008b, 0x0000000b, 0x0000000f, 0x00030047, 0x00000092, 0x0000000e,
    0x00040047, 0x00000092, 0x0000001e, 0x00000002, 0x00030047, 0x000000a1, 0x0000000e, 0x00040047,
    0x000000a1, 0x0000001e, 0x00000000, 0x00040047, 0x000000bf, 0x00000006, 0x00000010, 0x00030047,
    0x000000c0, 0x00000003, 0x00040048, 0x000000c0, 0x00000000, 0x00000018, 0x00050048, 0x000000c0,
    0x00000000, 0x00000023, 0x00000000, 0x00030047, 0x000000c2, 0x00000018, 0x00040047, 0x000000c2,
    0x00000021, 0x00000002, 0x00040047, 0x000000c2, 0x00000022, 0x00000000, 0x00030047, 0x000000c6,
    0x0000000e, 0x00040047, 0x000000c6, 0x0000001e, 0x00000001, 0x00040047, 0x000000f8, 0x00000006,
    0x00000010, 0x00030047, 0x000000f9, 0x00000003, 0x00040048, 0x000000f9, 0x00000000, 0x00000018,
    0x00050048, 0x000000f9, 0x00000000, 0x00000023, 0x00000000, 0x00030047, 0x000000fb, 0x00000018,
    0x00040047, 0x000000fb, 0x00000021, 0x00000005, 0x00040047, 0x000000fb, 0x00000022, 0x00000000,
    0x00040047, 0x0000019f, 0x00000006, 0x00000004, 0x00030047, 0x000001a0, 0x00000003, 0x00040048,
    0x000001a0, 0x00000000, 0x00000018, 0x00050048, 0x000001a0, 0x00000000, 0x00000023, 0x00000000,
    0x00030047, 0x000001a2, 0x00000018, 0x00040047, 0x000001a2, 0x00000021, 0x00000001, 0x00040047,
    0x000001a2, 0x00000022, 0x00000000, 0x00040047, 0x000001de, 0x0000000b, 0x00000016, 0x00040047,
    0x000001e4, 0x0000001e, 0x00000000, 0x00030047, 0x000001f0, 0x0000000e, 0x00040047, 0x000001f0,
    0x0000001e, 0x00000003, 0x00020013, 0x00000002, 0x00030021, 0x00000003, 0x00000002, 0x00040015,
    0x00000006, 0x00000020, 0x00000001, 0x00040017, 0x00000007, 0x00000006, 0x00000002, 0x00040020,
    0x00000008, 0x00000007, 0x00000007, 0x00020014, 0x00000009, 0x00060021, 0x0000000a, 0x00000009,
    0x00000008, 0x00000008, 0x00000008, 0x00040015, 0x00000010, 0x00000040, 0x00000001, 0x00040020,
    0x00000011, 0x00000007, 0x00000010, 0x00050021, 0x00000012, 0x00000010, 0x00000011, 0x00000011,
    0x00040020, 0x00000017, 0x00000007, 0x00000006, 0x00050021, 0x00000018, 0x00000010, 0x00000017,
    0x00000017, 0x00040015, 0x0000001e, 0x00000020, 0x00000000, 0x0004002b, 0x0000001e, 0x0000001f,
    0x00000000, 0x0004002b, 0x0000001e, 0x00000027, 0x00000001, 0x0004002b, 0x00000006, 0x00000030,
    0x00000020, 0x0004002b, 0x00000006, 0x00000034, 0x00000010, 0x0004002b, 0x00000006, 0x00000036,
    0x00000002, 0x0005002b, 0x00000010, 0x0000004a, 0x00000000, 0x00000000, 0x00040015, 0x00000067,
    0x00000040, 0x00000000, 0x0005002b, 0x00000067, 0x00000074, 0x00000001, 0x00000000, 0x00030016,
    0x00000088, 0x00000020, 0x00040017, 0x00000089, 0x00000088, 0x00000004, 0x00040020, 0x0000008a,
    0x00000001, 0x00000089, 0x0004003b, 0x0000008a, 0x0000008b, 0x00000001, 0x00040017, 0x0000008c,
    0x00000088, 0x00000002, 0x00040017, 0x00000090, 0x00000006, 0x00000004, 0x00040020, 0x00000091,
    0x00000001, 0x00000090, 0x0004003b, 0x00000091, 0x00000092, 0x00000001, 0x00040020, 0x000000a0,
    0x00000001, 0x00000007, 0x0004003b, 0x000000a0, 0x000000a1, 0x00000001, 0x00040017, 0x000000bc,
    0x0000001e, 0x00000004, 0x00040020, 0x000000bd, 0x00000007, 0x000000bc, 0x0003001d, 0x000000bf,
    0x000000bc, 0x0003001e, 0x000000c0, 0x000000bf, 0x00040020, 0x000000c1, 0x00000002, 0x000000c0,
    0x0004003b, 0x000000c1, 0x000000c2, 0x00000002, 0x0004002b, 0x00000006, 0x000000c3, 0x00000000,
    0x00040017, 0x000000c4, 0x0000001e, 0x00000002, 0x00040020, 0x000000c5, 0x00000001, 0x000000c4,
    0x0004003b, 0x000000c5, 0x000000c6, 0x00000001, 0x00040020, 0x000000c7, 0x00000001, 0x0000001e,
    0x0004002b, 0x0000001e, 0x000000ca, 0xdfffffff, 0x00040020, 0x000000cd, 0x00000002, 0x000000bc,
    0x00040020, 0x000000d0, 0x00000007, 0x0000001e, 0x0004002b, 0x0000001e, 0x000000d2, 0x00000002,
    0x0004002b, 0x00000006, 0x000000da, 0x00000001, 0x0004002b, 0x00000006, 0x000000eb, 0x00000006,
    0x0004002b, 0x00000006, 0x000000ed, 0x00ffffff, 0x0004002b, 0x0000001e, 0x000000f0, 0x00000003,
    0x0004002b, 0x00000006, 0x000000f4, 0x00000004, 0x00040020, 0x000000f6, 0x00000007, 0x00000090,
    0x0003001d, 0x000000f8, 0x00000090, 0x0003001e, 0x000000f9, 0x000000f8, 0x00040020, 0x000000fa,
    0x00000002, 0x000000f9, 0x0004003b, 0x000000fa, 0x000000fb, 0x00000002, 0x00040020, 0x000000fd,
    0x00000002, 0x00000090, 0x0004002b, 0x00000006, 0x0000010c, 0x00000003, 0x0004002b, 0x00000006,
    0x00000141, 0x01000000, 0x0005002b, 0x00000010, 0x00000147, 0x00000001, 0x00000000, 0x0005002b,
    0x00000010, 0x0000017f, 0x00000010, 0x00000000, 0x0003001d, 0x0000019f, 0x0000001e, 0x0003001e,
    0x000001a0, 0x0000019f, 0x00040020, 0x000001a1, 0x00000002, 0x000001a0, 0x0004003b, 0x000001a1,
    0x000001a2, 0x00000002, 0x00040020, 0x000001b2, 0x00000002, 0x0000001e, 0x0004002b, 0x00000006,
    0x000001b6, 0x00000018, 0x0004002b, 0x0000001e, 0x000001b8, 0x00000080, 0x00040017, 0x000001c0,
    0x0000001e, 0x00000003, 0x00040020, 0x000001c1, 0x00000007, 0x000001c0, 0x0004002b, 0x0000001e,
    0x000001c5, 0x000000ff, 0x0004002b, 0x00000006, 0x000001c8, 0x00000008, 0x0004002b, 0x0000001e,
    0x000001d8, 0x0000007f, 0x00040020, 0x000001dd, 0x00000003, 0x00000088, 0x0004003b, 0x000001dd,
    0x000001de, 0x00000003, 0x0004002b, 0x00000088, 0x000001e1, 0x4b800000, 0x00040020, 0x000001e3,
    0x00000003, 0x00000089, 0x0004003b, 0x000001e3, 0x000001e4, 0x00000003, 0x00040017, 0x000001e6,
    0x00000088, 0x00000003, 0x0004002b, 0x00000088, 0x000001e8, 0x437f0000, 0x00040020, 0x000001ef,
    0x00000001, 0x000000bc, 0x0004003b, 0x000001ef, 0x000001f0, 0x00000001, 0x00050036, 0x00000002,
    0x00000004, 0x00000000, 0x00000003, 0x000200f8, 0x00000005, 0x0004003b, 0x00000008, 0x00000087,
    0x00000007, 0x0004003b, 0x00000008, 0x00000093, 0x00000007, 0x0004003b, 0x00000008, 0x00000096,
    0x00000007, 0x0004003b, 0x00000008, 0x00000099, 0x00000007, 0x0004003b, 0x00000008, 0x000000a2,
    0x00000007, 0x0004003b, 0x00000008, 0x000000a5, 0x00000007, 0x0004003b, 0x00000008, 0x000000a7,
    0x00000007, 0x0004003b, 0x00000008, 0x000000af, 0x00000007, 0x0004003b, 0x00000008, 0x000000b1,
    0x00000007, 0x0004003b, 0x00000008, 0x000000b4, 0x00000007, 0x0004003b, 0x000000bd, 0x000000be,
    0x00000007, 0x0004003b, 0x000000d0, 0x000000d1, 0x00000007, 0x0004003b, 0x00000017, 0x000000e8,
    0x00000007, 0x0004003b, 0x00000017, 0x000000ef, 0x00000007, 0x0004003b, 0x000000f6, 0x000000f7,
    0x00000007, 0x0004003b, 0x000000f6, 0x00000100, 0x00000007, 0x0004003b, 0x000000f6, 0x00000105,
    0x00000007, 0x0004003b, 0x000000f6, 0x0000010a, 0x00000007, 0x0004003b, 0x00000011, 0x00000110,
    0x00000007, 0x0004003b, 0x00000017, 0x00000111, 0x00000007, 0x0004003b, 0x00000017, 0x00000114,
    0x00000007, 0x0004003b, 0x00000011, 0x00000118, 0x00000007, 0x0004003b, 0x00000017, 0x00000119,
    0x00000007, 0x0004003b, 0x00000017, 0x0000011c, 0x00000007, 0x0004003b, 0x00000011, 0x00000120,
    0x00000007, 0x0004003b, 0x00000017, 0x00000121, 0x00000007, 0x0004003b, 0x00000017, 0x00000124,
    0x00000007, 0x0004003b, 0x00000011, 0x00000128, 0x00000007, 0x0004003b, 0x00000017, 0x00000129,
    0x00000007, 0x0004003b, 0x00000017, 0x0000012c, 0x00000007, 0x0004003b, 0x00000011, 0x00000130,
    0x00000007, 0x0004003b, 0x00000017, 0x00000131, 0x00000007, 0x0004003b, 0x00000017, 0x00000134,
    0x00000007, 0x0004003b, 0x00000011, 0x00000138, 0x00000007, 0x0004003b, 0x00000017, 0x00000139,
    0x00000007, 0x0004003b, 0x00000017, 0x0000013c, 0x00000007, 0x0004003b, 0x00000011, 0x00000140,
    0x00000007, 0x0004003b, 0x00000011, 0x0000014b, 0x00000007, 0x0004003b, 0x00000011, 0x00000151,
    0x00000007, 0x0004003b, 0x00000011, 0x00000157, 0x00000007, 0x0004003b, 0x00000011, 0x00000162,
    0x00000007, 0x0004003b, 0x00000011, 0x0000016d, 0x00000007, 0x0004003b, 0x00000011, 0x00000173,
    0x00000007, 0x0004003b, 0x00000011, 0x00000179, 0x00000007, 0x0004003b, 0x00000011, 0x0000017a,
    0x00000007, 0x0004003b, 0x00000011, 0x0000017c, 0x00000007, 0x0004003b, 0x00000011, 0x00000180,
    0x00000007, 0x0004003b, 0x00000011, 0x00000181, 0x00000007, 0x0004003b, 0x00000011, 0x00000183,
    0x00000007, 0x0004003b, 0x00000011, 0x00000184, 0x00000007, 0x0004003b, 0x00000011, 0x00000186,
    0x00000007, 0x0004003b, 0x00000011, 0x00000189, 0x00000007, 0x0004003b, 0x00000011, 0x0000018a,
    0x00000007, 0x0004003b, 0x00000011, 0x0000018c, 0x00000007, 0x0004003b, 0x00000011, 0x0000018e,
    0x00000007, 0x0004003b, 0x00000011, 0x00000195, 0x00000007, 0x0004003b, 0x00000011, 0x00000197,
    0x00000007, 0x0004003b, 0x000000d0, 0x0000019e, 0x00000007, 0x0004003b, 0x000000d0, 0x000001bd,
    0x00000007, 0x0004003b, 0x000001c1, 0x000001c2, 0x00000007, 0x0004003d, 0x00000089, 0x0000008d,
    0x0000008b, 0x0007004f, 0x0000008c, 0x0000008e, 0x0000008d, 0x0000008d, 0x00000000, 0x00000001,
    0x0004006e, 0x00000007, 0x0000008f, 0x0000008e, 0x0003003e, 0x00000087, 0x0000008f, 0x0004003d,
    0x00000090, 0x00000094, 0x00000092, 0x0007004f, 0x00000007, 0x00000095, 0x00000094, 0x00000094,
    0x00000000, 0x00000001, 0x0003003e, 0x00000093, 0x00000095, 0x0004003d, 0x00000090, 0x00000097,
    0x00000092, 0x0007004f, 0x00000007, 0x00000098, 0x00000097, 0x00000097, 0x00000002, 0x00000003,
    0x0003003e, 0x00000096, 0x00000098, 0x0004003d, 0x00000007, 0x0000009a, 0x00000087, 0x0003003e,
    0x00000099, 0x0000009a, 0x00070039, 0x00000009, 0x0000009b, 0x0000000e, 0x00000093, 0x00000096,
    0x00000099, 0x000400a8, 0x00000009, 0x0000009c, 0x0000009b, 0x000400a8, 0x00000009, 0x0000009d,
    0x0000009c, 0x000300f7, 0x0000009f, 0x00000000, 0x000400fa, 0x0000009d, 0x0000009e, 0x0000009f,
    0x000200f8, 0x0000009e, 0x0004003d, 0x00000090, 0x000000a3, 0x00000092, 0x0007004f, 0x00000007,
    0x000000a4, 0x000000a3, 0x000000a3, 0x00000002, 0x00000003, 0x0003003e, 0x000000a2, 0x000000a4,
    0x0004003d, 0x00000007, 0x000000a6, 0x000000a1, 0x0003003e, 0x000000a5, 0x000000a6, 0x0004003d,
    0x00000007, 0x000000a8, 0x00000087, 0x0003003e, 0x000000a7, 0x000000a8, 0x00070039, 0x00000009,
    0x000000a9, 0x0000000e, 0x000000a2, 0x000000a5, 0x000000a7, 0x000400a8, 0x00000009, 0x000000aa,
    0x000000a9, 0x000200f9, 0x0000009f, 0x000200f8, 0x0000009f, 0x000700f5, 0x00000009, 0x000000ab,
    0x0000009c, 0x00000005, 0x000000aa, 0x0000009e, 0x000400a8, 0x00000009, 0x000000ac, 0x000000ab,
    0x000300f7, 0x000000ae, 0x00000000, 0x000400fa, 0x000000ac, 0x000000ad, 0x000000ae, 0x000200f8,
    0x000000ad, 0x0004003d, 0x00000007, 0x000000b0, 0x000000a1, 0x0003003e, 0x000000af, 0x000000b0,
    0x0004003d, 0x00000090, 0x000000b2, 0x00000092, 0x0007004f, 0x00000007, 0x000000b3, 0x000000b2,
    0x000000b2, 0x00000000, 0x00000001, 0x0003003e, 0x000000b1, 0x000000b3, 0x0004003d, 0x00000007,
    0x000000b5, 0x00000087, 0x0003003e, 0x000000b4, 0x000000b5, 0x00070039, 0x00000009, 0x000000b6,
    0x0000000e, 0x000000af, 0x000000b1, 0x000000b4, 0x000400a8, 0x00000009, 0x000000b7, 0x000000b6,
    0x000200f9, 0x000000ae, 0x000200f8, 0x000000ae, 0x000700f5, 0x00000009, 0x000000b8, 0x000000ab,
    0x0000009f, 0x000000b7, 0x000000ad, 0x000300f7, 0x000000ba, 0x00000000, 0x000400fa, 0x000000b8,
    0x000000b9, 0x000000ba, 0x000200f8, 0x000000b9, 0x000100fc, 0x000200f8, 0x000000ba, 0x00050041,
    0x000000c7, 0x000000c8, 0x000000c6, 0x00000027, 0x0004003d, 0x0000001e, 0x000000c9, 0x000000c8,
    0x000500c7, 0x0000001e, 0x000000cb, 0x000000c9, 0x000000ca, 0x000500c2, 0x0000001e, 0x000000cc,
    0x000000cb, 0x00000036, 0x00060041, 0x000000cd, 0x000000ce, 0x000000c2, 0x000000c3, 0x000000cc,
    0x0004003d, 0x000000bc, 0x000000cf, 0x000000ce, 0x0003003e, 0x000000be, 0x000000cf, 0x00050041,
    0x000000d0, 0x000000d3, 0x000000be, 0x000000d2, 0x0004003d, 0x0000001e, 0x000000d4, 0x000000d3,
    0x00050041, 0x000000d0, 0x000000d5, 0x000000be, 0x0000001f, 0x0004003d, 0x0000001e, 0x000000d6,
    0x000000d5, 0x00050041, 0x00000017, 0x000000d7, 0x00000087, 0x0000001f, 0x0004003d, 0x00000006,
    0x000000d8, 0x000000d7, 0x00050084, 0x00000006, 0x000000d9, 0x00000036, 0x000000d8, 0x00050080,
    0x00000006, 0x000000db, 0x000000d9, 0x000000da, 0x0004007c, 0x0000001e, 0x000000dc, 0x000000db,
    0x00050084, 0x0000001e, 0x000000dd, 0x000000d6, 0x000000dc, 0x00050080, 0x0000001e, 0x000000de,
    0x000000d4, 0x000000dd, 0x00050041, 0x000000d0, 0x000000df, 0x000000be, 0x00000027, 0x0004003d,
    0x0000001e, 0x000000e0, 0x000000df, 0x00050041, 0x00000017, 0x000000e1, 0x00000087, 0x00000027,
    0x0004003d, 0x00000006, 0x000000e2, 0x000000e1, 0x00050084, 0x00000006, 0x000000e3, 0x00000036,
    0x000000e2, 0x00050080, 0x00000006, 0x000000e4, 0x000000e3, 0x000000da, 0x0004007c, 0x0000001e,
    0x000000e5, 0x000000e4, 0x00050084, 0x0000001e, 0x000000e6, 0x000000e0, 0x000000e5, 0x00050080,
    0x0000001e, 0x000000e7, 0x000000de, 0x000000e6, 0x0003003e, 0x000000d1, 0x000000e7, 0x0004003d,
    0x0000001e, 0x000000e9, 0x000000d1, 0x0004007c, 0x00000006, 0x000000ea, 0x000000e9, 0x000500c3,
    0x00000006, 0x000000ec, 0x000000ea, 0x000000eb, 0x0008000c, 0x00000006, 0x000000ee, 0x00000001,
    0x0000002d, 0x000000ec, 0x000000c3, 0x000000ed, 0x0003003e, 0x000000e8, 0x000000ee, 0x00050041,
    0x000000d0, 0x000000f1, 0x000000be, 0x000000f0, 0x0004003d, 0x0000001e, 0x000000f2, 0x000000f1,
    0x0004007c, 0x00000006, 0x000000f3, 0x000000f2, 0x00050084, 0x00000006, 0x000000f5, 0x000000f3,
    0x000000f4, 0x0003003e, 0x000000ef, 0x000000f5, 0x0004003d, 0x00000006, 0x000000fc, 0x000000ef,
    0x00060041, 0x000000fd, 0x000000fe, 0x000000fb, 0x000000c3, 0x000000fc, 0x0004003d, 0x00000090,
    0x000000ff, 0x000000fe, 0x0003003e, 0x000000f7, 0x000000ff, 0x0004003d, 0x00000006, 0x00000101,
    0x000000ef, 0x00050080, 0x00000006, 0x00000102, 0x00000101, 0x000000da, 0x00060041, 0x000000fd,
    0x00000103, 0x000000fb, 0x000000c3, 0x00000102, 0x0004003d, 0x00000090, 0x00000104, 0x00000103,
    0x0003003e, 0x00000100, 0x00000104, 0x0004003d, 0x00000006, 0x00000106, 0x000000ef, 0x00050080,
    0x00000006, 0x00000107, 0x00000106, 0x00000036, 0x00060041, 0x000000fd, 0x00000108, 0x000000fb,
    0x000000c3, 0x00000107, 0x0004003d, 0x00000090, 0x00000109, 0x00000108, 0x0003003e, 0x00000105,
    0x00000109, 0x0004003d, 0x00000006, 0x0000010b, 0x000000ef, 0x00050080, 0x00000006, 0x0000010d,
    0x0000010b, 0x0000010c, 0x00060041, 0x000000fd, 0x0000010e, 0x000000fb, 0x000000c3, 0x0000010d,
    0x0004003d, 0x00000090, 0x0000010f, 0x0000010e, 0x0003003e, 0x0000010a, 0x0000010f, 0x00050041,
    0x00000017, 0x00000112, 0x000000f7, 0x0000001f, 0x0004003d, 0x00000006, 0x00000113, 0x00000112,
    0x0003003e, 0x00000111, 0x00000113, 0x00050041, 0x00000017, 0x00000115, 0x000000f7, 0x00000027,
    0x0004003d, 0x00000006, 0x00000116, 0x00000115, 0x0003003e, 0x00000114, 0x00000116, 0x00060039,
    0x00000010, 0x00000117, 0x0000001b, 0x00000111, 0x00000114, 0x0003003e, 0x00000110, 0x00000117,
    0x00050041, 0x00000017, 0x0000011a, 0x000000f7, 0x000000d2, 0x0004003d, 0x00000006, 0x0000011b,
    0x0000011a, 0x0003003e, 0x00000119, 0x0000011b, 0x00050041, 0x00000017, 0x0000011d, 0x000000f7,
    0x000000f0, 0x0004003d, 0x00000006, 0x0000011e, 0x0000011d, 0x0003003e, 0x0000011c, 0x0000011e,
    0x00060039, 0x00000010, 0x0000011f, 0x0000001b, 0x00000119, 0x0000011c, 0x0003003e, 0x00000118,
    0x0000011f, 0x00050041, 0x00000017, 0x00000122, 0x00000100, 0x0000001f, 0x0004003d, 0x00000006,
    0x00000123, 0x00000122, 0x0003003e, 0x00000121, 0x00000123, 0x00050041, 0x00000017, 0x00000125,
    0x00000100, 0x00000027, 0x0004003d, 0x00000006, 0x00000126, 0x00000125, 0x0003003e, 0x00000124,
    0x00000126, 0x00060039, 0x00000010, 0x00000127, 0x0000001b, 0x00000121, 0x00000124, 0x0003003e,
    0x00000120, 0x00000127, 0x00050041, 0x00000017, 0x0000012a, 0x00000100, 0x000000d2, 0x0004003d,
    0x00000006, 0x0000012b, 0x0000012a, 0x0003003e, 0x00000129, 0x0000012b, 0x00050041, 0x00000017,
    0x0000012d, 0x00000100, 0x000000f0, 0x0004003d, 0x00000006, 0x0000012e, 0x0000012d, 0x0003003e,
    0x0000012c, 0x0000012e, 0x00060039, 0x00000010, 0x0000012f, 0x0000001b, 0x00000129, 0x0000012c,
    0x0003003e, 0x00000128, 0x0000012f, 0x00050041, 0x00000017, 0x00000132, 0x00000105, 0x0000001f,
    0x0004003d, 0x00000006, 0x00000133, 0x00000132, 0x0003003e, 0x00000131, 0x00000133, 0x00050041,
    0x00000017, 0x00000135, 0x00000105, 0x00000027, 0x0004003d, 0x00000006, 0x00000136, 0x00000135,
    0x0003003e, 0x00000134, 0x00000136, 0x00060039, 0x00000010, 0x00000137, 0x0000001b, 0x00000131,
    0x00000134, 0x0003003e, 0x00000130, 0x00000137, 0x00050041, 0x00000017, 0x0000013a, 0x00000105,
    0x000000d2, 0x0004003d, 0x00000006, 0x0000013b, 0x0000013a, 0x0003003e, 0x00000139, 0x0000013b,
    0x00050041, 0x00000017, 0x0000013d, 0x00000105, 0x000000f0, 0x0004003d, 0x00000006, 0x0000013e,
    0x0000013d, 0x0003003e, 0x0000013c, 0x0000013e, 0x00060039, 0x00000010, 0x0000013f, 0x0000001b,
    0x00000139, 0x0000013c, 0x0003003e, 0x00000138, 0x0000013f, 0x0004003d, 0x00000006, 0x00000142,
    0x000000e8, 0x00050082, 0x00000006, 0x00000143, 0x00000141, 0x00000142, 0x000500c3, 0x00000006,
    0x00000144, 0x00000143, 0x000000f4, 0x00040072, 0x00000010, 0x00000145, 0x00000144, 0x0003003e,
    0x00000140, 0x00000145, 0x0004003d, 0x00000010, 0x00000146, 0x00000140, 0x000500b1, 0x00000009,
    0x00000148, 0x00000146, 0x00000147, 0x000300f7, 0x0000014a, 0x00000000, 0x000400fa, 0x00000148,
    0x00000149, 0x0000014a, 0x000200f8, 0x00000149, 0x0003003e, 0x00000140, 0x00000147, 0x000200f9,
    0x0000014a, 0x000200f8, 0x0000014a, 0x00050041, 0x00000017, 0x0000014c, 0x00000087, 0x0000001f,
    0x0004003d, 0x00000006, 0x0000014d, 0x0000014c, 0x00050084, 0x00000006, 0x0000014e, 0x00000036,
    0x0000014d, 0x00050080, 0x00000006, 0x0000014f, 0x0000014e, 0x000000da, 0x00040072, 0x00000010,
    0x00000150, 0x0000014f, 0x0003003e, 0x0000014b, 0x00000150, 0x00050041, 0x00000017, 0x00000152,
    0x00000087, 0x00000027, 0x0004003d, 0x00000006, 0x00000153, 0x00000152, 0x00050084, 0x00000006,
    0x00000154, 0x00000036, 0x00000153, 0x00050080, 0x00000006, 0x00000155, 0x00000154, 0x000000da,
    0x00040072, 0x00000010, 0x00000156, 0x00000155, 0x0003003e, 0x00000151, 0x00000156, 0x0004003d,
    0x00000010, 0x00000158, 0x00000120, 0x0004003d, 0x00000010, 0x00000159, 0x00000110, 0x0004003d,
    0x00000010, 0x0000015a, 0x0000014b, 0x00050084, 0x00000010, 0x0000015b, 0x00000159, 0x0000015a,
    0x00050080, 0x00000010, 0x0000015c, 0x00000158, 0x0000015b, 0x0004003d, 0x00000010, 0x0000015d,
    0x00000118, 0x0004003d, 0x00000010, 0x0000015e, 0x00000151, 0x00050084, 0x00000010, 0x0000015f,
    0x0000015d, 0x0000015e, 0x00050080, 0x00000010, 0x00000160, 0x0000015c, 0x0000015f, 0x000500c3,
    0x00000010, 0x00000161, 0x00000160, 0x000000eb, 0x0003003e, 0x00000157, 0x00000161, 0x0004003d,
    0x00000010, 0x00000163, 0x00000138, 0x0004003d, 0x00000010, 0x00000164, 0x00000128, 0x0004003d,
    0x00000010, 0x00000165, 0x0000014b, 0x00050084, 0x00000010, 0x00000166, 0x00000164, 0x00000165,
    0x00050080, 0x00000010, 0x00000167, 0x00000163, 0x00000166, 0x0004003d, 0x00000010, 0x00000168,
    0x00000130, 0x0004003d, 0x00000010, 0x00000169, 0x00000151, 0x00050084, 0x00000010, 0x0000016a,
    0x00000168, 0x00000169, 0x00050080, 0x00000010, 0x0000016b, 0x00000167, 0x0000016a, 0x000500c3,
    0x00000010, 0x0000016c, 0x0000016b, 0x000000eb, 0x0003003e, 0x00000162, 0x0000016c, 0x00050041,
    0x00000017, 0x0000016e, 0x0000010a, 0x00000027, 0x0004003d, 0x00000006, 0x0000016f, 0x0000016e,
    0x0004007c, 0x0000001e, 0x00000170, 0x0000016f, 0x00040071, 0x00000067, 0x00000171, 0x00000170,
    0x0004007c, 0x00000010, 0x00000172, 0x00000171, 0x0003003e, 0x0000016d, 0x00000172, 0x00050041,
    0x00000017, 0x00000174, 0x0000010a, 0x000000d2, 0x0004003d, 0x00000006, 0x00000175, 0x00000174,
    0x0004007c, 0x0000001e, 0x00000176, 0x00000175, 0x00040071, 0x00000067, 0x00000177, 0x00000176,
    0x0004007c, 0x00000010, 0x00000178, 0x00000177, 0x0003003e, 0x00000173, 0x00000178, 0x0004003d,
    0x00000010, 0x0000017b, 0x00000157, 0x0003003e, 0x0000017a, 0x0000017b, 0x0004003d, 0x00000010,
    0x0000017d, 0x00000140, 0x0003003e, 0x0000017c, 0x0000017d, 0x00060039, 0x00000010, 0x0000017e,
    0x00000015, 0x0000017a, 0x0000017c, 0x0003003e, 0x00000180, 0x0000017e, 0x0003003e, 0x00000181,
    0x0000017f, 0x00060039, 0x00000010, 0x00000182, 0x00000015, 0x00000180, 0x00000181, 0x0003003e,
    0x00000179, 0x00000182, 0x0004003d, 0x00000010, 0x00000185, 0x00000162, 0x0003003e, 0x00000184,
    0x00000185, 0x0004003d, 0x00000010, 0x00000187, 0x00000140, 0x0003003e, 0x00000186, 0x00000187,
    0x00060039, 0x00000010, 0x00000188, 0x00000015, 0x00000184, 0x00000186, 0x0003003e, 0x00000189,
    0x00000188, 0x0003003e, 0x0000018a, 0x0000017f, 0x00060039, 0x00000010, 0x0000018b, 0x00000015,
    0x00000189, 0x0000018a, 0x0003003e, 0x00000183, 0x0000018b, 0x0004003d, 0x00000010, 0x0000018d,
    0x00000179, 0x0003003e, 0x0000018c, 0x0000018d, 0x0004003d, 0x00000010, 0x0000018f, 0x0000016d,
    0x0003003e, 0x0000018e, 0x0000018f, 0x00060039, 0x00000010, 0x00000190, 0x00000015, 0x0000018c,
    0x0000018e, 0x0004003d, 0x00000010, 0x00000191, 0x0000016d, 0x00050084, 0x00000010, 0x00000192,
    0x00000190, 0x00000191, 0x0004003d, 0x00000010, 0x00000193, 0x00000179, 0x00050082, 0x00000010,
    0x00000194, 0x00000193, 0x00000192, 0x0003003e, 0x00000179, 0x00000194, 0x0004003d, 0x00000010,
    0x00000196, 0x00000183, 0x0003003e, 0x00000195, 0x00000196, 0x0004003d, 0x00000010, 0x00000198,
    0x00000173, 0x0003003e, 0x00000197, 0x00000198, 0x00060039, 0x00000010, 0x00000199, 0x00000015,
    0x00000195, 0x00000197, 0x0004003d, 0x00000010, 0x0000019a, 0x00000173, 0x00050084, 0x00000010,
    0x0000019b, 0x00000199, 0x0000019a, 0x0004003d, 0x00000010, 0x0000019c, 0x00000183, 0x00050082,
    0x00000010, 0x0000019d, 0x0000019c, 0x0000019b, 0x0003003e, 0x00000183, 0x0000019d, 0x00050041,
    0x00000017, 0x000001a3, 0x0000010a, 0x0000001f, 0x0004003d, 0x00000006, 0x000001a4, 0x000001a3,
    0x0004007c, 0x0000001e, 0x000001a5, 0x000001a4, 0x0004003d, 0x00000010, 0x000001a6, 0x00000183,
    0x00040072, 0x00000006, 0x000001a7, 0x000001a6, 0x0004007c, 0x0000001e, 0x000001a8, 0x000001a7,
    0x0004003d, 0x00000010, 0x000001a9, 0x0000016d, 0x00040072, 0x00000006, 0x000001aa, 0x000001a9,
    0x0004007c, 0x0000001e, 0x000001ab, 0x000001aa, 0x00050084, 0x0000001e, 0x000001ac, 0x000001a8,
    0x000001ab, 0x00050080, 0x0000001e, 0x000001ad, 0x000001a5, 0x000001ac, 0x0004003d, 0x00000010,
    0x000001ae, 0x00000179, 0x00040072, 0x00000006, 0x000001af, 0x000001ae, 0x0004007c, 0x0000001e,
    0x000001b0, 0x000001af, 0x00050080, 0x0000001e, 0x000001b1, 0x000001ad, 0x000001b0, 0x00060041,
    0x000001b2, 0x000001b3, 0x000001a2, 0x000000c3, 0x000001b1, 0x0004003d, 0x0000001e, 0x000001b4,
    0x000001b3, 0x0003003e, 0x0000019e, 0x000001b4, 0x0004003d, 0x0000001e, 0x000001b5, 0x0000019e,
    0x000500c2, 0x0000001e, 0x000001b7, 0x000001b5, 0x000001b6, 0x000500b0, 0x00000009, 0x000001b9,
    0x000001b7, 0x000001b8, 0x000300f7, 0x000001bb, 0x00000000, 0x000400fa, 0x000001b9, 0x000001ba,
    0x000001bb, 0x000200f8, 0x000001ba, 0x000100fc, 0x000200f8, 0x000001bb, 0x00050041, 0x000000c7,
    0x000001be, 0x000000c6, 0x0000001f, 0x0004003d, 0x0000001e, 0x000001bf, 0x000001be, 0x0003003e,
    0x000001bd, 0x000001bf, 0x0004003d, 0x0000001e, 0x000001c3, 0x0000019e, 0x000500c2, 0x0000001e,
    0x000001c4, 0x000001c3, 0x00000034, 0x000500c7, 0x0000001e, 0x000001c6, 0x000001c4, 0x000001c5,
    0x0004003d, 0x0000001e, 0x000001c7, 0x0000019e, 0x000500c2, 0x0000001e, 0x000001c9, 0x000001c7,
    0x000001c8, 0x000500c7, 0x0000001e, 0x000001ca, 0x000001c9, 0x000001c5, 0x0004003d, 0x0000001e,
    0x000001cb, 0x0000019e, 0x000500c7, 0x0000001e, 0x000001cc, 0x000001cb, 0x000001c5, 0x00060050,
    0x000001c0, 0x000001cd, 0x000001c6, 0x000001ca, 0x000001cc, 0x0004003d, 0x0000001e, 0x000001ce,
    0x000001bd, 0x000500c2, 0x0000001e, 0x000001cf, 0x000001ce, 0x00000034, 0x000500c7, 0x0000001e,
    0x000001d0, 0x000001cf, 0x000001c5, 0x0004003d, 0x0000001e, 0x000001d1, 0x000001bd, 0x000500c2,
    0x0000001e, 0x000001d2, 0x000001d1, 0x000001c8, 0x000500c7, 0x0000001e, 0x000001d3, 0x000001d2,
    0x000001c5, 0x0004003d, 0x0000001e, 0x000001d4, 0x000001bd, 0x000500c7, 0x0000001e, 0x000001d5,
    0x000001d4, 0x000001c5, 0x00060050, 0x000001c0, 0x000001d6, 0x000001d0, 0x000001d3, 0x000001d5,
    0x00050084, 0x000001c0, 0x000001d7, 0x000001cd, 0x000001d6, 0x00060050, 0x000001c0, 0x000001d9,
    0x000001d8, 0x000001d8, 0x000001d8, 0x00050080, 0x000001c0, 0x000001da, 0x000001d7, 0x000001d9,
    0x00060050, 0x000001c0, 0x000001db, 0x000001c5, 0x000001c5, 0x000001c5, 0x00050086, 0x000001c0,
    0x000001dc, 0x000001da, 0x000001db, 0x0003003e, 0x000001c2, 0x000001dc, 0x0004003d, 0x00000006,
    0x000001df, 0x000000e8, 0x0004006f, 0x00000088, 0x000001e0, 0x000001df, 0x00050088, 0x00000088,
    0x000001e2, 0x000001e0, 0x000001e1, 0x0003003e, 0x000001de, 0x000001e2, 0x0004003d, 0x000001c0,
    0x000001e5, 0x000001c2, 0x00040070, 0x000001e6, 0x000001e7, 0x000001e5, 0x00050051, 0x00000088,
    0x000001e9, 0x000001e7, 0x00000000, 0x00050051, 0x00000088, 0x000001ea, 0x000001e7, 0x00000001,
    0x00050051, 0x00000088, 0x000001eb, 0x000001e7, 0x00000002, 0x00070050, 0x00000089, 0x000001ec,
    0x000001e9, 0x000001ea, 0x000001eb, 0x000001e8, 0x00070050, 0x00000089, 0x000001ed, 0x000001e8,
    0x000001e8, 0x000001e8, 0x000001e8, 0x00050088, 0x00000089, 0x000001ee, 0x000001ec, 0x000001ed,
    0x0003003e, 0x000001e4, 0x000001ee, 0x000100fd, 0x00010038, 0x00050036, 0x00000009, 0x0000000e,
    0x00000000, 0x0000000a, 0x00030037, 0x00000008, 0x0000000b, 0x00030037, 0x00000008, 0x0000000c,
    0x00030037, 0x00000008, 0x0000000d, 0x000200f8, 0x0000000f, 0x0004003b, 0x00000011, 0x0000001d,
    0x00000007, 0x0004003b, 0x00000011, 0x00000026, 0x00000007, 0x0004003b, 0x00000011, 0x0000002e,
    0x00000007, 0x00050041, 0x00000017, 0x00000020, 0x0000000c, 0x0000001f, 0x0004003d, 0x00000006,
    0x00000021, 0x00000020, 0x00050041, 0x00000017, 0x00000022, 0x0000000b, 0x0000001f, 0x0004003d,
    0x00000006, 0x00000023, 0x00000022, 0x00050082, 0x00000006, 0x00000024, 0x00000021, 0x00000023,
    0x00040072, 0x00000010, 0x00000025, 0x00000024, 0x0003003e, 0x0000001d, 0x00000025, 0x00050041,
    0x00000017, 0x00000028, 0x0000000c, 0x00000027, 0x0004003d, 0x00000006, 0x00000029, 0x00000028,
    0x00050041, 0x00000017, 0x0000002a, 0x0000000b, 0x00000027, 0x0004003d, 0x00000006, 0x0000002b,
    0x0000002a, 0x00050082, 0x00000006, 0x0000002c, 0x00000029, 0x0000002b, 0x00040072, 0x00000010,
    0x0000002d, 0x0000002c, 0x0003003e, 0x00000026, 0x0000002d, 0x0004003d, 0x00000010, 0x0000002f,
    0x0000001d, 0x00050041, 0x00000017, 0x00000031, 0x0000000d, 0x00000027, 0x0004003d, 0x00000006,
    0x00000032, 0x00000031, 0x00050084, 0x00000006, 0x00000033, 0x00000030, 0x00000032, 0x00050080,
    0x00000006, 0x00000035, 0x00000033, 0x00000034, 0x00050041, 0x00000017, 0x00000037, 0x0000000b,
    0x00000027, 0x0004003d, 0x00000006, 0x00000038, 0x00000037, 0x00050084, 0x00000006, 0x00000039,
    0x00000036, 0x00000038, 0x00050082, 0x00000006, 0x0000003a, 0x00000035, 0x00000039, 0x00040072,
    0x00000010, 0x0000003b, 0x0000003a, 0x00050084, 0x00000010, 0x0000003c, 0x0000002f, 0x0000003b,
    0x0004003d, 0x00000010, 0x0000003d, 0x00000026, 0x00050041, 0x00000017, 0x0000003e, 0x0000000d,
    0x0000001f, 0x0004003d, 0x00000006, 0x0000003f, 0x0000003e, 0x00050084, 0x00000006, 0x00000040,
    0x00000030, 0x0000003f, 0x00050080, 0x00000006, 0x00000041, 0x00000040, 0x00000034, 0x00050041,
    0x00000017, 0x00000042, 0x0000000b, 0x0000001f, 0x0004003d, 0x00000006, 0x00000043, 0x00000042,
    0x00050084, 0x00000006, 0x00000044, 0x00000036, 0x00000043, 0x00050082, 0x00000006, 0x00000045,
    0x00000041, 0x00000044, 0x00040072, 0x00000010, 0x00000046, 0x00000045, 0x00050084, 0x00000010,
    0x00000047, 0x0000003d, 0x00000046, 0x00050082, 0x00000010, 0x00000048, 0x0000003c, 0x00000047,
    0x0003003e, 0x0000002e, 0x00000048, 0x0004003d, 0x00000010, 0x00000049, 0x0000002e, 0x000500ad,
    0x00000009, 0x0000004b, 0x00000049, 0x0000004a, 0x000400a8, 0x00000009, 0x0000004c, 0x0000004b,
    0x000300f7, 0x0000004e, 0x00000000, 0x000400fa, 0x0000004c, 0x0000004d, 0x0000004e, 0x000200f8,
    0x0000004d, 0x0004003d, 0x00000010, 0x0000004f, 0x0000002e, 0x000500aa, 0x00000009, 0x00000050,
    0x0000004f, 0x0000004a, 0x000300f7, 0x00000052, 0x00000000, 0x000400fa, 0x00000050, 0x00000051,
    0x00000052, 0x000200f8, 0x00000051, 0x0004003d, 0x00000010, 0x00000053, 0x00000026, 0x000500ad,
    0x00000009, 0x00000054, 0x00000053, 0x0000004a, 0x000400a8, 0x00000009, 0x00000055, 0x00000054,
    0x000300f7, 0x00000057, 0x00000000, 0x000400fa, 0x00000055, 0x00000056, 0x00000057, 0x000200f8,
    0x00000056, 0x0004003d, 0x00000010, 0x00000058, 0x00000026, 0x000500aa, 0x00000009, 0x00000059,
    0x00000058, 0x0000004a, 0x0004003d, 0x00000010, 0x0000005a, 0x0000001d, 0x000500b1, 0x00000009,
    0x0000005b, 0x0000005a, 0x0000004a, 0x000500a7, 0x00000009, 0x0000005c, 0x00000059, 0x0000005b,
    0x000200f9, 0x00000057, 0x000200f8, 0x00000057, 0x000700f5, 0x00000009, 0x0000005d, 0x00000054,
    0x00000051, 0x0000005c, 0x00000056, 0x000200f9, 0x00000052, 0x000200f8, 0x00000052, 0x000700f5,
    0x00000009, 0x0000005e, 0x00000050, 0x0000004d, 0x0000005d, 0x00000057, 0x000200f9, 0x0000004e,
    0x000200f8, 0x0000004e, 0x000700f5, 0x00000009, 0x0000005f, 0x0000004b, 0x0000000f, 0x0000005e,
    0x00000052, 0x000200fe, 0x0000005f, 0x00010038, 0x00050036, 0x00000010, 0x00000015, 0x00000000,
    0x00000012, 0x00030037, 0x00000011, 0x00000013, 0x00030037, 0x00000011, 0x00000014, 0x000200f8,
    0x00000016, 0x0004003d, 0x00000010, 0x00000062, 0x00000013, 0x000500af, 0x00000009, 0x00000063,
    0x00000062, 0x0000004a, 0x000300f7, 0x00000065, 0x00000000, 0x000400fa, 0x00000063, 0x00000064,
    0x00000065, 0x000200f8, 0x00000064, 0x0004003d, 0x00000010, 0x00000066, 0x00000013, 0x0004007c,
    0x00000067, 0x00000068, 0x00000066, 0x0004003d, 0x00000010, 0x00000069, 0x00000014, 0x0004007c,
    0x00000067, 0x0000006a, 0x00000069, 0x00050086, 0x00000067, 0x0000006b, 0x00000068, 0x0000006a,
    0x0004007c, 0x00000010, 0x0000006c, 0x0000006b, 0x000200fe, 0x0000006c, 0x000200f8, 0x00000065,
    0x0004003d, 0x00000010, 0x0000006e, 0x00000013, 0x0004007e, 0x00000010, 0x0000006f, 0x0000006e,
    0x0004007c, 0x00000067, 0x00000070, 0x0000006f, 0x0004003d, 0x00000010, 0x00000071, 0x00000014,
    0x0004007c, 0x00000067, 0x00000072, 0x00000071, 0x00050080, 0x00000067, 0x00000073, 0x00000070,
    0x00000072, 0x00050082, 0x00000067, 0x00000075, 0x00000073, 0x00000074, 0x0004003d, 0x00000010,
    0x00000076, 0x00000014, 0x0004007c, 0x00000067, 0x00000077, 0x00000076, 0x00050086, 0x00000067,
    0x00000078, 0x00000075, 0x00000077, 0x0004007c, 0x00000010, 0x00000079, 0x00000078, 0x0004007e,
    0x00000010, 0x0000007a, 0x00000079, 0x000200fe, 0x0000007a, 0x00010038, 0x00050036, 0x00000010,
    0x0000001b, 0x00000000, 0x00000018, 0x00030037, 0x00000017, 0x00000019, 0x00030037, 0x00000017,
    0x0000001a, 0x000200f8, 0x0000001c, 0x0004003d, 0x00000006, 0x0000007d, 0x0000001a, 0x00040072,
    0x00000010, 0x0000007e, 0x0000007d, 0x000500c4, 0x00000010, 0x0000007f, 0x0000007e, 0x00000030,
    0x0004003d, 0x00000006, 0x00000080, 0x00000019, 0x0004007c, 0x0000001e, 0x00000081, 0x00000080,
    0x00040071, 0x00000067, 0x00000082, 0x00000081, 0x0004007c, 0x00000010, 0x00000083, 0x00000082,
    0x000500c5, 0x00000010, 0x00000084, 0x0000007f, 0x00000083, 0x000200fe, 0x00000084, 0x00010038,
};
TB_API const uint32_t tb_spv_fragl[5964] = {
    0x07230203, 0x00010000, 0x0008000b, 0x0000041f, 0x00000000, 0x00020011, 0x00000001, 0x00020011,
    0x0000000b, 0x0006000b, 0x00000001, 0x4c534c47, 0x6474732e, 0x3035342e, 0x00000000, 0x0003000e,
    0x00000000, 0x00000001, 0x000c000f, 0x00000004, 0x00000004, 0x6e69616d, 0x00000000, 0x000000b6,
    0x000000be, 0x000000c6, 0x000000f5, 0x00000401, 0x00000410, 0x0000041e, 0x00030010, 0x00000004,
    0x00000007, 0x00030010, 0x00000004, 0x0000000c, 0x00030003, 0x00000002, 0x000001c2, 0x00070004,
    0x415f4c47, 0x675f4252, 0x735f7570, 0x65646168, 0x6e695f72, 0x00343674, 0x00040005, 0x00000004,
    0x6e69616d, 0x00000000, 0x00070005, 0x0000000e, 0x65676465, 0x32697628, 0x3269763b, 0x3269763b,
    0x0000003b, 0x00030005, 0x0000000b, 0x00000061, 0x00030005, 0x0000000c, 0x00000062, 0x00030005,
    0x0000000d, 0x00000070, 0x00070005, 0x00000015, 0x6764656c, 0x69762865, 0x69763b32, 0x69763b32,
    0x00003b32, 0x00030005, 0x00000012, 0x00000061, 0x00030005, 0x00000013, 0x00000062, 0x00030005,
    0x00000014, 0x00000070, 0x00060005, 0x0000001b, 0x76696466, 0x34366928, 0x36693b31, 0x003b3134,
    0x00030005, 0x00000019, 0x00000061, 0x00030005, 0x0000001a, 0x00000062, 0x00050005, 0x00000021,
    0x28343669, 0x693b3169, 0x00003b31, 0x00030005, 0x0000001f, 0x00006f6c, 0x00030005, 0x00000020,
    0x00006968, 0x00030005, 0x00000023, 0x00007865, 0x00030005, 0x0000002c, 0x00007965, 0x00030005,
    0x00000034, 0x00000065, 0x00030005, 0x000000b2, 0x00000070, 0x00060005, 0x000000b6, 0x465f6c67,
    0x43676172, 0x64726f6f, 0x00000000, 0x00030005, 0x000000bb, 0x00000041, 0x00030005, 0x000000be,
    0x00007176, 0x00030005, 0x000000c1, 0x00000042, 0x00030005, 0x000000c4, 0x00000043, 0x00030005,
    0x000000c6, 0x00006f76, 0x00040005, 0x000000c8, 0x61726170, 0x0000006d, 0x00040005, 0x000000ca,
    0x61726170, 0x0000006d, 0x00040005, 0x000000cc, 0x61726170, 0x0000006d, 0x00040005, 0x000000d3,
    0x61726170, 0x0000006d, 0x00040005, 0x000000d5, 0x61726170, 0x0000006d, 0x00040005, 0x000000d7,
    0x61726170, 0x0000006d, 0x00040005, 0x000000df, 0x61726170, 0x0000006d, 0x00040005, 0x000000e1,
    0x61726170, 0x0000006d, 0x00040005, 0x000000e3, 0x61726170, 0x0000006d, 0x00030005, 0x000000ed,
    0x00000050, 0x00030005, 0x000000ef, 0x00006c50, 0x00040006, 0x000000ef, 0x00000000, 0x00006c70,
    0x00040005, 0x000000f1, 0x6e616c70, 0x00007365, 0x00030005, 0x000000f5, 0x006d6376, 0x00030005,
    0x00000100, 0x00006b6b, 0x00030005, 0x00000117, 0x00000064, 0x00030005, 0x0000011e, 0x00000052,
    0x00040005, 0x00000125, 0x67616c66, 0x00000073, 0x00030005, 0x00000127, 0x0074694c, 0x00040006,
    0x00000127, 0x00000000, 0x00000072, 0x00030005, 0x00000129, 0x0074696c, 0x00040005, 0x00000130,
    0x65736162, 0x00000000, 0x00030005, 0x00000133, 0x00006974, 0x00030005, 0x0000013d, 0x00000072,
    0x00030005, 0x00000142, 0x00003074, 0x00030005, 0x00000144, 0x00786554, 0x00040006, 0x00000144,
    0x00000000, 0x00000074, 0x00030005, 0x00000146, 0x00786574, 0x00030005, 0x0000014b, 0x00003174,
    0x00030005, 0x00000150, 0x00003274, 0x00030005, 0x00000155, 0x00003374, 0x00030005, 0x0000015a,
    0x00007561, 0x00040005, 0x0000015b, 0x61726170, 0x0000006d, 0x00040005, 0x0000015e, 0x61726170,
    0x0000006d, 0x00030005, 0x00000162, 0x00007562, 0x00040005, 0x00000163, 0x61726170, 0x0000006d,
    0x00040005, 0x00000166, 0x61726170, 0x0000006d, 0x00030005, 0x0000016a, 0x00007563, 0x00040005,
    0x0000016b, 0x61726170, 0x0000006d, 0x00040005, 0x0000016e, 0x61726170, 0x0000006d, 0x00030005,
    0x00000172, 0x00007661, 0x00040005, 0x00000173, 0x61726170, 0x0000006d, 0x00040005, 0x00000176,
    0x61726170, 0x0000006d, 0x00030005, 0x0000017a, 0x00007662, 0x00040005, 0x0000017b, 0x61726170,
    0x0000006d, 0x00040005, 0x0000017e, 0x61726170, 0x0000006d, 0x00030005, 0x00000182, 0x00007663,
    0x00040005, 0x00000183, 0x61726170, 0x0000006d, 0x00040005, 0x00000186, 0x61726170, 0x0000006d,
    0x00030005, 0x0000018a, 0x00000057, 0x00030005, 0x00000195, 0x00000058, 0x00030005, 0x0000019b,
    0x00000059, 0x00030005, 0x000001a1, 0x00007573, 0x00030005, 0x000001ac, 0x00007673, 0x00030005,
    0x000001b7, 0x00000077, 0x00030005, 0x000001bd, 0x00000068, 0x00030005, 0x000001c3, 0x00000075,
    0x00040005, 0x000001c4, 0x61726170, 0x0000006d, 0x00040005, 0x000001c6, 0x61726170, 0x0000006d,
    0x00040005, 0x000001ca, 0x61726170, 0x0000006d, 0x00040005, 0x000001cb, 0x61726170, 0x0000006d,
    0x00030005, 0x000001cd, 0x00000076, 0x00040005, 0x000001ce, 0x61726170, 0x0000006d, 0x00040005,
    0x000001d0, 0x61726170, 0x0000006d, 0x00040005, 0x000001d3, 0x61726170, 0x0000006d, 0x00040005,
    0x000001d4, 0x61726170, 0x0000006d, 0x00040005, 0x000001d6, 0x61726170, 0x0000006d, 0x00040005,
    0x000001d8, 0x61726170, 0x0000006d, 0x00040005, 0x000001df, 0x61726170, 0x0000006d, 0x00040005,
    0x000001e1, 0x61726170, 0x0000006d, 0x00030005, 0x000001e8, 0x00007074, 0x00030005, 0x000001ea,
    0x00676d49, 0x00040006, 0x000001ea, 0x00000000, 0x00007870, 0x00030005, 0x000001ec, 0x00676d69,
    0x00030005, 0x00000226, 0x00003065, 0x00040005, 0x00000227, 0x61726170, 0x0000006d, 0x00040005,
    0x00000229, 0x61726170, 0x0000006d, 0x00040005, 0x0000022b, 0x61726170, 0x0000006d, 0x00030005,
    0x0000022e, 0x00003165, 0x00040005, 0x0000022f, 0x61726170, 0x0000006d, 0x00040005, 0x00000231,
    0x61726170, 0x0000006d, 0x00040005, 0x00000233, 0x61726170, 0x0000006d, 0x00030005, 0x00000236,
    0x00003265, 0x00040005, 0x00000237, 0x61726170, 0x0000006d, 0x00040005, 0x00000239, 0x61726170,
    0x0000006d, 0x00040005, 0x0000023b, 0x61726170, 0x0000006d, 0x00030005, 0x0000023e, 0x00006e64,
    0x00030005, 0x00000259, 0x0000766e, 0x00030005, 0x0000025f, 0x0000006b, 0x00030005, 0x0000026b,
    0x00000076, 0x00040005, 0x0000028b, 0x61726170, 0x0000006d, 0x00040005, 0x0000028c, 0x61726170,
    0x0000006d, 0x00030005, 0x00000292, 0x00006873, 0x00030005, 0x00000299, 0x0000004e, 0x00030005,
    0x000002a0, 0x0000786c, 0x00030005, 0x000002a5, 0x0000796c, 0x00030005, 0x000002aa, 0x0000646c,
    0x00030005, 0x000002ae, 0x0000626d, 0x00030005, 0x000002b5, 0x0000786e, 0x00030005, 0x000002c2,
    0x0000796e, 0x00030005, 0x000002f1, 0x00007869, 0x00030005, 0x000002f4, 0x00007866, 0x00030005,
    0x000002f8, 0x00007969, 0x00030005, 0x000002fb, 0x00007966, 0x00030005, 0x000002fe, 0x0000006b,
    0x00030005, 0x00000306, 0x00000061, 0x00030005, 0x0000030a, 0x00000062, 0x00030005, 0x0000030e,
    0x00000069, 0x00030005, 0x00000313, 0x0000006a, 0x00030005, 0x00000318, 0x00000077, 0x00030005,
    0x00000347, 0x00006d53, 0x00040006, 0x00000347, 0x00000000, 0x00000064, 0x00030005, 0x00000349,
    0x00006d73, 0x00030005, 0x00000366, 0x00007466, 0x00030005, 0x0000036c, 0x0000717a, 0x00040005,
    0x00000372, 0x61726170, 0x0000006d, 0x00040005, 0x00000373, 0x61726170, 0x0000006d, 0x00030005,
    0x00000375, 0x00006e66, 0x00030005, 0x0000037c, 0x00006666, 0x00030005, 0x0000039b, 0x00000061,
    0x00030005, 0x000003a0, 0x00006366, 0x00030005, 0x000003a7, 0x0000006b, 0x00030005, 0x000003af,
    0x00000073, 0x00030005, 0x000003b3, 0x00006263, 0x00030005, 0x000003bb, 0x0000004d, 0x00030005,
    0x000003c5, 0x00006441, 0x00030005, 0x000003d1, 0x00000072, 0x00030005, 0x000003f8, 0x0000006f,
    0x00060005, 0x00000401, 0x465f6c67, 0x44676172, 0x68747065, 0x00000000, 0x00030005, 0x00000406,
    0x00336b6b, 0x00030005, 0x00000410, 0x006c6f63, 0x00030005, 0x0000041e, 0x00007076, 0x00040047,
    0x000000b6, 0x0000000b, 0x0000000f, 0x00030047, 0x000000be, 0x0000000e, 0x00040047, 0x000000be,
    0x0000001e, 0x00000002, 0x00030047, 0x000000c6, 0x0000000e, 0x00040047, 0x000000c6, 0x0000001e,
    0x00000000, 0x00040047, 0x000000ee, 0x00000006, 0x00000010, 0x00030047, 0x000000ef, 0x00000003,
    0x00040048, 0x000000ef, 0x00000000, 0x00000018, 0x00050048, 0x000000ef, 0x00000000, 0x00000023,
    0x00000000, 0x00030047, 0x000000f1, 0x00000018, 0x00040047, 0x000000f1, 0x00000021, 0x00000002,
    0x00040047, 0x000000f1, 0x00000022, 0x00000000, 0x00030047, 0x000000f5, 0x0000000e, 0x00040047,
    0x000000f5, 0x0000001e, 0x00000001, 0x00040047, 0x00000126, 0x00000006, 0x00000004, 0x00030047,
    0x00000127, 0x00000003, 0x00040048, 0x00000127, 0x00000000, 0x00000018, 0x00050048, 0x00000127,
    0x00000000, 0x00000023, 0x00000000, 0x00030047, 0x00000129, 0x00000018, 0x00040047, 0x00000129,
    0x00000021, 0x00000006, 0x00040047, 0x00000129, 0x00000022, 0x00000000, 0x00040047, 0x00000143,
    0x00000006, 0x00000010, 0x00030047, 0x00000144, 0x00000003, 0x00040048, 0x00000144, 0x00000000,
    0x00000018, 0x00050048, 0x00000144, 0x00000000, 0x00000023, 0x00000000, 0x00030047, 0x00000146,
    0x00000018, 0x00040047, 0x00000146, 0x00000021, 0x00000005, 0x00040047, 0x00000146, 0x00000022,
    0x00000000, 0x00040047, 0x000001e9, 0x00000006, 0x00000004, 0x00030047, 0x000001ea, 0x00000003,
    0x00040048, 0x000001ea, 0x00000000, 0x00000018, 0x00050048, 0x000001ea, 0x00000000, 0x00000023,
    0x00000000, 0x00030047, 0x000001ec, 0x00000018, 0x00040047, 0x000001ec, 0x00000021, 0x00000001,
    0x00040047, 0x000001ec, 0x00000022, 0x00000000, 0x00040047, 0x00000346, 0x00000006, 0x00000004,
    0x00030047, 0x00000347, 0x00000003, 0x00040048, 0x00000347, 0x00000000, 0x00000018, 0x00050048,
    0x00000347, 0x00000000, 0x00000023, 0x00000000, 0x00030047, 0x00000349, 0x00000018, 0x00040047,
    0x00000349, 0x00000021, 0x00000007, 0x00040047, 0x00000349, 0x00000022, 0x00000000, 0x00040047,
    0x00000401, 0x0000000b, 0x00000016, 0x00040047, 0x00000410, 0x0000001e, 0x00000000, 0x00030047,
    0x0000041e, 0x0000000e, 0x00040047, 0x0000041e, 0x0000001e, 0x00000003, 0x00020013, 0x00000002,
    0x00030021, 0x00000003, 0x00000002, 0x00040015, 0x00000006, 0x00000020, 0x00000001, 0x00040017,
    0x00000007, 0x00000006, 0x00000002, 0x00040020, 0x00000008, 0x00000007, 0x00000007, 0x00020014,
    0x00000009, 0x00060021, 0x0000000a, 0x00000009, 0x00000008, 0x00000008, 0x00000008, 0x00040015,
    0x00000010, 0x00000040, 0x00000001, 0x00060021, 0x00000011, 0x00000010, 0x00000008, 0x00000008,
    0x00000008, 0x00040020, 0x00000017, 0x00000007, 0x00000010, 0x00050021, 0x00000018, 0x00000010,
    0x00000017, 0x00000017, 0x00040020, 0x0000001d, 0x00000007, 0x00000006, 0x00050021, 0x0000001e,
    0x00000010, 0x0000001d, 0x0000001d, 0x00040015, 0x00000024, 0x00000020, 0x00000000, 0x0004002b,
    0x00000024, 0x00000025, 0x00000000, 0x0004002b, 0x00000024, 0x0000002d, 0x00000001, 0x0004002b,
    0x00000006, 0x00000036, 0x00000020, 0x0004002b, 0x00000006, 0x0000003a, 0x00000010, 0x0004002b,
    0x00000006, 0x0000003c, 0x00000002, 0x0005002b, 0x00000010, 0x00000050, 0x00000000, 0x00000000,
    0x0004002b, 0x00000006, 0x00000089, 0x00000008, 0x00040015, 0x00000092, 0x00000040, 0x00000000,
    0x0005002b, 0x00000092, 0x0000009f, 0x00000001, 0x00000000, 0x00030016, 0x000000b3, 0x00000020,
    0x00040017, 0x000000b4, 0x000000b3, 0x00000004, 0x00040020, 0x000000b5, 0x00000001, 0x000000b4,
    0x0004003b, 0x000000b5, 0x000000b6, 0x00000001, 0x00040017, 0x000000b7, 0x000000b3, 0x00000002,
    0x00040017, 0x000000bc, 0x00000006, 0x00000004, 0x00040020, 0x000000bd, 0x00000001, 0x000000bc,
    0x0004003b, 0x000000bd, 0x000000be, 0x00000001, 0x00040020, 0x000000c5, 0x00000001, 0x00000007,
    0x0004003b, 0x000000c5, 0x000000c6, 0x00000001, 0x00040017, 0x000000eb, 0x00000024, 0x00000004,
    0x00040020, 0x000000ec, 0x00000007, 0x000000eb, 0x0003001d, 0x000000ee, 0x000000eb, 0x0003001e,
    0x000000ef, 0x000000ee, 0x00040020, 0x000000f0, 0x00000002, 0x000000ef, 0x0004003b, 0x000000f0,
    0x000000f1, 0x00000002, 0x0004002b, 0x00000006, 0x000000f2, 0x00000000, 0x00040017, 0x000000f3,
    0x00000024, 0x00000002, 0x00040020, 0x000000f4, 0x00000001, 0x000000f3, 0x0004003b, 0x000000f4,
    0x000000f5, 0x00000001, 0x00040020, 0x000000f6, 0x00000001, 0x00000024, 0x0004002b, 0x00000024,
    0x000000f9, 0x07ffffff, 0x00040020, 0x000000fc, 0x00000002, 0x000000eb, 0x00040020, 0x000000ff,
    0x00000007, 0x00000024, 0x0004002b, 0x00000024, 0x00000101, 0x00000002, 0x0004002b, 0x00000006,
    0x00000109, 0x00000001, 0x0004002b, 0x00000006, 0x0000011a, 0x00000006, 0x0004002b, 0x00000006,
    0x0000011c, 0x00ffffff, 0x0004002b, 0x00000024, 0x0000011f, 0x00000003, 0x0004002b, 0x00000006,
    0x00000123, 0x00000030, 0x0003001d, 0x00000126, 0x00000006, 0x0003001e, 0x00000127, 0x00000126,
    0x00040020, 0x00000128, 0x00000002, 0x00000127, 0x0004003b, 0x00000128, 0x00000129, 0x00000002,
    0x0004002b, 0x00000006, 0x0000012b, 0x00000003, 0x00040020, 0x0000012d, 0x00000002, 0x00000006,
    0x0004002b, 0x00000006, 0x00000135, 0x0000002b, 0x0004002b, 0x00000006, 0x0000013f, 0x00000004,
    0x00040020, 0x00000141, 0x00000007, 0x000000bc, 0x0003001d, 0x00000143, 0x000000bc, 0x0003001e,
    0x00000144, 0x00000143, 0x00040020, 0x00000145, 0x00000002, 0x00000144, 0x0004003b, 0x00000145,
    0x00000146, 0x00000002, 0x00040020, 0x00000148, 0x00000002, 0x000000bc, 0x0004002b, 0x00000006,
    0x0000018b, 0x01000000, 0x0005002b, 0x00000010, 0x00000191, 0x00000001, 0x00000000, 0x0005002b,
    0x00000010, 0x000001c9, 0x00000010, 0x00000000, 0x0003001d, 0x000001e9, 0x00000024, 0x0003001e,
    0x000001ea, 0x000001e9, 0x00040020, 0x000001eb, 0x00000002, 0x000001ea, 0x0004003b, 0x000001eb,
    0x000001ec, 0x00000002, 0x00040020, 0x000001fc, 0x00000002, 0x00000024, 0x0004002b, 0x00000006,
    0x00000200, 0x00000018, 0x0004002b, 0x00000024, 0x00000202, 0x00000080, 0x0004002b, 0x00000024,
    0x00000209, 0x000000ff, 0x0004002b, 0x00000024, 0x0000020f, 0x0000007f, 0x0004002b, 0x00000006,
    0x0000025d, 0x0000000b, 0x0004002b, 0x00000024, 0x00000268, 0x0000000b, 0x0004001c, 0x00000269,
    0x00000010, 0x00000268, 0x00040020, 0x0000026a, 0x00000007, 0x00000269, 0x0004002b, 0x00000006,
    0x00000282, 0x0000001c, 0x0005002b, 0x00000010, 0x00000293, 0x00000100, 0x00000000, 0x0004002b,
    0x00000006, 0x0000029b, 0x0000002c, 0x0005002b, 0x00000010, 0x000002a3, 0x00000008, 0x00000000,
    0x0004002b, 0x00000006, 0x000002a6, 0x00000009, 0x0004002b, 0x00000006, 0x000002ab, 0x0000000a,
    0x0004002b, 0x00000006, 0x000002b0, 0x0000002d, 0x0004002b, 0x00000006, 0x000002b9, 0x0000002e,
    0x0005002b, 0x00000010, 0x000002bf, 0x00000004, 0x00000000, 0x0004002b, 0x00000006, 0x000002c6,
    0x0000002f, 0x0005002b, 0x00000010, 0x000002d5, 0x00000002, 0x00000000, 0x0005002b, 0x00000010,
    0x000002f6, 0x0000000f, 0x00000000, 0x0005002b, 0x00000010, 0x00000322, 0x00000003, 0x00000000,
    0x0003001d, 0x00000346, 0x00000024, 0x0003001e, 0x00000347, 0x00000346, 0x00040020, 0x00000348,
    0x00000002, 0x00000347, 0x0004003b, 0x00000348, 0x00000349, 0x00000002, 0x0005002b, 0x00000010,
    0x00000362, 0x00000480, 0x00000000, 0x0005002b, 0x00000010, 0x00000364, 0x00000900, 0x00000000,
    0x0005002b, 0x00000010, 0x0000036d, 0xcd000000, 0x00000000, 0x0005002b, 0x00000010, 0x0000036e,
    0x01000000, 0x00000000, 0x0004002b, 0x00000006, 0x00000377, 0x00000029, 0x0004002b, 0x00000006,
    0x0000037e, 0x0000002a, 0x0004002b, 0x00000006, 0x000003a2, 0x00000028, 0x0004002b, 0x00000006,
    0x000003ca, 0x00000007, 0x0005002b, 0x00000010, 0x000003d5, 0x00000080, 0x00000000, 0x0005002b,
    0x00000010, 0x000003dd, 0x000000ff, 0x00000000, 0x00040017, 0x000003f6, 0x00000024, 0x00000003,
    0x00040020, 0x000003f7, 0x00000007, 0x000003f6, 0x00040020, 0x00000400, 0x00000003, 0x000000b3,
    0x0004003b, 0x00000400, 0x00000401, 0x00000003, 0x0004002b, 0x000000b3, 0x00000404, 0x4b800000,
    0x00040020, 0x0000040f, 0x00000003, 0x000000b4, 0x0004003b, 0x0000040f, 0x00000410, 0x00000003,
    0x00040017, 0x00000412, 0x000000b3, 0x00000003, 0x0004002b, 0x000000b3, 0x0000041a, 0x437f0000,
    0x00040020, 0x0000041d, 0x00000001, 0x000000eb, 0x0004003b, 0x0000041d, 0x0000041e, 0x00000001,
    0x00050036, 0x00000002, 0x00000004, 0x00000000, 0x00000003, 0x000200f8, 0x00000005, 0x0004003b,
    0x00000008, 0x000000b2, 0x00000007, 0x0004003b, 0x00000008, 0x000000bb, 0x00000007, 0x0004003b,
    0x00000008, 0x000000c1, 0x00000007, 0x0004003b, 0x00000008, 0x000000c4, 0x00000007, 0x0004003b,
    0x00000008, 0x000000c8, 0x00000007, 0x0004003b, 0x00000008, 0x000000ca, 0x00000007, 0x0004003b,
    0x00000008, 0x000000cc, 0x00000007, 0x0004003b, 0x00000008, 0x000000d3, 0x00000007, 0x0004003b,
    0x00000008, 0x000000d5, 0x00000007, 0x0004003b, 0x00000008, 0x000000d7, 0x00000007, 0x0004003b,
    0x00000008, 0x000000df, 0x00000007, 0x0004003b, 0x00000008, 0x000000e1, 0x00000007, 0x0004003b,
    0x00000008, 0x000000e3, 0x00000007, 0x0004003b, 0x000000ec, 0x000000ed, 0x00000007, 0x0004003b,
    0x000000ff, 0x00000100, 0x00000007, 0x0004003b, 0x0000001d, 0x00000117, 0x00000007, 0x0004003b,
    0x0000001d, 0x0000011e, 0x00000007, 0x0004003b, 0x0000001d, 0x00000125, 0x00000007, 0x0004003b,
    0x000000ff, 0x00000130, 0x00000007, 0x0004003b, 0x0000001d, 0x00000133, 0x00000007, 0x0004003b,
    0x0000001d, 0x0000013d, 0x00000007, 0x0004003b, 0x00000141, 0x00000142, 0x00000007, 0x0004003b,
    0x00000141, 0x0000014b, 0x00000007, 0x0004003b, 0x00000141, 0x00000150, 0x00000007, 0x0004003b,
    0x00000141, 0x00000155, 0x00000007, 0x0004003b, 0x00000017, 0x0000015a, 0x00000007, 0x0004003b,
    0x0000001d, 0x0000015b, 0x00000007, 0x0004003b, 0x0000001d, 0x0000015e, 0x00000007, 0x0004003b,
    0x00000017, 0x00000162, 0x00000007, 0x0004003b, 0x0000001d, 0x00000163, 0x00000007, 0x0004003b,
    0x0000001d, 0x00000166, 0x00000007, 0x0004003b, 0x00000017, 0x0000016a, 0x00000007, 0x0004003b,
    0x0000001d, 0x0000016b, 0x00000007, 0x0004003b, 0x0000001d, 0x0000016e, 0x00000007, 0x0004003b,
    0x00000017, 0x00000172, 0x00000007, 0x0004003b, 0x0000001d, 0x00000173, 0x00000007, 0x0004003b,
    0x0000001d, 0x00000176, 0x00000007, 0x0004003b, 0x00000017, 0x0000017a, 0x00000007, 0x0004003b,
    0x0000001d, 0x0000017b, 0x00000007, 0x0004003b, 0x0000001d, 0x0000017e, 0x00000007, 0x0004003b,
    0x00000017, 0x00000182, 0x00000007, 0x0004003b, 0x0000001d, 0x00000183, 0x00000007, 0x0004003b,
    0x0000001d, 0x00000186, 0x00000007, 0x0004003b, 0x00000017, 0x0000018a, 0x00000007, 0x0004003b,
    0x00000017, 0x00000195, 0x00000007, 0x0004003b, 0x00000017, 0x0000019b, 0x00000007, 0x0004003b,
    0x00000017, 0x000001a1, 0x00000007, 0x0004003b, 0x00000017, 0x000001ac, 0x00000007, 0x0004003b,
    0x00000017, 0x000001b7, 0x00000007, 0x0004003b, 0x00000017, 0x000001bd, 0x00000007, 0x0004003b,
    0x00000017, 0x000001c3, 0x00000007, 0x0004003b, 0x00000017, 0x000001c4, 0x00000007, 0x0004003b,
    0x00000017, 0x000001c6, 0x00000007, 0x0004003b, 0x00000017, 0x000001ca, 0x00000007, 0x0004003b,
    0x00000017, 0x000001cb, 0x00000007, 0x0004003b, 0x00000017, 0x000001cd, 0x00000007, 0x0004003b,
    0x00000017, 0x000001ce, 0x00000007, 0x0004003b, 0x00000017, 0x000001d0, 0x00000007, 0x0004003b,
    0x00000017, 0x000001d3, 0x00000007, 0x0004003b, 0x00000017, 0x000001d4, 0x00000007, 0x0004003b,
    0x00000017, 0x000001d6, 0x00000007, 0x0004003b, 0x00000017, 0x000001d8, 0x00000007, 0x0004003b,
    0x00000017, 0x000001df, 0x00000007, 0x0004003b, 0x00000017, 0x000001e1, 0x00000007, 0x0004003b,
    0x000000ff, 0x000001e8, 0x00000007, 0x0004003b, 0x00000017, 0x00000226, 0x00000007, 0x0004003b,
    0x00000008, 0x00000227, 0x00000007, 0x0004003b, 0x00000008, 0x00000229, 0x00000007, 0x0004003b,
    0x00000008, 0x0000022b, 0x00000007, 0x0004003b, 0x00000017, 0x0000022e, 0x00000007, 0x0004003b,
    0x00000008, 0x0000022f, 0x00000007, 0x0004003b, 0x00000008, 0x00000231, 0x00000007, 0x0004003b,
    0x00000008, 0x00000233, 0x00000007, 0x0004003b, 0x00000017, 0x00000236, 0x00000007, 0x0004003b,
    0x00000008, 0x00000237, 0x00000007, 0x0004003b, 0x00000008, 0x00000239, 0x00000007, 0x0004003b,
    0x00000008, 0x0000023b, 0x00000007, 0x0004003b, 0x00000017, 0x0000023e, 0x00000007, 0x0004003b,
    0x0000001d, 0x00000259, 0x00000007, 0x0004003b, 0x0000001d, 0x0000025f, 0x00000007, 0x0004003b,
    0x0000026a, 0x0000026b, 0x00000007, 0x0004003b, 0x00000017, 0x0000028b, 0x00000007, 0x0004003b,
    0x00000017, 0x0000028c, 0x00000007, 0x0004003b, 0x00000017, 0x00000292, 0x00000007, 0x0004003b,
    0x00000017, 0x00000299, 0x00000007, 0x0004003b, 0x00000017, 0x000002a0, 0x00000007, 0x0004003b,
    0x00000017, 0x000002a5, 0x00000007, 0x0004003b, 0x00000017, 0x000002aa, 0x00000007, 0x0004003b,
    0x00000017, 0x000002ae, 0x00000007, 0x0004003b, 0x00000017, 0x000002b5, 0x00000007, 0x0004003b,
    0x00000017, 0x000002c2, 0x00000007, 0x0004003b, 0x00000017, 0x000002f1, 0x00000007, 0x0004003b,
    0x00000017, 0x000002f4, 0x00000007, 0x0004003b, 0x00000017, 0x000002f8, 0x00000007, 0x0004003b,
    0x00000017, 0x000002fb, 0x00000007, 0x0004003b, 0x0000001d, 0x000002fe, 0x00000007, 0x0004003b,
    0x00000017, 0x00000306, 0x00000007, 0x0004003b, 0x00000017, 0x0000030a, 0x00000007, 0x0004003b,
    0x00000017, 0x0000030e, 0x00000007, 0x0004003b, 0x00000017, 0x00000313, 0x00000007, 0x0004003b,
    0x00000017, 0x00000318, 0x00000007, 0x0004003b, 0x00000017, 0x0000031b, 0x00000007, 0x0004003b,
    0x00000017, 0x00000329, 0x00000007, 0x0004003b, 0x00000017, 0x00000366, 0x00000007, 0x0004003b,
    0x00000017, 0x0000036c, 0x00000007, 0x0004003b, 0x00000017, 0x00000372, 0x00000007, 0x0004003b,
    0x00000017, 0x00000373, 0x00000007, 0x0004003b, 0x00000017, 0x00000375, 0x00000007, 0x0004003b,
    0x00000017, 0x0000037c, 0x00000007, 0x0004003b, 0x00000017, 0x00000386, 0x00000007, 0x0004003b,
    0x00000017, 0x0000038d, 0x00000007, 0x0004003b, 0x000000ff, 0x0000039b, 0x00000007, 0x0004003b,
    0x000000ff, 0x000003a0, 0x00000007, 0x0004003b, 0x0000001d, 0x000003a7, 0x00000007, 0x0004003b,
    0x0000001d, 0x000003af, 0x00000007, 0x0004003b, 0x00000017, 0x000003b3, 0x00000007, 0x0004003b,
    0x00000017, 0x000003bb, 0x00000007, 0x0004003b, 0x00000017, 0x000003c5, 0x00000007, 0x0004003b,
    0x00000017, 0x000003d1, 0x00000007, 0x0004003b, 0x000003f7, 0x000003f8, 0x00000007, 0x0004003b,
    0x000003f7, 0x00000406, 0x00000007, 0x0004003d, 0x000000b4, 0x000000b8, 0x000000b6, 0x0007004f,
    0x000000b7, 0x000000b9, 0x000000b8, 0x000000b8, 0x00000000, 0x00000001, 0x0004006e, 0x00000007,
    0x000000ba, 0x000000b9, 0x0003003e, 0x000000b2, 0x000000ba, 0x0004003d, 0x000000bc, 0x000000bf,
    0x000000be, 0x0007004f, 0x00000007, 0x000000c0, 0x000000bf, 0x000000bf, 0x00000000, 0x00000001,
    0x0003003e, 0x000000bb, 0x000000c0, 0x0004003d, 0x000000bc, 0x000000c2, 0x000000be, 0x0007004f,
    0x00000007, 0x000000c3, 0x000000c2, 0x000000c2, 0x00000002, 0x00000003, 0x0003003e, 0x000000c1,
    0x000000c3, 0x0004003d, 0x00000007, 0x000000c7, 0x000000c6, 0x0003003e, 0x000000c4, 0x000000c7,
    0x0004003d, 0x00000007, 0x000000c9, 0x000000bb, 0x0003003e, 0x000000c8, 0x000000c9, 0x0004003d,
    0x00000007, 0x000000cb, 0x000000c1, 0x0003003e, 0x000000ca, 0x000000cb, 0x0004003d, 0x00000007,
    0x000000cd, 0x000000b2, 0x0003003e, 0x000000cc, 0x000000cd, 0x00070039, 0x00000009, 0x000000ce,
    0x0000000e, 0x000000c8, 0x000000ca, 0x000000cc, 0x000400a8, 0x00000009, 0x000000cf, 0x000000ce,
    0x000400a8, 0x00000009, 0x000000d0, 0x000000cf, 0x000300f7, 0x000000d2, 0x00000000, 0x000400fa,
    0x000000d0, 0x000000d1, 0x000000d2, 0x000200f8, 0x000000d1, 0x0004003d, 0x00000007, 0x000000d4,
    0x000000c1, 0x0003003e, 0x000000d3, 0x000000d4, 0x0004003d, 0x00000007, 0x000000d6, 0x000000c4,
    0x0003003e, 0x000000d5, 0x000000d6, 0x0004003d, 0x00000007, 0x000000d8, 0x000000b2, 0x0003003e,
    0x000000d7, 0x000000d8, 0x00070039, 0x00000009, 0x000000d9, 0x0000000e, 0x000000d3, 0x000000d5,
    0x000000d7, 0x000400a8, 0x00000009, 0x000000da, 0x000000d9, 0x000200f9, 0x000000d2, 0x000200f8,
    0x000000d2, 0x000700f5, 0x00000009, 0x000000db, 0x000000cf, 0x00000005, 0x000000da, 0x000000d1,
    0x000400a8, 0x00000009, 0x000000dc, 0x000000db, 0x000300f7, 0x000000de, 0x00000000, 0x000400fa,
    0x000000dc, 0x000000dd, 0x000000de, 0x000200f8, 0x000000dd, 0x0004003d, 0x00000007, 0x000000e0,
    0x000000c4, 0x0003003e, 0x000000df, 0x000000e0, 0x0004003d, 0x00000007, 0x000000e2, 0x000000bb,
    0x0003003e, 0x000000e1, 0x000000e2, 0x0004003d, 0x00000007, 0x000000e4, 0x000000b2, 0x0003003e,
    0x000000e3, 0x000000e4, 0x00070039, 0x00000009, 0x000000e5, 0x0000000e, 0x000000df, 0x000000e1,
    0x000000e3, 0x000400a8, 0x00000009, 0x000000e6, 0x000000e5, 0x000200f9, 0x000000de, 0x000200f8,
    0x000000de, 0x000700f5, 0x00000009, 0x000000e7, 0x000000db, 0x000000d2, 0x000000e6, 0x000000dd,
    0x000300f7, 0x000000e9, 0x00000000, 0x000400fa, 0x000000e7, 0x000000e8, 0x000000e9, 0x000200f8,
    0x000000e8, 0x000100fc, 0x000200f8, 0x000000e9, 0x00050041, 0x000000f6, 0x000000f7, 0x000000f5,
    0x0000002d, 0x0004003d, 0x00000024, 0x000000f8, 0x000000f7, 0x000500c7, 0x00000024, 0x000000fa,
    0x000000f8, 0x000000f9, 0x000500c2, 0x00000024, 0x000000fb, 0x000000fa, 0x0000003c, 0x00060041,
    0x000000fc, 0x000000fd, 0x000000f1, 0x000000f2, 0x000000fb, 0x0004003d, 0x000000eb, 0x000000fe,
    0x000000fd, 0x0003003e, 0x000000ed, 0x000000fe, 0x00050041, 0x000000ff, 0x00000102, 0x000000ed,
    0x00000101, 0x0004003d, 0x00000024, 0x00000103, 0x00000102, 0x00050041, 0x000000ff, 0x00000104,
    0x000000ed, 0x00000025, 0x0004003d, 0x00000024, 0x00000105, 0x00000104, 0x00050041, 0x0000001d,
    0x00000106, 0x000000b2, 0x00000025, 0x0004003d, 0x00000006, 0x00000107, 0x00000106, 0x00050084,
    0x00000006, 0x00000108, 0x0000003c, 0x00000107, 0x00050080, 0x00000006, 0x0000010a, 0x00000108,
    0x00000109, 0x0004007c, 0x00000024, 0x0000010b, 0x0000010a, 0x00050084, 0x00000024, 0x0000010c,
    0x00000105, 0x0000010b, 0x00050080, 0x00000024, 0x0000010d, 0x00000103, 0x0000010c, 0x00050041,
    0x000000ff, 0x0000010e, 0x000000ed, 0x0000002d, 0x0004003d, 0x00000024, 0x0000010f, 0x0000010e,
    0x00050041, 0x0000001d, 0x00000110, 0x000000b2, 0x0000002d, 0x0004003d, 0x00000006, 0x00000111,
    0x00000110, 0x00050084, 0x00000006, 0x00000112, 0x0000003c, 0x00000111, 0x00050080, 0x00000006,
    0x00000113, 0x00000112, 0x00000109, 0x0004007c, 0x00000024, 0x00000114, 0x00000113, 0x00050084,
    0x00000024, 0x00000115, 0x0000010f, 0x00000114, 0x00050080, 0x00000024, 0x00000116, 0x0000010d,
    0x00000115, 0x0003003e, 0x00000100, 0x00000116, 0x0004003d, 0x00000024, 0x00000118, 0x00000100,
    0x0004007c, 0x00000006, 0x00000119, 0x00000118, 0x000500c3, 0x00000006, 0x0000011b, 0x00000119,
    0x0000011a, 0x0008000c, 0x00000006, 0x0000011d, 0x00000001, 0x0000002d, 0x0000011b, 0x000000f2,
    0x0000011c, 0x0003003e, 0x00000117, 0x0000011d, 0x00050041, 0x000000ff, 0x00000120, 0x000000ed,
    0x0000011f, 0x0004003d, 0x00000024, 0x00000121, 0x00000120, 0x0004007c, 0x00000006, 0x00000122,
    0x00000121, 0x00050084, 0x00000006, 0x00000124, 0x00000122, 0x00000123, 0x0003003e, 0x0000011e,
    0x00000124, 0x0004003d, 0x00000006, 0x0000012a, 0x0000011e, 0x00050080, 0x00000006, 0x0000012c,
    0x0000012a, 0x0000012b, 0x00060041, 0x0000012d, 0x0000012e, 0x00000129, 0x000000f2, 0x0000012c,
    0x0004003d, 0x00000006, 0x0000012f, 0x0000012e, 0x0003003e, 0x00000125, 0x0000012f, 0x00050041,
    0x000000f6, 0x00000131, 0x000000f5, 0x00000025, 0x0004003d, 0x00000024, 0x00000132, 0x00000131,
    0x0003003e, 0x00000130, 0x00000132, 0x0004003d, 0x00000006, 0x00000134, 0x0000011e, 0x00050080,
    0x00000006, 0x00000136, 0x00000134, 0x00000135, 0x00060041, 0x0000012d, 0x00000137, 0x00000129,
    0x000000f2, 0x00000136, 0x0004003d, 0x00000006, 0x00000138, 0x00000137, 0x0003003e, 0x00000133,
    0x00000138, 0x0004003d, 0x00000006, 0x00000139, 0x00000133, 0x000500af, 0x00000009, 0x0000013a,
    0x00000139, 0x000000f2, 0x000300f7, 0x0000013c, 0x00000000, 0x000400fa, 0x0000013a, 0x0000013b,
    0x0000013c, 0x000200f8, 0x0000013b, 0x0004003d, 0x00000006, 0x0000013e, 0x00000133, 0x00050084,
    0x00000006, 0x00000140, 0x0000013e, 0x0000013f, 0x0003003e, 0x0000013d, 0x00000140, 0x0004003d,
    0x00000006, 0x00000147, 0x0000013d, 0x00060041, 0x00000148, 0x00000149, 0x00000146, 0x000000f2,
    0x00000147, 0x0004003d, 0x000000bc, 0x0000014a, 0x00000149, 0x0003003e, 0x00000142, 0x0000014a,
    0x0004003d, 0x00000006, 0x0000014c, 0x0000013d, 0x00050080, 0x00000006, 0x0000014d, 0x0000014c,
    0x00000109, 0x00060041, 0x00000148, 0x0000014e, 0x00000146, 0x000000f2, 0x0000014d, 0x0004003d,
    0x000000bc, 0x0000014f, 0x0000014e, 0x0003003e, 0x0000014b, 0x0000014f, 0x0004003d, 0x00000006,
    0x00000151, 0x0000013d, 0x00050080, 0x00000006, 0x00000152, 0x00000151, 0x0000003c, 0x00060041,
    0x00000148, 0x00000153, 0x00000146, 0x000000f2, 0x00000152, 0x0004003d, 0x000000bc, 0x00000154,
    0x00000153, 0x0003003e, 0x00000150, 0x00000154, 0x0004003d, 0x00000006, 0x00000156, 0x0000013d,
    0x00050080, 0x00000006, 0x00000157, 0x00000156, 0x0000012b, 0x00060041, 0x00000148, 0x00000158,
    0x00000146, 0x000000f2, 0x00000157, 0x0004003d, 0x000000bc, 0x00000159, 0x00000158, 0x0003003e,
    0x00000155, 0x00000159, 0x00050041, 0x0000001d, 0x0000015c, 0x00000142, 0x00000025, 0x0004003d,
    0x00000006, 0x0000015d, 0x0000015c, 0x0003003e, 0x0000015b, 0x0000015d, 0x00050041, 0x0000001d,
    0x0000015f, 0x00000142, 0x0000002d, 0x0004003d, 0x00000006, 0x00000160, 0x0000015f, 0x0003003e,
    0x0000015e, 0x00000160, 0x00060039, 0x00000010, 0x00000161, 0x00000021, 0x0000015b, 0x0000015e,
    0x0003003e, 0x0000015a, 0x00000161, 0x00050041, 0x0000001d, 0x00000164, 0x00000142, 0x00000101,
    0x0004003d, 0x00000006, 0x00000165, 0x00000164, 0x0003003e, 0x00000163, 0x00000165, 0x00050041,
    0x0000001d, 0x00000167, 0x00000142, 0x0000011f, 0x0004003d, 0x00000006, 0x00000168, 0x00000167,
    0x0003003e, 0x00000166, 0x00000168, 0x00060039, 0x00000010, 0x00000169, 0x00000021, 0x00000163,
    0x00000166, 0x0003003e, 0x00000162, 0x00000169, 0x00050041, 0x0000001d, 0x0000016c, 0x0000014b,
    0x00000025, 0x0004003d, 0x00000006, 0x0000016d, 0x0000016c, 0x0003003e, 0x0000016b, 0x0000016d,
    0x00050041, 0x0000001d, 0x0000016f, 0x0000014b, 0x0000002d, 0x0004003d, 0x00000006, 0x00000170,
    0x0000016f, 0x0003003e, 0x0000016e, 0x00000170, 0x00060039, 0x00000010, 0x00000171, 0x00000021,
    0x0000016b, 0x0000016e, 0x0003003e, 0x0000016a, 0x00000171, 0x00050041, 0x0000001d, 0x00000174,
    0x0000014b, 0x00000101, 0x0004003d, 0x00000006, 0x00000175, 0x00000174, 0x0003003e, 0x00000173,
    0x00000175, 0x00050041, 0x0000001d, 0x00000177, 0x0000014b, 0x0000011f, 0x0004003d, 0x00000006,
    0x00000178, 0x00000177, 0x0003003e, 0x00000176, 0x00000178, 0x00060039, 0x00000010, 0x00000179,
    0x00000021, 0x00000173, 0x00000176, 0x0003003e, 0x00000172, 0x00000179, 0x00050041, 0x0000001d,
    0x0000017c, 0x00000150, 0x00000025, 0x0004003d, 0x00000006, 0x0000017d, 0x0000017c, 0x0003003e,
    0x0000017b, 0x0000017d, 0x00050041, 0x0000001d, 0x0000017f, 0x00000150, 0x0000002d, 0x0004003d,
    0x00000006, 0x00000180, 0x0000017f, 0x0003003e, 0x0000017e, 0x00000180, 0x00060039, 0x00000010,
    0x00000181, 0x00000021, 0x0000017b, 0x0000017e, 0x0003003e, 0x0000017a, 0x00000181, 0x00050041,
    0x0000001d, 0x00000184, 0x00000150, 0x00000101, 0x0004003d, 0x00000006, 0x00000185, 0x00000184,
    0x0003003e, 0x00000183, 0x00000185, 0x00050041, 0x0000001d, 0x00000187, 0x00000150, 0x0000011f,
    0x0004003d, 0x00000006, 0x00000188, 0x00000187, 0x0003003e, 0x00000186, 0x00000188, 0x00060039,
    0x00000010, 0x00000189, 0x00000021, 0x00000183, 0x00000186, 0x0003003e, 0x00000182, 0x00000189,
    0x0004003d, 0x00000006, 0x0000018c, 0x00000117, 0x00050082, 0x00000006, 0x0000018d, 0x0000018b,
    0x0000018c, 0x000500c3, 0x00000006, 0x0000018e, 0x0000018d, 0x0000013f, 0x00040072, 0x00000010,
    0x0000018f, 0x0000018e, 0x0003003e, 0x0000018a, 0x0000018f, 0x0004003d, 0x00000010, 0x00000190,
    0x0000018a, 0x000500b1, 0x00000009, 0x00000192, 0x00000190, 0x00000191, 0x000300f7, 0x00000194,
    0x00000000, 0x000400fa, 0x00000192, 0x00000193, 0x00000194, 0x000200f8, 0x00000193, 0x0003003e,
    0x0000018a, 0x00000191, 0x000200f9, 0x00000194, 0x000200f8, 0x00000194, 0x00050041, 0x0000001d,
    0x00000196, 0x000000b2, 0x00000025, 0x0004003d, 0x00000006, 0x00000197, 0x00000196, 0x00050084,
    0x00000006, 0x00000198, 0x0000003c, 0x00000197, 0x00050080, 0x00000006, 0x00000199, 0x00000198,
    0x00000109, 0x00040072, 0x00000010, 0x0000019a, 0x00000199, 0x0003003e, 0x00000195, 0x0000019a,
    0x00050041, 0x0000001d, 0x0000019c, 0x000000b2, 0x0000002d, 0x0004003d, 0x00000006, 0x0000019d,
    0x0000019c, 0x00050084, 0x00000006, 0x0000019e, 0x0000003c, 0x0000019d, 0x00050080, 0x00000006,
    0x0000019f, 0x0000019e, 0x00000109, 0x00040072, 0x00000010, 0x000001a0, 0x0000019f, 0x0003003e,
    0x0000019b, 0x000001a0, 0x0004003d, 0x00000010, 0x000001a2, 0x0000016a, 0x0004003d, 0x00000010,
    0x000001a3, 0x0000015a, 0x0004003d, 0x00000010, 0x000001a4, 0x00000195, 0x00050084, 0x00000010,
    0x000001a5, 0x000001a3, 0x000001a4, 0x00050080, 0x00000010, 0x000001a6, 0x000001a2, 0x000001a5,
    0x0004003d, 0x00000010, 0x000001a7, 0x00000162, 0x0004003d, 0x00000010, 0x000001a8, 0x0000019b,
    0x00050084, 0x00000010, 0x000001a9, 0x000001a7, 0x000001a8, 0x00050080, 0x00000010, 0x000001aa,
    0x000001a6, 0x000001a9, 0x000500c3, 0x00000010, 0x000001ab, 0x000001aa, 0x0000011a, 0x0003003e,
    0x000001a1, 0x000001ab, 0x0004003d, 0x00000010, 0x000001ad, 0x00000182, 0x0004003d, 0x00000010,
    0x000001ae, 0x00000172, 0x0004003d, 0x00000010, 0x000001af, 0x00000195, 0x00050084, 0x00000010,
    0x000001b0, 0x000001ae, 0x000001af, 0x00050080, 0x00000010, 0x000001b1, 0x000001ad, 0x000001b0,
    0x0004003d, 0x00000010, 0x000001b2, 0x0000017a, 0x0004003d, 0x00000010, 0x000001b3, 0x0000019b,
    0x00050084, 0x00000010, 0x000001b4, 0x000001b2, 0x000001b3, 0x00050080, 0x00000010, 0x000001b5,
    0x000001b1, 0x000001b4, 0x000500c3, 0x00000010, 0x000001b6, 0x000001b5, 0x0000011a, 0x0003003e,
    0x000001ac, 0x000001b6, 0x00050041, 0x0000001d, 0x000001b8, 0x00000155, 0x0000002d, 0x0004003d,
    0x00000006, 0x000001b9, 0x000001b8, 0x0004007c, 0x00000024, 0x000001ba, 0x000001b9, 0x00040071,
    0x00000092, 0x000001bb, 0x000001ba, 0x0004007c, 0x00000010, 0x000001bc, 0x000001bb, 0x0003003e,
    0x000001b7, 0x000001bc, 0x00050041, 0x0000001d, 0x000001be, 0x00000155, 0x00000101, 0x0004003d,
    0x00000006, 0x000001bf, 0x000001be, 0x0004007c, 0x00000024, 0x000001c0, 0x000001bf, 0x00040071,
    0x00000092, 0x000001c1, 0x000001c0, 0x0004007c, 0x00000010, 0x000001c2, 0x000001c1, 0x0003003e,
    0x000001bd, 0x000001c2, 0x0004003d, 0x00000010, 0x000001c5, 0x000001a1, 0x0003003e, 0x000001c4,
    0x000001c5, 0x0004003d, 0x00000010, 0x000001c7, 0x0000018a, 0x0003003e, 0x000001c6, 0x000001c7,
    0x00060039, 0x00000010, 0x000001c8, 0x0000001b, 0x000001c4, 0x000001c6, 0x0003003e, 0x000001ca,
    0x000001c8, 0x0003003e, 0x000001cb, 0x000001c9, 0x00060039, 0x00000010, 0x000001cc, 0x0000001b,
    0x000001ca, 0x000001cb, 0x0003003e, 0x000001c3, 0x000001cc, 0x0004003d, 0x00000010, 0x000001cf,
    0x000001ac, 0x0003003e, 0x000001ce, 0x000001cf, 0x0004003d, 0x00000010, 0x000001d1, 0x0000018a,
    0x0003003e, 0x000001d0, 0x000001d1, 0x00060039, 0x00000010, 0x000001d2, 0x0000001b, 0x000001ce,
    0x000001d0, 0x0003003e, 0x000001d3, 0x000001d2, 0x0003003e, 0x000001d4, 0x000001c9, 0x00060039,
    0x00000010, 0x000001d5, 0x0000001b, 0x000001d3, 0x000001d4, 0x0003003e, 0x000001cd, 0x000001d5,
    0x0004003d, 0x00000010, 0x000001d7, 0x000001c3, 0x0003003e, 0x000001d6, 0x000001d7, 0x0004003d,
    0x00000010, 0x000001d9, 0x000001b7, 0x0003003e, 0x000001d8, 0x000001d9, 0x00060039, 0x00000010,
    0x000001da, 0x0000001b, 0x000001d6, 0x000001d8, 0x0004003d, 0x00000010, 0x000001db, 0x000001b7,
    0x00050084, 0x00000010, 0x000001dc, 0x000001da, 0x000001db, 0x0004003d, 0x00000010, 0x000001dd,
    0x000001c3, 0x00050082, 0x00000010, 0x000001de, 0x000001dd, 0x000001dc, 0x0003003e, 0x000001c3,
    0x000001de, 0x0004003d, 0x00000010, 0x000001e0, 0x000001cd, 0x0003003e, 0x000001df, 0x000001e0,
    0x0004003d, 0x00000010, 0x000001e2, 0x000001bd, 0x0003003e, 0x000001e1, 0x000001e2, 0x00060039,
    0x00000010, 0x000001e3, 0x0000001b, 0x000001df, 0x000001e1, 0x0004003d, 0x00000010, 0x000001e4,
    0x000001bd, 0x00050084, 0x00000010, 0x000001e5, 0x000001e3, 0x000001e4, 0x0004003d, 0x00000010,
    0x000001e6, 0x000001cd, 0x00050082, 0x00000010, 0x000001e7, 0x000001e6, 0x000001e5, 0x0003003e,
    0x000001cd, 0x000001e7, 0x00050041, 0x0000001d, 0x000001ed, 0x00000155, 0x00000025, 0x0004003d,
    0x00000006, 0x000001ee, 0x000001ed, 0x0004007c, 0x00000024, 0x000001ef, 0x000001ee, 0x0004003d,
    0x00000010, 0x000001f0, 0x000001cd, 0x00040072, 0x00000006, 0x000001f1, 0x000001f0, 0x0004007c,
    0x00000024, 0x000001f2, 0x000001f1, 0x0004003d, 0x00000010, 0x000001f3, 0x000001b7, 0x00040072,
    0x00000006, 0x000001f4, 0x000001f3, 0x0004007c, 0x00000024, 0x000001f5, 0x000001f4, 0x00050084,
    0x00000024, 0x000001f6, 0x000001f2, 0x000001f5, 0x00050080, 0x00000024, 0x000001f7, 0x000001ef,
    0x000001f6, 0x0004003d, 0x00000010, 0x000001f8, 0x000001c3, 0x00040072, 0x00000006, 0x000001f9,
    0x000001f8, 0x0004007c, 0x00000024, 0x000001fa, 0x000001f9, 0x00050080, 0x00000024, 0x000001fb,
    0x000001f7, 0x000001fa, 0x00060041, 0x000001fc, 0x000001fd, 0x000001ec, 0x000000f2, 0x000001fb,
    0x0004003d, 0x00000024, 0x000001fe, 0x000001fd, 0x0003003e, 0x000001e8, 0x000001fe, 0x0004003d,
    0x00000024, 0x000001ff, 0x000001e8, 0x000500c2, 0x00000024, 0x00000201, 0x000001ff, 0x00000200,
    0x000500b0, 0x00000009, 0x00000203, 0x00000201, 0x00000202, 0x000300f7, 0x00000205, 0x00000000,
    0x000400fa, 0x00000203, 0x00000204, 0x00000205, 0x000200f8, 0x00000204, 0x000100fc, 0x000200f8,
    0x00000205, 0x0004003d, 0x00000024, 0x00000207, 0x000001e8, 0x000500c2, 0x00000024, 0x00000208,
    0x00000207, 0x0000003a, 0x000500c7, 0x00000024, 0x0000020a, 0x00000208, 0x00000209, 0x0004003d,
    0x00000024, 0x0000020b, 0x00000130, 0x000500c2, 0x00000024, 0x0000020c, 0x0000020b, 0x0000003a,
    0x000500c7, 0x00000024, 0x0000020d, 0x0000020c, 0x00000209, 0x00050084, 0x00000024, 0x0000020e,
    0x0000020a, 0x0000020d, 0x00050080, 0x00000024, 0x00000210, 0x0000020e, 0x0000020f, 0x00050086,
    0x00000024, 0x00000211, 0x00000210, 0x00000209, 0x000500c4, 0x00000024, 0x00000212, 0x00000211,
    0x0000003a, 0x0004003d, 0x00000024, 0x00000213, 0x000001e8, 0x000500c2, 0x00000024, 0x00000214,
    0x00000213, 0x00000089, 0x000500c7, 0x00000024, 0x00000215, 0x00000214, 0x00000209, 0x0004003d,
    0x00000024, 0x00000216, 0x00000130, 0x000500c2, 0x00000024, 0x00000217, 0x00000216, 0x00000089,
    0x000500c7, 0x00000024, 0x00000218, 0x00000217, 0x00000209, 0x00050084, 0x00000024, 0x00000219,
    0x00000215, 0x00000218, 0x00050080, 0x00000024, 0x0000021a, 0x00000219, 0x0000020f, 0x00050086,
    0x00000024, 0x0000021b, 0x0000021a, 0x00000209, 0x000500c4, 0x00000024, 0x0000021c, 0x0000021b,
    0x00000089, 0x000500c5, 0x00000024, 0x0000021d, 0x00000212, 0x0000021c, 0x0004003d, 0x00000024,
    0x0000021e, 0x000001e8, 0x000500c7, 0x00000024, 0x0000021f, 0x0000021e, 0x00000209, 0x0004003d,
    0x00000024, 0x00000220, 0x00000130, 0x000500c7, 0x00000024, 0x00000221, 0x00000220, 0x00000209,
    0x00050084, 0x00000024, 0x00000222, 0x0000021f, 0x00000221, 0x00050080, 0x00000024, 0x00000223,
    0x00000222, 0x0000020f, 0x00050086, 0x00000024, 0x00000224, 0x00000223, 0x00000209, 0x000500c5,
    0x00000024, 0x00000225, 0x0000021d, 0x00000224, 0x0003003e, 0x00000130, 0x00000225, 0x000200f9,
    0x0000013c, 0x000200f8, 0x0000013c, 0x0004003d, 0x00000007, 0x00000228, 0x000000c1, 0x0003003e,
    0x00000227, 0x00000228, 0x0004003d, 0x00000007, 0x0000022a, 0x000000c4, 0x0003003e, 0x00000229,
    0x0000022a, 0x0004003d, 0x00000007, 0x0000022c, 0x000000b2, 0x0003003e, 0x0000022b, 0x0000022c,
    0x00070039, 0x00000010, 0x0000022d, 0x00000015, 0x00000227, 0x00000229, 0x0000022b, 0x0003003e,
    0x00000226, 0x0000022d, 0x0004003d, 0x00000007, 0x00000230, 0x000000c4, 0x0003003e, 0x0000022f,
    0x00000230, 0x0004003d, 0x00000007, 0x00000232, 0x000000bb, 0x0003003e, 0x00000231, 0x00000232,
    0x0004003d, 0x00000007, 0x00000234, 0x000000b2, 0x0003003e, 0x00000233, 0x00000234, 0x00070039,
    0x00000010, 0x00000235, 0x00000015, 0x0000022f, 0x00000231, 0x00000233, 0x0003003e, 0x0000022e,
    0x00000235, 0x0004003d, 0x00000007, 0x00000238, 0x000000bb, 0x0003003e, 0x00000237, 0x00000238,
    0x0004003d, 0x00000007, 0x0000023a, 0x000000c1, 0x0003003e, 0x00000239, 0x0000023a, 0x0004003d,
    0x00000007, 0x0000023c, 0x000000b2, 0x0003003e, 0x0000023b, 0x0000023c, 0x00070039, 0x00000010,
    0x0000023d, 0x00000015, 0x00000237, 0x00000239, 0x0000023b, 0x0003003e, 0x00000236, 0x0000023d,
    0x0004003d, 0x00000010, 0x0000023f, 0x00000226, 0x0004003d, 0x00000006, 0x00000240, 0x0000011e,
    0x00060041, 0x0000012d, 0x00000241, 0x00000129, 0x000000f2, 0x00000240, 0x0004003d, 0x00000006,
    0x00000242, 0x00000241, 0x00040072, 0x00000010, 0x00000243, 0x00000242, 0x00050084, 0x00000010,
    0x00000244, 0x0000023f, 0x00000243, 0x0004003d, 0x00000010, 0x00000245, 0x0000022e, 0x0004003d,
    0x00000006, 0x00000246, 0x0000011e, 0x00050080, 0x00000006, 0x00000247, 0x00000246, 0x00000109,
    0x00060041, 0x0000012d, 0x00000248, 0x00000129, 0x000000f2, 0x00000247, 0x0004003d, 0x00000006,
    0x00000249, 0x00000248, 0x00040072, 0x00000010, 0x0000024a, 0x00000249, 0x00050084, 0x00000010,
    0x0000024b, 0x00000245, 0x0000024a, 0x00050080, 0x00000010, 0x0000024c, 0x00000244, 0x0000024b,
    0x0004003d, 0x00000010, 0x0000024d, 0x00000236, 0x0004003d, 0x00000006, 0x0000024e, 0x0000011e,
    0x00050080, 0x00000006, 0x0000024f, 0x0000024e, 0x0000003c, 0x00060041, 0x0000012d, 0x00000250,
    0x00000129, 0x000000f2, 0x0000024f, 0x0004003d, 0x00000006, 0x00000251, 0x00000250, 0x00040072,
    0x00000010, 0x00000252, 0x00000251, 0x00050084, 0x00000010, 0x00000253, 0x0000024d, 0x00000252,
    0x00050080, 0x00000010, 0x00000254, 0x0000024c, 0x00000253, 0x0003003e, 0x0000023e, 0x00000254,
    0x0004003d, 0x00000010, 0x00000255, 0x0000023e, 0x000500b1, 0x00000009, 0x00000256, 0x00000255,
    0x00000191, 0x000300f7, 0x00000258, 0x00000000, 0x000400fa, 0x00000256, 0x00000257, 0x00000258,
    0x000200f8, 0x00000257, 0x0003003e, 0x0000023e, 0x00000191, 0x000200f9, 0x00000258, 0x000200f8,
    0x00000258, 0x0004003d, 0x00000006, 0x0000025a, 0x00000125, 0x000500c7, 0x00000006, 0x0000025b,
    0x0000025a, 0x00000109, 0x000500ab, 0x00000009, 0x0000025c, 0x0000025b, 0x000000f2, 0x000600a9,
    0x00000006, 0x0000025e, 0x0000025c, 0x0000025d, 0x00000089, 0x0003003e, 0x00000259, 0x0000025e,
    0x0003003e, 0x0000025f, 0x000000f2, 0x000200f9, 0x00000260, 0x000200f8, 0x00000260, 0x000400f6,
    0x00000262, 0x00000263, 0x00000000, 0x000200f9, 0x00000264, 0x000200f8, 0x00000264, 0x0004003d,
    0x00000006, 0x00000265, 0x0000025f, 0x0004003d, 0x00000006, 0x00000266, 0x00000259, 0x000500b1,
    0x00000009, 0x00000267, 0x00000265, 0x00000266, 0x000400fa, 0x00000267, 0x00000261, 0x00000262,
    0x000200f8, 0x00000261, 0x0004003d, 0x00000006, 0x0000026c, 0x0000025f, 0x0004003d, 0x00000010,
    0x0000026d, 0x00000226, 0x0004003d, 0x00000006, 0x0000026e, 0x0000011e, 0x00050080, 0x00000006,
    0x0000026f, 0x0000026e, 0x0000013f, 0x0004003d, 0x00000006, 0x00000270, 0x0000025f, 0x00050080,
    0x00000006, 0x00000271, 0x0000026f, 0x00000270, 0x00060041, 0x0000012d, 0x00000272, 0x00000129,
    0x000000f2, 0x00000271, 0x0004003d, 0x00000006, 0x00000273, 0x00000272, 0x00040072, 0x00000010,
    0x00000274, 0x00000273, 0x00050084, 0x00000010, 0x00000275, 0x0000026d, 0x00000274, 0x0004003d,
    0x00000010, 0x00000276, 0x0000022e, 0x0004003d, 0x00000006, 0x00000277, 0x0000011e, 0x00050080,
    0x00000006, 0x00000278, 0x00000277, 0x0000003a, 0x0004003d, 0x00000006, 0x00000279, 0x0000025f,
    0x00050080, 0x00000006, 0x0000027a, 0x00000278, 0x00000279, 0x00060041, 0x0000012d, 0x0000027b,
    0x00000129, 0x000000f2, 0x0000027a, 0x0004003d, 0x00000006, 0x0000027c, 0x0000027b, 0x00040072,
    0x00000010, 0x0000027d, 0x0000027c, 0x00050084, 0x00000010, 0x0000027e, 0x00000276, 0x0000027d,
    0x00050080, 0x00000010, 0x0000027f, 0x00000275, 0x0000027e, 0x0004003d, 0x00000010, 0x00000280,
    0x00000236, 0x0004003d, 0x00000006, 0x00000281, 0x0000011e, 0x00050080, 0x00000006, 0x00000283,
    0x00000281, 0x00000282, 0x0004003d, 0x00000006, 0x00000284, 0x0000025f, 0x00050080, 0x00000006,
    0x00000285, 0x00000283, 0x00000284, 0x00060041, 0x0000012d, 0x00000286, 0x00000129, 0x000000f2,
    0x00000285, 0x0004003d, 0x00000006, 0x00000287, 0x00000286, 0x00040072, 0x00000010, 0x00000288,
    0x00000287, 0x00050084, 0x00000010, 0x00000289, 0x00000280, 0x00000288, 0x00050080, 0x00000010,
    0x0000028a, 0x0000027f, 0x00000289, 0x0003003e, 0x0000028b, 0x0000028a, 0x0004003d, 0x00000010,
    0x0000028d, 0x0000023e, 0x0003003e, 0x0000028c, 0x0000028d, 0x00060039, 0x00000010, 0x0000028e,
    0x0000001b, 0x0000028b, 0x0000028c, 0x00050041, 0x00000017, 0x0000028f, 0x0000026b, 0x0000026c,
    0x0003003e, 0x0000028f, 0x0000028e, 0x000200f9, 0x00000263, 0x000200f8, 0x00000263, 0x0004003d,
    0x00000006, 0x00000290, 0x0000025f, 0x00050080, 0x00000006, 0x00000291, 0x00000290, 0x00000109,
    0x0003003e, 0x0000025f, 0x00000291, 0x000200f9, 0x00000260, 0x000200f8, 0x00000262, 0x0003003e,
    0x00000292, 0x00000293, 0x0004003d, 0x00000006, 0x00000294, 0x00000125, 0x000500c7, 0x00000006,
    0x00000295, 0x00000294, 0x00000109, 0x000500ab, 0x00000009, 0x00000296, 0x00000295, 0x000000f2,
    0x000300f7, 0x00000298, 0x00000000, 0x000400fa, 0x00000296, 0x00000297, 0x00000298, 0x000200f8,
    0x00000297, 0x0004003d, 0x00000006, 0x0000029a, 0x0000011e, 0x00050080, 0x00000006, 0x0000029c,
    0x0000029a, 0x0000029b, 0x00060041, 0x0000012d, 0x0000029d, 0x00000129, 0x000000f2, 0x0000029c,
    0x0004003d, 0x00000006, 0x0000029e, 0x0000029d, 0x00040072, 0x00000010, 0x0000029f, 0x0000029e,
    0x0003003e, 0x00000299, 0x0000029f, 0x00050041, 0x00000017, 0x000002a1, 0x0000026b, 0x00000089,
    0x0004003d, 0x00000010, 0x000002a2, 0x000002a1, 0x00050082, 0x00000010, 0x000002a4, 0x000002a2,
    0x000002a3, 0x0003003e, 0x000002a0, 0x000002a4, 0x00050041, 0x00000017, 0x000002a7, 0x0000026b,
    0x000002a6, 0x0004003d, 0x00000010, 0x000002a8, 0x000002a7, 0x00050082, 0x00000010, 0x000002a9,
    0x000002a8, 0x000002a3, 0x0003003e, 0x000002a5, 0x000002a9, 0x00050041, 0x00000017, 0x000002ac,
    0x0000026b, 0x000002ab, 0x0004003d, 0x00000010, 0x000002ad, 0x000002ac, 0x0003003e, 0x000002aa,
    0x000002ad, 0x0004003d, 0x00000006, 0x000002af, 0x0000011e, 0x00050080, 0x00000006, 0x000002b1,
    0x000002af, 0x000002b0, 0x00060041, 0x0000012d, 0x000002b2, 0x00000129, 0x000000f2, 0x000002b1,
    0x0004003d, 0x00000006, 0x000002b3, 0x000002b2, 0x00040072, 0x00000010, 0x000002b4, 0x000002b3,
    0x0003003e, 0x000002ae, 0x000002b4, 0x00050041, 0x00000017, 0x000002b6, 0x0000026b, 0x00000089,
    0x0004003d, 0x00000010, 0x000002b7, 0x000002b6, 0x0004003d, 0x00000006, 0x000002b8, 0x0000011e,
    0x00050080, 0x00000006, 0x000002ba, 0x000002b8, 0x000002b9, 0x00060041, 0x0000012d, 0x000002bb,
    0x00000129, 0x000000f2, 0x000002ba, 0x0004003d, 0x00000006, 0x000002bc, 0x000002bb, 0x00040072,
    0x00000010, 0x000002bd, 0x000002bc, 0x00050082, 0x00000010, 0x000002be, 0x000002b7, 0x000002bd,
    0x00050084, 0x00000010, 0x000002c0, 0x000002be, 0x000002bf, 0x00050082, 0x00000010, 0x000002c1,
    0x000002c0, 0x000002a3, 0x0003003e, 0x000002b5, 0x000002c1, 0x00050041, 0x00000017, 0x000002c3,
    0x0000026b, 0x000002a6, 0x0004003d, 0x00000010, 0x000002c4, 0x000002c3, 0x0004003d, 0x00000006,
    0x000002c5, 0x0000011e, 0x00050080, 0x00000006, 0x000002c7, 0x000002c5, 0x000002c6, 0x00060041,
    0x0000012d, 0x000002c8, 0x00000129, 0x000000f2, 0x000002c7, 0x0004003d, 0x00000006, 0x000002c9,
    0x000002c8, 0x00040072, 0x00000010, 0x000002ca, 0x000002c9, 0x00050082, 0x00000010, 0x000002cb,
    0x000002c4, 0x000002ca, 0x00050084, 0x00000010, 0x000002cc, 0x000002cb, 0x000002bf, 0x00050082,
    0x00000010, 0x000002cd, 0x000002cc, 0x000002a3, 0x0003003e, 0x000002c2, 0x000002cd, 0x0004003d,
    0x00000010, 0x000002ce, 0x000002b5, 0x000500c3, 0x00000010, 0x000002cf, 0x000002ce, 0x0000013f,
    0x000500af, 0x00000009, 0x000002d0, 0x000002cf, 0x00000191, 0x000300f7, 0x000002d2, 0x00000000,
    0x000400fa, 0x000002d0, 0x000002d1, 0x000002d2, 0x000200f8, 0x000002d1, 0x0004003d, 0x00000010,
    0x000002d3, 0x000002b5, 0x000500c3, 0x00000010, 0x000002d4, 0x000002d3, 0x0000013f, 0x00050080,
    0x00000010, 0x000002d6, 0x000002d4, 0x000002d5, 0x0004003d, 0x00000010, 0x000002d7, 0x00000299,
    0x000500b1, 0x00000009, 0x000002d8, 0x000002d6, 0x000002d7, 0x000200f9, 0x000002d2, 0x000200f8,
    0x000002d2, 0x000700f5, 0x00000009, 0x000002d9, 0x000002d0, 0x00000297, 0x000002d8, 0x000002d1,
    0x000300f7, 0x000002db, 0x00000000, 0x000400fa, 0x000002d9, 0x000002da, 0x000002db, 0x000200f8,
    0x000002da, 0x0004003d, 0x00000010, 0x000002dc, 0x000002c2, 0x000500c3, 0x00000010, 0x000002dd,
    0x000002dc, 0x0000013f, 0x000500af, 0x00000009, 0x000002de, 0x000002dd, 0x00000191, 0x000200f9,
    0x000002db, 0x000200f8, 0x000002db, 0x000700f5, 0x00000009, 0x000002df, 0x000002d9, 0x000002d2,
    0x000002de, 0x000002da, 0x000300f7, 0x000002e1, 0x00000000, 0x000400fa, 0x000002df, 0x000002e0,
    0x000002e1, 0x000200f8, 0x000002e0, 0x0004003d, 0x00000010, 0x000002e2, 0x000002c2, 0x000500c3,
    0x00000010, 0x000002e3, 0x000002e2, 0x0000013f, 0x00050080, 0x00000010, 0x000002e4, 0x000002e3,
    0x000002d5, 0x0004003d, 0x00000010, 0x000002e5, 0x00000299, 0x000500b1, 0x00000009, 0x000002e6,
    0x000002e4, 0x000002e5, 0x000200f9, 0x000002e1, 0x000200f8, 0x000002e1, 0x000700f5, 0x00000009,
    0x000002e7, 0x000002df, 0x000002db, 0x000002e6, 0x000002e0, 0x000300f7, 0x000002e9, 0x00000000,
    0x000400fa, 0x000002e7, 0x000002e8, 0x000002e9, 0x000200f8, 0x000002e8, 0x0004003d, 0x00000010,
    0x000002ea, 0x000002b5, 0x0003003e, 0x000002a0, 0x000002ea, 0x0004003d, 0x00000010, 0x000002eb,
    0x000002c2, 0x0003003e, 0x000002a5, 0x000002eb, 0x0004003d, 0x00000010, 0x000002ec, 0x00000299,
    0x0004003d, 0x00000010, 0x000002ed, 0x00000299, 0x00050084, 0x00000010, 0x000002ee, 0x000002ec,
    0x000002ed, 0x0004003d, 0x00000010, 0x000002ef, 0x000002ae, 0x00050080, 0x00000010, 0x000002f0,
    0x000002ef, 0x000002ee, 0x0003003e, 0x000002ae, 0x000002f0, 0x000200f9, 0x000002e9, 0x000200f8,
    0x000002e9, 0x0004003d, 0x00000010, 0x000002f2, 0x000002a0, 0x000500c3, 0x00000010, 0x000002f3,
    0x000002f2, 0x0000013f, 0x0003003e, 0x000002f1, 0x000002f3, 0x0004003d, 0x00000010, 0x000002f5,
    0x000002a0, 0x000500c7, 0x00000010, 0x000002f7, 0x000002f5, 0x000002f6, 0x0003003e, 0x000002f4,
    0x000002f7, 0x0004003d, 0x00000010, 0x000002f9, 0x000002a5, 0x000500c3, 0x00000010, 0x000002fa,
    0x000002f9, 0x0000013f, 0x0003003e, 0x000002f8, 0x000002fa, 0x0004003d, 0x00000010, 0x000002fc,
    0x000002a5, 0x000500c7, 0x00000010, 0x000002fd, 0x000002fc, 0x000002f6, 0x0003003e, 0x000002fb,
    0x000002fd, 0x0003003e, 0x00000292, 0x00000050, 0x0003003e, 0x000002fe, 0x000000f2, 0x000200f9,
    0x000002ff, 0x000200f8, 0x000002ff, 0x000400f6, 0x00000301, 0x00000302, 0x00000000, 0x000200f9,
    0x00000303, 0x000200f8, 0x00000303, 0x0004003d, 0x00000006, 0x00000304, 0x000002fe, 0x000500b1,
    0x00000009, 0x00000305, 0x00000304, 0x0000003a, 0x000400fa, 0x00000305, 0x00000300, 0x00000301,
    0x000200f8, 0x00000300, 0x0004003d, 0x00000006, 0x00000307, 0x000002fe, 0x000500c7, 0x00000006,
    0x00000308, 0x00000307, 0x0000012b, 0x00040072, 0x00000010, 0x00000309, 0x00000308, 0x0003003e,
    0x00000306, 0x00000309, 0x0004003d, 0x00000006, 0x0000030b, 0x000002fe, 0x000500c3, 0x00000006,
    0x0000030c, 0x0000030b, 0x0000003c, 0x00040072, 0x00000010, 0x0000030d, 0x0000030c, 0x0003003e,
    0x0000030a, 0x0000030d, 0x0004003d, 0x00000010, 0x0000030f, 0x000002f1, 0x00050082, 0x00000010,
    0x00000310, 0x0000030f, 0x00000191, 0x0004003d, 0x00000010, 0x00000311, 0x00000306, 0x00050080,
    0x00000010, 0x00000312, 0x00000310, 0x00000311, 0x0003003e, 0x0000030e, 0x00000312, 0x0004003d,
    0x00000010, 0x00000314, 0x000002f8, 0x00050082, 0x00000010, 0x00000315, 0x00000314, 0x00000191,
    0x0004003d, 0x00000010, 0x00000316, 0x0000030a, 0x00050080, 0x00000010, 0x00000317, 0x00000315,
    0x00000316, 0x0003003e, 0x00000313, 0x00000317, 0x0004003d, 0x00000010, 0x00000319, 0x00000306,
    0x000500aa, 0x00000009, 0x0000031a, 0x00000319, 0x00000050, 0x000300f7, 0x0000031d, 0x00000000,
    0x000400fa, 0x0000031a, 0x0000031c, 0x00000320, 0x000200f8, 0x0000031c, 0x0004003d, 0x00000010,
    0x0000031e, 0x000002f4, 0x00050082, 0x00000010, 0x0000031f, 0x000001c9, 0x0000031e, 0x0003003e,
    0x0000031b, 0x0000031f, 0x000200f9, 0x0000031d, 0x000200f8, 0x00000320, 0x0004003d, 0x00000010,
    0x00000321, 0x00000306, 0x000500aa, 0x00000009, 0x00000323, 0x00000321, 0x00000322, 0x0004003d,
    0x00000010, 0x00000324, 0x000002f4, 0x000600a9, 0x00000010, 0x00000325, 0x00000323, 0x00000324,
    0x000001c9, 0x0003003e, 0x0000031b, 0x00000325, 0x000200f9, 0x0000031d, 0x000200f8, 0x0000031d,
    0x0004003d, 0x00000010, 0x00000326, 0x0000031b, 0x0004003d, 0x00000010, 0x00000327, 0x0000030a,
    0x000500aa, 0x00000009, 0x00000328, 0x00000327, 0x00000050, 0x000300f7, 0x0000032b, 0x00000000,
    0x000400fa, 0x00000328, 0x0000032a, 0x0000032e, 0x000200f8, 0x0000032a, 0x0004003d, 0x00000010,
    0x0000032c, 0x000002fb, 0x00050082, 0x00000010, 0x0000032d, 0x000001c9, 0x0000032c, 0x0003003e,
    0x00000329, 0x0000032d, 0x000200f9, 0x0000032b, 0x000200f8, 0x0000032e, 0x0004003d, 0x00000010,
    0x0000032f, 0x0000030a, 0x000500aa, 0x00000009, 0x00000330, 0x0000032f, 0x00000322, 0x0004003d,
    0x00000010, 0x00000331, 0x000002fb, 0x000600a9, 0x00000010, 0x00000332, 0x00000330, 0x00000331,
    0x000001c9, 0x0003003e, 0x00000329, 0x00000332, 0x000200f9, 0x0000032b, 0x000200f8, 0x0000032b,
    0x0004003d, 0x00000010, 0x00000333, 0x00000329, 0x00050084, 0x00000010, 0x00000334, 0x00000326,
    0x00000333, 0x0003003e, 0x00000318, 0x00000334, 0x0004003d, 0x00000010, 0x00000335, 0x0000030e,
    0x000500b1, 0x00000009, 0x00000336, 0x00000335, 0x00000050, 0x0004003d, 0x00000010, 0x00000337,
    0x00000313, 0x000500b1, 0x00000009, 0x00000338, 0x00000337, 0x00000050, 0x000500a6, 0x00000009,
    0x00000339, 0x00000336, 0x00000338, 0x0004003d, 0x00000010, 0x0000033a, 0x0000030e, 0x0004003d,
    0x00000010, 0x0000033b, 0x00000299, 0x000500af, 0x00000009, 0x0000033c, 0x0000033a, 0x0000033b,
    0x000500a6, 0x00000009, 0x0000033d, 0x00000339, 0x0000033c, 0x0004003d, 0x00000010, 0x0000033e,
    0x00000313, 0x0004003d, 0x00000010, 0x0000033f, 0x00000299, 0x000500af, 0x00000009, 0x00000340,
    0x0000033e, 0x0000033f, 0x000500a6, 0x00000009, 0x00000341, 0x0000033d, 0x00000340, 0x000400a8,
    0x00000009, 0x00000342, 0x00000341, 0x000300f7, 0x00000344, 0x00000000, 0x000400fa, 0x00000342,
    0x00000343, 0x00000344, 0x000200f8, 0x00000343, 0x0004003d, 0x00000010, 0x00000345, 0x000002aa,
    0x0004003d, 0x00000010, 0x0000034a, 0x000002ae, 0x0004003d, 0x00000010, 0x0000034b, 0x00000313,
    0x0004003d, 0x00000010, 0x0000034c, 0x00000299, 0x00050084, 0x00000010, 0x0000034d, 0x0000034b,
    0x0000034c, 0x00050080, 0x00000010, 0x0000034e, 0x0000034a, 0x0000034d, 0x0004003d, 0x00000010,
    0x0000034f, 0x0000030e, 0x00050080, 0x00000010, 0x00000350, 0x0000034e, 0x0000034f, 0x00040072,
    0x00000006, 0x00000351, 0x00000350, 0x0004007c, 0x00000024, 0x00000352, 0x00000351, 0x00060041,
    0x000001fc, 0x00000353, 0x00000349, 0x000000f2, 0x00000352, 0x0004003d, 0x00000024, 0x00000354,
    0x00000353, 0x00040071, 0x00000092, 0x00000355, 0x00000354, 0x0004007c, 0x00000010, 0x00000356,
    0x00000355, 0x000500b3, 0x00000009, 0x00000357, 0x00000345, 0x00000356, 0x000200f9, 0x00000344,
    0x000200f8, 0x00000344, 0x000700f5, 0x00000009, 0x00000358, 0x00000341, 0x0000032b, 0x00000357,
    0x00000343, 0x000300f7, 0x0000035a, 0x00000000, 0x000400fa, 0x00000358, 0x00000359, 0x0000035a,
    0x000200f8, 0x00000359, 0x0004003d, 0x00000010, 0x0000035b, 0x00000318, 0x0004003d, 0x00000010,
    0x0000035c, 0x00000292, 0x00050080, 0x00000010, 0x0000035d, 0x0000035c, 0x0000035b, 0x0003003e,
    0x00000292, 0x0000035d, 0x000200f9, 0x0000035a, 0x000200f8, 0x0000035a, 0x000200f9, 0x00000302,
    0x000200f8, 0x00000302, 0x0004003d, 0x00000006, 0x0000035e, 0x000002fe, 0x00050080, 0x00000006,
    0x0000035f, 0x0000035e, 0x00000109, 0x0003003e, 0x000002fe, 0x0000035f, 0x000200f9, 0x000002ff,
    0x000200f8, 0x00000301, 0x0004003d, 0x00000010, 0x00000360, 0x00000292, 0x00050084, 0x00000010,
    0x00000361, 0x00000360, 0x00000293, 0x00050080, 0x00000010, 0x00000363, 0x00000361, 0x00000362,
    0x00050087, 0x00000010, 0x00000365, 0x00000363, 0x00000364, 0x0003003e, 0x00000292, 0x00000365,
    0x000200f9, 0x00000298, 0x000200f8, 0x00000298, 0x0003003e, 0x00000366, 0x00000050, 0x0004003d,
    0x00000006, 0x00000367, 0x00000125, 0x000500c7, 0x00000006, 0x00000368, 0x00000367, 0x0000003c,
    0x000500ab, 0x00000009, 0x00000369, 0x00000368, 0x000000f2, 0x000300f7, 0x0000036b, 0x00000000,
    0x000400fa, 0x00000369, 0x0000036a, 0x0000036b, 0x000200f8, 0x0000036a, 0x0004003d, 0x00000006,
    0x0000036f, 0x00000117, 0x00040072, 0x00000010, 0x00000370, 0x0000036f, 0x00050082, 0x00000010,
    0x00000371, 0x0000036e, 0x00000370, 0x0003003e, 0x00000372, 0x0000036d, 0x0003003e, 0x00000373,
    0x00000371, 0x00060039, 0x00000010, 0x00000374, 0x0000001b, 0x00000372, 0x00000373, 0x0003003e,
    0x0000036c, 0x00000374, 0x0004003d, 0x00000006, 0x00000376, 0x0000011e, 0x00050080, 0x00000006,
    0x00000378, 0x00000376, 0x00000377, 0x00060041, 0x0000012d, 0x00000379, 0x00000129, 0x000000f2,
    0x00000378, 0x0004003d, 0x00000006, 0x0000037a, 0x00000379, 0x00040072, 0x00000010, 0x0000037b,
    0x0000037a, 0x0003003e, 0x00000375, 0x0000037b, 0x0004003d, 0x00000006, 0x0000037d, 0x0000011e,
    0x00050080, 0x00000006, 0x0000037f, 0x0000037d, 0x0000037e, 0x00060041, 0x0000012d, 0x00000380,
    0x00000129, 0x000000f2, 0x0000037f, 0x0004003d, 0x00000006, 0x00000381, 0x00000380, 0x00040072,
    0x00000010, 0x00000382, 0x00000381, 0x0003003e, 0x0000037c, 0x00000382, 0x0004003d, 0x00000010,
    0x00000383, 0x0000036c, 0x0004003d, 0x00000010, 0x00000384, 0x00000375, 0x000500b3, 0x00000009,
    0x00000385, 0x00000383, 0x00000384, 0x000300f7, 0x00000388, 0x00000000, 0x000400fa, 0x00000385,
    0x00000387, 0x00000389, 0x000200f8, 0x00000387, 0x0003003e, 0x00000386, 0x00000050, 0x000200f9,
    0x00000388, 0x000200f8, 0x00000389, 0x0004003d, 0x00000010, 0x0000038a, 0x0000036c, 0x0004003d,
    0x00000010, 0x0000038b, 0x0000037c, 0x000500af, 0x00000009, 0x0000038c, 0x0000038a, 0x0000038b,
    0x000300f7, 0x0000038f, 0x00000000, 0x000400fa, 0x0000038c, 0x0000038e, 0x00000390, 0x000200f8,
    0x0000038e, 0x0003003e, 0x0000038d, 0x00000293, 0x000200f9, 0x0000038f, 0x000200f8, 0x00000390,
    0x0004003d, 0x00000010, 0x00000391, 0x0000036c, 0x0004003d, 0x00000010, 0x00000392, 0x00000375,
    0x00050082, 0x00000010, 0x00000393, 0x00000391, 0x00000392, 0x00050084, 0x00000010, 0x00000394,
    0x00000393, 0x00000293, 0x0004003d, 0x00000010, 0x00000395, 0x0000037c, 0x0004003d, 0x00000010,
    0x00000396, 0x00000375, 0x00050082, 0x00000010, 0x00000397, 0x00000395, 0x00000396, 0x00050087,
    0x00000010, 0x00000398, 0x00000394, 0x00000397, 0x0003003e, 0x0000038d, 0x00000398, 0x000200f9,
    0x0000038f, 0x000200f8, 0x0000038f, 0x0004003d, 0x00000010, 0x00000399, 0x0000038d, 0x0003003e,
    0x00000386, 0x00000399, 0x000200f9, 0x00000388, 0x000200f8, 0x00000388, 0x0004003d, 0x00000010,
    0x0000039a, 0x00000386, 0x0003003e, 0x00000366, 0x0000039a, 0x000200f9, 0x0000036b, 0x000200f8,
    0x0000036b, 0x0004003d, 0x00000006, 0x0000039c, 0x00000125, 0x000500c3, 0x00000006, 0x0000039d,
    0x0000039c, 0x00000089, 0x0004007c, 0x00000024, 0x0000039e, 0x0000039d, 0x000500c7, 0x00000024,
    0x0000039f, 0x0000039e, 0x00000209, 0x0003003e, 0x0000039b, 0x0000039f, 0x0004003d, 0x00000006,
    0x000003a1, 0x0000011e, 0x00050080, 0x00000006, 0x000003a3, 0x000003a1, 0x000003a2, 0x00060041,
    0x0000012d, 0x000003a4, 0x00000129, 0x000000f2, 0x000003a3, 0x0004003d, 0x00000006, 0x000003a5,
    0x000003a4, 0x0004007c, 0x00000024, 0x000003a6, 0x000003a5, 0x0003003e, 0x000003a0, 0x000003a6,
    0x0003003e, 0x000003a7, 0x000000f2, 0x000200f9, 0x000003a8, 0x000200f8, 0x000003a8, 0x000400f6,
    0x000003aa, 0x000003ab, 0x00000000, 0x000200f9, 0x000003ac, 0x000200f8, 0x000003ac, 0x0004003d,
    0x00000006, 0x000003ad, 0x000003a7, 0x000500b1, 0x00000009, 0x000003ae, 0x000003ad, 0x0000012b,
    0x000400fa, 0x000003ae, 0x000003a9, 0x000003aa, 0x000200f8, 0x000003a9, 0x0004003d, 0x00000006,
    0x000003b0, 0x000003a7, 0x00050084, 0x00000006, 0x000003b1, 0x00000089, 0x000003b0, 0x00050082,
    0x00000006, 0x000003b2, 0x0000003a, 0x000003b1, 0x0003003e, 0x000003af, 0x000003b2, 0x0004003d,
    0x00000024, 0x000003b4, 0x00000130, 0x0004003d, 0x00000006, 0x000003b5, 0x000003af, 0x0004007c,
    0x00000024, 0x000003b6, 0x000003b5, 0x000500c2, 0x00000024, 0x000003b7, 0x000003b4, 0x000003b6,
    0x000500c7, 0x00000024, 0x000003b8, 0x000003b7, 0x00000209, 0x00040071, 0x00000092, 0x000003b9,
    0x000003b8, 0x0004007c, 0x00000010, 0x000003ba, 0x000003b9, 0x0003003e, 0x000003b3, 0x000003ba,
    0x0004003d, 0x00000006, 0x000003bc, 0x000003a7, 0x00050041, 0x00000017, 0x000003bd, 0x0000026b,
    0x000003bc, 0x0004003d, 0x00000010, 0x000003be, 0x000003bd, 0x00050041, 0x00000017, 0x000003bf,
    0x0000026b, 0x0000011a, 0x0004003d, 0x00000010, 0x000003c0, 0x000003bf, 0x0004003d, 0x00000010,
    0x000003c1, 0x00000292, 0x00050084, 0x00000010, 0x000003c2, 0x000003c0, 0x000003c1, 0x000500c3,
    0x00000010, 0x000003c3, 0x000003c2, 0x00000089, 0x00050080, 0x00000010, 0x000003c4, 0x000003be,
    0x000003c3, 0x0003003e, 0x000003bb, 0x000003c4, 0x0004003d, 0x00000006, 0x000003c6, 0x000003a7,
    0x00050080, 0x00000006, 0x000003c7, 0x0000012b, 0x000003c6, 0x00050041, 0x00000017, 0x000003c8,
    0x0000026b, 0x000003c7, 0x0004003d, 0x00000010, 0x000003c9, 0x000003c8, 0x00050041, 0x00000017,
    0x000003cb, 0x0000026b, 0x000003ca, 0x0004003d, 0x00000010, 0x000003cc, 0x000003cb, 0x0004003d,
    0x00000010, 0x000003cd, 0x00000292, 0x00050084, 0x00000010, 0x000003ce, 0x000003cc, 0x000003cd,
    0x000500c3, 0x00000010, 0x000003cf, 0x000003ce, 0x00000089, 0x00050080, 0x00000010, 0x000003d0,
    0x000003c9, 0x000003cf, 0x0003003e, 0x000003c5, 0x000003d0, 0x0004003d, 0x00000010, 0x000003d2,
    0x000003b3, 0x0004003d, 0x00000010, 0x000003d3, 0x000003bb, 0x00050084, 0x00000010, 0x000003d4,
    0x000003d2, 0x000003d3, 0x00050080, 0x00000010, 0x000003d6, 0x000003d4, 0x000003d5, 0x000500c3,
    0x00000010, 0x000003d7, 0x000003d6, 0x00000089, 0x0004003d, 0x00000010, 0x000003d8, 0x000003c5,
    0x00050080, 0x00000010, 0x000003d9, 0x000003d8, 0x000002a3, 0x000500c3, 0x00000010, 0x000003da,
    0x000003d9, 0x0000013f, 0x00050080, 0x00000010, 0x000003db, 0x000003d7, 0x000003da, 0x0003003e,
    0x000003d1, 0x000003db, 0x0004003d, 0x00000010, 0x000003dc, 0x000003d1, 0x000500ad, 0x00000009,
    0x000003de, 0x000003dc, 0x000003dd, 0x000300f7, 0x000003e0, 0x00000000, 0x000400fa, 0x000003de,
    0x000003df, 0x000003e0, 0x000200f8, 0x000003df, 0x0003003e, 0x000003d1, 0x000003dd, 0x000200f9,
    0x000003e0, 0x000200f8, 0x000003e0, 0x0004003d, 0x00000006, 0x000003e1, 0x00000125, 0x000500c7,
    0x00000006, 0x000003e2, 0x000003e1, 0x0000003c, 0x000500ab, 0x00000009, 0x000003e3, 0x000003e2,
    0x000000f2, 0x000300f7, 0x000003e5, 0x00000000, 0x000400fa, 0x000003e3, 0x000003e4, 0x000003e5,
    0x000200f8, 0x000003e4, 0x0004003d, 0x00000010, 0x000003e6, 0x000003d1, 0x0004003d, 0x00000010,
    0x000003e7, 0x00000366, 0x00050082, 0x00000010, 0x000003e8, 0x00000293, 0x000003e7, 0x00050084,
    0x00000010, 0x000003e9, 0x000003e6, 0x000003e8, 0x0004003d, 0x00000024, 0x000003ea, 0x000003a0,
    0x0004003d, 0x00000006, 0x000003eb, 0x000003af, 0x0004007c, 0x00000024, 0x000003ec, 0x000003eb,
    0x000500c2, 0x00000024, 0x000003ed, 0x000003ea, 0x000003ec, 0x000500c7, 0x00000024, 0x000003ee,
    0x000003ed, 0x00000209, 0x00040071, 0x00000092, 0x000003ef, 0x000003ee, 0x0004007c, 0x00000010,
    0x000003f0, 0x000003ef, 0x0004003d, 0x00000010, 0x000003f1, 0x00000366, 0x00050084, 0x00000010,
    0x000003f2, 0x000003f0, 0x000003f1, 0x00050080, 0x00000010, 0x000003f3, 0x000003e9, 0x000003f2,
    0x00050080, 0x00000010, 0x000003f4, 0x000003f3, 0x000003d5, 0x000500c3, 0x00000010, 0x000003f5,
    0x000003f4, 0x00000089, 0x0003003e, 0x000003d1, 0x000003f5, 0x000200f9, 0x000003e5, 0x000200f8,
    0x000003e5, 0x0004003d, 0x00000006, 0x000003f9, 0x000003a7, 0x0004003d, 0x00000010, 0x000003fa,
    0x000003d1, 0x00040072, 0x00000006, 0x000003fb, 0x000003fa, 0x0004007c, 0x00000024, 0x000003fc,
    0x000003fb, 0x00050041, 0x000000ff, 0x000003fd, 0x000003f8, 0x000003f9, 0x0003003e, 0x000003fd,
    0x000003fc, 0x000200f9, 0x000003ab, 0x000200f8, 0x000003ab, 0x0004003d, 0x00000006, 0x000003fe,
    0x000003a7, 0x00050080, 0x00000006, 0x000003ff, 0x000003fe, 0x00000109, 0x0003003e, 0x000003a7,
    0x000003ff, 0x000200f9, 0x000003a8, 0x000200f8, 0x000003aa, 0x0004003d, 0x00000006, 0x00000402,
    0x00000117, 0x0004006f, 0x000000b3, 0x00000403, 0x00000402, 0x00050088, 0x000000b3, 0x00000405,
    0x00000403, 0x00000404, 0x0003003e, 0x00000401, 0x00000405, 0x0004003d, 0x000003f6, 0x00000407,
    0x000003f8, 0x0004003d, 0x00000024, 0x00000408, 0x0000039b, 0x00060050, 0x000003f6, 0x00000409,
    0x00000408, 0x00000408, 0x00000408, 0x00050084, 0x000003f6, 0x0000040a, 0x00000407, 0x00000409,
    0x00060050, 0x000003f6, 0x0000040b, 0x0000020f, 0x0000020f, 0x0000020f, 0x00050080, 0x000003f6,
    0x0000040c, 0x0000040a, 0x0000040b, 0x00060050, 0x000003f6, 0x0000040d, 0x00000209, 0x00000209,
    0x00000209, 0x00050086, 0x000003f6, 0x0000040e, 0x0000040c, 0x0000040d, 0x0003003e, 0x00000406,
    0x0000040e, 0x0004003d, 0x000003f6, 0x00000411, 0x00000406, 0x00040070, 0x00000412, 0x00000413,
    0x00000411, 0x0004003d, 0x00000024, 0x00000414, 0x0000039b, 0x00040070, 0x000000b3, 0x00000415,
    0x00000414, 0x00050051, 0x000000b3, 0x00000416, 0x00000413, 0x00000000, 0x00050051, 0x000000b3,
    0x00000417, 0x00000413, 0x00000001, 0x00050051, 0x000000b3, 0x00000418, 0x00000413, 0x00000002,
    0x00070050, 0x000000b4, 0x00000419, 0x00000416, 0x00000417, 0x00000418, 0x00000415, 0x00070050,
    0x000000b4, 0x0000041b, 0x0000041a, 0x0000041a, 0x0000041a, 0x0000041a, 0x00050088, 0x000000b4,
    0x0000041c, 0x00000419, 0x0000041b, 0x0003003e, 0x00000410, 0x0000041c, 0x000100fd, 0x00010038,
    0x00050036, 0x00000009, 0x0000000e, 0x00000000, 0x0000000a, 0x00030037, 0x00000008, 0x0000000b,
    0x00030037, 0x00000008, 0x0000000c, 0x00030037, 0x00000008, 0x0000000d, 0x000200f8, 0x0000000f,
    0x0004003b, 0x00000017, 0x00000023, 0x00000007, 0x0004003b, 0x00000017, 0x0000002c, 0x00000007,
    0x0004003b, 0x00000017, 0x00000034, 0x00000007, 0x00050041, 0x0000001d, 0x00000026, 0x0000000c,
    0x00000025, 0x0004003d, 0x00000006, 0x00000027, 0x00000026, 0x00050041, 0x0000001d, 0x00000028,
    0x0000000b, 0x00000025, 0x0004003d, 0x00000006, 0x00000029, 0x00000028, 0x00050082, 0x00000006,
    0x0000002a, 0x00000027, 0x00000029, 0x00040072, 0x00000010, 0x0000002b, 0x0000002a, 0x0003003e,
    0x00000023, 0x0000002b, 0x00050041, 0x0000001d, 0x0000002e, 0x0000000c, 0x0000002d, 0x0004003d,
    0x00000006, 0x0000002f, 0x0000002e, 0x00050041, 0x0000001d, 0x00000030, 0x0000000b, 0x0000002d,
    0x0004003d, 0x00000006, 0x00000031, 0x00000030, 0x00050082, 0x00000006, 0x00000032, 0x0000002f,
    0x00000031, 0x00040072, 0x00000010, 0x00000033, 0x00000032, 0x0003003e, 0x0000002c, 0x00000033,
    0x0004003d, 0x00000010, 0x00000035, 0x00000023, 0x00050041, 0x0000001d, 0x00000037, 0x0000000d,
    0x0000002d, 0x0004003d, 0x00000006, 0x00000038, 0x00000037, 0x00050084, 0x00000006, 0x00000039,
    0x00000036, 0x00000038, 0x00050080, 0x00000006, 0x0000003b, 0x00000039, 0x0000003a, 0x00050041,
    0x0000001d, 0x0000003d, 0x0000000b, 0x0000002d, 0x0004003d, 0x00000006, 0x0000003e, 0x0000003d,
    0x00050084, 0x00000006, 0x0000003f, 0x0000003c, 0x0000003e, 0x00050082, 0x00000006, 0x00000040,
    0x0000003b, 0x0000003f, 0x00040072, 0x00000010, 0x00000041, 0x00000040, 0x00050084, 0x00000010,
    0x00000042, 0x00000035, 0x00000041, 0x0004003d, 0x00000010, 0x00000043, 0x0000002c, 0x00050041,
    0x0000001d, 0x00000044, 0x0000000d, 0x00000025, 0x0004003d, 0x00000006, 0x00000045, 0x00000044,
    0x00050084, 0x00000006, 0x00000046, 0x00000036, 0x00000045, 0x00050080, 0x00000006, 0x00000047,
    0x00000046, 0x0000003a, 0x00050041, 0x0000001d, 0x00000048, 0x0000000b, 0x00000025, 0x0004003d,
    0x00000006, 0x00000049, 0x00000048, 0x00050084, 0x00000006, 0x0000004a, 0x0000003c, 0x00000049,
    0x00050082, 0x00000006, 0x0000004b, 0x00000047, 0x0000004a, 0x00040072, 0x00000010, 0x0000004c,
    0x0000004b, 0x00050084, 0x00000010, 0x0000004d, 0x00000043, 0x0000004c, 0x00050082, 0x00000010,
    0x0000004e, 0x00000042, 0x0000004d, 0x0003003e, 0x00000034, 0x0000004e, 0x0004003d, 0x00000010,
    0x0000004f, 0x00000034, 0x000500ad, 0x00000009, 0x00000051, 0x0000004f, 0x00000050, 0x000400a8,
    0x00000009, 0x00000052, 0x00000051, 0x000300f7, 0x00000054, 0x00000000, 0x000400fa, 0x00000052,
    0x00000053, 0x00000054, 0x000200f8, 0x00000053, 0x0004003d, 0x00000010, 0x00000055, 0x00000034,
    0x000500aa, 0x00000009, 0x00000056, 0x00000055, 0x00000050, 0x000300f7, 0x00000058, 0x00000000,
    0x000400fa, 0x00000056, 0x00000057, 0x00000058, 0x000200f8, 0x00000057, 0x0004003d, 0x00000010,
    0x00000059, 0x0000002c, 0x000500ad, 0x00000009, 0x0000005a, 0x00000059, 0x00000050, 0x000400a8,
    0x00000009, 0x0000005b, 0x0000005a, 0x000300f7, 0x0000005d, 0x00000000, 0x000400fa, 0x0000005b,
    0x0000005c, 0x0000005d, 0x000200f8, 0x0000005c, 0x0004003d, 0x00000010, 0x0000005e, 0x0000002c,
    0x000500aa, 0x00000009, 0x0000005f, 0x0000005e, 0x00000050, 0x0004003d, 0x00000010, 0x00000060,
    0x00000023, 0x000500b1, 0x00000009, 0x00000061, 0x00000060, 0x00000050, 0x000500a7, 0x00000009,
    0x00000062, 0x0000005f, 0x00000061, 0x000200f9, 0x0000005d, 0x000200f8, 0x0000005d, 0x000700f5,
    0x00000009, 0x00000063, 0x0000005a, 0x00000057, 0x00000062, 0x0000005c, 0x000200f9, 0x00000058,
    0x000200f8, 0x00000058, 0x000700f5, 0x00000009, 0x00000064, 0x00000056, 0x00000053, 0x00000063,
    0x0000005d, 0x000200f9, 0x00000054, 0x000200f8, 0x00000054, 0x000700f5, 0x00000009, 0x00000065,
    0x00000051, 0x0000000f, 0x00000064, 0x00000058, 0x000200fe, 0x00000065, 0x00010038, 0x00050036,
    0x00000010, 0x00000015, 0x00000000, 0x00000011, 0x00030037, 0x00000008, 0x00000012, 0x00030037,
    0x00000008, 0x00000013, 0x00030037, 0x00000008, 0x00000014, 0x000200f8, 0x00000016, 0x00050041,
    0x0000001d, 0x00000068, 0x00000013, 0x00000025, 0x0004003d, 0x00000006, 0x00000069, 0x00000068,
    0x00050041, 0x0000001d, 0x0000006a, 0x00000012, 0x00000025, 0x0004003d, 0x00000006, 0x0000006b,
    0x0000006a, 0x00050082, 0x00000006, 0x0000006c, 0x00000069, 0x0000006b, 0x00040072, 0x00000010,
    0x0000006d, 0x0000006c, 0x00050041, 0x0000001d, 0x0000006e, 0x00000014, 0x0000002d, 0x0004003d,
    0x00000006, 0x0000006f, 0x0000006e, 0x00050084, 0x00000006, 0x00000070, 0x00000036, 0x0000006f,
    0x00050080, 0x00000006, 0x00000071, 0x00000070, 0x0000003a, 0x00050041, 0x0000001d, 0x00000072,
    0x00000012, 0x0000002d, 0x0004003d, 0x00000006, 0x00000073, 0x00000072, 0x00050084, 0x00000006,
    0x00000074, 0x0000003c, 0x00000073, 0x00050082, 0x00000006, 0x00000075, 0x00000071, 0x00000074,
    0x00040072, 0x00000010, 0x00000076, 0x00000075, 0x00050084, 0x00000010, 0x00000077, 0x0000006d,
    0x00000076, 0x00050041, 0x0000001d, 0x00000078, 0x00000013, 0x0000002d, 0x0004003d, 0x00000006,
    0x00000079, 0x00000078, 0x00050041, 0x0000001d, 0x0000007a, 0x00000012, 0x0000002d, 0x0004003d,
    0x00000006, 0x0000007b, 0x0000007a, 0x00050082, 0x00000006, 0x0000007c, 0x00000079, 0x0000007b,
    0x00040072, 0x00000010, 0x0000007d, 0x0000007c, 0x00050041, 0x0000001d, 0x0000007e, 0x00000014,
    0x00000025, 0x0004003d, 0x00000006, 0x0000007f, 0x0000007e, 0x00050084, 0x00000006, 0x00000080,
    0x00000036, 0x0000007f, 0x00050080, 0x00000006, 0x00000081, 0x00000080, 0x0000003a, 0x00050041,
    0x0000001d, 0x00000082, 0x00000012, 0x00000025, 0x0004003d, 0x00000006, 0x00000083, 0x00000082,
    0x00050084, 0x00000006, 0x00000084, 0x0000003c, 0x00000083, 0x00050082, 0x00000006, 0x00000085,
    0x00000081, 0x00000084, 0x00040072, 0x00000010, 0x00000086, 0x00000085, 0x00050084, 0x00000010,
    0x00000087, 0x0000007d, 0x00000086, 0x00050082, 0x00000010, 0x00000088, 0x00000077, 0x00000087,
    0x000500c3, 0x00000010, 0x0000008a, 0x00000088, 0x00000089, 0x000200fe, 0x0000008a, 0x00010038,
    0x00050036, 0x00000010, 0x0000001b, 0x00000000, 0x00000018, 0x00030037, 0x00000017, 0x00000019,
    0x00030037, 0x00000017, 0x0000001a, 0x000200f8, 0x0000001c, 0x0004003d, 0x00000010, 0x0000008d,
    0x00000019, 0x000500af, 0x00000009, 0x0000008e, 0x0000008d, 0x00000050, 0x000300f7, 0x00000090,
    0x00000000, 0x000400fa, 0x0000008e, 0x0000008f, 0x00000090, 0x000200f8, 0x0000008f, 0x0004003d,
    0x00000010, 0x00000091, 0x00000019, 0x0004007c, 0x00000092, 0x00000093, 0x00000091, 0x0004003d,
    0x00000010, 0x00000094, 0x0000001a, 0x0004007c, 0x00000092, 0x00000095, 0x00000094, 0x00050086,
    0x00000092, 0x00000096, 0x00000093, 0x00000095, 0x0004007c, 0x00000010, 0x00000097, 0x00000096,
    0x000200fe, 0x00000097, 0x000200f8, 0x00000090, 0x0004003d, 0x00000010, 0x00000099, 0x00000019,
    0x0004007e, 0x00000010, 0x0000009a, 0x00000099, 0x0004007c, 0x00000092, 0x0000009b, 0x0000009a,
    0x0004003d, 0x00000010, 0x0000009c, 0x0000001a, 0x0004007c, 0x00000092, 0x0000009d, 0x0000009c,
    0x00050080, 0x00000092, 0x0000009e, 0x0000009b, 0x0000009d, 0x00050082, 0x00000092, 0x000000a0,
    0x0000009e, 0x0000009f, 0x0004003d, 0x00000010, 0x000000a1, 0x0000001a, 0x0004007c, 0x00000092,
    0x000000a2, 0x000000a1, 0x00050086, 0x00000092, 0x000000a3, 0x000000a0, 0x000000a2, 0x0004007c,
    0x00000010, 0x000000a4, 0x000000a3, 0x0004007e, 0x00000010, 0x000000a5, 0x000000a4, 0x000200fe,
    0x000000a5, 0x00010038, 0x00050036, 0x00000010, 0x00000021, 0x00000000, 0x0000001e, 0x00030037,
    0x0000001d, 0x0000001f, 0x00030037, 0x0000001d, 0x00000020, 0x000200f8, 0x00000022, 0x0004003d,
    0x00000006, 0x000000a8, 0x00000020, 0x00040072, 0x00000010, 0x000000a9, 0x000000a8, 0x000500c4,
    0x00000010, 0x000000aa, 0x000000a9, 0x00000036, 0x0004003d, 0x00000006, 0x000000ab, 0x0000001f,
    0x0004007c, 0x00000024, 0x000000ac, 0x000000ab, 0x00040071, 0x00000092, 0x000000ad, 0x000000ac,
    0x0004007c, 0x00000010, 0x000000ae, 0x000000ad, 0x000500c5, 0x00000010, 0x000000af, 0x000000aa,
    0x000000ae, 0x000200fe, 0x000000af, 0x00010038,
};
// @@SPIRV-END@@
TB_API struct {
    VkInstance inst; VkPhysicalDevice pd; VkDevice dev; VkQueue q; uint32_t qf;
    VkSurfaceKHR surf; VkSwapchainKHR sc; uint32_t sc_n, sc_w, sc_h; VkImage sc_img[8];
    VkPhysicalDeviceMemoryProperties mp;
    VkImage img; VkImageView view; VkDeviceMemory imem; VkRenderPass rp; VkFramebuffer fb;
    VkPipelineLayout pl; VkPipeline pipe, pipe3; VkDescriptorSet ds;   // pipe — 2D, pipe3 — сетки с глубиной
    VkImage zimg; VkImageView zview; VkDeviceMemory zmem; int zfresh;  // глубина (D32_SFLOAT)
    VkBuffer gpbuf, gtbuf;                                               // плоскости глубины (tb_gplane), записи текстур (tb_gtex)
    VkPipeline pipet;                                                    // треугольники сеток с картинкой (tbt.frag)
    VkPipeline pipel, pipela; VkBuffer glbuf, smbuf;                     // «новые» треугольники (tbl.frag): непрозрачные и прозрачные; их записи, карты теней
    VkPipeline pipem; VkBuffer mbuf, grbuf; VkDeviceMemory mmem;         // 3D на видеокарте: конвейер, сетки, записи draw_mesh
    VkBuffer pbuf; VkDeviceMemory pmem;   // точки всех картинок
    VkBuffer ibuf[TB_GSLOTS], fbuf, rbuf; void *imap[TB_GSLOTS], *rmap;
    VkCommandPool pool; VkCommandBuffer cb[TB_GSLOTS]; VkFence fence[TB_GSLOTS];
    VkSemaphore sem_get[TB_GSLOTS], sem_done[TB_GSLOTS];
    uint64_t pcache; int pcache_new;   // кэш собранных шейдеров (1.4): ~/.tachbit/cache/vulkan.bin
} tb_vk;
// кэш шейдеров: видеокарта переводит шейдеры в свой код при первом запуске; сохраняем готовое в файл,
// и следующий запуск не тратит на это время (нет рывка в начале и при первом новом шейдере).
// Чужой или старый файл (другая видеокарта, новый драйвер) драйвер сам не возьмёт — тогда соберёт заново.
static void tb_vk_cache_path(char *path, size_t n) {
    const char *h = getenv("HOME");
    if (!h || !*h) h = getenv("USERPROFILE");
    if (!h || !*h || getenv("TB_GPU_NOCACHE")) { path[0] = 0; return; }
    snprintf(path, n, "%s/.tachbit/cache/vulkan.bin", h);
}
static void tb_vk_cache_open(void) {
    char path[1024]; tb_vk_cache_path(path, sizeof path);
    void *data = 0; size_t len = 0;
    FILE *fl = path[0] ? fopen(path, "rb") : 0;
    if (fl) {
        fseek(fl, 0, SEEK_END); long sz = ftell(fl); fseek(fl, 0, SEEK_SET);
        if (sz > 32 && sz < (64 << 20)) { data = malloc((size_t)sz); if (data && fread(data, 1, (size_t)sz, fl) == (size_t)sz) len = (size_t)sz; }
        fclose(fl);
    }
    VkPipelineCacheCreateInfo ci = { 17, 0, 0, len, len ? data : 0 };
    if (tbvk_CreatePipelineCache(tb_vk.dev, &ci, 0, &tb_vk.pcache)) {
        ci.initialDataSize = 0; ci.pInitialData = 0;   // файл испорчен — начать пустым
        if (tbvk_CreatePipelineCache(tb_vk.dev, &ci, 0, &tb_vk.pcache)) tb_vk.pcache = 0;
    }
    free(data);
}
static void tb_vk_cache_save(void);
// все конвейеры собираются через кэш; новый — потом сохранить кэш в файл
static VkResult tb_vk_pipes(uint32_t n, const VkGraphicsPipelineCreateInfo *ci, const void *al, VkPipeline *out) {
    tb_vk.pcache_new = 1;
    return tbvk_CreateGraphicsPipelines(tb_vk.dev, tb_vk.pcache, n, ci, al, out);
}
static void tb_vk_cache_save(void) {
    tb_vk.pcache_new = 0;
    if (!tb_vk.pcache) return;
    char path[1024]; tb_vk_cache_path(path, sizeof path);
    if (!path[0]) return;
    size_t len = 0;
    if (tbvk_GetPipelineCacheData(tb_vk.dev, tb_vk.pcache, &len, 0) || len == 0 || len > (64 << 20)) return;
    void *data = malloc(len);
    if (!data) return;
    if (!tbvk_GetPipelineCacheData(tb_vk.dev, tb_vk.pcache, &len, data)) {
        char dir[1040], tmp[1040];
        snprintf(dir, sizeof dir, "%s", path);
        char *sl = strrchr(dir, '/'); if (sl) *sl = 0;
        char up[1040]; snprintf(up, sizeof up, "%s", dir);
        char *sl2 = strrchr(up, '/'); if (sl2) { *sl2 = 0; (void)mkdir(up, 0755); }
        (void)mkdir(dir, 0755);
        snprintf(tmp, sizeof tmp, "%s.%d", path, (int)(((unsigned)time(0) ^ (unsigned)(uintptr_t)data) & 0x7fffffff));
        FILE *fl = fopen(tmp, "wb");
        if (fl) {
            int ok = fwrite(data, 1, len, fl) == len;
            fclose(fl);
            if (ok) { remove(path); rename(tmp, path); } else remove(tmp);
        }
    }
    free(data);
}
TB_API int tb_vk_memtype(uint32_t bits, VkFlags want) {
    for (uint32_t i = 0; i < tb_vk.mp.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (tb_vk.mp.memoryTypes[i].propertyFlags & want) == want) return (int)i;
    return -1;
}
// буфер в памяти, которую видят и процессор, и видеокарта; map — её адрес для процессора
TB_API int tb_vk_buffer_m(VkDeviceSize size, VkFlags usage, VkBuffer *buf, void **map, VkDeviceMemory *memo);
TB_API int tb_vk_buffer(VkDeviceSize size, VkFlags usage, VkBuffer *buf, void **map) { VkDeviceMemory m; return tb_vk_buffer_m(size, usage, buf, map, &m); }
TB_API int tb_vk_buffer_m(VkDeviceSize size, VkFlags usage, VkBuffer *buf, void **map, VkDeviceMemory *memo) {
    VkBufferCreateInfo bi = { 12, 0, 0, size, usage, 0, 0, 0 };
    if (tbvk_CreateBuffer(tb_vk.dev, &bi, 0, buf)) return 0;
    VkMemoryRequirements mr; tbvk_GetBufferMemoryRequirements(tb_vk.dev, *buf, &mr);
    int t = tb_vk_memtype(mr.memoryTypeBits, 2 | 4);   // HOST_VISIBLE | HOST_COHERENT
    if (t < 0) return 0;
    VkMemoryAllocateInfo ai = { 5, 0, mr.size, (uint32_t)t };
    VkDeviceMemory mem;
    if (tbvk_AllocateMemory(tb_vk.dev, &ai, 0, &mem) || tbvk_BindBufferMemory(tb_vk.dev, *buf, mem, 0)) return 0;
    *memo = mem;
    return tbvk_MapMemory(tb_vk.dev, mem, 0, size, 0, map) == 0;
}
// ---- gpu func (1.3) на Vulkan: свой набор (буфер записей), конвейер на каждую пару «углы + точка» ----
TB_API int tb_vk_dual = 0;   // видеокарта умеет второй выход смешивания (dualSrcBlend) — HDR в альфе кадра
TB_API struct { int tried, ok; VkDescriptorSetLayout dsl; VkPipelineLayout pl; VkDescriptorSet ds; VkBuffer rbuf, sbuf; float *rmap; uint32_t *smap;
    VkPipeline pipe[2 * TB_SH_MAX * TB_SH_MAX]; char bad[2 * TB_SH_MAX * TB_SH_MAX]; VkBuffer vb[TB_GSLOTS][TB_SHR_CAP]; } tb_vksh;
typedef struct { VkBuffer b; VkDeviceMemory m; } tb_vkbm;
TB_API int tb_vk_images(void);
// точки картинок для шейдеров (binding 1): после каждой новой памяти картинок
static void tb_vk_sh_images(void) {
    if (!tb_vksh.ds || !tb_vk.pbuf) return;
    VkDeviceSize sz = tb_imgpx_n * 4 > 16 ? tb_imgpx_n * 4 : 16;
    VkDescriptorBufferInfo bi = { tb_vk.pbuf, 0, sz };
    VkWriteDescriptorSet w = { 35, 0, tb_vksh.ds, 1, 0, 1, 7, 0, &bi, 0 };
    tbvk_UpdateDescriptorSets(tb_vk.dev, 1, &w, 0, 0);
}
TB_API int tb_gpu_sh_ready(void) {
    if (tb_vksh.tried) return tb_vksh.ok;
    tb_vksh.tried = 1;
    VkDescriptorSetLayoutBinding lb[3] = { { 0, 7, 1, 0x11, 0 }, { 1, 7, 1, 0x11, 0 }, { 2, 7, 1, 0x11, 0 } };   // STORAGE_BUFFER: записи, точки картинок, карты теней
    VkDescriptorSetLayoutCreateInfo lci = { 32, 0, 0, 3, lb };
    if (tbvk_CreateDescriptorSetLayout(tb_vk.dev, &lci, 0, &tb_vksh.dsl)) return 0;
    VkDescriptorPoolSize ps = { 7, 3 };
    VkDescriptorPoolCreateInfo pci = { 33, 0, 0, 1, 1, &ps };
    VkDescriptorPool dp;
    if (tbvk_CreateDescriptorPool(tb_vk.dev, &pci, 0, &dp)) return 0;
    VkDescriptorSetAllocateInfo dai = { 34, 0, dp, 1, &tb_vksh.dsl };
    if (tbvk_AllocateDescriptorSets(tb_vk.dev, &dai, &tb_vksh.ds)) return 0;
    VkDeviceSize rsz = sizeof(float) * ((size_t)TB_SHR_N * TB_SHR_CAP + TB_SHB_CAP) * TB_GSLOTS;
    void *map;
    if (!tb_vk_buffer(rsz, 0x20, &tb_vksh.rbuf, &map)) return 0;
    tb_vksh.rmap = (float *)map;
    VkDescriptorBufferInfo bi = { tb_vksh.rbuf, 0, rsz };
    VkWriteDescriptorSet w = { 35, 0, tb_vksh.ds, 0, 0, 1, 7, 0, &bi, 0 };
    tbvk_UpdateDescriptorSets(tb_vk.dev, 1, &w, 0, 0);
    if (!tb_vk.pbuf && !tb_vk_images()) return 0;
    tb_vk_sh_images();
    VkDeviceSize ssz = (VkDeviceSize)TB_GSLOTS * TB_SHM_SLOT * 2;
    void *smap;
    if (!tb_vk_buffer(ssz, 0x20, &tb_vksh.sbuf, &smap)) return 0;
    tb_vksh.smap = (uint32_t *)smap;
    VkDescriptorBufferInfo sbi = { tb_vksh.sbuf, 0, ssz };
    VkWriteDescriptorSet sw = { 35, 0, tb_vksh.ds, 2, 0, 1, 7, 0, &sbi, 0 };
    tbvk_UpdateDescriptorSets(tb_vk.dev, 1, &sw, 0, 0);
    VkPushConstantRange pcr = { 0x11, 0, 4 };   // номер первой записи (в числах)
    VkPipelineLayoutCreateInfo plci = { 30, 0, 0, 1, &tb_vksh.dsl, 1, &pcr };
    if (tbvk_CreatePipelineLayout(tb_vk.dev, &plci, 0, &tb_vksh.pl)) return 0;
    tb_shrecs = tb_vksh.rmap + (size_t)tb_gslot * TB_SHR_CAP * TB_SHR_N;
    tb_shrn = 0;
    TB_SHB_AT(tb_vksh.rmap);
    tb_vksh.ok = 1;
    return 1;
}
TB_API uint32_t *tb_gpu_shm(void) { return tb_vksh.ok ? tb_vksh.smap : 0; }
TB_API void *tb_gpu_sh_vbuf(void *old, const float *v, long long nfloats) {
    if (old) {
        tb_vkbm *o = (tb_vkbm *)old;
        tbvk_DeviceWaitIdle(tb_vk.dev);   // старые углы могут быть ещё в работе у прошлых кадров
        tbvk_DestroyBuffer(tb_vk.dev, o->b, 0);
        tbvk_FreeMemory(tb_vk.dev, o->m, 0);
        free(o);
    }
    if (nfloats <= 0) return 0;
    tb_vkbm *b = (tb_vkbm *)calloc(1, sizeof *b);
    void *map;
    if (!tb_vk_buffer_m(sizeof(float) * (VkDeviceSize)nfloats, 0x80, &b->b, &map, &b->m)) { free(b); return 0; }
    memcpy(map, v, sizeof(float) * (size_t)nfloats);
    return b;
}
TB_API void tb_gpu_sh_add(void *vb, int cs, int ps, long long nverts, int nowrite) {
    tb_vksh.vb[tb_gslot][tb_shrn] = ((tb_vkbm *)vb)->b;
    tb_gpu_add(tb_shrn, cs, ps, nverts, nowrite, 0, 0, 7u);
    tb_shrn++;
}
static VkPipeline tb_vk_shpipe(int cs, int ps, int nowrite) {
    int k = (nowrite ? TB_SH_MAX * TB_SH_MAX : 0) + cs * TB_SH_MAX + ps;
    if (tb_vksh.pipe[k] || tb_vksh.bad[k]) return tb_vksh.pipe[k];
    tb_vksh.bad[k] = 1;
    VkShaderModuleCreateInfo smv = { 16, 0, 0, tb_shaders[cs].bytes, tb_shaders[cs].spv }, smf = { 16, 0, 0, tb_shaders[ps].bytes, tb_shaders[ps].spv };
    VkShaderModule mv, mf;
    if (tbvk_CreateShaderModule(tb_vk.dev, &smv, 0, &mv) || tbvk_CreateShaderModule(tb_vk.dev, &smf, 0, &mf)) {
        fprintf(stderr, tb_tr("видеокарта не приняла шейдер %s или %s\n"), tb_shaders[cs].name, tb_shaders[ps].name);
        return 0;
    }
    VkPipelineShaderStageCreateInfo st[2] = { { 18, 0, 0, 1, mv, "main", 0 }, { 18, 0, 0, 0x10, mf, "main", 0 } };
    VkVertexInputBindingDescription vb = { 0, 96, 0 };   // VERTEX: 24 числа на угол
    VkVertexInputAttributeDescription va[7] = { { 0, 0, 106, 0 }, { 1, 0, 106, 12 }, { 2, 0, 109, 24 }, { 3, 0, 103, 40 }, { 4, 0, 106, 48 }, { 5, 0, 109, 64 }, { 6, 0, 109, 80 } };   // R32G32B32, RGBA32, RG32 _SFLOAT
    VkPipelineVertexInputStateCreateInfo vis = { 19, 0, 0, 1, &vb, 7, va };
    VkPipelineInputAssemblyStateCreateInfo ias = { 20, 0, 0, 3, 0 };   // TRIANGLE_LIST
    VkViewport vp = { 0, 0, (float)tb_gw, (float)tb_gh, 0, 1 };
    uint32_t dyn[2] = { 0, 1 };
    VkPipelineDynamicStateCreateInfo dys = { 27, 0, 0, 2, dyn };
    VkRect2D sci = { { 0, 0 }, { (uint32_t)tb_gw, (uint32_t)tb_gh } };
    VkPipelineViewportStateCreateInfo vps = { 22, 0, 0, 1, &vp, 1, &sci };
    VkPipelineRasterizationStateCreateInfo rs = { 23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1.0f };
    VkPipelineMultisampleStateCreateInfo ms = { 24, 0, 0, 1, 0, 0, 0, 0, 0 };
    VkPipelineColorBlendAttachmentState cba = { 1, 1, tb_vk_dual ? 18 : 7, 0, 1, tb_vk_dual ? 18 : 7, 0, 0xF };   // HDR: второй выход — прозрачность (ONE_MINUS_SRC1_ALPHA)
    VkPipelineColorBlendStateCreateInfo cbs = { 26, 0, 0, 0, 0, 1, &cba, { 0, 0, 0, 0 } };
    VkPipelineDepthStencilStateCreateInfo z3 = { 25, 0, 0, 1, nowrite ? 0 : 1, 1, 0, 0, { 0 }, { 0 }, 0, 1 };
    VkGraphicsPipelineCreateInfo gci = { 28, 0, 0, 2, st, &vis, &ias, 0, &vps, &rs, &ms, &z3, &cbs, &dys, tb_vksh.pl, tb_vk.rp, 0, 0, -1 };
    VkPipeline p = 0;
    if (tb_vk_pipes(1, &gci, 0, &p)) {
        fprintf(stderr, tb_tr("видеокарта не собрала шейдеры %s + %s\n"), tb_shaders[cs].name, tb_shaders[ps].name);
        return 0;
    }
    tb_vksh.bad[k] = 0;
    tb_vksh.pipe[k] = p;
    return p;
}
// ---- шейдер экрана на Vulkan: кадр и глубина копируются в буферы (binding 1, 2), потом треугольник на всё окно ----
TB_API struct { int tried, ok; VkDescriptorSetLayout dsl; VkPipelineLayout pl; VkDescriptorSet ds; VkShaderModule vert;
    VkBuffer cb, zb; VkDeviceMemory cm, zm; long long n; VkPipeline pipe[TB_SH_MAX]; char bad[TB_SH_MAX]; } tb_vkscr;
typedef struct { int sType; const void *next; VkFlags src, dst; } tb_vkmb;   // VkMemoryBarrier
static VkImageMemoryBarrier tb_vk_sbar(VkImage img, VkFlags sa, VkFlags da, uint32_t ol, uint32_t nl) {
    VkImageMemoryBarrier b = { 45, 0, sa, da, ol, nl, 0xFFFFFFFFu, 0xFFFFFFFFu, img, { 1, 0, 1, 0, 1 } };
    return b;
}
static int tb_vk_dbuf(VkDeviceSize size, VkFlags usage, VkBuffer *buf, VkDeviceMemory *mem) {
    VkBufferCreateInfo bi = { 12, 0, 0, size, usage, 0, 0, 0 };
    if (tbvk_CreateBuffer(tb_vk.dev, &bi, 0, buf)) return 0;
    VkMemoryRequirements mr; tbvk_GetBufferMemoryRequirements(tb_vk.dev, *buf, &mr);
    int t = tb_vk_memtype(mr.memoryTypeBits, 1);   // DEVICE_LOCAL
    if (t < 0) t = tb_vk_memtype(mr.memoryTypeBits, 0);
    VkMemoryAllocateInfo ai = { 5, 0, mr.size, (uint32_t)t };
    return t >= 0 && tbvk_AllocateMemory(tb_vk.dev, &ai, 0, mem) == 0 && tbvk_BindBufferMemory(tb_vk.dev, *buf, *mem, 0) == 0;
}
TB_API int tb_gpu_scr_ready(void) {
    if (!tb_vkscr.tried) {
        tb_vkscr.tried = 1;
        int vs = tb_sh_find("tb_screen_vert", 3);
        if (vs < 0) return 0;
        VkDescriptorSetLayoutBinding lb[3] = { { 0, 7, 1, 0x10, 0 }, { 1, 7, 1, 0x10, 0 }, { 2, 7, 1, 0x10, 0 } };
        VkDescriptorSetLayoutCreateInfo lci = { 32, 0, 0, 3, lb };
        if (tbvk_CreateDescriptorSetLayout(tb_vk.dev, &lci, 0, &tb_vkscr.dsl)) return 0;
        VkDescriptorPoolSize ps = { 7, 3 };
        VkDescriptorPoolCreateInfo pci = { 33, 0, 0, 1, 1, &ps };
        VkDescriptorPool dp;
        if (tbvk_CreateDescriptorPool(tb_vk.dev, &pci, 0, &dp)) return 0;
        VkDescriptorSetAllocateInfo dai = { 34, 0, dp, 1, &tb_vkscr.dsl };
        if (tbvk_AllocateDescriptorSets(tb_vk.dev, &dai, &tb_vkscr.ds)) return 0;
        VkPushConstantRange pcr = { 0x10, 0, 4 };
        VkPipelineLayoutCreateInfo plci = { 30, 0, 0, 1, &tb_vkscr.dsl, 1, &pcr };
        if (tbvk_CreatePipelineLayout(tb_vk.dev, &plci, 0, &tb_vkscr.pl)) return 0;
        VkShaderModuleCreateInfo smv = { 16, 0, 0, tb_shaders[vs].bytes, tb_shaders[vs].spv };
        if (tbvk_CreateShaderModule(tb_vk.dev, &smv, 0, &tb_vkscr.vert)) return 0;
        tb_vkscr.ok = 1;
    }
    if (!tb_vkscr.ok) return 0;
    long long n = (long long)tb_gw * tb_gh;
    if (tb_vkscr.n != n) {   // размер окна поменялся: новые буферы кадра и глубины
        if (tb_vkscr.n) {
            tbvk_DeviceWaitIdle(tb_vk.dev);
            tbvk_DestroyBuffer(tb_vk.dev, tb_vkscr.cb, 0); tbvk_FreeMemory(tb_vk.dev, tb_vkscr.cm, 0);
            tbvk_DestroyBuffer(tb_vk.dev, tb_vkscr.zb, 0); tbvk_FreeMemory(tb_vk.dev, tb_vkscr.zm, 0);
        }
        tb_vkscr.n = 0;
        if (n <= 0 || !tb_vk_dbuf((VkDeviceSize)n * 8, 0x20 | 2, &tb_vkscr.cb, &tb_vkscr.cm)   // кадр + прошлый кадр (TAA)
            || !tb_vk_dbuf((VkDeviceSize)n * 4, 0x20 | 2, &tb_vkscr.zb, &tb_vkscr.zm)) { tb_vkscr.ok = 0; return 0; }
        tb_vkscr.n = n;
        VkDescriptorBufferInfo bi[3] = { { tb_vksh.rbuf, 0, sizeof(float) * ((size_t)TB_SHR_N * TB_SHR_CAP + TB_SHB_CAP) * TB_GSLOTS },
            { tb_vkscr.cb, 0, (VkDeviceSize)n * 8 }, { tb_vkscr.zb, 0, (VkDeviceSize)n * 4 } };
        VkWriteDescriptorSet w[3];
        for (int k = 0; k < 3; k++) { VkWriteDescriptorSet x = { 35, 0, tb_vkscr.ds, (uint32_t)k, 0, 1, 7, 0, &bi[k], 0 }; w[k] = x; }
        tbvk_UpdateDescriptorSets(tb_vk.dev, 3, w, 0, 0);
    }
    return 1;
}
TB_API void tb_gpu_scr_add(int ps) {
    tb_gpu_add(tb_shrn, 0, ps, 0, 0, 0, 0, 8u);
    tb_shrn++;
}
static VkPipeline tb_vk_scrpipe(int ps) {
    if (tb_vkscr.pipe[ps] || tb_vkscr.bad[ps]) return tb_vkscr.pipe[ps];
    tb_vkscr.bad[ps] = 1;
    VkShaderModuleCreateInfo smf = { 16, 0, 0, tb_shaders[ps].bytes, tb_shaders[ps].spv };
    VkShaderModule mf;
    if (tbvk_CreateShaderModule(tb_vk.dev, &smf, 0, &mf)) { fprintf(stderr, tb_tr("видеокарта не приняла шейдер экрана %s\n"), tb_shaders[ps].name); return 0; }
    VkPipelineShaderStageCreateInfo st[2] = { { 18, 0, 0, 1, tb_vkscr.vert, "main", 0 }, { 18, 0, 0, 0x10, mf, "main", 0 } };
    VkPipelineVertexInputStateCreateInfo vis = { 19, 0, 0, 0, 0, 0, 0 };
    VkPipelineInputAssemblyStateCreateInfo ias = { 20, 0, 0, 3, 0 };
    VkViewport vp = { 0, 0, (float)tb_gw, (float)tb_gh, 0, 1 };
    uint32_t dyn[2] = { 0, 1 };
    VkPipelineDynamicStateCreateInfo dys = { 27, 0, 0, 2, dyn };
    VkRect2D sci = { { 0, 0 }, { (uint32_t)tb_gw, (uint32_t)tb_gh } };
    VkPipelineViewportStateCreateInfo vps = { 22, 0, 0, 1, &vp, 1, &sci };
    VkPipelineRasterizationStateCreateInfo rs = { 23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1.0f };
    VkPipelineMultisampleStateCreateInfo ms = { 24, 0, 0, 1, 0, 0, 0, 0, 0 };
    VkPipelineColorBlendAttachmentState cba = { 1, 1, tb_vk_dual ? 18 : 7, 0, 1, tb_vk_dual ? 18 : 7, 0, 0xF };   // HDR: второй выход — прозрачность (ONE_MINUS_SRC1_ALPHA)
    VkPipelineColorBlendStateCreateInfo cbs = { 26, 0, 0, 0, 0, 1, &cba, { 0, 0, 0, 0 } };
    VkPipelineDepthStencilStateCreateInfo z0 = { 25, 0, 0, 0, 0, 7, 0, 0, { 0 }, { 0 }, 0, 1 };   // глубину не трогает
    VkGraphicsPipelineCreateInfo gci = { 28, 0, 0, 2, st, &vis, &ias, 0, &vps, &rs, &ms, &z0, &cbs, &dys, tb_vkscr.pl, tb_vk.rp, 0, 0, -1 };
    VkPipeline p = 0;
    if (tb_vk_pipes(1, &gci, 0, &p)) { fprintf(stderr, tb_tr("видеокарта не собрала шейдер экрана %s\n"), tb_shaders[ps].name); return 0; }
    tb_vkscr.bad[ps] = 0;
    tb_vkscr.pipe[ps] = p;
    return p;
}
// в середине пачки: закончить проход, кадр и глубину — в буферы, проход снова, треугольник на всё окно
static void tb_vk_scrpass(VkCommandBuffer cb, int s, const tb_ginst *g) {
    VkPipeline sp = tb_vk_scrpipe(g->x1);
    if (!sp || tb_vkscr.n != (long long)tb_gw * tb_gh) return;
    tbvk_CmdEndRenderPass(cb);
    VkImageMemoryBarrier b = tb_vk_sbar(tb_vk.img, 0x100, 0x800, 2, 6);
    tb_vkmb mb = { 46, 0, 0x20, 0x1000 };   // прошлый шейдер экрана дочитал буферы → пишем
    tbvk_CmdPipelineBarrier(cb, 0x400 | 0x80, 0x1000, 0, 1, &mb, 0, 0, 1, &b);
    VkBufferImageCopy cp = { 0, 0, 0, { 1, 0, 0, 1 }, { 0, 0, 0 }, { (uint32_t)tb_gw, (uint32_t)tb_gh, 1 } };
    tbvk_CmdCopyImageToBuffer(cb, tb_vk.img, 6, tb_vkscr.cb, 1, &cp);
    if (!tb_vk.zfresh) {
        VkImageMemoryBarrier zb = { 45, 0, 0x400, 0x800, 3, 6, 0xFFFFFFFFu, 0xFFFFFFFFu, tb_vk.zimg, { 2, 0, 1, 0, 1 } };
        tbvk_CmdPipelineBarrier(cb, 0x100 | 0x200, 0x1000, 0, 0, 0, 0, 0, 1, &zb);
        VkBufferImageCopy zc = { 0, 0, 0, { 2, 0, 0, 1 }, { 0, 0, 0 }, { (uint32_t)tb_gw, (uint32_t)tb_gh, 1 } };
        tbvk_CmdCopyImageToBuffer(cb, tb_vk.zimg, 6, tb_vkscr.zb, 1, &zc);
        VkImageMemoryBarrier zb2 = { 45, 0, 0x800, 0x200 | 0x400, 6, 3, 0xFFFFFFFFu, 0xFFFFFFFFu, tb_vk.zimg, { 2, 0, 1, 0, 1 } };
        tbvk_CmdPipelineBarrier(cb, 0x1000, 0x100 | 0x200, 0, 0, 0, 0, 0, 1, &zb2);
    } else {
        tbvk_CmdFillBuffer(cb, tb_vkscr.zb, 0, (VkDeviceSize)tb_vkscr.n * 4, 0x3F800000u);   // 1.0 — «далеко»
    }
    b = tb_vk_sbar(tb_vk.img, 0x800, 0x80 | 0x100, 6, 2);
    tb_vkmb mb2 = { 46, 0, 0x1000, 0x20 };
    tbvk_CmdPipelineBarrier(cb, 0x1000, 0x400 | 0x80, 0, 1, &mb2, 0, 0, 1, &b);
    VkRenderPassBeginInfo rb = { 43, 0, tb_vk.rp, tb_vk.fb, { { 0, 0 }, { (uint32_t)tb_gw, (uint32_t)tb_gh } }, 0, 0 };
    tbvk_CmdBeginRenderPass(cb, &rb, 0);
    VkViewport vp = { 0, 0, (float)tb_gw, (float)tb_gh, 0, 1 };
    VkRect2D sc = { { 0, 0 }, { (uint32_t)tb_gw, (uint32_t)tb_gh } };
    tbvk_CmdSetViewport(cb, 0, 1, &vp);
    tbvk_CmdSetScissor(cb, 0, 1, &sc);
    tbvk_CmdBindPipeline(cb, 0, sp);
    tbvk_CmdBindDescriptorSets(cb, 0, tb_vkscr.pl, 0, 1, &tb_vkscr.ds, 0, 0);
    uint32_t ro = (uint32_t)(((size_t)s * TB_SHR_CAP + (size_t)g->x0) * TB_SHR_N);
    tbvk_CmdPushConstants(cb, tb_vkscr.pl, 0x10, 0, 4, &ro);
    tbvk_CmdDraw(cb, 3, 1, 0, 0);
    if (g->y0 != 1) return;
    // TAA: готовый кадр — во вторую половину буфера (прошлый кадр для следующего раза)
    tbvk_CmdEndRenderPass(cb);
    b = tb_vk_sbar(tb_vk.img, 0x100, 0x800, 2, 6);
    tb_vkmb hb = { 46, 0, 0x20, 0x1000 };
    tbvk_CmdPipelineBarrier(cb, 0x400 | 0x80, 0x1000, 0, 1, &hb, 0, 0, 1, &b);
    VkBufferImageCopy hc = { (VkDeviceSize)tb_vkscr.n * 4, 0, 0, { 1, 0, 0, 1 }, { 0, 0, 0 }, { (uint32_t)tb_gw, (uint32_t)tb_gh, 1 } };
    tbvk_CmdCopyImageToBuffer(cb, tb_vk.img, 6, tb_vkscr.cb, 1, &hc);
    b = tb_vk_sbar(tb_vk.img, 0x800, 0x80 | 0x100, 6, 2);
    tbvk_CmdPipelineBarrier(cb, 0x1000, 0x400 | 0x80, 0, 1, &mb2, 0, 0, 1, &b);
    tbvk_CmdBeginRenderPass(cb, &rb, 0);
    tbvk_CmdSetViewport(cb, 0, 1, &vp);
    tbvk_CmdSetScissor(cb, 0, 1, &sc);
}
// картинки поменялись (load_image): все точки — в новый буфер видеокарты
TB_API int tb_vk_images(void) {
    if (tb_vk.pbuf) {
        tbvk_DeviceWaitIdle(tb_vk.dev);
        tbvk_DestroyBuffer(tb_vk.dev, tb_vk.pbuf, 0);
        tbvk_FreeMemory(tb_vk.dev, tb_vk.pmem, 0);
        tb_vk.pbuf = 0;
    }
    VkDeviceSize sz = tb_imgpx_n * 4 > 16 ? tb_imgpx_n * 4 : 16;
    void *map;
    if (!tb_vk_buffer_m(sz, 0x20, &tb_vk.pbuf, &map, &tb_vk.pmem)) return 0;   // STORAGE_BUFFER
    if (tb_imgpx_n) memcpy(map, tb_imgpx, tb_imgpx_n * 4);
    VkDescriptorBufferInfo dbi = { tb_vk.pbuf, 0, sz };
    VkWriteDescriptorSet wds = { 35, 0, tb_vk.ds, 1, 0, 1, 7, 0, &dbi, 0 };
    tbvk_UpdateDescriptorSets(tb_vk.dev, 1, &wds, 0, 0);
    tb_vk_sh_images();
    tb_img_dirty = 0;
    return 1;
}
// сетки поменялись (mesh_add): все сетки — в новый буфер видеокарты
TB_API int tb_vk_meshes(void) {
    if (tb_vk.mbuf) {
        tbvk_DeviceWaitIdle(tb_vk.dev);
        tbvk_DestroyBuffer(tb_vk.dev, tb_vk.mbuf, 0);
        tbvk_FreeMemory(tb_vk.dev, tb_vk.mmem, 0);
        tb_vk.mbuf = 0;
    }
    long long n = tb_mesh_pack(0);
    VkDeviceSize sz = n > 0 ? (VkDeviceSize)n * 16 : 16;
    void *map;
    if (!tb_vk_buffer_m(sz, 0x20, &tb_vk.mbuf, &map, &tb_vk.mmem)) return 0;   // STORAGE_BUFFER
    if (n > 0) tb_mesh_pack((int32_t *)map);
    VkDescriptorBufferInfo dbi = { tb_vk.mbuf, 0, sz };
    VkWriteDescriptorSet wds = { 35, 0, tb_vk.ds, 3, 0, 1, 7, 0, &dbi, 0 };
    tbvk_UpdateDescriptorSets(tb_vk.dev, 1, &wds, 0, 0);
    tb_mesh_gdirty = 0;
    return 1;
}
// цепочка кадров окна (swapchain): создаётся заново, если окно поменялось
TB_API int tb_vk_swapchain(void) {
    VkSurfaceCapabilitiesKHR cap;
    if (tbvk_GetPhysicalDeviceSurfaceCapabilitiesKHR(tb_vk.pd, tb_vk.surf, &cap)) return 0;
    VkExtent2D ext = cap.currentExtent;
    if (ext.width == 0xFFFFFFFFu) { ext.width = (uint32_t)tb_gw; ext.height = (uint32_t)tb_gh; }
    if (ext.width == 0 || ext.height == 0) return 0;   // окно свёрнуто
    if (!(cap.supportedUsageFlags & 2)) return 0;      // нужно копировать в кадр окна (TRANSFER_DST)
    uint32_t nf = 0; tbvk_GetPhysicalDeviceSurfaceFormatsKHR(tb_vk.pd, tb_vk.surf, &nf, 0);
    VkSurfaceFormatKHR fm[64]; if (nf > 64) nf = 64;
    if (!nf || tbvk_GetPhysicalDeviceSurfaceFormatsKHR(tb_vk.pd, tb_vk.surf, &nf, fm) < 0) return 0;
    VkSurfaceFormatKHR f = fm[0];
    for (uint32_t i = 0; i < nf; i++) if (fm[i].format == 44 || fm[i].format == 37) { f = fm[i]; break; }   // BGRA8 / RGBA8 UNORM
    uint32_t np = 0, pm[16], mode = 2;   // FIFO: кадр вместе с обновлением экрана (есть всегда)
    tbvk_GetPhysicalDeviceSurfacePresentModesKHR(tb_vk.pd, tb_vk.surf, &np, 0); if (np > 16) np = 16;
    tbvk_GetPhysicalDeviceSurfacePresentModesKHR(tb_vk.pd, tb_vk.surf, &np, pm);
    if (tb_gpu_nosync) {   // не ждать экран (IMMEDIATE, иначе MAILBOX)
        for (uint32_t i = 0; i < np; i++) if (pm[i] == 1) mode = 1;
        for (uint32_t i = 0; i < np; i++) if (pm[i] == 0) mode = 0;
    }
    uint32_t cnt = cap.minImageCount + 1;
    if (cap.maxImageCount && cnt > cap.maxImageCount) cnt = cap.maxImageCount;
    VkFlags alpha = (cap.supportedCompositeAlpha & 1) ? 1 : cap.supportedCompositeAlpha & (~cap.supportedCompositeAlpha + 1);
    VkSwapchainKHR old = tb_vk.sc;
    VkSwapchainCreateInfoKHR ci = { 1000001000, 0, 0, tb_vk.surf, cnt, f.format, f.colorSpace, ext, 1, 2 | 16, 0, 0, 0,
        cap.currentTransform, alpha, mode, 1, old };
    if (tbvk_CreateSwapchainKHR(tb_vk.dev, &ci, 0, &tb_vk.sc)) { tb_vk.sc = 0; return 0; }
    if (old) tbvk_DestroySwapchainKHR(tb_vk.dev, old, 0);
    tb_vk.sc_n = 8;
    if (tbvk_GetSwapchainImagesKHR(tb_vk.dev, tb_vk.sc, &tb_vk.sc_n, tb_vk.sc_img) < 0) return 0;
    tb_vk.sc_w = ext.width; tb_vk.sc_h = ext.height;
    return 1;
}
TB_API void *tb_vk_lib(void) {
#ifdef _WIN32
    return (void *)LoadLibraryA("vulkan-1.dll");
#else
    void *h = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    return h ? h : dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
#endif
}
TB_API void *tb_vk_sym(void *lib, const char *n) {
#ifdef _WIN32
    return (void *)GetProcAddress((HMODULE)lib, n);
#else
    return dlsym(lib, n);
#endif
}
// свой кадр на видеокарте (B8G8R8A8: как tb_px в памяти): живёт между кадрами, как tb_px
TB_API int tb_vk_target(void) {
    VkImageCreateInfo ii = { 14, 0, 0, 1, 44, { (uint32_t)tb_gw, (uint32_t)tb_gh, 1 }, 1, 1, 1, 0, 16 | 2 | 1, 0, 0, 0, 0 };
    if (tbvk_CreateImage(tb_vk.dev, &ii, 0, &tb_vk.img)) return 0;
    VkMemoryRequirements mr; tbvk_GetImageMemoryRequirements(tb_vk.dev, tb_vk.img, &mr);
    int mt = tb_vk_memtype(mr.memoryTypeBits, 1);
    if (mt < 0) mt = tb_vk_memtype(mr.memoryTypeBits, 0);
    VkMemoryAllocateInfo mai = { 5, 0, mr.size, (uint32_t)mt };
    if (mt < 0 || tbvk_AllocateMemory(tb_vk.dev, &mai, 0, &tb_vk.imem) || tbvk_BindImageMemory(tb_vk.dev, tb_vk.img, tb_vk.imem, 0)) return 0;
    VkImageViewCreateInfo vci = { 15, 0, 0, tb_vk.img, 1, 44, { 0, 0, 0, 0 }, { 1, 0, 1, 0, 1 } };
    if (tbvk_CreateImageView(tb_vk.dev, &vci, 0, &tb_vk.view)) return 0;
    // глубина для 3D: D32_SFLOAT, только на видеокарте
    VkImageCreateInfo zi = { 14, 0, 0, 1, 126, { (uint32_t)tb_gw, (uint32_t)tb_gh, 1 }, 1, 1, 1, 0, 0x20 | 1, 0, 0, 0, 0 };   // DEPTH_STENCIL_ATTACHMENT, TRANSFER_SRC (шейдер экрана)
    if (tbvk_CreateImage(tb_vk.dev, &zi, 0, &tb_vk.zimg)) return 0;
    tbvk_GetImageMemoryRequirements(tb_vk.dev, tb_vk.zimg, &mr);
    mt = tb_vk_memtype(mr.memoryTypeBits, 1);
    if (mt < 0) mt = tb_vk_memtype(mr.memoryTypeBits, 0);
    VkMemoryAllocateInfo zai = { 5, 0, mr.size, (uint32_t)mt };
    if (mt < 0 || tbvk_AllocateMemory(tb_vk.dev, &zai, 0, &tb_vk.zmem) || tbvk_BindImageMemory(tb_vk.dev, tb_vk.zimg, tb_vk.zmem, 0)) return 0;
    VkImageViewCreateInfo zvci = { 15, 0, 0, tb_vk.zimg, 1, 126, { 0, 0, 0, 0 }, { 2, 0, 1, 0, 1 } };   // DEPTH
    if (tbvk_CreateImageView(tb_vk.dev, &zvci, 0, &tb_vk.zview)) return 0;
    tb_vk.zfresh = 1;
    VkImageView views[2] = { tb_vk.view, tb_vk.zview };
    VkFramebufferCreateInfo fci = { 37, 0, 0, tb_vk.rp, 2, views, (uint32_t)tb_gw, (uint32_t)tb_gh, 1 };
    return tbvk_CreateFramebuffer(tb_vk.dev, &fci, 0, &tb_vk.fb) == 0;
}
// TB_GPU_CHECK: буфер, куда кадр читается обратно для сверки
TB_API VkDeviceMemory tb_vk_rmem = 0;
TB_API int tb_vk_readback(void) {
    if (!tb_gpu_check && !tb_shot_rb) return 1;
    if (tb_vk.rbuf) { tbvk_DestroyBuffer(tb_vk.dev, tb_vk.rbuf, 0); tbvk_FreeMemory(tb_vk.dev, tb_vk_rmem, 0); tb_vk.rbuf = 0; }
    if (!tb_vk_buffer_m((VkDeviceSize)tb_gw * tb_gh * 4, 2, &tb_vk.rbuf, &tb_vk.rmap, &tb_vk_rmem)) return 0;   // TRANSFER_DST
    tb_gpu_back = (uint32_t *)tb_vk.rmap;
    return 1;
}
TB_API int tb_gpu_readback(void) { return tb_vk_readback(); }
// make_surface: своя у каждой системы (X11 или окно Windows)
TB_API int tb_vk_init(const char *surf_ext, int (*make_surface)(void)) {
    void *lib = tb_vk_lib();
    if (!lib) return 0;
    tbvk_gipa = (PFN_vkVoidFunction (TBVK_CALL *)(VkInstance, const char *))tb_vk_sym(lib, "vkGetInstanceProcAddr");
    if (!tbvk_gipa) return 0;
    tbvk_CreateInstance = (VkResult (TBVK_CALL *)(const VkInstanceCreateInfo *, const void *, VkInstance *))tbvk_gipa(0, "vkCreateInstance");
    if (!tbvk_CreateInstance) return 0;
    VkApplicationInfo app = { 0, 0, "Tachbit", 1, "Tachbit", 1, (1u << 22) };   // Vulkan 1.0
    const char *iext[2] = { "VK_KHR_surface", surf_ext };
    VkInstanceCreateInfo ici = { 1, 0, 0, &app, 0, 0, 2, iext };
    if (tbvk_CreateInstance(&ici, 0, &tb_vk.inst)) return 0;
#define TBVK_LOAD(n, r, p) tbvk_##n = (r (TBVK_CALL *) p)tbvk_gipa(tb_vk.inst, "vk" #n); if (!tbvk_##n) return 0;
    TBVK_FUNCS(TBVK_LOAD)
    if (!make_surface()) return 0;
    // видеокарта: настоящая лучше программной (lavapipe), если есть обе
    uint32_t n = 0; tbvk_EnumeratePhysicalDevices(tb_vk.inst, &n, 0);
    VkPhysicalDevice pds[16]; if (n > 16) n = 16;
    if (!n || tbvk_EnumeratePhysicalDevices(tb_vk.inst, &n, pds) < 0) return 0;
    int best = -1, best_score = -1;
    static uint64_t props[1024];   // VkPhysicalDeviceProperties: вид карты по смещению 16, имя по 20
    for (uint32_t i = 0; i < n; i++) {
        uint32_t nq = 0; tbvk_GetPhysicalDeviceQueueFamilyProperties(pds[i], &nq, 0);
        VkQueueFamilyProperties qp[32]; if (nq > 32) nq = 32;
        tbvk_GetPhysicalDeviceQueueFamilyProperties(pds[i], &nq, qp);
        for (uint32_t j = 0; j < nq; j++) {
            VkBool32 ok = 0;
            if (!(qp[j].queueFlags & 1) || tbvk_GetPhysicalDeviceSurfaceSupportKHR(pds[i], j, tb_vk.surf, &ok) || !ok) continue;
            tbvk_GetPhysicalDeviceProperties(pds[i], props);
            uint32_t type = ((uint32_t *)props)[4];
            int score = type == 2 ? 4 : type == 1 ? 3 : type == 3 ? 2 : 1;   // своя карта, встроенная, виртуальная, процессор
            if (score > best_score) { best_score = score; best = (int)i; tb_vk.qf = j; }
            break;
        }
    }
    if (best < 0) return 0;
    tb_vk.pd = pds[best];
    tbvk_GetPhysicalDeviceProperties(tb_vk.pd, props);
    char what[400]; snprintf(what, sizeof what, "видеокарта (Vulkan, %s)", (const char *)props + 20);
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { 2, 0, 0, tb_vk.qf, 1, &prio };
    const char *dext[1] = { "VK_KHR_swapchain" };
    // 3D на видеокарте считается в 64-битных целых (shaderInt64, место 40 в VkPhysicalDeviceFeatures): нет их — сетки на процессоре
    VkBool32 feat[55] = { 0 }, want[55] = { 0 };
    tbvk_GetPhysicalDeviceFeatures(tb_vk.pd, feat);
    want[40] = feat[40];
    want[7] = feat[7];   // dualSrcBlend (место 7): HDR — у шейдера второй выход с прозрачностью
    tb_vk_dual = feat[7] != 0;
    VkDeviceCreateInfo dci = { 3, 0, 0, 1, &qci, 0, 0, 1, dext, want };
    if (tbvk_CreateDevice(tb_vk.pd, &dci, 0, &tb_vk.dev)) return 0;
    tbvk_GetDeviceQueue(tb_vk.dev, tb_vk.qf, 0, &tb_vk.q);
    tb_vk_cache_open();
    tbvk_GetPhysicalDeviceMemoryProperties(tb_vk.pd, &tb_vk.mp);
    VkFormatProperties fp; tbvk_GetPhysicalDeviceFormatProperties(tb_vk.pd, 44, &fp);
    if ((fp.optimalTilingFeatures & (0x80 | 0x400)) != (0x80 | 0x400)) return 0;   // COLOR_ATTACHMENT, BLIT_SRC
    tbvk_GetPhysicalDeviceFormatProperties(tb_vk.pd, 126, &fp);
    if (!(fp.optimalTilingFeatures & 0x200)) return 0;   // D32_SFLOAT как глубина (DEPTH_STENCIL_ATTACHMENT)
    if (!tb_vk_swapchain()) return 0;
    // проход рисования: старый кадр сохраняется (LOAD), рисуем поверх — как на процессоре
    // глубина тоже сохраняется между проходами кадра; стирается в начале кадра (tb_gzclr)
    VkAttachmentDescription ad[2] = { { 0, 44, 1, 0, 0, 2, 1, 2, 2 },     // LOAD, STORE, COLOR_ATTACHMENT_OPTIMAL
                                      { 0, 126, 1, 0, 0, 2, 1, 3, 3 } };  // D32_SFLOAT, DEPTH_STENCIL_ATTACHMENT_OPTIMAL
    VkAttachmentReference ar = { 0, 2 }, zr = { 1, 3 };
    VkSubpassDescription sd = { 0, 0, 0, 0, 1, &ar, 0, &zr, 0, 0 };
    VkSubpassDependency dep = { 0xFFFFFFFFu, 0, 0x400 | 0x1000 | 0x100 | 0x200, 0x400 | 0x100 | 0x200,
        0x100 | 0x800 | 0x1000 | 0x400, 0x80 | 0x100 | 0x200 | 0x400, 0 };
    VkRenderPassCreateInfo rci = { 38, 0, 0, 2, ad, 1, &sd, 1, &dep };
    if (tbvk_CreateRenderPass(tb_vk.dev, &rci, 0, &tb_vk.rp)) return 0;
    if (!tb_vk_target()) return 0;
    // шрифт — для шейдера букв (uniform buffer, 161 буква по 16 байт)
    void *fmap;
    if (!tb_vk_buffer(sizeof tb_font, 0x10, &tb_vk.fbuf, &fmap)) return 0;
    memcpy(fmap, tb_font, sizeof tb_font);
    VkDescriptorSetLayoutBinding lb[8] = { { 0, 6, 1, 0x10, 0 }, { 1, 7, 1, 0x10, 0 }, { 2, 7, 1, 0x10, 0 },   // UNIFORM, STORAGE ×2; FRAGMENT
                                           { 3, 7, 1, 1, 0 }, { 4, 7, 1, 1, 0 },   // сетки и записи draw_mesh: VERTEX
                                           { 5, 7, 1, 0x10, 0 },                   // записи текстур: FRAGMENT
                                           { 6, 7, 1, 0x10, 0 }, { 7, 7, 1, 0x10, 0 } };   // записи «новых» треугольников, карты теней
    VkDescriptorSetLayoutCreateInfo lci = { 32, 0, 0, 8, lb };
    VkDescriptorSetLayout dsl;
    if (tbvk_CreateDescriptorSetLayout(tb_vk.dev, &lci, 0, &dsl)) return 0;
    VkDescriptorPoolSize ps[2] = { { 6, 1 }, { 7, 7 } };
    VkDescriptorPoolCreateInfo pci = { 33, 0, 0, 1, 2, ps };
    VkDescriptorPool dp;
    if (tbvk_CreateDescriptorPool(tb_vk.dev, &pci, 0, &dp)) return 0;
    VkDescriptorSetAllocateInfo dai = { 34, 0, dp, 1, &dsl };
    if (tbvk_AllocateDescriptorSets(tb_vk.dev, &dai, &tb_vk.ds)) return 0;
    VkDescriptorBufferInfo dbi = { tb_vk.fbuf, 0, sizeof tb_font };
    VkWriteDescriptorSet wds = { 35, 0, tb_vk.ds, 0, 0, 1, 6, 0, &dbi, 0 };
    tbvk_UpdateDescriptorSets(tb_vk.dev, 1, &wds, 0, 0);
    // плоскости глубины 3D: по TB_GI_CAP на каждый набор, программа пишет их прямо сюда
    void *gmap;
    VkDeviceSize gsz = sizeof(tb_gplane_t) * TB_GI_CAP * TB_GSLOTS;
    if (!tb_vk_buffer(gsz, 0x20, &tb_vk.gpbuf, &gmap)) return 0;   // STORAGE_BUFFER
    tb_gplane = (tb_gplane_t *)gmap;
    VkDescriptorBufferInfo gbi = { tb_vk.gpbuf, 0, gsz };
    VkWriteDescriptorSet gwds = { 35, 0, tb_vk.ds, 2, 0, 1, 7, 0, &gbi, 0 };
    tbvk_UpdateDescriptorSets(tb_vk.dev, 1, &gwds, 0, 0);
    void *tmap;
    VkDeviceSize tsz = sizeof(tb_gtex_t) * TB_GT_CAP * TB_GSLOTS;
    if (!tb_vk_buffer(tsz, 0x20, &tb_vk.gtbuf, &tmap)) return 0;
    tb_gtex = (tb_gtex_t *)tmap;
    VkDescriptorBufferInfo tbi = { tb_vk.gtbuf, 0, tsz };
    VkWriteDescriptorSet twds = { 35, 0, tb_vk.ds, 5, 0, 1, 7, 0, &tbi, 0 };
    tbvk_UpdateDescriptorSets(tb_vk.dev, 1, &twds, 0, 0);
    if (!tb_vk_images()) return 0;
    // записи draw_mesh: по TB_GR_CAP на набор, программа пишет их прямо сюда
    void *rmap;
    VkDeviceSize rsz = sizeof(tb_grec) * TB_GR_CAP * TB_GSLOTS;
    if (!tb_vk_buffer(rsz, 0x20, &tb_vk.grbuf, &rmap)) return 0;
    tb_grec_p = (tb_grec *)rmap;
    VkDescriptorBufferInfo rbi = { tb_vk.grbuf, 0, rsz };
    VkWriteDescriptorSet rwds = { 35, 0, tb_vk.ds, 4, 0, 1, 7, 0, &rbi, 0 };
    tbvk_UpdateDescriptorSets(tb_vk.dev, 1, &rwds, 0, 0);
    if (!tb_vk_meshes()) return 0;
    VkPushConstantRange pcr = { 0x11, 0, sizeof(tb_gpc) };   // VERTEX и FRAGMENT: размер окна, скругление обрезки (+ для сеток: где сетка, записи, экран)
    VkPipelineLayoutCreateInfo plci = { 30, 0, 0, 1, &dsl, 1, &pcr };
    if (tbvk_CreatePipelineLayout(tb_vk.dev, &plci, 0, &tb_vk.pl)) return 0;
    VkShaderModuleCreateInfo smv = { 16, 0, 0, sizeof tb_spv_vert, tb_spv_vert }, smf = { 16, 0, 0, sizeof tb_spv_frag, tb_spv_frag };
    VkShaderModule mv, mf;
    if (tbvk_CreateShaderModule(tb_vk.dev, &smv, 0, &mv) || tbvk_CreateShaderModule(tb_vk.dev, &smf, 0, &mf)) return 0;
    VkPipelineShaderStageCreateInfo st[2] = { { 18, 0, 0, 1, mv, "main", 0 }, { 18, 0, 0, 0x10, mf, "main", 0 } };
    VkVertexInputBindingDescription vb = { 0, sizeof(tb_ginst), 1 };   // INSTANCE
    VkVertexInputAttributeDescription va[3] = { { 0, 0, 108, 0 }, { 1, 0, 102, 16 }, { 2, 0, 101, 24 } };   // R32G32B32A32_SINT, R32G32_SINT, R32G32_UINT
    VkPipelineVertexInputStateCreateInfo vis = { 19, 0, 0, 1, &vb, 3, va };
    VkPipelineInputAssemblyStateCreateInfo ias = { 20, 0, 0, 4, 0 };   // TRIANGLE_STRIP
    VkViewport vp = { 0, 0, (float)tb_gw, (float)tb_gh, 0, 1 };   // меняется в каждом кадре (окно тянут мышью)
    uint32_t dyn[2] = { 0, 1 };   // VIEWPORT, SCISSOR
    VkPipelineDynamicStateCreateInfo dys = { 27, 0, 0, 2, dyn };
    VkRect2D sci = { { 0, 0 }, { (uint32_t)tb_gw, (uint32_t)tb_gh } };
    VkPipelineViewportStateCreateInfo vps = { 22, 0, 0, 1, &vp, 1, &sci };
    VkPipelineRasterizationStateCreateInfo rs = { 23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1.0f };
    VkPipelineMultisampleStateCreateInfo ms = { 24, 0, 0, 1, 0, 0, 0, 0, 0 };
    VkPipelineColorBlendAttachmentState cba = { 1, 1, 7, 0, 1, 7, 0, 0xF };   // альфа кадра — код яркости HDR: фигура над ним возвращает его к 1;
    // смешивание: ONE, ONE_MINUS_SRC_ALPHA (обычные фигуры дают a = 1 и просто кладут цвет)
    VkPipelineColorBlendStateCreateInfo cbs = { 26, 0, 0, 0, 0, 1, &cba, { 0, 0, 0, 0 } };
    // два конвейера: 2D — глубину не трогает и не проверяет; 3D (сетки) — ближе (LESS) рисуется и пишет глубину
    VkPipelineDepthStencilStateCreateInfo z2 = { 25, 0, 0, 0, 0, 7, 0, 0, { 0 }, { 0 }, 0, 1 };
    VkPipelineDepthStencilStateCreateInfo z3 = { 25, 0, 0, 1, 1, 1, 0, 0, { 0 }, { 0 }, 0, 1 };
    VkGraphicsPipelineCreateInfo gci = { 28, 0, 0, 2, st, &vis, &ias, 0, &vps, &rs, &ms, &z2, &cbs, &dys, tb_vk.pl, tb_vk.rp, 0, 0, -1 };
    if (tb_vk_pipes(1, &gci, 0, &tb_vk.pipe)) return 0;
    gci.pDepthStencilState = &z3;
    if (tb_vk_pipes(1, &gci, 0, &tb_vk.pipe3)) return 0;
    // треугольники сеток с картинкой: тот же tb.vert, свой tbt.frag (64-битные целые); нет — сетки без картинок
    VkShaderModuleCreateInfo smt = { 16, 0, 0, sizeof tb_spv_fragt, tb_spv_fragt };
    VkShaderModule mft;
    if (feat[40] && !getenv("TB_GPU_NOTEX") && tbvk_CreateShaderModule(tb_vk.dev, &smt, 0, &mft) == 0) {
        st[1].module = mft;
        tb_gpu_tex = tb_vk_pipes(1, &gci, 0, &tb_vk.pipet) == 0;
        st[1].module = mf;
    }
    // «новые» треугольники 3D: тот же tb.vert, свой tbl.frag; прозрачные — с глубиной, но без записи глубины
    VkShaderModuleCreateInfo sml = { 16, 0, 0, sizeof tb_spv_fragl, tb_spv_fragl };
    VkShaderModule mfl;
    if (feat[40] && !getenv("TB_GPU_NOLIT") && tbvk_CreateShaderModule(tb_vk.dev, &sml, 0, &mfl) == 0) {
        VkPipelineDepthStencilStateCreateInfo za = { 25, 0, 0, 1, 0, 1, 0, 0, { 0 }, { 0 }, 0, 1 };
        st[1].module = mfl;
        tb_gpu_lit = tb_vk_pipes(1, &gci, 0, &tb_vk.pipel) == 0;
        gci.pDepthStencilState = &za;
        if (tb_gpu_lit) tb_gpu_lit = tb_vk_pipes(1, &gci, 0, &tb_vk.pipela) == 0;
        gci.pDepthStencilState = &z3;
        st[1].module = mf;
    }
    // третий: сетки целиком на видеокарте (tb3.vert) — без памяти фигур, всё из сеток и записей
    VkShaderModuleCreateInfo smv3 = { 16, 0, 0, sizeof tb_spv_vert3, tb_spv_vert3 };
    VkShaderModule mv3;
    VkPipelineVertexInputStateCreateInfo vis0 = { 19, 0, 0, 0, 0, 0, 0 };
    if (feat[40] && !getenv("TB_GPU_NOMESH") && tbvk_CreateShaderModule(tb_vk.dev, &smv3, 0, &mv3) == 0) {
        st[0].module = mv3;
        gci.pVertexInputState = &vis0;
        tb_gpu_mesh = tb_vk_pipes(1, &gci, 0, &tb_vk.pipem) == 0;
    }
    for (int s = 0; s < TB_GSLOTS; s++)
        if (!tb_vk_buffer(sizeof(tb_ginst) * TB_GI_CAP, 0x80, &tb_vk.ibuf[s], &tb_vk.imap[s])) return 0;   // VERTEX_BUFFER
    if (!tb_vk_readback()) return 0;
    VkCommandPoolCreateInfo cpi = { 39, 0, 2, tb_vk.qf };   // RESET_COMMAND_BUFFER
    if (tbvk_CreateCommandPool(tb_vk.dev, &cpi, 0, &tb_vk.pool)) return 0;
    VkCommandBufferAllocateInfo cai = { 40, 0, tb_vk.pool, 0, TB_GSLOTS };
    if (tbvk_AllocateCommandBuffers(tb_vk.dev, &cai, tb_vk.cb)) return 0;
    VkFenceCreateInfo fi = { 8, 0, 1 }, si = { 9, 0, 0 };   // SIGNALED: набор свободен с самого начала
    for (int s = 0; s < TB_GSLOTS; s++)
        if (tbvk_CreateFence(tb_vk.dev, &fi, 0, &tb_vk.fence[s]) || tbvk_CreateSemaphore(tb_vk.dev, &si, 0, &tb_vk.sem_get[s])
            || tbvk_CreateSemaphore(tb_vk.dev, &si, 0, &tb_vk.sem_done[s])) return 0;
    tbvk_WaitForFences(tb_vk.dev, 1, &tb_vk.fence[0], 1, ~0ULL);
    tbvk_ResetFences(tb_vk.dev, 1, &tb_vk.fence[0]);
    tb_gi = (tb_ginst *)tb_vk.imap[0];
    if (tb_gpu_mesh) strcat(what, ", 3D тоже на ней");
    tb_gpu_say(what);
    return 1;
}
TB_INL VkImageMemoryBarrier tb_vk_bar(VkImage img, VkFlags sa, VkFlags da, uint32_t ol, uint32_t nl) {
    VkImageMemoryBarrier b = { 45, 0, sa, da, ol, nl, 0xFFFFFFFFu, 0xFFFFFFFFu, img, { 1, 0, 1, 0, 1 } };
    return b;
}
// нарисовать накопленные фигуры; present — ещё и показать кадр в окне
TB_API void tb_gpu_flush(int present) {
    if (!tb_gin && !present && !tb_gpu_first) return;
    if (present && tb_vk.pcache_new) tb_vk_cache_save();   // появились новые конвейеры — в файл (редко: в начале и при новом шейдере)
    if (tb_img_dirty) tb_vk_images();
    if (tb_mesh_gdirty && tb_gpu_mesh) tb_vk_meshes();
    int s = tb_gslot;
    VkCommandBuffer cb = tb_vk.cb[s];
    VkCommandBufferBeginInfo bi = { 42, 0, 1, 0 };   // ONE_TIME_SUBMIT
    tbvk_ResetCommandBuffer(cb, 0);
    tbvk_BeginCommandBuffer(cb, &bi);
    if (tb_gpu_first) {   // первый кадр: чёрный, как calloc у tb_px
        tb_gpu_first = 0;
        VkImageMemoryBarrier b = tb_vk_bar(tb_vk.img, 0, 0x1000, 0, 7);
        tbvk_CmdPipelineBarrier(cb, 1, 0x1000, 0, 0, 0, 0, 0, 1, &b);
        VkClearColorValue zero = { { 0, 0, 0, 1 } };   // альфа 1: множитель яркости HDR = 1
        VkImageSubresourceRange rg = { 1, 0, 1, 0, 1 };
        tbvk_CmdClearColorImage(cb, tb_vk.img, 7, &zero, 1, &rg);
        b = tb_vk_bar(tb_vk.img, 0x1000, 0x80 | 0x100, 7, 2);
        tbvk_CmdPipelineBarrier(cb, 0x1000, 0x400, 0, 0, 0, 0, 0, 1, &b);
    }
    if (tb_gin && tb_vk.zfresh) {   // новая глубина (начало или новый размер окна): в рабочее состояние
        tb_vk.zfresh = 0;
        tb_gzclr = 1;
        VkImageMemoryBarrier b = { 45, 0, 0, 0x200 | 0x400, 0, 3, 0xFFFFFFFFu, 0xFFFFFFFFu, tb_vk.zimg, { 2, 0, 1, 0, 1 } };
        tbvk_CmdPipelineBarrier(cb, 1, 0x100 | 0x200, 0, 0, 0, 0, 0, 1, &b);
    }
    if (tb_gin) {
        VkRenderPassBeginInfo rb = { 43, 0, tb_vk.rp, tb_vk.fb, { { 0, 0 }, { (uint32_t)tb_gw, (uint32_t)tb_gh } }, 0, 0 };
        tbvk_CmdBeginRenderPass(cb, &rb, 0);
        if (tb_gzclr) {   // начало кадра: глубина 3D — «далеко» везде
            tb_gzclr = 0;
            VkClearAttachment za = { 2, 0, { { 1.0f, 0, 0, 0 } } };
            VkClearRect zr = { { { 0, 0 }, { (uint32_t)tb_gw, (uint32_t)tb_gh } }, 0, 1 };
            tbvk_CmdClearAttachments(cb, 1, &za, 1, &zr);
        }
        tbvk_CmdBindPipeline(cb, 0, tb_vk.pipe);
        tbvk_CmdBindDescriptorSets(cb, 0, tb_vk.pl, 0, 1, &tb_vk.ds, 0, 0);
        VkDeviceSize off = 0;
        tbvk_CmdBindVertexBuffers(cb, 0, 1, &tb_vk.ibuf[s], &off);
        memcpy(tb_kcur, tb_kstart, sizeof tb_kcur);
        tb_k2d size = tb_k2d_now();
        tbvk_CmdPushConstants(cb, tb_vk.pl, 0x11, 0, sizeof size, &size);
        VkViewport vp = { 0, 0, (float)tb_gw, (float)tb_gh, 0, 1 };
        VkRect2D sc = { { 0, 0 }, { (uint32_t)tb_gw, (uint32_t)tb_gh } };
        tbvk_CmdSetViewport(cb, 0, 1, &vp);
        tbvk_CmdSetScissor(cb, 0, 1, &sc);
        // подряд идущие фигуры одного вида — одним вызовом: 2D или 3D (свой конвейер);
        // m = 3 — сетка на видеокарте: треугольников × записей, свои постоянные
        int i = 0;
        while (i < tb_gin) {
            if (tb_gi[i].m == 7u) {   // сетка со своими шейдерами (gpu func)
                const tb_ginst *g = &tb_gi[i];
                VkPipeline sp = tb_vk_shpipe(g->y0, g->x1, g->ox);
                if (sp) {
                    tbvk_CmdBindPipeline(cb, 0, sp);
                    tbvk_CmdBindDescriptorSets(cb, 0, tb_vksh.pl, 0, 1, &tb_vksh.ds, 0, 0);
                    VkDeviceSize o0 = 0;
                    tbvk_CmdBindVertexBuffers(cb, 0, 1, &tb_vksh.vb[s][g->x0], &o0);
                    uint32_t ro = (uint32_t)(((size_t)s * TB_SHR_CAP + (size_t)g->x0) * TB_SHR_N);
                    tbvk_CmdPushConstants(cb, tb_vksh.pl, 0x11, 0, 4, &ro);
                    tbvk_CmdDraw(cb, (uint32_t)g->y1, 1, 0, 0);
                    tbvk_CmdBindDescriptorSets(cb, 0, tb_vk.pl, 0, 1, &tb_vk.ds, 0, 0);
                    tbvk_CmdBindVertexBuffers(cb, 0, 1, &tb_vk.ibuf[s], &o0);
                    tbvk_CmdPushConstants(cb, tb_vk.pl, 0x11, 0, sizeof size, &size);
                }
                i++;
                continue;
            }
            if (tb_gi[i].m == 8u) {   // шейдер экрана
                tb_vk_scrpass(cb, s, &tb_gi[i]);
                VkDeviceSize o0 = 0;
                tbvk_CmdBindPipeline(cb, 0, tb_vk.pipe);
                tbvk_CmdBindDescriptorSets(cb, 0, tb_vk.pl, 0, 1, &tb_vk.ds, 0, 0);
                tbvk_CmdBindVertexBuffers(cb, 0, 1, &tb_vk.ibuf[s], &o0);
                tbvk_CmdPushConstants(cb, tb_vk.pl, 0x11, 0, sizeof size, &size);
                i++;
                continue;
            }
            if (tb_gi[i].m == 3u) {
                tb_gpc pc;
                tb_mesh_gpc(&tb_gi[i], s, &pc);
                tbvk_CmdBindPipeline(cb, 0, tb_vk.pipem);
                tbvk_CmdPushConstants(cb, tb_vk.pl, 0x11, 0, sizeof pc, &pc);
                tbvk_CmdDraw(cb, 4, (uint32_t)(pc.ntri * tb_gi[i].y1), 0, 0);
                tbvk_CmdPushConstants(cb, tb_vk.pl, 0x11, 0, sizeof size, &size);
                i++;
                continue;
            }
            if (tb_gi[i].m == 9u) {   // скругление обрезки поменялось
                const tb_ginst *g = &tb_gi[i];
                tb_kcur[0] = g->x0; tb_kcur[1] = g->y0; tb_kcur[2] = g->x1; tb_kcur[3] = g->y1; tb_kcur[4] = g->ox;
                size = tb_k2d_now();
                tbvk_CmdPushConstants(cb, tb_vk.pl, 0x11, 0, sizeof size, &size);
                i++;
                continue;
            }
            int is3 = tb_gkind(tb_gi[i].m), j = i + 1;
            while (j < tb_gin && tb_gi[j].m != 3u && tb_gi[j].m != 7u && tb_gi[j].m != 8u && tb_gi[j].m != 9u && tb_gkind(tb_gi[j].m) == is3) j++;
            tbvk_CmdBindPipeline(cb, 0, is3 == 4 ? tb_vk.pipela : is3 == 3 ? tb_vk.pipel : is3 == 2 ? tb_vk.pipet : is3 ? tb_vk.pipe3 : tb_vk.pipe);
            tbvk_CmdDraw(cb, 4, (uint32_t)(j - i), 0, (uint32_t)i);
            i = j;
        }
        tbvk_CmdEndRenderPass(cb);
    }
    uint32_t idx = 0;
    int shown = 0;
    if (present) {
        VkResult r = tb_vk.sc ? tbvk_AcquireNextImageKHR(tb_vk.dev, tb_vk.sc, ~0ULL, tb_vk.sem_get[s], 0, &idx) : -1000001004;
        if (r == -1000001004 || (!tb_vk.sc && r < 0)) { tb_vk_swapchain(); }   // OUT_OF_DATE: окно поменялось
        else if (r >= 0) shown = 1;
    }
    if (shown || (present && tb_gpu_back)) {
        VkImageMemoryBarrier b = tb_vk_bar(tb_vk.img, 0x100, 0x800, 2, 6);
        tbvk_CmdPipelineBarrier(cb, 0x400, 0x1000, 0, 0, 0, 0, 0, 1, &b);
        if (shown) {
            VkImage si = tb_vk.sc_img[idx];
            b = tb_vk_bar(si, 0, 0x1000, 0, 7);
            tbvk_CmdPipelineBarrier(cb, 0x1000, 0x1000, 0, 0, 0, 0, 0, 1, &b);
            VkImageBlit bl = { { 1, 0, 0, 1 }, { { 0, 0, 0 }, { tb_gw, tb_gh, 1 } }, { 1, 0, 0, 1 },
                { { 0, 0, 0 }, { (int32_t)tb_vk.sc_w, (int32_t)tb_vk.sc_h, 1 } } };
            tbvk_CmdBlitImage(cb, tb_vk.img, 6, si, 7, 1, &bl, 0);   // NEAREST: точки остаются точками
            b = tb_vk_bar(si, 0x1000, 0, 7, 1000001002);              // PRESENT_SRC
            tbvk_CmdPipelineBarrier(cb, 0x1000, 0x2000, 0, 0, 0, 0, 0, 1, &b);
        }
        if (present && tb_gpu_back) {
            VkBufferImageCopy cp = { 0, 0, 0, { 1, 0, 0, 1 }, { 0, 0, 0 }, { (uint32_t)tb_gw, (uint32_t)tb_gh, 1 } };
            tbvk_CmdCopyImageToBuffer(cb, tb_vk.img, 6, tb_vk.rbuf, 1, &cp);
        }
        b = tb_vk_bar(tb_vk.img, 0x800, 0x80 | 0x100, 6, 2);
        tbvk_CmdPipelineBarrier(cb, 0x1000, 0x400, 0, 0, 0, 0, 0, 1, &b);
    }
    tbvk_EndCommandBuffer(cb);
    VkFlags wst = 0x1000;
    VkSubmitInfo si = { 4, 0, shown, &tb_vk.sem_get[s], &wst, 1, &cb, shown, &tb_vk.sem_done[s] };
    tbvk_QueueSubmit(tb_vk.q, 1, &si, tb_vk.fence[s]);
    if (shown) {
        VkPresentInfoKHR pi = { 1000001001, 0, 1, &tb_vk.sem_done[s], 1, &tb_vk.sc, &idx, 0 };
        VkResult r = tbvk_QueuePresentKHR(tb_vk.q, &pi);
        if (r == -1000001004 || r == 1000001003) tb_vk.sc_w = 0;   // пересоздать в следующий раз
    }
    // TB_GPU_CHECK: дождаться этого кадра, чтобы сверить; иначе видеокарта рисует, а мы идём дальше
    if (present && tb_gpu_back) {
        tbvk_WaitForFences(tb_vk.dev, 1, &tb_vk.fence[s], 1, ~0ULL);
        tb_gpu_compare();
    }
    if (shown && tb_vk.sc_w == 0) { tbvk_DeviceWaitIdle(tb_vk.dev); tb_vk_swapchain(); }
    // следующий набор: ждём, только если видеокарта ещё рисует из него кадр трёхкадровой давности
    tb_gslot = (s + 1) % TB_GSLOTS;
    tbvk_WaitForFences(tb_vk.dev, 1, &tb_vk.fence[tb_gslot], 1, ~0ULL);
    tbvk_ResetFences(tb_vk.dev, 1, &tb_vk.fence[tb_gslot]);
    tb_gi = (tb_ginst *)tb_vk.imap[tb_gslot];
    tb_gin = 0;
    memcpy(tb_kstart, tb_krec, sizeof tb_kstart);   // следующий набор начинается с того скругления, что записано
    tb_grn = 0;
    tb_gtn = 0;
    tb_gln = 0;
    if (tb_vksh.ok) { tb_shrecs = tb_vksh.rmap + (size_t)tb_gslot * TB_SHR_CAP * TB_SHR_N; TB_SHB_AT(tb_vksh.rmap); }
    tb_shrn = 0;
    tb_gbatch++;
}
TB_API void tb_gpu_vsync(void) { tbvk_DeviceWaitIdle(tb_vk.dev); tb_vk_swapchain(); }
// память «новых» треугольников появляется при первом таком треугольнике (программам без 3D она не нужна).
// Описание набора можно менять, только когда видеокарта его не читает: ждём её. Карта теней — так же;
// пока её нет, на её месте лежит маленький пустой буфер (шейдер его не читает: у треугольника нет флага теней)
TB_API void tb_gpu_lit_mem(int shadow) {
    if (shadow ? tb_gsm != 0 : tb_glit != 0) return;
    tbvk_DeviceWaitIdle(tb_vk.dev);
    void *map;
    VkDeviceSize sz = shadow ? sizeof(uint32_t) * 2 * TB_SM_N * TB_SM_N * TB_GSLOTS : sizeof(tb_glit_t) * TB_GL_CAP * TB_GSLOTS;
    VkBuffer *b = shadow ? &tb_vk.smbuf : &tb_vk.glbuf;
    if (!tb_vk_buffer(sz, 0x20, b, &map)) { if (!shadow) tb_gpu_lit = 0; return; }
    if (shadow) tb_gsm = (uint32_t *)map; else tb_glit = (tb_glit_t *)map;
    VkDescriptorBufferInfo bi = { *b, 0, sz };
    VkWriteDescriptorSet w = { 35, 0, tb_vk.ds, shadow ? 7u : 6u, 0, 1, 7, 0, &bi, 0 };
    tbvk_UpdateDescriptorSets(tb_vk.dev, 1, &w, 0, 0);
    if (!shadow && !tb_vk.smbuf) {
        void *m2;
        if (!tb_vk_buffer(16, 0x20, &tb_vk.smbuf, &m2)) { tb_gpu_lit = 0; return; }
        VkDescriptorBufferInfo bi2 = { tb_vk.smbuf, 0, 16 };
        VkWriteDescriptorSet w2 = { 35, 0, tb_vk.ds, 7, 0, 1, 7, 0, &bi2, 0 };
        tbvk_UpdateDescriptorSets(tb_vk.dev, 1, &w2, 0, 0);
    }
}
// окно стало размером tb_gw × tb_gh (было ow × oh): новый кадр, старое остаётся в левом верхнем углу
TB_API int tb_gpu_resize(int ow, int oh) {
    tbvk_DeviceWaitIdle(tb_vk.dev);
    VkImage oi = tb_vk.img; VkImageView ov = tb_vk.view; VkFramebuffer of = tb_vk.fb; VkDeviceMemory om = tb_vk.imem;
    VkImage ozi = tb_vk.zimg; VkImageView ozv = tb_vk.zview; VkDeviceMemory ozm = tb_vk.zmem;
    if (!tb_vk_target() || !tb_vk_readback()) return 0;
    if (tb_gpu_first) { ow = oh = 0; }   // старый кадр ещё пустой: копировать нечего
    VkCommandBuffer cb = tb_vk.cb[tb_gslot];
    VkCommandBufferBeginInfo bi = { 42, 0, 1, 0 };
    tbvk_ResetCommandBuffer(cb, 0);
    tbvk_BeginCommandBuffer(cb, &bi);
    VkImageMemoryBarrier b[2] = { tb_vk_bar(tb_vk.img, 0, 0x1000, 0, 7), tb_vk_bar(oi, 0x100, 0x800, 2, 6) };
    tbvk_CmdPipelineBarrier(cb, 0x400 | 0x1000, 0x1000, 0, 0, 0, 0, 0, ow && oh ? 2 : 1, b);
    tb_gpu_first = 0;
    VkClearColorValue zero = { { 0, 0, 0, 1 } };   // альфа 1: множитель яркости HDR = 1
    VkImageSubresourceRange rg = { 1, 0, 1, 0, 1 };
    tbvk_CmdClearColorImage(cb, tb_vk.img, 7, &zero, 1, &rg);
    b[0] = tb_vk_bar(tb_vk.img, 0x1000, 0x1000, 7, 7);
    tbvk_CmdPipelineBarrier(cb, 0x1000, 0x1000, 0, 0, 0, 0, 0, 1, b);
    VkImageCopy cp = { { 1, 0, 0, 1 }, { 0, 0, 0 }, { 1, 0, 0, 1 }, { 0, 0, 0 },
        { (uint32_t)(ow < tb_gw ? ow : tb_gw), (uint32_t)(oh < tb_gh ? oh : tb_gh), 1 } };
    if (ow && oh) tbvk_CmdCopyImage(cb, oi, 6, tb_vk.img, 7, 1, &cp);
    b[0] = tb_vk_bar(tb_vk.img, 0x1000, 0x80 | 0x100, 7, 2);
    tbvk_CmdPipelineBarrier(cb, 0x1000, 0x400, 0, 0, 0, 0, 0, 1, b);
    tbvk_EndCommandBuffer(cb);
    VkSubmitInfo si = { 4, 0, 0, 0, 0, 1, &cb, 0, 0 };
    tbvk_QueueSubmit(tb_vk.q, 1, &si, 0);
    tbvk_DeviceWaitIdle(tb_vk.dev);
    tbvk_DestroyFramebuffer(tb_vk.dev, of, 0);
    tbvk_DestroyImageView(tb_vk.dev, ov, 0);
    tbvk_DestroyImage(tb_vk.dev, oi, 0);
    tbvk_FreeMemory(tb_vk.dev, om, 0);
    tbvk_DestroyImageView(tb_vk.dev, ozv, 0);
    tbvk_DestroyImage(tb_vk.dev, ozi, 0);
    tbvk_FreeMemory(tb_vk.dev, ozm, 0);
    tb_vk_swapchain();
    return 1;
}
#endif
#if defined(TB_BARE)
//@include omnium/kernel/screen.h
TB_API int tb_gpu_sh_ready(void) { return 0; }
TB_API void *tb_gpu_sh_vbuf(void *old, const float *v, long long nfloats) { (void)old; (void)v; (void)nfloats; return 0; }
TB_API void tb_gpu_sh_add(void *vb, int cs, int ps, long long nverts, int nowrite) { (void)vb; (void)cs; (void)ps; (void)nverts; (void)nowrite; }
TB_API int tb_gpu_scr_ready(void) { return 0; }
TB_API void tb_gpu_scr_add(int ps) { (void)ps; }
TB_API uint32_t *tb_gpu_shm(void) { return 0; }
#elif defined(__APPLE__)
#include <objc/message.h>
#include <objc/runtime.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#define TB_MSG(R, o, s) ((R(*)(id, SEL))objc_msgSend)((id)(o), sel_getUid(s))
#define TB_MSG1(R, o, s, A, a) ((R(*)(id, SEL, A))objc_msgSend)((id)(o), sel_getUid(s), a)
#define TB_CLS(n) ((id)objc_getClass(n))
TB_API id tb_nsapp = 0, tb_wnd = 0;
// @@MSL-BEGIN@@
TB_API const char tb_msl[] =
    "#include <metal_stdlib>\n"
    "using namespace metal;\n"
    "// то же, что tb.vert и tb.frag (Vulkan), только для Metal на Mac\n"
    "struct TbInst { int4 q; int2 o; uint2 cm; };\n"
    "struct TbV { float4 pos [[position]]; int2 o [[flat]]; uint2 cm [[flat]]; int4 q [[flat]]; uint4 p [[flat]]; };   // p — плоскость глубины (tb_vert3)\n"
    "vertex TbV tb_vert(uint vid [[vertex_id]], uint iid [[instance_id]],\n"
    "                   const device TbInst *ins [[buffer(0)]], constant float2 &size [[buffer(1)]]) {\n"
    "    TbInst t = ins[iid];\n"
    "    int4 b = t.q;\n"
    "    if (t.cm.y != 0u && (t.cm.y >> 30) == 0u) {   // треугольник (2D и 3D): квадрат вокруг трёх углов, внутри решает tb_frag\n"
    "        b.xy = min(min(t.q.xy, t.q.zw), t.o) >> 4;   // углы — в 1/16 точки\n"
    "        b.zw = (max(max(t.q.xy, t.q.zw), t.o) >> 4) + 1;\n"
    "        b = clamp(b, int4(0), int4(int(size.x), int(size.y), int(size.x), int(size.y)));\n"
    "    }\n"
    "    float2 p = float2((vid & 1) ? b.z : b.x, (vid & 2) ? b.w : b.y);\n"
    "    TbV out;\n"
    "    out.pos = float4(p.x / size.x * 2.0 - 1.0, 1.0 - p.y / size.y * 2.0, 0.0, 1.0);\n"
    "    out.o = t.o;\n"
    "    out.cm = t.cm;\n"
    "    out.q = t.q;\n"
    "    out.p = uint4(0u);\n"
    "    return out;\n"
    "}\n"
    "// сторона a→b треугольника: то же правило, что tb_tri_edge в runtime.h\n"
    "static bool tb_edge(int2 a, int2 b, int2 p) {\n"
    "    long ex = long(b.x - a.x), ey = long(b.y - a.y), e = ex * long(32 * p.y + 16 - 2 * a.y) - ey * long(32 * p.x + 16 - 2 * a.x);   // углы × 16\n"
    "    return e > 0 || (e == 0 && (ey > 0 || (ey == 0 && ex < 0)));\n"
    "}\n"
    "// целый корень и покрытие угла / тени — те же формулы, что tb_isqrt, tb_round_cov, tb_shadow_a в runtime.h\n"
    "static uint tb_isq(uint n) {\n"
    "    uint s = uint(sqrt(float(n)));\n"
    "    while (s * s > n) s--;\n"
    "    while ((s + 1u) * (s + 1u) <= n) s++;\n"
    "    return s;\n"
    "}\n"
    "static uint tb_round_cov(uint q, int r) {\n"
    "    int lo = 2 * r - 1, hi = 2 * r + 1;\n"
    "    if (lo >= 0 && q <= uint(lo * lo)) return 255u;\n"
    "    if (q >= uint(hi * hi)) return 0u;\n"
    "    int v = max((2 * r + 1) * 64 - int(tb_isq(q * 4096u)), 0);\n"
    "    return uint(min((v * 255 + 64) / 128, 255));\n"
    "}\n"
    "static uint tb_shadow_a(uint q, int r, int size, uint ca) {\n"
    "    if (q <= uint(4 * r * r)) return ca;\n"
    "    if (q >= uint(4 * (r + size) * (r + size))) return 0u;\n"
    "    int g = clamp(((r + size) * 128 - int(tb_isq(q * 4096u))) >> 3, 0, size * 16);\n"
    "    uint S = uint(size * 16);\n"
    "    return (ca * uint(g) * uint(g) + S * S / 2u) / (S * S);\n"
    "}\n"
    "struct TbOut { float4 c [[color(0)]]; float d [[depth(any)]]; };\n"
    "// скругление обрезки (clip_round): углы прямоугольника k срезаны по кругу радиуса r; r = 0 — нет (tb_kcov в runtime.h)\n"
    "struct TbK { int4 k; int r; };\n"
    "static uint tb_kcov(int2 p, constant TbK &kc) {\n"
    "    int r = kc.r, ox, oy;\n"
    "    if (p.x < kc.k.x + r) ox = kc.k.x + r; else if (p.x >= kc.k.z - r) ox = kc.k.z - r; else return 255u;\n"
    "    if (p.y < kc.k.y + r) oy = kc.k.y + r; else if (p.y >= kc.k.w - r) oy = kc.k.w - r; else return 255u;\n"
    "    int dx = 2 * (p.x - ox) + 1, dy = 2 * (p.y - oy) + 1;\n"
    "    return tb_round_cov(uint(dx * dx + dy * dy), r);\n"
    "}\n"
    "fragment TbOut tb_frag(TbV v [[stage_in]], constant uint4 *font [[buffer(0)]], const device uint *img [[buffer(1)]],\n"
    "                       const device uint4 *pl [[buffer(2)]], constant TbK &kc [[buffer(14)]]) {\n"
    "    int2 p = int2(v.pos.xy);\n"
    "    uint m = v.cm.y, k = m >> 30;\n"
    "    float depth = 0.0;\n"
    "    uint a = 255u;   // прямоугольник и круг: старший байт цвета — прозрачность (rgba)\n"
    "    if ((k == 0u && m == 0u) || k == 1u) a = 255u - (v.cm.x >> 24);\n"
    "    if (m != 0u && k == 0u) {   // треугольник: m = 1 — плоский, m = 2 | (место << 2) — из сетки (3D), m = 3 — сетка с видеокарты (tb_vert3)\n"
    "        if (!tb_edge(v.q.xy, v.q.zw, p) || !tb_edge(v.q.zw, v.o, p) || !tb_edge(v.o, v.q.xy, p)) discard_fragment();\n"
    "        if ((m & 2u) != 0u) {   // глубина: та же целая формула, что tb_tri3_depth в runtime.h\n"
    "            uint4 P = m == 3u ? v.p : pl[m >> 2];\n"
    "            uint kk = P.z + P.x * uint(2 * p.x + 1) + P.y * uint(2 * p.y + 1);\n"
    "            depth = float(clamp(as_type<int>(kk) >> 6, 0, 16777215)) / 16777216.0;\n"
    "        }\n"
    "    } else if (k == 1u) {\n"
    "        int i = p.x - v.o.x, j = p.y - v.o.y;\n"
    "        if ((m & (3u << 28)) == 0u) {\n"
    "            int r = int(m & 0x3FFFFFu);\n"
    "            if (i * i + j * j > r * r + r) discard_fragment();\n"
    "        } else {   // сглаженный угол (бит 29) или угол тени (бит 28): центр v.o — угол между точками\n"
    "            int dx = 2 * i + 1, dy = 2 * j + 1;\n"
    "            uint q = uint(dx * dx + dy * dy);\n"
    "            if ((m & (1u << 29)) != 0u) a = (tb_round_cov(q, int(m & 2047u)) * a + 127u) / 255u;\n"
    "            else a = tb_shadow_a(q, int(m & 2047u), int((m >> 11) & 2047u), a);\n"
    "        }\n"
    "    } else if (k == 2u) {\n"
    "        int s = int(m & 0x3FFFFFu), cx = (p.x - v.o.x) / s, ry = (p.y - v.o.y) / s;\n"
    "        uint g = (m >> 22) & 255u;\n"
    "        uint b = (font[g][ry >> 2] >> (uint(ry & 3) * 8u)) & 255u;\n"
    "        if ((b & (0x80u >> uint(cx))) == 0u) discard_fragment();\n"
    "    }\n"
    "    if (a == 0u) discard_fragment();\n"
    "    uint c = v.cm.x;\n"
    "    if (k == 3u) {\n"
    "        uint px = img[v.cm.x + uint(p.y - v.o.y) * (m & 0x3FFFFFu) + uint(p.x - v.o.x)];\n"
    "        a = px >> 24;\n"
    "        if ((m & (1u << 29)) != 0u) { if (a == 0u) discard_fragment(); }   // буква шрифта: смешать с фоном\n"
    "        else { if (a < 128u) discard_fragment(); a = 255u; }\n"
    "        c = px;\n"
    "    }\n"
    "    if (kc.r > 0 && !(k == 0u && (m & 2u) != 0u)) {   // 2D под скруглённой обрезкой (3D её не слушает)\n"
    "        a = (a * tb_kcov(p, kc) + 127u) / 255u;\n"
    "        if (a == 0u) discard_fragment();\n"
    "    }\n"
    "    TbOut o;\n"
    "    // смешивание One, OneMinusSourceAlpha: своя часть цвета (c * a / 255) — целыми числами здесь, как tb_draw_image_a\n"
    "    uint3 kk = (uint3((c >> 16) & 255u, (c >> 8) & 255u, c & 255u) * a + 127u) / 255u;\n"
    "    o.c = float4(float3(kk), float(a)) / 255.0;\n"
    "    o.d = depth;\n"
    "    return o;\n"
    "}\n";
TB_API const char tb_msl3[] =
    "// 3D на видеокарте (Mac): то же, что tb3.vert — целые числа, та же формула, что tb_m3_* в runtime.h.\n"
    "// Собирается отдельно, вместе с tb.metal: не собралось — сетки считает процессор, как раньше\n"
    "struct TbL3 { long x, y, z; };   // три целых по 64 бита\n"
    "struct TbPC { float2 size; int tbase, ntri, rbase, f, gw, gh, cull; };\n"
    "static long tb_fdiv(long a, long b) {   // деление с округлением вниз (b > 0)\n"
    "    if (a >= 0) return long(ulong(a) / ulong(b));\n"
    "    return -long((ulong(-a) + ulong(b) - 1ul) / ulong(b));\n"
    "}\n"
    "static TbL3 tb_corner(int4 p, const device int4 *rec, int ri, constant TbPC &pc) {\n"
    "    long c[3];\n"
    "    for (int k = 0; k < 3; k++) {\n"
    "        int4 m = rec[ri + k];\n"
    "        c[k] = ((long(m.x) * long(p.x) + long(m.y) * long(p.y) + long(m.z) * long(p.z)) >> 30) + long(m.w);\n"
    "    }\n"
    "    long f = long(pc.f);\n"
    "    TbL3 o;\n"
    "    o.x = (long(pc.gw) + tb_fdiv(f * c[0], c[2]) + 8) >> 4;   // в 1/16 точки\n"
    "    o.y = (long(pc.gh) - tb_fdiv(f * c[1], c[2]) + 8) >> 4;\n"
    "    o.z = 16777216 - tb_fdiv(long(205) << 24, c[2]);\n"
    "    return o;\n"
    "}\n"
    "vertex TbV tb_vert3(uint vid [[vertex_id]], uint iid [[instance_id]], constant TbPC &pc [[buffer(1)]],\n"
    "                    const device int4 *mesh [[buffer(3)]], const device int4 *rec [[buffer(4)]]) {\n"
    "    int ii = int(iid), d = ii / pc.ntri, t = ii - d * pc.ntri;\n"
    "    int4 tr = mesh[pc.tbase + 2 * t], nr = mesh[pc.tbase + 2 * t + 1];\n"
    "    int ri = pc.rbase + d * 4;\n"
    "    TbL3 a = tb_corner(mesh[tr.x], rec, ri, pc), b = tb_corner(mesh[tr.y], rec, ri, pc), c = tb_corner(mesh[tr.z], rec, ri, pc);\n"
    "    long area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);\n"
    "    bool skip = area == 0 || (pc.cull > 0 && area > 0) || (pc.cull < 0 && area < 0);\n"
    "    // свет (tb_shade): грань к солнцу ярче; со спины — от обратной стороны\n"
    "    uint col = uint(tr.w) & 0xFFFFFFu;\n"
    "    int4 L = rec[ri + 3];\n"
    "    if (L.w >= 0) {\n"
    "        int s = nr.x * L.x + nr.y * L.y + nr.z * L.z;\n"
    "        if (area < 0) s = -s;\n"
    "        if (s < 0) s = 0;\n"
    "        uint k = uint(L.w + (((256 - L.w) * (s >> 14)) >> 14));\n"
    "        col = ((((col >> 16) & 255u) * k + 128u) >> 8) << 16 | ((((col >> 8) & 255u) * k + 128u) >> 8) << 8 | (((col & 255u) * k + 128u) >> 8);\n"
    "    }\n"
    "    if (area < 0) { TbL3 k = b; b = c; c = k; area = -area; }\n"
    "    if (skip) area = 1;\n"
    "    long e1x = b.x - a.x, e1y = b.y - a.y, e2x = c.x - a.x, e2y = c.y - a.y, d1 = b.z - a.z, d2 = c.z - a.z;\n"
    "    long A = tb_fdiv(1024 * (d1 * e2y - d2 * e1y) + area, 2 * area), B = tb_fdiv(1024 * (d2 * e1x - d1 * e2x) + area, 2 * area);\n"
    "    long C = 64 * a.z - tb_fdiv(2 * A * a.x + 2 * B * a.y, 16);\n"
    "    int4 q = int4(int(a.x), int(a.y), int(b.x), int(b.y));\n"
    "    int2 o = int2(int(c.x), int(c.y));\n"
    "    int4 bb;\n"
    "    bb.xy = min(min(q.xy, q.zw), o) >> 4;\n"
    "    bb.zw = (max(max(q.xy, q.zw), o) >> 4) + 1;\n"
    "    bb = clamp(bb, int4(0), int4(int(pc.size.x), int(pc.size.y), int(pc.size.x), int(pc.size.y)));\n"
    "    if (skip) bb = int4(0);\n"
    "    float2 p = float2((vid & 1) ? bb.z : bb.x, (vid & 2) ? bb.w : bb.y);\n"
    "    TbV out;\n"
    "    out.pos = float4(p.x / pc.size.x * 2.0 - 1.0, 1.0 - p.y / pc.size.y * 2.0, 0.0, 1.0);\n"
    "    out.o = o;\n"
    "    out.cm = uint2(col, 3u);\n"
    "    out.q = q;\n"
    "    out.p = uint4(uint(ulong(A) & 0xFFFFFFFFul), uint(ulong(B) & 0xFFFFFFFFul), uint(ulong(C) & 0xFFFFFFFFul), 0u);\n"
    "    return out;\n"
    "}\n"
    "// треугольник сетки с картинкой (mesh_image): то же, что tbt.frag — W = (2^24 - глубина) >> 4, u = (плоскость u·W) / W\n"
    "static long tb_i64(int lo, int hi) { return (long(hi) << 32) | long(uint(lo)); }\n"
    "fragment TbOut tb_fragt(TbV v [[stage_in]], const device uint *img [[buffer(1)]], const device uint4 *pl [[buffer(2)]],\n"
    "                        const device int4 *tex [[buffer(5)]]) {\n"
    "    int2 p = int2(v.pos.xy);\n"
    "    if (!tb_edge(v.q.xy, v.q.zw, p) || !tb_edge(v.q.zw, v.o, p) || !tb_edge(v.o, v.q.xy, p)) discard_fragment();\n"
    "    uint4 P = pl[(v.cm.y & ~(1u << 29)) >> 2];\n"
    "    uint kk = P.z + P.x * uint(2 * p.x + 1) + P.y * uint(2 * p.y + 1);\n"
    "    int d = clamp(as_type<int>(kk) >> 6, 0, 16777215);\n"
    "    int r = int(P.w) * 4;\n"
    "    int4 t0 = tex[r], t1 = tex[r + 1], t2 = tex[r + 2], t3 = tex[r + 3];\n"
    "    long au = tb_i64(t0.x, t0.y), bu = tb_i64(t0.z, t0.w), cu = tb_i64(t1.x, t1.y), av = tb_i64(t1.z, t1.w), bv = tb_i64(t2.x, t2.y), cv = tb_i64(t2.z, t2.w);\n"
    "    long W = long((16777216 - d) >> 4);\n"
    "    if (W < 1) W = 1;\n"
    "    long X = long(2 * p.x + 1), Y = long(2 * p.y + 1);\n"
    "    long su = (cu + au * X + bu * Y) >> 6, sv = (cv + av * X + bv * Y) >> 6;\n"
    "    long w = long(uint(t3.y)), h = long(uint(t3.z));\n"
    "    long u = tb_fdiv(tb_fdiv(su, W), 16), vv = tb_fdiv(tb_fdiv(sv, W), 16);\n"
    "    u -= tb_fdiv(u, w) * w;\n"
    "    vv -= tb_fdiv(vv, h) * h;\n"
    "    uint tp = img[uint(t3.x) + uint(vv) * uint(w) + uint(u)];\n"
    "    if ((tp >> 24) < 128u) discard_fragment();\n"
    "    uint c = v.cm.x;\n"
    "    uint3 k = (uint3((tp >> 16) & 255u, (tp >> 8) & 255u, tp & 255u) * uint3((c >> 16) & 255u, (c >> 8) & 255u, c & 255u) + 127u) / 255u;\n"
    "    TbOut o;\n"
    "    o.c = float4(float3(k), 255.0) / 255.0;\n"
    "    o.d = float(d) / 16777216.0;\n"
    "    return o;\n"
    "}\n"
    "// «новый» треугольник 3D (свет по углам, тени, туман, прозрачность): то же, что tbl.frag и tb_lit_px в runtime.h\n"
    "static long tb_ledge(int2 a, int2 b, int2 p) {\n"
    "    return (long(b.x - a.x) * long(32 * p.y + 16 - 2 * a.y) - long(b.y - a.y) * long(32 * p.x + 16 - 2 * a.x)) >> 8;\n"
    "}\n"
    "fragment TbOut tb_fragl(TbV v [[stage_in]], const device uint *img [[buffer(1)]], const device uint4 *pl [[buffer(2)]],\n"
    "                        const device int4 *tex [[buffer(5)]], const device int *lit [[buffer(6)]], const device uint *sm [[buffer(7)]]) {\n"
    "    int2 p = int2(v.pos.xy);\n"
    "    int2 A = v.q.xy, B = v.q.zw, C = v.o;\n"
    "    if (!tb_edge(A, B, p) || !tb_edge(B, C, p) || !tb_edge(C, A, p)) discard_fragment();\n"
    "    uint4 P = pl[(v.cm.y & 0x07FFFFFFu) >> 2];\n"
    "    uint kk = P.z + P.x * uint(2 * p.x + 1) + P.y * uint(2 * p.y + 1);\n"
    "    int d = clamp(as_type<int>(kk) >> 6, 0, 16777215);\n"
    "    int R = int(P.w) * 48;\n"
    "    int flags = lit[R + 3];\n"
    "    uint base = v.cm.x;\n"
    "    int ti = lit[R + 43];\n"
    "    if (ti >= 0) {\n"
    "        int r = ti * 4;\n"
    "        int4 t0 = tex[r], t1 = tex[r + 1], t2 = tex[r + 2], t3 = tex[r + 3];\n"
    "        long au = tb_i64(t0.x, t0.y), bu = tb_i64(t0.z, t0.w), cu = tb_i64(t1.x, t1.y), av = tb_i64(t1.z, t1.w), bv = tb_i64(t2.x, t2.y), cv = tb_i64(t2.z, t2.w);\n"
    "        long W = long((16777216 - d) >> 4);\n"
    "        if (W < 1) W = 1;\n"
    "        long X = long(2 * p.x + 1), Y = long(2 * p.y + 1);\n"
    "        long su = (cu + au * X + bu * Y) >> 6, sv = (cv + av * X + bv * Y) >> 6;\n"
    "        long w = long(uint(t3.y)), h = long(uint(t3.z));\n"
    "        long u = tb_fdiv(tb_fdiv(su, W), 16), vv = tb_fdiv(tb_fdiv(sv, W), 16);\n"
    "        u -= tb_fdiv(u, w) * w;\n"
    "        vv -= tb_fdiv(vv, h) * h;\n"
    "        uint tp = img[uint(t3.x) + uint(vv) * uint(w) + uint(u)];\n"
    "        if ((tp >> 24) < 128u) discard_fragment();\n"
    "        base = ((((tp >> 16) & 255u) * ((base >> 16) & 255u) + 127u) / 255u) << 16 | ((((tp >> 8) & 255u) * ((base >> 8) & 255u) + 127u) / 255u) << 8\n"
    "             | (((tp & 255u) * (base & 255u) + 127u) / 255u);\n"
    "    }\n"
    "    long e0 = tb_ledge(B, C, p), e1 = tb_ledge(C, A, p), e2 = tb_ledge(A, B, p);\n"
    "    long dn = e0 * long(lit[R]) + e1 * long(lit[R + 1]) + e2 * long(lit[R + 2]);\n"
    "    if (dn < 1) dn = 1;\n"
    "    long val[11];\n"
    "    int nv = (flags & 1) != 0 ? 11 : 8;\n"
    "    for (int k = 0; k < nv; k++)\n"
    "        val[k] = tb_fdiv(e0 * long(lit[R + 4 + k]) + e1 * long(lit[R + 16 + k]) + e2 * long(lit[R + 28 + k]), dn);\n"
    "    long sh = 256;\n"
    "    if ((flags & 1) != 0) {\n"
    "        long N = long(lit[R + 44]), lx = val[8] - 8, ly = val[9] - 8, ld = val[10], mb = long(lit[R + 45]);\n"
    "        long nx = (val[8] - long(lit[R + 46])) * 4 - 8, ny = (val[9] - long(lit[R + 47])) * 4 - 8;\n"
    "        if ((nx >> 4) >= 1 && (nx >> 4) + 2 < N && (ny >> 4) >= 1 && (ny >> 4) + 2 < N) { lx = nx; ly = ny; mb += N * N; }\n"
    "        long ix = lx >> 4, fx = lx & 15, iy = ly >> 4, fy = ly & 15;\n"
    "        sh = 0;\n"
    "        for (int k = 0; k < 16; k++) {\n"
    "            long a = long(k & 3), b = long(k >> 2), i = ix - 1 + a, j = iy - 1 + b;\n"
    "            long w = (a == 0 ? 16 - fx : a == 3 ? fx : 16) * (b == 0 ? 16 - fy : b == 3 ? fy : 16);\n"
    "            if (i < 0 || j < 0 || i >= N || j >= N || ld <= long(sm[uint(mb + j * N + i)])) sh += w;\n"
    "        }\n"
    "        sh = (sh * 256 + 1152) / 2304;\n"
    "    }\n"
    "    long ft = 0;\n"
    "    if ((flags & 2) != 0) {\n"
    "        long zq = tb_fdiv(long(205) << 24, 16777216 - long(d)), fn = long(lit[R + 41]), ff = long(lit[R + 42]);\n"
    "        ft = zq <= fn ? 0 : zq >= ff ? 256 : (zq - fn) * 256 / (ff - fn);\n"
    "    }\n"
    "    uint a = uint(flags >> 8) & 255u, fc = uint(lit[R + 40]);\n"
    "    uint3 o;\n"
    "    for (int k = 0; k < 3; k++) {\n"
    "        int s = 16 - 8 * k;\n"
    "        long cb = long((base >> uint(s)) & 255u), M = val[k] + ((val[6] * sh) >> 8), Ad = val[3 + k] + ((val[7] * sh) >> 8);\n"
    "        long r = ((cb * M + 128) >> 8) + ((Ad + 8) >> 4);\n"
    "        if (r > 255) r = 255;\n"
    "        if ((flags & 2) != 0) r = (r * (256 - ft) + long((fc >> uint(s)) & 255u) * ft + 128) >> 8;\n"
    "        o[k] = uint(r);\n"
    "    }\n"
    "    uint3 k3 = (o * a + 127u) / 255u;\n"
    "    TbOut out;\n"
    "    out.c = float4(float3(k3), float(a)) / 255.0;\n"
    "    out.d = float(d) / 16777216.0;\n"
    "    return out;\n"
    "}\n";
// @@MSL-END@@
TB_API const unsigned char tb_mac_keys[128] = {
    [0]='A',[1]='S',[2]='D',[3]='F',[4]='H',[5]='G',[6]='Z',[7]='X',[8]='C',[9]='V',[11]='B',[12]='Q',[13]='W',
    [14]='E',[15]='R',[16]='Y',[17]='T',[18]='1',[19]='2',[20]='3',[21]='4',[22]='6',[23]='5',[25]='9',[26]='7',
    [28]='8',[29]='0',[31]='O',[32]='U',[34]='I',[35]='P',[36]=TB_K_ENTER,[37]='L',[38]='J',[40]='K',[45]='N',
    [46]='M',[48]=TB_K_TAB,[49]=TB_K_SPACE,[51]=TB_K_BACK,[53]=TB_K_ESC,[56]=TB_K_SHIFT,[60]=TB_K_SHIFT,
    [76]=TB_K_ENTER,[123]=TB_K_LEFT,[124]=TB_K_RIGHT,[125]=TB_K_DOWN,[126]=TB_K_UP,
    [27]='-',[24]='=',[33]='[',[30]=']',[41]=';',[39]='\'',[43]=',',[47]='.',[44]='/',[50]='`',[42]='\\',
    [117]=TB_K_DEL,[115]=TB_K_HOME,[119]=TB_K_END,[116]=TB_K_PGUP,[121]=TB_K_PGDN,
    [122]=TB_K_F1,[120]=TB_K_F1+1,[99]=TB_K_F1+2,[118]=TB_K_F1+3,[96]=TB_K_F1+4,[97]=TB_K_F1+5,
    [98]=TB_K_F1+6,[100]=TB_K_F1+7,[101]=TB_K_F1+8,[109]=TB_K_F1+9,[103]=TB_K_F1+10,[111]=TB_K_F1+11 };
// кадр отдаём слою окна готовой картинкой: масштаб под Retina делает видеокарта,
// цвета в пространстве экрана — без пересчёта каждой точки
// CGBitmapContextCreateImage делал копию при записи: каждая новая точка в кадре
// стоила копии страницы памяти. Теперь три своих буфера по кругу: кадр копируется
// одним memcpy, а картинка смотрит прямо в буфер, без копий внутри системы.
TB_API CGColorSpaceRef tb_cgspace = 0;
TB_API uint32_t *tb_pres[3];
TB_API int tb_pres_i = 0;
TB_API id tb_layer = 0;
TB_API BOOL tb_nswnd_close(id v, SEL s, id w) { (void)v; (void)s; int k = tb_wfind((uintptr_t)w); tb_wmark_closed(k >= 0 ? k : 0); return YES; }
TB_API double tb_gfx_scale(void) {
    id scr = TB_MSG(id, TB_CLS("NSScreen"), "mainScreen");
    return scr ? TB_MSG(double, scr, "backingScaleFactor") : 1;
}
// буфер обмена Mac: NSPasteboard, текст UTF-8
extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *);
TB_API id tb_ns_str(const char *s) { return TB_MSG1(id, TB_CLS("NSString"), "stringWithUTF8String:", const char *, s); }
TB_API char *tb_gfx_clip_get(void) {
    void *pool = objc_autoreleasePoolPush();
    id pb = TB_MSG(id, TB_CLS("NSPasteboard"), "generalPasteboard");
    id str = pb ? TB_MSG1(id, pb, "stringForType:", id, tb_ns_str("public.utf8-plain-text")) : 0;
    const char *u = str ? TB_MSG(const char *, str, "UTF8String") : 0;
    char *out = u ? strdup(u) : 0;
    objc_autoreleasePoolPop(pool);
    return out;
}
TB_API void tb_gfx_clip_set(const char *s) {
    void *pool = objc_autoreleasePoolPush();
    id pb = TB_MSG(id, TB_CLS("NSPasteboard"), "generalPasteboard");
    if (pb) {
        TB_MSG(long, pb, "clearContents");
        ((BOOL (*)(id, SEL, id, id))objc_msgSend)(pb, sel_getUid("setString:forType:"), tb_ns_str(s), tb_ns_str("public.utf8-plain-text"));
    }
    objc_autoreleasePoolPop(pool);
}
// курсор Mac: ставится заново каждый кадр (AppKit сам возвращает стрелку, когда мышь входит в окно)
TB_API int tb_mac_cur = 0, tb_mac_hidden = 0;
TB_API void tb_mac_cursor_apply(void) {
    static const char *names[7] = { "arrowCursor", "pointingHandCursor", "IBeamCursor", "openHandCursor", "resizeLeftRightCursor", "resizeUpDownCursor", "arrowCursor" };
    if (tb_mac_cur == 7) { if (!tb_mac_hidden) { TB_MSG(void, TB_CLS("NSCursor"), "hide"); tb_mac_hidden = 1; } return; }
    if (tb_mac_hidden) { TB_MSG(void, TB_CLS("NSCursor"), "unhide"); tb_mac_hidden = 0; }
    if (tb_mac_cur == 0) return;   // обычная стрелка — её ставит сам Mac
    id c = TB_MSG(id, TB_CLS("NSCursor"), names[tb_mac_cur]);
    if (c) TB_MSG(void, c, "set");
}
TB_API void tb_gfx_cursor(int k) {
    int was = tb_mac_cur;
    tb_mac_cur = k;
    if (k == 0 && was != 0 && was != 7) TB_MSG(void, TB_MSG(id, TB_CLS("NSCursor"), "arrowCursor"), "set");
    tb_mac_cursor_apply();
}
// ---------- Metal (Mac) ----------
// Metal зовём так же, как Cocoa: через objc_msgSend. Шейдер (tb_msl выше, compiler/gpu/tb.metal)
// Mac переводит сам при запуске. Сама библиотека Metal грузится через dlopen: нет её — процессор.
extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *);
typedef struct { unsigned long x, y, z; } tb_mtl3;          // MTLOrigin и MTLSize
typedef struct { double r, g, b, a; } tb_mtl_color;         // MTLClearColor
TB_API struct { id dev, queue, pso, tex, ibuf[TB_GSLOTS], cbs[TB_GSLOTS], fbuf, rbuf, pbuf, layer, ztex, zs2, zs3, gpbuf,
    psom, mbuf, grbuf, psot, gtbuf, psol, zsa, glbuf, smbuf; } tb_mtl;   // psom — сетки на видеокарте (tb_vert3), mbuf — сетки, grbuf — записи draw_mesh
// дождаться всех кадров, которые видеокарта ещё рисует
TB_API void tb_mtl_idle(void) {
    for (int s = 0; s < TB_GSLOTS; s++)
        if (tb_mtl.cbs[s]) { TB_MSG(void, tb_mtl.cbs[s], "waitUntilCompleted"); TB_MSG(void, tb_mtl.cbs[s], "release"); tb_mtl.cbs[s] = 0; }
}
// картинки поменялись (load_image): все точки — в новый буфер видеокарты
TB_API int tb_mtl_images(void) {
    tb_mtl_idle();
    if (tb_mtl.pbuf) TB_MSG(void, tb_mtl.pbuf, "release");
    unsigned long sz = tb_imgpx_n * 4 > 16 ? tb_imgpx_n * 4 : 16;
    tb_mtl.pbuf = ((id (*)(id, SEL, unsigned long, unsigned long))objc_msgSend)(tb_mtl.dev, sel_getUid("newBufferWithLength:options:"), sz, 0);
    if (!tb_mtl.pbuf) return 0;
    if (tb_imgpx_n) memcpy(TB_MSG(void *, tb_mtl.pbuf, "contents"), tb_imgpx, tb_imgpx_n * 4);
    tb_img_dirty = 0;
    return 1;
}
// сетки поменялись (mesh_add): все сетки — в новый буфер видеокарты
TB_API int tb_mtl_meshes(void) {
    tb_mtl_idle();
    if (tb_mtl.mbuf) TB_MSG(void, tb_mtl.mbuf, "release");
    long long n = tb_mesh_pack(0);
    unsigned long sz = n > 0 ? (unsigned long)n * 16 : 16;
    tb_mtl.mbuf = ((id (*)(id, SEL, unsigned long, unsigned long))objc_msgSend)(tb_mtl.dev, sel_getUid("newBufferWithLength:options:"), sz, 0);
    if (!tb_mtl.mbuf) return 0;
    if (n > 0) tb_mesh_pack((int32_t *)TB_MSG(void *, tb_mtl.mbuf, "contents"));
    tb_mesh_gdirty = 0;
    return 1;
}
TB_API void tb_gpu_vsync(void) { TB_MSG1(void, tb_mtl.layer, "setDisplaySyncEnabled:", BOOL, tb_gpu_nosync ? NO : YES); }
// свой кадр на видеокарте размером tb_gw × tb_gh
TB_API id tb_mtl_texture(void) {
    id td = ((id (*)(id, SEL, unsigned long, unsigned long, unsigned long, BOOL))objc_msgSend)(TB_CLS("MTLTextureDescriptor"),
        sel_getUid("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"), 80, (unsigned long)tb_gw, (unsigned long)tb_gh, NO);
    TB_MSG1(void, td, "setUsage:", unsigned long, 1 | 4);      // ShaderRead | RenderTarget
    TB_MSG1(void, td, "setStorageMode:", unsigned long, 2);    // Private: только на видеокарте
    return TB_MSG1(id, tb_mtl.dev, "newTextureWithDescriptor:", id, td);
}
// глубина для 3D (Depth32Float), только на видеокарте
TB_API id tb_mtl_ztex(void) {
    id td = ((id (*)(id, SEL, unsigned long, unsigned long, unsigned long, BOOL))objc_msgSend)(TB_CLS("MTLTextureDescriptor"),
        sel_getUid("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"), 252, (unsigned long)tb_gw, (unsigned long)tb_gh, NO);
    TB_MSG1(void, td, "setUsage:", unsigned long, 4);          // RenderTarget
    TB_MSG1(void, td, "setStorageMode:", unsigned long, 2);    // Private
    return TB_MSG1(id, tb_mtl.dev, "newTextureWithDescriptor:", id, td);
}
// правило глубины: 2D — не трогает (Always, без записи); 3D — ближе рисуется (Less) и пишет глубину
TB_API id tb_mtl_zstate(unsigned long cmp, BOOL write) {
    id d = TB_MSG(id, TB_MSG(id, TB_CLS("MTLDepthStencilDescriptor"), "alloc"), "init");
    TB_MSG1(void, d, "setDepthCompareFunction:", unsigned long, cmp);
    TB_MSG1(void, d, "setDepthWriteEnabled:", BOOL, write);
    id st = TB_MSG1(id, tb_mtl.dev, "newDepthStencilStateWithDescriptor:", id, d);
    TB_MSG(void, d, "release");
    return st;
}
// память «новых» треугольников и карт теней — при первом таком треугольнике
TB_API void tb_gpu_lit_mem(int shadow) {
    if (shadow ? tb_gsm != 0 : tb_glit != 0) return;
    unsigned long sz = shadow ? sizeof(uint32_t) * 2 * TB_SM_N * TB_SM_N * TB_GSLOTS : sizeof(tb_glit_t) * TB_GL_CAP * TB_GSLOTS;
    id b = ((id (*)(id, SEL, unsigned long, unsigned long))objc_msgSend)(tb_mtl.dev, sel_getUid("newBufferWithLength:options:"), sz, 0);
    if (!b) { if (!shadow) tb_gpu_lit = 0; return; }
    if (shadow) { tb_mtl.smbuf = b; tb_gsm = (uint32_t *)TB_MSG(void *, b, "contents"); }
    else { tb_mtl.glbuf = b; tb_glit = (tb_glit_t *)TB_MSG(void *, b, "contents"); }
}
TB_API int tb_mtl_readback(void) {
    if (!tb_gpu_check && !tb_shot_rb) return 1;
    if (tb_mtl.rbuf) TB_MSG(void, tb_mtl.rbuf, "release");
    tb_mtl.rbuf = ((id (*)(id, SEL, unsigned long, unsigned long))objc_msgSend)(tb_mtl.dev, sel_getUid("newBufferWithLength:options:"),
        (unsigned long)tb_gw * tb_gh * 4, 0);
    if (!tb_mtl.rbuf) return 0;
    tb_gpu_back = (uint32_t *)TB_MSG(void *, tb_mtl.rbuf, "contents");
    return 1;
}
TB_API int tb_gpu_readback(void) { return tb_mtl_readback(); }
// окно стало размером tb_gw × tb_gh (было ow × oh): новый кадр, старое остаётся в левом верхнем углу
TB_API int tb_gpu_resize(int ow, int oh) {
    tb_mtl_idle();
    if (tb_gpu_first) ow = oh = 0;   // старый кадр ещё пустой: копировать нечего
    tb_gpu_first = 0;
    id old = tb_mtl.tex;
    tb_mtl.tex = tb_mtl_texture();
    if (!tb_mtl.tex || !tb_mtl_readback()) return 0;
    if (tb_mtl.ztex) TB_MSG(void, tb_mtl.ztex, "release");
    tb_mtl.ztex = tb_mtl_ztex();
    if (!tb_mtl.ztex) return 0;
    tb_gzclr = 1;
    void *pool = objc_autoreleasePoolPush();
    id cb = TB_MSG(id, tb_mtl.queue, "commandBuffer");
    id rpd = TB_MSG(id, TB_CLS("MTLRenderPassDescriptor"), "renderPassDescriptor");
    id ca = TB_MSG1(id, TB_MSG(id, rpd, "colorAttachments"), "objectAtIndexedSubscript:", unsigned long, 0);
    TB_MSG1(void, ca, "setTexture:", id, tb_mtl.tex);
    TB_MSG1(void, ca, "setLoadAction:", unsigned long, 2);
    tb_mtl_color z = { 0, 0, 0, 0 };
    TB_MSG1(void, ca, "setClearColor:", tb_mtl_color, z);
    TB_MSG1(void, ca, "setStoreAction:", unsigned long, 1);
    TB_MSG(void, TB_MSG1(id, cb, "renderCommandEncoderWithDescriptor:", id, rpd), "endEncoding");
    if (ow && oh) {
        id bl = TB_MSG(id, cb, "blitCommandEncoder");
        tb_mtl3 o = { 0, 0, 0 }, sz = { (unsigned long)(ow < tb_gw ? ow : tb_gw), (unsigned long)(oh < tb_gh ? oh : tb_gh), 1 };
        ((void (*)(id, SEL, id, unsigned long, unsigned long, tb_mtl3, tb_mtl3, id, unsigned long, unsigned long, tb_mtl3))objc_msgSend)(bl,
            sel_getUid("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toTexture:destinationSlice:destinationLevel:destinationOrigin:"),
            old, 0, 0, o, sz, tb_mtl.tex, 0, 0, o);
        TB_MSG(void, bl, "endEncoding");
    }
    TB_MSG(void, cb, "commit");
    TB_MSG(void, cb, "waitUntilCompleted");
    objc_autoreleasePoolPop(pool);
    TB_MSG(void, old, "release");
    TB_MSG1(void, tb_mtl.layer, "setDrawableSize:", CGSize, CGSizeMake(tb_gw, tb_gh));
    return 1;
}
TB_API id tb_nsstr(const char *s) { return TB_MSG1(id, TB_CLS("NSString"), "stringWithUTF8String:", const char *, s); }
TB_API int tb_mtl_fail(const char *what, id err) {
    const char *e = getenv("TB_GPU_INFO");
    if ((e && e[0] == '1') || tb_gpu_check) {
        const char *d = err ? TB_MSG(const char *, TB_MSG(id, err, "localizedDescription"), "UTF8String") : "";
        fprintf(stderr, "Metal: %s %s\n", what, d ? d : "");
    }
    return 0;
}
// ---- gpu func (1.3) на Metal: все шейдеры программы — один текст tb_sh_msl (его написал компилятор) ----
// у сетки: записи — буфер 10 (вершинный и точечный шейдер), номер своей записи — байты 11, углы — буфер 0
TB_API struct { int tried, ok; id lib, rbuf, sbuf; float *rmap; id pso[TB_SH_MAX * TB_SH_MAX]; char bad[TB_SH_MAX * TB_SH_MAX]; id vb[TB_GSLOTS][TB_SHR_CAP]; } tb_mtlsh;
TB_API int tb_gpu_sh_ready(void) {
    if (tb_mtlsh.tried) return tb_mtlsh.ok;
    tb_mtlsh.tried = 1;
    if (!tb_sh_msl || !tb_mtl.dev) return 0;
    id err = 0;
    tb_mtlsh.lib = ((id (*)(id, SEL, id, id, id *))objc_msgSend)(tb_mtl.dev, sel_getUid("newLibraryWithSource:options:error:"), tb_nsstr(tb_sh_msl), 0, &err);
    if (!tb_mtlsh.lib) {
        const char *d = err ? TB_MSG(const char *, TB_MSG(id, err, "localizedDescription"), "UTF8String") : "";
        fprintf(stderr, tb_tr("Metal: шейдеры gpu func не собрались: %s\n"), d ? d : "");
        return 0;
    }
    unsigned long sz = sizeof(float) * ((unsigned long)TB_SHR_N * TB_SHR_CAP + TB_SHB_CAP) * TB_GSLOTS;
    tb_mtlsh.rbuf = ((id (*)(id, SEL, unsigned long, unsigned long))objc_msgSend)(tb_mtl.dev, sel_getUid("newBufferWithLength:options:"), sz, 0);
    if (!tb_mtlsh.rbuf) return 0;
    tb_mtlsh.rmap = (float *)TB_MSG(void *, tb_mtlsh.rbuf, "contents");
    tb_mtlsh.sbuf = ((id (*)(id, SEL, unsigned long, unsigned long))objc_msgSend)(tb_mtl.dev, sel_getUid("newBufferWithLength:options:"), (unsigned long)(TB_GSLOTS * TB_SHM_SLOT * 2), 0);
    if (!tb_mtlsh.sbuf) return 0;
    tb_shrecs = tb_mtlsh.rmap + (size_t)tb_gslot * TB_SHR_CAP * TB_SHR_N;
    tb_shrn = 0;
    TB_SHB_AT(tb_mtlsh.rmap);
    tb_mtlsh.ok = 1;
    return 1;
}
TB_API uint32_t *tb_gpu_shm(void) { return tb_mtlsh.ok ? (uint32_t *)TB_MSG(void *, tb_mtlsh.sbuf, "contents") : 0; }
TB_API void *tb_gpu_sh_vbuf(void *old, const float *v, long long nfloats) {
    if (old) { tb_mtl_idle(); TB_MSG(void, (id)old, "release"); }
    if (nfloats <= 0) return 0;
    id b = ((id (*)(id, SEL, const void *, unsigned long, unsigned long))objc_msgSend)(tb_mtl.dev, sel_getUid("newBufferWithBytes:length:options:"),
        v, sizeof(float) * (unsigned long)nfloats, 0);
    return (void *)b;
}
TB_API void tb_gpu_sh_add(void *vb, int cs, int ps, long long nverts, int nowrite) {
    tb_mtlsh.vb[tb_gslot][tb_shrn] = (id)vb;
    tb_gpu_add(tb_shrn, cs, ps, nverts, nowrite, 0, 0, 7u);
    tb_shrn++;
}
static id tb_mtl_shpipe(int cs, int ps) {
    int k = cs * TB_SH_MAX + ps;
    if (tb_mtlsh.pso[k] || tb_mtlsh.bad[k]) return tb_mtlsh.pso[k];
    tb_mtlsh.bad[k] = 1;
    char vn[80], fn[80];
    snprintf(vn, sizeof vn, "tbs_v_%s", tb_shaders[cs].name);
    snprintf(fn, sizeof fn, "tbs_f_%s", tb_shaders[ps].name);
    id vf = TB_MSG1(id, tb_mtlsh.lib, "newFunctionWithName:", id, tb_nsstr(vn));
    id ff = TB_MSG1(id, tb_mtlsh.lib, "newFunctionWithName:", id, tb_nsstr(fn));
    if (!vf || !ff) { fprintf(stderr, tb_tr("Metal: нет шейдера %s или %s\n"), vn, fn); return 0; }
    id pd = TB_MSG(id, TB_MSG(id, TB_CLS("MTLRenderPipelineDescriptor"), "alloc"), "init");
    TB_MSG1(void, pd, "setVertexFunction:", id, vf);
    TB_MSG1(void, pd, "setFragmentFunction:", id, ff);
    id vd = TB_MSG(id, TB_CLS("MTLVertexDescriptor"), "vertexDescriptor");
    unsigned long fmt[7] = { 30, 30, 31, 29, 30, 31, 31 }, off[7] = { 0, 12, 24, 40, 48, 64, 80 };   // Float3, Float3, Float4, Float2, Float3, Float4, Float4
    for (unsigned long i = 0; i < 7; i++) {
        id at = TB_MSG1(id, TB_MSG(id, vd, "attributes"), "objectAtIndexedSubscript:", unsigned long, i);
        TB_MSG1(void, at, "setFormat:", unsigned long, fmt[i]);
        TB_MSG1(void, at, "setOffset:", unsigned long, off[i]);
        TB_MSG1(void, at, "setBufferIndex:", unsigned long, 0);
    }
    id lay = TB_MSG1(id, TB_MSG(id, vd, "layouts"), "objectAtIndexedSubscript:", unsigned long, 0);
    TB_MSG1(void, lay, "setStride:", unsigned long, 96);
    TB_MSG1(void, pd, "setVertexDescriptor:", id, vd);
    id ca = TB_MSG1(id, TB_MSG(id, pd, "colorAttachments"), "objectAtIndexedSubscript:", unsigned long, 0);
    TB_MSG1(void, ca, "setPixelFormat:", unsigned long, 80);
    TB_MSG1(void, ca, "setBlendingEnabled:", BOOL, YES);
    TB_MSG1(void, ca, "setSourceRGBBlendFactor:", unsigned long, 1);
    TB_MSG1(void, ca, "setDestinationRGBBlendFactor:", unsigned long, 18);   // HDR: прозрачность — второй выход шейдера (OneMinusSource1Alpha)
    TB_MSG1(void, ca, "setDestinationAlphaBlendFactor:", unsigned long, 18);
    TB_MSG1(void, pd, "setDepthAttachmentPixelFormat:", unsigned long, 252);
    id err = 0;
    id p = ((id (*)(id, SEL, id, id *))objc_msgSend)(tb_mtl.dev, sel_getUid("newRenderPipelineStateWithDescriptor:error:"), pd, &err);
    if (!p) {
        const char *d = err ? TB_MSG(const char *, TB_MSG(id, err, "localizedDescription"), "UTF8String") : "";
        fprintf(stderr, tb_tr("Metal: шейдеры %s + %s не собрались: %s\n"), tb_shaders[cs].name, tb_shaders[ps].name, d ? d : "");
        return 0;
    }
    tb_mtlsh.bad[k] = 0;
    tb_mtlsh.pso[k] = p;
    return p;
}
TB_API int tb_mtl_init(id view) {
    void *lib = dlopen("/System/Library/Frameworks/Metal.framework/Metal", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return tb_mtl_fail("нет библиотеки Metal", 0);
    id (*make_dev)(void) = (id (*)(void))dlsym(lib, "MTLCreateSystemDefaultDevice");
    id dev = make_dev ? make_dev() : 0;
    if (!dev || !TB_CLS("CAMetalLayer")) return tb_mtl_fail("нет видеокарты", 0);
    id err = 0;
    id shaders = ((id (*)(id, SEL, id, id, id *))objc_msgSend)(dev, sel_getUid("newLibraryWithSource:options:error:"),
        tb_nsstr(tb_msl), 0, &err);
    if (!shaders) return tb_mtl_fail("шейдер не собрался:", err);
    id vf = TB_MSG1(id, shaders, "newFunctionWithName:", id, tb_nsstr("tb_vert"));
    id ff = TB_MSG1(id, shaders, "newFunctionWithName:", id, tb_nsstr("tb_frag"));
    if (!vf || !ff) return tb_mtl_fail("нет функций шейдера", 0);
    id pd = TB_MSG(id, TB_MSG(id, TB_CLS("MTLRenderPipelineDescriptor"), "alloc"), "init");
    TB_MSG1(void, pd, "setVertexFunction:", id, vf);
    TB_MSG1(void, pd, "setFragmentFunction:", id, ff);
    id ca = TB_MSG1(id, TB_MSG(id, pd, "colorAttachments"), "objectAtIndexedSubscript:", unsigned long, 0);
    TB_MSG1(void, ca, "setPixelFormat:", unsigned long, 80);   // BGRA8Unorm: как tb_px в памяти
    TB_MSG1(void, ca, "setBlendingEnabled:", BOOL, YES);   // буквы шрифта: One, OneMinusSourceAlpha (своя часть цвета — в шейдере)
    TB_MSG1(void, ca, "setSourceRGBBlendFactor:", unsigned long, 1);
    TB_MSG1(void, ca, "setDestinationRGBBlendFactor:", unsigned long, 5);
    TB_MSG1(void, ca, "setDestinationAlphaBlendFactor:", unsigned long, 5);   // альфа кадра — код яркости HDR: фигура над ним возвращает его к 1
    TB_MSG1(void, pd, "setDepthAttachmentPixelFormat:", unsigned long, 252);   // Depth32Float: глубина 3D
    tb_mtl.pso = ((id (*)(id, SEL, id, id *))objc_msgSend)(dev, sel_getUid("newRenderPipelineStateWithDescriptor:error:"), pd, &err);
    if (!tb_mtl.pso) return tb_mtl_fail("не собрался конвейер:", err);
    // сетки целиком на видеокарте (tb3.metal, 64-битные целые): свой шейдер; не собрался — сетки на процессоре
    if (!getenv("TB_GPU_NOMESH")) {
        size_t n1 = strlen(tb_msl), n2 = strlen(tb_msl3);
        char *src = (char *)malloc(n1 + n2 + 1);
        memcpy(src, tb_msl, n1); memcpy(src + n1, tb_msl3, n2 + 1);
        id err3 = 0;
        id sh3 = ((id (*)(id, SEL, id, id, id *))objc_msgSend)(dev, sel_getUid("newLibraryWithSource:options:error:"), tb_nsstr(src), 0, &err3);
        free(src);
        id vf3 = sh3 ? TB_MSG1(id, sh3, "newFunctionWithName:", id, tb_nsstr("tb_vert3")) : 0;
        id ff3 = sh3 ? TB_MSG1(id, sh3, "newFunctionWithName:", id, tb_nsstr("tb_frag")) : 0;
        id fft = sh3 ? TB_MSG1(id, sh3, "newFunctionWithName:", id, tb_nsstr("tb_fragt")) : 0;
        id vft = sh3 ? TB_MSG1(id, sh3, "newFunctionWithName:", id, tb_nsstr("tb_vert")) : 0;
        id ffl = sh3 ? TB_MSG1(id, sh3, "newFunctionWithName:", id, tb_nsstr("tb_fragl")) : 0;
        if (vft && ffl && !getenv("TB_GPU_NOLIT")) {   // «новые» треугольники 3D: tb_vert + tb_fragl
            TB_MSG1(void, pd, "setVertexFunction:", id, vft);
            TB_MSG1(void, pd, "setFragmentFunction:", id, ffl);
            tb_mtl.psol = ((id (*)(id, SEL, id, id *))objc_msgSend)(dev, sel_getUid("newRenderPipelineStateWithDescriptor:error:"), pd, &err3);
        }
        if (vft && fft && !getenv("TB_GPU_NOTEX")) {   // треугольники сеток с картинкой: tb_vert + tb_fragt
            TB_MSG1(void, pd, "setVertexFunction:", id, vft);
            TB_MSG1(void, pd, "setFragmentFunction:", id, fft);
            tb_mtl.psot = ((id (*)(id, SEL, id, id *))objc_msgSend)(dev, sel_getUid("newRenderPipelineStateWithDescriptor:error:"), pd, &err3);
        }
        if (vf3 && ff3) {
            TB_MSG1(void, pd, "setVertexFunction:", id, vf3);
            TB_MSG1(void, pd, "setFragmentFunction:", id, ff3);
            tb_mtl.psom = ((id (*)(id, SEL, id, id *))objc_msgSend)(dev, sel_getUid("newRenderPipelineStateWithDescriptor:error:"), pd, &err3);
        }
        if (!tb_mtl.psom) tb_mtl_fail("3D на видеокарте не собралось (сетки считает процессор):", err3);
    }
    // свой кадр на видеокарте: живёт между кадрами, как tb_px
    tb_mtl.dev = dev;
    tb_mtl.tex = tb_mtl_texture();
    tb_mtl.ztex = tb_mtl_ztex();
    tb_mtl.zs2 = tb_mtl_zstate(7, NO);    // Always
    tb_mtl.zs3 = tb_mtl_zstate(1, YES);   // Less
    tb_mtl.zsa = tb_mtl_zstate(1, NO);    // Less, глубину не пишет (прозрачные)
    tb_gpu_lit = tb_mtl.psol && tb_mtl.zsa;
    tb_mtl.gpbuf = ((id (*)(id, SEL, unsigned long, unsigned long))objc_msgSend)(dev, sel_getUid("newBufferWithLength:options:"),
        sizeof(tb_gplane_t) * TB_GI_CAP * TB_GSLOTS, 0);
    if (!tb_mtl.ztex || !tb_mtl.zs2 || !tb_mtl.zs3 || !tb_mtl.gpbuf) return tb_mtl_fail("нет глубины для 3D", 0);
    tb_gplane = (tb_gplane_t *)TB_MSG(void *, tb_mtl.gpbuf, "contents");
    if (tb_mtl.psot) {
        tb_mtl.gtbuf = ((id (*)(id, SEL, unsigned long, unsigned long))objc_msgSend)(dev, sel_getUid("newBufferWithLength:options:"),
            sizeof(tb_gtex_t) * TB_GT_CAP * TB_GSLOTS, 0);
        if (tb_mtl.gtbuf) { tb_gtex = (tb_gtex_t *)TB_MSG(void *, tb_mtl.gtbuf, "contents"); tb_gpu_tex = 1; }
    }
    tb_mtl.grbuf = ((id (*)(id, SEL, unsigned long, unsigned long))objc_msgSend)(dev, sel_getUid("newBufferWithLength:options:"),
        sizeof(tb_grec) * TB_GR_CAP * TB_GSLOTS, 0);
    if (!tb_mtl.grbuf || !tb_mtl_meshes()) return tb_mtl_fail("нет памяти на видеокарте", 0);
    tb_grec_p = (tb_grec *)TB_MSG(void *, tb_mtl.grbuf, "contents");
    tb_gpu_mesh = tb_mtl.psom != 0;
    for (int s = 0; s < TB_GSLOTS; s++) {
        tb_mtl.ibuf[s] = ((id (*)(id, SEL, unsigned long, unsigned long))objc_msgSend)(dev, sel_getUid("newBufferWithLength:options:"),
            sizeof(tb_ginst) * TB_GI_CAP, 0);
        if (!tb_mtl.ibuf[s]) return tb_mtl_fail("нет памяти на видеокарте", 0);
    }
    tb_mtl.fbuf = ((id (*)(id, SEL, const void *, unsigned long, unsigned long))objc_msgSend)(dev,
        sel_getUid("newBufferWithBytes:length:options:"), tb_font, sizeof tb_font, 0);
    if (!tb_mtl.tex || !tb_mtl.fbuf) return tb_mtl_fail("нет памяти на видеокарте", 0);
    if (!tb_mtl_readback()) return tb_mtl_fail("нет памяти на видеокарте", 0);
    tb_mtl.queue = TB_MSG(id, dev, "newCommandQueue");
    // слой окна для Metal: кадр того же размера, Retina растягивает его без сглаживания
    id layer = TB_MSG(id, TB_CLS("CAMetalLayer"), "layer");
    TB_MSG1(void, layer, "setDevice:", id, dev);
    TB_MSG1(void, layer, "setPixelFormat:", unsigned long, 80);
    TB_MSG1(void, layer, "setFramebufferOnly:", BOOL, NO);     // в кадр окна копируем (blit)
    TB_MSG1(void, layer, "setDrawableSize:", CGSize, CGSizeMake(tb_gw, tb_gh));
    TB_MSG1(void, layer, "setMagnificationFilter:", id, tb_nsstr("nearest"));
    TB_MSG1(void, layer, "setContentsScale:", double, tb_sc);   // window_sharp: точка кадра = точка экрана
    TB_MSG1(void, layer, "setColorspace:", CGColorSpaceRef, tb_cgspace);
    // кадр показывается вместе с обновлением экрана (без разрывов картинки).
    // TB_FPS_FREE=1 (замеры скорости): не ждать экран
    if (tb_gpu_nosync) TB_MSG1(void, layer, "setDisplaySyncEnabled:", BOOL, NO);
    TB_MSG1(void, view, "setLayer:", id, layer);
    TB_MSG1(void, view, "setWantsLayer:", BOOL, YES);
    tb_mtl.layer = layer;
    tb_mtl.dev = dev;
    if (!tb_mtl_images()) return tb_mtl_fail("нет памяти на видеокарте", 0);
    tb_gi = (tb_ginst *)TB_MSG(void *, tb_mtl.ibuf[0], "contents");
    char what[300];
    const char *name = TB_MSG(const char *, TB_MSG(id, dev, "name"), "UTF8String");
    snprintf(what, sizeof what, "видеокарта (Metal, %s%s)", name ? name : "?", tb_gpu_mesh ? ", 3D тоже на ней" : "");
    tb_gpu_say(what);
    return 1;
}
// нарисовать накопленные фигуры; present — ещё и показать кадр в окне
static id tb_mtl_begin(id cb) {
    id rpd = TB_MSG(id, TB_CLS("MTLRenderPassDescriptor"), "renderPassDescriptor");
    id ca = TB_MSG1(id, TB_MSG(id, rpd, "colorAttachments"), "objectAtIndexedSubscript:", unsigned long, 0);
    TB_MSG1(void, ca, "setTexture:", id, tb_mtl.tex);
    // первый кадр: чёрный, как calloc у tb_px; дальше старый кадр сохраняется (Load)
    TB_MSG1(void, ca, "setLoadAction:", unsigned long, tb_gpu_first ? 2 : 1);
    if (tb_gpu_first) { tb_mtl_color z = { 0, 0, 0, 0 }; TB_MSG1(void, ca, "setClearColor:", tb_mtl_color, z); }
    TB_MSG1(void, ca, "setStoreAction:", unsigned long, 1);
    tb_gpu_first = 0;
    // глубина 3D: в начале кадра стирается («далеко»), дальше сохраняется между проходами
    id za = TB_MSG(id, rpd, "depthAttachment");
    TB_MSG1(void, za, "setTexture:", id, tb_mtl.ztex);
    TB_MSG1(void, za, "setLoadAction:", unsigned long, tb_gzclr ? 2 : 1);
    TB_MSG1(void, za, "setClearDepth:", double, 1.0);
    TB_MSG1(void, za, "setStoreAction:", unsigned long, 1);
    tb_gzclr = 0;
    id enc = TB_MSG1(id, cb, "renderCommandEncoderWithDescriptor:", id, rpd);
    if (tb_gin) {
        float size[2] = { (float)tb_gw, (float)tb_gh };
        int32_t kc[8] = { tb_kcur[0], tb_kcur[1], tb_kcur[2], tb_kcur[3], tb_kcur[4], 0, 0, 0 };   // скругление обрезки (tb_frag, buffer 14)
        ((void (*)(id, SEL, const void *, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setFragmentBytes:length:atIndex:"), kc, sizeof kc, 14);
        TB_MSG1(void, enc, "setRenderPipelineState:", id, tb_mtl.pso);
        ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setVertexBuffer:offset:atIndex:"), tb_mtl.ibuf[tb_gslot], 0, 0);
        ((void (*)(id, SEL, const void *, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setVertexBytes:length:atIndex:"), size, 8, 1);
        ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setFragmentBuffer:offset:atIndex:"), tb_mtl.fbuf, 0, 0);
        ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setFragmentBuffer:offset:atIndex:"), tb_mtl.pbuf, 0, 1);
        ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setFragmentBuffer:offset:atIndex:"), tb_mtl.gpbuf, 0, 2);
        if (tb_gpu_tex)
            ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setFragmentBuffer:offset:atIndex:"), tb_mtl.gtbuf, 0, 5);
        if (tb_mtl.glbuf)
            ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setFragmentBuffer:offset:atIndex:"), tb_mtl.glbuf, 0, 6);
        if (tb_mtl.smbuf)
            ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setFragmentBuffer:offset:atIndex:"), tb_mtl.smbuf, 0, 7);
        if (tb_gpu_mesh) {
            ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setVertexBuffer:offset:atIndex:"), tb_mtl.mbuf, 0, 3);
            ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setVertexBuffer:offset:atIndex:"), tb_mtl.grbuf, 0, 4);
        }
    }
    return enc;
}
// ---- шейдер экрана на Metal: кадр и глубина копируются в буферы 12 и 13, потом треугольник на всё окно ----
TB_API struct { long long n; id cbuf, zbuf; id pso[TB_SH_MAX]; char bad[TB_SH_MAX]; } tb_mtlscr;
TB_API int tb_gpu_scr_ready(void) {
    if (!tb_mtlsh.ok) return 0;
    long long n = (long long)tb_gw * tb_gh;
    if (tb_mtlscr.n != n) {
        if (tb_mtlscr.n) { tb_mtl_idle(); TB_MSG(void, tb_mtlscr.cbuf, "release"); TB_MSG(void, tb_mtlscr.zbuf, "release"); }
        tb_mtlscr.n = 0;
        if (n <= 0) return 0;
        tb_mtlscr.cbuf = ((id (*)(id, SEL, unsigned long, unsigned long))objc_msgSend)(tb_mtl.dev, sel_getUid("newBufferWithLength:options:"), (unsigned long)n * 8, 32);   // кадр + прошлый кадр (TAA)
        tb_mtlscr.zbuf = ((id (*)(id, SEL, unsigned long, unsigned long))objc_msgSend)(tb_mtl.dev, sel_getUid("newBufferWithLength:options:"), (unsigned long)n * 4, 32);
        if (!tb_mtlscr.cbuf || !tb_mtlscr.zbuf) return 0;
        tb_mtlscr.n = n;
    }
    return 1;
}
TB_API void tb_gpu_scr_add(int ps) {
    tb_gpu_add(tb_shrn, 0, ps, 0, 0, 0, 0, 8u);
    tb_shrn++;
}
static id tb_mtl_scrpipe(int ps) {
    if (tb_mtlscr.pso[ps] || tb_mtlscr.bad[ps]) return tb_mtlscr.pso[ps];
    tb_mtlscr.bad[ps] = 1;
    char fn[80];
    snprintf(fn, sizeof fn, "tbs_s_%s", tb_shaders[ps].name);
    id vf = TB_MSG1(id, tb_mtlsh.lib, "newFunctionWithName:", id, tb_nsstr("tbs_sv"));
    id ff = TB_MSG1(id, tb_mtlsh.lib, "newFunctionWithName:", id, tb_nsstr(fn));
    if (!vf || !ff) { fprintf(stderr, tb_tr("Metal: нет шейдера экрана %s\n"), fn); return 0; }
    id pd = TB_MSG(id, TB_MSG(id, TB_CLS("MTLRenderPipelineDescriptor"), "alloc"), "init");
    TB_MSG1(void, pd, "setVertexFunction:", id, vf);
    TB_MSG1(void, pd, "setFragmentFunction:", id, ff);
    id ca = TB_MSG1(id, TB_MSG(id, pd, "colorAttachments"), "objectAtIndexedSubscript:", unsigned long, 0);
    TB_MSG1(void, ca, "setPixelFormat:", unsigned long, 80);
    TB_MSG1(void, ca, "setBlendingEnabled:", BOOL, YES);
    TB_MSG1(void, ca, "setSourceRGBBlendFactor:", unsigned long, 1);
    TB_MSG1(void, ca, "setDestinationRGBBlendFactor:", unsigned long, 18);   // HDR: прозрачность — второй выход шейдера (OneMinusSource1Alpha)
    TB_MSG1(void, ca, "setDestinationAlphaBlendFactor:", unsigned long, 18);
    TB_MSG1(void, pd, "setDepthAttachmentPixelFormat:", unsigned long, 252);
    id err = 0;
    id p = ((id (*)(id, SEL, id, id *))objc_msgSend)(tb_mtl.dev, sel_getUid("newRenderPipelineStateWithDescriptor:error:"), pd, &err);
    if (!p) {
        const char *d = err ? TB_MSG(const char *, TB_MSG(id, err, "localizedDescription"), "UTF8String") : "";
        fprintf(stderr, tb_tr("Metal: шейдер экрана %s не собрался: %s\n"), tb_shaders[ps].name, d ? d : "");
        return 0;
    }
    tb_mtlscr.bad[ps] = 0;
    tb_mtlscr.pso[ps] = p;
    return p;
}
// кадр и глубина → буферы (blit); глубины ещё не было — буфер глубины не трогаем
static void tb_mtl_scrcopy(id cb) {
    tb_mtl3 o = { 0, 0, 0 }, sz = { (unsigned long)tb_gw, (unsigned long)tb_gh, 1 };
    id bl = TB_MSG(id, cb, "blitCommandEncoder");
    ((void (*)(id, SEL, id, unsigned long, unsigned long, tb_mtl3, tb_mtl3, id, unsigned long, unsigned long, unsigned long))objc_msgSend)(bl,
        sel_getUid("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toBuffer:destinationOffset:destinationBytesPerRow:destinationBytesPerImage:"),
        tb_mtl.tex, 0, 0, o, sz, tb_mtlscr.cbuf, 0, (unsigned long)tb_gw * 4, (unsigned long)tb_gw * tb_gh * 4);
    ((void (*)(id, SEL, id, unsigned long, unsigned long, tb_mtl3, tb_mtl3, id, unsigned long, unsigned long, unsigned long))objc_msgSend)(bl,
        sel_getUid("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toBuffer:destinationOffset:destinationBytesPerRow:destinationBytesPerImage:"),
        tb_mtl.ztex, 0, 0, o, sz, tb_mtlscr.zbuf, 0, (unsigned long)tb_gw * 4, (unsigned long)tb_gw * tb_gh * 4);
    TB_MSG(void, bl, "endEncoding");
}
TB_API void tb_gpu_flush(int present) {
    if (!tb_gin && !present && !tb_gpu_first) return;
    if (tb_img_dirty) tb_mtl_images();
    if (tb_mesh_gdirty && tb_gpu_mesh) tb_mtl_meshes();
    void *pool = objc_autoreleasePoolPush();
    id cb = TB_MSG(id, tb_mtl.queue, "commandBuffer");
    memcpy(tb_kcur, tb_kstart, sizeof tb_kcur);
    if (tb_gin || tb_gpu_first) {
        id enc = tb_mtl_begin(cb);
        if (tb_gin) {
            float size[2] = { (float)tb_gw, (float)tb_gh };
            // подряд идущие фигуры одного вида — одним вызовом: 2D или 3D (своё правило глубины);
            // m = 3 — сетка на видеокарте: треугольников × записей, свой конвейер и постоянные
            int i = 0;
            while (i < tb_gin) {
                if (tb_gi[i].m == 7u) {   // сетка со своими шейдерами (gpu func)
                    const tb_ginst *g = &tb_gi[i];
                    id sp = tb_mtl_shpipe(g->y0, g->x1);
                    if (sp) {
                        uint32_t ro = (uint32_t)(((size_t)tb_gslot * TB_SHR_CAP + (size_t)g->x0) * TB_SHR_N);
                        TB_MSG1(void, enc, "setRenderPipelineState:", id, sp);
                        TB_MSG1(void, enc, "setDepthStencilState:", id, g->ox && tb_mtl.zsa ? tb_mtl.zsa : tb_mtl.zs3);
                        ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setVertexBuffer:offset:atIndex:"), tb_mtlsh.vb[tb_gslot][g->x0], 0, 0);
                        ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setVertexBuffer:offset:atIndex:"), tb_mtlsh.rbuf, 0, 10);
                        ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setFragmentBuffer:offset:atIndex:"), tb_mtlsh.rbuf, 0, 10);
                        ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setVertexBuffer:offset:atIndex:"), tb_mtl.pbuf, 0, 12);
                        ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setFragmentBuffer:offset:atIndex:"), tb_mtl.pbuf, 0, 12);
                        ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setVertexBuffer:offset:atIndex:"), tb_mtlsh.sbuf, 0, 13);
                        ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setFragmentBuffer:offset:atIndex:"), tb_mtlsh.sbuf, 0, 13);
                        ((void (*)(id, SEL, const void *, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setVertexBytes:length:atIndex:"), &ro, 4, 11);
                        ((void (*)(id, SEL, const void *, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setFragmentBytes:length:atIndex:"), &ro, 4, 11);
                        ((void (*)(id, SEL, unsigned long, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("drawPrimitives:vertexStart:vertexCount:"), 3, 0, (unsigned long)g->y1);
                        ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setVertexBuffer:offset:atIndex:"), tb_mtl.ibuf[tb_gslot], 0, 0);
                    }
                    i++;
                    continue;
                }
                if (tb_gi[i].m == 8u) {   // шейдер экрана: проход закончить, кадр — в буферы, новый проход
                    id sp = tb_mtl_scrpipe(tb_gi[i].x1);
                    if (sp && tb_mtlscr.n == (long long)tb_gw * tb_gh) {
                        TB_MSG(void, enc, "endEncoding");
                        tb_mtl_scrcopy(cb);
                        enc = tb_mtl_begin(cb);
                        uint32_t ro = (uint32_t)(((size_t)tb_gslot * TB_SHR_CAP + (size_t)tb_gi[i].x0) * TB_SHR_N);
                        TB_MSG1(void, enc, "setRenderPipelineState:", id, sp);
                        TB_MSG1(void, enc, "setDepthStencilState:", id, tb_mtl.zs2);
                        ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setFragmentBuffer:offset:atIndex:"), tb_mtlsh.rbuf, 0, 10);
                        ((void (*)(id, SEL, const void *, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setFragmentBytes:length:atIndex:"), &ro, 4, 11);
                        ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setFragmentBuffer:offset:atIndex:"), tb_mtlscr.cbuf, 0, 12);
                        ((void (*)(id, SEL, id, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setFragmentBuffer:offset:atIndex:"), tb_mtlscr.zbuf, 0, 13);
                        ((void (*)(id, SEL, unsigned long, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("drawPrimitives:vertexStart:vertexCount:"), 3, 0, 3);
                        if (tb_gi[i].y0 == 1) {   // TAA: готовый кадр — во вторую половину буфера
                            TB_MSG(void, enc, "endEncoding");
                            tb_mtl3 o = { 0, 0, 0 }, sz = { (unsigned long)tb_gw, (unsigned long)tb_gh, 1 };
                            id bl = TB_MSG(id, cb, "blitCommandEncoder");
                            ((void (*)(id, SEL, id, unsigned long, unsigned long, tb_mtl3, tb_mtl3, id, unsigned long, unsigned long, unsigned long))objc_msgSend)(bl,
                                sel_getUid("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toBuffer:destinationOffset:destinationBytesPerRow:destinationBytesPerImage:"),
                                tb_mtl.tex, 0, 0, o, sz, tb_mtlscr.cbuf, (unsigned long)tb_mtlscr.n * 4, (unsigned long)tb_gw * 4, (unsigned long)tb_gw * tb_gh * 4);
                            TB_MSG(void, bl, "endEncoding");
                            enc = tb_mtl_begin(cb);
                        }
                    }
                    i++;
                    continue;
                }
                if (tb_gi[i].m == 3u) {
                    tb_gpc pc;
                    tb_mesh_gpc(&tb_gi[i], tb_gslot, &pc);
                    TB_MSG1(void, enc, "setRenderPipelineState:", id, tb_mtl.psom);
                    TB_MSG1(void, enc, "setDepthStencilState:", id, tb_mtl.zs3);
                    ((void (*)(id, SEL, const void *, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setVertexBytes:length:atIndex:"), &pc, sizeof pc, 1);
                    ((void (*)(id, SEL, unsigned long, unsigned long, unsigned long, unsigned long))objc_msgSend)(enc,
                        sel_getUid("drawPrimitives:vertexStart:vertexCount:instanceCount:"), 4, 0, 4, (unsigned long)pc.ntri * (unsigned long)tb_gi[i].y1);
                    TB_MSG1(void, enc, "setRenderPipelineState:", id, tb_mtl.pso);
                    ((void (*)(id, SEL, const void *, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setVertexBytes:length:atIndex:"), size, 8, 1);
                    i++;
                    continue;
                }
                if (tb_gi[i].m == 9u) {   // скругление обрезки поменялось
                    const tb_ginst *g = &tb_gi[i];
                    tb_kcur[0] = g->x0; tb_kcur[1] = g->y0; tb_kcur[2] = g->x1; tb_kcur[3] = g->y1; tb_kcur[4] = g->ox;
                    int32_t kc[8] = { tb_kcur[0], tb_kcur[1], tb_kcur[2], tb_kcur[3], tb_kcur[4], 0, 0, 0 };
                    ((void (*)(id, SEL, const void *, unsigned long, unsigned long))objc_msgSend)(enc, sel_getUid("setFragmentBytes:length:atIndex:"), kc, sizeof kc, 14);
                    i++;
                    continue;
                }
                int is3 = tb_gkind(tb_gi[i].m), j = i + 1;
                while (j < tb_gin && tb_gi[j].m != 3u && tb_gi[j].m != 7u && tb_gi[j].m != 8u && tb_gi[j].m != 9u && tb_gkind(tb_gi[j].m) == is3) j++;
                TB_MSG1(void, enc, "setRenderPipelineState:", id, is3 >= 3 ? tb_mtl.psol : is3 == 2 ? tb_mtl.psot : tb_mtl.pso);
                TB_MSG1(void, enc, "setDepthStencilState:", id, is3 == 4 ? tb_mtl.zsa : is3 ? tb_mtl.zs3 : tb_mtl.zs2);
                ((void (*)(id, SEL, unsigned long, unsigned long, unsigned long, unsigned long, unsigned long))objc_msgSend)(enc,
                    sel_getUid("drawPrimitives:vertexStart:vertexCount:instanceCount:baseInstance:"), 4, 0, 4,
                    (unsigned long)(j - i), (unsigned long)i);   // TriangleStrip
                i = j;
            }
        }
        TB_MSG(void, enc, "endEncoding");
    }
    // без ожидания экрана (set_fps(0)): кадр рисуется всегда, а показывается не чаще 250 раз в секунду —
    // окно Mac не берёт кадры быстрее, и ожидание следующего кадра окна держало бы всю программу
    static long long last_show = 0;
    if (present && tb_gpu_nosync && !tb_gpu_back) {
        long long now = tb_time_us();
        if (now - last_show < 4000) present = 0; else last_show = now;
    }
    if (present) {
        id drw = TB_MSG(id, tb_mtl.layer, "nextDrawable");
        id dt = drw ? TB_MSG(id, drw, "texture") : 0;
        if (dt && (TB_MSG(unsigned long, dt, "width") != (unsigned long)tb_gw || TB_MSG(unsigned long, dt, "height") != (unsigned long)tb_gh)) dt = 0;
        if (dt || tb_gpu_back) {
            tb_mtl3 o = { 0, 0, 0 }, sz = { (unsigned long)tb_gw, (unsigned long)tb_gh, 1 };
            id bl = TB_MSG(id, cb, "blitCommandEncoder");
            if (dt)
                ((void (*)(id, SEL, id, unsigned long, unsigned long, tb_mtl3, tb_mtl3, id, unsigned long, unsigned long, tb_mtl3))objc_msgSend)(bl,
                    sel_getUid("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toTexture:destinationSlice:destinationLevel:destinationOrigin:"),
                    tb_mtl.tex, 0, 0, o, sz, dt, 0, 0, o);
            if (tb_gpu_back)
                ((void (*)(id, SEL, id, unsigned long, unsigned long, tb_mtl3, tb_mtl3, id, unsigned long, unsigned long, unsigned long))objc_msgSend)(bl,
                    sel_getUid("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toBuffer:destinationOffset:destinationBytesPerRow:destinationBytesPerImage:"),
                    tb_mtl.tex, 0, 0, o, sz, tb_mtl.rbuf, 0, (unsigned long)tb_gw * 4, (unsigned long)tb_gw * tb_gh * 4);
            TB_MSG(void, bl, "endEncoding");
        }
        if (dt) TB_MSG1(void, cb, "presentDrawable:", id, drw);
    }
    TB_MSG(void, cb, "commit");
    // TB_GPU_CHECK: дождаться этого кадра, чтобы сверить; иначе видеокарта рисует, а мы идём дальше
    if (present && tb_gpu_back) TB_MSG(void, cb, "waitUntilCompleted");
    tb_mtl.cbs[tb_gslot] = TB_MSG(id, cb, "retain");
    objc_autoreleasePoolPop(pool);
    if (present && tb_gpu_back) tb_gpu_compare();
    // следующий набор: ждём, только если видеокарта ещё рисует из него кадр трёхкадровой давности
    tb_gslot = (tb_gslot + 1) % TB_GSLOTS;
    id old = tb_mtl.cbs[tb_gslot];
    if (old) { TB_MSG(void, old, "waitUntilCompleted"); TB_MSG(void, old, "release"); tb_mtl.cbs[tb_gslot] = 0; }
    tb_gi = (tb_ginst *)TB_MSG(void *, tb_mtl.ibuf[tb_gslot], "contents");
    tb_gin = 0;
    memcpy(tb_kstart, tb_krec, sizeof tb_kstart);   // следующий набор начинается с того скругления, что записано
    tb_grn = 0;
    tb_gtn = 0;
    tb_gln = 0;
    if (tb_mtlsh.ok) { tb_shrecs = tb_mtlsh.rmap + (size_t)tb_gslot * TB_SHR_CAP * TB_SHR_N; TB_SHB_AT(tb_mtlsh.rmap); }
    tb_shrn = 0;
    tb_gbatch++;
}
#define TB_WPLAT id wnd; id layer; uint32_t *pres[3]; int pres_i;
#define TB_WPLAT_SAVE(s) (s)->wnd = tb_wnd; (s)->layer = tb_layer; memcpy((s)->pres, tb_pres, sizeof tb_pres); (s)->pres_i = tb_pres_i;
#define TB_WPLAT_LOAD(s) tb_wnd = (s)->wnd; tb_layer = (s)->layer; memcpy(tb_pres, (s)->pres, sizeof tb_pres); tb_pres_i = (s)->pres_i;
TB_API uintptr_t tb_gfx_handle(void) { return (uintptr_t)tb_wnd; }
TB_API id tb_mac_dlg = 0;   // кто слушает «закрыть окно» (один на все окна)
// кадр процессора в окно: картинка из tb_px как содержимое слоя
TB_API void tb_gfx_show(void) {
    size_t bytes = (size_t)tb_gw * tb_gh * 4;
    uint32_t *buf = tb_pres[tb_pres_i];
    tb_pres_i = (tb_pres_i + 1) % 3;
    memcpy(buf, tb_px, bytes);
    CGDataProviderRef prov = CGDataProviderCreateWithData(0, buf, bytes, 0);
    CGImageRef img = CGImageCreate(tb_gw, tb_gh, 8, 32, tb_gw * 4, tb_cgspace,
        kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little, prov, 0, false, kCGRenderingIntentDefault);
    TB_MSG1(void, tb_layer, "setContents:", id, (id)img);
    CGImageRelease(img);
    CGDataProviderRelease(prov);
    TB_MSG(void, TB_CLS("CATransaction"), "flush");
}
// размер окна в точках (на Retina точка = 2×2 пикселя экрана), если его можно тянуть
TB_API void tb_mac_size(void) {
    if (!tb_resizable) return;
    CGRect r;
    id view = TB_MSG(id, tb_wnd, "contentView");
#if defined(__x86_64__)
    ((void (*)(CGRect *, id, SEL))objc_msgSend_stret)(&r, view, sel_getUid("bounds"));
#else
    r = TB_MSG(CGRect, view, "bounds");
#endif
    int w = (int)(r.size.width * tb_sc + 0.5), h = (int)(r.size.height * tb_sc + 0.5);
    if (w > 0 && h > 0 && (w != tb_gw || h != tb_gh)) { tb_new_w = w; tb_new_h = h; }
}
// ввод текста как у обычной программы Mac: клавишу толкует сама система
// (её сочетания, свои настройки человека в KeyBindings, смена языка, буквы с акцентом ´+e).
// Буквы приходят в insertText:, а правка — командами (moveWordLeft:, deleteBackward:) в text_keys()
typedef struct { unsigned long loc, len; } tb_nsrange;
TB_API int tb_mac_marked = 0, tb_mac_tblock = 0;   // block: держат Cmd или Ctrl — буквы не печатаем
TB_API Class tb_mac_vcls = 0;
static BOOL tb_mv_yes(id self, SEL s) { (void)self; (void)s; return YES; }
static void tb_mv_put(id str) {
    if (!str || tb_mac_tblock) return;
    if (TB_MSG1(BOOL, str, "respondsToSelector:", SEL, sel_getUid("string"))) str = TB_MSG(id, str, "string");
    const char *u = str ? TB_MSG(const char *, str, "UTF8String") : 0;
    if (u) tb_type_utf8(u);
}
static void tb_mv_insert(id self, SEL s, id str) { (void)self; (void)s; tb_mac_marked = 0; tb_mv_put(str); }
static void tb_mv_insert2(id self, SEL s, id str, tb_nsrange r) { (void)r; tb_mv_insert(self, s, str); }
static void tb_mv_command(id self, SEL s, SEL cmd) { (void)self; (void)s; if (cmd) tb_tkeys_add(sel_getName(cmd)); }
static void tb_mv_mark(id self, SEL s, id str, tb_nsrange a, tb_nsrange b) {
    (void)self; (void)s; (void)a; (void)b;
    if (str && TB_MSG1(BOOL, str, "respondsToSelector:", SEL, sel_getUid("string"))) str = TB_MSG(id, str, "string");
    tb_mac_marked = str && TB_MSG(unsigned long, str, "length") > 0;
}
static void tb_mv_unmark(id self, SEL s) { (void)self; (void)s; tb_mac_marked = 0; }
static BOOL tb_mv_has_mark(id self, SEL s) { (void)self; (void)s; return tb_mac_marked ? YES : NO; }
static tb_nsrange tb_mv_mark_range(id self, SEL s) { (void)self; (void)s; tb_nsrange r = { tb_mac_marked ? 0 : 0x7fffffffffffffffUL, 0 }; return r; }
static tb_nsrange tb_mv_sel_range(id self, SEL s) { (void)self; (void)s; tb_nsrange r = { 0, 0 }; return r; }
static id tb_mv_attrs(id self, SEL s) { (void)self; (void)s; return TB_MSG(id, TB_CLS("NSArray"), "array"); }
static id tb_mv_sub(id self, SEL s, tb_nsrange r, void *act) { (void)self; (void)s; (void)r; (void)act; return 0; }
static unsigned long tb_mv_index(id self, SEL s, CGPoint p) { (void)self; (void)s; (void)p; return 0x7fffffffffffffffUL; }
static CGRect tb_mv_rect(id self, SEL s, tb_nsrange r, void *act) { (void)self; (void)s; (void)r; (void)act; return CGRectMake(0, 0, 0, 0); }
static void tb_mv_key(id self, SEL s, id ev) { (void)self; (void)s; (void)ev; }   // клавиши разбирает tb_gfx_events
TB_API id tb_mac_new_view(void) {
    if (!tb_mac_vcls) {
        Class c = objc_allocateClassPair((Class)TB_CLS("NSView"), "TachbitTextView", 0);
        class_addMethod(c, sel_getUid("acceptsFirstResponder"), (IMP)tb_mv_yes, "c@:");
        class_addMethod(c, sel_getUid("keyDown:"), (IMP)tb_mv_key, "v@:@");
        class_addMethod(c, sel_getUid("insertText:"), (IMP)tb_mv_insert, "v@:@");
        class_addMethod(c, sel_getUid("insertText:replacementRange:"), (IMP)tb_mv_insert2, "v@:@{_NSRange=QQ}");
        class_addMethod(c, sel_getUid("doCommandBySelector:"), (IMP)tb_mv_command, "v@::");
        class_addMethod(c, sel_getUid("setMarkedText:selectedRange:replacementRange:"), (IMP)tb_mv_mark, "v@:@{_NSRange=QQ}{_NSRange=QQ}");
        class_addMethod(c, sel_getUid("unmarkText"), (IMP)tb_mv_unmark, "v@:");
        class_addMethod(c, sel_getUid("hasMarkedText"), (IMP)tb_mv_has_mark, "c@:");
        class_addMethod(c, sel_getUid("markedRange"), (IMP)tb_mv_mark_range, "{_NSRange=QQ}@:");
        class_addMethod(c, sel_getUid("selectedRange"), (IMP)tb_mv_sel_range, "{_NSRange=QQ}@:");
        class_addMethod(c, sel_getUid("validAttributesForMarkedText"), (IMP)tb_mv_attrs, "@@:");
        class_addMethod(c, sel_getUid("attributedSubstringForProposedRange:actualRange:"), (IMP)tb_mv_sub, "@@:{_NSRange=QQ}^{_NSRange=QQ}");
        class_addMethod(c, sel_getUid("characterIndexForPoint:"), (IMP)tb_mv_index, "Q@:{CGPoint=dd}");
        class_addMethod(c, sel_getUid("firstRectForCharacterRange:actualRange:"), (IMP)tb_mv_rect, "{CGRect={CGPoint=dd}{CGSize=dd}}@:{_NSRange=QQ}^{_NSRange=QQ}");
        Protocol *pr = objc_getProtocol("NSTextInputClient");
        if (pr) class_addProtocol(c, pr);
        objc_registerClassPair(c);
        tb_mac_vcls = c;
    }
    return TB_MSG(id, TB_MSG(id, (id)tb_mac_vcls, "alloc"), "init");
}
// ещё одно окно (window_new): кадр рисует процессор
TB_API int tb_gfx_open2(const char *title) {
    tb_wnd = ((id(*)(id, SEL, CGRect, unsigned long, unsigned long, BOOL))objc_msgSend)(
        TB_MSG(id, TB_CLS("NSWindow"), "alloc"), sel_getUid("initWithContentRect:styleMask:backing:defer:"),
        CGRectMake(0, 0, tb_gw / tb_sc, tb_gh / tb_sc), 1 | 2 | 4, 2, NO);
    if (!tb_wnd) return 0;
    TB_MSG1(void, tb_wnd, "setReleasedWhenClosed:", BOOL, NO);
    if (tb_mac_dlg) TB_MSG1(void, tb_wnd, "setDelegate:", id, tb_mac_dlg);
    id view = tb_mac_new_view();
    TB_MSG1(void, tb_wnd, "setContentView:", id, view);
    TB_MSG1(BOOL, tb_wnd, "makeFirstResponder:", id, view);
    tb_tkeys_on = 1;
    if (!tb_cgspace) tb_cgspace = CGColorSpaceCreateDeviceRGB();
    TB_MSG1(void, view, "setWantsLayer:", BOOL, YES);
    tb_layer = TB_MSG(id, view, "layer");
    id nearest = TB_MSG1(id, TB_CLS("NSString"), "stringWithUTF8String:", const char *, "nearest");
    TB_MSG1(void, tb_layer, "setMagnificationFilter:", id, nearest);
    TB_MSG1(void, tb_layer, "setContentsScale:", double, tb_sc);
    for (int i = 0; i < 3; i++) {
        tb_pres[i] = malloc((size_t)tb_gw * tb_gh * 4);
        if (!tb_pres[i]) return 0;
    }
    tb_pres_i = 0;
    TB_MSG1(void, tb_wnd, "setTitle:", id, TB_MSG1(id, TB_CLS("NSString"), "stringWithUTF8String:", const char *, title));
    TB_MSG1(void, tb_wnd, "setAcceptsMouseMovedEvents:", BOOL, YES);
    TB_MSG(void, tb_wnd, "center");
    TB_MSG1(void, tb_wnd, "makeKeyAndOrderFront:", id, 0);
    return 1;
}
TB_API void tb_gfx_close2(void) {
    TB_MSG(void, tb_wnd, "close");
    TB_MSG(void, tb_wnd, "release");
    for (int i = 0; i < 3; i++) { free(tb_pres[i]); tb_pres[i] = 0; }
    tb_wnd = 0; tb_layer = 0;
}
// меню Mac в верхней строке экрана: первое меню — имя программы (Скрыть, Выйти), дальше свои
TB_API id tb_mac_menu = 0, tb_mac_mtarget = 0;
TB_API id tb_mac_tops[32];
TB_API char *tb_mac_topname[32];
TB_API int tb_mac_ntop = 0;
TB_API void tb_mac_menu_pick(id self, SEL s, id sender) { (void)self; (void)s; tb_menu_hit = (int)TB_MSG(long, sender, "tag") + 1; }
TB_API void tb_mac_menu_quit(id self, SEL s, id sender) { (void)self; (void)s; (void)sender; tb_wmark_closed(0); }
TB_API id tb_mac_item(const char *title, const char *sel, const char *key) {
    id it = TB_MSG(id, TB_CLS("NSMenuItem"), "alloc");
    return ((id(*)(id, SEL, id, SEL, id))objc_msgSend)(it, sel_getUid("initWithTitle:action:keyEquivalent:"),
        tb_ns_str(title), sel ? sel_getUid(sel) : (SEL)0, tb_ns_str(key));
}
TB_API id tb_mac_newmenu(const char *title) {
    return TB_MSG1(id, TB_MSG(id, TB_CLS("NSMenu"), "alloc"), "initWithTitle:", id, tb_ns_str(title));
}
TB_API void tb_mac_menu_init(void) {
    Class c = objc_allocateClassPair((Class)TB_CLS("NSObject"), "TachbitMenuTarget", 0);
    class_addMethod(c, sel_getUid("tbPick:"), (IMP)tb_mac_menu_pick, "v@:@");
    class_addMethod(c, sel_getUid("tbQuit:"), (IMP)tb_mac_menu_quit, "v@:@");
    objc_registerClassPair(c);
    tb_mac_mtarget = TB_MSG(id, TB_MSG(id, (id)c, "alloc"), "init");
    tb_mac_menu = tb_mac_newmenu("");
    id appi = tb_mac_item("", 0, "");
    id appm = tb_mac_newmenu("");
    int en = tb_lang_en();
    TB_MSG1(void, appm, "addItem:", id, tb_mac_item(en ? "Hide" : "Скрыть", "hide:", "h"));
    id quit = tb_mac_item(en ? "Quit" : "Выйти", "tbQuit:", "q");
    TB_MSG1(void, quit, "setTarget:", id, tb_mac_mtarget);
    TB_MSG1(void, appm, "addItem:", id, TB_MSG(id, TB_CLS("NSMenuItem"), "separatorItem"));
    TB_MSG1(void, appm, "addItem:", id, quit);
    TB_MSG1(void, appi, "setSubmenu:", id, appm);
    TB_MSG1(void, tb_mac_menu, "addItem:", id, appi);
    TB_MSG1(void, tb_nsapp, "setMainMenu:", id, tb_mac_menu);
}
TB_API int tb_gfx_menu_native(void) { return 1; }
TB_API int tb_gfx_menu_add(int n, const char *top, const char *item, const char *key, int mods) {
    if (!tb_nsapp) return 0;
    if (!tb_mac_menu) tb_mac_menu_init();
    int t = 0;
    while (t < tb_mac_ntop && strcmp(tb_mac_topname[t], top) != 0) t++;
    if (t == tb_mac_ntop) {
        if (t == 32) return 0;
        id sub = tb_mac_newmenu(top);
        id ti = tb_mac_item(top, 0, "");
        TB_MSG1(void, ti, "setSubmenu:", id, sub);
        TB_MSG1(void, tb_mac_menu, "addItem:", id, ti);
        tb_mac_tops[t] = sub;
        tb_mac_topname[t] = strdup(top);
        tb_mac_ntop++;
    }
    if (strcmp(item, "-") == 0) {
        TB_MSG1(void, tb_mac_tops[t], "addItem:", id, TB_MSG(id, TB_CLS("NSMenuItem"), "separatorItem"));
        return 1;
    }
    id it = tb_mac_item(item, "tbPick:", key);
    TB_MSG1(void, it, "setTarget:", id, tb_mac_mtarget);
    TB_MSG1(void, it, "setTag:", long, (long)n);
    if (key[0]) {
        unsigned long m = 0;
        if (mods & 1) m |= 1UL << 20;   // Command
        if (mods & 2) m |= 1UL << 17;   // Shift
        if (mods & 4) m |= 1UL << 19;   // Option
        if (mods & 8) m |= 1UL << 18;   // Control
        TB_MSG1(void, it, "setKeyEquivalentModifierMask:", unsigned long, m);
    }
    TB_MSG1(void, tb_mac_tops[t], "addItem:", id, it);
    return 1;
}
// полный экран Mac: своё пространство на весь экран (как зелёная кнопка окна)
TB_API void tb_gfx_fullscreen(int on) {
    TB_MSG1(void, tb_wnd, "setCollectionBehavior:", unsigned long, 1UL << 7);
    int now = (TB_MSG(unsigned long, tb_wnd, "styleMask") & (1UL << 14)) != 0;
    if (now != (on != 0)) TB_MSG1(void, tb_wnd, "toggleFullScreen:", id, 0);
}
// захват мыши: курсор спрятан и стоит на месте, а сдвиг приходит в событиях (deltaX, deltaY)
TB_API void tb_gfx_lock(int on) {
    CGAssociateMouseAndMouseCursorPosition(on ? 0 : 1);
    tb_gfx_cursor(on ? 7 : tb_cursor_prog);
}
// окно без клавиатуры (выбрали другое) — его клавиши отпущены
TB_API void tb_gfx_poll(void) {
    if (!TB_MSG(BOOL, tb_wnd, "isKeyWindow")) memset(tb_keys, 0, sizeof tb_keys);
    tb_mac_size();
}
TB_API int tb_gfx_open(const char *title) {
    tb_nsapp = TB_MSG(id, TB_CLS("NSApplication"), "sharedApplication");
    TB_MSG1(void, tb_nsapp, "setActivationPolicy:", long, 0);
    tb_wnd = ((id(*)(id, SEL, CGRect, unsigned long, unsigned long, BOOL))objc_msgSend)(
        TB_MSG(id, TB_CLS("NSWindow"), "alloc"), sel_getUid("initWithContentRect:styleMask:backing:defer:"),
        CGRectMake(0, 0, tb_gw / tb_sc, tb_gh / tb_sc), 1 | 2 | 4, 2, NO);
    if (!tb_wnd) return 0;
    Class dc = objc_allocateClassPair((Class)TB_CLS("NSObject"), "TachbitWindowDelegate", 0);
    class_addMethod(dc, sel_getUid("windowShouldClose:"), (IMP)tb_nswnd_close, "c@:@");
    objc_registerClassPair(dc);
    tb_mac_dlg = TB_MSG(id, TB_MSG(id, (id)dc, "alloc"), "init");
    TB_MSG1(void, tb_wnd, "setDelegate:", id, tb_mac_dlg);
    id view = tb_mac_new_view();
    TB_MSG1(void, tb_wnd, "setContentView:", id, view);
    TB_MSG1(BOOL, tb_wnd, "makeFirstResponder:", id, view);
    tb_tkeys_on = 1;
    CGColorSpaceRef space = CGDisplayCopyColorSpace(CGMainDisplayID());
    if (!space) space = CGColorSpaceCreateDeviceRGB();
    tb_cgspace = space;
    if (tb_gpu_want()) tb_gpu_on = tb_mtl_init(view);
    tb_mac_cur = tb_cursor_want;
    if (!tb_gpu_on) {
        tb_gpu_say("процессор");
        TB_MSG1(void, view, "setWantsLayer:", BOOL, YES);
        tb_layer = TB_MSG(id, view, "layer");
        id nearest = TB_MSG1(id, TB_CLS("NSString"), "stringWithUTF8String:", const char *, "nearest");
        TB_MSG1(void, tb_layer, "setMagnificationFilter:", id, nearest);
        TB_MSG1(void, tb_layer, "setContentsScale:", double, tb_sc);
        for (int i = 0; i < 3; i++) {
            tb_pres[i] = malloc((size_t)tb_gw * tb_gh * 4);
            if (!tb_pres[i]) return 0;
        }
    }
    TB_MSG1(void, tb_wnd, "setTitle:", id, TB_MSG1(id, TB_CLS("NSString"), "stringWithUTF8String:", const char *, title));
    TB_MSG1(void, tb_wnd, "setAcceptsMouseMovedEvents:", BOOL, YES);
    TB_MSG1(void, tb_wnd, "makeKeyAndOrderFront:", id, 0);
    TB_MSG(void, tb_wnd, "center");
    TB_MSG(void, tb_nsapp, "finishLaunching");
    TB_MSG1(void, tb_nsapp, "activateIgnoringOtherApps:", BOOL, YES);
    return 1;
}
TB_API void tb_gfx_resizable(void) { TB_MSG1(void, tb_wnd, "setStyleMask:", unsigned long, 1 | 2 | 4 | 8); }
TB_API void tb_gfx_reimage(void) {
    if (tb_gpu_on) return;
    for (int i = 0; i < 3; i++) { free(tb_pres[i]); tb_pres[i] = malloc((size_t)tb_gw * tb_gh * 4); }
}
TB_API void tb_gfx_events(void) {
    // пул: временные объекты Cocoa (события, кадры) освобождаются каждый кадр
    void *pool = objc_autoreleasePoolPush();
    tb_hdr_present();
    tb_shot_before();
    if (tb_gpu_on) tb_gpu_flush(1);
    else tb_gfx_show();
    tb_shot_after();
    int was = tb_wcur;
    // окно свёрнуто или целиком закрыто другими (occlusionState без бита «видно»)
    if (tb_wnd) tb_hidden = (((unsigned long (*)(id, SEL))objc_msgSend)(tb_wnd, sel_getUid("occlusionState")) & 2) == 0;
    id mode = TB_MSG1(id, TB_CLS("NSString"), "stringWithUTF8String:", const char *, "kCFRunLoopDefaultMode");
    if (tb_mac_cur) tb_mac_cursor_apply();
    while (1) {
        id ev = ((id(*)(id, SEL, unsigned long long, id, id, BOOL))objc_msgSend)(tb_nsapp,
            sel_getUid("nextEventMatchingMask:untilDate:inMode:dequeue:"), ~0ULL, 0, mode, YES);
        if (!ev) break;
        if (tb_wn > 1) {   // событие другого окна
            id ew = TB_MSG(id, ev, "window");
            int w = ew ? tb_wfind((uintptr_t)ew) : -1;
            if (w >= 0) tb_wswitch(w);
        }
        unsigned long t = TB_MSG(unsigned long, ev, "type");
        if (t == 1) tb_mdown = tb_mtap = 1;
        else if (t == 2) tb_mdown = 0;
        if (t == 3 || t == 4) tb_side(2, t == 3);   // правая кнопка (на тачпаде — щелчок двумя пальцами)
        if ((t == 1 || t == 2 || t == 3 || t == 4 || t == 5 || t == 6) && !tb_mlock) {
            CGPoint p = TB_MSG(CGPoint, ev, "locationInWindow");
            tb_mx = (int)(p.x * tb_sc); tb_my = (int)(tb_gh - p.y * tb_sc);
        }
        if (t == 5 || t == 6 || t == 7 || t == 27) {   // сдвиг мыши (и когда курсор заперт)
            tb_mdx += TB_MSG(double, ev, "deltaX") * tb_sc;
            tb_mdy += TB_MSG(double, ev, "deltaY") * tb_sc;
        }
        // Cmd+клавиша из меню: пункт выбирается, программе клавиша не идёт
        if (t == 10 && tb_mac_menu && (TB_MSG(unsigned long, ev, "modifierFlags") & ((1UL << 20) | (1UL << 18)))
            && TB_MSG1(BOOL, tb_mac_menu, "performKeyEquivalent:", id, ev)) continue;
        if (t == 10 || t == 11) {
            unsigned short k = TB_MSG(unsigned short, ev, "keyCode");
            if (k < 128 && tb_mac_keys[k]) { tb_keys[tb_mac_keys[k]] = t == 10; if (t == 10) tb_ktap[tb_mac_keys[k]] = 1; }
            if (t == 10) {
                // клавишу толкует система: буквы — в insertText:, правка — командами (text_keys)
                tb_mac_tblock = (TB_MSG(unsigned long, ev, "modifierFlags") & ((1UL << 20) | (1UL << 18))) != 0;
                id v = TB_MSG(id, tb_wnd, "contentView");
                id arr = TB_MSG1(id, TB_CLS("NSArray"), "arrayWithObject:", id, ev);
                if (v) TB_MSG1(void, v, "interpretKeyEvents:", id, arr);
                tb_mac_tblock = 0;
            }
            continue;   // клавиши не отдаём окну: иначе Mac пищит
        }
        if (t == 22) tb_wheel_add(TB_MSG(double, ev, "deltaY"));   // колёсико и два пальца на тачпаде
        if (t == 25 || t == 26) {   // другие кнопки мыши: 2 — средняя, 3 — назад, 4 — вперёд
            long n = TB_MSG(long, ev, "buttonNumber");
            if (n == 3 || n == 4) tb_side((int)n - 3, t == 25);
            if (n == 2) tb_side(3, t == 25);
        }
        if (t == 12) {  // Shift
            unsigned long m = TB_MSG(unsigned long, ev, "modifierFlags");
            tb_keys[TB_K_SHIFT] = (m & (1UL << 17)) != 0;
            int was_cmd = tb_keys[TB_K_CMD], was_ctrl = tb_keys[TB_K_CTRL], was_alt = tb_keys[TB_K_ALT];
            tb_keys[TB_K_CTRL] = (m & (1UL << 18)) != 0;
            tb_keys[TB_K_ALT] = (m & (1UL << 19)) != 0;   // Option
            tb_keys[TB_K_CMD] = (m & (1UL << 20)) != 0;   // Command
            if (tb_keys[TB_K_CMD] && !was_cmd) tb_ktap[TB_K_CMD] = 1;
            if (tb_keys[TB_K_CTRL] && !was_ctrl) tb_ktap[TB_K_CTRL] = 1;
            // пока держат Command, Mac не сообщает, что другую клавишу отпустили:
            // Command отпустили — значит, и те клавиши уже не нажаты
            if (was_cmd && !tb_keys[TB_K_CMD])
                for (int i = 0; i < (int)(sizeof tb_keys / sizeof tb_keys[0]); i++)
                    if (i != TB_K_SHIFT && i != TB_K_CTRL && i != TB_K_ALT && i != TB_K_CMD) tb_keys[i] = 0;
            if (tb_keys[TB_K_ALT] && !was_alt) tb_ktap[TB_K_ALT] = 1;
        }
        TB_MSG1(void, tb_nsapp, "sendEvent:", id, ev);
    }
    if (tb_wcur != was) tb_wswitch(was);
    tb_mac_size();
    objc_autoreleasePoolPop(pool);
}
#elif defined(_WIN32)
// окно на Windows: обычное окно Win32, кадр рисует GDI (StretchDIBits), нужна -lgdi32
TB_API HWND tb_hwnd = 0;
TB_API BITMAPINFO tb_bmi;
TB_API int tb_win_key(WPARAM v) {
    if ((v >= 'A' && v <= 'Z') || (v >= '0' && v <= '9')) return (int)v;
    switch (v) {
    case VK_RETURN: return TB_K_ENTER; case VK_ESCAPE: return TB_K_ESC; case VK_SPACE: return TB_K_SPACE;
    case VK_BACK: return TB_K_BACK; case VK_TAB: return TB_K_TAB; case VK_UP: return TB_K_UP;
    case VK_DOWN: return TB_K_DOWN; case VK_LEFT: return TB_K_LEFT; case VK_RIGHT: return TB_K_RIGHT;
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: return TB_K_SHIFT;
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: return TB_K_CTRL;
    case VK_MENU: case VK_LMENU: case VK_RMENU: return TB_K_ALT;
    case VK_DELETE: return TB_K_DEL; case VK_HOME: return TB_K_HOME; case VK_END: return TB_K_END;
    case VK_PRIOR: return TB_K_PGUP; case VK_NEXT: return TB_K_PGDN;
    case VK_OEM_4: return '['; case VK_OEM_6: return ']'; case VK_OEM_PERIOD: return '.'; case VK_OEM_COMMA: return ',';
    case VK_OEM_MINUS: return '-'; case VK_OEM_PLUS: return '='; case VK_OEM_2: return '/'; case VK_OEM_1: return ';';
    case VK_OEM_7: return '\''; case VK_OEM_3: return '`'; case VK_OEM_5: return '\\';
    }
    if (v >= VK_F1 && v <= VK_F12) return TB_K_F1 + (int)(v - VK_F1);
    return 0;
}
TB_API void tb_win_blit(HDC dc) {
    StretchDIBits(dc, 0, 0, tb_gw, tb_gh, 0, 0, tb_gw, tb_gh, tb_px, &tb_bmi, DIB_RGB_COLORS, SRCCOPY);
}
TB_API int tb_win_cur;
#define TB_WPLAT HWND hwnd; BITMAPINFO bmi;
#define TB_WPLAT_SAVE(s) (s)->hwnd = tb_hwnd; (s)->bmi = tb_bmi;
#define TB_WPLAT_LOAD(s) tb_hwnd = (s)->hwnd; tb_bmi = (s)->bmi;
TB_API uintptr_t tb_gfx_handle(void) { return (uintptr_t)tb_hwnd; }
static LRESULT tb_win_proc_in(HWND h, UINT msg, WPARAM wp, LPARAM lp);
// сообщение другого окна: на время ответа это окно — текущее
TB_API LRESULT CALLBACK tb_win_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    int was = tb_wcur, w = tb_wn > 1 ? tb_wfind((uintptr_t)h) : -1;
    if (w >= 0) tb_wswitch(w);
    LRESULT r = tb_win_proc_in(h, msg, wp, lp);
    if (tb_wcur != was) tb_wswitch(was);
    return r;
}
static LRESULT tb_win_proc_in(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CLOSE: tb_gclosed = 1; return 0;   // окно закроет сама программа: window_alive() вернёт false
    case WM_SETCURSOR:   // над окном — курсор, который выбрала программа (set_cursor)
        if (LOWORD(lp) == HTCLIENT) { tb_gfx_cursor(tb_win_cur); return TRUE; }
        break;
    case WM_COMMAND:   // пункт меню
        if (HIWORD(wp) == 0 && LOWORD(wp) >= 1000) { tb_menu_hit = LOWORD(wp) - 1000 + 1; return 0; }
        break;
    case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_KEYUP: case WM_SYSKEYUP: {
        int k = tb_win_key(wp);
        if (msg == WM_KEYDOWN && k && GetKeyState(VK_CONTROL) < 0)
            for (int i = 0; i < tb_menu_n && i < TB_MENU_MAX; i++) {
                int m = tb_wmmods[i];
                if (tb_wmkey[i] == k && ((m & 2) != 0) == (GetKeyState(VK_SHIFT) < 0) && ((m & 4) != 0) == (GetKeyState(VK_MENU) < 0)) { tb_menu_hit = i + 1; return 0; }
            }
        if (k) { tb_keys[k] = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN; if (tb_keys[k]) tb_ktap[k] = 1; }
        if (wp != VK_F4) return 0;   // Alt+F4 пусть закрывает окно
        break;
    }
    case WM_MOUSEMOVE: if (!tb_mlock) tb_mouse_at((short)LOWORD(lp), (short)HIWORD(lp)); return 0;
    case WM_INPUT: {   // захваченная мышь: сдвиг прямо от мыши (без ускорения Windows)
        RAWINPUT ri;
        UINT sz = sizeof ri;
        if (tb_mlock && GetRawInputData((HRAWINPUT)lp, RID_INPUT, &ri, &sz, sizeof(RAWINPUTHEADER)) != (UINT)-1
            && ri.header.dwType == RIM_TYPEMOUSE && !(ri.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
            tb_mdx += ri.data.mouse.lLastX; tb_mdy += ri.data.mouse.lLastY;
        }
        break;
    }
    case WM_MOUSEWHEEL: tb_wheel_add((short)HIWORD(wp) / 120.0); return 0;
    case WM_XBUTTONDOWN: case WM_XBUTTONUP: tb_side(HIWORD(wp) == 2, msg == WM_XBUTTONDOWN); return TRUE;
    case WM_CHAR: {   // буква из TranslateMessage, в UTF-16: русские тоже, пары для смайликов
        static unsigned hi = 0;
        unsigned u = (unsigned)wp;
        if (u >= 0xD800 && u < 0xDC00) { hi = u; return 0; }
        if (u >= 0xDC00 && u < 0xE000) { if (hi) tb_type_cp(0x10000 + ((hi - 0xD800) << 10) + (u - 0xDC00)); hi = 0; return 0; }
        tb_type_cp(u);
        return 0;
    }
    case WM_LBUTTONDOWN: tb_mdown = tb_mtap = 1; tb_mx = (short)LOWORD(lp); tb_my = (short)HIWORD(lp); SetCapture(h); return 0;
    case WM_LBUTTONUP: tb_mdown = 0; tb_mx = (short)LOWORD(lp); tb_my = (short)HIWORD(lp); ReleaseCapture(); return 0;
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: tb_side(2, msg == WM_RBUTTONDOWN); tb_mx = (short)LOWORD(lp); tb_my = (short)HIWORD(lp); return 0;
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: tb_side(3, msg == WM_MBUTTONDOWN); tb_mx = (short)LOWORD(lp); tb_my = (short)HIWORD(lp); return 0;
    case WM_KILLFOCUS: memset(tb_keys, 0, sizeof tb_keys); return 0;
    case WM_SIZE: if (wp != SIZE_MINIMIZED && LOWORD(lp) && HIWORD(lp)) { tb_new_w = LOWORD(lp); tb_new_h = HIWORD(lp); } return 0;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); if (tb_px && !tb_gpu_on) tb_win_blit(dc); EndPaint(h, &ps); return 0; }
    }
    return DefWindowProcW(h, msg, wp, lp);
}
TB_API void tb_gfx_resizable(void) {
    LONG_PTR st = GetWindowLongPtrW(tb_hwnd, GWL_STYLE);
    SetWindowLongPtrW(tb_hwnd, GWL_STYLE, st | WS_THICKFRAME | WS_MAXIMIZEBOX);
    SetWindowPos(tb_hwnd, 0, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
}
TB_API void tb_gfx_reimage(void) { tb_bmi.bmiHeader.biWidth = tb_gw; tb_bmi.bmiHeader.biHeight = -tb_gh; }
// окно Windows для Vulkan
TB_API int tb_win_surface(void) {
    struct { uint32_t sType; const void *pNext; VkFlags flags; HINSTANCE inst; HWND hwnd; } ci = { 1000009000, 0, 0, GetModuleHandleW(0), tb_hwnd };
    VkResult (TBVK_CALL *mk)(VkInstance, const void *, const void *, VkSurfaceKHR *) =
        (VkResult (TBVK_CALL *)(VkInstance, const void *, const void *, VkSurfaceKHR *))tbvk_gipa(tb_vk.inst, "vkCreateWin32SurfaceKHR");
    return mk && mk(tb_vk.inst, &ci, 0, &tb_vk.surf) == 0;
}
// window_sharp на Windows: программа сама отвечает за масштаб (150%, 200%) — окно в настоящих точках
TB_API double tb_gfx_scale(void) {
    SetProcessDPIAware();
    HDC dc = GetDC(0);
    int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ReleaseDC(0, dc);
    return dpi / 96.0;
}
TB_API int tb_gfx_open(const char *title) {
    HINSTANCE inst = GetModuleHandleW(0);
    WNDCLASSW wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = tb_win_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(0, IDC_ARROW);
    wc.lpszClassName = L"TachbitWindow";
    RegisterClassW(&wc);
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT r = { 0, 0, tb_gw, tb_gh };
    AdjustWindowRect(&r, style, FALSE);
    wchar_t *wt = tb_wide(title);
    tb_hwnd = CreateWindowExW(0, L"TachbitWindow", wt ? wt : L"Tachbit", style, CW_USEDEFAULT, CW_USEDEFAULT,
        r.right - r.left, r.bottom - r.top, 0, 0, inst, 0);
    free(wt);
    if (!tb_hwnd) return 0;
    memset(&tb_bmi, 0, sizeof tb_bmi);
    tb_bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    tb_bmi.bmiHeader.biWidth = tb_gw;
    tb_bmi.bmiHeader.biHeight = -tb_gh;   // строки сверху вниз, как в tb_px
    tb_bmi.bmiHeader.biPlanes = 1;
    tb_bmi.bmiHeader.biBitCount = 32;     // 0x00RRGGBB — ровно формат tb_px
    tb_bmi.bmiHeader.biCompression = BI_RGB;
    ShowWindow(tb_hwnd, SW_SHOW);
    SetForegroundWindow(tb_hwnd);
    tb_win_cur = tb_cursor_want;
    if (tb_gpu_want()) tb_gpu_on = tb_vk_init("VK_KHR_win32_surface", tb_win_surface);
    if (!tb_gpu_on) tb_gpu_say("процессор");
    return 1;
}
// ещё одно окно (window_new): кадр рисует процессор
TB_API int tb_gfx_open2(const char *title) {
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT r = { 0, 0, tb_gw, tb_gh };
    AdjustWindowRect(&r, style, FALSE);
    wchar_t *wt = tb_wide(title);
    tb_hwnd = CreateWindowExW(0, L"TachbitWindow", wt ? wt : L"Tachbit", style, CW_USEDEFAULT, CW_USEDEFAULT,
        r.right - r.left, r.bottom - r.top, 0, 0, GetModuleHandleW(0), 0);
    free(wt);
    if (!tb_hwnd) return 0;
    memset(&tb_bmi, 0, sizeof tb_bmi);
    tb_bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    tb_bmi.bmiHeader.biWidth = tb_gw;
    tb_bmi.bmiHeader.biHeight = -tb_gh;
    tb_bmi.bmiHeader.biPlanes = 1;
    tb_bmi.bmiHeader.biBitCount = 32;
    tb_bmi.bmiHeader.biCompression = BI_RGB;
    ShowWindow(tb_hwnd, SW_SHOW);
    return 1;
}
TB_API void tb_gfx_show(void) { HDC dc = GetDC(tb_hwnd); if (dc) { tb_win_blit(dc); ReleaseDC(tb_hwnd, dc); } }
TB_API void tb_gfx_close2(void) { DestroyWindow(tb_hwnd); tb_hwnd = 0; }
TB_API void tb_gfx_poll(void) {}
// меню Windows: полоса меню у окна; Ctrl+клавиша выбирает пункт (как Cmd на Mac)
TB_API HMENU tb_wmenu = 0;
TB_API HMENU tb_wtops[32];
TB_API char *tb_wtopname[32];
TB_API int tb_wntop = 0, tb_wmkey[TB_MENU_MAX], tb_wmmods[TB_MENU_MAX];
TB_API int tb_gfx_menu_native(void) { return 1; }
TB_API int tb_gfx_menu_add(int n, const char *top, const char *item, const char *key, int mods) {
    if (!tb_hwnd) return 0;
    if (!tb_wmenu) tb_wmenu = CreateMenu();
    int t = 0;
    while (t < tb_wntop && strcmp(tb_wtopname[t], top) != 0) t++;
    if (t == tb_wntop) {
        if (t == 32) return 0;
        tb_wtops[t] = CreatePopupMenu();
        wchar_t *w = tb_wide(top);
        AppendMenuW(tb_wmenu, MF_POPUP, (UINT_PTR)tb_wtops[t], w);
        free(w);
        tb_wtopname[t] = strdup(top);
        tb_wntop++;
    }
    if (strcmp(item, "-") == 0) AppendMenuW(tb_wtops[t], MF_SEPARATOR, 0, 0);
    else {
        char label[400];
        snprintf(label, sizeof label, "%s%s%s%s%s%s", item, key[0] ? "\t" : "", key[0] && (mods & 9) ? "Ctrl+" : "",
            key[0] && (mods & 2) ? "Shift+" : "", key[0] && (mods & 4) ? "Alt+" : "", key);
        if (key[0]) for (char *c = label + strlen(item) + 1; *c; c++) if (*c >= 'a' && *c <= 'z' && (c[1] == 0)) *c -= 32;
        wchar_t *w = tb_wide(label);
        AppendMenuW(tb_wtops[t], MF_STRING, 1000 + n, w);
        free(w);
        if (n < TB_MENU_MAX) {
            int k = (unsigned char)key[0];
            if (k >= 'a' && k <= 'z') k -= 32;
            tb_wmkey[n] = key[1] ? 0 : k;   // только одна буква или знак
            tb_wmmods[n] = mods;
        }
    }
    SetMenu(tb_hwnd, tb_wmenu);
    DrawMenuBar(tb_hwnd);
    return 1;
}
// полный экран: окно без рамки размером с монитор; назад — прежние рамка и место
TB_API void tb_gfx_fullscreen(int on) {
    static WINDOWPLACEMENT wp;
    static LONG_PTR old = 0;
    LONG_PTR st = GetWindowLongPtrW(tb_hwnd, GWL_STYLE);
    if (on && !old) {
        MONITORINFO mi;
        mi.cbSize = sizeof mi;
        wp.length = sizeof wp;
        if (!GetWindowPlacement(tb_hwnd, &wp) || !GetMonitorInfoW(MonitorFromWindow(tb_hwnd, MONITOR_DEFAULTTOPRIMARY), &mi)) return;
        old = st;
        SetWindowLongPtrW(tb_hwnd, GWL_STYLE, (st & ~(LONG_PTR)WS_OVERLAPPEDWINDOW) | WS_POPUP);
        SetWindowPos(tb_hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
            mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    } else if (!on && old) {
        SetWindowLongPtrW(tb_hwnd, GWL_STYLE, old);
        SetWindowPlacement(tb_hwnd, &wp);
        SetWindowPos(tb_hwnd, 0, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        old = 0;
    }
}
// захват мыши: сдвиг через Raw Input, курсор спрятан и заперт в окне (ClipCursor)
TB_API void tb_win_clip(void) {
    RECT r;
    GetClientRect(tb_hwnd, &r);
    MapWindowPoints(tb_hwnd, 0, (POINT *)&r, 2);
    ClipCursor(&r);
}
TB_API void tb_gfx_lock(int on) {
    RAWINPUTDEVICE rid;
    rid.usUsagePage = 1; rid.usUsage = 2;
    rid.dwFlags = on ? 0 : RIDEV_REMOVE; rid.hwndTarget = on ? tb_hwnd : 0;
    RegisterRawInputDevices(&rid, 1, sizeof rid);
    if (on) { tb_gfx_cursor(7); tb_win_clip(); }
    else { ClipCursor(0); tb_gfx_cursor(tb_cursor_prog); }
}
// буфер обмена Windows: текст в UTF-16
TB_API char *tb_gfx_clip_get(void) {
    if (!OpenClipboard(tb_hwnd)) return 0;
    char *out = 0;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    const wchar_t *w = h ? (const wchar_t *)GlobalLock(h) : 0;
    if (w) {
        int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, 0, 0, 0, 0);
        if (n > 0 && (out = malloc((size_t)n))) WideCharToMultiByte(CP_UTF8, 0, w, -1, out, n, 0, 0);
        GlobalUnlock(h);
    }
    CloseClipboard();
    return out;
}
TB_API void tb_gfx_clip_set(const char *s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, 0, 0);
    if (n <= 0 || !OpenClipboard(tb_hwnd)) return;
    EmptyClipboard();
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (size_t)n * sizeof(wchar_t));
    wchar_t *w = g ? (wchar_t *)GlobalLock(g) : 0;
    if (w) {
        MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
        GlobalUnlock(g);
        if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g);
    }
    CloseClipboard();
}
TB_API int tb_win_cur = 0;
TB_API void tb_gfx_cursor(int k) {
    static const LPCTSTR ids[7] = { IDC_ARROW, IDC_HAND, IDC_IBEAM, IDC_SIZEALL, IDC_SIZEWE, IDC_SIZENS, IDC_WAIT };
    tb_win_cur = k;
    SetCursor(k == 7 ? 0 : LoadCursor(0, ids[k]));
}
TB_API void tb_gfx_events(void) {
    tb_hdr_present();
    tb_shot_before();
    if (tb_gpu_on) tb_gpu_flush(1);
    else { HDC dc = GetDC(tb_hwnd); if (dc) { tb_win_blit(dc); ReleaseDC(tb_hwnd, dc); } }
    tb_shot_after();
    if (tb_mlock && GetForegroundWindow() == tb_hwnd) tb_win_clip();   // окно вернули из другой программы: запереть снова
    MSG m;
    while (PeekMessageW(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
    tb_hidden = tb_hwnd && IsIconic(tb_hwnd);
}
#else
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/XKBlib.h>
#include <X11/Xatom.h>
TB_API Display *tb_dpy = 0;
TB_API Window tb_xw;
TB_API GC tb_xgc;
TB_API XImage *tb_ximg = 0;
TB_API Atom tb_wm_del;
#define TB_WPLAT Window xw; GC xgc; XImage *ximg;
#define TB_WPLAT_SAVE(s) (s)->xw = tb_xw; (s)->xgc = tb_xgc; (s)->ximg = tb_ximg;
#define TB_WPLAT_LOAD(s) tb_xw = (s)->xw; tb_xgc = (s)->xgc; tb_ximg = (s)->ximg;
TB_API uintptr_t tb_gfx_handle(void) { return (uintptr_t)tb_xw; }
// буфер обмена держит главное окно: другие окна могут закрыться
static Window tb_x_main(void) { return tb_wn > 0 ? (Window)tb_whand[0] : tb_xw; }
TB_API void tb_x_hints(int w0, int h0, int w1, int h1) {
    XSizeHints *sh = XAllocSizeHints();
    if (!sh) return;
    sh->flags = PMinSize | PMaxSize;
    sh->min_width = w0; sh->min_height = h0; sh->max_width = w1; sh->max_height = h1;
    XSetWMNormalHints(tb_dpy, tb_xw, sh);
    XFree(sh);
}
TB_API void tb_gfx_resizable(void) { tb_x_hints(1, 1, 8192, 8192); }
TB_API void tb_gfx_reimage(void) {
    tb_ximg->data = 0;   // точки — это tb_px, их освобождает сама программа
    XDestroyImage(tb_ximg);
    int scr = DefaultScreen(tb_dpy);
    tb_ximg = XCreateImage(tb_dpy, DefaultVisual(tb_dpy, scr), 24, ZPixmap, 0, (char *)tb_px, tb_gw, tb_gh, 32, 0);
}
// окно X11 для Vulkan
TB_API int tb_x_surface(void) {
    struct { uint32_t sType; const void *pNext; VkFlags flags; Display *dpy; Window window; } ci = { 1000004000, 0, 0, tb_dpy, tb_xw };
    VkResult (TBVK_CALL *mk)(VkInstance, const void *, const void *, VkSurfaceKHR *) =
        (VkResult (TBVK_CALL *)(VkInstance, const void *, const void *, VkSurfaceKHR *))tbvk_gipa(tb_vk.inst, "vkCreateXlibSurfaceKHR");
    return mk && mk(tb_vk.inst, &ci, 0, &tb_vk.surf) == 0;
}
// window_sharp в X11: масштаб из настройки Xft.dpi (её ставят GNOME и KDE), иначе 1
TB_API double tb_gfx_scale(void) {
    if (!tb_dpy) tb_dpy = XOpenDisplay(0);
    if (!tb_dpy) return 1;
    const char *v = XGetDefault(tb_dpy, "Xft", "dpi");
    double dpi = v ? atof(v) : 96;
    return dpi > 0 ? dpi / 96.0 : 1;
}
TB_API int tb_gfx_open(const char *title) {
    if (!tb_dpy) tb_dpy = XOpenDisplay(0);
    if (!tb_dpy) return 0;
    int scr = DefaultScreen(tb_dpy);
    tb_xw = XCreateSimpleWindow(tb_dpy, RootWindow(tb_dpy, scr), 0, 0, tb_gw, tb_gh, 0, 0, 0);
    tb_xgc = XCreateGC(tb_dpy, tb_xw, 0, 0);
    XSelectInput(tb_dpy, tb_xw, ExposureMask | KeyPressMask | KeyReleaseMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | StructureNotifyMask | FocusChangeMask);
    tb_x_hints(tb_gw, tb_gh, tb_gw, tb_gh);   // размер окна не меняется, пока программа не спросит window_w()
    Xutf8SetWMProperties(tb_dpy, tb_xw, title, title, 0, 0, 0, 0, 0);
    tb_wm_del = XInternAtom(tb_dpy, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(tb_dpy, tb_xw, &tb_wm_del, 1);
    XkbSetDetectableAutoRepeat(tb_dpy, True, 0);
    XMapWindow(tb_dpy, tb_xw);
    tb_ximg = XCreateImage(tb_dpy, DefaultVisual(tb_dpy, scr), 24, ZPixmap, 0, (char *)tb_px, tb_gw, tb_gh, 32, 0);
    if (tb_gpu_want()) tb_gpu_on = tb_vk_init("VK_KHR_xlib_surface", tb_x_surface);
    if (!tb_gpu_on) tb_gpu_say("процессор");
    if (tb_cursor_want) tb_gfx_cursor(tb_cursor_want);
    return 1;
}
TB_API void tb_gfx_cursor(int k);
// ещё одно окно (window_new): кадр рисует процессор
TB_API int tb_gfx_open2(const char *title) {
    int scr = DefaultScreen(tb_dpy);
    tb_xw = XCreateSimpleWindow(tb_dpy, RootWindow(tb_dpy, scr), 0, 0, tb_gw, tb_gh, 0, 0, 0);
    if (!tb_xw) return 0;
    tb_xgc = XCreateGC(tb_dpy, tb_xw, 0, 0);
    XSelectInput(tb_dpy, tb_xw, ExposureMask | KeyPressMask | KeyReleaseMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | StructureNotifyMask | FocusChangeMask);
    tb_x_hints(tb_gw, tb_gh, tb_gw, tb_gh);
    Xutf8SetWMProperties(tb_dpy, tb_xw, title, title, 0, 0, 0, 0, 0);
    XSetWMProtocols(tb_dpy, tb_xw, &tb_wm_del, 1);
    XMapWindow(tb_dpy, tb_xw);
    tb_ximg = XCreateImage(tb_dpy, DefaultVisual(tb_dpy, scr), 24, ZPixmap, 0, (char *)tb_px, tb_gw, tb_gh, 32, 0);
    if (tb_cursor_want) tb_gfx_cursor(tb_cursor_want);
    XFlush(tb_dpy);
    return 1;
}
TB_API void tb_gfx_show(void) { XPutImage(tb_dpy, tb_xw, tb_xgc, tb_ximg, 0, 0, 0, 0, tb_gw, tb_gh); }
TB_API void tb_gfx_close2(void) {
    if (tb_ximg) { tb_ximg->data = 0; XDestroyImage(tb_ximg); tb_ximg = 0; }
    XFreeGC(tb_dpy, tb_xgc);
    XDestroyWindow(tb_dpy, tb_xw);
    XFlush(tb_dpy);
}
TB_API void tb_gfx_poll(void) {}
// у X11 нет общей строки меню: программа рисует своё (menu_native() — false)
TB_API int tb_gfx_menu_native(void) { return 0; }
TB_API int tb_gfx_menu_add(int n, const char *top, const char *item, const char *key, int mods) { (void)n; (void)top; (void)item; (void)key; (void)mods; return 0; }
// полный экран: просим менеджер окон (_NET_WM_STATE_FULLSCREEN); без менеджера (голый X) — растягиваем сами
TB_API void tb_gfx_fullscreen(int on) {
    static int saved_w = 0, saved_h = 0;
    Window root = DefaultRootWindow(tb_dpy);
    Atom chk = XInternAtom(tb_dpy, "_NET_SUPPORTING_WM_CHECK", False), type; int fmt; unsigned long n = 0, rest; unsigned char *data = 0;
    int wm = XGetWindowProperty(tb_dpy, root, chk, 0, 1, False, AnyPropertyType, &type, &fmt, &n, &rest, &data) == Success && n > 0;
    if (data) XFree(data);
    if (wm) {
        XEvent e;
        memset(&e, 0, sizeof e);
        e.xclient.type = ClientMessage; e.xclient.window = tb_xw; e.xclient.format = 32;
        e.xclient.message_type = XInternAtom(tb_dpy, "_NET_WM_STATE", False);
        e.xclient.data.l[0] = on ? 1 : 0;
        e.xclient.data.l[1] = (long)XInternAtom(tb_dpy, "_NET_WM_STATE_FULLSCREEN", False);
        e.xclient.data.l[3] = 1;
        XSendEvent(tb_dpy, root, False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
    } else if (on) {
        if (!saved_w) { saved_w = tb_gw; saved_h = tb_gh; }
        int scr = DefaultScreen(tb_dpy);
        XMoveResizeWindow(tb_dpy, tb_xw, 0, 0, (unsigned)DisplayWidth(tb_dpy, scr), (unsigned)DisplayHeight(tb_dpy, scr));
    } else if (saved_w) {
        XResizeWindow(tb_dpy, tb_xw, (unsigned)saved_w, (unsigned)saved_h);
        saved_w = saved_h = 0;
    }
    XFlush(tb_dpy);
}
// захват мыши: курсор спрятан и заперт в окне, после каждого кадра возвращается в середину
TB_API void tb_gfx_lock(int on) {
    if (on) {
        tb_gfx_cursor(7);
        XGrabPointer(tb_dpy, tb_xw, True, PointerMotionMask | ButtonPressMask | ButtonReleaseMask, GrabModeAsync, GrabModeAsync, tb_xw, None, CurrentTime);
        XWarpPointer(tb_dpy, None, tb_xw, 0, 0, 0, 0, tb_gw / 2, tb_gh / 2);
    } else {
        XUngrabPointer(tb_dpy, CurrentTime);
        tb_gfx_cursor(tb_cursor_prog);
    }
    XFlush(tb_dpy);
}
// знак клавиши → буква Unicode (русская раскладка в X11 — свои старые номера 0x6c0..0x6ff)
TB_API unsigned tb_x_uni(KeySym s) {
    static const unsigned short cyr[64] = { 0x44e, 0x430, 0x431, 0x446, 0x434, 0x435, 0x444, 0x433, 0x445, 0x438, 0x439, 0x43a, 0x43b, 0x43c, 0x43d, 0x43e, 0x43f, 0x44f, 0x440, 0x441, 0x442, 0x443, 0x436, 0x432, 0x44c, 0x44b, 0x437, 0x448, 0x44d, 0x449, 0x447, 0x44a, 0x42e, 0x410, 0x411, 0x426, 0x414, 0x415, 0x424, 0x413, 0x425, 0x418, 0x419, 0x41a, 0x41b, 0x41c, 0x41d, 0x41e, 0x41f, 0x42f, 0x420, 0x421, 0x422, 0x423, 0x416, 0x412, 0x42c, 0x42b, 0x417, 0x428, 0x42d, 0x429, 0x427, 0x42a };
    if ((s >= 0x20 && s <= 0x7e) || (s >= 0xa0 && s <= 0xff)) return (unsigned)s;
    if ((s & 0xff000000) == 0x01000000) return (unsigned)(s & 0xffffff);
    if (s >= 0x6c0 && s <= 0x6ff) return cyr[s - 0x6c0];
    if (s == 0x6a3) return 0x451;
    if (s == 0x6b3) return 0x401;
    return 0;
}
TB_API int tb_x_key(KeySym s) {
    if (s >= XK_a && s <= XK_z) return 'A' + (int)(s - XK_a);
    if (s >= XK_A && s <= XK_Z) return 'A' + (int)(s - XK_A);
    if (s >= XK_0 && s <= XK_9) return '0' + (int)(s - XK_0);
    switch (s) {
    case XK_Return: return TB_K_ENTER; case XK_Escape: return TB_K_ESC; case XK_space: return TB_K_SPACE;
    case XK_BackSpace: return TB_K_BACK; case XK_Tab: return TB_K_TAB; case XK_Up: return TB_K_UP;
    case XK_Down: return TB_K_DOWN; case XK_Left: return TB_K_LEFT; case XK_Right: return TB_K_RIGHT;
    case XK_Shift_L: case XK_Shift_R: return TB_K_SHIFT;
    case XK_Control_L: case XK_Control_R: return TB_K_CTRL;
    case XK_Alt_L: case XK_Alt_R: return TB_K_ALT;
    case XK_Delete: return TB_K_DEL; case XK_Home: return TB_K_HOME; case XK_End: return TB_K_END;
    case XK_Prior: return TB_K_PGUP; case XK_Next: return TB_K_PGDN;
    }
    if (s >= XK_F1 && s <= XK_F12) return TB_K_F1 + (int)(s - XK_F1);
    if (s > 0x20 && s < 0x7f) return (int)s;   // знаки [ ] . , / - = : у X11 номер знака — это его код
    return 0;
}
// буфер обмена X11: текст держит сама программа-владелец и отдаёт его по просьбе (SelectionRequest)
TB_API char *tb_x_clip = 0;
TB_API void tb_x_clip_answer(XSelectionRequestEvent *r) {
    Atom utf8 = XInternAtom(tb_dpy, "UTF8_STRING", False), targets = XInternAtom(tb_dpy, "TARGETS", False);
    XSelectionEvent ev;
    memset(&ev, 0, sizeof ev);
    ev.type = SelectionNotify; ev.display = r->display; ev.requestor = r->requestor;
    ev.selection = r->selection; ev.target = r->target; ev.time = r->time; ev.property = None;
    Atom prop = r->property ? r->property : r->target;
    if (r->target == targets) {
        Atom list[3] = { targets, utf8, XA_STRING };
        XChangeProperty(tb_dpy, r->requestor, prop, XA_ATOM, 32, PropModeReplace, (unsigned char *)list, 3);
        ev.property = prop;
    } else if ((r->target == utf8 || r->target == XA_STRING) && tb_x_clip) {
        XChangeProperty(tb_dpy, r->requestor, prop, r->target, 8, PropModeReplace, (unsigned char *)tb_x_clip, (int)strlen(tb_x_clip));
        ev.property = prop;
    }
    XSendEvent(tb_dpy, r->requestor, False, 0, (XEvent *)&ev);
}
TB_API void tb_gfx_clip_set(const char *s) {
    free(tb_x_clip);
    tb_x_clip = strdup(s);
    if (!tb_dpy) return;
    XSetSelectionOwner(tb_dpy, XInternAtom(tb_dpy, "CLIPBOARD", False), tb_x_main(), CurrentTime);
    XFlush(tb_dpy);
}
TB_API char *tb_gfx_clip_get(void) {
    if (!tb_dpy) return tb_x_clip ? strdup(tb_x_clip) : 0;
    Atom clip = XInternAtom(tb_dpy, "CLIPBOARD", False), utf8 = XInternAtom(tb_dpy, "UTF8_STRING", False);
    Window owner = XGetSelectionOwner(tb_dpy, clip);
    if (owner == tb_x_main()) return tb_x_clip ? strdup(tb_x_clip) : 0;
    if (owner == None) return 0;
    Atom prop = XInternAtom(tb_dpy, "TACHBIT_CLIP", False);
    XConvertSelection(tb_dpy, clip, utf8, prop, tb_x_main(), CurrentTime);
    XFlush(tb_dpy);
    // ждём ответ владельца не дольше полсекунды; чужие события по дороге не теряем
    long long until = tb_time_ms() + 500;
    while (tb_time_ms() < until) {
        XEvent e;
        if (XCheckTypedWindowEvent(tb_dpy, tb_x_main(), SelectionNotify, &e)) {
            if (e.xselection.property == None) return 0;
            Atom type; int fmt; unsigned long n = 0, rest = 0; unsigned char *data = 0;
            XGetWindowProperty(tb_dpy, tb_x_main(), prop, 0, 1 << 24, True, AnyPropertyType, &type, &fmt, &n, &rest, &data);
            char *out = 0;
            if (data && fmt == 8) { out = malloc(n + 1); if (out) { memcpy(out, data, n); out[n] = 0; } }
            if (data) XFree(data);
            return out;
        }
        if (XCheckTypedEvent(tb_dpy, SelectionRequest, &e)) tb_x_clip_answer(&e.xselectionrequest);
        struct timespec ts = { 0, 2000000 };
        nanosleep(&ts, 0);
    }
    return 0;
}
TB_API void tb_gfx_cursor(int k) {
    static Cursor cache[8];
    static const unsigned shape[8] = { 68, 60, 152, 52, 108, 116, 150, 0 };   // XC_left_ptr, hand2, xterm, fleur, sb_h, sb_v, watch
    if (!cache[k]) {
        if (k == 7) {   // спрятать: пустая картинка 1×1
            static char none = 0;
            Pixmap pm = XCreateBitmapFromData(tb_dpy, tb_xw, &none, 1, 1);
            XColor black; memset(&black, 0, sizeof black);
            cache[k] = XCreatePixmapCursor(tb_dpy, pm, pm, &black, &black, 0, 0);
            XFreePixmap(tb_dpy, pm);
        } else cache[k] = XCreateFontCursor(tb_dpy, shape[k]);
    }
    XDefineCursor(tb_dpy, tb_xw, cache[k]);
    XFlush(tb_dpy);
}
TB_API void tb_gfx_events(void) {
    tb_hdr_present();
    tb_shot_before();
    if (tb_gpu_on) tb_gpu_flush(1);
    else XPutImage(tb_dpy, tb_xw, tb_xgc, tb_ximg, 0, 0, 0, 0, tb_gw, tb_gh);
    tb_shot_after();
    int was = tb_wcur;
    while (XPending(tb_dpy)) {
        XEvent e; XNextEvent(tb_dpy, &e);
        if (tb_wn > 1) { int w = tb_wfind((uintptr_t)e.xany.window); if (w >= 0) tb_wswitch(w); }   // событие другого окна
        if (e.type == SelectionRequest) tb_x_clip_answer(&e.xselectionrequest);
        else if (e.type == FocusOut) memset(tb_keys, 0, sizeof tb_keys);
        else if (e.type == ClientMessage && (Atom)e.xclient.data.l[0] == tb_wm_del) tb_gclosed = 1;
        else if (e.type == KeyPress || e.type == KeyRelease) {
            int k = tb_x_key(XLookupKeysym(&e.xkey, 0));
            if (k) { tb_keys[k] = e.type == KeyPress; if (tb_keys[k]) tb_ktap[k] = 1; }
            if (e.type == KeyPress) {
                char buf[16]; KeySym ks = 0;
                XLookupString(&e.xkey, buf, sizeof buf, &ks, 0);
                if (!(e.xkey.state & ControlMask)) tb_type_cp(tb_x_uni(ks));
            }
        } else if (e.type == ButtonPress || e.type == ButtonRelease) {
            if (e.xbutton.button == 1) { tb_mdown = e.type == ButtonPress; if (tb_mdown) tb_mtap = 1; }
            if (e.xbutton.button == 8 || e.xbutton.button == 9) tb_side(e.xbutton.button - 8, e.type == ButtonPress);
            if (e.xbutton.button == 3) tb_side(2, e.type == ButtonPress);
            if (e.xbutton.button == 2) tb_side(3, e.type == ButtonPress);
            if (e.type == ButtonPress && e.xbutton.button == 4) tb_wheel_add(1);
            if (e.type == ButtonPress && e.xbutton.button == 5) tb_wheel_add(-1);
            tb_mx = e.xbutton.x; tb_my = e.xbutton.y;
        } else if (e.type == MotionNotify) tb_mouse_at(e.xmotion.x, e.xmotion.y);
        else if (e.type == UnmapNotify) tb_hidden = 1;
        else if (e.type == MapNotify) tb_hidden = 0;
        else if (e.type == ConfigureNotify && (e.xconfigure.width != tb_gw || e.xconfigure.height != tb_gh)) {
            tb_new_w = e.xconfigure.width; tb_new_h = e.xconfigure.height;
        }
    }
    if (tb_wcur != was) tb_wswitch(was);
    if (tb_mlock && tb_mwarp) { XWarpPointer(tb_dpy, None, tb_xw, 0, 0, 0, 0, tb_gw / 2, tb_gh / 2); tb_mwarp = 0; }
    XFlush(tb_dpy);
}
#endif
// TB_GPU_CHECK: проба смешивания. Видеокарты считают смешивание по-своему (AMD на Mac — с малой
// точностью, ошибка зависит и от цвета буквы, и от фона), поэтому проба берёт все сочетания:
// цвет c, фон d, прозрачность a — 256 × 256 × 256 точек, кадр за кадром, и процессор дальше
// смешивает по этой таблице (tb_blend_lut[c][d][a]). Делается один раз, когда есть и окно, и шрифт.
// После пробы кадр видеокарты снова становится таким же, как у процессора (копия tb_px)
TB_API void tb_gpu_blend_probe(void) {
    if (!tb_gpu_on || !tb_gpu_check || tb_blend_cal || !tb_px || !tb_nfonts) return;
    uint8_t *lut = malloc((size_t)1 << 24);
    if (!lut) return;
    size_t n = (size_t)tb_gw * tb_gh, p0 = tb_imgpx_n, need = p0 + 3 * n;
    int n0 = tb_nimg;
    uint32_t *all = need <= 0xFFFFFFFFu ? realloc(tb_imgpx, need * 4) : 0;
    tb_image *list = realloc(tb_imgs, (size_t)(n0 + 3) * sizeof(tb_image));
    if (all) tb_imgpx = all;
    if (list) tb_imgs = list;
    if (!all || !list) { free(lut); return; }
    for (int k = 0; k < 3; k++) { tb_imgs[n0 + k].w = tb_gw; tb_imgs[n0 + k].h = tb_gh; tb_imgs[n0 + k].off = (uint32_t)(p0 + k * n); }
    tb_nimg = n0 + 3; tb_imgpx_n = need;
    uint32_t *keep = tb_imgpx + p0 + 2 * n;   // кадр процессора: вернуть его видеокарте после пробы
    for (size_t q = 0; q < n; q++) keep[q] = 0xFF000000u | tb_px[q];
    tb_gpu_probing = 1;
    int ok = 1;
    for (size_t from = 0; from < ((size_t)1 << 24) && ok; from += n) {
        uint32_t *bg = tb_imgpx + p0, *fg = bg + n;
        for (size_t q = 0; q < n; q++) {
            size_t i = (from + q) & 0xFFFFFF;
            uint32_t c = (uint32_t)(i >> 16), d = (uint32_t)(i >> 8) & 255, a = (uint32_t)i & 255;
            bg[q] = 0xFF000000u | d * 0x010101u;
            fg[q] = (a << 24) | c * 0x010101u;
        }
        tb_img_dirty = 1;
        tb_gpu_image(n0, 0, 0);
        tb_gpu_image_a(n0 + 1, 0, 0);
        tb_gpu_flush(1);
        if (!tb_gpu_back) { ok = 0; break; }
        for (size_t q = 0; q < n && from + q < ((size_t)1 << 24); q++) lut[from + q] = (uint8_t)(tb_gpu_back[q] & 255);
    }
    tb_gpu_image(n0 + 2, 0, 0);
    tb_gpu_flush(1);
    tb_gpu_probing = 0;
    tb_nimg = n0; tb_imgpx_n = p0; tb_img_dirty = 1;
    if (!ok) { free(lut); return; }
    tb_blend_lut = lut;
    tb_blend_cal = 1;
    const char *e = getenv("TB_GPU_INFO");
    if (e && e[0] == '1') {
        long long diff = 0;
        for (size_t i = 0; i < ((size_t)1 << 24); i++) {
            uint32_t c = (uint32_t)(i >> 16), d = (uint32_t)(i >> 8) & 255, a = (uint32_t)i & 255;
            uint32_t w = a == 0 ? d : (c * a + 127) / 255 + (d * (255 - a) + 127) / 255;
            diff += lut[i] != w;
        }
        fprintf(stderr, tb_tr("TB_GPU_CHECK: смешивание на этой видеокарте не как округление к ближайшему: %lld из %d\n"), diff, 1 << 24);
    }
}
// window_sharp(): окно в настоящих точках экрана (Retina, 150% и 200% на Windows). Размер в window_open
// остаётся в «обычных» точках, а кадр, window_w/h и мышь — в настоящих; window_scale() — во сколько раз
TB_API double tb_gfx_scale(void);   // своя у каждой системы
TB_API void tb_window_sharp(void) { if (!tb_px) tb_sharp = 1; }
TB_API double tb_window_scale(void) { return tb_sc; }
// ---- несколько окон (1.3): window_new, window_use, window_close, window_shown ----
// Главное окно (window_open) — номер 0. У каждого окна свои точки, размер, мышь, клавиши и глубина 3D.
// Текущее окно лежит в обычных переменных (tb_px, tb_gw, tb_keys ...), остальные ждут в tb_wins.
// Новые окна рисует процессор; видеокарта — у главного окна
typedef struct {
    int used;
    uint32_t *px; int gw, gh, gclosed, mx, my, mdown, mtap, wheel; double wheel_f;
    int mside[4], mside_tap[4], ntyped; char typed[512];
    unsigned char keys[256], ktap[256];
    int new_w, new_h, resizable, gpu_on, zclr, gzclr; uint32_t *zb; long long zb_n;
    TB_WPLAT
} tb_wslot;
static tb_wslot tb_wins[TB_WMAX];
#define TB_WFIELDS(X) X(px, tb_px) X(gw, tb_gw) X(gh, tb_gh) X(gclosed, tb_gclosed) X(mx, tb_mx) X(my, tb_my) \
    X(mdown, tb_mdown) X(mtap, tb_mtap) X(wheel, tb_wheel) X(wheel_f, tb_wheel_f) X(ntyped, tb_ntyped) \
    X(new_w, tb_new_w) X(new_h, tb_new_h) X(resizable, tb_resizable) X(gpu_on, tb_gpu_on) X(zclr, tb_zclr) \
    X(gzclr, tb_gzclr) X(zb, tb_zb) X(zb_n, tb_zb_n)
#define TB_WSAVE1(f, g) s->f = g;
#define TB_WLOAD1(f, g) g = s->f;
static void tb_wsave(tb_wslot *s) {
    TB_WFIELDS(TB_WSAVE1)
    memcpy(s->mside, tb_mside, sizeof s->mside); memcpy(s->mside_tap, tb_mside_tap, sizeof s->mside_tap);
    memcpy(s->typed, tb_typed, sizeof s->typed); memcpy(s->keys, tb_keys, sizeof s->keys); memcpy(s->ktap, tb_ktap, sizeof s->ktap);
    TB_WPLAT_SAVE(s)
}
static void tb_wload(tb_wslot *s) {
    TB_WFIELDS(TB_WLOAD1)
    memcpy(tb_mside, s->mside, sizeof s->mside); memcpy(tb_mside_tap, s->mside_tap, sizeof s->mside_tap);
    memcpy(tb_typed, s->typed, sizeof s->typed); memcpy(tb_keys, s->keys, sizeof s->keys); memcpy(tb_ktap, s->ktap, sizeof s->ktap);
    TB_WPLAT_LOAD(s)
}
TB_API int tb_wfind(uintptr_t h) {
    for (int i = 0; i < tb_wn; i++) if (tb_wins[i].used && tb_whand[i] == h && h) return i;
    return -1;
}
// сделать окно i текущим: 3D, которое ждало, дорисовывается в прежнее окно
TB_API void tb_wswitch(int i) {
    if (i == tb_wcur || i < 0 || i >= tb_wn || !tb_wins[i].used) return;
    TB_SCENE();
    tb_wsave(&tb_wins[tb_wcur]);
    tb_wload(&tb_wins[i]);
    tb_wcur = i;
}
TB_API void tb_wmark_closed(int i) {
    if (i == tb_wcur) tb_gclosed = 1;
    else if (i >= 0 && i < tb_wn) tb_wins[i].gclosed = 1;
}
TB_API int tb_gfx_open2(const char *title);
TB_API void tb_gfx_show(void);
TB_API void tb_gfx_close2(void);
TB_API void tb_gfx_poll(void);
TB_API long long tb_window_new(long long w, long long h, const char *title) {
    if (tb_wn == 0) { tb_err = "сначала открой главное окно: window_open"; return -1; }
    if (w < 1 || h < 1 || w > 8192 || h > 8192) { tb_err = "размер окна от 1 до 8192"; return -1; }
    int i = 1;
    while (i < tb_wn && tb_wins[i].used) i++;
    if (i >= TB_WMAX) { tb_err = "окон больше 16 не бывает"; return -1; }
    if (tb_sharp) {
        w = (long long)(w * tb_sc + 0.5); h = (long long)(h * tb_sc + 0.5);
        if (w > 8192) w = 8192;
        if (h > 8192) h = 8192;
    }
    int was = tb_wcur;
    TB_SCENE();
    tb_wsave(&tb_wins[was]);
    tb_wslot *s = &tb_wins[i];
    memset(s, 0, sizeof *s);
    s->gw = (int)w; s->gh = (int)h; s->zclr = s->gzclr = 1;
    s->px = calloc((size_t)w * h, 4);
    tb_wload(s);
    int ok = tb_px && tb_gfx_open2(title);
    if (ok) {
        s->used = 1;
        tb_whand[i] = tb_gfx_handle();
        if (i >= tb_wn) tb_wn = i + 1;
        tb_wsave(s);
    } else free(tb_px);
    tb_wload(&tb_wins[was]);
    if (!ok) { tb_err = "не могу открыть окно"; return -1; }
    return i;
}
TB_API void tb_window_use(long long n) {
    if (n < 0 || n >= tb_wn || !tb_wins[n].used) { fprintf(stderr, tb_tr("ошибка: window_use(%lld): нет такого окна\n"), n); exit(1); }
    tb_wswitch((int)n);
}
// закрыть окно: оно пропадает с экрана, window_shown() — false. window_close(0) — как закрыть главное окно
TB_API void tb_window_close(long long n) {
    if (n == 0) { tb_wmark_closed(0); return; }
    if (n < 0 || n >= tb_wn || !tb_wins[n].used) return;
    int was = tb_wcur == n ? 0 : tb_wcur;
    tb_wswitch((int)n);
    if (tb_px) {
        tb_gfx_close2();
        free(tb_px); free(tb_zb);
        tb_px = 0; tb_zb = 0; tb_zb_n = 0;
    }
    tb_whand[n] = 0;
    tb_wins[n].used = 0;
    tb_wload(&tb_wins[was]);
    tb_wcur = was;
}
TB_API int tb_window_shown(long long n) {
    if (n == tb_wcur) return tb_px && !tb_gclosed;
    return n >= 0 && n < tb_wn && tb_wins[n].used && tb_wins[n].px && !tb_wins[n].gclosed;
}
TB_API void tb_apply_resize(void);
// полный экран (true) и снова окно (false). Размер кадра меняется: смотри window_w(), window_h()
TB_API void tb_window_fullscreen(int on) {
    if (!tb_px) return;
    if (!tb_resizable) { tb_resizable = 1; tb_gfx_resizable(); }
    tb_gfx_fullscreen(on);
}
// захват мыши для игр от первого лица: курсора не видно, он не упирается в край, поворот — mouse_dx/mouse_dy
TB_API void tb_mouse_lock(int on) {
    if (!tb_px || (on != 0) == tb_mlock) return;
    tb_mlock = on != 0;
    tb_mdx = tb_mdy = 0;
    if (tb_mlock) { tb_mx = tb_gw / 2; tb_my = tb_gh / 2; }
    tb_gfx_lock(tb_mlock);
}
// на сколько точек сдвинули мышь с прошлого раза: вправо и вниз — плюс
TB_API double tb_mouse_dx(void) { double d = tb_mdx; tb_mdx = 0; return d; }
TB_API double tb_mouse_dy(void) { double d = tb_mdy; tb_mdy = 0; return d; }
// window_alive: кадры других окон — на экран; потом снова рисуем в главное окно
static void tb_windows_show(void) {
    tb_wswitch(0);
    for (int i = 1; i < tb_wn; i++) {
        if (!tb_wins[i].used || !tb_wins[i].px || tb_wins[i].gclosed) continue;
        tb_wswitch(i);
        tb_gfx_show();
    }
    tb_wswitch(0);
}
// после событий: закрытые пользователем окна убрать, у остальных — новый кадр и новый размер
static void tb_windows_after(void) {
    for (int i = 1; i < tb_wn; i++) {
        if (!tb_wins[i].used || !tb_wins[i].px) continue;
        tb_wswitch(i);
        if (tb_gclosed) {
            tb_gfx_close2();
            free(tb_px); free(tb_zb);
            tb_px = 0; tb_zb = 0; tb_zb_n = 0;
            tb_whand[i] = 0;
        } else {
            tb_gfx_poll();
            tb_zclr = 1;
            tb_apply_resize();
        }
    }
    tb_wswitch(0);
}
TB_API void tb_window_open(long long w, long long h, const char *title) {
    if (tb_px || tb_wn) { tb_err = "окно уже открыто"; return; }
    if (w < 1 || h < 1 || w > 8192 || h > 8192) { tb_err = "размер окна от 1 до 8192"; return; }
    if (tb_sharp) {
        tb_sc = tb_gfx_scale();
        if (tb_sc < 1) tb_sc = 1;
        if (tb_sc > 4) tb_sc = 4;
        w = (long long)(w * tb_sc + 0.5); h = (long long)(h * tb_sc + 0.5);
        if (w > 8192) w = 8192;
        if (h > 8192) h = 8192;
    }
    tb_gw = (int)w; tb_gh = (int)h;
    tb_px = calloc((size_t)tb_gw * tb_gh, 4);
    if (!tb_gfx_open(title)) { free(tb_px); tb_px = 0; tb_err = "не могу открыть окно: нет экрана"; return; }
    tb_wn = 1; tb_wcur = 0; tb_wins[0].used = 1; tb_whand[0] = tb_gfx_handle();
    if (tb_gpu_on && tb_gpu_check) { atexit(tb_gpu_report); tb_gpu_blend_probe(); }
    tb_last_frame = tb_time_ms();
}
// показать кадр, принять клавиши и мышь, держать 60 кадров в секунду; false — окно закрыли
// окно поменяло размер: новый кадр, старое остаётся в левом верхнем углу, новое место — чёрное
TB_API void tb_apply_resize(void) {
    if (!tb_new_w) return;
    int nw = tb_new_w > 8192 ? 8192 : tb_new_w, nh = tb_new_h > 8192 ? 8192 : tb_new_h, ow = tb_gw, oh = tb_gh;
    tb_new_w = tb_new_h = 0;
    if (nw < 1 || nh < 1 || (nw == ow && nh == oh)) return;
    uint32_t *np = calloc((size_t)nw * nh, 4);
    if (!np) return;
    for (int y = 0; y < oh && y < nh; y++) memcpy(np + (size_t)y * nw, tb_px + (size_t)y * ow, (size_t)(ow < nw ? ow : nw) * 4);
    free(tb_px);
    tb_px = np; tb_gw = nw; tb_gh = nh;
    tb_gfx_reimage();
    if (tb_gpu_on && !tb_gpu_resize(ow, oh)) fprintf(stderr, tb_tr("видеокарта: не получилось поменять размер кадра\n"));
}
TB_API long long tb_window_w(void) { if (tb_px && !tb_resizable) { tb_resizable = 1; tb_gfx_resizable(); } return tb_gw; }
TB_API long long tb_window_h(void) { if (tb_px && !tb_resizable) { tb_resizable = 1; tb_gfx_resizable(); } return tb_gh; }
// частота кадров: -1 — как у экрана (по умолчанию), 0 — сколько успеет, n — n кадров в секунду (set_fps)
TB_API double tb_frame_ms_v = 16.0;
TB_API long long tb_fps_want = -1, tb_fps_v = 0, tb_fps_n = 0, tb_fps_t0 = 0, tb_last_us = 0;
TB_API void tb_set_fps(long long n) {
    if (n < 0) n = -1;
    tb_fps_want = n;
    int nosync = n == 0 || getenv("TB_FPS_FREE") != 0;
    if (nosync != tb_gpu_nosync) { tb_gpu_nosync = nosync; if (tb_gpu_on) tb_gpu_vsync(); }
}
TB_API double tb_frame_ms(void) { return tb_frame_ms_v; }
TB_API long long tb_fps(void) { return tb_fps_v ? tb_fps_v : tb_frame_ms_v > 0 ? (long long)(1000 / tb_frame_ms_v) : 0; }
// показать кадр, принять клавиши и мышь, держать частоту кадров; false — окно закрыли
// TB_HUD=1: полоска замеров в углу окна — кадров в секунду, сколько мс кадр считала программа (процессор),
// сколько всего длился кадр, сколько сеток нарисовано. Ничего в программе менять не нужно
TB_API long long tb_hud_on = -1, tb_hud_work_us = 0, tb_hud_back_us = 0;
TB_API double tb_hud_work_avg = 0, tb_hud_frame_avg = 0;
TB_API long long tb_mdrawn;
TB_API void tb_draw_rect(long long x, long long y, long long w, long long h, long long c);
TB_API void tb_draw_text(long long x, long long y, const char *s, long long size, long long c);
static void tb_hud_draw(void) {
    TB_SCENE();   // сетки, которые ждали, — посчитать сейчас (их время и число тоже в замер)
    long long now = tb_time_us();
    if (tb_hud_back_us) {
        double w = (now - tb_hud_back_us) / 1000.0;
        tb_hud_work_avg = tb_hud_work_avg ? tb_hud_work_avg * 0.9 + w * 0.1 : w;
        tb_hud_frame_avg = tb_hud_frame_avg ? tb_hud_frame_avg * 0.9 + tb_frame_ms_v * 0.1 : tb_frame_ms_v;
    }
    char line[160];
    snprintf(line, sizeof line, "%lld fps  кадр %.1f мс  счёт %.1f мс  сеток %lld%s", tb_fps_v ? tb_fps_v : (long long)(1000 / (tb_frame_ms_v > 0 ? tb_frame_ms_v : 16)),
        tb_hud_frame_avg, tb_hud_work_avg, tb_mdrawn, tb_gpu_on ? "  GPU" : "  CPU");
    long long w = 0;
    for (const char *p = line; *p; p++) if ((*p & 0xC0) != 0x80) w++;
    // справа вверху, ниже первой строки программы (там обычно подсказка слева, справа пусто)
    long long x = tb_gw - (w * 8 + 12) - 4 > 0 ? tb_gw - (w * 8 + 12) - 4 : 0, y = 36;
    tb_draw_rect(x, y, w * 8 + 12, 20, 0x101418);
    tb_draw_text(x + 6, y + 6, line, 1, tb_hud_work_avg > 16 ? 0xFF6B6B : tb_hud_work_avg > 8 ? 0xF6C343 : 0x7CE0B0);
}
TB_API int tb_window_alive(void) {
    if (tb_wn > 1) tb_windows_show();
    if (!tb_px || tb_gclosed) return 0;
    if (tb_hud_on < 0) { const char *h = getenv("TB_HUD"); tb_hud_on = h && h[0] == '1'; }
    tb_clip_reset();   // обрезка живёт один кадр: забытый clip_end не обрежет следующий
    if (tb_hud_on) tb_hud_draw();
    TB_SCENE();        // сцена 3D, которая ждала (тени, прозрачные) — в этот кадр
    tb_gfx_events();   // здесь показывается прошлый кадр
    if (tb_wn > 1) tb_windows_after();
    tb_zclr = tb_gzclr = 1;   // новый кадр: глубина 3D начинается заново
    tb_apply_resize();
    // TB_FPS_FREE=1 — без ограничения (для замеров скорости), как set_fps(0)
    static int free_fps = -1;
    if (free_fps < 0) free_fps = getenv("TB_FPS_FREE") != 0;
    long long now = tb_time_us(), period = 0;
    if (!tb_last_us) tb_last_us = now;
    if (free_fps || tb_fps_want == 0) period = 0;
    else if (tb_fps_want > 0) period = 1000000 / tb_fps_want;
    // как у экрана: видеокарта сама ждёт обновления экрана (60 Гц — 60 кадров, 120 Гц — 120);
    // кадр пришёл быстрее 4 мс — экран частоту не держит, держим сами 60 кадров в секунду
    else if (!tb_gpu_on || now - tb_last_us < 4000) period = 16667;
    // окно свёрнуто (и частоту не задали своим set_fps) — 10 кадров в секунду: игра идёт, сеть отвечает, а
    // процессор и видеокарта не греются зря
    if (tb_hidden && !free_fps && tb_fps_want < 0) period = 100000;
    if (period && now - tb_last_us < period) { usleep((useconds_t)(period - (now - tb_last_us))); now = tb_time_us(); }
    tb_frame_ms_v = (now - tb_last_us) / 1000.0;
    tb_last_us = now;
    if (!tb_fps_t0) tb_fps_t0 = now;
    tb_fps_n++;
    if (now - tb_fps_t0 >= 1000000) { tb_fps_v = tb_fps_n * 1000000 / (now - tb_fps_t0); tb_fps_n = 0; tb_fps_t0 = now; }
    tb_last_frame = now / 1000;
    tb_hud_back_us = tb_time_us();
    return !tb_gclosed;
}
TB_INL void tb_put_a(long long i, long long j, uint32_t c, uint32_t a);
TB_INL void tb_put(long long x, long long y, long long c) {
    if (tb_kr) { if (tb_px) tb_put_a(x, y, (uint32_t)c, 255); return; }   // скруглённая обрезка: углы — с покрытием
    if (tb_px && x >= TB_KX0 && y >= TB_KY0 && x < TB_KX1 && y < TB_KY1) tb_px[y * tb_gw + x] = (uint32_t)c;
}
// на видеокарте фигуры записываются (tb_gpu_*), на процессоре — рисуются сразу в tb_px.
// TB_GPU_CHECK=1: и то и другое, кадры сверяются
#define TB_CPU_DRAW (!tb_gpu_on || tb_gpu_check)
TB_API long long tb_mdrawn = 0, tb_mdrawn_last = 0;   // сколько draw_mesh дошло до рисования (не отсечено) в кадре
// TAA (сглаживание по кадрам): каждый кадр 3D сдвинут на долю точки — центр экрана + (tb_jx, tb_jy) / 256;
// в конце кадра tb_taa (шейдер экрана из прелюдии) смешивает кадр с прошлыми. Сдвиги — решётка Фибоначчи 34 × 21
TB_API int tb_jx = 0, tb_jy = 0;
TB_API void tb_clear_window(long long c) {
    TB_SCENE();
    tb_mdrawn_last = tb_mdrawn; tb_mdrawn = 0;
    if (!tb_px) return;
    tb_clip_reset();   // весь кадр заново: обрезки нет
    if (tb_gpu_on) { tb_gin = 0; memcpy(tb_kstart, tb_krec, sizeof tb_kstart); tb_gpu_rect(0, 0, tb_gw, tb_gh, c & 0xFFFFFF); }   // всё прежнее закрашено
    if (TB_CPU_DRAW) for (long long i = 0; i < (long long)tb_gw * tb_gh; i++) tb_px[i] = (uint32_t)c;
}
TB_API void tb_draw_pixel(long long x, long long y, long long c) {
    TB_SCENE();
    if (!tb_px) return;
    if (tb_gpu_on) tb_gpu_rect(x, y, 1, 1, c & 0xFFFFFF);
    if (TB_CPU_DRAW) tb_put(x, y, c);
}
// полупрозрачный цвет (rgba): в старшем байте — прозрачность 1..255 (0 — непрозрачный, как у rgb).
// Смешивание как у видеокарты: округл(цвет * a / 255) + округл(фон * (255 - a) / 255), a = 255 − прозрачность;
// в TB_GPU_CHECK — по таблице пробы (tb_blend_lut), тогда кадры совпадают точка в точку
TB_INL uint32_t tb_mix_a(uint32_t d, uint32_t c, uint32_t a) {
    if (a >= 255) return c & 0xFFFFFF;
    if (a == 0) return d & 0xFFFFFF;
    uint32_t r = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        uint32_t sc = (c >> sh) & 255, dc = (d >> sh) & 255;
        uint32_t q = tb_blend_cal ? tb_blend_lut[(sc << 16) | (dc << 8) | a] : (sc * a + 127) / 255 + (dc * (255 - a) + 127) / 255;
        r |= (q > 255 ? 255 : q) << sh;
    }
    return r;
}
TB_INL uint32_t tb_mix(uint32_t d, uint32_t c) {
    return tb_mix_a(d, c, 255 - ((c >> 24) & 255));
}
TB_API void tb_cpu_rect(long long x, long long y, long long w, long long h, long long c) {
    long long x0 = x < TB_KX0 ? TB_KX0 : x, y0 = y < TB_KY0 ? TB_KY0 : y, x1 = x + w > TB_KX1 ? TB_KX1 : x + w, y1 = y + h > TB_KY1 ? TB_KY1 : y + h;
    if (tb_kr) {   // скруглённая обрезка: по точке, углы — с покрытием
        uint32_t a = 255 - (((uint32_t)c >> 24) & 255);
        for (long long j = y0; j < y1; j++) for (long long i = x0; i < x1; i++) tb_put_a(i, j, (uint32_t)c, a);
        return;
    }
    if ((c >> 24) & 255) {
        for (long long j = y0; j < y1; j++) for (long long i = x0; i < x1; i++) tb_px[j * tb_gw + i] = tb_mix(tb_px[j * tb_gw + i], (uint32_t)c);
        return;
    }
    for (long long j = y0; j < y1; j++) for (long long i = x0; i < x1; i++) tb_px[j * tb_gw + i] = (uint32_t)c;
}
TB_API void tb_draw_rect(long long x, long long y, long long w, long long h, long long c) {
    TB_SCENE();
    if (!tb_px) return;
    if (tb_gpu_on) tb_gpu_rect(x, y, w, h, c);
    if (TB_CPU_DRAW) tb_cpu_rect(x, y, w, h, c);
}
// точка (i, j) с прозрачностью a (0..255) цвета c
TB_INL uint32_t tb_round_cov(uint32_t q, long long r);
// покрытие скруглённой обрезки в точке (i, j): 255 — вне углов, в углу — как у сглаженного угла draw_round (tb.frag kcov)
TB_INL uint32_t tb_kcov(long long i, long long j) {
    long long r = tb_kr, ox, oy;
    if (!r) return 255;
    if (i < tb_krx0 + r) ox = tb_krx0 + r; else if (i >= tb_krx1 - r) ox = tb_krx1 - r; else return 255;
    if (j < tb_kry0 + r) oy = tb_kry0 + r; else if (j >= tb_kry1 - r) oy = tb_kry1 - r; else return 255;
    long long dx = 2 * (i - ox) + 1, dy = 2 * (j - oy) + 1;
    return tb_round_cov((uint32_t)(dx * dx + dy * dy), r);
}
TB_INL void tb_put_a(long long i, long long j, uint32_t c, uint32_t a) {
    if (i < TB_KX0 || j < TB_KY0 || i >= TB_KX1 || j >= TB_KY1 || a == 0) return;
    if (tb_kr) { a = (a * tb_kcov(i, j) + 127) / 255; if (a == 0) return; }
    uint32_t *p = &tb_px[j * tb_gw + i];
    *p = tb_mix_a(*p, c, a);
}
// целый корень floor(sqrt(n)) — одинаково на процессоре и в шейдере
TB_INL uint32_t tb_isqrt(uint32_t n) {
    uint32_t s = (uint32_t)sqrt((double)n);
    while (s * s > n) s--;
    while ((s + 1) * (s + 1) <= n) s++;
    return s;
}
// сглаженный угол: q = (2·dx)² + (2·dy)² от центра угла до середины точки, радиус r ≤ 255.
// Покрытие 0..255 = (r + 0.5 − расстояние), целыми числами (так же считает шейдер)
TB_INL uint32_t tb_round_cov(uint32_t q, long long r) {
    long long lo = 2 * r - 1, hi = 2 * r + 1;
    if (lo >= 0 && q <= (uint32_t)(lo * lo)) return 255;
    if (q >= (uint32_t)(hi * hi)) return 0;
    long long v = (2 * r + 1) * 64 - (long long)tb_isqrt(q * 4096u);   // 128 · (r + 0.5 − расстояние)
    if (v < 0) v = 0;
    v = (v * 255 + 64) / 128;
    return v > 255 ? 255 : (uint32_t)v;
}
// тень: внутри радиуса r — вся (ca), дальше к r + size сходит на нет по квадрату; r + size ≤ 255
TB_INL uint32_t tb_shadow_a(uint32_t q, long long r, long long size, uint32_t ca) {
    if (q <= (uint32_t)(4 * r * r)) return ca;
    if (q >= (uint32_t)(4 * (r + size) * (r + size))) return 0;
    long long g = ((r + size) * 128 - (long long)tb_isqrt(q * 4096u)) >> 3;   // осталось до края, в 1/16 точки
    uint32_t S = (uint32_t)(size * 16);
    if (g < 0) g = 0;
    if (g > (long long)S) g = S;
    return (ca * (uint32_t)g * (uint32_t)g + S * S / 2) / (S * S);
}
// угол-квадрат x0..x1, y0..y1 с центром (ox, oy): сглаженный (shadow = 0) или угол тени
TB_API void tb_soft_corner(long long x0, long long y0, long long x1, long long y1, long long ox, long long oy, long long r, long long size, long long c, int shadow) {
    if (x0 >= x1 || y0 >= y1) return;
    if (tb_gpu_on) tb_gpu_soft(x0, y0, x1, y1, ox, oy, c, shadow ? (1u << 28) | ((uint32_t)size << 11) | (uint32_t)r : (1u << 29) | (uint32_t)r);
    if (!TB_CPU_DRAW) return;
    uint32_t ca = 255 - (((uint32_t)c >> 24) & 255);
    long long ja = y0 < TB_KY0 ? TB_KY0 : y0, jb = y1 > TB_KY1 ? TB_KY1 : y1, ia = x0 < TB_KX0 ? TB_KX0 : x0, ib = x1 > TB_KX1 ? TB_KX1 : x1;
    for (long long j = ja; j < jb; j++) for (long long i = ia; i < ib; i++) {
        long long dx = 2 * (i - ox) + 1, dy = 2 * (j - oy) + 1;
        uint32_t q = (uint32_t)(dx * dx + dy * dy), a;
        if (shadow) a = tb_shadow_a(q, r, size, ca);
        else a = (tb_round_cov(q, r) * ca + 127) / 255;
        tb_put_a(i, j, (uint32_t)c, a);
    }
}
// draw_shadow(x, y, w, h, r, size, c): мягкая тень скруглённого прямоугольника — внутри цвет c,
// снаружи к size точкам сходит на нет. Точки делятся на куски без наложений: середина — сплошняком,
// полосы вдоль сторон — по строке/столбцу одной прозрачности, углы — по кругу (tb_soft_corner).
// Всё целыми числами, поэтому видеокарта рисует то же самое точка в точку
TB_API void tb_draw_shadow(long long x, long long y, long long w, long long h, long long r, long long size, long long c) {
    TB_SCENE();
    if (!tb_px || w <= 0 || h <= 0 || size <= 0) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r < 0) r = 0;
    if (r > 127) r = 127;
    if (size > 255 - r) size = 255 - r;
    uint32_t ca = 255 - (((uint32_t)c >> 24) & 255), rgb = (uint32_t)c & 0xFFFFFF;
    // середина
    tb_draw_rect(x, y + r, w, h - 2 * r, c);
    tb_draw_rect(x + r, y, w - 2 * r, r, c);
    tb_draw_rect(x + r, y + h - r, w - 2 * r, r, c);
    // полосы вдоль сторон: k-я строка/столбец от края
    for (long long k = 0; k < size; k++) {
        uint32_t q = (uint32_t)((2 * k + 1) * (2 * k + 1)), a = tb_shadow_a(q, 0, size, ca);
        if (a == 0) continue;
        long long cc = (long long)(((255 - a) << 24) | rgb);
        tb_draw_rect(x + r, y - 1 - k, w - 2 * r, 1, cc);
        tb_draw_rect(x + r, y + h + k, w - 2 * r, 1, cc);
        tb_draw_rect(x - 1 - k, y + r, 1, h - 2 * r, cc);
        tb_draw_rect(x + w + k, y + r, 1, h - 2 * r, cc);
    }
    // углы
    tb_soft_corner(x - size, y - size, x + r, y + r, x + r, y + r, r, size, c, 1);
    tb_soft_corner(x + w - r, y - size, x + w + size, y + r, x + w - r, y + r, r, size, c, 1);
    tb_soft_corner(x - size, y + h - r, x + r, y + h + size, x + r, y + h - r, r, size, c, 1);
    tb_soft_corner(x + w - r, y + h - r, x + w + size, y + h + size, x + w - r, y + h - r, r, size, c, 1);
}
// скругление углов: "" или "all" — все; иначе слова top bottom left right tl tr bl br через пробел
TB_API int tb_corners(const char *s) {
    if (!s || !*s) return 15;
    int m = 0;
    const char *w[] = { "all", "top", "bottom", "left", "right", "tl", "tr", "bl", "br" };
    const int v[] = { 15, 3, 12, 5, 10, 1, 2, 4, 8 };
    while (*s) {
        while (*s == ' ' || *s == ',') s++;
        const char *e = s;
        while (*e && *e != ' ' && *e != ',') e++;
        for (int i = 0; i < 9; i++)
            if ((size_t)(e - s) == strlen(w[i]) && strncmp(s, w[i], (size_t)(e - s)) == 0) m |= v[i];
        s = e;
    }
    return m;
}
// прямоугольник со скруглёнными углами, края сглажены; цвет может быть полупрозрачным (rgba).
// Куски без наложений: середина и боковые полосы — прямоугольники, углы — сглаженные квадраты r×r
// (tb_soft_corner): процессор и видеокарта считают покрытие одной целой формулой
TB_API void tb_draw_round(long long x, long long y, long long w, long long h, long long r, const char *corners, long long c) {
    TB_SCENE();
    if (!tb_px || w <= 0 || h <= 0) return;
    int m = tb_corners(corners);
    if (r < 0) r = 0;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r > 255) r = 255;
    if (r == 0) { tb_draw_rect(x, y, w, h, c); return; }
    tb_draw_rect(x + r, y, w - 2 * r, h, c);
    tb_draw_rect(x, y + r, r, h - 2 * r, c);
    tb_draw_rect(x + w - r, y + r, r, h - 2 * r, c);
    long long cx[4] = { x, x + w - r, x, x + w - r }, cy[4] = { y, y, y + h - r, y + h - r };
    long long ox[4] = { x + r, x + w - r, x + r, x + w - r }, oy[4] = { y + r, y + r, y + h - r, y + h - r };
    for (int k = 0; k < 4; k++) {
        if (m & (1 << k)) tb_soft_corner(cx[k], cy[k], cx[k] + r, cy[k] + r, ox[k], oy[k], r, 0, c, 0);
        else tb_draw_rect(cx[k], cy[k], r, r, c);
    }
}
// размыть то, что уже нарисовано в прямоугольнике (матовое стекло, мягкий фон): три прохода «ящиком»
// размытие одного ряда (n точек с шагом step в буфере b) скользящей суммой окна 2r+1; tmp — n точек
TB_INL void tb_blur_run(uint32_t *b, long long n, long long step, long long r, uint32_t *tmp) {
    for (long long k = 0; k < n; k++) tmp[k] = b[k * step];
    long long win = 2 * r + 1, sr = 0, sg = 0, sb = 0;
    uint64_t mul = (uint64_t)(((1u << 24) + win / 2) / win);   // деление — умножением (оно в десятки раз быстрее)
    for (long long k = -r; k <= r; k++) {
        uint32_t v = tmp[k < 0 ? 0 : k >= n ? n - 1 : k];
        sr += (v >> 16) & 255; sg += (v >> 8) & 255; sb += v & 255;
    }
    for (long long k = 0; k < n; k++) {
        uint64_t vr = ((uint64_t)sr * mul + (1u << 23)) >> 24, vg = ((uint64_t)sg * mul + (1u << 23)) >> 24, vb = ((uint64_t)sb * mul + (1u << 23)) >> 24;
        b[k * step] = (uint32_t)((vr > 255 ? 255 : vr) << 16 | (vg > 255 ? 255 : vg) << 8 | (vb > 255 ? 255 : vb));
        uint32_t out = tmp[k - r < 0 ? 0 : k - r], in = tmp[k + r + 1 >= n ? n - 1 : k + r + 1];
        sr += (long long)((in >> 16) & 255) - ((out >> 16) & 255);
        sg += (long long)((in >> 8) & 255) - ((out >> 8) & 255);
        sb += (long long)(in & 255) - (out & 255);
    }
}
// матовое стекло: размытие прямоугольника кадра. Большое размытие (r >= 4) считается на картинке
// вдвое меньше (в 4 раза меньше точек), потом плавно растягивается обратно — на глаз то же самое.
TB_API void tb_blur_rect(long long x, long long y, long long w, long long h, long long r) {
    TB_SCENE();
    if (!tb_px || r <= 0) return;
    long long x0 = x < TB_KX0 ? TB_KX0 : x, y0 = y < TB_KY0 ? TB_KY0 : y, x1 = x + w > TB_KX1 ? TB_KX1 : x + w, y1 = y + h > TB_KY1 ? TB_KY1 : y + h;
    long long W = x1 - x0, H = y1 - y0;
    if (W <= 1 || H <= 1) return;
    int half = r >= 4 && W >= 8 && H >= 8;
    long long bw = half ? (W + 1) / 2 : W, bh = half ? (H + 1) / 2 : H, br = half ? r / 2 : r;
    uint32_t *b = malloc((size_t)(bw * bh + (bw > bh ? bw : bh)) * 4);
    if (!b) return;
    uint32_t *tmp = b + bw * bh;
    if (half)
        for (long long yy = 0; yy < bh; yy++)
            for (long long xx = 0; xx < bw; xx++) {
                long long sx = x0 + xx * 2, sy = y0 + yy * 2, sx2 = sx + 1 < x1 ? sx + 1 : sx, sy2 = sy + 1 < y1 ? sy + 1 : sy;
                uint32_t p = tb_px[sy * tb_gw + sx], q = tb_px[sy * tb_gw + sx2], u = tb_px[sy2 * tb_gw + sx], v = tb_px[sy2 * tb_gw + sx2];
                b[yy * bw + xx] = (((p >> 16 & 255) + (q >> 16 & 255) + (u >> 16 & 255) + (v >> 16 & 255) + 2) / 4) << 16
                    | (((p >> 8 & 255) + (q >> 8 & 255) + (u >> 8 & 255) + (v >> 8 & 255) + 2) / 4) << 8
                    | (((p & 255) + (q & 255) + (u & 255) + (v & 255) + 2) / 4);
            }
    else
        for (long long yy = 0; yy < bh; yy++) memcpy(b + yy * bw, tb_px + (y0 + yy) * tb_gw + x0, (size_t)bw * 4);
    for (int pass = 0; pass < 3; pass++) {
        for (long long yy = 0; yy < bh; yy++) tb_blur_run(b + yy * bw, bw, 1, br, tmp);
        for (long long xx = 0; xx < bw; xx++) tb_blur_run(b + xx, bh, bw, br, tmp);
    }
    if (half)
        // обратно: каждая точка — смесь четырёх соседних из маленькой картинки
        for (long long yy = 0; yy < H; yy++) {
            long long fy = yy * 128 - 64; if (fy < 0) fy = 0;
            long long iy = fy >> 8, ty = fy & 255, iy2 = iy + 1 < bh ? iy + 1 : iy;
            for (long long xx = 0; xx < W; xx++) {
                long long fx = xx * 128 - 64; if (fx < 0) fx = 0;
                long long ix = fx >> 8, tx = fx & 255, ix2 = ix + 1 < bw ? ix + 1 : ix;
                uint32_t p = b[iy * bw + ix], q = b[iy * bw + ix2], u = b[iy2 * bw + ix], v = b[iy2 * bw + ix2], o = 0;
                for (int sh = 0; sh <= 16; sh += 8) {
                    long long a = (p >> sh & 255) * (256 - tx) + (q >> sh & 255) * tx, c = (u >> sh & 255) * (256 - tx) + (v >> sh & 255) * tx;
                    o |= (uint32_t)(((a * (256 - ty) + c * ty + 32768) >> 16) & 255) << sh;
                }
                tb_px[(y0 + yy) * tb_gw + x0 + xx] = o;
            }
        }
    else
        for (long long yy = 0; yy < bh; yy++) memcpy(tb_px + (y0 + yy) * tb_gw + x0, b + yy * bw, (size_t)bw * 4);
    free(b);
}
TB_API void tb_draw_circle(long long cx, long long cy, long long r, long long c) {
    TB_SCENE();
    if (!tb_px) return;
    if (tb_gpu_on) tb_gpu_circle(cx, cy, r, c);
    if (TB_CPU_DRAW) {   // только строки и столбцы внутри окна: огромный круг не перебирает r*r точек
        long long ja = -r > TB_KY0 - cy ? -r : TB_KY0 - cy, jb = r < TB_KY1 - 1 - cy ? r : TB_KY1 - 1 - cy;
        long long ia = -r > TB_KX0 - cx ? -r : TB_KX0 - cx, ib = r < TB_KX1 - 1 - cx ? r : TB_KX1 - 1 - cx;
        for (long long j = ja; j <= jb; j++) for (long long i = ia; i <= ib; i++)
            if (i * i + j * j <= r * r + r) {
                if (tb_kr) tb_put_a(cx + i, cy + j, (uint32_t)c, 255 - (((uint32_t)c >> 24) & 255));
                else if ((c >> 24) & 255) { uint32_t *p = &tb_px[(cy + j) * tb_gw + cx + i]; *p = tb_mix(*p, (uint32_t)c); }
                else tb_put(cx + i, cy + j, c);
            }
    }
}
TB_API void tb_draw_line(long long x0, long long y0, long long x1, long long y1, long long c) {
    TB_SCENE();
    if (!tb_px) return;
    long long dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y0 - y1 : y1 - y0;
    long long sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy;
    int gpu = tb_gpu_on, cpu = TB_CPU_DRAW;
    while (1) {
        if (gpu) tb_gpu_rect(x0, y0, 1, 1, c & 0xFFFFFF);   // соседние точки склеятся в полоски
        if (cpu) tb_put(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        long long e2 = 2 * e;
        if (e2 >= dy) { e += dy; x0 += sx; }
        if (e2 <= dx) { e += dx; y0 += sy; }
    }
}
// Треугольник. Правило точек одно для процессора и видеокарты (кадры совпадают точка в точку):
// точка (x, y) берётся по своему центру (x + 0.5, y + 0.5); углы обходятся так, что площадь > 0;
// для каждой стороны a→b: e = (bx-ax)*(2y+1-2ay) - (by-ay)*(2x+1-2ax); точка внутри, если e > 0
// для всех трёх, а если e == 0 — только на сторонах с by > ay или (by == ay и bx < ax).
// Так у двух соседних треугольников общая сторона рисуется ровно один раз.
// Углы дальше ±8192 точек: треугольник сначала обрезается рамкой вокруг окна (tb_poly_draw) —
// тогда в шейдере (32-битные числа) ничего не переполняется.
// углы треугольников — в 1/16 точки (TB_SUB): край идёт между точками, как на видеокарте; центр точки x — 16x + 8
#define TB_SUB 16
TB_INL long long tb_tri_clamp(long long v) { return v < -8192 * TB_SUB ? -8192 * TB_SUB : v > 8192 * TB_SUB ? 8192 * TB_SUB : v; }
// t = x1 y1 x2 y2 x3 y3; 0 — рисовать нечего (площадь 0 или целиком вне окна)
TB_INL int tb_tri_prep(long long *t) {
    for (int i = 0; i < 6; i++) t[i] = tb_tri_clamp(t[i]);
    long long a2 = (t[2] - t[0]) * (t[5] - t[1]) - (t[3] - t[1]) * (t[4] - t[0]);
    if (a2 == 0) return 0;
    if (a2 < 0) { long long x = t[2], y = t[3]; t[2] = t[4]; t[3] = t[5]; t[4] = x; t[5] = y; }
    long long x0 = t[0], x1 = t[0], y0 = t[1], y1 = t[1];
    for (int i = 2; i < 6; i += 2) {
        if (t[i] < x0) x0 = t[i];
        if (t[i] > x1) x1 = t[i];
        if (t[i + 1] < y0) y0 = t[i + 1];
        if (t[i + 1] > y1) y1 = t[i + 1];
    }
    return !(x1 < 0 || y1 < 0 || x0 > (long long)tb_gw * TB_SUB || y0 > (long long)tb_gh * TB_SUB);
}
TB_INL int tb_tri_edge(long long ax, long long ay, long long bx, long long by, long long x, long long y) {
    long long ex = bx - ax, ey = by - ay, e = ex * (32 * y + 16 - 2 * ay) - ey * (32 * x + 16 - 2 * ax);
    return e > 0 || (e == 0 && (ey > 0 || (ey == 0 && ex < 0)));
}
// глубина точки (x, y) по плоскости треугольника — так же, как в шейдере: 32-битные числа
// без знака (переполнение по кругу), потом сдвиг; 0 — у самой камеры, 16777215 — далеко
TB_INL uint32_t tb_tri3_depth(const uint32_t *pl, long long x, long long y) {
    uint32_t k = pl[2] + pl[0] * (uint32_t)(2 * x + 1) + pl[1] * (uint32_t)(2 * y + 1);
    int32_t d = (int32_t)k >> 6;
    return d < 0 ? 0u : d > 16777215 ? 16777215u : (uint32_t)d;
}
// треугольник с углами в пределах ±8192 (t меняется: порядок углов); pl — плоскость глубины (3D) или 0
// gpu, cpu — где рисовать (сетку на видеокарте может считать сама видеокарта: тогда здесь только процессор)
// треугольник с картинкой: tb_tex_cur — его запись текстуры (иначе 0). Точка картинки для (x, y):
// W = (2^24 - глубина) >> 4 (это 1/z), u = (плоскость u·W) / W — с перспективой, как на видеокарте (tbt.frag)
TB_API const tb_gtex_t *tb_tex_cur = 0;
TB_INL long long tb_fdiv(long long a, long long b);
TB_INL int tb_tex_px(const tb_gtex_t *tx, uint32_t d, long long x, long long y, uint32_t *out) {
    long long W = (16777216 - (long long)d) >> 4;
    if (W < 1) W = 1;
    long long su = (tx->cu + tx->au * (2 * x + 1) + tx->bu * (2 * y + 1)) >> 6, sv = (tx->cv + tx->av * (2 * x + 1) + tx->bv * (2 * y + 1)) >> 6;
    long long u = tb_fdiv(tb_fdiv(su, W), 16), v = tb_fdiv(tb_fdiv(sv, W), 16);
    u -= tb_fdiv(u, tx->w) * (long long)tx->w;   // повтор картинки: 0…w-1
    v -= tb_fdiv(v, tx->h) * (long long)tx->h;
    *out = tb_imgpx[tx->off + (uint32_t)v * tx->w + (uint32_t)u];
    return (*out >> 24) >= 128;
}
// точка картинки × оттенок (свет): (т · о + 127) / 255 по каждому цвету
TB_INL uint32_t tb_tex_tint(uint32_t t, uint32_t c) {
    uint32_t r = (((t >> 16) & 255) * ((c >> 16) & 255) + 127) / 255, g = (((t >> 8) & 255) * ((c >> 8) & 255) + 127) / 255,
             b = ((t & 255) * (c & 255) + 127) / 255;
    return (c & 0xFF000000u) | (r << 16) | (g << 8) | b;
}
static void tb_tri_draw_x(long long *t, long long c, const uint32_t *pl, int gpu, int cpu) {
    if (!tb_tri_prep(t)) return;
    const tb_gtex_t *tx = pl ? tb_tex_cur : 0;
    long long xa = t[0], xb = t[0], ya = t[1], yb = t[1];
    for (int i = 2; i < 6; i += 2) {
        if (t[i] < xa) xa = t[i];
        if (t[i] > xb) xb = t[i];
        if (t[i + 1] < ya) ya = t[i + 1];
        if (t[i + 1] > yb) yb = t[i + 1];
    }
    xa >>= 4; xb >>= 4; ya >>= 4; yb >>= 4;   // из 1/16 — в точки
    // плоский треугольник (2D) слушает обрезку (clip): если он выходит за неё, видеокарте — полоски по строкам
    long long kx0 = pl ? 0 : TB_KX0, ky0 = pl ? 0 : TB_KY0, kx1 = pl ? tb_gw : TB_KX1, ky1 = pl ? tb_gh : TB_KY1;
    if (gpu) {
        if (tx) tb_gpu_tri3t(t, c, pl, tx);
        else if (pl) tb_gpu_tri3(t, c, pl);
        else if (xa >= kx0 && ya >= ky0 && xb < kx1 && yb < ky1) tb_gpu_triangle(t, c);
        else {
            long long ra = ya < ky0 ? ky0 : ya, rb = yb > ky1 - 1 ? ky1 - 1 : yb, ca = xa < kx0 ? kx0 : xa, cb2 = xb > kx1 - 1 ? kx1 - 1 : xb;
            for (long long y = ra; y <= rb; y++) {
                long long s0 = -1, s1 = -1;
                for (long long x = ca; x <= cb2; x++)
                    if (tb_tri_edge(t[0], t[1], t[2], t[3], x, y) && tb_tri_edge(t[2], t[3], t[4], t[5], x, y) &&
                        tb_tri_edge(t[4], t[5], t[0], t[1], x, y)) { if (s0 < 0) s0 = x; s1 = x; }
                    else if (s0 >= 0) break;   // треугольник выпуклый: в строке одна полоска
                if (s0 >= 0) tb_gpu_rect(s0, y, s1 - s0 + 1, 1, c & 0xFFFFFF);
            }
        }
    }
    if (cpu) {
        if (xa < kx0) xa = kx0;
        if (ya < ky0) ya = ky0;
        if (xb > kx1 - 1) xb = kx1 - 1;
        if (yb > ky1 - 1) yb = ky1 - 1;
        for (long long y = ya; y <= yb; y++)
            for (long long x = xa; x <= xb; x++)
                if (tb_tri_edge(t[0], t[1], t[2], t[3], x, y) && tb_tri_edge(t[2], t[3], t[4], t[5], x, y) &&
                    tb_tri_edge(t[4], t[5], t[0], t[1], x, y)) {
                    uint32_t col = (uint32_t)c;
                    if (pl) {   // 3D: точка видна, если ближе того, что уже нарисовано
                        uint32_t d = tb_tri3_depth(pl, x, y);
                        if (d >= tb_zb[y * tb_gw + x]) continue;
                        if (tx) {   // картинка: прозрачная точка (меньше 128) — дырка, глубину не пишет
                            uint32_t tp;
                            if (!tb_tex_px(tx, d, x, y, &tp)) continue;
                            col = tb_tex_tint(tp, col);
                        }
                        tb_zb[y * tb_gw + x] = d;
                    }
                    else if (tb_kr) { tb_put_a(x, y, col, 255); continue; }
                    tb_px[y * tb_gw + x] = col;
                }
    }
}
static void tb_tri_draw_i(long long *t, long long c, const uint32_t *pl) { tb_tri_draw_x(t, c, pl, tb_gpu_on, TB_CPU_DRAW); }
// многоугольник с углами-дробями (3D после проекции, огромные треугольники): обрезаем рамкой
// вокруг окна (±2048 точек, но не дальше ±8192), углы округляем, режем веером из первого угла.
// Общие углы округляются одинаково, поэтому соседние треугольники стыкуются без щелей
// округление до ближайшего целого (половина — вверх); быстрее llround, одно и то же везде
TB_INL long long tb_rnd(double x) {
    long long r = (long long)(x + 0.5);
    if ((double)r > x + 0.5) r--;
    return r;
}
static void tb_poly_draw(double *px, double *py, int n, long long c, const uint32_t *pl) {
    double gx0 = -2048, gy0 = -2048, gx1 = tb_gw + 2048.0, gy1 = tb_gh + 2048.0;
    if (gx1 > 8192) gx1 = 8192;
    if (gy1 > 8192) gy1 = 8192;
    double ax[16], ay[16], bx[16], by[16];
    for (int i = 0; i < n; i++) { ax[i] = px[i]; ay[i] = py[i]; }
    for (int side = 0; side < 4 && n > 0; side++) {   // Сазерленд — Ходжман: по одной стороне рамки
        int m = 0;
        for (int i = 0; i < n; i++) {
            int j = (i + 1) % n;
            double vi = side == 0 ? ax[i] - gx0 : side == 1 ? gx1 - ax[i] : side == 2 ? ay[i] - gy0 : gy1 - ay[i];
            double vj = side == 0 ? ax[j] - gx0 : side == 1 ? gx1 - ax[j] : side == 2 ? ay[j] - gy0 : gy1 - ay[j];
            if (vi >= 0) { bx[m] = ax[i]; by[m] = ay[i]; m++; }
            if ((vi >= 0) != (vj >= 0)) {
                double k = vi / (vi - vj);
                bx[m] = ax[i] + (ax[j] - ax[i]) * k; by[m] = ay[i] + (ay[j] - ay[i]) * k; m++;
            }
        }
        n = m;
        for (int i = 0; i < n; i++) { ax[i] = bx[i]; ay[i] = by[i]; }
    }
    if (n < 3) return;
    long long rx[16], ry[16];
    for (int i = 0; i < n; i++) { rx[i] = tb_rnd(ax[i] * TB_SUB); ry[i] = tb_rnd(ay[i] * TB_SUB); }
    for (int i = 1; i + 1 < n; i++) {
        long long t[6] = { rx[0], ry[0], rx[i], ry[i], rx[i + 1], ry[i + 1] };
        tb_tri_draw_i(t, c, pl);
    }
}
TB_API void tb_draw_triangle(long long x1, long long y1, long long x2, long long y2, long long x3, long long y3, long long c) {
    TB_SCENE();
    if (!tb_px) return;
    long long t[6] = { x1 * TB_SUB, y1 * TB_SUB, x2 * TB_SUB, y2 * TB_SUB, x3 * TB_SUB, y3 * TB_SUB };
    int big = 0;   // (не far/near: на Windows это пустые слова из windows.h)
    for (int i = 0; i < 6; i++) if (t[i] < -8192 * TB_SUB || t[i] > 8192 * TB_SUB) big = 1;
    if (!big) { tb_tri_draw_i(t, c, 0); return; }
    double px[3] = { (double)x1, (double)x2, (double)x3 }, py[3] = { (double)y1, (double)y2, (double)y3 };
    tb_poly_draw(px, py, 3, c, 0);
}
// картинка из load_image: левый верхний угол в (x, y); прозрачные точки (меньше 128) не рисуются
TB_API void tb_draw_image(long long id, long long x, long long y) {
    TB_SCENE();
    if (!tb_px || id < 0 || id >= tb_nimg) return;
    if (tb_gpu_on) tb_gpu_image(id, x, y);
    if (TB_CPU_DRAW) {
        tb_image *im = &tb_imgs[id];
        const uint32_t *src = tb_imgpx + im->off;
        long long ja = y < TB_KY0 ? TB_KY0 - y : 0, jb = y + im->h > TB_KY1 ? TB_KY1 - y : im->h;
        long long ia = x < TB_KX0 ? TB_KX0 - x : 0, ib = x + im->w > TB_KX1 ? TB_KX1 - x : im->w;
        for (long long j = ja; j < jb; j++) for (long long i = ia; i < ib; i++) {
            uint32_t v = src[j * im->w + i];
            if ((v >> 24) >= 128) { if (tb_kr) tb_put_a(x + i, y + j, v, 255); else tb_px[(y + j) * tb_gw + x + i] = v & 0xFFFFFF; }
        }
    }
}
// то же с настоящей прозрачностью: точка = округл(цвет * a / 255) + округл(фон * (255 - a) / 255).
// Две части округляются порознь: так получается одинаково на любой видеокарте (шейдер считает первую часть сам)
TB_API void tb_draw_image_a(long long id, long long x, long long y) {
    TB_SCENE();
    if (!tb_px || id < 0 || id >= tb_nimg) return;
    if (tb_gpu_on) tb_gpu_image_a(id, x, y);
    if (TB_CPU_DRAW) {
        tb_image *im = &tb_imgs[id];
        const uint32_t *src = tb_imgpx + im->off;
        long long ja = y < TB_KY0 ? TB_KY0 - y : 0, jb = y + im->h > TB_KY1 ? TB_KY1 - y : im->h;
        long long ia = x < TB_KX0 ? TB_KX0 - x : 0, ib = x + im->w > TB_KX1 ? TB_KX1 - x : im->w;
        for (long long j = ja; j < jb; j++) for (long long i = ia; i < ib; i++) {
            uint32_t v = src[j * im->w + i], a = v >> 24;
            if (a == 0) continue;
            if (tb_kr) { tb_put_a(x + i, y + j, v, a); continue; }
            uint32_t *d = &tb_px[(y + j) * tb_gw + x + i];
            if (a == 255) { *d = v & 0xFFFFFF; continue; }
            uint32_t o = *d, r = 0;
            for (int sh = 0; sh <= 16; sh += 8) {
                uint32_t sc = (v >> sh) & 255, dc = (o >> sh) & 255;
                uint32_t q = tb_blend_cal ? tb_blend_lut[(sc << 16) | (dc << 8) | a] : (sc * a + 127) / 255 + (dc * (255 - a) + 127) / 255;
                r |= (q > 255 ? 255 : q) << sh;
            }
            *d = r;
        }
    }
}
// текст: буква 8×16, size — во сколько раз крупнее
TB_API void tb_draw_text(long long x, long long y, const char *s, long long size, long long c) {
    TB_SCENE();
    if (!tb_px) return;
    if (size < 1) size = 1;
    const unsigned char *p = (const unsigned char *)s;
    long long cx = x;
    while (*p) {
        unsigned int u = *p++;
        if (u >= 0x80) {   // UTF-8: собрать букву из 2–4 байт
            int more = u >= 0xF0 ? 3 : u >= 0xE0 ? 2 : u >= 0xC0 ? 1 : 0;
            u &= 0x3F >> more;
            while (more-- > 0 && (*p & 0xC0) == 0x80) u = (u << 6) | (*p++ & 0x3F);
        }
        if (u == 0x2013 || u == 0x2014) u = '-';
        if (u == 0xD7) u = 'x';   // × как x (размер окна 640×400)
        if (u == 0xAB || u == 0xBB || u == 0x201C || u == 0x201D) u = '"';
        if (u == '\n') { cx = x; y += 16 * size; continue; }
        int g = -1;
        if (u >= 32 && u <= 126) g = (int)u - 32;
        else if (u >= 0x410 && u <= 0x44F) g = 95 + (int)(u - 0x410);
        else if (u == 0x401) g = 159;
        else if (u == 0x451) g = 160;
        if (g < 0) g = '?' - 32;
        if (tb_gpu_on && g != 0) tb_gpu_glyph(cx, y, g, size, c);   // 0 — пробел, рисовать нечего
        if (TB_CPU_DRAW)
            for (int row = 0; row < 16; row++) {
                unsigned char bits = tb_font[g][row];
                for (int col = 0; col < 8; col++)
                    if (bits & (0x80 >> col)) tb_cpu_rect(cx + col * size, y + row * size, size, size, c);
            }
        cx += 8 * size;
    }
}
// ---------- 3D: сетки и камера ----------
// Сетка — список треугольников в мире (x вправо, y вверх, z вперёд). draw_mesh поворачивает её
// вокруг вертикали, ставит в точку, смотрит камерой (угол обзора 60°), обрезает всё ближе 0.05
// и рисует. Ближнее закрывает дальнее: у каждой точки есть глубина (tb_zb на процессоре,
// буфер глубины на видеокарте). Углы, обрезка и плоскость глубины считаются на процессоре,
// а глубину каждой точки видеокарта и процессор считают одной и той же целой формулой:
// кадры совпадают точка в точку.
// сетка: свои углы без повторов (у куба 8, а не 36) и треугольники как три номера угла.
// Каждый угол поворачивается и проецируется один раз на draw_mesh, а не в каждом своём треугольнике
// vi — те же углы в целых (× 4096, по 4 числа: x, y, z, 0) для 3D на видеокарте; bb — коробка вокруг углов;
// big — есть угол дальше 262 144 от центра сетки (в целые не влезает: только старый путь);
// cull — какие грани не видны (0 — сетка не закрытая, считать все), cullok — cull уже посчитан;
// gv, gt — где углы и треугольники сетки в памяти видеокарты; gused — в какой пачке видеокарта её рисует
typedef struct { int parent, useq; double piv[3], rot[3], mv[3], q[4]; } tb_bone_t;   // кость: родитель, сустав, поворот (или кватернион q, useq), сдвиг
typedef struct { double *v; long long nv, capv; uint32_t *t, *c; long long n, cap; long long *hk; long long hcap;
    int32_t *vi; double bb[6]; int big, cull, cullok; long long gv, gt, gused;
    int32_t *nrm; long long nrmcap; int nrmok;   // нормаль каждого треугольника в сетке (× 2^14), для света
    double *uv; long long tex;   // картинка сетки (mesh_image, -1 — нет) и (u, v) трёх углов треугольника (NAN — без картинки)
    long long nch, *chr; double *chs, bs[4]; int chok;
    int smooth, alpha, cnok; double shine, glow; double *cn; long long cncap;   // плавный свет, прозрачность 0…255, блеск, свечение; нормали в углах
    tb_bone_t *bones; long long nb, capb; int16_t *sb; float *sw;
    int shp, shc, shok; float shv[16]; int shimg[4]; int noshadow; float *shvd; long long shvn, shvcap, shused; void *shvb;
    long long lod; double lodd, far, ub[4]; int hasub; } tb_mesh;   // lod — сетка вместо этой дальше lodd; far — дальше не рисовать; ub — свой шар (mesh_bounds)   // gpu func: шейдер точки и углов (-1 — обычный), настройки, углы для видеокарты     // кости и у каждого угла до 4 костей с весами   // куски: chr — (первый треугольник, сколько), chs и bs — шары (центр, радиус)
TB_API tb_mesh *tb_meshes = 0;
TB_API long long tb_nmesh = 0, tb_capmesh = 0;
TB_API double tb_cam[9] = { 0, 0, -5,  1, 0, 0,  0, 1, 0 };   // где камера, вправо, вверх
TB_API double tb_camf[3] = { 0, 0, 1 };                      // вперёд
TB_API long long *tb_mfree = 0, tb_nmfree = 0, tb_capmfree = 0;   // номера сеток после mesh_free: mesh_new берёт их снова
static void tb_mesh_reset(long long i) {
    memset(&tb_meshes[i], 0, sizeof(tb_mesh));
    tb_meshes[i].gused = -1;
    tb_meshes[i].tex = -1;
    tb_meshes[i].alpha = 255;
    tb_meshes[i].shp = tb_meshes[i].shc = -1;
    tb_meshes[i].shused = -1;
    tb_meshes[i].lod = -1;
}
TB_API long long tb_mesh_new(void) {
    if (tb_nmfree > 0) { long long i = tb_mfree[--tb_nmfree]; tb_mesh_reset(i); return i; }
    if (tb_nmesh == tb_capmesh) {
        tb_capmesh = tb_capmesh ? tb_capmesh * 2 : 16;
        tb_meshes = (tb_mesh *)realloc(tb_meshes, sizeof(tb_mesh) * tb_capmesh);
    }
    memset(&tb_meshes[tb_nmesh], 0, sizeof(tb_mesh));
    tb_meshes[tb_nmesh].gused = -1;
    tb_meshes[tb_nmesh].tex = -1;
    tb_meshes[tb_nmesh].alpha = 255;
    tb_meshes[tb_nmesh].shp = tb_meshes[tb_nmesh].shc = -1;
    tb_meshes[tb_nmesh].shused = -1;
    tb_meshes[tb_nmesh].lod = -1;
    return tb_nmesh++;
}
TB_INL uint64_t tb_vhash(const double *p) {
    uint64_t h = 1469598103934665603ULL, w[3];
    memcpy(w, p, 24);
    for (int i = 0; i < 3; i++) { h ^= w[i]; h *= 1099511628211ULL; h ^= h >> 29; }
    return h;
}
// номер угла (x, y, z) в сетке: такой же уже есть — тот же номер (таблица с открытой адресацией)
static uint32_t tb_mesh_vertex(tb_mesh *m, double x, double y, double z) {
    double p[3] = { x + 0.0, y + 0.0, z + 0.0 };   // + 0.0: -0 и 0 — один угол
    if (m->nv * 2 >= m->hcap) {
        long long nc = m->hcap ? m->hcap * 2 : 64;
        long long *nk = (long long *)malloc(sizeof(long long) * nc);
        for (long long i = 0; i < nc; i++) nk[i] = -1;
        for (long long v = 0; v < m->nv; v++) {
            uint64_t h = tb_vhash(m->v + 3 * v) & (uint64_t)(nc - 1);
            while (nk[h] >= 0) h = (h + 1) & (uint64_t)(nc - 1);
            nk[h] = v;
        }
        free(m->hk); m->hk = nk; m->hcap = nc;
    }
    uint64_t h = tb_vhash(p) & (uint64_t)(m->hcap - 1);
    while (m->hk[h] >= 0) {
        if (memcmp(m->v + 3 * m->hk[h], p, 24) == 0) return (uint32_t)m->hk[h];
        h = (h + 1) & (uint64_t)(m->hcap - 1);
    }
    if (m->nv == m->capv) {
        m->capv = m->capv ? m->capv * 2 : 16;
        m->v = (double *)realloc(m->v, sizeof(double) * 3 * m->capv);
        m->vi = (int32_t *)realloc(m->vi, sizeof(int32_t) * 4 * m->capv);
        if (m->sb) {
            m->sb = (int16_t *)realloc(m->sb, sizeof(int16_t) * 4 * m->capv);
            m->sw = (float *)realloc(m->sw, sizeof(float) * 4 * m->capv);
        }
    }
    if (m->sb) for (int i = 0; i < 4; i++) { m->sb[4 * m->nv + i] = -1; m->sw[4 * m->nv + i] = 0; }
    memcpy(m->v + 3 * m->nv, p, 24);
    for (int i = 0; i < 3; i++) {
        if (m->nv == 0 || p[i] < m->bb[i]) m->bb[i] = p[i];
        if (m->nv == 0 || p[i] > m->bb[3 + i]) m->bb[3 + i] = p[i];
        if (!(fabs(p[i]) < 262144)) m->big = 1;   // и NaN тоже
        m->vi[4 * m->nv + i] = m->big ? 0 : (int32_t)tb_rnd(p[i] * 4096);
    }
    m->vi[4 * m->nv + 3] = 0;
    m->hk[h] = m->nv;
    return (uint32_t)m->nv++;
}
TB_API void tb_mesh_add(long long id, double x1, double y1, double z1, double x2, double y2, double z2,
                        double x3, double y3, double z3, long long c) {
    if (id < 0 || id >= tb_nmesh) return;
    TB_SCENE();
    tb_mesh *m = &tb_meshes[id];
    // видеокарта ещё не нарисовала эту сетку из текущей пачки: сначала отдать пачку (там старая сетка)
    if (tb_gpu_on && m->gused == tb_gbatch) tb_gpu_flush(0);
    if (m->shp < 0 && m->shc < 0) tb_mesh_gdirty = 1;   // со своим шейдером — общий буфер сеток не трогаем
    m->cullok = 0;
    m->chok = 0;
    m->nrmok = 0;
    m->cnok = 0;
    m->shok = 0;
    if (m->n == m->cap) {
        m->cap = m->cap ? m->cap * 2 : 16;
        m->t = (uint32_t *)realloc(m->t, sizeof(uint32_t) * 3 * m->cap);
        m->c = (uint32_t *)realloc(m->c, sizeof(uint32_t) * m->cap);
        if (m->uv) m->uv = (double *)realloc(m->uv, sizeof(double) * 6 * m->cap);
    }
    if (m->uv) m->uv[6 * m->n] = __builtin_nan("");
    uint32_t *t = m->t + 3 * m->n;
    t[0] = tb_mesh_vertex(m, x1, y1, z1);
    t[1] = tb_mesh_vertex(m, x2, y2, z2);
    t[2] = tb_mesh_vertex(m, x3, y3, z3);
    m->c[m->n++] = (uint32_t)c;
}
// треугольник с картинкой: углы и (u, v) каждого — доли картинки (0…1, дальше повторяется); цвет белый
TB_API void tb_mesh_add_uv(long long id, double x1, double y1, double z1, double u1, double v1, double x2, double y2, double z2,
                           double u2, double v2, double x3, double y3, double z3, double u3, double v3) {
    if (id < 0 || id >= tb_nmesh) return;
    tb_mesh *m = &tb_meshes[id];
    if (!m->uv) {
        m->uv = (double *)malloc(sizeof(double) * 6 * (size_t)(m->cap > m->n ? m->cap : m->n + 1));
        for (long long t = 0; t < m->n; t++) m->uv[6 * t] = __builtin_nan("");
    }
    tb_mesh_add(id, x1, y1, z1, x2, y2, z2, x3, y3, z3, 0xFFFFFF);
    double *q = m->uv + 6 * (m->n - 1);
    q[0] = u1; q[1] = v1; q[2] = u2; q[3] = v2; q[4] = u3; q[5] = v3;
}
// картинка для сетки: её треугольники из mesh_add_uv рисуются ею (остальные — своим цветом); -1 — без картинки
TB_API void tb_mesh_image(long long id, long long img) {
    if (id < 0 || id >= tb_nmesh) return;
    TB_SCENE();
    tb_mesh *m = &tb_meshes[id];
    if (tb_gpu_on && m->gused == tb_gbatch) tb_gpu_flush(0);
    m->tex = img >= 0 && img < tb_nimg ? img : -1;
}
TB_API void tb_camera(double x, double y, double z, double lx, double ly, double lz) {
    TB_SCENE();
    double f[3] = { lx - x, ly - y, lz - z }, l = sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (l < 1e-12) return;   // смотреть в себя нельзя: камера не меняется
    for (int i = 0; i < 3; i++) f[i] /= l;
    double up[3] = { 0, 1, 0 };
    if (fabs(f[1]) > 0.9999) { up[1] = 0; up[2] = 1; }   // смотрим прямо вверх или вниз
    double r[3] = { up[1] * f[2] - up[2] * f[1], up[2] * f[0] - up[0] * f[2], up[0] * f[1] - up[1] * f[0] };
    l = sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    for (int i = 0; i < 3; i++) r[i] /= l;
    double u[3] = { f[1] * r[2] - f[2] * r[1], f[2] * r[0] - f[0] * r[2], f[0] * r[1] - f[1] * r[0] };
    tb_cam[0] = x; tb_cam[1] = y; tb_cam[2] = z;
    for (int i = 0; i < 3; i++) { tb_cam[3 + i] = r[i]; tb_cam[6 + i] = u[i]; tb_camf[i] = f[i]; }
}
// ---- свет: одно солнце (направление к нему) и фон; яркость грани — от того, как она повёрнута к солнцу ----
// Всё в целых, одной формулой на процессоре и на видеокарте (tb3.vert, tb3.metal): кадры совпадают точка в точку
TB_API double tb_lt[3] = { 0, 1, 0 };
TB_API int tb_lamb = -1;   // фон × 256; -1 — света нет, цвета как есть
TB_API double tb_amb0;
TB_API void tb_light(double dx, double dy, double dz, double amb) {
    TB_SCENE();
    double l = sqrt(dx * dx + dy * dy + dz * dz);
    // light(0, 0, 0, ...) — выключить солнце; фон остаётся для ламп (point_light, spot_light)
    if (!(l > 1e-12)) { tb_lamb = -1; tb_amb0 = amb > 0 ? (amb < 1 ? amb : 1) : 0; return; }
    tb_lt[0] = dx / l; tb_lt[1] = dy / l; tb_lt[2] = dz / l;
    if (!(amb > 0)) amb = 0;
    if (amb > 1) amb = 1;
    tb_lamb = (int)tb_rnd(amb * 256);
}
// сила солнца 0…1 (sun_power): 1 — день, ~0.15 — луна, 0 — только фон. Направление теней не меняется
TB_API double tb_lpow = 1;
TB_API void tb_sun_power(double p) {
    TB_SCENE();
    if (!(p > 0)) p = 0;
    if (p > 1) p = 1;
    tb_lpow = p;
}
// нормали треугольников: (b - a) × (c - a), длина 2^14. У куба, где грани по кругу против часовой
// стрелки снаружи, нормаль смотрит наружу
static void tb_mesh_normals(tb_mesh *m) {
    if (m->nrmok) return;
    m->nrmok = 1;
    if (m->nrmcap < m->n) { m->nrmcap = m->cap; m->nrm = (int32_t *)realloc(m->nrm, sizeof(int32_t) * 3 * (size_t)m->nrmcap); }
    for (long long t = 0; t < m->n; t++) {
        const double *a = m->v + 3 * m->t[3 * t], *b = m->v + 3 * m->t[3 * t + 1], *c = m->v + 3 * m->t[3 * t + 2];
        double e1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
        double n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
        double l = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (int k = 0; k < 3; k++) m->nrm[3 * t + k] = l > 1e-300 ? (int32_t)tb_rnd(n[k] / l * 16384) : 0;
    }
}
// цвет грани под светом L (x, y, z, фон) — L уже в осях сетки; front — грань смотрит на нас
// (со спины свет считается от обратной стороны: у пола и листа обе стороны освещены честно)
TB_INL uint32_t tb_shade(uint32_t c, const int32_t *n, const int32_t *L, int front) {
    if (L[3] < 0) return c;
    int s = n[0] * L[0] + n[1] * L[1] + n[2] * L[2];
    if (!front) s = -s;
    if (s < 0) s = 0;
    int k = L[3] + (((256 - L[3]) * (s >> 14)) >> 14);
    uint32_t r = (((c >> 16) & 255) * (uint32_t)k + 128) >> 8, g = (((c >> 8) & 255) * (uint32_t)k + 128) >> 8, b = ((c & 255) * (uint32_t)k + 128) >> 8;
    return (c & 0xFF000000u) | (r << 16) | (g << 8) | b;
}
// плоскость глубины по трём точкам экрана (x, y, D); 0 — треугольник ребром к нам, рисовать нечего
TB_INL int tb_tri3_plane(const double *sx, const double *sy, const double *dd, uint32_t *pl) {
    double e1x = sx[1] - sx[0], e1y = sy[1] - sy[0], e2x = sx[2] - sx[0], e2y = sy[2] - sy[0];
    double area = e1x * e2y - e1y * e2x;
    if (fabs(area) < 0.5) return 0;   // смотрит на нас ребром: точек почти нет
    double ia = 1 / area;
    double ax = ((dd[1] - dd[0]) * e2y - (dd[2] - dd[0]) * e1y) * ia;
    double by = ((dd[2] - dd[0]) * e1x - (dd[1] - dd[0]) * e2x) * ia;
    if (ax > 1e9) ax = 1e9;
    if (ax < -1e9) ax = -1e9;
    if (by > 1e9) by = 1e9;
    if (by < -1e9) by = -1e9;
    double c0 = dd[0] - ax * sx[0] - by * sy[0];
    // в целые: точка берётся по центру (2x + 1) / 2, поэтому ax / 2; ещё × 64 для точности
    pl[0] = (uint32_t)tb_rnd(ax * 32); pl[1] = (uint32_t)tb_rnd(by * 32); pl[2] = (uint32_t)tb_rnd(c0 * 64);
    return 1;
}
// углы сетки после камеры: место перед камерой и на экране (округлённое), глубина D
typedef struct { double cx, cy, cz, sx, sy, dd; long long rx, ry; int front, near_ok; } tb_3v;
TB_API tb_3v *tb_3vs = 0;
TB_API long long tb_3vcap = 0;
// старый путь (дроби): сетка задевает камеру или край, где целые не годятся — обрезка у камеры и рамкой
TB_API long long *tb_3vst = 0, tb_3vgen = 0;   // какой угол уже посчитан в этом вызове
// ---- картинка на сетке: плоскости u·W и v·W по трём углам ----
// треугольник t сетки рисуется картинкой? (есть картинка, у треугольника есть (u, v), видеокарта умеет)
TB_INL int tb_tex_on(const tb_mesh *m, long long t) {
    return m->tex >= 0 && m->uv && !__builtin_isnan(m->uv[6 * t]) && (!tb_gpu_on || tb_gpu_tex);
}
// (u, v) угла в 1/16 точки картинки, не дальше ±2^19 (чтобы плоскости влезли в 64 бита)
TB_INL long long tb_tex_q(double u, int w) {
    double q = u * w * 16;
    if (!(q > -524288)) q = -524288;   // и NaN
    if (q > 524288) q = 524288;
    return tb_rnd(q);
}
// плоскость S по трём углам в целых: та же формула, что у плоскости глубины в tb_m3_tri
static void tb_tex_plane_i(const long long *a16, const long long *b16, const long long *c16, const long long *S, int64_t *o) {
    // углы приходят в 1/16 точки: для картинки хватает целых точек (числа не переполняются)
    long long A0[2] = { (a16[0] + 8) >> 4, (a16[1] + 8) >> 4 }, B0[2] = { (b16[0] + 8) >> 4, (b16[1] + 8) >> 4 }, C0[2] = { (c16[0] + 8) >> 4, (c16[1] + 8) >> 4 };
    const long long *a = A0, *b = B0, *c = C0;
    long long s0 = S[0], s1 = S[1], s2 = S[2];
    long long area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
    if (area < 0) { const long long *k = b; b = c; c = k; long long ks = s1; s1 = s2; s2 = ks; area = -area; }
    if (area == 0) { o[0] = o[1] = 0; o[2] = 64 * s0; return; }
    long long e1x = b[0] - a[0], e1y = b[1] - a[1], e2x = c[0] - a[0], e2y = c[1] - a[1], d1 = s1 - s0, d2 = s2 - s0;
    long long A = tb_fdiv(64 * (d1 * e2y - d2 * e1y) + area, 2 * area), B = tb_fdiv(64 * (d2 * e1x - d1 * e2x) + area, 2 * area);
    o[0] = A; o[1] = B; o[2] = 64 * s0 - 2 * A * a[0] - 2 * B * a[1];
}
// запись текстуры для углов (x, y, D) в целых и (u, v) углов треугольника t
static void tb_tex_rec_i(const tb_mesh *m, long long t, const long long *a, const long long *b, const long long *c, tb_gtex_t *tx) {
    const tb_image *im = &tb_imgs[m->tex];
    const double *q = m->uv + 6 * t;
    const long long *p[3] = { a, b, c };
    long long su[3], sv[3];
    for (int i = 0; i < 3; i++) {
        long long W = (16777216 - p[i][2]) >> 4;
        if (W < 1) W = 1;
        su[i] = tb_tex_q(q[2 * i], im->w) * W; sv[i] = tb_tex_q(q[2 * i + 1], im->h) * W;
    }
    int64_t pu[3], pv[3];
    tb_tex_plane_i(a, b, c, su, pu); tb_tex_plane_i(a, b, c, sv, pv);
    tx->au = pu[0]; tx->bu = pu[1]; tx->cu = pu[2]; tx->av = pv[0]; tx->bv = pv[1]; tx->cv = pv[2];
    tx->off = im->off; tx->w = (uint32_t)im->w; tx->h = (uint32_t)im->h; tx->pad = 0;
}
// то же в дробях (старый путь): углы (x, y, D) после проекции и (u, v) каждого угла
static void tb_tex_rec_d(const tb_mesh *m, int n, const double *sx, const double *sy, const double *dd, const double *uu, const double *vv, tb_gtex_t *tx) {
    const tb_image *im = &tb_imgs[m->tex];
    double su[3], sv[3];
    for (int i = 0; i < 3; i++) {
        double W = floor((16777216 - dd[i]) / 16);
        if (W < 1) W = 1;
        su[i] = (double)tb_tex_q(uu[i], im->w) * W; sv[i] = (double)tb_tex_q(vv[i], im->h) * W;
    }
    (void)n;
    double e1x = sx[1] - sx[0], e1y = sy[1] - sy[0], e2x = sx[2] - sx[0], e2y = sy[2] - sy[0], area = e1x * e2y - e1y * e2x;
    double *S[2] = { su, sv };
    int64_t o[6];
    for (int k = 0; k < 2; k++) {
        double ax = 0, by = 0;
        if (fabs(area) >= 1e-9) {
            ax = ((S[k][1] - S[k][0]) * e2y - (S[k][2] - S[k][0]) * e1y) / area;
            by = ((S[k][2] - S[k][0]) * e1x - (S[k][1] - S[k][0]) * e2x) / area;
        }
        if (ax > 1e15) ax = 1e15;
        if (ax < -1e15) ax = -1e15;
        if (by > 1e15) by = 1e15;
        if (by < -1e15) by = -1e15;
        double c0 = S[k][0] - ax * sx[0] - by * sy[0];
        o[3 * k] = tb_rnd(ax * 32); o[3 * k + 1] = tb_rnd(by * 32); o[3 * k + 2] = tb_rnd(c0 * 64);
    }
    tx->au = o[0]; tx->bu = o[1]; tx->cu = o[2]; tx->av = o[3]; tx->bv = o[4]; tx->cv = o[5];
    tx->off = im->off; tx->w = (uint32_t)im->w; tx->h = (uint32_t)im->h; tx->pad = 0;
}
// R — поворот сетки (3 × 3): угол p в мире = R p + (x, y, z)
static void tb_draw_mesh_d(tb_mesh *m, double x, double y, double z, double R[3][3], const int32_t *L, long long t0, long long t1) {
    if (m->nv > tb_3vcap) {
        tb_3vcap = m->nv * 2;
        tb_3vs = (tb_3v *)realloc(tb_3vs, sizeof(tb_3v) * tb_3vcap);
        tb_3vst = (long long *)realloc(tb_3vst, sizeof(long long) * tb_3vcap);
        memset(tb_3vst, 0, sizeof(long long) * tb_3vcap);
    }
    long long gen = ++tb_3vgen;
    double f = tb_gh / 2.0 / tan(30 * 3.14159265358979323846 / 180), zn = 205.0 / 4096, hw = tb_gw / 2.0 + tb_jx / 256.0, hh = tb_gh / 2.0 + tb_jy / 256.0;
    double gx0 = -2048, gy0 = -2048, gx1 = tb_gw + 2048.0, gy1 = tb_gh + 2048.0;   // та же рамка, что в tb_poly_draw
    if (gx1 > 8192) gx1 = 8192;
    if (gy1 > 8192) gy1 = 8192;
    // 1) каждый угол нужных треугольников (один раз): поворот, место в мире, взгляд камеры, экран
    for (long long t = t0; t < t1; t++) for (int i = 0; i < 3; i++) {
        long long k = m->t[3 * t + i];
        if (tb_3vst[k] == gen) continue;
        tb_3vst[k] = gen;
        const double *p = m->v + 3 * k;
        tb_3v *v = &tb_3vs[k];
        double wx = R[0][0] * p[0] + R[0][1] * p[1] + R[0][2] * p[2] + x - tb_cam[0];
        double wy = R[1][0] * p[0] + R[1][1] * p[1] + R[1][2] * p[2] + y - tb_cam[1];
        double wz = R[2][0] * p[0] + R[2][1] * p[1] + R[2][2] * p[2] + z - tb_cam[2];
        v->cx = wx * tb_cam[3] + wy * tb_cam[4] + wz * tb_cam[5];
        v->cy = wx * tb_cam[6] + wy * tb_cam[7] + wz * tb_cam[8];
        v->cz = wx * tb_camf[0] + wy * tb_camf[1] + wz * tb_camf[2];
        v->front = v->cz >= zn;
        v->near_ok = 0;
        if (v->front) {
            double iz = 1 / v->cz;
            v->sx = hw + f * v->cx * iz;
            v->sy = hh - f * v->cy * iz;
            v->dd = (1 - zn * iz) * 16777216.0;   // D = (1 - zn / z) * 2^24 — по экрану меняется ровно по плоскости
            v->near_ok = v->sx >= gx0 && v->sx <= gx1 && v->sy >= gy0 && v->sy <= gy1;
            if (v->near_ok) { v->rx = tb_rnd(v->sx * TB_SUB); v->ry = tb_rnd(v->sy * TB_SUB); }
        }
    }
    // 2) треугольники
    for (long long t = t0; t < t1; t++) {
        const uint32_t *ti = m->t + 3 * t;
        tb_3v *v0 = &tb_3vs[ti[0]], *v1 = &tb_3vs[ti[1]], *v2 = &tb_3vs[ti[2]];
        uint32_t pl[3];
        if (v0->front && v1->front && v2->front) {
            double sx[3] = { v0->sx, v1->sx, v2->sx }, sy[3] = { v0->sy, v1->sy, v2->sy }, dd[3] = { v0->dd, v1->dd, v2->dd };
            if (!tb_tri3_plane(sx, sy, dd, pl)) continue;
            uint32_t col = tb_shade(m->c[t], m->nrm + 3 * t, L, (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sy[1] - sy[0]) * (sx[2] - sx[0]) > 0);
            tb_gtex_t tx;
            if (tb_tex_on(m, t)) {
                const double *q = m->uv + 6 * t;
                double uu[3] = { q[0], q[2], q[4] }, vv[3] = { q[1], q[3], q[5] };
                tb_tex_rec_d(m, 3, sx, sy, dd, uu, vv, &tx);
                tb_tex_cur = &tx;
            }
            if (v0->near_ok && v1->near_ok && v2->near_ok) {   // обычный случай: целиком в рамке
                long long q[6] = { v0->rx, v0->ry, v1->rx, v1->ry, v2->rx, v2->ry };
                tb_tri_draw_i(q, col, pl);
            } else tb_poly_draw(sx, sy, 3, col, pl);
            tb_tex_cur = 0;
            continue;
        }
        // часть треугольника за камерой: обрезаем всё ближе zn — выходит 0, 3 или 4 угла
        tb_3v *vs[3] = { v0, v1, v2 };
        double qx[4], qy[4], qz[4], qu[4] = { 0 }, qv[4] = { 0 };
        const double *uv = tb_tex_on(m, t) ? m->uv + 6 * t : 0;
        int n = 0;
        for (int i = 0; i < 3; i++) {
            int i2 = (i + 1) % 3;
            const tb_3v *p = vs[i], *q = vs[i2];
            if (p->front) { qx[n] = p->cx; qy[n] = p->cy; qz[n] = p->cz; if (uv) { qu[n] = uv[2 * i]; qv[n] = uv[2 * i + 1]; } n++; }
            if (p->front != q->front) {
                double k = (zn - p->cz) / (q->cz - p->cz);
                qx[n] = p->cx + (q->cx - p->cx) * k; qy[n] = p->cy + (q->cy - p->cy) * k; qz[n] = zn;
                if (uv) { qu[n] = uv[2 * i] + (uv[2 * i2] - uv[2 * i]) * k; qv[n] = uv[2 * i + 1] + (uv[2 * i2 + 1] - uv[2 * i + 1]) * k; }
                n++;
            }
        }
        if (n < 3) continue;
        double sx[4], sy[4], dd[4];
        for (int i = 0; i < n; i++) {
            double iz = 1 / qz[i];
            sx[i] = hw + f * qx[i] * iz;
            sy[i] = hh - f * qy[i] * iz;
            dd[i] = (1 - zn * iz) * 16777216.0;
        }
        if (!tb_tri3_plane(sx, sy, dd, pl)) continue;
        tb_gtex_t tx;
        if (uv) { tb_tex_rec_d(m, n, sx, sy, dd, qu, qv, &tx); tb_tex_cur = &tx; }
        tb_poly_draw(sx, sy, n, tb_shade(m->c[t], m->nrm + 3 * t, L, (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sy[1] - sy[0]) * (sx[2] - sx[0]) > 0), pl);
        tb_tex_cur = 0;
    }
}
// ---- 3D в целых числах: так же считает видеокарта (compiler/gpu/tb3.vert, tb.metal) ----
// деление с округлением вниз (b > 0); через числа без знака — одинаково на любой видеокарте
TB_INL long long tb_fdiv(long long a, long long b) {
    return a >= 0 ? (long long)((unsigned long long)a / (unsigned long long)b)
                  : -(long long)(((unsigned long long)(-a) + (unsigned long long)b - 1) / (unsigned long long)b);
}
// фокус экрана × 256 (угол обзора 60°)
TB_INL long long tb_m3_f(void) { return tb_rnd(tb_gh / 2.0 / tan(30 * 3.14159265358979323846 / 180) * 256); }
// угол сетки p (× 4096) по записи r: место на экране (целые точки) и глубина D = 2^24 - 2^24 * zn / z, zn = 205 / 4096
TB_INL void tb_m3_corner(const int32_t *r, const int32_t *p, long long f, long long *o) {
    long long c[3];
    for (int k = 0; k < 3; k++)
        c[k] = (((long long)r[4 * k] * p[0] + (long long)r[4 * k + 1] * p[1] + (long long)r[4 * k + 2] * p[2]) >> 30) + r[4 * k + 3];
    o[0] = ((long long)tb_gw * 128 + tb_jx + tb_fdiv(f * c[0], c[2]) + 8) >> 4;   // в 1/16 точки
    o[1] = ((long long)tb_gh * 128 + tb_jy - tb_fdiv(f * c[1], c[2]) + 8) >> 4;
    o[2] = 16777216 - tb_fdiv(205LL << 24, c[2]);
}
// треугольник a, b, c (x, y, D): 0 — рисовать нечего (ребром к нам или невидимая грань); иначе углы
// по кругу «как надо» в t и плоскость глубины в pl — то же, что tb_tri3_plane, только в целых
TB_INL int tb_m3_tri(const long long *a, const long long *b, const long long *c, int cull, long long *t, uint32_t *pl) {
    long long area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
    if (area == 0 || (cull > 0 && area > 0) || (cull < 0 && area < 0)) return 0;
    int ret = area > 0 ? 1 : 2;   // 1 — грань смотрит на нас, 2 — спиной
    if (area < 0) { const long long *k = b; b = c; c = k; area = -area; }
    long long e1x = b[0] - a[0], e1y = b[1] - a[1], e2x = c[0] - a[0], e2y = c[1] - a[1], d1 = b[2] - a[2], d2 = c[2] - a[2];
    long long A = tb_fdiv(1024 * (d1 * e2y - d2 * e1y) + area, 2 * area), B = tb_fdiv(1024 * (d2 * e1x - d1 * e2x) + area, 2 * area);
    long long C = 64 * a[2] - tb_fdiv(2 * A * a[0] + 2 * B * a[1], 16);   // углы в 1/16 точки, плоскость — по точкам
    pl[0] = (uint32_t)A; pl[1] = (uint32_t)B; pl[2] = (uint32_t)C;
    t[0] = a[0]; t[1] = a[1]; t[2] = b[0]; t[3] = b[1]; t[4] = c[0]; t[5] = c[1];
    return ret;
}
// закрытая сетка (каждая сторона треугольника есть и в обратную сторону у соседа): грань, повёрнутая
// от камеры, всегда закрыта другими гранями — и у куба снаружи, и у комнаты изнутри (грани внутрь).
// Повёрнута от камеры = на экране по часовой стрелке (площадь < 0). 0 — рисовать все, -1 — пропускать такие
static int tb_cmp_u64(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}
static int tb_mesh_cull(tb_mesh *m) {
    if (m->cullok) return m->cull;
    m->cullok = 1; m->cull = 0;
    long long ne = 3 * m->n;
    uint64_t *e = (uint64_t *)malloc(sizeof(uint64_t) * (size_t)(ne ? ne : 1));
    double vol = 0;
    for (long long t = 0; t < m->n; t++) {
        const uint32_t *ti = m->t + 3 * t;
        for (int k = 0; k < 3; k++) e[3 * t + k] = ((uint64_t)ti[k] << 32) | ti[(k + 1) % 3];
        const double *p = m->v + 3 * ti[0], *q = m->v + 3 * ti[1], *r = m->v + 3 * ti[2];
        vol += p[0] * (q[1] * r[2] - q[2] * r[1]) + p[1] * (q[2] * r[0] - q[0] * r[2]) + p[2] * (q[0] * r[1] - q[1] * r[0]);
    }
    qsort(e, (size_t)ne, sizeof(uint64_t), tb_cmp_u64);
    int closed = ne > 0;
    for (long long i = 0; i < ne && closed; i++) {
        if (i + 1 < ne && e[i] == e[i + 1]) closed = 0;   // одна сторона дважды в одну сторону
        uint64_t back = (e[i] << 32) | (e[i] >> 32);
        if ((uint32_t)e[i] == (uint32_t)(e[i] >> 32) || !bsearch(&back, e, (size_t)ne, sizeof(uint64_t), tb_cmp_u64)) closed = 0;
    }
    free(e);
    if (closed && fabs(vol) > 1e-12) m->cull = -1;
    return m->cull;
}
// сетки для видеокарты: у каждой сначала углы (x, y, z, 0), потом треугольники по две строки:
// (номера углов, цвет) и (нормаль × 2^14, -1)
TB_API long long tb_mesh_pack(int32_t *dst) {
    long long at = 0;
    for (long long i = 0; i < tb_nmesh; i++) {
        tb_mesh *m = &tb_meshes[i];
        m->gv = at; m->gt = at + m->nv;
        if (m->shp >= 0 || m->shc >= 0) { m->gt = at; continue; }   // сетка со своим шейдером — в своём буфере углов
        if (dst) {
            tb_mesh_normals(m);
            memcpy(dst + 4 * at, m->vi, sizeof(int32_t) * 4 * (size_t)m->nv);
            for (long long t = 0; t < m->n; t++) {
                int32_t *o = dst + 4 * (m->gt + 2 * t);
                for (int k = 0; k < 3; k++) o[k] = (int32_t)(m->t[3 * t + k] + m->gv);
                o[3] = (int32_t)(m->c[t] & 0xFFFFFF);
                for (int k = 0; k < 3; k++) o[4 + k] = m->nrm[3 * t + k];
                o[7] = -1;
            }
        }
        at += m->nv + 2 * m->n;
    }
    return at;
}
TB_API void tb_mesh_gpc(const tb_ginst *g, int slot, tb_gpc *pc) {
    tb_mesh *m = &tb_meshes[g->x0];
    pc->size[0] = (float)tb_gw; pc->size[1] = (float)tb_gh;
    pc->tbase = (int32_t)(m->gt + 2 * g->ox); pc->ntri = g->oy; pc->rbase = (slot * TB_GR_CAP + g->x1) * 4;
    pc->f = (int32_t)tb_m3_f(); pc->gw = tb_gw * 128 + tb_jx; pc->gh = tb_gh * 128 + tb_jy; pc->cull = g->y0;   // gw, gh — центр экрана × 256 со сдвигом TAA
}
TB_API long long *tb_3i = 0;   // углы сетки после камеры в целых: x, y, D
TB_API long long tb_3icap = 0;
// шар сетки или куска (центр в сетке, радиус) после камеры: 0 — не видно совсем (за камерой или вне экрана
// с запасом 2 точки), 1 — целые годятся (весь перед камерой, на экране не дальше ±8100 точек), 2 — старый путь
static int tb_m3_test(const double *sp, double M[3][3], const double *T, double f, int big) {
    double cc[3], rad = sp[3];
    for (int k = 0; k < 3; k++) cc[k] = M[k][0] * sp[0] + M[k][1] * sp[1] + M[k][2] * sp[2] + T[k];
    if (cc[2] + rad < 205.0 / 4096) return 0;
    double hw = tb_gw / 2.0 + 2, hh = tb_gh / 2.0 + 2, lx = sqrt(f * f + hw * hw), ly = sqrt(f * f + hh * hh);
    if ((f * cc[0] - hw * cc[2]) / lx > rad || (-f * cc[0] - hw * cc[2]) / lx > rad) return 0;
    if ((f * cc[1] - hh * cc[2]) / ly > rad || (-f * cc[1] - hh * cc[2]) / ly > rad) return 0;
    double zmin = cc[2] - rad;
    int ok = !big && zmin >= 0.12 && fabs(T[0]) < 400000 && fabs(T[1]) < 400000 && fabs(T[2]) < 400000 &&
             fabs(cc[0]) + rad < 400000 && fabs(cc[1]) + rad < 400000 && cc[2] + rad < 400000;
    if (ok) ok = tb_gw / 2.0 + f * (fabs(cc[0]) + rad) / zmin < 8100 && tb_gh / 2.0 + f * (fabs(cc[1]) + rad) / zmin < 8100;
    return ok ? 1 : 2;
}
// один draw_mesh в целых: запись (одна на вызов, в текущем наборе) и куски треугольников
typedef struct { tb_mesh *m; long long id; int cull; long long ri, rbatch; tb_grec rec; } tb_m3_go;
TB_API long long *tb_3ist = 0, tb_3igen = 0;   // какой угол уже посчитан в этом вызове (процессор)
static void tb_m3_draw(tb_m3_go *go, long long t0, long long tn) {
    tb_mesh *m = go->m;
    int texm = m->tex >= 0 && m->uv && (!tb_gpu_on || tb_gpu_tex);   // сетка с картинкой: углы считает процессор
    if (tb_gpu_on && tb_gpu_mesh && !texm) {   // видеокарта считает сама: только запись и «нарисуй треугольники t0.. из сетки»
        if (tb_gin == TB_GI_CAP || (go->rbatch != tb_gbatch && tb_grn == TB_GR_CAP)) tb_gpu_flush(0);
        if (go->rbatch != tb_gbatch) {   // запись этого вызова ещё не в текущем наборе
            go->ri = tb_grn++;
            go->rbatch = tb_gbatch;
            tb_grec_p[tb_gslot * TB_GR_CAP + go->ri] = go->rec;
        }
        tb_ginst *g = tb_gin ? &tb_gi[tb_gin - 1] : 0;
        if (g && g->m == 3u && g->x0 == (int32_t)go->id && g->y0 == go->cull && g->ox == t0 && g->oy == tn &&
            g->x1 + g->y1 == go->ri && (long long)(g->y1 + 1) * tn < 2000000000) g->y1++;   // та же сетка подряд: одним вызовом
        else tb_gpu_add(go->id, go->cull, go->ri, 1, t0, tn, 0, 3u);
        m->gused = tb_gbatch;
        if (!TB_CPU_DRAW) return;
    }
    // процессор: та же целая формула (кадр для сверки, или видеокарта без своего 3D, или без видеокарты)
    int gpu = tb_gpu_on && (!tb_gpu_mesh || texm), cpu = TB_CPU_DRAW;
    if (m->nv * 3 > tb_3icap) {
        tb_3icap = m->nv * 6;
        tb_3i = (long long *)realloc(tb_3i, sizeof(long long) * tb_3icap);
        tb_3ist = (long long *)realloc(tb_3ist, sizeof(long long) * tb_3icap / 3);
        memset(tb_3ist, 0, sizeof(long long) * (tb_3icap / 3));
    }
    long long fq = tb_m3_f(), gen = ++tb_3igen;
    for (long long t = t0; t < t0 + tn; t++) {
        const uint32_t *ti = m->t + 3 * t;
        for (int i = 0; i < 3; i++)
            if (tb_3ist[ti[i]] != gen) { tb_3ist[ti[i]] = gen; tb_m3_corner(go->rec.r, m->vi + 4 * ti[i], fq, tb_3i + 3 * ti[i]); }
        long long q[6];
        uint32_t pl[3];
        int fr = tb_m3_tri(tb_3i + 3 * ti[0], tb_3i + 3 * ti[1], tb_3i + 3 * ti[2], go->cull, q, pl);
        if (!fr) continue;
        tb_gtex_t tx;
        if (texm && tb_tex_on(m, t)) { tb_tex_rec_i(m, t, tb_3i + 3 * ti[0], tb_3i + 3 * ti[1], tb_3i + 3 * ti[2], &tx); tb_tex_cur = &tx; }
        tb_tri_draw_x(q, tb_shade(m->c[t], m->nrm + 3 * t, go->rec.r + 12, fr == 1), pl, gpu, cpu);
        tb_tex_cur = 0;
    }
}
// куски сетки: треугольники делятся пополам по самой длинной стороне, пока в куске не больше 256.
// Треугольники переставляются так, чтобы каждый кусок шёл подряд; у каждого куска свой шар
static int tb_kd_ax;
static const float *tb_kd_c;
static int tb_kd_cmp(const void *a, const void *b) {
    float x = tb_kd_c[3 * *(const uint32_t *)a + tb_kd_ax], y = tb_kd_c[3 * *(const uint32_t *)b + tb_kd_ax];
    return x < y ? -1 : x > y;
}
static void tb_kd(tb_mesh *m, uint32_t *ix, long long n, const float *cen, long long *at) {
    if (n <= 256) {
        long long c = m->nch++;
        m->chr[2 * c] = *at; m->chr[2 * c + 1] = n; *at += n;
        return;
    }
    float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
    for (long long i = 0; i < n; i++) for (int k = 0; k < 3; k++) {
        float v = cen[3 * ix[i] + k];
        if (v < lo[k]) lo[k] = v;
        if (v > hi[k]) hi[k] = v;
    }
    int ax = 0;
    for (int k = 1; k < 3; k++) if (hi[k] - lo[k] > hi[ax] - lo[ax]) ax = k;
    tb_kd_ax = ax; tb_kd_c = cen;
    qsort(ix, (size_t)n, sizeof(uint32_t), tb_kd_cmp);
    tb_kd(m, ix, n / 2, cen, at);
    tb_kd(m, ix + n / 2, n - n / 2, cen, at);
}
static void tb_sphere(const tb_mesh *m, long long t0, long long tn, double *sp) {
    double lo[3] = { 1e300, 1e300, 1e300 }, hi[3] = { -1e300, -1e300, -1e300 }, r = 0;
    for (long long t = t0; t < t0 + tn; t++) for (int i = 0; i < 3; i++) {
        const double *p = m->v + 3 * m->t[3 * t + i];
        for (int k = 0; k < 3; k++) { if (p[k] < lo[k]) lo[k] = p[k]; if (p[k] > hi[k]) hi[k] = p[k]; }
    }
    for (int k = 0; k < 3; k++) { sp[k] = (lo[k] + hi[k]) / 2; r += (hi[k] - sp[k]) * (hi[k] - sp[k]); }
    sp[3] = sqrt(r) * (1 + 1e-9) + 1e-3;
}
static void tb_mesh_chunks(tb_mesh *m) {
    if (m->chok) return;
    m->chok = 1;
    free(m->chr); free(m->chs);
    m->chr = (long long *)malloc(sizeof(long long) * 2 * (size_t)(m->n / 64 + 2));
    m->nch = 0;
    long long at = 0;
    if (m->n > 256) {
        uint32_t *ix = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)m->n);
        float *cen = (float *)malloc(sizeof(float) * 3 * (size_t)m->n);
        for (long long t = 0; t < m->n; t++) {
            ix[t] = (uint32_t)t;
            for (int k = 0; k < 3; k++)
                cen[3 * t + k] = (float)((m->v[3 * m->t[3 * t] + k] + m->v[3 * m->t[3 * t + 1] + k] + m->v[3 * m->t[3 * t + 2] + k]) / 3);
        }
        tb_kd(m, ix, m->n, cen, &at);
        uint32_t *nt = (uint32_t *)malloc(sizeof(uint32_t) * 3 * (size_t)m->cap), *nc = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)m->cap);
        for (long long t = 0; t < m->n; t++) { memcpy(nt + 3 * t, m->t + 3 * ix[t], 12); nc[t] = m->c[ix[t]]; }
        free(m->t); free(m->c); m->t = nt; m->c = nc;
        if (m->uv) {
            double *nu = (double *)malloc(sizeof(double) * 6 * (size_t)m->cap);
            for (long long t = 0; t < m->n; t++) memcpy(nu + 6 * t, m->uv + 6 * ix[t], 48);
            free(m->uv); m->uv = nu;
        }
        free(ix); free(cen);
        tb_mesh_gdirty = 1;   // порядок треугольников поменялся: видеокарте залить заново
        m->nrmok = 0;
        m->cnok = 0;
        m->shok = 0;
    } else if (m->n > 0) { m->chr[0] = 0; m->chr[1] = m->n; m->nch = 1; }
    m->chs = (double *)malloc(sizeof(double) * 4 * (size_t)(m->nch ? m->nch : 1));
    for (long long c = 0; c < m->nch; c++) tb_sphere(m, m->chr[2 * c], m->chr[2 * c + 1], m->chs + 4 * c);
    tb_sphere(m, 0, m->n, m->bs);
}
// поворот: yaw — вокруг вертикали (как turn у draw_mesh), pitch — наклон вперёд-назад (вокруг x),
// roll — крен (вокруг z). Сначала крен, потом наклон, потом поворот: R = Ryaw · Rpitch · Rroll
static void tb_rot3(double yaw, double pitch, double roll, double R[3][3]) {
    double a = yaw * 3.14159265358979323846 / 180, b = pitch * 3.14159265358979323846 / 180, c = roll * 3.14159265358979323846 / 180;
    double cy = cos(a), sy = sin(a), cp = cos(b), sp = sin(b), cr = cos(c), sr = sin(c);
    double Y[3][3] = { { cy, 0, sy }, { 0, 1, 0 }, { -sy, 0, cy } };
    double P[3][3] = { { 1, 0, 0 }, { 0, cp, -sp }, { 0, sp, cp } };
    double Q[3][3] = { { cr, -sr, 0 }, { sr, cr, 0 }, { 0, 0, 1 } };
    double YP[3][3];
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) YP[i][j] = Y[i][0] * P[0][j] + Y[i][1] * P[1][j] + Y[i][2] * P[2][j];
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) R[i][j] = YP[i][0] * Q[0][j] + YP[i][1] * Q[1][j] + YP[i][2] * Q[2][j];
}
static void tb_draw_mesh_r(long long id, double x, double y, double z, double R[3][3]);
static void tb_mesh_chunks(tb_mesh *m);
// шар сетки для отсечения и дали: свой (mesh_bounds) или по углам
static const double *tb_mesh_sphere(tb_mesh *m) {
    if (m->hasub) return m->ub;
    tb_mesh_chunks(m);
    return m->bs;
}
// середина сетки в мире
static void tb_mesh_center(tb_mesh *m, double x, double y, double z, double R[3][3], double *c) {
    const double *b = tb_mesh_sphere(m);
    c[0] = x + R[0][0] * b[0] + R[0][1] * b[1] + R[0][2] * b[2];
    c[1] = y + R[1][0] * b[0] + R[1][1] * b[1] + R[1][2] * b[2];
    c[2] = z + R[2][0] * b[0] + R[2][1] * b[1] + R[2][2] * b[2];
}
TB_INL int tb_lit_mesh(const tb_mesh *m);
static void tb_lit_submit(long long id, double x, double y, double z, double R[3][3]);
static void tb_sh_submit(long long id, double x, double y, double z, double R[3][3]);
static void tb_sh_draw(long long id, double x, double y, double z, double R[3][3], const double *bm);
TB_API void tb_draw_mesh(long long id, double x, double y, double z, double turn) {
    double R[3][3];
    tb_rot3(turn, 0, 0, R);
    tb_draw_mesh_r(id, x, y, z, R);
}
TB_API void tb_draw_mesh_rot(long long id, double x, double y, double z, double yaw, double pitch, double roll) {
    double R[3][3];
    tb_rot3(yaw, pitch, roll, R);
    tb_draw_mesh_r(id, x, y, z, R);
}
static void tb_draw_mesh_r(long long id, double x, double y, double z, double R[3][3]) {
    if (!tb_px || id < 0 || id >= tb_nmesh) return;
    if (TB_CPU_DRAW && tb_zb_n != (long long)tb_gw * tb_gh) {   // глубина процессора: размер как у окна
        free(tb_zb);
        tb_zb_n = (long long)tb_gw * tb_gh;
        tb_zb = (uint32_t *)malloc((size_t)tb_zb_n * 4);
        tb_zclr = 1;
    }
    if (tb_zclr && TB_CPU_DRAW) { for (long long i = 0; i < tb_zb_n; i++) tb_zb[i] = 16777216u; }
    tb_zclr = 0;
    // даль: mesh_far — дальше не рисовать, mesh_lod — дальше рисовать другую (попроще) сетку
    for (int hop = 0; hop < 8; hop++) {
        tb_mesh *q = &tb_meshes[id];
        if (q->far <= 0 && q->lod < 0) break;
        double c[3];
        tb_mesh_center(q, x, y, z, R, c);
        double dd = sqrt((c[0] - tb_cam[0]) * (c[0] - tb_cam[0]) + (c[1] - tb_cam[1]) * (c[1] - tb_cam[1]) + (c[2] - tb_cam[2]) * (c[2] - tb_cam[2]));
        if (q->far > 0 && dd > q->far) return;
        if (q->lod >= 0 && q->lod < tb_nmesh && q->lod != id && dd > q->lodd) { id = q->lod; continue; }
        break;
    }
    tb_mesh *m = &tb_meshes[id];
    if (m->n == 0) return;
    // поворот сетки и взгляд камеры — одна таблица M (3 × 3) и сдвиг T: угол p перед камерой = M p + T
    double M[3][3], T[3];
    double d[3] = { x - tb_cam[0], y - tb_cam[1], z - tb_cam[2] };
    for (int k = 0; k < 3; k++) {
        const double *row = k == 0 ? tb_cam + 3 : k == 1 ? tb_cam + 6 : tb_camf;
        for (int j = 0; j < 3; j++) M[k][j] = row[0] * R[0][j] + row[1] * R[1][j] + row[2] * R[2][j];
        T[k] = row[0] * d[0] + row[1] * d[1] + row[2] * d[2];
    }
    if (m->shp >= 0 || m->shc >= 0) { tb_sh_submit(id, x, y, z, R); return; }
    tb_mesh_chunks(m);
    tb_mesh_normals(m);
    if (tb_lit_mesh(m)) { tb_lit_submit(id, x, y, z, R); return; }
    int cull = tb_mesh_cull(m);
    double f = tb_gh / 2.0 / tan(30 * 3.14159265358979323846 / 180);
    int st = tb_m3_test(m->bs, M, T, f, m->big);
    if (st == 0) return;   // вся сетка за камерой или вне экрана
    tb_mdrawn++;
    tb_m3_go go = { m, id, cull, -1, -1, 0 };
    for (int k = 0; k < 3; k++) {
        for (int j = 0; j < 3; j++) go.rec.r[4 * k + j] = (int32_t)tb_rnd(M[k][j] * 1073741824.0);   // |M| <= 1: в 2^30 влезает
        go.rec.r[4 * k + 3] = fabs(T[k]) < 400000 ? (int32_t)tb_rnd(T[k] * 4096) : 0;   // дальше — только старый путь
    }
    // солнце в осях сетки: R^T · L
    for (int k = 0; k < 3; k++) go.rec.r[12 + k] = (int32_t)tb_rnd((R[0][k] * tb_lt[0] + R[1][k] * tb_lt[1] + R[2][k] * tb_lt[2]) * 16384 * tb_lpow);
    go.rec.r[15] = tb_lamb;
    const int32_t *L = go.rec.r + 12;
    if (st == 1) { tb_m3_draw(&go, 0, m->n); return; }
    if (m->nch <= 1) { tb_draw_mesh_d(m, x, y, z, R, L, 0, m->n); return; }
    // сетка большая и задевает камеру или край: по кускам — дальние на видеокарте, ближние старым путём
    for (long long c = 0; c < m->nch; c++) {
        long long t0 = m->chr[2 * c], tn = m->chr[2 * c + 1];
        int cs = tb_m3_test(m->chs + 4 * c, M, T, f, m->big);
        if (cs == 1) tb_m3_draw(&go, t0, tn);
        else if (cs == 2) tb_draw_mesh_d(m, x, y, z, R, L, t0, t0 + tn);
    }
}
// ======== 3D (1.3): свет по углам, лампы, туман, тени, прозрачность, кости ========
// Сетка с этими вещами считается на процессоре дробями: кости, место каждого угла в мире, свет каждого угла
// (солнце, лампы, блик), место в тени, обрезка у камеры и рамкой вокруг окна. А точки внутри треугольника —
// целыми числами одной формулой и на процессоре (tb_lit_px), и на видеокарте (tbl.frag, tb_fragl в tb3.metal):
// значение в точке = (e0·v0·W0 + e1·v1·W1 + e2·v2·W2) / (e0·W0 + e1·W1 + e2·W2), где e — те же «стороны», что решают,
// внутри ли точка (tb_tri_edge), а W — 1/z угла (так свет и тени ложатся с перспективой). Кадры совпадают точка в точку.
TB_INL double tb_fmin(double a, double b) { return a < b ? a : b; }
TB_INL double tb_fmax(double a, double b) { return a > b ? a : b; }
typedef struct { int on, spot; double p[3], d[3], c0, c1, range, col[3]; } tb_lamp_t;
TB_API tb_lamp_t tb_lamps[8];
TB_API int tb_nlamps = 0;
TB_API double tb_amb0 = 0;               // фон, когда солнца нет (sunlight(0, 0, 0, фон)), а лампы горят
TB_API int tb_fog_on = 0;
TB_API uint32_t tb_fog_c = 0;
TB_API double tb_fog_n = 0, tb_fog_f = 0;
TB_API double tb_sh_size = 0;            // тени: сторона квадрата вокруг камеры (0 — теней нет)
TB_API uint32_t *tb_sm = 0;              // карта теней (процессор): глубина от солнца, 0…65535
TB_API long long tb_sm_ver = 0;          // номер карты (растёт при каждой новой)
TB_API int tb_sm_live = 0;               // карта этой сцены готова: треугольники сцены знают про тени
TB_API double tb_smC[3], tb_smR[3], tb_smU[3], tb_smF[3], tb_smT;
TB_API long long tb_smO[2];   // ближняя карта (в 4 раза точнее, вокруг камеры): её точка × 16 = 4 · (точка дальней × 16 − O)   // квадрат теней: центр, оси, размер точки карты
// видеокарта: какая карта теней лежит в текущем наборе
TB_API long long tb_gsm_batch = -1, tb_gsm_ver = -1;
TB_INL int tb_lit_on(void) { return tb_lamb >= 0 || tb_nlamps > 0; }
// сетка рисуется новым путём? (свои настройки сетки или что-то общее для всей сцены)
TB_INL int tb_lit_mesh(const tb_mesh *m) {
    return m->smooth || m->shine > 0 || m->glow > 0 || m->alpha < 255 || m->nb > 0 || tb_nlamps > 0 || tb_fog_on || tb_sh_size > 0;
}

// ---- лампы, туман, тени ----
static void tb_lamps_count(void) { tb_nlamps = 0; for (int i = 0; i < 8; i++) tb_nlamps += tb_lamps[i].on; }
static void tb_rgb01(long long c, double *o) { o[0] = ((c >> 16) & 255) / 255.0; o[1] = ((c >> 8) & 255) / 255.0; o[2] = (c & 255) / 255.0; }
TB_API void tb_point_light(long long n, double x, double y, double z, long long c, double range) {
    if (n < 0 || n > 7) return;
    tb_scene_flush();
    tb_lamp_t *l = &tb_lamps[n];
    l->on = range > 0 && fabs(x) < 1e300 && fabs(y) < 1e300 && fabs(z) < 1e300; l->spot = 0;
    l->p[0] = x; l->p[1] = y; l->p[2] = z; l->range = range;
    tb_rgb01(c, l->col);
    tb_lamps_count();
}
// фонарь: светит конусом шириной angle градусов в сторону (dx, dy, dz); край конуса мягкий
TB_API void tb_spot_light(long long n, double x, double y, double z, double dx, double dy, double dz, double angle, long long c, double range) {
    if (n < 0 || n > 7) return;
    tb_point_light(n, x, y, z, c, range);
    tb_lamp_t *l = &tb_lamps[n];
    double d = sqrt(dx * dx + dy * dy + dz * dz);
    if (!(d > 1e-12) || !(angle > 0)) { l->on = 0; tb_lamps_count(); return; }
    if (angle > 179) angle = 179;
    l->spot = 1;
    l->d[0] = dx / d; l->d[1] = dy / d; l->d[2] = dz / d;
    double h = angle / 2 * 3.14159265358979323846 / 180;
    l->c1 = cos(h); l->c0 = cos(h * 0.75);   // от c0 к краю c1 свет плавно гаснет
}
TB_API void tb_light_off(long long n) {
    if (n < 0 || n > 7) return;
    tb_scene_flush();
    tb_lamps[n].on = 0;
    tb_lamps_count();
}
// туман: с расстояния near цвет уходит в c, дальше far — весь c; fog(0, 0, 0) — без тумана
TB_API void tb_fog(long long c, double n, double f) {
    tb_scene_flush();
    if (!(n >= 0)) n = 0;
    tb_fog_on = f > n;
    tb_fog_c = (uint32_t)c & 0xFFFFFF; tb_fog_n = n; tb_fog_f = f;
}
// тени от солнца в квадрате size × size вокруг камеры; 0 — без теней
TB_API void tb_shadows(double size) {
    tb_scene_flush();
    tb_sh_size = size > 0 && size < 1e6 ? size : 0;
}

// ---- свойства сетки ----
TB_API void tb_mesh_smooth(long long id, int on) {
    if (id < 0 || id >= tb_nmesh) return;
    tb_scene_flush();
    tb_meshes[id].smooth = on != 0; tb_meshes[id].cnok = 0; tb_meshes[id].shok = 0;
}
TB_INL double tb_01(double v) { return v > 0 ? (v < 1 ? v : 1) : 0; }   // и NaN — 0
TB_API void tb_mesh_shine(long long id, double s) { if (id >= 0 && id < tb_nmesh) tb_meshes[id].shine = tb_01(s); }
TB_API void tb_mesh_glow(long long id, double g) { if (id >= 0 && id < tb_nmesh) tb_meshes[id].glow = tb_01(g); }
TB_API void tb_mesh_alpha(long long id, double a) { if (id >= 0 && id < tb_nmesh) { tb_meshes[id].alpha = (int)tb_rnd(tb_01(a) * 255); tb_meshes[id].shok = 0; } }
TB_API long long tb_mesh_count(long long id) { return id >= 0 && id < tb_nmesh ? tb_meshes[id].n : 0; }
// стереть все треугольники сетки (кости остаются): сетку можно собрать заново — так меняют блоки мира
TB_API void tb_mesh_clear(long long id) {
    if (id < 0 || id >= tb_nmesh) return;
    tb_scene_flush();
    tb_mesh *m = &tb_meshes[id];
    if (tb_gpu_on && m->gused == tb_gbatch) tb_gpu_flush(0);
    free(m->hk); m->hk = 0; m->hcap = 0;
    m->nv = 0; m->n = 0; m->big = 0;
    m->cullok = m->chok = m->nrmok = m->cnok = m->shok = 0;
    tb_mesh_gdirty = 1;
}
// mesh_free: сетка больше не нужна — память отдаётся, номер достанется следующему mesh_new
// (старый номер больше не трогай: он будет у другой сетки). Для подгрузки мира кусками
TB_API void tb_mesh_free(long long id) {
    if (id < 0 || id >= tb_nmesh) return;
    for (long long i = 0; i < tb_nmfree; i++) if (tb_mfree[i] == id) return;   // уже отдана
    tb_scene_flush();
    tb_mesh *m = &tb_meshes[id];
    if (tb_gpu_on && (m->gused == tb_gbatch || m->shused == tb_gbatch)) tb_gpu_flush(0);
    if (m->shvb) tb_gpu_sh_vbuf(m->shvb, 0, 0);
    if (m->shp < 0 && m->shc < 0) tb_mesh_gdirty = 1;
    free(m->v); free(m->t); free(m->c); free(m->hk); free(m->vi); free(m->nrm); free(m->uv); free(m->chr); free(m->chs);
    free(m->cn); free(m->bones); free(m->sb); free(m->sw); free(m->shvd);
    for (long long i = 0; i < tb_nmesh; i++) if (tb_meshes[i].lod == id) tb_meshes[i].lod = -1;
    tb_mesh_reset(id);
    if (tb_nmfree == tb_capmfree) { tb_capmfree = tb_capmfree ? tb_capmfree * 2 : 64; tb_mfree = (long long *)realloc(tb_mfree, sizeof(long long) * (size_t)tb_capmfree); }
    tb_mfree[tb_nmfree++] = id;
}

// ---- кости ----
// bone_add: сустав в точке (x, y, z) сетки, родитель — другая кость (-1 — нет). Углы сетки берут кости
// по весам (bone_weight, bone_box); bone_turn / bone_move двигают кость вокруг сустава вместе с детьми
TB_API long long tb_bone_add(long long id, long long parent, double x, double y, double z) {
    if (id < 0 || id >= tb_nmesh) return -1;
    tb_mesh *m = &tb_meshes[id];
    if (parent < -1 || parent >= m->nb || m->nb >= 32767) return -1;
    tb_scene_flush();
    if (m->nb == m->capb) { m->capb = m->capb ? m->capb * 2 : 8; m->bones = (tb_bone_t *)realloc(m->bones, sizeof(tb_bone_t) * (size_t)m->capb); }
    tb_bone_t *b = &m->bones[m->nb];
    memset(b, 0, sizeof *b);
    b->parent = (int)parent; b->piv[0] = x; b->piv[1] = y; b->piv[2] = z;
    m->shok = 0;   // углы для видеокарты — заново (номера костей)
    return m->nb++;
}
TB_API void tb_bone_turn(long long id, long long b, double yaw, double pitch, double roll) {
    if (id < 0 || id >= tb_nmesh || b < 0 || b >= tb_meshes[id].nb) return;
    double *r = tb_meshes[id].bones[b].rot;
    r[0] = yaw; r[1] = pitch; r[2] = roll;
    tb_meshes[id].bones[b].useq = 0;
}
// bone_quat: поворот кости кватернионом (x, y, z, w) — так его дают glTF и Blender; bone_turn снова берёт углы
TB_API void tb_bone_quat(long long id, long long b, double x, double y, double z, double w) {
    if (id < 0 || id >= tb_nmesh || b < 0 || b >= tb_meshes[id].nb) return;
    tb_bone_t *k = &tb_meshes[id].bones[b];
    double l = sqrt(x * x + y * y + z * z + w * w);
    if (!(l > 1e-12)) { x = y = z = 0; w = 1; l = 1; }
    k->q[0] = x / l; k->q[1] = y / l; k->q[2] = z / l; k->q[3] = w / l; k->useq = 1;
}
TB_API void tb_bone_move(long long id, long long b, double x, double y, double z) {
    if (id < 0 || id >= tb_nmesh || b < 0 || b >= tb_meshes[id].nb) return;
    double *v = tb_meshes[id].bones[b].mv;
    v[0] = x; v[1] = y; v[2] = z;
}
static void tb_skin_mem(tb_mesh *m) {
    if (m->sb) return;
    m->sb = (int16_t *)malloc(sizeof(int16_t) * 4 * (size_t)(m->capv ? m->capv : 1));
    m->sw = (float *)malloc(sizeof(float) * 4 * (size_t)(m->capv ? m->capv : 1));
    for (long long i = 0; i < 4 * m->capv; i++) { m->sb[i] = -1; m->sw[i] = 0; }
}
// у угла k кость b с весом w (0 — убрать); у угла до 4 костей, лишняя вытесняет самую лёгкую
static void tb_skin_set(tb_mesh *m, long long k, int b, double w) {
    int16_t *sb = m->sb + 4 * k;
    float *sw = m->sw + 4 * k;
    int at = -1;
    for (int i = 0; i < 4; i++) if (sb[i] == b) at = i;
    if (w <= 0) { if (at >= 0) { sb[at] = -1; sw[at] = 0; } return; }
    if (at < 0) for (int i = 0; i < 4; i++) if (sb[i] < 0) { at = i; break; }
    if (at < 0) { at = 0; for (int i = 1; i < 4; i++) if (sw[i] < sw[at]) at = i; }
    sb[at] = (int16_t)b; sw[at] = (float)w;
}
static long long tb_mesh_find(const tb_mesh *m, double x, double y, double z) {
    if (!m->hcap) return -1;
    double p[3] = { x + 0.0, y + 0.0, z + 0.0 };
    uint64_t h = tb_vhash(p) & (uint64_t)(m->hcap - 1);
    while (m->hk[h] >= 0) {
        if (memcmp(m->v + 3 * m->hk[h], p, 24) == 0) return m->hk[h];
        h = (h + 1) & (uint64_t)(m->hcap - 1);
    }
    return -1;
}
// угол (x, y, z) — уже добавленный в сетку — слушается кость b с весом w (веса угла потом делятся на их сумму;
// сумма меньше 1 — остаток стоит на месте)
TB_API void tb_bone_weight(long long id, long long b, double x, double y, double z, double w) {
    if (id < 0 || id >= tb_nmesh || b < 0 || b >= tb_meshes[id].nb) return;
    tb_mesh *m = &tb_meshes[id];
    long long k = tb_mesh_find(m, x, y, z);
    if (k < 0) return;
    tb_scene_flush();
    tb_skin_mem(m);
    tb_skin_set(m, k, (int)b, w);
    m->shok = 0;
}
// все углы в коробке (x0, y0, z0)–(x1, y1, z1) слушаются только кость b
TB_API void tb_bone_box(long long id, long long b, double x0, double y0, double z0, double x1, double y1, double z1) {
    if (id < 0 || id >= tb_nmesh || b < 0 || b >= tb_meshes[id].nb) return;
    tb_mesh *m = &tb_meshes[id];
    tb_scene_flush();
    tb_skin_mem(m);
    double lo[3] = { tb_fmin(x0, x1), tb_fmin(y0, y1), tb_fmin(z0, z1) }, hi[3] = { tb_fmax(x0, x1), tb_fmax(y0, y1), tb_fmax(z0, z1) };
    for (long long k = 0; k < m->nv; k++) {
        const double *p = m->v + 3 * k;
        if (p[0] < lo[0] || p[0] > hi[0] || p[1] < lo[1] || p[1] > hi[1] || p[2] < lo[2] || p[2] > hi[2]) continue;
        for (int i = 0; i < 4; i++) { m->sb[4 * k + i] = -1; m->sw[4 * k + i] = 0; }
        m->sb[4 * k] = (int16_t)b; m->sw[4 * k] = 1;
    }
    m->shok = 0;
}
// где сейчас кости: для каждой — поворот (3 × 3) и сдвиг: точка p сетки уходит в G p + t
static void tb_bones_pose(const tb_mesh *m, double *bm) {
    for (long long b = 0; b < m->nb; b++) {
        const tb_bone_t *k = &m->bones[b];
        double R[3][3], L[12];
        if (k->useq) {
            double x = k->q[0], y = k->q[1], z = k->q[2], w = k->q[3];
            R[0][0] = 1 - 2 * (y * y + z * z); R[0][1] = 2 * (x * y - z * w); R[0][2] = 2 * (x * z + y * w);
            R[1][0] = 2 * (x * y + z * w); R[1][1] = 1 - 2 * (x * x + z * z); R[1][2] = 2 * (y * z - x * w);
            R[2][0] = 2 * (x * z - y * w); R[2][1] = 2 * (y * z + x * w); R[2][2] = 1 - 2 * (x * x + y * y);
        } else tb_rot3(k->rot[0], k->rot[1], k->rot[2], R);
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) L[3 * i + j] = R[i][j];
            L[9 + i] = k->piv[i] + k->mv[i] - (R[i][0] * k->piv[0] + R[i][1] * k->piv[1] + R[i][2] * k->piv[2]);
        }
        double *G = bm + 12 * b;
        if (k->parent < 0) { memcpy(G, L, sizeof L); continue; }
        const double *P = bm + 12 * k->parent;
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) G[3 * i + j] = P[3 * i] * L[j] + P[3 * i + 1] * L[3 + j] + P[3 * i + 2] * L[6 + j];
            G[9 + i] = P[3 * i] * L[9] + P[3 * i + 1] * L[10] + P[3 * i + 2] * L[11] + P[9 + i];
        }
    }
}

// ---- нормали в углах треугольников (сетка): плоские или плавные ----
// плавные: в каждом углу — среднее нормалей соседних треугольников, повёрнутых не больше чем на 60°
// от своего (у куба углы остаются острыми, у шара свет течёт плавно)
static void tb_mesh_cnormals(tb_mesh *m) {
    if (m->cnok) return;
    m->cnok = 1;
    if (m->cncap < m->n) { m->cncap = m->cap; m->cn = (double *)realloc(m->cn, sizeof(double) * 9 * (size_t)m->cncap); }
    double *fn = (double *)malloc(sizeof(double) * 3 * (size_t)(m->n ? m->n : 1)), *fa = (double *)malloc(sizeof(double) * 3 * (size_t)(m->n ? m->n : 1));
    for (long long t = 0; t < m->n; t++) {
        const double *a = m->v + 3 * m->t[3 * t], *b = m->v + 3 * m->t[3 * t + 1], *c = m->v + 3 * m->t[3 * t + 2];
        double e1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
        double n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
        double l = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (int k = 0; k < 3; k++) { fa[3 * t + k] = n[k]; fn[3 * t + k] = l > 1e-300 ? n[k] / l : 0; }
    }
    if (!m->smooth) {
        for (long long t = 0; t < m->n; t++) for (int i = 0; i < 3; i++) memcpy(m->cn + 9 * t + 3 * i, fn + 3 * t, 24);
        free(fn); free(fa);
        return;
    }
    // какие треугольники у каждого угла сетки
    long long *st = (long long *)calloc((size_t)m->nv + 1, sizeof(long long)), *ls = (long long *)malloc(sizeof(long long) * 3 * (size_t)(m->n ? m->n : 1));
    for (long long t = 0; t < 3 * m->n; t++) st[m->t[t] + 1]++;
    for (long long k = 0; k < m->nv; k++) st[k + 1] += st[k];
    long long *at = (long long *)malloc(sizeof(long long) * (size_t)(m->nv ? m->nv : 1));
    memcpy(at, st, sizeof(long long) * (size_t)m->nv);
    for (long long t = 0; t < 3 * m->n; t++) ls[at[m->t[t]]++] = t / 3;
    for (long long t = 0; t < m->n; t++) for (int i = 0; i < 3; i++) {
        long long k = m->t[3 * t + i];
        double s[3] = { 0, 0, 0 };
        for (long long j = st[k]; j < st[k + 1]; j++) {
            long long u = ls[j];
            if (fn[3 * u] * fn[3 * t] + fn[3 * u + 1] * fn[3 * t + 1] + fn[3 * u + 2] * fn[3 * t + 2] < 0.5) continue;
            for (int q = 0; q < 3; q++) s[q] += fa[3 * u + q];
        }
        double l = sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
        for (int q = 0; q < 3; q++) m->cn[9 * t + 3 * i + q] = l > 1e-300 ? s[q] / l : fn[3 * t + q];
    }
    free(st); free(ls); free(at); free(fn); free(fa);
}

// ---- сцена: вызовы draw_mesh, которые ждут конца (тени — сначала все сетки; прозрачные — после непрозрачных) ----
typedef struct { long long id; double R[3][3], P[3]; double shine, glow; int alpha, sh; double *bm, *wp, *wn; } tb_srec;   // sh — сетка со своим шейдером
TB_API tb_srec *tb_scene = 0;
TB_API long long tb_capscene = 0;
static int tb_scene_busy = 0;
// углы в мире (с костями) и нормали в углах треугольников (в мире) для одного вызова
static void tb_lit_prepare(tb_srec *r) {
    tb_mesh *m = &tb_meshes[r->id];
    tb_mesh_cnormals(m);
    r->wp = (double *)malloc(sizeof(double) * 3 * (size_t)(m->nv ? m->nv : 1));
    r->wn = (double *)malloc(sizeof(double) * 9 * (size_t)(m->n ? m->n : 1));
    double *vm = 0;   // у каждого угла своя смесь костей: 3 × 3 и сдвиг
    if (r->bm && m->sb) {
        vm = (double *)malloc(sizeof(double) * 12 * (size_t)(m->nv ? m->nv : 1));
        for (long long k = 0; k < m->nv; k++) {
            double *M = vm + 12 * k, sum = 0;
            memset(M, 0, sizeof(double) * 12);
            for (int i = 0; i < 4; i++) if (m->sb[4 * k + i] >= 0 && m->sb[4 * k + i] < m->nb) sum += m->sw[4 * k + i];
            double sc = sum > 1 ? 1 / sum : 1, rest = sum < 1 ? 1 - sum : 0;
            for (int i = 0; i < 4; i++) {
                int b = m->sb[4 * k + i];
                if (b < 0 || b >= m->nb) continue;
                double w = m->sw[4 * k + i] * sc;
                for (int q = 0; q < 12; q++) M[q] += w * r->bm[12 * b + q];
            }
            M[0] += rest; M[4] += rest; M[8] += rest;
        }
    }
    for (long long k = 0; k < m->nv; k++) {
        double p[3] = { m->v[3 * k], m->v[3 * k + 1], m->v[3 * k + 2] };
        if (vm) {
            const double *M = vm + 12 * k;
            double q[3];
            for (int i = 0; i < 3; i++) q[i] = M[3 * i] * p[0] + M[3 * i + 1] * p[1] + M[3 * i + 2] * p[2] + M[9 + i];
            memcpy(p, q, 24);
        }
        for (int i = 0; i < 3; i++) r->wp[3 * k + i] = r->R[i][0] * p[0] + r->R[i][1] * p[1] + r->R[i][2] * p[2] + r->P[i];
    }
    for (long long t = 0; t < m->n; t++) for (int c = 0; c < 3; c++) {
        double n[3] = { m->cn[9 * t + 3 * c], m->cn[9 * t + 3 * c + 1], m->cn[9 * t + 3 * c + 2] };
        if (vm) {
            const double *M = vm + 12 * m->t[3 * t + c];
            double q[3];
            for (int i = 0; i < 3; i++) q[i] = M[3 * i] * n[0] + M[3 * i + 1] * n[1] + M[3 * i + 2] * n[2];
            double l = sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
            for (int i = 0; i < 3; i++) n[i] = l > 1e-300 ? q[i] / l : 0;
        }
        for (int i = 0; i < 3; i++) r->wn[9 * t + 3 * c + i] = r->R[i][0] * n[0] + r->R[i][1] * n[1] + r->R[i][2] * n[2];
    }
    free(vm);
}
static void tb_srec_free(tb_srec *r) { free(r->bm); free(r->wp); free(r->wn); r->bm = r->wp = r->wn = 0; }

// ---- свет одного угла: множитель цвета (фон, лампы, свечение), солнце отдельно (его может закрыть тень), блики ----
// o: 0-2 множитель × 256, 3-5 блик ламп × 16 (к цвету прибавляется), 6 солнце × 256, 7 блик солнца × 16
static void tb_lit_corner(const double *P, const double *N, double shine, double glow, long long *o) {
    double D[3], S[3] = { 0, 0, 0 }, Ds = 0, Ss = 0;
    if (!tb_lit_on()) { D[0] = D[1] = D[2] = 1; }
    else {
        double amb = tb_lamb >= 0 ? tb_lamb / 256.0 : tb_amb0;
        D[0] = D[1] = D[2] = amb + glow;
        double V[3] = { tb_cam[0] - P[0], tb_cam[1] - P[1], tb_cam[2] - P[2] }, lv = sqrt(V[0] * V[0] + V[1] * V[1] + V[2] * V[2]);
        if (lv > 1e-12) { V[0] /= lv; V[1] /= lv; V[2] /= lv; }
        double hard = 10 + 90 * shine;
        if (tb_lamb >= 0) {
            double ndl = N[0] * tb_lt[0] + N[1] * tb_lt[1] + N[2] * tb_lt[2];
            if (ndl > 0) {
                Ds = (1 - amb) * ndl * tb_lpow;
                if (shine > 0) {
                    double H[3] = { tb_lt[0] + V[0], tb_lt[1] + V[1], tb_lt[2] + V[2] }, lh = sqrt(H[0] * H[0] + H[1] * H[1] + H[2] * H[2]);
                    double nh = lh > 1e-12 ? (N[0] * H[0] + N[1] * H[1] + N[2] * H[2]) / lh : 0;
                    if (nh > 0) Ss = shine * pow(nh, hard) * tb_lpow;
                }
            }
        }
        for (int i = 0; i < 8; i++) {
            const tb_lamp_t *l = &tb_lamps[i];
            if (!l->on) continue;
            double L[3] = { l->p[0] - P[0], l->p[1] - P[1], l->p[2] - P[2] }, dist = sqrt(L[0] * L[0] + L[1] * L[1] + L[2] * L[2]);
            if (!(dist < l->range) || dist < 1e-9) continue;
            double att = 1 - dist / l->range;
            att *= att;
            for (int k = 0; k < 3; k++) L[k] /= dist;
            if (l->spot) {
                double cd = -(L[0] * l->d[0] + L[1] * l->d[1] + L[2] * l->d[2]);
                if (cd <= l->c1) continue;
                if (cd < l->c0) { double s = (cd - l->c1) / (l->c0 - l->c1); att *= s * s * (3 - 2 * s); }
            }
            double ndl = N[0] * L[0] + N[1] * L[1] + N[2] * L[2];
            if (ndl <= 0) continue;
            for (int k = 0; k < 3; k++) D[k] += l->col[k] * ndl * att;
            if (shine > 0) {
                double H[3] = { L[0] + V[0], L[1] + V[1], L[2] + V[2] }, lh = sqrt(H[0] * H[0] + H[1] * H[1] + H[2] * H[2]);
                double nh = lh > 1e-12 ? (N[0] * H[0] + N[1] * H[1] + N[2] * H[2]) / lh : 0;
                if (nh > 0) { double s = shine * pow(nh, hard) * att; for (int k = 0; k < 3; k++) S[k] += l->col[k] * s; }
            }
        }
    }
    for (int k = 0; k < 3; k++) {
        double d = D[k] * 256, s = S[k] * 4080;
        o[k] = d > 0 ? (d < 1023 ? tb_rnd(d) : 1023) : 0;
        o[3 + k] = s > 0 ? (s < 4080 ? tb_rnd(s) : 4080) : 0;
    }
    o[6] = Ds > 0 ? (Ds < 1 ? tb_rnd(Ds * 256) : 256) : 0;
    o[7] = Ss > 0 ? (Ss < 1 ? tb_rnd(Ss * 4080) : 4080) : 0;
}
// место угла в карте теней: точки карты × 16 (x, y) и глубина от солнца 0…65535; угол чуть сдвинут
// по нормали к солнцу (иначе поверхность сама себя затеняет полосками)
static void tb_sm_corner(const double *P, const double *N, double *o) {
    double s = N[0] * tb_lt[0] + N[1] * tb_lt[1] + N[2] * tb_lt[2] >= 0 ? 1.5 * tb_smT : -1.5 * tb_smT;
    double q[3] = { P[0] + N[0] * s - tb_smC[0], P[1] + N[1] * s - tb_smC[1], P[2] + N[2] * s - tb_smC[2] };
    double x = (q[0] * tb_smR[0] + q[1] * tb_smR[1] + q[2] * tb_smR[2]) / tb_smT + TB_SM_N / 2.0;
    double y = -(q[0] * tb_smU[0] + q[1] * tb_smU[1] + q[2] * tb_smU[2]) / tb_smT + TB_SM_N / 2.0;
    double d = ((q[0] * tb_smF[0] + q[1] * tb_smF[1] + q[2] * tb_smF[2]) / (4 * tb_sh_size) + 0.5) * 65535 - 24;
    // без обрезки: большой треугольник (пол 120 × 120 при тенях 30 × 30) делит tb_lit_split, пока углы не лягут в карту
    o[0] = x * 16; o[1] = y * 16; o[2] = d;
}
// угол годится для целой формулы: внутри карты теней с запасом и в пределах глубины
TB_INL int tb_sm_ok(const double *a) {
    double lim = TB_SM_N * 16.0 + 1024;
    return a[8] > -1024 && a[8] < lim && a[9] > -1024 && a[9] < lim && a[10] > 0 && a[10] < 65535;
}
TB_INL double tb_sm_cl(double v, double lo, double hi) { return v > lo ? (v < hi ? v : hi) : lo; }

// ---- точка «нового» треугольника: та же формула в tbl.frag и tb_fragl ----
TB_INL long long tb_ledge(long long ax, long long ay, long long bx, long long by, long long x, long long y) {
    return ((bx - ax) * (32 * y + 16 - 2 * ay) - (by - ay) * (32 * x + 16 - 2 * ax)) >> 8;   // углы в 1/16 точки
}
// t — углы (уже по кругу «как надо»), d — глубина точки, base — цвет (с картинкой — уже точка картинки),
// dst — что под точкой (для прозрачных), sm — карта теней процессора
static uint32_t tb_lit_px(const tb_glit_t *L, const long long *t, long long x, long long y, uint32_t d, uint32_t base, uint32_t dst, const uint32_t *sm) {
    long long e0 = tb_ledge(t[2], t[3], t[4], t[5], x, y), e1 = tb_ledge(t[4], t[5], t[0], t[1], x, y), e2 = tb_ledge(t[0], t[1], t[2], t[3], x, y);
    long long dn = e0 * L->w[0] + e1 * L->w[1] + e2 * L->w[2];
    if (dn < 1) dn = 1;
    long long v[TB_LV];
    int nv = (L->flags & 1) ? TB_LV : 8;
    for (int k = 0; k < nv; k++) v[k] = tb_fdiv(e0 * L->v[0][k] + e1 * L->v[1][k] + e2 * L->v[2][k], dn);
    long long sh = 256;
    if (L->flags & 1) {   // тень: 4 × 4 точки карты, вес «шатром» по месту внутри точки (16 × 16): край тени ровный, без лесенки
        long long N = L->smn, lx = v[8] - 8, ly = v[9] - 8, ld = v[10], mb = 0;
        long long nx = (v[8] - L->pad0) * 4 - 8, ny = (v[9] - L->pad1) * 4 - 8;   // в ближней карте
        if ((nx >> 4) >= 1 && (nx >> 4) + 2 < N && (ny >> 4) >= 1 && (ny >> 4) + 2 < N) { lx = nx; ly = ny; mb = N * N; }
        long long ix = lx >> 4, fx = lx & 15, iy = ly >> 4, fy = ly & 15;
        sh = 0;
        for (int k = 0; k < 16; k++) {
            long long a = k & 3, b = k >> 2, i = ix - 1 + a, j = iy - 1 + b;
            long long w = (a == 0 ? 16 - fx : a == 3 ? fx : 16) * (b == 0 ? 16 - fy : b == 3 ? fy : 16);
            if (i < 0 || j < 0 || i >= N || j >= N || ld <= (long long)sm[mb + j * N + i]) sh += w;
        }
        sh = (sh * 256 + 1152) / 2304;
    }
    long long ft = 0;
    if (L->flags & 2) {   // туман: z × 4096 из глубины точки
        long long zq = tb_fdiv(205LL << 24, 16777216 - (long long)d);
        ft = zq <= L->fogn ? 0 : zq >= L->fogf ? 256 : (zq - L->fogn) * 256 / (L->fogf - L->fogn);
    }
    uint32_t out = 0, a = (uint32_t)(L->flags >> 8) & 255u;
    for (int k = 0; k < 3; k++) {
        int s = 16 - 8 * k;
        long long cb = (base >> s) & 255, M = v[k] + ((v[6] * sh) >> 8), A = v[3 + k] + ((v[7] * sh) >> 8);
        long long r = ((cb * M + 128) >> 8) + ((A + 8) >> 4);
        if (r > 255) r = 255;
        if (L->flags & 2) r = (r * (256 - ft) + (long long)((L->fogc >> s) & 255) * ft + 128) >> 8;
        if (a < 255) {
            uint32_t sc = (uint32_t)r, dc = (dst >> s) & 255u;
            uint32_t q = tb_blend_cal ? tb_blend_lut[(sc << 16) | (dc << 8) | a] : (sc * a + 127) / 255 + (dc * (255 - a) + 127) / 255;
            r = q > 255 ? 255 : q;
        }
        out |= (uint32_t)r << s;
    }
    return out;
}

// ---- один треугольник после обрезки: углы (дроби) с их значениями → целые, видеокарта и процессор ----
typedef struct { double c[3]; double a[13]; } tb_lv;   // место перед камерой; значения: свет 8, тень 3, (u, v)
typedef struct { const tb_mesh *m; long long t; uint32_t col; int alpha, tex, flags; } tb_lctx;
static void tb_lit_emit(const tb_lv *A, const tb_lv *B, const tb_lv *C, const tb_lctx *cx) {
    const tb_lv *P[3] = { A, B, C };
    double f = tb_gh / 2.0 / tan(30 * 3.14159265358979323846 / 180), zn = 205.0 / 4096, hw = tb_gw / 2.0 + tb_jx / 256.0, hh = tb_gh / 2.0 + tb_jy / 256.0;
    double sx[3], sy[3], dd[3], zmin = 1e300;
    for (int i = 0; i < 3; i++) {
        double iz = 1 / P[i]->c[2];
        sx[i] = hw + f * P[i]->c[0] * iz; sy[i] = hh - f * P[i]->c[1] * iz; dd[i] = (1 - zn * iz) * 16777216.0;
        if (P[i]->c[2] < zmin) zmin = P[i]->c[2];
    }
    uint32_t pl[3];
    if (!tb_tri3_plane(sx, sy, dd, pl)) return;
    tb_gtex_t tx;
    if (cx->tex) {
        double uu[3] = { A->a[11], B->a[11], C->a[11] }, vv[3] = { A->a[12], B->a[12], C->a[12] };
        tb_tex_rec_d(cx->m, 3, sx, sy, dd, uu, vv, &tx);
    }
    tb_glit_t L;
    memset(&L, 0, sizeof L);
    L.flags = cx->flags | (cx->alpha << 8);
    long long t[6];
    for (int i = 0; i < 3; i++) {
        long long W = tb_rnd(16384 * zmin / P[i]->c[2]);
        if (W < 1) W = 1;
        L.w[i] = (int32_t)W;
        for (int k = 0; k < TB_LV; k++) {
            long long q = tb_rnd(P[i]->a[k]);
            if (q < -65536) q = -65536;
            if (q > 65536) q = 65536;
            L.v[i][k] = (int32_t)(q * W);
        }
        t[2 * i] = tb_rnd(sx[i] * TB_SUB); t[2 * i + 1] = tb_rnd(sy[i] * TB_SUB);
    }
    if (cx->flags & 2) {
        double n = tb_fog_n * 4096, fa = tb_fog_f * 4096;
        L.fogc = (int32_t)tb_fog_c;
        L.fogn = (int32_t)(n < 1e9 ? tb_rnd(n) : 1000000000); L.fogf = (int32_t)(fa < 1e9 ? tb_rnd(fa) : 1000000000);
        if (L.fogf <= L.fogn) L.fogf = L.fogn + 1;
    }
    L.smn = TB_SM_N;
    L.pad0 = (int32_t)tb_smO[0]; L.pad1 = (int32_t)tb_smO[1];   // где ближняя карта в дальней (точки × 16)
    L.tex = -1;
    // по кругу «как надо» (как tb_tri_prep), вместе со значениями углов
    for (int i = 0; i < 6; i++) t[i] = tb_tri_clamp(t[i]);
    long long a2 = (t[2] - t[0]) * (t[5] - t[1]) - (t[3] - t[1]) * (t[4] - t[0]);
    if (a2 == 0) return;
    if (a2 < 0) {
        long long x = t[2], y = t[3]; t[2] = t[4]; t[3] = t[5]; t[4] = x; t[5] = y;
        int32_t w = L.w[1]; L.w[1] = L.w[2]; L.w[2] = w;
        for (int k = 0; k < 12; k++) { int32_t s = L.v[1][k]; L.v[1][k] = L.v[2][k]; L.v[2][k] = s; }
    }
    long long xa = t[0], xb = t[0], ya = t[1], yb = t[1];
    for (int i = 2; i < 6; i += 2) {
        if (t[i] < xa) xa = t[i];
        if (t[i] > xb) xb = t[i];
        if (t[i + 1] < ya) ya = t[i + 1];
        if (t[i + 1] > yb) yb = t[i + 1];
    }
    if (xb < 0 || yb < 0 || xa > (long long)tb_gw * TB_SUB || ya > (long long)tb_gh * TB_SUB) return;
    if (tb_gpu_on) tb_gpu_tril(t, cx->col, pl, &L, cx->tex ? &tx : 0);
    if (!TB_CPU_DRAW) return;
    xa >>= 4; xb >>= 4; ya >>= 4; yb >>= 4;
    if (xa < 0) xa = 0;
    if (ya < 0) ya = 0;
    if (xb > tb_gw - 1) xb = tb_gw - 1;
    if (yb > tb_gh - 1) yb = tb_gh - 1;
    for (long long y = ya; y <= yb; y++)
        for (long long x = xa; x <= xb; x++) {
            if (!tb_tri_edge(t[0], t[1], t[2], t[3], x, y) || !tb_tri_edge(t[2], t[3], t[4], t[5], x, y) || !tb_tri_edge(t[4], t[5], t[0], t[1], x, y)) continue;
            uint32_t d = tb_tri3_depth(pl, x, y);
            if (d >= tb_zb[y * tb_gw + x]) continue;
            uint32_t base = cx->col;
            if (cx->tex) {
                uint32_t tp;
                if (!tb_tex_px(&tx, d, x, y, &tp)) continue;
                base = tb_tex_tint(tp, base);
            }
            tb_px[y * tb_gw + x] = tb_lit_px(&L, t, x, y, d, base, tb_px[y * tb_gw + x], tb_sm);
            if (cx->alpha == 255) tb_zb[y * tb_gw + x] = d;
        }
}
// обрезка многоугольника плоскостями перед камерой: у камеры (z ≥ zn) и рамкой ±2048 точек вокруг окна
static int tb_lit_clip(tb_lv *p, int n, tb_lv *tmp) {
    double f = tb_gh / 2.0 / tan(30 * 3.14159265358979323846 / 180), zn = 205.0 / 4096, hw = tb_gw / 2.0, hh = tb_gh / 2.0;
    double gx0 = -2048, gy0 = -2048, gx1 = tb_gw + 2048.0, gy1 = tb_gh + 2048.0;
    if (gx1 > 8100) gx1 = 8100;
    if (gy1 > 8100) gy1 = 8100;
    for (int side = 0; side < 5 && n > 0; side++) {
        double k0, kx, ky, kz;   // плоскость: k0 + kx·x + ky·y + kz·z ≥ 0
        switch (side) {
        case 0: k0 = -zn; kx = 0; ky = 0; kz = 1; break;
        case 1: k0 = 0; kx = f; ky = 0; kz = hw - gx0; break;
        case 2: k0 = 0; kx = -f; ky = 0; kz = gx1 - hw; break;
        case 3: k0 = 0; kx = 0; ky = -f; kz = hh - gy0; break;
        default: k0 = 0; kx = 0; ky = f; kz = gy1 - hh; break;
        }
        int m = 0, inside = 1;
        for (int i = 0; i < n; i++) if (k0 + kx * p[i].c[0] + ky * p[i].c[1] + kz * p[i].c[2] < 0) inside = 0;
        if (inside) continue;
        for (int i = 0; i < n; i++) {
            const tb_lv *a = &p[i], *b = &p[(i + 1) % n];
            double va = k0 + kx * a->c[0] + ky * a->c[1] + kz * a->c[2], vb = k0 + kx * b->c[0] + ky * b->c[1] + kz * b->c[2];
            if (va >= 0) tmp[m++] = *a;
            if ((va >= 0) != (vb >= 0)) {
                double s = va / (va - vb);
                tb_lv *o = &tmp[m++];
                for (int q = 0; q < 3; q++) o->c[q] = a->c[q] + (b->c[q] - a->c[q]) * s;
                for (int q = 0; q < 13; q++) o->a[q] = a->a[q] + (b->a[q] - a->a[q]) * s;
            }
        }
        n = m;
        for (int i = 0; i < n; i++) p[i] = tmp[i];
    }
    return n;
}
// один треугольник t одного вызова: свет углов и обрезка (только считает, ничего не рисует — можно на любом ядре).
// Ответ — сколько углов у многоугольника в p (0 — рисовать нечего)
static int tb_lit_tri_calc(const tb_srec *r, long long t, int cull, tb_lv *p) {
    const tb_mesh *m = &tb_meshes[r->id];
    tb_lv tmp[12];
    for (int i = 0; i < 3; i++) {
        const double *w = r->wp + 3 * m->t[3 * t + i];
        double d[3] = { w[0] - tb_cam[0], w[1] - tb_cam[1], w[2] - tb_cam[2] };
        p[i].c[0] = d[0] * tb_cam[3] + d[1] * tb_cam[4] + d[2] * tb_cam[5];
        p[i].c[1] = d[0] * tb_cam[6] + d[1] * tb_cam[7] + d[2] * tb_cam[8];
        p[i].c[2] = d[0] * tb_camf[0] + d[1] * tb_camf[1] + d[2] * tb_camf[2];
    }
    double zn = 205.0 / 4096;
    if (p[0].c[2] < zn && p[1].c[2] < zn && p[2].c[2] < zn) return 0;
    // лицом к камере? (на экране против часовой: смешанное произведение < 0)
    double e1[3], e2[3];
    for (int q = 0; q < 3; q++) { e1[q] = p[1].c[q] - p[0].c[q]; e2[q] = p[2].c[q] - p[0].c[q]; }
    double tri = p[0].c[0] * (e1[1] * e2[2] - e1[2] * e2[1]) + p[0].c[1] * (e1[2] * e2[0] - e1[0] * e2[2]) + p[0].c[2] * (e1[0] * e2[1] - e1[1] * e2[0]);
    int front = tri < 0;
    if (cull < 0 && !front) return 0;
    int tex = tb_tex_on(m, t), shadow = tb_sm_live;
    for (int i = 0; i < 3; i++) {
        const double *w = r->wp + 3 * m->t[3 * t + i];
        double n[3] = { r->wn[9 * t + 3 * i], r->wn[9 * t + 3 * i + 1], r->wn[9 * t + 3 * i + 2] };
        if (!front) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
        long long o[8];
        tb_lit_corner(w, n, r->shine, r->glow, o);
        for (int k = 0; k < 8; k++) p[i].a[k] = (double)o[k];
        if (shadow) tb_sm_corner(w, n, p[i].a + 8);
        else p[i].a[8] = p[i].a[9] = p[i].a[10] = 0;
        p[i].a[11] = tex ? m->uv[6 * t + 2 * i] : 0; p[i].a[12] = tex ? m->uv[6 * t + 2 * i + 1] : 0;
    }
    int n = tb_lit_clip(p, 3, tmp);
    return n < 3 ? 0 : n;
}
// тени: угол далеко за картой нельзя просто обрезать — значения внутри треугольника поедут (пол наполовину чёрный).
// Такой треугольник делим по середине стороны (значения углов линейны — середина точная), пока все углы не лягут в карту.
// Делить сторону или нет, решает только сама сторона (её концы и длина), а не треугольник: у двух соседей общая сторона
// делится в одних и тех же точках — без щелей (раньше в щели между кусками пола было видно небо)
TB_INL int tb_sm_edge_cut(const tb_lv *u, const tb_lv *v, double *len) {
    double lim = TB_SM_N * 16.0 + 1024;
    double dx = u->a[8] - v->a[8], dy = u->a[9] - v->a[9], dz = (u->a[10] - v->a[10]) / 4;
    *len = dx * dx + dy * dy + dz * dz;
    if (tb_sm_ok(u->a) && tb_sm_ok(v->a)) return 0;
    // сторона целиком за одним краем карты — она вся на свету, делить незачем
    for (int k = 8; k <= 9; k++)
        if ((u->a[k] <= -1024 && v->a[k] <= -1024) || (u->a[k] >= lim && v->a[k] >= lim)) return 0;
    // короткая (меньше 32 точек карты) — обрезка у неё почти незаметна
    return *len > 512.0 * 512.0;
}
static void tb_lit_split(const tb_lv *A, const tb_lv *B, const tb_lv *C, const tb_lctx *cx, int depth) {
    const tb_lv *P[3] = { A, B, C };
    if ((cx->flags & 1) && !(tb_sm_ok(A->a) && tb_sm_ok(B->a) && tb_sm_ok(C->a))) {
        double lim = TB_SM_N * 16.0 + 1024;
        int e = -1; double best = -1;
        for (int i = 0; i < 3; i++) {
            double l;
            if (tb_sm_edge_cut(P[i], P[(i + 1) % 3], &l) && l > best) { best = l; e = i; }
        }
        if (e >= 0 && depth < 24) {
            const tb_lv *u = P[e], *v = P[(e + 1) % 3], *o = P[(e + 2) % 3];
            tb_lv M;
            for (int k = 0; k < 3; k++) M.c[k] = (u->c[k] + v->c[k]) * 0.5;
            for (int k = 0; k < 13; k++) M.a[k] = (u->a[k] + v->a[k]) * 0.5;
            tb_lit_split(u, &M, o, cx, depth + 1);
            tb_lit_split(&M, v, o, cx, depth + 1);
            return;
        }
        tb_lv Q[3];
        for (int i = 0; i < 3; i++) {
            Q[i] = *P[i];
            Q[i].a[8] = tb_sm_cl(Q[i].a[8], -1024, lim); Q[i].a[9] = tb_sm_cl(Q[i].a[9], -1024, lim); Q[i].a[10] = tb_sm_cl(Q[i].a[10], 0, 65535);
        }
        tb_lit_emit(&Q[0], &Q[1], &Q[2], cx);
        return;
    }
    tb_lit_emit(A, B, C, cx);
}
// многоугольник веером на «новые» треугольники (рисует: только по порядку, на одном ядре)
static void tb_lit_tri_put(const tb_srec *r, long long t, const tb_lv *p, int n) {
    const tb_mesh *m = &tb_meshes[r->id];
    tb_lctx cx = { m, t, m->c[t] & 0xFFFFFF, r->alpha, tb_tex_on(m, t), (tb_sm_live ? 1 : 0) | (tb_fog_on ? 2 : 0) };
    for (int i = 1; i + 1 < n; i++) tb_lit_split(&p[0], &p[i], &p[i + 1], &cx, 0);
}
static void tb_lit_tri(const tb_srec *r, long long t, int cull) {
    tb_lv p[12];
    int n = tb_lit_tri_calc(r, t, cull, p);
    if (n) tb_lit_tri_put(r, t, p, n);
}
// ---- 1.4: свет и обрезка треугольников сцены на всех ядрах ----
// Треугольники собираются в список работ по порядку; ядра считают кусками (tb_lit_tri_calc — только читает),
// потом одно ядро рисует их в том же порядке. Кадр получается точка в точку тот же, что на одном ядре.
typedef struct { const tb_srec *r; long long t; int cull; } tb_ljob;
typedef struct { tb_lv p[12]; int n; } tb_lres;
static tb_ljob *tb_lj = 0;
static long long tb_lj_n = 0, tb_lj_cap = 0;
static tb_lres *tb_lr = 0;
static long long tb_lr_cap = 0, tb_lr_from = 0, tb_lr_to = 0;
static volatile long long tb_lr_next = 0;
enum { TB_LBLOCK = 512, TB_LSTEP = 32 };
static void tb_lj_add(const tb_srec *r, long long t, int cull) {
    if (tb_lj_n == tb_lj_cap) { tb_lj_cap = tb_lj_cap ? tb_lj_cap * 2 : 4096; tb_lj = (tb_ljob *)realloc(tb_lj, sizeof(tb_ljob) * (size_t)tb_lj_cap); }
    tb_lj[tb_lj_n].r = r; tb_lj[tb_lj_n].t = t; tb_lj[tb_lj_n].cull = cull; tb_lj_n++;
}
static void *tb_lr_work(void *arg) {
    (void)arg;
    for (;;) {
        long long a = __atomic_fetch_add(&tb_lr_next, TB_LSTEP, __ATOMIC_ACQ_REL) + tb_lr_from;
        if (a >= tb_lr_to) break;
        long long b = a + TB_LSTEP < tb_lr_to ? a + TB_LSTEP : tb_lr_to;
        for (long long i = a; i < b; i++) tb_lr[i - tb_lr_from].n = tb_lit_tri_calc(tb_lj[i].r, tb_lj[i].t, tb_lj[i].cull, tb_lr[i - tb_lr_from].p);
    }
    return 0;
}
// Пока по желанию: TB_LIT_CORES=1 — свет и обрезку считают все ядра. На сервере с программной видеокартой (lavapipe)
// выигрыша нет: она сама занимает все ядра, а рисование по порядку стоит половину; нужен замер на настоящей видеокарте
static int tb_lit_cores(void) {
    static int n = 0;
    if (!n) { const char *e = getenv("TB_LIT_CORES"); n = e && e[0] == '1' ? tb_cores() : 1; }
    return n;
}
// все собранные работы: посчитать (на всех ядрах) и нарисовать по порядку
static void tb_lj_run(void) {
    if (!tb_lj_n) return;
    int cores = tb_lit_cores();
    if (cores <= 1 || tb_lj_n < 128) {
        for (long long i = 0; i < tb_lj_n; i++) tb_lit_tri(tb_lj[i].r, tb_lj[i].t, tb_lj[i].cull);
        tb_lj_n = 0;
        return;
    }
    if (!tb_lr) { tb_lr_cap = TB_LBLOCK; tb_lr = (tb_lres *)malloc(sizeof(tb_lres) * (size_t)tb_lr_cap); }
    for (long long from = 0; from < tb_lj_n; from += TB_LBLOCK) {
        tb_lr_from = from;
        tb_lr_to = from + TB_LBLOCK < tb_lj_n ? from + TB_LBLOCK : tb_lj_n;
        __atomic_store_n(&tb_lr_next, 0, __ATOMIC_RELEASE);
        tb_par_run(tb_lr_work, 0, (tb_lr_to - from + TB_LSTEP - 1) / TB_LSTEP);
        for (long long i = from; i < tb_lr_to; i++)
            if (tb_lr[i - from].n) tb_lit_tri_put(tb_lj[i].r, tb_lj[i].t, tb_lr[i - from].p, tb_lr[i - from].n);
    }
    tb_lj_n = 0;
}
// углы в мире для всех вызовов сцены — тоже на всех ядрах (нормали сеток считаются заранее, на одном)
static volatile long long tb_lp_next = 0;
static void *tb_lp_work(void *arg) {
    (void)arg;
    for (;;) {
        long long i = __atomic_fetch_add(&tb_lp_next, 1, __ATOMIC_ACQ_REL);
        if (i >= tb_nscene) break;
        if (!tb_scene[i].sh) tb_lit_prepare(&tb_scene[i]);
    }
    return 0;
}
// весь вызов (непрозрачный): куски сетки, которые не видны, пропускаем (без костей — по шарам кусков)
static void tb_lit_draw(tb_srec *r) {
    tb_mesh *m = &tb_meshes[r->id];
    int cull = r->alpha == 255 ? tb_mesh_cull(m) : 0;
    if (r->bm) { for (long long t = 0; t < m->n; t++) tb_lj_add(r, t, cull); return; }
    double M[3][3], T[3], d[3] = { r->P[0] - tb_cam[0], r->P[1] - tb_cam[1], r->P[2] - tb_cam[2] };
    for (int k = 0; k < 3; k++) {
        const double *row = k == 0 ? tb_cam + 3 : k == 1 ? tb_cam + 6 : tb_camf;
        for (int j = 0; j < 3; j++) M[k][j] = row[0] * r->R[0][j] + row[1] * r->R[1][j] + row[2] * r->R[2][j];
        T[k] = row[0] * d[0] + row[1] * d[1] + row[2] * d[2];
    }
    double f = tb_gh / 2.0 / tan(30 * 3.14159265358979323846 / 180);
    if (tb_m3_test(m->bs, M, T, f, 1) == 0) return;   // вся сетка за камерой или вне окна
    tb_mdrawn++;
    for (long long c = 0; c < m->nch; c++) {
        if (m->nch > 1 && tb_m3_test(m->chs + 4 * c, M, T, f, 1) == 0) continue;
        for (long long t = m->chr[2 * c]; t < m->chr[2 * c] + m->chr[2 * c + 1]; t++) tb_lj_add(r, t, cull);
    }
}

// ---- карта теней: все сетки сцены глазами солнца (квадрат вокруг камеры), ближайшая глубина в каждой точке ----
// одна карта: все сетки сцены в квадрат с центром C и точкой размера T (оси tb_smR/U/F); глубина — общая для обеих карт
// только строки ja0…jb0 — так карту делят между ядрами без общих мест
static void tb_sm_raster(uint32_t *map, const double *C, double T, long long ja0, long long jb0) {
    long long N = TB_SM_N;
    const double *F = tb_smF, *R = tb_smR, *U = tb_smU;
    for (long long i = ja0 * N; i < (jb0 + 1) * N; i++) map[i] = 65535;
    for (long long i = 0; i < tb_nscene; i++) {
        const tb_srec *r = &tb_scene[i];
        if (r->alpha < 128 || tb_meshes[r->id].noshadow) continue;   // почти прозрачное и mesh_shadow(m, false) тени не дают
        const tb_mesh *m = &tb_meshes[r->id];
        for (long long t = 0; t < m->n; t++) {
            double x[3], y[3], z[3];
            for (int j = 0; j < 3; j++) {
                const double *w = r->wp + 3 * m->t[3 * t + j];
                double q[3] = { w[0] - C[0], w[1] - C[1], w[2] - C[2] };
                x[j] = (q[0] * R[0] + q[1] * R[1] + q[2] * R[2]) / T + N / 2.0;
                y[j] = -(q[0] * U[0] + q[1] * U[1] + q[2] * U[2]) / T + N / 2.0;
                z[j] = ((q[0] * F[0] + q[1] * F[1] + q[2] * F[2]) / (4 * tb_sh_size) + 0.5) * 65535;
            }
            double area = (x[1] - x[0]) * (y[2] - y[0]) - (y[1] - y[0]) * (x[2] - x[0]);
            if (fabs(area) < 1e-12) continue;
            double x0 = tb_fmin(x[0], tb_fmin(x[1], x[2])), x1 = tb_fmax(x[0], tb_fmax(x[1], x[2])), y0 = tb_fmin(y[0], tb_fmin(y[1], y[2])), y1 = tb_fmax(y[0], tb_fmax(y[1], y[2]));
            if (x1 < 0 || y1 < ja0 - 1 || x0 > N || y0 > jb0 + 1) continue;   // мимо этой карты (этих строк)
            long long ia = (long long)floor(x0 - 0.5), ib = (long long)ceil(x1), ja = (long long)floor(y0 - 0.5), jb = (long long)ceil(y1);
            if (ia < 0) ia = 0;
            if (ja < ja0) ja = ja0;
            if (ib > N - 1) ib = N - 1;
            if (jb > jb0) jb = jb0;
            for (long long j = ja; j <= jb; j++) for (long long i2 = ia; i2 <= ib; i2++) {
                double px = i2 + 0.5, py = j + 0.5;
                double w0 = ((x[1] - px) * (y[2] - py) - (y[1] - py) * (x[2] - px)) / area;
                double w1 = ((x[2] - px) * (y[0] - py) - (y[2] - py) * (x[0] - px)) / area;
                double w2 = 1 - w0 - w1;
                if (w0 < -1e-9 || w1 < -1e-9 || w2 < -1e-9) continue;
                double zz = w0 * z[0] + w1 * z[1] + w2 * z[2];
                uint32_t dz = zz <= 0 ? 0 : zz >= 65535 ? 65535 : (uint32_t)zz;
                if (dz < map[j * N + i2]) map[j * N + i2] = dz;
            }
        }
    }
}
// обе карты по полосам строк на всех ядрах
typedef struct { double C[2][3], T[2]; int next; } tb_smjob_t;
enum { TB_SM_BANDS = 16 };
static void *tb_sm_work(void *a) {
    tb_smjob_t *jb = (tb_smjob_t *)a;
    for (;;) {
        int k = __atomic_fetch_add(&jb->next, 1, __ATOMIC_ACQ_REL);
        if (k >= 2 * TB_SM_BANDS) break;
        int m = k / TB_SM_BANDS, b = k % TB_SM_BANDS;
        long long h = TB_SM_N / TB_SM_BANDS;
        tb_sm_raster(tb_sm + (size_t)m * TB_SM_N * TB_SM_N, jb->C[m], jb->T[m], b * h, b * h + h - 1);
    }
    return 0;
}
// две карты подряд в tb_sm: дальняя (квадрат shadows(размер)) и ближняя — в 4 раза меньше и в 4 раза точнее,
// вокруг камеры. Пиксель берёт ближнюю, если попал в неё, иначе дальнюю: вблизи край тени ровный, а не лесенкой
static void tb_sm_build(void) {
    long long N = TB_SM_N;
    if (!tb_sm) tb_sm = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)(2 * N * N));
    // оси: F — от солнца, R и U поперёк; центр — перед камерой, по сетке точек карты (тени не дрожат при движении)
    for (int k = 0; k < 3; k++) tb_smF[k] = -tb_lt[k];
    double up[3] = { 0, 1, 0 };
    if (fabs(tb_smF[1]) > 0.99) { up[1] = 0; up[2] = 1; }
    double *F = tb_smF, *R = tb_smR, *U = tb_smU;
    R[0] = up[1] * F[2] - up[2] * F[1]; R[1] = up[2] * F[0] - up[0] * F[2]; R[2] = up[0] * F[1] - up[1] * F[0];
    double l = sqrt(R[0] * R[0] + R[1] * R[1] + R[2] * R[2]);
    for (int k = 0; k < 3; k++) R[k] /= l;
    U[0] = F[1] * R[2] - F[2] * R[1]; U[1] = F[2] * R[0] - F[0] * R[2]; U[2] = F[0] * R[1] - F[1] * R[0];
    tb_smT = tb_sh_size / N;
    double c[3];
    for (int k = 0; k < 3; k++) c[k] = tb_cam[k] + tb_camf[k] * tb_sh_size * 0.3;
    double cr = floor((c[0] * R[0] + c[1] * R[1] + c[2] * R[2]) / tb_smT) * tb_smT, cu = floor((c[0] * U[0] + c[1] * U[1] + c[2] * U[2]) / tb_smT) * tb_smT;
    double cf = c[0] * F[0] + c[1] * F[1] + c[2] * F[2];
    for (int k = 0; k < 3; k++) tb_smC[k] = R[k] * cr + U[k] * cu + F[k] * cf;
    // ближняя: точка T / 4, центр чуть впереди камеры, по сетке своих точек; глубина та же (центр по F как у дальней)
    double T2 = tb_smT / 4, c2[3], C2[3];
    for (int k = 0; k < 3; k++) c2[k] = tb_cam[k] + tb_camf[k] * tb_sh_size * 0.3 / 4;
    double cr2 = floor((c2[0] * R[0] + c2[1] * R[1] + c2[2] * R[2]) / T2) * T2, cu2 = floor((c2[0] * U[0] + c2[1] * U[1] + c2[2] * U[2]) / T2) * T2;
    for (int k = 0; k < 3; k++) C2[k] = R[k] * cr2 + U[k] * cu2 + F[k] * cf;
    tb_smjob_t job;
    memset(&job, 0, sizeof job);
    for (int k = 0; k < 3; k++) { job.C[0][k] = tb_smC[k]; job.C[1][k] = C2[k]; }
    job.T[0] = tb_smT; job.T[1] = T2;
    tb_par_run(tb_sm_work, &job, 2 * TB_SM_BANDS);
    // центр ближней в точках дальней × 16 (целое: центры на сетке T / 4) минус её половина
    tb_smO[0] = (long long)llround(((cr2 - cr) / tb_smT + N / 2.0) * 16) - 2 * N;
    tb_smO[1] = (long long)llround((-(cu2 - cu) / tb_smT + N / 2.0) * 16) - 2 * N;
    tb_sm_ver++;
}
// карта теней в памяти видеокарты для текущего набора (своя у каждого набора: прошлые кадры ещё рисуются)
static void tb_gsm_ensure(void) {
    if (!tb_gsm) tb_gpu_lit_mem(1);
    if (!tb_gsm) return;
    if (tb_gsm_batch == tb_gbatch && tb_gsm_ver != tb_sm_ver) tb_gpu_flush(0);   // в этой пачке уже другая карта
    if (tb_gsm_batch != tb_gbatch) {
        memcpy(tb_gsm + (size_t)tb_gslot * 2 * TB_SM_N * TB_SM_N, tb_sm, sizeof(uint32_t) * 2 * TB_SM_N * TB_SM_N);
        tb_gsm_batch = tb_gbatch; tb_gsm_ver = tb_sm_ver;
    }
}
// «новый» треугольник на видеокарту: запись (tb_glit) и плоскость глубины; m = 2 | бит 28 (| бит 27 — прозрачный)
TB_API void tb_gpu_tril(const long long *t, long long c, const uint32_t *pl, const tb_glit_t *L, const tb_gtex_t *tx) {
    if (!tb_gpu_lit) {   // видеокарта не умеет: ровный цвет по среднему свету углов
        long long D[3] = { 0, 0, 0 }, S[3] = { 0, 0, 0 };
        for (int i = 0; i < 3; i++) for (int k = 0; k < 3; k++) {
            D[k] += (L->v[i][k] + L->v[i][6]) / (L->w[i] ? L->w[i] : 1); S[k] += (L->v[i][3 + k] + L->v[i][7]) / (L->w[i] ? L->w[i] : 1);
        }
        uint32_t o = 0;
        for (int k = 0; k < 3; k++) {
            long long r = (((c >> (16 - 8 * k)) & 255) * (D[k] / 3) + 128) / 256 + (S[k] / 3 + 8) / 16;
            o |= (uint32_t)(r > 255 ? 255 : r) << (16 - 8 * k);
        }
        tb_gpu_tri3(t, o, pl);
        return;
    }
    if (!tb_glit) tb_gpu_lit_mem(0);
    if (tb_gin == TB_GI_CAP || tb_gln == TB_GL_CAP || (tx && tb_gtn == TB_GT_CAP)) tb_gpu_flush(0);
    if (L->flags & 1) tb_gsm_ensure();
    uint32_t at = (uint32_t)(tb_gslot * TB_GI_CAP + tb_gin), li = (uint32_t)(tb_gslot * TB_GL_CAP + tb_gln++);
    tb_glit[li] = *L;
    tb_glit[li].smbase = (int32_t)((long long)tb_gslot * 2 * TB_SM_N * TB_SM_N);
    if (tx) {
        uint32_t gt = (uint32_t)(tb_gslot * TB_GT_CAP + tb_gtn++);
        tb_gtex[gt] = *tx;
        tb_glit[li].tex = (int32_t)gt;
    }
    tb_gplane_t *g = &tb_gplane[at];
    g->a = pl[0]; g->b = pl[1]; g->c = pl[2]; g->pad = li;
    uint32_t a = (uint32_t)(L->flags >> 8) & 255u;
    tb_gpu_add(t[0], t[1], t[2], t[3], t[4], t[5], (uint32_t)c & 0xFFFFFF, 2u | (1u << 28) | (a < 255 ? 1u << 27 : 0u) | (at << 2));
}

// ---- тени для gpu func: карты этой сцены в tb_shm (солнце — копия tb_sm, лампы — кубы глазами лампы) ----
static int tb_shadow_scene(void) {
    if (tb_sh_size > 0 && tb_lamb >= 0) return 1;
    for (int i = 0; i < 8; i++) if (tb_lshadow[i] && tb_lamps[i].on) return 1;
    return 0;
}
// mesh_shadow(m, false) — сетка не отбрасывает тень (небо, стекло, мелочь)
TB_API void tb_mesh_shadow(long long id, int on) {
    if (id < 0 || id >= tb_nmesh) return;
    tb_scene_flush();
    tb_meshes[id].noshadow = !on;
}
// ---- даль и отсечение (1.3) ----
// mesh_bounds(m, x, y, z, r): сетка не выходит из шара (центр в осях сетки) — по нему отсекается сетка со своим
// шейдером углов (частицы, волны) и меряется даль; r <= 0 — снова по углам
TB_API void tb_mesh_bounds(long long id, double x, double y, double z, double r) {
    if (id < 0 || id >= tb_nmesh) return;
    tb_mesh *m = &tb_meshes[id];
    m->hasub = r > 0;
    m->ub[0] = x; m->ub[1] = y; m->ub[2] = z; m->ub[3] = r;
}
// mesh_lod(m, проще, даль): дальше «дали» от камеры вместо m рисуется сетка «проще» (у неё может быть свой mesh_lod);
// -1 — без замены
TB_API void tb_mesh_lod(long long id, long long other, double dist) {
    if (id < 0 || id >= tb_nmesh) return;
    tb_meshes[id].lod = other >= 0 && other < tb_nmesh && other != id ? other : -1;
    tb_meshes[id].lodd = dist;
}
// mesh_far(m, даль): дальше не рисовать совсем (0 — рисовать всегда)
TB_API void tb_mesh_far(long long id, double dist) {
    if (id < 0 || id >= tb_nmesh) return;
    tb_meshes[id].far = dist > 0 ? dist : 0;
}
TB_API long long tb_mesh_drawn(void) { return tb_mdrawn_last; }
// mesh_simplify(m, доля): новая сетка, где углов примерно «доля» от прежних (0.5 — вдвое меньше):
// близкие углы сливаются в один (по клеткам), треугольники, ставшие точкой или чертой, уходят.
// Цвет, картинка, шейдер и его настройки, кости — как у m. Для mesh_lod
static int tb_u64_cmp(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}
TB_API long long tb_mesh_simplify(long long id, double keep) {
    if (id < 0 || id >= tb_nmesh) return -1;
    tb_scene_flush();
    long long nid = tb_mesh_new();   // tb_meshes мог переехать: указатели — после
    tb_mesh *m = &tb_meshes[id];
    if (m->n == 0 || m->nv == 0) return nid;
    if (!(keep > 0)) keep = 0.01;
    if (keep > 1) keep = 1;
    double lo[3] = { 1e300, 1e300, 1e300 }, hi[3] = { -1e300, -1e300, -1e300 };
    for (long long k = 0; k < m->nv; k++) for (int i = 0; i < 3; i++) { double v = m->v[3 * k + i]; if (v < lo[i]) lo[i] = v; if (v > hi[i]) hi[i] = v; }
    double ext[3], big = 0;
    for (int i = 0; i < 3; i++) { ext[i] = hi[i] - lo[i]; if (ext[i] > big) big = ext[i]; }
    double target = m->nv * keep < 4 ? 4 : m->nv * keep, vol = 1;
    int dims = 0;
    for (int i = 0; i < 3; i++) if (ext[i] > big * 1e-3) { vol *= ext[i]; dims++; }
    double cell = dims ? pow(vol / target, 1.0 / dims) : 1;
    // тонкая сторона (холмы: высота мала против ширины) не делит клетки — считаем без неё
    for (int pass = 0; pass < 2 && dims > 1; pass++) {
        double v2 = 1; int d2 = 0;
        for (int i = 0; i < 3; i++) if (ext[i] > big * 1e-3 && ext[i] >= cell) { v2 *= ext[i]; d2++; }
        if (d2 == dims || d2 == 0) break;
        dims = d2; vol = v2;
        cell = pow(vol / target, 1.0 / dims);
    }
    if (!(cell > 0)) cell = 1;
    if (keep >= 1) cell = big * 1e-9 + 1e-12;
    // клетка каждого угла: открытая адресация по ключу (ix, iy, iz)
    long long cap = 16;
    while (cap < 2 * m->nv) cap *= 2;
    long long *hkey = (long long *)malloc(sizeof(long long) * 3 * (size_t)cap), *hval = (long long *)malloc(sizeof(long long) * (size_t)cap);
    for (long long i = 0; i < cap; i++) hval[i] = -1;
    long long *cl = (long long *)malloc(sizeof(long long) * (size_t)m->nv), ncl = 0;
    double *sum = (double *)calloc((size_t)m->nv * 4, sizeof(double));
    long long *first = (long long *)malloc(sizeof(long long) * (size_t)m->nv);
    // угол на краю куска земли остаётся где был: соседний кусок мира (полный или упрощённый) сходится с ним без щели.
    // Край — открытые рёбра (ребро только у одного треугольника) вдоль x или z на рамке таких рёбер. Рамка всей сетки
    // не годится: деревья и камни могут торчать за край куска
    unsigned char *open = (unsigned char *)calloc((size_t)m->nv, 1);
    {
        uint64_t *ed = (uint64_t *)malloc(sizeof(uint64_t) * 3 * (size_t)m->n);
        long long ne = 0;
        for (long long t = 0; t < m->n; t++) for (int e = 0; e < 3; e++) {
            uint64_t a = m->t[3 * t + e], b = m->t[3 * t + (e + 1) % 3];
            if (a == b) continue;
            ed[ne++] = a < b ? (a << 32 | b) : (b << 32 | a);
        }
        qsort(ed, (size_t)ne, sizeof(uint64_t), tb_u64_cmp);
        for (long long i = 0; i < ne;) {
            long long j = i;
            while (j < ne && ed[j] == ed[i]) j++;
            if (j - i == 1) {
                // открытое ребро вдоль x или z (край куска земли — прямая линия); кольцо у основания конуса — нет
                uint64_t a = ed[i] >> 32, b = ed[i] & 0xffffffffu;
                const double *pa = m->v + 3 * a, *pb = m->v + 3 * b;
                double eb = big * 1e-6 + 1e-12;
                if (fabs(pa[0] - pb[0]) < eb || fabs(pa[2] - pb[2]) < eb) { open[a] = 1; open[b] = 1; }
            }
            i = j;
        }
        free(ed);
        // из них — только лежащие на рамке таких углов: внутренние открытые рёбра (ступеньки) упрощаются как все
        double l2[3] = { 1e300, 1e300, 1e300 }, h2[3] = { -1e300, -1e300, -1e300 };
        for (long long k = 0; k < m->nv; k++) if (open[k]) for (int i = 0; i < 3; i += 2) {
            double v = m->v[3 * k + i];
            if (v < l2[i]) l2[i] = v;
            if (v > h2[i]) h2[i] = v;
        }
        double eb = big * 1e-6 + 1e-12;
        for (long long k = 0; k < m->nv; k++) if (open[k]) {
            int on = 0;
            for (int i = 0; i < 3; i += 2) if (m->v[3 * k + i] - l2[i] < eb || h2[i] - m->v[3 * k + i] < eb) on = 1;
            open[k] = (unsigned char)on;
        }
    }
    for (long long k = 0; k < m->nv; k++) {
        long long key[3];
        for (int i = 0; i < 3; i++) key[i] = (long long)floor((m->v[3 * k + i] - lo[i]) / cell);
        double eb = big * 1e-6 + 1e-12;
        int edge = open[k];
        if (edge && keep < 1) {
            for (int i = 0; i < 3; i++) key[i] = (long long)floor((m->v[3 * k + i] - lo[i]) / eb);
            key[0] += (long long)1 << 52;
        }
        uint64_t h = ((uint64_t)key[0] * 73856093u) ^ ((uint64_t)key[1] * 19349663u) ^ ((uint64_t)key[2] * 83492791u);
        h &= (uint64_t)(cap - 1);
        while (hval[h] >= 0 && memcmp(hkey + 3 * h, key, sizeof key) != 0) h = (h + 1) & (uint64_t)(cap - 1);
        if (hval[h] < 0) { hval[h] = ncl; memcpy(hkey + 3 * h, key, sizeof key); first[ncl] = k; ncl++; }
        long long c = hval[h];
        cl[k] = c;
        for (int i = 0; i < 3; i++) sum[4 * c + i] += m->v[3 * k + i];
        sum[4 * c + 3] += 1;
    }
    for (long long c = 0; c < ncl; c++) for (int i = 0; i < 3; i++) sum[4 * c + i] /= sum[4 * c + 3];
    long long n = m->n;
    for (long long t = 0; t < n; t++) {
        m = &tb_meshes[id];
        long long a = cl[m->t[3 * t]], b = cl[m->t[3 * t + 1]], c = cl[m->t[3 * t + 2]];
        if (a == b || b == c || a == c) continue;
        const double *pa = sum + 4 * a, *pb = sum + 4 * b, *pc = sum + 4 * c;
        if (m->uv && m->uv[6 * t] == m->uv[6 * t]) {
            const double *q = m->uv + 6 * t;
            double qq[6];
            memcpy(qq, q, sizeof qq);
            tb_mesh_add_uv(nid, pa[0], pa[1], pa[2], qq[0], qq[1], pb[0], pb[1], pb[2], qq[2], qq[3], pc[0], pc[1], pc[2], qq[4], qq[5]);
            tb_meshes[nid].c[tb_meshes[nid].n - 1] = tb_meshes[id].c[t];
        } else tb_mesh_add(nid, pa[0], pa[1], pa[2], pb[0], pb[1], pb[2], pc[0], pc[1], pc[2], m->c[t]);
    }
    m = &tb_meshes[id];
    tb_mesh *o = &tb_meshes[nid];
    o->tex = m->tex; o->smooth = m->smooth; o->alpha = m->alpha; o->shine = m->shine; o->glow = m->glow; o->noshadow = m->noshadow;
    o->shp = m->shp; o->shc = m->shc; memcpy(o->shv, m->shv, sizeof o->shv); memcpy(o->shimg, m->shimg, sizeof o->shimg);
    o->hasub = m->hasub; memcpy(o->ub, m->ub, sizeof o->ub); o->far = m->far;
    if (m->nb > 0) {   // кости: те же; угол новой сетки слушается костей первого угла своей клетки
        o->capb = o->nb = m->nb;
        o->bones = (tb_bone_t *)malloc(sizeof(tb_bone_t) * (size_t)m->nb);
        memcpy(o->bones, m->bones, sizeof(tb_bone_t) * (size_t)m->nb);
        if (m->sb) {
            tb_skin_mem(o);
            for (long long c = 0; c < ncl; c++) {
                long long k = tb_mesh_find(o, sum[4 * c], sum[4 * c + 1], sum[4 * c + 2]);
                if (k < 0) continue;
                for (int i = 0; i < 4; i++) { o->sb[4 * k + i] = m->sb[4 * first[c] + i]; o->sw[4 * k + i] = m->sw[4 * first[c] + i]; }
            }
        }
    }
    free(hkey); free(hval); free(cl); free(sum); free(first); free(open);
    return nid;
}
TB_API void tb_light_shadow(long long n, int on) {
    if (n < 0 || n > 7) return;
    tb_scene_flush();
    tb_lshadow[n] = on != 0;
}
// треугольник в грань куба: (x, y) точки грани, iz = 1 / глубина; ближе — меньше число.
// Барицентры и 1 / глубина — линейные по экрану: считаются прибавлением по строке
static void tb_lsm_tri(uint16_t *D, const double *sx, const double *sy, const double *iz, double range) {
    long long N = TB_LSM_N;
    double area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sy[1] - sy[0]) * (sx[2] - sx[0]);
    if (!(fabs(area) > 1e-12)) return;
    double x0 = tb_fmin(sx[0], tb_fmin(sx[1], sx[2])), x1 = tb_fmax(sx[0], tb_fmax(sx[1], sx[2])), y0 = tb_fmin(sy[0], tb_fmin(sy[1], sy[2])), y1 = tb_fmax(sy[0], tb_fmax(sy[1], sy[2]));
    if (x1 < 0 || y1 < 0 || x0 > N || y0 > N) return;
    long long ia = (long long)floor(x0 - 0.5), ib = (long long)ceil(x1), ja = (long long)floor(y0 - 0.5), jb = (long long)ceil(y1);
    if (ia < 0) ia = 0;
    if (ja < 0) ja = 0;
    if (ib > N - 1) ib = N - 1;
    if (jb > N - 1) jb = N - 1;
    if (ia > ib || ja > jb) return;
    // w0 = A0 x + B0 y + C0, w1 = ..., s = As x + Bs y + Cs
    double A0 = -(sy[2] - sy[1]) / area, B0 = (sx[2] - sx[1]) / area, C0 = (sx[1] * sy[2] - sy[1] * sx[2]) / area;
    double A1 = -(sy[0] - sy[2]) / area, B1 = (sx[0] - sx[2]) / area, C1 = (sx[2] * sy[0] - sy[2] * sx[0]) / area;
    double As = A0 * iz[0] + A1 * iz[1] - (A0 + A1) * iz[2], Bs = B0 * iz[0] + B1 * iz[1] - (B0 + B1) * iz[2];
    double Cs = C0 * iz[0] + C1 * iz[1] + (1 - C0 - C1) * iz[2];
    float k = (float)(65535.0 / range);
    for (long long j = ja; j <= jb; j++) {
        double py = j + 0.5, px = ia + 0.5;
        float w0 = (float)(A0 * px + B0 * py + C0), w1 = (float)(A1 * px + B1 * py + C1), sz = (float)(As * px + Bs * py + Cs);
        float a0 = (float)A0, a1 = (float)A1, as = (float)As;
        uint16_t *row = D + j * N;
        for (long long i = ia; i <= ib; i++, w0 += a0, w1 += a1, sz += as) {
            if (w0 < -1e-6f || w1 < -1e-6f || w0 + w1 > 1 + 1e-6f || !(sz > 0)) continue;
            float d = k / sz;
            uint16_t v = d >= 65535 ? 65535 : (uint16_t)d;
            if (v < row[i]) row[i] = v;
        }
    }
}
// грань f куба теней лампы li: 90°, как у кубических карт OpenGL (+x, -x, +y, -y, +z, -z)
static void tb_lsm_face(int li, int f, uint16_t *D) {
    static const double F[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    static const double U[6][3] = { { 0, 0, -1 }, { 0, 0, 1 }, { 1, 0, 0 }, { 1, 0, 0 }, { 1, 0, 0 }, { -1, 0, 0 } };
    static const double V[6][3] = { { 0, -1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 0, -1, 0 }, { 0, -1, 0 } };
    const tb_lamp_t *l = &tb_lamps[li];
    long long N = TB_LSM_N;
    double range = l->range, zn = range * 0.002 + 1e-4;
    for (long long k = 0; k < N * N; k++) D[k] = 65535;
    for (long long ri = 0; ri < tb_nscene; ri++) {
        const tb_srec *r = &tb_scene[ri];
        if (r->alpha < 128 || !r->wp || tb_meshes[r->id].noshadow) continue;
        const tb_mesh *m = &tb_meshes[r->id];
        for (long long t = 0; t < m->n; t++) {
            double cz[3], cu[3], cv[3];
            int in = 0, right = 0, left = 0, down = 0, up = 0, far = 0;
            for (int j = 0; j < 3; j++) {
                const double *w = r->wp + 3 * m->t[3 * t + j];
                double d0 = w[0] - l->p[0], d1 = w[1] - l->p[1], d2 = w[2] - l->p[2];
                cz[j] = d0 * F[f][0] + d1 * F[f][1] + d2 * F[f][2];
                cu[j] = d0 * U[f][0] + d1 * U[f][1] + d2 * U[f][2];
                cv[j] = d0 * V[f][0] + d1 * V[f][1] + d2 * V[f][2];
                in += cz[j] >= zn; far += cz[j] >= range; right += cu[j] > cz[j]; left += cu[j] < -cz[j]; down += cv[j] > cz[j]; up += cv[j] < -cz[j];
            }
            if (!in || far == 3 || right == 3 || left == 3 || down == 3 || up == 3) continue;
            // обрезка у лампы: cz >= zn (до 4 углов), потом веером
            double pz[4], pu[4], pv[4];
            int np = 0;
            for (int j = 0; j < 3; j++) {
                int a = j, b = (j + 1) % 3;
                int ain = cz[a] >= zn, bin = cz[b] >= zn;
                if (ain) { pz[np] = cz[a]; pu[np] = cu[a]; pv[np] = cv[a]; np++; }
                if (ain != bin) {
                    double s = (zn - cz[a]) / (cz[b] - cz[a]);
                    pz[np] = zn; pu[np] = cu[a] + (cu[b] - cu[a]) * s; pv[np] = cv[a] + (cv[b] - cv[a]) * s; np++;
                }
            }
            double sx[4], sy[4], iz[4];
            for (int j = 0; j < np; j++) { iz[j] = 1 / pz[j]; sx[j] = (pu[j] * iz[j] * 0.5 + 0.5) * N; sy[j] = (pv[j] * iz[j] * 0.5 + 0.5) * N; }
            for (int k = 1; k + 1 < np; k++) {
                double ax[3] = { sx[0], sx[k], sx[k + 1] }, ay[3] = { sy[0], sy[k], sy[k + 1] }, ai[3] = { iz[0], iz[k], iz[k + 1] };
                tb_lsm_tri(D, ax, ay, ai, range);
            }
        }
    }
}
// грани всех кубов — на все ядра (каждая грань — своё место в памяти)
typedef struct { int n, li[TB_LSM_MAX]; uint16_t *D[TB_LSM_MAX]; int next; } tb_lsm_job;
static void *tb_lsm_work(void *a) {
    tb_lsm_job *j = (tb_lsm_job *)a;
    for (;;) {
        int k = __atomic_fetch_add(&j->next, 1, __ATOMIC_ACQ_REL);
        if (k >= 6 * j->n) break;
        tb_lsm_face(j->li[k / 6], k % 6, j->D[k / 6] + (size_t)(k % 6) * TB_LSM_N * TB_LSM_N);
    }
    return 0;
}
static void tb_shm_build(void) {
    if (!tb_shm && tb_gpu_on && tb_gpu_sh_ready()) tb_shm = tb_gpu_shm();
    if (!tb_shm) tb_shm = (uint32_t *)calloc(TB_GSLOTS * TB_SHM_SLOT / 2, 4);
    if (!tb_shm) return;
    if (tb_gpu_on && tb_shm_batch == tb_gbatch) tb_gpu_flush(0);   // в этой пачке уже другие карты
    tb_shm_batch = tb_gbatch;
    uint16_t *D = (uint16_t *)tb_shm + (size_t)tb_gslot * TB_SHM_SLOT;
    tb_shm_sun = 0;
    if (tb_sm_live && tb_sm) {
        for (long long i = 0; i < (long long)TB_SM_N * TB_SM_N; i++) D[i] = (uint16_t)(tb_sm[i] > 65535 ? 65535 : tb_sm[i]);
        // ближняя карта — после кубов ламп (их места в шейдерах не меняются)
        uint16_t *D2 = D + (size_t)TB_SM_N * TB_SM_N + (size_t)TB_LSM_MAX * 6 * TB_LSM_N * TB_LSM_N;
        const uint32_t *S2 = tb_sm + (size_t)TB_SM_N * TB_SM_N;
        for (long long i = 0; i < (long long)TB_SM_N * TB_SM_N; i++) D2[i] = (uint16_t)(S2[i] > 65535 ? 65535 : S2[i]);
        tb_shm_sun = 1;
    }
    tb_lsm_job job;
    memset(&job, 0, sizeof job);
    for (int i = 0; i < 8; i++) {
        tb_lsm_of[i] = -1;
        if (!tb_lshadow[i] || !tb_lamps[i].on || job.n == TB_LSM_MAX) continue;
        job.li[job.n] = i;
        job.D[job.n] = D + (size_t)TB_SM_N * TB_SM_N + (size_t)job.n * 6 * TB_LSM_N * TB_LSM_N;
        tb_lsm_of[i] = job.n++;
    }
    if (job.n) tb_par_run(tb_lsm_work, &job, 6 * job.n);
}

// ---- рисовать сцену: тени, непрозрачное, прозрачное от дальнего к ближнему ----
typedef struct { double key; long long r, t; } tb_tkey;
static int tb_tkey_cmp(const void *a, const void *b) {
    const tb_tkey *x = (const tb_tkey *)a, *y = (const tb_tkey *)b;
    if (x->key != y->key) return x->key > y->key ? -1 : 1;   // дальше — раньше
    if (x->r != y->r) return x->r < y->r ? -1 : 1;
    return x->t < y->t ? -1 : x->t > y->t;
}
TB_API void tb_scene_flush(void) {
    if (!tb_nscene || tb_scene_busy) return;
    tb_scene_busy = 1;
    // нормали сеток — на одном ядре (сетка пишет их в себя), потом углы всех вызовов — на всех
    for (long long i = 0; i < tb_nscene; i++) tb_mesh_cnormals(&tb_meshes[tb_scene[i].id]);
    if (tb_lit_cores() > 1 && tb_nscene > 1) {
        __atomic_store_n(&tb_lp_next, 0, __ATOMIC_RELEASE);
        tb_par_run(tb_lp_work, 0, tb_nscene);
        for (long long i = 0; i < tb_nscene; i++) if (tb_scene[i].sh) tb_lit_prepare(&tb_scene[i]);
    } else for (long long i = 0; i < tb_nscene; i++) tb_lit_prepare(&tb_scene[i]);
    tb_sm_live = 0;
    if (tb_sh_size > 0 && tb_lamb >= 0) { tb_sm_build(); tb_sm_live = 1; }
    long long nt = 0, nsh = 0;
    for (long long i = 0; i < tb_nscene; i++) nsh += tb_scene[i].sh;
    if (nsh) tb_shm_build();
    for (long long i = 0; i < tb_nscene; i++) {
        if (tb_scene[i].sh) continue;
        if (tb_scene[i].alpha == 255) tb_lit_draw(&tb_scene[i]);
        else nt += tb_meshes[tb_scene[i].id].n;
    }
    tb_lj_run();
    for (long long i = 0; i < tb_nscene; i++) if (tb_scene[i].sh) tb_sh_draw(tb_scene[i].id, tb_scene[i].P[0], tb_scene[i].P[1], tb_scene[i].P[2], tb_scene[i].R, tb_scene[i].bm);
    tb_shm_sun = 0;
    for (int i = 0; i < 8; i++) tb_lsm_of[i] = -1;
    if (nt) {
        tb_tkey *ks = (tb_tkey *)malloc(sizeof(tb_tkey) * (size_t)nt);
        long long k = 0;
        for (long long i = 0; i < tb_nscene; i++) {
            const tb_srec *r = &tb_scene[i];
            if (r->alpha == 255 || r->sh) continue;
            const tb_mesh *m = &tb_meshes[r->id];
            for (long long t = 0; t < m->n; t++) {
                double z = 0;
                for (int j = 0; j < 3; j++) {
                    const double *w = r->wp + 3 * m->t[3 * t + j];
                    z += (w[0] - tb_cam[0]) * tb_camf[0] + (w[1] - tb_cam[1]) * tb_camf[1] + (w[2] - tb_cam[2]) * tb_camf[2];
                }
                ks[k].key = z; ks[k].r = i; ks[k].t = t; k++;
            }
        }
        qsort(ks, (size_t)nt, sizeof(tb_tkey), tb_tkey_cmp);
        for (long long i = 0; i < nt; i++) tb_lj_add(&tb_scene[ks[i].r], ks[i].t, 0);
        tb_lj_run();
        free(ks);
    }
    for (long long i = 0; i < tb_nscene; i++) tb_srec_free(&tb_scene[i]);
    tb_nscene = 0;
    tb_sm_live = 0;
    tb_scene_busy = 0;
}
// draw_mesh «новым» путём: сразу (обычно) или в сцену (тени, прозрачность)
static void tb_lit_submit(long long id, double x, double y, double z, double R[3][3]) {
    tb_mesh *m = &tb_meshes[id];
    tb_srec r;
    memset(&r, 0, sizeof r);
    r.id = id; memcpy(r.R, R, sizeof r.R); r.P[0] = x; r.P[1] = y; r.P[2] = z;
    r.shine = m->shine; r.glow = m->glow; r.alpha = m->alpha;
    if (m->nb > 0) { r.bm = (double *)malloc(sizeof(double) * 12 * (size_t)m->nb); tb_bones_pose(m, r.bm); }
    // на одном ядре — сразу; на нескольких — в сцену: в конце её углы и свет посчитают все ядра
    if (!(tb_sh_size > 0 && tb_lamb >= 0) && r.alpha == 255 && tb_lit_cores() <= 1) {
        tb_lit_prepare(&r);
        tb_lit_draw(&r);
        tb_lj_run();
        tb_srec_free(&r);
        return;
    }
    if (tb_nscene == tb_capscene) { tb_capscene = tb_capscene ? tb_capscene * 2 : 64; tb_scene = (tb_srec *)realloc(tb_scene, sizeof(tb_srec) * (size_t)tb_capscene); }
    tb_scene[tb_nscene++] = r;
}
// ======== gpu func (1.3): сетки со своими шейдерами ========
// mesh_shader(m, "water") ставит на сетку шейдер точки или углов (gpu func программы),
// shader_set(m, "wave", 0.3) — его настройку. Такая сетка рисуется видеокартой обычными дробными числами
// (вершинный шейдер считает углы, шейдер точки — цвет); без видеокарты — тем же кодом на процессоре.
// Запись draw_mesh (TB_SHR_N чисел): поворот 0..8, место 9..11, камера 12..14, вправо 15..17, вверх 18..20,
// вперёд 21..23, масштаб экрана 24 и 25, ближняя глубина 26, время 27, солнце 28..30, фон 31,
// настройки шейдера точки 32..39, шейдера углов 40..47
TB_API void tb_mesh_shader(long long id, const char *name) {
    if (id < 0 || id >= tb_nmesh) return;
    tb_mesh *m = &tb_meshes[id];
    if (!name || !name[0]) { if (m->shp >= 0 || m->shc >= 0) tb_mesh_gdirty = 1; m->shp = m->shc = -1; return; }
    int p = tb_sh_find(name, 1), c = tb_sh_find(name, 0);
    if (p < 0 && c < 0) { fprintf(stderr, tb_tr("mesh_shader: в программе нет gpu func с именем %s (шейдера точки или углов)\n"), name); return; }
    if (p >= 0) m->shp = p;
    if (c >= 0) m->shc = c;
}
TB_API void tb_shader_set(long long id, const char *name, double v) {
    if (id < 0 || id >= tb_nmesh) return;
    tb_mesh *m = &tb_meshes[id];
    int found = 0;
    for (int st = 0; st < 2; st++) {
        int s = st ? m->shc : m->shp;
        if (s < 0) continue;
        for (int k = 0; k < tb_shaders[s].nsets; k++)
            if (strcmp(tb_shaders[s].sets[k], name) == 0) { m->shv[8 * st + k] = (float)v; found = 1; }
    }
    if (!found) fprintf(stderr, tb_tr("shader_set: у шейдеров этой сетки нет настройки %s\n"), name);
}
static double tb_sh_t0 = -1;
// углы сетки по порядку треугольников: место 3, нормаль 3, цвет 4, (u, v) 2, касательная 3 (куда растёт u), 1 пусто,
// 4 кости и 4 веса (сумма не больше 1, остаток — на месте) — 24 числа
enum { TB_SHV = 24 };
static void tb_sh_build(tb_mesh *m) {
    tb_mesh_cnormals(m);
    long long nf = m->n * 3 * TB_SHV;
    if (m->shvcap < nf) { m->shvcap = nf; m->shvd = (float *)realloc(m->shvd, sizeof(float) * (size_t)(nf ? nf : 1)); }
    for (long long t = 0; t < m->n; t++) {
        uint32_t c = m->c[t];
        for (int i = 0; i < 3; i++) {
            float *o = m->shvd + 3 * TB_SHV * t + TB_SHV * i;
            const double *p = m->v + 3 * m->t[3 * t + i], *n = m->cn + 9 * t + 3 * i;
            for (int k = 16; k < 24; k++) o[k] = 0;
            if (m->sb && m->nb > 0) {
                long long vk = m->t[3 * t + i];
                double sum = 0;
                for (int j = 0; j < 4; j++) if (m->sb[4 * vk + j] >= 0 && m->sb[4 * vk + j] < m->nb) sum += m->sw[4 * vk + j];
                double sc = sum > 1 ? 1 / sum : 1;
                for (int j = 0; j < 4; j++) {
                    int b = m->sb[4 * vk + j];
                    if (b < 0 || b >= m->nb) continue;
                    o[16 + j] = (float)b; o[20 + j] = (float)(m->sw[4 * vk + j] * sc);
                }
            }
            for (int k = 0; k < 3; k++) { o[k] = (float)p[k]; o[3 + k] = (float)n[k]; }
            o[6] = ((c >> 16) & 255) / 255.0f; o[7] = ((c >> 8) & 255) / 255.0f; o[8] = (c & 255) / 255.0f; o[9] = m->alpha / 255.0f;
            o[10] = o[11] = 0;
            if (m->uv && m->uv[6 * t] == m->uv[6 * t]) { o[10] = (float)m->uv[6 * t + 2 * i]; o[11] = (float)m->uv[6 * t + 2 * i + 1]; }
        }
        // касательная треугольника: по (u, v) углов; нет (u, v) — любая поперёк нормали
        const double *p0 = m->v + 3 * m->t[3 * t], *p1 = m->v + 3 * m->t[3 * t + 1], *p2 = m->v + 3 * m->t[3 * t + 2];
        double e1[3], e2[3], T[3] = { 0, 0, 0 };
        for (int k = 0; k < 3; k++) { e1[k] = p1[k] - p0[k]; e2[k] = p2[k] - p0[k]; }
        int got = 0;
        if (m->uv && m->uv[6 * t] == m->uv[6 * t]) {
            const double *q = m->uv + 6 * t;
            double du1 = q[2] - q[0], dv1 = q[3] - q[1], du2 = q[4] - q[0], dv2 = q[5] - q[1], r = du1 * dv2 - du2 * dv1;
            if (fabs(r) > 1e-12) {
                for (int k = 0; k < 3; k++) T[k] = (e1[k] * dv2 - e2[k] * dv1) / r;
                got = sqrt(T[0] * T[0] + T[1] * T[1] + T[2] * T[2]) > 1e-12;
            }
        }
        if (!got) {
            double N[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
            double a[3] = { 0, 1, 0 };
            if (fabs(N[1]) > 0.9 * sqrt(N[0] * N[0] + N[1] * N[1] + N[2] * N[2])) { a[1] = 0; a[0] = 1; }
            T[0] = a[1] * N[2] - a[2] * N[1]; T[1] = a[2] * N[0] - a[0] * N[2]; T[2] = a[0] * N[1] - a[1] * N[0];
        }
        double tl = sqrt(T[0] * T[0] + T[1] * T[1] + T[2] * T[2]);
        if (tl > 1e-12) for (int k = 0; k < 3; k++) T[k] /= tl;
        for (int i = 0; i < 3; i++) {
            float *o = m->shvd + 3 * TB_SHV * t + TB_SHV * i;
            for (int k = 0; k < 3; k++) o[12 + k] = (float)T[k];
            o[15] = 0;
        }
    }
    m->shvn = nf;
    m->shok = 1;
}
// мир записи: картинки слотов 48..59 (начало в tb_imgpx — биты uint, ширина, высота), 60..63 пусто,
// лампы 64..191 — по 16 чисел: горит, фонарь, место 3, направление 3, конус c0 c1, дальность, цвет 3
static void tb_sh_world(tb_mesh *m, float *r) {
    for (int k = 48; k < TB_SHR_N; k++) r[k] = 0;
    for (int sl = 0; sl < 4; sl++) {
        int im = m->shimg[sl] - 1;
        if (im < 0 && sl == 0) im = (int)m->tex;
        if (im < 0 || im >= tb_nimg || tb_imgs[im].w <= 0) continue;
        uint32_t off = tb_imgs[im].off;
        memcpy(&r[48 + 3 * sl], &off, 4);
        r[49 + 3 * sl] = (float)tb_imgs[im].w; r[50 + 3 * sl] = (float)tb_imgs[im].h;
    }
    for (int i = 0; i < 8; i++) {
        const tb_lamp_t *l = &tb_lamps[i];
        float *o = r + 64 + 16 * i;
        if (!l->on) continue;
        o[0] = 1; o[1] = (float)l->spot;
        for (int k = 0; k < 3; k++) { o[2 + k] = (float)l->p[k]; o[5 + k] = (float)l->d[k]; o[11 + k] = (float)l->col[k]; }
        o[8] = (float)l->c0; o[9] = (float)l->c1; o[10] = (float)l->range;
        o[14] = (float)(tb_lsm_of[i] + 1);   // куб теней лампы + 1 (0 — без теней)
    }
    // тени: 192 — есть солнце, 193 — точка карты, 194 — размер, центр 195..197, оси R U F 198..206, начало карт 207
    if (tb_shm_sun) {
        r[192] = 1; r[193] = (float)tb_smT; r[194] = (float)tb_sh_size;
        for (int k = 0; k < 3; k++) { r[195 + k] = (float)tb_smC[k]; r[198 + k] = (float)tb_smR[k]; r[201 + k] = (float)tb_smU[k]; r[204 + k] = (float)tb_smF[k]; }
        r[210] = (float)(tb_smO[0] / 4.0); r[211] = (float)(tb_smO[1] / 4.0);   // ближняя карта: x = 4 · x дальней − r[210]
    }
    uint32_t base = (uint32_t)((size_t)tb_gslot * TB_SHM_SLOT);
    memcpy(&r[207], &base, 4);
}
TB_API void tb_shader_image(long long id, long long slot, long long img) {
    if (id < 0 || id >= tb_nmesh) return;
    if (slot < 0 || slot > 3) { fprintf(stderr, tb_tr("shader_image: слот картинки 0…3, а не %lld\n"), slot); return; }
    if (img >= tb_nimg) { fprintf(stderr, tb_tr("shader_image: нет картинки %lld\n"), img); return; }
    tb_meshes[id].shimg[slot] = img < 0 ? 0 : (int)img + 1;
}
static void tb_sh_record(tb_mesh *m, float *r, double x, double y, double z, double R[3][3]) {
    double f = tb_gh / 2.0 / tan(30 * 3.14159265358979323846 / 180);
    for (int k = 0; k < 3; k++) for (int j = 0; j < 3; j++) r[3 * k + j] = (float)R[k][j];
    r[9] = (float)x; r[10] = (float)y; r[11] = (float)z;
    for (int k = 0; k < 9; k++) r[12 + k] = (float)tb_cam[k];
    for (int k = 0; k < 3; k++) r[21 + k] = (float)tb_camf[k];
    r[24] = (float)(f / (tb_gw / 2.0)); r[25] = (float)(f / (tb_gh / 2.0)); r[26] = (float)(205.0 / 4096);
    r[212] = (float)(tb_jx / 256.0 / (tb_gw / 2.0)); r[213] = (float)(-tb_jy / 256.0 / (tb_gh / 2.0));   // сдвиг TAA (вверх — плюс)
    if (tb_sh_t0 < 0) tb_sh_t0 = (double)tb_time_ms();
    r[27] = (float)(((double)tb_time_ms() - tb_sh_t0) / 1000.0);
    if (tb_lamb < 0) { r[28] = r[29] = r[30] = 0; r[31] = tb_nlamps > 0 ? (float)tb_amb0 : 1; }   // солнца нет: с лампами — фон ночи, без ламп — цвета как есть
    else { for (int k = 0; k < 3; k++) r[28 + k] = (float)(tb_lt[k] * tb_lpow); r[31] = tb_lamb / 256.0f; }
    for (int k = 0; k < 16; k++) r[32 + k] = m->shv[k];
    tb_sh_world(m, r);
}
// ---- процессор: те же шейдеры (функции C от компилятора), треугольники дробными числами ----
typedef struct { double c[3]; float a[15]; } tb_shc_t;
static int tb_sh_nowrite = 0;   // прозрачная сетка (mesh_alpha < 1): глубину не пишет   // угол перед камерой: место у камеры; мир 3, нормаль 3, цвет 4, uv 2, касательная 3
// точка своего шейдера в кадр (как смешивает видеокарта): яркость > 1 — делим на множитель m (до 8), код m — в альфу
static uint32_t tb_hdr_put(uint32_t old, const float *rgb, float al) {
    float v[3], mx = 1;
    for (int k = 0; k < 3; k++) { v[k] = rgb[k] > 0 ? rgb[k] : 0; if (v[k] > mx) mx = v[k]; }
    float m = mx < 8 ? mx : 8, A0 = (old >> 24) >= 24 ? (float)(old >> 24) : 255.0f;
    uint32_t out = 0;
    for (int k = 0; k < 3; k++) {
        float e = v[k] / m; if (e > 1) e = 1;
        int sh = 16 - 8 * k;
        float o = e * al * 255.0f + ((old >> sh) & 255) * (1 - al);
        out |= (uint32_t)(int)(o + 0.5f) << sh;
    }
    float A = 255.0f / m * al + A0 * (1 - al);
    return out | (uint32_t)(int)(A + 0.5f) << 24;
}
static void tb_sh_px(const tb_shc_t *q, int ps, const float *rec) {
    double f = tb_gh / 2.0 / tan(30 * 3.14159265358979323846 / 180), hw = tb_gw / 2.0 + tb_jx / 256.0, hh = tb_gh / 2.0 + tb_jy / 256.0, zn = 205.0 / 4096;
    double sx[3], sy[3], iz[3];
    for (int i = 0; i < 3; i++) { iz[i] = 1 / q[i].c[2]; sx[i] = hw + f * q[i].c[0] * iz[i]; sy[i] = hh - f * q[i].c[1] * iz[i]; }
    double area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sy[1] - sy[0]) * (sx[2] - sx[0]);
    if (!(fabs(area) > 1e-12)) return;
    double x0 = sx[0], x1 = sx[0], y0 = sy[0], y1 = sy[0];
    for (int i = 1; i < 3; i++) { x0 = tb_fmin(x0, sx[i]); x1 = tb_fmax(x1, sx[i]); y0 = tb_fmin(y0, sy[i]); y1 = tb_fmax(y1, sy[i]); }
    long long px0 = (long long)floor(x0), px1 = (long long)ceil(x1), py0 = (long long)floor(y0), py1 = (long long)ceil(y1);
    if (px0 < 0) px0 = 0;
    if (py0 < 0) py0 = 0;
    if (px1 > tb_gw - 1) px1 = tb_gw - 1;
    if (py1 > tb_gh - 1) py1 = tb_gh - 1;
    tb_shfn pf = tb_shaders[ps].fn;
    float io[48];
    for (long long py = py0; py <= py1; py++) for (long long px = px0; px <= px1; px++) {
        double X = px + 0.5, Y = py + 0.5, w[3];
        for (int i = 0; i < 3; i++) {
            int a = (i + 1) % 3, b = (i + 2) % 3;
            w[i] = ((sx[b] - sx[a]) * (Y - sy[a]) - (sy[b] - sy[a]) * (X - sx[a])) / area;
        }
        if (w[0] < 0 || w[1] < 0 || w[2] < 0) continue;
        double s = w[0] * iz[0] + w[1] * iz[1] + w[2] * iz[2];
        double depth = 1 - zn * s;
        if (!(depth >= 0 && depth < 1)) continue;
        uint32_t d = (uint32_t)(depth * 16777216.0);
        long long at = py * tb_gw + px;
        if (d >= tb_zb[at]) continue;
        double l[3] = { w[0] * iz[0] / s, w[1] * iz[1] / s, w[2] * iz[2] / s };
        float A[15];
        for (int k = 0; k < 15; k++) A[k] = (float)(l[0] * q[0].a[k] + l[1] * q[1].a[k] + l[2] * q[2].a[k]);
        float nl = sqrtf(A[3] * A[3] + A[4] * A[4] + A[5] * A[5]);
        if (nl > 0) { A[3] /= nl; A[4] /= nl; A[5] /= nl; }
        memset(io, 0, sizeof io);
        io[0] = (float)px; io[1] = (float)py; io[2] = (float)depth;
        for (int k = 0; k < 6; k++) io[3 + k] = A[k];
        io[9] = A[10]; io[10] = A[11];
        for (int k = 0; k < 4; k++) io[11 + k] = A[6 + k];
        io[15] = rec[27];
        for (int k = 0; k < 4; k++) io[16 + k] = rec[28 + k];
        for (int k = 0; k < 3; k++) io[20 + k] = rec[12 + k];
        for (int k = 0; k < 3; k++) io[23 + k] = A[12 + k];
        for (int k = 0; k < 8; k++) io[26 + k] = rec[32 + k];
        pf(rec, tb_imgpx, tb_shm, io);
        float al = io[14] > 0 ? (io[14] < 1 ? io[14] : 1) : 0;
        if (al <= 0) continue;   // p.a = 0: точки нет
        tb_px[at] = tb_hdr_put(tb_px[at], io + 11, al);
        if (!tb_sh_nowrite) tb_zb[at] = d;
    }
}
static void tb_sh_cpu(tb_mesh *m, const float *rec, int cs, int ps, const float *bones) {
    double zn = 205.0 / 4096;
    tb_shfn cf = tb_shaders[cs].fn;
    float io[48];
    for (long long t = 0; t < m->n; t++) {
        tb_shc_t q[3], poly[4], tmp[3];
        for (int i = 0; i < 3; i++) {
            const float *v0 = m->shvd + 3 * TB_SHV * t + TB_SHV * i;
            float vs[TB_SHV];
            const float *v = v0;
            if (bones) {   // кости — как в вершинном шейдере
                float M[12], rest = 1 - (v0[20] + v0[21] + v0[22] + v0[23]);
                for (int k = 0; k < 12; k++) M[k] = (k == 0 || k == 4 || k == 8) ? rest : 0;
                for (int j = 0; j < 4; j++) if (v0[20 + j] > 0) { const float *B = bones + 12 * (int)v0[16 + j]; for (int k = 0; k < 12; k++) M[k] += v0[20 + j] * B[k]; }
                memcpy(vs, v0, sizeof vs);
                for (int r = 0; r < 3; r++) {
                    vs[r] = M[3 * r] * v0[0] + M[3 * r + 1] * v0[1] + M[3 * r + 2] * v0[2] + M[9 + r];
                    vs[3 + r] = M[3 * r] * v0[3] + M[3 * r + 1] * v0[4] + M[3 * r + 2] * v0[5];
                    vs[12 + r] = M[3 * r] * v0[12] + M[3 * r + 1] * v0[13] + M[3 * r + 2] * v0[14];
                }
                v = vs;
            }
            memset(io, 0, sizeof io);
            for (int k = 0; k < 6; k++) io[k] = v[k];
            io[6] = v[10]; io[7] = v[11];
            for (int k = 0; k < 4; k++) io[8 + k] = v[6 + k];
            io[12] = rec[27]; io[13] = (float)(3 * t + i);
            for (int k = 0; k < 8; k++) io[14 + k] = rec[40 + k];
            cf(rec, tb_imgpx, tb_shm, io);
            double w[3], n[3], d[3];
            for (int r = 0; r < 3; r++) {
                w[r] = rec[3 * r] * io[0] + rec[3 * r + 1] * io[1] + rec[3 * r + 2] * io[2] + rec[9 + r];
                n[r] = rec[3 * r] * io[3] + rec[3 * r + 1] * io[4] + rec[3 * r + 2] * io[5];
                d[r] = w[r] - rec[12 + r];
            }
            for (int r = 0; r < 3; r++) q[i].c[r] = d[0] * rec[15 + 3 * r] + d[1] * rec[16 + 3 * r] + d[2] * rec[17 + 3 * r];
            for (int k = 0; k < 3; k++) { q[i].a[k] = (float)w[k]; q[i].a[3 + k] = (float)n[k]; }
            for (int k = 0; k < 4; k++) q[i].a[6 + k] = io[8 + k];
            q[i].a[10] = io[6]; q[i].a[11] = io[7];
            for (int r = 0; r < 3; r++) q[i].a[12 + r] = (float)(rec[3 * r] * v[12] + rec[3 * r + 1] * v[13] + rec[3 * r + 2] * v[14]);
        }
        // обрезка у камеры: cz >= zn
        int np = 0;
        for (int i = 0; i < 3; i++) {
            const tb_shc_t *a = &q[i], *b = &q[(i + 1) % 3];
            int ain = a->c[2] >= zn, bin = b->c[2] >= zn;
            if (ain) poly[np++] = *a;
            if (ain != bin) {
                double s = (zn - a->c[2]) / (b->c[2] - a->c[2]);
                tb_shc_t *o = &poly[np++];
                for (int k = 0; k < 3; k++) o->c[k] = a->c[k] + (b->c[k] - a->c[k]) * s;
                o->c[2] = zn;
                for (int k = 0; k < 15; k++) o->a[k] = (float)(a->a[k] + (b->a[k] - a->a[k]) * s);
            }
        }
        for (int k = 1; k + 1 < np; k++) {
            tmp[0] = poly[0]; tmp[1] = poly[k]; tmp[2] = poly[k + 1];
            tb_sh_px(tmp, ps, rec);
        }
    }
}
static void tb_sh_draw(long long id, double x, double y, double z, double R[3][3], const double *bm);
static void tb_sh_submit(long long id, double x, double y, double z, double R[3][3]) {
    if (tb_shadow_scene()) {   // тени: сетка ждёт конца сцены (сначала карты теней из всех сеток)
        tb_srec r;
        memset(&r, 0, sizeof r);
        r.id = id; memcpy(r.R, R, sizeof r.R); r.P[0] = x; r.P[1] = y; r.P[2] = z;
        r.alpha = tb_meshes[id].alpha; r.sh = 1;
        tb_mesh *m = &tb_meshes[id];
        if (m->nb > 0) { r.bm = (double *)malloc(sizeof(double) * 12 * (size_t)m->nb); tb_bones_pose(m, r.bm); }   // поза — на миг вызова
        if (tb_nscene == tb_capscene) { tb_capscene = tb_capscene ? tb_capscene * 2 : 64; tb_scene = (tb_srec *)realloc(tb_scene, sizeof(tb_srec) * (size_t)tb_capscene); }
        tb_scene[tb_nscene++] = r;
        return;
    }
    tb_sh_draw(id, x, y, z, R, 0);
}
static int tb_m3_test(const double *sp, double M[3][3], const double *T, double f, int big);
// сетка со своим шейдером видна? Шар: свой (mesh_bounds); без шейдера углов — по углам (с костями — вдвое шире);
// шейдер углов без mesh_bounds двигает углы как хочет — тогда рисуем всегда
static int tb_sh_visible(tb_mesh *m, double x, double y, double z, double R[3][3]) {
    double sp[4];
    if (m->hasub) memcpy(sp, m->ub, sizeof sp);
    else if (m->shc >= 0) return 1;
    else { tb_mesh_chunks(m); memcpy(sp, m->bs, sizeof sp); if (m->nb > 0) sp[3] *= 2; }
    double M[3][3], T[3], d[3] = { x - tb_cam[0], y - tb_cam[1], z - tb_cam[2] };
    for (int k = 0; k < 3; k++) {
        const double *row = k == 0 ? tb_cam + 3 : k == 1 ? tb_cam + 6 : tb_camf;
        for (int j = 0; j < 3; j++) M[k][j] = row[0] * R[0][j] + row[1] * R[1][j] + row[2] * R[2][j];
        T[k] = row[0] * d[0] + row[1] * d[1] + row[2] * d[2];
    }
    double f = tb_gh / 2.0 / tan(30 * 3.14159265358979323846 / 180);
    return tb_m3_test(sp, M, T, f, 1) != 0;
}
static void tb_sh_draw(long long id, double x, double y, double z, double R[3][3], const double *bm) {
    tb_mesh *m = &tb_meshes[id];
    if (!tb_sh_visible(m, x, y, z, R)) return;   // за камерой или вне окна (тени уже посчитаны)
    tb_mdrawn++;
    int cs = m->shc >= 0 ? m->shc : tb_sh_find("tb_corner", 0), ps = m->shp >= 0 ? m->shp : tb_sh_find("tb_pixel", 1);
    if (cs < 0 || ps < 0) return;
    if (!m->shok) {
        if (tb_gpu_on && m->shused == tb_gbatch) tb_gpu_flush(0);
        tb_sh_build(m);
        if (tb_gpu_on && tb_gpu_sh_ready()) m->shvb = tb_gpu_sh_vbuf(m->shvb, m->shvd, m->shvn);
    }
    float rec[TB_SHR_N];
    tb_sh_record(m, rec, x, y, z, R);
    tb_sh_frame = 1;
    tb_hdr_frame = 1;
    // кости: поза в дробных числах (12 на кость); видеокарте — в буфер записей, номер начала в 208, сколько — в 209
    long long nb = m->sb ? m->nb : 0;
    float *bf = 0;
    if (nb > 0) {
        double *own = 0;
        if (!bm) { own = (double *)malloc(sizeof(double) * 12 * (size_t)nb); tb_bones_pose(m, own); bm = own; }
        bf = (float *)malloc(sizeof(float) * 12 * (size_t)nb);
        for (long long k = 0; k < 12 * nb; k++) bf[k] = (float)bm[k];
        free(own);
        rec[209] = (float)nb;
    }
    tb_sh_nowrite = m->alpha < 255;
    if (TB_CPU_DRAW) tb_sh_cpu(m, rec, cs, ps, bf);
    tb_sh_nowrite = 0;
    if (tb_gpu_on && m->shvb && tb_gpu_sh_ready() && 12 * nb <= TB_SHB_CAP) {
        if (tb_shrn == TB_SHR_CAP || tb_gin == TB_GI_CAP || tb_shbn + 12 * nb > TB_SHB_CAP) tb_gpu_flush(0);
        if (nb > 0) {
            uint32_t at = (uint32_t)(tb_shbase + tb_shbn);
            memcpy(&rec[208], &at, 4);
            memcpy(tb_shbones + tb_shbn, bf, sizeof(float) * 12 * (size_t)nb);
            tb_shbn += 12 * nb;
        }
        memcpy(tb_shrecs + (size_t)tb_shrn * TB_SHR_N, rec, sizeof rec);
        tb_gpu_sh_add(m->shvb, cs, ps, 3 * m->n, m->alpha < 255);
        m->shused = tb_gbatch;
    }
    free(bf);
}
// ---- шейдер экрана (1.3): screen_shader("glow") — сейчас же пропустить весь кадр через gpu func (s: screen) ----
// Что нарисовано после (подсказки, меню), эффект не трогает. Запись: ширина 0, высота 1, время 2, настройки 8..15
static void tb_scr_record(int ps, float *r) {
    memset(r, 0, sizeof(float) * TB_SHR_N);
    r[0] = (float)tb_gw; r[1] = (float)tb_gh;
    if (tb_sh_t0 < 0) tb_sh_t0 = (double)tb_time_ms();
    r[2] = (float)(((double)tb_time_ms() - tb_sh_t0) / 1000.0);
    for (int k = 0; k < 8; k++) r[8 + k] = tb_shaders[ps].sv[k];
}
// процессор: копия кадра и глубины (0…1, как у видеокарты), потом каждая точка через функцию шейдера
static void tb_scr_cpu(int ps, const float *rec, const uint32_t *hist) {
    long long n = (long long)tb_gw * tb_gh;
    if (n <= 0) return;
    uint32_t *src = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)n * (hist ? 2 : 1));   // TAA: прошлый кадр — сразу за этим
    float *z = (float *)malloc(sizeof(float) * (size_t)n);
    if (!src || !z) { free(src); free(z); return; }
    memcpy(src, tb_px, sizeof(uint32_t) * (size_t)n);
    if (hist) memcpy(src + n, hist, sizeof(uint32_t) * (size_t)n);
    int zok = tb_zb && tb_zb_n == n && !tb_zclr;
    for (long long i = 0; i < n; i++) z[i] = zok ? (float)(tb_zb[i] / 16777216.0) : 1.0f;
    tb_scrfn fn = (tb_scrfn)tb_shaders[ps].fn;
    float io[48];
    for (long long y = 0; y < tb_gh; y++) for (long long x = 0; x < tb_gw; x++) {
        long long at = y * tb_gw + x;
        uint32_t c = src[at];
        memset(io, 0, sizeof io);
        io[0] = (float)x; io[1] = (float)y; io[2] = rec[0]; io[3] = rec[1];
        float m = tb_hdr_m(c);
        io[4] = ((c >> 16) & 255) / 255.0f * m; io[5] = ((c >> 8) & 255) / 255.0f * m; io[6] = (c & 255) / 255.0f * m; io[7] = 1; io[8] = rec[2];
        for (int k = 0; k < 8; k++) io[9 + k] = rec[8 + k];
        fn(rec, src, 0, io, src, z);
        float a = io[7] < 0 ? 0 : io[7] > 1 ? 1 : io[7];
        if (a <= 0) continue;
        tb_px[at] = tb_hdr_put(c, io + 4, a);
    }
    free(src);
    free(z);
}
TB_API void tb_screen_shader(const char *name) {
    if (!tb_px || !name || !name[0]) return;
    int ps = tb_sh_find(name, 2);
    if (ps < 0) { fprintf(stderr, tb_tr("screen_shader: в программе нет gpu func %s(s: screen ...)\n"), name); return; }
    TB_SCENE();
    float rec[TB_SHR_N];
    tb_scr_record(ps, rec);
    tb_sh_frame = 1;
    tb_hdr_frame = 1;
    if (TB_CPU_DRAW) tb_scr_cpu(ps, rec, 0);
    if (tb_gpu_on && tb_gpu_sh_ready() && tb_gpu_scr_ready()) {
        if (tb_shrn == TB_SHR_CAP || tb_gin == TB_GI_CAP) tb_gpu_flush(0);
        memcpy(tb_shrecs + (size_t)tb_shrn * TB_SHR_N, rec, sizeof rec);
        tb_gpu_scr_add(ps);
    }
}
// конец кадра со своими шейдерами: яркость из кода в альфе — обратно в обычные 0…255 (ярче — обрезается), альфа 255
static void tb_taa_frame(void);
TB_API void tb_hdr_present(void) {
    if (!tb_hdr_frame || !tb_px) { tb_hdr_frame = 0; tb_taa_frame(); return; }
    tb_hdr_frame = 0;
    if (TB_CPU_DRAW) {
        long long n = (long long)tb_gw * tb_gh;
        for (long long i = 0; i < n; i++) {
            uint32_t c = tb_px[i];
            float m = tb_hdr_m(c);
            if (m == 1.0f) continue;
            uint32_t o = 0;
            for (int sh = 0; sh <= 16; sh += 8) { int v = (int)(((c >> sh) & 255) * m + 0.5f); o |= (uint32_t)(v > 255 ? 255 : v) << sh; }
            tb_px[i] = o;
        }
    }
    int ps = tb_sh_find("tb_show", 2);
    if (ps >= 0 && tb_gpu_on && tb_gpu_sh_ready() && tb_gpu_scr_ready()) {
        float rec[TB_SHR_N];
        tb_scr_record(ps, rec);
        if (tb_shrn == TB_SHR_CAP || tb_gin == TB_GI_CAP) tb_gpu_flush(0);
        memcpy(tb_shrecs + (size_t)tb_shrn * TB_SHR_N, rec, sizeof rec);
        tb_gpu_scr_add(ps);
    }
    tb_taa_frame();
}
// ---- TAA в конце кадра: кадр с 3D → смешать с прошлым (шейдер tb_taa из прелюдии), потом новый сдвиг камеры ----
// Выключено: TB_TAA=0, TB_GPU_CHECK=1 (сверка точка в точку), программа без gpu func (нет прелюдии), кадр без 3D
static int tb_taa_ok = -1, tb_taa_k = 0, tb_taa_have = 0;
static long long tb_taa_n = 0, tb_taa_frames = 0;
static double tb_taa_pc[12];                       // прошлая камера: место, вправо, вверх, вперёд
static uint32_t *tb_taa_h = 0;                     // процессор: прошлый кадр после TAA
static float tb_taa_jit[34][2];                    // сдвиги: точки решётки Фибоначчи в порядке «самое пустое место»
static void tb_taa_init(void) {
    const char *e = getenv("TB_TAA");
    tb_taa_ok = !tb_gpu_check && !(e && e[0] == '0');
    double P[34][2]; int used[34] = { 0 };
    for (int i = 0; i < 34; i++) { P[i][0] = (i + 0.5) / 34; P[i][1] = ((i * 21) % 34 + 0.5) / 34; }
    int at = 17;
    for (int k = 0; k < 34; k++) {
        used[at] = 1; tb_taa_jit[k][0] = (float)P[at][0]; tb_taa_jit[k][1] = (float)P[at][1];
        double best = -1; int bi = -1;
        for (int i = 0; i < 34; i++) {
            if (used[i]) continue;
            double m = 1e9;
            for (int j = 0; j <= k; j++) {
                double dx = fabs(P[i][0] - tb_taa_jit[j][0]), dy = fabs(P[i][1] - tb_taa_jit[j][1]);
                if (dx > 0.5) dx = 1 - dx;
                if (dy > 0.5) dy = 1 - dy;
                if (dx * dx + dy * dy < m) m = dx * dx + dy * dy;
            }
            if (m > best + 1e-12) { best = m; bi = i; }
        }
        at = bi;
    }
}
static void tb_taa_frame(void) {
    if (tb_taa_ok < 0) tb_taa_init();
    long long n = (long long)tb_gw * tb_gh;
    int ps = tb_taa_ok && tb_px && n > 0 && tb_mdrawn > 0 ? tb_sh_find("tb_taa", 2) : -1;
    int gpu = ps >= 0 && tb_gpu_on && tb_gpu_sh_ready() && tb_gpu_scr_ready();
    if (ps < 0 || (!gpu && !TB_CPU_DRAW)) { tb_taa_have = 0; tb_jx = tb_jy = 0; return; }
    double cur[12] = { tb_cam[0], tb_cam[1], tb_cam[2], tb_cam[3], tb_cam[4], tb_cam[5], tb_cam[6], tb_cam[7], tb_cam[8], tb_camf[0], tb_camf[1], tb_camf[2] };
    float rec[TB_SHR_N];
    tb_scr_record(ps, rec);
    for (int k = 0; k < 12; k++) { rec[16 + k] = (float)cur[k]; rec[28 + k] = (float)(tb_taa_have ? tb_taa_pc[k] : cur[k]); }
    rec[40] = (float)(tb_gh / 2.0 / tan(30 * 3.14159265358979323846 / 180));
    // доля нового кадра: сразу после начала — всё новое, дальше 1 / (кадров + 1), но не меньше 0.05 (≈ 34 кадра)
    int fresh = !tb_taa_have || tb_taa_n != n;
    if (fresh) tb_taa_frames = 0;
    double a = 1.0 / (double)(tb_taa_frames + 1);
    rec[41] = (float)(a < 0.05 ? 0.05 : a);
    rec[42] = (float)(tb_taa_frames % 34);
    tb_hdr_frame = 0;
    if (TB_CPU_DRAW) {
        if (!tb_taa_h || tb_taa_n != n) { free(tb_taa_h); tb_taa_h = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)n); if (tb_taa_h) memcpy(tb_taa_h, tb_px, sizeof(uint32_t) * (size_t)n); }
        if (tb_taa_h) {
            tb_scr_cpu(ps, rec, tb_taa_h);
            memcpy(tb_taa_h, tb_px, sizeof(uint32_t) * (size_t)n);
        }
    }
    if (gpu) {
        if (tb_shrn == TB_SHR_CAP || tb_gin == TB_GI_CAP) tb_gpu_flush(0);
        memcpy(tb_shrecs + (size_t)tb_shrn * TB_SHR_N, rec, sizeof rec);
        tb_gpu_add(tb_shrn, 1, ps, 0, 0, 0, 0, 8u);   // y0 = 1: после прохода кадр — в буфер прошлого кадра
        tb_shrn++;
    }
    memcpy(tb_taa_pc, cur, sizeof cur);
    tb_taa_have = 1; tb_taa_n = n; tb_taa_frames++;
    tb_taa_k = (tb_taa_k + 1) % 34;
    // точка внутри клетки (p) — центр кадра сдвигается на −(p − 0.5)
    tb_jx = (int)lround(-(tb_taa_jit[tb_taa_k][0] - 0.5) * 256);
    tb_jy = (int)lround(-(tb_taa_jit[tb_taa_k][1] - 0.5) * 256);
}
TB_API void tb_screen_set(const char *name, const char *set, double v) {
    int ps = tb_sh_find(name, 2);
    if (ps < 0) { fprintf(stderr, tb_tr("screen_set: в программе нет gpu func %s(s: screen ...)\n"), name); return; }
    for (int k = 0; k < tb_shaders[ps].nsets; k++)
        if (strcmp(tb_shaders[ps].sets[k], set) == 0) { tb_shaders[ps].sv[k] = (float)v; return; }
    fprintf(stderr, tb_tr("screen_set: у шейдера %s нет настройки %s\n"), name, set);
}
static int tb_key_at(int k) { int d = tb_keys[k] || tb_ktap[k]; tb_ktap[k] = 0; return d; }
TB_API int tb_key_down(const char *name) {
    static const struct { const char *n; int k; } names[] = {
        {"left", TB_K_LEFT}, {"right", TB_K_RIGHT}, {"up", TB_K_UP}, {"down", TB_K_DOWN}, {"space", TB_K_SPACE},
        {"enter", TB_K_ENTER}, {"escape", TB_K_ESC}, {"backspace", TB_K_BACK}, {"tab", TB_K_TAB}, {"shift", TB_K_SHIFT},
#ifdef __APPLE__
        {"cmd", TB_K_CMD},        // Command на Mac
#else
        {"cmd", TB_K_CTRL},       // на Linux и Windows вместо Command — Ctrl: одна программа для всех
#endif
        {"ctrl", TB_K_CTRL}, {"alt", TB_K_ALT}, {"delete", TB_K_DEL}, {"home", TB_K_HOME}, {"end", TB_K_END},
        {"pageup", TB_K_PGUP}, {"pagedown", TB_K_PGDN},
        {"f1", TB_K_F1}, {"f2", TB_K_F1 + 1}, {"f3", TB_K_F1 + 2}, {"f4", TB_K_F1 + 3}, {"f5", TB_K_F1 + 4}, {"f6", TB_K_F1 + 5},
        {"f7", TB_K_F1 + 6}, {"f8", TB_K_F1 + 7}, {"f9", TB_K_F1 + 8}, {"f10", TB_K_F1 + 9}, {"f11", TB_K_F1 + 10}, {"f12", TB_K_F1 + 11} };
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) if (strcmp(name, names[i].n) == 0) return tb_key_at(names[i].k);
    if (name[0] && !name[1]) {
        int ch = (unsigned char)name[0];
        if (ch >= 'a' && ch <= 'z') ch -= 32;
        return tb_key_at(ch);
    }
    return 0;
}
TB_API long long tb_mouse_x(void) { return tb_mx; }
TB_API long long tb_mouse_y(void) { return tb_my; }
TB_API int tb_mouse_down(void) { int d = tb_mdown || tb_mtap; tb_mtap = 0; return d; }
TB_API long long tb_mouse_wheel(void) { int w = tb_wheel; tb_wheel = 0; return w; }
TB_API int tb_mouse_back(void) { int d = tb_mside[0] || tb_mside_tap[0]; tb_mside_tap[0] = 0; return d; }
TB_API int tb_mouse_forward(void) { int d = tb_mside[1] || tb_mside_tap[1]; tb_mside_tap[1] = 0; return d; }
TB_API int tb_mouse_right(void) { int d = tb_mside[2] || tb_mside_tap[2]; tb_mside_tap[2] = 0; return d; }
TB_API int tb_mouse_middle(void) { int d = tb_mside[3] || tb_mside_tap[3]; tb_mside_tap[3] = 0; return d; }
// ---------- геймпад: pad_count(), pad_down(n, "a"), pad_axis(n, "lx") ----------
// Кнопки: a b x y l1 r1 l2 r2 l3 r3 start select home up down left right.
// Оси (от -1 до 1, курки от 0 до 1): lx ly rx ry l2 r2. Вниз и вправо — плюс. n — номер геймпада с 0.
// Mac — GameController, Windows — XInput, Linux — /dev/input/js*. В ядре без ОС геймпадов нет.
enum { TB_PB_A, TB_PB_B, TB_PB_X, TB_PB_Y, TB_PB_L1, TB_PB_R1, TB_PB_L2, TB_PB_R2, TB_PB_L3, TB_PB_R3,
       TB_PB_START, TB_PB_SELECT, TB_PB_HOME, TB_PB_UP, TB_PB_DOWN, TB_PB_LEFT, TB_PB_RIGHT, TB_PB_N };
enum { TB_PA_LX, TB_PA_LY, TB_PA_RX, TB_PA_RY, TB_PA_L2, TB_PA_R2, TB_PA_N };
#define TB_PADS 4
typedef struct { int on; int b[TB_PB_N]; double a[TB_PA_N]; } tb_pad;
TB_API tb_pad tb_pads[TB_PADS];
TB_API long long tb_pad_t = -1000;   // когда опрашивали (мс): не чаще раза в 4 мс
#if defined(TB_BARE)
TB_API void tb_pad_poll(void) {}
#elif defined(__APPLE__)
TB_API void tb_pad_poll(void) {
    static int tried = 0;
    if (!tried) { tried = 1; dlopen("/System/Library/Frameworks/GameController.framework/GameController", RTLD_LAZY); }
    id cls = TB_CLS("GCController");
    for (int p = 0; p < TB_PADS; p++) tb_pads[p].on = 0;
    if (!cls) return;
    id all = TB_MSG(id, cls, "controllers");
    unsigned long n = all ? TB_MSG(unsigned long, all, "count") : 0;
    for (unsigned long i = 0; i < n && i < TB_PADS; i++) {
        id c = TB_MSG1(id, all, "objectAtIndex:", unsigned long, i);
        id g = TB_MSG(id, c, "extendedGamepad");
        if (!g) continue;
        tb_pad *p = &tb_pads[i];
        p->on = 1;
        static const char *bn[TB_PB_N] = { "buttonA", "buttonB", "buttonX", "buttonY", "leftShoulder", "rightShoulder",
            "leftTrigger", "rightTrigger", "leftThumbstickButton", "rightThumbstickButton", "buttonMenu", "buttonOptions", "buttonHome", 0, 0, 0, 0 };
        for (int k = 0; k < TB_PB_N; k++) {
            if (!bn[k]) continue;
            if (!class_respondsToSelector(object_getClass(g), sel_getUid(bn[k]))) { p->b[k] = 0; continue; }
            id el = TB_MSG(id, g, bn[k]);
            p->b[k] = el ? (int)TB_MSG(BOOL, el, "isPressed") : 0;
        }
        id dp = TB_MSG(id, g, "dpad");
        p->b[TB_PB_UP] = (int)TB_MSG(BOOL, TB_MSG(id, dp, "up"), "isPressed");
        p->b[TB_PB_DOWN] = (int)TB_MSG(BOOL, TB_MSG(id, dp, "down"), "isPressed");
        p->b[TB_PB_LEFT] = (int)TB_MSG(BOOL, TB_MSG(id, dp, "left"), "isPressed");
        p->b[TB_PB_RIGHT] = (int)TB_MSG(BOOL, TB_MSG(id, dp, "right"), "isPressed");
        id ls = TB_MSG(id, g, "leftThumbstick"), rs = TB_MSG(id, g, "rightThumbstick");
        p->a[TB_PA_LX] = TB_MSG(float, TB_MSG(id, ls, "xAxis"), "value");
        p->a[TB_PA_LY] = -TB_MSG(float, TB_MSG(id, ls, "yAxis"), "value");   // у Apple вверх — плюс
        p->a[TB_PA_RX] = TB_MSG(float, TB_MSG(id, rs, "xAxis"), "value");
        p->a[TB_PA_RY] = -TB_MSG(float, TB_MSG(id, rs, "yAxis"), "value");
        p->a[TB_PA_L2] = TB_MSG(float, TB_MSG(id, g, "leftTrigger"), "value");
        p->a[TB_PA_R2] = TB_MSG(float, TB_MSG(id, g, "rightTrigger"), "value");
    }
}
#elif defined(_WIN32)
typedef struct { unsigned short buttons; unsigned char lt, rt; short lx, ly, rx, ry; } tb_xpad;
typedef struct { unsigned long packet; tb_xpad pad; } tb_xstate;
TB_API void tb_pad_poll(void) {
    static unsigned long (__stdcall *get)(unsigned long, tb_xstate *) = 0;
    static int tried = 0;
    if (!tried) {
        tried = 1;
        HMODULE h = LoadLibraryA("xinput1_4.dll");
        if (!h) h = LoadLibraryA("xinput9_1_0.dll");
        if (h) get = (unsigned long (__stdcall *)(unsigned long, tb_xstate *))GetProcAddress(h, "XInputGetState");
    }
    for (int i = 0; i < TB_PADS; i++) {
        tb_pad *p = &tb_pads[i];
        tb_xstate st; memset(&st, 0, sizeof st);
        p->on = get && get((unsigned long)i, &st) == 0;
        if (!p->on) continue;
        unsigned short w = st.pad.buttons;
        static const unsigned short bit[TB_PB_N] = { 0x1000, 0x2000, 0x4000, 0x8000, 0x0100, 0x0200, 0, 0, 0x0040, 0x0080, 0x0010, 0x0020, 0, 0x0001, 0x0002, 0x0004, 0x0008 };
        for (int k = 0; k < TB_PB_N; k++) p->b[k] = bit[k] ? (w & bit[k]) != 0 : 0;
        p->b[TB_PB_L2] = st.pad.lt > 30; p->b[TB_PB_R2] = st.pad.rt > 30;
        p->a[TB_PA_LX] = st.pad.lx / 32767.0; p->a[TB_PA_LY] = -st.pad.ly / 32767.0;
        p->a[TB_PA_RX] = st.pad.rx / 32767.0; p->a[TB_PA_RY] = -st.pad.ry / 32767.0;
        p->a[TB_PA_L2] = st.pad.lt / 255.0; p->a[TB_PA_R2] = st.pad.rt / 255.0;
    }
}
#else
#include <fcntl.h>
TB_API int tb_pad_fd[TB_PADS] = { -1, -1, -1, -1 };
TB_API long long tb_pad_look = -100000;
TB_API void tb_pad_poll(void) {
    // новые геймпады ищем раз в 2 секунды
    long long now = tb_time_ms();
    if (now - tb_pad_look > 2000) {
        tb_pad_look = now;
        for (int i = 0; i < TB_PADS; i++) if (tb_pad_fd[i] < 0) {
            char path[32]; snprintf(path, sizeof path, "/dev/input/js%d", i);
            tb_pad_fd[i] = open(path, O_RDONLY | O_NONBLOCK);
            if (tb_pad_fd[i] >= 0) memset(&tb_pads[i], 0, sizeof tb_pads[i]);
        }
    }
    // раскладка xpad (Xbox и большинство совместимых): кнопки 0 A, 1 B, 2 X, 3 Y, 4 LB, 5 RB, 6 back, 7 start, 8 home, 9 L3, 10 R3;
    // оси 0 lx, 1 ly, 2 lt, 3 rx, 4 ry, 5 rt, 6 крестовина x, 7 крестовина y
    static const int bmap[11] = { TB_PB_A, TB_PB_B, TB_PB_X, TB_PB_Y, TB_PB_L1, TB_PB_R1, TB_PB_SELECT, TB_PB_START, TB_PB_HOME, TB_PB_L3, TB_PB_R3 };
    for (int i = 0; i < TB_PADS; i++) {
        tb_pad *p = &tb_pads[i];
        p->on = tb_pad_fd[i] >= 0;
        if (!p->on) continue;
        struct { unsigned int time; short value; unsigned char type, number; } e;
        long long got;
        while ((got = read(tb_pad_fd[i], &e, sizeof e)) == (long long)sizeof e) {
            int t = e.type & 0x7f;
            if (t == 1 && e.number < 11) p->b[bmap[e.number]] = e.value != 0;
            else if (t == 2) {
                double v = e.value / 32767.0;
                if (v < -1) v = -1;
                switch (e.number) {
                case 0: p->a[TB_PA_LX] = v; break;
                case 1: p->a[TB_PA_LY] = v; break;
                case 2: p->a[TB_PA_L2] = (v + 1) / 2; p->b[TB_PB_L2] = v > -0.75; break;
                case 3: p->a[TB_PA_RX] = v; break;
                case 4: p->a[TB_PA_RY] = v; break;
                case 5: p->a[TB_PA_R2] = (v + 1) / 2; p->b[TB_PB_R2] = v > -0.75; break;
                case 6: p->b[TB_PB_LEFT] = e.value < -8000; p->b[TB_PB_RIGHT] = e.value > 8000; break;
                case 7: p->b[TB_PB_UP] = e.value < -8000; p->b[TB_PB_DOWN] = e.value > 8000; break;
                }
            }
        }
        if (got < 0 && errno != EAGAIN && errno != EWOULDBLOCK) { close(tb_pad_fd[i]); tb_pad_fd[i] = -1; p->on = 0; }   // выдернули
    }
}
#endif
TB_API void tb_pad_fresh(void) {
#ifndef TB_BARE
    long long now = tb_time_ms();
    if (now - tb_pad_t < 4) return;
    tb_pad_t = now;
#endif
    tb_pad_poll();
}
TB_API long long tb_pad_count(void) {
    tb_pad_fresh();
    long long n = 0;
    for (int i = 0; i < TB_PADS; i++) if (tb_pads[i].on) n = i + 1;
    return n;
}
TB_API int tb_pad_down(long long n, const char *name) {
    static const char *names[TB_PB_N] = { "a", "b", "x", "y", "l1", "r1", "l2", "r2", "l3", "r3", "start", "select", "home", "up", "down", "left", "right" };
    tb_pad_fresh();
    if (n < 0 || n >= TB_PADS || !tb_pads[n].on) return 0;
    for (int k = 0; k < TB_PB_N; k++) if (strcmp(name, names[k]) == 0) return tb_pads[n].b[k];
    return 0;
}
TB_API double tb_pad_axis(long long n, const char *name) {
    static const char *names[TB_PA_N] = { "lx", "ly", "rx", "ry", "l2", "r2" };
    tb_pad_fresh();
    if (n < 0 || n >= TB_PADS || !tb_pads[n].on) return 0;
    for (int k = 0; k < TB_PA_N; k++) if (strcmp(name, names[k]) == 0) {
        double v = tb_pads[n].a[k];
        if (k < TB_PA_L2 && v > -0.12 && v < 0.12) v = 0;   // мёртвая зона: стик в покое не дрожит
        return v;
    }
    return 0;
}
TB_API const char *tb_typed_text(void) {
    char *s = tb_tmem((size_t)tb_ntyped + 1);
    memcpy(s, tb_typed, (size_t)tb_ntyped);
    s[tb_ntyped] = 0;
    tb_ntyped = 0;
    return s;
}
// буфер обмена системы: текст, который копируют и вставляют между программами (Cmd/Ctrl+C, V)
TB_API const char *tb_clipboard_get(void) {
    char *got = tb_gfx_clip_get();   // malloc или 0
    size_t n = got ? strlen(got) : 0;
    char *s = tb_tmem(n + 1);
    if (n) memcpy(s, got, n);
    s[n] = 0;
    free(got);
    return s;
}
TB_API void tb_clipboard_set(const char *s) { tb_gfx_clip_set(s ? s : ""); }
// вид стрелки мыши над окном
TB_API void tb_set_cursor(const char *name, int line) {
    static const char *names[] = { "arrow", "hand", "text", "move", "resize_x", "resize_y", "wait", "none" };
    for (int i = 0; i < 8; i++)
        if (strcmp(name, names[i]) == 0) { tb_cursor_prog = i; if (tb_px) { if (!tb_mlock) tb_gfx_cursor(i); } else tb_cursor_want = i; return; }
    char buf[200];
    snprintf(buf, sizeof buf, "set_cursor: нет курсора «%s»; есть arrow, hand, text, move, resize_x, resize_y, wait, none", name);
    tb_crash(line, buf);
}
#ifdef TB_BARE
// в ядре без ОС своей libc нет: две маленькие замены для menu_add
static const char *tb_strchr0(const char *s, int c) { for (; *s; s++) if (*s == (char)c) return s; return 0; }
static char *tb_strdup0(const char *s) { size_t n = strlen(s) + 1; char *d = malloc(n); if (d) memcpy(d, s, n); return d; }
#define strchr tb_strchr0
#define strdup tb_strdup0
#endif
// меню системы (1.3): menu_add("Файл/Сохранить", "cmd+s"), выбранный пункт — menu_pick()
TB_API char *tb_menu_path[TB_MENU_MAX];
TB_API void tb_menu_add(const char *path, const char *keys, int line) {
    if (!tb_px) tb_crash(line, "menu_add: сначала открой окно (window_open)");
    const char *sl = strchr(path, '/');
    if (!sl || sl == path || !sl[1]) tb_crash(line, "menu_add: пункт пишется как \"Меню/Пункт\", например \"Файл/Сохранить\"");
    if (tb_menu_n >= TB_MENU_MAX) tb_crash(line, "menu_add: больше 256 пунктов меню не бывает");
    size_t tl = (size_t)(sl - path);
    char top[200], key[32] = "";
    if (tl >= sizeof top) tl = sizeof top - 1;
    memcpy(top, path, tl); top[tl] = 0;
    // клавиши: "cmd+shift+s" — cmd (Command на Mac, Ctrl на Windows), shift, alt, ctrl и одна клавиша в конце
    int mods = 0;
    const char *p = keys;
    while (*p) {
        const char *e = strchr(p, '+');
        if (e == p) e = 0;   // сама клавиша «+»
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n == 3 && strncmp(p, "cmd", 3) == 0) mods |= 1;
        else if (n == 5 && strncmp(p, "shift", 5) == 0) mods |= 2;
        else if (n == 3 && strncmp(p, "alt", 3) == 0) mods |= 4;
        else if (n == 4 && strncmp(p, "ctrl", 4) == 0) mods |= 8;
        else { if (n >= sizeof key) n = sizeof key - 1; memcpy(key, p, n); key[n] = 0; }
        if (!e) break;
        p = e + 1;
    }
    if (key[0] && key[1]) {
        char buf[200];
        snprintf(buf, sizeof buf, "menu_add: клавиша «%s» — нужна одна буква, цифра или знак, например \"cmd+s\"", key);
        tb_crash(line, buf);
    }
    if (key[0] && !mods) mods = 1;
    int n = tb_menu_n++;
    tb_menu_path[n] = strdup(path);
    tb_gfx_menu_add(n, top, sl + 1, key, mods);
}
TB_API const char *tb_menu_pick(void) {
    if (!tb_menu_hit) return "";
    int i = tb_menu_hit - 1;
    tb_menu_hit = 0;
    size_t n = strlen(tb_menu_path[i]);
    char *s = tb_tmem(n + 1);
    memcpy(s, tb_menu_path[i], n + 1);
    return s;
}
TB_API int tb_menu_native(void) { return tb_gfx_menu_native(); }
// text_keys(): команды системы с прошлого раза через пробел ("moveWordLeft: deleteBackward:")
TB_API const char *tb_text_keys(void) {
    char *s = tb_tmem(tb_ntkeys + 1);
    memcpy(s, tb_tkeys, tb_ntkeys);
    s[tb_ntkeys] = 0;
    tb_ntkeys = 0;
    return s;
}
TB_API int tb_text_keys_native(void) { return tb_tkeys_on; }
#endif
// ---------- для файла .ll (TB_LL): библиотека видна снаружи через tb_x_* ----------
// Сама библиотека — static: так её лучше встраивать. Эти обёртки — её «дверь» для LLVM.
// Без clang (llvm-link + opt + llc) библиотека заранее лежит в файле .bc, а программа
// целиком в .ll: показ значений, конструкторы и main тоже пишутся в .ll.
#if defined(TB_SND) && !defined(TB_BARE)
// ---------- звук: load_sound, play_sound, play_sound_at, listener ... ----------
// Микшер: 48 000 кадров в секунду, стерео, числа float, блоки по 10 мс.
// Голос = звук + громкость + высота (+ место в мире для 3D). В 3D: громкость падает с
// расстоянием, сторона (лево/право) слышна по громкости И по задержке между ушами (как у
// настоящей головы), дальнее ухо и звук сзади глуше (тень головы), воздух глушит высокие
// у далёких звуков, а движение даёт эффект Доплера. Громкость и место меняются плавно
// внутри блока — без щелчков. На выходе ограничитель: сколько звуков ни играй, не трещит.
// Куда идёт звук: Mac — AudioQueue, Linux — ALSA, Windows — waveOut (библиотеки грузятся при
// запуске; нет их — тишина, программа работает). TB_SOUND_FILE=путь.wav — в файл (проверки),
// TB_SOUND=0 — никуда (время идёт, звуки «играют» молча).
#ifndef _WIN32
#include <dlfcn.h>
#endif
#define TB_SR 48000
#define TB_SBLOCK 480
#define TB_NVOICE 64
typedef struct { float *d; long long n; int ch; double rate; int temp; } tb_snd;
typedef struct {
    int on, gen, snd, loop, is3d, fresh, stop;
    double pos, pitch, vol, x, y, z;
    float gl, gr, lpl, lpr;
    double dl, dr, lastd, dop;
} tb_voice;
static tb_snd *tb_snds;
static int tb_nsnd;
static tb_voice tb_voices[TB_NVOICE];
static pthread_mutex_t tb_slock = PTHREAD_MUTEX_INITIALIZER;
// слушатель: где он, вектор «вправо», вектор «вперёд» (как у camera)
static double tb_lis[9] = { 0, 0, 0, 1, 0, 0, 0, 0, 1 };
static double tb_master = 1;
static float tb_mg = 1, tb_lim = 1;
static int tb_snd_started;

TB_INL float tb_sget(const tb_snd *s, long long i, int c, int loop) {
    if (i < 0 || i >= s->n) {
        if (!loop || s->n == 0) return 0;
        i %= s->n;
        if (i < 0) i += s->n;
    }
    return s->d[i * s->ch + (c < s->ch ? c : 0)];
}
// точка между кадрами звука: кривая Эрмита по 4 соседям (чище, чем прямая между двумя)
TB_INL float tb_sread(const tb_snd *s, double p, int c, int loop) {
    double fl = floor(p);
    long long i = (long long)fl;
    float t = (float)(p - fl);
    float a = tb_sget(s, i - 1, c, loop), b = tb_sget(s, i, c, loop), cc = tb_sget(s, i + 1, c, loop), d = tb_sget(s, i + 2, c, loop);
    float c1 = 0.5f * (cc - a), c2 = a - 2.5f * b + 2 * cc - 0.5f * d, c3 = 0.5f * (d - a) + 1.5f * (b - cc);
    return ((c3 * t + c2) * t + c1) * t + b;
}
TB_INL float tb_smono(const tb_snd *s, double p, int loop) {
    if (s->ch > 1) return 0.5f * (tb_sread(s, p, 0, loop) + tb_sread(s, p, 1, loop));
    return tb_sread(s, p, 0, loop);
}
// голос кончился: временный звук (play_tone) больше не нужен
static void tb_voice_end(tb_voice *v) {
    v->on = 0;
    tb_snd *s = &tb_snds[v->snd];
    if (s->temp && s->d) { free(s->d); s->d = 0; s->n = 0; }
}
// куда и как громко слышен 3D-голос: громкость ушей, задержка ушей, фильтры, Доплер
static void tb_voice_3d(tb_voice *v, float *tl, float *tr, double *tdl, double *tdr, float *fl, float *fr) {
    double dx = v->x - tb_lis[0], dy = v->y - tb_lis[1], dz = v->z - tb_lis[2];
    double d = sqrt(dx * dx + dy * dy + dz * dz);
    double side = 0, front = 1;
    if (d > 1e-9) {
        side = (dx * tb_lis[3] + dy * tb_lis[4] + dz * tb_lis[5]) / d;
        front = (dx * tb_lis[6] + dy * tb_lis[7] + dz * tb_lis[8]) / d;
    }
    if (d < 0.25) { side *= d / 0.25; front = 1; }   // звук «в голове» — по центру
    double g = d <= 1 ? 1 : 1 / d;                    // громкость падает с расстоянием
    double a = (side + 1) * 0.7853981633974483;      // стороны с равной мощностью
    *tl = (float)(v->vol * g * cos(a) * 1.4142135623730951);
    *tr = (float)(v->vol * g * sin(a) * 1.4142135623730951);
    double itd = 0.00066 * TB_SR * fabs(side);        // до 0,66 мс между ушами
    *tdl = side > 0 ? itd : 0;
    *tdr = side < 0 ? itd : 0;
    double fc = 20000 / (1 + d * 0.03);               // воздух: далёкие звуки глуше
    if (front < 0) fc *= 1 - 0.35 * -front;           // сзади глуше
    double fs = fc * (1 - 0.65 * fabs(side));         // дальнее ухо в тени головы
    double cl = side > 0 ? fs : fc, cr = side < 0 ? fs : fc;
    *fl = (float)(1 - exp(-6.283185307179586 * cl / TB_SR));
    *fr = (float)(1 - exp(-6.283185307179586 * cr / TB_SR));
    // Доплер: как быстро звук приближается (расстояние за блок 10 мс), звук летит 343 ед/с
    double want = 1;
    if (!v->fresh) {
        double sp = (d - v->lastd) * TB_SR / TB_SBLOCK;
        if (fabs(sp) < 686) want = 343 / (343 + sp);   // быстрее — это прыжок, не движение
        if (want < 0.5) want = 0.5;
        if (want > 2) want = 2;
    }
    v->dop = v->fresh ? 1 : v->dop * 0.8 + want * 0.2;
    v->lastd = d;
}
// смешать n кадров всех голосов в out (стерео, по очереди лево-право)
static void tb_snd_mix(float *out, int n) {
    memset(out, 0, sizeof(float) * 2 * (size_t)n);
    pthread_mutex_lock(&tb_slock);
    for (int k = 0; k < TB_NVOICE; k++) {
        tb_voice *v = &tb_voices[k];
        if (!v->on) continue;
        tb_snd *s = &tb_snds[v->snd];
        if (!s->d || s->n == 0) { tb_voice_end(v); continue; }
        float tl = (float)v->vol, tr = (float)v->vol, al = 1, ar = 1;
        double tdl = 0, tdr = 0;
        if (v->is3d) tb_voice_3d(v, &tl, &tr, &tdl, &tdr, &al, &ar);
        if (v->stop) { tl = 0; tr = 0; }
        if (v->fresh) { v->gl = tl; v->gr = tr; v->dl = tdl; v->dr = tdr; v->fresh = 0; }
        double step = s->rate / TB_SR * v->pitch * (v->is3d ? v->dop : 1);
        float gl = v->gl, gr = v->gr, dgl = (tl - gl) / n, dgr = (tr - gr) / n;
        double dl = v->dl, dr = v->dr, ddl = (tdl - dl) / n, ddr = (tdr - dr) / n;
        int done = 0;
        for (int i = 0; i < n; i++) {
            float l, r;
            if (v->is3d) {
                l = tb_smono(s, v->pos - dl * step, v->loop);
                r = tb_smono(s, v->pos - dr * step, v->loop);
                v->lpl += al * (l - v->lpl);
                v->lpr += ar * (r - v->lpr);
                l = v->lpl;
                r = v->lpr;
            } else if (s->ch > 1) {
                l = tb_sread(s, v->pos, 0, v->loop);
                r = tb_sread(s, v->pos, 1, v->loop);
            } else {
                l = r = tb_sread(s, v->pos, 0, v->loop);
            }
            out[2 * i] += l * gl;
            out[2 * i + 1] += r * gr;
            gl += dgl; gr += dgr; dl += ddl; dr += ddr;
            v->pos += step;
            if (v->pos >= (double)s->n) {
                if (v->loop) v->pos -= (double)s->n;
                else { done = 1; break; }
            }
        }
        v->gl = tl; v->gr = tr; v->dl = tdl; v->dr = tdr;
        if (done || v->stop) tb_voice_end(v);
    }
    float mt = (float)tb_master;
    pthread_mutex_unlock(&tb_slock);
    // общая громкость (плавно) и ограничитель: громко — сразу тише, потом медленно назад
    float dm = (mt - tb_mg) / n;
    for (int i = 0; i < n; i++) {
        tb_mg += dm;
        float l = out[2 * i] * tb_mg, r = out[2 * i + 1] * tb_mg;
        float pk = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r);
        if (pk * tb_lim > 0.98f) tb_lim = 0.98f / pk;
        else tb_lim += (1 - tb_lim) * 0.0002f;
        l *= tb_lim; r *= tb_lim;
        out[2 * i] = l > 1 ? 1 : l < -1 ? -1 : l;
        out[2 * i + 1] = r > 1 ? 1 : r < -1 ? -1 : r;
    }
}
static long long tb_snd_now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}
// без устройства: время идёт как настоящее, звук — в файл (TB_SOUND_FILE) или никуда
static void tb_snd_paced(FILE *f) {
    float buf[TB_SBLOCK * 2];
    short pcm[TB_SBLOCK * 2];
    unsigned long long bytes = 0;
    long long next = tb_snd_now_us();
    for (;;) {
        tb_snd_mix(buf, TB_SBLOCK);
        if (f) {
            for (int i = 0; i < TB_SBLOCK * 2; i++) pcm[i] = (short)lrintf(buf[i] * 32767);
            fwrite(pcm, sizeof pcm, 1, f);
            bytes += sizeof pcm;
            // заголовок WAV сразу верный: программа может закончиться когда угодно
            unsigned int riff = (unsigned int)(36 + bytes), data = (unsigned int)bytes;
            fseek(f, 4, SEEK_SET); fwrite(&riff, 4, 1, f);
            fseek(f, 40, SEEK_SET); fwrite(&data, 4, 1, f);
            fseek(f, 0, SEEK_END);
            fflush(f);
        }
        next += 1000000LL * TB_SBLOCK / TB_SR;
        long long wait = next - tb_snd_now_us();
        if (wait > 0) usleep((useconds_t)wait);
        else if (wait < -200000) next = tb_snd_now_us();   // программа стояла (отладчик) — не догонять
    }
}
static FILE *tb_wav_open(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    unsigned char h[44] = { 'R','I','F','F', 36,0,0,0, 'W','A','V','E', 'f','m','t',' ', 16,0,0,0, 1,0, 2,0,
        0x80,0xBB,0,0, 0x00,0xEE,0x02,0, 4,0, 16,0, 'd','a','t','a', 0,0,0,0 };
    fwrite(h, 44, 1, f);
    fflush(f);
    return f;
}
#if defined(__APPLE__)
// ---------- Mac: AudioQueue (сама зовёт нас за следующей порцией) ----------
typedef struct { double rate; uint32_t id, flags, bpp, fpp, bpf, ch, bits, res; } tb_asbd;
typedef struct { uint32_t cap; void *data; uint32_t size; void *user; uint32_t pcap; void *pdesc; uint32_t pcount; } tb_aqbuf;
typedef int32_t (*tb_aq_enq_t)(void *, tb_aqbuf *, uint32_t, const void *);
static tb_aq_enq_t tb_aq_enq;
static void tb_aq_cb(void *user, void *q, tb_aqbuf *b) {
    (void)user;
    tb_snd_mix((float *)b->data, TB_SBLOCK);
    b->size = TB_SBLOCK * 8;
    tb_aq_enq(q, b, 0, 0);
}
static int tb_snd_device(void) {
    void *lib = dlopen("/System/Library/Frameworks/AudioToolbox.framework/AudioToolbox", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return 0;
    int32_t (*nout)(const tb_asbd *, void (*)(void *, void *, tb_aqbuf *), void *, void *, void *, uint32_t, void **) =
        (int32_t (*)(const tb_asbd *, void (*)(void *, void *, tb_aqbuf *), void *, void *, void *, uint32_t, void **))dlsym(lib, "AudioQueueNewOutput");
    int32_t (*alloc)(void *, uint32_t, tb_aqbuf **) = (int32_t (*)(void *, uint32_t, tb_aqbuf **))dlsym(lib, "AudioQueueAllocateBuffer");
    int32_t (*start)(void *, const void *) = (int32_t (*)(void *, const void *))dlsym(lib, "AudioQueueStart");
    tb_aq_enq = (tb_aq_enq_t)dlsym(lib, "AudioQueueEnqueueBuffer");
    if (!nout || !alloc || !start || !tb_aq_enq) return 0;
    tb_asbd f = { TB_SR, 0x6C70636D, 1 | 8, 8, 1, 8, 2, 32, 0 };   // 'lpcm', float, без дыр
    void *q = 0;
    // очередь без своего цикла событий: AudioQueue зовёт tb_aq_cb из своего потока
    if (nout(&f, tb_aq_cb, 0, 0, 0, 0, &q) != 0 || !q) return 0;
    for (int i = 0; i < 3; i++) {
        tb_aqbuf *b = 0;
        if (alloc(q, TB_SBLOCK * 8, &b) != 0 || !b) return 0;
        tb_aq_cb(0, q, b);
    }
    return start(q, 0) == 0;
}
#elif defined(_WIN32)
// ---------- Windows: waveOut (кольцо из 6 порций) ----------
#if !defined(_WIN64)
#define TB_WINAPI __stdcall
#else
#define TB_WINAPI
#endif
#pragma pack(push, 1)
typedef struct { uint16_t tag, ch; uint32_t rate, bps; uint16_t align, bits, cb; } tb_wfx;
#pragma pack(pop)
typedef struct tb_whdr { char *data; uint32_t len, rec; uintptr_t user; uint32_t flags, loops; struct tb_whdr *next; uintptr_t res; } tb_whdr;
static void *tb_snd_win(void *arg) {
    (void)arg;
    HMODULE lib = LoadLibraryA("winmm.dll");
    uint32_t (TB_WINAPI *wopen)(void **, uint32_t, const tb_wfx *, uintptr_t, uintptr_t, uint32_t) = 0;
    uint32_t (TB_WINAPI *wprep)(void *, tb_whdr *, uint32_t) = 0;
    uint32_t (TB_WINAPI *wwrite)(void *, tb_whdr *, uint32_t) = 0;
    if (lib) {
        wopen = (uint32_t (TB_WINAPI *)(void **, uint32_t, const tb_wfx *, uintptr_t, uintptr_t, uint32_t))(void *)GetProcAddress(lib, "waveOutOpen");
        wprep = (uint32_t (TB_WINAPI *)(void *, tb_whdr *, uint32_t))(void *)GetProcAddress(lib, "waveOutPrepareHeader");
        wwrite = (uint32_t (TB_WINAPI *)(void *, tb_whdr *, uint32_t))(void *)GetProcAddress(lib, "waveOutWrite");
    }
    void *h = 0;
    tb_wfx f = { 3, 2, TB_SR, TB_SR * 8, 8, 32, 0 };   // 3 = числа float
    if (!wopen || !wprep || !wwrite || wopen(&h, 0xFFFFFFFFu, &f, 0, 0, 0) != 0) { tb_snd_paced(0); return 0; }
    static float bufs[6][TB_SBLOCK * 2];
    static tb_whdr hd[6];
    for (int i = 0; i < 6; i++) {
        hd[i].data = (char *)bufs[i];
        hd[i].len = sizeof bufs[i];
        wprep(h, &hd[i], sizeof hd[i]);
        tb_snd_mix(bufs[i], TB_SBLOCK);
        wwrite(h, &hd[i], sizeof hd[i]);
    }
    for (int i = 0;; i = (i + 1) % 6) {
        while (!(hd[i].flags & 1)) Sleep(1);   // 1 = эту порцию уже сыграли
        tb_snd_mix(bufs[i], TB_SBLOCK);
        wwrite(h, &hd[i], sizeof hd[i]);
    }
    return 0;
}
static int tb_snd_device(void) {
    pthread_t t;
    return pthread_create(&t, 0, tb_snd_win, 0) == 0;
}
#else
// ---------- Linux: ALSA (запись ждёт, пока устройство примет — она и задаёт темп) ----------
static void *tb_snd_alsa(void *arg) {
    (void)arg;
    void *lib = dlopen("libasound.so.2", RTLD_NOW | RTLD_LOCAL);
    int (*popen_)(void **, const char *, int, int) = 0;
    int (*setp)(void *, int, int, unsigned, unsigned, int, unsigned) = 0;
    long (*writei)(void *, const void *, unsigned long) = 0;
    int (*recover)(void *, int, int) = 0;
    if (lib) {
        popen_ = (int (*)(void **, const char *, int, int))dlsym(lib, "snd_pcm_open");
        setp = (int (*)(void *, int, int, unsigned, unsigned, int, unsigned))dlsym(lib, "snd_pcm_set_params");
        writei = (long (*)(void *, const void *, unsigned long))dlsym(lib, "snd_pcm_writei");
        recover = (int (*)(void *, int, int))dlsym(lib, "snd_pcm_recover");
    }
    void *pcm = 0;
    // 14 = float little-endian, 3 = кадры подряд, задержка 40 мс
    if (!popen_ || !setp || !writei || !recover || popen_(&pcm, "default", 0, 0) < 0 || setp(pcm, 14, 3, 2, TB_SR, 1, 40000) < 0) {
        tb_snd_paced(0);
        return 0;
    }
    float buf[TB_SBLOCK * 2];
    for (;;) {
        tb_snd_mix(buf, TB_SBLOCK);
        long r = writei(pcm, buf, TB_SBLOCK);
        if (r < 0 && recover(pcm, (int)r, 1) < 0) { tb_snd_paced(0); return 0; }
    }
}
static int tb_snd_device(void) {
    pthread_t t;
    return pthread_create(&t, 0, tb_snd_alsa, 0) == 0;
}
#endif
static void *tb_snd_paced_run(void *arg) { tb_snd_paced((FILE *)arg); return 0; }
// первый звук: включить вывод (один раз)
static void tb_snd_start(void) {
    if (tb_snd_started) return;
    tb_snd_started = 1;
    const char *file = getenv("TB_SOUND_FILE"), *off = getenv("TB_SOUND");
    pthread_t t;
    if (file && *file) {
        FILE *f = tb_wav_open(file);
        pthread_create(&t, 0, tb_snd_paced_run, f);
        return;
    }
    if ((off && strcmp(off, "0") == 0) || !tb_snd_device()) pthread_create(&t, 0, tb_snd_paced_run, 0);
}
TB_INL uint32_t tb_le16(const unsigned char *p) { return p[0] | (uint32_t)p[1] << 8; }
TB_INL uint32_t tb_le32(const unsigned char *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
// новый звук в таблицу; номер или -1
static long long tb_snd_add(float *d, long long n, int ch, double rate, int temp) {
    pthread_mutex_lock(&tb_slock);
    int at = -1;
    if (temp)
        for (int i = 0; i < tb_nsnd; i++)
            if (tb_snds[i].temp && !tb_snds[i].d) { at = i; break; }
    if (at < 0) {
        tb_snd *list = realloc(tb_snds, sizeof(tb_snd) * (size_t)(tb_nsnd + 1));
        if (!list) { pthread_mutex_unlock(&tb_slock); return -1; }
        tb_snds = list;
        at = tb_nsnd++;
    }
    tb_snds[at].d = d; tb_snds[at].n = n; tb_snds[at].ch = ch; tb_snds[at].rate = rate; tb_snds[at].temp = temp;
    pthread_mutex_unlock(&tb_slock);
    return at;
}
// WAV: PCM 8/16/24/32 бита или float 32; моно или стерео (больше каналов — берём первые два)
TB_API long long tb_load_sound(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { tb_err = "нет такого файла звука"; return -1; }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *b = sz > 0 ? malloc((size_t)sz) : 0;
    if (!b || fread(b, 1, (size_t)sz, f) != (size_t)sz) { fclose(f); free(b); tb_err = "не могу прочитать файл звука"; return -1; }
    fclose(f);
    if (sz < 12 || memcmp(b, "RIFF", 4) != 0 || memcmp(b + 8, "WAVE", 4) != 0) {
        tb_err = sz >= 4 && memcmp(b, "OggS", 4) == 0 ? "OGG пока не умею: сохрани звук как WAV" : "это не WAV-файл";
        free(b);
        return -1;
    }
    uint32_t tag = 0, ch = 0, rate = 0, bits = 0;
    const unsigned char *data = 0;
    uint32_t dlen = 0;
    long p = 12;
    while (p + 8 <= sz) {
        uint32_t n = tb_le32(b + p + 4);
        const unsigned char *c = b + p + 8;
        if ((long)n > sz - p - 8) n = (uint32_t)(sz - p - 8);   // последний кусок обрезан — берём что есть
        if (memcmp(b + p, "fmt ", 4) == 0 && n >= 16) {
            tag = tb_le16(c); ch = tb_le16(c + 2); rate = tb_le32(c + 4); bits = tb_le16(c + 14);
            if (tag == 0xFFFE && n >= 26) tag = tb_le16(c + 24);   // «расширенный» WAV: вид внутри
        } else if (memcmp(b + p, "data", 4) == 0) {
            data = c; dlen = n;
        }
        p += 8 + (long)n + (n & 1);
    }
    int okf = (tag == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) || (tag == 3 && (bits == 32 || bits == 64));
    if (!data || !okf || ch == 0 || rate == 0) {
        free(b);
        tb_err = !data ? "в WAV нет звука (нет куска data)" : "такой WAV не умею: нужен PCM 8/16/24/32 бита или float";
        return -1;
    }
    uint32_t bpf = ch * (bits / 8);
    long long frames = dlen / bpf;
    int oc = ch >= 2 ? 2 : 1;
    float *d = malloc(sizeof(float) * (size_t)(frames * oc + 1));
    if (!d) { free(b); tb_err = "не хватило памяти"; return -1; }
    for (long long i = 0; i < frames; i++)
        for (int k = 0; k < oc; k++) {
            const unsigned char *q = data + i * bpf + (uint32_t)k * (bits / 8);
            float v;
            if (tag == 3) {
                if (bits == 32) { float x; memcpy(&x, q, 4); v = x; }
                else { double x; memcpy(&x, q, 8); v = (float)x; }
            } else if (bits == 8) v = (q[0] - 128) / 128.0f;
            else if (bits == 16) v = (int16_t)tb_le16(q) / 32768.0f;
            else if (bits == 24) v = (float)((int32_t)((uint32_t)q[0] << 8 | (uint32_t)q[1] << 16 | (uint32_t)q[2] << 24) >> 8) / 8388608.0f;
            else v = (float)((int32_t)tb_le32(q) / 2147483648.0);
            d[i * oc + k] = v;
        }
    free(b);
    long long id = tb_snd_add(d, frames, oc, rate, 0);
    if (id < 0) { free(d); tb_err = "не хватило памяти"; return -1; }
    return id;
}
// свободный голос; заняты все — забираем самый тихий (лучше не тот, что играет по кругу)
static long long tb_voice_new(long long s, int loop, int is3d, double x, double y, double z) {
    tb_snd_start();
    pthread_mutex_lock(&tb_slock);
    if (s < 0 || s >= tb_nsnd || !tb_snds[s].d) { pthread_mutex_unlock(&tb_slock); return 0; }
    int k = -1;
    for (int i = 0; i < TB_NVOICE; i++)
        if (!tb_voices[i].on) { k = i; break; }
    if (k < 0) {
        float best = 1e30f;
        for (int pass = 0; pass < 2 && k < 0; pass++)
            for (int i = 0; i < TB_NVOICE; i++) {
                tb_voice *v = &tb_voices[i];
                if (pass == 0 && v->loop) continue;
                if (v->gl + v->gr < best) { best = v->gl + v->gr; k = i; }
            }
        tb_voice_end(&tb_voices[k]);
    }
    tb_voice *v = &tb_voices[k];
    int gen = v->gen + 1;
    memset(v, 0, sizeof *v);
    v->gen = gen; v->on = 1; v->fresh = 1; v->snd = (int)s; v->loop = loop; v->is3d = is3d;
    v->pitch = 1; v->vol = 1; v->x = x; v->y = y; v->z = z; v->dop = 1;
    long long id = (long long)gen * TB_NVOICE + k + 1;
    pthread_mutex_unlock(&tb_slock);
    return id;
}
// голос по номеру (под замком); старый номер (голос уже другой) — 0
static tb_voice *tb_voice_at(long long id) {
    if (id <= 0) return 0;
    long long k = (id - 1) % TB_NVOICE, gen = (id - 1) / TB_NVOICE;
    tb_voice *v = &tb_voices[k];
    return v->on && v->gen == gen && !v->stop ? v : 0;
}
TB_API long long tb_play_sound(long long s) { return tb_voice_new(s, 0, 0, 0, 0, 0); }
TB_API long long tb_loop_sound(long long s) { return tb_voice_new(s, 1, 0, 0, 0, 0); }
TB_API long long tb_play_sound_at(long long s, double x, double y, double z) { return tb_voice_new(s, 0, 1, x, y, z); }
TB_API long long tb_loop_sound_at(long long s, double x, double y, double z) { return tb_voice_new(s, 1, 1, x, y, z); }
// тон: синус hz герц на ms миллисекунд, мягкое начало и конец (без щелчков)
TB_API long long tb_play_tone(double hz, long long ms) {
    if (ms <= 0 || hz <= 0) return 0;
    if (ms > 60000) ms = 60000;
    long long n = ms * TB_SR / 1000;
    float *d = malloc(sizeof(float) * (size_t)(n + 1));
    if (!d) return 0;
    long long ramp = TB_SR / 200;
    if (ramp * 2 > n) ramp = n / 2;
    for (long long i = 0; i < n; i++) {
        double e = 1;
        if (i < ramp) e = (double)i / ramp;
        else if (i >= n - ramp) e = (double)(n - 1 - i) / ramp;
        d[i] = (float)(0.5 * e * sin(6.283185307179586 * hz * (double)i / TB_SR));
    }
    long long s = tb_snd_add(d, n, 1, TB_SR, 1);
    if (s < 0) { free(d); return 0; }
    long long v = tb_voice_new(s, 0, 0, 0, 0, 0);
    if (v == 0) { pthread_mutex_lock(&tb_slock); free(tb_snds[s].d); tb_snds[s].d = 0; pthread_mutex_unlock(&tb_slock); }
    return v;
}
TB_API void tb_stop_sound(long long id) {
    pthread_mutex_lock(&tb_slock);
    tb_voice *v = tb_voice_at(id);
    if (v) v->stop = 1;   // микшер плавно уведёт в тишину за 10 мс и освободит голос
    pthread_mutex_unlock(&tb_slock);
}
TB_API _Bool tb_sound_playing(long long id) {
    pthread_mutex_lock(&tb_slock);
    _Bool r = tb_voice_at(id) != 0;
    pthread_mutex_unlock(&tb_slock);
    return r;
}
TB_API void tb_sound_volume(long long id, double k) {
    if (k < 0) k = 0;
    if (k > 4) k = 4;
    pthread_mutex_lock(&tb_slock);
    tb_voice *v = tb_voice_at(id);
    if (v) v->vol = k;
    pthread_mutex_unlock(&tb_slock);
}
TB_API void tb_sound_pitch(long long id, double k) {
    if (k < 0.05) k = 0.05;
    if (k > 8) k = 8;
    pthread_mutex_lock(&tb_slock);
    tb_voice *v = tb_voice_at(id);
    if (v) v->pitch = k;
    pthread_mutex_unlock(&tb_slock);
}
TB_API void tb_move_sound(long long id, double x, double y, double z) {
    pthread_mutex_lock(&tb_slock);
    tb_voice *v = tb_voice_at(id);
    if (v) { v->x = x; v->y = y; v->z = z; }
    pthread_mutex_unlock(&tb_slock);
}
TB_API void tb_master_volume(double k) {
    if (k < 0) k = 0;
    if (k > 4) k = 4;
    pthread_mutex_lock(&tb_slock);
    tb_master = k;
    pthread_mutex_unlock(&tb_slock);
}
// слушатель: где уши и куда смотрит (как camera; вверх — ось y)
TB_API void tb_listener(double x, double y, double z, double lx, double ly, double lz) {
    double f[3] = { lx - x, ly - y, lz - z }, l = sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (l < 1e-12) return;
    for (int i = 0; i < 3; i++) f[i] /= l;
    double up[3] = { 0, 1, 0 };
    if (fabs(f[1]) > 0.9999) { up[1] = 0; up[2] = 1; }
    double r[3] = { up[1] * f[2] - up[2] * f[1], up[2] * f[0] - up[0] * f[2], up[0] * f[1] - up[1] * f[0] };
    l = sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    pthread_mutex_lock(&tb_slock);
    tb_lis[0] = x; tb_lis[1] = y; tb_lis[2] = z;
    for (int i = 0; i < 3; i++) { tb_lis[3 + i] = r[i] / l; tb_lis[6 + i] = f[i]; }
    pthread_mutex_unlock(&tb_slock);
}
#endif
#if defined(TB_LL)
#define TB_X(r, n, p, a) r tb_x_##n p { return tb_##n a; }
#define TB_XV(n, p, a) void tb_x_##n p { tb_##n a; }
TB_XV(ps, (const char *s), (s))
TB_X(const char *, tr, (const char *s), (s))
TB_X(const char *, itos, (long long v), (v))
TB_X(const char *, dtos, (double v), (v))
TB_X(const char *, btos, (int v), (v))
TB_X(const char *, digits, (long long v, char *d, long long *n), (v, d, n))
TB_X(void *, mem_np, (long long n), (n))
TB_X(long long, tlen, (const char *s), (s))
TB_X(long long, ulen, (const char *s), (s))
TB_X(long long, ulen_n, (const char *s, long long n), (s, n))
TB_X(const char *, u8take, (const char *s, long long *i), (s, i))
TB_X(const char *, char_at, (const char *s, long long i, long long n, int line), (s, i, n, line))
TB_X(const char *, cat, (const char *a, const char *b), (a, b))
TB_X(const char *, ctext, (const char *p), (p))
TB_XV(app, (const char **p, long long *rl, long long *rc, const char *b), (p, rl, rc, b))
TB_XV(app_i, (const char **p, long long *rl, long long *rc, long long v), (p, rl, rc, v))
TB_XV(app_n, (const char **p, long long *rl, long long *rc, const char *b, long long n), (p, rl, rc, b, n))
TB_XV(temp_begin_p, (tb_mark *m), (m))
TB_XV(temp_end_p, (tb_mark *m), (m))
TB_X(int, fa_begin, (tb_mark *m), (m))
TB_XV(fa_end, (int fa, tb_mark *m), (fa, m))
TB_X(void *, grow, (tb_list *l), (l))
TB_X(void *, pop, (tb_list *l, int line), (l, line))
TB_XV(lclear, (tb_list *l, int line), (l, line))
TB_X(tb_list *, list_new_np, (long long n), (n))
TB_X(tb_list *, list_new, (long long n), (n))
TB_X(tb_list *, list_from_np, (long long n, long long s, const void *p), (n, s, p))
TB_X(tb_list *, list_from, (long long n, long long s, const void *p), (n, s, p))
TB_X(tb_dict *, dict_new, (int t, long long v), (t, v))
TB_X(tb_dict *, dict_from, (int t, long long v, long long n, const void *k, const void *vs), (t, v, n, k, vs))
TB_X(void *, dget, (tb_dict *d, const void *k, int line), (d, k, line))
TB_X(void *, dput, (tb_dict *d, const void *k, const void *def), (d, k, def))
TB_X(int, dhas, (tb_dict *d, const void *k), (d, k))
TB_XV(dremove, (tb_dict *d, const void *k), (d, k))
TB_XV(dclear, (tb_dict *d, int line), (d, line))
TB_X(long long, dlen, (tb_dict *d), (d))
TB_X(tb_list *, dkeys_copy, (tb_dict *d), (d))
TB_X(tb_list *, dvals_copy, (tb_dict *d), (d))
TB_XV(die, (const char *m), (m))
TB_X(const char *, chr, (long long c), (c))
TB_X(tb_list *, bits_of_bytes, (tb_list *b), (b))
TB_XV(app_take, (const char **p, long long *rl, long long *rc, const char *b, long long brl, long long brc), (p, rl, rc, b, brl, brc))
TB_X(unsigned long long, dpre1, (tb_dict *d, const void *k), (d, k))
TB_XV(dpre2, (tb_dict *d, unsigned long long i), (d, i))
TB_XV(lpre, (tb_list *l, long long i), (l, i))
TB_X(unsigned long, lock_take, (int *l), (l))
TB_XV(lock_give, (int *l, unsigned long f), (l, f))
TB_X(tb_chan *, chan_new, (long long size, int text), (size, text))
TB_XV(chan_send, (tb_chan *ch, const void *v, int line), (ch, v, line))
TB_X(int, chan_take, (tb_chan *ch, void *out), (ch, out))
TB_X(_Bool, chan_ready, (tb_chan *ch), (ch))
#ifdef TB_BARE
TB_X(void, export, (const void *p), (p))
TB_X(void, export_list, (tb_list *l, int t), (l, t))
TB_X(void, export_dict, (tb_dict *d, int k, int v), (d, k, v))
#endif
TB_XV(chan_close, (tb_chan *ch), (ch))
TB_XV(par_run, (void *(*w)(void *), void *j, long long t), (w, j, t))
TB_X(long long, par_step, (long long t), (t))
void tb_x_par_lock(void) { pthread_mutex_lock(&tb_par_lock); }
void tb_x_par_unlock(void) { pthread_mutex_unlock(&tb_par_lock); }
TB_X(_Bool, bget, (tb_list *l, long long i, int line), (l, i, line))
TB_XV(bset, (tb_list *l, long long i, _Bool v, int line), (l, i, v, line))
TB_XV(badd, (tb_list *l, _Bool v), (l, v))
TB_X(_Bool, bpop, (tb_list *l, int line), (l, line))
TB_X(tb_list *, bits_new, (void), ())
TB_X(tb_list *, bits_from, (long long n, const unsigned char *s), (n, s))
const char **tb_x_errp(void) { return &tb_err; }
void tb_ll_crash(int line, int what) { tb_crash(line, what == 0 ? "деление на ноль" : what == 1 ? "остаток от деления на ноль" : what == 3 ? "номер за пределами списка" : what == 5 ? "объект пустой: его ещё не создали" : what == 6 ? "канал закрыт и пуст: receive() нечего взять" : what == 7 ? "размер куска в by должен быть больше 0" : what == 8 ? "число не помещается в int: больше 9223372036854775807 или меньше -9223372036854775808" : "obj пустой: его ещё не создали"); }
void tb_ll_noreturn(int line, const char *name) { char m[256]; snprintf(m, sizeof m, "функция %s дошла до конца без return", name); tb_crash(line, m); }
// программа целиком в .ll: память obj, показ чисел, начало main, фоновые задачи
TB_X(void *, obj_mem, (long long n), (n))
TB_X(void *, obj_mem_np, (long long n), (n))
TB_X(void *, cold_mem, (long long n), (n))
TB_X(void *, cold_mem_np, (long long n), (n))
TB_X(void *, gc_alloc, (long long n), (n))
TB_X(void *, mem, (long long n), (n))
TB_X(void *, resize, (void *p, long long a, long long b), (p, a, b))
TB_XV(gc_root, (void *p, long long n), (p, n))
#ifndef TB_BARE
TB_XV(call_main, (void (*f)(void)), (f))
#endif
TB_XV(task_start, (tb_task *t, void *(*run)(void *), void *arg), (t, run, arg))
TB_XV(service_start, (tb_task *t, void *(*run)(void *), void *arg), (t, run, arg))
TB_X(void *, wait, (tb_task *t), (t))
TB_X(_Bool, crashed, (tb_task *t), (t))
void tb_x_show_i(long long x) { printf("%lld", x); }
void tb_x_show_d(double x) { printf("%g", x); }
#ifdef TB_BARE
// ядро: начало tb_kmain из .ll и прерывания
void tb_x_kstart(void) { tb_args = tb_list_new(sizeof(const char *)); }
void tb_x_irq_set(int v, void (*fn)(void)) { tb_irq_set(v, fn); }
#else
void tb_x_start(int argc, char **argv, void *top) {
    tb_guard_init();
    tb_gc_init(top);
    tb_gc_root((void *)&tb_args, sizeof tb_args);
    tb_gc_root((void *)&tb_err, sizeof tb_err);
    tb_args = tb_list_new(sizeof(const char *));
    for (int i = 1; i < argc; i++) *(const char **)tb_grow(tb_args) = argv[i];
}
#endif
// встроенные функции языка: у каждой в конце номер строки (для сообщений об ошибке)
#define TB_B(r, n, p, a) r tb_xb_##n p { return a; }
#define TB_BV(n, p, a) void tb_xb_##n p { a; }
TB_B(long long, round, (double x, int line), tb_round(x))
TB_B(const char *, char, (long long x, int line), tb_uchr(x, line))
TB_B(const char *, cut, (const char *s, long long a, long long b, int line), tb_cut(s, a, b, line))
TB_B(long long, code, (const char *s, int line), tb_code(s, line))
TB_B(long long, byte_len, (const char *s, int line), tb_byte_len(s))
TB_B(long long, byte_at, (const char *s, long long i, int line), tb_byte_at(s, i, line))
TB_B(const char *, byte_char, (long long b, int line), tb_byte_char(b, line))
TB_B(long long, to_int, (const char *s, int line), tb_to_int(s))
TB_B(double, to_dec, (const char *s, int line), tb_to_dec(s))
TB_B(const char *, read_file, (const char *s, int line), tb_read_file(s))
TB_BV(write_file, (const char *p, const char *s, int line), tb_write_file(p, s))
TB_B(tb_list *, split, (const char *s, const char *sep, int line), tb_split(s, sep, line))
TB_B(const char *, join, (tb_list *l, const char *sep, int line), tb_join(l, sep))
TB_B(long long, find, (const char *s, const char *p, int line), tb_find(s, p))
TB_B(const char *, replace, (const char *s, const char *a, const char *b, int line), tb_replace(s, a, b, line))
TB_B(const char *, upper, (const char *s, int line), tb_upper(s))
TB_B(const char *, lower, (const char *s, int line), tb_lower(s))
TB_B(const char *, trim, (const char *s, int line), tb_trim(s))
TB_B(_Bool, starts_with, (const char *s, const char *p, int line), tb_starts(s, p))
TB_B(_Bool, ends_with, (const char *s, const char *p, int line), tb_ends(s, p))
TB_B(long long, run, (const char *s, int line), tb_run(s))
TB_BV(exit, (long long x, int line), tb_exit(x))
TB_B(_Bool, file_exists, (const char *s, int line), tb_file_exists(s))
#ifndef TB_BARE
TB_B(tb_list *, list_dir, (const char *s, int line), tb_list_dir(s))
#endif
#ifndef TB_BARE
TB_B(_Bool, is_folder, (const char *s, int line), tb_is_folder(s))
#endif
#ifndef TB_BARE
TB_BV(make_folder, (const char *s, int line), tb_make_folder(s))
#endif
#ifndef TB_BARE
TB_BV(move, (const char *a, const char *b, int line), tb_move(a, b))
#endif
#ifndef TB_BARE
TB_BV(remove, (const char *s, int line), tb_remove(s))
#endif
TB_B(const char *, env, (const char *s, int line), tb_env(s))
#ifndef TB_BARE
TB_B(long long, file_size, (const char *s, int line), tb_file_size(s))
#endif
TB_B(long long, rgb, (long long r, long long g, long long b, int line), tb_rgb(r, g, b))
TB_B(long long, rgba, (long long r, long long g, long long b, long long a, int line), tb_rgba(r, g, b, a))
TB_B(long long, random, (long long a, long long b, int line), tb_random(a, b))
TB_B(long long, bit_and, (long long a, long long b, int line), tb_band(a, b))
TB_B(long long, bit_or, (long long a, long long b, int line), tb_bor(a, b))
TB_B(long long, bit_xor, (long long a, long long b, int line), tb_bxor(a, b))
TB_B(long long, bit_not, (long long a, int line), tb_bnot(a))
TB_B(long long, shift_left, (long long a, long long b, int line), tb_shl(a, b))
TB_B(long long, shift_right, (long long a, long long b, int line), tb_shr(a, b))
TB_BV(wait_ms, (long long n, int line), tb_wait_ms(n))
#ifndef TB_BARE
TB_B(const char *, http_get, (const char *s, int line), tb_http_get(s))
#endif
#ifndef TB_BARE
TB_B(const char *, json_get, (const char *s, const char *p, int line), tb_json_get(s, p))
#endif
#ifndef TB_BARE
TB_B(const char *, json_text, (const char *s, int line), tb_json_text(s))
#endif
#ifndef TB_BARE
TB_B(long long, net_listen, (long long a, int line), tb_net_listen(a))
TB_B(long long, net_port, (long long a, int line), tb_net_port(a))
TB_B(long long, net_accept, (long long a, int line), tb_net_accept(a))
TB_B(long long, net_connect, (const char *h, long long a, int line), tb_net_connect(h, a))
TB_BV(net_send, (long long a, const char *t, int line), tb_net_send(a, t))
TB_B(const char *, net_receive, (long long a, int line), tb_net_receive(a))
TB_BV(net_close, (long long a, int line), tb_net_close(a))
TB_B(_Bool, net_ready, (long long a, int line), tb_net_has(a))
TB_B(long long, udp_open, (long long a, int line), tb_udp_open(a))
TB_BV(udp_send, (long long s, const char *h, long long p, const char *t, int line), tb_udp_send(s, h, p, t))
TB_B(const char *, udp_receive, (long long a, int line), tb_udp_receive(a))
TB_B(const char *, udp_from, (int line), tb_udp_from())
TB_B(long long, udp_from_port, (int line), tb_udp_from_port())
#endif
#ifndef TB_BARE
TB_B(const char *, date_now, (int line), tb_date_now())
#endif
#ifndef TB_BARE
TB_B(long long, unix_time, (int line), tb_unix_time())
#endif
TB_B(long long, time_ms, (int line), tb_time_ms())
TB_B(const char *, input, (int line), tb_input())
TB_B(tb_list *, args, (int line), tb_args)
TB_BV(sort_int, (tb_list *l, int line), tb_sort_list(l, tb_cmp_int))
TB_BV(sort_dec, (tb_list *l, int line), tb_sort_list(l, tb_cmp_dec))
TB_BV(sort_text, (tb_list *l, int line), tb_sort_list(l, tb_cmp_text))
TB_B(double, sqrt, (double x, int line), tb_sqrt(x, line))
TB_B(double, sin, (double x, int line), tb_m_sin(x, line))
TB_B(double, cos, (double x, int line), tb_m_cos(x, line))
TB_B(double, tan, (double x, int line), tb_m_tan(x, line))
TB_B(double, asin, (double x, int line), tb_m_asin(x, line))
TB_B(double, acos, (double x, int line), tb_m_acos(x, line))
TB_B(double, atan, (double x, int line), tb_m_atan(x, line))
TB_B(double, exp, (double x, int line), tb_m_exp(x, line))
TB_B(double, log, (double x, int line), tb_m_log(x, line))
TB_B(double, floor, (double x, int line), tb_m_floor(x, line))
TB_B(double, ceil, (double x, int line), tb_m_ceil(x, line))
TB_B(double, atan2, (double y, double x, int line), tb_m_atan2(y, x, line))
TB_B(double, pow, (double a, double b, int line), tb_m_pow(a, b, line))
TB_B(double, pi, (int line), tb_pi())
TB_B(long long, read8, (long long a, int line), tb_rd8(a, line))
TB_BV(write8, (long long a, long long v, int line), tb_wr8(a, v, line))
TB_B(long long, read16, (long long a, int line), tb_rd16(a, line))
TB_BV(write16, (long long a, long long v, int line), tb_wr16(a, v, line))
TB_B(long long, read32, (long long a, int line), tb_rd32(a, line))
TB_BV(write32, (long long a, long long v, int line), tb_wr32(a, v, line))
TB_B(long long, read64, (long long a, int line), tb_rd64(a, line))
TB_BV(write64, (long long a, long long v, int line), tb_wr64(a, v, line))
TB_B(long long, address_of, (tb_list *l, int line), tb_addr_of(l))
TB_B(long long, new_mem, (long long n, int line), tb_new_mem(n, line))
TB_BV(free_mem, (long long a, int line), tb_free_mem(a, line))
TB_B(long long, grow_mem, (long long a, long long n, int line), tb_grow_mem(a, n, line))
TB_BV(copy_mem, (long long d, long long s, long long n, int line), tb_copy_mem(d, s, n, line))
TB_BV(fill_mem, (long long a, long long v, long long n, int line), tb_fill_mem(a, v, n, line))
TB_B(long long, shape_get, (long long a, long long k, int line), tb_shape_get(a, k, line))
TB_B(long long, zone_new, (long long n, int line), tb_zone_new(n, line))
TB_B(long long, zone_take, (long long z, long long n, int line), tb_zone_take(z, n, line))
TB_BV(zone_clear, (long long z, int line), tb_zone_clear(z, line))
TB_BV(zone_free, (long long z, int line), tb_zone_free(z, line))
TB_B(long long, zone_used, (long long z, int line), tb_zone_used(z, line))
#ifndef TB_BARE
TB_B(long long, syscall, (long long n, long long a, long long b, long long c, long long d, long long e, long long f, int line), tb_syscall(n, a, b, c, d, e, f, line))
#endif
TB_BV(shape_set, (long long a, long long k, long long x, int line), tb_shape_set(a, k, x, line))
TB_B(long long, shape_at, (long long a, int line), tb_shape_at(a))
TB_B(long long, abs_i, (long long x, int line), tb_absi(x))
TB_B(double, abs_d, (double x, int line), fabs(x))
TB_B(long long, min_i, (long long a, long long b, int line), tb_mini(a, b))
TB_B(long long, max_i, (long long a, long long b, int line), tb_maxi(a, b))
TB_B(double, min_d, (double a, double b, int line), tb_mind(a, b))
TB_B(double, max_d, (double a, double b, int line), tb_maxd(a, b))
#ifdef TB_BARE
TB_B(long long, port_in8, (long long p, int line), tb_pin8(p))
TB_B(long long, port_in16, (long long p, int line), tb_pin16(p))
TB_B(long long, port_in32, (long long p, int line), tb_pin32(p))
TB_BV(port_out8, (long long p, long long v, int line), tb_pout8(p, v))
TB_BV(port_out16, (long long p, long long v, int line), tb_pout16(p, v))
TB_BV(port_out32, (long long p, long long v, int line), tb_pout32(p, v))
TB_B(long long, page_new, (int line), tb_page_new())
TB_BV(page_free, (long long a, int line), tb_page_free(a))
TB_BV(interrupts_on, (int line), tb_irq_on())
TB_BV(interrupts_off, (int line), tb_irq_off())
TB_B(long long, uptime_ms, (int line), tb_uptime_ms())
TB_B(const char *, read_key, (int line), tb_read_key())
TB_BV(yield, (int line), tb_yield())
TB_B(long long, module_count, (int line), tb_module_count())
TB_B(long long, module_addr, (long long i, int line), tb_module_addr(i))
TB_B(long long, module_size, (long long i, int line), tb_module_size(i))
TB_B(long long, kernel_symbol, (const char *nm, int line), tb_kernel_symbol(nm))
TB_BV(call_address, (long long a, int line), tb_call_address(a))
#endif
#ifdef TB_SND
TB_B(long long, load_sound, (const char *s, int line), tb_load_sound(s))
TB_B(long long, play_sound, (long long s, int line), tb_play_sound(s))
TB_B(long long, loop_sound, (long long s, int line), tb_loop_sound(s))
TB_B(long long, play_sound_at, (long long s, double x, double y, double z, int line), tb_play_sound_at(s, x, y, z))
TB_B(long long, loop_sound_at, (long long s, double x, double y, double z, int line), tb_loop_sound_at(s, x, y, z))
TB_B(long long, play_tone, (double hz, long long ms, int line), tb_play_tone(hz, ms))
TB_BV(stop_sound, (long long v, int line), tb_stop_sound(v))
TB_B(_Bool, sound_playing, (long long v, int line), tb_sound_playing(v))
TB_BV(sound_volume, (long long v, double k, int line), tb_sound_volume(v, k))
TB_BV(sound_pitch, (long long v, double k, int line), tb_sound_pitch(v, k))
TB_BV(move_sound, (long long v, double x, double y, double z, int line), tb_move_sound(v, x, y, z))
TB_BV(master_volume, (double k, int line), tb_master_volume(k))
TB_BV(listener, (double x, double y, double z, double lx, double ly, double lz, int line), tb_listener(x, y, z, lx, ly, lz))
#endif
#ifdef TB_GFX
TB_BV(window_open, (long long w, long long h, const char *t, int line), tb_window_open(w, h, t))
TB_B(long long, window_new, (long long w, long long h, const char *t, int line), tb_window_new(w, h, t))
TB_BV(window_use, (long long n, int line), tb_window_use(n))
TB_BV(window_close, (long long n, int line), tb_window_close(n))
TB_B(_Bool, window_shown, (long long n, int line), tb_window_shown(n))
TB_BV(window_fullscreen, (_Bool on, int line), tb_window_fullscreen(on))
TB_BV(mouse_lock, (_Bool on, int line), tb_mouse_lock(on))
TB_B(double, mouse_dx, (int line), tb_mouse_dx())
TB_B(double, mouse_dy, (int line), tb_mouse_dy())
TB_B(_Bool, window_alive, (int line), tb_window_alive())
TB_BV(clear_window, (long long c, int line), tb_clear_window(c))
TB_BV(draw_pixel, (long long x, long long y, long long c, int line), tb_draw_pixel(x, y, c))
TB_BV(draw_rect, (long long x, long long y, long long w, long long h, long long c, int line), tb_draw_rect(x, y, w, h, c))
TB_BV(draw_circle, (long long x, long long y, long long r, long long c, int line), tb_draw_circle(x, y, r, c))
TB_BV(draw_round, (long long x, long long y, long long w, long long h, long long r, const char *k, long long c, int line), tb_draw_round(x, y, w, h, r, k, c))
TB_BV(blur_rect, (long long x, long long y, long long w, long long h, long long r, int line), tb_blur_rect(x, y, w, h, r))
TB_BV(clip_rect, (long long x, long long y, long long w, long long h, int line), tb_clip(x, y, w, h))
TB_BV(clip_round, (long long x, long long y, long long w, long long h, long long r, int line), tb_clip_round(x, y, w, h, r))
TB_BV(clip_end, (int line), tb_clip_end())
TB_BV(draw_shadow, (long long x, long long y, long long w, long long h, long long r, long long size, long long c, int line), tb_draw_shadow(x, y, w, h, r, size, c))
TB_BV(draw_line, (long long x0, long long y0, long long x1, long long y1, long long c, int line), tb_draw_line(x0, y0, x1, y1, c))
TB_BV(draw_text, (long long x, long long y, const char *s, long long n, long long c, int line), tb_draw_text(x, y, s, n, c))
TB_B(_Bool, key_down, (const char *s, int line), tb_key_down(s))
TB_B(long long, mouse_x, (int line), tb_mouse_x())
TB_B(long long, mouse_y, (int line), tb_mouse_y())
TB_B(_Bool, mouse_down, (int line), tb_mouse_down())
TB_B(long long, mouse_wheel, (int line), tb_mouse_wheel())
TB_B(_Bool, mouse_back, (int line), tb_mouse_back())
TB_B(_Bool, mouse_forward, (int line), tb_mouse_forward())
TB_B(_Bool, mouse_right, (int line), tb_mouse_right())
TB_B(_Bool, mouse_middle, (int line), tb_mouse_middle())
TB_B(long long, pad_count, (int line), tb_pad_count())
TB_B(_Bool, pad_down, (long long n, const char *s, int line), tb_pad_down(n, s))
TB_B(double, pad_axis, (long long n, const char *s, int line), tb_pad_axis(n, s))
TB_B(const char *, typed_text, (int line), tb_typed_text())
TB_B(const char *, clipboard_get, (int line), tb_clipboard_get())
TB_BV(clipboard_set, (const char *s, int line), tb_clipboard_set(s))
TB_BV(set_cursor, (const char *s, int line), tb_set_cursor(s, line))
TB_BV(menu_add, (const char *p, const char *k, int line), tb_menu_add(p, k, line))
TB_B(const char *, menu_pick, (int line), tb_menu_pick())
TB_B(_Bool, menu_native, (int line), tb_menu_native())
TB_B(const char *, text_keys, (int line), tb_text_keys())
TB_B(_Bool, text_keys_native, (int line), tb_text_keys_native())
TB_BV(window_sharp, (int line), tb_window_sharp())
TB_B(double, window_scale, (int line), tb_window_scale())
TB_B(double, frame_ms, (int line), tb_frame_ms())
TB_B(long long, fps, (int line), tb_fps())
TB_BV(set_fps, (long long n, int line), tb_set_fps(n))
TB_B(long long, window_w, (int line), tb_window_w())
TB_B(long long, window_h, (int line), tb_window_h())
TB_B(long long, load_image, (const char *s, int line), tb_load_image(s))
TB_B(long long, image_from_mem, (long long a, long long n, int line), tb_image_from_mem(a, n, line))
TB_B(long long, image_scaled, (long long i, long long w, long long h, int line), tb_image_scaled(i, w, h))
TB_BV(draw_image_alpha, (long long i, long long x, long long y, int line), tb_draw_image_a(i, x, y))
TB_BV(draw_image, (long long i, long long x, long long y, int line), tb_draw_image(i, x, y))
TB_B(long long, mesh_new, (int line), tb_mesh_new())
TB_BV(mesh_add, (long long m, double x1, double y1, double z1, double x2, double y2, double z2, double x3, double y3, double z3, long long c, int line), tb_mesh_add(m, x1, y1, z1, x2, y2, z2, x3, y3, z3, c))
TB_BV(draw_mesh, (long long m, double x, double y, double z, double t, int line), tb_draw_mesh(m, x, y, z, t))
TB_BV(mesh_image, (long long m, long long i, int line), tb_mesh_image(m, i))
TB_BV(mesh_add_uv, (long long m, double x1, double y1, double z1, double u1, double v1, double x2, double y2, double z2, double u2, double v2, double x3, double y3, double z3, double u3, double v3, int line), tb_mesh_add_uv(m, x1, y1, z1, u1, v1, x2, y2, z2, u2, v2, x3, y3, z3, u3, v3))
TB_BV(sunlight, (double x, double y, double z, double a, int line), tb_light(x, y, z, a))
TB_BV(sun_power, (double p, int line), tb_sun_power(p))
TB_BV(draw_mesh_rot, (long long m, double x, double y, double z, double a, double b, double c, int line), tb_draw_mesh_rot(m, x, y, z, a, b, c))
TB_BV(camera, (double x, double y, double z, double lx, double ly, double lz, int line), tb_camera(x, y, z, lx, ly, lz))
TB_BV(point_light, (long long n, double x, double y, double z, long long c, double r, int line), tb_point_light(n, x, y, z, c, r))
TB_BV(spot_light, (long long n, double x, double y, double z, double dx, double dy, double dz, double a, long long c, double r, int line), tb_spot_light(n, x, y, z, dx, dy, dz, a, c, r))
TB_BV(light_off, (long long n, int line), tb_light_off(n))
TB_BV(fog, (long long c, double n, double f, int line), tb_fog(c, n, f))
TB_BV(shadows, (double s, int line), tb_shadows(s))
TB_BV(mesh_smooth, (long long m, _Bool on, int line), tb_mesh_smooth(m, on))
TB_BV(mesh_shine, (long long m, double s, int line), tb_mesh_shine(m, s))
TB_BV(mesh_shader, (long long m, const char *name, int line), tb_mesh_shader(m, name))
TB_BV(shader_set, (long long m, const char *name, double v, int line), tb_shader_set(m, name, v))
TB_BV(screen_shader, (const char *name, int line), tb_screen_shader(name))
TB_BV(save_frame, (const char *path, int line), tb_save_frame(path))
TB_B(double, gpu_value, (const char *name, double x, double y, double z, int line), tb_gpu_value(name, x, y, z))
TB_BV(shader_image, (long long m, long long s, long long i, int line), tb_shader_image(m, s, i))
TB_BV(mesh_shadow, (long long m, int on, int line), tb_mesh_shadow(m, on))
TB_BV(mesh_bounds, (long long m, double x, double y, double z, double r, int line), tb_mesh_bounds(m, x, y, z, r))
TB_BV(mesh_lod, (long long m, long long o, double d, int line), tb_mesh_lod(m, o, d))
TB_BV(mesh_far, (long long m, double d, int line), tb_mesh_far(m, d))
TB_BV(mesh_free, (long long m, int line), tb_mesh_free(m))
TB_B(long long, mesh_simplify, (long long m, double k, int line), tb_mesh_simplify(m, k))
TB_B(long long, mesh_drawn, (int line), tb_mesh_drawn())
TB_BV(light_shadow, (long long n, int on, int line), tb_light_shadow(n, on))
TB_BV(screen_set, (const char *name, const char *set, double v, int line), tb_screen_set(name, set, v))
TB_BV(mesh_glow, (long long m, double g, int line), tb_mesh_glow(m, g))
TB_BV(mesh_alpha, (long long m, double a, int line), tb_mesh_alpha(m, a))
TB_BV(mesh_clear, (long long m, int line), tb_mesh_clear(m))
TB_B(long long, mesh_count, (long long m, int line), tb_mesh_count(m))
TB_B(long long, bone_add, (long long m, long long p, double x, double y, double z, int line), tb_bone_add(m, p, x, y, z))
TB_BV(bone_weight, (long long m, long long b, double x, double y, double z, double w, int line), tb_bone_weight(m, b, x, y, z, w))
TB_BV(bone_box, (long long m, long long b, double x0, double y0, double z0, double x1, double y1, double z1, int line), tb_bone_box(m, b, x0, y0, z0, x1, y1, z1))
TB_BV(bone_turn, (long long m, long long b, double a, double p, double r, int line), tb_bone_turn(m, b, a, p, r))
TB_BV(bone_move, (long long m, long long b, double x, double y, double z, int line), tb_bone_move(m, b, x, y, z))
TB_BV(bone_quat, (long long m, long long b, double x, double y, double z, double w, int line), tb_bone_quat(m, b, x, y, z, w))
TB_BV(draw_triangle, (long long x1, long long y1, long long x2, long long y2, long long x3, long long y3, long long c, int line), tb_draw_triangle(x1, y1, x2, y2, x3, y3, c))
TB_B(long long, image_w, (long long i, int line), tb_image_w(i))
TB_B(long long, screen_image, (int line), tb_screen_image())
TB_B(long long, image_h, (long long i, int line), tb_image_h(i))
TB_B(long long, load_font, (const char *s, int line), tb_load_font(s))
TB_BV(draw_font, (long long f, long long x, long long y, const char *s, long long size, long long c, int line), tb_draw_font(f, x, y, s, size, c))
TB_B(long long, text_width, (long long f, const char *s, long long size, int line), tb_text_width(f, s, size))
#endif
#endif
